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
 *  Multiplayer Options form
 */

#include "optionsforms.h"
#include "../profile/profilescreen.h"
#include "../profile/profilewidgets.h"
#include "../widgets/optionspickers.h"

#include "../../warzoneconfig.h"
#include "../../multiint.h"
#include "../../main.h"
#include "../../multiplay.h"
#include "lib/netplay/netplay.h"

static OptionInfo::AvailabilityResult IsLobbyIPv6Enabled(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = !war_getLobbyDisableIPv6();
	result.localizedUnavailabilityReason = _("Only useful if Enable IPv6 is On.");
	return result;
}

std::shared_ptr<OptionsForm> makeMultiplayerOptionsForm(bool inGame)
{
	auto result = OptionsForm::make();

	// Your profile (not in a game, which can't leave for it)
	if (GetGameMode() != GS_NORMAL)
	{
		result->addSection(OptionsSection(N_("Your profile"), ""), false);
		result->addWidgetRow(ProfileOptionsCard::make([]() {
			profileOpenYourProfile({WzString::fromUtf8(_("Options"))});
		}));
	}

	// Chat:
	result->addSection(OptionsSection(N_("Chat"), ""), true);
	{
		auto optionInfo = OptionInfo("interface.multiplayer.chat", N_("Text Chat"), N_("Free text chat from others in online games. Quick Chat always works. Does not affect local skirmish, challenge or campaign games."));
		auto valueChanger = OptionsPicker<MP_CHAT_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<MP_CHAT_MODE> result;
				result.choices = {
					{ _("Quick Chat Only"), _("Hide incoming free chat from other players, and only allow sending Quick Chat."), MP_CHAT_MODE::QUICK_CHAT_ONLY },
					{ _("On"), _("Allow both free chat and Quick Chat."), MP_CHAT_MODE::ON },
				};
				result.setCurrentIdxForValue(war_getMPChatMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMPChatMode(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Over a game, only Text Chat
	if (inGame)
	{
		return result;
	}

	{
		auto optionInfo = OptionInfo("interface.multiplayer.lobbyChat", N_("Lobby chat"), N_("Where the lobby shows its chat."));
		auto valueChanger = OptionsPicker<LOBBY_CHAT_LAYOUT>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<LOBBY_CHAT_LAYOUT> result;
				result.choices = {
					{ _("Under map and rules"), _("The chat spans the width under the map and the rules."), LOBBY_CHAT_LAYOUT::UNDER_MAP_AND_RULES },
					{ _("Beside players"), _("The chat fills a column beside the players, with a smaller map."), LOBBY_CHAT_LAYOUT::BESIDE_PLAYERS },
				};
				result.setCurrentIdxForValue(war_getLobbyChatLayout());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setLobbyChatLayout(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Network:
	result->addSection(OptionsSection(N_("Network"), ""), true);
	{
		auto optionInfo = OptionInfo("defaults.lobby.enableipv6", N_("Enable IPv6"), N_("Whether to list and try connecting via IPv6 (if available)."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), _("Disable connecting via IPv6, and listing IPv6-only games. Only recommended if your system has issues with IPv6 connectivity."), false },
					{ _("On"), _("Enable IPv6. If your system supports it, this is the recommended option."), true },
				};
				result.setCurrentIdxForValue(!war_getLobbyDisableIPv6());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setLobbyDisableIPv6(!newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.lobby.preferipv6", N_("Prefer IPv6 over IPv4"), N_("Prefer connecting via IPv6 over IPv4 when a game is available via both."));
		optionInfo.addAvailabilityCondition(IsLobbyIPv6Enabled);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(NETgetJoinPreferenceIPv6());
				return result;
			},
			[](const auto& newValue) -> bool {
				NETsetJoinPreferenceIPv6(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	{
		auto optionInfo = OptionInfo("defaults.hosting.portMapping", N_("Port Mapping"), N_("Use PCP, NAT-PMP, or UPnP to help configure your router / firewall to allow connections while hosting."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(NetPlay.isPortMappingEnabled);
				return result;
			},
			[](const auto& newValue) -> bool {
				NetPlay.isPortMappingEnabled = newValue;
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Hosting Defaults:
	result->addSection(OptionsSection(N_("Hosting Defaults"), N_("Starting values for games you host. Each lobby can still change them.")), true);
	{
		auto optionInfo = OptionInfo("defaults.hosting.chat", N_("Chat"), "");
		auto valueChanger = OptionsPicker<bool>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Quick Chat Only"), "", false },
					{ _("Allow All"), "", true },
				};
				result.setCurrentIdxForValue(NETgetDefaultMPHostFreeChatPreference());
				return result;
			},
			[](const auto& newValue) -> bool {
				NETsetDefaultMPHostFreeChatPreference(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.inactivityTimeout", N_("Inactivity Timeout"), N_("Kicks players who are inactive for too long."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			makeInactivityTimeoutOptionsDropdownPopulateFunc(),
			[](const auto& newValue) -> bool {
				war_setMPInactivityMinutes(newValue);
				game.inactivityMinutes = war_getMPInactivityMinutes();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.lagKick", N_("Lag Kick"), N_("Kicks players who lag the game for too long."));
		auto valueChanger = OptionsPicker<int>::make(OptionsPickerWidget::Style::Stepper,
			makeLagKickOptionsDropdownPopulateFunc(),
			[](const auto& newValue) -> bool {
				war_setAutoLagKickSeconds(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.spectatorSlots", N_("Spectator Slots"), N_("Seats for spectators. Before the match begins, players can move to spectators, and spectators can ask to play."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ _("None"), "", 0 }
				};
				for (uint32_t openSpectatorSlots = 1; openSpectatorSlots <= MAX_SPECTATOR_SLOTS; openSpectatorSlots++)
				{
					result.choices.push_back({ WzString::number(openSpectatorSlots), "", openSpectatorSlots });
				}
				result.setCurrentIdxForValue(war_getMPopenSpectatorSlots());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMPopenSpectatorSlots(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.onPlayerLeave", N_("On Player Leave"), N_("What happens to the units and structures of a player who leaves."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsPicker<PLAYER_LEAVE_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<PLAYER_LEAVE_MODE> result;
				result.choices = {
					{ _("Distribute to Team"), _("Distribute the leaving player's units and structures evenly among teammates."), PLAYER_LEAVE_MODE::SPLIT_WITH_TEAM },
					{ _("Destroy (Classic)"), _("The leaving player's units and structures are destroyed."), PLAYER_LEAVE_MODE::DESTROY_RESOURCES },
				};
				result.setCurrentIdxForValue(war_getMPPlayerLeaveMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMPPlayerLeaveMode(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.gameTimeLimit", N_("Game Time Limit"), N_("Enforce a maximum duration for matches."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			makeGameTimeLimitOptionsDropdownPopulateFunc(),
			[](const auto& newValue) -> bool {
				war_setMPGameTimeLimitMinutes(newValue);
				game.gameTimeLimitMinutes = war_getMPGameTimeLimitMinutes();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.hosting.unitLimit", N_("Unit Limit"), N_("The most units each player may have. With many player slots in use, a game may allow fewer."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsSlider::make(std::vector<int32_t>(UNIT_LIMIT_SETTING_STOPS.begin(), UNIT_LIMIT_SETTING_STOPS.end()),
			[]() { return static_cast<int32_t>(war_getMPUnitLimitSetting()); },
			[](int32_t newValue) {
				war_setMPUnitLimitSetting(static_cast<uint32_t>(newValue));
			}, false
		);
		valueChanger->setMarkValue(UNIT_LIMIT_DEFAULT);
		result->addOption(optionInfo, valueChanger, true);
	}

	return result;
}
