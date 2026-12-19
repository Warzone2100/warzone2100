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
 *  Installed maps for the map browser (see mapbrowserinstalled.h).
 */

#include "mapbrowserinstalled.h"

#include "lib/framework/file.h"
#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"

#include "init.h"		// CheckForMod, CheckForRandom, rebuildSearchPath, buildMapList
#include "levels.h"
#include "map.h"		// tilesetDirectory
#include "mapgencachedb.h"
#include "multiplay.h"	// game

#include <algorithm>
#include <iomanip>
#include <sstream>

using nonstd::optional;
using nonstd::nullopt;

MAP_TILESET readLevelTileset(LEVEL_DATASET *psLevel)
{
	optional<MAP_TILESET> found;
	const LEVEL_DATASET *sources[] = {psLevel->psBaseData, psLevel};
	for (const LEVEL_DATASET *data : sources)
	{
		if (data == nullptr)
		{
			continue;
		}
		for (const std::string &file : data->apDataFiles)
		{
			std::vector<char> buffer;
			if (!strEndsWith(file, ".wrf") || !PHYSFS_exists(file.c_str()) || !loadFileToBufferVector(file.c_str(), buffer, false, true))
			{
				continue;
			}
			std::istringstream lines(buffer.data());
			std::string line;
			std::string directory;
			while (std::getline(lines, line))
			{
				std::istringstream words(line);
				std::string keyword;
				std::string type;
				std::string name;
				if (!(words >> keyword))
				{
					continue;
				}
				if (keyword == "directory" && words >> std::quoted(name))
				{
					directory = name;
				}
				else if (keyword == "file" && words >> type >> std::quoted(name) && type == "TERTILES")
				{
					for (MAP_TILESET tileset : {MAP_TILESET::ARIZONA, MAP_TILESET::URBAN, MAP_TILESET::ROCKIES})
					{
						if (directory + "/" + name == tilesetDirectory(tileset))
						{
							found = tileset;
						}
					}
				}
			}
		}
	}
	return found.has_value() ? found.value() : guessMapTilesetType(psLevel);
}

std::vector<MapBrowserEntry> enumerateInstalledMapEntries()
{
	LEVEL_LIST levels = enumerateMultiMaps(game.techLevel, 0 /* any player count */);
	std::vector<MapBrowserEntry> results;
	std::vector<std::pair<WzString, size_t>> sortKeys;	// (lowercased once, before the sort)
	results.reserve(levels.size());
	sortKeys.reserve(levels.size());
	for (auto mapData : levels)
	{
		MapBrowserEntry entry;
		entry.displayName = WzString::fromUtf8(mapNameWithoutTechlevel(mapData->pName.c_str()));
		entry.players = mapData->players;
		entry.isMapMod = CheckForMod(mapData->realFileName);
		entry.isScriptGenerated = CheckForRandom(mapData->realFileName, mapData->apDataFiles[0].c_str());
		entry.tileset = guessMapTilesetType(mapData);
		entry.foldedName = mapBrowserFoldForSearch(entry.displayName);
		entry.level = mapData;
		sortKeys.emplace_back(entry.displayName.toLower(), results.size());
		results.push_back(std::move(entry));
	}
	std::sort(sortKeys.begin(), sortKeys.end(), [&results](const std::pair<WzString, size_t>& a, const std::pair<WzString, size_t>& b) {
		int nameCompare = a.first.compare(b.first);
		if (nameCompare != 0)
		{
			return nameCompare < 0;
		}
		return results[a.second].players < results[b.second].players;
	});
	std::vector<MapBrowserEntry> sorted;
	sorted.reserve(results.size());
	for (const auto& key : sortKeys)
	{
		sorted.push_back(std::move(results[key.second]));
	}
	return sorted;
}

optional<MapMetadataJob> mapBrowserMakeMetadataJob(const MapBrowserEntry& entry, bool statsOnly, unsigned thumbnailMaxSize)
{
	if (entry.source != MapBrowserSource::Installed || entry.level == nullptr)
	{
		return nullopt;
	}
	const LEVEL_DATASET *level = entry.level;
	MapMetadataJob job;
	job.levelName = level->pName;
	job.realFileName = (level->realFileName != nullptr) ? level->realFileName : "";
	if (level->game >= 0 && level->game < LEVEL_MAXFILES)
	{
		job.levelFilePath = level->apDataFiles[level->game];
	}
	job.players = static_cast<uint8_t>(entry.players);
	job.tilesetGuess = entry.tileset;
	job.statsOnly = statsOnly;
	job.thumbnailMaxSize = thumbnailMaxSize;
	return job;
}

void mapBrowserApplyDetails(MapBrowserEntry& entry, const MapDetailsResult& result)
{
	entry.detailsKnown = true;
	entry.detailsLoaded = result.loaded;
	entry.mapWidth = result.mapWidth;
	entry.mapHeight = result.mapHeight;
	entry.oilWellsTotal = result.oilWellsTotal;
	entry.hasScavengers = result.hasScavengers;
	entry.balancedStart = result.balancedStart;
	entry.isScriptGenerated = entry.isScriptGenerated || result.isScriptGenerated; // (a failed parse keeps the upfront value)
	entry.startCounts = result.startCounts;
	entry.tileset = result.tileset;
	if (entry.license.isEmpty())
	{
		entry.license = result.license;
	}
	if (entry.author.isEmpty())
	{
		entry.author = result.author;
		entry.foldedAuthor = mapBrowserFoldForSearch(entry.author);
	}
}

optional<std::string> mapBrowserLookupIndexedPackageHash(const MapBrowserEntry& entry)
{
	// Only a custom map package can match a maps database hash (the hash of the .wz file itself)
	if (entry.source != MapBrowserSource::Installed || entry.level == nullptr || entry.level->realFileName == nullptr)
	{
		return nullopt;
	}
	WzMapGenCacheDB *cacheDB = mapGenCacheDB();
	if (cacheDB == nullptr)
	{
		return nullopt;
	}
	PHYSFS_Stat metaData;
	if (PHYSFS_stat(entry.level->realFileName, &metaData) == 0)
	{
		return nullopt; // (deleted while the lobby is open)
	}
	return cacheDB->findFileHash(entry.level->realFileName, static_cast<int64_t>(metaData.filesize), static_cast<int64_t>(metaData.modtime));
}

bool mapBrowserCanDeleteInstalledMap(const MapBrowserEntry& entry)
{
	return entry.source == MapBrowserSource::Installed && entry.level != nullptr && entry.level->realFileName != nullptr;
}

MapDeleteResult mapBrowserDeleteInstalledMap(const MapBrowserEntry& entry)
{
	if (!mapBrowserCanDeleteInstalledMap(entry))
	{
		return MapDeleteResult::NotDeletable;
	}
	if (entry.level->pName == game.map)
	{
		return MapDeleteResult::IsSelectedMap;
	}
	const char *mapFilePath = entry.level->realFileName;
	if (PHYSFS_delete(mapFilePath) == 0)
	{
		debug(LOG_ERROR, "Failed to delete map file: %s (%s)", mapFilePath, WZ_PHYSFS_getLastError());
		return MapDeleteResult::Failed;
	}
	debug(LOG_INFO, "Deleted map: %s", mapFilePath);
	return MapDeleteResult::Deleted;
}

bool mapBrowserRescanInstalledMaps()
{
	// The map list rescan of the host-transfer path (multiopt.cpp: recvOptions)
	levShutDown();
	levInitialise();
	rebuildSearchPath(mod_multiplay, true);
	if (!buildMapList())
	{
		debug(LOG_ERROR, "buildMapList failed");
		return false;
	}
	return true;
}

LEVEL_DATASET *mapBrowserFindInstalledMap(const std::string& realFileName)
{
	if (realFileName.empty())
	{
		return nullptr;
	}
	return levFindDataSetByRealFileName(realFileName.c_str(), nullptr);
}
