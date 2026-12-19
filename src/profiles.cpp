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
 *  Player profiles (see profiles.h).
 */

#include "profiles.h"

#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/displayname.h"

#include "configuration.h"
#include "main.h"
#include "multiint.h"

#include <sodium.h>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <ctime>

#define PROFILES_DIR			"profiles"
#define PROFILE_FORMAT			"wz2100-profile"
#define PROFILE_VERSION			1
#define PROFILE_STATS_VERSION	1
#define PROFILE_MAX_SIZE		(1 << 20)
#define PROFILE_MAX_NAMES		20
#define PROFILE_FILE_NAME_CHARS	26

using ordered_json = nlohmann::ordered_json;

static optional<Profile> active;
static std::string configuredId;
static bool statsUnreadableNotice = false;
static ProfileReadError configuredUnreadable = ProfileReadError::None;

static int64_t nowSeconds()
{
	return static_cast<int64_t>(std::time(nullptr));
}

void Profile::useName(std::string const &newName, int64_t now)
{
	if (newName == name)
	{
		return;
	}
	nameHistory.erase(std::remove_if(nameHistory.begin(), nameHistory.end(), [&](ProfileNameUse const &u) {
		return u.name == newName;
	}), nameHistory.end());
	if (!name.empty())
	{
		nameHistory.insert(nameHistory.begin(), ProfileNameUse{name, nameSince ? nameSince : now, now});
	}
	if (nameHistory.size() > PROFILE_MAX_NAMES)
	{
		nameHistory.resize(PROFILE_MAX_NAMES);
	}
	name = newName;
	nameSince = now;
}

std::string profileFileName(IdentityId const &id)
{
	static const char alphabet[] = "abcdefghijklmnopqrstuvwxyz234567";
	std::string out;
	uint32_t acc = 0;
	int bits = 0;
	for (uint8_t b : id)
	{
		acc = (acc << 8) | b;
		bits += 8;
		while (bits >= 5)
		{
			bits -= 5;
			out += alphabet[(acc >> bits) & 31];
		}
	}
	if (bits > 0)
	{
		out += alphabet[(acc << (5 - bits)) & 31];
	}
	out.resize(std::min<size_t>(out.size(), PROFILE_FILE_NAME_CHARS));
	return out;
}

static std::string profilePath(IdentityId const &id)
{
	return std::string(PROFILES_DIR "/") + profileFileName(id) + "." PROFILE_FILE_EXTENSION;
}

// ---- sealed stats ---------------------------------------------------------------------------------

static_assert(sizeof(ProfileStatsKey) == crypto_aead_xchacha20poly1305_ietf_KEYBYTES, "stats key size");

static std::vector<unsigned char> statsAssociatedData(IdentityId const &id)
{
	std::vector<unsigned char> ad = id;
	ad.push_back(PROFILE_STATS_VERSION);
	return ad;
}

static ordered_json sealStats(Profile const &profile)
{
	ordered_json plain = ordered_json::object();
	plain["played"] = profile.stats.played;
	plain["wins"] = profile.stats.wins;
	plain["losses"] = profile.stats.losses;
	plain["kills"] = profile.stats.kills;
	plain["score"] = profile.stats.score;
	std::string text = plain.dump();

	std::vector<unsigned char> nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
	randombytes_buf(nonce.data(), nonce.size());
	std::vector<unsigned char> box(text.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
	unsigned long long boxLen = 0;
	auto ad = statsAssociatedData(profile.id());
	crypto_aead_xchacha20poly1305_ietf_encrypt(box.data(), &boxLen, reinterpret_cast<const unsigned char *>(text.data()), text.size(),
		ad.data(), ad.size(), nullptr, nonce.data(), profile.statsKey.data());
	box.resize(static_cast<size_t>(boxLen));

	ordered_json sealed = ordered_json::object();
	sealed["v"] = PROFILE_STATS_VERSION;
	sealed["nonce"] = base64Encode(nonce);
	sealed["box"] = base64Encode(box);
	return sealed;
}

static optional<ProfileStats> openStats(Profile const &profile, nlohmann::json const &sealed)
{
	if (!sealed.is_object() || sealed.value("v", 0) != PROFILE_STATS_VERSION
		|| !sealed.contains("nonce") || !sealed["nonce"].is_string() || !sealed.contains("box") || !sealed["box"].is_string())
	{
		return nullopt;
	}
	auto nonce = base64Decode(sealed["nonce"].get<std::string>());
	auto box = base64Decode(sealed["box"].get<std::string>());
	if (nonce.size() != crypto_aead_xchacha20poly1305_ietf_NPUBBYTES || box.size() < crypto_aead_xchacha20poly1305_ietf_ABYTES)
	{
		return nullopt;
	}
	std::vector<unsigned char> text(box.size());
	unsigned long long textLen = 0;
	auto ad = statsAssociatedData(profile.id());
	if (crypto_aead_xchacha20poly1305_ietf_decrypt(text.data(), &textLen, nullptr, box.data(), box.size(),
		ad.data(), ad.size(), nonce.data(), profile.statsKey.data()) != 0)
	{
		return nullopt;
	}
	try {
		auto plain = nlohmann::json::parse(text.begin(), text.begin() + static_cast<ptrdiff_t>(textLen));
		ProfileStats stats;
		stats.played = plain.at("played").get<uint32_t>();
		stats.wins = plain.at("wins").get<uint32_t>();
		stats.losses = plain.at("losses").get<uint32_t>();
		stats.kills = plain.at("kills").get<uint32_t>();
		stats.score = plain.at("score").get<uint32_t>();
		return stats;
	}
	catch (std::exception const &) {
		return nullopt;
	}
}

// ---- the file -------------------------------------------------------------------------------------

static const char *const profileKnownFields[] = {
	"_warning", "format", "version", "identity", "name", "nameSince", "nameHistory", "stats", "statsUnreadable", "lobbyPrefs"
};

void profileWipe(std::string &text)
{
	sodium_memzero(&text[0], text.size());
	text.clear();
}

void profileWipe(std::vector<char> &data)
{
	sodium_memzero(data.data(), data.size());
	data.clear();
}

/// Overwrites the seeds and stats key in a profile file's JSON
template <typename Json>
static void wipeProfileJson(Json &j)
{
	if (!j.is_object() || !j.contains("identity") || !j["identity"].is_object())
	{
		return;
	}
	auto &identity = j["identity"];
	if (identity.contains("keys") && identity["keys"].is_array())
	{
		for (auto &key : identity["keys"])
		{
			if (key.is_object() && key.contains("seed") && key["seed"].is_string())
			{
				profileWipe(key["seed"].template get_ref<std::string &>());
			}
		}
	}
	if (identity.contains("statsKey") && identity["statsKey"].is_string())
	{
		profileWipe(identity["statsKey"].template get_ref<std::string &>());
	}
}

std::string profileToText(Profile const &profile)
{
	ordered_json j = ordered_json::object();
	j["_warning"] = "DO NOT SHARE THIS FILE. It holds your private keys: anyone who has it can play as you.";
	j["format"] = PROFILE_FORMAT;
	j["version"] = PROFILE_VERSION;
	ordered_json identity = ordered_json::object();
	identity["id"] = profile.identity.idText();
	identity["created"] = profile.created;
	ordered_json keys = ordered_json::array();
	for (auto const &key : profile.identity.publicKeys())
	{
		auto seed = profile.identity.seed(key.algorithm);
		ASSERT(seed.has_value(), "No seed for %s", identityAlgorithmName(key.algorithm));
		std::vector<uint8_t> seedBytes = seed.has_value() ? std::vector<uint8_t>(seed->begin(), seed->end()) : std::vector<uint8_t>();
		if (seed.has_value())
		{
			sodium_memzero(seed->data(), seed->size());
		}
		ordered_json entry = ordered_json::object();
		entry["alg"] = identityAlgorithmName(key.algorithm);
		entry["seed"] = base64Encode(seedBytes);
		entry["public"] = base64Encode(key.bytes);
		keys.push_back(std::move(entry));
		sodium_memzero(seedBytes.data(), seedBytes.size());
	}
	identity["keys"] = std::move(keys);
	ordered_json previousIds = ordered_json::array();
	for (auto const &previousId : profile.identity.previousIds())
	{
		previousIds.push_back(identityIdText(previousId));
	}
	identity["previousIds"] = std::move(previousIds);
	identity["statsKey"] = base64Encode(std::vector<uint8_t>(profile.statsKey.begin(), profile.statsKey.end()));
	identity["confirmed"] = profile.confirmed;
	j["identity"] = std::move(identity);
	j["name"] = profile.name;
	j["nameSince"] = profile.nameSince;
	ordered_json history = ordered_json::array();
	for (auto const &u : profile.nameHistory)
	{
		history.push_back({ {"name", u.name}, {"firstUsed", u.firstUsed}, {"lastUsed", u.lastUsed} });
	}
	j["nameHistory"] = std::move(history);
	j["stats"] = sealStats(profile);
	if (!profile.statsUnreadable.is_null())
	{
		j["statsUnreadable"] = ordered_json::parse(profile.statsUnreadable.dump());
	}
	j["lobbyPrefs"] = ordered_json::parse(profile.lobbyPrefs.dump());
	for (auto const &field : profile.otherFields.items())
	{
		j[field.key()] = ordered_json::parse(field.value().dump());
	}
	std::string dumped = j.dump(4);
	wipeProfileJson(j);
	std::string text;
	text.reserve(dumped.size() + 1);
	text.append(dumped).push_back('\n');
	profileWipe(dumped);
	return text;
}

/// The identity in a profile file's "identity" object, with its keys checked against their seeds and the ID
static optional<Identity> profileIdentityFromJSON(nlohmann::json const &identity, ProfileReadError &error)
{
	std::vector<std::pair<IdentityAlgorithm, Identity::Seed>> seeds;
	struct SeedsWipe
	{
		std::vector<std::pair<IdentityAlgorithm, Identity::Seed>> &seeds;
		~SeedsWipe()
		{
			for (auto &seed : seeds)
			{
				sodium_memzero(seed.second.data(), seed.second.size());
			}
		}
	} seedsWipe{seeds};   // (on every return, and on a throw)
	seeds.reserve(identity.at("keys").size());
	std::vector<std::string> publicKeys;
	for (auto const &key : identity.at("keys"))
	{
		auto algorithm = identityAlgorithmFromName(key.at("alg").get<std::string>());
		if (!algorithm.has_value())
		{
			error = ProfileReadError::NoUsableKey;
			return nullopt;
		}
		auto seedBytes = base64Decode(key.at("seed").get_ref<std::string const &>());
		Identity::Seed seed;
		const bool validSeed = seedBytes.size() == seed.size();
		if (validSeed)
		{
			std::copy(seedBytes.begin(), seedBytes.end(), seed.begin());
		}
		sodium_memzero(seedBytes.data(), seedBytes.size());
		if (!validSeed)
		{
			error = ProfileReadError::BadKey;
			return nullopt;
		}
		seeds.emplace_back(algorithm.value(), seed);
		sodium_memzero(seed.data(), seed.size());
		publicKeys.push_back(key.at("public").get<std::string>());
	}
	auto result = Identity::fromSeeds(seeds);
	if (!result.has_value() || result->idText() != identity.at("id").get<std::string>())
	{
		error = ProfileReadError::BadKey;
		return nullopt;
	}
	for (size_t i = 0; i < publicKeys.size(); ++i)
	{
		if (base64Encode(result->publicKeys()[i].bytes) != publicKeys[i])
		{
			error = ProfileReadError::BadKey;
			return nullopt;
		}
	}
	std::vector<IdentityId> previousIds;
	if (identity.contains("previousIds") && identity["previousIds"].is_array())
	{
		for (auto const &text : identity["previousIds"])
		{
			auto previousId = text.is_string() ? identityIdFromText(text.get<std::string>()) : nullopt;
			if (previousId.has_value() && identityCanContinue(result.value(), previousId.value()))
			{
				previousIds.push_back(std::move(previousId.value()));
			}
			else
			{
				debug(LOG_WARNING, "Leaving out a previous ID the profile's keys don't give");
			}
		}
	}
	result->setPreviousIds(std::move(previousIds));
	return result;
}

ProfileReadResult profileFromText(std::string const &text)
{
	ProfileReadResult result;
	nlohmann::json j;
	struct WipeOnReturn
	{
		nlohmann::json &j;
		~WipeOnReturn() { wipeProfileJson(j); }
	} wipeOnReturn{j};
	try {
		j = nlohmann::json::parse(text);
	}
	catch (std::exception const &) {
		result.error = ProfileReadError::NotJSON;
		return result;
	}
	if (!j.is_object())
	{
		result.error = ProfileReadError::NotJSON;
		return result;
	}
	if (!j.contains("format") || !j["format"].is_string() || j["format"].get<std::string>() != PROFILE_FORMAT
		|| !j.contains("version") || !j["version"].is_number_integer())
	{
		result.error = ProfileReadError::NotAProfile;
		return result;
	}
	if (j["version"].get<int64_t>() > PROFILE_VERSION)
	{
		result.error = ProfileReadError::NewerVersion;
		return result;
	}
	try {
		Profile p;
		auto const &identity = j.at("identity");
		ProfileReadError keyError = ProfileReadError::None;
		auto keys = profileIdentityFromJSON(identity, keyError);
		if (!keys.has_value())
		{
			result.error = keyError;
			return result;
		}
		p.identity = std::move(keys.value());
		p.created = identity.value("created", int64_t(0));
		p.confirmed = identity.value("confirmed", false);
		auto statsKey = identity.contains("statsKey") && identity["statsKey"].is_string()
			? base64Decode(identity["statsKey"].get<std::string>()) : std::vector<uint8_t>();
		const bool hasStatsKey = statsKey.size() == p.statsKey.size();
		if (hasStatsKey)
		{
			std::copy(statsKey.begin(), statsKey.end(), p.statsKey.begin());
		}
		else
		{
			randombytes_buf(p.statsKey.data(), p.statsKey.size());
		}
		p.name = sanitizePlayerName(j.value("name", std::string()));
		p.nameSince = j.value("nameSince", int64_t(0));
		if (j.contains("nameHistory") && j["nameHistory"].is_array())
		{
			for (auto const &u : j["nameHistory"])
			{
				if (!u.is_object() || !u.contains("name") || !u["name"].is_string())
				{
					continue;
				}
				const std::string name = sanitizePlayerName(u["name"].get<std::string>());
				const bool seen = name == p.name || std::any_of(p.nameHistory.begin(), p.nameHistory.end(), [&name](ProfileNameUse const &use) {
					return use.name == name;
				});
				if (!name.empty() && !seen)
				{
					p.nameHistory.push_back(ProfileNameUse{name, u.value("firstUsed", int64_t(0)), u.value("lastUsed", int64_t(0))});
				}
			}
		}
		if (j.contains("statsUnreadable"))
		{
			p.statsUnreadable = j["statsUnreadable"];
		}
		if (j.contains("stats"))
		{
			auto stats = hasStatsKey ? openStats(p, j["stats"]) : nullopt;
			if (stats.has_value())
			{
				p.stats = stats.value();
			}
			else
			{
				// keep what was there, and count again from zero
				result.statsUnreadable = true;
				p.statsUnreadable = j["stats"];
			}
		}
		if (j.contains("lobbyPrefs") && j["lobbyPrefs"].is_object())
		{
			p.lobbyPrefs = j["lobbyPrefs"];
		}
		for (auto const &field : j.items())
		{
			if (std::none_of(std::begin(profileKnownFields), std::end(profileKnownFields), [&](char const *known) { return field.key() == known; }))
			{
				p.otherFields[field.key()] = field.value();
			}
		}
		result.profile = std::move(p);
	}
	catch (std::exception const &) {
		result.error = ProfileReadError::NotAProfile;
		result.profile.reset();
	}
	return result;
}

/// A whole copy of a profile, written before the profile itself and deleted after it
static std::string pendingPath(std::string const &path)
{
	return path + ".new";
}

static bool writeProfile(Profile const &profile)
{
	std::string text = profileToText(profile);
	std::string path = profilePath(profile.id());
	// (the profile holds the only copy of its private keys, so it's never only partly written)
	const std::string pending = pendingPath(path);
	const bool saved = saveFile(pending.c_str(), text.data(), static_cast<UDWORD>(text.size()))
		&& saveFile(path.c_str(), text.data(), static_cast<UDWORD>(text.size()));
	profileWipe(text);
	if (!saved)
	{
		return false;
	}
	PHYSFS_delete(pending.c_str());
	return true;
}

static ProfileReadResult readOneProfileFile(std::string const &path)
{
	ProfileReadResult result;
	PHYSFS_Stat metaData;
	if (PHYSFS_stat(path.c_str(), &metaData) == 0 || metaData.filesize < 0
		|| static_cast<uint64_t>(metaData.filesize) > PROFILE_MAX_SIZE)
	{
		result.error = ProfileReadError::NotJSON;
		return result;
	}
	std::vector<char> data;
	if (!loadFileToBufferVector(path.c_str(), data, false, false))
	{
		result.error = ProfileReadError::NotJSON;
		return result;
	}
	std::string text(data.begin(), data.end());
	profileWipe(data);
	result = profileFromText(text);
	profileWipe(text);
	return result;
}

static ProfileReadResult readProfileFile(std::string const &path)
{
	ProfileReadResult result = readOneProfileFile(path);
	if (!result.profile.has_value() && PHYSFS_exists(pendingPath(path).c_str()))
	{
		// (cut short while it was written over)
		ProfileReadResult pending = readOneProfileFile(pendingPath(path));
		if (pending.profile.has_value())
		{
			return pending;
		}
	}
	return result;
}

// ---- the .sta2 import -----------------------------------------------------------------------------

struct Sta2File
{
	std::string name;
	int64_t modified = 0;
	ProfileStats stats;
	std::string privateKeyText;
};

static optional<Sta2File> readSta2(std::string const &name)
{
	std::string path = std::string(MultiPlayersPath) + name + ".sta2";
	std::vector<char> data;
	if (!loadFileToBufferVector(path.c_str(), data, false, true))
	{
		return nullopt;
	}
	Sta2File f;
	f.name = name;
	char key[1001] = {};
	const int read = sscanf(data.data(), "WZ.STA.v3\n%u %u %u %u %u\n%1000[A-Za-z0-9+/=]",
		&f.stats.wins, &f.stats.losses, &f.stats.kills, &f.stats.score, &f.stats.played, key);
	profileWipe(data);
	if (read != 6)
	{
		sodium_memzero(key, sizeof(key));
		return nullopt;
	}
	f.privateKeyText = key;
	sodium_memzero(key, sizeof(key));
	PHYSFS_Stat st = {};
	if (PHYSFS_stat(path.c_str(), &st) != 0 && st.modtime > 0)
	{
		f.modified = st.modtime;
	}
	return f;
}

static optional<nlohmann::json> readMultiprefs(std::string const &name)
{
	std::string path = std::string(MultiPlayersPath) + name + ".multiprefs";
	std::vector<char> data;
	if (!PHYSFS_exists(path.c_str()) || !loadFileToBufferVector(path.c_str(), data, false, false))
	{
		return nullopt;
	}
	try {
		auto j = nlohmann::json::parse(data.begin(), data.end());
		if (j.is_object())
		{
			return j;
		}
	}
	catch (std::exception const &) { }
	return nullopt;
}

/// The identity of a .sta2 file's Ed25519 key (libsodium's 64 bytes: the seed, then the public key), with a new
/// ML-DSA-65 key. It continues the old ID.
static optional<Identity> sta2Identity(std::string const &privateKeyText)
{
	auto secret = base64Decode(privateKeyText);
	if (secret.size() != 64)
	{
		sodium_memzero(secret.data(), secret.size());
		return nullopt;
	}
	Identity::Seed ed25519Seed, mlDsaSeed;
	std::copy(secret.begin(), secret.begin() + 32, ed25519Seed.begin());
	const IdentityId oldId(secret.begin() + 32, secret.end());
	sodium_memzero(secret.data(), secret.size());
	randombytes_buf(mlDsaSeed.data(), mlDsaSeed.size());
	auto identity = Identity::fromSeeds({{IdentityAlgorithm::Ed25519, ed25519Seed}, {IdentityAlgorithm::MlDsa65, mlDsaSeed}});
	sodium_memzero(ed25519Seed.data(), ed25519Seed.size());
	sodium_memzero(mlDsaSeed.data(), mlDsaSeed.size());
	if (!identity.has_value() || identity->oldId() != oldId || !identity->setPreviousIds({oldId}))
	{
		return nullopt;
	}
	return identity;
}

/// The ID and previous IDs every profile file names, read without checking its keys
static std::vector<IdentityId> profileFilesIds()
{
	std::vector<IdentityId> ids;
	const std::string ext = "." PROFILE_FILE_EXTENSION;
	WZ_PHYSFS_enumerateFiles(PROFILES_DIR, [&](const char *file) -> bool {
		std::string f = file;
		if (f.size() <= ext.size() || f.compare(f.size() - ext.size(), ext.size(), ext) != 0)
		{
			return true;
		}
		std::string path = std::string(PROFILES_DIR "/") + f;
		std::vector<char> data;
		PHYSFS_Stat st = {};
		if (PHYSFS_stat(path.c_str(), &st) == 0 || st.filesize < 0 || static_cast<uint64_t>(st.filesize) > PROFILE_MAX_SIZE
			|| !loadFileToBufferVector(path.c_str(), data, false, false))
		{
			profileWipe(data);
			return true;
		}
		nlohmann::json j;
		try {
			j = nlohmann::json::parse(data.begin(), data.end());
			auto fileId = identityIdFromText(j.at("identity").at("id").get<std::string>());
			if (fileId.has_value())
			{
				ids.push_back(std::move(fileId.value()));
			}
			for (auto const &text : j.at("identity").at("previousIds"))
			{
				auto id = identityIdFromText(text.get<std::string>());
				if (id.has_value())
				{
					ids.push_back(std::move(id.value()));
				}
			}
		}
		catch (std::exception const &) { }
		wipeProfileJson(j);
		profileWipe(data);
		return true;
	});
	return ids;
}

/// Makes a profile for one key in the .sta2 files: the key of \p configuredName's file, or else of the newest file.
/// The other keys stay in their files.
static optional<Profile> importSta2(std::string const &configuredName)
{
	std::vector<Sta2File> files;
	WZ_PHYSFS_enumerateFiles(MultiPlayersPath, [&](const char *file) -> bool {
		std::string f = file;
		const std::string ext = ".sta2";
		if (f.size() > ext.size() && f.compare(f.size() - ext.size(), ext.size(), ext) == 0)
		{
			auto sta = readSta2(f.substr(0, f.size() - ext.size()));
			if (sta.has_value())
			{
				files.push_back(std::move(sta.value()));
			}
		}
		return true;
	});
	// the files of one key (each game was counted in exactly one of them, so the stats add up), newest first
	std::vector<std::pair<std::string, std::vector<Sta2File>>> byKey;
	for (auto &f : files)
	{
		auto group = std::find_if(byKey.begin(), byKey.end(), [&](std::pair<std::string, std::vector<Sta2File>> const &g) { return g.first == f.privateKeyText; });
		if (group == byKey.end())
		{
			byKey.emplace_back(f.privateKeyText, std::vector<Sta2File>());
			group = byKey.end() - 1;
		}
		profileWipe(f.privateKeyText);
		group->second.push_back(std::move(f));
	}
	for (auto &entry : byKey)
	{
		std::sort(entry.second.begin(), entry.second.end(), [](Sta2File const &a, Sta2File const &b) { return a.modified > b.modified; });
	}
	auto hasConfigured = [&](std::vector<Sta2File> const &group) {
		return std::any_of(group.begin(), group.end(), [&](Sta2File const &f) { return f.name == configuredName; });
	};
	std::stable_sort(byKey.begin(), byKey.end(), [&](std::pair<std::string, std::vector<Sta2File>> const &a, std::pair<std::string, std::vector<Sta2File>> const &b) {
		if (hasConfigured(a.second) != hasConfigured(b.second))
		{
			return hasConfigured(a.second);
		}
		return a.second.front().modified > b.second.front().modified;
	});
	optional<Profile> imported;
	for (auto &entry : byKey)
	{
		auto identity = sta2Identity(entry.first);
		if (!identity.has_value())
		{
			continue;
		}
		auto const &group = entry.second;
		auto current = std::find_if(group.begin(), group.end(), [&](Sta2File const &f) { return f.name == configuredName; });
		if (current == group.end())
		{
			current = group.begin();
		}
		Profile p = makeNewProfile(std::move(identity.value()), current->name);
		p.nameSince = current->modified;
		for (auto const &f : group)
		{
			p.stats.played += f.stats.played;
			p.stats.wins += f.stats.wins;
			p.stats.losses += f.stats.losses;
			p.stats.kills += f.stats.kills;
			p.stats.score += f.stats.score;
			if (f.name != p.name)
			{
				p.nameHistory.push_back(ProfileNameUse{f.name, f.modified, f.modified});
			}
		}
		if (p.nameHistory.size() > PROFILE_MAX_NAMES)
		{
			p.nameHistory.resize(PROFILE_MAX_NAMES);
		}
		auto prefs = readMultiprefs(p.name);
		if (prefs.has_value())
		{
			p.lobbyPrefs = prefs.value();
		}
		if (!writeProfile(p))
		{
			debug(LOG_ERROR, "Couldn't write the profile for %s", p.name.c_str());
			break;
		}
		debug(LOG_INFO, "Imported %zu .sta2 files for %s%s", group.size(), p.name.c_str(),
			byKey.size() > 1 ? " (the files of other keys stay for later)" : "");
		imported = std::move(p);
		break;
	}
	for (auto &entry : byKey)
	{
		profileWipe(entry.first);
	}
	return imported;
}

// ---- the active profile ---------------------------------------------------------------------------

std::string profilesConfiguredId()
{
	return configuredId;
}

void profilesSetConfiguredId(std::string const &id)
{
	configuredId = id;
}

static void activate(Profile profile, bool statsUnreadable)
{
	configuredId = profileFileName(profile.id());
	if (!profile.name.empty())
	{
		sstrcpy(sPlayer, profile.name.c_str());
	}
	statsUnreadableNotice = statsUnreadable;
	configuredUnreadable = ProfileReadError::None;
	active = std::move(profile);
}

static char const *profileReadErrorText(ProfileReadError error)
{
	switch (error)
	{
	case ProfileReadError::None: return "no error";
	case ProfileReadError::NotJSON: return "not JSON, or not readable";
	case ProfileReadError::NotAProfile: return "not a profile file";
	case ProfileReadError::NewerVersion: return "saved by a newer version";
	case ProfileReadError::NoUsableKey: return "a key uses an algorithm this build doesn't know";
	case ProfileReadError::BadKey: return "a key is missing or invalid, or the keys don't give the ID";
	}
	return "unknown error";
}

/// Gives the profiles folder to this user alone (owner only, on POSIX systems)
static void restrictProfilesDir()
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
	const char *writeDir = PHYSFS_getWriteDir();
	if (!writeDir)
	{
		return;
	}
	// (the write dir and a constant, never a path read from anywhere)
	const std::string path = std::string(writeDir) + "/" PROFILES_DIR;
	const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
	{
		debug(LOG_WARNING, "Couldn't open the profiles folder to restrict it: %s", strerror(errno));
		return;
	}
	struct stat info;
	if (fstat(fd, &info) == 0 && info.st_uid == geteuid() && (info.st_mode & 077) != 0 && fchmod(fd, 0700) != 0)
	{
		debug(LOG_WARNING, "Couldn't restrict the profiles folder: %s", strerror(errno));
	}
	close(fd);
#endif
}

bool profilesStartup(bool unattended)
{
	active.reset();
	configuredUnreadable = ProfileReadError::None;
	PHYSFS_mkdir(PROFILES_DIR);
	restrictProfilesDir();
	if (!configuredId.empty())
	{
		const std::string path = std::string(PROFILES_DIR "/") + configuredId + "." PROFILE_FILE_EXTENSION;
		if (PHYSFS_exists(path.c_str()) || PHYSFS_exists(pendingPath(path).c_str()))
		{
			auto result = readProfileFile(path);
			if (result.profile.has_value() && profileFileName(result.profile->id()) == configuredId)
			{
				bool unreadable = result.statsUnreadable;
				if (unreadable)
				{
					debug(LOG_WARNING, "The profile's stats didn't open, so counting starts again from zero");
					writeProfile(result.profile.value());
				}
				activate(std::move(result.profile.value()), unreadable);
				return true;
			}
			// the file is left as it is, for a version that can read it
			configuredUnreadable = (result.profile.has_value() || result.error == ProfileReadError::None) ? ProfileReadError::BadKey : result.error;
			debug(LOG_ERROR, "The configured profile %s can't be read: %s", path.c_str(), profileReadErrorText(configuredUnreadable));
			return !unattended;
		}
		debug(LOG_ERROR, "The configured profile %s is missing, so the newest readable profile is used", path.c_str());
		// (forgotten, so that with no profile to use the next start doesn't warn again)
		configuredId.clear();
	}
	// the newest readable profile file wins, and the .sta2 files are only read when there are no profile files at all
	optional<Profile> newest;
	int64_t newestModified = -1;
	bool anyProfileFile = false;
	WZ_PHYSFS_enumerateFiles(PROFILES_DIR, [&](const char *file) -> bool {
		std::string f = file;
		const std::string ext = "." PROFILE_FILE_EXTENSION;
		if (f.size() <= ext.size() || f.compare(f.size() - ext.size(), ext.size(), ext) != 0)
		{
			return true;
		}
		anyProfileFile = true;
		std::string path = std::string(PROFILES_DIR "/") + f;
		PHYSFS_Stat st = {};
		int64_t modified = (PHYSFS_stat(path.c_str(), &st) != 0) ? st.modtime : 0;
		if (modified > newestModified)
		{
			auto result = readProfileFile(path);
			if (result.profile.has_value())
			{
				newest = std::move(result.profile);
				newestModified = modified;
			}
		}
		return true;
	});
	if (newest.has_value())
	{
		activate(std::move(newest.value()), false);
		return true;
	}
	if (!anyProfileFile)
	{
		auto imported = importSta2(sPlayer);
		if (imported.has_value())
		{
			activate(std::move(imported.value()), false);
			return true;
		}
	}
	if (unattended)
	{
		Profile p = makeNewProfile(Identity::generate(), sPlayer);
		if (!writeProfile(p))
		{
			debug(LOG_ERROR, "A new profile couldn't be saved in %s", PROFILES_DIR);
			return false;
		}
		activate(std::move(p), false);
	}
	return true;
}

ProfileReadError profileConfiguredUnreadable()
{
	return configuredUnreadable;
}

void profilesShutdown()
{
	if (active.has_value())
	{
		writeProfile(active.value());
	}
	active.reset();
}

std::vector<IdentityId> ownProfileIds()
{
	std::vector<IdentityId> ids;
	auto add = [&ids](IdentityId const &id) {
		if (!id.empty() && std::find(ids.begin(), ids.end(), id) == ids.end())
		{
			ids.push_back(id);
		}
	};
	if (active.has_value())
	{
		add(active->id());
		for (auto const &previous : active->identity.previousIds())
		{
			add(previous);
		}
	}
	for (auto const &id : profileFilesIds())
	{
		add(id);
	}
	return ids;
}

Profile *activeProfile()
{
	return active.has_value() ? &active.value() : nullptr;
}

bool saveActiveProfile()
{
	return active.has_value() && writeProfile(active.value());
}

bool setActiveProfile(Profile profile)
{
	if (profile.identity.empty() || !profile.identity.hasPrivate() || !writeProfile(profile))
	{
		return false;
	}
	activate(std::move(profile), false);
	saveConfig();
	return true;
}

bool changeActiveProfileIdentity(Identity identity)
{
	if (!active.has_value() || active->confirmed || identity.empty() || !identity.hasPrivate()
		|| !identity.setPreviousIds(active->identity.previousIds()))
	{
		return false;
	}
	Profile profile = active.value();
	const std::string oldPath = profilePath(profile.id());
	profile.identity = std::move(identity);
	if (!writeProfile(profile))
	{
		return false;
	}
	const bool moved = profilePath(profile.id()) != oldPath;
	activate(std::move(profile), false);
	if (saveConfig() && moved)
	{
		PHYSFS_delete(oldPath.c_str());
	}
	return true;
}

void confirmActiveProfile()
{
	if (active.has_value() && !active->confirmed)
	{
		active->confirmed = true;
		writeProfile(active.value());
	}
}

bool profileNeedsWelcome()
{
	return active.has_value() && !active->confirmed;
}

bool takeProfileStatsUnreadableNotice()
{
	bool notice = statsUnreadableNotice;
	statsUnreadableNotice = false;
	return notice;
}

Profile makeNewProfile(Identity identity, std::string const &name)
{
	Profile p;
	p.identity = std::move(identity);
	p.created = nowSeconds();
	randombytes_buf(p.statsKey.data(), p.statsKey.size());
	p.name = sanitizePlayerName(name);
	p.nameSince = p.created;
	return p;
}

std::string profileBackupFileName(Profile const &profile)
{
	// the name goes into a file name, so leave out what file systems refuse
	std::string safe;
	for (char c : profile.name)
	{
		safe += (strchr("<>:\"/\\|?*", c) || static_cast<unsigned char>(c) < 0x20) ? '_' : c;
	}
	if (safe.empty())
	{
		safe = "Profile";
	}
	return safe + " (private, don't share)." PROFILE_FILE_EXTENSION;
}
