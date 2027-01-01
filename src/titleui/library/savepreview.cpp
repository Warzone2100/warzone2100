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

#include "savepreview.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pietypes.h"
#include "lib/ivis_opengl/png_util.h"
#include "lib/ivis_opengl/screen.h"

#include "../../gamestate_savegame.h"

#include <cstring>
#include <memory>
#include <thread>
#include <vector>

static const char *PREVIEW_FILE = "preview.png";
static constexpr int PREVIEW_WIDTH = 480;
static constexpr int PREVIEW_HEIGHT = 270;
/// How much of the screen's width (or height, on a tall screen) the screenshot keeps, around its middle
static constexpr unsigned CROP_PERCENT = 80;

/// Which screenshot is the latest asked for (a result for an older one is dropped)
static uint32_t generation = 0;
static bool capturing = false;
static std::vector<unsigned char> encoded;
/// A save written before the screenshot was ready, to write it into
static std::string waitingFolder;

static void writeInto(const std::string &folderPath)
{
	if (!gamestate::savegame::writeSavegamePreviewImage(folderPath, PREVIEW_FILE, encoded))
	{
		debug(LOG_WARNING, "Could not add a screenshot to the save in %s", folderPath.c_str());
	}
}

/// The middle of the frame at the preview's shape, scaled to the preview's size, encoded
static std::vector<unsigned char> encodePreview(CapturedFrame &captured)
{
	std::vector<unsigned char> png;
	const std::unique_ptr<iV_Image> image = captured.toImage();
	if (!image)
	{
		return png;
	}
	const iV_Image &frame = *image;
	unsigned width = frame.width() * CROP_PERCENT / 100;
	unsigned height = width * PREVIEW_HEIGHT / PREVIEW_WIDTH;
	if (height > frame.height() * CROP_PERCENT / 100)
	{
		height = frame.height() * CROP_PERCENT / 100;
		width = height * PREVIEW_WIDTH / PREVIEW_HEIGHT;
	}
	if (width == 0 || height == 0)
	{
		return png;
	}
	const unsigned channels = frame.channels();
	iV_Image crop;
	if (!crop.allocate(width, height, channels))
	{
		return png;
	}
	const size_t left = (frame.width() - width) / 2;
	const size_t top = (frame.height() - height) / 2;
	const size_t rowBytes = static_cast<size_t>(width) * channels;
	// (a screenshot's rows are bottom up)
	for (size_t y = 0; y < height; ++y)
	{
		const size_t frameRow = frame.height() - 1 - (top + y);
		const unsigned char *from = frame.bmp() + (frameRow * frame.width() + left) * channels;
		memcpy(crop.bmp_w() + y * rowBytes, from, rowBytes);
	}
	iV_Image scaled;
	if (!scaled.resizedFromOther(crop, PREVIEW_WIDTH, PREVIEW_HEIGHT))
	{
		return png;
	}
	if (!iV_encodeImage_PNG(&scaled, png).noError())
	{
		png.clear();
	}
	return png;
}

void savePreviewCaptureGame()
{
	const uint32_t asked = ++generation;
	capturing = true;
	encoded.clear();
	waitingFolder.clear();
	screenCaptureNextFrame([asked](std::unique_ptr<CapturedFrame> frame) {
		if (asked != generation)
		{
			return;
		}
		if (!frame)
		{
			capturing = false;
			waitingFolder.clear();
			return;
		}
		std::shared_ptr<CapturedFrame> captured(std::move(frame));
		std::thread([asked, captured]() {
			auto png = std::make_shared<std::vector<unsigned char>>(encodePreview(*captured));
			wzAsyncExecOnMainThread([asked, png]() {
				if (asked != generation)
				{
					return;
				}
				capturing = false;
				encoded = std::move(*png);
				if (!waitingFolder.empty() && !encoded.empty())
				{
					writeInto(waitingFolder);
				}
				waitingFolder.clear();
			});
		}).detach();
	});
}

void savePreviewWrite(const std::string &folderPath)
{
	if (capturing)
	{
		waitingFolder = folderPath;
	}
	else if (!encoded.empty())
	{
		writeInto(folderPath);
	}
}

void savePreviewForget()
{
	++generation;
	capturing = false;
	encoded.clear();
	waitingFolder.clear();
}

SavePreviewWriter savePreviewCaptureForSave()
{
	struct Shot
	{
		bool ready = false;
		std::vector<unsigned char> png;
		std::string folder;
	};
	auto shot = std::make_shared<Shot>();
	SavePreviewWriter writePreview = [shot](const std::string &folderPath) {
		shot->folder = folderPath;
		if (shot->ready && !shot->png.empty())
		{
			gamestate::savegame::writeSavegamePreviewImage(folderPath, PREVIEW_FILE, shot->png);
		}
	};
	screenCaptureNextFrame([shot](std::unique_ptr<CapturedFrame> frame) {
		if (!frame)
		{
			return;
		}
		std::shared_ptr<CapturedFrame> captured(std::move(frame));
		std::thread([shot, captured]() {
			auto png = std::make_shared<std::vector<unsigned char>>(encodePreview(*captured));
			wzAsyncExecOnMainThread([shot, png]() {
				shot->ready = true;
				shot->png = std::move(*png);
				if (!shot->folder.empty() && !shot->png.empty())
				{
					gamestate::savegame::writeSavegamePreviewImage(shot->folder, PREVIEW_FILE, shot->png);
				}
			});
		}).detach();
	});
	return writePreview;
}

bool savePreviewReady()
{
	return !capturing && !encoded.empty();
}
