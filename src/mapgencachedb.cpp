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
 *  Persistent map-analysis cache database (see mapgencachedb.h).
 *
 *  A SQLiteCpp database at a real path under the PHYSFS write folder (SQLite doesn't go through PHYSFS),
 *  with a WAL journal and prepared statements.
 *  It's used from several threads (the analysis worker, URL callback threads, the main thread),
 *  so every operation serializes on a mutex.
 */

#include "mapgencachedb.h"

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include "lib/ivis_opengl/png_util.h"	// iV_encodeImage_PNG

#include <SQLiteCpp/SQLiteCpp.h>

#include "version.h"	// version_getBuildIdentifierReleaseString

#include <physfs.h>

#include <algorithm>
#include <ctime>
#include <deque>
#include <iterator>
#include <mutex>
#include <vector>

#define WZ_MAPGEN_CACHE_DB_DIR "cache"
#define WZ_MAPGEN_CACHE_DB_FILENAME "mapgencache.db"

// MARK: - Impl

struct WzMapGenCacheDB::Impl
{
	// Serializes all database access (one connection, many threads)
	std::mutex dbMutex;
	std::unique_ptr<SQLite::Database> db; // (destroyed after the statements below)
	std::unique_ptr<SQLite::Statement> query_findAnalysis;
	std::unique_ptr<SQLite::Statement> query_storeAnalysis;
	std::unique_ptr<SQLite::Statement> query_touchAnalysis;
	std::unique_ptr<SQLite::Statement> query_findFileHash;
	std::unique_ptr<SQLite::Statement> query_storeFileHash;
	std::unique_ptr<SQLite::Statement> query_findOnlinePreview;
	std::unique_ptr<SQLite::Statement> query_touchOnlinePreview;
	std::unique_ptr<SQLite::Statement> query_storeOnlinePreview;

	// The writer thread: storing previews (PNG encoding and insert) and async lookups
	struct WriterTask
	{
		std::function<void()> run;
		bool lookup = false;  ///< only reads (dropped when the database closes)
	};
	std::mutex writerMutex;
	std::deque<WriterTask> writerQueue;
	bool writerStopRequested = false;
	WZ_SEMAPHORE *writerSemaphore = nullptr;
	WZ_THREAD *writerThread = nullptr;

	~Impl()
	{
		// Statements must be destroyed before the database
		query_findAnalysis.reset();
		query_storeAnalysis.reset();
		query_touchAnalysis.reset();
		query_findFileHash.reset();
		query_storeFileHash.reset();
		query_findOnlinePreview.reset();
		query_touchOnlinePreview.reset();
		query_storeOnlinePreview.reset();
		db.reset();
	}
};

static int64_t currentCacheTimestamp()
{
	return static_cast<int64_t>(time(nullptr));
}

// MARK: - Initialization

bool WzMapGenCacheDB::initialize(const std::string& dbPath)
{
	impl = std::make_unique<Impl>();
	try
	{
		impl->db = std::make_unique<SQLite::Database>(dbPath, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		impl->db->exec("PRAGMA journal_mode=WAL");
		{
			SQLite::Transaction transaction(*impl->db);
			impl->db->exec("CREATE TABLE IF NOT EXISTS map_analysis (hash TEXT PRIMARY KEY, format_version INTEGER NOT NULL, stats_json TEXT NOT NULL, preview_png BLOB, last_used INTEGER NOT NULL)");
			impl->db->exec("CREATE TABLE IF NOT EXISTS file_hash_index (file_key TEXT PRIMARY KEY, file_size INTEGER NOT NULL, file_mtime INTEGER NOT NULL, hash TEXT NOT NULL)");
			impl->db->exec("CREATE TABLE IF NOT EXISTS online_previews (hash TEXT PRIMARY KEY, preview_png BLOB NOT NULL, last_used INTEGER NOT NULL)");
			transaction.commit();
		}
		impl->query_findAnalysis = std::make_unique<SQLite::Statement>(*impl->db, "SELECT stats_json, preview_png FROM map_analysis WHERE hash = ? AND format_version = ?");
		impl->query_storeAnalysis = std::make_unique<SQLite::Statement>(*impl->db, "INSERT INTO map_analysis(hash, format_version, stats_json, preview_png, last_used) VALUES(?, ?, ?, ?, ?) "
			"ON CONFLICT(hash) DO UPDATE SET format_version = excluded.format_version, stats_json = excluded.stats_json, "
			"preview_png = COALESCE(excluded.preview_png, preview_png), last_used = excluded.last_used");
		impl->query_touchAnalysis = std::make_unique<SQLite::Statement>(*impl->db, "UPDATE map_analysis SET last_used = ? WHERE hash = ?");
		impl->query_findFileHash = std::make_unique<SQLite::Statement>(*impl->db, "SELECT hash FROM file_hash_index WHERE file_key = ? AND file_size = ? AND file_mtime = ?");
		impl->query_storeFileHash = std::make_unique<SQLite::Statement>(*impl->db, "INSERT OR REPLACE INTO file_hash_index(file_key, file_size, file_mtime, hash) VALUES(?, ?, ?, ?)");
		impl->query_findOnlinePreview = std::make_unique<SQLite::Statement>(*impl->db, "SELECT preview_png FROM online_previews WHERE hash = ?");
		impl->query_touchOnlinePreview = std::make_unique<SQLite::Statement>(*impl->db, "UPDATE online_previews SET last_used = ? WHERE hash = ?");
		impl->query_storeOnlinePreview = std::make_unique<SQLite::Statement>(*impl->db, "INSERT OR REPLACE INTO online_previews(hash, preview_png, last_used) VALUES(?, ?, ?)");

		// Built-in map keys hold the build identifier, so rows from other builds go.
		// Then analysis rows no index entry refers to go (ex. after a custom map file changed).
		{
			SQLite::Transaction transaction(*impl->db);
			SQLite::Statement staleBuiltins(*impl->db, "DELETE FROM file_hash_index WHERE file_key LIKE 'builtin:%' AND file_key NOT LIKE ('builtin:%:' || ?)");
			staleBuiltins.bind(1, version_getBuildIdentifierReleaseString());
			int staleRows = staleBuiltins.exec();
			// Custom map keys are PHYSFS paths: rows whose file is gone go too
			std::vector<std::string> deletedFileKeys;
			{
				SQLite::Statement customKeys(*impl->db, "SELECT file_key FROM file_hash_index WHERE file_key NOT LIKE 'builtin:%'");
				while (customKeys.executeStep())
				{
					std::string fileKey = customKeys.getColumn(0).getString();
					PHYSFS_Stat metaData;
					if (PHYSFS_stat(fileKey.c_str(), &metaData) == 0)
					{
						deletedFileKeys.push_back(std::move(fileKey));
					}
				}
			}
			{
				SQLite::Statement deleteKey(*impl->db, "DELETE FROM file_hash_index WHERE file_key = ?");
				for (const auto& fileKey : deletedFileKeys)
				{
					deleteKey.bind(1, fileKey);
					deleteKey.exec();
					deleteKey.reset();
				}
			}
			int orphanRows = impl->db->exec("DELETE FROM map_analysis WHERE hash NOT IN (SELECT hash FROM file_hash_index)");
			transaction.commit();
			if (staleRows > 0 || !deletedFileKeys.empty() || orphanRows > 0)
			{
				debug(LOG_WZ, "Map cache database: cleaned up %d stale build-keyed rows, %zu deleted-file rows, %d orphaned analysis rows", staleRows, deletedFileKeys.size(), orphanRows);
			}
		}
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Unable to open or initialize map cache database (%s); error: %s", dbPath.c_str(), e.what());
		impl.reset();
		return false;
	}
	return true;
}

// MARK: - Statement helper

// Runs fn(statement), then resets the statement, and logs any exception (returning false).
// The caller holds dbMutex.
template <typename F>
static bool execStatement(const std::unique_ptr<SQLite::Statement>& statement, const char* description, F&& fn)
{
	bool result = false;
	try
	{
		fn(*statement);
		result = true;
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Map cache database: %s failed; error: %s", description, e.what());
	}
	try
	{
		statement->reset();
		statement->clearBindings();
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Map cache database: failed to reset statement; error: %s", e.what());
	}
	return result;
}

// MARK: - map_analysis

optional<WzMapGenCacheDB::AnalysisRow> WzMapGenCacheDB::findAnalysis(const std::string& hashHex)
{
	if (hashHex.empty())
	{
		return nullopt;
	}
	std::lock_guard<std::mutex> lock(impl->dbMutex);
	optional<AnalysisRow> result;
	execStatement(impl->query_findAnalysis, "findAnalysis", [&](SQLite::Statement& query) {
		query.bind(1, hashHex);
		query.bind(2, CURRENT_FORMAT_VERSION);
		if (query.executeStep())
		{
			AnalysisRow row;
			row.statsJson = query.getColumn(0).getString();
			const auto& previewColumn = query.getColumn(1);
			if (!previewColumn.isNull())
			{
				const unsigned char *blob = static_cast<const unsigned char *>(previewColumn.getBlob());
				row.previewPng.assign(blob, blob + previewColumn.getBytes());
			}
			result = std::move(row);
		}
	});
	if (result.has_value())
	{
		execStatement(impl->query_touchAnalysis, "touchAnalysis", [&](SQLite::Statement& query) {
			query.bind(1, currentCacheTimestamp());
			query.bind(2, hashHex);
			query.exec();
		});
	}
	return result;
}

static void writeAnalysisRow(WzMapGenCacheDB::Impl& impl, const std::string& hashHex, const std::string& statsJson, const std::vector<unsigned char>& previewPng)
{
	std::lock_guard<std::mutex> lock(impl.dbMutex);
	execStatement(impl.query_storeAnalysis, "storeAnalysis", [&](SQLite::Statement& query) {
		query.bind(1, hashHex);
		query.bind(2, WzMapGenCacheDB::CURRENT_FORMAT_VERSION);
		query.bind(3, statsJson);
		if (!previewPng.empty())
		{
			query.bind(4, previewPng.data(), static_cast<int>(previewPng.size()));
		}
		else
		{
			query.bind(4); // NULL: keeps the hash's existing preview (COALESCE)
		}
		query.bind(5, currentCacheTimestamp());
		query.exec();
	});
}

// MARK: - Background writer thread

static int mapGenCacheWriterThreadFunc(void *data)
{
	WzMapGenCacheDB::Impl *impl = static_cast<WzMapGenCacheDB::Impl *>(data);
	while (true)
	{
		wzSemaphoreWait(impl->writerSemaphore);
		std::function<void()> task;
		{
			std::lock_guard<std::mutex> lock(impl->writerMutex);
			if (impl->writerQueue.empty())
			{
				if (impl->writerStopRequested)
				{
					return 0;
				}
				continue; // (a spurious wake)
			}
			task = std::move(impl->writerQueue.front().run);
			impl->writerQueue.pop_front();
		}
		task();
	}
}

// Queues a task on the writer thread
static void enqueueCacheTask(WzMapGenCacheDB::Impl& impl, std::function<void()> task, bool lookup = false)
{
	{
		std::lock_guard<std::mutex> lock(impl.writerMutex);
		impl.writerQueue.push_back({std::move(task), lookup});
	}
	wzSemaphorePost(impl.writerSemaphore);
}

void WzMapGenCacheDB::startWriterThread()
{
	impl->writerSemaphore = wzSemaphoreCreate(0);
	impl->writerThread = wzThreadCreate(&mapGenCacheWriterThreadFunc, impl.get(), "wzMapCacheWriter");
	wzThreadStart(impl->writerThread);
}

void WzMapGenCacheDB::storeAnalysisAsync(const std::string& hashHex, const std::string& statsJson, std::unique_ptr<iV_Image> rawPreview)
{
	ASSERT_OR_RETURN(, !hashHex.empty() && !statsJson.empty(), "Invalid analysis store");
	// (a shared_ptr, as std::function needs copyable captures)
	auto sharedPreview = std::make_shared<std::unique_ptr<iV_Image>>(std::move(rawPreview));
	Impl *implPtr = impl.get(); // (outlives the queue, which is drained before it's destroyed)
	enqueueCacheTask(*impl, [implPtr, hashHex, statsJson, sharedPreview]() {
		std::vector<unsigned char> previewPng;
		iV_Image *rawImage = sharedPreview->get();
		if (rawImage != nullptr && rawImage->width() > 0)
		{
			auto encodeResult = iV_encodeImage_PNG(rawImage, previewPng);
			if (!encodeResult.noError())
			{
				debug(LOG_ERROR, "Failed to encode preview for cache: %s", encodeResult.text.c_str());
				previewPng.clear();
			}
		}
		writeAnalysisRow(*implPtr, hashHex, statsJson, previewPng);
	});
}

WzMapGenCacheDB::~WzMapGenCacheDB()
{
	if (impl == nullptr)
	{
		return;
	}
	// Flush and stop the writer (the queued writes are still stored)
	std::deque<Impl::WriterTask> dropped; // (destroyed after the lock is released)
	{
		std::lock_guard<std::mutex> lock(impl->writerMutex);
		impl->writerStopRequested = true;
		auto lookups = std::stable_partition(impl->writerQueue.begin(), impl->writerQueue.end(), [](const Impl::WriterTask& task) {
			return !task.lookup;
		});
		std::move(lookups, impl->writerQueue.end(), std::back_inserter(dropped));
		impl->writerQueue.erase(lookups, impl->writerQueue.end());
	}
	if (impl->writerThread != nullptr)
	{
		// One post for each item that may be queued, and one for the stop.
		// The thread drains the queue before it stops.
		size_t queued;
		{
			std::lock_guard<std::mutex> lock(impl->writerMutex);
			queued = impl->writerQueue.size();
		}
		for (size_t i = 0; i < queued + 1; ++i)
		{
			wzSemaphorePost(impl->writerSemaphore);
		}
		WaitLog waitLog("the map cache writer");
		wzThreadJoin(impl->writerThread);
	}
	if (impl->writerSemaphore != nullptr)
	{
		wzSemaphoreDestroy(impl->writerSemaphore);
	}
}

// MARK: - file_hash_index

optional<std::string> WzMapGenCacheDB::findFileHash(const std::string& fileKey, int64_t fileSize, int64_t fileMtime)
{
	if (fileKey.empty())
	{
		return nullopt;
	}
	std::lock_guard<std::mutex> lock(impl->dbMutex);
	optional<std::string> result;
	execStatement(impl->query_findFileHash, "findFileHash", [&](SQLite::Statement& query) {
		query.bind(1, fileKey);
		query.bind(2, fileSize);
		query.bind(3, fileMtime);
		if (query.executeStep())
		{
			result = query.getColumn(0).getString();
		}
	});
	return result;
}

void WzMapGenCacheDB::storeFileHash(const std::string& fileKey, int64_t fileSize, int64_t fileMtime, const std::string& hashHex)
{
	ASSERT_OR_RETURN(, !fileKey.empty() && !hashHex.empty(), "Invalid file hash store");
	std::lock_guard<std::mutex> lock(impl->dbMutex);
	execStatement(impl->query_storeFileHash, "storeFileHash", [&](SQLite::Statement& query) {
		query.bind(1, fileKey);
		query.bind(2, fileSize);
		query.bind(3, fileMtime);
		query.bind(4, hashHex);
		query.exec();
	});
}

// MARK: - online_previews

optional<std::vector<unsigned char>> WzMapGenCacheDB::findOnlinePreview(const std::string& hashHex)
{
	if (hashHex.empty())
	{
		return nullopt;
	}
	std::lock_guard<std::mutex> lock(impl->dbMutex);
	optional<std::vector<unsigned char>> result;
	execStatement(impl->query_findOnlinePreview, "findOnlinePreview", [&](SQLite::Statement& query) {
		query.bind(1, hashHex);
		if (query.executeStep())
		{
			const auto& previewColumn = query.getColumn(0);
			const unsigned char *blob = static_cast<const unsigned char *>(previewColumn.getBlob());
			result = std::vector<unsigned char>(blob, blob + previewColumn.getBytes());
		}
	});
	if (result.has_value())
	{
		execStatement(impl->query_touchOnlinePreview, "touchOnlinePreview", [&](SQLite::Statement& query) {
			query.bind(1, currentCacheTimestamp());
			query.bind(2, hashHex);
			query.exec();
		});
	}
	return result;
}

void WzMapGenCacheDB::findOnlinePreviewAsync(const std::string& hashHex, const std::function<void(optional<std::vector<unsigned char>>)>& onResult)
{
	ASSERT_OR_RETURN(, onResult != nullptr, "Missing onResult");
	enqueueCacheTask(*impl, [this, hashHex, onResult]() {
		onResult(findOnlinePreview(hashHex));
	}, true);
}

void WzMapGenCacheDB::storeOnlinePreview(const std::string& hashHex, const void* pngData, size_t pngSize)
{
	ASSERT_OR_RETURN(, !hashHex.empty() && pngData != nullptr && pngSize > 0, "Invalid online preview store");
	std::lock_guard<std::mutex> lock(impl->dbMutex);
	execStatement(impl->query_storeOnlinePreview, "storeOnlinePreview", [&](SQLite::Statement& query) {
		query.bind(1, hashHex);
		query.bind(2, pngData, static_cast<int>(pngSize));
		query.bind(3, currentCacheTimestamp());
		query.exec();
	});
}

// MARK: - Pruning

void WzMapGenCacheDB::pruneToBudget(uint64_t maxTotalBytes)
{
	std::lock_guard<std::mutex> lock(impl->dbMutex);
	try
	{
		uint64_t totalBytes = 0;
		{
			SQLite::Statement totals(*impl->db,
				"SELECT COALESCE((SELECT SUM(LENGTH(preview_png)) FROM map_analysis), 0) + COALESCE((SELECT SUM(LENGTH(preview_png)) FROM online_previews), 0)");
			if (totals.executeStep())
			{
				totalBytes = static_cast<uint64_t>(totals.getColumn(0).getInt64());
			}
		}
		if (totalBytes <= maxTotalBytes)
		{
			return;
		}

		// Delete the least recently used previews (across both tables) until they fit the budget.
		// map_analysis rows keep their stats, and lose only the preview.
		SQLite::Statement oldest(*impl->db,
			"SELECT source, hash, bytes FROM ("
			" SELECT 'a' AS source, hash, LENGTH(preview_png) AS bytes, last_used FROM map_analysis WHERE preview_png IS NOT NULL"
			" UNION ALL"
			" SELECT 'o' AS source, hash, LENGTH(preview_png) AS bytes, last_used FROM online_previews"
			") ORDER BY last_used ASC");
		SQLite::Statement dropAnalysisPreview(*impl->db, "UPDATE map_analysis SET preview_png = NULL WHERE hash = ?");
		SQLite::Statement deleteOnlinePreview(*impl->db, "DELETE FROM online_previews WHERE hash = ?");

		SQLite::Transaction transaction(*impl->db);
		size_t prunedRows = 0;
		while (totalBytes > maxTotalBytes && oldest.executeStep())
		{
			std::string source = oldest.getColumn(0).getString();
			std::string hash = oldest.getColumn(1).getString();
			uint64_t bytes = static_cast<uint64_t>(oldest.getColumn(2).getInt64());
			SQLite::Statement& deleteStatement = (source == "a") ? dropAnalysisPreview : deleteOnlinePreview;
			deleteStatement.bind(1, hash);
			deleteStatement.exec();
			deleteStatement.reset();
			totalBytes -= std::min(totalBytes, bytes);
			++prunedRows;
		}
		transaction.commit();
		if (prunedRows > 0)
		{
			debug(LOG_WZ, "Map cache database: pruned %zu preview rows to fit budget", prunedRows);
		}
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Map cache database: prune failed; error: %s", e.what());
	}
}

// MARK: - Global accessor

static std::mutex mapGenCacheDBInitMutex;
static std::unique_ptr<WzMapGenCacheDB> mapGenCacheDBInstance;
static bool mapGenCacheDBInitFailed = false;
static bool mapGenCacheDBShutDown = false;

WzMapGenCacheDB* mapGenCacheDB()
{
	std::lock_guard<std::mutex> lock(mapGenCacheDBInitMutex);
	if (mapGenCacheDBInstance != nullptr)
	{
		return mapGenCacheDBInstance.get();
	}
	if (mapGenCacheDBInitFailed || mapGenCacheDBShutDown)
	{
		return nullptr; // (not tried again)
	}
	const char *pWriteDir = PHYSFS_getWriteDir();
	if (pWriteDir == nullptr)
	{
		mapGenCacheDBInitFailed = true;
		return nullptr;
	}
	// In the cache folder, with the other data that can be made again
	if (PHYSFS_mkdir(WZ_MAPGEN_CACHE_DB_DIR) == 0)
	{
		debug(LOG_ERROR, "Unable to create the %s folder: %s", WZ_MAPGEN_CACHE_DB_DIR, WZ_PHYSFS_getLastError());
		mapGenCacheDBInitFailed = true;
		return nullptr;
	}
	auto database = std::unique_ptr<WzMapGenCacheDB>(new WzMapGenCacheDB());
	if (!database->initialize(std::string(pWriteDir) + "/" WZ_MAPGEN_CACHE_DB_DIR "/" WZ_MAPGEN_CACHE_DB_FILENAME))
	{
		mapGenCacheDBInitFailed = true;
		return nullptr;
	}
	database->startWriterThread();
	mapGenCacheDBInstance = std::move(database);
	return mapGenCacheDBInstance.get();
}

void shutdownMapGenCacheDB()
{
	std::lock_guard<std::mutex> lock(mapGenCacheDBInitMutex);
	mapGenCacheDBInstance.reset(); // (flushes and joins the writer, and closes the database)
	mapGenCacheDBInitFailed = false;
	// (a late caller on another thread, ex. a URL request's callback, doesn't open it again)
	mapGenCacheDBShutDown = true;
}
