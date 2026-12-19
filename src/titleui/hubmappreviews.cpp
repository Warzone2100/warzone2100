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

#include "hubmappreviews.h"
#include "mapthumbnailcache.h"

#include "lib/ivis_opengl/pieblitfunc.h"

#include "../levels.h"
#include "../mapbrowserinstalled.h"
#include "../mapsdatabaseclient.h"
#include "../mapthumbnailworker.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

/// The largest side of a map's picture (the map popover's)
constexpr unsigned PREVIEW_SIZE = 256;

struct PreviewState
{
	std::unordered_map<std::string, HubMapInfo> maps;
	/// Whether each map's picture was found (it can leave the thumbnail cache later)
	std::unordered_map<std::string, bool> pictured;
	std::unique_ptr<MapThumbnailWorker> worker;
	/// The maps waiting on the worker, by the level it reads
	std::unordered_map<std::string, std::vector<std::string>> jobs;
	std::shared_ptr<OnlineMapsIndex> index;
	std::unordered_map<std::string, size_t> indexByHash;
	bool indexLoading = false;
	bool indexFailed = false;
	/// The maps waiting on the index
	std::vector<std::string> waiting;
	/// Counts the cancels, so a lookup started before one ends quietly
	uint32_t epoch = 0;
};

PreviewState &state()
{
	static PreviewState instance;
	return instance;
}

std::string mapKey(const WzString &name, const std::string &hash)
{
	return hash.empty() ? "name:" + name.toStdString() : "hash:" + hash;
}

std::string imageKey(const std::string &key)
{
	return "hub:" + key;
}

/// A map's hash, from its key (empty for a built-in map)
std::string hashOf(const std::string &key)
{
	return key.compare(0, 5, "hash:") == 0 ? key.substr(5) : std::string();
}

void finish(const std::string &key, iV_Image *image)
{
	PreviewState &s = state();
	auto it = s.maps.find(key);
	if (it == s.maps.end())
	{
		return;
	}
	it->second.done = true;
	const bool hasImage = image != nullptr && image->width() > 0 && image->height() > 0;
	s.pictured[key] = hasImage;
	MapThumbnailCache::instance().store(imageKey(key), hasImage ? std::move(*image) : iV_Image());
}

void findInIndex(const std::string &key)
{
	PreviewState &s = state();
	auto it = s.maps.find(key);
	auto found = s.indexByHash.find(hashOf(key));
	if (it == s.maps.end() || !s.index || found == s.indexByHash.end())
	{
		finish(key, nullptr);
		return;
	}
	const MapBrowserEntry &entry = s.index->maps[found->second];
	const WzString name = it->second.entry.displayName;
	it->second.entry = entry;
	it->second.entry.displayName = name;
	it->second.source = HubMapSource::Online;
	if (entry.previewUrl.empty())
	{
		finish(key, nullptr);
		return;
	}
	const uint32_t epoch = s.epoch;
	const bool started = WzMapsDatabase::requestPreviewFullSize(entry.hashHex, entry.previewUrl, [key, epoch](std::unique_ptr<iV_Image> image, bool) {
		if (state().epoch == epoch)
		{
			finish(key, image.get());
		}
	});
	if (!started)
	{
		// (the map browser is fetching it)
		finish(key, nullptr);
	}
}

void lookUpOnline(const std::string &key)
{
	PreviewState &s = state();
	if (WzMapsDatabase::isDisabled() || s.indexFailed)
	{
		finish(key, nullptr);
		return;
	}
	if (s.index)
	{
		findInIndex(key);
		return;
	}
	s.waiting.push_back(key);
	if (s.indexLoading)
	{
		return;
	}
	s.indexLoading = true;
	const uint32_t epoch = s.epoch;
	WzMapsDatabase::loadIndex(false, [epoch](std::shared_ptr<OnlineMapsIndex> index) {
		PreviewState &st = state();
		if (index && index->success)
		{
			st.index = index;
			st.indexByHash.clear();
			for (size_t i = 0; i < index->maps.size(); ++i)
			{
				st.indexByHash[index->maps[i].hashHex] = i;
			}
		}
		if (st.epoch != epoch)
		{
			// (a cancel came between: the maps waiting now wait on a newer load)
			return;
		}
		st.indexLoading = false;
		// (offline: no more tries until the screen opens again)
		st.indexFailed = !st.index;
		std::vector<std::string> keys;
		keys.swap(st.waiting);
		for (const auto &key : keys)
		{
			if (st.index)
			{
				findInIndex(key);
			}
			else
			{
				finish(key, nullptr);
			}
		}
	});
}

void takeResult(MapDetailsResult &result)
{
	PreviewState &s = state();
	auto job = s.jobs.find(result.levelName);
	if (job == s.jobs.end())
	{
		return;
	}
	const std::vector<std::string> keys = job->second;
	s.jobs.erase(job);
	for (size_t i = 0; i < keys.size(); ++i)
	{
		const std::string &key = keys[i];
		auto it = s.maps.find(key);
		if (it == s.maps.end())
		{
			continue;
		}
		const std::string hash = hashOf(key);
		// An installed map with this name but another hash is another version of it
		if (!result.loaded || (!hash.empty() && result.packageHashHex != hash))
		{
			if (hash.empty())
			{
				finish(key, nullptr);
			}
			else
			{
				it->second.source = HubMapSource::Unknown;
				lookUpOnline(key);
			}
			continue;
		}
		mapBrowserApplyDetails(it->second.entry, result);
		it->second.entry.players = result.players;
		// (the last of them takes the picture, the others a copy)
		if (i + 1 < keys.size())
		{
			iV_Image copy;
			copy.duplicate(result.thumbnail);
			finish(key, &copy);
		}
		else
		{
			finish(key, &result.thumbnail);
		}
	}
}

} // namespace

void hubRequestMapPreview(const WzString &name, const std::string &hash)
{
	if (name.isEmpty())
	{
		return;
	}
	PreviewState &s = state();
	const std::string key = mapKey(name, hash);
	auto known = s.maps.find(key);
	if (known != s.maps.end())
	{
		// A picture that left the thumbnail cache (ex. the map browser cleared it) is read again
		auto pictured = s.pictured.find(key);
		if (!known->second.done || pictured == s.pictured.end() || !pictured->second || MapThumbnailCache::instance().known(imageKey(key)))
		{
			return;
		}
		s.maps.erase(known);
		s.pictured.erase(pictured);
	}
	HubMapInfo &info = s.maps[key];
	info.entry.displayName = name;

	// A built-in map is found by its name, an installed one by its name and then its hash (read on the worker)
	LEVEL_DATASET *level = levFindDataSet(name.toUtf8().c_str());
	const bool builtIn = level != nullptr && level->realFileName == nullptr;
	const bool usable = level != nullptr && level->game >= 0 && level->game < LEVEL_MAXFILES && !level->apDataFiles[level->game].empty();
	if (usable && builtIn == hash.empty())
	{
		info.source = builtIn ? HubMapSource::BuiltIn : HubMapSource::Installed;
		info.entry.players = std::max<int>(0, level->players);
		info.entry.tileset = guessMapTilesetType(level);
		MapMetadataJob job;
		job.levelName = level->pName;
		job.realFileName = builtIn ? std::string() : std::string(level->realFileName);
		job.levelFilePath = level->apDataFiles[level->game];
		job.players = static_cast<uint8_t>(info.entry.players);
		job.tilesetGuess = info.entry.tileset;
		job.thumbnailMaxSize = PREVIEW_SIZE;
		if (!s.worker)
		{
			const uint32_t epoch = s.epoch;
			s.worker = std::make_unique<MapThumbnailWorker>([epoch](std::shared_ptr<MapDetailsResult> result) {
				if (result && state().epoch == epoch)
				{
					takeResult(*result);
				}
			});
		}
		s.jobs[job.levelName].push_back(key);
		s.worker->request(job, true);
		return;
	}
	if (hash.empty())
	{
		finish(key, nullptr);
		return;
	}
	lookUpOnline(key);
}

const HubMapInfo *hubMapInfo(const WzString &name, const std::string &hash)
{
	PreviewState &s = state();
	auto it = s.maps.find(mapKey(name, hash));
	return it != s.maps.end() ? &it->second : nullptr;
}

bool hubHasMapPreview(const WzString &name, const std::string &hash)
{
	unsigned w = 0;
	unsigned h = 0;
	return !name.isEmpty() && MapThumbnailCache::instance().texture(imageKey(mapKey(name, hash)), w, h) != nullptr && w > 0 && h > 0;
}

bool hubDrawMapPreview(const WzString &name, const std::string &hash, const WzRect &rect, HubPreviewFit fit)
{
	if (name.isEmpty() || rect.width() <= 0 || rect.height() <= 0)
	{
		return false;
	}
	unsigned w = 0;
	unsigned h = 0;
	gfx_api::texture *texture = MapThumbnailCache::instance().texture(imageKey(mapKey(name, hash)), w, h);
	if (texture == nullptr || w == 0 || h == 0)
	{
		return false;
	}
	const float rectAspect = static_cast<float>(rect.width()) / static_cast<float>(rect.height());
	const float pictureAspect = static_cast<float>(w) / static_cast<float>(h);
	int srcW = static_cast<int>(w);
	int srcH = static_cast<int>(h);
	WzRect dest = rect;
	if (fit == HubPreviewFit::Fit)
	{
		// The whole picture, centered
		if (pictureAspect > rectAspect)
		{
			const int destH = std::max(1, static_cast<int>(std::lround(static_cast<float>(rect.width()) / pictureAspect)));
			dest = WzRect(rect.x(), rect.y() + (rect.height() - destH) / 2, rect.width(), destH);
		}
		else
		{
			const int destW = std::max(1, static_cast<int>(std::lround(static_cast<float>(rect.height()) * pictureAspect)));
			dest = WzRect(rect.x() + (rect.width() - destW) / 2, rect.y(), destW, rect.height());
		}
	}
	else if (pictureAspect > rectAspect)
	{
		// The middle of the picture, in the rect's proportions
		srcW = std::max(1, static_cast<int>(std::lround(static_cast<float>(h) * rectAspect)));
	}
	else
	{
		srcH = std::max(1, static_cast<int>(std::lround(static_cast<float>(w) / rectAspect)));
	}
	TextureRegionDraw region;
	region.position = Vector2f(static_cast<float>(dest.x()), static_cast<float>(dest.y()));
	region.size = Vector2f(static_cast<float>(dest.width()), static_cast<float>(dest.height()));
	region.texturePosition = Vector2i((static_cast<int>(w) - srcW) / 2, (static_cast<int>(h) - srcH) / 2);
	region.textureSize = Vector2i(srcW, srcH);
	region.colour = WZCOL_WHITE;
	iV_DrawTextureRegions(*texture, Vector2i(static_cast<int>(w), static_cast<int>(h)), {region});
	return true;
}

void hubCancelMapPreviews()
{
	PreviewState &s = state();
	++s.epoch;
	s.worker.reset();
	s.jobs.clear();
	s.waiting.clear();
	s.indexLoading = false;
	s.indexFailed = false;
	// The maps still looking are asked again next time
	for (auto it = s.maps.begin(); it != s.maps.end();)
	{
		it = it->second.done ? std::next(it) : s.maps.erase(it);
	}
}
