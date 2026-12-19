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
 *  Installed maps for the map browser: the level list as browser entries, the snapshots and results of the
 *  analysis worker's jobs, and the file operations that change the level list (delete, rescan).
 *  No widgets. Main thread only.
 */

#ifndef __INCLUDED_SRC_MAPBROWSERINSTALLED_H__
#define __INCLUDED_SRC_MAPBROWSERINSTALLED_H__

#include "mapbrowsermodel.h"
#include "mapthumbnailworker.h"

#include <nonstd/optional.hpp>

#include <string>
#include <vector>

struct LEVEL_DATASET;

// Guesses a level's tileset from its base dataset name (ARIZONA by default). Defined in multiint.cpp.
MAP_TILESET guessMapTilesetType(LEVEL_DATASET *psLevel);

// The tileset a level's WRFs load (their last TERTILES entry), else guessMapTilesetType()'s guess.
// It reads the WRF files, so it's for one level at a time, not a map list.
MAP_TILESET readLevelTileset(LEVEL_DATASET *psLevel);

// Every installed multiplayer map for the current tech level (any player count),
// sorted by display name (ignoring case), then player count.
// It goes through enumerateMultiMaps(), as the legacy map requester did, so it reads game.type and game.techLevel:
// it returns nothing unless game.type is LEVEL_TYPE::SKIRMISH (as in the skirmish and multiplayer lobbies).
std::vector<MapBrowserEntry> enumerateInstalledMapEntries();

// A snapshot of an installed entry for MapThumbnailWorker::request(), which never touches LEVEL_DATASET
// (nullopt for an entry without a level, ex. an online one)
nonstd::optional<MapMetadataJob> mapBrowserMakeMetadataJob(const MapBrowserEntry& entry, bool statsOnly, unsigned thumbnailMaxSize = MapDetailsResult::MAP_THUMBNAIL_MAX_SIZE);

// Copies a finished analysis into an entry.
// The upfront isScriptGenerated, and any author or license already known (ex. from the level info),
// stay when the analysis has none.
void mapBrowserApplyDetails(MapBrowserEntry& entry, const MapDetailsResult& result);

// The package hash the analysis cache's file index holds for an installed custom map, if its size and mtime
// still match (one PHYSFS_stat and one indexed query).
// Built-in maps never have a package hash. A map the index doesn't know yet gets one from a stats-only worker job
// (MapDetailsResult::packageHashHex), which also records it in the index.
nonstd::optional<std::string> mapBrowserLookupIndexedPackageHash(const MapBrowserEntry& entry);

// Whether the entry is a map package in the config folder, which the player may delete (built-in maps can't be)
bool mapBrowserCanDeleteInstalledMap(const MapBrowserEntry& entry);

enum class MapDeleteResult
{
	Deleted,
	NotDeletable,		// built-in or online entry
	IsSelectedMap,		// the lobby's current map (game.map)
	Failed				// PHYSFS_delete failed (logged)
};

// Deletes an installed map's package file.
// The level list still holds the map afterwards, until mapBrowserRescanInstalledMaps().
MapDeleteResult mapBrowserDeleteInstalledMap(const MapBrowserEntry& entry);

// Rebuilds the level list from disk (after a download, install or delete), as the host-transfer path does.
// It frees every LEVEL_DATASET, so every MapBrowserEntry::level is invalid afterwards and the entries must be listed
// again. Stop the analysis worker first, as its jobs were taken from those levels.
bool mapBrowserRescanInstalledMaps();

// The installed level for a package path (ex. MapDownloadResult::installedPath) after a rescan, or nullptr
LEVEL_DATASET *mapBrowserFindInstalledMap(const std::string& realFileName);

#endif // __INCLUDED_SRC_MAPBROWSERINSTALLED_H__
