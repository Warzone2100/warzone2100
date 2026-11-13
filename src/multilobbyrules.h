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
 *  The lobby's permission rules: who may change which setting of which slot, given the state of the room.
 *
 *  Every function here is a pure query over a LobbyRules::State snapshot: nothing reads the game's globals or
 *  changes anything. currentLobbyRulesState() (multilobbyactions.h) takes the snapshot from the game.
 *
 *  The rules describe what the lobby UI offers. The host's network handlers (recvTeamRequest and the others in
 *  multiint.cpp) check every client request on their own, and the lobby command path (multilobbycommands.cpp)
 *  checks admins on its own.
 *
 *  A Result says whether something is allowed and, if not, why.
 */

#ifndef __INCLUDED_SRC_MULTILOBBYRULES_H__
#define __INCLUDED_SRC_MULTILOBBYRULES_H__

#include "multiplaydefs.h"

#include <array>
#include <cstdint>
#include <vector>

namespace LobbyRules
{

/// The values of PLAYER::ai for an empty slot (multiint.h's AI_OPEN and AI_CLOSED)
constexpr int8_t AI_SLOT_OPEN = -2;
constexpr int8_t AI_SLOT_CLOSED = -1;

enum class Reason : uint8_t
{
	Allowed = 0,
	InvalidSlot,         ///< The slot index is out of range, or not a slot the screen shows
	NotYourSlot,         ///< Someone else's slot, and you're neither the host nor an admin
	HostOnly,            ///< Only the host can do this
	HostOrAdminOnly,     ///< Only the host or an admin can do this
	NotHostSide,         ///< You joined someone else's game: its options belong to the host
	Locked,              ///< The host, or the game's configuration, locked it (Result::lock says which)
	Challenge,           ///< The challenge fixes it
	BlindSimpleLobby,    ///< Players don't see the room in a blind simple lobby
	BlindMode,           ///< Not available in a blind lobby or blind game
	TeamsNotUsed,        ///< The alliance setting doesn't set teams before the game
	IsSpectator,         ///< The slot is a spectator
	NotSpectator,        ///< The slot isn't a spectator
	SpectatorOnlySlot,   ///< The slot is a spectator-only slot
	NotHuman,            ///< No connected human in the slot
	IsHuman,             ///< A human is in the slot (AI settings need a slot without one)
	NotAI,               ///< The slot isn't an AI
	TargetIsHost,        ///< The host's own slot can't be the target
	TargetIsSelf,        ///< Your own slot can't be the target
	HeldByPlayer,        ///< Another human holds it
	NoSlotsToMoveTo,     ///< No slot you could move to
	NoSpectatorSlots,    ///< No spectator slot is free, and none can be opened
	NotOffered,          ///< Not one of the choices the lobby offers
	OneTeam,             ///< Would put every player on one team, or everyone already is
	Offline,             ///< Needs a network game
	Muted,               ///< The host set you to Quick Chat only
	OpenSlots,           ///< Ready waits until the open slots are filled (Lock::ReadyBeforeFull)
	SpectatorsStayReady, ///< Spectators can't take back Ready
	AlreadyHosting,      ///< The game is already hosted
	NoScavengersOnMap,   ///< The map has no scavengers
	TargetIsAdmin,       ///< An admin can't target another admin
};

/// The lockable settings (MultiplayOptionsLocked)
enum class Lock : uint8_t
{
	None = 0,
	Scavengers,
	Alliances,
	Teams,
	Power,
	Difficulty,
	AI,
	Position,
	Bases,
	Spectators,
	Name,
	ReadyBeforeFull,
	UnitLimit,
};

struct Result
{
	bool allowed = true;
	Reason reason = Reason::Allowed;
	Lock lock = Lock::None;

	explicit operator bool() const { return allowed; }

	static Result ok() { return Result(); }
	static Result no(Reason reason, Lock lock = Lock::None)
	{
		Result result;
		result.allowed = false;
		result.reason = reason;
		result.lock = lock;
		return result;
	}
};

/// Untranslated names, for logs and tests
const char *reasonName(Reason reason);
const char *lockName(Lock lock);

/// One entry of NetPlay.players, as far as the rules need it
struct Slot
{
	bool human = false;              ///< PLAYER::allocated: a connected human
	int8_t ai = AI_SLOT_CLOSED;      ///< PLAYER::ai: an AI index, or AI_SLOT_OPEN / AI_SLOT_CLOSED
	bool spectator = false;          ///< PLAYER::isSpectator
	bool admin = false;              ///< PLAYER::isAdmin
	bool ready = false;              ///< PLAYER::ready
	int32_t team = 0;                ///< PLAYER::team
	int32_t position = 0;            ///< PLAYER::position
	int32_t colour = 0;              ///< getPlayerColour(): 0 for slots from MAX_PLAYERS up
	bool freeChat = true;            ///< ingame.hostChatPermissions: false when the host set Quick Chat only
};

/// MultiplayOptionsLocked
struct Locks
{
	bool scavengers = false;
	bool alliances = false;
	bool teams = false;
	bool power = false;
	bool difficulty = false;
	bool ai = false;
	bool position = false;
	bool bases = false;
	bool spectators = false;
	bool name = false;
	bool readyBeforeFull = false;
	bool cheats = false;
	bool unitLimit = false;
};

/// The room, seen from one computer
struct State
{
	uint32_t self = 0;                     ///< selectedPlayer: whose screen this is
	uint32_t hostPlayer = 0;               ///< NetPlay.hostPlayer
	bool isHost = false;                   ///< NetPlay.isHost: this computer hosts (also in a one-player skirmish)
	bool hostSide = false;                 ///< ingame.side == HOST_OR_SINGLEPLAYER: also before hosting starts
	bool online = false;                   ///< NetPlay.bComms
	bool multiPlayer = false;              ///< bMultiPlayer
	bool joining = false;                  ///< ingame.localJoiningInProgress: still in the lobby
	bool challenge = false;                ///< challengeActive
	BLIND_MODE blindMode = BLIND_MODE::NONE;
	bool teamsSetBeforeGame = false;       ///< alliancesSetTeamsBeforeGame(game.alliance)
	uint32_t maxPlayers = 0;               ///< game.maxPlayers
	bool mapHasScavengers = false;         ///< game.mapHasScavengers
	Locks locks;
	uint32_t openSpectatorSlots = 0;       ///< NETGameGetSpectatorInfo().availableSpectatorSlots()
	bool canOpenSpectatorSlot = false;     ///< NETcanOpenNewSpectatorSlot()
	std::array<Slot, MAX_CONNECTED_PLAYERS> slots;
};

// MARK: - Who is who

bool isValidSlot(uint32_t slot);
/// You host, or the host made you an admin (isHostOrAdmin())
bool isHostOrAdmin(const State &state);
/// You're an admin in a network game someone else hosts. You ask the host for the host's actions that admins
/// may take, and the host checks them with these rules as seen from your slot.
bool isAdminClient(const State &state);
/// The slot is the host's or an admin's
bool isPlayerHostOrAdmin(const State &state, uint32_t slot);
/// A slot only spectators can take (isSpectatorOnlySlot())
bool isSpectatorOnlySlot(const State &state, uint32_t slot);
/// An open player slot on the map, waiting for a human
bool hasOpenPlayerSlot(const State &state);
/// The team every player is on, MAX_PLAYERS if there are no players, or -1 if they're on more than one team.
/// Spectators and closed or open slots don't count, nor does the slot `except`. Without teams set before the
/// game, each player is their own team.
int allPlayersOnSameTeam(const State &state, int except);
/// A network game, or a client still joining one (as the lobby's player rows define it)
bool isTrueMultiplayerMode(const State &state);

// MARK: - What blind modes hide

/// False for a player in a blind simple lobby, who sees a waiting room instead of the other players
bool seesOtherPlayers(const State &state);
/// True when nothing is hidden: no blind mode, or a host watching from a spectator slot. Player IDs, actual
/// ping times and the players' medals show only then.
bool seesTrueIdentities(const State &state);
/// Whether the tooltip of an AI slot describes the AI
bool seesAIDescriptions(const State &state);

// MARK: - Teams, kicks and spectators (the team menu)

/// The slot's team, color and slot menus may open for you: your own slot, or any slot if you're the host or
/// an admin. Not for players in a blind simple lobby.
Result canEditSlot(const State &state, uint32_t slot);
/// You may pick a team for the slot
Result canChangeTeam(const State &state, uint32_t slot);
/// The team the team menu leaves out, because choosing it would put every player on one team (-1 for none).
/// The host and admins of a network game may choose any team.
int blockedTeam(const State &state, uint32_t slot);
/// You may move the slot to `team`
Result canChooseTeam(const State &state, uint32_t slot, uint32_t team);
/// You may kick or ban the slot's player. An admin may kick any human but the host and other admins.
Result canKick(const State &state, uint32_t slot);
/// You may move the slot's player to the spectators (yourself: ask the host to)
Result canMoveToSpectators(const State &state, uint32_t slot);
/// You may move the slot's spectator to the players (yourself: ask the host to, the host: ask the spectator)
Result canMoveToPlayers(const State &state, uint32_t slot);
/// Moving the slot to the players asks its spectator first (when the host asks someone else)
bool moveToPlayersAsksSpectator(const State &state, uint32_t slot);
/// The team menu opens for the slot: it has a team choice, a kick or a spectator move to offer
Result canOpenTeamMenu(const State &state, uint32_t slot);

// MARK: - Color and faction

/// The color and faction menu opens for the slot
Result canChangeColour(const State &state, uint32_t slot);
/// You may take the color `holder` has now (the color menu lists the colors by the slot holding them)
Result canTakeColourFrom(const State &state, uint32_t holder);
/// The faction choice shares the color menu
Result canChangeFaction(const State &state, uint32_t slot);

// MARK: - Slots

/// The slots the slot's player may move to, in slot order
std::vector<uint32_t> slotMoveTargets(const State &state, uint32_t slot);
/// The slot menu opens for the slot
Result canMoveSlot(const State &state, uint32_t slot);
/// You may move the slot's player to the slot `target`
Result canMoveSlotTo(const State &state, uint32_t slot, uint32_t target);
/// The host may swap the spectator into the player slot `target` (when no player slot is open)
Result canSwapSpectatorIntoSlot(const State &state, uint32_t spectator, uint32_t target);

// MARK: - AIs

/// You may change who is in the slot: an AI, open or closed
Result canChangeAI(const State &state, uint32_t slot);
/// You may copy the slot's AI and difficulty to every other AI
Result canCopyAIToOthers(const State &state, uint32_t slot);
/// Copying the AI in `source` changes the slot `target`
bool isAICopyTarget(const State &state, uint32_t source, uint32_t target);
/// What the AI menu offers for a slot
struct AISlotChoices
{
	bool open = false;       ///< "Open" (humans may join)
	bool closed = true;      ///< "Closed"
	bool spectator = false;  ///< "Spectator" (spectators may join)
	bool ais = false;        ///< The list of AIs
};
AISlotChoices aiSlotChoices(const State &state, uint32_t slot);
/// You may change the AI's difficulty
Result canChangeDifficulty(const State &state, uint32_t slot);

/// What a click on a player row's name does
enum class RowClick : uint8_t
{
	None,
	CopyPlayerId,      ///< A right click on a human: copy their player ID
	OpenSlotMenu,
	OpenAIMenu,
	CopyAIToOthers,    ///< A right click on an AI slot
};
RowClick playerRowClick(const State &state, uint32_t slot, bool secondaryClick);

// MARK: - Ready

/// Players may check Ready at all (multiplayPlayersCanCheckReady())
Result canCheckReady(const State &state);
/// The slot's Ready box responds to your click
Result canToggleReady(const State &state, uint32_t slot);
/// You may send `ready` for the slot: its Ready box shows and responds to your click
Result canSetReady(const State &state, uint32_t slot, bool ready);

// MARK: - Game options

enum class Option : uint8_t
{
	Scavengers,
	Alliances,
	Power,
	Bases,
	TechLevel,
	Map,
	Randomize,
	GameName,
	Password,
	StructureLimits,
	UnitLimit,
};
Lock lockFor(Option option);
/// The highest value the lobby offers for each match option (multiplay.h and ai.h). They start at 0, and the
/// tech level starts at 1.
constexpr int SCAVENGERS_MAX = 2;
constexpr int ALLIANCES_MAX = 3;
constexpr int POWER_MAX = 2;
constexpr int BASES_MAX = 2;
constexpr int TECHNOLOGY_MIN = 1;
constexpr int TECHNOLOGY_MAX = 4;
/// An admin may change the options that can be locked (scavengers, alliances, power and bases) while they aren't
/// locked. The other options stay with the host (the unit limit too, which can be locked).
bool adminMayChangeOption(Option option);
/// You may change the option
Result canChangeOption(const State &state, Option option);
/// The option's buttons look enabled. Clients see them enabled, to star the values they'd like.
bool optionShownEnabled(const State &state, Option option);
/// You may set scavengers on or off
Result canSetScavengers(const State &state, bool on);
/// You may set the match option (scavengers, alliances, power, bases or tech level) to `value`, one of the values
/// the lobby offers (canSetScavengers for scavengers, else canChangeOption)
Result canSetOption(const State &state, Option option, int value);
/// You may set the unit limit to `value` (from UNIT_LIMIT_MIN to UNIT_LIMIT_MAX)
Result canSetUnitLimit(const State &state, int value);

// MARK: - Names and chat

/// You may type free chat (otherwise only Quick Chat and messages to the host)
Result canSendFreeChat(const State &state);
/// You may switch the slot's player between free chat and Quick Chat only
Result canSetFreeChat(const State &state, uint32_t slot);
/// You may set free chat for everyone in the room at once, and the free chat new players start with
Result canSetEveryonesFreeChat(const State &state);
/// You may tell the room you stepped away (Be right back, Away), or that you're back
Result canSetPresence(const State &state);

// MARK: - Hosting

/// The Host Game button shows
Result canStartHosting(const State &state);
/// You may change which settings are locked
Result canChangeLocks(const State &state);
/// You may open more spectator seats, or close an empty one
Result canChangeSpectatorSeats(const State &state);

} // namespace LobbyRules

#endif // __INCLUDED_SRC_MULTILOBBYRULES_H__
