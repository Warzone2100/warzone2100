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
 *  The map details and thumbnail worker (see mapthumbnailworker.h).
 */

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "mapthumbnailworker.h"

#include "lib/framework/frame.h"
#include "lib/framework/crc.h"			// sha256Sum
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/png_util.h"	// iV_loadImage_PNG

#include "map.h"						// WzMapPhysFSIO, WzMapDebugLogger
#include "mapgencachedb.h"
#include "version.h"					// version_getBuildIdentifierReleaseString
#include "wzphysfszipioprovider.h"

#include <wzmaplib/map.h>
#include <wzmaplib/map_package.h>
#include <wzmaplib/map_preview.h>
#include <wzmaplib/map_stats.h>
#include <ZipIOProvider.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <unordered_set>

// MARK: - Job processing (worker thread)

static inline WzMap::MapPreviewColor PIELIGHT_to_MapPreviewColor(PIELIGHT color)
{
	return {color.byte.r, color.byte.g, color.byte.b, color.byte.a};
}

// The fixed varied player palette of the online maps database's previews (maptools), safe on the worker thread
class MapToolsPreviewVariedPlayerColorProvider : public WzMap::MapPlayerColorProvider
{
public:
	MapToolsPreviewVariedPlayerColorProvider()
	{ }
	~MapToolsPreviewVariedPlayerColorProvider() { }

	// -1 = scavs
	virtual WzMap::MapPreviewColor getPlayerColor(int8_t mapPlayer) override
	{
		if (mapPlayer == -1)
		{
			// Maroon
			return scavsColor;
		}
		if (mapPlayer < 0 || static_cast<size_t>(mapPlayer) >= maxClanColours)
		{
			// out of bounds
			return {0, 0, 0, 255};
		}
		return clanColours[mapPlayer];
	}
private:
	// Maroon
	// (this should not conflict with other standard player colors, and should be fairly easy to distinguish from terrain tile colors on all tilesets)
	static constexpr WzMap::MapPreviewColor ScavsColorDefault = { 128, 0, 0, 255 };
	WzMap::MapPreviewColor scavsColor = ScavsColorDefault;
	static constexpr size_t maxClanColours = 16;
	WzMap::MapPreviewColor clanColours[maxClanColours] =
	{
		// NOTE: These do not exactly match the default *order* in WZ (which is randomized when starting a new skirmish game anyway),
		// but they do match the colors used
		// [r,g,b,a]
		{0, 255, 0, 255},        // green  Player 0
		{255, 192, 40, 255},          // orange Player 1
		{55, 55, 55, 255},            // black  Player 3    // NOTE: To match WZ, this is actually set to a dark grey color in map previews to be more visible
		{255, 0, 0, 255},        // red    Player 4
		{20, 20, 255, 255},        // blue   Player 5
		{255, 0, 192, 255},           // pink   Player 6
		{0, 255, 255, 255},        // cyan   Player 7
		{255, 255, 0, 255},           // yellow Player 8
		{144, 0, 255, 255},           // purple Player 9
		{255, 255, 255, 255},    // grey   Player 2
		{200, 255, 255, 255},         // white  Player A (Should be brighter than grey, but grey is already maximum.)
		{128, 128, 255, 255},         // bright blue Player B
		{128, 255, 128, 255},         // neon green  Player C
		{128, 0, 0, 255},             // infrared    Player D
		{64, 0, 128, 255},            // ultraviolet Player E
		{128, 128, 0, 255},           // brown       Player F
	};
};

// Box-downsamples the RGB preview (a pixel per tile) into an RGBA thumbnail that fits maxSize
// (a smaller map stays 1:1)
static void downscalePreviewToThumbnail(const WzMap::MapPreviewImage& preview, iV_Image& output, unsigned maxSize)
{
	ASSERT_OR_RETURN(, preview.channels == 3, "Unexpected preview channels: %u", preview.channels);
	unsigned srcW = preview.width;
	unsigned srcH = preview.height;
	ASSERT_OR_RETURN(, srcW > 0 && srcH > 0, "Empty preview");
	float scale = std::min(1.f, static_cast<float>(maxSize) / static_cast<float>(std::max(srcW, srcH)));
	unsigned outW = std::max(1u, static_cast<unsigned>(srcW * scale + 0.5f));
	unsigned outH = std::max(1u, static_cast<unsigned>(srcH * scale + 0.5f));

	if (!output.allocate(outW, outH, 4, true))
	{
		return;
	}
	unsigned char *dst = output.bmp_w();
	const unsigned char *src = preview.imageData.data();
	for (unsigned oy = 0; oy < outH; ++oy)
	{
		unsigned sy0 = (oy * srcH) / outH;
		unsigned sy1 = std::max(sy0 + 1, ((oy + 1) * srcH) / outH);
		for (unsigned ox = 0; ox < outW; ++ox)
		{
			unsigned sx0 = (ox * srcW) / outW;
			unsigned sx1 = std::max(sx0 + 1, ((ox + 1) * srcW) / outW);
			unsigned sums[3] = {0, 0, 0};
			unsigned count = 0;
			for (unsigned sy = sy0; sy < sy1; ++sy)
			{
				for (unsigned sx = sx0; sx < sx1; ++sx)
				{
					const unsigned char *pixel = src + 3 * (sy * srcW + sx);
					sums[0] += pixel[0];
					sums[1] += pixel[1];
					sums[2] += pixel[2];
					++count;
				}
			}
			unsigned char *outPixel = dst + 4 * (oy * outW + ox);
			outPixel[0] = static_cast<unsigned char>(sums[0] / count);
			outPixel[1] = static_cast<unsigned char>(sums[1] / count);
			outPixel[2] = static_cast<unsigned char>(sums[2] / count);
			outPixel[3] = 255;
		}
	}
}

// MARK: - Cache helpers (all on the worker thread)

using json = nlohmann::json;

static json countRangeToJson(const MapPlayerCountRange& range)
{
	return json::array({range.min, range.max, range.eq ? 1 : 0});
}

static void countRangeFromJson(const json& value, MapPlayerCountRange& range)
{
	if (!value.is_array() || value.size() < 3) { return; }
	range.min = value[0].get<uint32_t>();
	range.max = value[1].get<uint32_t>();
	range.eq = (value[2].get<int>() != 0);
}

static std::string serializeAnalysis(const MapDetailsResult& result)
{
	json stats = json::object();
	stats["loaded"] = result.loaded;
	stats["w"] = result.mapWidth;
	stats["h"] = result.mapHeight;
	stats["oil"] = result.oilWellsTotal;
	stats["scavs"] = result.hasScavengers;
	stats["balanced"] = result.balancedStart;
	stats["script"] = result.isScriptGenerated;
	stats["author"] = result.author.toUtf8();
	stats["license"] = result.license.toUtf8();
	stats["tileset"] = static_cast<int>(result.tileset);
	if (result.startCounts.valid)
	{
		json counts = json::object();
		counts["units"] = countRangeToJson(result.startCounts.units);
		counts["structs"] = countRangeToJson(result.startCounts.structures);
		counts["derricks"] = countRangeToJson(result.startCounts.resourceExtractors);
		counts["pwrGen"] = countRangeToJson(result.startCounts.powerGenerators);
		counts["regFact"] = countRangeToJson(result.startCounts.regFactories);
		counts["vtolFact"] = countRangeToJson(result.startCounts.vtolFactories);
		counts["cybFact"] = countRangeToJson(result.startCounts.cyborgFactories);
		counts["research"] = countRangeToJson(result.startCounts.researchCenters);
		counts["defense"] = countRangeToJson(result.startCounts.defenseStructures);
		stats["counts"] = std::move(counts);
	}
	return stats.dump();
}

static bool deserializeAnalysis(const std::string& statsJson, MapDetailsResult& result)
{
	try
	{
		json stats = json::parse(statsJson);
		result.loaded = stats.at("loaded").get<bool>();
		result.mapWidth = stats.value("w", 0u);
		result.mapHeight = stats.value("h", 0u);
		result.oilWellsTotal = stats.value("oil", 0u);
		result.hasScavengers = stats.value("scavs", false);
		result.balancedStart = stats.value("balanced", false);
		result.isScriptGenerated = stats.value("script", false);
		result.author = WzString::fromUtf8(stats.value("author", ""));
		result.license = WzString::fromUtf8(stats.value("license", ""));
		int tileset = stats.value("tileset", 0);
		if (tileset >= 0 && tileset <= static_cast<int>(MAP_TILESET::ROCKIES))
		{
			result.tileset = static_cast<MAP_TILESET>(tileset);
		}
		auto countsIt = stats.find("counts");
		if (countsIt != stats.end() && countsIt->is_object())
		{
			countRangeFromJson(countsIt->value("units", json()), result.startCounts.units);
			countRangeFromJson(countsIt->value("structs", json()), result.startCounts.structures);
			countRangeFromJson(countsIt->value("derricks", json()), result.startCounts.resourceExtractors);
			countRangeFromJson(countsIt->value("pwrGen", json()), result.startCounts.powerGenerators);
			countRangeFromJson(countsIt->value("regFact", json()), result.startCounts.regFactories);
			countRangeFromJson(countsIt->value("vtolFact", json()), result.startCounts.vtolFactories);
			countRangeFromJson(countsIt->value("cybFact", json()), result.startCounts.cyborgFactories);
			countRangeFromJson(countsIt->value("research", json()), result.startCounts.researchCenters);
			countRangeFromJson(countsIt->value("defense", json()), result.startCounts.defenseStructures);
			result.startCounts.valid = true;
		}
		return true;
	}
	catch (const std::exception& e)
	{
		debug(LOG_WZ, "Map cache: failed to parse cached stats: %s", e.what());
		return false;
	}
}

// Downscales an RGBA image in place to fit maxSize (a box average), if it doesn't already
static void downscaleRGBAInPlace(iV_Image& image, unsigned maxSize)
{
	unsigned srcW = image.width();
	unsigned srcH = image.height();
	if (srcW == 0 || srcH == 0 || std::max(srcW, srcH) <= maxSize)
	{
		return;
	}
	float scale = static_cast<float>(maxSize) / static_cast<float>(std::max(srcW, srcH));
	unsigned outW = std::max(1u, static_cast<unsigned>(srcW * scale + 0.5f));
	unsigned outH = std::max(1u, static_cast<unsigned>(srcH * scale + 0.5f));
	iV_Image output;
	if (!output.allocate(outW, outH, 4, true))
	{
		return;
	}
	unsigned char *dst = output.bmp_w();
	const unsigned char *src = image.bmp();
	for (unsigned oy = 0; oy < outH; ++oy)
	{
		unsigned sy0 = (oy * srcH) / outH;
		unsigned sy1 = std::max(sy0 + 1, ((oy + 1) * srcH) / outH);
		for (unsigned ox = 0; ox < outW; ++ox)
		{
			unsigned sx0 = (ox * srcW) / outW;
			unsigned sx1 = std::max(sx0 + 1, ((ox + 1) * srcW) / outW);
			unsigned sums[4] = {0, 0, 0, 0};
			unsigned count = 0;
			for (unsigned sy = sy0; sy < sy1; ++sy)
			{
				for (unsigned sx = sx0; sx < sx1; ++sx)
				{
					const unsigned char *pixel = src + 4 * (sy * srcW + sx);
					sums[0] += pixel[0];
					sums[1] += pixel[1];
					sums[2] += pixel[2];
					sums[3] += pixel[3];
					++count;
				}
			}
			unsigned char *outPixel = dst + 4 * (oy * outW + ox);
			outPixel[0] = static_cast<unsigned char>(sums[0] / count);
			outPixel[1] = static_cast<unsigned char>(sums[1] / count);
			outPixel[2] = static_cast<unsigned char>(sums[2] / count);
			outPixel[3] = static_cast<unsigned char>(sums[3] / count);
		}
	}
	image = std::move(output);
}

// The map file's key in the cache: a custom map's .wz PHYSFS path (checked by size and mtime),
// or for a built-in map a made-up key with the build identifier (they only change with the game)
struct MapCacheFileIdentity
{
	std::string fileKey;
	int64_t fileSize = 0;
	int64_t fileMtime = 0;
	bool isCustomMap = false;
	bool valid = false;
};

static MapCacheFileIdentity resolveCacheFileIdentity(const MapMetadataJob& job)
{
	MapCacheFileIdentity identity;
	if (!job.realFileName.empty())
	{
		PHYSFS_Stat metaData;
		if (PHYSFS_stat(job.realFileName.c_str(), &metaData) == 0)
		{
			return identity; // (the file is gone, so it can't be cached)
		}
		identity.fileKey = job.realFileName;
		identity.fileSize = static_cast<int64_t>(metaData.filesize);
		identity.fileMtime = static_cast<int64_t>(metaData.modtime);
		identity.isCustomMap = true;
		identity.valid = true;
		return identity;
	}
	if (!job.levelFilePath.empty())
	{
		identity.fileKey = std::string("builtin:") + job.levelFilePath + ":" + version_getBuildIdentifierReleaseString();
		identity.valid = true;
		return identity;
	}
	return identity;
}

// The package hash, on a cache miss: the .wz file's sha256 for a custom map (as the maps database's download.hash),
// or a hash of the file key for a built-in map (only a cache key)
static std::string computeCachePackageHash(const MapCacheFileIdentity& identity)
{
	if (!identity.isCustomMap)
	{
		return sha256Sum(identity.fileKey.data(), identity.fileKey.size()).toString();
	}
	PHYSFS_file *fileHandle = PHYSFS_openRead(identity.fileKey.c_str());
	if (fileHandle == nullptr)
	{
		return std::string();
	}
	PHYSFS_sint64 fileSize = PHYSFS_fileLength(fileHandle);
	constexpr PHYSFS_sint64 maxHashableSize = 512 * 1024 * 1024;
	if (fileSize <= 0 || fileSize > maxHashableSize)
	{
		PHYSFS_close(fileHandle);
		return std::string();
	}
	std::vector<unsigned char> fileData(static_cast<size_t>(fileSize));
	bool readOk = (WZ_PHYSFS_readBytes(fileHandle, fileData.data(), static_cast<PHYSFS_uint32>(fileSize)) == fileSize);
	PHYSFS_close(fileHandle);
	if (!readOk)
	{
		return std::string();
	}
	return sha256Sum(fileData.data(), fileData.size()).toString();
}

// Fills the result from a cached row. False if the row can't serve this job (ex. it needs a preview the row lacks).
static bool applyCachedAnalysis(const WzMapGenCacheDB::AnalysisRow& row, const MapMetadataJob& job, MapDetailsResult& result)
{
	MapDetailsResult parsed;
	if (!deserializeAnalysis(row.statsJson, parsed))
	{
		return false;
	}
	if (parsed.loaded && !job.statsOnly)
	{
		// A thumbnail is needed: decode the cached native-size preview
		if (row.previewPng.empty())
		{
			return false; // (a stats-only row: a full analysis makes the preview)
		}
		iV_Image decoded;
		auto loadResult = iV_loadImage_PNG(row.previewPng, &decoded);
		if (!loadResult.noError() || decoded.width() == 0 || !decoded.convert_to_rgba())
		{
			return false; // (a corrupt cached preview: analyze again)
		}
		downscaleRGBAInPlace(decoded, std::max(1u, job.thumbnailMaxSize));
		parsed.thumbnail = std::move(decoded);
	}
	parsed.levelName = result.levelName;
	parsed.players = result.players;
	parsed.statsOnly = job.statsOnly;
	parsed.packageHashHex = result.packageHashHex;
	result = std::move(parsed);
	return true;
}

// Returns nullptr if stop was set before the job finished
static std::shared_ptr<MapDetailsResult> processMapMetadataJob(const MapMetadataJob& job, const std::atomic<bool>& stop)
{
	auto result = std::make_shared<MapDetailsResult>();
	result->levelName = job.levelName;
	result->players = job.players;
	result->tileset = job.tilesetGuess;
	result->statsOnly = job.statsOnly;

	// A file index entry that still matches, and a cached analysis for its hash, need no parse at all
	WzMapGenCacheDB *cacheDB = mapGenCacheDB();
	MapCacheFileIdentity cacheIdentity = (cacheDB != nullptr) ? resolveCacheFileIdentity(job) : MapCacheFileIdentity();
	std::string packageHash;
	if (cacheDB != nullptr && cacheIdentity.valid)
	{
		auto indexedHash = cacheDB->findFileHash(cacheIdentity.fileKey, cacheIdentity.fileSize, cacheIdentity.fileMtime);
		if (indexedHash.has_value())
		{
			packageHash = indexedHash.value();
			if (cacheIdentity.isCustomMap)
			{
				result->packageHashHex = packageHash;
			}
			auto cachedRow = cacheDB->findAnalysis(packageHash);
			if (cachedRow.has_value() && applyCachedAnalysis(cachedRow.value(), job, *result))
			{
				return result;
			}
		}
	}
	if (stop.load())
	{
		return nullptr;
	}
	// On a cache miss, find and index the package hash (it also serves the installed check)
	if (cacheDB != nullptr && cacheIdentity.valid && packageHash.empty())
	{
		packageHash = computeCachePackageHash(cacheIdentity);
		if (!packageHash.empty())
		{
			cacheDB->storeFileHash(cacheIdentity.fileKey, cacheIdentity.fileSize, cacheIdentity.fileMtime, packageHash);
			if (cacheIdentity.isCustomMap)
			{
				result->packageHashHex = packageHash;
			}
		}
	}

	// (a fixed seed, so a script-generated map always gets the same thumbnail)
	const uint32_t mapSeed = 4321;
	std::shared_ptr<WzMap::LoggingProtocol> logger = std::make_shared<WzMapDebugLogger>();
	const WzMap::StopCheck shouldStop = [&stop]() { return stop.load(); };
	if (stop.load())
	{
		return nullptr;
	}

	std::shared_ptr<WzMap::Map> map;
	if (!job.realFileName.empty())
	{
		// A map package (a .wz zip in PHYSFS), opened as buildMapList() does
		auto zipReadSource = WzZipIOPHYSFSSourceReadProvider::make(job.realFileName);
		if (zipReadSource == nullptr)
		{
			debug(LOG_WZ, "Map browser: failed to open archive: %s", job.realFileName.c_str());
			return result;
		}
		auto mapZipIO = WzMapZipIO::openZipArchiveReadIOProvider(zipReadSource);
		if (mapZipIO == nullptr)
		{
			debug(LOG_WZ, "Map browser: not a zip archive: %s", job.realFileName.c_str());
			return result;
		}
		auto package = WzMap::MapPackage::loadPackage("", logger, mapZipIO);
		if (package == nullptr)
		{
			debug(LOG_WZ, "Map browser: failed to load package: %s", job.realFileName.c_str());
			return result;
		}
		const auto& details = package->levelDetails();
		result->tileset = details.tileset;
		WzString author = WzString::fromUtf8(details.author);
		for (const auto& additional : details.additionalAuthors)
		{
			if (author.isEmpty())
			{
				author = WzString::fromUtf8(additional);
			}
			else
			{
				author += WzString::fromUtf8(", ") + WzString::fromUtf8(additional);
			}
		}
		result->author = author;
		result->license = WzString::fromUtf8(details.license);
		result->isScriptGenerated = package->isScriptGeneratedMap();
		map = package->loadMap(mapSeed, logger, shouldStop);
	}
	else
	{
		// A built-in classic-format map, loaded from its folder in the base data (always mounted),
		// without rebuilding the search path
		std::string folderPath = job.levelFilePath;
		if (folderPath.size() >= 4 && folderPath.compare(folderPath.size() - 4, 4, ".gam") == 0)
		{
			folderPath = folderPath.substr(0, folderPath.size() - 4);
		}
		if (folderPath.empty() || folderPath.back() != '/')
		{
			folderPath.append("/");
		}
		map = WzMap::Map::loadFromPath(folderPath, WzMap::MapType::SKIRMISH, job.players, mapSeed, logger, std::make_shared<WzMapPhysFSIO>(), shouldStop);
	}
	if (stop.load())
	{
		return nullptr; // (a stopped map script is no failure to cache)
	}
	if (map == nullptr)
	{
		debug(LOG_WZ, "Map browser: failed to load map: %s", job.levelName.c_str());
		if (cacheDB != nullptr && !packageHash.empty())
		{
			cacheDB->storeAnalysisAsync(packageHash, serializeAnalysis(*result), nullptr); // (the failure is cached too)
		}
		return result;
	}

	WzMap::MapStatsConfiguration statsConfig(WzMap::MapType::SKIRMISH);
	auto stats = map->calculateMapStats(job.players, statsConfig);
	if (stats.has_value())
	{
		result->mapWidth = stats->mapWidth;
		result->mapHeight = stats->mapHeight;
		result->oilWellsTotal = stats->oilWellsTotal;
		result->hasScavengers = stats->hasScavengers();
		result->balancedStart = stats->playerBalance.units
			&& stats->playerBalance.structures
			&& stats->playerBalance.resourceExtractors
			&& stats->playerBalance.powerGenerators
			&& stats->playerBalance.factories;
		auto setRange = [](MapPlayerCountRange& range, const WzMap::MapStats::PerPlayerCounts::MinMax& minMax, bool eq) {
			range.min = minMax.min;
			range.max = minMax.max;
			range.eq = eq;
		};
		const auto& perPlayer = stats->perPlayerCounts;
		const auto& balance = stats->playerBalance;
		setRange(result->startCounts.units, perPlayer.unitsPerPlayer, balance.units);
		setRange(result->startCounts.structures, perPlayer.structuresPerPlayer, balance.structures);
		setRange(result->startCounts.resourceExtractors, perPlayer.resourceExtractorsPerPlayer, balance.resourceExtractors);
		setRange(result->startCounts.powerGenerators, perPlayer.powerGeneratorsPerPlayer, balance.powerGenerators);
		setRange(result->startCounts.regFactories, perPlayer.regFactoriesPerPlayer, balance.regFactories);
		setRange(result->startCounts.vtolFactories, perPlayer.vtolFactoriesPerPlayer, balance.vtolFactories);
		setRange(result->startCounts.cyborgFactories, perPlayer.cyborgFactoriesPerPlayer, balance.cyborgFactories);
		setRange(result->startCounts.researchCenters, perPlayer.researchCentersPerPlayer, balance.researchCenters);
		setRange(result->startCounts.defenseStructures, perPlayer.defenseStructuresPerPlayer, balance.defenseStructures);
		result->startCounts.valid = true;
	}

	if (stop.load())
	{
		return nullptr;
	}
	if (job.statsOnly)
	{
		result->loaded = true;
		if (cacheDB != nullptr && !packageHash.empty())
		{
			cacheDB->storeAnalysisAsync(packageHash, serializeAnalysis(*result), nullptr);
		}
		return result;
	}

	WzMap::MapPreviewColorScheme previewColorScheme;
	previewColorScheme.hqColor = PIELIGHT_to_MapPreviewColor(WZCOL_MAP_PREVIEW_HQ);
	previewColorScheme.oilResourceColor = PIELIGHT_to_MapPreviewColor(WZCOL_MAP_PREVIEW_OIL);
	previewColorScheme.oilBarrelColor = PIELIGHT_to_MapPreviewColor(WZCOL_MAP_PREVIEW_BARREL);
	previewColorScheme.playerColorProvider = std::make_unique<MapToolsPreviewVariedPlayerColorProvider>();
	switch (result->tileset)
	{
	case MAP_TILESET::ARIZONA:
		previewColorScheme.tilesetColors = WzMap::TilesetColorScheme::TilesetArizona();
		break;
	case MAP_TILESET::URBAN:
		previewColorScheme.tilesetColors = WzMap::TilesetColorScheme::TilesetUrban();
		break;
	case MAP_TILESET::ROCKIES:
		previewColorScheme.tilesetColors = WzMap::TilesetColorScheme::TilesetRockies();
		break;
	}

	if (stop.load())
	{
		return nullptr;
	}
	auto preview = WzMap::generate2DMapPreview(*map, previewColorScheme, statsConfig, logger.get());
	std::unique_ptr<iV_Image> nativePreviewForCache;
	if (preview != nullptr && preview->width > 0 && preview->height > 0)
	{
		downscalePreviewToThumbnail(*preview, result->thumbnail, std::max(1u, job.thumbnailMaxSize));
		if (cacheDB != nullptr && !packageHash.empty())
		{
			// The cache keeps the native-size preview (maps are at most 255 tiles), and smaller sizes come from it
			nativePreviewForCache = std::make_unique<iV_Image>();
			downscalePreviewToThumbnail(*preview, *nativePreviewForCache, 256);
		}
	}

	result->loaded = true;
	if (cacheDB != nullptr && !packageHash.empty())
	{
		cacheDB->storeAnalysisAsync(packageHash, serializeAnalysis(*result), std::move(nativePreviewForCache));
	}
	return result;
}

// MARK: - Worker thread + queue

struct MapThumbnailWorker::Impl
{
	std::function<void(std::shared_ptr<MapDetailsResult>)> onResult;

	std::mutex queueMutex;
	std::deque<MapMetadataJob> queue;
	std::unordered_set<std::string> queuedLevelNames;
	bool stopRequested = false;
	std::atomic<bool> stopping{false};  ///< set with stopRequested, for a running job to check

	WZ_SEMAPHORE *queueSemaphore = nullptr;
	WZ_THREAD *thread = nullptr;

	static int threadFunc(void *data)
	{
		Impl *self = static_cast<Impl *>(data);
		while (true)
		{
			wzSemaphoreWait(self->queueSemaphore);
			MapMetadataJob job;
			{
				std::lock_guard<std::mutex> lock(self->queueMutex);
				if (self->stopRequested)
				{
					return 0;
				}
				if (self->queue.empty())
				{
					// (a spurious wake: bounding the queue drops jobs without taking their semaphore posts)
					continue;
				}
				job = std::move(self->queue.front());
				self->queue.pop_front();
				// NOTE: job.levelName stays in queuedLevelNames while it runs, so a request meanwhile is ignored too
			}
			auto result = processMapMetadataJob(job, self->stopping);
			if (result == nullptr)
			{
				return 0;
			}
			{
				std::lock_guard<std::mutex> lock(self->queueMutex);
				self->queuedLevelNames.erase(job.levelName);
			}
			// Delivered on the main thread, with the callback copied (not `this`), so the worker may be gone by then
			auto callback = self->onResult;
			wzAsyncExecOnMainThread([callback, result]() {
				if (callback)
				{
					callback(result);
				}
			});
		}
	}
};

MapThumbnailWorker::MapThumbnailWorker(const std::function<void(std::shared_ptr<MapDetailsResult>)>& onResult)
{
	impl = std::make_shared<Impl>();
	impl->onResult = onResult;
	impl->queueSemaphore = wzSemaphoreCreate(0);
	impl->thread = wzThreadCreate(&Impl::threadFunc, impl.get(), "wzMapThumbnails");
	wzThreadStart(impl->thread);
}

MapThumbnailWorker::~MapThumbnailWorker()
{
	{
		std::lock_guard<std::mutex> lock(impl->queueMutex);
		impl->stopRequested = true;
		impl->stopping = true;
		impl->queue.clear();
		impl->queuedLevelNames.clear();
	}
	wzSemaphorePost(impl->queueSemaphore);	// (wakes the thread to see stopRequested)
	{
		WaitLog waitLog("the map thumbnail worker");
		wzThreadJoin(impl->thread);			// (waits for a running job to stop)
	}
	wzSemaphoreDestroy(impl->queueSemaphore);
}

void MapThumbnailWorker::request(const MapMetadataJob& job, bool highPriority)
{
	{
		std::lock_guard<std::mutex> lock(impl->queueMutex);
		if (impl->queuedLevelNames.count(job.levelName) > 0)
		{
			auto it = std::find_if(impl->queue.begin(), impl->queue.end(), [&job](const MapMetadataJob& queued) {
				return queued.levelName == job.levelName;
			});
			if (it != impl->queue.end())
			{
				// A full request upgrades a queued stats-only job
				if (!job.statsOnly)
				{
					it->statsOnly = false;
				}
				// The larger thumbnail wins (a row's or the details pane's)
				it->thumbnailMaxSize = std::max(it->thumbnailMaxSize, job.thumbnailMaxSize);
				// A high-priority request (a row just came into view) moves the queued job to the front
				if (highPriority && it != impl->queue.begin())
				{
					MapMetadataJob promoted = std::move(*it);
					impl->queue.erase(it);
					impl->queue.push_front(std::move(promoted));
				}
			}
			// (otherwise it's running: if it's stats-only, the row in view asks for the thumbnail again once it's done)
			return; // (the job already has its semaphore post)
		}
		impl->queuedLevelNames.insert(job.levelName);
		if (highPriority)
		{
			impl->queue.push_front(job);
		}
		else
		{
			impl->queue.push_back(job);
		}
		// The queue is bounded: the oldest jobs at its end go (rows scrolled past).
		// A row still in view asks again from time to time.
		constexpr size_t MAX_QUEUED_JOBS = 32;
		while (impl->queue.size() > MAX_QUEUED_JOBS)
		{
			impl->queuedLevelNames.erase(impl->queue.back().levelName);
			impl->queue.pop_back();
			// (the semaphore is now one over the queue's size, a spurious wake for the worker loop)
		}
	}
	wzSemaphorePost(impl->queueSemaphore);
}
