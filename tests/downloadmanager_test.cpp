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


// Unit tests for WzDownloadManager (src/downloads/downloadmanager.h), with a backend the test drives.
// Build with -DWZ_BUILD_DOWNLOADMANAGER_TEST=ON (target: downloadmanager_test). Exits nonzero on failure.

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "src/downloads/downloadmanager.h"
#include "src/downloads/nativefiles.h"

#include <physfs.h>
#include <sodium.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char *what)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL %s\n", what);
	}
}

// Stubs for the SDL-backend symbols framework/debug.cpp references (as in tests/framework_linktest.cpp)
bool wzIsFullscreen()
{
	return false;
}

bool wzChangeWindowMode(WINDOW_MODE, bool)
{
	return true;
}

void wzDisplayDialog(DialogType, const char*, const char*)
{
}

// MARK: - Threads (the game's are SDL's)

struct WZ_THREAD
{
	int (*func)(void *) = nullptr;
	void *data = nullptr;
	std::thread thread;
};

WZ_THREAD *wzThreadCreate(int (*threadFunc)(void *), void *data, const char *)
{
	WZ_THREAD *thread = new WZ_THREAD;
	thread->func = threadFunc;
	thread->data = data;
	return thread;
}

void wzThreadStart(WZ_THREAD *thread)
{
	thread->thread = std::thread([thread]() { thread->func(thread->data); });
}

int wzThreadJoin(WZ_THREAD *thread)
{
	if (thread->thread.joinable())
	{
		thread->thread.join();
	}
	delete thread;
	return 0;
}

void wzThreadDetach(WZ_THREAD *thread)
{
	thread->thread.detach();
	delete thread;
}

// MARK: - A backend the test drives

class FakeBackend : public WzDownloadBackend
{
public:
	struct Transfer
	{
		std::string url;
		std::string partialPath;
		WzDownloadTransferStatus status;
	};

	const char *name() const override { return "fake"; }
	Capabilities capabilities() const override { return Capabilities(); }
	WzNetworkCost networkCost() const override { return cost; }

	optional<std::string> startTransfer(const WzDownloadRequest &, const std::string &url, const wzdownloads::NativeWriteDir &files, const std::string &partialFile) override
	{
		const std::string id = "t" + std::to_string(nextId++);
		transfers[id] = Transfer{url, files.nativePath(partialFile).value_or(std::string()), WzDownloadTransferStatus()};
		started.push_back(id);
		return id;
	}
	bool reattachTransfer(const std::string &, const WzDownloadRequest &, const wzdownloads::NativeWriteDir &, const std::string &) override { return false; }
	void cancelTransfer(const std::string &transferId) override
	{
		cancelled.push_back(transferId);
		transfers.erase(transferId);
	}
	void finishTransfer(const std::string &transferId) override { transfers.erase(transferId); }
	optional<WzDownloadTransferStatus> transferStatus(const std::string &transferId) override
	{
		auto it = transfers.find(transferId);
		return (it != transfers.end()) ? optional<WzDownloadTransferStatus>(it->second.status) : nullopt;
	}

	/// The last transfer started
	Transfer &last() { return transfers[started.back()]; }
	void report(const WzDownloadTransferStatus &status)
	{
		last().status = status;
		reportStatus(started.back(), status);
	}
	void fail(WzDownloadTransferStatus::Failure failure)
	{
		WzDownloadTransferStatus status;
		status.state = WzDownloadTransferStatus::State::Failed;
		status.failure = failure;
		status.failureDetails = "test";
		report(status);
	}
	/// Writes the file's bytes to the partial file, and reports it done
	void succeed(const std::string &contents)
	{
		std::ofstream(last().partialPath, std::ios::binary) << contents;
		WzDownloadTransferStatus status;
		status.state = WzDownloadTransferStatus::State::Succeeded;
		status.bytesDone = contents.size();
		report(status);
	}

	std::map<std::string, Transfer> transfers;
	std::vector<std::string> started;
	std::vector<std::string> cancelled;
	WzNetworkCost cost = WzNetworkCost::Unknown;
	int nextId = 1;
};

// MARK: - Helpers

static std::filesystem::path testDir;

static FakeBackend *initialize(WzNetworkCost cost = WzNetworkCost::Unknown)
{
	auto backend = std::make_unique<FakeBackend>();
	backend->cost = cost;
	FakeBackend *result = backend.get();
	std::vector<std::unique_ptr<WzDownloadBackend>> backends;
	backends.push_back(std::move(backend));
	WzDownloadManager::instance().initialize(std::move(backends));
	return result;
}

static void writeFile(const std::filesystem::path &path, const std::string &contents)
{
	std::ofstream(path, std::ios::binary) << contents;
}

static std::string readFile(const std::filesystem::path &path)
{
	std::ifstream in(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static std::string sha256Of(const std::string &contents)
{
	unsigned char digest[crypto_hash_sha256_BYTES];
	crypto_hash_sha256(digest, reinterpret_cast<const unsigned char *>(contents.data()), contents.size());
	char hex[crypto_hash_sha256_BYTES * 2 + 1];
	sodium_bin2hex(hex, sizeof(hex), digest, sizeof(digest));
	return hex;
}

static WzDownloadRequest makeRequest(const std::string &id, const std::string &contents)
{
	WzDownloadRequest request;
	request.id = id;
	request.urls = {"https://one.example/" + id, "https://two.example/" + id};
	request.sha256 = sha256Of(contents);
	request.size = contents.size();
	request.destinationPath = id + ".wz";
	return request;
}

/// Runs the main thread's queue until the download leaves Verifying (or a few seconds pass)
static void waitForVerifying(const std::string &id)
{
	for (int i = 0; i < 500 && WzDownloadManager::instance().status(id).state == WzDownloadState::Verifying; ++i)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		wzProcessMainThreadExecs();
	}
}

// MARK: - Tests

static void testStartAndInstall()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	const std::string contents(100000, 'a');
	const WzDownloadRequest request = makeRequest("install", contents);
	check(manager.start(request), "install: starts");
	check(backend->started.size() == 1 && backend->last().url == request.urls[0], "install: the first URL");
	check(!manager.start(request), "install: doesn't start twice");
	check(manager.status("install").state == WzDownloadState::Downloading, "install: downloading");

	backend->succeed(contents);
	check(manager.status("install").state == WzDownloadState::Verifying, "install: verifying");
	waitForVerifying("install");
	check(manager.status("install").state == WzDownloadState::Installed, "install: installed");
	check(std::filesystem::exists(testDir / request.destinationPath), "install: the file is in place");
	check(manager.installedFile("install").has_value(), "install: installedFile()");

	const std::string moved = "moved.wz";
	writeFile(testDir / "taken.wz", "taken");
	check(!manager.moveInstalledFile("install", "taken.wz") && readFile(testDir / "taken.wz") == "taken", "install: never moved over a file");
	check(!manager.moveInstalledFile("install", "../moved.wz"), "install: never moved outside");
	check(manager.moveInstalledFile("install", moved), "install: moveInstalledFile()");
	check(manager.installedFile("install").has_value() && manager.installedFile("install")->path == moved, "install: moved");

	// Remembered across a restart
	manager.shutdown();
	initialize();
	check(manager.installedFile("install").has_value(), "install: still installed after a restart");
	check(manager.removeInstalledFile("install") && !std::filesystem::exists(testDir / moved), "install: removed");
	manager.shutdown();
}

static void testServerFailureTriesTheNextURL()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	const WzDownloadRequest request = makeRequest("server", "contents");
	manager.start(request);
	backend->fail(WzDownloadTransferStatus::Failure::Server);
	check(backend->started.size() == 2 && backend->last().url == request.urls[1], "server: the second URL");
	backend->fail(WzDownloadTransferStatus::Failure::Server);
	const WzDownloadStatus status = manager.status("server");
	check(status.state == WzDownloadState::Failed && status.failure == WzDownloadFailure::Server, "server: failed after every URL");
	manager.cancel("server");
	manager.shutdown();
}

static void testNetworkFailureTriesTheNextURL()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	const WzDownloadRequest request = makeRequest("unreachable", "contents");
	manager.start(request);
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	check(backend->started.size() == 2 && backend->last().url == request.urls[1], "unreachable: the second URL at once");
	check(manager.status("unreachable").state == WzDownloadState::Downloading, "unreachable: downloading");
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	check(manager.status("unreachable").state == WzDownloadState::Retrying && backend->started.size() == 2, "unreachable: the last URL is retried");
	manager.cancel("unreachable");

	// A connection that broke after some progress is retried on the same URL
	manager.start(makeRequest("broken", "contents"));
	WzDownloadTransferStatus running;
	running.bytesDone = 4;
	backend->report(running);
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	check(manager.status("broken").state == WzDownloadState::Retrying, "broken: retrying");
	manager.update(manager.status("broken").retryAt);
	check(backend->last().url == makeRequest("broken", "").urls[0], "broken: the same URL");
	manager.cancel("broken");
	manager.shutdown();
}

static void testSlowURL()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	const auto window = WzDownloadManager::slowURLWindow;
	const uint64_t enough = WzDownloadManager::slowURLBytesPerSecond * static_cast<uint64_t>(window.count());
	WzDownloadRequest request = makeRequest("slow", "contents");
	request.size = 10 * enough;
	manager.start(request);
	const auto startedAt = std::chrono::steady_clock::now();

	WzDownloadTransferStatus running;
	running.bytesDone = 2 * enough;
	backend->report(running);
	manager.update(startedAt + window + std::chrono::seconds(1));
	check(backend->started.size() == 1, "slow: kept while fast enough");

	running.bytesDone = 2 * enough + 10;
	backend->report(running);
	manager.update(startedAt + 2 * window + std::chrono::seconds(2));
	check(backend->started.size() == 2 && backend->last().url == request.urls[1], "slow: the next URL");
	check(backend->cancelled.size() == 1, "slow: the slow transfer stopped");
	check(manager.status("slow").state == WzDownloadState::Downloading, "slow: downloading");

	manager.update(startedAt + 4 * window);
	check(backend->started.size() == 2, "slow: kept on the last URL");
	manager.cancel("slow");
	manager.shutdown();
}

/// A request with a single URL
static WzDownloadRequest makeSingleURLRequest(const std::string &id, const std::string &contents)
{
	WzDownloadRequest request = makeRequest(id, contents);
	request.urls.resize(1);
	return request;
}

static void testRetriesWithAGrowingDelay()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	manager.start(makeSingleURLRequest("retry", "contents"));
	std::chrono::seconds expected(5);
	for (unsigned attempt = 1; attempt <= WzDownloadManager::maxRetries; ++attempt)
	{
		const auto failedAt = std::chrono::steady_clock::now();
		backend->fail(WzDownloadTransferStatus::Failure::Network);
		const WzDownloadStatus status = manager.status("retry");
		check(status.state == WzDownloadState::Retrying && status.retryAttempt == attempt, "retry: retrying");
		const auto delay = std::chrono::duration_cast<std::chrono::seconds>(status.retryAt - failedAt + std::chrono::milliseconds(500));
		check(delay == expected, "retry: the delay doubles, up to a minute");
		expected = std::min(expected * 2, std::chrono::seconds(60));

		const size_t before = backend->started.size();
		manager.update(status.retryAt - std::chrono::seconds(1));
		check(backend->started.size() == before, "retry: not before it's due");
		manager.update(status.retryAt);
		check(backend->started.size() == before + 1, "retry: once it's due");
	}
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	const WzDownloadStatus status = manager.status("retry");
	check(status.state == WzDownloadState::Failed && status.failure == WzDownloadFailure::Network, "retry: fails after the last retry");
	manager.cancel("retry");
	manager.shutdown();
}

static void testProgressResetsTheRetries()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	manager.start(makeSingleURLRequest("progress", "contents"));
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	manager.update(manager.status("progress").retryAt);
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	check(manager.status("progress").retryAttempt == 2, "progress: the second retry");
	manager.update(manager.status("progress").retryAt);

	// This attempt got further before the connection broke
	WzDownloadTransferStatus running;
	running.bytesDone = 4;
	backend->report(running);
	backend->fail(WzDownloadTransferStatus::Failure::Network);
	check(manager.status("progress").retryAttempt == 1, "progress: the retries start again");
	manager.cancel("progress");
	manager.shutdown();
}

static void testPauseAcrossARestart()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	manager.start(makeRequest("pause", "contents"));
	const std::string transfer = backend->started.back();
	check(manager.pause("pause"), "pause: pauses");
	check(backend->cancelled.size() == 1 && backend->cancelled.back() == transfer, "pause: stops the transfer");
	check(manager.status("pause").state == WzDownloadState::Paused, "pause: paused");

	manager.shutdown();
	backend = initialize();
	check(manager.status("pause").state == WzDownloadState::Paused, "pause: still paused after a restart");
	check(backend->started.empty(), "pause: not started after a restart");
	check(manager.resume("pause") && backend->started.size() == 1, "pause: resumes");
	manager.cancel("pause");
	manager.shutdown();
}

static void testContinuesAfterARestart()
{
	auto &manager = WzDownloadManager::instance();
	initialize();
	manager.start(makeRequest("continue", "contents"));
	manager.shutdown();
	FakeBackend *backend = initialize();
	check(backend->started.size() == 1, "continue: starts again after a restart");
	check(manager.status("continue").state == WzDownloadState::Downloading, "continue: downloading");
	manager.cancel("continue");
	manager.shutdown();
}

static void testHeldOnAMeteredNetwork()
{
	auto &manager = WzDownloadManager::instance();
	initialize();
	manager.start(makeSingleURLRequest("metered", "contents"));
	manager.start(makeSingleURLRequest("allowed", "contents"));
	manager.shutdown();

	FakeBackend *backend = initialize(WzNetworkCost::Metered);
	check(backend->started.empty(), "metered: held at startup");
	const WzDownloadStatus status = manager.status("metered");
	check(status.state == WzDownloadState::WaitingForNetwork && status.heldOnMeteredNetwork, "metered: waiting");
	check(manager.startOnMeteredNetwork("allowed") && backend->started.size() == 1, "metered: allowed by the player");

	const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(31);
	manager.update(later);
	check(backend->started.size() == 1, "metered: still held while metered");
	backend->cost = WzNetworkCost::Unmetered;
	manager.update(later + std::chrono::seconds(31));
	check(backend->started.size() == 2 && !manager.status("metered").heldOnMeteredNetwork, "metered: starts once unmetered");

	// A download the player starts isn't held
	manager.start(makeSingleURLRequest("player", "contents"));
	check(backend->started.size() == 3, "metered: the player's download starts");
	for (const char *id : {"metered", "allowed", "player"})
	{
		manager.cancel(id);
	}
	manager.shutdown();
}

static void testVerificationFailure()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	const WzDownloadRequest request = makeRequest("damaged", "the right contents");
	manager.start(request);
	backend->succeed("the wrong contents");
	waitForVerifying("damaged");
	check(backend->started.size() == 2, "damaged: downloads it all again once");
	check(backend->last().url == request.urls[1], "damaged: from the next URL");
	check(manager.status("damaged").bytesDone == 0, "damaged: from the start");
	backend->succeed("the wrong contents");
	waitForVerifying("damaged");
	const WzDownloadStatus status = manager.status("damaged");
	check(status.state == WzDownloadState::Failed && status.failure == WzDownloadFailure::Verification, "damaged: then fails");
	manager.cancel("damaged");
	manager.shutdown();
}

static void testChangedFileIsNotInstalled()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	const std::string contents(100000, 'c');
	const WzDownloadRequest request = makeRequest("changed", contents);
	manager.start(request);
	backend->succeed(contents);
	waitForVerifying("changed");
	check(manager.installedFile("changed").has_value(), "changed: installed");

	// (ex. bytes a stopped transfer wrote after the file was installed)
	writeFile(testDir / request.destinationPath, contents + "more");
	check(!manager.installedFile("changed").has_value(), "changed: no longer installed");
	WzDownloadRequest again = request;
	again.destinationPath = "changed.wz.new";
	check(manager.start(again) && manager.status("changed").state == WzDownloadState::Downloading, "changed: downloads it again");
	manager.cancel("changed");

	manager.shutdown();
	initialize();
	check(!manager.installedFile("changed").has_value(), "changed: still not installed after a restart");
	manager.shutdown();
	std::filesystem::remove(testDir / request.destinationPath);
}

static void testNotEnoughSpace()
{
	auto &manager = WzDownloadManager::instance();
	FakeBackend *backend = initialize();
	WzDownloadRequest request = makeRequest("huge", "contents");
	request.size = uint64_t(1) << 60;
	manager.start(request);
	const WzDownloadStatus status = manager.status("huge");
	check(status.state == WzDownloadState::Failed && status.failure == WzDownloadFailure::Storage, "huge: fails at once");
	check(backend->started.empty(), "huge: never starts");
	manager.cancel("huge");
	manager.shutdown();
}

static void testSafePaths()
{
	using namespace wzdownloads;
	check(isSafeRelativePath("sequences.wz") && isSafeRelativePath("downloads/a-b_c.part"), "paths: plain ones");
	for (const char *path : {"", "/etc/passwd", "../a.wz", "a/../../b.wz", "./a.wz", ".a", "a//b", "a/", "a\\b", "C:a.wz", "a b.wz", "\xC3\xA9.wz"})
	{
		check(!isSafeRelativePath(path), (std::string("paths: refuses \"") + path + "\"").c_str());
	}
	const auto files = NativeWriteDir::current();
	check(files.has_value() && files->nativePath("a/b.wz") == (testDir / "a" / "b.wz").string(), "paths: in the write directory");
	check(files.has_value() && !files->nativePath("../b.wz").has_value() && !files->fileExists("../" + testDir.filename().string()), "paths: never outside");
}

static void testMoveNeverReplaces()
{
	const auto files = wzdownloads::NativeWriteDir::current();
	writeFile(testDir / "from.bin", "from");
	writeFile(testDir / "to.bin", "to");
	check(!files->moveFile("from.bin", "to.bin"), "move: fails onto a file");
	check(readFile(testDir / "to.bin") == "to" && readFile(testDir / "from.bin") == "from", "move: both files kept");
	check(files->moveFile("from.bin", "new.bin"), "move: to a new name");
	check(readFile(testDir / "new.bin") == "from" && !std::filesystem::exists(testDir / "from.bin"), "move: moved");
	std::filesystem::remove(testDir / "to.bin");
	std::filesystem::remove(testDir / "new.bin");
}

static void testRefusesAStateFileLeadingOutside()
{
	auto &manager = WzDownloadManager::instance();
	const std::filesystem::path outside = testDir.parent_path() / (testDir.filename().string() + "-outside.wz");
	writeFile(outside, "outside");
	std::filesystem::create_directories(testDir / "downloads");
	const std::string sha = sha256Of("outside");
	writeFile(testDir / "downloads" / "downloads.json", std::string("{\"version\": 1, \"downloads\": [")
		+ "{\"id\": \"abs\", \"urls\": [\"https://one.example/abs\"], \"sha256\": \"" + sha + "\", \"size\": 7, \"destination\": \"" + outside.generic_string() + "\"},"
		+ "{\"id\": \"file\", \"urls\": [\"file:///etc/passwd\"], \"sha256\": \"" + sha + "\", \"size\": 7, \"destination\": \"file.wz\"}"
		+ "], \"installed\": {\"up\": {\"path\": \"../" + outside.filename().string() + "\", \"sha256\": \"" + sha + "\", \"size\": 7}}}");
	FakeBackend *backend = initialize();
	check(manager.status("abs").state == WzDownloadState::None && manager.status("file").state == WzDownloadState::None, "state: downloads leading outside, or not over HTTPS, dropped");
	check(!manager.installedFile("up").has_value(), "state: an installed file outside dropped");
	check(manager.removeInstalledFile("up") && readFile(outside) == "outside", "state: the file outside kept");
	check(backend->started.empty(), "state: nothing started");
	manager.shutdown();
	std::filesystem::remove(outside);
}

#if !defined(_WIN32)
static void testRefusesLinks()
{
	auto &manager = WzDownloadManager::instance();
	const std::filesystem::path outside = testDir.parent_path() / (testDir.filename().string() + "-outside");
	std::filesystem::create_directories(outside);
	writeFile(outside / "linked.part", "outside");
	std::filesystem::create_directory_symlink(outside, testDir / "linkdir");
	const auto files = wzdownloads::NativeWriteDir::current();
	check(!files->nativePath("linkdir/a.wz").has_value() && !files->openFile("linkdir/linked.part", "rb"), "links: refuses a linked directory");

	// A partial file planted as a link
	FakeBackend *backend = initialize();
	std::filesystem::create_symlink(outside / "linked.part", testDir / "downloads" / "linked.part");
	manager.start(makeRequest("linked", "contents"));
	check(manager.status("linked").state == WzDownloadState::Failed && backend->started.empty(), "links: a linked partial file fails at once");
	manager.cancel("linked");
	check(readFile(outside / "linked.part") == "outside", "links: the file outside kept");

	// A destination through a link
	WzDownloadRequest request = makeRequest("throughlink", "contents");
	request.destinationPath = "linkdir/throughlink.wz";
	manager.start(request);
	check(manager.status("throughlink").state == WzDownloadState::Failed && backend->started.empty(), "links: a destination through a link fails at once");
	manager.cancel("throughlink");
	manager.shutdown();

	std::filesystem::remove(testDir / "downloads" / "linked.part");
	std::filesystem::remove(testDir / "linkdir");
	std::filesystem::remove_all(outside);
}
#endif

int main(int, char **argv)
{
	if (sodium_init() < 0)
	{
		std::printf("FAIL sodium_init\n");
		return 1;
	}
	testDir = std::filesystem::temp_directory_path() / ("wz-downloadmanager-test-" + std::to_string(std::time(nullptr)));
	std::filesystem::create_directories(testDir);
	// (the manager's files are in the PhysFS write directory)
	if (!PHYSFS_init(argv[0]) || !PHYSFS_setWriteDir(testDir.string().c_str()))
	{
		std::printf("FAIL PhysFS\n");
		return 1;
	}

	testStartAndInstall();
	testServerFailureTriesTheNextURL();
	testNetworkFailureTriesTheNextURL();
	testSlowURL();
	testRetriesWithAGrowingDelay();
	testProgressResetsTheRetries();
	testPauseAcrossARestart();
	testContinuesAfterARestart();
	testHeldOnAMeteredNetwork();
	testVerificationFailure();
	testChangedFileIsNotInstalled();
	testNotEnoughSpace();
	testSafePaths();
	testMoveNeverReplaces();
	testRefusesAStateFileLeadingOutside();
#if !defined(_WIN32)
	testRefusesLinks();
#endif

	PHYSFS_deinit();
	std::filesystem::remove_all(testDir);
	std::printf("%d checks, %d failures\n", checks, failures);
	return (failures == 0) ? 0 : 1;
}
