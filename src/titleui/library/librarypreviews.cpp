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

#include "librarypreviews.h"

#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/png_util.h"
#include "lib/netplay/netplay.h"
#include "lib/netplay/netreplay.h"

#include "../../gamestate_savegame.h"
#include "../../knownplayers.h"
#include "../../levels.h"
#include "../../mapbrowserinstalled.h"
#include "../../mapthumbnailworker.h"
#include "../../init.h"
#include "../../modding.h"
#include "../../modinfo.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

/// The largest a decoded preview is kept (a save's screenshot is written at this size)
static constexpr int PREVIEW_MAX_WIDTH = 480;
static constexpr int PREVIEW_MAX_HEIGHT = 270;
static constexpr unsigned MAP_THUMBNAIL_SIZE = 256;

namespace
{

struct WorkerJob
{
	LibraryItemKind kind = LibraryItemKind::Save;
	std::string path;
	bool image = false; ///< decode the save's preview image (else read the details)
	std::string file;   ///< the preview image's file name, in the save's folder
};

struct WorkerResult
{
	std::string path;
	bool image = false;
	LibraryItemDetails details;
	std::unique_ptr<iV_Image> decoded;
};

/// A map's thumbnail, and the map's size in tiles
struct MapImage
{
	iV_Image image;
	uint32_t mapWidth = 0;
	uint32_t mapHeight = 0;
};

struct CachedTexture
{
	std::unique_ptr<gfx_api::texture> texture;
	int width = 0;
	int height = 0;
	bool isMap = false;
	std::list<std::string>::iterator lruPosition;
};

}

static std::string versionFromTagArray(const nlohmann::json &tags)
{
	if (!tags.is_array() || tags.size() != 3 || !tags[0].is_number_unsigned() || !tags[1].is_number_unsigned() || !tags[2].is_number_unsigned())
	{
		return std::string();
	}
	if (tags[0].get<unsigned>() == 0 && tags[1].get<unsigned>() == 0 && tags[2].get<unsigned>() == 0)
	{
		return std::string();
	}
	return astringf("%u.%u.%u", tags[0].get<unsigned>(), tags[1].get<unsigned>(), tags[2].get<unsigned>());
}

static nlohmann::json readJsonFile(const std::string &path)
{
	std::vector<char> buffer;
	if (!PHYSFS_exists(path.c_str()) || !loadFileToBufferVector(path.c_str(), buffer, false, false))
	{
		return nlohmann::json();
	}
	return nlohmann::json::parse(buffer.begin(), buffer.end(), nullptr, false);
}

/// The tiles from main.json's scrollMin to its scrollMax (each [x, y]), or an empty rect
static WzRect readScrollArea(const nlohmann::json &main)
{
	const auto point = [&main](const char *key) -> nonstd::optional<glm::ivec2> {
		auto it = main.find(key);
		if (it == main.end() || !it->is_array() || it->size() != 2 || !(*it)[0].is_number_integer() || !(*it)[1].is_number_integer())
		{
			return nonstd::nullopt;
		}
		return glm::ivec2((*it)[0].get<int>(), (*it)[1].get<int>());
	};
	const nonstd::optional<glm::ivec2> min = point("scrollMin");
	const nonstd::optional<glm::ivec2> max = point("scrollMax");
	if (!min.has_value() || !max.has_value() || min->x < 0 || min->y < 0 || max->x <= min->x || max->y <= min->y)
	{
		return WzRect();
	}
	return WzRect(min.value(), max.value());
}

/// An installed campaign mod's details by its file name, for saves whose sidecar doesn't name their mods.
/// Without its version, which can differ from the one the save was made with.
static optional<gamestate::savegame::SavegameCampaignMod> installedCampaignMod(const std::string &file)
{
	if (file.empty() || file[0] == '.' || file.find_first_of("/\\:") != std::string::npos)
	{
		return nullopt;
	}
	static std::mutex mutex;
	static std::unordered_map<std::string, optional<gamestate::savegame::SavegameCampaignMod>> read;
	std::lock_guard<std::mutex> lock(mutex);
	auto it = read.find(file);
	if (it != read.end())
	{
		return it->second;
	}
	optional<gamestate::savegame::SavegameCampaignMod> result;
	const std::string path = std::string(versionedModsPath(MODS_CAMPAIGN)) + "/" + file;
	if (const char *realDir = PHYSFS_getRealDir(path.c_str()))
	{
		const optional<WZModInfo> modInfo = loadModInfoFromRealPath(realDir + convertToPlatformDependentPath(path.c_str()).toStdString());
		if (modInfo.has_value())
		{
			result = gamestate::savegame::SavegameCampaignMod{ file, modInfo->name, std::string(), modInfo->author, modInfo->type == WzModType::AlternateCampaign };
		}
	}
	read.emplace(file, result);
	return result;
}

static void readSaveDetails(const std::string &folder, LibraryItemDetails &details)
{
	gamestate::savegame::SavegameMetadata meta;
	if (gamestate::savegame::readSavegameMetadata(folder, meta))
	{
		details.hasMetadata = true;
		details.levelName = meta.levelName;
		details.gameTime = meta.gameTime;
		const auto &tag = meta.latestTagArray;
		details.version = (tag[0] || tag[1] || tag[2]) ? astringf("%u.%u.%u", static_cast<unsigned>(tag[0]), static_cast<unsigned>(tag[1]), static_cast<unsigned>(tag[2])) : meta.buildTag;
		for (const auto &mod : meta.mods)
		{
			auto named = std::find_if(meta.campaignMods.begin(), meta.campaignMods.end(), [&mod](const gamestate::savegame::SavegameCampaignMod &m) { return m.file == mod.name; });
			const optional<gamestate::savegame::SavegameCampaignMod> info = named != meta.campaignMods.end() ? *named : installedCampaignMod(mod.name);
			if (!info.has_value() || (info->alternateCampaign && !details.campaign.empty()))
			{
				details.mods.push_back(mod.name);
			}
			else if (info->alternateCampaign)
			{
				details.campaign = info->name;
				details.campaignVersion = info->version;
				details.campaignAuthor = info->author;
			}
			else
			{
				details.balanceMods.push_back(info->name);
			}
		}
		if (!meta.previewImage.empty() && PHYSFS_exists((folder + "/" + meta.previewImage).c_str()))
		{
			details.previewFile = meta.previewImage;
		}
	}
	else
	{
		// Older saves: the level and time from gam.json, the version from save-info.json
		const nlohmann::json gam = readJsonFile(folder + "/gam.json");
		if (gam.is_object())
		{
			details.hasMetadata = true;
			details.levelName = gam.value("levelName", std::string());
			details.gameTime = gam.value("gameTime", 0u);
		}
		const nlohmann::json info = readJsonFile(folder + "/save-info.json");
		if (info.is_object() && info.contains("latestTagArray"))
		{
			details.version = versionFromTagArray(info.at("latestTagArray"));
		}
	}
	const nlohmann::json main = readJsonFile(folder + "/main.json");
	if (main.is_object())
	{
		details.scrollArea = readScrollArea(main);
	}
}

static void readReplayDetails(const std::string &path, LibraryItemDetails &details)
{
	nlohmann::json settings;
	if (!NETreplayLoadSettingsPreamble(path, settings))
	{
		return;
	}
	auto optionsIt = settings.find("gameOptions");
	if (optionsIt == settings.end() || !optionsIt->is_object())
	{
		return;
	}
	const nlohmann::json &options = *optionsIt;
	details.hasMetadata = true;
	details.version = options.value("versionString", std::string());
	// (the slots past the map's players are unused, whatever they hold)
	int maxPlayers = MAX_CONNECTED_PLAYERS;
	auto gameIt = options.find("game");
	if (gameIt != options.end() && gameIt->is_object())
	{
		details.levelName = gameIt->value("map", std::string());
		maxPlayers = gameIt->value("maxPlayers", maxPlayers);
		auto hashIt = gameIt->find("hash");
		if (hashIt != gameIt->end() && hashIt->is_string())
		{
			details.mapHash.fromString(hashIt->get<std::string>());
		}
	}
	const int selected = options.value("selectedPlayer", -1);
	auto playersIt = options.find("netplay.players");
	if (playersIt != options.end() && playersIt->is_array())
	{
		int index = 0;
		for (const auto &player : *playersIt)
		{
			const int slot = index++;
			if (slot >= maxPlayers)
			{
				break;
			}
			if (!player.is_object() || player.value("isSpectator", false))
			{
				continue;
			}
			// (an open or closed slot: neither a human nor an AI)
			const bool human = player.value("allocated", false);
			const bool ai = !human && player.value("ai", -1) >= 0 && player.value("difficulty", -1) >= 0;
			if (!human && !ai)
			{
				continue;
			}
			LibraryPlayer entry;
			entry.name = player.value("name", std::string());
			entry.slot = slot;
			entry.team = player.value("team", 0);
			entry.colour = player.value("colour", 0);
			entry.ai = ai;
			entry.you = slot == selected;
			details.players.push_back(std::move(entry));
		}
	}
	if (options.value("netplay.bComms", false))
	{
		details.replayHash = findHashOfFile(path.c_str());
	}
}

/// Fills in a replay's players from the game log, if it's a replay this client recorded
static void fillInLoggedPlayers(LibraryItemDetails &details)
{
	if (details.replayHash.isZero())
	{
		return;
	}
	initKnownPlayers();
	auto logged = getKnownReplayPlayers(details.replayHash);
	if (!logged.has_value())
	{
		return;
	}
	details.logged = true;
	for (auto &player : details.players)
	{
		for (const auto &row : logged.value())
		{
			if (row.slot == static_cast<uint32_t>(player.slot))
			{
				player.identity = row.identity.value_or(IdentityId());
				player.won = row.won;
				break;
			}
		}
	}
}

struct LibraryPreviews::Impl : public std::enable_shared_from_this<LibraryPreviews::Impl>
{
	OnChanged onChanged;

	// The worker
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<WorkerJob> jobs;
	bool stopping = false;
	std::thread thread;

	// The main thread's
	std::unordered_map<std::string, LibraryItemDetails> details;
	std::unordered_set<std::string> queued;      ///< paths (details) and "image:" paths, asked of the worker
	std::unordered_map<std::string, CachedTexture> textures; ///< by "file:" path or "map:" level name
	std::list<std::string> lru;                  ///< texture keys, the most recently drawn first
	std::unordered_set<std::string> mapsAsked;   ///< level names asked of the map worker, not back yet
	std::unordered_map<std::string, MapImage> mapImages; ///< by level name, to cut scroll areas from
	std::unordered_set<std::string> mapsMissing; ///< level names with no installed map (or no thumbnail)
	std::unique_ptr<MapThumbnailWorker> mapWorker;

	void start()
	{
		thread = std::thread([this]() { run(); });
	}

	void stop()
	{
		{
			std::lock_guard<std::mutex> lock(mutex);
			stopping = true;
			jobs.clear();
		}
		wake.notify_all();
		if (thread.joinable())
		{
			WaitLog waitLog("the library preview worker");
			thread.join();
		}
		mapWorker.reset();
	}

	void push(WorkerJob job)
	{
		{
			std::lock_guard<std::mutex> lock(mutex);
			// The newest asks first: they are the rows in view now
			jobs.push_front(std::move(job));
			// Rows scrolled past drop out (they ask again if they come back)
			constexpr size_t MAX_JOBS = 48;
			while (jobs.size() > MAX_JOBS)
			{
				const WorkerJob &dropped = jobs.back();
				const std::string key = dropped.image ? "image:" + dropped.path : dropped.path;
				std::weak_ptr<Impl> weak = shared_from_this();
				wzAsyncExecOnMainThread([weak, key]() {
					if (auto self = weak.lock())
					{
						self->queued.erase(key);
					}
				});
				jobs.pop_back();
			}
		}
		wake.notify_one();
	}

	void run()
	{
		while (true)
		{
			WorkerJob job;
			{
				std::unique_lock<std::mutex> lock(mutex);
				wake.wait(lock, [this]() { return stopping || !jobs.empty(); });
				if (stopping)
				{
					return;
				}
				job = std::move(jobs.front());
				jobs.pop_front();
			}
			auto result = std::make_shared<WorkerResult>();
			result->path = job.path;
			result->image = job.image;
			if (job.image)
			{
				auto image = std::make_unique<iV_Image>();
				const std::string file = job.path + "/" + job.file;
				if (iV_loadImage_PNG2(file.c_str(), *image, true, true) && image->width() > 0 && image->height() > 0)
				{
					image->scale_image_max_size(PREVIEW_MAX_WIDTH, PREVIEW_MAX_HEIGHT);
					result->decoded = std::move(image);
				}
			}
			else
			{
				try
				{
					if (job.kind == LibraryItemKind::Save)
					{
						readSaveDetails(job.path, result->details);
					}
					else
					{
						readReplayDetails(job.path, result->details);
					}
				}
				catch (const std::exception &e)
				{
					debug(LOG_WZ, "Could not read the details of %s: %s", job.path.c_str(), e.what());
					result->details = LibraryItemDetails();
				}
				result->details.read = true;
			}
			std::weak_ptr<Impl> weak = shared_from_this();
			wzAsyncExecOnMainThread([weak, result]() {
				if (auto self = weak.lock())
				{
					self->deliver(*result);
				}
			});
		}
	}

	void deliver(WorkerResult &result)
	{
		if (result.image)
		{
			queued.erase("image:" + result.path);
			if (result.decoded)
			{
				store("file:" + result.path, std::move(*result.decoded), false);
			}
			else
			{
				// (unreadable: show the map instead)
				auto it = details.find(result.path);
				if (it != details.end())
				{
					it->second.previewFile.clear();
				}
			}
		}
		else
		{
			queued.erase(result.path);
			LibraryItemDetails &stored = details[result.path];
			stored = std::move(result.details);
			fillInLoggedPlayers(stored);
		}
		if (onChanged)
		{
			onChanged(result.path);
		}
	}

	void store(const std::string &key, iV_Image &&image, bool isMap)
	{
		const int width = static_cast<int>(image.width());
		const int height = static_cast<int>(image.height());
		gfx_api::texture *texture = gfx_api::context::get().loadTextureFromUncompressedImage(std::move(image), gfx_api::texture_type::user_interface, "mem::library_preview");
		if (texture == nullptr)
		{
			return;
		}
		auto existing = textures.find(key);
		if (existing != textures.end())
		{
			lru.erase(existing->second.lruPosition);
			textures.erase(existing);
		}
		lru.push_front(key);
		CachedTexture &entry = textures[key];
		entry.texture.reset(texture);
		entry.width = width;
		entry.height = height;
		entry.isMap = isMap;
		entry.lruPosition = lru.begin();
		while (textures.size() > MAX_TEXTURES)
		{
			textures.erase(lru.back());
			lru.pop_back();
		}
	}

	void askMap(const std::string &levelName, const Sha256 &hash)
	{
		if (mapsAsked.count(levelName) || mapsMissing.count(levelName))
		{
			return;
		}
		LEVEL_DATASET *level = levFindDataSet(levelName.c_str(), hash.isZero() ? nullptr : &hash);
		if (level == nullptr && !hash.isZero())
		{
			level = levFindDataSet(levelName.c_str());
		}
		level = levFindMapDataSet(level);
		if (level == nullptr || level->game < 0 || level->game >= LEVEL_MAXFILES)
		{
			mapsMissing.insert(levelName);
			return;
		}
		MapMetadataJob job;
		job.levelName = levelName;
		job.realFileName = level->realFileName != nullptr ? level->realFileName : "";
		job.levelFilePath = level->apDataFiles[level->game];
		job.players = static_cast<uint8_t>(level->players);
		job.tilesetGuess = readLevelTileset(level);
		job.thumbnailMaxSize = MAP_THUMBNAIL_SIZE;
		if (!mapWorker)
		{
			std::weak_ptr<Impl> weak = shared_from_this();
			mapWorker = std::make_unique<MapThumbnailWorker>([weak](std::shared_ptr<MapDetailsResult> result) {
				if (auto self = weak.lock())
				{
					self->deliverMap(*result);
				}
			});
		}
		mapsAsked.insert(levelName);
		mapWorker->request(job, true);
	}

	/// The texture key of an item's map: the whole map, or the save's scroll area of it
	static std::string mapKey(const LibraryItemDetails &info)
	{
		const WzRect &area = info.scrollArea;
		if (area.width() <= 0 || area.height() <= 0)
		{
			return "map:" + info.levelName;
		}
		return astringf("map:%s@%d,%d,%d,%d", info.levelName.c_str(), area.x(), area.y(), area.width(), area.height());
	}

	/// Cuts a save's scroll area from its map's thumbnail, if the thumbnail is here
	bool storeScrollArea(const LibraryItemDetails &info, const std::string &key)
	{
		auto it = mapImages.find(info.levelName);
		if (it == mapImages.end() || it->second.mapWidth == 0 || it->second.mapHeight == 0)
		{
			return false;
		}
		const iV_Image &whole = it->second.image;
		const int width = static_cast<int>(whole.width());
		const int height = static_cast<int>(whole.height());
		const int channels = static_cast<int>(whole.channels());
		// (a pixel per tile, or fewer for a map over MAP_THUMBNAIL_SIZE)
		const float perTileX = static_cast<float>(width) / static_cast<float>(it->second.mapWidth);
		const float perTileY = static_cast<float>(height) / static_cast<float>(it->second.mapHeight);
		const WzRect &area = info.scrollArea;
		const int x0 = std::max(0, std::min(width - 1, static_cast<int>(std::floor(static_cast<float>(area.left()) * perTileX))));
		const int y0 = std::max(0, std::min(height - 1, static_cast<int>(std::floor(static_cast<float>(area.top()) * perTileY))));
		const int x1 = std::max(x0 + 1, std::min(width, static_cast<int>(std::ceil(static_cast<float>(area.right()) * perTileX))));
		const int y1 = std::max(y0 + 1, std::min(height, static_cast<int>(std::ceil(static_cast<float>(area.bottom()) * perTileY))));
		iV_Image cut;
		if (width <= 0 || height <= 0 || !cut.allocate(static_cast<unsigned>(x1 - x0), static_cast<unsigned>(y1 - y0), static_cast<unsigned>(channels)))
		{
			return false;
		}
		for (int y = y0; y < y1; ++y)
		{
			const size_t rowBytes = static_cast<size_t>((x1 - x0) * channels);
			memcpy(cut.bmp_w() + static_cast<size_t>(y - y0) * rowBytes, whole.bmp() + static_cast<size_t>((y * width + x0) * channels), rowBytes);
		}
		store(key, std::move(cut), true);
		return true;
	}

	void deliverMap(MapDetailsResult &result)
	{
		mapsAsked.erase(result.levelName);
		if (!result.loaded || result.thumbnail.width() == 0 || result.thumbnail.height() == 0)
		{
			mapsMissing.insert(result.levelName);
			return;
		}
		MapImage &kept = mapImages[result.levelName];
		kept.image.duplicate(result.thumbnail);
		kept.mapWidth = result.mapWidth;
		kept.mapHeight = result.mapHeight;
		store("map:" + result.levelName, std::move(result.thumbnail), true);
		if (onChanged)
		{
			// (every item on this map)
			for (const auto &entry : details)
			{
				if (entry.second.levelName == result.levelName && entry.second.previewFile.empty())
				{
					onChanged(entry.first);
				}
			}
		}
	}
};

std::shared_ptr<LibraryPreviews> LibraryPreviews::make(const OnChanged &onChanged)
{
	auto previews = std::shared_ptr<LibraryPreviews>(new LibraryPreviews());
	previews->impl = std::make_shared<Impl>();
	previews->impl->onChanged = onChanged;
	previews->impl->start();
	return previews;
}

LibraryPreviews::~LibraryPreviews()
{
	if (impl)
	{
		impl->stop();
	}
}

const LibraryItemDetails &LibraryPreviews::details(const LibraryItemRef &item, bool ask)
{
	static const LibraryItemDetails none;
	auto it = impl->details.find(item.path);
	if (it != impl->details.end())
	{
		return it->second;
	}
	if (ask && impl->queued.insert(item.path).second)
	{
		impl->push(WorkerJob{item.kind, item.path, false, std::string()});
	}
	return none;
}

LibraryPreviewImage LibraryPreviews::preview(const LibraryItemRef &item, bool ask)
{
	LibraryPreviewImage image;
	const LibraryItemDetails &info = details(item, ask);
	if (!info.read)
	{
		return image;
	}
	const bool fromFile = !info.previewFile.empty();
	if (!fromFile && info.levelName.empty())
	{
		return image;
	}
	const std::string key = fromFile ? "file:" + item.path : Impl::mapKey(info);
	if (!fromFile && key != "map:" + info.levelName && impl->textures.count(key) == 0)
	{
		impl->storeScrollArea(info, key);
	}
	auto it = impl->textures.find(key);
	if (it != impl->textures.end())
	{
		impl->lru.splice(impl->lru.begin(), impl->lru, it->second.lruPosition);
		image.texture = it->second.texture.get();
		image.width = it->second.width;
		image.height = it->second.height;
		image.isMap = it->second.isMap;
		return image;
	}
	if (ask)
	{
		if (fromFile)
		{
			if (impl->queued.insert("image:" + item.path).second)
			{
				impl->push(WorkerJob{item.kind, item.path, true, info.previewFile});
			}
		}
		else
		{
			impl->askMap(info.levelName, info.mapHash);
		}
	}
	return image;
}

void LibraryPreviews::forget(const std::string &path)
{
	impl->details.erase(path);
	auto it = impl->textures.find("file:" + path);
	if (it != impl->textures.end())
	{
		impl->lru.erase(it->second.lruPosition);
		impl->textures.erase(it);
	}
}

size_t LibraryPreviews::textureCount() const
{
	return impl->textures.size();
}
