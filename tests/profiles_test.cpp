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

// Checks src/profiles: a profile file read back as written, the errors for a damaged, newer or unusable one, the
// .sta2 import of one key, importing an old ID once, and choosing a new ML-DSA key before the profile is confirmed.

#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/input.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"

#include "src/profiles.h"

#include <sodium.h>
#include <utime.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>

// What src/profiles.cpp uses from the game
char MultiPlayersPath[PATH_MAX] = "multiplay/players/";
char sPlayer[128] = "Player";

bool saveConfig()
{
	return true;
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

// Stubs for what framework/frame.cpp references
void inputInitialise()
{
}

uint32_t wzGetTicks()
{
	return 0;
}

// Threads for framework/background_tasks.cpp (the game's are SDL's)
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

static int failed = 0;

static void expect(bool ok, std::string const &what)
{
	if (!ok)
	{
		++failed;
		printf("FAIL %s\n", what.c_str());
	}
}

static Profile sampleProfile()
{
	Profile p = makeNewProfile(Identity::generate(), "Alice");
	p.confirmed = true;
	p.stats.played = 12;
	p.stats.wins = 7;
	p.stats.losses = 5;
	p.stats.kills = 300;
	p.stats.score = 4500;
	p.useName("Alicia", 1700000000);
	p.lobbyPrefs = nlohmann::json{{"players", {{"min", 2}}}};
	p.otherFields = nlohmann::json{{"fromANewerBuild", {1, 2, 3}}};
	return p;
}

static ProfileReadResult readEdited(Profile const &p, std::function<void (nlohmann::json &)> const &edit)
{
	auto j = nlohmann::json::parse(profileToText(p));
	edit(j);
	return profileFromText(j.dump());
}

static void testRoundTrip()
{
	Profile p = sampleProfile();
	auto result = profileFromText(profileToText(p));
	expect(result.error == ProfileReadError::None && result.profile.has_value(), "a profile reads back");
	if (!result.profile.has_value())
	{
		return;
	}
	Profile const &r = result.profile.value();
	expect(r.id() == p.id() && r.identity.hasPrivate(), "the same ID, with its private keys");
	expect(r.identity.publicKeys().size() == 2, "both keys");
	expect(r.confirmed, "confirmed");
	expect(r.name == "Alicia" && r.nameHistory.size() == 1 && r.nameHistory.front().name == "Alice", "the names");
	expect(r.stats.played == 12 && r.stats.wins == 7 && r.stats.losses == 5 && r.stats.kills == 300 && r.stats.score == 4500, "the stats");
	expect(!result.statsUnreadable, "the stats open");
	expect(r.lobbyPrefs == p.lobbyPrefs, "the lobby preferences");
	expect(r.otherFields == p.otherFields, "fields this build doesn't know are kept");
	expect(profileFileName(p.id()).size() == 26, "a 26-character file name");

	auto j = nlohmann::json::parse(profileToText(p));
	expect(!j.at("stats").dump().empty() && j.at("stats").dump().find("4500") == std::string::npos, "the stats are sealed");
}

static void testErrors()
{
	Profile p = sampleProfile();
	expect(profileFromText("not json").error == ProfileReadError::NotJSON, "not JSON");
	expect(profileFromText("{\"format\": \"something else\", \"version\": 1}").error == ProfileReadError::NotAProfile, "not a profile");
	expect(readEdited(p, [](nlohmann::json &j) { j["version"] = 2; }).error == ProfileReadError::NewerVersion, "a newer version");
	expect(readEdited(p, [](nlohmann::json &j) {
		j["identity"]["keys"].push_back({{"alg", "fn-dsa-512"}, {"seed", "AAAA"}, {"public", "AAAA"}});
	}).error == ProfileReadError::NoUsableKey, "a key this build doesn't know");
	expect(readEdited(p, [](nlohmann::json &j) {
		j["identity"]["id"] = identityIdText(Identity::generate().id());
	}).error == ProfileReadError::BadKey, "an ID the keys don't give");
	expect(readEdited(p, [](nlohmann::json &j) {
		j["identity"]["keys"][1]["seed"] = j["identity"]["keys"][0]["seed"];
	}).error == ProfileReadError::BadKey, "a seed that doesn't give its public key");
	expect(readEdited(p, [](nlohmann::json &j) {
		j["identity"]["keys"].erase(1);
	}).error == ProfileReadError::BadKey, "a missing key");

	auto damaged = readEdited(p, [](nlohmann::json &j) {
		j["identity"]["statsKey"] = j["identity"]["keys"][0]["public"];
	});
	expect(damaged.error == ProfileReadError::None && damaged.statsUnreadable, "stats that don't open");
	if (damaged.profile.has_value())
	{
		expect(damaged.profile->stats.played == 0 && !damaged.profile->statsUnreadable.is_null(), "kept as found, and counted again from zero");
	}

	auto foreign = readEdited(p, [](nlohmann::json &j) {
		j["identity"]["previousIds"] = {identityIdText(Identity::generate().oldId())};
	});
	expect(foreign.profile.has_value() && foreign.profile->identity.previousIds().empty(), "a previous ID the keys don't give is left out");
}

static void writeTextFile(std::string const &path, std::string const &text)
{
	expect(saveFile(path.c_str(), text.data(), static_cast<UDWORD>(text.size())), "write " + path);
}

static std::string sta2Text(std::vector<uint8_t> const &secretKey, unsigned wins, unsigned losses, unsigned kills, unsigned score, unsigned played)
{
	return "WZ.STA.v3\n" + std::to_string(wins) + " " + std::to_string(losses) + " " + std::to_string(kills) + " "
		+ std::to_string(score) + " " + std::to_string(played) + "\n" + base64Encode(secretKey) + "\n";
}

static void removeFiles(std::string const &dir)
{
	std::vector<std::string> files;
	WZ_PHYSFS_enumerateFiles(dir.c_str(), [&](const char *file) -> bool {
		files.push_back(dir + "/" + file);
		return true;
	});
	for (auto const &f : files)
	{
		PHYSFS_delete(f.c_str());
	}
}

static void removeProfileFiles()
{
	removeFiles("profiles");
}

static size_t countFiles(std::string const &dir)
{
	size_t count = 0;
	WZ_PHYSFS_enumerateFiles(dir.c_str(), [&](const char *) -> bool {
		++count;
		return true;
	});
	return count;
}

static void setModified(std::string const &path, time_t when)
{
	const std::string real = std::string(PHYSFS_getWriteDir()) + "/" + path;
	struct utimbuf times = {when, when};
	utime(real.c_str(), &times);
}

static void testMissingConfigured()
{
	removeProfileFiles();
	profilesSetConfiguredId("missingmissingmissingmissin");
	profilesStartup(false);
	expect(activeProfile() == nullptr && profilesConfiguredId().empty(), "a configured profile that's gone is forgotten");
}

static void testSta2Import()
{
	PHYSFS_mkdir("multiplay/players");
	std::vector<uint8_t> publicKey(crypto_sign_PUBLICKEYBYTES), secretKey(crypto_sign_SECRETKEYBYTES);
	crypto_sign_keypair(publicKey.data(), secretKey.data());
	writeTextFile("multiplay/players/Bob.sta2", sta2Text(secretKey, 3, 1, 40, 900, 4));
	writeTextFile("multiplay/players/Bobby.sta2", sta2Text(secretKey, 2, 2, 25, 600, 4));
	writeTextFile("multiplay/players/Bob.multiprefs", "{\"players\": {\"max\": 6}}");

	sstrcpy(sPlayer, "Bob");
	profilesSetConfiguredId("");
	profilesStartup(false);
	Profile *imported = activeProfile();
	expect(imported != nullptr, "the .sta2 files are imported");
	if (!imported)
	{
		return;
	}
	expect(imported->identity.oldId() == publicKey, "the Ed25519 key is kept");
	expect(imported->identity.previousIds() == std::vector<IdentityId>{publicKey}, "the old ID is a previous ID");
	expect(imported->identity.continuedOldId() == publicKey, "it continues the old ID");
	expect(imported->id() != publicKey && imported->id().size() == 33, "a new 33-byte ID");
	expect(imported->name == "Bob", "the configured name");
	expect(imported->stats.played == 8 && imported->stats.wins == 5 && imported->stats.losses == 3, "one key's files add up");
	expect(imported->lobbyPrefs.value("players", nlohmann::json::object()).value("max", 0) == 6, "the lobby preferences");
	expect(!imported->confirmed && profileNeedsWelcome(), "the welcome screen shows once");
	expect(profilesConfiguredId() == profileFileName(imported->id()), "the config names it");

	auto own = ownProfileIds();
	expect(std::find(own.begin(), own.end(), imported->id()) != own.end() && std::find(own.begin(), own.end(), publicKey) != own.end(), "your own IDs, old and new");

	// Choose look: a new ML-DSA key, and so a new ID, until the profile is confirmed
	const IdentityId firstId = imported->id();
	const Identity look = imported->identity.withNewKey(IdentityAlgorithm::MlDsa65);
	expect(changeActiveProfileIdentity(look), "a new look before it's confirmed");
	expect(activeProfile()->id() == look.id() && activeProfile()->identity.continuedOldId() == publicKey, "the new ID still continues the old one");
	expect(!PHYSFS_exists(("profiles/" + profileFileName(firstId) + "." PROFILE_FILE_EXTENSION).c_str()), "the file under the old ID is gone");
	expect(PHYSFS_exists(("profiles/" + profileFileName(look.id()) + "." PROFILE_FILE_EXTENSION).c_str()), "the file is under the new ID");
	expect(!changeActiveProfileIdentity(Identity::generate()), "not to an identity without the old key");
	confirmActiveProfile();
	expect(!profileNeedsWelcome(), "confirmed");
	expect(!changeActiveProfileIdentity(activeProfile()->identity.withNewKey(IdentityAlgorithm::MlDsa65)), "the keys are fixed once confirmed");
	const IdentityId chosenId = activeProfile()->id();

	// The next start reads the profile, without importing again
	profilesShutdown();
	profilesStartup(false);
	expect(activeProfile() && activeProfile()->id() == chosenId && activeProfile()->confirmed, "the next start reads the profile");

	// A profile this build can't read still stops a second import of its old ID
	profilesShutdown();
	const std::string path = "profiles/" + profileFileName(chosenId) + "." PROFILE_FILE_EXTENSION;
	std::vector<char> data;
	expect(loadFileToBufferVector(path.c_str(), data, false, false), "read the profile file");
	auto j = nlohmann::json::parse(data.begin(), data.end());
	j["version"] = 99;
	writeTextFile(path, j.dump());
	profilesSetConfiguredId("");
	profilesStartup(false);
	expect(activeProfile() == nullptr, "an old ID is imported once");

	// With no profile naming it, the old ID is imported again (a new ID that continues it)
	profilesShutdown();
	removeProfileFiles();
	profilesSetConfiguredId("");
	profilesStartup(false);
	expect(activeProfile() && activeProfile()->identity.continuedOldId() == publicKey && activeProfile()->id() != chosenId, "a new import makes a new ID");

	// With files for two keys, only one key is imported: the configured name's, or else the newest file's
	profilesShutdown();
	removeProfileFiles();
	std::vector<uint8_t> carolPublic(crypto_sign_PUBLICKEYBYTES), carolSecret(crypto_sign_SECRETKEYBYTES);
	crypto_sign_keypair(carolPublic.data(), carolSecret.data());
	writeTextFile("multiplay/players/Carol.sta2", sta2Text(carolSecret, 1, 0, 5, 100, 1));
	const time_t now = time(nullptr);
	setModified("multiplay/players/Bob.sta2", now - 3000);
	setModified("multiplay/players/Bobby.sta2", now - 2000);
	setModified("multiplay/players/Carol.sta2", now - 1000);
	sstrcpy(sPlayer, "Bobby");
	profilesSetConfiguredId("");
	profilesStartup(false);
	expect(activeProfile() && activeProfile()->identity.oldId() == publicKey && activeProfile()->name == "Bobby", "the configured name's key");
	expect(countFiles("profiles") == 1, "one profile, for one key");
	profilesShutdown();
	removeProfileFiles();
	sstrcpy(sPlayer, "Dave");
	profilesSetConfiguredId("");
	profilesStartup(false);
	expect(activeProfile() && activeProfile()->identity.oldId() == carolPublic && activeProfile()->name == "Carol", "the newest file's key");
	expect(countFiles("profiles") == 1, "the other key stays for later");
	profilesShutdown();
}

int main(int argc, char **argv)
{
	(void)argc;
	if (sodium_init() < 0)
	{
		printf("FAIL libsodium\n");
		return 1;
	}
	char dir[] = "/tmp/wz-profiles-test-XXXXXX";
	if (!mkdtemp(dir) || !PHYSFS_init(argv[0]) || !PHYSFS_setWriteDir(dir) || !PHYSFS_mount(dir, nullptr, 0))
	{
		printf("FAIL PhysicsFS\n");
		return 1;
	}
	testRoundTrip();
	testErrors();
	testMissingConfigured();
	testSta2Import();
	removeFiles("profiles");
	removeFiles("multiplay/players");
	PHYSFS_delete("profiles");
	PHYSFS_delete("multiplay/players");
	PHYSFS_delete("multiplay");
	PHYSFS_deinit();
	std::remove(dir);
	if (failed)
	{
		printf("%d check(s) failed\n", failed);
		return 1;
	}
	printf("All profile checks passed\n");
	return 0;
}
