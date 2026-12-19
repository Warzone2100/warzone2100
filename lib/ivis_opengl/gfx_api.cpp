// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2017-2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/

#include "gfx_api_vk.h"
#include "gfx_api_gl.h"
#include "gfx_api_null.h"
#include "render_graph/pass_resolve.h"
#include "render_graph/compile.h"
#include "shader_catalog.h"
#include "gfx_api_image_compress_priv.h"
#include "gfx_api_image_basis_priv.h"
#include "gfx_api_mipmap_priv.h"
#include "gfx_api_texture_prepare.h"
#include "lib/framework/profiling.h"
#include "lib/framework/physfs_ext.h"
#include <unordered_map>
#include <algorithm>

static gfx_api::backend_type backend = gfx_api::backend_type::opengl_backend;
bool uses_gfx_debug = false;
static gfx_api::context* current_backend_context = nullptr;

namespace gfx_api {
static const char* to_string(gfx_api::backend_type backendType)
{
	switch (backendType)
	{
		case gfx_api::backend_type::null_backend: return "Null backend";
		case gfx_api::backend_type::opengl_backend: return "GL backend";
		case gfx_api::backend_type::vulkan_backend: return "Vulkan backend";
	}
	return "";
}
} // namespace gfx_api

const char* gfx_api::to_string(gfx_api::data_buffer_transport transport)
{
	switch (transport)
	{
		case gfx_api::data_buffer_transport::uniform_block: return "uniform block";
		case gfx_api::data_buffer_transport::texel_buffer: return "texel buffer";
		case gfx_api::data_buffer_transport::storage_buffer: return "storage buffer";
	}
	return "";
}

static gfx_api::light_capacity activeCapacity;

const gfx_api::light_capacity& gfx_api::activeLightCapacity()
{
	return activeCapacity;
}

void gfx_api::setActiveLightCapacity(const gfx_api::light_capacity& capacity)
{
	activeCapacity = capacity;
	debug(LOG_3D, "Point light capacity: %zu lights, %zu indexed, %zux%zu buckets", capacity.maxLights, capacity.maxIndexedLights, capacity.bucketDimension, capacity.bucketDimension);
}

bool gfx_api::context::initialize(const gfx_api::backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode swapMode, optional<float> mipLodBias, uint32_t depthMapResolution, gfx_api::backend_type backendType)
{
	if (current_backend_context != nullptr && backend == backendType)
	{
		// ignore re-init for same backendType (for now)
		debug(LOG_ERROR, "Attempt to re-initialize gfx_api::context for the same backend type - ignoring (for now)");
		return true;
	}
	backend = backendType;
	if (current_backend_context)
	{
		debug(LOG_FATAL, "Attempt to reinitialize gfx_api::context for a new backend type once initialized - currently unsupported");
		return false;
	}
	switch (backend)
	{
		case gfx_api::backend_type::null_backend:
			current_backend_context = new null_context(uses_gfx_debug);
			break;
		case gfx_api::backend_type::opengl_backend:
			current_backend_context = new gl_context(uses_gfx_debug);
			break;
		case gfx_api::backend_type::vulkan_backend:
#if defined(WZ_VULKAN_ENABLED)
			current_backend_context = new VkRoot(uses_gfx_debug);
#else
			debug(LOG_FATAL, "Warzone 2100 was not compiled with support for the Vulkan backend.");
			return false;
#endif
			break;
	}
	ASSERT_OR_RETURN(false, current_backend_context != nullptr, "Failed to initialize gfx backend context");
	current_backend_context->setMipLodBias(mipLodBias);
	bool result = gfx_api::context::get()._initialize(impl, antialiasing, swapMode, mipLodBias, depthMapResolution);
	if (!result)
	{
		debug(LOG_INFO, "Failed to initialize gfx_api::context for: %s", to_string(backend));
		current_backend_context->shutdown();
		delete current_backend_context;
		current_backend_context = nullptr;
		return false;
	}

	// The transport is settled once the context is up, and the context is what decides whether the light
	// arrays are still bound by the uniform block size limits.
	{
		gfx_api::light_capacity capacity;
		if (current_backend_context->lightDataTransport() != gfx_api::data_buffer_transport::uniform_block)
		{
			capacity.maxLights = 512;
			capacity.maxIndexedLights = 2048;
			capacity.bucketDimension = max_bucket_dimension;
		}
		gfx_api::setActiveLightCapacity(capacity);
	}

	// Calculate the best available compression formats, and whether they can all be sampled as sRGB
	current_backend_context->initColorTextureFormats();

	return result;
}

gfx_api::context& gfx_api::context::get()
{
	return *current_backend_context;
}

bool gfx_api::context::isInitialized()
{
	return current_backend_context != nullptr;
}

gfx_api::BackendInfoForDisplay gfx_api::getBackendInfoForDisplay()
{
	ASSERT_OR_RETURN(gfx_api::BackendInfoForDisplay(), current_backend_context != nullptr, "Gfx context is not initialized");
	return current_backend_context->getBackendInfoForDisplay();
}

// MARK: - Per-texture compression overrides

#include "lib/framework/file.h"
// Replaced as a whole on reload, never changed in place (a TextureLoadEnvironment holds on to the one it captured)
static std::shared_ptr<const gfx_api::TextureCompressionOverrides> textureCompressionOverrides = std::make_shared<gfx_api::TextureCompressionOverrides>();
static optional<std::string> textureCompressionOverrideFileRealDir;

static inline void processTexCompressOverrideLine(gfx_api::TextureCompressionOverrides& overrides, const std::string& line)
{
	if (line.empty())
	{
		return;
	}
	if (line.front() == '#')
	{
		return; // ignore comment lines
	}
	auto delimeterPos = line.rfind('=');
	if (delimeterPos == std::string::npos)
	{
		// line is missing delimeter
		debug(LOG_WZ, "TexCompressOverride line is incorrectly formatted: %s", line.c_str());
		return;
	}
	if (delimeterPos == 0)
	{
		// line is missing filename
		debug(LOG_WZ, "TexCompressOverride line is incorrectly formatted: %s", line.c_str());
		return;
	}
	if (delimeterPos == line.size() - 1)
	{
		// line is missing parameter after delimeter
		debug(LOG_WZ, "TexCompressOverride line is incorrectly formatted: %s", line.c_str());
		return;
	}

	auto maxLevelStr = line.substr(delimeterPos + 1);
	gfx_api::max_texture_compression_level maxLevel;
	if (maxLevelStr.compare("0") == 0)
	{
		maxLevel = gfx_api::max_texture_compression_level::same_as_source;
	}
	else if (maxLevelStr.compare("1") == 0)
	{
		maxLevel = gfx_api::max_texture_compression_level::highest_quality;
	}
	else
	{
		debug(LOG_WZ, "TexCompressOverride line is incorrectly formatted (unknown value): %s", line.c_str());
		return;
	}

	overrides[line.substr(0, delimeterPos)] = maxLevel;
}

bool gfx_api::loadTextureCompressionOverrides()
{
	const std::string fileName = "texpages/compression_overrides.txt";

	optional<std::string> newRealDirPath;
	if (PHYSFS_exists(fileName.c_str()))
	{
		newRealDirPath = WZ_PHYSFS_getRealDir_String(fileName.c_str());
		if (textureCompressionOverrideFileRealDir.has_value() && newRealDirPath.value() == textureCompressionOverrideFileRealDir.value())
		{
			// no need to reload
			return true;
		}
	}

	// load the latest file
	textureCompressionOverrideFileRealDir = newRealDirPath;
	textureCompressionOverrides = std::make_shared<gfx_api::TextureCompressionOverrides>();

	// [FILE FORMAT]
	// Comments: Line begins with #
	// Each line is:
	// <filename>=<max texture compression quality level>
	// Where <filename> is the path inside the data directory (example: texpages/page-6.png), *case-sensitive*
	// Where <max texture compression quality level> corresponds to the following table:
	//   0: same as source (for loading a PNG: no gpu texture compression, for loading a KTX2: ASTC4x4 or uncompressed)
	//   1: highest quality compressed texture formats only (ASTC4x4, BPTC - for PNGs, this will still currently lead to uncompressed textures in memory)
	// To get the default behavior, which is to use the best texture compression format available on a particular system, omit listing the texture filename at all.
	// (This file is intended only for overriding the default behavior.)
	// NOTE: This is only intended for compatibility with some old manually-created pixel-art texture atlases that are tightly packed, low resolution, and may have "bleed" issues as a result of texture compression.
	// In general, modern texture files with appropriate format, resolution, and padding (if needed between elements) should not need to be listed here, or should be reformatted to avoid it.

	std::vector<char> loadedTexConfigData;
	debug(LOG_WZ, "Loading texture compression config overrides: %s", fileName.c_str());
	if (!loadFileToBufferVector(fileName.c_str(), loadedTexConfigData, false, false))
	{
		debug(LOG_WZ, "No texture compression config override file: %s", fileName.c_str());
		return false;
	}

	// Remove all \r from the string
	loadedTexConfigData.erase(std::remove(loadedTexConfigData.begin(), loadedTexConfigData.end(), '\r'), loadedTexConfigData.end());

	auto it_previous = loadedTexConfigData.begin();
	auto it = std::find(loadedTexConfigData.begin(), loadedTexConfigData.end(), '\n');
	auto it_end = loadedTexConfigData.end();
	std::string tempLine;
	auto overrides = std::make_shared<gfx_api::TextureCompressionOverrides>();
	for (; it != it_end; it = std::find(it, loadedTexConfigData.end(), '\n'))
	{
		tempLine.assign(it_previous, it);
		processTexCompressOverrideLine(*overrides, tempLine);
		it_previous = ++it;
	}
	if (it != loadedTexConfigData.begin())
	{
		tempLine.assign(it_previous, it);
		processTexCompressOverrideLine(*overrides, tempLine);
	}

	debug(LOG_WZ, "Loaded %zu texture compression config overrides", overrides->size());
	textureCompressionOverrides = std::move(overrides);
	return true;
}

optional<gfx_api::max_texture_compression_level> gfx_api::getMaxTextureCompressionLevelOverride(const std::string& filename)
{
	auto it = textureCompressionOverrides->find(filename);
	if (it == textureCompressionOverrides->end())
	{
		return nullopt;
	}
	return it->second;
}

// MARK: - TextureLoadEnvironment

gfx_api::TextureLoadEnvironment gfx_api::TextureLoadEnvironment::capture()
{
	TextureLoadEnvironment env;
	auto& ctx = gfx_api::context::get();
	for (size_t target = 0; target < PIXEL_FORMAT_TARGET_COUNT; ++target)
	{
		for (size_t format = 0; format < PIXEL_FORMAT_COUNT; ++format)
		{
			env.m_sampledImage[target][format] = ctx.textureFormatIsSupported(static_cast<pixel_format_target>(target), static_cast<pixel_format>(format), gfx_api::pixel_format_usage::sampled_image);
		}
	}
	env.m_linearLighting = ctx.linearLightingEnabled();
	env.m_discardsTextureData = ctx.discardsTextureData();
	env.m_compressionOverrides = textureCompressionOverrides;
	return env;
}

bool gfx_api::TextureLoadEnvironment::formatSupported(pixel_format_target target, pixel_format format) const
{
	const size_t targetIdx = static_cast<size_t>(target);
	const size_t formatIdx = static_cast<size_t>(format);
	ASSERT_OR_RETURN(false, targetIdx < PIXEL_FORMAT_TARGET_COUNT && formatIdx < PIXEL_FORMAT_COUNT, "Invalid target (%zu) or format (%zu)", targetIdx, formatIdx);
	return m_sampledImage[targetIdx][formatIdx];
}

optional<gfx_api::pixel_format> gfx_api::TextureLoadEnvironment::forLighting(const color_format_choice& choice) const
{
	return m_linearLighting ? choice.srgb : choice.plain;
}

optional<gfx_api::max_texture_compression_level> gfx_api::TextureLoadEnvironment::compressionOverride(const std::string& filename) const
{
	if (!m_compressionOverrides)
	{
		return nullopt;
	}
	auto it = m_compressionOverrides->find(filename);
	if (it == m_compressionOverrides->end())
	{
		return nullopt;
	}
	return it->second;
}

// MARK: - Image load helpers

#include "png_util.h"

static gfx_api::PreparedTexture failedPreparedTexture(const std::string& filename, gfx_api::texture_type textureType)
{
	gfx_api::PreparedTexture failed;
	failed.filename = filename;
	failed.textureType = textureType;
	return failed;
}

static gfx_api::PreparedTexture placeholderPreparedTexture(const std::string& filename, gfx_api::texture_type textureType, const gfx_api::TexturePlan& plan);

static gfx_api::PreparedTexture prepareTextureFromFile_PNG(const gfx_api::TextureLoadEnvironment& env, const std::string& filename, gfx_api::texture_type textureType, int maxWidth, int maxHeight, bool quiet)
{
	iV_Image loadedUncompressedImage;

	// 1.) Load the PNG into an iV_Image
	bool forceRGB = (textureType == gfx_api::texture_type::game_texture) || (textureType == gfx_api::texture_type::user_interface);
	if (env.preparesPlaceholders())
	{
		// The device never uses the pixels: the header is enough to plan the texture
		PNGImageInfo info;
		if (!iV_loadImageInfo_PNG2(filename.c_str(), info, forceRGB, quiet))
		{
			return failedPreparedTexture(filename, textureType);
		}
		const gfx_api::TexturePlan plan = gfx_api::planTextureFromUncompressedImage(env, info.width, info.height, info.channels, textureType, filename, maxWidth, maxHeight);
		if (plan.valid())
		{
			return placeholderPreparedTexture(filename, textureType, plan);
		}
		// Otherwise, prepare it for real: it fails the same way it would with any device
	}
	if (!iV_loadImage_PNG2(filename.c_str(), loadedUncompressedImage, forceRGB, quiet))
	{
		// Failed to load the image
		return failedPreparedTexture(filename, textureType);
	}
	if (gfx_api::checkTexturePlans())
	{
		PNGImageInfo info;
		ASSERT(iV_loadImageInfo_PNG2(filename.c_str(), info, forceRGB, quiet) && info.width == loadedUncompressedImage.width() && info.height == loadedUncompressedImage.height() && info.channels == loadedUncompressedImage.channels(),
			   "PNG header (%u x %u, %u channels) does not match the decoded image (%u x %u, %u channels): %s", info.width, info.height, info.channels, loadedUncompressedImage.width(), loadedUncompressedImage.height(), loadedUncompressedImage.channels(), filename.c_str());
	}

	return gfx_api::prepareTextureFromUncompressedImage(env, std::move(loadedUncompressedImage), textureType, filename, maxWidth, maxHeight);
}

#if defined(BASIS_ENABLED)
const WzString wz_png_extension = WzString(".png");
#endif

WzString gfx_api::imageLoadFilenameFromInputFilename(const WzString& filename)
{
#if defined(BASIS_ENABLED)
	// For backwards-compatibility support, filenames that end in ".png" are used as "keys" and we first check for a .ktx2 file with the same filename
	if (filename.endsWith(wz_png_extension))
	{
		// First, check if the .png file exists
		// (.png files take precedence, so that existing mods work - and only have to include png files)
		if (PHYSFS_exists(filename))
		{
			return filename;
		}

		// Check for presence of .ktx2 file
		WzString ktx2Filename = filename.substr(0, filename.size() - wz_png_extension.length());
		ktx2Filename.append(".ktx2");
		if (PHYSFS_exists(ktx2Filename))
		{
			return ktx2Filename;
		}
		// Fall-back to the .png file (which presumably doesn't exist because of the first check above, but this will cause it to be named as such in the later error message)
	}
#endif
	return filename;
}

bool gfx_api::checkImageFilesWouldLoadFromSameParentMountPath(const std::vector<WzString>& filenames, bool ignoreNotFound)
{
	if (filenames.empty()) { return false; }
	if (filenames.size() == 1) { return true; }
	auto imageLoadFilename1 = imageLoadFilenameFromInputFilename(filenames.front());
	optional<std::string> realDir1;
	if (PHYSFS_exists(imageLoadFilename1.toUtf8().c_str()))
	{
		realDir1 = WZ_PHYSFS_getRealDir_String(imageLoadFilename1.toUtf8().c_str());
	}

	for (size_t i = 1; i < filenames.size(); ++i)
	{
		auto imageLoadFilename_other = imageLoadFilenameFromInputFilename(filenames[i]);
		if (!PHYSFS_exists(imageLoadFilename_other.toUtf8().c_str()))
		{
			if (!realDir1.has_value() || ignoreNotFound)
			{
				continue;
			}
			return false;
		}
		auto realDir_other = WZ_PHYSFS_getRealDir_String(imageLoadFilename_other.toUtf8().c_str());
		if (realDir_other != realDir1)
		{
			return false;
		}
	}
	return true;
}

// MARK: - High-level texture loading

// Load a texture from a file
// (which loads straight to a texture based on the appropriate texture_type, handling mip_maps, compression, etc)
gfx_api::PreparedTexture gfx_api::prepareTextureFromFile(const TextureLoadEnvironment& env, const std::string& filename, texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/, bool quiet /*= false*/)
{
	WZ_PROFILE_SCOPE(prepareTextureFromFile);
	auto imageLoadFilename = imageLoadFilenameFromInputFilename(WzString::fromUtf8(filename));

#if defined(BASIS_ENABLED)
	if (imageLoadFilename.endsWith(".ktx2"))
	{
		return gfx_api::prepareTextureFromFile_KTX2(env, imageLoadFilename.toUtf8(), textureType, maxWidth, maxHeight);
	}
	else
#endif
	if (imageLoadFilename.endsWith(".png"))
	{
		return prepareTextureFromFile_PNG(env, imageLoadFilename.toUtf8(), textureType, maxWidth, maxHeight, quiet);
	}
	else
	{
		debug(LOG_ERROR, "Unable to load image file: %s", filename.c_str());
		return failedPreparedTexture(filename, textureType);
	}
}

gfx_api::texture* gfx_api::context::loadTextureFromFile(const char *filename, gfx_api::texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/, bool quiet /*= false*/)
{
	return createTextureFromPrepared(prepareTextureFromFile(TextureLoadEnvironment::capture(), filename, textureType, maxWidth, maxHeight, quiet));
}

static inline bool uncompressedPNGImageConvertChannels(const gfx_api::TextureLoadEnvironment& env, iV_Image& image, gfx_api::pixel_format_target target, gfx_api::texture_type textureType, const std::string& filename)
{
	// 1.) Convert to expected # of channels based on textureType
	switch (textureType)
	{
		case gfx_api::texture_type::specular_map:
		{
			bool result = image.convert_to_luma();
			ASSERT_OR_RETURN(false, result, "(%s): Failed to convert specular map", filename.c_str());
			break;
		}
		case gfx_api::texture_type::alpha_mask:
		{
			if (image.channels() > 1)
			{
				ASSERT_OR_RETURN(false, image.channels() == 4, "(%s): Alpha mask does not have 1 or 4 channels, as expected", filename.c_str());
				bool result = image.convert_to_single_channel(3); // extract alpha channel
				ASSERT_OR_RETURN(false, result, "(%s): Failed extract alpha channel", filename.c_str());
			}
			break;
		}
		case gfx_api::texture_type::height_map:
		{
			if (image.channels() > 1)
			{
				bool result = image.convert_to_single_channel(0); // extract first channel
				ASSERT_OR_RETURN(false, result, "(%s): Failed to extract first channel", filename.c_str());
			}
			break;
		}
		case gfx_api::texture_type::normal_map:
		{
			if (image.channels() > 3)
			{
				if (env.formatSupported(target, gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8))
				{
					image.convert_channels({0,1,2}); // convert to RGB (which is supported)
				}
			}
		}
		default:
			break;
	}

	return true;
}

static bool checkFormatVersusMaxCompressionLevel_FromUncompressed(optional<gfx_api::max_texture_compression_level> maxLevel, gfx_api::pixel_format desiredFormat)
{
	if (maxLevel.has_value())
	{
		switch (maxLevel.value())
		{
			case gfx_api::max_texture_compression_level::same_as_source:
				return gfx_api::is_uncompressed_format(desiredFormat);
			case gfx_api::max_texture_compression_level::highest_quality:
				return gfx_api::is_uncompressed_format(desiredFormat) || desiredFormat == gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM || desiredFormat == gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM;
		}
	}

	return true;
}

// MARK: - Texture plans

bool gfx_api::checkTexturePlans()
{
	static const bool enabled = []() {
		const char* value = getenv("WZ_CHECK_TEXTURE_PLANS");
		return value != nullptr && strcmp(value, "0") != 0;
	}();
	return enabled;
}

bool gfx_api::TextureLoadEnvironment::preparesPlaceholders() const
{
	return m_discardsTextureData && !checkTexturePlans();
}

bool gfx_api::sameLevelShapes(const std::vector<std::unique_ptr<iV_BaseImage>>& a, const std::vector<std::unique_ptr<iV_BaseImage>>& b)
{
	if (a.size() != b.size())
	{
		return false;
	}
	for (size_t i = 0; i < a.size(); ++i)
	{
		if (a[i]->width() != b[i]->width() || a[i]->height() != b[i]->height() || !format_bytes_compatible(a[i]->pixel_format(), b[i]->pixel_format()))
		{
			return false;
		}
	}
	return true;
}

optional<unsigned int> gfx_api::plannedChannelsForTextureType(const TextureLoadEnvironment& env, pixel_format_target target, texture_type textureType, unsigned int channels)
{
	// As uncompressedPNGImageConvertChannels()
	switch (textureType)
	{
		case texture_type::specular_map:
			return (channels >= 1 && channels <= 4) ? optional<unsigned int>(1) : nullopt; // luma
		case texture_type::alpha_mask:
			if (channels > 1 && channels != 4)
			{
				return nullopt;
			}
			return 1u;
		case texture_type::height_map:
			return 1u;
		case texture_type::normal_map:
			if (channels > 3 && env.formatSupported(target, pixel_format::FORMAT_RGB8_UNORM_PACK8))
			{
				return 3u;
			}
			return channels;
		default:
			return channels;
	}
}

gfx_api::TextureLevelSize gfx_api::plannedScaledSize(unsigned int width, unsigned int height, int maxWidth, int maxHeight)
{
	// As iV_Image::scale_image_max_size()
	if ((maxWidth <= 0 || width <= static_cast<unsigned int>(maxWidth)) && (maxHeight <= 0 || height <= static_cast<unsigned int>(maxHeight)))
	{
		return {width, height};
	}
	double widthRatio = (double)maxWidth / (double)width;
	double heightRatio = (double)maxHeight / (double)height;
	double scalingRatio = (maxWidth > 0 && maxHeight > 0) ? std::min<double>(widthRatio, heightRatio) : ((maxWidth > 0) ? widthRatio : heightRatio);
	return {static_cast<unsigned int>(static_cast<int>(width * scalingRatio)), static_cast<unsigned int>(static_cast<int>(height * scalingRatio))};
}

size_t gfx_api::plannedMipLevelCount(unsigned int width, unsigned int height, texture_type textureType)
{
	// As calcMipmapLevelsForUncompressedImage()
	if (textureType == texture_type::user_interface)
	{
		return 1;
	}
	return 1 + static_cast<size_t>(floor(log2(std::max(width, height))));
}

std::vector<gfx_api::TextureLevelSize> gfx_api::plannedMipLevels(unsigned int width, unsigned int height, size_t levelCount)
{
	// As generateMipMapsFromUncompressedImage(): each level half the last, at least 1
	std::vector<TextureLevelSize> levels;
	levels.reserve(levelCount);
	TextureLevelSize size{width, height};
	for (size_t i = 0; i < levelCount; ++i)
	{
		levels.push_back(size);
		size = {std::max<unsigned int>(1, size.width >> 1), std::max<unsigned int>(1, size.height >> 1)};
	}
	return levels;
}

std::vector<std::unique_ptr<iV_BaseImage>> gfx_api::placeholderLevels(const std::vector<TextureLevelSize>& levels, pixel_format format)
{
	std::vector<std::unique_ptr<iV_BaseImage>> result;
	result.reserve(levels.size());
	for (const auto& level : levels)
	{
		result.push_back(std::make_unique<iV_PlaceholderImage>(level.width, level.height, format));
	}
	return result;
}

gfx_api::TexturePlan gfx_api::planTextureFromUncompressedImage(const TextureLoadEnvironment& env, unsigned int width, unsigned int height, unsigned int channels, texture_type textureType, const std::string& filename, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	// The decisions of prepareTextureFromUncompressedImage(), step by step
	TexturePlan plan;
	auto convertedChannels = plannedChannelsForTextureType(env, pixel_format_target::texture_2d, textureType, channels);
	if (!convertedChannels.has_value() || width == 0 || height == 0)
	{
		return plan;
	}
	const TextureLevelSize size = plannedScaledSize(width, height, maxWidth, maxHeight);
	if (size.width == 0 || size.height == 0)
	{
		return plan;
	}
	const size_t levelCount = plannedMipLevelCount(size.width, size.height, textureType);
	auto supportedChannels = closestSupportedUncompressedImageFormatChannels(env, pixel_format_target::texture_2d, convertedChannels.value());
	if (!supportedChannels.has_value())
	{
		return plan;
	}
	const pixel_format imageFormat = iV_Image::pixel_format_for_channels(std::max(convertedChannels.value(), supportedChannels.value()));
	pixel_format uploadFormat = imageFormat;
	if (textureType == texture_type::game_texture)
	{
		uploadFormat = colorTextureFormat(env, pixel_format_target::texture_2d, uploadFormat);
	}
	auto bestAvailableCompressedFormat = bestRealTimeCompressionFormatForImage(env, pixel_format_target::texture_2d, imageFormat, size.width, size.height, textureType);
	if (bestAvailableCompressedFormat.has_value() && bestAvailableCompressedFormat.value() != pixel_format::invalid
		&& checkFormatVersusMaxCompressionLevel_FromUncompressed(env.compressionOverride(filename), bestAvailableCompressedFormat.value()))
	{
		uploadFormat = bestAvailableCompressedFormat.value();
	}
	plan.uploadFormat = uploadFormat;
	plan.levels = plannedMipLevels(size.width, size.height, levelCount);
	return plan;
}

// Asserts that preparing gave what the plan said (the plan is what a device that discards texture data gets)
static bool preparedMatchesPlan(const gfx_api::PreparedTexture& prepared, const gfx_api::TexturePlan& plan)
{
	if (prepared.uploadFormat != plan.uploadFormat || prepared.levels.size() != plan.levels.size())
	{
		return false;
	}
	for (size_t i = 0; i < plan.levels.size(); ++i)
	{
		if (prepared.levels[i]->width() != plan.levels[i].width || prepared.levels[i]->height() != plan.levels[i].height)
		{
			return false;
		}
	}
	return true;
}

static gfx_api::PreparedTexture placeholderPreparedTexture(const std::string& filename, gfx_api::texture_type textureType, const gfx_api::TexturePlan& plan)
{
	gfx_api::PreparedTexture prepared;
	prepared.filename = filename;
	prepared.textureType = textureType;
	prepared.uploadFormat = plan.uploadFormat;
	prepared.levels = gfx_api::placeholderLevels(plan.levels, plan.uploadFormat);
	prepared.placeholder = true;
	return prepared;
}

// Takes an iv_Image and texture_type and loads a texture as appropriate / possible
gfx_api::PreparedTexture gfx_api::prepareTextureFromUncompressedImage(const TextureLoadEnvironment& env, iV_Image&& image, texture_type textureType, const std::string& filename, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	PreparedTexture prepared = failedPreparedTexture(filename, textureType);

	const TexturePlan plan = planTextureFromUncompressedImage(env, image.width(), image.height(), image.channels(), textureType, filename, maxWidth, maxHeight);
	if (env.preparesPlaceholders() && plan.valid())
	{
		// The device never uses the pixels: skip converting, scaling, mipmapping and compressing them
		return placeholderPreparedTexture(filename, textureType, plan);
	}

	// 1.) Convert to expected # of channels based on textureType
	if (!uncompressedPNGImageConvertChannels(env, image, gfx_api::pixel_format_target::texture_2d, textureType, filename))
	{
		return prepared;
	}

	// 2.) If maxWidth / maxHeight exceed current image dimensions, resize()
	bool imgScaleResult = image.scale_image_max_size(maxWidth, maxHeight);
	ASSERT_OR_RETURN(prepared, imgScaleResult, "Failed to scale image to max size (%d x %d): %s", maxWidth, maxHeight, filename.c_str());

	// 3.) Determine mipmap levels (if needed / desired, based on textureType)
	size_t mipmap_levels = calcMipmapLevelsForUncompressedImage(image, textureType);

	// 4.) Extend channels, if needed, to a supported uncompressed format
	auto channels = image.channels();
	// Verify that the gfx backend supports this format
	auto closestSupportedChannels = closestSupportedUncompressedImageFormatChannels(env, gfx_api::pixel_format_target::texture_2d, channels);
	ASSERT_OR_RETURN(prepared, closestSupportedChannels.has_value(), "Exhausted all possible uncompressed formats??");
	for (auto i = image.channels(); i < closestSupportedChannels; ++i)
	{
		bool expandResult = image.expand_channels_towards_rgba();
		ASSERT_OR_RETURN(prepared, expandResult, "Failed to expand channels: %s", filename.c_str());
	}

	auto uploadFormat = image.pixel_format();
	if (textureType == gfx_api::texture_type::game_texture)
	{
		uploadFormat = gfx_api::colorTextureFormat(env, gfx_api::pixel_format_target::texture_2d, uploadFormat);
	}
	auto bestAvailableCompressedFormat = gfx_api::bestRealTimeCompressionFormatForImage(env, gfx_api::pixel_format_target::texture_2d, image, textureType);
	if (bestAvailableCompressedFormat.has_value() && bestAvailableCompressedFormat.value() != gfx_api::pixel_format::invalid)
	{
		if (checkFormatVersusMaxCompressionLevel_FromUncompressed(env.compressionOverride(filename), bestAvailableCompressedFormat.value()))
		{
			uploadFormat = bestAvailableCompressedFormat.value();
		}
		else
		{
			debug(LOG_WZ, "Texture compression override prevented compressing to %s for file: %s", format_to_str(bestAvailableCompressedFormat.value()), filename.c_str());
		}
	}

	// 5.) Generate the mipmaps (if needed), and compress every level if the upload format is compressed (run-time compression)
	auto mipmaps = generateMipMapsFromUncompressedImage(image, mipmap_levels, textureType);
	std::vector<std::unique_ptr<iV_BaseImage>> levels;
	levels.reserve(mipmap_levels);
	auto addLevel = [&](std::unique_ptr<iV_Image> level) -> bool {
		if (gfx_api::format_bytes_compatible(level->pixel_format(), uploadFormat))
		{
			levels.push_back(std::move(level));
			return true;
		}
		auto compressedImage = gfx_api::compressImage(*level, uploadFormat);
		ASSERT_OR_RETURN(false, compressedImage != nullptr, "Failed to compress image to format: %zu", static_cast<size_t>(uploadFormat));
		levels.push_back(std::move(compressedImage));
		return true;
	};
	if (!addLevel(std::make_unique<iV_Image>(std::move(image))))
	{
		return prepared;
	}
	for (auto& mipmap : mipmaps)
	{
		if (!addLevel(std::move(mipmap)))
		{
			return prepared;
		}
	}

	prepared.uploadFormat = uploadFormat;
	prepared.levels = std::move(levels);
	ASSERT(preparedMatchesPlan(prepared, plan), "Texture plan for %s does not match what preparing gave (%s, %zu levels; planned %s, %zu levels)", filename.c_str(), format_to_str(prepared.uploadFormat), prepared.levels.size(), format_to_str(plan.uploadFormat), plan.levels.size());
	return prepared;
}

gfx_api::texture* gfx_api::createTextureFromPrepared(PreparedTexture&& prepared)
{
	if (!prepared.valid())
	{
		return nullptr;
	}
	WZ_PROFILE_SCOPE(createTextureFromPrepared);

	ASSERT_OR_RETURN(nullptr, !prepared.placeholder || gfx_api::context::get().discardsTextureData(), "Placeholder texture for a device that uses texture data: %s", prepared.filename.c_str());
	if (prepared.textureType == gfx_api::texture_type::game_texture)
	{
		gfx_api::noteColorTextureFormat(prepared.uploadFormat, prepared.filename);
	}

	// Create a new compatible gpu texture object
	const iV_BaseImage& topLevel = *prepared.levels.front();
	std::unique_ptr<gfx_api::texture> pTexture = std::unique_ptr<gfx_api::texture>(gfx_api::context::get().create_texture(prepared.levels.size(), topLevel.width(), topLevel.height(), prepared.uploadFormat, prepared.filename));
	ASSERT_OR_RETURN(nullptr, pTexture != nullptr, "Failed to create texture: %s", prepared.filename.c_str());

	// Upload the levels
	for (size_t i = 0; i < prepared.levels.size(); ++i)
	{
		bool uploadResult = pTexture->upload(i, *prepared.levels[i]);
		ASSERT_OR_RETURN(nullptr, uploadResult, "Failed to upload buffer to image");
	}

	return pTexture.release();
}

gfx_api::texture* gfx_api::context::loadTextureFromUncompressedImage(iV_Image&& image, gfx_api::texture_type textureType, const std::string& filename, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	return createTextureFromPrepared(prepareTextureFromUncompressedImage(TextureLoadEnvironment::capture(), std::move(image), textureType, filename, maxWidth, maxHeight));
}

std::unique_ptr<iV_Image> gfx_api::loadUncompressedImageFromFile(const TextureLoadEnvironment& env, const char *filename, gfx_api::pixel_format_target target, gfx_api::texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/, bool forceRGBA8 /*= false*/)
{
	auto imageLoadFilename = imageLoadFilenameFromInputFilename(filename);
	std::unique_ptr<iV_Image> loadedUncompressedImage;

#if defined(BASIS_ENABLED)
	if (imageLoadFilename.endsWith(".ktx2"))
	{
		loadedUncompressedImage = gfx_api::loadUncompressedImageFromFile_KTX2(env, imageLoadFilename.toUtf8(), textureType, target, maxWidth, maxHeight);
		if (!loadedUncompressedImage)
		{
			// Failed to load the image
			return nullptr;
		}
		if (forceRGBA8)
		{
			loadedUncompressedImage->convert_to_rgba();
		}
	}
	else
#endif
	if (imageLoadFilename.endsWith(".png"))
	{
		// Load the PNG into an iV_Image
		loadedUncompressedImage = std::unique_ptr<iV_Image>(new iV_Image());
		if (!iV_loadImage_PNG2(imageLoadFilename.toUtf8().c_str(), *loadedUncompressedImage, forceRGBA8))
		{
			// Failed to load the image
			return nullptr;
		}
		// Convert to expected # of channels based on textureType (if forceRGBA8 is not set)
		if (!forceRGBA8 && !uncompressedPNGImageConvertChannels(env, *loadedUncompressedImage, target, textureType, imageLoadFilename.toUtf8()))
		{
			return nullptr;
		}
		// If maxWidth / maxHeight exceed current image dimensions, resize()
		loadedUncompressedImage->scale_image_max_size(maxWidth, maxHeight);
	}
	else
	{
		debug(LOG_ERROR, "Unable to load image file: %s", filename);
		return nullptr;
	}

	return loadedUncompressedImage;
}

std::unique_ptr<iV_Image> gfx_api::loadUncompressedImageFromFile(const char *filename, gfx_api::pixel_format_target target, gfx_api::texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/, bool forceRGBA8 /*= false*/)
{
	return loadUncompressedImageFromFile(TextureLoadEnvironment::capture(), filename, target, textureType, maxWidth, maxHeight, forceRGBA8);
}

// MARK: - texture

optional<unsigned int> gfx_api::closestSupportedUncompressedImageFormatChannels(const TextureLoadEnvironment& env, pixel_format_target target, unsigned int channels)
{
	auto format = iV_Image::pixel_format_for_channels(channels);

	// Verify that the gfx backend supports this format
	while (!env.formatSupported(target, format))
	{
		ASSERT_OR_RETURN(nullopt, channels < 4, "Exhausted all possible uncompressed formats??");
		channels += 1;
		format = iV_Image::pixel_format_for_channels(channels);
	}

	return channels;
}

optional<unsigned int> gfx_api::context::getClosestSupportedUncompressedImageFormatChannels(pixel_format_target target, unsigned int channels)
{
	return closestSupportedUncompressedImageFormatChannels(TextureLoadEnvironment::capture(), target, channels);
}

optional<gfx_api::pixel_format> gfx_api::color_format_choice::forCurrentLighting() const
{
	return gfx_api::context::get().linearLightingEnabled() ? srgb : plain;
}

bool gfx_api::srgbColorTextureFormatsComplete()
{
	for (size_t target_idx = 0; target_idx < gfx_api::PIXEL_FORMAT_TARGET_COUNT; target_idx++)
	{
		const auto target = static_cast<gfx_api::pixel_format_target>(target_idx);
		// Any color texture can fall back to uncompressed, so RGBA8 and RGB8 need sRGB versions.
		// A device without RGB8 loads RGB images as RGBA8, so RGB8_SRGB is only needed if RGB8 is supported.
		for (auto format : { gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8 })
		{
			if (gfx_api::context::get().textureFormatIsSupported(target, format, gfx_api::pixel_format_usage::sampled_image)
				&& !gfx_api::context::get().textureFormatIsSupported(target, gfx_api::srgb_format_for(format), gfx_api::pixel_format_usage::sampled_image))
			{
				return false;
			}
		}
	}
	if (!gfx_api::realTimeCompressionSrgbComplete())
	{
		return false;
	}
#if defined(BASIS_ENABLED)
	if (!gfx_api::basisTranscodeSrgbComplete())
	{
		return false;
	}
#endif
	return true;
}

void gfx_api::noteColorTextureFormat(gfx_api::pixel_format format, const std::string& filename)
{
	static bool reported = false;
	if (reported || !gfx_api::context::get().linearLightingEnabled() || gfx_api::is_srgb_format(format))
	{
		return;
	}
	reported = true;
	debug(LOG_ERROR, "Color texture %s loads as %s, which the sampler does not decode, so it will read too dark under linear lighting",
		filename.c_str(), gfx_api::format_to_str(format));
}

void gfx_api::context::initColorTextureFormats()
{
	gfx_api::initBestRealTimeCompressionFormats();
#if defined(BASIS_ENABLED)
	gfx_api::initBasisTranscoder();
#endif
	_srgbColorFormatsComplete = gfx_api::srgbColorTextureFormatsComplete();
}

void gfx_api::context::updateFloatSceneColorInUse(bool inUse)
{
	if (_hdrSceneEnabled && !inUse && !_loggedNoFloatSceneColor)
	{
		_loggedNoFloatSceneColor = true;
		debug(LOG_INFO, "HDR scene rendering is off: no floating point scene color at these settings");
	}
	else if (inUse)
	{
		_loggedNoFloatSceneColor = false;
	}
	_floatSceneColorInUse = inUse;
}

bool gfx_api::context::setLinearLightingEnabled(bool enabled)
{
	if (enabled == _linearLightingEnabled)
	{
		return true;
	}
	_linearLightingEnabled = enabled;
	if (enabled && !linearLightingEnabled())
	{
		debug(LOG_INFO, "Linear lighting is off: %s",
			(!hdrSceneInEffect()) ? "HDR scene rendering is not in effect" : "the color texture formats here are not all available in sRGB");
	}
	return true;
}

gfx_api::pixel_format gfx_api::colorTextureFormat(const TextureLoadEnvironment& env, gfx_api::pixel_format_target target, gfx_api::pixel_format format)
{
	if (!env.linearLighting())
	{
		return format;
	}
	const gfx_api::pixel_format srgb = gfx_api::srgb_format_for(format);
	if (srgb == gfx_api::pixel_format::invalid
		|| !env.formatSupported(target, srgb))
	{
		return format;
	}
	return srgb;
}

gfx_api::pixel_format gfx_api::colorTextureFormat(gfx_api::pixel_format_target target, gfx_api::pixel_format format)
{
	return colorTextureFormat(TextureLoadEnvironment::capture(), target, format);
}

// Determine the best available uncompressed image format for the current system (+ textureType)
gfx_api::pixel_format gfx_api::bestUncompressedPixelFormat(const TextureLoadEnvironment& env, gfx_api::pixel_format_target target, gfx_api::texture_type textureType)
{
	switch (textureType)
	{
		case gfx_api::texture_type::user_interface:
			// The UI draws straight to the swapchain, past the tonemap, so it stays gamma encoded
			return gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
		case gfx_api::texture_type::game_texture: // a RGB / RGBA texture, possibly stored in a compressed format
			// Since we don't have an image, to check whether it's actually RGB (no alpha), we have to err on the side of RGBA
			return gfx_api::colorTextureFormat(env, target, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8);
		case gfx_api::texture_type::specular_map:
		case gfx_api::texture_type::alpha_mask:	// a single-channel texture, containing the alpha values
		case gfx_api::texture_type::height_map:
			return gfx_api::pixel_format::FORMAT_R8_UNORM;
		case gfx_api::texture_type::normal_map:
			// *MUST* check if 3-channel is supported (not guaranteed on all systems)
			if (env.formatSupported(target, gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8))
			{
				return gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8;
			}
			else
			{
				return gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
			}
		default:
			break;
	}

	return gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
}

gfx_api::pixel_format gfx_api::context::bestUncompressedPixelFormat(gfx_api::pixel_format_target target, gfx_api::texture_type textureType)
{
	return gfx_api::bestUncompressedPixelFormat(TextureLoadEnvironment::capture(), target, textureType);
}

gfx_api::texture* gfx_api::context::createTextureForCompatibleImageUploads(const size_t& mipmap_count, const iV_Image& bitmap, const std::string& filename)
{
	// Get the channels of this iV_Image
	auto channels = bitmap.channels();
	// Verify that the gfx backend supports this format
	auto closestSupportedChannels = getClosestSupportedUncompressedImageFormatChannels(gfx_api::pixel_format_target::texture_2d, channels);
	ASSERT_OR_RETURN(nullptr, closestSupportedChannels.has_value(), "Exhausted all possible uncompressed formats??");

	auto target_pixel_format = iV_Image::pixel_format_for_channels(closestSupportedChannels.value());

	gfx_api::texture* pTexture = gfx_api::context::get().create_texture(1, bitmap.width(), bitmap.height(), target_pixel_format, filename);
	return pTexture;
}

const char* gfx_api::format_to_str(gfx_api::pixel_format format)
{
	switch (format)
	{
		// UNCOMPRESSED FORMATS
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8: return "RGBA8_UNORM";
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8: return "BGRA8_UNORM";
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8: return "RGB8_UNORM";
		case gfx_api::pixel_format::FORMAT_RG8_UNORM: return "RG8_UNORM";
		case gfx_api::pixel_format::FORMAT_R8_UNORM: return "R8_UNORM";
		case gfx_api::pixel_format::FORMAT_R16_UNORM: return "R16_UNORM";
		case gfx_api::pixel_format::FORMAT_RG16_UNORM: return "RG16_UNORM";
		case gfx_api::pixel_format::FORMAT_D24_UNORM_S8: return "D24_UNORM_S8";
		case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32: return "A2B10G10R10_UNORM_PACK32";
		case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT: return "R16G16B16A16_SFLOAT";
		case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32: return "B10G11R11_UFLOAT_PACK32";
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8: return "RGBA8_SRGB_PACK8";
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8: return "RGB8_SRGB_PACK8";
		case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB: return "RGB_BC1_SRGB";
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB: return "RGBA_BC2_SRGB";
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB: return "RGBA_BC3_SRGB";
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB: return "RGBA_BPTC_SRGB";
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB: return "RGB8_ETC2_SRGB";
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB: return "RGBA8_ETC2_EAC_SRGB";
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB: return "ASTC_4x4_SRGB";
		case gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT: return "D32_SFLOAT_S8_UINT";
		case gfx_api::pixel_format::FORMAT_D32_SFLOAT: return "D32_SFLOAT";
		// COMPRESSED FORMAT
		case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM: return "RGB_BC1_UNORM";
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM: return "RGBA_BC2_UNORM";
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM: return "RGBA_BC3_UNORM";
		case gfx_api::pixel_format::FORMAT_R_BC4_UNORM: return "R_BC4_UNORM";
		case gfx_api::pixel_format::FORMAT_RG_BC5_UNORM: return "RG_BC5_UNORM";
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM: return "RGBA_BPTC_UNORM";
		case gfx_api::pixel_format::FORMAT_RGB8_ETC1: return "RGB8_ETC1";
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2: return "RGB8_ETC2";
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC: return "RGBA8_ETC2_EAC";
		case gfx_api::pixel_format::FORMAT_R11_EAC: return "R11_EAC";
		case gfx_api::pixel_format::FORMAT_RG11_EAC: return "RG11_EAC";
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM: return "ASTC_4x4_UNORM";
		default:
			debug(LOG_ERROR, "Unrecognised pixel format: %zu", static_cast<size_t>(format));
			return "";
	}
	return ""; // silence warning
}

unsigned int gfx_api::format_channels(gfx_api::pixel_format format)
{
	switch (format)
	{
		case gfx_api::pixel_format::invalid:
			return 1; // just return 1 for now...
		// UNCOMPRESSED FORMATS
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
			return 4;
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
			return 3;
		case gfx_api::pixel_format::FORMAT_RG8_UNORM:
			return 2;
		case gfx_api::pixel_format::FORMAT_R8_UNORM:
			return 1;
		case gfx_api::pixel_format::FORMAT_R16_UNORM:
			return 1;
		case gfx_api::pixel_format::FORMAT_RG16_UNORM:
			return 2;
		case gfx_api::pixel_format::FORMAT_D24_UNORM_S8:
		case gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT:
		case gfx_api::pixel_format::FORMAT_D32_SFLOAT:
			return 0;
		case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
		case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT:
			return 4;
		case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
			return 3;
		// COMPRESSED FORMAT
		case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM:
		case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB:
			return 3;
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB:
			return 4;
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB:
			return 4;
		case gfx_api::pixel_format::FORMAT_R_BC4_UNORM:
			return 1;
		case gfx_api::pixel_format::FORMAT_RG_BC5_UNORM:
			return 2;
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB:
			return 4;
		case gfx_api::pixel_format::FORMAT_RGB8_ETC1:
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2:
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB:
			return 3;
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC:
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB:
			return 4;
		case gfx_api::pixel_format::FORMAT_R11_EAC:
			return 1;
		case gfx_api::pixel_format::FORMAT_RG11_EAC:
			return 2;
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM:
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB:
			return 4; // just return 4 for now...
	}

	return 1; // silence warning
}

template <size_t blockWidth, size_t blockHeight>
static inline size_t calculate_astc_size(size_t width, size_t height)
{
	return ((width + blockWidth - 1) / blockWidth) * ((height + blockHeight - 1) / blockHeight) * 16;
}

size_t gfx_api::format_memory_size(gfx_api::pixel_format format, size_t width, size_t height)
{
	switch (format)
	{
		case gfx_api::pixel_format::invalid:
			return 0;
		// [UNCOMPRESSED FORMATS]
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
			return width * height * 4;
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
			return width * height * 3;
		case gfx_api::pixel_format::FORMAT_RG8_UNORM:
			return width * height * 2;
		case gfx_api::pixel_format::FORMAT_R8_UNORM:
			return width * height;
		case gfx_api::pixel_format::FORMAT_R16_UNORM:
			return width * height * 2;
		case gfx_api::pixel_format::FORMAT_RG16_UNORM:
			return width * height * 4;
		case gfx_api::pixel_format::FORMAT_D24_UNORM_S8:
			return width * height * 4;
		case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
		case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
			return width * height * 4;
		case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT:
			return width * height * 8;
		case gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT:
			// Vulkan packs D32F+S8 as 64-bit texels (32-bit depth + 8-bit stencil + padding).
			return width * height * 8;
		case gfx_api::pixel_format::FORMAT_D32_SFLOAT:
			return width * height * 4;
		// [COMPRESSED FORMATS]
		// BC / DXT formats
		// 4x4 blocks, each block having a certain number of bytes
		case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM:
		case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB:
			return ((width + 3) / 4) * ((height + 3) / 4) * 8;
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB:
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB:
			return ((width + 3) / 4) * ((height + 3) / 4) * 16;
		case gfx_api::pixel_format::FORMAT_R_BC4_UNORM:
			return ((width + 3) / 4) * ((height + 3) / 4) * 8;
		case gfx_api::pixel_format::FORMAT_RG_BC5_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB:
			return ((width + 3) / 4) * ((height + 3) / 4) * 16;
		// ETC
		// Size calculations from: https://www.khronos.org/registry/OpenGL-Refpages/es3.0/html/glCompressedTexImage2D.xhtml
		case gfx_api::pixel_format::FORMAT_RGB8_ETC1:
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2:
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB:
			return ((width + 3) / 4) * ((height + 3) / 4) * 8;
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC:
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB:
			return ((width + 3) / 4) * ((height + 3) / 4) * 16;
		case gfx_api::pixel_format::FORMAT_R11_EAC:
			return ((width + 3) / 4) * ((height + 3) / 4) * 8;
		case gfx_api::pixel_format::FORMAT_RG11_EAC:
			return ((width + 3) / 4) * ((height + 3) / 4) * 16;
		// ASTC
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM:
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB:
			return calculate_astc_size<4, 4>(width, height);

		// no default case to ensure compiler error if more formats are added
	}
	return 0; // silence warning
}

// texture arrays

// used to load basis mip levels (already encoded in the desired target format) into a texture array
bool gfx_api::context::loadTextureArrayLayerFromBaseImages(gfx_api::texture_array& array, size_t layer, const std::vector<std::unique_ptr<iV_BaseImage>>& images, const std::string& filename, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	for (size_t level = 0; level < images.size(); ++level)
	{
		const iV_BaseImage* pMipLevelImage = images[level].get();
		ASSERT_OR_RETURN(false, pMipLevelImage != nullptr, "Null image for level: %zu", level);
		bool uploadSuccess = array.upload_layer(layer, level, *pMipLevelImage);
		ASSERT_OR_RETURN(false, uploadSuccess, "Failed to upload image for level: %zu", level);
	}

	return true;
}

std::pair<uint32_t, uint32_t> gfx_api::context::getSceneRenderTargetDimensions()
{
	std::pair<uint32_t, uint32_t> targetDims = {0, 0};
	abstract_texture* sceneColor = getPipelineSurface(PipelineSurfaceId::SceneColor);
	if (sceneColor != nullptr)
	{
		const auto dims = getRenderTargetDimensions(sceneColor);
		if (dims.has_value())
		{
			targetDims = dims.value();
		}
	}
	if (targetDims.first == 0 || targetDims.second == 0)
	{
		targetDims = getDrawableDimensions();
	}
	const float fraction = getSceneRenderFraction();
	if (fraction < 1.f && targetDims.first > 0 && targetDims.second > 0)
	{
		targetDims.first = std::min(targetDims.first, std::max<uint32_t>(static_cast<uint32_t>(std::lround(targetDims.first * fraction)), 2));
		targetDims.second = std::min(targetDims.second, std::max<uint32_t>(static_cast<uint32_t>(std::lround(targetDims.second * fraction)), 2));
	}
	return targetDims;
}

void gfx_api::context::reportPipelineBuiltOnFirstUse(const pipeline_create_info& createInfo, optional<size_t> renderPass) const
{
	if (!_pipelineMissReporting)
	{
		return;
	}
	const shader_program_desc& program = shader_catalog(createInfo.shader_mode);
	const shader_stage_file* fragment = find_stage(program, shader_stage_kind::fragment);
	if (renderPass.has_value())
	{
		debug(LOG_INFO, "Pipeline built as first bound, not ahead: %s (%s), render pass %zu", program.friendly_name,
			(fragment != nullptr && fragment->basename != nullptr) ? fragment->basename : "?", renderPass.value());
	}
	else
	{
		debug(LOG_INFO, "Pipeline built as first bound, not ahead: %s (%s)", program.friendly_name,
			(fragment != nullptr && fragment->basename != nullptr) ? fragment->basename : "?");
	}
}

void gfx_api::context::warmCompiledRenderGraph(std::vector<RenderPassDesc>& /*passes*/,
	PassGraphCompileResult& /*compileResult*/)
{
}

void gfx_api::context::executeCompiledRenderGraph(std::vector<RenderPassDesc>& passes,
	const PassGraphCompileResult& compileResult)
{
	ASSERT(compileResult.passes.size() == passes.size(),
	       "executeCompiledRenderGraph: pass count mismatch (descs=%zu compiled=%zu)",
	       passes.size(), compileResult.passes.size());

	setRenderGraphExecuting(true);

	ASSERT(compileResult.executionBatches.size() > 0
		|| std::none_of(compileResult.passes.begin(), compileResult.passes.end(),
			[](const CompiledPass& p) { return !p.skipped; }),
		"executeCompiledRenderGraph: non-skipped passes but no execution batches");

	for (const ExecutionBatch& batch : compileResult.executionBatches)
	{
		ASSERT(batch.startIndex <= compileResult.passes.size()
			&& batch.count <= compileResult.passes.size() - batch.startIndex,
			"executeCompiledRenderGraph: batch range out of bounds (start=%zu count=%zu compiled=%zu)",
			batch.startIndex, batch.count, compileResult.passes.size());

		const CompiledPass& head = compileResult.passes[batch.startIndex];
		const size_t batchEnd = batch.startIndex + batch.count;

#if defined(DEBUG)
		ASSERT(passes[head.graphIndex].debugName == head.desc.debugName,
			"CompiledPass.desc diverged from descs[graphIndex] for pass %zu", head.graphIndex);
#endif

		debugStringMarker(head.desc.debugName.c_str());

		// Out-of-graph pre-pass barriers must be emitted before the render pass begins (layout
		// transitions are illegal inside an active render pass) and are coalesced into a single
		// pipelineBarrier for the whole batch.
		emitPrePassBarriers(batch, compileResult.passes);

		if (_gpuPassTimingEnabled)
		{
			_gpuPassTimingBatchName = head.desc.debugName;
			for (size_t j = batch.startIndex + 1; j < batchEnd; ++j)
			{
				_gpuPassTimingBatchName += " + " + compileResult.passes[j].desc.debugName;
			}
		}

		beginPass(head.desc, &head);

		for (size_t j = batch.startIndex; j < batchEnd; ++j)
		{
			const CompiledPass& batchPass = compileResult.passes[j];
			if (j != batch.startIndex)
			{
				debugStringMarker(batchPass.desc.debugName.c_str());
			}
			if (batchPass.desc.recordFunc)
			{
				const RenderPassContext batchContext = buildRenderPassContext(batchPass);
				batchPass.desc.recordFunc(batchContext);
			}
		}

		endPass(&head);
	}

	setRenderGraphExecuting(false);
}
