/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/** @file
 *  Definitions for multi player statistics and scores for league tables.
 *  Also Definitions for saved Arena Forces to enable teams to be saved to disk
 */

#ifndef __INCLUDED_SRC_MULTISTATS_H__
#define __INCLUDED_SRC_MULTISTATS_H__

#include "lib/netplay/netplay.h"
#include "lib/framework/identity.h"
#include <nlohmann/json_fwd.hpp>
#include <map>
#include <chrono>
#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

struct PLAYERSTATS
{
	uint32_t played = 0;  /// propagated stats.
	uint32_t wins = 0;
	uint32_t losses = 0;
	uint32_t totalKills = 0;
	uint32_t totalScore = 0;

	uint32_t recentKills = 0;  // score/kills in last game. (total kills - both droids and structures)
	uint32_t recentDroidsKilled = 0;
	uint32_t recentDroidsLost = 0;
	uint32_t recentDroidsBuilt = 0;
	uint32_t recentStructuresKilled = 0;
	uint32_t recentStructuresLost = 0;
	uint32_t recentStructuresBuilt = 0;
	uint32_t recentScore = 0;
	uint32_t recentResearchComplete = 0;
	uint64_t recentPowerLost = 0;  // power lost in last game (i.e. from droids / structures being killed by other players)
	uint64_t recentDroidPowerLost = 0;	// power lost in last game (from droids being killed by other players)
	uint64_t recentStructurePowerLost = 0;	// power lost in last game (from structures being killed by other players)
	uint64_t recentPowerWon = 0;  // power that was destroyed in last game (i.e. from droids / structures being killed)
	uint64_t recentResearchPotential = 0;  // how many labs were ticking
	uint64_t recentResearchPerformance = 0;  // how many labs were ticking with objective (researching)

	Identity identity;  ///< with its private keys for the local player
};

/// The stars and medal a player's stats earn, as the lobby shows them
struct PlayerStatsRank
{
	uint8_t stars[3] = {0, 0, 0}; ///< for kills, games played and games won: 1 gold, 2 silver, 3 bronze, 0 none
	uint8_t medal = 0;            ///< for the win rate: 1 gold, 2 silver, 3 bronze, 0 none
	bool newPlayer = false;       ///< fewer than 5 games played (shown in place of stars)
};

PlayerStatsRank getPlayerStatsRank(const PLAYERSTATS &stats);

struct RESEARCH;

bool saveMultiStats(const char *sFName, const char *sPlayerName, const PLAYERSTATS *playerStats);	// to disk
bool loadMultiStats(char *sPlayerName, PLAYERSTATS *playerStats);					// form disk
PLAYERSTATS const &getMultiStats(UDWORD player);
bool setMultiStats(uint32_t player, PLAYERSTATS plStats);
bool clearPlayerMultiStats(uint32_t playerIndex);
/// Starts the room this client hosts or joins, with a certificate for the identity and stats of \p stats and for
/// \p name. \p hostCertificate is the certificate of the host joined, or empty when this client hosts.
bool multiStatsBeginRoom(PLAYERSTATS const &stats, char const *name, std::vector<uint8_t> const &hostCertificate);
/// Records \p player in known players once its seat is confirmed, outside blind rooms, and in the game log. A seat
/// confirmed during the game also binds its certificate's name, as NET_PLAYERRESPONDING does for seats confirmed
/// before it.
void multiStatsSeatConfirmed(uint8_t player);
/// The host sends \p newcomer every other player's certificate, and sends the newcomer's to everyone else.
void sendRoomCertificates(uint32_t newcomer);
bool recvRoomCertificate(NETQUEUE queue);
/// The host reveals a blind player's certificate, with the list of sessions the player signed.
void sendRoomReveal(uint32_t playerIndex);
bool recvRoomReveal(NETQUEUE queue);
/// The host reveals every blind player once each list of sessions holds every other player, or after a few seconds.
void multiStatsBeginReveal();
/// Sends the reveals multiStatsBeginReveal() is waiting on, once they're ready.
void multiStatsUpdateReveal();
void updateMultiStatsDamage(UDWORD attacker, UDWORD defender, UDWORD inflicted);
void updateMultiStatsGames();
void updateMultiStatsWins();
void updateMultiStatsLoses();
void incrementMultiStatsResearchPerformance(UDWORD player);
void incrementMultiStatsResearchPotential(UDWORD player);
struct BASE_OBJECT;
void updateMultiStatsKills(BASE_OBJECT *psKilled, UDWORD player);
void updateMultiStatsBuilt(BASE_OBJECT *psBuilt);
void updateMultiStatsResearchComplete(RESEARCH *psResearch, UDWORD player);

struct RoomCertificate;
void multiStatsSetVerifiedIdentityFromJoin(uint32_t playerIndex, const Identity &identity);
void multiStatsSetVerifiedHostIdentityFromJoin(RoomCertificate const &hostCertificate);
/// The host's own identity, as the host knows it
void multiStatsSetVerifiedHostIdentityAsHost();

bool swapPlayerMultiStatsLocal(uint32_t playerIndexA, uint32_t playerIndexB);

uint32_t getMultiPlayUnitsKilled(uint32_t player);
void setMultiPlayUnitsKilled(uint32_t player, uint32_t kills);
uint32_t getMultiPlayRecentScore(uint32_t player);
void setMultiPlayRecentScore(uint32_t player, uint32_t score);
uint32_t getSelectedPlayerUnitsKilled();

void setMultiPlayRecentDroidsKilled(uint32_t player, uint32_t value);
void setMultiPlayRecentDroidsLost(uint32_t player, uint32_t value);
void setMultiPlayRecentDroidsBuilt(uint32_t player, uint32_t value);
void setMultiPlayRecentStructuresKilled(uint32_t player, uint32_t value);
void setMultiPlayRecentStructuresLost(uint32_t player, uint32_t value);
void setMultiPlayRecentStructuresBuilt(uint32_t player, uint32_t value);
void setMultiPlayRecentPowerLost(uint32_t player, uint64_t powerLost);
void setMultiPlayRecentDroidPowerLost(uint32_t player, uint64_t powerLost);
void setMultiPlayRecentStructurePowerLost(uint32_t player, uint64_t powerLost);
void setMultiPlayRecentPowerWon(uint32_t player, uint64_t powerWon);
void setMultiPlayRecentResearchComplete(uint32_t player, uint32_t value);
void setMultiPlayRecentResearchPotential(uint32_t player, uint64_t value);
void setMultiPlayRecentResearchPerformance(uint32_t player, uint64_t value);

void resetRecentScoreData();

/// The players' stats in a replay: only the counts of the game (no identities or profile stats)
bool saveMultiStatsToJSON(nlohmann::json& json);
bool loadMultiStatsFromJSON(const nlohmann::json& json);


// When host, this will return:
// - The identity verified on initial player join
// When a client, this will return:
// - In "regular" lobbies, the current player identity (if it has been verified with this client)
// - In "blind" lobbies...
//   - Before the reveal, an empty identity
//   - After the reveal, the identity the host revealed, if it matches what the player committed to
const Identity& getVerifiedJoinIdentity(UDWORD player);
bool isVerifiedJoinIdentity(UDWORD player, const Identity& identity);

// In blind games, it returns the verified join identity (if executed on the host, or on all clients after the reveal)
// In regular games, it returns the current player identity
struct TrueIdentity
{
	const Identity& identity;
	bool verified;
};
TrueIdentity getTruePlayerIdentity(UDWORD player);

// Should be used when a player identity is to be output (in logs, or otherwise accessible to the user)
const Identity& getOutputPlayerIdentity(UDWORD player);

// The local game log in knownplayers2.db, which the player card reads. Not kept in skirmish or when headless.
void knownGameStarted();
/// Fills in the identity of a seat confirmed after the start.
void knownGameSeatConfirmed(uint32_t player);
void knownGamePlayerLeft(uint32_t player);
void knownGameOverShown();
void knownGameShutdown();
/// Notes that the replay being recorded is of the logged game.
void knownGameReplayStarted();
/// Records the finished replay's SHA-256 with the game it's of, which the Replays screen looks up.
void knownGameReplaySaved(std::string const &replayPath);

#endif // __INCLUDED_SRC_MULTISTATS_H__
