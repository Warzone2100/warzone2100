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
 *  Interface Options form
 */

#include "optionsforms.h"

#include "../../warzoneconfig.h"
#include "../menuscene/menuscene.h"
#include "../../display3d.h"
#include "../../radar.h"
#include "../../hci/groups.h"
#include "../../seqdisp.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/input.h"
#include "../../difficulty.h"
#include "../../multiint.h"
#include "../../multiplay.h"
#include "../../clparse.h"
#include "../../frend.h"
#include "../../main.h"
#include "hudoptions.h"
#include "menuoptions.h"

// MARK: -

static std::map<WzString, const char *> languageIconsMap()
{
	const std::map<WzString, const char *> iconsMap = {
		{"", "icon-system.png"},
		{"ar_SA", "lang-AR.png"},
		{"bg", "flag-BG.png"},
		{"ca_ES", "flag-ES.png"},
		{"cs_CZ", "flag-CZ.png"},
		{"da", "flag-DK.png"},
		{"de", "flag-DE.png"},
		{"el_GR", "flag-GR.png"},
		{"en", "flag-US.png"},
		{"en_GB", "flag-GB.png"},
		{"es", "flag-ES.png"},
		{"et_EE", "flag-EE.png"},
		{"eu_ES", "flag-ES.png"},
		{"fi", "flag-FI.png"},
		{"fr", "flag-FR.png"},
		{"fy_NL", "flag-NL.png"},
		{"ga_IE", "flag-IE.png"},
		{"hr", "flag-HR.png"},
		{"hu", "flag-HU.png"},
		{"id", "flag-ID.png"},
		{"it", "flag-IT.png"},
		{"ko_KR", "flag-KR.png"},
		{"la", "flag-VA.png"},
		{"lt", "flag-LT.png"},
		{"lv", "flag-LV.png"},
		{"nb_NO", "flag-NO.png"},
		{"nn_NO", "flag-NO.png"},
		{"nl", "flag-NL.png"},
		{"pl", "flag-PL.png"},
		{"pt_BR", "flag-BR.png"},
		{"pt", "flag-PT.png"},
		{"ro", "flag-RO.png"},
		{"ru", "flag-RU.png"},
		{"sk", "flag-SK.png"},
		{"sl_SI", "flag-SI.png"},
		{"sr_RS", "flag-RS.png"},
		{"sv_SE", "flag-SE.png"},
		{"sv", "flag-SE.png"},
		{"tr", "flag-TR.png"},
		{"uz", "flag-UZ.png"},
		{"uk_UA", "flag-UA.png"},
		{"zh_CN", "flag-CN.png"},
		{"zh_TW", "flag-TW.png"},
	};
	return iconsMap;
}

std::shared_ptr<OptionsForm> makeInterfaceOptionsForm(bool inGame, const std::function<void()> languageDidChangeHandler)
{
	auto result = OptionsForm::make();
	result->setRefreshOptionsOnScreenSizeChange(true);

	result->addSection(OptionsSection(N_("General"), ""), true);
	{
		auto optionInfo = OptionInfo("interface.language", N_("Language"), "");
		optionInfo.addAvailabilityCondition(IsNotInGame);
		// NOTE: By capturing a copy of pFlagsImages in the populate handler, we ensure it stays around until the OptionsDropdown is deleted
		std::shared_ptr<IMAGEFILE> flagsImagesCopy = (GetGameMode() != GS_NORMAL) ? getFlagsImages() : nullptr;
		auto valueChanger = OptionsDropdown<WzString>::make(
			[flagsImagesCopy]() {
				const bool bIsInGame = (GetGameMode() == GS_NORMAL);
				if (bIsInGame)
				{
					// shortcut to avoid loading and processing lots of strings - just populate with the currrent language (can't be changed in-game anyway)
					OptionChoices<WzString> result;
					result.choices.push_back({ getLanguageName(), "", getLanguage(), false });
					result.currentIdx = 0;
					return result;
				}
				auto locales = getLocales();
				auto iconsMap = languageIconsMap();
				OptionChoices<WzString> result;
				for (size_t i = 0; i < locales.size(); i++)
				{
					AtlasImageDef *icon = nullptr;
					auto mapIcon = iconsMap.find(locales[i].code);
					if (mapIcon != iconsMap.end())
					{
						icon = (flagsImagesCopy) ? flagsImagesCopy->find(mapIcon->second) : nullptr;
					}
					result.choices.push_back({ locales[i].name, "", locales[i].code, false, icon });
				}
				auto currentCode = WzString::fromUtf8(getLanguage());
				result.setCurrentIdxForValue(currentCode);
				return result;
			},
			[languageDidChangeHandler](const auto& newValue) -> bool {
				if (!setLanguage(newValue.toUtf8().c_str()))
				{
					return false;
				}
				// hack to update translations of AI names and tooltips
				retranslateAIs();
				// call the language change handler
				if (languageDidChangeHandler)
				{
					languageDidChangeHandler();
				}
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menuBackground", N_("Menu Background"), N_("The content shown behind the main menu."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = !menuScene_Unsupported();
			availability.localizedUnavailabilityReason = _("The animated menu background is not supported with the current graphics settings.");
			return availability;
		});
		auto valueChanger = OptionsDropdown<MENU_BACKGROUND_MODE>::make(
			[]() {
				OptionChoices<MENU_BACKGROUND_MODE> result;
				result.choices = {
					{ _("Design Bay"), _("A tank assembled live from its components, showing different combinations."), MENU_BACKGROUND_MODE::DESIGN_BAY },
					{ _("Design Bay (Minimal Motion)"), _("The Design Bay without camera motion, exploded views or flying parts."), MENU_BACKGROUND_MODE::DESIGN_BAY_MINIMAL_MOTION },
					{ _("Classic Images"), _("The classic still backdrops."), MENU_BACKGROUND_MODE::CLASSIC },
				};
				result.setCurrentIdxForValue(war_getMenuBackgroundMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMenuBackgroundMode(newValue);
				menuScene_OptionChanged();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menuSceneQuality", N_("Menu Background Quality"), N_("The appearance and quality of the Design Bay rendering and effects. Higher levels look better, but may require a more powerful graphics card."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = !menuScene_Unsupported() && war_getMenuBackgroundMode() != MENU_BACKGROUND_MODE::CLASSIC;
			availability.localizedUnavailabilityReason = _("Only used by the Design Bay menu background.");
			return availability;
		});
		auto valueChanger = OptionsDropdown<MENU_SCENE_QUALITY>::make(
			[]() {
				OptionChoices<MENU_SCENE_QUALITY> result;
				result.choices = {
					{ _("Auto"), _("Automatically calibrate the appearance based on system performance."), MENU_SCENE_QUALITY::AUTO },
					{ _("Low"), _("Studio lighting only."), MENU_SCENE_QUALITY::LOW },
					{ _("Medium"), _("Soft shadows, a reflective floor and volumetric light."), MENU_SCENE_QUALITY::MEDIUM },
					{ _("High"), _("Everything in Medium at full size, plus depth of field."), MENU_SCENE_QUALITY::HIGH },
				};
				result.setCurrentIdxForValue(war_getMenuSceneQuality());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMenuSceneQuality(newValue);
				menuScene_OptionChanged();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menuSceneSurprises", N_("Seasonal Surprises"), N_("The Design Bay marks some holidays and other seasonal / special occasions."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = !menuScene_Unsupported() && war_getMenuBackgroundMode() != MENU_BACKGROUND_MODE::CLASSIC;
			availability.localizedUnavailabilityReason = _("Only used by the Design Bay menu background.");
			return availability;
		});
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_getMenuSceneSurprises());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMenuSceneSurprises(newValue);
				menuScene_OptionChanged();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	// Occasion: hidden unless Alt (Option) is held as Options opens, or one is already chosen (to set it back)
	if (!war_getMenuSceneOccasion().empty() || keyDown(KEY_LALT) || keyDown(KEY_RALT))
	{
		auto optionInfo = OptionInfo("interface.menuSceneOccasion", N_("Occasion"), N_("Always show this occasion, whatever the date. By date: the occasions come round on their days."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = !menuScene_Unsupported() && war_getMenuBackgroundMode() != MENU_BACKGROUND_MODE::CLASSIC;
			availability.localizedUnavailabilityReason = _("Only used by the Design Bay menu background.");
			return availability;
		});
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = war_getMenuSceneSurprises();
			availability.localizedUnavailabilityReason = _("Only used when Seasonal Surprises is on.");
			return availability;
		});
		auto valueChanger = OptionsDropdown<std::string>::make(
			[]() {
				OptionChoices<std::string> result;
				result.choices.push_back({_("By date"), "", ""});
				for (const auto& choice : menuScene_OccasionChoices())
				{
					result.choices.push_back({WzString::fromUtf8(choice.second), "", choice.first});
				}
				if (!result.setCurrentIdxForValue(war_getMenuSceneOccasion()))
				{
					result.setCurrentIdxForValue(""); // (an occasion no longer in occasions.json: by the date)
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				menuScene_SetOccasion(newValue);
				return true;
			}, false, 10
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto weakOptionsForm = std::weak_ptr<OptionsForm>(result);
		auto optionInfo = OptionInfo("interface.displayscale", N_("Display Scale"), "");
		auto valueChanger = OptionsDropdown<unsigned int>::make(
			[]() {
				std::vector<unsigned int> displayScales = availableDisplayScalesSorted();
				unsigned int maximumDisplayScale = wzGetMaximumDisplayScaleForCurrentWindowSize();
				OptionChoices<unsigned int> result;
				for (unsigned int displayScale : displayScales)
				{
					if (displayScale > maximumDisplayScale)
					{
						continue;
					}
					result.choices.push_back({ WzString::number(displayScale) + "%", "", displayScale });
				}
				unsigned int currValue = war_GetDisplayScale();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({ WzString::number(currValue) + "%", "", currValue });
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[weakOptionsForm](const auto& newValue) -> bool {
				if (!wzChangeDisplayScale(newValue))
				{
					debug(LOG_WARNING, "Failed to change display scale from: %d to: %d", war_GetDisplayScale(), newValue);
					return false;
				}
				war_SetDisplayScale(newValue);
				widgScheduleTask([weakOptionsForm]() {
					auto strongOptionsForm = weakOptionsForm.lock();
					if (strongOptionsForm)
					{
						// trigger layout recalc because of the display scaling change
						strongOptionsForm->refreshOptions(true);
					}
				});
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	addMenuOptions(result);

	result->addSection(OptionsSection(N_("Game UI"), ""), true);
	{
		auto optionInfo = OptionInfo("interface.game.showFPS", N_("Show FPS"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(showFPS);
				return result;
			},
			[](const auto& newValue) -> bool {
				showFPS = newValue;
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.game.showCounts", N_("Show Unit Counts"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(showUNITCOUNT);
				return result;
			},
			[](const auto& newValue) -> bool {
				showUNITCOUNT = newValue;
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.game.showUnitRangeRings", N_("Show Unit Range Rings"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(rangeOnScreen);
				return result;
			},
			[](const auto& newValue) -> bool {
				setRangeOnScreen(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.game.groupsMenu", N_("Groups Menu"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getGroupButtonEnabled());
				return result;
			},
			[](const auto& newValue) -> bool {
				setGroupButtonEnabled(newValue);
				war_setGroupsMenuEnabled(getGroupButtonEnabled()); // persist
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.game.optionsButton", N_("Options Button"), "");
		auto valueChanger = OptionsDropdown<uint8_t>::make(
			[]() {
				OptionChoices<uint8_t> result;
				result.choices = {
					{ _("Off"), "", 0 },
					{ _("Opacity: 50%"), "", 50 },
					{ _("On"), "", 100 },
				};
				auto currValue = war_getOptionsButtonVisibility();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({ WzString::format("(Custom: %u)", static_cast<unsigned>(currValue)), "", currValue });
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[inGame](const auto& newValue) -> bool {
				war_setOptionsButtonVisibility(newValue);
				if (inGame)
				{
					intAddInGameOptionsButton(); // properly refresh button state
				}
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	addHudOptions(result);

	result->addSection(OptionsSection(N_("Radar"), ""), true);
	{
		auto optionInfo = OptionInfo("interface.game.rotateRadar", N_("Radar Orientation"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Fixed"), "", false },
					{ _("Rotating"), "", true },
				};
				result.setCurrentIdxForValue(rotateRadar);
				return result;
			},
			[](const auto& newValue) -> bool {
				rotateRadar = newValue;
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.game.radarJump", N_("Radar Jump"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Instant"), "", true },
					{ _("Tracked"), "", false },
				};
				result.setCurrentIdxForValue(war_GetRadarJump());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_SetRadarJump(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.game.radarZoom", N_("Radar Zoom"), "");
		auto valueChanger = OptionsSlider::make(MIN_RADARZOOM, MAX_RADARZOOM, RADARZOOM_STEP,
			[]() { return war_GetRadarZoom(); },
			[](int32_t newValue) {
				war_SetRadarZoom(newValue);
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	result->addSection(OptionsSection(N_("Multiplayer"), ""), true);
	{
		auto optionInfo = OptionInfo("interface.multiplayer.chat", N_("Text Chat"), N_("Whether to enable free chat in online multiplayer games. Does not affect local skirmish / challenge / campaign games."));
		auto valueChanger = OptionsDropdown<MP_CHAT_MODE>::make(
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

	result->addSection(OptionsSection(N_("Video Playback"), ""), true);
	{
		auto optionInfo = OptionInfo("interface.video.videoSize", N_("Video Size"), "");
		auto valueChanger = OptionsDropdown<FMV_MODE>::make(
			[]() {
				OptionChoices<FMV_MODE> result;
				result.choices = {
					{ _("1×"), "", FMV_1X },
					{ _("2×"), "", FMV_2X },
					{ _("Fullscreen"), "", FMV_FULLSCREEN },
				};
				result.setCurrentIdxForValue(war_GetFMVmode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_SetFMVmode(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.video.scanlines", N_("Scanlines"), "");
		auto valueChanger = OptionsDropdown<SCANLINE_MODE>::make(
			[]() {
				OptionChoices<SCANLINE_MODE> result;
				result.choices = {
					{ _("Off"), "", SCANLINES_OFF },
					{ _("50%"), "", SCANLINES_50 },
					{ _("Black"), "", SCANLINES_BLACK },
				};
				result.setCurrentIdxForValue(war_getScanlineMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setScanlineMode(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.video.subtitles", N_("Subtitles"), "");
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(seq_GetSubtitles());
				return result;
			},
			[](const auto& newValue) -> bool {
				seq_SetSubtitles(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	return result;
}
