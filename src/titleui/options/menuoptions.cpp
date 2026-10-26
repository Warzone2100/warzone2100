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
 *  The Menus section of the Interface options form
 */

#include "menuoptions.h"
#include "optionsforms.h"
#include "../widgets/optionspickers.h"

#include "../mainmenu.h"
#include "../menu/menuskin.h"
#include "../menuscene/menuscene.h"
#include "../../hud/hudsettings.h"
#include "../../hud/hudskin.h"
#include "../../warzoneconfig.h"
#include "lib/framework/input.h"

void addMenuOptions(const std::shared_ptr<OptionsForm> &form)
{
	form->addSection(OptionsSection(N_("Menus"), N_("The look of the title screens.")), true);
	{
		auto optionInfo = OptionInfo("interface.menus.skin", N_("Menu Skin"), N_("The menu appearance."));
		auto valueChanger = OptionsPicker<MenuSkinId>::make(OptionsPickerWidget::Style::Tiles,
			[]() {
				OptionChoices<MenuSkinId> result;
				result.choices = {
					{ _("Modern"), _("Dark panels over the Design Bay, in the accent color."), MenuSkinId::Modern },
					{ _("Classic"), _("The original menus' blue panels and classic highlights."), MenuSkinId::Classic },
				};
				result.setCurrentIdxForValue(menuSkinSettings().skin);
				return result;
			},
			[](const auto& newValue) -> bool {
				MenuSkinSettings settings = menuSkinSettings();
				settings.skin = newValue;
				menuSetSkinSettings(settings);
				return true;
			}, true
		);
		valueChanger->setDrawChoice([](const WzRect& rect, size_t index, const MenuState&) {
			optionsDrawSkinSketch(rect, index == 0 ? OptionsSkinSketch::MenuModern : OptionsSkinSketch::MenuClassic, hudAccentColor(hudSettings().accent));
		});
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menus.corners", N_("Menu Corners"), N_("The Modern skin's corner appearance."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = menuSkinSettings().skin == MenuSkinId::Modern;
			availability.localizedUnavailabilityReason = _("The Classic skin's corners are square.");
			return availability;
		});
		auto valueChanger = OptionsPicker<MenuCorners>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<MenuCorners> result;
				result.choices = {
					{ _("Chamfered"), "", MenuCorners::Chamfered },
					{ _("Rounded"), "", MenuCorners::Rounded },
				};
				result.setCurrentIdxForValue(menuSkinSettings().corners);
				return result;
			},
			[](const auto& newValue) -> bool {
				MenuSkinSettings settings = menuSkinSettings();
				settings.corners = newValue;
				menuSetSkinSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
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
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menuSceneQuality", N_("Menu Background Quality"), N_("The appearance and quality of the Design Bay rendering and effects. Higher levels look better, but may require a more powerful graphics card."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = !menuScene_Unsupported() && war_getMenuBackgroundMode() != MENU_BACKGROUND_MODE::CLASSIC;
			availability.localizedUnavailabilityReason = _("Only used by the Design Bay menu background.");
			return availability;
		});
		auto valueChanger = OptionsPicker<MENU_SCENE_QUALITY>::make(OptionsPickerWidget::Style::Segments,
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
		form->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("interface.menuSceneSurprises", N_("Seasonal Surprises"), N_("The Design Bay marks some holidays and other seasonal / special occasions."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = !menuScene_Unsupported() && war_getMenuBackgroundMode() != MENU_BACKGROUND_MODE::CLASSIC;
			availability.localizedUnavailabilityReason = _("Only used by the Design Bay menu background.");
			return availability;
		});
		auto valueChanger = OptionsToggleSwitch::make(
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
		form->addOption(optionInfo, valueChanger, true, 1);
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
		form->addOption(optionInfo, valueChanger, true, 2);
	}
	{
		// (for testing)
		auto optionInfo = OptionInfo("interface.menus.listBackdrop", N_("Options List Backdrop"), N_("Makes the panel nearly opaque behind the Options list, so the Design Bay shows less through it."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(menuSkinSettings().listBackdrop);
				return result;
			},
			[](const auto& newValue) -> bool {
				MenuSkinSettings settings = menuSkinSettings();
				settings.listBackdrop = newValue;
				menuSetSkinSettings(settings);
				return true;
			}, false
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menus.logo", N_("Menu Logo"), N_("The game logo displayed on the main menu."));
		auto valueChanger = OptionsPicker<MenuLogoChoice>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<MenuLogoChoice> result;
				result.choices = {
					{ _("Automatic"), _("The skin's logo: the steel one for Modern, the original for Classic."), MenuLogoChoice::Auto },
					{ _("Steel"), _("The steel logo, tinted with the HUD's accent."), MenuLogoChoice::Modern },
					{ _("Original"), _("The original, classic logo."), MenuLogoChoice::Classic },
				};
				result.setCurrentIdxForValue(mainMenuSettings().logo);
				return result;
			},
			[](const auto& newValue) -> bool {
				MainMenuSettings settings = mainMenuSettings();
				settings.logo = newValue;
				mainMenuSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menus.subtitles", N_("Main Menu Subtitles"), N_("Additional context or information about main menu items."));
		auto valueChanger = OptionsPicker<MainMenuSubtitles>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<MainMenuSubtitles> result;
				result.choices = {
					{ _("Always"), _("A second line under each row."), MainMenuSubtitles::Always },
					{ _("Hint line"), _("One line at the foot, for what is highlighted."), MainMenuSubtitles::HintLine },
					{ _("Off"), "", MainMenuSubtitles::Off },
				};
				result.setCurrentIdxForValue(mainMenuSettings().subtitles);
				return result;
			},
			[](const auto& newValue) -> bool {
				MainMenuSettings settings = mainMenuSettings();
				settings.subtitles = newValue;
				mainMenuSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
}
