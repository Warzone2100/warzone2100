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
 *  Player profiles: one .wz2100profile file per identity in profiles/.
 *
 *  A profile holds the identity's seeds, the IDs it carries on from, the current and earlier names, the stats
 *  (sealed with the profile's own random key) and the lobby preferences. One profile is active per computer, and
 *  the config records which.
 */

#ifndef __INCLUDED_SRC_PROFILES_H__
#define __INCLUDED_SRC_PROFILES_H__

#include "lib/framework/identity.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

#define PROFILE_FILE_EXTENSION	"wz2100profile"

struct ProfileStats
{
	uint32_t played = 0;
	uint32_t wins = 0;
	uint32_t losses = 0;
	uint32_t kills = 0;
	uint32_t score = 0;
};

struct ProfileNameUse
{
	std::string name;
	int64_t firstUsed = 0;   ///< unix seconds
	int64_t lastUsed = 0;
};

typedef std::array<uint8_t, 32> ProfileStatsKey;

struct Profile
{
	Identity identity;                    ///< always holds the private keys
	int64_t created = 0;
	bool confirmed = false;               ///< the player chose this mark, or hosted or joined with it
	ProfileStatsKey statsKey = {};
	std::string name;
	int64_t nameSince = 0;
	std::vector<ProfileNameUse> nameHistory;   ///< newest first, never including \c name
	ProfileStats stats;
	nlohmann::json statsUnreadable;       ///< sealed stats that wouldn't open, kept as found (null when none)
	nlohmann::json lobbyPrefs = nlohmann::json::object();
	nlohmann::json otherFields = nlohmann::json::object();   ///< top-level fields this build doesn't know, kept as found

	IdentityId const &id() const { return identity.id(); }
	/// Makes \p newName current, moving the current name into the history.
	void useName(std::string const &newName, int64_t now);
};

/// The profile's file name without the extension: the first 26 characters of the lowercase base32 ID (130 bits).
std::string profileFileName(IdentityId const &id);

/// The profile file's contents. The stats are sealed with a fresh nonce each time.
std::string profileToText(Profile const &profile);

/// Overwrites and empties \p text, which may hold a profile's private keys
void profileWipe(std::string &text);
void profileWipe(std::vector<char> &data);

enum class ProfileReadError
{
	None,
	NotJSON,        ///< not a JSON object at all
	NotAProfile,    ///< JSON, but not a profile file
	NewerVersion,
	NoUsableKey,    ///< a key uses an algorithm this build doesn't know
	BadKey,         ///< a key is missing or invalid, or the keys don't give the ID
};
struct ProfileReadResult
{
	optional<Profile> profile;
	ProfileReadError error = ProfileReadError::None;
	bool statsUnreadable = false;  ///< the stats didn't open, and were moved to statsUnreadable
};
ProfileReadResult profileFromText(std::string const &text);

/// Finds or makes the active profile at startup, after the config is read. Never shows anything.
/// A configured profile that can't be read is left as it is, and no profile is active until the setup makes one, or
/// when \p unattended it returns false. A configured profile that is missing gives way to the newest readable one.
/// With no profile file at all it imports the .sta2 files of one key. When \p unattended and there's still no
/// profile, it makes a new identity, and returns false if it can't save it.
bool profilesStartup(bool unattended);
/// Why the configured profile couldn't be read at startup, until a profile is active (None otherwise).
ProfileReadError profileConfiguredUnreadable();
void profilesShutdown();

/// The config's record of the active profile (its file name without the extension, or empty).
std::string profilesConfiguredId();
void profilesSetConfiguredId(std::string const &id);

/// The active profile, or null before the player has one.
Profile *activeProfile();
/// The IDs of the active profile and of every profile file, and the IDs they carry on from.
std::vector<IdentityId> ownProfileIds();
bool saveActiveProfile();
/// Makes \p profile active and writes it to disk. Replaces a profile file with the same ID.
bool setActiveProfile(Profile profile);
/// Gives the active profile \p identity, which must keep every key the profile's previous IDs need.
/// The file is written under the new ID and the old one is deleted. Only while the profile isn't confirmed.
bool changeActiveProfileIdentity(Identity identity);
/// Marks the active profile confirmed, which fixes its keys.
void confirmActiveProfile();

/// The profile hasn't been confirmed, so the next UI that shows offers its marks.
bool profileNeedsWelcome();
/// The stats of the active profile didn't open when it was loaded. The notice shows once.
bool takeProfileStatsUnreadableNotice();

/// A new profile for \p identity, with a new stats key. Nothing is saved until setActiveProfile().
Profile makeNewProfile(Identity identity, std::string const &name);

/// The file name a backup is offered under: "<name> (private, don't share).wz2100profile".
std::string profileBackupFileName(Profile const &profile);

#endif // __INCLUDED_SRC_PROFILES_H__
