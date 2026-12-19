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
 *  Sets up the download manager for the platform
 */

#include "downloads.h"
#include "downloadmanager.h"
#include "urlrequestdownloadbackend.h"

#include "lib/framework/frame.h"

#include <physfs.h>

std::string downloadsContentDir()
{
	// The user's configuration directory (the write directory): already a data search path
	const char* writeDir = PHYSFS_getWriteDir();
	std::string dir = (writeDir) ? writeDir : "";
	if (!dir.empty() && dir.back() != PHYSFS_getDirSeparator()[0])
	{
		dir += PHYSFS_getDirSeparator();
	}
	return dir;
}

void downloadsInitialize()
{
	if (!PHYSFS_getWriteDir())
	{
		debug(LOG_ERROR, "Downloads: no write directory");
		return;
	}
	std::vector<std::unique_ptr<WzDownloadBackend>> backends;
	backends.push_back(std::make_unique<WzURLRequestDownloadBackend>());

	WzDownloadManager::instance().initialize(std::move(backends));
}

void downloadsShutdown()
{
	WzDownloadManager::instance().shutdown();
}

void downloadsUpdate()
{
	WzDownloadManager::instance().update();
}
