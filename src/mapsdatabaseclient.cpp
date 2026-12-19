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
 *  The online maps database client (see mapsdatabaseclient.h).
 *
 *  The public functions run on the main thread. URLRequest callbacks run on other threads,
 *  and either chain the next request or pass the result to the main thread with wzAsyncExecOnMainThread().
 *  PHYSFS serializes its calls, so the callback threads can read and write the cache.
 *  A chain of fetches keeps its state in a shared context that one callback at a time uses (the requests are in turn).
 */

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "mapsdatabaseclient.h"

#include "lib/framework/frame.h"
#include "lib/framework/crc.h"		// sha256Sum
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/png_util.h"

#include "mapgencachedb.h"
#include "urlrequest.h"
#include "version.h"	// version_getOriginUserAgentString

#include <algorithm>
#include <cctype>
#include <ctime>
#include <mutex>
#include <unordered_set>

using json = nlohmann::json;

#define WZ_MAPDB_BASE_URL		"https://maps.wz2100.net"
#define WZ_MAPDB_INDEX_LINK		"/api/v1/full.json"
#define WZ_MAPDB_VERSIONS_URL	WZ_MAPDB_BASE_URL "/api/v1/versions.json"
#define WZ_MAPDB_CACHE_DIR		"cache/mapdb"
#define WZ_MAPDB_CACHE_INFO		WZ_MAPDB_CACHE_DIR "/cache_info.json"
#define WZ_MAPDB_INDEX_TYPE		"wz2100.mapdatabase.full.v1"
#define WZ_MAPDB_CACHE_TTL_SECONDS	(24 * 60 * 60)
#define WZ_MAPDB_PAGE_MAX_SIZE	(1 << 25)	// 32 MB per index page
#define WZ_MAPDB_PREVIEW_MAX_SIZE	(1 << 22)	// 4 MB per preview image
#define WZ_MAPDB_MAP_MAX_SIZE	(1 << 26)	// 64 MB per map package
#define WZ_MAPDB_MAX_PAGES		64

// MARK: - Request-handle tracking (for cancelAll)

static std::mutex requestsMutex;
static std::vector<AsyncURLRequestHandle> liveRequestHandles;
// Running preview fetches, by key, with their start ticks.
// A new request takes over a stale entry (a completion that was lost, ex. a dropped main thread exec).
static std::unordered_map<std::string, uint32_t> previewsInFlight;
static std::unordered_map<std::string, AsyncURLRequestHandle> downloadsInFlight;	// by hash, the current request

#define WZ_MAPDB_PREVIEW_INFLIGHT_STALE_MS	30000

static void trackRequestHandle(const AsyncURLRequestHandle& handle)
{
	std::lock_guard<std::mutex> lock(requestsMutex);
	// Drop the handles of finished requests: a running transfer holds its own reference to its handle,
	// so a handle only this list holds is done
	liveRequestHandles.erase(std::remove_if(liveRequestHandles.begin(), liveRequestHandles.end(),
		[](const AsyncURLRequestHandle& tracked) { return tracked.use_count() <= 1; }), liveRequestHandles.end());
	liveRequestHandles.push_back(handle);
}

void WzMapsDatabase::cancelAll()
{
	// Take the handles out first: urlRequestSetCancelFlag() locks the URL system's mutex,
	// and the URL thread calls some failure callbacks (which lock requestsMutex) while holding it,
	// so calling it with requestsMutex held may deadlock
	std::vector<AsyncURLRequestHandle> handles;
	{
		std::lock_guard<std::mutex> lock(requestsMutex);
		handles.swap(liveRequestHandles);
		previewsInFlight.clear();
		for (auto& download : downloadsInFlight)
		{
			handles.push_back(download.second);
		}
		// NOTE: downloadsInFlight's entries stay until their onDone is called (as cancelled),
		// so a second request for the hash is still ignored meanwhile
	}
	for (auto& handle : handles)
	{
		urlRequestSetCancelFlag(handle);
	}
}

void WzMapsDatabase::cancelMapDownload(const std::string& hashHex)
{
	AsyncURLRequestHandle handle;
	{
		std::lock_guard<std::mutex> lock(requestsMutex);
		auto it = downloadsInFlight.find(hashHex);
		if (it == downloadsInFlight.end())
		{
			return;
		}
		handle = it->second;
	}
	urlRequestSetCancelFlag(handle);
}

// MARK: - PHYSFS cache files (safe from any thread)

static bool readCacheFile(const char* path, std::string& output)
{
	if (!PHYSFS_exists(path))
	{
		return false;
	}
	PHYSFS_file *fileHandle = PHYSFS_openRead(path);
	if (fileHandle == nullptr)
	{
		return false;
	}
	PHYSFS_sint64 fileSize = PHYSFS_fileLength(fileHandle);
	if (fileSize <= 0 || fileSize > WZ_MAPDB_PAGE_MAX_SIZE)
	{
		PHYSFS_close(fileHandle);
		return false;
	}
	output.resize(static_cast<size_t>(fileSize));
	bool readOk = (WZ_PHYSFS_readBytes(fileHandle, &output[0], static_cast<PHYSFS_uint32>(fileSize)) == fileSize);
	PHYSFS_close(fileHandle);
	return readOk;
}

static bool writeCacheFile(const char* path, const char* data, size_t size)
{
	PHYSFS_file *fileHandle = PHYSFS_openWrite(path);
	if (fileHandle == nullptr)
	{
		return false;
	}
	bool writeOk = (WZ_PHYSFS_writeBytes(fileHandle, data, static_cast<PHYSFS_uint32>(size)) == static_cast<PHYSFS_sint64>(size));
	PHYSFS_close(fileHandle);
	return writeOk;
}

static void ensureCacheDirs()
{
	PHYSFS_mkdir("cache");
	PHYSFS_mkdir(WZ_MAPDB_CACHE_DIR);
}

static std::string indexPagePath(size_t pageIdx)
{
	return std::string(WZ_MAPDB_CACHE_DIR "/index_page_") + std::to_string(pageIdx) + ".json";
}

// MARK: - Cache info { version, pages, validThru }

struct MapDBCacheInfo
{
	std::string version;
	size_t pages = 0;
	int64_t validThru = 0;
};

static optional<MapDBCacheInfo> readCacheInfo()
{
	std::string data;
	if (!readCacheFile(WZ_MAPDB_CACHE_INFO, data))
	{
		return nullopt;
	}
	try
	{
		json info = json::parse(data);
		MapDBCacheInfo result;
		result.version = info.at("version").get<std::string>();
		result.pages = info.at("pages").get<size_t>();
		result.validThru = info.at("validThru").get<int64_t>();
		if (result.pages == 0 || result.pages > WZ_MAPDB_MAX_PAGES)
		{
			return nullopt;
		}
		return result;
	}
	catch (const std::exception&)
	{
		return nullopt;
	}
}

static void writeCacheInfo(const std::string& version, size_t pages)
{
	json info = json::object();
	info["version"] = version;
	info["pages"] = pages;
	info["validThru"] = static_cast<int64_t>(time(nullptr)) + WZ_MAPDB_CACHE_TTL_SECONDS;
	std::string data = info.dump(2, ' ', true, json::error_handler_t::replace);
	writeCacheFile(WZ_MAPDB_CACHE_INFO, data.data(), data.size());
}

// MARK: - Index parsing and URL templates

// Whether a template value is safe in a URL path
// (ASCII letters, digits and ._~+-, in segments that aren't "." or "..")
static bool isSafeTemplateValue(const std::string& value)
{
	if (value.empty())
	{
		return false;
	}
	size_t segmentStart = 0;
	for (size_t i = 0; i <= value.size(); ++i)
	{
		if (i == value.size() || value[i] == '/')
		{
			const std::string segment = value.substr(segmentStart, i - segmentStart);
			if (segment == "." || segment == "..")
			{
				return false;
			}
			segmentStart = i + 1;
			continue;
		}
		const char c = value[i];
		const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
			|| c == '.' || c == '_' || c == '~' || c == '+' || c == '-';
		if (!safe)
		{
			return false;
		}
	}
	return true;
}

// Resolves "{{ json/pointer }}" placeholders (RFC 6901, without the leading slash) against a map entry, ex.
//   "https://github.com/Warzone2100/maps-{{download/repo}}/releases/download/{{download/path}}"
// The template must be an https URL with no placeholder before its path,
// and each value must pass isSafeTemplateValue().
static optional<std::string> resolveAssetTemplate(const std::string& urlTemplate, const json& mapEntry)
{
	const std::string scheme = "https://";
	if (urlTemplate.compare(0, scheme.size(), scheme) != 0)
	{
		return nullopt;
	}
	const size_t pathStart = urlTemplate.find('/', scheme.size());
	if (pathStart == std::string::npos || urlTemplate.find("{{") < pathStart)
	{
		return nullopt;
	}
	std::string result;
	size_t position = 0;
	while (position < urlTemplate.size())
	{
		size_t open = urlTemplate.find("{{", position);
		if (open == std::string::npos)
		{
			result.append(urlTemplate, position, std::string::npos);
			break;
		}
		result.append(urlTemplate, position, open - position);
		size_t close = urlTemplate.find("}}", open + 2);
		if (close == std::string::npos)
		{
			return nullopt; // (a malformed template)
		}
		std::string pointerStr = urlTemplate.substr(open + 2, close - (open + 2));
		// (trimmed)
		while (!pointerStr.empty() && isspace(static_cast<unsigned char>(pointerStr.front()))) { pointerStr.erase(pointerStr.begin()); }
		while (!pointerStr.empty() && isspace(static_cast<unsigned char>(pointerStr.back()))) { pointerStr.pop_back(); }
		try
		{
			const json& value = mapEntry.at(json::json_pointer("/" + pointerStr));
			const std::string valueStr = value.is_string() ? value.get<std::string>() : value.dump();
			if (!isSafeTemplateValue(valueStr))
			{
				return nullopt;
			}
			result += valueStr;
		}
		catch (const std::exception&)
		{
			return nullopt; // (a pointer that doesn't resolve)
		}
		position = close + 2;
	}
	return result;
}

static MAP_TILESET tilesetFromString(const std::string& tileset)
{
	std::string lowered = tileset;
	std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
	if (lowered == "urban") { return MAP_TILESET::URBAN; }
	if (lowered == "rockies") { return MAP_TILESET::ROCKIES; }
	return MAP_TILESET::ARIZONA;
}

static bool playerBalanceIsEqual(const json& playerObj)
{
	// As installed maps' balanced starts: equal starting units, structures, oil derricks, power generators and factories
	const char* keys[] = {"units", "structs", "resourceExtr", "pwrGen", "regFact", "vtolFact", "cyborgFact"};
	for (const char* key : keys)
	{
		auto it = playerObj.find(key);
		if (it == playerObj.end() || !it->is_object())
		{
			return false;
		}
		auto eqIt = it->find("eq");
		if (eqIt == it->end() || !eqIt->is_boolean() || !eqIt->get<bool>())
		{
			return false;
		}
	}
	return true;
}

static optional<MapBrowserEntry> entryFromMapJson(const json& mapEntry, const json& assetTemplates)
{
	try
	{
		MapBrowserEntry entry;
		entry.source = MapBrowserSource::Online;
		entry.displayName = WzString::fromUtf8(mapEntry.at("name").get<std::string>());
		entry.players = mapEntry.at("slots").get<int>();

		// (the author is a string or an array of strings)
		auto authorIt = mapEntry.find("author");
		if (authorIt != mapEntry.end())
		{
			if (authorIt->is_string())
			{
				entry.author = WzString::fromUtf8(authorIt->get<std::string>());
			}
			else if (authorIt->is_array())
			{
				WzString joined;
				for (const auto& author : *authorIt)
				{
					if (!author.is_string()) { continue; }
					if (!joined.isEmpty()) { joined += WzString::fromUtf8(", "); }
					joined += WzString::fromUtf8(author.get<std::string>());
				}
				entry.author = joined;
			}
		}
		entry.foldedName = mapBrowserFoldForSearch(entry.displayName);
		entry.foldedAuthor = mapBrowserFoldForSearch(entry.author);

		auto tilesetIt = mapEntry.find("tileset");
		if (tilesetIt != mapEntry.end() && tilesetIt->is_string())
		{
			entry.tileset = tilesetFromString(tilesetIt->get<std::string>());
		}

		// The index has every stat the filters need
		entry.detailsKnown = true;
		entry.detailsLoaded = true;
		const json& size = mapEntry.at("size");
		entry.mapWidth = size.at("w").get<uint32_t>();
		entry.mapHeight = size.at("h").get<uint32_t>();
		entry.oilWellsTotal = mapEntry.value("oilWells", 0u);
		entry.hasScavengers = (mapEntry.value("scavs", 0) > 0);
		auto playerIt = mapEntry.find("player");
		entry.balancedStart = (playerIt != mapEntry.end() && playerIt->is_object()) ? playerBalanceIsEqual(*playerIt) : false;
		if (playerIt != mapEntry.end() && playerIt->is_object())
		{
			auto parseRange = [&playerIt](const char* key, MapPlayerCountRange& range) {
				auto it = playerIt->find(key);
				if (it == playerIt->end() || !it->is_object()) { return; }
				range.eq = it->value("eq", true);
				range.min = it->value("min", 0u);
				range.max = it->value("max", 0u);
			};
			parseRange("units", entry.startCounts.units);
			parseRange("structs", entry.startCounts.structures);
			parseRange("resourceExtr", entry.startCounts.resourceExtractors);
			parseRange("pwrGen", entry.startCounts.powerGenerators);
			parseRange("regFact", entry.startCounts.regFactories);
			parseRange("vtolFact", entry.startCounts.vtolFactories);
			parseRange("cyborgFact", entry.startCounts.cyborgFactories);
			parseRange("researchCent", entry.startCounts.researchCenters);
			parseRange("defStruct", entry.startCounts.defenseStructures);
			entry.startCounts.valid = true;
		}
		entry.license = WzString::fromUtf8(mapEntry.value("license", ""));
		entry.createdDate = WzString::fromUtf8(mapEntry.value("created", ""));

		const json& download = mapEntry.at("download");
		// download.type tells prebuilt packages ("jsonv2") from script-generated maps ("script")
		entry.isScriptGenerated = (download.value("type", "") == "script");
		entry.hashHex = download.at("hash").get<std::string>();
		entry.downloadSize = download.value("size", static_cast<uint64_t>(0));

		// The asset URL templates, resolved for this entry
		auto downloadTemplatesIt = assetTemplates.find("download");
		if (downloadTemplatesIt != assetTemplates.end() && downloadTemplatesIt->is_array())
		{
			for (const auto& urlTemplate : *downloadTemplatesIt)
			{
				if (!urlTemplate.is_string()) { continue; }
				auto resolved = resolveAssetTemplate(urlTemplate.get<std::string>(), mapEntry);
				if (resolved.has_value())
				{
					entry.downloadUrls.push_back(resolved.value());
				}
			}
		}
		auto previewIt = assetTemplates.find("preview");
		if (previewIt != assetTemplates.end() && previewIt->is_object())
		{
			auto preview2dIt = previewIt->find("2d");
			if (preview2dIt != previewIt->end() && preview2dIt->is_string())
			{
				auto resolved = resolveAssetTemplate(preview2dIt->get<std::string>(), mapEntry);
				if (resolved.has_value())
				{
					entry.previewUrl = resolved.value();
				}
			}
		}
		return entry;
	}
	catch (const std::exception&)
	{
		return nullopt; // (a malformed entry is skipped)
	}
}

// An index page's next link as a path on WZ_MAPDB_BASE_URL (it may be a path, or a URL there)
static optional<std::string> nextPagePath(std::string next)
{
	const std::string origin = WZ_MAPDB_BASE_URL;
	if (next.compare(0, origin.size(), origin) == 0)
	{
		next.erase(0, origin.size());
	}
	if (next.empty() || next[0] != '/')
	{
		return nullopt;
	}
	return next;
}

// Parses one index page, appending its entries, and returns its "next" link (if any)
static bool parseIndexPage(const std::string& pageData, std::vector<MapBrowserEntry>& entriesOut, std::string& versionOut, optional<std::string>& nextLinkOut, std::string& errorOut)
{
	try
	{
		json page = json::parse(pageData);
		if (page.value("type", "") != WZ_MAPDB_INDEX_TYPE)
		{
			errorOut = "unexpected index type: " + page.value("type", "(missing)");
			return false;
		}
		versionOut = page.value("version", "");
		nextLinkOut = nullopt;
		auto linksIt = page.find("links");
		if (linksIt != page.end() && linksIt->is_object())
		{
			auto nextIt = linksIt->find("next");
			if (nextIt != linksIt->end() && nextIt->is_string())
			{
				auto nextPath = nextPagePath(nextIt->get<std::string>());
				if (!nextPath.has_value())
				{
					errorOut = "unexpected next link";
					return false;
				}
				nextLinkOut = nextPath;
			}
		}
		const json& assetTemplates = page.at("asset-url-templates");
		const json& maps = page.at("maps");
		if (!maps.is_array())
		{
			errorOut = "maps is not an array";
			return false;
		}
		for (const auto& mapEntry : maps)
		{
			auto entry = entryFromMapJson(mapEntry, assetTemplates);
			if (entry.has_value())
			{
				entriesOut.push_back(std::move(entry.value()));
			}
		}
		return true;
	}
	catch (const std::exception& e)
	{
		errorOut = e.what();
		return false;
	}
}

// Parses every cached page (from any thread)
static std::shared_ptr<OnlineMapsIndex> parseCachedIndex(const MapDBCacheInfo& cacheInfo)
{
	auto result = std::make_shared<OnlineMapsIndex>();
	result->fromCache = true;
	result->version = cacheInfo.version;
	for (size_t pageIdx = 0; pageIdx < cacheInfo.pages; ++pageIdx)
	{
		std::string pageData;
		if (!readCacheFile(indexPagePath(pageIdx).c_str(), pageData))
		{
			result->errorDetail = "missing cached page " + std::to_string(pageIdx);
			result->maps.clear();
			result->success = false;
			return result;
		}
		std::string version;
		optional<std::string> nextLink;
		if (!parseIndexPage(pageData, result->maps, version, nextLink, result->errorDetail))
		{
			result->maps.clear();
			result->success = false;
			return result;
		}
	}
	result->success = true;
	return result;
}

// MARK: - Index fetching

typedef std::function<void(std::shared_ptr<OnlineMapsIndex>)> IndexCompletionFunc;

static void deliverIndexResult(const std::shared_ptr<OnlineMapsIndex>& result, const IndexCompletionFunc& onDone)
{
	wzAsyncExecOnMainThread([result, onDone]() {
		if (onDone)
		{
			onDone(result);
		}
	});
}

// Serves the disk cache (even stale) if it can, or else the error (from any thread)
static void deliverCachedIndexOrError(const std::string& errorDetail, const IndexCompletionFunc& onDone)
{
	auto cacheInfo = readCacheInfo();
	if (cacheInfo.has_value())
	{
		auto cached = parseCachedIndex(cacheInfo.value());
		if (cached->success)
		{
			deliverIndexResult(cached, onDone);
			return;
		}
	}
	auto result = std::make_shared<OnlineMapsIndex>();
	result->success = false;
	result->errorDetail = errorDetail;
	deliverIndexResult(result, onDone);
}

// A fetch over several pages (used by one callback at a time, in turn)
struct IndexFetchContext
{
	std::vector<std::string> rawPages;
	std::vector<MapBrowserEntry> entries;
	std::string version;
	IndexCompletionFunc onDone;
};

static void fetchIndexPage(const std::shared_ptr<IndexFetchContext>& context, const std::string& pageLink)
{
	URLDataRequest request;
	request.url = std::string(WZ_MAPDB_BASE_URL) + pageLink;
	request.userAgent = version_getOriginUserAgentString();
	request.connectTimeoutMs = 10000;
	request.maxDownloadSizeLimit = WZ_MAPDB_PAGE_MAX_SIZE;
	request.autoRetryStrategy = URLRequestAutoRetryStrategy::RetryAfter(std::chrono::milliseconds(500), 2);
	request.onFailure = [context](const std::string& url, URLRequestFailureType type, std::shared_ptr<HTTPResponseDetails>) {
		// NOTE: When cancelled, this runs while the URL system holds its lock, so the cache fallback waits for
		// the main thread.
		std::string detail = std::string("index page fetch failed (") + to_string(type) + "): " + url;
		auto onDone = context->onDone;
		wzAsyncExecOnMainThread([detail, onDone]() {
			deliverCachedIndexOrError(detail, onDone);
		});
	};
	request.onResponse = [context](const std::string& url, const HTTPResponseDetails& response, const std::shared_ptr<MemoryStruct>& data) -> URLRequestHandlingBehavior {
		if (response.httpStatusCode() != 200 || data == nullptr || data->memory == nullptr)
		{
			deliverCachedIndexOrError("index page HTTP " + std::to_string(response.httpStatusCode()), context->onDone);
			return URLRequestHandlingBehavior::Done();
		}
		std::string pageData(data->memory, data->size);
		std::string version;
		optional<std::string> nextLink;
		std::string errorDetail;
		if (!parseIndexPage(pageData, context->entries, version, nextLink, errorDetail))
		{
			deliverCachedIndexOrError("index parse failed: " + errorDetail, context->onDone);
			return URLRequestHandlingBehavior::Done();
		}
		context->rawPages.push_back(std::move(pageData));
		if (context->version.empty())
		{
			context->version = version;
		}
		if (nextLink.has_value() && context->rawPages.size() < WZ_MAPDB_MAX_PAGES)
		{
			fetchIndexPage(context, nextLink.value());
			return URLRequestHandlingBehavior::Done();
		}
		// Every page fetched: store the cache, and deliver
		for (size_t pageIdx = 0; pageIdx < context->rawPages.size(); ++pageIdx)
		{
			writeCacheFile(indexPagePath(pageIdx).c_str(), context->rawPages[pageIdx].data(), context->rawPages[pageIdx].size());
		}
		writeCacheInfo(context->version, context->rawPages.size());
		auto result = std::make_shared<OnlineMapsIndex>();
		result->success = true;
		result->fromCache = false;
		result->version = context->version;
		result->maps = std::move(context->entries);
		deliverIndexResult(result, context->onDone);
		return URLRequestHandlingBehavior::Done();
	};
	trackRequestHandle(urlRequestData(request));
}

// Checks versions.json, and fetches the pages again only if the version changed.
// cachedVersion may be empty (no usable cache).
static void fetchVersionsThenIndex(const std::string& cachedVersion, const IndexCompletionFunc& onDone)
{
	URLDataRequest request;
	request.url = WZ_MAPDB_VERSIONS_URL;
	request.userAgent = version_getOriginUserAgentString();
	request.connectTimeoutMs = 10000;
	request.maxDownloadSizeLimit = 1 << 16;
	request.autoRetryStrategy = URLRequestAutoRetryStrategy::RetryAfter(std::chrono::milliseconds(500), 2);
	request.onFailure = [onDone](const std::string& url, URLRequestFailureType type, std::shared_ptr<HTTPResponseDetails>) {
		// (offline, or the server failed: a stale cache, on the main thread as in fetchIndexPage())
		std::string detail = std::string("versions fetch failed (") + to_string(type) + ")";
		wzAsyncExecOnMainThread([detail, onDone]() {
			deliverCachedIndexOrError(detail, onDone);
		});
	};
	request.onResponse = [cachedVersion, onDone](const std::string& url, const HTTPResponseDetails& response, const std::shared_ptr<MemoryStruct>& data) -> URLRequestHandlingBehavior {
		if (response.httpStatusCode() != 200 || data == nullptr || data->memory == nullptr)
		{
			deliverCachedIndexOrError("versions HTTP " + std::to_string(response.httpStatusCode()), onDone);
			return URLRequestHandlingBehavior::Done();
		}
		optional<std::string> latestVersion;
		try
		{
			json versions = json::parse(data->memory, data->memory + data->size);
			for (const auto& versionEntry : versions.at("versions"))
			{
				if (versionEntry.value("page", "") == WZ_MAPDB_INDEX_LINK)
				{
					latestVersion = versionEntry.value("version", "");
					break;
				}
			}
		}
		catch (const std::exception&)
		{
			// (versions.json doesn't parse: fetch everything)
		}
		if (latestVersion.has_value() && !cachedVersion.empty() && latestVersion.value() == cachedVersion)
		{
			// Unchanged: the cache is fresh again, and served
			auto cacheInfo = readCacheInfo();
			if (cacheInfo.has_value())
			{
				writeCacheInfo(cacheInfo->version, cacheInfo->pages);
				auto cached = parseCachedIndex(cacheInfo.value());
				if (cached->success)
				{
					deliverIndexResult(cached, onDone);
					return URLRequestHandlingBehavior::Done();
				}
			}
			// (the cache can't be used: fetch everything)
		}
		auto context = std::make_shared<IndexFetchContext>();
		context->onDone = onDone;
		fetchIndexPage(context, WZ_MAPDB_INDEX_LINK);
		return URLRequestHandlingBehavior::Done();
	};
	trackRequestHandle(urlRequestData(request));
}

// MARK: - Compat-check switch

static std::mutex disabledMutex;
static bool mapDBDisabled = false;
static std::string mapDBDisabledInfoLinkURL;

void WzMapsDatabase::setDisabled(const std::string& infoLinkURL)
{
	std::lock_guard<std::mutex> lock(disabledMutex);
	mapDBDisabled = true;
	mapDBDisabledInfoLinkURL = infoLinkURL;
}

bool WzMapsDatabase::isDisabled()
{
	std::lock_guard<std::mutex> lock(disabledMutex);
	return mapDBDisabled;
}

std::string WzMapsDatabase::disabledInfoLink()
{
	std::lock_guard<std::mutex> lock(disabledMutex);
	return mapDBDisabledInfoLinkURL;
}

void WzMapsDatabase::loadIndex(bool forceRefresh, const IndexCompletionFunc& onDone)
{
	if (isDisabled())
	{
		auto result = std::make_shared<OnlineMapsIndex>();
		result->errorDetail = "The maps database is disabled by the compatibility check";
		deliverIndexResult(result, onDone);
		return;
	}
	ensureCacheDirs();
	auto cacheInfo = readCacheInfo();
	if (!forceRefresh && cacheInfo.has_value() && time(nullptr) < cacheInfo->validThru)
	{
		auto cached = parseCachedIndex(cacheInfo.value());
		if (cached->success)
		{
			// (delivered later, as on every path)
			deliverIndexResult(cached, onDone);
			return;
		}
	}
	fetchVersionsThenIndex(cacheInfo.has_value() ? cacheInfo->version : std::string(), onDone);
}

// MARK: - Preview images

// Decodes a PNG to a full-size RGBA image (from any thread)
static std::unique_ptr<iV_Image> decodePreviewPNG(const std::vector<unsigned char>& pngData)
{
	auto decoded = std::make_unique<iV_Image>();
	auto loadResult = iV_loadImage_PNG(pngData, decoded.get());
	if (!loadResult.noError() || decoded->width() == 0 || decoded->height() == 0)
	{
		return nullptr;
	}
	if (!decoded->convert_to_rgba())
	{
		return nullptr;
	}
	return decoded;
}

// Decodes a PNG and scales it down to a thumbnail-sized RGBA image (from any thread)
static std::unique_ptr<iV_Image> decodeAndDownscalePreview(const std::vector<unsigned char>& pngData)
{
	auto decodedPtr = decodePreviewPNG(pngData);
	if (decodedPtr == nullptr)
	{
		return nullptr;
	}
	iV_Image& decoded = *decodedPtr;
	constexpr unsigned maxSize = 64; // MapDetailsResult::MAP_THUMBNAIL_MAX_SIZE
	unsigned srcW = decoded.width();
	unsigned srcH = decoded.height();
	float scale = std::min(1.f, static_cast<float>(maxSize) / static_cast<float>(std::max(srcW, srcH)));
	unsigned outW = std::max(1u, static_cast<unsigned>(srcW * scale + 0.5f));
	unsigned outH = std::max(1u, static_cast<unsigned>(srcH * scale + 0.5f));
	auto output = std::make_unique<iV_Image>();
	if (!output->allocate(outW, outH, 4, true))
	{
		return nullptr;
	}
	unsigned char *dst = output->bmp_w();
	const unsigned char *src = decoded.bmp();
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
	return output;
}

static void startPreviewNetworkFetch(const std::string& hashHex, const std::string& previewUrl,
	const std::function<std::unique_ptr<iV_Image>(const std::vector<unsigned char>&)>& decode,
	const std::function<void()>& clearInFlight,
	const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone);

// Fetches a preview, from the cache database first (which keeps the PNG as fetched, for both sizes).
// fullSize skips the scaling down to a thumbnail.
static bool requestPreviewInternal(const std::string& hashHex, const std::string& previewUrl, bool fullSize, const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone)
{
	if (hashHex.empty() || previewUrl.empty())
	{
		return false;
	}
	// (the hash becomes a cache file name)
	if (hashHex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
	{
		return false;
	}
	std::string inFlightKey = hashHex + (fullSize ? ":full" : ":thumb");
	{
		std::lock_guard<std::mutex> lock(requestsMutex);
		uint32_t now = wzGetTicks();
		auto it = previewsInFlight.find(inFlightKey);
		if (it != previewsInFlight.end())
		{
			if (now - it->second < WZ_MAPDB_PREVIEW_INFLIGHT_STALE_MS)
			{
				return false;
			}
			it->second = now; // (a stale entry, from a lost completion: taken over)
		}
		else
		{
			previewsInFlight.emplace(inFlightKey, now);
		}
	}
	auto clearInFlight = [inFlightKey]() {
		std::lock_guard<std::mutex> lock(requestsMutex);
		previewsInFlight.erase(inFlightKey);
	};
	auto decode = [fullSize](const std::vector<unsigned char>& pngData) {
		return fullSize ? decodePreviewPNG(pngData) : decodeAndDownscalePreview(pngData);
	};

	// The cache database first (by hash, so it never goes stale).
	// The lookup and the decode run on the cache's writer thread.
	WzMapGenCacheDB *cacheDB = mapGenCacheDB();
	if (cacheDB != nullptr)
	{
		std::string hashHexCopy = hashHex;
		std::string previewUrlCopy = previewUrl;
		cacheDB->findOnlinePreviewAsync(hashHex, [hashHexCopy, previewUrlCopy, decode, clearInFlight, onDone](optional<std::vector<unsigned char>> cachedPng) {
			// (on the cache's thread)
			if (cachedPng.has_value())
			{
				auto image = decode(cachedPng.value());
				if (image != nullptr)
				{
					auto sharedImage = std::make_shared<std::unique_ptr<iV_Image>>(std::move(image));
					wzAsyncExecOnMainThread([clearInFlight, onDone, sharedImage]() {
						clearInFlight();
						onDone(std::move(*sharedImage), false);
					});
					return;
				}
				// (a corrupt cached preview: fetched again, which replaces it)
			}
			// (from the main thread: the cache thread runs until after urlRequestShutdown(), which nothing may race)
			wzAsyncExecOnMainThread([hashHexCopy, previewUrlCopy, decode, clearInFlight, onDone]() {
				startPreviewNetworkFetch(hashHexCopy, previewUrlCopy, decode, clearInFlight, onDone);
			});
		});
		return true;
	}
	startPreviewNetworkFetch(hashHex, previewUrl, decode, clearInFlight, onDone);
	return true;
}

// Requests preview.png from the network
static void startPreviewNetworkFetch(const std::string& hashHex, const std::string& previewUrl,
	const std::function<std::unique_ptr<iV_Image>(const std::vector<unsigned char>&)>& decode,
	const std::function<void()>& clearInFlight,
	const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone)
{
	URLDataRequest request;
	request.url = previewUrl;
	request.userAgent = version_getOriginUserAgentString();
	request.connectTimeoutMs = 10000;
	// (a stalled preview mustn't hold its fetch slot until the low-speed abort)
	request.totalTimeoutMs = 15000;
	request.maxDownloadSizeLimit = WZ_MAPDB_PREVIEW_MAX_SIZE;
	request.onFailure = [clearInFlight, onDone](const std::string&, URLRequestFailureType, std::shared_ptr<HTTPResponseDetails>) {
		// On the main thread, as in fetchIndexPage() (clearInFlight locks requestsMutex, which mustn't happen here)
		wzAsyncExecOnMainThread([clearInFlight, onDone]() {
			// (a transport failure, ex. couldn't connect, a timeout, or cancelled, can be retried)
			clearInFlight();
			onDone(nullptr, true);
		});
	};
	std::string hashHexCopy = hashHex;
	request.onResponse = [clearInFlight, onDone, hashHexCopy, decode](const std::string&, const HTTPResponseDetails& response, const std::shared_ptr<MemoryStruct>& data) -> URLRequestHandlingBehavior {
		std::unique_ptr<iV_Image> image;
		if (response.httpStatusCode() == 200 && data != nullptr && data->memory != nullptr && data->size > 0)
		{
			std::vector<unsigned char> pngData(data->memory, data->memory + data->size);
			image = decode(pngData);
			if (image != nullptr)
			{
				// The full-size PNG is cached as fetched, for any size later (ex. the details pane)
				if (WzMapGenCacheDB *db = mapGenCacheDB())
				{
					db->storeOnlinePreview(hashHexCopy, data->memory, data->size);
				}
			}
		}
		clearInFlight();
		// (a shared_ptr, as std::function can't hold a move-only capture)
		auto sharedImage = std::make_shared<std::unique_ptr<iV_Image>>(std::move(image));
		wzAsyncExecOnMainThread([onDone, sharedImage]() {
			// (the server's final answer, ex. a 404, or data that won't decode, isn't retried)
			onDone(std::move(*sharedImage), false);
		});
		return URLRequestHandlingBehavior::Done();
	};
	trackRequestHandle(urlRequestData(request));
}

bool WzMapsDatabase::requestPreview(const std::string& hashHex, const std::string& previewUrl, const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone)
{
	return requestPreviewInternal(hashHex, previewUrl, /*fullSize=*/false, onDone);
}

bool WzMapsDatabase::requestPreviewFullSize(const std::string& hashHex, const std::string& previewUrl, const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone)
{
	return requestPreviewInternal(hashHex, previewUrl, /*fullSize=*/true, onDone);
}

// MARK: - Map download, check and install

using WzMapsDatabase::MapDownloadResult;

// The map name, safe in a file name, for the install path
static std::string sanitizeMapFileNameComponent(const WzString& name)
{
	std::string result;
	for (char c : name.toUtf8())
	{
		if (isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')
		{
			result += c;
		}
		else
		{
			result += '_';
		}
	}
	if (result.size() > 64)
	{
		result.resize(64);
	}
	if (result.empty())
	{
		result = "map";
	}
	return result;
}

struct MapDownloadContext
{
	std::string hashHex;
	std::vector<std::string> urls;
	uint64_t expectedSize = 0;
	std::string installPath;		// the PHYSFS path, "maps/<...>.wz"
	std::function<void(uint64_t, uint64_t)> onProgress;
	std::function<void(std::shared_ptr<MapDownloadResult>)> onDone;
	int64_t lastForwardedProgress = 0;
};

static void deliverDownloadResult(const std::shared_ptr<MapDownloadContext>& context, const std::shared_ptr<MapDownloadResult>& result)
{
	{
		std::lock_guard<std::mutex> lock(requestsMutex);
		downloadsInFlight.erase(context->hashHex);
	}
	auto onDone = context->onDone;
	wzAsyncExecOnMainThread([onDone, result]() {
		if (onDone)
		{
			onDone(result);
		}
	});
}

static void fetchMapDownloadUrl(const std::shared_ptr<MapDownloadContext>& context, size_t urlIdx)
{
	if (urlIdx >= context->urls.size())
	{
		auto result = std::make_shared<MapDownloadResult>();
		result->errorDetail = "all download URLs failed";
		deliverDownloadResult(context, result);
		return;
	}

	URLDataRequest request;
	request.url = context->urls[urlIdx];
	request.connectTimeoutMs = 10000;
	// (the index's size and a little more: the check after rejects any other size, this only stops a runaway response)
	request.maxDownloadSizeLimit = static_cast<curl_off_t>(context->expectedSize) + 4096;
	request.progressCallback = [context](const std::string&, int64_t dltotal, int64_t dlnow) {
		// (progress goes to the main thread at most every 8 KB, as curl calls this very often)
		if (dlnow - context->lastForwardedProgress < 8192 && dlnow != dltotal)
		{
			return;
		}
		context->lastForwardedProgress = dlnow;
		auto onProgress = context->onProgress;
		uint64_t total = (dltotal > 0) ? static_cast<uint64_t>(dltotal) : context->expectedSize;
		uint64_t now = (dlnow > 0) ? static_cast<uint64_t>(dlnow) : 0;
		wzAsyncExecOnMainThread([onProgress, now, total]() {
			if (onProgress)
			{
				onProgress(now, total);
			}
		});
	};
	request.onFailure = [context, urlIdx](const std::string& url, URLRequestFailureType type, std::shared_ptr<HTTPResponseDetails>) {
		// (everything waits for the main thread, as when cancelled this runs under the URL system's lock)
		bool wasCancelled = (type == URLRequestFailureType::CANCELLED || type == URLRequestFailureType::CANCELLED_BY_SHUTDOWN);
		std::string detail = std::string("download failed (") + to_string(type) + "): " + url;
		wzAsyncExecOnMainThread([context, urlIdx, wasCancelled, detail]() {
			if (wasCancelled)
			{
				auto result = std::make_shared<MapDownloadResult>();
				result->cancelled = true;
				result->errorDetail = detail;
				deliverDownloadResult(context, result);
				return;
			}
			debug(LOG_WZ, "Map download: %s", detail.c_str());
			fetchMapDownloadUrl(context, urlIdx + 1); // (the next mirror)
		});
	};
	request.onResponse = [context, urlIdx](const std::string& url, const HTTPResponseDetails& response, const std::shared_ptr<MemoryStruct>& data) -> URLRequestHandlingBehavior {
		std::string failDetail;
		if (response.httpStatusCode() != 200 || data == nullptr || data->memory == nullptr)
		{
			failDetail = "HTTP " + std::to_string(response.httpStatusCode()) + ": " + url;
		}
		else if (static_cast<uint64_t>(data->size) != context->expectedSize)
		{
			failDetail = "size mismatch (" + std::to_string(data->size) + " != " + std::to_string(context->expectedSize) + "): " + url;
		}
		else
		{
			// The sha256 is checked in memory, before anything is written to maps/
			std::string actualHash = sha256Sum(data->memory, data->size).toString();
			std::string expectedHash = context->hashHex;
			std::transform(expectedHash.begin(), expectedHash.end(), expectedHash.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
			if (actualHash != expectedHash)
			{
				failDetail = "sha256 mismatch: " + url;
			}
			else if (!writeCacheFile(context->installPath.c_str(), data->memory, data->size))
			{
				// (not the mirror's fault: the failure is delivered)
				PHYSFS_delete(context->installPath.c_str());
				auto result = std::make_shared<MapDownloadResult>();
				result->errorDetail = "failed to write " + context->installPath;
				deliverDownloadResult(context, result);
				return URLRequestHandlingBehavior::Done();
			}
			else
			{
				auto result = std::make_shared<MapDownloadResult>();
				result->success = true;
				result->installedPath = context->installPath;
				deliverDownloadResult(context, result);
				return URLRequestHandlingBehavior::Done();
			}
		}
		// (this URL failed: the next mirror, from the main thread)
		wzAsyncExecOnMainThread([context, urlIdx, failDetail]() {
			debug(LOG_WZ, "Map download: %s", failDetail.c_str());
			fetchMapDownloadUrl(context, urlIdx + 1);
		});
		return URLRequestHandlingBehavior::Done();
	};

	AsyncURLRequestHandle handle = urlRequestData(request);
	{
		std::lock_guard<std::mutex> lock(requestsMutex);
		downloadsInFlight[context->hashHex] = handle;	// (the hash's current attempt)
	}
}

void WzMapsDatabase::downloadAndInstallMap(const MapBrowserEntry& entry,
	const std::function<void(uint64_t bytesNow, uint64_t bytesTotal)>& onProgress,
	const std::function<void(std::shared_ptr<MapDownloadResult>)>& onDone)
{
	ASSERT_OR_RETURN(, onDone != nullptr, "Missing onDone");
	if (entry.hashHex.empty() || entry.downloadUrls.empty() || entry.downloadSize == 0)
	{
		auto result = std::make_shared<MapDownloadResult>();
		result->errorDetail = "entry has no download info";
		onDone(result);
		return;
	}
	if (entry.downloadSize > WZ_MAPDB_MAP_MAX_SIZE)
	{
		auto result = std::make_shared<MapDownloadResult>();
		result->errorDetail = "map is larger than the download limit (" + std::to_string(entry.downloadSize) + " bytes)";
		onDone(result);
		return;
	}
	{
		std::lock_guard<std::mutex> lock(requestsMutex);
		if (downloadsInFlight.count(entry.hashHex) > 0)
		{
			return; // (already downloading)
		}
		// (the slot is held, and fetchMapDownloadUrl() gives it a handle)
		downloadsInFlight[entry.hashHex] = nullptr;
	}

	auto context = std::make_shared<MapDownloadContext>();
	context->hashHex = entry.hashHex;
	context->urls = entry.downloadUrls;
	context->expectedSize = entry.downloadSize;
	context->installPath = std::string("maps/") + std::to_string(entry.players) + "c-"
		+ sanitizeMapFileNameComponent(entry.displayName) + "-" + entry.hashHex + ".wz";
	context->onProgress = onProgress;
	context->onDone = onDone;
	fetchMapDownloadUrl(context, 0);
}
