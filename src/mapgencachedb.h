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
 *  Persistent SQLite cache of map analysis for the map browser: per-map stats and preview PNGs
 *  (keyed by package hash), an index from a file's size and mtime to its hash, and fetched online previews.
 *
 *  Every public method is safe from any thread (they serialize on a mutex).
 *  Previews are PNG-encoded and stored on a background writer thread.
 */

#ifndef __INCLUDED_SRC_MAPGENCACHEDB_H__
#define __INCLUDED_SRC_MAPGENCACHEDB_H__

#include "lib/framework/wzstring.h"
#include "lib/ivis_opengl/pietypes.h"	// iV_Image

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class WzMapGenCacheDB
{
public:
	// Bump whenever how the cached data is derived changes (ex. the stats config, the preview palette,
	// the stats JSON schema). Rows of another version are ignored, and replaced on the next store.
	static constexpr int32_t CURRENT_FORMAT_VERSION = 1;

	static constexpr uint64_t DEFAULT_BUDGET_BYTES = 50 * 1024 * 1024;

	struct AnalysisRow
	{
		std::string statsJson;
		std::vector<unsigned char> previewPng;	// empty: stats only (no preview cached yet)
	};

	struct Impl; // (public so the worker functions can name it)

public:
	~WzMapGenCacheDB();

	// MARK: map_analysis (stats and a native-size preview PNG, by hash)

	// The cached analysis for a map package hash (of the current format version only). Bumps the row's last_used.
	optional<AnalysisRow> findAnalysis(const std::string& hashHex);

	// Queues a store on the writer thread, which PNG-encodes the raw preview (if any).
	// Replaces any row for the hash. statsJson mustn't be empty.
	// A null rawPreview stores only the stats, and keeps any preview already cached for the hash.
	void storeAnalysisAsync(const std::string& hashHex, const std::string& statsJson, std::unique_ptr<iV_Image> rawPreview);

	// MARK: file_hash_index (a file's size and mtime to its hash)

	// The recorded hash for fileKey, only if both its size and mtime match
	// (the caller still checks the file exists with PHYSFS_stat, as the player can delete a map at any time)
	optional<std::string> findFileHash(const std::string& fileKey, int64_t fileSize, int64_t fileMtime);
	void storeFileHash(const std::string& fileKey, int64_t fileSize, int64_t fileMtime, const std::string& hashHex);

	// MARK: online_previews (fetched preview.png files, by hash)

	optional<std::vector<unsigned char>> findOnlinePreview(const std::string& hashHex);
	// Runs the lookup on the writer thread and calls onResult there
	// (decode in the callback, then pass the result to the main thread). Use this from the main thread.
	// NOTE: A lookup still queued when the database closes is dropped, without calling onResult.
	void findOnlinePreviewAsync(const std::string& hashHex, const std::function<void(optional<std::vector<unsigned char>>)>& onResult);
	void storeOnlinePreview(const std::string& hashHex, const void* pngData, size_t pngSize);

	// MARK: maintenance

	// Deletes the least recently used preview rows until the stored previews fit the budget
	// (called once per browser open)
	void pruneToBudget(uint64_t maxTotalBytes = DEFAULT_BUDGET_BYTES);

private:
	WzMapGenCacheDB() = default;
	bool initialize(const std::string& dbPath);
	void startWriterThread();

	std::unique_ptr<Impl> impl;

	friend WzMapGenCacheDB* mapGenCacheDB();
};

// Opens (and creates) the database on the first call, or returns nullptr if it can't be opened. Safe from any thread.
WzMapGenCacheDB* mapGenCacheDB();

// Flushes the writer thread and closes the database (at shutdown, before the subsystems it uses go away)
void shutdownMapGenCacheDB();

#endif // __INCLUDED_SRC_MAPGENCACHEDB_H__
