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
 *  Campaign videos: downloading, installing and removing them in the game (through the download manager).
 *  A downloaded package is installed as sequences.wz in the configuration directory,
 *  where the game already looks for the videos.
 */

#pragma once

#include "downloads/downloadmanager.h"

#include <functional>
#include <string>
#include <vector>

enum class CampaignVideoQuality
{
	Compact,
	Enhanced
};

struct CampaignVideoPackage
{
	CampaignVideoQuality quality = CampaignVideoQuality::Enhanced;
	std::vector<std::string> urls;
	std::string sha256;
	uint64_t size = 0;
};

enum class CampaignVideosSource
{
	None,       // not installed
	Downloaded, // downloaded and installed by the game
	Other,      // installed some other way (ex. with the game, or by hand)
	Older       // an older version, installed some other way (the packages here replace it)
};

// "Compact", "Enhanced" (translated)
const char* campaignVideoQualityName(CampaignVideoQuality quality);

// Whether the videos can be downloaded in the game
// (not on the web, which streams them, nor in a build without WebM support, as the packages are WebM)
bool campaignVideoDownloadsAvailable();

// The packages that can be downloaded (from misc/campaignvideos.json)
const std::vector<CampaignVideoPackage>& campaignVideoPackages();
optional<CampaignVideoPackage> campaignVideoPackage(CampaignVideoQuality quality);

// Call once at startup, after downloadsInitialize()
void campaignVideosInitialize();
// Call once a frame (it installs a downloaded package once no video plays)
void campaignVideosUpdate();

// Called on the main thread whenever the download or the installed videos change
typedef std::function<void ()> CampaignVideosObserver;
size_t addCampaignVideosObserver(const CampaignVideosObserver& observer);
void removeCampaignVideosObserver(size_t handle);

CampaignVideosSource campaignVideosSource();
// The quality of the videos the game downloaded and installed
optional<CampaignVideoQuality> campaignVideosInstalledQuality();
// Where the downloaded videos are installed (a native path)
std::string campaignVideosInstallPath();
// Whether a download replaces videos the game didn't download, at the same place (ex. added by hand)
bool campaignVideosDownloadReplacesOthers();

// The download (in progress, paused, verifying or failed)
WzDownloadStatus campaignVideosDownloadStatus();
optional<CampaignVideoQuality> campaignVideosDownloadQuality();

// Downloads a package. If another one is installed, it is replaced once the new one is verified.
bool startCampaignVideosDownload(CampaignVideoQuality quality, bool unmeteredOnly);
bool retryCampaignVideosDownload();
bool pauseCampaignVideosDownload();
bool resumeCampaignVideosDownload();
bool startCampaignVideosDownloadOnMeteredNetwork();
void cancelCampaignVideosDownload();

// Whether installed videos can be changed now (no video plays)
bool canChangeCampaignVideosNow();
// Removes the videos the game downloaded (only when canChangeCampaignVideosNow())
bool removeDownloadedCampaignVideos();

// ex. "167 MB"
std::string formatDownloadSize(uint64_t bytes);
