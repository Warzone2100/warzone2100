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
 *  Download backends: what actually fetches a file for the download manager (downloadmanager.h)
 */

#pragma once

#include "nativefiles.h"
#include "networkcost.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

enum class WzDownloadNetworkPolicy
{
	Any,
	UnmeteredOnly // wait for an unmetered network (ex. Wi-Fi), where the backend can tell
};

// A file to download, verify and install
struct WzDownloadRequest
{
	std::string id;                 // stable and unique, ex. "campaign-videos"
	std::vector<std::string> urls;  // tried in order (mirrors)
	std::string sha256;             // required: the file's SHA-256 (hex, either case)
	uint64_t size = 0;              // required: the file's size in bytes
	std::string destinationPath;    // where the verified file is installed, in the write directory (must not exist yet)
	std::string title;              // shown by system UIs, ex. Android's download notification
	WzDownloadNetworkPolicy networkPolicy = WzDownloadNetworkPolicy::Any;
};

// What a backend reports about one transfer
struct WzDownloadTransferStatus
{
	enum class State
	{
		Running,
		WaitingForNetwork, // paused by the backend until a (suitable) network is available
		Succeeded,         // the whole file is at the partial file
		Failed,
		Interrupted        // stopped by the game shutting down (it continues on the next start)
	};
	enum class Failure
	{
		None,
		Network,  // connection problems: retrying later may help
		Server,   // the server answered with an error (ex. 404): another URL may help
		Storage   // couldn't write the file (ex. no space left)
	};

	State state = State::Running;
	uint64_t bytesDone = 0;
	optional<uint64_t> bytesTotal;
	Failure failure = Failure::None;
	std::string failureDetails;
};

class WzDownloadBackend
{
public:
	struct Capabilities
	{
		bool continuesInBackground = false; // transfers go on while the game is in the background, or closed
		bool networkPolicy = false;         // can wait for an unmetered network (UnmeteredOnly)
		bool systemNotification = false;    // the system shows the transfer's progress
	};

	// Called on the main thread when a transfer's state changes (not for every byte: see transferStatus)
	typedef std::function<void (const std::string& transferId, const WzDownloadTransferStatus& status)> StatusHandler;

public:
	virtual ~WzDownloadBackend();

	virtual const char* name() const = 0; // stable: stored with in-progress downloads
	virtual Capabilities capabilities() const = 0;
	virtual bool available() const { return true; }

	// Whether the network the backend downloads over is metered, where it can tell
	virtual WzNetworkCost networkCost() const { return WzNetworkCost::Unknown; }

	// Starts fetching `url` into partialFile in `files` (continuing the partial file, if it can).
	// Returns a transfer id, which the manager stores to find the transfer again after a restart,
	// or nullopt if the transfer couldn't start.
	virtual optional<std::string> startTransfer(const WzDownloadRequest& request, const std::string& url, const wzdownloads::NativeWriteDir& files, const std::string& partialFile) = 0;

	// After a restart: whether the backend still has the transfer (it then reports its status again)
	virtual bool reattachTransfer(const std::string& transferId, const WzDownloadRequest& request, const wzdownloads::NativeWriteDir& files, const std::string& partialFile) = 0;

	// Stops the transfer and forgets it (the manager deletes the partial file)
	virtual void cancelTransfer(const std::string& transferId) = 0;

	// Forgets a finished (Succeeded or Failed) transfer
	virtual void finishTransfer(const std::string& transferId) = 0;

	// The transfer's current status (main thread), or nullopt if the backend doesn't know it
	virtual optional<WzDownloadTransferStatus> transferStatus(const std::string& transferId) = 0;

	void setStatusHandler(const StatusHandler& handler) { statusHandler = handler; }

protected:
	// Main thread only
	void reportStatus(const std::string& transferId, const WzDownloadTransferStatus& status)
	{
		if (statusHandler)
		{
			statusHandler(transferId, status);
		}
	}

private:
	StatusHandler statusHandler;
};
