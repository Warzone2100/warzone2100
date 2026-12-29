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

// Unit tests for the map browser's data layer that needs no game state: the search relevance score
// (src/stringrelevance.cpp), the search and filter model (src/mapbrowsermodel.cpp) and starred maps
// (src/mapfavorites.cpp).
// Build with -DWZ_BUILD_MAPBROWSER_TEST=ON (target: mapbrowser_test). Exits nonzero on failure.

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"

#include "mapbrowsermodel.h"
#include "mapfavorites.h"
#include "stringrelevance.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// Stubs for the SDL-backend symbols framework/debug.cpp references (as in tests/framework_linktest.cpp)
bool wzIsFullscreen()
{
	return false;
}

bool wzChangeWindowMode(WINDOW_MODE, bool)
{
	return true;
}

void wzDisplayDialog(DialogType, const char*, const char*)
{
}

// Thread stubs for framework/background_tasks.cpp, which debug.cpp pulls in (no background task runs here)
WZ_THREAD* wzThreadCreate(int (*)(void*), void*, const char*)
{
	return nullptr;
}

int wzThreadJoin(WZ_THREAD*)
{
	return 0;
}

void wzThreadStart(WZ_THREAD*)
{
}

void wzThreadDetach(WZ_THREAD*)
{
}

static int failures = 0;
static int checks = 0;

#define CHECK_TRUE(cond, ...) \
	do { \
		checks++; \
		if (!(cond)) { \
			failures++; \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__); \
			std::printf("\n"); \
		} \
	} while (0)

#define CHECK_EQ(actual, expected, ...) \
	do { \
		checks++; \
		long long a_ = (long long)(actual), e_ = (long long)(expected); \
		if (a_ != e_) { \
			failures++; \
			std::printf("FAIL %s:%d: %lld != %lld: ", __FILE__, __LINE__, a_, e_); \
			std::printf(__VA_ARGS__); \
			std::printf("\n"); \
		} \
	} while (0)

// MARK: - Helpers

static MapBrowserEntry makeEntry(const char *name, int players, const char *author = "")
{
	MapBrowserEntry entry;
	entry.displayName = WzString::fromUtf8(name);
	entry.author = WzString::fromUtf8(author);
	entry.foldedName = mapBrowserFoldForSearch(entry.displayName);
	entry.foldedAuthor = mapBrowserFoldForSearch(entry.author);
	entry.players = players;
	return entry;
}

static MapBrowserEntry makeAnalyzedEntry(const char *name, int players, uint32_t size, uint32_t oil, bool scavengers, bool balanced)
{
	MapBrowserEntry entry = makeEntry(name, players);
	entry.detailsKnown = true;
	entry.detailsLoaded = true;
	entry.mapWidth = size;
	entry.mapHeight = size;
	entry.oilWellsTotal = oil;
	entry.hasScavengers = scavengers;
	entry.balancedStart = balanced;
	return entry;
}

static std::vector<std::string> visibleNames(const std::vector<MapBrowserEntry>& entries, const MapBrowserFilterResult& result)
{
	std::vector<std::string> names;
	for (size_t idx : result.visibleIndices)
	{
		names.push_back(entries[idx].displayName.toUtf8());
	}
	return names;
}

static std::string joined(const std::vector<std::string>& names)
{
	std::string out;
	for (const auto& name : names)
	{
		if (!out.empty())
		{
			out += ",";
		}
		out += name;
	}
	return out;
}

#define CHECK_NAMES(entries, result, expected) \
	do { \
		std::string actual_ = joined(visibleNames(entries, result)); \
		CHECK_TRUE(actual_ == (expected), "visible: \"%s\", expected \"%s\"", actual_.c_str(), (expected)); \
	} while (0)

// MARK: - stringRelevance

static void testStringRelevance()
{
	CHECK_TRUE(stringRelevance("Startup", "Startup") > stringRelevance("Startup", "startup"), "exact case beats folded case");
	CHECK_TRUE(stringRelevance("Startup", "startup") > stringRelevance("Startup", "stup"), "a full match beats a partial one");
	CHECK_TRUE(stringRelevance("Startup", "start") > stringRelevance("Rush", "start"), "a match beats no match");
	CHECK_EQ(stringRelevance("", ""), 0, "empty strings");
	// Inputs past the matrix cap score 0 instead of allocating
	CHECK_EQ(stringRelevance(std::string(20000, 'a'), "a"), 0, "oversized input");
}

// MARK: - Folding and buckets

static void testFoldAndBuckets()
{
	CHECK_TRUE(mapBrowserFoldForSearch(WzString::fromUtf8("NTW")) == "ntw", "folds case");
	// Precomposed é and e + combining acute fold to the same key
	CHECK_TRUE(mapBrowserFoldForSearch(WzString::fromUtf8("Caf\xC3\xA9")) == mapBrowserFoldForSearch(WzString::fromUtf8("cafe\xCC\x81")), "folds normalization");

	CHECK_TRUE(mapSizeBucket(64, 10) == MapSizeFilter::Tiny, "64 is tiny");
	CHECK_TRUE(mapSizeBucket(10, 65) == MapSizeFilter::Small, "the larger side decides");
	CHECK_TRUE(mapSizeBucket(128, 128) == MapSizeFilter::Small, "128 is small");
	CHECK_TRUE(mapSizeBucket(192, 1) == MapSizeFilter::Medium, "192 is medium");
	CHECK_TRUE(mapSizeBucket(255, 255) == MapSizeFilter::Large, "255 is large");

	CHECK_TRUE(mapOilBucket(24, 2) == MapOilFilter::Low, "12 per player is low");
	CHECK_TRUE(mapOilBucket(26, 2) == MapOilFilter::Medium, "13 per player is medium");
	CHECK_TRUE(mapOilBucket(70, 2) == MapOilFilter::High, "35 per player is high");
	CHECK_TRUE(mapOilBucket(5, 0) == MapOilFilter::Low, "no players counts the total");

	MapBrowserFilterState filter;
	CHECK_EQ(filter.activeAdvancedCount(), 0, "nothing active");
	filter.size = MapSizeFilter::Large;
	filter.tileset = MapTilesetFilter::Urban;
	filter.searchText = WzString::fromUtf8("x");
	filter.players = 4;
	CHECK_EQ(filter.activeAdvancedCount(), 2, "only the advanced dimensions count");
}

// MARK: - Filtering

static void testBasicFilters()
{
	std::vector<MapBrowserEntry> entries = {
		makeEntry("Basingstoke", 4),
		makeEntry("Highground", 2),
		makeEntry("Rush", 4, "Pumpkin"),
		makeEntry("Startup", 8),
	};
	entries[1].starred = true;
	entries[3].starred = true;
	entries[3].tileset = MAP_TILESET::URBAN;

	MapBrowserFilterState filter;
	auto result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Highground,Startup,Basingstoke,Rush");	// starred first, order kept within groups
	CHECK_EQ(result.pendingAnalysisIndices.size(), 0, "nothing pending");

	filter.players = 4;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Basingstoke,Rush");

	filter = MapBrowserFilterState();
	filter.starredOnly = true;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Highground,Startup");

	filter = MapBrowserFilterState();
	filter.tileset = MapTilesetFilter::Urban;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Startup");

	filter = MapBrowserFilterState();
	filter.mapType = MapTypeFilter::ScriptGenerated;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "");
	entries[0].isScriptGenerated = true;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Basingstoke");	// known upfront, so never pending
	CHECK_EQ(result.pendingAnalysisIndices.size(), 0, "map type needs no analysis");
}

static void testSearch()
{
	std::vector<MapBrowserEntry> entries = {
		makeEntry("Bananas", 2),
		makeEntry("NTW", 8),
		makeEntry("Rush", 4, "Pumpkin"),
		makeEntry("Startup", 8),
		makeEntry("Ultimate Startup", 8),
	};
	entries[4].starred = true;

	MapBrowserFilterState filter;
	filter.searchText = WzString::fromUtf8("startup");
	auto result = filterMapBrowserEntries(entries, filter);
	// Substring matches only, ordered by relevance (not starred first)
	CHECK_NAMES(entries, result, "Startup,Ultimate Startup");

	filter.searchText = WzString::fromUtf8("PUMP");
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Rush");	// matches the author

	filter.searchText = WzString::fromUtf8("ntw");
	filter.players = 4;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "");	// search and players compose
}

static void testAnalysisFilters()
{
	std::vector<MapBrowserEntry> entries = {
		makeAnalyzedEntry("Big", 2, 250, 100, true, true),
		makeAnalyzedEntry("Small", 2, 60, 20, false, false),
		makeEntry("Unknown", 2),
		makeAnalyzedEntry("Broken", 2, 0, 0, false, false),
	};
	entries[3].detailsLoaded = false;

	MapBrowserFilterState filter;
	filter.size = MapSizeFilter::Large;
	auto result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Big");
	CHECK_EQ(result.pendingAnalysisIndices.size(), 1, "the unanalyzed map is pending");
	CHECK_EQ(result.pendingAnalysisIndices.empty() ? -1 : (long long)result.pendingAnalysisIndices[0], 2, "pending index");

	filter = MapBrowserFilterState();
	filter.oil = MapOilFilter::Low;
	filter.scavengers = MapScavengersFilter::Without;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "Small");	// the broken map never matches a stats filter

	filter = MapBrowserFilterState();
	filter.balance = MapBalanceFilter::Balanced;
	filter.players = 3;
	result = filterMapBrowserEntries(entries, filter);
	CHECK_NAMES(entries, result, "");
	CHECK_EQ(result.pendingAnalysisIndices.size(), 0, "cheap filters run before the pending check");
}

// MARK: - Starred maps

static std::string readFavoritesFile()
{
	PHYSFS_file *handle = PHYSFS_openRead("favoriteMaps.json");
	if (handle == nullptr)
	{
		return std::string();
	}
	std::string data(static_cast<size_t>(PHYSFS_fileLength(handle)), '\0');
	WZ_PHYSFS_readBytes(handle, &data[0], static_cast<PHYSFS_uint32>(data.size()));
	PHYSFS_close(handle);
	return data;
}

static void testFavorites(const char *tempDir)
{
	CHECK_TRUE(PHYSFS_setWriteDir(tempDir) != 0, "set write dir");
	CHECK_TRUE(PHYSFS_mount(tempDir, nullptr, 0) != 0, "mount write dir");
	const WzString rush = WzString::fromUtf8("Rush");
	const WzString startup = WzString::fromUtf8("Startup");
	const std::string hashA(64, 'a');
	const std::string hashB(64, 'b');

	CHECK_TRUE(!mapFavorites_isStarred(rush, ""), "nothing starred without a file");

	mapFavorites_setStarred(rush, "", true);
	CHECK_TRUE(mapFavorites_isStarred(rush, ""), "starred by name");
	CHECK_TRUE(mapFavorites_isStarred(rush, hashB), "a name match is enough");

	// The lazy hash scan backfills the name-only record
	mapFavorites_recordHashForName(rush, hashA);
	CHECK_TRUE(mapFavorites_isStarred(WzString::fromUtf8("Rush (online copy)"), hashA), "matched by the backfilled hash");

	mapFavorites_setStarred(startup, hashB, true);
	CHECK_TRUE(mapFavorites_isStarred(WzString::fromUtf8("Other name"), hashB), "starred by hash");

	// The file holds one record per map, with hashes where known
	try
	{
		auto root = nlohmann::json::parse(readFavoritesFile());
		CHECK_EQ(root.at("version").get<int>(), 1, "file version");
		CHECK_EQ(root.at("maps").size(), 2, "one record per map");
		CHECK_TRUE(root.at("maps").at(0).value("hash", "") == hashA, "backfilled hash saved");
	}
	catch (const std::exception& e)
	{
		CHECK_TRUE(false, "favoriteMaps.json: %s", e.what());
	}

	// Unstarring by hash removes the record that also carries the name
	mapFavorites_setStarred(WzString(), hashA, false);
	CHECK_TRUE(!mapFavorites_isStarred(rush, ""), "unstarred by hash");
	CHECK_TRUE(mapFavorites_isStarred(startup, ""), "other records stay");
}

int main(int argc, char **argv)
{
	if (!PHYSFS_init(argc > 0 ? argv[0] : nullptr))
	{
		std::printf("PHYSFS_init failed\n");
		return 1;
	}
	char tempTemplate[] = "/tmp/wz-mapbrowser-test-XXXXXX";
	const char *tempDir = mkdtemp(tempTemplate);
	if (tempDir == nullptr)
	{
		std::printf("mkdtemp failed\n");
		return 1;
	}

	testStringRelevance();
	testFoldAndBuckets();
	testBasicFilters();
	testSearch();
	testAnalysisFilters();
	testFavorites(tempDir);

	PHYSFS_deinit();
	std::string cleanup = std::string("rm -rf '") + tempDir + "'";
	int cleanupResult = std::system(cleanup.c_str());
	(void)cleanupResult;

	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
