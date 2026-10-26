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
 *  The HUD section of the Interface options form
 */

#include "hudoptions.h"
#include "optionsforms.h"
#include "../widgets/optionspickers.h"

#include "../../hud/hudsettings.h"
#include "../../hud/hudskin.h"

void addHudOptions(const std::shared_ptr<OptionsForm> &form)
{
	form->addSection(OptionsSection(N_("HUD"), N_("The look of the in-game interface, and optional additions.")), true);
	{
		auto optionInfo = OptionInfo("interface.hud.preset", N_("HUD Preset"), "");
		auto valueChanger = OptionsPicker<HudPreset>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<HudPreset> result;
				result.choices = {
					{ _("Classic"), _("The classic look. Pixel-art, core functionality. Lacking some new interface affordances and features."), HudPreset::Classic },
					{ _("Classic+"), _("The classic look, with detailed tooltips, Power Details, Object Badges and the Spectator Strip."), HudPreset::ClassicPlus },
					{ _("Modern"), _("The Modern skin, with detailed tooltips, Text Outline, Scrolling Panel Lists and every addition below."), HudPreset::Modern },
				};
				if (!result.setCurrentIdxForValue(hudCurrentPreset()))
				{
					result.choices.push_back({ _("Custom"), "", HudPreset::Custom });
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				hudApplyPreset(newValue);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.skin", N_("HUD Skin"), N_("The HUD appearance."));
		auto valueChanger = OptionsPicker<HudSkinId>::make(OptionsPickerWidget::Style::Tiles,
			[]() {
				OptionChoices<HudSkinId> result;
				result.choices = {
					{ _("Classic"), _("The interface's original look."), HudSkinId::Classic },
					{ _("Modern"), _("A dark, remastered look. Some of the options below require it."), HudSkinId::Modern },
				};
				result.setCurrentIdxForValue(hudSettings().skin);
				return result;
			},
			[](const auto& newValue) -> bool {
				hudSetSkin(newValue);
				return true;
			}, true
		);
		valueChanger->setDrawChoice([](const WzRect& rect, size_t index, const MenuState&) {
			optionsDrawSkinSketch(rect, index == 0 ? OptionsSkinSketch::HudClassic : OptionsSkinSketch::HudModern, hudAccentColor(hudSettings().accent));
		});
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.tooltips", N_("Tooltips"), N_("What shows when the pointer rests on a button."));
		auto valueChanger = OptionsPicker<HudTooltips>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<HudTooltips> result;
				result.choices = {
					{ _("Simple"), _("A short tooltip, as in the classic interface. Hold Shift for the details."), HudTooltips::Simple },
					{ _("Detailed"), _("Costs, times, limits and stats, in a panel beside what the pointer is on."), HudTooltips::Detailed },
				};
				result.setCurrentIdxForValue(hudSettings().tooltips);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.tooltips = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.tooltipDelay", N_("Tooltip Delay"), N_("How long the pointer rests on something before its tooltip shows."));
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ _("Short (0.1 s)"), "", 100 },
					{ _("Normal (0.2 s)"), "", 200 },
					{ _("Long (0.4 s)"), "", 400 },
					{ _("Very long (0.8 s)"), "", 800 },
				};
				result.setCurrentIdxForValue(hudSettings().tooltipDelay);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.tooltipDelay = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.layout", N_("HUD Layout"), N_("How the in-game panels are arranged."));
		auto valueChanger = OptionsPicker<HudLayoutChoice>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<HudLayoutChoice> result;
				result.choices = {
					{ _("Auto"), _("Compact below a screen height of 480 (510 with Larger Touch Targets), otherwise Standard."), HudLayoutChoice::Auto },
					{ _("Standard"), _("The traditional arrangement, designed for normal screen sizes."), HudLayoutChoice::Standard },
					{ _("Compact"), _("For small screens, down to a height of 360: the build, research and manufacture panel runs down from the top of the screen, the unit groups take one slim row, the minimap is smaller, and the unit orders take two columns when one doesn't fit."), HudLayoutChoice::Compact },
				};
				result.setCurrentIdxForValue(hudSettings().layout);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.layout = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.reticule", N_("Reticule"), N_("The buttons at the bottom left that open the build, manufacture, research, design, intelligence and commander panels."));
		auto valueChanger = OptionsPicker<HudReticuleChoice>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<HudReticuleChoice> result;
				result.choices = {
					{ _("Auto"), _("Adjust automatically to match the HUD Layout."), HudReticuleChoice::Auto },
					{ _("Full"), _("The standard reticule."), HudReticuleChoice::Full },
					{ _("Compact"), _("Its buttons in a band two hexes high. Provides room in the Compact layout to see more content of other panels."), HudReticuleChoice::Compact },
				};
				result.setCurrentIdxForValue(hudSettings().reticule);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.reticule = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.largerTouchTargets", N_("Larger Touch Targets"), N_("Taller buttons in the panels' headers, for fingers on a touchscreen. In the Compact layout, they're gathered in one menu button."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(hudSettings().largerTouchTargets);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.largerTouchTargets = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.scrollingLists", N_("Scrolling Panel Lists"), N_("The build, manufacture and research panels list their items in one list that scrolls, instead of in pages."));
		auto valueChanger = OptionsDropdown<bool>::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), _("Pages, with a tab for each."), false },
					{ _("On"), _("One list: scroll it with the mouse wheel, the scroll bar or a drag."), true },
				};
				result.setCurrentIdxForValue(hudSettings().scrollingLists);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.scrollingLists = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.orderTargetMarkers", N_("Order Target Markers"), N_("Briefly marks the object your units were ordered onto: the targeting reticle for an attack, brackets for anything else."));
		auto valueChanger = OptionsDropdown<HudOrderTargetMarkers>::make(
			[]() {
				OptionChoices<HudOrderTargetMarkers> result;
				result.choices = {
					{ _("Auto"), _("For orders given by touch, which has no cursor to show what a tap will order."), HudOrderTargetMarkers::Auto },
					{ _("On"), _("For every order onto an object."), HudOrderTargetMarkers::On },
					{ _("Off"), "", HudOrderTargetMarkers::Off },
				};
				result.setCurrentIdxForValue(hudSettings().orderTargetMarkers);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.orderTargetMarkers = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.longPressDelay", N_("Touch Long-Press"), N_("On a touchscreen: how long to hold for a long-press, in the 3D view and, with the Modern skin, on a button for its details and other actions. A shorter press is a tap."));
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ _("Short (0.3 s)"), "", 300 },
					{ _("Normal (0.4 s)"), "", 400 },
					{ _("Long (0.6 s)"), "", 600 },
					{ _("Very long (0.8 s)"), "", 800 },
				};
				result.setCurrentIdxForValue(hudSettings().longPressDelay);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.longPressDelay = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	for (size_t i = 0; i < HUD_MODULE_COUNT; ++i)
	{
		const auto module = static_cast<HudModuleId>(i);
		auto optionInfo = OptionInfo(WzString("interface.") + hudModuleOptionKey(module), hudModuleNameMsgid(module), hudModuleDescriptionMsgid(module));
		if (module == HudModuleId::Objectives)
		{
			// (Whether the card shows is one of the Objectives option's choices)
			auto valueChanger = OptionsPicker<HudObjectivesShow>::make(OptionsPickerWidget::Style::Segments,
				[]() {
					OptionChoices<HudObjectivesShow> result;
					result.choices = {
						{ _("Card"), _("A card under the in-game options button. It opens when they change, then folds back to a button."), HudObjectivesShow::Card },
						{ _("Pop-up"), _("Timed pop-up over the reticule when they change. Closes automatically."), HudObjectivesShow::PopUp },
						{ _("Off"), _("Only in the intelligence screen, with a dot on its button when they change."), HudObjectivesShow::Off },
					};
					result.setCurrentIdxForValue(hudObjectivesShow());
					return result;
				},
				[](const auto& newValue) -> bool {
					hudSetObjectivesShow(newValue);
					return true;
				}, true
			);
			form->addOption(optionInfo, valueChanger, true);
			continue;
		}
		auto valueChanger = OptionsToggleSwitch::make(
			[module]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(hudModuleEnabled(module));
				return result;
			},
			[module](const auto& newValue) -> bool {
				hudSetModuleEnabled(module, newValue);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.textOutline", N_("Text Outline"), N_("An outline around text drawn over the battlefield, to keep it readable."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(hudSettings().textOutline);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.textOutline = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.reduceMotion", N_("Reduce Motion"), N_("No panel animations and no pulsing: flashing buttons get a steady highlight instead."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(hudSettings().reduceMotion);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.reduceMotion = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.rememberFilters", N_("Remember Filters"), N_("Keep the panels' filters and search when a panel is opened again, for the rest of the game."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(hudSettings().rememberFilters);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.rememberFilters = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.toasts", N_("Notices"), N_("In the campaign, with the Modern skin: a notice at the top of the screen when a research report or a briefing arrives, with a View button to open it."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(hudSettings().toasts);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.toasts = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true);
	}
}

void addAccentOptions(const std::shared_ptr<OptionsForm> &form)
{
	{
		auto optionInfo = OptionInfo("interface.hud.accent", N_("Accent Color"), N_("The Modern skin's color for selected and active things. Its panels take a tint of the same hue (see Panel Tint)."));
		auto valueChanger = OptionsPicker<HudAccent>::make(OptionsPickerWidget::Style::Swatches,
			[]() {
				OptionChoices<HudAccent> result;
				for (size_t i = 0; i < HUD_ACCENT_COUNT; ++i)
				{
					const auto accent = static_cast<HudAccent>(i);
					result.choices.push_back({ gettext(hudAccentNameMsgid(accent)), "", accent });
				}
				result.setCurrentIdxForValue(hudSettings().accent);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.accent = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		valueChanger->setSwatchColor([](size_t index) {
			return hudAccentColor(static_cast<HudAccent>(index));
		});
		form->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("interface.hud.panelTint", N_("Panel Tint"), N_("How much of the accent color's hue the Modern skin's panels take."));
		auto valueChanger = OptionsPicker<HudPanelTint>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<HudPanelTint> result;
				result.choices = {
					{ _("Full"), "", HudPanelTint::Full },
					{ _("Subtle"), "", HudPanelTint::Subtle },
					{ _("None"), "", HudPanelTint::None },
				};
				result.setCurrentIdxForValue(hudSettings().panelTint);
				return result;
			},
			[](const auto& newValue) -> bool {
				HudSettings settings = hudSettings();
				settings.panelTint = newValue;
				hudSetSettings(settings);
				return true;
			}, true
		);
		form->addOption(optionInfo, valueChanger, true, 1);
	}
}
