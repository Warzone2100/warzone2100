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
 *  Loads the installed maps' details and thumbnails for the map browser on one worker thread.
 *  It opens each map with wzmaplib (never touching game state or the search path), computes its stats
 *  and a small preview image, and delivers them to the main thread.
 */

#ifndef __INCLUDED_SRC_MAPTHUMBNAILWORKER_H__
#define __INCLUDED_SRC_MAPTHUMBNAILWORKER_H__

#include "lib/framework/wzstring.h"
#include "lib/ivis_opengl/pietypes.h"	// iV_Image

#include <wzmaplib/terrain_type.h>

#include "mapbrowsermodel.h"	// MapStartCounts

#include <functional>
#include <memory>
#include <string>

// One map's details and thumbnail, made on the worker thread.
// `thumbnail` is an RGBA image scaled to fit MAP_THUMBNAIL_MAX_SIZE, which the UI moves into a texture on the main thread.
struct MapDetailsResult
{
	static constexpr unsigned MAP_THUMBNAIL_MAX_SIZE = 64;

	std::string levelName;			// the request's level name (pName), its key
	bool loaded = false;			// false: the map failed to open or parse (the other fields are invalid)
	uint32_t mapWidth = 0;
	uint32_t mapHeight = 0;
	uint32_t oilWellsTotal = 0;
	uint8_t players = 0;
	bool hasScavengers = false;
	bool balancedStart = false;		// equal starting units, structures, oil, power and factories
	bool isScriptGenerated = false;
	WzString author;				// empty if unknown
	WzString license;				// empty if unknown
	MapStartCounts startCounts;
	MAP_TILESET tileset = MAP_TILESET::ARIZONA;
	bool statsOnly = false;			// no thumbnail made (a stats scan)
	// The map package file's sha256 (custom .wz maps only, empty for built-in ones), found and cached by the analysis.
	// It matches the online maps database's download.hash for the installed check.
	std::string packageHashHex;
	iV_Image thumbnail;				// empty on failure or with statsOnly (or once evicted)
};

// Everything the worker needs, taken on the main thread when queued (the worker mustn't touch LEVEL_DATASET or globals)
struct MapMetadataJob
{
	std::string levelName;			// pName
	std::string realFileName;		// the .wz package (PHYSFS path), empty for a built-in map
	std::string levelFilePath;		// apDataFiles[game] (built-in maps)
	uint8_t players = 0;
	MAP_TILESET tilesetGuess = MAP_TILESET::ARIZONA;
	// Skip the thumbnail (a stats-only scan, ex. for filters). A later full request makes it.
	bool statsOnly = false;
	// The largest thumbnail side (the details pane asks for the native size, 256)
	unsigned thumbnailMaxSize = MapDetailsResult::MAP_THUMBNAIL_MAX_SIZE;
};

// One worker thread over a job deque.
// Results go to onResult on the main thread. It's copied per job, so it may still run after the worker is destroyed.
class MapThumbnailWorker
{
public:
	// onResult is always called on the main thread
	MapThumbnailWorker(const std::function<void(std::shared_ptr<MapDetailsResult>)>& onResult);
	~MapThumbnailWorker();	// (cancels the queued jobs and joins the thread)

	MapThumbnailWorker(const MapThumbnailWorker&) = delete;
	MapThumbnailWorker& operator=(const MapThumbnailWorker&) = delete;

	// A highPriority job jumps the queue (ex. a row that just came into view).
	// A request for a level already queued is ignored.
	void request(const MapMetadataJob& job, bool highPriority);

private:
	struct Impl;
	std::shared_ptr<Impl> impl;
};

#endif // __INCLUDED_SRC_MAPTHUMBNAILWORKER_H__
