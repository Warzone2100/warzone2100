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

#include "multilobbyactions.h"

#include "lib/framework/frame.h"
#include "lib/netplay/netplay.h"

#include "ai.h"
#include "challenge.h"
#include "component.h"
#include "loadsave.h"
#include "multiint.h"
#include "multilobbycommands.h"
#include "multiplay.h"

#include <algorithm>
#include <string>

static_assert(LobbyRules::AI_SLOT_OPEN == AI_OPEN, "AI_SLOT_OPEN must match AI_OPEN");
static_assert(LobbyRules::AI_SLOT_CLOSED == AI_CLOSED, "AI_SLOT_CLOSED must match AI_CLOSED");

LobbyRules::State currentLobbyRulesState()
{
	LobbyRules::State state;
	state.self = selectedPlayer;
	state.hostPlayer = NetPlay.hostPlayer;
	state.isHost = NetPlay.isHost;
	state.hostSide = (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER);
	state.online = NetPlay.bComms;
	state.multiPlayer = bMultiPlayer;
	state.joining = ingame.localJoiningInProgress;
	state.challenge = challengeActive;
	state.blindMode = game.blindMode;
	state.teamsSetBeforeGame = alliancesSetTeamsBeforeGame(game.alliance);
	state.maxPlayers = game.maxPlayers;
	state.mapHasScavengers = game.mapHasScavengers;

	const MultiplayOptionsLocked &locked = getLockedOptions();
	state.locks.scavengers = locked.scavengers;
	state.locks.alliances = locked.alliances;
	state.locks.teams = locked.teams;
	state.locks.power = locked.power;
	state.locks.difficulty = locked.difficulty;
	state.locks.ai = locked.ai;
	state.locks.position = locked.position;
	state.locks.bases = locked.bases;
	state.locks.spectators = locked.spectators;
	state.locks.name = locked.name;
	state.locks.readyBeforeFull = locked.readybeforefull;
	state.locks.cheats = locked.cheats;
	state.locks.unitLimit = locked.unitLimit;

	state.openSpectatorSlots = NETGameGetSpectatorInfo().availableSpectatorSlots();
	state.canOpenSpectatorSlot = NetPlay.isHost && NETcanOpenNewSpectatorSlot();

	const size_t count = std::min<size_t>(state.slots.size(), NetPlay.players.size());
	for (size_t i = 0; i < count; ++i)
	{
		const PLAYER &player = NetPlay.players[i];
		LobbyRules::Slot &slot = state.slots[i];
		slot.human = player.allocated;
		slot.ai = player.ai;
		slot.spectator = player.isSpectator;
		slot.admin = player.isAdmin;
		slot.ready = player.ready;
		slot.team = player.team;
		slot.position = player.position;
		slot.colour = getPlayerColour(static_cast<UDWORD>(i));
		slot.freeChat = ingame.hostChatPermissions[i];
	}
	return state;
}

LobbyRules::State lobbyRulesStateForAdmin(uint32_t player)
{
	LobbyRules::State state = currentLobbyRulesState();
	state.self = player;
	state.isHost = false;
	state.hostSide = false;
	state.canOpenSpectatorSlot = false;
	if (LobbyRules::isValidSlot(player))
	{
		state.slots[player].admin = lobbyCommandSenderHasAdminPrivs(player);
	}
	return state;
}

bool lobbyActionAllowed(const LobbyRules::Result &result, const char *action, uint32_t slot)
{
	if (result)
	{
		return true;
	}
	if (result.lock != LobbyRules::Lock::None)
	{
		debug(LOG_INFO, "Lobby: refused %s for slot %" PRIu32 ": %s (%s)", action, slot, LobbyRules::reasonName(result.reason), LobbyRules::lockName(result.lock));
	}
	else
	{
		debug(LOG_INFO, "Lobby: refused %s for slot %" PRIu32 ": %s", action, slot, LobbyRules::reasonName(result.reason));
	}
	return false;
}

// MARK: - Slots

bool lobbyRequestTeam(uint32_t slot, uint32_t team)
{
	if (!lobbyActionAllowed(LobbyRules::canChooseTeam(currentLobbyRulesState(), slot, team), "team change", slot))
	{
		return false;
	}
	return SendTeamRequest(static_cast<UBYTE>(slot), static_cast<UBYTE>(team));
}

bool lobbyRequestSlotMove(uint32_t slot, uint32_t targetSlot)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canMoveSlotTo(state, slot, targetSlot), "slot move", slot))
	{
		return false;
	}
	return SendPositionRequest(static_cast<UBYTE>(slot), static_cast<UBYTE>(state.slots[targetSlot].position));
}

LobbyRules::Result lobbyColourRule(const LobbyRules::State &state, uint32_t slot, uint32_t colour)
{
	const auto result = LobbyRules::canChangeColour(state, slot);
	if (!result)
	{
		return result;
	}
	// The color menu lists each color by the slot holding it, as changeColour() finds it
	for (uint32_t holder = 0; holder < MAX_PLAYERS; ++holder)
	{
		if (state.slots[holder].colour == static_cast<int32_t>(colour))
		{
			return LobbyRules::canTakeColourFrom(state, holder);
		}
	}
	return result;
}

bool lobbyRequestColour(uint32_t slot, uint32_t colour)
{
	if (!lobbyActionAllowed(lobbyColourRule(currentLobbyRulesState(), slot, colour), "colour change", slot))
	{
		return false;
	}
	return SendColourRequest(static_cast<UBYTE>(slot), static_cast<UBYTE>(colour));
}

bool lobbyRequestFaction(uint32_t slot, uint8_t faction)
{
	if (!lobbyActionAllowed(LobbyRules::canChangeFaction(currentLobbyRulesState(), slot), "faction change", slot))
	{
		return false;
	}
	return SendFactionRequest(static_cast<UBYTE>(slot), faction);
}

bool lobbyRequestReady(uint32_t slot, bool ready)
{
	if (!lobbyActionAllowed(LobbyRules::canSetReady(currentLobbyRulesState(), slot, ready), "ready change", slot))
	{
		return false;
	}
	return sendReadyRequest(static_cast<UBYTE>(slot), ready);
}

bool lobbyKickPlayer(uint32_t slot, bool ban)
{
	if (!lobbyActionAllowed(LobbyRules::canKick(currentLobbyRulesState(), slot), (ban) ? "ban" : "kick", slot))
	{
		return false;
	}
	if (!NetPlay.isHost)
	{
		return sendLobbyAdminActionRequest((ban) ? LobbyAdminAction::BanPlayer : LobbyAdminAction::KickPlayer, slot, 0);
	}
	if (ban)
	{
		kickPlayer(slot, _("The host has banned you from the game."), ERROR_KICKED, true);
	}
	else
	{
		kickPlayer(slot, _("The host has kicked you from the game."), ERROR_KICKED, false);
	}
	return true;
}

// MARK: - Spectators

optional<uint32_t> lobbyHostMovePlayerToSpectators(uint32_t slot)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canMoveToSpectators(state, slot), "move to spectators", slot))
	{
		return nullopt;
	}
	if (!lobbyActionAllowed(state.isHost ? LobbyRules::Result::ok() : LobbyRules::Result::no(LobbyRules::Reason::HostOnly), "move to spectators", slot))
	{
		return nullopt;
	}
	return NETmovePlayerToSpectatorOnlySlot(slot, true);
}

bool lobbyRequestSpectatorMove(uint32_t slot, bool toSpectators)
{
	const auto state = currentLobbyRulesState();
	const auto result = (toSpectators) ? LobbyRules::canMoveToSpectators(state, slot) : LobbyRules::canMoveToPlayers(state, slot);
	if (!lobbyActionAllowed(result, (toSpectators) ? "move to spectators" : "move to players", slot))
	{
		return false;
	}
	return SendPlayerSlotTypeRequest(slot, toSpectators);
}

optional<SpectatorToPlayerMoveResult> lobbyHostSwapSpectatorIntoSlot(uint32_t spectator, optional<uint32_t> &targetSlot)
{
	const auto result = (targetSlot.has_value()) ? LobbyRules::canSwapSpectatorIntoSlot(currentLobbyRulesState(), spectator, targetSlot.value()) : LobbyRules::Result::no(LobbyRules::Reason::InvalidSlot);
	if (!lobbyActionAllowed(result, "spectator swap", spectator))
	{
		return nullopt;
	}
	// NETmoveSpectatorToPlayerSlot() sets targetSlot to the slot the spectator ends up in
	return NETmoveSpectatorToPlayerSlot(spectator, targetSlot, true);
}

bool lobbyOpenSpectatorSeat()
{
	if (!lobbyActionAllowed(LobbyRules::canChangeSpectatorSeats(currentLobbyRulesState()), "open a spectator seat", selectedPlayer))
	{
		return false;
	}
	if (!NETopenNewSpectatorSlot())
	{
		return false;
	}
	netPlayersUpdated = true;
	return true;
}

bool lobbyCloseSpectatorSeat(uint32_t slot)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canChangeSpectatorSeats(state), "close a spectator seat", slot))
	{
		return false;
	}
	const bool emptySeat = LobbyRules::isSpectatorOnlySlot(state, slot) && slot != PLAYER_FEATURE
		&& NetPlay.players[slot].isSpectator && NetPlay.players[slot].ai == AI_OPEN && !NetPlay.players[slot].allocated
		&& !(game.mapHasScavengers && NetPlay.players[slot].position == scavengerSlot());
	if (!lobbyActionAllowed(emptySeat ? LobbyRules::Result::ok() : LobbyRules::Result::no(LobbyRules::Reason::NotOffered), "close a spectator seat", slot))
	{
		return false;
	}
	NetPlay.players[slot].ai = AI_CLOSED;
	NetPlay.players[slot].isSpectator = false;
	NETBroadcastPlayerInfo(slot);
	netPlayersUpdated = true;
	return true;
}

// MARK: - AIs

bool lobbySetSlotEmpty(uint32_t slot, LobbyEmptySlot kind)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canChangeAI(state, slot), "slot change", slot))
	{
		return false;
	}
	const auto choices = LobbyRules::aiSlotChoices(state, slot);
	const bool offered = (kind == LobbyEmptySlot::Open && choices.open)
		|| (kind == LobbyEmptySlot::Closed && choices.closed)
		|| (kind == LobbyEmptySlot::OpenToSpectators && choices.spectator);
	if (!lobbyActionAllowed(offered ? LobbyRules::Result::ok() : LobbyRules::Result::no(LobbyRules::Reason::NotOffered), "slot change", slot))
	{
		return false;
	}
	switch (kind)
	{
	case LobbyEmptySlot::Closed:
		multiLobbyHostSetSlotEmpty(slot, AI_CLOSED, false);
		break;
	case LobbyEmptySlot::Open:
		multiLobbyHostSetSlotEmpty(slot, AI_OPEN, false);
		break;
	case LobbyEmptySlot::OpenToSpectators:
		multiLobbyHostSetSlotEmpty(slot, AI_OPEN, true);
		break;
	}
	return true;
}

bool lobbySetSlotAI(uint32_t slot, int8_t aiIndex)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canChangeAI(state, slot), "AI change", slot))
	{
		return false;
	}
	const bool offered = aiIndex >= 0 && static_cast<size_t>(aiIndex) < getAIData().size() && LobbyRules::aiSlotChoices(state, slot).ais;
	if (!lobbyActionAllowed(offered ? LobbyRules::Result::ok() : LobbyRules::Result::no(LobbyRules::Reason::NotOffered), "AI change", slot))
	{
		return false;
	}
	multiLobbyHostSetSlotAI(slot, aiIndex);
	return true;
}

bool lobbyCopyAIToOthers(uint32_t slot)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canCopyAIToOthers(state, slot), "AI copy", slot))
	{
		return false;
	}
	multiLobbyHostCopyAIToOthers(slot);
	return true;
}

bool lobbySetDifficulty(uint32_t slot, AIDifficulty difficulty)
{
	if (!lobbyActionAllowed(LobbyRules::canChangeDifficulty(currentLobbyRulesState(), slot), "difficulty change", slot))
	{
		return false;
	}
	const bool offered = static_cast<int>(difficulty) >= static_cast<int>(AIDifficulty::SUPEREASY) && static_cast<int>(difficulty) <= static_cast<int>(AIDifficulty::INSANE);
	if (!lobbyActionAllowed(offered ? LobbyRules::Result::ok() : LobbyRules::Result::no(LobbyRules::Reason::NotOffered), "difficulty change", slot))
	{
		return false;
	}
	multiLobbyHostSetDifficulty(slot, difficulty);
	return true;
}

// MARK: - Game options

static bool lobbyOptionAllowed(LobbyRules::Option option, const char *action)
{
	return lobbyActionAllowed(LobbyRules::canChangeOption(currentLobbyRulesState(), option), action, selectedPlayer);
}

static_assert(LobbyRules::SCAVENGERS_MAX == SCAV_TYPE_MAX, "SCAVENGERS_MAX must match SCAV_TYPE_MAX");
static_assert(LobbyRules::ALLIANCES_MAX == ALLIANCE_TYPE_MAX, "ALLIANCES_MAX must match ALLIANCE_TYPE_MAX");
static_assert(LobbyRules::POWER_MAX == POWER_SETTING_MAX, "POWER_MAX must match POWER_SETTING_MAX");
static_assert(LobbyRules::BASES_MAX == CAMP_TYPE_MAX, "BASES_MAX must match CAMP_TYPE_MAX");
static_assert(LobbyRules::TECHNOLOGY_MIN == TECH_LEVEL_MIN, "TECHNOLOGY_MIN must match TECH_LEVEL_MIN");
static_assert(LobbyRules::TECHNOLOGY_MAX == TECH_LEVEL_MAX, "TECHNOLOGY_MAX must match TECH_LEVEL_MAX");

/// The host sets the option. An admin asks the host, who checks the same rule from the admin's slot.
static bool lobbySetOption(LobbyRules::Option option, int value, const char *action, void (*apply)(int), optional<LobbyAdminAction> adminAction)
{
	const LobbyRules::State state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canSetOption(state, option, value), action, selectedPlayer))
	{
		return false;
	}
	if (!state.hostSide)
	{
		return adminAction.has_value() && sendLobbyAdminActionRequest(adminAction.value(), selectedPlayer, value);
	}
	apply(value);
	return true;
}

bool lobbySetScavengers(uint8_t value)
{
	return lobbySetOption(LobbyRules::Option::Scavengers, value, "scavengers change", multiLobbyApplyScavengers, LobbyAdminAction::SetScavengers);
}

bool lobbySetAlliances(uint8_t value)
{
	return lobbySetOption(LobbyRules::Option::Alliances, value, "alliances change", multiLobbyApplyAlliances, LobbyAdminAction::SetAlliances);
}

bool lobbySetPower(uint32_t value)
{
	return lobbySetOption(LobbyRules::Option::Power, static_cast<int>(std::min<uint32_t>(value, INT32_MAX)), "power change", multiLobbyApplyPower, LobbyAdminAction::SetPower);
}

bool lobbySetBases(uint8_t value)
{
	return lobbySetOption(LobbyRules::Option::Bases, value, "bases change", multiLobbyApplyBases, LobbyAdminAction::SetBases);
}

bool lobbySetTechLevel(uint32_t value)
{
	return lobbySetOption(LobbyRules::Option::TechLevel, static_cast<int>(std::min<uint32_t>(value, INT32_MAX)), "tech level change", multiLobbyApplyTechLevel, nullopt);
}

bool lobbySetUnitLimit(uint32_t value)
{
	const int limit = static_cast<int>(std::min<uint32_t>(value, INT32_MAX));
	if (!lobbyActionAllowed(LobbyRules::canSetUnitLimit(currentLobbyRulesState(), limit), "unit limit change", selectedPlayer))
	{
		return false;
	}
	multiLobbyApplyUnitLimit(limit);
	return true;
}

bool lobbySetGameName(const char *name)
{
	if (!lobbyOptionAllowed(LobbyRules::Option::GameName, "game name change"))
	{
		return false;
	}
	char newName[sizeof(game.name)];
	sstrcpy(newName, sanitizeDisplayName(name, GAME_NAME_LIMITS).c_str());
	if (newName[0] == '\0' || strcmp(newName, game.name) == 0)
	{
		return false;
	}
	sstrcpy(game.name, newName);
	if (NetPlay.isHost && NetPlay.bComms)
	{
		NETsetLobbyOptField(game.name, NET_LOBBY_OPT_FIELD::GNAME);
		sendOptions();
		displayRoomSystemMessage(_("Game Name Updated."));
	}
	return true;
}

bool lobbySetPassword(const char *password)
{
	if (!lobbyOptionAllowed(LobbyRules::Option::Password, "password change"))
	{
		return false;
	}
	if (password == nullptr || password[0] == '\0')
	{
		if (!NETGameIsLocked())
		{
			return true;
		}
		NETresetGamePassword();
		displayRoomNotifyMessage(_("*** password is NOT required! ***"));
		return true;
	}
	if (NETGameIsLocked() && strcmp(password, NetPlay.gamePassword) == 0)
	{
		return true;
	}
	NETsetGamePassword(password);
	displayRoomNotifyMessage(astringf(_("*** password [%s] is now required! ***"), NetPlay.gamePassword).c_str());
	return true;
}

// MARK: - Chat

bool lobbySetFreeChat(uint32_t slot, bool freeChat)
{
	const auto state = currentLobbyRulesState();
	if (!lobbyActionAllowed(LobbyRules::canSetFreeChat(state, slot), (freeChat) ? "free chat" : "Quick Chat only", slot))
	{
		return false;
	}
	if (state.isHost)
	{
		return multiLobbyHostSetFreeChat(slot, freeChat);
	}

	// An admin: send the lobby command, which addresses players by position and spectators as "s<n>"
	std::string target;
	if (slot < MAX_PLAYERS)
	{
		target = std::to_string(state.slots[slot].position);
	}
	else if (slot >= MAX_PLAYER_SLOTS)
	{
		target = "s" + std::to_string(slot - MAX_PLAYER_SLOTS);
	}
	else
	{
		return lobbyActionAllowed(LobbyRules::Result::no(LobbyRules::Reason::InvalidSlot), "free chat change", slot);
	}
	std::string command = LOBBY_COMMAND_PREFIX "hostmsg " LOBBY_COMMAND_PREFIX;
	command += (freeChat) ? "unmute " : "mute ";
	command += target;
	sendRoomChatMessage(command.c_str(), true);
	return true;
}

bool lobbySetNewPlayersFreeChat(bool freeChat)
{
	if (!lobbyActionAllowed(LobbyRules::canSetEveryonesFreeChat(currentLobbyRulesState()), "new players' free chat", selectedPlayer))
	{
		return false;
	}
	NETsetDefaultMPHostFreeChatPreference(freeChat);
	return true;
}

bool lobbySetEveryonesFreeChat(bool freeChat)
{
	if (!lobbyActionAllowed(LobbyRules::canSetEveryonesFreeChat(currentLobbyRulesState()), "everyone's free chat", selectedPlayer))
	{
		return false;
	}
	NETsetDefaultMPHostFreeChatPreference(freeChat);
	for (uint32_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		ingame.hostChatPermissions[player] = freeChat;
	}
	sendHostConfig();
	return true;
}
