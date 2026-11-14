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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYMODEL_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYMODEL_H__

/**
 * What the lobby screen shows: each player and spectator slot, the game's options and what this computer's player may
 * change, read from the room (NetPlay, game, ingame) and the lobby rules (multilobbyrules.h). The screen draws only
 * from a LobbyView, so it can be laid out from a made-up room (ex. for tests).
 */

#include "lib/framework/frame.h"
#include "lib/framework/identity.h"
#include "lib/framework/wzstring.h"
#include "lib/netplay/netplay.h"
#include "src/faction.h"
#include "src/multiplaydefs.h"

#include <array>
#include <cstdint>
#include <vector>

/// Which lobby this is
enum class LobbyMode : uint8_t
{
	Skirmish,  ///< a one-player skirmish
	Challenge, ///< a challenge
	Setup,     ///< the host's setup, before the game is open to others
	Host,      ///< hosting a network game
	Client,    ///< in someone else's game
};

enum class LobbySlotKind : uint8_t
{
	Human,
	AI,
	Open,          ///< humans may join
	Closed,
	SpectatorSeat, ///< an open spectator seat
};

/// A player's status, from the lobby status message
enum class LobbyPresence : uint8_t
{
	None,
	BeRightBack,
	Away,
};

struct LobbySlotView
{
	uint32_t slot = 0;             ///< the NetPlay.players index
	uint32_t number = 0;           ///< shown at the left: the start position (from 1), or the seat
	LobbySlotKind kind = LobbySlotKind::Closed;
	bool spectator = false;        ///< in the spectators list
	bool you = false;
	bool host = false;
	bool admin = false;
	WzString name;
	WzString detail;               ///< the second line (ping, "AI bot", "Waiting for a player"...)
	WzString codename;             ///< a blind lobby's codename for your own row ("Others see you as Beta")
	WzString alias;                ///< your alias for their verified identity (knownplayers.h), shown in place of the name
	int team = -1;                 ///< -1: teams aren't shown
	int colour = -1;               ///< -1: no flag
	FactionID faction = FACTION_NORMAL;
	bool ready = false;
	bool showsReady = false;       ///< shows Ready or Not ready
	bool readyCheckable = false;   ///< players may check Ready now (canCheckReady), else your Ready is disabled
	bool readyNeeded = false;      ///< your row: players should check Ready now and you haven't (it pulses)
	int8_t ai = -1;
	AIDifficulty difficulty = AIDifficulty::DISABLED;
	std::array<uint8_t, 3> stars = {0, 0, 0}; ///< 1 gold, 2 silver, 3 bronze, 0 none (kills, games played, wins)
	uint8_t medal = 0;             ///< 1 gold, 2 silver, 3 bronze, 0 none
	bool rookie = false;           ///< fewer than five games: a sprout instead of stars
	bool showsStars = false;       ///< stars, medal or sprout show (not for AIs, open slots or hidden identities)
	bool showsMark = false;        ///< a mark shows before the name (not for others in a blind lobby)
	IdentityId markId;             ///< the verified ID the mark is drawn from (empty: the placeholder)
	bool mutedForYou = false;      ///< you hid their typed chat
	bool quickChatOnly = false;    ///< the host set them to Quick Chat only
	bool verified = false;
	bool lagging = false;          ///< no ping reply for a while
	unsigned download = 100;       ///< the map's download (100: done)
	LobbyPresence presence = LobbyPresence::None;
	uint32_t presenceUntil = 0;    ///< realTime the player said they'd be back (0: not said)

	// What you may do with the slot
	bool canChangeTeam = false;
	int blockedTeam = -1;          ///< the team you can't choose for them (all on one team)
	bool canChangeColour = false;
	bool canChangeFaction = false;
	bool canKick = false;
	bool canMoveToSpectators = false;
	bool canMoveToPlayers = false;
	bool canMoveSlot = false;      ///< to another slot (the swap mode)
	bool canChangeAI = false;      ///< the seat menu: open, closed, an AI
	bool canChangeDifficulty = false;
	bool canSetFreeChat = false;
	bool canMute = false;          ///< "Show their chat" (any other human)
	bool canToggleReady = false;
	bool canSetPresence = false;   ///< your own row: Be right back, Away
	bool canCloseSeat = false;     ///< an empty spectator seat the host may close
	bool canCopyPlayerId = false;
	bool youCanMoveHere = false;   ///< an open slot you may move to
	std::vector<uint32_t> moveTargets; ///< the slots you may move the slot's player to

	bool operator==(const LobbySlotView &other) const;
	bool operator!=(const LobbySlotView &other) const { return !(*this == other); }
};

/// A game option's row
struct LobbyOptionView
{
	int value = 0;
	bool canChange = false;
	bool shown = true;
	bool operator==(const LobbyOptionView &other) const { return value == other.value && canChange == other.canChange && shown == other.shown; }
};

struct LobbyView
{
	LobbyMode mode = LobbyMode::Skirmish;
	bool online = false;
	uint32_t self = 0;
	BLIND_MODE blindMode = BLIND_MODE::NONE;
	bool waitingRoom = false;          ///< a player in a blind simple lobby: sees only the host and themselves
	bool spectatorHost = false;
	WzString gameName;
	WzString hostName;
	bool passwordSet = false;
	LOBBY_LISTING listing = LOBBY_LISTING::NONE; ///< the host's: whether the game is listed in the lobby

	std::vector<LobbySlotView> players;    ///< by start position
	std::vector<LobbySlotView> spectators; ///< spectators and open seats
	int playersTaken = 0;                  ///< humans and AIs
	int playerSlots = 0;                   ///< not closed
	int spectatorsTaken = 0;
	int spectatorSeats = 0;
	int readyCount = 0;                    ///< humans who are ready (for the waiting room)
	int humanCount = 0;
	int waitingFor = 0;                    ///< humans who aren't ready yet
	bool oneTeam = false;                  ///< all players are on one team (the game can't start)
	bool tooFew = false;                   ///< fewer than two players
	bool starting = false;                 ///< the game is starting
	int roomReadyPlayers = 0;              ///< the waiting room's count: players (and AIs) ready
	int roomNotReadyPlayers = 0;
	WzString waitingStatus;                ///< what the waiting room is waiting for

	bool youSpectate = false;
	bool youReady = false;
	bool canToggleReady = false;           ///< your own Ready
	bool canCheckReady = false;            ///< anyone may check Ready yet (the map is here, the host is hosting)
	bool readyNeeded = false;              ///< players should check Ready now (every slot is filled) and you haven't
	bool readyWaitsForSlots = false;       ///< Ready waits for the open slots to fill (the Ready before full lock)
	bool canStartHosting = false;
	bool canChangeSpectatorSeats = false;
	bool canOpenSpectatorSeat = false;
	bool canSetEveryonesFreeChat = false;
	bool canSendFreeChat = true;
	bool canChangeMap = false;
	bool canChangeLimits = false;
	bool canChangeHostOptions = false;     ///< the host's Lobby options (who may join, the locks and timeouts)
	bool canEditGameName = false;
	bool canEditPassword = false;
	bool canChangeHostRole = false;        ///< Player or Spectator (before hosting starts)
	bool canChangeBlindMode = false;
	bool teamsShown = false;
	int teamCount = 0;                     ///< the teams a player may be on
	bool showsWatchInstead = false;        ///< a "Watch instead" button for you (moves you to the spectators)
	bool showsAskToPlay = false;           ///< an "Ask to play" button for you (as a spectator)

	LobbyOptionView scavengers;            ///< ScavType
	LobbyOptionView alliances;             ///< AllianceType
	LobbyOptionView power;                 ///< PowerSetting
	LobbyOptionView bases;                 ///< CampType
	LobbyOptionView techLevel;             ///< TechLevel
	bool mapHasScavengers = true;
	int customLimits = 0;                  ///< structures whose limits differ from the default
	uint16_t unitLimit = UNIT_LIMIT_DEFAULT;  ///< per player
	bool forceLimits = false;

	WzString mapName;
	int mapPlayers = 0;

	/// The slot's row, or nullptr
	const LobbySlotView *find(uint32_t slot) const;
	const LobbySlotView *yourSlot() const { return find(self); }
};

/// The lobby as it is now (`spectatorHost`: the host setup's Host role, before hosting starts)
LobbyView lobbyCurrentView(bool spectatorHost);

/// A made-up lobby for tests: the view to show instead of the room's (or none)
void lobbySetTestView(const LobbyView *view);
const LobbyView *lobbyTestView();

/// Letters for teams (A, B...), and names for options, difficulties and slots, as the lobby shows them
WzString lobbyTeamName(int team);
WzString lobbyDifficultyName(AIDifficulty difficulty);
WzString lobbyFactionName(FactionID faction);
WzString lobbyColourName(int colour);
WzString lobbyAIName(int8_t ai);
WzString lobbyScavengersName(int value);
WzString lobbyAlliancesName(int value);
WzString lobbyPowerName(int value);
WzString lobbyBasesName(int value);
WzString lobbyTechLevelName(int value);
WzString lobbyBlindModeName(BLIND_MODE mode);

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYMODEL_H__
