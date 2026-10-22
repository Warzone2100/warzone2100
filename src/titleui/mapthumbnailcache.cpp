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

#include "mapthumbnailcache.h"

#include "lib/ivis_opengl/gfx_api.h"

#include <algorithm>
#include <vector>

static constexpr size_t MAX_TEXTURES = 160;
static constexpr size_t MAX_IMAGE_BYTES = 24 * 1024 * 1024;
static constexpr int MAX_IMAGE_SIZE = 256;

static size_t imageBytes(const iV_Image &image)
{
	return static_cast<size_t>(image.width()) * image.height() * image.channels();
}

MapThumbnailCache &MapThumbnailCache::instance()
{
	static MapThumbnailCache cache;
	return cache;
}

void MapThumbnailCache::store(const std::string &key, iV_Image &&image)
{
	if (static_cast<int>(std::max(image.width(), image.height())) > MAX_IMAGE_SIZE)
	{
		image.scale_image_max_size(MAX_IMAGE_SIZE, MAX_IMAGE_SIZE);
	}
	Item &item = items[key];
	item.texture.reset();
	item.width = image.width();
	item.height = image.height();
	item.none = item.width == 0 || item.height == 0;
	item.image = std::move(image);
	item.lastUsed = ++useCounter;
	// (here, between frames, never while drawing: a texture drawn this frame isn't freed under it)
	trim();
}

bool MapThumbnailCache::known(const std::string &key) const
{
	return items.find(key) != items.end();
}

gfx_api::texture *MapThumbnailCache::texture(const std::string &key, unsigned &width, unsigned &height)
{
	auto it = items.find(key);
	if (it == items.end() || it->second.none)
	{
		return nullptr;
	}
	Item &item = it->second;
	item.lastUsed = ++useCounter;
	width = item.width;
	height = item.height;
	if (!item.texture && item.image.width() > 0)
	{
		iV_Image copy;
		if (!copy.duplicate(item.image))
		{
			return nullptr;
		}
		item.texture.reset(gfx_api::context::get().loadTextureFromUncompressedImage(std::move(copy), gfx_api::texture_type::user_interface, "mem::map_thumbnail"));
	}
	return item.texture.get();
}

void MapThumbnailCache::trim()
{
	std::vector<std::pair<uint64_t, Item *>> textureHolders;
	for (auto &pair : items)
	{
		if (pair.second.texture)
		{
			textureHolders.emplace_back(pair.second.lastUsed, &pair.second);
		}
	}
	if (textureHolders.size() > MAX_TEXTURES)
	{
		std::sort(textureHolders.begin(), textureHolders.end(), [](const std::pair<uint64_t, Item *> &a, const std::pair<uint64_t, Item *> &b) { return a.first < b.first; });
		for (size_t i = 0; i < textureHolders.size() - MAX_TEXTURES; ++i)
		{
			textureHolders[i].second->texture.reset();
		}
	}
	// An item with neither image nor texture is forgotten, so it's asked for again when it next shows
	std::vector<std::pair<uint64_t, std::string>> imageHolders;
	size_t bytes = 0;
	for (const auto &pair : items)
	{
		if (pair.second.image.width() > 0)
		{
			imageHolders.emplace_back(pair.second.lastUsed, pair.first);
			bytes += imageBytes(pair.second.image);
		}
	}
	if (bytes > MAX_IMAGE_BYTES)
	{
		std::sort(imageHolders.begin(), imageHolders.end());
		for (size_t i = 0; i < imageHolders.size() && bytes > MAX_IMAGE_BYTES; ++i)
		{
			auto it = items.find(imageHolders[i].second);
			bytes -= imageBytes(it->second.image);
			items.erase(it);
		}
	}
}

void MapThumbnailCache::releaseTextures()
{
	for (auto &pair : items)
	{
		pair.second.texture.reset();
	}
}

void MapThumbnailCache::clear()
{
	items.clear();
}

size_t MapThumbnailCache::textureCount() const
{
	return static_cast<size_t>(std::count_if(items.begin(), items.end(), [](const std::pair<const std::string, Item> &pair) { return pair.second.texture != nullptr; }));
}

size_t MapThumbnailCache::imageCount() const
{
	return static_cast<size_t>(std::count_if(items.begin(), items.end(), [](const std::pair<const std::string, Item> &pair) { return pair.second.image.width() > 0; }));
}
