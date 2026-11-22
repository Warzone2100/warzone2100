// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/

/** \file
 *  Texture loading, split in two:
 *  - preparing: reading, decoding or transcoding, scaling, mipmapping and compressing (CPU work, any thread)
 *  - creating: making the GPU texture and uploading the levels (main thread)
 *
 *  Preparing reads nothing about the renderer or the settings except a TextureLoadEnvironment,
 *  captured beforehand on the main thread, so it can run on worker threads.
 */

#pragma once

#include "gfx_api.h"

#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace gfx_api
{
	constexpr size_t PIXEL_FORMAT_COUNT = static_cast<size_t>(MAX_PIXEL_FORMAT) + 1;

	using TextureCompressionOverrides = std::unordered_map<std::string, max_texture_compression_level>;

	/// What preparing a texture needs to know about the renderer and the settings.
	class TextureLoadEnvironment
	{
	public:
		/// The current renderer and settings. Main thread only.
		static TextureLoadEnvironment capture();

		/// Whether the device can sample textures of this format
		bool formatSupported(pixel_format_target target, pixel_format format) const;
		/// The choice's format for the captured lighting mode
		optional<pixel_format> forLighting(const color_format_choice& choice) const;
		bool linearLighting() const { return m_linearLighting; }
		/// True if the device never uses texture pixels (see context::discardsTextureData())
		bool discardsTextureData() const { return m_discardsTextureData; }
		/// True if preparing gives placeholders: the device discards texture data, and the plans aren't being checked
		bool preparesPlaceholders() const;
		/// The texture's entry in texpages/compression_overrides.txt, if any
		optional<max_texture_compression_level> compressionOverride(const std::string& filename) const;

		/// Same device answers, lighting mode, and the same loaded set of compression overrides
		bool operator==(const TextureLoadEnvironment& other) const = default;

	private:
		std::array<std::array<bool, PIXEL_FORMAT_COUNT>, PIXEL_FORMAT_TARGET_COUNT> m_sampledImage = {};
		bool m_linearLighting = false;
		bool m_discardsTextureData = false;
		std::shared_ptr<const TextureCompressionOverrides> m_compressionOverrides;
	};

	/// A texture with every mip level in the format it is uploaded in, ready for createTextureFromPrepared()
	struct PreparedTexture
	{
		std::string filename;
		texture_type textureType = texture_type::user_interface;
		pixel_format uploadFormat = pixel_format::invalid;
		std::vector<std::unique_ptr<iV_BaseImage>> levels; ///< empty if preparing failed
		bool placeholder = false; ///< the levels are iV_PlaceholderImage (see TextureLoadEnvironment::discardsTextureData())

		bool valid() const { return !levels.empty(); }
	};

	struct TextureLevelSize
	{
		unsigned int width = 0;
		unsigned int height = 0;
		bool operator==(const TextureLevelSize& other) const = default;
	};

	/// What preparing a texture gives, without the pixels: the upload format and the size of every level.
	/// Worked out from the image's size and channels alone, with the same decisions preparing makes (which checks it).
	struct TexturePlan
	{
		pixel_format uploadFormat = pixel_format::invalid;
		std::vector<TextureLevelSize> levels;
		bool valid() const { return uploadFormat != pixel_format::invalid && !levels.empty(); }
	};

	/// The plan for prepareTextureFromUncompressedImage() with an image of this size and channels.
	/// Invalid if preparing would fail.
	TexturePlan planTextureFromUncompressedImage(const TextureLoadEnvironment& env, unsigned int width, unsigned int height, unsigned int channels, texture_type textureType, const std::string& filename, int maxWidth = -1, int maxHeight = -1);

	// The steps of a plan

	/// The channels an image has after the conversion for its texture type (nullopt if it would fail)
	optional<unsigned int> plannedChannelsForTextureType(const TextureLoadEnvironment& env, pixel_format_target target, texture_type textureType, unsigned int channels);
	/// The size iV_Image::scale_image_max_size() gives
	TextureLevelSize plannedScaledSize(unsigned int width, unsigned int height, int maxWidth, int maxHeight);
	/// The number of levels, the base level included, preparing generates for an image of this size
	size_t plannedMipLevelCount(unsigned int width, unsigned int height, texture_type textureType);
	/// The sizes of the base level and the generated mip levels
	std::vector<TextureLevelSize> plannedMipLevels(unsigned int width, unsigned int height, size_t levelCount);

	/// WZ_CHECK_TEXTURE_PLANS=1: preparing for real also plans from the file header, and asserts the two agree
	/// (a device that discards texture data then gets real textures too)
	bool checkTexturePlans();
	/// True if the levels have the same sizes and formats (formats compared as bytes-compatible)
	bool sameLevelShapes(const std::vector<std::unique_ptr<iV_BaseImage>>& a, const std::vector<std::unique_ptr<iV_BaseImage>>& b);

	/// Placeholder levels: the plan's sizes, in a format, without pixels
	std::vector<std::unique_ptr<iV_BaseImage>> placeholderLevels(const std::vector<TextureLevelSize>& levels, pixel_format format);

	/// Prepares the image file (a .png, or the .ktx2 of the same name, see imageLoadFilenameFromInputFilename()).
	/// The CPU part of context::loadTextureFromFile(). Any thread.
	PreparedTexture prepareTextureFromFile(const TextureLoadEnvironment& env, const std::string& filename, texture_type textureType, int maxWidth = -1, int maxHeight = -1, bool quiet = false);

	/// The CPU part of context::loadTextureFromUncompressedImage(). Any thread.
	PreparedTexture prepareTextureFromUncompressedImage(const TextureLoadEnvironment& env, iV_Image&& image, texture_type textureType, const std::string& filename, int maxWidth = -1, int maxHeight = -1);

	/// Creates the GPU texture and uploads the prepared levels. Main thread only.
	/// nullptr if preparing failed.
	texture* createTextureFromPrepared(PreparedTexture&& prepared);

	// The parts of preparing that depend on the device and the settings

	pixel_format colorTextureFormat(const TextureLoadEnvironment& env, pixel_format_target target, pixel_format format);
	pixel_format bestUncompressedPixelFormat(const TextureLoadEnvironment& env, pixel_format_target target, texture_type textureType);
	optional<unsigned int> closestSupportedUncompressedImageFormatChannels(const TextureLoadEnvironment& env, pixel_format_target target, unsigned int channels);
	std::unique_ptr<iV_Image> loadUncompressedImageFromFile(const TextureLoadEnvironment& env, const char *filename, pixel_format_target target, texture_type textureType, int maxWidth = -1, int maxHeight = -1, bool forceRGBA8 = false);
}

/// The size and format of an image, without its pixels: a stand-in for a texture level on a device that never
/// uses texture pixels (see gfx_api::TextureLoadEnvironment::discardsTextureData()). data() is a valid pointer
/// to nothing (data_size() is 0), so it must never reach a device that reads it.
class iV_PlaceholderImage final : public iV_BaseImage
{
public:
	iV_PlaceholderImage(unsigned int width, unsigned int height, gfx_api::pixel_format format)
	: m_width(width), m_height(height), m_format(format)
	{ }

	unsigned int width() const override { return m_width; }
	unsigned int height() const override { return m_height; }
	gfx_api::pixel_format pixel_format() const override { return m_format; }
	const unsigned char* data() const override { static const unsigned char nothing = 0; return &nothing; }
	size_t data_size() const override { return 0; }
	unsigned int bufferRowLength() const override { return m_width; }
	unsigned int bufferImageHeight() const override { return m_height; }

private:
	unsigned int m_width;
	unsigned int m_height;
	gfx_api::pixel_format m_format;
};
