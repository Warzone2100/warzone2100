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

// Checks the stop check of WzMap::Map::loadFromPath(): that it stops a map script that's running,
// and that a script it doesn't stop still loads.

#include <wzmaplib/map.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

static int failed = 0;

static void expect(bool ok, const std::string &what)
{
	if (!ok)
	{
		++failed;
		printf("FAIL %s\n", what.c_str());
	}
}

/// Discards the library's messages (a stopped script logs at LOG_INFO)
class QuietLogger : public WzMap::LoggingProtocol
{
public:
	void printLog(WzMap::LoggingProtocol::LogLevel level, const char *function, int line, const char *str) override
	{
		if (level == WzMap::LoggingProtocol::LogLevel::Error)
		{
			printf("wzmaplib error: %s\n", str);
		}
	}
};

static int64_t msSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

/// A map folder whose game.js never returns
static std::string makeEndlessScriptMap()
{
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / "wz2100-mapscript-stop-test";
	std::filesystem::create_directories(dir);
	std::ofstream script(dir / "game.js", std::ios::trunc);
	script << "var n = 0;\nwhile (true) { n = (n + 1) % 1000; }\n";
	return dir.string();
}

static std::shared_ptr<WzMap::Map> load(const std::string &dir, const WzMap::StopCheck &shouldStop)
{
	return WzMap::Map::loadFromPath(dir, WzMap::MapType::SKIRMISH, 2, 1234, std::make_shared<QuietLogger>(),
		std::make_shared<WzMap::StdIOProvider>(), shouldStop);
}

static void testStopsARunningScript()
{
	const std::string dir = makeEndlessScriptMap();
	std::atomic<bool> stop{false};
	std::thread stopper([&stop]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		stop = true;
	});
	const auto start = std::chrono::steady_clock::now();
	auto map = load(dir, [&stop]() { return stop.load(); });
	const int64_t ms = msSince(start);
	stopper.join();
	expect(map == nullptr, "a stopped script loads no map");
	expect(ms < 5000, "the script stops within 5 s of the stop (it took " + std::to_string(ms) + " ms)");
	printf("A running script stopped %lld ms after it started (the stop was at 200 ms)\n", static_cast<long long>(ms));
}

static void testStopsBeforeTheScriptRuns()
{
	const std::string dir = makeEndlessScriptMap();
	const auto start = std::chrono::steady_clock::now();
	auto map = load(dir, []() { return true; });
	const int64_t ms = msSince(start);
	expect(map == nullptr, "a script stopped at once loads no map");
	expect(ms < 2000, "a script stopped at once returns within 2 s (it took " + std::to_string(ms) + " ms)");
}

static void testLoadsAScriptItDoesntStop()
{
	const std::string dir = std::string(WZ_MAPS_DIR) + "/2c-DustyMaze";
	int asks = 0;
	auto map = load(dir, [&asks]() { ++asks; return false; });
	expect(map != nullptr && map->mapData() != nullptr && map->mapData()->hasValidDimensions(),
		"a script that isn't stopped loads its map");
	expect(asks > 0, "the stop check is asked while the script runs");
	auto noCheck = load(dir, nullptr);
	expect(noCheck != nullptr, "a script loads without a stop check");
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	testStopsARunningScript();
	testStopsBeforeTheScriptRuns();
	testLoadsAScriptItDoesntStop();
	if (failed)
	{
		printf("%d check(s) failed\n", failed);
		return 1;
	}
	printf("All map script stop checks passed\n");
	return 0;
}
