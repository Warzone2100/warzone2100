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
 *  The lobby's actions, checked against the lobby rules (multilobbyrules.h) before they're sent.
 *
 *  Each function takes a snapshot of the room, asks its rule, and only then makes the request the lobby has
 *  always made: the host applies it at once, a client asks the host, and the host's handler checks it again.
 *  A refused action changes nothing, logs why, and returns false (or nullopt). The host's own clicks are checked
 *  nowhere else.
 *
 *  These functions only send the request. What a screen does around it (resetting Ready, notices, closing a
 *  menu) stays with the screen.
 */

#ifndef __INCLUDED_SRC_MULTILOBBYACTIONS_H__
#define __INCLUDED_SRC_MULTILOBBYACTIONS_H__

#include "multilobbyrules.h"
#include "lib/netplay/netplay.h"
#include "lib/framework/displayname.h"

#include <cstdint>

/// The room as it is now, from this computer
LobbyRules::State currentLobbyRulesState();
/// Host: the room as it is now, from the slot of a player who asks for an admin's action. They're an admin only if
/// their identity is a verified admin's (lobbyCommandSenderHasAdminPrivs()).
LobbyRules::State lobbyRulesStateForAdmin(uint32_t player);

/// Logs a refused action at LOG_INFO and returns false (for screens that check a rule themselves)
bool lobbyActionAllowed(const LobbyRules::Result &result, const char *action, uint32_t slot);

// MARK: - Slots

/// Put the slot's player on `team` (canChooseTeam)
bool lobbyRequestTeam(uint32_t slot, uint32_t team);
/// Move the slot's player to the slot `targetSlot` (canMoveSlotTo)
bool lobbyRequestSlotMove(uint32_t slot, uint32_t targetSlot);
/// Whether the slot's player may have the color `colour`: canChangeColour, then canTakeColourFrom its holder
LobbyRules::Result lobbyColourRule(const LobbyRules::State &state, uint32_t slot, uint32_t colour);
/// Give the slot's player the color `colour`, swapping with whoever has it (lobbyColourRule)
bool lobbyRequestColour(uint32_t slot, uint32_t colour);
/// Give the slot's player the faction `faction` (canChangeFaction)
bool lobbyRequestFaction(uint32_t slot, uint8_t faction);
/// Check or clear Ready for the slot (canSetReady)
bool lobbyRequestReady(uint32_t slot, bool ready);
/// Kick or ban the slot's player, with the lobby's usual message to them (canKick). An admin asks the host.
bool lobbyKickPlayer(uint32_t slot, bool ban);

// MARK: - Spectators

/// Host: move the slot's player to a spectator slot now. Returns their new slot (canMoveToSpectators)
optional<uint32_t> lobbyHostMovePlayerToSpectators(uint32_t slot);
/// Client: ask the host to move you to the spectators or the players. Host: ask a spectator to play.
/// (canMoveToSpectators, canMoveToPlayers)
bool lobbyRequestSpectatorMove(uint32_t slot, bool toSpectators);
/// Host: swap the spectator into the player slot `targetSlot`, which is not open, and set `targetSlot` to the slot
/// they end up in, as NETmoveSpectatorToPlayerSlot() does (canSwapSpectatorIntoSlot)
optional<SpectatorToPlayerMoveResult> lobbyHostSwapSpectatorIntoSlot(uint32_t spectator, optional<uint32_t> &targetSlot);
/// Host: open one more spectator seat (canChangeSpectatorSeats)
bool lobbyOpenSpectatorSeat();
/// Host: close the spectator seat `slot`, which nobody holds (canChangeSpectatorSeats)
bool lobbyCloseSpectatorSeat(uint32_t slot);

// MARK: - AIs (host)

enum class LobbyEmptySlot : uint8_t
{
	Open,            ///< Humans may join
	Closed,          ///< Unused
	OpenToSpectators ///< Spectators may join
};
/// Take the AI out of the slot and leave it open or closed (canChangeAI, aiSlotChoices)
bool lobbySetSlotEmpty(uint32_t slot, LobbyEmptySlot kind);
/// Put the AI `aiIndex` in the slot (canChangeAI, aiSlotChoices)
bool lobbySetSlotAI(uint32_t slot, int8_t aiIndex);
/// Copy the slot's AI and difficulty to every other AI slot (canCopyAIToOthers)
bool lobbyCopyAIToOthers(uint32_t slot);
/// Set the AI's difficulty (canChangeDifficulty)
bool lobbySetDifficulty(uint32_t slot, AIDifficulty difficulty);

// MARK: - Game options

/// Set a match option (canSetOption). The host sets it at once. An admin asks the host for the options they may change.
bool lobbySetScavengers(uint8_t value);
bool lobbySetAlliances(uint8_t value);
bool lobbySetPower(uint32_t value);
bool lobbySetBases(uint8_t value);
bool lobbySetTechLevel(uint32_t value);
/// Set the unit limit the host asks for (canSetUnitLimit), which the game uses within the cap for the slots in use
bool lobbySetUnitLimit(uint32_t value);

/// A game name: ASCII punctuation as removeWildcards() leaves it, and at most the 59 bytes it keeps
static constexpr DisplayNameLimits GAME_NAME_LIMITS = {59, 59, 3, true, false};

/// Rename the game (canChangeOption GameName), sanitized to GAME_NAME_LIMITS. False if refused, empty or unchanged
bool lobbySetGameName(const char *name);
/// Require the password to join, or none if it's empty (canChangeOption Password)
bool lobbySetPassword(const char *password);

// MARK: - Chat

/// Switch the slot's player between free chat and Quick Chat only (canSetFreeChat). The host changes it at once.
/// An admin sends the host the /mute or /unmute lobby command, which the host checks as it always has.
bool lobbySetFreeChat(uint32_t slot, bool freeChat);
/// Host: the free chat new players start with (canSetEveryonesFreeChat)
bool lobbySetNewPlayersFreeChat(bool freeChat);
/// Host: free chat or Quick Chat only for everyone here now and for new players (canSetEveryonesFreeChat)
bool lobbySetEveryonesFreeChat(bool freeChat);

#endif // __INCLUDED_SRC_MULTILOBBYACTIONS_H__
