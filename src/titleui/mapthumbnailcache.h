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

#ifndef __INCLUDED_SRC_TITLEUI_MAPTHUMBNAILCACHE_H__
#define __INCLUDED_SRC_TITLEUI_MAPTHUMBNAILCACHE_H__

/**
 * Map thumbnails and previews as textures, for the menus.
 *
 * Images are stored by a key (an installed map's level name, or "online:<hash>" for a map in the online database,
 * with ":full" after it for a details pane's full-size preview) and turned into a texture the first time one is
 * drawn. The images stay (so a texture can be made again after releaseTextures()) up to a limit in bytes, and the
 * textures up to a count: past either, the least recently drawn go first. Main thread only.
 */

#include "lib/ivis_opengl/pietypes.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

namespace gfx_api
{
	struct texture;
}

class MapThumbnailCache
{
public:
	static MapThumbnailCache &instance();

	/// Stores an image for the key (taking it, scaled down to 256 pixels if larger), in place of any it had. An empty
	/// image records that there is none
	void store(const std::string &key, iV_Image &&image);
	/// Whether the key has an image or a texture, or is known to have none
	bool known(const std::string &key) const;
	/// The key's texture (made from its image if need be), or nullptr. Counts as a use. `width` and `height` get the image's size
	gfx_api::texture *texture(const std::string &key, unsigned &width, unsigned &height);

	/// Frees the textures (the images stay)
	void releaseTextures();
	/// Frees everything
	void clear();

	size_t textureCount() const;
	size_t imageCount() const;

private:
	struct Item
	{
		iV_Image image;
		std::unique_ptr<gfx_api::texture> texture;
		unsigned width = 0;
		unsigned height = 0;
		uint64_t lastUsed = 0;
		bool none = false;
	};
	void trim();

	std::unordered_map<std::string, Item> items;
	uint64_t useCounter = 0;
};

#endif // __INCLUDED_SRC_TITLEUI_MAPTHUMBNAILCACHE_H__
