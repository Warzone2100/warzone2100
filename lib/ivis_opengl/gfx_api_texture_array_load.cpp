// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/** @file gfx_api_texture_array_load.cpp
 * C++20 coroutine-based texture array loading from files.
 *
 * Each layer is decoded (or transcoded), mipmapped and compressed by a background job that only
 * reads values captured before the first job starts. The loading thread takes the layers in order and does
 * everything that touches the gfx context: the default texture fallback, creating the array, uploading.
 */

#include "gfx_api.h"
#include "gfx_api_image_basis_priv.h"
#include "gfx_api_image_compress_priv.h"
#include "gfx_api_mipmap_priv.h"
#include "gfx_api_texture_prepare.h"
#include "png_util.h"

#include "lib/framework/background_tasks.h"
#include "lib/framework/loading_task.h"
#include "lib/framework/profiling.h"
#include "lib/framework/resource_loading_controller.h"
#include "lib/framework/wzapp.h"
#include "lib/sound/audio.h"

#include <algorithm>

namespace
{

void pumpBlockingResourceLoadWithoutUI(const ResourceLoadingController::FramePolicy& /*policy*/)
{
	wzPumpEventsWhileLoading();
	audio_Update();
}

std::vector<std::unique_ptr<iV_BaseImage>> loadUncompressedImageWithMips(const gfx_api::TextureLoadEnvironment& env, const std::string& imageLoadFilename, gfx_api::texture_type textureType, int maxWidth, int maxHeight, bool forceRGBA8)
{
	std::vector<std::unique_ptr<iV_BaseImage>> results;
#if defined(BASIS_ENABLED)
	if (strEndsWith(imageLoadFilename, ".ktx2"))
	{
		results = gfx_api::loadiVImagesFromFile_Basis(env, imageLoadFilename, textureType, gfx_api::pixel_format_target::texture_2d_array, (forceRGBA8) ? WZ_BASIS_UNCOMPRESSED_FORMAT : gfx_api::bestUncompressedPixelFormat(env, gfx_api::pixel_format_target::texture_2d_array, textureType), std::max(0, maxWidth), std::max(0, maxHeight));

		if (forceRGBA8)
		{
			for (auto& image : results)
			{
				auto pLoadedUncompressedImage = dynamic_cast<iV_Image*>(image.get());
				if (!pLoadedUncompressedImage)
				{
					debug(LOG_ERROR, "Loaded image is not an uncompressed format?: %s", imageLoadFilename.c_str());
					continue;
				}
				pLoadedUncompressedImage->convert_to_rgba();
			}
		}

		return results;
	}
	else
#endif
	if (strEndsWith(imageLoadFilename, ".png"))
	{
		auto pCurrentImage = gfx_api::loadUncompressedImageFromFile(env, imageLoadFilename.c_str(), gfx_api::pixel_format_target::texture_2d_array, textureType, maxWidth, maxHeight, forceRGBA8);
		if (!pCurrentImage)
		{
			debug(LOG_ERROR, "Unable to load image file: %s", imageLoadFilename.c_str());
			return {};
		}
		size_t mipmap_levels = calcMipmapLevelsForUncompressedImage(*pCurrentImage, textureType);
		auto miplevels = generateMipMapsFromUncompressedImage(*pCurrentImage, mipmap_levels, textureType);
		results.push_back(std::move(pCurrentImage));
		results.insert(results.end(), std::make_move_iterator(miplevels.begin()), std::make_move_iterator(miplevels.end()));
		miplevels.clear();
	}
	else
	{
		debug(LOG_ERROR, "Unable to load image file: %s", imageLoadFilename.c_str());
		return {};
	}
	return results;
}

// What every layer job needs, fixed before the first job starts and shared (read-only) by all of them
struct TextureArrayLayerSettings
{
	gfx_api::TextureLoadEnvironment env;
	gfx_api::texture_type textureType = gfx_api::texture_type::user_interface;
	int maxWidth = -1;
	int maxHeight = -1;
	gfx_api::pixel_format uploadFormat = gfx_api::pixel_format::invalid;
	gfx_api::pixel_format desiredImageExtractionFormat = gfx_api::pixel_format::invalid;
	bool uncompressedExtractionFormat = false;
};

struct PreparedTextureArrayLayer
{
	// Mip levels, already in the upload format
	std::vector<std::unique_ptr<iV_BaseImage>> levels;
	// The layer uses the default texture: it has no file, or its file failed to load as an uncompressed image
	bool useDefaultTexture = false;
	bool loadFailed = false;
	bool failed = false;
};

// Converts uncompressed levels to the upload format when they differ (run-time compression)
bool convertLevelsToUploadFormat(const TextureArrayLayerSettings& settings, const std::vector<std::unique_ptr<iV_BaseImage>>& levels, std::vector<std::unique_ptr<iV_BaseImage>>& output)
{
	ASSERT_OR_RETURN(false, settings.uncompressedExtractionFormat, "Expected uncompressed extraction format, but received: %s", gfx_api::format_to_str(settings.desiredImageExtractionFormat));
	output.clear();
	output.reserve(levels.size());
	for (const auto& level : levels)
	{
		const iV_Image* image = dynamic_cast<const iV_Image*>(level.get());
		ASSERT_OR_RETURN(false, image != nullptr, "Image wasn't an iV_Image?");
		auto compressedImage = gfx_api::compressImage(*image, settings.uploadFormat);
		ASSERT_OR_RETURN(false, compressedImage != nullptr, "Failed to compress image to format: %zu", static_cast<size_t>(settings.uploadFormat));
		output.push_back(std::move(compressedImage));
	}
	return true;
}

// The levels a file layer prepares to, as placeholders (sizes and formats, without pixels), from the file's header:
// what the device gets when it discards texture data. nullopt if preparing the layer would fail.
optional<std::vector<std::unique_ptr<iV_BaseImage>>> placeholderTextureArrayLayer(const TextureArrayLayerSettings& settings, const std::string& imageLoadFilename)
{
	const auto& env = settings.env;
	std::vector<std::unique_ptr<iV_BaseImage>> levels;
	if (settings.uncompressedExtractionFormat || strEndsWith(imageLoadFilename, ".png"))
	{
		// As loadUncompressedImageWithMips()
		const bool forceRGBA8 = settings.desiredImageExtractionFormat == gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
#if defined(BASIS_ENABLED)
		if (strEndsWith(imageLoadFilename, ".ktx2"))
		{
			levels = gfx_api::loadiVImagesFromFile_Basis(env, imageLoadFilename, settings.textureType, gfx_api::pixel_format_target::texture_2d_array, (forceRGBA8) ? WZ_BASIS_UNCOMPRESSED_FORMAT : gfx_api::bestUncompressedPixelFormat(env, gfx_api::pixel_format_target::texture_2d_array, settings.textureType), std::max(0, settings.maxWidth), std::max(0, settings.maxHeight), true);
			if (forceRGBA8)
			{
				for (auto& level : levels)
				{
					level = std::make_unique<iV_PlaceholderImage>(level->width(), level->height(), gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8);
				}
			}
		}
		else
#endif
		if (strEndsWith(imageLoadFilename, ".png"))
		{
			PNGImageInfo info;
			if (!iV_loadImageInfo_PNG2(imageLoadFilename.c_str(), info, forceRGBA8))
			{
				return nullopt;
			}
			unsigned int channels = info.channels;
			if (!forceRGBA8)
			{
				auto converted = gfx_api::plannedChannelsForTextureType(env, gfx_api::pixel_format_target::texture_2d_array, settings.textureType, channels);
				if (!converted.has_value())
				{
					return nullopt;
				}
				channels = converted.value();
			}
			const auto size = gfx_api::plannedScaledSize(info.width, info.height, settings.maxWidth, settings.maxHeight);
			if (size.width == 0 || size.height == 0)
			{
				return nullopt;
			}
			const auto sizes = gfx_api::plannedMipLevels(size.width, size.height, gfx_api::plannedMipLevelCount(size.width, size.height, settings.textureType));
			levels = gfx_api::placeholderLevels(sizes, iV_Image::pixel_format_for_channels(channels));
		}
		if (!levels.empty() && settings.uploadFormat != settings.desiredImageExtractionFormat)
		{
			// As convertLevelsToUploadFormat(): compressed to the upload format, same sizes
			for (auto& level : levels)
			{
				level = std::make_unique<iV_PlaceholderImage>(level->width(), level->height(), settings.uploadFormat);
			}
		}
	}
	else
	{
#if defined(BASIS_ENABLED)
		if (strEndsWith(imageLoadFilename, ".ktx2"))
		{
			levels = gfx_api::loadiVImagesFromFile_Basis(env, imageLoadFilename, settings.textureType, gfx_api::pixel_format_target::texture_2d_array, settings.desiredImageExtractionFormat, std::max(0, settings.maxWidth), std::max(0, settings.maxHeight), true);
		}
#endif
	}
	if (levels.empty())
	{
		return nullopt;
	}
	return levels;
}

// Runs on a background thread: must not touch the gfx context, or anything but its arguments
PreparedTextureArrayLayer prepareTextureArrayLayer(const TextureArrayLayerSettings& settings, const std::string& imageLoadFilename)
{
	WZ_PROFILE_SCOPE(prepareTextureArrayLayer);
	PreparedTextureArrayLayer prepared;
	if (imageLoadFilename.empty())
	{
		prepared.useDefaultTexture = true;
		return prepared;
	}

	if (settings.env.preparesPlaceholders())
	{
		// The device never uses the pixels: read the header, and skip decoding, mipmapping and compressing
		if (auto placeholders = placeholderTextureArrayLayer(settings, imageLoadFilename))
		{
			prepared.levels = std::move(placeholders.value());
			return prepared;
		}
		// Otherwise, prepare it for real: it fails the same way it would with any device
	}

	if (settings.uncompressedExtractionFormat || strEndsWith(imageLoadFilename, ".png"))
	{
		prepared.levels = loadUncompressedImageWithMips(settings.env, imageLoadFilename, settings.textureType, settings.maxWidth, settings.maxHeight, settings.desiredImageExtractionFormat == gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8);
		if (prepared.levels.empty())
		{
			prepared.useDefaultTexture = true;
			prepared.loadFailed = true;
			return prepared;
		}
	}
	else
	{
#if defined(BASIS_ENABLED)
		if (strEndsWith(imageLoadFilename, ".ktx2"))
		{
			prepared.levels = gfx_api::loadiVImagesFromFile_Basis(settings.env, imageLoadFilename, settings.textureType, gfx_api::pixel_format_target::texture_2d_array, settings.desiredImageExtractionFormat, std::max(0, settings.maxWidth), std::max(0, settings.maxHeight));
		}
		else
#endif
		{
			debug(LOG_ERROR, "Unable to load image file: %s", imageLoadFilename.c_str());
			prepared.failed = true;
			return prepared;
		}
	}

	if (!prepared.levels.empty() && settings.uploadFormat != settings.desiredImageExtractionFormat)
	{
		std::vector<std::unique_ptr<iV_BaseImage>> converted;
		if (!convertLevelsToUploadFormat(settings, prepared.levels, converted))
		{
			prepared.failed = true;
			return prepared;
		}
		prepared.levels = std::move(converted);
	}
	if (gfx_api::checkTexturePlans() && !prepared.levels.empty())
	{
		auto placeholders = placeholderTextureArrayLayer(settings, imageLoadFilename);
		ASSERT(placeholders.has_value() && gfx_api::sameLevelShapes(placeholders.value(), prepared.levels), "Texture array layer placeholders do not match the prepared levels: %s", imageLoadFilename.c_str());
	}
	return prepared;
}

struct TextureArrayLoadContext
{
	const std::vector<WzString>& imageLoadFilenames;
	gfx_api::context::GenerateDefaultTextureFunc defaultTextureGenerator;
	const std::string& debugName;

	TextureArrayLayerSettings settings;
	std::vector<std::unique_ptr<iV_BaseImage>> defaultTextureMips = {};
	std::vector<std::unique_ptr<iV_BaseImage>> defaultTextureUploadLevels = {};

	std::unique_ptr<gfx_api::texture_array> texture_array = nullptr;
	unsigned int width = 0;
	unsigned int height = 0;
	size_t mipmap_levels = 0;
};

std::vector<std::unique_ptr<iV_BaseImage>>* getDefaultTextureMipsP(TextureArrayLoadContext& ctx, size_t layer, unsigned int width, unsigned int height, size_t mipmap_levels, gfx_api::pixel_format format)
{
	if (ctx.defaultTextureMips.empty())
	{
		ASSERT_OR_RETURN(nullptr, ctx.defaultTextureGenerator != nullptr, "Failed to generate default texture - no default texture generator provided");
		ASSERT_OR_RETURN(nullptr, gfx_api::is_uncompressed_format(format), "Expected uncompressed extraction format, but received: %s", gfx_api::format_to_str(format));
		if (ctx.defaultTextureGenerator)
		{
			auto pCurrentImage = ctx.defaultTextureGenerator((layer > 0) ? width : ctx.settings.maxWidth, (layer > 0) ? height : ctx.settings.maxHeight, gfx_api::format_channels(format));
			ASSERT_OR_RETURN(nullptr, pCurrentImage != nullptr, "Failed to generate default texture");
			if (layer > 0)
			{
				ASSERT_OR_RETURN(nullptr, pCurrentImage->width() == width && pCurrentImage->height() == height, "Failed to generate matching default texture");
			}
			size_t expectedMipLevels = calcMipmapLevelsForUncompressedImage(*pCurrentImage, ctx.settings.textureType);
			if (layer > 0)
			{
				ASSERT_OR_RETURN(nullptr, expectedMipLevels == mipmap_levels, "Failed to generate matching default texture");
			}
			auto miplevels = generateMipMapsFromUncompressedImage(*pCurrentImage, expectedMipLevels, ctx.settings.textureType);
			ctx.defaultTextureMips.push_back(std::move(pCurrentImage));
			ctx.defaultTextureMips.insert(ctx.defaultTextureMips.end(), std::make_move_iterator(miplevels.begin()), std::make_move_iterator(miplevels.end()));
			miplevels.clear();
		}
	}
	return &ctx.defaultTextureMips;
}

// The default texture, in the upload format (generated, and compressed if needed, on first use)
std::vector<std::unique_ptr<iV_BaseImage>>* getDefaultTextureUploadLevelsP(TextureArrayLoadContext& ctx, size_t layer)
{
	auto* pMips = getDefaultTextureMipsP(ctx, layer, ctx.width, ctx.height, ctx.mipmap_levels, ctx.settings.desiredImageExtractionFormat);
	if (!pMips || ctx.settings.uploadFormat == ctx.settings.desiredImageExtractionFormat)
	{
		return pMips;
	}
	if (ctx.defaultTextureUploadLevels.empty())
	{
		if (ctx.settings.env.preparesPlaceholders())
		{
			// The device never uses the pixels: skip compressing them
			for (const auto& level : *pMips)
			{
				ctx.defaultTextureUploadLevels.push_back(std::make_unique<iV_PlaceholderImage>(level->width(), level->height(), ctx.settings.uploadFormat));
			}
		}
		else
		{
			ASSERT_OR_RETURN(nullptr, convertLevelsToUploadFormat(ctx.settings, *pMips, ctx.defaultTextureUploadLevels), "Failed to convert default texture");
		}
	}
	return &ctx.defaultTextureUploadLevels;
}

// Runs on the loading thread: creates the array (with the first layer) and uploads the layer
bool finishTextureArrayLayer(TextureArrayLoadContext& ctx, size_t layer, PreparedTextureArrayLayer&& prepared)
{
	const WzString& imageLoadFilename = ctx.imageLoadFilenames[layer];
	if (prepared.failed)
	{
		return false;
	}

	std::vector<std::unique_ptr<iV_BaseImage>>* pImagesForLayer = &prepared.levels;
	if (prepared.useDefaultTexture)
	{
		if (prepared.loadFailed)
		{
			debug(LOG_INFO, "Using default texture generator for failed image: %s", imageLoadFilename.toUtf8().c_str());
		}
		pImagesForLayer = getDefaultTextureUploadLevelsP(ctx, layer);
		if (!prepared.loadFailed)
		{
			ASSERT_OR_RETURN(false, pImagesForLayer != nullptr, "Failed to generate matching default texture");
		}
	}

	ASSERT_OR_RETURN(false, pImagesForLayer && !pImagesForLayer->empty(), "Unable to load images: %s", imageLoadFilename.toUtf8().c_str());

	if (layer == 0)
	{
		ctx.width = pImagesForLayer->front()->width();
		ctx.height = pImagesForLayer->front()->height();
		ctx.mipmap_levels = pImagesForLayer->size();

		ctx.texture_array = std::unique_ptr<gfx_api::texture_array>(gfx_api::context::get().create_texture_array(ctx.mipmap_levels, ctx.imageLoadFilenames.size(), ctx.width, ctx.height, ctx.settings.uploadFormat, ctx.debugName));
		ASSERT_OR_RETURN(false, ctx.texture_array.get() != nullptr, "Failed to create texture array (miplevels: %zu, layers: %zu, width: %u, height: %u): %s", ctx.mipmap_levels, ctx.imageLoadFilenames.size(), ctx.width, ctx.height, imageLoadFilename.toUtf8().c_str());
	}
	else
	{
		ASSERT_OR_RETURN(false, ctx.width == pImagesForLayer->front()->width() && ctx.height == pImagesForLayer->front()->height(), "Unexpected image dimensions (%u x %u) does not match the first image dimensions (%u x %u): %s", pImagesForLayer->front()->width(), pImagesForLayer->front()->height(), ctx.width, ctx.height, imageLoadFilename.toUtf8().c_str());
		ASSERT_OR_RETURN(false, pImagesForLayer->size() == ctx.mipmap_levels, "Unexpected number of mip levels (%zu; expected: %zu): %s", pImagesForLayer->size(), ctx.mipmap_levels, imageLoadFilename.toUtf8().c_str());
	}

	bool uploadSuccess = gfx_api::context::get().loadTextureArrayLayerFromBaseImages(*ctx.texture_array, layer, *pImagesForLayer, imageLoadFilename.toUtf8(), ctx.width, ctx.height);
	ASSERT_OR_RETURN(false, uploadSuccess, "Failed to loadTextureArrayLayerFromBaseImages");
	return true;
}

bool prepareTextureArrayLoadContext(TextureArrayLoadContext& ctx)
{
	ASSERT_OR_RETURN(false, ctx.imageLoadFilenames.size() <= gfx_api::context::get().get_context_value(gfx_api::context::context_value::MAX_ARRAY_TEXTURE_LAYERS), "Too many layers");

	bool allFilesAreKTX2 = std::all_of(ctx.imageLoadFilenames.cbegin(), ctx.imageLoadFilenames.cend(), [](const WzString& imageLoadFilename) { return imageLoadFilename.endsWith(".ktx2"); });
	bool anyFileIsKTX2 = allFilesAreKTX2 || std::any_of(ctx.imageLoadFilenames.cbegin(), ctx.imageLoadFilenames.cend(), [](const WzString& imageLoadFilename) { return imageLoadFilename.endsWith(".ktx2"); });
	bool anyFileIsPNG = !allFilesAreKTX2 && std::any_of(ctx.imageLoadFilenames.cbegin(), ctx.imageLoadFilenames.cend(), [](const WzString& imageLoadFilename) { return imageLoadFilename.endsWith(".png"); });

#if !defined(BASIS_ENABLED)
	if (anyFileIsKTX2)
	{
		for (auto& imageLoadFilename : ctx.imageLoadFilenames)
		{
			const std::string& filename = imageLoadFilename.toUtf8();
			if (strEndsWith(filename, ".ktx2"))
			{
				debug(LOG_ERROR, "Unable to load image file: %s", filename.c_str());
			}
		}
		return false;
	}
#endif

	auto& settings = ctx.settings;
	settings.env = gfx_api::TextureLoadEnvironment::capture();
	settings.uploadFormat = gfx_api::bestUncompressedPixelFormat(settings.env, gfx_api::pixel_format_target::texture_2d_array, settings.textureType);
	settings.desiredImageExtractionFormat = settings.uploadFormat;
#if defined(BASIS_ENABLED)
	if (allFilesAreKTX2)
	{
		auto bestBasisFormat = gfx_api::getBestAvailableTranscodeFormatForBasis(settings.env, gfx_api::pixel_format_target::texture_2d_array, settings.textureType);
		if (bestBasisFormat.has_value())
		{
			settings.uploadFormat = bestBasisFormat.value();
			settings.desiredImageExtractionFormat = settings.uploadFormat;
		}
	}
	else
#endif
	{
		auto bestAvailableCompressedFormat = gfx_api::bestRealTimeCompressionFormat(gfx_api::pixel_format_target::texture_2d_array, settings.textureType);
		if (bestAvailableCompressedFormat.has_value() && bestAvailableCompressedFormat.value() != gfx_api::pixel_format::invalid)
		{
			settings.uploadFormat = bestAvailableCompressedFormat.value();
			settings.desiredImageExtractionFormat = gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
		}
		if (anyFileIsKTX2 && anyFileIsPNG)
		{
			debug(LOG_INFO, "Performance info: Some files are .ktx2, but others are .png");
		}
	}

	if (settings.textureType == gfx_api::texture_type::game_texture)
	{
		gfx_api::noteColorTextureFormat(settings.uploadFormat, ctx.debugName);
	}

	settings.uncompressedExtractionFormat = gfx_api::is_uncompressed_format(settings.desiredImageExtractionFormat);
	return true;
}

using TextureArrayLayerJobs = wz::BackgroundPrefetch<size_t, PreparedTextureArrayLayer>;

size_t preparedLevelsBytes(const std::vector<std::unique_ptr<iV_BaseImage>>& levels)
{
	size_t bytes = 0;
	for (const auto& level : levels)
	{
		bytes += level->data_size();
	}
	return bytes;
}

// Starts the layer jobs (in layer order, ahead of the layer being uploaded).
// nullptr when preparing gives placeholders (the layers are then prepared as they are taken).
std::unique_ptr<TextureArrayLayerJobs> startTextureArrayLayerJobs(const TextureArrayLoadContext& ctx)
{
	if (ctx.settings.env.preparesPlaceholders())
	{
		return nullptr;
	}
	auto jobs = std::make_unique<TextureArrayLayerJobs>([](const PreparedTextureArrayLayer& prepared) {
		return preparedLevelsBytes(prepared.levels);
	});
	auto settings = std::make_shared<const TextureArrayLayerSettings>(ctx.settings);
	std::vector<std::pair<size_t, TextureArrayLayerJobs::Job>> layerJobs;
	layerJobs.reserve(ctx.imageLoadFilenames.size());
	for (size_t layer = 0; layer < ctx.imageLoadFilenames.size(); ++layer)
	{
		layerJobs.emplace_back(layer, [settings, filename = ctx.imageLoadFilenames[layer].toStdString()]() {
			return prepareTextureArrayLayer(*settings, filename);
		});
	}
	jobs->setPending(std::move(layerJobs));
	return jobs;
}

// The layer from its job, or prepared here if there are no jobs (see startTextureArrayLayerJobs())
PreparedTextureArrayLayer takeTextureArrayLayer(const TextureArrayLoadContext& ctx, TextureArrayLayerJobs* jobs, size_t layer)
{
	if (jobs)
	{
		return jobs->take(layer);
	}
	return prepareTextureArrayLayer(ctx.settings, ctx.imageLoadFilenames[layer].toStdString());
}

gfx_api::texture_array* finishTextureArrayLoad(TextureArrayLoadContext& ctx)
{
	if (ctx.texture_array)
	{
		ctx.texture_array->flush();
	}
	return ctx.texture_array.release();
}

std::vector<WzString> imageLoadFilenamesFromInput(const std::vector<WzString>& filenames)
{
	std::vector<WzString> imageLoadFilenames;
	imageLoadFilenames.reserve(filenames.size());
	std::transform(filenames.cbegin(), filenames.cend(), std::back_inserter(imageLoadFilenames), [](const WzString& filename) {
		return gfx_api::imageLoadFilenameFromInputFilename(filename);
	});
	return imageLoadFilenames;
}

TextureArrayLayerSettings initialLayerSettings(gfx_api::texture_type textureType, int maxWidth, int maxHeight)
{
	TextureArrayLayerSettings settings;
	settings.textureType = textureType;
	settings.maxWidth = maxWidth;
	settings.maxHeight = maxHeight;
	return settings;
}

gfx_api::texture_array* loadTextureArrayFromFilesNoYield(
	const std::vector<WzString>& filenames,
	gfx_api::texture_type textureType,
	int maxWidth,
	int maxHeight,
	const gfx_api::context::GenerateDefaultTextureFunc& defaultTextureGenerator,
	const std::string& debugName)
{
	auto imageLoadFilenames = imageLoadFilenamesFromInput(filenames);

	TextureArrayLoadContext ctx{
		imageLoadFilenames,
		defaultTextureGenerator,
		debugName,
		initialLayerSettings(textureType, maxWidth, maxHeight),
	};

	if (!prepareTextureArrayLoadContext(ctx))
	{
		return nullptr;
	}

	auto jobs = startTextureArrayLayerJobs(ctx);
	for (size_t layer = 0; layer < imageLoadFilenames.size(); ++layer)
	{
		if (!finishTextureArrayLayer(ctx, layer, takeTextureArrayLayer(ctx, jobs.get(), layer)))
		{
			return nullptr;
		}
	}

	return finishTextureArrayLoad(ctx);
}

} // namespace

LoadingTask<gfx_api::texture_array*> gfx_api::context::loadTextureArrayFromFiles(
	ResourceLoadingController& controller,
	const std::vector<WzString>& filenames,
	gfx_api::texture_type textureType,
	int maxWidth,
	int maxHeight,
	const GenerateDefaultTextureFunc& defaultTextureGenerator,
	const std::string& debugName)
{
	auto imageLoadFilenames = imageLoadFilenamesFromInput(filenames);

	TextureArrayLoadContext ctx{
		imageLoadFilenames,
		defaultTextureGenerator,
		debugName,
		initialLayerSettings(textureType, maxWidth, maxHeight),
	};

	if (!prepareTextureArrayLoadContext(ctx))
	{
		co_return load_fail();
	}

	auto jobs = startTextureArrayLayerJobs(ctx);
	for (size_t layer = 0; layer < imageLoadFilenames.size(); ++layer)
	{
		if (jobs)
		{
			co_await controller.waitFor(jobs->task(layer));
		}
		if (!finishTextureArrayLayer(ctx, layer, takeTextureArrayLayer(ctx, jobs.get(), layer)))
		{
			co_return load_fail();
		}
		co_await controller.yieldFrame();
	}

	co_return load_ok(finishTextureArrayLoad(ctx));
}

gfx_api::texture_array* gfx_api::context::loadTextureArrayFromFilesBlocking(
	const std::vector<WzString>& filenames,
	gfx_api::texture_type textureType,
	int maxWidth,
	int maxHeight,
	const GenerateDefaultTextureFunc& defaultTextureGenerator,
	const std::string& debugName)
{
	auto& controller = ResourceLoadingController::instance();
	if (controller.isExecutingLoadingCoroutine())
	{
		return loadTextureArrayFromFilesNoYield(filenames, textureType, maxWidth, maxHeight, defaultTextureGenerator, debugName);
	}

	return controller.runTaskToCompletion(
	    loadTextureArrayFromFiles(controller, filenames, textureType, maxWidth, maxHeight, defaultTextureGenerator, debugName),
	    ResourceLoadingController::FramePolicy{ResourceLoadingController::FrameProcessingMode::ConsumeFrame, false},
	    pumpBlockingResourceLoadWithoutUI).value_or(nullptr);
}
