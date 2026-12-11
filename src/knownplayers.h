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
 *  The players this computer has met (knownplayers2.db): their names, saved marks, options and a log of games.
 *
 *  Everything here is local and never sent. Identities are IDs (or old IDs, for rows imported from knownPlayers.db).
 *  Only identities whose room key this client completed a handshake with, or that a host revealed after a blind game,
 *  are recorded.
 */

#ifndef __INCLUDED_SRC_KNOWNPLAYERS_H__
#define __INCLUDED_SRC_KNOWNPLAYERS_H__

#include "lib/framework/crc.h"
#include "lib/framework/identity.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

/// Opens knownplayers2.db, importing knownPlayers.db the first time.
void initKnownPlayers();
void shutdownKnownPlayers();

/// Starts a new meeting: each identity noted after this counts as met once more.
/// Also forgets the least recently seen of the identities with nothing kept for them, past the cap.
void knownPlayersBeginMeeting();

/// Records that a verified identity is in a game under this name, and the old IDs it continues.
void noteKnownPlayer(std::string const &name, Identity const &identity);

/// True when the name was first seen with this identity.
bool isLocallyKnownPlayer(std::string const &name, Identity const &identity);
/// Binds the name to the identity, if the name is free (or always, with \p override), and notes the player.
void addKnownPlayer(std::string const &name, Identity const &identity, bool override = false);

struct StoredPlayerOptions
{
	optional<std::chrono::system_clock::time_point> mutedTime;
	optional<std::chrono::system_clock::time_point> bannedTime;
};
/// The options for \p identity, or for the old ID it continues when it has none of its own.
optional<StoredPlayerOptions> getStoredPlayerOptions(Identity const &identity);
void storePlayerMuteOption(std::string const &name, Identity const &identity, bool muted);

/// The ID first seen continuing \p oldId. A later identity that continues the same old ID doesn't replace it.
optional<IdentityId> getKnownContinuingId(IdentityId const &oldId);

// ---- saved marks ----------------------------------------------------------------------------------

typedef std::array<uint8_t, 32> MarkOutput;

/// The saved Argon2id output for an ID at a mark version, if it was derived before.
optional<MarkOutput> getSavedMark(IdentityId const &id, uint32_t markVersion);
void saveMark(IdentityId const &id, uint32_t markVersion, MarkOutput const &output);

// ---- the game log ---------------------------------------------------------------------------------

enum class KnownPlayerVerifiedBy : uint8_t
{
	Unverified = 0,
	Client = 1,       ///< this client completed a handshake with the room key of its certificate
	HostReveal = 2,   ///< the host revealed it at the end of a blind game
};

struct KnownGamePlayer
{
	uint32_t slot = 0;
	std::string name;
	optional<IdentityId> identity;   ///< none for AIs, unverified players and blind players never revealed
	KnownPlayerVerifiedBy verifiedBy = KnownPlayerVerifiedBy::Unverified;
	optional<int32_t> team;
};

struct KnownGameStart
{
	std::string mapName;
	std::string mapHash;
	IdentityId me;
	optional<int32_t> myTeam;   ///< none when spectating
	bool blind = false;
	std::vector<KnownGamePlayer> players;
};

/// Starts a game log entry. Returns its id, or 0 when nothing was recorded.
int64_t knownPlayersBeginGame(KnownGameStart const &start);
/// Marks a player as having left before the end.
void knownPlayersPlayerLeft(int64_t gameId, uint32_t slot);
/// Fills in the identity of a slot logged without one: a seat confirmed after the start, while its player is still in
/// the game, or a seat the host revealed after a blind game.
void knownPlayersSetIdentity(int64_t gameId, uint32_t slot, IdentityId const &identity, KnownPlayerVerifiedBy verifiedBy);
/// Ends a game log entry. \p results maps slots to won (true) or lost (false), and is only used when \p sawEnd.
void knownPlayersEndGame(int64_t gameId, bool sawEnd, std::vector<std::pair<uint32_t, bool>> const &results);
/// Records the SHA-256 of the replay file this client recorded of a game.
void knownPlayersSetReplay(int64_t gameId, Sha256 const &replayHash);

struct KnownReplayPlayer
{
	uint32_t slot = 0;
	optional<IdentityId> identity;   ///< none for AIs, unverified players and blind players never revealed
	optional<bool> won;              ///< none when the result isn't known
};
/// The players logged for the game of the replay file with this SHA-256, in slot order.
/// None when it isn't a replay this client recorded of a logged game.
optional<std::vector<KnownReplayPlayer>> getKnownReplayPlayers(Sha256 const &replayHash);

// ---- what the player card shows -------------------------------------------------------------------

struct KnownPlayerRecord
{
	uint32_t played = 0;
	uint32_t won = 0;
	uint32_t lost = 0;
};

struct KnownPlayerHistory
{
	uint32_t timesMet = 0;
	optional<std::chrono::system_clock::time_point> firstSeen;
	KnownPlayerRecord withMe;      ///< games on my team, from their side
	KnownPlayerRecord againstMe;   ///< games on another team, from their side
	KnownPlayerRecord watched;     ///< every game this client saw end with them in it
	uint32_t leftEarly = 0;
	std::vector<std::string> names; ///< newest first
};

/// What this computer knows about \p id (and the old IDs it was seen continuing), counting only games where this
/// client verified it.
optional<KnownPlayerHistory> getKnownPlayerHistory(IdentityId const &id, IdentityId const &me);

struct KnownGameSummary
{
	int64_t startedAt = 0;            ///< unix seconds
	std::string mapName;
	std::vector<uint32_t> teamSizes;  ///< players on each team, largest first (ex. 2, 2 for a 2v2)
	optional<bool> won;               ///< none when the result isn't known
	bool spectated = false;
};

/// The newest games \p me played or watched that this client saw end, newest first.
std::vector<KnownGameSummary> getKnownRecentGames(IdentityId const &me, size_t limit);

// ---- your labels and the known players list ------------------------------------------------------

#define KNOWNPLAYERS_MAX_ALIAS_BYTES	96		// 24 characters, at up to 4 bytes each
#define KNOWNPLAYERS_MAX_ALIAS_CHARS	24
#define KNOWNPLAYERS_MAX_NOTE_BYTES		1120	// 280 characters, at up to 4 bytes each

/// This client's own label for an identity: a name shown in place of the one they chose, and a note. Kept with the
/// ID, so it stays whatever name they use, and never sent.
struct IdentityLabel
{
	std::string alias;               ///< empty: none
	std::string note;                ///< empty: none
	optional<int64_t> noteUpdated;   ///< unix seconds
};
/// The label for \p id, if it has an alias or a note.
optional<IdentityLabel> getIdentityLabel(IdentityId const &id);
/// Sets (or, empty, clears) the alias or note for \p id.
void setIdentityAlias(IdentityId const &id, std::string const &alias);
void setIdentityNote(IdentityId const &id, std::string const &note);
void setIdentityMuted(IdentityId const &id, bool muted);

struct KnownPlayerEntry
{
	IdentityId id;
	std::vector<std::string> names;  ///< newest first (never empty)
	std::string alias;
	std::string note;
	bool muted = false;
	int64_t lastSeen = 0;            ///< unix seconds (0: not met since the import from knownPlayers.db)
	uint32_t games = 0;              ///< logged games with them, where their identity was checked
};
/// Every identity this client has met, last met first, except your own (\p mine, and every identity a logged game
/// was played as) and old IDs another identity carries on from.
std::vector<KnownPlayerEntry> getKnownPlayers(std::vector<IdentityId> const &mine);
/// Deletes \p id and the old IDs it carries on from (except any a logged game was played as),
/// with everything kept for them but the game log's rows (which lose the link).
/// False if it wasn't known, or a logged game was played as it.
bool forgetKnownPlayer(IdentityId const &id);

#endif // __INCLUDED_SRC_KNOWNPLAYERS_H__
