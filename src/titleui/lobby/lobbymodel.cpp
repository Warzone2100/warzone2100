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

#include "lobbymodel.h"

#include "lib/framework/wzapp.h"
#include "lib/netplay/netplay.h"

#include "src/ai.h"
#include "src/challenge.h"
#include "src/component.h"
#include "src/frontend.h"
#include "src/knownplayers.h"
#include "src/multiint.h"
#include "src/multilobbyactions.h"
#include "src/multiplay.h"
#include "src/multistat.h"
#include "src/stats.h"
#include "src/structure.h"
#include "src/wrappers.h"

#include <algorithm>

bool LobbySlotView::operator==(const LobbySlotView &o) const
{
	return slot == o.slot && number == o.number && kind == o.kind && spectator == o.spectator && you == o.you
		&& host == o.host && admin == o.admin && name == o.name && detail == o.detail && codename == o.codename && alias == o.alias
		&& team == o.team && colour == o.colour && faction == o.faction && ready == o.ready
		&& showsReady == o.showsReady && readyCheckable == o.readyCheckable && readyNeeded == o.readyNeeded && ai == o.ai && difficulty == o.difficulty && stars == o.stars
		&& medal == o.medal && rookie == o.rookie && showsStars == o.showsStars && showsMark == o.showsMark
		&& markId == o.markId && mutedForYou == o.mutedForYou
		&& quickChatOnly == o.quickChatOnly && verified == o.verified && lagging == o.lagging
		&& download == o.download && presence == o.presence && presenceUntil == o.presenceUntil
		&& canChangeTeam == o.canChangeTeam && blockedTeam == o.blockedTeam && canChangeColour == o.canChangeColour
		&& canChangeFaction == o.canChangeFaction && canKick == o.canKick
		&& canMoveToSpectators == o.canMoveToSpectators && canMoveToPlayers == o.canMoveToPlayers
		&& canMoveSlot == o.canMoveSlot && canChangeAI == o.canChangeAI
		&& canChangeDifficulty == o.canChangeDifficulty && canSetFreeChat == o.canSetFreeChat
		&& canMute == o.canMute && canToggleReady == o.canToggleReady && canSetPresence == o.canSetPresence
		&& canCloseSeat == o.canCloseSeat
		&& canCopyPlayerId == o.canCopyPlayerId && youCanMoveHere == o.youCanMoveHere && moveTargets == o.moveTargets;
}

const LobbySlotView *LobbyView::find(uint32_t slot) const
{
	for (const auto &list : {&players, &spectators})
	{
		for (const auto &row : *list)
		{
			if (row.slot == slot)
			{
				return &row;
			}
		}
	}
	return nullptr;
}

// MARK: - Names

WzString lobbyTeamName(int team)
{
	if (team < 0 || team >= 26)
	{
		return WzString();
	}
	return WzString(1, WzUniCodepoint::fromASCII(static_cast<char>('A' + team)));
}

WzString lobbyDifficultyName(AIDifficulty difficulty)
{
	const int index = static_cast<int>(difficulty);
	if (index < 0 || static_cast<size_t>(index) >= getDifficultyListCount())
	{
		return WzString();
	}
	return WzString::fromUtf8(gettext(getDifficultyListStr(static_cast<size_t>(index))));
}

WzString lobbyFactionName(FactionID faction)
{
	return WzString::fromUtf8(to_localized_string(faction));
}

WzString lobbyColourName(int colour)
{
	return WzString::fromUtf8(getPlayerColourName(colour));
}

WzString lobbyAIName(int8_t ai)
{
	const auto &aidata = getAIData();
	if (ai < 0 || static_cast<size_t>(ai) >= aidata.size())
	{
		return WzString();
	}
	return WzString::fromUtf8(aidata[ai].name);
}

WzString lobbyScavengersName(int value)
{
	switch (value)
	{
	case NO_SCAVENGERS: return WzString::fromUtf8(P_("scavengers", "Off"));
	case SCAVENGERS: return WzString::fromUtf8(P_("scavengers", "Basic"));
	case ULTIMATE_SCAVENGERS: return WzString::fromUtf8(P_("scavengers", "Ultimate"));
	default: return WzString();
	}
}

WzString lobbyAlliancesName(int value)
{
	switch (value)
	{
	case NO_ALLIANCES: return WzString::fromUtf8(_("No alliances"));
	case ALLIANCES: return WzString::fromUtf8(_("Alliances"));
	case ALLIANCES_TEAMS: return WzString::fromUtf8(_("Teams"));
	case ALLIANCES_UNSHARED: return WzString::fromUtf8(_("Teams, own research"));
	default: return WzString();
	}
}

WzString lobbyPowerName(int value)
{
	switch (value)
	{
	case LEV_LOW: return WzString::fromUtf8(P_("power", "Low"));
	case LEV_MED: return WzString::fromUtf8(P_("power", "Medium"));
	case LEV_HI: return WzString::fromUtf8(P_("power", "High"));
	default: return WzString();
	}
}

WzString lobbyBasesName(int value)
{
	switch (value)
	{
	case CAMP_CLEAN: return WzString::fromUtf8(P_("bases", "None"));
	case CAMP_BASE: return WzString::fromUtf8(P_("bases", "Bases"));
	case CAMP_WALLS: return WzString::fromUtf8(P_("bases", "Advanced"));
	default: return WzString();
	}
}

WzString lobbyTechLevelName(int value)
{
	// TRANSLATORS: A technology level, short (T1 to T4)
	return WzString::fromUtf8(astringf(_("T%d"), value));
}

WzString lobbyBlindModeName(BLIND_MODE mode)
{
	switch (mode)
	{
	case BLIND_MODE::NONE: return WzString::fromUtf8(P_("blind mode", "None"));
	case BLIND_MODE::BLIND_LOBBY:
	case BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY: return WzString::fromUtf8(_("Blind lobby"));
	case BLIND_MODE::BLIND_GAME:
	case BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY: return WzString::fromUtf8(_("Blind game"));
	}
	return WzString();
}

// MARK: - The view

static const LobbyView *testView = nullptr;

void lobbySetTestView(const LobbyView *view)
{
	testView = view;
}

const LobbyView *lobbyTestView()
{
	return testView;
}

static void setStars(LobbySlotView &row, const PLAYERSTATS &stat)
{
	row.rookie = stat.played < 5;
	row.stars[0] = stat.totalKills > 600 ? 1 : stat.totalKills > 300 ? 2 : stat.totalKills > 150 ? 3 : 0;
	row.stars[1] = stat.played > 200 ? 1 : stat.played > 100 ? 2 : stat.played > 50 ? 3 : 0;
	row.stars[2] = stat.wins > 80 ? 1 : stat.wins > 40 ? 2 : stat.wins > 10 ? 3 : 0;
	row.medal = stat.wins >= 24 && stat.wins > 8 * stat.losses ? 1 : stat.wins >= 12 && stat.wins > 4 * stat.losses ? 2 : stat.wins >= 6 && stat.wins > 2 * stat.losses ? 3 : 0;
}

static WzString pingText(uint32_t slot, bool exact)
{
	const uint32_t ping = ingame.PingTimes[slot];
	if (ping >= PING_LIMIT)
	{
		return WzString::fromUtf8(_("No reply"));
	}
	if (exact)
	{
		// TRANSLATORS: A player's ping, in milliseconds
		return WzString::fromUtf8(astringf(_("%u ms"), ping));
	}
	// In a blind lobby, only how good the ping is
	if (ping > 1000)
	{
		return WzString::fromUtf8(_("Ping very slow"));
	}
	if (ping > 350)
	{
		return WzString::fromUtf8(_("Ping slow"));
	}
	return WzString::fromUtf8(_("Ping OK"));
}

static void setActions(LobbySlotView &row, const LobbyRules::State &rules)
{
	const uint32_t i = row.slot;
	row.canChangeTeam = static_cast<bool>(LobbyRules::canChangeTeam(rules, i)) && row.team >= 0;
	row.blockedTeam = LobbyRules::blockedTeam(rules, i);
	row.canChangeColour = static_cast<bool>(LobbyRules::canChangeColour(rules, i)) && row.colour >= 0;
	row.canChangeFaction = static_cast<bool>(LobbyRules::canChangeFaction(rules, i)) && row.colour >= 0;
	row.canKick = static_cast<bool>(LobbyRules::canKick(rules, i));
	row.canMoveToSpectators = static_cast<bool>(LobbyRules::canMoveToSpectators(rules, i));
	row.canMoveToPlayers = static_cast<bool>(LobbyRules::canMoveToPlayers(rules, i));
	row.canMoveSlot = static_cast<bool>(LobbyRules::canMoveSlot(rules, i));
	row.canChangeAI = static_cast<bool>(LobbyRules::canChangeAI(rules, i));
	row.canChangeDifficulty = static_cast<bool>(LobbyRules::canChangeDifficulty(rules, i));
	row.canSetFreeChat = static_cast<bool>(LobbyRules::canSetFreeChat(rules, i));
	row.canToggleReady = static_cast<bool>(LobbyRules::canToggleReady(rules, i));
	row.canSetPresence = row.you && static_cast<bool>(LobbyRules::canSetPresence(rules));
	if (row.kind == LobbySlotKind::Human)
	{
		const MultiLobbyPresence presence = multiLobbyPresence(i);
		row.presence = (presence.status == LOBBY_PRESENCE::AWAY) ? LobbyPresence::Away
			: (presence.status == LOBBY_PRESENCE::BE_RIGHT_BACK) ? LobbyPresence::BeRightBack : LobbyPresence::None;
		row.presenceUntil = (row.presence != LobbyPresence::None) ? presence.backAt : 0;
	}
	row.canMute = row.kind == LobbySlotKind::Human && !row.you && rules.online;
	row.canCopyPlayerId = row.kind == LobbySlotKind::Human && LobbyRules::seesTrueIdentities(rules)
		&& !getOutputPlayerIdentity(i).empty();
	row.youCanMoveHere = row.kind == LobbySlotKind::Open && !row.spectator && i != rules.self
		&& static_cast<bool>(LobbyRules::canMoveSlotTo(rules, rules.self, i));
	if (row.canMoveSlot)
	{
		row.moveTargets = LobbyRules::slotMoveTargets(rules, i);
	}
}

/// A human's mark: theirs once this client verified their identity (a placeholder until then), and none for others in a
/// blind lobby
static void setMark(LobbySlotView &row, uint32_t i)
{
	row.showsMark = !headlessGameMode() && (game.blindMode == BLIND_MODE::NONE || row.you);
	if (!row.showsMark)
	{
		return;
	}
	const PLAYERSTATS &stats = getMultiStats(i);
	if (stats.identity.empty() || !(row.you || ingame.VerifiedIdentity[i]))
	{
		return;
	}
	row.markId = stats.identity.id();
	if (!row.you)
	{
		const auto label = getIdentityLabel(row.markId);
		if (label.has_value())
		{
			row.alias = WzString::fromUtf8(label->alias);
		}
	}
}

static LobbySlotView humanRow(uint32_t i, const LobbyRules::State &rules, bool canCheckReady)
{
	const PLAYER &player = NetPlay.players[i];
	LobbySlotView row;
	row.slot = i;
	row.kind = LobbySlotKind::Human;
	row.you = (i == selectedPlayer);
	row.host = (i == NetPlay.hostPlayer) && NetPlay.bComms;
	row.admin = player.isAdmin;
	row.spectator = player.isSpectator;

	std::string name = getPlayerName(i);
	if (game.blindMode != BLIND_MODE::NONE && row.you && i >= MAX_PLAYER_SLOTS)
	{
		name = player.name; // your own name, as a spectator
	}
	row.name = WzString::fromUtf8(name);

	const bool trueIdentities = LobbyRules::seesTrueIdentities(rules);
	row.download = NETgetDownloadProgress(i);
	if (row.download != 100)
	{
		row.detail = WzString::fromUtf8(astringf(row.you ? _("Map: %u%% downloaded") : _("Sending map: %u%%"), row.download));
	}
	else if (NetPlay.bComms && !row.you)
	{
		const bool exact = game.blindMode == BLIND_MODE::NONE || trueIdentities || i == NetPlay.hostPlayer;
		row.detail = pingText(i, exact);
		if (i < MAX_PLAYERS && game.blindMode != BLIND_MODE::NONE && NetPlay.isHost && NetPlay.hostPlayer >= MAX_PLAYER_SLOTS)
		{
			// the spectator host sees both: the name, and the codename the others see
			row.detail = WzString::fromUtf8(astringf(_("\"%s\" · %s"), getPlayerGenericName(i), row.detail.toUtf8().c_str()));
		}
	}
	if (row.you && game.blindMode != BLIND_MODE::NONE && i < MAX_PLAYERS)
	{
		row.codename = WzString::fromUtf8(getPlayerGenericName(i));
	}
	row.lagging = NetPlay.bComms && !row.you && ingame.PingTimes[i] >= PING_LIMIT;

	if (!row.spectator)
	{
		row.team = alliancesSetTeamsBeforeGame(game.alliance) ? player.team : -1;
		row.colour = getPlayerColour(i);
		row.faction = player.faction;
	}
	row.ready = player.ready;
	row.showsReady = canCheckReady || player.ready;
	row.readyCheckable = canCheckReady;
	row.readyNeeded = row.you && !player.ready && NetPlay.bComms && multiplayPlayersShouldCheckReady();

	row.showsStars = game.blindMode == BLIND_MODE::NONE || trueIdentities || row.you;
	if (row.showsStars)
	{
		setStars(row, getMultiStats(i));
	}
	row.mutedForYou = !row.you && ingame.muteChat[i];
	row.quickChatOnly = NetPlay.bComms && !ingame.hostChatPermissions[i];
	row.verified = ingame.VerifiedIdentity[i];
	setMark(row, i);
	setActions(row, rules);
	return row;
}

static LobbySlotView slotRow(uint32_t i, const LobbyRules::State &rules, bool canCheckReady)
{
	const PLAYER &player = NetPlay.players[i];
	if (player.allocated)
	{
		return humanRow(i, rules, canCheckReady);
	}
	LobbySlotView row;
	row.slot = i;
	row.ai = player.ai;
	if (player.ai >= 0)
	{
		row.kind = LobbySlotKind::AI;
		row.name = WzString::fromUtf8(getPlayerName(i));
		row.detail = WzString::fromUtf8(_("AI bot"));
		row.team = alliancesSetTeamsBeforeGame(game.alliance) ? player.team : -1;
		row.colour = getPlayerColour(i);
		row.faction = player.faction;
		row.difficulty = player.difficulty;
	}
	else if (player.ai == AI_OPEN && player.isSpectator)
	{
		row.kind = LobbySlotKind::Open;
		row.spectator = true;
		row.name = WzString::fromUtf8(_("Open to spectators"));
		row.detail = WzString::fromUtf8(_("Waiting for a spectator"));
	}
	else if (player.ai == AI_OPEN)
	{
		row.kind = LobbySlotKind::Open;
		row.name = WzString::fromUtf8(_("Open"));
		row.team = alliancesSetTeamsBeforeGame(game.alliance) ? player.team : -1;
		const bool offline = (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER) && !NetPlay.bComms;
		row.detail = WzString::fromUtf8(offline ? _("Add an AI or close the slot") : _("Waiting for a player"));
	}
	else
	{
		row.kind = LobbySlotKind::Closed;
		row.name = WzString::fromUtf8(_("Closed"));
	}
	setActions(row, rules);
	return row;
}

static int customLimitCount()
{
	if (!bLimiterLoaded || asStructureStats == nullptr)
	{
		return static_cast<int>(ingame.structureLimits.size());
	}
	int count = 0;
	for (const auto &limit : ingame.structureLimits)
	{
		if (limit.id < numStructureStats && limit.limit != asStructureStats[limit.id].base.limit)
		{
			++count;
		}
	}
	return count;
}

static LobbyOptionView optionView(const LobbyRules::State &rules, LobbyRules::Option option, int value)
{
	LobbyOptionView view;
	view.value = value;
	view.canChange = static_cast<bool>(LobbyRules::canChangeOption(rules, option));
	return view;
}

/// The waiting room's counts and status line
static void waitingRoomStatus(LobbyView &view)
{
	int notReadyPlayers = 0;
	int readyPlayers = 0;
	int notReadySpectators = 0;
	bool hostReady = false;
	for (size_t player = 0; player < NetPlay.players.size(); ++player)
	{
		const PLAYER &p = NetPlay.players[player];
		if (p.allocated)
		{
			if (p.ready)
			{
				readyPlayers += (player < game.maxPlayers) ? 1 : 0;
				hostReady = hostReady || player == NetPlay.hostPlayer;
			}
			else if (player < game.maxPlayers)
			{
				++notReadyPlayers;
			}
			else
			{
				++notReadySpectators;
			}
		}
		else if (p.ai >= 0 && player < game.maxPlayers)
		{
			++readyPlayers;
		}
	}
	view.roomReadyPlayers = readyPlayers;
	view.roomNotReadyPlayers = notReadyPlayers;

	const char *status = nullptr;
	if (allPlayersOnSameTeam(-1) != -1)
	{
		status = (notReadyPlayers + readyPlayers > 1) ? _("Waiting for host to configure teams") : _("Waiting for players");
	}
	else if (!NetPlay.players[realSelectedPlayer].ready)
	{
		status = (NETgetDownloadProgress(realSelectedPlayer) != 100) ? _("Downloading map / mods") : _("Waiting for you to check ready");
	}
	else if (readyPlayers > 0 && notReadyPlayers > 0)
	{
		status = _("Waiting for players");
	}
	else if (!hostReady && NetPlay.players[NetPlay.hostPlayer].isSpectator)
	{
		status = _("Waiting for host to start game");
	}
	else if (notReadySpectators > 0)
	{
		status = _("Waiting for spectators");
	}
	else
	{
		status = _("Waiting for players");
	}
	view.waitingStatus = WzString::fromUtf8(status);
}

LobbyView lobbyCurrentView(bool spectatorHost)
{
	if (testView != nullptr)
	{
		return *testView;
	}

	const LobbyRules::State rules = currentLobbyRulesState();
	LobbyView view;
	view.self = selectedPlayer;
	view.online = NetPlay.bComms;
	if (challengeActive)
	{
		view.mode = LobbyMode::Challenge;
	}
	else if (!NetPlay.bComms && ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		view.mode = LobbyMode::Skirmish;
	}
	else if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		view.mode = (NetPlay.isHost) ? LobbyMode::Host : LobbyMode::Setup;
	}
	else
	{
		view.mode = LobbyMode::Client;
	}
	view.blindMode = game.blindMode;
	view.waitingRoom = !LobbyRules::seesOtherPlayers(rules);
	view.spectatorHost = (view.mode == LobbyMode::Setup) ? spectatorHost : (NetPlay.hostPlayer >= MAX_PLAYER_SLOTS);
	view.gameName = WzString::fromUtf8(game.name);
	if (NetPlay.hostPlayer < NetPlay.players.size())
	{
		view.hostName = WzString::fromUtf8(getPlayerName(NetPlay.hostPlayer));
	}
	view.passwordSet = NetPlay.GamePassworded;
	view.listing = NetPlay.isHost ? NETgetLobbyListing() : LOBBY_LISTING::NONE;

	const LobbyRules::Result checkReady = LobbyRules::canCheckReady(rules);
	const bool canCheckReady = static_cast<bool>(checkReady);
	view.canCheckReady = canCheckReady;
	view.readyWaitsForSlots = checkReady.reason == LobbyRules::Reason::OpenSlots;
	view.readyNeeded = NetPlay.bComms && !NetPlay.players[selectedPlayer].ready && multiplayPlayersShouldCheckReady();

	if (ingame.localOptionsReceived)
	{
		for (uint32_t i = 0; i < MAX_PLAYERS; ++i)
		{
			if (isSpectatorOnlySlot(i))
			{
				continue;
			}
			LobbySlotView row = slotRow(i, rules, canCheckReady);
			row.number = static_cast<uint32_t>(NetPlay.players[i].position) + 1;
			if (row.kind != LobbySlotKind::Closed)
			{
				++view.playerSlots;
			}
			if (row.kind == LobbySlotKind::Human || row.kind == LobbySlotKind::AI)
			{
				++view.playersTaken;
			}
			view.players.push_back(row);
		}
		std::sort(view.players.begin(), view.players.end(), [](const LobbySlotView &a, const LobbySlotView &b) { return a.number < b.number; });

		const bool seatsChangeable = static_cast<bool>(LobbyRules::canChangeSpectatorSeats(rules));
		uint32_t seat = 0;
		for (uint32_t i = MAX_PLAYER_SLOTS; i < MAX_CONNECTED_PLAYERS; ++i)
		{
			const PLAYER &player = NetPlay.players[i];
			if (!player.isSpectator || player.ai != AI_OPEN)
			{
				continue;
			}
			LobbySlotView row;
			if (player.allocated)
			{
				row = humanRow(i, rules, canCheckReady);
				++view.spectatorsTaken;
			}
			else
			{
				row.slot = i;
				row.kind = LobbySlotKind::SpectatorSeat;
				row.spectator = true;
				row.name = WzString::fromUtf8(_("Open seat"));
				row.canCloseSeat = seatsChangeable;
			}
			row.number = ++seat;
			++view.spectatorSeats;
			view.spectators.push_back(row);
		}
	}

	for (size_t i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		const PLAYER &player = NetPlay.players[i];
		if (!player.allocated)
		{
			continue;
		}
		++view.humanCount;
		if (player.ready && ingame.PingTimes[i] < PING_LIMIT)
		{
			++view.readyCount;
		}
		else
		{
			++view.waitingFor;
		}
	}
	view.oneTeam = (view.playersTaken > 0) && allPlayersOnSameTeam(-1) != -1;
	view.tooFew = view.playersTaken < 2;
	view.starting = multiplayIsStartingGame();

	const LobbySlotView *you = view.yourSlot();
	view.youSpectate = (you != nullptr) ? you->spectator : NetPlay.players[selectedPlayer].isSpectator;
	view.youReady = NetPlay.players[selectedPlayer].ready;
	view.canToggleReady = static_cast<bool>(LobbyRules::canToggleReady(rules, selectedPlayer));
	view.canStartHosting = static_cast<bool>(LobbyRules::canStartHosting(rules));
	view.canChangeSpectatorSeats = static_cast<bool>(LobbyRules::canChangeSpectatorSeats(rules));
	view.canOpenSpectatorSeat = view.canChangeSpectatorSeats && rules.canOpenSpectatorSlot;
	view.canSetEveryonesFreeChat = static_cast<bool>(LobbyRules::canSetEveryonesFreeChat(rules));
	view.canSendFreeChat = static_cast<bool>(LobbyRules::canSendFreeChat(rules));
	view.canChangeMap = static_cast<bool>(LobbyRules::canChangeOption(rules, LobbyRules::Option::Map));
	view.canChangeLimits = static_cast<bool>(LobbyRules::canChangeOption(rules, LobbyRules::Option::StructureLimits));
	view.canChangeHostOptions = view.online && static_cast<bool>(LobbyRules::canChangeLocks(rules));
	view.canEditGameName = static_cast<bool>(LobbyRules::canChangeOption(rules, LobbyRules::Option::GameName)) && NetPlay.bComms;
	view.canEditPassword = static_cast<bool>(LobbyRules::canChangeOption(rules, LobbyRules::Option::Password)) && NetPlay.bComms;
	view.canChangeHostRole = view.mode == LobbyMode::Setup;
	view.canChangeBlindMode = view.mode == LobbyMode::Setup && spectatorHost;
	view.teamsShown = alliancesSetTeamsBeforeGame(game.alliance);
	view.teamCount = static_cast<int>(game.maxPlayers);
	view.showsWatchInstead = !view.youSpectate && static_cast<bool>(LobbyRules::canMoveToSpectators(rules, selectedPlayer));
	view.showsAskToPlay = view.youSpectate && static_cast<bool>(LobbyRules::canMoveToPlayers(rules, selectedPlayer));

	view.scavengers = optionView(rules, LobbyRules::Option::Scavengers, game.scavengers);
	view.alliances = optionView(rules, LobbyRules::Option::Alliances, game.alliance);
	view.power = optionView(rules, LobbyRules::Option::Power, game.power);
	view.bases = optionView(rules, LobbyRules::Option::Bases, game.base);
	view.techLevel = optionView(rules, LobbyRules::Option::TechLevel, game.techLevel);
	view.mapHasScavengers = game.mapHasScavengers;
	view.customLimits = customLimitCount();
	view.unitLimit = game.unitLimitSetting;
	view.forceLimits = (ingame.flags & MPFLAGS_FORCELIMITS) != 0;

	view.mapName = WzString::fromUtf8(game.map);
	view.mapPlayers = game.maxPlayers;
	waitingRoomStatus(view);
	return view;
}
