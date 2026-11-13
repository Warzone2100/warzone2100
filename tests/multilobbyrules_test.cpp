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

// Unit tests for the lobby's permission rules (src/multilobbyrules.cpp).
// Build with -DWZ_BUILD_LOBBY_RULES_TEST=ON (target: multilobbyrules_test). Exits nonzero on failure.
//
// Two kinds of test:
//  1. Scenarios: named rooms (skirmish, online host, client, admin, spectator, blind modes, challenge, autohost)
//     with what each role may do to each kind of slot, and why not.
//  2. Equivalence: the lobby's checks exactly as the UI code wrote them before the rules layer (the "legacy"
//     namespace below, transcribed from multiint.cpp, lobbyplayerrow.cpp and multilobbyoptions.cpp), compared
//     with the rules over many random rooms, for every slot. Any difference fails. What admins may ask the host
//     for since then (the "adminRequests" namespace) is added to the legacy checks it extends.

#include "src/multilobbyrules.h"
#include "lib/framework/wzapp.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>
#include <string>
#include <vector>

using namespace LobbyRules;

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

static int failures = 0;
static int checks = 0;

#define CHECK_TRUE(cond, ...) \
	do { \
		checks++; \
		if (!(cond)) { \
			failures++; \
			if (failures <= 60) { \
				std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
				std::printf(__VA_ARGS__); \
				std::printf("\n"); \
			} \
		} \
	} while (0)

// MARK: - The legacy checks, as the UI wrote them

namespace legacy
{

// multiint.cpp: isHostOrAdmin()
static bool isHostOrAdmin(const State &s)
{
	return s.isHost || s.slots[s.self].admin;
}

static bool isHumanPlayer(const State &s, uint32_t i)
{
	return i < MAX_CONNECTED_PLAYERS && s.slots[i].human;
}

// multiint.cpp: isSpectatorOnlySlot()
static bool isSpectatorOnlySlot(const State &s, uint32_t i)
{
	return i >= MAX_PLAYERS || s.slots[i].position >= static_cast<int>(s.maxPlayers);
}

// multiint.cpp: allPlayersOnSameTeam(), restated from what it returns rather than transcribed, so that it
// cross-checks the rules' version: a player counts if they're below maxPlayers, not `except`, not a spectator, and
// a human or an AI. Without teams before the game, each counts as their own team. If none count, or every team
// counted is MAX_PLAYERS or more, it's MAX_PLAYERS. If exactly one team is counted and it isn't negative, it's
// that team. Otherwise -1.
static int allPlayersOnSameTeam(const State &s, int except)
{
	std::set<int> teams;
	for (uint32_t i = 0; i < s.maxPlayers; ++i)
	{
		const Slot &slot = s.slots[i];
		if (static_cast<int>(i) == except || slot.spectator || !(slot.human || slot.ai >= 0))
		{
			continue;
		}
		teams.insert(s.teamsSetBeforeGame ? slot.team : static_cast<int>(i));
	}
	if (teams.empty() || *teams.begin() >= MAX_PLAYERS)
	{
		return MAX_PLAYERS;
	}
	if (teams.size() == 1 && *teams.begin() >= 0)
	{
		return *teams.begin();
	}
	return -1;
}

// multiint.cpp: multiplayHasOpenPlayerSlot() and multiplayPlayersCanCheckReady()
static bool multiplayHasOpenPlayerSlot(const State &s)
{
	for (int j = 0; j < MAX_PLAYERS; j++)
	{
		if (s.slots[j].ai == AI_SLOT_OPEN && !s.slots[j].human && s.slots[j].position < static_cast<int>(s.maxPlayers))
		{
			return true;
		}
	}
	return false;
}

static bool multiplayPlayersCanCheckReady(const State &s)
{
	if (isBlindSimpleLobby(s.blindMode))
	{
		return true;
	}
	if (s.locks.readyBeforeFull && multiplayHasOpenPlayerSlot(s))
	{
		return false;
	}
	return (legacy::allPlayersOnSameTeam(s, -1) == -1);
}

// lobbyplayerrow.cpp: canChooseTeamFor()
static bool canChooseTeamFor(const State &s, uint32_t i)
{
	if (isBlindSimpleLobby(s.blindMode) && !s.isHost)
	{
		return false;
	}
	return (i == s.self || legacy::isHostOrAdmin(s));
}

// multiint.cpp: openTeamChooser()'s flags
struct TeamChooserFlags
{
	bool canChangeTeams;
	bool canKickPlayer;
	bool displayMoveToSpectatorsButton;
	bool displayMoveToPlayersButton;
	bool canChangeSpectatorStatus;
	int disallow;
};

static TeamChooserFlags teamChooserFlags(const State &s, uint32_t player)
{
	TeamChooserFlags f;
	const bool bIsTrueMultiplayerGame = s.multiPlayer && s.online;
	f.disallow = legacy::allPlayersOnSameTeam(s, player);
	if (bIsTrueMultiplayerGame && legacy::isHostOrAdmin(s))
	{
		f.disallow = -1;
	}
	bool isSpectator = s.slots[player].spectator;
	f.canChangeTeams = !s.locks.teams && !isSpectator && s.teamsSetBeforeGame;
	f.canKickPlayer = s.isHost && s.online && s.slots[player].human && player != s.self; // any other human, online
	bool canChangeSpectatorStatus = !s.locks.spectators && s.online && isHumanPlayer(s, player) && (player != s.hostPlayer) && (s.isHost || player == s.self);
	f.displayMoveToSpectatorsButton = canChangeSpectatorStatus && !isSpectator && (s.openSpectatorSlots > 0 || (s.isHost && s.canOpenSpectatorSlot));
	f.displayMoveToPlayersButton = canChangeSpectatorStatus && isSpectator;
	f.canChangeSpectatorStatus = canChangeSpectatorStatus && (f.displayMoveToSpectatorsButton || f.displayMoveToPlayersButton);
	return f;
}

// lobbyplayerrow.cpp: the team button's click, then openTeamChooser()'s early return
static bool teamMenuOpens(const State &s, uint32_t i)
{
	if (!((!s.locks.teams || !s.locks.spectators) && canChooseTeamFor(s, i)))
	{
		return false;
	}
	auto f = teamChooserFlags(s, i);
	return f.canChangeTeams || f.canKickPlayer || f.canChangeSpectatorStatus;
}

// lobbyplayerrow.cpp: the color button's click (openColourChooser() asserts player < MAX_PLAYERS)
static bool colourMenuOpens(const State &s, uint32_t i)
{
	return (i == s.self || legacy::isHostOrAdmin(s)) && !s.slots[i].spectator && i < MAX_PLAYERS;
}

// multiint.cpp: safeToUseColour()
static bool safeToUseColour(const State &s, uint32_t player, uint32_t otherPlayer)
{
	return player == otherPlayer || legacy::isHostOrAdmin(s) || !isHumanPlayer(s, otherPlayer);
}

// multiint.cpp: validPlayerIdxTargetsForPlayerPositionMove()
static std::set<uint32_t> validPlayerIdxTargetsForPlayerPositionMove(const State &s, uint32_t player)
{
	std::set<uint32_t> validTargetPlayerIdx;
	for (uint32_t i = 0; i < s.maxPlayers; i++)
	{
		if (player != i
			&& (legacy::isHostOrAdmin(s) || !isHumanPlayer(s, i))
			&& !legacy::isSpectatorOnlySlot(s, i))
		{
			validTargetPlayerIdx.insert(i);
		}
	}
	return validTargetPlayerIdx;
}

// lobbyplayerrow.cpp: the player info box's click
static RowClick playerInfoClick(const State &s, uint32_t playerIdx, bool secondary)
{
	if (secondary && s.slots[playerIdx].human)
	{
		if (s.blindMode == BLIND_MODE::NONE || (s.isHost && s.hostPlayer >= MAX_PLAYER_SLOTS))
		{
			return RowClick::CopyPlayerId;
		}
		return RowClick::None;
	}
	if (playerIdx == s.self || legacy::isHostOrAdmin(s))
	{
		uint32_t player = playerIdx;
		if (((player == s.self && validPlayerIdxTargetsForPlayerPositionMove(s, player).size() > 0) ||
				(s.slots[player].human && legacy::isHostOrAdmin(s)))
			&& !s.locks.position
			&& player < MAX_PLAYERS
			&& !legacy::isSpectatorOnlySlot(s, player)
			&& (!isBlindSimpleLobby(s.blindMode) || s.isHost))
		{
			return RowClick::OpenSlotMenu;
		}
		else if (!s.slots[player].human && !s.locks.ai && s.isHost)
		{
			if (secondary && player < MAX_PLAYERS)
			{
				return RowClick::CopyAIToOthers;
			}
			return RowClick::OpenAIMenu;
		}
	}
	return RowClick::None;
}

// lobbyplayerrow.cpp: the right click's copy loop
static bool aiCopyTarget(const State &s, uint32_t player, uint32_t i)
{
	return i < MAX_PLAYERS && s.slots[i].ai >= 0 && i != player && !isHumanPlayer(s, i) && !legacy::isSpectatorOnlySlot(s, i);
}

// multiint.cpp: openAiChooser()'s buttons
static AISlotChoices aiChooserButtons(const State &s, uint32_t player)
{
	AISlotChoices c;
	c.spectator = s.online && legacy::isSpectatorOnlySlot(s, player);
	c.open = s.online && !legacy::isSpectatorOnlySlot(s, player);
	c.closed = true;
	c.ais = !legacy::isSpectatorOnlySlot(s, player);
	return c;
}

// lobbyplayerrow.cpp: the difficulty button's click (it only exists for AI slots)
static bool difficultyClick(const State &s, uint32_t i)
{
	return !s.slots[i].human && s.slots[i].ai >= 0 && !s.locks.difficulty && s.isHost;
}

// lobbyplayerrow.cpp: the Ready box shows (for humans) and its click
static bool readyClick(const State &s, uint32_t player)
{
	return multiplayPlayersCanCheckReady(s)
		&& player == s.self
		&& (!s.slots[player].spectator || !s.slots[player].ready || s.isHost);
}

// multiint.cpp: WzPlayerIndexSwapPositionRow's rows (the host's slot swap chooser)
static bool swapRowClick(const State &s, uint32_t spectator, uint32_t target)
{
	return s.isHost && s.slots[spectator].spectator
		&& validPlayerIdxTargetsForPlayerPositionMove(s, spectator).count(target) > 0
		&& target != s.hostPlayer;
}

// multilobbyoptions.cpp: the match options' can-choose handlers and enabled state
static bool optionCanChoose(const State &s, bool locked)
{
	return !locked && s.hostSide;
}

static bool optionEnabled(const State &s, bool locked)
{
	return !s.hostSide || !locked;
}

// multiint.cpp: the chat box's send mode
static bool chatEnabled(const State &s)
{
	return !(s.self >= MAX_CONNECTED_PLAYERS || !s.slots[s.self].freeChat);
}

// multiint.cpp: showHostButton
static bool showHostButton(const State &s)
{
	return s.hostSide && !s.challenge && !s.isHost;
}

// lobbyplayerrow.cpp: WzPlayerRow::updateState()'s AI tooltip
static bool showsAIDescription(const State &s)
{
	bool trueMultiplayerMode = (s.multiPlayer && s.online) || (!s.isHost && s.joining);
	return s.isHost || (!trueMultiplayerMode) || (s.blindMode == BLIND_MODE::NONE) || s.challenge;
}

// lobbyplayerrow.cpp: the player ID in the tooltip and on right click
static bool showsPlayerId(const State &s)
{
	return s.blindMode == BLIND_MODE::NONE || (s.isHost && s.hostPlayer >= MAX_PLAYER_SLOTS);
}

// lobbyplayerrow.cpp: the other players' rows (team icons, slot moves), and multilobbyoptions.cpp's map row
static bool showsRoom(const State &s)
{
	return !isBlindSimpleLobby(s.blindMode) || s.isHost;
}

} // namespace legacy

// MARK: - What admins may ask the host for, on top of the legacy checks

namespace adminRequests
{

// An admin in someone else's network game
static bool adminClient(const State &s)
{
	return !s.isHost && !s.hostSide && s.online && s.slots[s.self].admin;
}

// The options with a lock, while they aren't locked
static bool changesOption(const State &s, bool locked)
{
	return adminClient(s) && !locked;
}

// Any other human but the host and the other admins
static bool kicks(const State &s, uint32_t i)
{
	return adminClient(s) && s.online && s.slots[i].human && i != s.self && i != s.hostPlayer && !s.slots[i].admin;
}

// The team menu opens for the kick alone, where the legacy menu opened
static bool teamMenuOpens(const State &s, uint32_t i)
{
	return (!s.locks.teams || !s.locks.spectators) && legacy::canChooseTeamFor(s, i) && kicks(s, i);
}

} // namespace adminRequests

// MARK: - Rooms

static Slot human(int32_t position, int32_t team, int32_t colour)
{
	Slot slot;
	slot.human = true;
	slot.ai = 0;
	slot.position = position;
	slot.team = team;
	slot.colour = colour;
	return slot;
}

static Slot aiSlot(int32_t position, int32_t team, int32_t colour)
{
	Slot slot;
	slot.ai = 0;
	slot.position = position;
	slot.team = team;
	slot.colour = colour;
	return slot;
}

static Slot openSlot(int32_t position, int32_t team, int32_t colour)
{
	Slot slot;
	slot.ai = AI_SLOT_OPEN;
	slot.position = position;
	slot.team = team;
	slot.colour = colour;
	return slot;
}

static Slot spectatorSlot(int32_t position, bool taken)
{
	Slot slot;
	slot.human = taken;
	slot.ai = AI_SLOT_OPEN;
	slot.spectator = true;
	slot.position = position;
	slot.team = 0;
	return slot;
}

// The spectator-only slots that aren't used: closed, past the map's positions
static void closeSpectatorSlots(State &s)
{
	for (uint32_t i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		Slot slot;
		slot.position = static_cast<int32_t>(i);
		slot.team = 0;
		s.slots[i] = slot;
	}
}

// Slots in an online room of 4 (Locked Teams): 0 the host, 1 a client, 2 an AI, 3 open.
// Spectators: one taken, one open
constexpr uint32_t HOST = 0;
constexpr uint32_t CLIENT = 1;
constexpr uint32_t AI = 2;
constexpr uint32_t OPEN = 3;
constexpr uint32_t SPECTATOR = MAX_PLAYER_SLOTS;
constexpr uint32_t OPEN_SPECTATOR = MAX_PLAYER_SLOTS + 1;
constexpr uint32_t CLOSED = 5; // a closed player slot past the map's 4 positions

static State onlineHost()
{
	State s;
	closeSpectatorSlots(s);
	s.self = HOST;
	s.hostPlayer = HOST;
	s.isHost = true;
	s.hostSide = true;
	s.online = true;
	s.multiPlayer = true;
	s.joining = true;
	s.teamsSetBeforeGame = true;
	s.maxPlayers = 4;
	s.mapHasScavengers = true;
	s.slots[HOST] = human(0, 0, 0);
	s.slots[CLIENT] = human(1, 1, 1);
	s.slots[AI] = aiSlot(2, 0, 2);
	s.slots[OPEN] = openSlot(3, 1, 3);
	s.slots[SPECTATOR] = spectatorSlot(SPECTATOR, true);
	s.slots[OPEN_SPECTATOR] = spectatorSlot(OPEN_SPECTATOR, false);
	s.openSpectatorSlots = 1;
	s.canOpenSpectatorSlot = true;
	return s;
}

static State asClient(State s, uint32_t self = CLIENT)
{
	s.self = self;
	s.isHost = false;
	s.hostSide = false;
	s.canOpenSpectatorSlot = false;
	return s;
}

static State asAdmin(State s)
{
	s = asClient(s);
	s.slots[CLIENT].admin = true;
	return s;
}

static State asSpectator(State s)
{
	return asClient(s, SPECTATOR);
}

static State skirmish()
{
	State s;
	closeSpectatorSlots(s);
	s.self = 0;
	s.hostPlayer = 0;
	s.isHost = true;
	s.hostSide = true;
	s.online = false;
	s.multiPlayer = true;
	s.joining = true;
	s.teamsSetBeforeGame = false;
	s.maxPlayers = 4;
	s.slots[0] = human(0, 0, 0);
	s.slots[1] = aiSlot(1, 1, 1);
	s.slots[2] = aiSlot(2, 2, 2);
	s.slots[3] = aiSlot(3, 3, 3);
	return s;
}

static State withBlind(State s, BLIND_MODE mode)
{
	s.blindMode = mode;
	return s;
}

// The locks a challenge or autohost config sets by default
static State challengeLocks(State s)
{
	s.locks.power = s.locks.alliances = s.locks.teams = s.locks.difficulty = s.locks.ai = true;
	s.locks.scavengers = s.locks.position = s.locks.bases = s.locks.spectators = s.locks.unitLimit = true;
	return s;
}

static State challenge()
{
	State s = challengeLocks(skirmish());
	s.challenge = true;
	return s;
}

// An autohost: the host watches from a spectator slot, and Ready waits for a full room
constexpr uint32_t AUTOHOST = MAX_PLAYER_SLOTS + 2;
static State autohost()
{
	State s = onlineHost();
	s.slots[HOST] = human(0, 0, 0);
	s.slots[AUTOHOST] = spectatorSlot(AUTOHOST, true);
	s.hostPlayer = AUTOHOST;
	s.self = AUTOHOST;
	s.locks.readyBeforeFull = true;
	return s;
}

static State locked(State s, Lock lock)
{
	switch (lock)
	{
	case Lock::None: break;
	case Lock::Scavengers: s.locks.scavengers = true; break;
	case Lock::Alliances: s.locks.alliances = true; break;
	case Lock::Teams: s.locks.teams = true; break;
	case Lock::Power: s.locks.power = true; break;
	case Lock::Difficulty: s.locks.difficulty = true; break;
	case Lock::AI: s.locks.ai = true; break;
	case Lock::Position: s.locks.position = true; break;
	case Lock::Bases: s.locks.bases = true; break;
	case Lock::Spectators: s.locks.spectators = true; break;
	case Lock::Name: s.locks.name = true; break;
	case Lock::ReadyBeforeFull: s.locks.readyBeforeFull = true; break;
	case Lock::UnitLimit: s.locks.unitLimit = true; break;
	}
	return s;
}

// MARK: - Scenarios

struct Case
{
	const char *name;
	State state;
	std::function<Result(const State &)> rule;
	bool allowed;
	Reason reason;
	Lock lock;
};

static Case yes(const char *name, const State &state, std::function<Result(const State &)> rule)
{
	return Case{name, state, std::move(rule), true, Reason::Allowed, Lock::None};
}

static Case no(const char *name, const State &state, std::function<Result(const State &)> rule, Reason reason, Lock lock = Lock::None)
{
	return Case{name, state, std::move(rule), false, reason, lock};
}

template<typename F>
static std::function<Result(const State &)> on(F f, uint32_t slot)
{
	return [f, slot](const State &s) { return f(s, slot); };
}

static void runScenarios()
{
	const State host = onlineHost();
	const State client = asClient(host);
	const State admin = asAdmin(host);
	const State spectator = asSpectator(host);

	std::vector<Case> cases = {
		// Editing a slot: your own, or any as the host or an admin
		yes("host edits a client's slot", host, on(canEditSlot, CLIENT)),
		yes("client edits own slot", client, on(canEditSlot, CLIENT)),
		no("client edits the host's slot", client, on(canEditSlot, HOST), Reason::NotYourSlot),
		no("client edits an AI's slot", client, on(canEditSlot, AI), Reason::NotYourSlot),
		yes("admin edits the host's slot", admin, on(canEditSlot, HOST)),
		no("client in a blind simple lobby edits own slot", withBlind(client, BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY), on(canEditSlot, CLIENT), Reason::BlindSimpleLobby),
		yes("host of a blind simple lobby edits a slot", withBlind(host, BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY), on(canEditSlot, CLIENT)),
		yes("client in a blind lobby edits own slot", withBlind(client, BLIND_MODE::BLIND_LOBBY), on(canEditSlot, CLIENT)),
		no("slot out of range", host, on(canEditSlot, MAX_CONNECTED_PLAYERS), Reason::InvalidSlot),

		// Teams
		yes("host changes a client's team", host, on(canChangeTeam, CLIENT)),
		yes("client changes own team", client, on(canChangeTeam, CLIENT)),
		no("client changes the AI's team", client, on(canChangeTeam, AI), Reason::NotYourSlot),
		no("teams locked, host", locked(host, Lock::Teams), on(canChangeTeam, CLIENT), Reason::Locked, Lock::Teams),
		no("teams locked, client", locked(client, Lock::Teams), on(canChangeTeam, CLIENT), Reason::Locked, Lock::Teams),
		no("teams locked, admin", locked(admin, Lock::Teams), on(canChangeTeam, HOST), Reason::Locked, Lock::Teams),
		no("spectator has no team", host, on(canChangeTeam, SPECTATOR), Reason::IsSpectator),
		no("no teams in free for all", skirmish(), on(canChangeTeam, 1), Reason::TeamsNotUsed),
		no("challenge locks teams", challenge(), on(canChangeTeam, 0), Reason::Locked, Lock::Teams),
		yes("host picks team 1 for the client", host, [](const State &s) { return canChooseTeam(s, CLIENT, 1); }),
		no("team past the map's players", host, [](const State &s) { return canChooseTeam(s, CLIENT, 4); }, Reason::NotOffered),

		// The team that would put everyone on one team: blocked for players, not for the host or admins online
		no("client can't make it one team", [] { State s = asClient(onlineHost()); s.slots[HOST].team = 1; s.slots[AI].team = 1; return s; }(),
			[](const State &s) { return canChooseTeam(s, CLIENT, 1); }, Reason::OneTeam),
		yes("online host may make it one team", [] { State s = onlineHost(); s.slots[HOST].team = 1; s.slots[AI].team = 1; return s; }(),
			[](const State &s) { return canChooseTeam(s, CLIENT, 1); }),
		no("skirmish host can't make it one team", [] { State s = skirmish(); s.teamsSetBeforeGame = true; s.slots[0].team = 1; s.slots[2].team = 1; s.slots[3].team = 1; return s; }(),
			[](const State &s) { return canChooseTeam(s, 0, 1); }, Reason::OneTeam),

		// Kicks: the host only, online, at a human other than themself
		yes("host kicks a client", host, on(canKick, CLIENT)),
		yes("host kicks a spectator", host, on(canKick, SPECTATOR)),
		no("host kicks self", host, on(canKick, HOST), Reason::TargetIsSelf),
		no("host kicks an AI", host, on(canKick, AI), Reason::NotHuman),
		no("client kicks", client, on(canKick, SPECTATOR), Reason::HostOrAdminOnly),
		yes("admin kicks a spectator", admin, on(canKick, SPECTATOR)),
		no("admin kicks self", admin, on(canKick, CLIENT), Reason::TargetIsSelf),
		no("admin kicks the host", admin, on(canKick, HOST), Reason::TargetIsHost),
		no("admin kicks another admin", [] { State s = asAdmin(onlineHost()); s.slots[SPECTATOR].admin = true; return s; }(), on(canKick, SPECTATOR), Reason::TargetIsAdmin),
		yes("host kicks an admin", [] { State s = onlineHost(); s.slots[CLIENT].admin = true; return s; }(), on(canKick, CLIENT)),
		yes("admin: teams locked, kick still offered", locked(admin, Lock::Teams), on(canOpenTeamMenu, SPECTATOR)),
		no("kick offline", skirmish(), on(canKick, 1), Reason::Offline),
		yes("kicks ignore the locks", challengeLocks(host), on(canKick, CLIENT)),

		// Spectators
		yes("client asks to spectate", client, on(canMoveToSpectators, CLIENT)),
		yes("host moves a client to the spectators", host, on(canMoveToSpectators, CLIENT)),
		no("host can't move self", host, on(canMoveToSpectators, HOST), Reason::TargetIsHost),
		no("client moves another client", [] { State s = asClient(onlineHost()); s.slots[AI] = human(2, 0, 2); return s; }(), on(canMoveToSpectators, AI), Reason::NotYourSlot),
		no("admin moves a client from the menu", [] { State s = asAdmin(onlineHost()); s.slots[AI] = human(2, 0, 2); return s; }(), on(canMoveToSpectators, AI), Reason::NotYourSlot),
		no("spectators locked", locked(client, Lock::Spectators), on(canMoveToSpectators, CLIENT), Reason::Locked, Lock::Spectators),
		no("no spectator slot for a client", [] { State s = asClient(onlineHost()); s.openSpectatorSlots = 0; return s; }(), on(canMoveToSpectators, CLIENT), Reason::NoSpectatorSlots),
		yes("host opens a spectator slot", [] { State s = onlineHost(); s.openSpectatorSlots = 0; return s; }(), on(canMoveToSpectators, CLIENT)),
		no("host has none to open", [] { State s = onlineHost(); s.openSpectatorSlots = 0; s.canOpenSpectatorSlot = false; return s; }(), on(canMoveToSpectators, CLIENT), Reason::NoSpectatorSlots),
		no("AI can't spectate", host, on(canMoveToSpectators, AI), Reason::NotHuman),
		no("spectators offline", skirmish(), on(canMoveToSpectators, 0), Reason::Offline),
		yes("spectator asks to play", spectator, on(canMoveToPlayers, SPECTATOR)),
		yes("host asks a spectator to play", host, on(canMoveToPlayers, SPECTATOR)),
		no("player isn't a spectator", client, on(canMoveToPlayers, CLIENT), Reason::NotSpectator),
		no("spectators locked, asking to play", locked(spectator, Lock::Spectators), on(canMoveToPlayers, SPECTATOR), Reason::Locked, Lock::Spectators),

		// The team menu opens when it has something to offer
		yes("client opens own team menu", client, on(canOpenTeamMenu, CLIENT)),
		yes("teams locked, but spectating is offered", locked(client, Lock::Teams), on(canOpenTeamMenu, CLIENT)),
		no("teams and spectators locked", locked(locked(client, Lock::Teams), Lock::Spectators), on(canOpenTeamMenu, CLIENT), Reason::Locked, Lock::Teams),
		// As before the rules layer: with teams and spectators both locked, the host can't kick from the team menu
		// (the ready button's right click and /kick still can)
		no("host: teams and spectators locked, so no kick from the team menu", challengeLocks(host), on(canOpenTeamMenu, CLIENT), Reason::Locked, Lock::Teams),
		yes("host: teams locked, kick still offered", locked(host, Lock::Teams), on(canOpenTeamMenu, CLIENT)),
		no("free for all, no spectators: nothing to offer", skirmish(), on(canOpenTeamMenu, 1), Reason::TeamsNotUsed),

		// Colors
		yes("client changes own colour", client, on(canChangeColour, CLIENT)),
		no("client changes the host's colour", client, on(canChangeColour, HOST), Reason::NotYourSlot),
		yes("admin changes the host's colour", admin, on(canChangeColour, HOST)),
		no("spectators have no colour", host, on(canChangeColour, SPECTATOR), Reason::IsSpectator),
		yes("client takes an AI's colour", client, on(canTakeColourFrom, AI)),
		yes("client takes an open slot's colour", client, on(canTakeColourFrom, OPEN)),
		no("client takes the host's colour", client, on(canTakeColourFrom, HOST), Reason::HeldByPlayer),
		yes("host takes a client's colour", host, on(canTakeColourFrom, CLIENT)),
		yes("admin takes the host's colour", admin, on(canTakeColourFrom, HOST)),
		yes("colours ignore the locks", challengeLocks(client), on(canChangeColour, CLIENT)),
		yes("client changes own faction", client, on(canChangeFaction, CLIENT)),

		// Slots
		yes("client moves to a free slot", client, on(canMoveSlot, CLIENT)),
		yes("client moves to the AI's slot", client, [](const State &s) { return canMoveSlotTo(s, CLIENT, AI); }),
		no("client moves to the host's slot", client, [](const State &s) { return canMoveSlotTo(s, CLIENT, HOST); }, Reason::HeldByPlayer),
		yes("host swaps two humans", host, [](const State &s) { return canMoveSlotTo(s, CLIENT, HOST); }),
		yes("admin swaps two humans", admin, [](const State &s) { return canMoveSlotTo(s, HOST, CLIENT); }),
		no("host moves an AI from the slot menu", host, on(canMoveSlot, AI), Reason::NotHuman),
		no("positions locked", locked(client, Lock::Position), on(canMoveSlot, CLIENT), Reason::Locked, Lock::Position),
		no("positions locked, host", locked(host, Lock::Position), on(canMoveSlot, CLIENT), Reason::Locked, Lock::Position),
		no("no slot to move to", [] { State s = asClient(onlineHost()); s.slots[AI] = human(2, 0, 2); s.slots[OPEN] = human(3, 1, 3); return s; }(), on(canMoveSlot, CLIENT), Reason::NoSlotsToMoveTo),
		no("spectators don't take slots this way", spectator, on(canMoveSlot, SPECTATOR), Reason::SpectatorOnlySlot),
		no("target past the map", client, [](const State &s) { return canMoveSlotTo(s, CLIENT, CLOSED); }, Reason::InvalidSlot),
		no("blind simple lobby", withBlind(client, BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY), on(canMoveSlot, CLIENT), Reason::BlindSimpleLobby),
		no("challenge locks positions", challenge(), on(canMoveSlot, 0), Reason::Locked, Lock::Position),
		yes("host swaps a spectator into the AI's slot", host, [](const State &s) { return canSwapSpectatorIntoSlot(s, SPECTATOR, AI); }),
		no("not into the host's slot", host, [](const State &s) { return canSwapSpectatorIntoSlot(s, SPECTATOR, HOST); }, Reason::TargetIsHost),
		no("only the host swaps spectators in", admin, [](const State &s) { return canSwapSpectatorIntoSlot(s, SPECTATOR, AI); }, Reason::HostOnly),

		// AIs and difficulty
		yes("host changes an AI", host, on(canChangeAI, AI)),
		yes("host fills an open slot", host, on(canChangeAI, OPEN)),
		no("host replaces a human", host, on(canChangeAI, CLIENT), Reason::IsHuman),
		no("client changes an AI", client, on(canChangeAI, AI), Reason::HostOnly),
		no("admin changes an AI", admin, on(canChangeAI, AI), Reason::HostOnly),
		no("AIs locked", locked(host, Lock::AI), on(canChangeAI, AI), Reason::Locked, Lock::AI),
		yes("skirmish host changes an AI", skirmish(), on(canChangeAI, 1)),
		no("challenge locks AIs", challenge(), on(canChangeAI, 1), Reason::Locked, Lock::AI),
		yes("host changes a difficulty", host, on(canChangeDifficulty, AI)),
		no("open slots have no difficulty", host, on(canChangeDifficulty, OPEN), Reason::NotAI),
		no("difficulty locked", locked(host, Lock::Difficulty), on(canChangeDifficulty, AI), Reason::Locked, Lock::Difficulty),
		no("client changes a difficulty", client, on(canChangeDifficulty, AI), Reason::HostOnly),
		yes("host copies an AI", host, on(canCopyAIToOthers, AI)),

		// Ready
		yes("client checks Ready", client, [](const State &s) { return canSetReady(s, CLIENT, true); }),
		no("client checks Ready for the host", client, [](const State &s) { return canSetReady(s, HOST, true); }, Reason::NotYourSlot),
		no("Ready before full, with a slot open", locked(client, Lock::ReadyBeforeFull), [](const State &s) { return canSetReady(s, CLIENT, true); }, Reason::OpenSlots, Lock::ReadyBeforeFull),
		yes("Ready before full, room full", [] { State s = locked(asClient(onlineHost()), Lock::ReadyBeforeFull); s.slots[OPEN].ai = AI_SLOT_CLOSED; return s; }(), [](const State &s) { return canSetReady(s, CLIENT, true); }),
		no("everyone on one team", [] { State s = asClient(onlineHost()); s.slots[CLIENT].team = 0; return s; }(), [](const State &s) { return canSetReady(s, CLIENT, true); }, Reason::OneTeam),
		yes("blind simple lobby: Ready anyway", [] { State s = withBlind(asClient(onlineHost()), BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY); s.slots[CLIENT].team = 0; return s; }(), [](const State &s) { return canSetReady(s, CLIENT, true); }),
		no("spectator takes back Ready", [] { State s = asSpectator(onlineHost()); s.slots[SPECTATOR].ready = true; return s; }(), [](const State &s) { return canSetReady(s, SPECTATOR, false); }, Reason::SpectatorsStayReady),
		yes("autohost: the spectator host may", [] { State s = autohost(); s.slots[OPEN].ai = AI_SLOT_CLOSED; s.slots[AUTOHOST].ready = true; return s; }(), [](const State &s) { return canSetReady(s, AUTOHOST, false); }),
		no("autohost: Ready waits for a full room", asClient(autohost()), [](const State &s) { return canSetReady(s, CLIENT, true); }, Reason::OpenSlots, Lock::ReadyBeforeFull),

		// Game options
		yes("host sets alliances", host, [](const State &s) { return canChangeOption(s, Option::Alliances); }),
		no("client sets alliances", client, [](const State &s) { return canChangeOption(s, Option::Alliances); }, Reason::NotHostSide),
		yes("admin sets alliances", admin, [](const State &s) { return canChangeOption(s, Option::Alliances); }),
		yes("admin sets bases", admin, [](const State &s) { return canChangeOption(s, Option::Bases); }),
		no("admin, power locked", locked(admin, Lock::Power), [](const State &s) { return canChangeOption(s, Option::Power); }, Reason::Locked, Lock::Power),
		no("admin sets the tech level", admin, [](const State &s) { return canChangeOption(s, Option::TechLevel); }, Reason::NotHostSide),
		no("admin changes the map", admin, [](const State &s) { return canChangeOption(s, Option::Map); }, Reason::NotHostSide),
		no("admin names the game", admin, [](const State &s) { return canChangeOption(s, Option::GameName); }, Reason::NotHostSide),
		yes("host sets high power", host, [](const State &s) { return canSetOption(s, Option::Power, 2); }),
		no("power past the offered values", host, [](const State &s) { return canSetOption(s, Option::Power, 3); }, Reason::NotOffered),
		no("negative bases", admin, [](const State &s) { return canSetOption(s, Option::Bases, -1); }, Reason::NotOffered),
		no("tech level 0", host, [](const State &s) { return canSetOption(s, Option::TechLevel, 0); }, Reason::NotOffered),
		yes("tech level 4", host, [](const State &s) { return canSetOption(s, Option::TechLevel, 4); }),
		no("admin sets tech level 2", admin, [](const State &s) { return canSetOption(s, Option::TechLevel, 2); }, Reason::NotHostSide),
		yes("admin sets ultimate scavengers", admin, [](const State &s) { return canSetOption(s, Option::Scavengers, 2); }),
		no("admin, scavengers on a map without", [] { State s = asAdmin(onlineHost()); s.mapHasScavengers = false; return s; }(), [](const State &s) { return canSetOption(s, Option::Scavengers, 1); }, Reason::NoScavengersOnMap),
		yes("admin, scavengers off on a map without", [] { State s = asAdmin(onlineHost()); s.mapHasScavengers = false; return s; }(), [](const State &s) { return canSetOption(s, Option::Scavengers, 0); }),
		no("admin, alliances locked, value checked after", locked(admin, Lock::Alliances), [](const State &s) { return canSetOption(s, Option::Alliances, 9); }, Reason::Locked, Lock::Alliances),
		no("client sets power", client, [](const State &s) { return canSetOption(s, Option::Power, 1); }, Reason::NotHostSide),
		no("the map has no values", host, [](const State &s) { return canSetOption(s, Option::Map, 0); }, Reason::NotOffered),
		no("scavengers locked", locked(host, Lock::Scavengers), [](const State &s) { return canChangeOption(s, Option::Scavengers); }, Reason::Locked, Lock::Scavengers),
		no("alliances locked", locked(host, Lock::Alliances), [](const State &s) { return canChangeOption(s, Option::Alliances); }, Reason::Locked, Lock::Alliances),
		no("power locked", locked(host, Lock::Power), [](const State &s) { return canChangeOption(s, Option::Power); }, Reason::Locked, Lock::Power),
		no("bases locked", locked(host, Lock::Bases), [](const State &s) { return canChangeOption(s, Option::Bases); }, Reason::Locked, Lock::Bases),
		yes("power unaffected by other locks", locked(locked(host, Lock::Bases), Lock::Teams), [](const State &s) { return canChangeOption(s, Option::Power); }),
		no("challenge fixes the tech level", challenge(), [](const State &s) { return canChangeOption(s, Option::TechLevel); }, Reason::Challenge),
		no("challenge fixes the map", challenge(), [](const State &s) { return canChangeOption(s, Option::Map); }, Reason::Challenge),
		no("no randomizing a challenge", challenge(), [](const State &s) { return canChangeOption(s, Option::Randomize); }, Reason::Challenge),
		yes("challenge still offers structure limits", challenge(), [](const State &s) { return canChangeOption(s, Option::StructureLimits); }),
		yes("host sets the unit limit", host, [](const State &s) { return canSetUnitLimit(s, 300); }),
		yes("skirmish sets the unit limit", skirmish(), [](const State &s) { return canSetUnitLimit(s, UNIT_LIMIT_MAX); }),
		no("unit limit below the range", host, [](const State &s) { return canSetUnitLimit(s, UNIT_LIMIT_MIN - 1); }, Reason::NotOffered),
		no("unit limit above the range", host, [](const State &s) { return canSetUnitLimit(s, UNIT_LIMIT_MAX + 1); }, Reason::NotOffered),
		no("unit limit locked", locked(host, Lock::UnitLimit), [](const State &s) { return canSetUnitLimit(s, 200); }, Reason::Locked, Lock::UnitLimit),
		no("challenge fixes the unit limit", challenge(), [](const State &s) { return canSetUnitLimit(s, 200); }, Reason::Locked, Lock::UnitLimit),
		no("admin sets the unit limit", admin, [](const State &s) { return canSetUnitLimit(s, 200); }, Reason::NotHostSide),
		no("client sets the unit limit", client, [](const State &s) { return canSetUnitLimit(s, 200); }, Reason::NotHostSide),
		no("no game name offline", skirmish(), [](const State &s) { return canChangeOption(s, Option::GameName); }, Reason::Offline),
		yes("host names the game", host, [](const State &s) { return canChangeOption(s, Option::GameName); }),
		no("no scavengers on this map", [] { State s = onlineHost(); s.mapHasScavengers = false; return s; }(), [](const State &s) { return canSetScavengers(s, true); }, Reason::NoScavengersOnMap),
		yes("scavengers off on any map", [] { State s = onlineHost(); s.mapHasScavengers = false; return s; }(), [](const State &s) { return canSetScavengers(s, false); }),

		// Names and chat
		yes("client chats", client, canSendFreeChat),
		no("Quick Chat only", [] { State s = asClient(onlineHost()); s.slots[CLIENT].freeChat = false; return s; }(), canSendFreeChat, Reason::Muted),
		yes("host sets a client's chat", host, on(canSetFreeChat, CLIENT)),
		yes("host sets a spectator's chat", host, on(canSetFreeChat, SPECTATOR)),
		yes("admin sets a client's chat", [] { State s = asAdmin(onlineHost()); s.slots[AI] = human(2, 0, 2); return s; }(), on(canSetFreeChat, AI)),
		no("never the host's own slot", host, on(canSetFreeChat, HOST), Reason::TargetIsHost),
		no("admin sets the host's chat", admin, on(canSetFreeChat, HOST), Reason::TargetIsHost),
		no("client sets someone's chat", client, on(canSetFreeChat, SPECTATOR), Reason::HostOrAdminOnly),
		no("AI has no chat", host, on(canSetFreeChat, AI), Reason::NotHuman),
		yes("autohost sets the player's chat", autohost(), on(canSetFreeChat, HOST)),
		yes("host sets everyone's chat", host, canSetEveryonesFreeChat),
		no("admin sets everyone's chat", admin, canSetEveryonesFreeChat, Reason::HostOnly),
		no("client sets everyone's chat", client, canSetEveryonesFreeChat, Reason::HostOnly),
		no("everyone's chat offline", skirmish(), canSetEveryonesFreeChat, Reason::Offline),
		yes("client steps away", client, canSetPresence),
		yes("host steps away", host, canSetPresence),
		yes("spectator steps away", asSpectator(onlineHost()), canSetPresence),
		no("no stepping away offline", skirmish(), canSetPresence, Reason::Offline),
		no("an empty slot can't step away", [] { State s = asClient(onlineHost()); s.slots[CLIENT].human = false; return s; }(), canSetPresence, Reason::NotHuman),

		// Hosting
		yes("host button before hosting", [] { State s = skirmish(); s.isHost = false; return s; }(), canStartHosting),
		no("already hosting", host, canStartHosting, Reason::AlreadyHosting),
		no("no hosting a challenge", [] { State s = challenge(); s.isHost = false; return s; }(), canStartHosting, Reason::Challenge),
		no("clients don't host", client, canStartHosting, Reason::NotHostSide),
		yes("host changes the locks", host, canChangeLocks),
		no("admin changes the locks", admin, canChangeLocks, Reason::HostOnly),
		yes("host changes the spectator seats", host, canChangeSpectatorSeats),
		no("admin changes the spectator seats", admin, canChangeSpectatorSeats, Reason::HostOnly),
		no("client changes the spectator seats", client, canChangeSpectatorSeats, Reason::HostOnly),
		no("no spectator seats offline", skirmish(), canChangeSpectatorSeats, Reason::Offline),
	};

	for (const auto &c : cases)
	{
		Result r = c.rule(c.state);
		CHECK_TRUE(r.allowed == c.allowed && r.reason == c.reason && r.lock == c.lock,
			"%s: got %s %s (%s), expected %s %s (%s)", c.name,
			r.allowed ? "allowed" : "refused", reasonName(r.reason), lockName(r.lock),
			c.allowed ? "allowed" : "refused", reasonName(c.reason), lockName(c.lock));
		CHECK_TRUE(r.allowed == (r.reason == Reason::Allowed), "%s: allowed and reason disagree", c.name);
	}

	// Row clicks, in their order: copy ID, slot menu, then AI menu
	CHECK_TRUE(playerRowClick(host, CLIENT, true) == RowClick::CopyPlayerId, "host right-clicks a client");
	CHECK_TRUE(playerRowClick(withBlind(host, BLIND_MODE::BLIND_LOBBY), CLIENT, true) == RowClick::None, "blind: no player ID");
	CHECK_TRUE(playerRowClick(withBlind(autohost(), BLIND_MODE::BLIND_LOBBY), HOST, true) == RowClick::CopyPlayerId, "spectator host sees IDs in a blind lobby");
	CHECK_TRUE(playerRowClick(host, CLIENT, false) == RowClick::OpenSlotMenu, "host clicks a client");
	CHECK_TRUE(playerRowClick(host, AI, false) == RowClick::OpenAIMenu, "host clicks an AI");
	CHECK_TRUE(playerRowClick(host, AI, true) == RowClick::CopyAIToOthers, "host right-clicks an AI");
	CHECK_TRUE(playerRowClick(host, OPEN_SPECTATOR, true) == RowClick::OpenAIMenu, "host right-clicks a spectator slot: no copy");
	CHECK_TRUE(playerRowClick(client, AI, false) == RowClick::None, "client clicks an AI");
	CHECK_TRUE(playerRowClick(client, CLIENT, false) == RowClick::OpenSlotMenu, "client clicks own row");
	CHECK_TRUE(playerRowClick(locked(client, Lock::Position), CLIENT, false) == RowClick::None, "positions locked: client's click does nothing");
	CHECK_TRUE(playerRowClick(locked(locked(host, Lock::Position), Lock::AI), AI, false) == RowClick::None, "positions and AIs locked");
	CHECK_TRUE(playerRowClick(admin, AI, false) == RowClick::None, "admin clicks an AI: AIs are the host's");

	// AI copies skip humans, open and closed slots, the source and spectator-only slots
	{
		State s = onlineHost();
		s.slots[OPEN].ai = 1; // another AI
		CHECK_TRUE(isAICopyTarget(s, AI, OPEN), "AI copies to another AI");
		CHECK_TRUE(!isAICopyTarget(s, AI, AI), "not to itself");
		CHECK_TRUE(!isAICopyTarget(s, AI, CLIENT), "not to a human");
		CHECK_TRUE(!isAICopyTarget(host, AI, OPEN), "not to an open slot");
		CHECK_TRUE(!isAICopyTarget(s, AI, CLOSED), "not past the map");
	}

	// The AI menu's choices
	{
		auto c = aiSlotChoices(host, AI);
		CHECK_TRUE(c.open && c.closed && !c.spectator && c.ais, "online player slot: open, closed, AIs");
		c = aiSlotChoices(host, OPEN_SPECTATOR);
		CHECK_TRUE(!c.open && c.closed && c.spectator && !c.ais, "spectator slot: closed or spectators");
		c = aiSlotChoices(skirmish(), 1);
		CHECK_TRUE(!c.open && c.closed && !c.spectator && c.ais, "skirmish: closed or AIs");
	}

	// Who sees what in blind modes
	CHECK_TRUE(seesTrueIdentities(host), "no blind mode");
	CHECK_TRUE(!seesTrueIdentities(withBlind(host, BLIND_MODE::BLIND_LOBBY)), "blind lobby: a player host doesn't");
	CHECK_TRUE(seesTrueIdentities(withBlind(autohost(), BLIND_MODE::BLIND_GAME)), "blind game: a spectator host does");
	CHECK_TRUE(!seesTrueIdentities(withBlind(asClient(autohost()), BLIND_MODE::BLIND_GAME)), "blind game: clients don't");
	CHECK_TRUE(!seesOtherPlayers(withBlind(client, BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY)), "blind simple lobby: clients see a waiting room");
	CHECK_TRUE(seesOtherPlayers(withBlind(client, BLIND_MODE::BLIND_LOBBY)), "blind lobby: clients see the room");
	CHECK_TRUE(!seesAIDescriptions(withBlind(client, BLIND_MODE::BLIND_LOBBY)), "blind lobby: AI descriptions hidden from clients");
	CHECK_TRUE(seesAIDescriptions(withBlind(challenge(), BLIND_MODE::BLIND_LOBBY)), "challenges always describe their AIs");

	// Options look enabled to clients, who star the values they'd like
	CHECK_TRUE(optionShownEnabled(locked(client, Lock::Power), Option::Power), "client sees a locked option enabled");
	CHECK_TRUE(!optionShownEnabled(locked(host, Lock::Power), Option::Power), "host sees it disabled");

	// allPlayersOnSameTeam: the team, MAX_PLAYERS for no players, -1 for several teams
	CHECK_TRUE(allPlayersOnSameTeam(host, -1) == -1, "two teams");
	CHECK_TRUE(allPlayersOnSameTeam(host, CLIENT) == 0, "without the client, all on team 0");
	{
		State s = onlineHost();
		for (auto &slot : s.slots)
		{
			slot.human = false;
			slot.ai = AI_SLOT_OPEN;
		}
		CHECK_TRUE(allPlayersOnSameTeam(s, -1) == MAX_PLAYERS, "no players");
		s.slots[1] = human(1, MAX_PLAYERS + 3, 1);
		CHECK_TRUE(allPlayersOnSameTeam(s, -1) == MAX_PLAYERS, "a team past MAX_PLAYERS reads as no players, as it always has");
	}
	CHECK_TRUE(allPlayersOnSameTeam(skirmish(), -1) == -1, "free for all: everyone is their own team");
}

// MARK: - Equivalence with the legacy checks

struct Rng
{
	uint64_t state;
	explicit Rng(uint64_t seed) : state(seed) { }
	uint32_t next()
	{
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		return static_cast<uint32_t>(state >> 16);
	}
	uint32_t below(uint32_t n) { return next() % n; }
	bool chance(uint32_t percent) { return below(100) < percent; }
};

static State randomRoom(Rng &rng)
{
	State s;
	s.maxPlayers = 2 + rng.below(9); // 2 to 10
	s.isHost = rng.chance(50);
	s.hostSide = s.isHost ? rng.chance(95) : rng.chance(10);
	s.online = rng.chance(75);
	s.multiPlayer = rng.chance(90);
	s.joining = rng.chance(90);
	s.challenge = rng.chance(15);
	s.blindMode = static_cast<BLIND_MODE>(rng.below(static_cast<uint32_t>(BLIND_MODE_MAX) + 1));
	if (rng.chance(50))
	{
		s.blindMode = BLIND_MODE::NONE;
	}
	s.teamsSetBeforeGame = rng.chance(60);
	s.mapHasScavengers = rng.chance(50);
	s.locks.scavengers = rng.chance(30);
	s.locks.alliances = rng.chance(30);
	s.locks.teams = rng.chance(30);
	s.locks.power = rng.chance(30);
	s.locks.difficulty = rng.chance(30);
	s.locks.ai = rng.chance(30);
	s.locks.position = rng.chance(30);
	s.locks.bases = rng.chance(30);
	s.locks.spectators = rng.chance(30);
	s.locks.name = rng.chance(30);
	s.locks.readyBeforeFull = rng.chance(30);
	s.openSpectatorSlots = rng.chance(50) ? 0 : rng.below(4);
	s.canOpenSpectatorSlot = rng.chance(50);

	for (uint32_t i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		Slot &slot = s.slots[i];
		const bool playerSlot = i < MAX_PLAYERS;
		slot.human = rng.chance(playerSlot ? 45 : 20);
		const int8_t ais[] = {AI_SLOT_OPEN, AI_SLOT_CLOSED, 0, 1, 2};
		slot.ai = ais[rng.below(5)];
		slot.spectator = rng.chance(playerSlot ? 10 : 70);
		slot.admin = rng.chance(10);
		slot.ready = rng.chance(40);
		slot.team = static_cast<int32_t>(rng.below(s.maxPlayers));
		if (rng.chance(3))
		{
			slot.team = static_cast<int32_t>(rng.below(MAX_PLAYERS + 4)); // out of range now and then
		}
		else if (rng.chance(2))
		{
			slot.team = -1; // and negative
		}
		slot.position = playerSlot ? static_cast<int32_t>(rng.below(MAX_PLAYERS)) : static_cast<int32_t>(i);
		if (rng.chance(3))
		{
			slot.position = -1;
		}
		slot.colour = static_cast<int32_t>(rng.below(16));
		slot.freeChat = rng.chance(80);
	}

	// Mostly yourself in a human slot, and the host's index anywhere (often your own when you host)
	s.self = rng.below(MAX_CONNECTED_PLAYERS);
	if (rng.chance(80))
	{
		s.slots[s.self].human = true;
	}
	s.hostPlayer = rng.chance(60) ? rng.below(MAX_PLAYERS) : rng.below(MAX_CONNECTED_PLAYERS);
	if (s.isHost && rng.chance(70))
	{
		s.hostPlayer = s.self;
	}
	return s;
}

static std::string describe(const State &s)
{
	char buf[256];
	snprintf(buf, sizeof(buf), "self %u host %u isHost %d hostSide %d online %d mp %d joining %d challenge %d blind %d teams %d max %u",
		s.self, s.hostPlayer, s.isHost, s.hostSide, s.online, s.multiPlayer, s.joining, s.challenge,
		static_cast<int>(s.blindMode), s.teamsSetBeforeGame, s.maxPlayers);
	return buf;
}

static void runEquivalence()
{
	Rng rng(0x5eed2100u);
	const int rooms = 20000;
	for (int n = 0; n < rooms; ++n)
	{
		const State s = randomRoom(rng);
		const std::string room = describe(s);
		const char *r = room.c_str();

		CHECK_TRUE(isHostOrAdmin(s) == legacy::isHostOrAdmin(s), "isHostOrAdmin: %s", r);
		CHECK_TRUE(hasOpenPlayerSlot(s) == legacy::multiplayHasOpenPlayerSlot(s), "hasOpenPlayerSlot: %s", r);
		CHECK_TRUE(allPlayersOnSameTeam(s, -1) == legacy::allPlayersOnSameTeam(s, -1), "allPlayersOnSameTeam: %s", r);
		CHECK_TRUE(static_cast<bool>(canCheckReady(s)) == legacy::multiplayPlayersCanCheckReady(s), "canCheckReady: %s", r);
		CHECK_TRUE(seesTrueIdentities(s) == legacy::showsPlayerId(s), "seesTrueIdentities: %s", r);
		CHECK_TRUE(seesOtherPlayers(s) == legacy::showsRoom(s), "seesOtherPlayers: %s", r);
		CHECK_TRUE(seesAIDescriptions(s) == legacy::showsAIDescription(s), "seesAIDescriptions: %s", r);
		CHECK_TRUE(static_cast<bool>(canSendFreeChat(s)) == legacy::chatEnabled(s), "canSendFreeChat: %s", r);
		CHECK_TRUE(static_cast<bool>(canStartHosting(s)) == legacy::showHostButton(s), "canStartHosting: %s", r);

		const std::pair<Option, bool> lockable[] = {
			{Option::Scavengers, s.locks.scavengers},
			{Option::Alliances, s.locks.alliances},
			{Option::Power, s.locks.power},
			{Option::Bases, s.locks.bases},
		};
		for (const auto &o : lockable)
		{
			CHECK_TRUE(static_cast<bool>(canChangeOption(s, o.first)) == (legacy::optionCanChoose(s, o.second) || adminRequests::changesOption(s, o.second)), "canChangeOption %d: %s", static_cast<int>(o.first), r);
			CHECK_TRUE(optionShownEnabled(s, o.first) == legacy::optionEnabled(s, o.second), "optionShownEnabled %d: %s", static_cast<int>(o.first), r);
		}
		if (!s.challenge)
		{
			// The tech level row and the randomize item only exist outside challenges
			CHECK_TRUE(static_cast<bool>(canChangeOption(s, Option::TechLevel)) == s.hostSide, "tech level: %s", r);
			CHECK_TRUE(static_cast<bool>(canChangeOption(s, Option::Randomize)) == s.hostSide, "randomize: %s", r);
		}

		for (uint32_t i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
		{
			const auto flags = legacy::teamChooserFlags(s, i);
			CHECK_TRUE(static_cast<bool>(canEditSlot(s, i)) == legacy::canChooseTeamFor(s, i), "canEditSlot %u: %s", i, r);
			const bool teamMenu = legacy::teamMenuOpens(s, i) || adminRequests::teamMenuOpens(s, i);
			CHECK_TRUE(static_cast<bool>(canOpenTeamMenu(s, i)) == teamMenu, "canOpenTeamMenu %u: %s", i, r);
			CHECK_TRUE(blockedTeam(s, i) == flags.disallow, "blockedTeam %u: %s", i, r);
			CHECK_TRUE(isSpectatorOnlySlot(s, i) == legacy::isSpectatorOnlySlot(s, i), "isSpectatorOnlySlot %u: %s", i, r);
			if (teamMenu)
			{
				// Inside the team menu, each control as the menu showed it
				CHECK_TRUE(static_cast<bool>(canChangeTeam(s, i)) == flags.canChangeTeams, "canChangeTeam %u: %s", i, r);
				CHECK_TRUE(static_cast<bool>(canKick(s, i)) == (flags.canKickPlayer || adminRequests::kicks(s, i)), "canKick %u: %s", i, r);
				CHECK_TRUE(static_cast<bool>(canMoveToSpectators(s, i)) == flags.displayMoveToSpectatorsButton, "canMoveToSpectators %u: %s", i, r);
				CHECK_TRUE(static_cast<bool>(canMoveToPlayers(s, i)) == flags.displayMoveToPlayersButton, "canMoveToPlayers %u: %s", i, r);
				for (uint32_t team = 0; team < MAX_PLAYERS + 1; ++team)
				{
					const bool offered = flags.canChangeTeams && team < s.maxPlayers && static_cast<int>(team) != flags.disallow;
					CHECK_TRUE(static_cast<bool>(canChooseTeam(s, i, team)) == offered, "canChooseTeam %u %u: %s", i, team, r);
				}
			}
			else
			{
				// A closed menu offers nothing: no rule may allow more
				for (uint32_t team = 0; team < MAX_PLAYERS; ++team)
				{
					CHECK_TRUE(!canChooseTeam(s, i, team) || legacy::canChooseTeamFor(s, i), "canChooseTeam outside the menu %u: %s", i, r);
				}
			}

			CHECK_TRUE(static_cast<bool>(canChangeColour(s, i)) == legacy::colourMenuOpens(s, i), "canChangeColour %u: %s", i, r);
			CHECK_TRUE(static_cast<bool>(canTakeColourFrom(s, i)) == legacy::safeToUseColour(s, s.self, i), "canTakeColourFrom %u: %s", i, r);

			auto targets = slotMoveTargets(s, i);
			auto legacyTargets = legacy::validPlayerIdxTargetsForPlayerPositionMove(s, i);
			CHECK_TRUE(std::set<uint32_t>(targets.begin(), targets.end()) == legacyTargets, "slotMoveTargets %u: %s", i, r);

			for (int secondary = 0; secondary < 2; ++secondary)
			{
				CHECK_TRUE(playerRowClick(s, i, secondary != 0) == legacy::playerInfoClick(s, i, secondary != 0), "playerRowClick %u %d: %s", i, secondary, r);
			}
			const bool slotMenu = legacy::playerInfoClick(s, i, false) == RowClick::OpenSlotMenu;
			CHECK_TRUE(static_cast<bool>(canMoveSlot(s, i)) == slotMenu, "canMoveSlot %u: %s", i, r);
			for (uint32_t target = 0; target < MAX_CONNECTED_PLAYERS; ++target)
			{
				const bool offered = slotMenu && legacyTargets.count(target) > 0;
				CHECK_TRUE(static_cast<bool>(canMoveSlotTo(s, i, target)) == offered, "canMoveSlotTo %u %u: %s", i, target, r);
				CHECK_TRUE(static_cast<bool>(canSwapSpectatorIntoSlot(s, i, target)) == legacy::swapRowClick(s, i, target), "canSwapSpectatorIntoSlot %u %u: %s", i, target, r);
				if (legacy::playerInfoClick(s, i, true) == RowClick::CopyAIToOthers)
				{
					CHECK_TRUE(isAICopyTarget(s, i, target) == legacy::aiCopyTarget(s, i, target), "isAICopyTarget %u %u: %s", i, target, r);
				}
			}

			const bool aiMenu = legacy::playerInfoClick(s, i, false) == RowClick::OpenAIMenu;
			if (aiMenu)
			{
				const auto c = aiSlotChoices(s, i);
				const auto l = legacy::aiChooserButtons(s, i);
				CHECK_TRUE(c.open == l.open && c.closed == l.closed && c.spectator == l.spectator && c.ais == l.ais, "aiSlotChoices %u: %s", i, r);
				CHECK_TRUE(static_cast<bool>(canChangeAI(s, i)), "canChangeAI where the AI menu opens %u: %s", i, r);
			}
			CHECK_TRUE(!canCopyAIToOthers(s, i) || legacy::playerInfoClick(s, i, true) == RowClick::CopyAIToOthers || legacy::playerInfoClick(s, i, true) == RowClick::CopyPlayerId || slotMenu,
				"canCopyAIToOthers allows no more than the right click %u: %s", i, r);

			CHECK_TRUE(static_cast<bool>(canChangeDifficulty(s, i)) == legacy::difficultyClick(s, i), "canChangeDifficulty %u: %s", i, r);
			for (int ready = 0; ready < 2; ++ready)
			{
				CHECK_TRUE(static_cast<bool>(canSetReady(s, i, ready != 0)) == legacy::readyClick(s, i), "canSetReady %u: %s", i, r);
			}
		}
	}
	std::printf("Compared the rules with the legacy checks in %d random rooms\n", rooms);
}

int main()
{
	runScenarios();
	runEquivalence();
	if (failures)
	{
		std::printf("%d of %d checks failed\n", failures, checks);
		return 1;
	}
	std::printf("All %d checks passed\n", checks);
	return 0;
}
