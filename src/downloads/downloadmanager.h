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
 *  Download manager: downloads files (ex. optional game content), verifies them against a known SHA-256,
 *  and installs them, through a backend (downloadbackend.h).
 *
 *  Downloads in progress are remembered across restarts, and continue on the next start
 *  (or are found again, with a backend that continues in the background).
 *  A file is only installed after it verified.
 *
 *  Main thread only.
 */

#pragma once

#include "downloadbackend.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct WZ_THREAD;

enum class WzDownloadState
{
	None,              // not downloading (and not installed by the manager)
	Downloading,
	WaitingForNetwork, // the backend waits for a (suitable) network
	Retrying,          // the connection broke: tries again at retryAt
	Paused,            // stopped by the player, keeping the bytes downloaded so far
	Verifying,
	Installed,         // verified and installed at the request's destinationPath
	Failed
};

enum class WzDownloadFailure
{
	None,
	Network,      // couldn't connect, or the connection broke: retrying continues the download
	Server,       // every URL answered with an error
	Verification, // the downloaded file didn't match its SHA-256 or size
	Storage,      // couldn't write the file (ex. no space), or install it
	Backend       // no backend could start the download
};

struct WzDownloadStatus
{
	WzDownloadState state = WzDownloadState::None;
	uint64_t bytesDone = 0;
	uint64_t bytesTotal = 0;
	WzDownloadFailure failure = WzDownloadFailure::None;
	std::string failureDetails;
	uint64_t bytesPerSecond = 0;                     ///< while Downloading: the recent transfer rate (0 until known)
	unsigned retryAttempt = 0;                       ///< while Retrying: the attempt it makes next (1 to maxRetries)
	std::chrono::steady_clock::time_point retryAt;   ///< while Retrying: when it tries again
	bool heldOnMeteredNetwork = false;               ///< while WaitingForNetwork: held by the manager, not the backend
};

class WzDownloadManager
{
public:
	typedef std::function<void (const std::string& id, const WzDownloadStatus& status)> Observer;
	typedef size_t ObserverHandle;

	// How often a broken connection is retried (after a growing delay) before the download fails.
	// (An attempt that got nothing moves on to the next URL instead, while there is one.)
	static constexpr unsigned maxRetries = 5;

	// A download slower than this over slowURLWindow moves on to its next URL, if it has one
	static constexpr uint64_t slowURLBytesPerSecond = 100 * 1000;
	static constexpr std::chrono::seconds slowURLWindow{30};

	struct InstalledFile
	{
		std::string path;   ///< in the write directory
		std::string sha256;
		uint64_t size = 0;
	};

public:
	static WzDownloadManager& instance();

	// Call once the PhysFS write directory is set.
	// The manager keeps partial files and its state in the write directory's "downloads" directory (created if missing),
	// and only reaches files through NativeWriteDir.
	// backends: in order of preference (new downloads use the first available one).
	void initialize(std::vector<std::unique_ptr<WzDownloadBackend>> backends);
	void shutdown();
	bool initialized() const { return isInitialized; }

	// The capabilities of the backend new downloads use
	WzDownloadBackend::Capabilities capabilities() const;

	// The space left on the volume downloads are kept on (until installed), if it can be told
	optional<uint64_t> freeSpace() const;

	// Starts (or continues, keeping the bytes already downloaded) downloading a file.
	// Returns false if it's already in progress, or the request is invalid.
	// Progress and the result are reported to observers.
	bool start(const WzDownloadRequest& request);

	// Stops a download and deletes what was downloaded so far
	void cancel(const std::string& id);

	// Stops a download, keeping what was downloaded so far, until resume() (also across restarts)
	bool pause(const std::string& id);
	bool resume(const std::string& id);

	// A download continued at startup waits while the network is metered (heldOnMeteredNetwork),
	// until the network changes or this is called
	bool startOnMeteredNetwork(const std::string& id);

	// Whether the network new downloads use is metered, where the backend can tell
	WzNetworkCost networkCost() const;

	// Starts the retries that are due, and held downloads once the network is no longer metered,
	// and moves slow downloads on to their next URL (main loop)
	void update();
	// The same, as if it were `now` (for tests)
	void update(std::chrono::steady_clock::time_point now);

	// The current status, with up-to-date progress (cheap enough to call every frame)
	WzDownloadStatus status(const std::string& id);

	// The request of a download in progress, verifying or failed (ex. to retry it)
	optional<WzDownloadRequest> currentRequest(const std::string& id) const;

	// Whether there's a file at `path` in the write directory
	bool fileExists(const std::string& path) const;

	// A file the manager installed (and that is still there, at the same size), if any
	optional<InstalledFile> installedFile(const std::string& id) const;
	// Deletes a file the manager installed (the caller must have stopped using it, ex. unmounted it)
	bool removeInstalledFile(const std::string& id);
	// Moves a file the manager installed (the caller must have stopped using it).
	// Fails if newPath (in the write directory) exists.
	bool moveInstalledFile(const std::string& id, const std::string& newPath);

	ObserverHandle addObserver(const Observer& observer);
	void removeObserver(ObserverHandle handle);

private:
	struct Download
	{
		WzDownloadRequest request;
		std::string backendName;
		std::string transferId;
		size_t urlIndex = 0;
		bool restartedAfterVerificationFailure = false;
		unsigned retries = 0;            ///< retries since the download last made progress
		uint64_t bytesAtAttemptStart = 0;
		std::chrono::steady_clock::time_point rateSampleTime;  ///< when bytesDone was last sampled for the rate
		uint64_t rateSampleBytes = 0;
		std::chrono::steady_clock::time_point slowSampleTime;  ///< when bytesDone was last sampled for a slow URL
		uint64_t slowSampleBytes = 0;
		WzDownloadStatus status;
		uint64_t verifyGeneration = 0;
	};

	WzDownloadManager() = default;

	WzDownloadBackend* backendNamed(const std::string& name) const;
	WzDownloadBackend* preferredBackend() const;
	std::string partialPathFor(const WzDownloadRequest& request) const;
	// Whether an installed file is still there, at the size it was verified at
	bool isIntact(const InstalledFile& file) const;
	bool startTransfer(Download& download);
	void updateRate(Download& download);
	void scheduleRetry(Download& download, const std::string& details);
	// Continues the download from the next of its URLs (keeping the bytes downloaded so far)
	void startNextURL(Download& download, const std::string& details);
	void startHeldDownloads();
	void leaveSlowURLs(std::chrono::steady_clock::time_point now);
	void handleTransferStatus(WzDownloadBackend* backend, const std::string& transferId, const WzDownloadTransferStatus& status);
	void verify(const std::string& id, const std::string& filePath);
	void handleVerified(const std::string& id, uint64_t generation, const std::string& filePath, bool matches, const std::string& details);
	void fail(Download& download, WzDownloadFailure failure, const std::string& details);
	void notify(const std::string& id, const WzDownloadStatus& status);
	void loadState();
	void saveState();

private:
	bool isInitialized = false;
	optional<wzdownloads::NativeWriteDir> files;  ///< the write directory
	std::vector<std::unique_ptr<WzDownloadBackend>> backends;
	std::map<std::string, Download> downloads; // in progress, verifying or failed (by id)
	std::map<std::string, InstalledFile> installed;
	std::map<ObserverHandle, Observer> observers;
	ObserverHandle nextObserverHandle = 1;
	uint64_t nextVerifyGeneration = 1;
	std::chrono::steady_clock::time_point networkCheckedAt;  ///< when held downloads last checked the network
	std::vector<WZ_THREAD*> verifyThreads;  ///< joined at shutdown
	std::atomic<bool> stopVerifying{false};
};

// Status and failure descriptions for logs
const char* to_string(WzDownloadState state);
const char* to_string(WzDownloadFailure failure);
