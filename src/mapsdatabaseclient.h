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
 *  Client for the online maps database (https://maps.wz2100.net, API v1).
 *  It fetches and caches the paginated map index (checked against versions.json),
 *  resolves the index's asset URL templates, and fetches and caches the map previews. No widgets.
 */

#ifndef __INCLUDED_SRC_MAPSDATABASECLIENT_H__
#define __INCLUDED_SRC_MAPSDATABASECLIENT_H__

#include "lib/ivis_opengl/pietypes.h"	// iV_Image
#include "mapbrowsermodel.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct OnlineMapsIndex
{
	bool success = false;
	bool fromCache = false;			// served from the disk cache (stale, if offline)
	std::string errorDetail;		// technical detail, for the log (the UI shows a general message)
	std::string version;			// the index's version string (to check the cache)
	std::vector<MapBrowserEntry> maps;	// source == MapBrowserSource::Online
};

namespace WzMapsDatabase
{

// The update check's compat notice can turn the maps database off ("mapdb": false in its config flags).
// loadIndex() then fails at once, and the UI shows the notice's info link in place of the Online tab.
void setDisabled(const std::string& infoLinkURL);
bool isDisabled();
std::string disabledInfoLink();

// Loads the online maps index, and calls onDone on the main thread.
// A fresh disk cache is used as it is. Otherwise its version is checked with versions.json,
// and the index pages are downloaded again only when the version changed.
// forceRefresh (the Refresh button) skips the freshness check, but not versions.json.
// If the network is unreachable, a stale disk cache is served (fromCache).
void loadIndex(bool forceRefresh, const std::function<void(std::shared_ptr<OnlineMapsIndex>)>& onDone);

// Fetches a map's preview (from the disk cache first), decodes the PNG, and scales it down to a thumbnail-sized RGBA
// image. onDone is called on the main thread, with nullptr on failure.
// retryableFailure is then true for a transport failure (couldn't connect, a timeout, cancelled),
// and false for a final one (an HTTP status other than 200, ex. a 404, or data that won't decode).
// False if no fetch was started (bad arguments, or one is already running for the hash), and onDone isn't called.
bool requestPreview(const std::string& hashHex, const std::string& previewUrl, const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone);

// As requestPreview(), but delivers the full-size image (ex. for a details pane).
// It shares the disk cache, which keeps the preview PNG as it was fetched.
bool requestPreviewFullSize(const std::string& hashHex, const std::string& previewUrl, const std::function<void(std::unique_ptr<iV_Image>, bool retryableFailure)>& onDone);

struct MapDownloadResult
{
	bool success = false;
	bool cancelled = false;			// the download was cancelled (not an error)
	std::string errorDetail;		// technical detail, for the log
	std::string installedPath;		// the PHYSFS path ("maps/<...>.wz"), on success
};

// Downloads a map package to memory (from the primary URL, then the mirrors), checks its size and sha256 against
// the index entry, and only then installs it in the config folder's maps/, named as downloaded maps are.
// onProgress and onDone are called on the main thread.
// One download per hash runs at a time (another request for it is ignored).
void downloadAndInstallMap(const MapBrowserEntry& entry,
	const std::function<void(uint64_t bytesNow, uint64_t bytesTotal)>& onProgress,
	const std::function<void(std::shared_ptr<MapDownloadResult>)>& onDone);

// Cancels a running map download
void cancelMapDownload(const std::string& hashHex);

// Cancels every running request (ex. when the browser closes). Callbacks may still be called afterwards, as failures.
void cancelAll();

} // namespace WzMapsDatabase

#endif // __INCLUDED_SRC_MAPSDATABASECLIENT_H__
