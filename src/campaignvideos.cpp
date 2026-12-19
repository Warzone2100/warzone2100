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


/** @file
 *  Campaign videos (see campaignvideos.h)
 */

#include "campaignvideos.h"

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzstring.h"
#include "lib/sequence/sequence.h"
#include "lib/sequence/video_decoder.h"
#include "downloads/downloads.h"
#include "frontend.h"
#include "init.h"
#include "seqdisp.h"
#include "wzjsonhelpers.h"

#include <map>

#define CAMPAIGN_VIDEOS_DOWNLOAD_ID "campaign-videos"
#define CAMPAIGN_VIDEOS_FILENAME "sequences.wz"
#define CAMPAIGN_VIDEOS_PACKAGES_FILE "misc/campaignvideos.json"

static std::vector<CampaignVideoPackage> packages;
static std::map<size_t, CampaignVideosObserver> observers;
static size_t nextObserverHandle = 1;
static bool installPending = false;  ///< a downloaded package waits to be moved in place or mounted

const char* campaignVideoQualityName(CampaignVideoQuality quality)
{
	switch (quality)
	{
		case CampaignVideoQuality::Compact: return _("Compact");
		case CampaignVideoQuality::Enhanced: return _("Enhanced");
	}
	return "?";
}

bool campaignVideoDownloadsAvailable()
{
#if defined(__EMSCRIPTEN__)
	return false;
#else
	return videoDecoderWebmSupported() && WzDownloadManager::instance().initialized() && !packages.empty();
#endif
}

const std::vector<CampaignVideoPackage>& campaignVideoPackages()
{
	return packages;
}

optional<CampaignVideoPackage> campaignVideoPackage(CampaignVideoQuality quality)
{
	for (const auto& package : packages)
	{
		if (package.quality == quality)
		{
			return package;
		}
	}
	return nullopt;
}

static optional<CampaignVideoQuality> packageQualityWithSha256(const std::string& sha256)
{
	for (const auto& package : packages)
	{
		if (package.sha256 == sha256)
		{
			return package.quality;
		}
	}
	return nullopt;
}

static void loadPackages()
{
	packages.clear();
	// Only the game's own file: its URLs decide what gets installed as the videos
	if (!isGameDataFile(CAMPAIGN_VIDEOS_PACKAGES_FILE))
	{
		debug(LOG_WZ, "Campaign videos: no %s in the game's data", CAMPAIGN_VIDEOS_PACKAGES_FILE);
		return;
	}
	auto json = wzLoadJsonObjectFromFile(CAMPAIGN_VIDEOS_PACKAGES_FILE);
	if (!json.has_value())
	{
		return;
	}
	try
	{
		for (const auto& entry : json->at("packages"))
		{
			CampaignVideoPackage package;
			const std::string quality = entry.at("quality").get<std::string>();
			if (quality == "compact")
			{
				package.quality = CampaignVideoQuality::Compact;
			}
			else if (quality == "enhanced")
			{
				package.quality = CampaignVideoQuality::Enhanced;
			}
			else
			{
				continue;
			}
			package.urls = entry.at("urls").get<std::vector<std::string>>();
			package.sha256 = entry.at("sha256").get<std::string>();
			package.size = entry.at("size").get<uint64_t>();
			packages.push_back(package);
		}
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Campaign videos: couldn't read %s: %s", CAMPAIGN_VIDEOS_PACKAGES_FILE, e.what());
		packages.clear();
	}
}

std::string campaignVideosInstallPath()
{
	return downloadsContentDir() + CAMPAIGN_VIDEOS_FILENAME;
}

// Where a package replacing installed videos is installed by the download manager (in the write directory),
// until it's moved in place
#define CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME CAMPAIGN_VIDEOS_FILENAME ".new"

static void notifyObservers()
{
	// (Copied: an observer may add or remove observers)
	auto currentObservers = observers;
	for (const auto& it : currentObservers)
	{
		it.second();
	}
}

size_t addCampaignVideosObserver(const CampaignVideosObserver& observer)
{
	size_t handle = nextObserverHandle++;
	observers[handle] = observer;
	return handle;
}

void removeCampaignVideosObserver(size_t handle)
{
	observers.erase(handle);
}

static bool isMounted(const std::string& path)
{
	return PHYSFS_getMountPoint(path.c_str()) != nullptr;
}

bool canChangeCampaignVideosNow()
{
	return !seq_Playing();
}

// Moves a replacement package in place, and mounts the downloaded videos
static void installDownloadedPackage()
{
	auto& manager = WzDownloadManager::instance();
	auto file = manager.installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (!file.has_value())
	{
		return;
	}
	const std::string installPath = campaignVideosInstallPath();
	if (file->path == CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME)
	{
		if (isMounted(installPath) && !PHYSFS_unmount(installPath.c_str()))
		{
			debug(LOG_ERROR, "Campaign videos: couldn't unmount %s: %s", installPath.c_str(), WZ_PHYSFS_getLastError());
			return;
		}
		if (manager.fileExists(CAMPAIGN_VIDEOS_FILENAME) && !PHYSFS_delete(CAMPAIGN_VIDEOS_FILENAME))
		{
			debug(LOG_ERROR, "Campaign videos: couldn't remove %s: %s", installPath.c_str(), WZ_PHYSFS_getLastError());
			return;
		}
		if (!manager.moveInstalledFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID, CAMPAIGN_VIDEOS_FILENAME))
		{
			return;
		}
	}
	if (isMounted(installPath))
	{
		return;
	}
	// Ahead of everything else, like when the search path is built (rebuildSearchPath)
	if (PHYSFS_mount(installPath.c_str(), NULL, PHYSFS_PREPEND) == 0)
	{
		debug(LOG_ERROR, "Campaign videos: couldn't mount %s: %s", installPath.c_str(), WZ_PHYSFS_getLastError());
		return;
	}
	debug(LOG_INFO, "Campaign videos: installed %s", installPath.c_str());
	notifyAboutInstalledVideos();
	notifyObservers();
}

void campaignVideosInitialize()
{
	loadPackages();
	if (!campaignVideoDownloadsAvailable())
	{
		return;
	}
	auto& manager = WzDownloadManager::instance();
	manager.addObserver([](const std::string& id, const WzDownloadStatus& status) {
		if (id != CAMPAIGN_VIDEOS_DOWNLOAD_ID)
		{
			return;
		}
		if (status.state == WzDownloadState::Installed)
		{
			installPending = true;
		}
		notifyObservers();
	});
	// A replacement downloaded before the game last closed
	auto file = manager.installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	installPending = file.has_value() && file->path == CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME;
}

void campaignVideosUpdate()
{
	if (!installPending || !canChangeCampaignVideosNow())
	{
		return;
	}
	installPending = false;
	installDownloadedPackage();
}

CampaignVideosSource campaignVideosSource()
{
	if (WzDownloadManager::instance().installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID).has_value())
	{
		return CampaignVideosSource::Downloaded;
	}
	// The older versions have only Theora videos, the packages here are WebM
	if (PHYSFS_exists("sequences/devastation.ogg") && !PHYSFS_exists("sequences/devastation.webm"))
	{
		return CampaignVideosSource::Older;
	}
	return (seq_hasVideos()) ? CampaignVideosSource::Other : CampaignVideosSource::None;
}

bool campaignVideosDownloadReplacesOthers()
{
	auto& manager = WzDownloadManager::instance();
	return manager.initialized() && !manager.installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID).has_value() && manager.fileExists(CAMPAIGN_VIDEOS_FILENAME);
}

optional<CampaignVideoQuality> campaignVideosInstalledQuality()
{
	auto file = WzDownloadManager::instance().installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (!file.has_value())
	{
		return nullopt;
	}
	return packageQualityWithSha256(file->sha256);
}

WzDownloadStatus campaignVideosDownloadStatus()
{
	WzDownloadStatus status = WzDownloadManager::instance().status(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (status.state == WzDownloadState::Installed)
	{
		return WzDownloadStatus(); // (campaignVideosSource() tells)
	}
	return status;
}

optional<CampaignVideoQuality> campaignVideosDownloadQuality()
{
	auto request = WzDownloadManager::instance().currentRequest(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (!request.has_value())
	{
		return nullopt;
	}
	return packageQualityWithSha256(request->sha256);
}

bool startCampaignVideosDownload(CampaignVideoQuality quality, bool unmeteredOnly)
{
	auto package = campaignVideoPackage(quality);
	if (!campaignVideoDownloadsAvailable() || !package.has_value())
	{
		return false;
	}
	auto& manager = WzDownloadManager::instance();
	auto installed = manager.installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (installed.has_value() && installed->sha256 == package->sha256)
	{
		return false;
	}
	// A replacement left over from before (ex. the state file was lost)
	if (!(installed.has_value() && installed->path == CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME) && manager.fileExists(CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME))
	{
		PHYSFS_delete(CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME);
	}
	WzDownloadRequest request;
	request.id = CAMPAIGN_VIDEOS_DOWNLOAD_ID;
	request.urls = package->urls;
	request.sha256 = package->sha256;
	request.size = package->size;
	request.destinationPath = (manager.fileExists(CAMPAIGN_VIDEOS_FILENAME)) ? CAMPAIGN_VIDEOS_REPLACEMENT_FILENAME : CAMPAIGN_VIDEOS_FILENAME;
	request.title = _("Warzone 2100: campaign videos");
	request.networkPolicy = (unmeteredOnly) ? WzDownloadNetworkPolicy::UnmeteredOnly : WzDownloadNetworkPolicy::Any;
	return manager.start(request);
}

bool retryCampaignVideosDownload()
{
	auto& manager = WzDownloadManager::instance();
	auto request = manager.currentRequest(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (!request.has_value() || manager.status(CAMPAIGN_VIDEOS_DOWNLOAD_ID).state != WzDownloadState::Failed)
	{
		return false;
	}
	return manager.start(request.value());
}

bool pauseCampaignVideosDownload()
{
	return WzDownloadManager::instance().pause(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
}

bool resumeCampaignVideosDownload()
{
	return WzDownloadManager::instance().resume(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
}

bool startCampaignVideosDownloadOnMeteredNetwork()
{
	return WzDownloadManager::instance().startOnMeteredNetwork(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
}

void cancelCampaignVideosDownload()
{
	WzDownloadManager::instance().cancel(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
}

bool removeDownloadedCampaignVideos()
{
	ASSERT_OR_RETURN(false, canChangeCampaignVideosNow(), "A video is playing");
	campaignVideosUpdate();
	auto& manager = WzDownloadManager::instance();
	auto file = manager.installedFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID);
	if (!file.has_value())
	{
		return false;
	}
	const std::string path = downloadsContentDir() + file->path;
	if (isMounted(path) && !PHYSFS_unmount(path.c_str()))
	{
		debug(LOG_ERROR, "Campaign videos: couldn't unmount %s: %s", path.c_str(), WZ_PHYSFS_getLastError());
		return false;
	}
	if (!manager.removeInstalledFile(CAMPAIGN_VIDEOS_DOWNLOAD_ID))
	{
		return false;
	}
	notifyObservers();
	return true;
}

std::string formatDownloadSize(uint64_t bytes)
{
	const double megabytes = static_cast<double>(bytes) / 1000000.0;
	if (megabytes >= 1000.0)
	{
		return astringf(_("%.1f GB"), megabytes / 1000.0);
	}
	if (megabytes >= 10.0)
	{
		return astringf(_("%.0f MB"), megabytes);
	}
	return astringf(_("%.1f MB"), megabytes);
}
