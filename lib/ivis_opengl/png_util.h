/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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

#ifndef _LIBIVIS_COMMON_PNG_H_
#define _LIBIVIS_COMMON_PNG_H_

#include "pietypes.h"
#include <vector>

constexpr uint32_t WZ_PNG_MAX_IMAGE_DIMENSIONS = 4096;
constexpr size_t WZ_PNG_MAX_DECODED_MEMSIZE = (WZ_PNG_MAX_IMAGE_DIMENSIONS * WZ_PNG_MAX_IMAGE_DIMENSIONS * 4);
constexpr size_t WZ_PNG_MAX_CHUNKSIZE_LIMIT = (1024 * 1024 * 64);

struct IMGSaveError
{
	IMGSaveError()
	{ }

	IMGSaveError(std::string error)
	: text(error)
	{ }

	inline bool noError() const
	{
		return text.empty();
	}
	std::string text;

	static IMGSaveError None;
};

/*!
 * Load a PNG from file into image
 *
 * \param fileName input file to load from
 * \param image Sprite to read into
 * \return true on success, false otherwise
 */
bool iV_loadImage_PNG(const char *fileName, iV_Image *image);

bool iV_loadImage_PNG2(const char *fileName, iV_Image& image, bool forceRGBA8 = false, bool quietOnOpenFail = false);

/// The size and channel count of the image iV_loadImage_PNG2() would give for this file (with the same
/// arguments), from the file's header: without decoding the image.
struct PNGImageInfo
{
	unsigned int width = 0;
	unsigned int height = 0;
	unsigned int channels = 0;
};
bool iV_loadImageInfo_PNG2(const char *fileName, PNGImageInfo& info, bool forceRGBA8 = false, bool quietOnOpenFail = false);

/*!
 * Load a PNG from a memory buffer into an image
 *
 * \param memoryBuffer input memory buffer to load from
 * \param image Sprite to read into
 * \return true on success, false otherwise
 */
IMGSaveError iV_loadImage_PNG(const std::vector<unsigned char>& memoryBuffer, iV_Image *image);

/*!
 * Save a PNG from image into file
 *
 * This function is safe to call from any thread
 *
 * \param fileName output file to save to
 * \param image Texture to read from
 * \return an IMGSaveError struct. On failure, its "text" contains a description of the error.
 */
IMGSaveError iV_saveImage_PNG(const char *fileName, const iV_Image *image);

/*!
 * Save a PNG from image into file using grayscale colour model.
 *
 * This function is safe to call from any thread
 *
 * \param fileName output file to save to
 * \param image Texture to read from
 * \return an IMGSaveError struct. On failure, its "text" contains a description of the error.
 */
IMGSaveError iV_saveImage_PNG_Gray(const char *fileName, const iV_Image *image);

/*!
 * Encodes an image to PNG in memory (rows in natural top-down order, so the
 * result round-trips with iV_loadImage_PNG).
 * Supports 3-channel (RGB) and 4-channel (RGBA) images.
 * \param image The image to encode
 * \param output Receives the encoded PNG bytes (any prior contents replaced)
 * \return an IMGSaveError struct. If no error occurred, its noError() method will return true.
 * Note: This function must be thread-safe.
 */
IMGSaveError iV_encodeImage_PNG(const iV_Image *image, std::vector<unsigned char>& output);

void iV_saveImage_JPEG(const char *fileName, const iV_Image *image);

// For loading and outputting multi-channel (ex. RGB) specular maps as WZ-converted single-channel luma grayscale PNGs
bool iV_LoadAndSavePNG_AsLumaSingleChannel(const std::string &inputFilename, const std::string &outputFilename, bool check = false);

#endif // _LIBIVIS_COMMON_PNG_H_
