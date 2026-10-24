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

#ifndef __INCLUDED_SRC_TITLEUI_MAPBROWSER_H__
#define __INCLUDED_SRC_TITLEUI_MAPBROWSER_H__

/**
 * The map browser: a dialog over the lobby for choosing a map. The Installed tab lists the maps on disk, the Online
 * tab the maps database (maps.wz2100.net), as rows or a grid, with search, a player count, starred maps and filters by
 * size, oil, scavengers, starts, type and tileset. The details pane shows the highlighted map.
 * An online map downloads in place and is chosen when it's installed.
 *
 * The maps' details and thumbnails come from a worker thread (MapThumbnailWorker) and the maps database's requests,
 * and their thumbnails stay in the MapThumbnailCache while the game runs.
 */

#include "lib/framework/wzstring.h"

#include <functional>
#include <memory>
#include <string>

struct LEVEL_DATASET;
struct W_SCREEN;

struct MapBrowserRequest
{
	/// What the map is for, shown over the title (ex. "Skirmish")
	WzString context;
	/// The player count it filters by at first (0: any)
	int players = 0;
	/// The level name of the map lit at first, if it's listed
	std::string currentMap;
	/// Whether the Online tab shows
	bool allowOnline = true;
	/// A map was chosen (an installed map, or one just downloaded). True closes the browser, false keeps it open (the
	/// map was refused)
	std::function<bool (LEVEL_DATASET *level)> onSelect;
	/// The browser closed, with a map chosen or not
	std::function<void ()> onClose;
};

/// Opens the browser over a screen (the top one if none). Nothing happens if it's open
void mapBrowserOpen(const MapBrowserRequest &request, const std::shared_ptr<W_SCREEN> &over = nullptr);
void mapBrowserClose();
bool mapBrowserIsOpen();
/// Closes the browser and frees the thumbnails (at shutdown, while the renderer is up)
void mapBrowserShutdown();

#endif // __INCLUDED_SRC_TITLEUI_MAPBROWSER_H__
