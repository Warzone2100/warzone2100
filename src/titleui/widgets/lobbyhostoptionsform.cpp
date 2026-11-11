// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2024-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
 *  The host's lobby options form
 */

#include "lobbyhostoptionsform.h"
#include "src/frontend.h"
#include "src/frend.h"
#include "src/intimage.h"
#include "src/multiint.h"
#include "src/multiplay.h"
#include "src/warzoneconfig.h"

#include "lib/widget/label.h"
#include "lib/widget/button.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"

#include "lib/netplay/netplay.h"
#include "lib/netplay/netlobby.h"

#include "src/titleui/multiplayer.h"

#include "frontendimagebutton.h"
#include "optionsform.h"
#include "src/titleui/options/optionsforms.h"

// MARK: - Helper functions

static bool hasOpenSpectatorOnlySlots()
{
	// Look for a spectator slot that's available
	for (int i = 0; i < MAX_CONNECTED_PLAYERS; i++)
	{
		if (!isSpectatorOnlySlot(i))
		{
			continue;
		}
		if (game.mapHasScavengers && NetPlay.players[i].position == scavengerSlot())
		{
			continue; // skip it
		}
		if (i == PLAYER_FEATURE)
		{
			continue; // skip it
		}
		if (NetPlay.players[i].isSpectator && NetPlay.players[i].ai == AI_OPEN && !NetPlay.players[i].allocated)
		{
			// found available spectator-only slot
			return true;
		}
	}
	return false;
}

static void closeAllOpenSpectatorOnlySlots()
{
	ASSERT_HOST_ONLY(return);
	for (int i = 0; i < MAX_CONNECTED_PLAYERS; i++)
	{
		if (!isSpectatorOnlySlot(i))
		{
			continue;
		}
		if (game.mapHasScavengers && NetPlay.players[i].position == scavengerSlot())
		{
			continue; // skip it
		}
		if (i == PLAYER_FEATURE)
		{
			continue; // skip it
		}
		if (NetPlay.players[i].isSpectator && NetPlay.players[i].ai == AI_OPEN && !NetPlay.players[i].allocated)
		{
			// found available spectator-only slot
			// close it
			NetPlay.players[i].ai = AI_CLOSED;
			NetPlay.players[i].isSpectator = false;
			NETBroadcastPlayerInfo(i);
		}
	}
}

static void enableSpectatorJoin(bool enabled)
{
	if (enabled)
	{
		// add max spectator slots
		bool success = false;
		do {
			success = NETopenNewSpectatorSlot();
		} while (success);
	}
	else
	{
		// disable any open / unoccupied spectator slots
		closeAllOpenSpectatorOnlySlots();
	}
	netPlayersUpdated = true;
}
static bool hasGameCurrentlyHostedInLobby()
{
	return !NET_getCurrentHostedLobbyGameId().empty();
}

OptionInfo::AvailabilityResult IsGameHostedInLobby(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = hasGameCurrentlyHostedInLobby();
	result.localizedUnavailabilityReason = _("Game must be listed in lobby to support this option.");
	return result;
}

OptionInfo::OptionAvailabilityCondition MakeIsLobbyHostJoinOptSupportedCondition(netlobby::HostJoinOptionType optType)
{
	return [optType](const OptionInfo&) -> OptionInfo::AvailabilityResult {
		auto optAvailable = NET_getHostJoinOptionSupportedByLobby(optType);
		OptionInfo::AvailabilityResult result;
		result.available = optAvailable.value_or(false);
		if (optAvailable.has_value())
		{
			result.localizedUnavailabilityReason = _("This option is not supported by the current lobby.");
		}
		else
		{
			result.localizedUnavailabilityReason = _("Awaiting lobby information...");
		}
		return result;
	};
}

static bool lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType optType)
{
	return hasGameCurrentlyHostedInLobby() && NET_getHostJoinOptionSupportedByLobby(optType).value_or(false);
}

std::shared_ptr<OptionsForm> makeLobbyHostOptionsForm(const std::weak_ptr<WzMultiplayerOptionsTitleUI>& weakTitleUI)
{
	std::weak_ptr<WzMultiplayerOptionsTitleUI> weakTitleUICopy = weakTitleUI;
	auto result = OptionsForm::make();

	// Slot Options
	result->addSection(OptionsSection(N_("Slot Options"), ""), true);
	{
		auto optionInfo = OptionInfo("mp.spectatorjoin", N_("Spectator Join"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("Allow"), "", true },
				};
				bool hasOpenSpectatorSlots = hasOpenSpectatorOnlySlots();
				result.setCurrentIdxForValue(hasOpenSpectatorSlots);
				return result;
			},
			[weakTitleUICopy](const auto& newValue) -> bool {
				auto strongTitleUI = weakTitleUICopy.lock();
				ASSERT_OR_RETURN(false, strongTitleUI != nullptr, "No Title UI?");
				enableSpectatorJoin(newValue);
				strongTitleUI->updatePlayers();
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("mp.locked.teams", N_("Teams"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Locked"), "", true },
					{ _("Allow Change"), "", false },
				};
				result.setCurrentIdxForValue(getLockedOptions().teams);
				return result;
			},
			[weakTitleUICopy](const auto& newValue) -> bool {
				auto newLocked = getLockedOptions();
				newLocked.teams = newValue;
				updateLockedOptionsOnHost(newLocked);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("mp.locked.position", N_("Position"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Locked"), "", true },
					{ _("Allow Change"), "", false },
				};
				result.setCurrentIdxForValue(getLockedOptions().position);
				return result;
			},
			[weakTitleUICopy](const auto& newValue) -> bool {
				auto newLocked = getLockedOptions();
				newLocked.position = newValue;
				updateLockedOptionsOnHost(newLocked);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Game Options
	result->addSection(OptionsSection(N_("Game Options"), ""), true);
	{
		auto optionInfo = OptionInfo("defaults.hosting.inactivityTimeout", N_("Inactivity Timeout"), "");
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsDropdown<uint32_t>::make(
			makeInactivityTimeoutOptionsDropdownPopulateFunc(),
			[](const auto& newValue) -> bool {
				war_setMPInactivityMinutes(newValue);
				game.inactivityMinutes = war_getMPInactivityMinutes();
				sendOptions();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.lagKick", N_("Lag Kick"), "");
		auto valueChanger = OptionsDropdown<int>::make(
			makeLagKickOptionsDropdownPopulateFunc(),
			[](const auto& newValue) -> bool {
				war_setAutoLagKickSeconds(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.gameTimeLimit", N_("Game Time Limit"), "");
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsDropdown<uint32_t>::make(
			makeGameTimeLimitOptionsDropdownPopulateFunc(),
			[](const auto& newValue) -> bool {
				war_setMPGameTimeLimitMinutes(newValue);
				game.gameTimeLimitMinutes = war_getMPGameTimeLimitMinutes();
				sendOptions();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Host Join Options
	result->addSection(OptionsSection(N_("Lobby Join Options"), ""), true);
	{
		auto optionInfo = OptionInfo("mp.hostjoinoptions.botprot", N_("Bot Protection"), N_("Whether automated bots or tools can join or gather host connection info (including your IP address). If you are encountering undesirable joins, spammers, or other abuse, you may wish to enable this option."));
		optionInfo.addAvailabilityCondition(IsGameHostedInLobby);
		optionInfo.addAvailabilityCondition(MakeIsLobbyHostJoinOptSupportedCondition(netlobby::HostJoinOptionType::BotProt));
		auto valueChanger = OptionsDropdown<netlobby::HostJoinOptionValue>::make(
			[]() {
				OptionChoices<netlobby::HostJoinOptionValue> result;
				result.choices = {
					{ _("Block Known Bots"), _("Block known bots or automated tools."), netlobby::HostJoinOptionValue::BlockAll },
					{ _("Disabled"), "", netlobby::HostJoinOptionValue::Allow },
				};
				result.setCurrentIdxForValue(lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType::BotProt) ? NETgetLobbyHostJoinOptions().botProt : netlobby::HostJoinOptionValue::Allow );
				return result;
			},
			[weakTitleUICopy](const auto& newValue) -> bool {
				if (!lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType::BotProt)) { return false; }
				auto opts = NETgetLobbyHostJoinOptions();
				opts.botProt = newValue;
				NETsetLobbyHostJoinOptions(opts);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("mp.hostjoinoptions.proxyips", N_("Proxy / VPN Connections"), N_("Proxies / VPNs hide the true source of connections. May be used by players trying to evade bans or hide their identity."));
		optionInfo.addAvailabilityCondition(IsGameHostedInLobby);
		optionInfo.addAvailabilityCondition(MakeIsLobbyHostJoinOptSupportedCondition(netlobby::HostJoinOptionType::ProxyIPs));
		auto valueChanger = OptionsDropdown<netlobby::HostJoinOptionValue>::make(
			[]() {
				OptionChoices<netlobby::HostJoinOptionValue> result;
				WzString susHelpDescription = _("Block suspicious connections from proxies / VPNs.");
				susHelpDescription += " ";
				susHelpDescription += _("(Recommended)");
				result.choices = {
					{ _("Block All"), _("Block all connections from proxies / VPNs."), netlobby::HostJoinOptionValue::BlockAll },
					{ _("Block Suspicious"), susHelpDescription, netlobby::HostJoinOptionValue::BlockSuspicious },
					{ _("Allow"), "", netlobby::HostJoinOptionValue::Allow },
				};
				result.setCurrentIdxForValue(lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType::ProxyIPs) ? NETgetLobbyHostJoinOptions().proxyIPs : netlobby::HostJoinOptionValue::Allow );
				return result;
			},
			[weakTitleUICopy](const auto& newValue) -> bool {
				if (!lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType::ProxyIPs)) { return false; }
				auto opts = NETgetLobbyHostJoinOptions();
				opts.proxyIPs = newValue;
				NETsetLobbyHostJoinOptions(opts);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("mp.hostjoinoptions.hostingips", N_("Hosting Provider IPs"), N_("Server hosting providers. May be used by automated tools, port scanners, or players trying to evade bans."));
		optionInfo.addAvailabilityCondition(IsGameHostedInLobby);
		optionInfo.addAvailabilityCondition(MakeIsLobbyHostJoinOptSupportedCondition(netlobby::HostJoinOptionType::HostingIPs));
		auto valueChanger = OptionsDropdown<netlobby::HostJoinOptionValue>::make(
			[]() {
				OptionChoices<netlobby::HostJoinOptionValue> result;
				result.choices = {
					{ _("Block All"), _("Block all connections from hosting provider IPs."), netlobby::HostJoinOptionValue::BlockAll },
					{ _("Block Suspicious"), _("Block suspicious connections from hosting provider IPs."), netlobby::HostJoinOptionValue::BlockSuspicious },
					{ _("Allow"), "", netlobby::HostJoinOptionValue::Allow },
				};
				result.setCurrentIdxForValue(lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType::HostingIPs) ? NETgetLobbyHostJoinOptions().hostingIPs : netlobby::HostJoinOptionValue::Allow);
				return result;
			},
			[weakTitleUICopy](const auto& newValue) -> bool {
				if (!lobbyHostJoinOptionEnabled(netlobby::HostJoinOptionType::HostingIPs)) { return false; }
				auto opts = NETgetLobbyHostJoinOptions();
				opts.hostingIPs = newValue;
				NETsetLobbyHostJoinOptions(opts);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("mp.hostjoinoptions.lobbyjoinbypass", N_("Lobby Join Bypass"), N_("Allow clients to bypass lobby join via direct port:ip connection. (May enable trolls to bypass lobby anti-abuse protections.)"));
		optionInfo.addAvailabilityCondition(IsGameHostedInLobby);
		auto valueChanger = OptionsDropdown<LobbyHostDirectJoinOption>::make(
			[]() {
				OptionChoices<LobbyHostDirectJoinOption> result;
				WzString allowAllDescription = _("Allow any IP to direct join. Bypasses lobby anti-abuse protections.");
				allowAllDescription += " ";
				allowAllDescription += _("(Not Recommended)");
				result.choices = {
					{ _("Off"), _("Do not allow direct joins. Require joining through the lobby."), LobbyHostDirectJoinOption::None },
					{ _("Local"), _("Allow local / LAN IPs to direct join. Require others to join through the lobby."), LobbyHostDirectJoinOption::Local },
					{ _("Allow All"), allowAllDescription, LobbyHostDirectJoinOption::All },
				};
				result.setCurrentIdxForValue(hasGameCurrentlyHostedInLobby() ? NETgetLobbyHostDirectJoinOption() : LobbyHostDirectJoinOption::All);
				return result;
			},
			[](const auto& newValue) -> bool {
				if (!hasGameCurrentlyHostedInLobby()) { return false; }
				NETsetLobbyHostDirectJoinOption(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	return result;
}
