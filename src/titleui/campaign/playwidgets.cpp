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

#include "playwidgets.h"

#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/png_util.h"
#include "lib/widget/form.h"

#include "../mainmenu.h"
#include "../menu/menuframe.h"
#include "../../activity.h"
#include "../../hci.h"
#include "../../levels.h"
#include "../../mapbrowserinstalled.h"
#include "../../mapthumbnailworker.h"

#include <algorithm>
#include <cmath>

/// The size map thumbnails are made at (they fill the details' preview)
static constexpr unsigned MAP_THUMBNAIL_SIZE = 256;

WzString playFromUtf8(const std::string &text)
{
	return WzString::fromUtf8(text);
}

bool playShownOnScreen(const std::shared_ptr<WIDGET> &widget)
{
	for (WIDGET *at = widget.get(); at != nullptr; at = at->parent().get())
	{
		if (!at->visible())
		{
			return false;
		}
	}
	return widget != nullptr;
}

std::string playFormatDuration(int seconds)
{
	seconds = std::max(0, seconds);
	const int hours = seconds / 3600;
	const int minutes = (seconds / 60) % 60;
	if (hours > 0)
	{
		return astringf("%d:%02d:%02d", hours, minutes, seconds % 60);
	}
	return astringf("%d:%02d", minutes, seconds % 60);
}

// MARK: - Images

PlayImage::PlayImage() = default;
PlayImage::PlayImage(PlayImage &&other) = default;
PlayImage &PlayImage::operator=(PlayImage &&other) = default;
PlayImage::~PlayImage() = default;

static PlayImage imageFromPixels(iV_Image &&pixels, const char *name)
{
	PlayImage image;
	const int width = static_cast<int>(pixels.width());
	const int height = static_cast<int>(pixels.height());
	if (width <= 0 || height <= 0)
	{
		return image;
	}
	image.texture.reset(gfx_api::context::get().loadTextureFromUncompressedImage(std::move(pixels), gfx_api::texture_type::user_interface, name));
	if (image.texture)
	{
		image.width = width;
		image.height = height;
	}
	return image;
}

PlayImage playLoadImage(const std::vector<unsigned char> &pngData)
{
	iV_Image pixels;
	if (pngData.empty() || !iV_loadImage_PNG(pngData, &pixels).noError())
	{
		return PlayImage();
	}
	return imageFromPixels(std::move(pixels), "mem::play_image");
}

PlayImage playLoadImageFile(const char *path)
{
	iV_Image pixels;
	if (!iV_loadImage_PNG2(path, pixels, true, true))
	{
		return PlayImage();
	}
	return imageFromPixels(std::move(pixels), path);
}

void playDrawImageCover(const PlayImage *image, const WzRect &rect, MenuSkin &skin, MenuIcon placeholder, float focusY)
{
	if (rect.width() <= 0 || rect.height() <= 0)
	{
		return;
	}
	if (image == nullptr || !image->valid())
	{
		pie_UniTransBoxFill(static_cast<float>(rect.left()), static_cast<float>(rect.top()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), skin.colors().well);
		const int size = std::min(rect.height() / 2, skin.metrics().iconSize);
		skin.drawIcon(placeholder, WzRect(rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().label);
		return;
	}
	const float scale = std::max(static_cast<float>(rect.width()) / static_cast<float>(image->width), static_cast<float>(rect.height()) / static_cast<float>(image->height));
	const float w = static_cast<float>(image->width) * scale;
	const float h = static_cast<float>(image->height) * scale;
	const int x = rect.x() + static_cast<int>(std::floor((static_cast<float>(rect.width()) - w) / 2.f));
	const int y = rect.y() + static_cast<int>(std::floor((static_cast<float>(rect.height()) - h) * std::max(0.f, std::min(1.f, focusY))));
	pie_PushUIClip(rect);
	iV_DrawImageAnisotropic(*image->texture, Vector2i(x, y), Vector2f(0.f, 0.f), Vector2f(w, h), 0.f, pal_RGBA(255, 255, 255, 255));
	pie_PopUIClip();
}

// MARK: - Map thumbnails

std::shared_ptr<PlayMapThumbnails> PlayMapThumbnails::make(const OnArrived &onArrived)
{
	auto thumbnails = std::make_shared<PlayMapThumbnails>();
	thumbnails->onArrived = onArrived;
	return thumbnails;
}

PlayMapThumbnails::~PlayMapThumbnails() = default;

const PlayImage *PlayMapThumbnails::thumbnail(const std::string &levelName, bool ask)
{
	auto it = images.find(levelName);
	if (it != images.end())
	{
		return &it->second;
	}
	if (ask)
	{
		request(levelName);
	}
	return nullptr;
}

void PlayMapThumbnails::request(const std::string &levelName)
{
	if (levelName.empty() || asked.count(levelName) || missing.count(levelName))
	{
		return;
	}
	LEVEL_DATASET *level = levFindDataSet(levelName.c_str());
	if (level == nullptr || level->game < 0 || level->game >= LEVEL_MAXFILES || level->apDataFiles[level->game].empty())
	{
		missing.insert(levelName);
		return;
	}
	MapMetadataJob job;
	job.levelName = levelName;
	job.realFileName = level->realFileName != nullptr ? level->realFileName : "";
	job.levelFilePath = level->apDataFiles[level->game];
	job.players = static_cast<uint8_t>(std::max<int>(0, level->players));
	job.tilesetGuess = readLevelTileset(level);
	job.thumbnailMaxSize = MAP_THUMBNAIL_SIZE;
	if (!worker)
	{
		std::weak_ptr<PlayMapThumbnails> weakSelf = shared_from_this();
		worker = std::make_unique<MapThumbnailWorker>([weakSelf](std::shared_ptr<MapDetailsResult> result) {
			if (auto self = weakSelf.lock())
			{
				self->deliver(*result);
			}
		});
	}
	asked.insert(levelName);
	worker->request(job, true);
}

void PlayMapThumbnails::deliver(MapDetailsResult &result)
{
	asked.erase(result.levelName);
	PlayImage image;
	if (result.loaded)
	{
		image = imageFromPixels(std::move(result.thumbnail), "mem::play_map_thumbnail");
	}
	if (!image.valid())
	{
		missing.insert(result.levelName);
		return;
	}
	images[result.levelName] = std::move(image);
	if (onArrived)
	{
		onArrived(result.levelName);
	}
}

// MARK: - The title UI

WzPlayTitleUI::WzPlayTitleUI(std::shared_ptr<WzTitleUI> parent)
	: parent(parent)
{
	screen = W_SCREEN::make();
}

void WzPlayTitleUI::start()
{
	if (frame)
	{
		return;
	}
	intRemoveReticule();
	ActivityManager::instance().navigateToMenu(activityName());
	frame = makeFrame();
	screen->psForm->attach(frame);
}

TITLECODE WzPlayTitleUI::run()
{
	widgRunScreen(screen);
	return TITLECODE_CONTINUE;
}

void WzPlayTitleUI::render()
{
	widgDisplayScreen(screen);
}

void WzPlayTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	screen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

void WzPlayTitleUI::goBack()
{
	changeTitleUI(parent ? parent : std::make_shared<WzMainMenuTitleUI>());
}
