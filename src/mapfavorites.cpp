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
 *  Persistent starred maps (see mapfavorites.h).
 */

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "mapfavorites.h"

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"

#include <unordered_set>
#include <vector>

using json = nlohmann::json;

#define WZ_MAPFAVORITES_PATH		"favoriteMaps.json"
#define WZ_MAPFAVORITES_VERSION		1
#define WZ_MAPFAVORITES_MAX_SIZE	(1 << 20)	// the largest file read (1 MB)

struct FavoriteMapRecord
{
	std::string name;		// display name (without the techlevel prefix)
	std::string hash;		// the package's full sha256 in hex, or empty
};

static std::vector<FavoriteMapRecord> favoriteRecords;
static std::unordered_set<std::string> starredNames;
static std::unordered_set<std::string> starredHashes;
static bool favoritesLoaded = false;

static void rebuildLookupSets()
{
	starredNames.clear();
	starredHashes.clear();
	for (const auto& record : favoriteRecords)
	{
		if (!record.name.empty())
		{
			starredNames.insert(record.name);
		}
		if (!record.hash.empty())
		{
			starredHashes.insert(record.hash);
		}
	}
}

static void loadFavorites()
{
	if (favoritesLoaded)
	{
		return;
	}
	favoritesLoaded = true;
	if (!PHYSFS_exists(WZ_MAPFAVORITES_PATH))
	{
		return;
	}
	PHYSFS_file *fileHandle = PHYSFS_openRead(WZ_MAPFAVORITES_PATH);
	if (fileHandle == nullptr)
	{
		return;
	}
	PHYSFS_sint64 fileSize = PHYSFS_fileLength(fileHandle);
	if (fileSize <= 0 || fileSize > WZ_MAPFAVORITES_MAX_SIZE)
	{
		PHYSFS_close(fileHandle);
		return;
	}
	std::string data;
	data.resize(static_cast<size_t>(fileSize));
	bool readOk = (WZ_PHYSFS_readBytes(fileHandle, &data[0], static_cast<PHYSFS_uint32>(fileSize)) == fileSize);
	PHYSFS_close(fileHandle);
	if (!readOk)
	{
		debug(LOG_ERROR, "Failed to read %s", WZ_MAPFAVORITES_PATH);
		return;
	}
	try
	{
		json root = json::parse(data);
		for (const auto& mapEntry : root.at("maps"))
		{
			FavoriteMapRecord record;
			record.name = mapEntry.value("name", std::string());
			record.hash = mapEntry.value("hash", std::string());
			if (record.name.empty() && record.hash.empty())
			{
				continue;
			}
			favoriteRecords.push_back(std::move(record));
		}
	}
	catch (const std::exception& e)
	{
		// (read as empty: the next star rewrites the file)
		debug(LOG_ERROR, "Failed to parse %s: %s", WZ_MAPFAVORITES_PATH, e.what());
		favoriteRecords.clear();
	}
	rebuildLookupSets();
}

static void saveFavorites()
{
	json maps = json::array();
	for (const auto& record : favoriteRecords)
	{
		json mapEntry = json::object();
		mapEntry["name"] = record.name;
		if (!record.hash.empty())
		{
			mapEntry["hash"] = record.hash;
		}
		maps.push_back(std::move(mapEntry));
	}
	json root = json::object();
	root["version"] = WZ_MAPFAVORITES_VERSION;
	root["maps"] = std::move(maps);
	std::string data = root.dump(2, ' ', true, json::error_handler_t::replace);
	PHYSFS_file *fileHandle = PHYSFS_openWrite(WZ_MAPFAVORITES_PATH);
	if (fileHandle == nullptr)
	{
		debug(LOG_ERROR, "Failed to open %s for writing: %s", WZ_MAPFAVORITES_PATH, WZ_PHYSFS_getLastError());
		return;
	}
	if (WZ_PHYSFS_writeBytes(fileHandle, data.data(), static_cast<PHYSFS_uint32>(data.size())) != static_cast<PHYSFS_sint64>(data.size()))
	{
		debug(LOG_ERROR, "Failed to write %s", WZ_MAPFAVORITES_PATH);
	}
	PHYSFS_close(fileHandle);
}

bool mapFavorites_isStarred(const WzString& displayName, const std::string& hashHex)
{
	loadFavorites();
	if (!hashHex.empty() && starredHashes.count(hashHex) > 0)
	{
		return true;
	}
	std::string name = displayName.toUtf8();
	return !name.empty() && starredNames.count(name) > 0;
}

void mapFavorites_setStarred(const WzString& displayName, const std::string& hashHex, bool starred)
{
	loadFavorites();
	std::string name = displayName.toUtf8();
	// Every record matching by name or hash goes (starring adds one record back with both)
	favoriteRecords.erase(std::remove_if(favoriteRecords.begin(), favoriteRecords.end(),
		[&name, &hashHex](const FavoriteMapRecord& record) {
			return (!name.empty() && record.name == name)
				|| (!hashHex.empty() && record.hash == hashHex);
		}), favoriteRecords.end());
	if (starred)
	{
		favoriteRecords.push_back({name, hashHex});
	}
	rebuildLookupSets();
	saveFavorites();
}

void mapFavorites_recordHashForName(const WzString& displayName, const std::string& hashHex)
{
	loadFavorites();
	std::string name = displayName.toUtf8();
	if (name.empty() || hashHex.empty())
	{
		return;
	}
	bool changed = false;
	for (auto& record : favoriteRecords)
	{
		if (record.name == name && record.hash.empty())
		{
			record.hash = hashHex;
			changed = true;
		}
	}
	if (changed)
	{
		rebuildLookupSets();
		saveFavorites();
	}
}
