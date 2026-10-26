// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025  Warzone 2100 Project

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
/** \file
 *  Defaults Options form
 */

#include "optionsforms.h"
#include "../widgets/optionspickers.h"
#include "../menu/menuskin.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"

#include "../../warzoneconfig.h"
#include "lib/ivis_opengl/bitimage.h"
#include "../../difficulty.h"
#include "../../multiint.h"
#include "../../multiplay.h"
#include "../../clparse.h"
#include "../../frend.h"
#include "../campaign.h"

#include <fmt/core.h>

// MARK: -

/// Draws a unit color's flag: the game's flag sprite in the Classic skin, a simple flag in the Modern one, or a question
/// mark for Random (`randomMark`, which the picker owns, so that its texture goes with the picker)
static void drawUnitColorFlag(const WzRect& rect, optional<unsigned> tc, const MenuState& state, MenuText& randomMark)
{
	MenuSkin& skin = currentMenuSkin();
	if (!tc.has_value())
	{
		randomMark.drawCentered(skin, rect, state.disabled ? skin.colors().label : skin.colors().text);
		return;
	}
	const PIELIGHT colour = pal_GetTeamColour(static_cast<int>(tc.value()));
	if (skin.id() == MenuSkinId::Classic)
	{
		const int w = iV_GetImageWidth(FrontImages, IMAGE_PLAYERN);
		const int h = iV_GetImageHeight(FrontImages, IMAGE_PLAYERN);
		iV_DrawImageTc(FrontImages, IMAGE_PLAYERN, IMAGE_PLAYERN + 1, rect.x() + (rect.width() - w) / 2, rect.y() + (rect.height() - h) / 2, colour);
		return;
	}
	// A steel pole with a ball on top, and the flag in the color
	const float size = static_cast<float>(std::min(rect.width(), rect.height()));
	const float x0 = static_cast<float>(rect.x()) + (static_cast<float>(rect.width()) - size) / 2.f;
	const float y0 = static_cast<float>(rect.y()) + (static_cast<float>(rect.height()) - size) / 2.f;
	const PIELIGHT steel = pal_RGBA(196, 204, 214, 255);
	const float poleW = std::max(1.5f, size * 0.09f);
	const float poleX = x0 + size * 0.22f;
	UiBoxStyle pole;
	pole.fill = steel;
	pie_DrawRoundedBox(poleX, y0 + size * 0.12f, poleX + poleW, y0 + size * 0.96f, pole);
	UiBoxStyle ball;
	const float ballD = poleW * 1.8f;
	ball.corners = glm::vec4(ballD / 2.f);
	ball.fill = steel;
	pie_DrawRoundedBox(poleX + poleW / 2.f - ballD / 2.f, y0 + size * 0.04f, poleX + poleW / 2.f + ballD / 2.f, y0 + size * 0.04f + ballD, ball);
	UiBoxStyle flag;
	flag.corners = glm::vec4(0.f, size * 0.12f, 0.f, size * 0.12f);
	flag.fill = colour;
	// (a light edge on the dark colors, which would vanish on the panel)
	const int luma = (299 * colour.byte.r + 587 * colour.byte.g + 114 * colour.byte.b) / 1000;
	flag.border = luma < 64 ? pal_RGBA(255, 255, 255, 120) : pal_RGBA(0, 0, 0, 110);
	flag.borderWidth = 1.f;
	pie_DrawRoundedBox(poleX + poleW, y0 + size * 0.16f, x0 + size * 0.86f, y0 + size * 0.58f, flag);
}

/// The unit color choices: the colors, and Random for none
static std::shared_ptr<OptionsPicker<optional<unsigned>>> makeUnitColorPicker(const std::vector<optional<unsigned>>& colours, const std::function<optional<unsigned>()>& getCurrent, const std::function<bool (optional<unsigned>)>& onSelect)
{
	auto picker = OptionsPicker<optional<unsigned>>::make(OptionsPickerWidget::Style::Strip,
		[colours, getCurrent]() {
			OptionChoices<optional<unsigned>> result;
			for (const auto& tc : colours)
			{
				result.choices.push_back({ tc.has_value() ? WzString::fromUtf8(getColourName(static_cast<int>(tc.value()))) : WzString(_("Random")), "", tc });
			}
			result.setCurrentIdxForValue(getCurrent());
			return result;
		},
		[onSelect](const auto& newValue) -> bool {
			return onSelect(newValue);
		}, true
	);
	auto randomMark = std::make_shared<MenuText>(MenuFont::BodyBold);
	randomMark->setText("?");
	picker->setDrawChoice([colours, randomMark](const WzRect& rect, size_t index, const MenuState& state) {
		if (index < colours.size())
		{
			drawUnitColorFlag(rect, colours[index], state, *randomMark);
		}
	});
	return picker;
}

// MARK: -

OptionsDropdown<uint32_t>::PopulateFunc makeInactivityTimeoutOptionsDropdownPopulateFunc()
{
	return []() {
		OptionChoices<uint32_t> result;
		result.choices = {
			{ _("Off"), "", 0 }
		};
		for (uint32_t inactivityMinutes = MIN_MPINACTIVITY_MINUTES; inactivityMinutes <= (MIN_MPINACTIVITY_MINUTES + 6); inactivityMinutes++)
		{
			result.choices.push_back({ WzString::format(_("%u minutes"), inactivityMinutes), "", inactivityMinutes });
		}
		auto currValue = war_getMPInactivityMinutes();
		if (!result.setCurrentIdxForValue(currValue))
		{
			// add "Custom" item
			result.choices.push_back({ WzString::format(_("%u minutes"), currValue), "", currValue });
			result.currentIdx = result.choices.size() - 1;
		}
		return result;
	};
}

OptionsDropdown<int>::PopulateFunc makeLagKickOptionsDropdownPopulateFunc()
{
	return []() {
		OptionChoices<int> result;
		result.choices = {
			{ _("Off"), "", 0 }
		};
		for (int lagKickSeconds = 60; lagKickSeconds <= 120; lagKickSeconds += 30)
		{
			result.choices.push_back({ WzString::format(_("%u seconds"), lagKickSeconds), "", lagKickSeconds });
		}
		auto currValue = war_getAutoLagKickSeconds();
		if (!result.setCurrentIdxForValue(currValue))
		{
			// add "Custom" item
			result.choices.push_back({ WzString::format(_("%u seconds"), currValue), "", currValue });
			result.currentIdx = result.choices.size() - 1;
		}
		return result;
	};
}

OptionsDropdown<uint32_t>::PopulateFunc makeGameTimeLimitOptionsDropdownPopulateFunc()
{
	return []() {
		OptionChoices<uint32_t> result;
		result.choices = {
			{ _("Off"), "", 0 }
		};
		auto addGameTimeLimitMinutesOption = [&](uint32_t gameTimeLimitMinutes) {
			std::string buttonText;
			if (gameTimeLimitMinutes >= 120)
			{
				std::string hoursFloatStr = fmt::format("{:#}", static_cast<float>(gameTimeLimitMinutes) / 60.f);
				buttonText = astringf(_("%s hours"), hoursFloatStr.c_str());
			}
			else
			{
				buttonText = astringf(_("%u minutes"), gameTimeLimitMinutes);
			}
			result.choices.push_back({ WzString::fromUtf8(buttonText), "", gameTimeLimitMinutes });
		};
		for (uint32_t gameTimeLimitMinutes = MIN_MPGAMETIMELIMIT_MINUTES; gameTimeLimitMinutes <= (MIN_MPGAMETIMELIMIT_MINUTES + (15 * 10)); gameTimeLimitMinutes += 15)
		{
			addGameTimeLimitMinutesOption(gameTimeLimitMinutes);
		}
		auto currValue = war_getMPGameTimeLimitMinutes();
		if (!result.setCurrentIdxForValue(currValue))
		{
			// add custom value
			addGameTimeLimitMinutesOption(currValue);
			result.currentIdx = result.choices.size() - 1;
		}
		return result;
	};
}

std::shared_ptr<OptionsForm> makeDefaultsOptionsForm()
{
	auto result = OptionsForm::make();

	// Campaign:
	result->addSection(OptionsSection(N_("Campaign"), ""), true);
	{
		auto optionInfo = OptionInfo("defaults.campaign.unitColor", N_("Unit Color"), N_("Your color when playing the campaign. (More limited options, as some are reserved for the campaign's AI players.)"));
		// Valid colors for SP are 0, 4-7. (Some are reserved for AI players.)
		std::vector<unsigned> validSPColors = {0, 4, 5, 6, 7};
		std::vector<optional<unsigned>> colours(validSPColors.begin(), validSPColors.end());
		auto valueChanger = makeUnitColorPicker(colours,
			[validSPColors]() -> optional<unsigned> {
				auto currValue = war_GetSPcolor();
				if (std::find(validSPColors.begin(), validSPColors.end(), currValue) == validSPColors.end())
				{
					currValue = 0;
				}
				return currValue;
			},
			[](optional<unsigned> tc) -> bool {
				if (!tc.has_value()) { return false; }
				war_SetSPcolor(tc.value());
				return true;
			}
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.campaign.difficultyLevel", N_("Difficulty Level"), "");
		auto valueChanger = OptionsPicker<DIFFICULTY_LEVEL>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<DIFFICULTY_LEVEL> result;
				std::vector<DIFFICULTY_LEVEL> availableDifficultyLevels = { DL_SUPER_EASY, DL_EASY, DL_NORMAL, DL_HARD, DL_INSANE };
				for (const auto& level : availableDifficultyLevels)
				{
					result.choices.push_back({ difficultyLevelToString(level), getCampaignDifficultyDescriptionString(level), level });
				}
				result.setCurrentIdxForValue(getDifficultyLevel());
				return result;
			},
			[](const auto& newValue) -> bool {
				setDifficultyLevel(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Skirmish & Multiplayer:
	result->addSection(OptionsSection(N_("Skirmish & Multiplayer"), ""), true);
	{
		auto optionInfo = OptionInfo("defaults.multiplayer.unitColor", N_("Unit Color"), N_("Your default color choice when you start a skirmish or join a game (if it's available)."));
		std::vector<optional<unsigned>> colours = {nullopt};
		for (unsigned tc = 0; tc < MAX_PLAYERS_IN_GUI; ++tc)
		{
			colours.push_back(tc);
		}
		auto valueChanger = makeUnitColorPicker(colours,
			[]() -> optional<unsigned> {
				auto currValue = war_getMPcolour();
				if (currValue < 0)
				{
					return nullopt;
				}
				return static_cast<unsigned>(currValue);
			},
			[](optional<unsigned> tc) -> bool {
				war_setMPcolour(tc.value_or(-1));
				return true;
			}
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("defaults.multiplayer.defaultAI", N_("Default AI"), N_("The default AI that fills AI slots in skirmish, and when you host."));
		optionInfo.setRequiresRestart(true);
		auto valueChanger = OptionsDropdown<WzString>::make(
			[]() {
				OptionChoices<WzString> result;
				const auto& aidata = getAIData();
				for (size_t i = 0; i < aidata.size(); ++i)
				{
					result.choices.push_back({ aidata[i].name, "", aidata[i].js });
				}
				result.setCurrentIdxForValue(WzString::fromUtf8(getDefaultSkirmishAI()));
				return result;
			},
			[](const auto& newValue) -> bool {
				setDefaultSkirmishAI(newValue.toUtf8());
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	return result;
}
