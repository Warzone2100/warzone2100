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

#include "multilobbyrules.h"

#include <algorithm>

namespace LobbyRules
{

const char *reasonName(Reason reason)
{
	switch (reason)
	{
	case Reason::Allowed: return "Allowed";
	case Reason::InvalidSlot: return "InvalidSlot";
	case Reason::NotYourSlot: return "NotYourSlot";
	case Reason::HostOnly: return "HostOnly";
	case Reason::HostOrAdminOnly: return "HostOrAdminOnly";
	case Reason::NotHostSide: return "NotHostSide";
	case Reason::Locked: return "Locked";
	case Reason::Challenge: return "Challenge";
	case Reason::BlindSimpleLobby: return "BlindSimpleLobby";
	case Reason::BlindMode: return "BlindMode";
	case Reason::TeamsNotUsed: return "TeamsNotUsed";
	case Reason::IsSpectator: return "IsSpectator";
	case Reason::NotSpectator: return "NotSpectator";
	case Reason::SpectatorOnlySlot: return "SpectatorOnlySlot";
	case Reason::NotHuman: return "NotHuman";
	case Reason::IsHuman: return "IsHuman";
	case Reason::NotAI: return "NotAI";
	case Reason::TargetIsHost: return "TargetIsHost";
	case Reason::TargetIsSelf: return "TargetIsSelf";
	case Reason::HeldByPlayer: return "HeldByPlayer";
	case Reason::NoSlotsToMoveTo: return "NoSlotsToMoveTo";
	case Reason::NoSpectatorSlots: return "NoSpectatorSlots";
	case Reason::NotOffered: return "NotOffered";
	case Reason::OneTeam: return "OneTeam";
	case Reason::Offline: return "Offline";
	case Reason::Muted: return "Muted";
	case Reason::OpenSlots: return "OpenSlots";
	case Reason::SpectatorsStayReady: return "SpectatorsStayReady";
	case Reason::AlreadyHosting: return "AlreadyHosting";
	case Reason::NoScavengersOnMap: return "NoScavengersOnMap";
	case Reason::TargetIsAdmin: return "TargetIsAdmin";
	}
	return "?";
}

const char *lockName(Lock lock)
{
	switch (lock)
	{
	case Lock::None: return "None";
	case Lock::Scavengers: return "Scavengers";
	case Lock::Alliances: return "Alliances";
	case Lock::Teams: return "Teams";
	case Lock::Power: return "Power";
	case Lock::Difficulty: return "Difficulty";
	case Lock::AI: return "AI";
	case Lock::Position: return "Position";
	case Lock::Bases: return "Bases";
	case Lock::Spectators: return "Spectators";
	case Lock::Name: return "Name";
	case Lock::ReadyBeforeFull: return "ReadyBeforeFull";
	case Lock::UnitLimit: return "UnitLimit";
	}
	return "?";
}

static bool isLocked(const Locks &locks, Lock lock)
{
	switch (lock)
	{
	case Lock::None: return false;
	case Lock::Scavengers: return locks.scavengers;
	case Lock::Alliances: return locks.alliances;
	case Lock::Teams: return locks.teams;
	case Lock::Power: return locks.power;
	case Lock::Difficulty: return locks.difficulty;
	case Lock::AI: return locks.ai;
	case Lock::Position: return locks.position;
	case Lock::Bases: return locks.bases;
	case Lock::Spectators: return locks.spectators;
	case Lock::Name: return locks.name;
	case Lock::ReadyBeforeFull: return locks.readyBeforeFull;
	case Lock::UnitLimit: return locks.unitLimit;
	}
	return false;
}

// MARK: - Who is who

bool isValidSlot(uint32_t slot)
{
	return slot < MAX_CONNECTED_PLAYERS;
}

bool isHostOrAdmin(const State &state)
{
	return state.isHost || (isValidSlot(state.self) && state.slots[state.self].admin);
}

bool isAdminClient(const State &state)
{
	return !state.isHost && !state.hostSide && state.online && isValidSlot(state.self) && state.slots[state.self].admin;
}

bool isPlayerHostOrAdmin(const State &state, uint32_t slot)
{
	return slot == state.hostPlayer || (isValidSlot(slot) && state.slots[slot].admin);
}

bool isSpectatorOnlySlot(const State &state, uint32_t slot)
{
	if (slot >= MAX_PLAYERS)
	{
		return true;
	}
	return state.slots[slot].position >= 0 && static_cast<uint32_t>(state.slots[slot].position) >= state.maxPlayers;
}

bool hasOpenPlayerSlot(const State &state)
{
	for (uint32_t i = 0; i < MAX_PLAYERS; ++i)
	{
		const Slot &slot = state.slots[i];
		if (slot.ai == AI_SLOT_OPEN && !slot.human && slot.position < static_cast<int64_t>(state.maxPlayers))
		{
			return true;
		}
	}
	return false;
}

int allPlayersOnSameTeam(const State &state, int except)
{
	// Each counted player's team (or their own index, without teams before the game), bounded the way the
	// lobby always has: the lowest starts at MAX_PLAYERS and the highest at 0
	int lowest = MAX_PLAYERS;
	int highest = 0;
	const uint32_t count = std::min<uint32_t>(state.maxPlayers, MAX_CONNECTED_PLAYERS);
	for (uint32_t i = 0; i < count; ++i)
	{
		const Slot &slot = state.slots[i];
		const bool counts = static_cast<int>(i) != except && !slot.spectator && (slot.human || slot.ai >= 0);
		if (!counts)
		{
			continue;
		}
		const int team = state.teamsSetBeforeGame ? slot.team : static_cast<int>(i);
		lowest = std::min(lowest, team);
		highest = std::max(highest, team);
	}
	if (lowest == MAX_PLAYERS || lowest == highest)
	{
		return lowest;
	}
	return -1;
}

bool isTrueMultiplayerMode(const State &state)
{
	return (state.multiPlayer && state.online) || (!state.isHost && state.joining);
}

// MARK: - What blind modes hide

bool seesOtherPlayers(const State &state)
{
	return !isBlindSimpleLobby(state.blindMode) || state.isHost;
}

bool seesTrueIdentities(const State &state)
{
	return state.blindMode == BLIND_MODE::NONE || (state.isHost && state.hostPlayer >= MAX_PLAYER_SLOTS);
}

bool seesAIDescriptions(const State &state)
{
	return state.isHost || !isTrueMultiplayerMode(state) || state.blindMode == BLIND_MODE::NONE || state.challenge;
}

// MARK: - Teams, kicks and spectators

Result canEditSlot(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (!seesOtherPlayers(state))
	{
		return Result::no(Reason::BlindSimpleLobby);
	}
	if (slot != state.self && !isHostOrAdmin(state))
	{
		return Result::no(Reason::NotYourSlot);
	}
	return Result::ok();
}

Result canChangeTeam(const State &state, uint32_t slot)
{
	Result edit = canEditSlot(state, slot);
	if (!edit)
	{
		return edit;
	}
	if (state.locks.teams)
	{
		return Result::no(Reason::Locked, Lock::Teams);
	}
	if (state.slots[slot].spectator)
	{
		return Result::no(Reason::IsSpectator);
	}
	if (!state.teamsSetBeforeGame)
	{
		return Result::no(Reason::TeamsNotUsed);
	}
	return Result::ok();
}

int blockedTeam(const State &state, uint32_t slot)
{
	if (state.multiPlayer && state.online && isHostOrAdmin(state))
	{
		// The host and admins may set up teams that would block the start, while players are still arranging them
		return -1;
	}
	return allPlayersOnSameTeam(state, static_cast<int>(slot));
}

Result canChooseTeam(const State &state, uint32_t slot, uint32_t team)
{
	Result change = canChangeTeam(state, slot);
	if (!change)
	{
		return change;
	}
	if (team >= state.maxPlayers || team >= MAX_PLAYERS)
	{
		return Result::no(Reason::NotOffered);
	}
	if (static_cast<int>(team) == blockedTeam(state, slot))
	{
		return Result::no(Reason::OneTeam);
	}
	return Result::ok();
}

Result canKick(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (!state.online)
	{
		return Result::no(Reason::Offline);
	}
	if (!state.isHost && !isAdminClient(state))
	{
		return Result::no(Reason::HostOrAdminOnly);
	}
	if (slot == state.self)
	{
		return Result::no(Reason::TargetIsSelf);
	}
	if (!state.slots[slot].human)
	{
		return Result::no(Reason::NotHuman);
	}
	if (!state.isHost)
	{
		// An admin asks the host, who stays, as do the other admins
		if (slot == state.hostPlayer)
		{
			return Result::no(Reason::TargetIsHost);
		}
		if (state.slots[slot].admin)
		{
			return Result::no(Reason::TargetIsAdmin);
		}
	}
	return Result::ok();
}

// What both spectator moves need
static Result canChangeSpectatorStatus(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (state.locks.spectators)
	{
		return Result::no(Reason::Locked, Lock::Spectators);
	}
	if (!state.online)
	{
		return Result::no(Reason::Offline);
	}
	if (!state.slots[slot].human)
	{
		return Result::no(Reason::NotHuman);
	}
	if (slot == state.hostPlayer)
	{
		return Result::no(Reason::TargetIsHost);
	}
	if (!state.isHost && slot != state.self)
	{
		return Result::no(Reason::NotYourSlot);
	}
	return Result::ok();
}

Result canMoveToSpectators(const State &state, uint32_t slot)
{
	Result base = canChangeSpectatorStatus(state, slot);
	if (!base)
	{
		return base;
	}
	if (state.slots[slot].spectator)
	{
		return Result::no(Reason::IsSpectator);
	}
	if (state.openSpectatorSlots == 0 && !(state.isHost && state.canOpenSpectatorSlot))
	{
		return Result::no(Reason::NoSpectatorSlots);
	}
	return Result::ok();
}

Result canMoveToPlayers(const State &state, uint32_t slot)
{
	Result base = canChangeSpectatorStatus(state, slot);
	if (!base)
	{
		return base;
	}
	if (!state.slots[slot].spectator)
	{
		return Result::no(Reason::NotSpectator);
	}
	return Result::ok();
}

bool moveToPlayersAsksSpectator(const State &state, uint32_t slot)
{
	return state.isHost && slot != state.self;
}

Result canOpenTeamMenu(const State &state, uint32_t slot)
{
	if (state.locks.teams && state.locks.spectators)
	{
		return Result::no(Reason::Locked, Lock::Teams);
	}
	Result edit = canEditSlot(state, slot);
	if (!edit)
	{
		return edit;
	}
	Result team = canChangeTeam(state, slot);
	if (team || canKick(state, slot) || canMoveToSpectators(state, slot) || canMoveToPlayers(state, slot))
	{
		return Result::ok();
	}
	return team;
}

// MARK: - Color and faction

Result canChangeColour(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (slot != state.self && !isHostOrAdmin(state))
	{
		return Result::no(Reason::NotYourSlot);
	}
	if (state.slots[slot].spectator)
	{
		return Result::no(Reason::IsSpectator);
	}
	if (slot >= MAX_PLAYERS)
	{
		return Result::no(Reason::InvalidSlot);
	}
	return Result::ok();
}

Result canTakeColourFrom(const State &state, uint32_t holder)
{
	if (!isValidSlot(holder))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (holder == state.self || isHostOrAdmin(state) || !state.slots[holder].human)
	{
		return Result::ok();
	}
	return Result::no(Reason::HeldByPlayer);
}

Result canChangeFaction(const State &state, uint32_t slot)
{
	return canChangeColour(state, slot);
}

// MARK: - Slots

std::vector<uint32_t> slotMoveTargets(const State &state, uint32_t slot)
{
	std::vector<uint32_t> targets;
	const bool mayTakeHumanSlots = isHostOrAdmin(state);
	const uint32_t count = std::min<uint32_t>(state.maxPlayers, MAX_CONNECTED_PLAYERS);
	for (uint32_t i = 0; i < count; ++i)
	{
		if (i == slot)
		{
			continue;
		}
		if (!mayTakeHumanSlots && state.slots[i].human)
		{
			continue; // players may only move to slots without a human in them
		}
		if (isSpectatorOnlySlot(state, i))
		{
			continue;
		}
		targets.push_back(i);
	}
	return targets;
}

Result canMoveSlot(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	const bool hostOrAdmin = isHostOrAdmin(state);
	if (slot != state.self && !hostOrAdmin)
	{
		return Result::no(Reason::NotYourSlot);
	}
	const bool ownSlotWithTargets = slot == state.self && !slotMoveTargets(state, slot).empty();
	const bool humanMovedByHostOrAdmin = state.slots[slot].human && hostOrAdmin;
	if (!ownSlotWithTargets && !humanMovedByHostOrAdmin)
	{
		return Result::no((slot == state.self) ? Reason::NoSlotsToMoveTo : Reason::NotHuman);
	}
	if (state.locks.position)
	{
		return Result::no(Reason::Locked, Lock::Position);
	}
	if (isSpectatorOnlySlot(state, slot))
	{
		return Result::no(Reason::SpectatorOnlySlot);
	}
	if (!seesOtherPlayers(state))
	{
		return Result::no(Reason::BlindSimpleLobby);
	}
	return Result::ok();
}

// Why `target` isn't among slotMoveTargets(slot)
static Result whyNotAMoveTarget(const State &state, uint32_t slot, uint32_t target)
{
	if (!isValidSlot(target) || target >= state.maxPlayers)
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (target == slot)
	{
		return Result::no(Reason::TargetIsSelf);
	}
	if (isSpectatorOnlySlot(state, target))
	{
		return Result::no(Reason::SpectatorOnlySlot);
	}
	return Result::no(Reason::HeldByPlayer);
}

static bool isMoveTarget(const State &state, uint32_t slot, uint32_t target)
{
	auto targets = slotMoveTargets(state, slot);
	return std::find(targets.begin(), targets.end(), target) != targets.end();
}

Result canMoveSlotTo(const State &state, uint32_t slot, uint32_t target)
{
	Result move = canMoveSlot(state, slot);
	if (!move)
	{
		return move;
	}
	if (!isMoveTarget(state, slot, target))
	{
		return whyNotAMoveTarget(state, slot, target);
	}
	return Result::ok();
}

Result canSwapSpectatorIntoSlot(const State &state, uint32_t spectator, uint32_t target)
{
	if (!isValidSlot(spectator) || !isValidSlot(target))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (!state.isHost)
	{
		return Result::no(Reason::HostOnly);
	}
	if (!state.slots[spectator].spectator)
	{
		return Result::no(Reason::NotSpectator);
	}
	if (!isMoveTarget(state, spectator, target))
	{
		return whyNotAMoveTarget(state, spectator, target);
	}
	if (target == state.hostPlayer)
	{
		return Result::no(Reason::TargetIsHost);
	}
	return Result::ok();
}

// MARK: - AIs

Result canChangeAI(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (!state.isHost)
	{
		return Result::no(Reason::HostOnly);
	}
	if (state.locks.ai)
	{
		return Result::no(Reason::Locked, Lock::AI);
	}
	if (state.slots[slot].human)
	{
		return Result::no(Reason::IsHuman);
	}
	return Result::ok();
}

Result canCopyAIToOthers(const State &state, uint32_t slot)
{
	Result change = canChangeAI(state, slot);
	if (!change)
	{
		return change;
	}
	if (slot >= MAX_PLAYERS)
	{
		return Result::no(Reason::SpectatorOnlySlot);
	}
	return Result::ok();
}

bool isAICopyTarget(const State &state, uint32_t source, uint32_t target)
{
	if (target >= MAX_PLAYERS || target == source)
	{
		return false;
	}
	const Slot &slot = state.slots[target];
	// Open and closed slots, humans and spectator-only slots keep what they have
	return slot.ai >= 0 && !slot.human && !isSpectatorOnlySlot(state, target);
}

AISlotChoices aiSlotChoices(const State &state, uint32_t slot)
{
	AISlotChoices choices;
	const bool spectatorOnly = !isValidSlot(slot) || isSpectatorOnlySlot(state, slot);
	choices.open = state.online && !spectatorOnly;
	choices.closed = true;
	choices.spectator = state.online && spectatorOnly;
	choices.ais = !spectatorOnly;
	return choices;
}

Result canChangeDifficulty(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (!state.isHost)
	{
		return Result::no(Reason::HostOnly);
	}
	if (state.locks.difficulty)
	{
		return Result::no(Reason::Locked, Lock::Difficulty);
	}
	if (state.slots[slot].human)
	{
		return Result::no(Reason::IsHuman);
	}
	if (state.slots[slot].ai < 0)
	{
		return Result::no(Reason::NotAI);
	}
	return Result::ok();
}

RowClick playerRowClick(const State &state, uint32_t slot, bool secondaryClick)
{
	if (!isValidSlot(slot))
	{
		return RowClick::None;
	}
	if (secondaryClick && state.slots[slot].human)
	{
		return seesTrueIdentities(state) ? RowClick::CopyPlayerId : RowClick::None;
	}
	if (slot != state.self && !isHostOrAdmin(state))
	{
		return RowClick::None;
	}
	if (canMoveSlot(state, slot))
	{
		return RowClick::OpenSlotMenu;
	}
	if (canChangeAI(state, slot))
	{
		return (secondaryClick && slot < MAX_PLAYERS) ? RowClick::CopyAIToOthers : RowClick::OpenAIMenu;
	}
	return RowClick::None;
}

// MARK: - Ready

Result canCheckReady(const State &state)
{
	if (isBlindSimpleLobby(state.blindMode))
	{
		return Result::ok(); // players in a blind simple lobby can always check Ready
	}
	if (state.locks.readyBeforeFull && hasOpenPlayerSlot(state))
	{
		return Result::no(Reason::OpenSlots, Lock::ReadyBeforeFull);
	}
	if (allPlayersOnSameTeam(state, -1) != -1)
	{
		return Result::no(Reason::OneTeam);
	}
	return Result::ok();
}

Result canToggleReady(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (slot != state.self)
	{
		return Result::no(Reason::NotYourSlot);
	}
	if (state.slots[slot].spectator && state.slots[slot].ready && !state.isHost)
	{
		return Result::no(Reason::SpectatorsStayReady);
	}
	return Result::ok();
}

Result canSetReady(const State &state, uint32_t slot, bool ready)
{
	// The Ready box only shows while players may check Ready, for spectators too. (The host's handler is looser
	// for clients: it lets spectators send Ready at any time, which their automatic Ready relies on.)
	Result check = canCheckReady(state);
	if (!check)
	{
		return check;
	}
	Result toggle = canToggleReady(state, slot);
	if (!toggle)
	{
		return toggle;
	}
	(void)ready;
	return Result::ok();
}

// MARK: - Game options

Lock lockFor(Option option)
{
	switch (option)
	{
	case Option::Scavengers: return Lock::Scavengers;
	case Option::Alliances: return Lock::Alliances;
	case Option::Power: return Lock::Power;
	case Option::Bases: return Lock::Bases;
	case Option::UnitLimit: return Lock::UnitLimit;
	case Option::TechLevel:
	case Option::Map:
	case Option::Randomize:
	case Option::GameName:
	case Option::Password:
	case Option::StructureLimits:
		return Lock::None;
	}
	return Lock::None;
}

bool adminMayChangeOption(Option option)
{
	return lockFor(option) != Lock::None && option != Option::UnitLimit;
}

Result canChangeOption(const State &state, Option option)
{
	if (!state.hostSide && !(isAdminClient(state) && adminMayChangeOption(option)))
	{
		return Result::no(Reason::NotHostSide);
	}
	const Lock lock = lockFor(option);
	if (isLocked(state.locks, lock))
	{
		return Result::no(Reason::Locked, lock);
	}
	switch (option)
	{
	case Option::TechLevel:
	case Option::Map:
	case Option::Randomize:
		if (state.challenge)
		{
			return Result::no(Reason::Challenge);
		}
		break;
	case Option::GameName:
	case Option::Password:
		if (!state.online)
		{
			return Result::no(Reason::Offline);
		}
		break;
	default:
		break;
	}
	return Result::ok();
}

bool optionShownEnabled(const State &state, Option option)
{
	return !state.hostSide || !isLocked(state.locks, lockFor(option));
}

Result canSetScavengers(const State &state, bool on)
{
	Result change = canChangeOption(state, Option::Scavengers);
	if (!change)
	{
		return change;
	}
	if (on && !state.mapHasScavengers)
	{
		return Result::no(Reason::NoScavengersOnMap);
	}
	return Result::ok();
}

Result canSetOption(const State &state, Option option, int value)
{
	int lowest = 0;
	int highest = 0;
	switch (option)
	{
	case Option::Scavengers: highest = SCAVENGERS_MAX; break;
	case Option::Alliances: highest = ALLIANCES_MAX; break;
	case Option::Power: highest = POWER_MAX; break;
	case Option::Bases: highest = BASES_MAX; break;
	case Option::TechLevel: lowest = TECHNOLOGY_MIN; highest = TECHNOLOGY_MAX; break;
	default: return Result::no(Reason::NotOffered);
	}
	Result change = (option == Option::Scavengers) ? canSetScavengers(state, value != 0) : canChangeOption(state, option);
	if (!change)
	{
		return change;
	}
	if (value < lowest || value > highest)
	{
		return Result::no(Reason::NotOffered);
	}
	return Result::ok();
}

Result canSetUnitLimit(const State &state, int value)
{
	Result change = canChangeOption(state, Option::UnitLimit);
	if (!change)
	{
		return change;
	}
	if (value < UNIT_LIMIT_MIN || value > UNIT_LIMIT_MAX)
	{
		return Result::no(Reason::NotOffered);
	}
	return Result::ok();
}

// MARK: - Names and chat

Result canSendFreeChat(const State &state)
{
	if (!isValidSlot(state.self) || !state.slots[state.self].freeChat)
	{
		return Result::no(Reason::Muted);
	}
	return Result::ok();
}

Result canSetFreeChat(const State &state, uint32_t slot)
{
	if (!isValidSlot(slot))
	{
		return Result::no(Reason::InvalidSlot);
	}
	if (!isHostOrAdmin(state))
	{
		return Result::no(Reason::HostOrAdminOnly);
	}
	if (slot == state.hostPlayer)
	{
		return Result::no(Reason::TargetIsHost);
	}
	if (!state.slots[slot].human)
	{
		return Result::no(Reason::NotHuman);
	}
	return Result::ok();
}

Result canSetEveryonesFreeChat(const State &state)
{
	if (!state.isHost)
	{
		return Result::no(Reason::HostOnly);
	}
	if (!state.online)
	{
		return Result::no(Reason::Offline);
	}
	return Result::ok();
}

Result canSetPresence(const State &state)
{
	if (!state.online)
	{
		return Result::no(Reason::Offline);
	}
	if (!isValidSlot(state.self) || !state.slots[state.self].human)
	{
		return Result::no(Reason::NotHuman);
	}
	return Result::ok();
}

// MARK: - Hosting

Result canStartHosting(const State &state)
{
	if (!state.hostSide)
	{
		return Result::no(Reason::NotHostSide);
	}
	if (state.challenge)
	{
		return Result::no(Reason::Challenge);
	}
	if (state.isHost)
	{
		return Result::no(Reason::AlreadyHosting);
	}
	return Result::ok();
}

Result canChangeLocks(const State &state)
{
	if (!state.isHost)
	{
		return Result::no(Reason::HostOnly);
	}
	return Result::ok();
}

Result canChangeSpectatorSeats(const State &state)
{
	if (!state.isHost)
	{
		return Result::no(Reason::HostOnly);
	}
	if (!state.online)
	{
		return Result::no(Reason::Offline);
	}
	return Result::ok();
}

} // namespace LobbyRules
