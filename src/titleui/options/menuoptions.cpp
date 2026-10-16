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

#include "../mainmenu.h"
#include "../menu/menuskin.h"

void addMenuOptions(const std::shared_ptr<OptionsForm> &form)
{
	form->addSection(OptionsSection(N_("Menus"), N_("The look of the title screens.")), true);
	{
		auto optionInfo = OptionInfo("interface.menus.skin", N_("Menu Skin"), N_("The menus' appearance."));
		auto valueChanger = OptionsDropdown<MenuSkinId>::make(
			[]() {
				OptionChoices<MenuSkinId> result;
				result.choices = {
					{ _("Modern"), _("Dark panels over the Design Bay, in the accent color."), MenuSkinId::Modern },
					{ _("Classic"), _("The original menus' blue panels and gold highlights."), MenuSkinId::Classic },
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
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.menus.corners", N_("Menu Corners"), N_("The Modern skin's corners."));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) {
			OptionInfo::AvailabilityResult availability;
			availability.available = menuSkinSettings().skin == MenuSkinId::Modern;
			availability.localizedUnavailabilityReason = _("The Classic skin's corners are square.");
			return availability;
		});
		auto valueChanger = OptionsDropdown<MenuCorners>::make(
			[]() {
				OptionChoices<MenuCorners> result;
				result.choices = {
					{ _("Chamfered"), "", MenuCorners::Chamfered },
					{ _("Rounded"), _("As the Modern HUD's."), MenuCorners::Rounded },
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
		auto optionInfo = OptionInfo("interface.menus.logo", N_("Menu Logo"), N_("The logo on the main menu."));
		auto valueChanger = OptionsDropdown<MenuLogoChoice>::make(
			[]() {
				OptionChoices<MenuLogoChoice> result;
				result.choices = {
					{ _("Automatic"), _("The skin's logo: the steel one for Modern, the original for Classic."), MenuLogoChoice::Auto },
					{ _("Steel"), _("The steel logo, tinted with the HUD's accent."), MenuLogoChoice::Modern },
					{ _("Original"), _("The original logo."), MenuLogoChoice::Classic },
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
		auto optionInfo = OptionInfo("interface.menus.subtitles", N_("Main Menu Subtitles"), N_("How much the main menu's rows say about themselves."));
		auto valueChanger = OptionsDropdown<MainMenuSubtitles>::make(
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
