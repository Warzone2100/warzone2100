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
 *  Map browser data model: one entry type for installed maps and maps database entries, and the search and filters.
 *  No widgets and no game state (mapbrowserinstalled lists the installed maps).
 */

#ifndef __INCLUDED_SRC_MAPBROWSERMODEL_H__
#define __INCLUDED_SRC_MAPBROWSERMODEL_H__

#include "lib/framework/wzstring.h"

#include <wzmaplib/terrain_type.h>

#include <vector>
#include <cstddef>
#include <cstdint>
#include <string>

struct LEVEL_DATASET;

// Case- and normalization-folded copy of a string, for substring search
std::string mapBrowserFoldForSearch(const WzString& str);

enum class MapBrowserSource { Installed, Online };

// Per-player starting counts (the min and max across players, eq: all players equal)
struct MapPlayerCountRange
{
	uint32_t min = 0;
	uint32_t max = 0;
	bool eq = true;
};
struct MapStartCounts
{
	bool valid = false;
	MapPlayerCountRange units;
	MapPlayerCountRange structures;
	MapPlayerCountRange resourceExtractors;
	MapPlayerCountRange powerGenerators;
	MapPlayerCountRange regFactories;
	MapPlayerCountRange vtolFactories;
	MapPlayerCountRange cyborgFactories;
	MapPlayerCountRange researchCenters;
	MapPlayerCountRange defenseStructures;
};

struct MapBrowserEntry
{
	MapBrowserSource source = MapBrowserSource::Installed;
	WzString displayName;			// map name, without the techlevel prefix
	WzString author;				// empty until map metadata is loaded (async)
	int players = 0;
	bool starred = false;			// favorite (set by the browser from mapfavorites)
	bool isMapMod = false;
	// Known upfront for both sources (installed: CheckForRandom or the level info cache, online: the index),
	// and confirmed by analysis
	bool isScriptGenerated = false;
	MAP_TILESET tileset = MAP_TILESET::ARIZONA;	// guessed at enumeration, refined by analysis
	// Search keys folded by mapBrowserFoldForSearch(), set wherever displayName and author are set
	std::string foldedName;
	std::string foldedAuthor;
	// From the analysis (valid once detailsKnown, and never available when detailsLoaded is false: the map failed to parse)
	bool detailsKnown = false;
	bool detailsLoaded = false;
	uint32_t mapWidth = 0;
	uint32_t mapHeight = 0;
	uint32_t oilWellsTotal = 0;
	bool hasScavengers = false;
	bool balancedStart = false;
	MapStartCounts startCounts;		// the details pane's table (valid once analyzed, or from the index)
	WzString license;				// SPDX id(s), if known
	WzString createdDate;			// online index only
	// Installed maps: the level entry.
	// NOTE: buildMapList() invalidates it, so never hold it across a map list rebuild.
	LEVEL_DATASET *level = nullptr;
	// Online (maps database) entries:
	std::string hashHex;			// the map package's full sha256 (the asset and install-detection key)
	std::vector<std::string> downloadUrls;	// resolved primary and mirrors
	uint64_t downloadSize = 0;		// bytes
	std::string previewUrl;			// resolved preview.png URL
	bool onlineInstalledLocally = false;	// a local map with the same hash exists
};

// MARK: - Advanced filter dimensions

enum class MapSizeFilter { Any, Tiny, Small, Medium, Large };	// buckets over max(w, h) in tiles (maps are at most 255×255)
enum class MapOilFilter { Any, Low, Medium, High };					// oil wells per player
enum class MapScavengersFilter { Any, With, Without };
enum class MapBalanceFilter { Any, Balanced, Unbalanced };			// equal starts across players
enum class MapTypeFilter { Any, Normal, ScriptGenerated };
enum class MapTilesetFilter { Any, Arizona, Urban, Rockies };

// The buckets a value falls in (for the filters, and for labels)
MapSizeFilter mapSizeBucket(uint32_t mapWidth, uint32_t mapHeight);
MapOilFilter mapOilBucket(uint32_t oilWellsTotal, int players);

struct MapBrowserFilterState
{
	WzString searchText;
	int players = 0;				// 0 = any
	bool starredOnly = false;
	MapSizeFilter size = MapSizeFilter::Any;
	MapOilFilter oil = MapOilFilter::Any;
	MapScavengersFilter scavengers = MapScavengersFilter::Any;
	MapBalanceFilter balance = MapBalanceFilter::Any;
	MapTypeFilter mapType = MapTypeFilter::Any;
	MapTilesetFilter tileset = MapTilesetFilter::Any;

	// How many advanced filters are set (not "Any")
	size_t activeAdvancedCount() const;
};

struct MapBrowserFilterResult
{
	// Entries matching the filter, by search relevance while searching (otherwise in input order, which is alphabetical)
	std::vector<size_t> visibleIndices;
	// Entries hidden only because a set filter needs analysis that's still pending
	// (for the "analyzing..." status and on-demand scans)
	std::vector<size_t> pendingAnalysisIndices;
};

// Applies the filter. Search matches the name or author, ignoring case and normalization.
MapBrowserFilterResult filterMapBrowserEntries(const std::vector<MapBrowserEntry>& entries, const MapBrowserFilterState& filter);

#endif // __INCLUDED_SRC_MAPBROWSERMODEL_H__
