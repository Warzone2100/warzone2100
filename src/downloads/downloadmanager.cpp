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
 *  Download manager (see downloadmanager.h)
 */

#include "downloadmanager.h"
#include "nativefiles.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"

#include <nlohmann/json.hpp>
#include <sodium.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cinttypes>

using namespace wzdownloads;

#define WZ_DOWNLOADS_WORKING_DIR "downloads"
#define WZ_DOWNLOADS_STATE_FILE "downloads.json"
#define WZ_DOWNLOADS_STATE_VERSION 1

WzDownloadBackend::~WzDownloadBackend() { }

// MARK: - Helpers

const char* to_string(WzDownloadState state)
{
	switch (state)
	{
		case WzDownloadState::None: return "none";
		case WzDownloadState::Downloading: return "downloading";
		case WzDownloadState::WaitingForNetwork: return "waiting for network";
		case WzDownloadState::Retrying: return "retrying";
		case WzDownloadState::Paused: return "paused";
		case WzDownloadState::Verifying: return "verifying";
		case WzDownloadState::Installed: return "installed";
		case WzDownloadState::Failed: return "failed";
	}
	return "?";
}

const char* to_string(WzDownloadFailure failure)
{
	switch (failure)
	{
		case WzDownloadFailure::None: return "none";
		case WzDownloadFailure::Network: return "network";
		case WzDownloadFailure::Server: return "server";
		case WzDownloadFailure::Verification: return "verification";
		case WzDownloadFailure::Storage: return "storage";
		case WzDownloadFailure::Backend: return "backend";
	}
	return "?";
}

static std::string lowercase(std::string str)
{
	std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return str;
}

static bool isValidId(const std::string& id)
{
	return !id.empty() && id.size() <= 64 && std::all_of(id.begin(), id.end(), [](unsigned char c) {
		return std::isalnum(c) || c == '-' || c == '_' || c == '.';
	}) && id.front() != '.';
}

static bool isValidSha256(const std::string& sha256)
{
	return sha256.size() == 64 && std::all_of(sha256.begin(), sha256.end(), [](unsigned char c) { return std::isxdigit(c); });
}

static bool isValidRequest(const WzDownloadRequest& request)
{
	const bool httpsOnly = std::all_of(request.urls.begin(), request.urls.end(), [](const std::string& url) {
		return url.rfind("https://", 0) == 0;
	});
	return isValidId(request.id) && !request.urls.empty() && httpsOnly && isValidSha256(request.sha256) && request.size > 0
		&& isSafeRelativePath(request.destinationPath);
}

// Hashes a file (on a background thread): its size and SHA-256 (lowercase hex).
// Gives up (returning false) once stop is set.
static bool hashFile(const NativeWriteDir& files, const std::string& path, const std::atomic<bool>& stop, uint64_t& size, std::string& sha256Hex)
{
	FILE* f = files.openFile(path, "rb");
	if (!f)
	{
		return false;
	}
	crypto_hash_sha256_state state;
	crypto_hash_sha256_init(&state);
	std::vector<unsigned char> buffer(1024 * 1024);
	size = 0;
	size_t got = 0;
	while ((got = fread(buffer.data(), 1, buffer.size(), f)) > 0 && !stop.load())
	{
		crypto_hash_sha256_update(&state, buffer.data(), got);
		size += got;
	}
	bool ok = !ferror(f) && !stop.load();
	fclose(f);
	if (!ok)
	{
		return false;
	}
	unsigned char digest[crypto_hash_sha256_BYTES];
	crypto_hash_sha256_final(&state, digest);
	char hex[crypto_hash_sha256_BYTES * 2 + 1];
	sodium_bin2hex(hex, sizeof(hex), digest, sizeof(digest));
	sha256Hex = hex;
	return true;
}

// MARK: - WzDownloadManager

WzDownloadManager& WzDownloadManager::instance()
{
	static WzDownloadManager manager;
	return manager;
}

void WzDownloadManager::initialize(std::vector<std::unique_ptr<WzDownloadBackend>> newBackends)
{
	ASSERT_OR_RETURN(, !isInitialized, "Already initialized");
	files = NativeWriteDir::current();
	if (!files.has_value() || !files->makeDir(WZ_DOWNLOADS_WORKING_DIR))
	{
		debug(LOG_ERROR, "Downloads: couldn't create the working directory in the write directory");
		return;
	}
	backends = std::move(newBackends);
	for (auto& backend : backends)
	{
		WzDownloadBackend* pBackend = backend.get();
		backend->setStatusHandler([this, pBackend](const std::string& transferId, const WzDownloadTransferStatus& status) {
			handleTransferStatus(pBackend, transferId, status);
		});
	}
	isInitialized = true;

	loadState();

	// Pick up downloads that were in progress
	std::vector<std::string> ids;
	for (const auto& it : downloads)
	{
		ids.push_back(it.first);
	}
	for (const auto& id : ids)
	{
		auto& download = downloads[id];
		if (download.status.state == WzDownloadState::Failed || download.status.state == WzDownloadState::Paused)
		{
			continue; // retried (start()) or resumed (resume()) by the player
		}
		WzDownloadBackend* backend = backendNamed(download.backendName);
		if (backend && !download.transferId.empty() && backend->reattachTransfer(download.transferId, download.request, files.value(), partialPathFor(download.request)))
		{
			debug(LOG_WZ, "Downloads: %s continues (%s)", id.c_str(), backend->name());
			download.status.state = WzDownloadState::Downloading;
			continue;
		}
		// The backend no longer has it: start it again, keeping the bytes already downloaded
		if (networkCost() == WzNetworkCost::Metered)
		{
			debug(LOG_WZ, "Downloads: %s waits (metered network)", id.c_str());
			download.transferId.clear();
			download.status.state = WzDownloadState::WaitingForNetwork;
			download.status.heldOnMeteredNetwork = true;
			continue;
		}
		debug(LOG_WZ, "Downloads: continuing %s", id.c_str());
		if (!startTransfer(download))
		{
			fail(download, WzDownloadFailure::Backend, "No download backend could continue it");
		}
	}
	networkCheckedAt = std::chrono::steady_clock::now();
	saveState();
}

void WzDownloadManager::shutdown()
{
	if (!isInitialized)
	{
		return;
	}
	saveState();
	isInitialized = false; // later reports are ignored: downloads in progress continue on the next start
	observers.clear();

	// A check cut short runs again on the next start
	stopVerifying = true;
	{
		WaitLog waitLog("the downloads being checked");
		for (WZ_THREAD* thread : verifyThreads)
		{
			wzThreadJoin(thread);
		}
	}
	verifyThreads.clear();
	stopVerifying = false;

	// (so it can be initialized again)
	downloads.clear();
	installed.clear();
}

WzDownloadBackend* WzDownloadManager::backendNamed(const std::string& name) const
{
	for (const auto& backend : backends)
	{
		if (name == backend->name())
		{
			return backend.get();
		}
	}
	return nullptr;
}

WzDownloadBackend* WzDownloadManager::preferredBackend() const
{
	for (const auto& backend : backends)
	{
		if (backend->available())
		{
			return backend.get();
		}
	}
	return nullptr;
}

WzDownloadBackend::Capabilities WzDownloadManager::capabilities() const
{
	WzDownloadBackend* backend = preferredBackend();
	return (backend) ? backend->capabilities() : WzDownloadBackend::Capabilities();
}

WzNetworkCost WzDownloadManager::networkCost() const
{
	WzDownloadBackend* backend = preferredBackend();
	return (backend) ? backend->networkCost() : WzNetworkCost::Unknown;
}

optional<uint64_t> WzDownloadManager::freeSpace() const
{
	return (files.has_value()) ? files->freeSpace() : nullopt;
}

std::string WzDownloadManager::partialPathFor(const WzDownloadRequest& request) const
{
	return WZ_DOWNLOADS_WORKING_DIR "/" + request.id + ".part";
}

bool WzDownloadManager::fileExists(const std::string& path) const
{
	return files.has_value() && files->fileExists(path);
}

bool WzDownloadManager::isIntact(const InstalledFile& file) const
{
	return files.has_value() && files->fileSize(file.path) == file.size;
}

bool WzDownloadManager::start(const WzDownloadRequest& originalRequest)
{
	ASSERT_OR_RETURN(false, isInitialized, "Not initialized");
	ASSERT_OR_RETURN(false, isValidRequest(originalRequest), "Invalid download request: %s", originalRequest.id.c_str());
	WzDownloadRequest request = originalRequest;
	request.sha256 = lowercase(request.sha256);

	auto it = downloads.find(request.id);
	if (it != downloads.end() && it->second.status.state != WzDownloadState::Failed)
	{
		return false; // already in progress
	}

	auto installedIt = installed.find(request.id);
	if (installedIt != installed.end() && installedIt->second.sha256 == request.sha256 && isIntact(installedIt->second))
	{
		notify(request.id, status(request.id));
		return true;
	}

	// Keep the bytes downloaded so far only if they are of the same file
	bool keepPartial = (it != downloads.end() && it->second.request.sha256 == request.sha256);
	if (!keepPartial)
	{
		files->removeFile(partialPathFor(request));
	}

	Download download;
	download.request = request;
	download.status.bytesTotal = request.size;
	download.status.bytesDone = files->fileSize(partialPathFor(request)).value_or(0);
	download.status.state = WzDownloadState::Downloading;
	downloads[request.id] = download;
	auto& stored = downloads[request.id];

	if (!files->nativePath(request.destinationPath).has_value() || !files->nativePath(partialPathFor(request)).has_value())
	{
		fail(stored, WzDownloadFailure::Storage, "A path for the download goes through a link: " + request.destinationPath);
		return true;
	}
	if (fileExists(request.destinationPath))
	{
		fail(stored, WzDownloadFailure::Storage, "The destination already exists: " + request.destinationPath);
		return true;
	}

	// Some room is left over for the state file and the game's own writes
	const uint64_t needed = request.size - std::min(request.size, stored.status.bytesDone) + (16 * 1024 * 1024);
	const auto available = freeSpace();
	if (available.has_value() && available.value() < needed)
	{
		fail(stored, WzDownloadFailure::Storage, "Not enough free space: " + std::to_string(needed) + " bytes needed, " + std::to_string(available.value()) + " available");
		return true;
	}

	debug(LOG_WZ, "Downloads: starting %s (%" PRIu64 " bytes, %" PRIu64 " already downloaded)", request.id.c_str(), request.size, stored.status.bytesDone);
	if (!startTransfer(stored))
	{
		fail(stored, WzDownloadFailure::Backend, "No download backend could start it");
		return true;
	}
	saveState();
	notify(request.id, stored.status);
	return true;
}

bool WzDownloadManager::startTransfer(Download& download)
{
	WzDownloadBackend* backend = preferredBackend();
	if (!backend || download.urlIndex >= download.request.urls.size())
	{
		return false;
	}
	auto transferId = backend->startTransfer(download.request, download.request.urls[download.urlIndex], files.value(), partialPathFor(download.request));
	if (!transferId.has_value())
	{
		return false;
	}
	download.backendName = backend->name();
	download.transferId = transferId.value();
	download.bytesAtAttemptStart = download.status.bytesDone;
	download.rateSampleTime = std::chrono::steady_clock::now();
	download.rateSampleBytes = download.status.bytesDone;
	download.slowSampleTime = download.rateSampleTime;
	download.slowSampleBytes = download.status.bytesDone;
	download.status.bytesPerSecond = 0;
	download.status.state = WzDownloadState::Downloading;
	download.status.failure = WzDownloadFailure::None;
	download.status.failureDetails.clear();
	download.status.retryAttempt = 0;
	download.status.heldOnMeteredNetwork = false;
	return true;
}

void WzDownloadManager::cancel(const std::string& id)
{
	auto it = downloads.find(id);
	if (it == downloads.end())
	{
		return;
	}
	WzDownloadBackend* backend = backendNamed(it->second.backendName);
	if (backend && !it->second.transferId.empty())
	{
		backend->cancelTransfer(it->second.transferId);
	}
	files->removeFile(partialPathFor(it->second.request));
	downloads.erase(it);
	debug(LOG_WZ, "Downloads: cancelled %s", id.c_str());
	saveState();
	notify(id, status(id));
}

bool WzDownloadManager::pause(const std::string& id)
{
	auto it = downloads.find(id);
	if (it == downloads.end())
	{
		return false;
	}
	Download& download = it->second;
	switch (download.status.state)
	{
		case WzDownloadState::Downloading:
		case WzDownloadState::WaitingForNetwork:
		case WzDownloadState::Retrying:
			break;
		default:
			return false;
	}
	WzDownloadBackend* backend = backendNamed(download.backendName);
	if (backend && !download.transferId.empty())
	{
		download.status.bytesDone = status(id).bytesDone;
		backend->cancelTransfer(download.transferId);
	}
	download.transferId.clear();
	download.status.state = WzDownloadState::Paused;
	download.status.heldOnMeteredNetwork = false;
	debug(LOG_WZ, "Downloads: paused %s", id.c_str());
	saveState();
	notify(id, download.status);
	return true;
}

bool WzDownloadManager::resume(const std::string& id)
{
	auto it = downloads.find(id);
	if (it == downloads.end() || it->second.status.state != WzDownloadState::Paused)
	{
		return false;
	}
	Download& download = it->second;
	download.retries = 0;
	download.status.bytesDone = files->fileSize(partialPathFor(download.request)).value_or(0);
	debug(LOG_WZ, "Downloads: resuming %s", id.c_str());
	if (!startTransfer(download))
	{
		fail(download, WzDownloadFailure::Backend, "No download backend could continue it");
		return true;
	}
	saveState();
	notify(id, download.status);
	return true;
}

bool WzDownloadManager::startOnMeteredNetwork(const std::string& id)
{
	auto it = downloads.find(id);
	if (it == downloads.end() || !it->second.status.heldOnMeteredNetwork)
	{
		return false;
	}
	Download& download = it->second;
	debug(LOG_WZ, "Downloads: continuing %s on a metered network", id.c_str());
	if (!startTransfer(download))
	{
		fail(download, WzDownloadFailure::Backend, "No download backend could continue it");
		return true;
	}
	saveState();
	notify(id, download.status);
	return true;
}

void WzDownloadManager::updateRate(Download& download)
{
	const auto now = std::chrono::steady_clock::now();
	const auto elapsed = std::chrono::duration<double>(now - download.rateSampleTime).count();
	if (elapsed < 1.0)
	{
		return;
	}
	const uint64_t bytes = download.status.bytesDone - std::min(download.status.bytesDone, download.rateSampleBytes);
	const double sample = static_cast<double>(bytes) / elapsed;
	// Smoothed, so the time left doesn't jump around with each sample
	const double smoothed = (download.status.bytesPerSecond == 0) ? sample : (0.7 * static_cast<double>(download.status.bytesPerSecond)) + (0.3 * sample);
	download.status.bytesPerSecond = static_cast<uint64_t>(smoothed);
	download.rateSampleTime = now;
	download.rateSampleBytes = download.status.bytesDone;
}

void WzDownloadManager::scheduleRetry(Download& download, const std::string& details)
{
	if (download.status.bytesDone > download.bytesAtAttemptStart)
	{
		download.retries = 0;
	}
	download.retries++;
	if (download.retries > maxRetries)
	{
		fail(download, WzDownloadFailure::Network, details);
		return;
	}
	const auto delay = std::min(std::chrono::seconds(5) * (1 << (download.retries - 1)), std::chrono::seconds(60));
	download.status.state = WzDownloadState::Retrying;
	download.status.retryAttempt = download.retries;
	download.status.retryAt = std::chrono::steady_clock::now() + delay;
	download.status.failure = WzDownloadFailure::Network;
	download.status.failureDetails = details;
	debug(LOG_WZ, "Downloads: %s: retry %u of %u in %lld s: %s", download.request.id.c_str(), download.retries, maxRetries, static_cast<long long>(delay.count()), details.c_str());
	notify(download.request.id, download.status);
}

void WzDownloadManager::startNextURL(Download& download, const std::string& details)
{
	debug(LOG_WZ, "Downloads: %s: leaving %s: %s", download.request.id.c_str(), download.request.urls[download.urlIndex].c_str(), details.c_str());
	download.urlIndex++;
	download.retries = 0;
	download.status.bytesDone = files->fileSize(partialPathFor(download.request)).value_or(0);
	if (!startTransfer(download))
	{
		fail(download, WzDownloadFailure::Backend, "No download backend could continue it");
		return;
	}
	saveState();
	notify(download.request.id, download.status);
}

void WzDownloadManager::update()
{
	update(std::chrono::steady_clock::now());
}

void WzDownloadManager::update(std::chrono::steady_clock::time_point now)
{
	if (!isInitialized)
	{
		return;
	}
	std::vector<std::string> due;
	for (const auto& it : downloads)
	{
		if (it.second.status.state == WzDownloadState::Retrying && it.second.status.retryAt <= now)
		{
			due.push_back(it.first);
		}
	}
	for (const auto& id : due)
	{
		Download& download = downloads[id];
		download.status.bytesDone = files->fileSize(partialPathFor(download.request)).value_or(0);
		if (!startTransfer(download))
		{
			fail(download, WzDownloadFailure::Backend, "No download backend could continue it");
			continue;
		}
		saveState();
		notify(id, download.status);
	}

	if (now - networkCheckedAt >= std::chrono::seconds(30))
	{
		networkCheckedAt = now;
		startHeldDownloads();
	}

	leaveSlowURLs(now);
}

void WzDownloadManager::leaveSlowURLs(std::chrono::steady_clock::time_point now)
{
	std::vector<std::string> slow;
	for (auto& it : downloads)
	{
		Download& download = it.second;
		if (download.transferId.empty() || download.urlIndex + 1 >= download.request.urls.size())
		{
			continue;
		}
		const uint64_t bytesDone = status(it.first).bytesDone;
		if (download.status.state != WzDownloadState::Downloading)
		{
			// (only the time spent downloading counts)
			download.slowSampleTime = now;
			download.slowSampleBytes = bytesDone;
			continue;
		}
		const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - download.slowSampleTime);
		if (elapsed < slowURLWindow)
		{
			continue;
		}
		const uint64_t bytes = bytesDone - std::min(bytesDone, download.slowSampleBytes);
		if (bytes < slowURLBytesPerSecond * static_cast<uint64_t>(elapsed.count()))
		{
			slow.push_back(it.first);
			continue;
		}
		download.slowSampleTime = now;
		download.slowSampleBytes = bytesDone;
	}
	for (const auto& id : slow)
	{
		Download& download = downloads[id];
		WzDownloadBackend* backend = backendNamed(download.backendName);
		if (backend)
		{
			backend->cancelTransfer(download.transferId);
		}
		download.transferId.clear();
		startNextURL(download, "too slow");
	}
}

void WzDownloadManager::startHeldDownloads()
{
	std::vector<std::string> held;
	for (const auto& it : downloads)
	{
		if (it.second.status.heldOnMeteredNetwork)
		{
			held.push_back(it.first);
		}
	}
	if (held.empty() || networkCost() == WzNetworkCost::Metered)
	{
		return;
	}
	for (const auto& id : held)
	{
		Download& download = downloads[id];
		debug(LOG_WZ, "Downloads: continuing %s (the network is no longer metered)", id.c_str());
		if (!startTransfer(download))
		{
			fail(download, WzDownloadFailure::Backend, "No download backend could continue it");
			continue;
		}
		saveState();
		notify(id, download.status);
	}
}

WzDownloadStatus WzDownloadManager::status(const std::string& id)
{
	auto it = downloads.find(id);
	if (it != downloads.end())
	{
		auto& download = it->second;
		if ((download.status.state == WzDownloadState::Downloading || download.status.state == WzDownloadState::WaitingForNetwork) && !download.transferId.empty())
		{
			WzDownloadBackend* backend = backendNamed(download.backendName);
			if (backend)
			{
				auto transferStatus = backend->transferStatus(download.transferId);
				if (transferStatus.has_value())
				{
					download.status.bytesDone = std::min(transferStatus->bytesDone, download.request.size);
					updateRate(download);
					if (transferStatus->state == WzDownloadTransferStatus::State::WaitingForNetwork)
					{
						download.status.state = WzDownloadState::WaitingForNetwork;
					}
					else if (transferStatus->state == WzDownloadTransferStatus::State::Running)
					{
						download.status.state = WzDownloadState::Downloading;
					}
				}
			}
		}
		return download.status;
	}
	WzDownloadStatus result;
	auto installedFileInfo = installedFile(id);
	if (installedFileInfo.has_value())
	{
		result.state = WzDownloadState::Installed;
		result.bytesDone = result.bytesTotal = installedFileInfo->size;
	}
	return result;
}

optional<WzDownloadRequest> WzDownloadManager::currentRequest(const std::string& id) const
{
	auto it = downloads.find(id);
	if (it == downloads.end())
	{
		return nullopt;
	}
	return it->second.request;
}

optional<WzDownloadManager::InstalledFile> WzDownloadManager::installedFile(const std::string& id) const
{
	auto it = installed.find(id);
	if (it == installed.end() || !isIntact(it->second))
	{
		return nullopt;
	}
	return it->second;
}

bool WzDownloadManager::removeInstalledFile(const std::string& id)
{
	auto it = installed.find(id);
	if (it == installed.end())
	{
		return true;
	}
	if (!files->removeFile(it->second.path))
	{
		debug(LOG_ERROR, "Downloads: couldn't remove %s", it->second.path.c_str());
		return false;
	}
	debug(LOG_WZ, "Downloads: removed %s (%s)", id.c_str(), it->second.path.c_str());
	installed.erase(it);
	saveState();
	notify(id, status(id));
	return true;
}

bool WzDownloadManager::moveInstalledFile(const std::string& id, const std::string& newPath)
{
	auto it = installed.find(id);
	if (it == installed.end())
	{
		return false;
	}
	if (!files->moveFile(it->second.path, newPath))
	{
		debug(LOG_ERROR, "Downloads: couldn't move %s to %s", it->second.path.c_str(), newPath.c_str());
		return false;
	}
	debug(LOG_WZ, "Downloads: moved %s to %s", id.c_str(), newPath.c_str());
	it->second.path = newPath;
	saveState();
	notify(id, status(id));
	return true;
}

void WzDownloadManager::handleTransferStatus(WzDownloadBackend* backend, const std::string& transferId, const WzDownloadTransferStatus& transferStatus)
{
	if (!isInitialized)
	{
		return;
	}
	auto it = std::find_if(downloads.begin(), downloads.end(), [&](const std::pair<const std::string, Download>& entry) {
		return entry.second.backendName == backend->name() && entry.second.transferId == transferId;
	});
	if (it == downloads.end())
	{
		return; // (ex. canceled)
	}
	const std::string id = it->first;
	Download& download = it->second;

	switch (transferStatus.state)
	{
		case WzDownloadTransferStatus::State::Running:
			download.status.state = WzDownloadState::Downloading;
			download.status.bytesDone = std::min(transferStatus.bytesDone, download.request.size);
			notify(id, download.status);
			break;
		case WzDownloadTransferStatus::State::WaitingForNetwork:
			download.status.state = WzDownloadState::WaitingForNetwork;
			download.status.bytesDone = std::min(transferStatus.bytesDone, download.request.size);
			notify(id, download.status);
			break;
		case WzDownloadTransferStatus::State::Interrupted:
			// The game is shutting down: the download continues on the next start
			break;
		case WzDownloadTransferStatus::State::Succeeded:
			download.status.state = WzDownloadState::Verifying;
			download.status.bytesDone = download.request.size;
			notify(id, download.status);
			verify(id, partialPathFor(download.request));
			break;
		case WzDownloadTransferStatus::State::Failed:
			backend->finishTransfer(transferId);
			download.transferId.clear();
			switch (transferStatus.failure)
			{
				case WzDownloadTransferStatus::Failure::Server:
					if (download.urlIndex + 1 < download.request.urls.size())
					{
						startNextURL(download, transferStatus.failureDetails);
						break;
					}
					fail(download, WzDownloadFailure::Server, transferStatus.failureDetails);
					break;
				case WzDownloadTransferStatus::Failure::Storage:
					fail(download, WzDownloadFailure::Storage, transferStatus.failureDetails);
					break;
				case WzDownloadTransferStatus::Failure::Network:
				case WzDownloadTransferStatus::Failure::None:
					// (the backend may not have reported its last progress)
					download.status.bytesDone = std::max(download.status.bytesDone, std::min(files->fileSize(partialPathFor(download.request)).value_or(0), download.request.size));
					if (download.status.bytesDone <= download.bytesAtAttemptStart && download.urlIndex + 1 < download.request.urls.size())
					{
						// Nothing came from this URL: the next one may be reachable
						startNextURL(download, transferStatus.failureDetails);
						break;
					}
					scheduleRetry(download, transferStatus.failureDetails);
					break;
			}
			break;
	}
}

void WzDownloadManager::verify(const std::string& id, const std::string& filePath)
{
	auto& download = downloads[id];
	const uint64_t generation = nextVerifyGeneration++;
	download.verifyGeneration = generation;
	const std::string expectedSha256 = download.request.sha256;
	const uint64_t expectedSize = download.request.size;

	struct VerifyJob
	{
		std::string id;
		uint64_t generation;
		NativeWriteDir files;
		std::string filePath;
		std::string expectedSha256;
		uint64_t expectedSize;
		const std::atomic<bool>* stop;
	};
	VerifyJob* job = new VerifyJob{id, generation, files.value(), filePath, expectedSha256, expectedSize, &stopVerifying};
	WZ_THREAD* thread = wzThreadCreate([](void* data) -> int {
		std::unique_ptr<VerifyJob> job(static_cast<VerifyJob*>(data));
		uint64_t size = 0;
		std::string sha256;
		bool matches = false;
		std::string details;
		if (!hashFile(job->files, job->filePath, *job->stop, size, sha256))
		{
			details = "Couldn't read the downloaded file";
		}
		else if (size != job->expectedSize)
		{
			details = "Size " + std::to_string(size) + ", expected " + std::to_string(job->expectedSize);
		}
		else if (sha256 != job->expectedSha256)
		{
			details = "SHA-256 " + sha256 + ", expected " + job->expectedSha256;
		}
		else
		{
			matches = true;
		}
		std::string id = job->id;
		uint64_t generation = job->generation;
		std::string filePath = job->filePath;
		wzAsyncExecOnMainThread([id, generation, filePath, matches, details]() {
			WzDownloadManager::instance().handleVerified(id, generation, filePath, matches, details);
		});
		return 0;
	}, job, "wzDownloadVerify");
	if (!thread)
	{
		delete job;
		fail(download, WzDownloadFailure::Storage, "Couldn't start verifying the file");
		return;
	}
	wzThreadStart(thread);
	verifyThreads.push_back(thread);
}

void WzDownloadManager::handleVerified(const std::string& id, uint64_t generation, const std::string& filePath, bool matches, const std::string& details)
{
	if (!isInitialized)
	{
		return;
	}
	auto it = downloads.find(id);
	if (it == downloads.end() || it->second.verifyGeneration != generation)
	{
		return; // (ex. canceled meanwhile)
	}
	Download& download = it->second;
	WzDownloadBackend* backend = backendNamed(download.backendName);

	if (!matches)
	{
		debug(LOG_ERROR, "Downloads: %s didn't verify: %s", id.c_str(), details.c_str());
		files->removeFile(filePath);
		if (backend && !download.transferId.empty())
		{
			backend->finishTransfer(download.transferId);
			download.transferId.clear();
		}
		// Once, download it all again from the start, from the next URL
		// (ex. the part downloaded earlier was of an older file, or the URL sent another file)
		if (!download.restartedAfterVerificationFailure)
		{
			download.restartedAfterVerificationFailure = true;
			download.urlIndex = (download.urlIndex + 1) % download.request.urls.size();
			download.retries = 0;
			download.status.bytesDone = 0;
			if (startTransfer(download))
			{
				saveState();
				notify(id, download.status);
				return;
			}
		}
		fail(download, WzDownloadFailure::Verification, details);
		return;
	}

	if (!files->moveFile(filePath, download.request.destinationPath))
	{
		fail(download, WzDownloadFailure::Storage, "Couldn't install the file at: " + download.request.destinationPath);
		return;
	}
	if (backend && !download.transferId.empty())
	{
		backend->finishTransfer(download.transferId);
	}

	InstalledFile installedFileInfo;
	installedFileInfo.path = download.request.destinationPath;
	installedFileInfo.sha256 = download.request.sha256;
	installedFileInfo.size = download.request.size;
	installed[id] = installedFileInfo;
	downloads.erase(it);
	debug(LOG_INFO, "Downloads: installed %s at %s", id.c_str(), installedFileInfo.path.c_str());
	saveState();
	notify(id, status(id));
}

void WzDownloadManager::fail(Download& download, WzDownloadFailure failure, const std::string& details)
{
	download.status.state = WzDownloadState::Failed;
	download.status.failure = failure;
	download.status.failureDetails = details;
	debug(LOG_WZ, "Downloads: %s failed (%s): %s", download.request.id.c_str(), to_string(failure), details.c_str());
	saveState();
	notify(download.request.id, download.status);
}

WzDownloadManager::ObserverHandle WzDownloadManager::addObserver(const Observer& observer)
{
	ObserverHandle handle = nextObserverHandle++;
	observers[handle] = observer;
	return handle;
}

void WzDownloadManager::removeObserver(ObserverHandle handle)
{
	observers.erase(handle);
}

void WzDownloadManager::notify(const std::string& id, const WzDownloadStatus& status)
{
	// (Copied: an observer may add or remove observers)
	auto currentObservers = observers;
	for (const auto& it : currentObservers)
	{
		it.second(id, status);
	}
}

// MARK: - State

void WzDownloadManager::loadState()
{
	auto contents = files->readFile(WZ_DOWNLOADS_WORKING_DIR "/" WZ_DOWNLOADS_STATE_FILE);
	if (!contents.has_value())
	{
		return;
	}
	try
	{
		auto json = nlohmann::json::parse(contents.value());
		if (json.value("version", 0) != WZ_DOWNLOADS_STATE_VERSION)
		{
			debug(LOG_WZ, "Downloads: ignoring state of another version");
			return;
		}
		const nlohmann::json downloadsJson = json.value("downloads", nlohmann::json::array());
		const nlohmann::json installedJson = json.value("installed", nlohmann::json::object());
		for (const auto& entry : downloadsJson)
		{
			Download download;
			download.request.id = entry.at("id").get<std::string>();
			download.request.urls = entry.at("urls").get<std::vector<std::string>>();
			download.request.sha256 = entry.at("sha256").get<std::string>();
			download.request.size = entry.at("size").get<uint64_t>();
			download.request.destinationPath = entry.at("destination").get<std::string>();
			download.request.title = entry.value("title", "");
			download.request.networkPolicy = entry.value("unmeteredOnly", false) ? WzDownloadNetworkPolicy::UnmeteredOnly : WzDownloadNetworkPolicy::Any;
			download.backendName = entry.value("backend", "");
			download.transferId = entry.value("transferId", "");
			download.urlIndex = std::min<size_t>(entry.value("urlIndex", 0), download.request.urls.size() - 1);
			if (!isValidRequest(download.request))
			{
				continue;
			}
			download.status.bytesTotal = download.request.size;
			download.status.bytesDone = files->fileSize(partialPathFor(download.request)).value_or(0);
			if (entry.value("failed", false))
			{
				download.status.state = WzDownloadState::Failed;
				download.status.failure = WzDownloadFailure::Network;
			}
			else if (entry.value("paused", false))
			{
				download.status.state = WzDownloadState::Paused;
			}
			downloads[download.request.id] = download;
		}
		for (const auto& entry : installedJson.items())
		{
			InstalledFile file;
			file.path = entry.value().at("path").get<std::string>();
			file.sha256 = entry.value().at("sha256").get<std::string>();
			file.size = entry.value().at("size").get<uint64_t>();
			if (isSafeRelativePath(file.path) && isIntact(file))
			{
				installed[entry.key()] = file;
			}
		}
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Downloads: couldn't read %s: %s", WZ_DOWNLOADS_STATE_FILE, e.what());
		downloads.clear();
		installed.clear();
	}
}

void WzDownloadManager::saveState()
{
	if (!isInitialized)
	{
		return;
	}
	nlohmann::json json = nlohmann::json::object();
	json["version"] = WZ_DOWNLOADS_STATE_VERSION;
	nlohmann::json downloadsJson = nlohmann::json::array();
	for (const auto& it : downloads)
	{
		const auto& download = it.second;
		nlohmann::json entry = nlohmann::json::object();
		entry["id"] = download.request.id;
		entry["urls"] = download.request.urls;
		entry["sha256"] = download.request.sha256;
		entry["size"] = download.request.size;
		entry["destination"] = download.request.destinationPath;
		entry["title"] = download.request.title;
		entry["unmeteredOnly"] = (download.request.networkPolicy == WzDownloadNetworkPolicy::UnmeteredOnly);
		entry["backend"] = download.backendName;
		entry["transferId"] = download.transferId;
		entry["urlIndex"] = download.urlIndex;
		entry["failed"] = (download.status.state == WzDownloadState::Failed);
		entry["paused"] = (download.status.state == WzDownloadState::Paused);
		downloadsJson.push_back(entry);
	}
	json["downloads"] = downloadsJson;
	nlohmann::json installedJson = nlohmann::json::object();
	for (const auto& it : installed)
	{
		installedJson[it.first] = { {"path", it.second.path}, {"sha256", it.second.sha256}, {"size", it.second.size} };
	}
	json["installed"] = installedJson;
	if (!files->writeFileReplacing(WZ_DOWNLOADS_WORKING_DIR "/" WZ_DOWNLOADS_STATE_FILE, json.dump(1, '\t')))
	{
		debug(LOG_ERROR, "Downloads: couldn't save %s", WZ_DOWNLOADS_STATE_FILE);
	}
}
