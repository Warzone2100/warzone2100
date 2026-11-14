// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/*
 * multilimit.c
 *
 * interface for setting limits to the game, bots, structlimits etc...
 */
#include "lib/framework/frame.h"
#include "lib/framework/frameresource.h"
#include "lib/framework/resource_loading_controller.h"
#include "resource_loading_dispatch.h"
#include "lib/framework/strres.h"
#include "lib/framework/object_list_iteration.h"
#include "lib/widget/slider.h"
#include "lib/widget/widget.h"
#include "hci.h"
#include "intimage.h"
#include "intdisplay.h"
#include "init.h"		// for gameheap
#include "frend.h"
#include "stats.h"
#include "frontend.h"
#include "component.h"
#include "loadsave.h"
#include "wrappers.h"	// for loading screen
#include "lib/gamelib/gtime.h"
#include "console.h"
#include "lib/ivis_opengl/bitimage.h"	// GFX incs
#include "lib/ivis_opengl/textdraw.h"
// FIXME Direct iVis implementation include!
#include "lib/ivis_opengl/piematrix.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/netplay/netplay.h"
#include "multiplay.h"
#include "multirecv.h"
#include "multiint.h"
#include "multilobbyactions.h"
#include "multilobbyrules.h"
#include "titleui/menuscene/menuscene.h"
#include "multilimit.h"
#include "lib/ivis_opengl/piemode.h"
#include "challenge.h"
#include "objmem.h"
#include "titleui/titleui.h"
#include "titleui/menu/menuframe.h"
#include "titleui/menu/menulist.h"
#include "titleui/menu/menurow.h"
#include "titleui/menu/menuskin.h"
#include "titleui/menu/menuwidgets.h"
#include "titleui/widgets/optionsbrowserparts.h"
#include "game_world.h"
#include "hci/quickchat.h"

// ////////////////////////////////////////////////////////////////////////////
static inline void freeLimitSet()
{
	// Free the old set if required
	ingame.structureLimits.clear();
}

// MARK: - The unit limit card

/// The unit limit, with a slider over UNIT_LIMIT_SETTING_STOPS, and a note on its cap or what sets it
class UnitLimitCard : public WIDGET
{
public:
	static std::shared_ptr<UnitLimitCard> make(bool editable);
	/// The value the slider shows (the host's choice, within the cap)
	uint16_t value() const { return currentValue; }
	/// Whether the slider moved
	bool changed() const { return moved; }
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	void initialize(bool isEditable);
	void updateNote();
	/// Lays the children out for the card's width, and returns the card's height
	int layOut();
	int leftColumnWidth();
	struct SliderLabel
	{
		MenuText *text;
		WzRect rect;  ///< in the card
		PIELIGHT colour;
	};
	/// The labels under the slider that fit: its ends, the default, and the cap when there is one
	std::vector<SliderLabel> sliderLabels();
	static size_t stopFor(uint16_t limit);

	std::shared_ptr<MenuSlider> slider;
	std::shared_ptr<MenuParagraph> noteLead;
	std::shared_ptr<MenuParagraph> noteRest;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText valueText{MenuFont::Title};
	MenuText unitsText{MenuFont::Small};
	MenuText firstLabel{MenuFont::Small};
	MenuText defaultLabel{MenuFont::Small};
	MenuText maxLabel{MenuFont::Small};
	MenuText lastLabel{MenuFont::Small};
	bool editable = false;
	bool moved = false;
	uint16_t currentValue = UNIT_LIMIT_DEFAULT;
	uint16_t chosen = UNIT_LIMIT_DEFAULT;     ///< the host's choice, which the cap may lower
	uint16_t cap = UNIT_LIMIT_MAX;
	uint32_t slotsInUse = 0;
	bool hasNote = false;
	MenuIcon noteIcon = MenuIcon::Info;
	int topHeight = 0;
	int noteTop = 0;
};

size_t UnitLimitCard::stopFor(uint16_t limit)
{
	// The last stop at or below the limit
	size_t stop = 0;
	for (size_t i = 0; i < UNIT_LIMIT_SETTING_STOPS.size(); ++i)
	{
		if (UNIT_LIMIT_SETTING_STOPS[i] <= limit)
		{
			stop = i;
		}
	}
	return stop;
}

std::shared_ptr<UnitLimitCard> UnitLimitCard::make(bool editable)
{
	auto card = std::make_shared<UnitLimitCard>();
	card->initialize(editable);
	return card;
}

void UnitLimitCard::initialize(bool isEditable)
{
	editable = isEditable;
	currentValue = game.unitLimitSetting;
	chosen = getDesiredUnitLimitSetting();
	slotsInUse = unitLimitSlotsInUse();
	cap = unitLimitSettingMaxForSlots(slotsInUse);

	eyebrow.setText(_("Unit limit"));
	valueText.setText(WzString::number(currentValue));
	unitsText.setText(_("units per player"));
	firstLabel.setText(WzString::number(UNIT_LIMIT_MIN));
	defaultLabel.setText(WzString::fromUtf8(astringf(_("Default %u"), static_cast<unsigned>(UNIT_LIMIT_DEFAULT))));
	maxLabel.setText(WzString::fromUtf8(astringf(_("Max %u"), static_cast<unsigned>(cap))));
	lastLabel.setText(WzString::number(UNIT_LIMIT_MAX));

	if (editable)
	{
		slider = MenuSlider::make(static_cast<int>(stopFor(currentValue)), static_cast<int>(UNIT_LIMIT_SETTING_STOPS.size()));
		slider->setMark(static_cast<int>(stopFor(UNIT_LIMIT_DEFAULT)));
		if (cap < UNIT_LIMIT_MAX)
		{
			slider->setHighestAllowed(static_cast<int>(stopFor(cap)));
		}
		std::weak_ptr<UnitLimitCard> weakSelf = std::static_pointer_cast<UnitLimitCard>(shared_from_this());
		slider->setOnChange([weakSelf](MenuSlider &, int stop) {
			auto self = weakSelf.lock();
			if (!self || stop < 0 || static_cast<size_t>(stop) >= UNIT_LIMIT_SETTING_STOPS.size())
			{
				return;
			}
			self->currentValue = UNIT_LIMIT_SETTING_STOPS[static_cast<size_t>(stop)];
			self->chosen = self->currentValue;
			self->moved = true;
			self->valueText.setText(WzString::number(self->currentValue));
			self->updateNote();
		});
		attach(slider);
	}
	noteLead = MenuParagraph::make(WzString(), MenuFont::BodyBold, false);
	noteRest = MenuParagraph::make(WzString(), MenuFont::Body, true);
	attach(noteLead);
	attach(noteRest);
	updateNote();
}

void UnitLimitCard::updateNote()
{
	WzString lead;
	WzString rest;
	if (!editable)
	{
		noteIcon = MenuIcon::Lock;
		lead = WzString::fromUtf8(challengeActive ? _("Set by the challenge.") : _("Set by the game's settings."));
	}
	else if (cap < UNIT_LIMIT_MAX)
	{
		noteIcon = MenuIcon::Info;
		lead = WzString::fromUtf8(astringf(ngettext("%u player slot is in use, so each player may have at most %u units.",
			"%u player slots are in use, so each player may have at most %u units.", slotsInUse),
			static_cast<unsigned>(slotsInUse), static_cast<unsigned>(cap)));
		rest = (chosen > cap)
			? WzString::fromUtf8(astringf(_("Maps with fewer slots, or closing slots, will allow a higher per player max (you chose %u)."), static_cast<unsigned>(chosen)))
			: WzString::fromUtf8(_("Maps with fewer slots, or closing slots, will allow a higher per player max."));
	}
	hasNote = !lead.isEmpty();
	noteLead->setText(lead);
	noteRest->setText(rest);
	noteLead->show(hasNote);
	noteRest->show(hasNote && !rest.isEmpty());
	layOut();
}

int UnitLimitCard::leftColumnWidth()
{
	MenuSkin &skin = currentMenuSkin();
	// Wide enough for the largest value, so it doesn't move as the value changes
	MenuText widest{MenuFont::Title};
	widest.setText(WzString::number(UNIT_LIMIT_MAX));
	return std::max({eyebrow.naturalWidth(skin), widest.naturalWidth(skin), unitsText.naturalWidth(skin)});
}

int UnitLimitCard::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX + m.gap / 2;
	const int innerW = std::max(0, width() - pad * 2);
	topHeight = eyebrow.lineSize(skin) + valueText.lineSize(skin) + unitsText.lineSize(skin);
	if (slider)
	{
		const int sliderX = pad + leftColumnWidth() + m.gap * 3;
		const int labelsH = firstLabel.lineSize(skin);
		const int blockH = slider->idealHeight() + labelsH;
		topHeight = std::max(topHeight, blockH);
		const int sliderY = pad + (topHeight - blockH) / 2;
		slider->setGeometry(sliderX, sliderY, std::max(m.sliderWidth / 2, width() - pad - sliderX), slider->idealHeight());
	}
	int height = pad + topHeight;
	if (hasNote)
	{
		noteTop = height + m.gap;
		const int iconW = m.smallIconSize + m.gap;
		const int textX = pad + iconW;
		const int textW = std::max(0, innerW - iconW);
		const int textY = noteTop + 1 + m.gap;
		noteLead->setGeometry(textX, textY, textW, noteLead->height());
		noteLead->setGeometry(textX, textY, textW, noteLead->idealHeight());
		int noteH = noteLead->height();
		if (noteRest->visible())
		{
			noteRest->setGeometry(textX, textY + noteH + 2, textW, noteRest->height());
			noteRest->setGeometry(textX, textY + noteH + 2, textW, noteRest->idealHeight());
			noteH += 2 + noteRest->height();
		}
		height = textY + noteH;
	}
	// (the gap under the card, before the next row)
	return height + pad + m.sectionGap;
}

void UnitLimitCard::geometryChanged()
{
	layOut();
}

int32_t UnitLimitCard::idealHeight()
{
	return layOut();
}

std::vector<UnitLimitCard::SliderLabel> UnitLimitCard::sliderLabels()
{
	std::vector<SliderLabel> labels;
	if (!slider)
	{
		return labels;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const int labelY = slider->y() + slider->height();
	const int labelH = firstLabel.lineSize(skin);
	const int sx = slider->x();
	auto centeredAt = [&](MenuText &text, int stop) {
		const int w = text.naturalWidth(skin);
		const int left = std::max(sx, std::min(sx + slider->width() - w, sx + slider->stopCenterX(stop) - w / 2));
		return WzRect(left, labelY, w, labelH);
	};
	const WzRect first(sx, labelY, firstLabel.naturalWidth(skin), labelH);
	const int lastW = lastLabel.naturalWidth(skin);
	const WzRect last(sx + slider->width() - lastW, labelY, lastW, labelH);
	const WzRect def = centeredAt(defaultLabel, static_cast<int>(stopFor(UNIT_LIMIT_DEFAULT)));
	const bool capped = cap < UNIT_LIMIT_MAX;
	const WzRect max = centeredAt(maxLabel, static_cast<int>(stopFor(cap)));
	const bool showDefault = !capped || def.right() + m.gap <= max.left();
	const int middleLeft = showDefault ? def.left() : max.left();
	const int middleRight = capped ? max.right() : def.right();
	if (first.right() + m.gap <= middleLeft)
	{
		labels.push_back({&firstLabel, first, c.label});
	}
	if (middleRight + m.gap <= last.left())
	{
		labels.push_back({&lastLabel, last, capped ? c.divider : c.label});
	}
	if (showDefault)
	{
		labels.push_back({&defaultLabel, def, c.label});
	}
	if (capped)
	{
		labels.push_back({&maxLabel, max, c.text});
	}
	return labels;
}

void UnitLimitCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	const int pad = m.rowPadX + m.gap / 2;
	skin.drawCard(WzRect(x0, y0, width(), std::max(0, height() - m.sectionGap)), MenuState());

	// The value, under its label
	const int leftW = leftColumnWidth();
	const int blockH = eyebrow.lineSize(skin) + valueText.lineSize(skin) + unitsText.lineSize(skin);
	int y = y0 + pad + (topHeight - blockH) / 2;
	eyebrow.drawLeft(skin, WzRect(x0 + pad, y, leftW, eyebrow.lineSize(skin)), c.label);
	y += eyebrow.lineSize(skin);
	valueText.drawLeft(skin, WzRect(x0 + pad, y, leftW, valueText.lineSize(skin)), c.text);
	y += valueText.lineSize(skin);
	unitsText.drawLeft(skin, WzRect(x0 + pad, y, leftW, unitsText.lineSize(skin)), c.text2);

	for (const auto &label : sliderLabels())
	{
		label.text->drawLeft(skin, WzRect(x0 + label.rect.x(), y0 + label.rect.y(), label.rect.width(), label.rect.height()), label.colour);
	}

	if (hasNote)
	{
		skin.drawDivider(x0 + pad, x0 + width() - pad, y0 + noteTop);
		const int iconSize = m.smallIconSize;
		const int iconY = y0 + noteLead->y() + std::max(0, (iV_GetTextLineSize(skin.font(MenuFont::BodyBold)) - iconSize) / 2);
		skin.drawIcon(noteIcon, WzRect(x0 + pad, iconY, iconSize, iconSize), noteIcon == MenuIcon::Lock ? c.label : c.accentText);
	}
}

// ////////////////////////////////////////////////////////////////////////////
WzMultiLimitTitleUI::WzMultiLimitTitleUI(std::shared_ptr<WzMultiplayerOptionsTitleUI> parent) : parent(parent)
{

}

void WzMultiLimitTitleUI::start()
{
	addBackdrop();//background

	// load stats...
	if (!bLimiterLoaded)
	{
		auto& controller = ResourceLoadingController::instance();
		ResourceLoadingController::FramePolicy policy;
		// (over the Design Bay, no loading screen: it would show the classic image for the frames this short load takes)
		policy.showLoadingScreen = !menuScene_UsesOffscreenPasses();
		if (!runBlockingResourceLoad(resLoad(controller, "wrf/limiter_data.wrf", 503), policy))
		{
			debug(LOG_INFO, "Unable to load limiter_data during WzMultiLimitTitleUI start; returning...");
			changeTitleUI(parent);
			return;
		}

		bLimiterLoaded = true;
	}

	if (challengeActive)
	{
		resetLimits();
	}
	forceLimits = (ingame.flags & MPFLAGS_FORCELIMITS) != 0;
	// A challenge fixes the limits: the screen only shows them
	const bool viewOnly = challengeActive;

	std::weak_ptr<WzMultiLimitTitleUI> weakSelf = std::static_pointer_cast<WzMultiLimitTitleUI>(shared_from_this());
	frame = MenuScreenFrame::make(_("Limits"), MenuPanelWidth::Wide);
	frame->setBreadcrumb({NetPlay.bComms ? _("Multiplayer") : _("Skirmish")});
	frame->setOnBack([weakSelf]() {
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->accept();
			}
		});
	});

	auto list = MenuFadeScrollList::make();
	unitLimitCard = UnitLimitCard::make(!viewOnly && LobbyRules::canChangeOption(currentLobbyRulesState(), LobbyRules::Option::UnitLimit));
	list->addItem(unitLimitCard);
	list->addItem(MenuSectionLabel::make(_("Structures")));
	auto forceRow = MenuRow::make(_("At the start"), _("Whether the map's own structures must keep to the limits"));
	if (viewOnly)
	{
		forceRow->setValue(forceLimits ? _("Force limits") : _("Map can exceed limits"));
	}
	else
	{
		auto forceBar = MenuChoiceBar::makeSegments({_("Map can exceed limits"), _("Force limits")});
		forceBar->setSelectedIndex(forceLimits ? 1 : 0);
		forceBar->setOnChange([weakSelf](MenuChoiceBar &, size_t index) {
			if (auto self = weakSelf.lock())
			{
				self->forceLimits = index == 1;
			}
		});
		forceRow->setAccessory(forceBar);
	}
	list->addItem(forceRow);
	list->addItem(MenuSectionLabel::make(_("Most of each structure a player may build")));

	for (unsigned i = 0; i < numStructureStats; ++i)
	{
		STRUCTURE_STATS &stat = asStructureStats[i];
		if (stat.base.limit == LOTS_OF)
		{
			continue;
		}
		auto row = MenuRow::make(WzString::fromUtf8(getLocalizedStatsName(&stat)), WzString::fromUtf8(astringf(_("Default %u"), static_cast<unsigned>(stat.base.limit))));
		auto showChanged = [i](MenuRow &changedRow, int value) {
			const bool changed = value != static_cast<int>(asStructureStats[i].base.limit);
			changedRow.setBadge(changed ? WzString::fromUtf8(_("Changed")) : WzString(), MenuTone::Gold);
		};
		const int limit = static_cast<int>(stat.upgrade[0].limit);
		showChanged(*row, limit);
		if (viewOnly)
		{
			row->setValue(WzString::number(limit));
			list->addItem(row);
			continue;
		}
		auto stepper = MenuStepper::make(limit, 0, static_cast<int>(stat.maxLimit));
		std::weak_ptr<MenuRow> weakRow = row;
		stepper->setOnChange([i, weakRow, showChanged](MenuStepper &, int value) {
			if (challengeActive)
			{
				return;
			}
			asStructureStats[i].upgrade[0].limit = static_cast<UBYTE>(value);
			if (auto strongRow = weakRow.lock())
			{
				showChanged(*strongRow, value);
			}
		});
		row->setAccessory(stepper);
		list->addItem(row);
	}
	frame->setContent(list);

	if (viewOnly)
	{
		frame->addAction(MenuKeyHints::make({{_("Esc"), _("Back")}}), true);
		frame->addAction(MenuTextLine::make(_("The challenge sets these limits")));
	}
	else
	{
		frame->addAction(MenuKeyHints::make({
			{_("Esc"), _("Done")},
			{WzString::fromUtf8("\u2190\u2192"), _("Change")},
		}), true);
		auto resetButton = MenuButton::make(_("Reset to defaults"), MenuButtonKind::Secondary, MenuIcon::Refresh);
		resetButton->setOnClick([weakSelf](MenuControl &) {
			widgScheduleTask([weakSelf]() {
				if (auto self = weakSelf.lock())
				{
					self->resetToDefaults();
				}
			});
		});
		frame->addAction(resetButton);
	}
	auto doneButton = viewOnly ? MenuButton::make(_("Back"), MenuButtonKind::Primary, MenuIcon::Back) : MenuButton::make(_("Done"), MenuButtonKind::Primary, MenuIcon::Check);
	doneButton->setOnClick([weakSelf](MenuControl &) {
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->accept();
			}
		});
	});
	frame->addAction(doneButton);
	frame->id = FRONTEND_SCREEN_FRAME; // (removed with the screen when the title screen changes)
	psWScreen->psForm->attach(frame);
}

void WzMultiLimitTitleUI::accept()
{
	if (challengeActive)
	{
		changeTitleUI(parent);
		return;
	}
	if (forceLimits)
	{
		ingame.flags |= MPFLAGS_FORCELIMITS;
	}
	else
	{
		ingame.flags &= ~MPFLAGS_FORCELIMITS;
	}
	if (unitLimitCard && unitLimitCard->changed())
	{
		lobbySetUnitLimit(unitLimitCard->value());
	}
	resetReadyStatus(false);
	createLimitSet();
	changeTitleUI(parent);
}

void WzMultiLimitTitleUI::resetToDefaults()
{
	if (challengeActive)
	{
		changeTitleUI(parent);
		return;
	}
	// reset the limits..
	resetLimits();
	// free limiter structure
	freeLimitSet();
	if (forceLimits)
	{
		ingame.flags &= ~MPFLAGS_FORCELIMITS;
	}
	if (getDesiredUnitLimitSetting() != UNIT_LIMIT_DEFAULT
		&& LobbyRules::canChangeOption(currentLobbyRulesState(), LobbyRules::Option::UnitLimit))
	{
		lobbySetUnitLimit(UNIT_LIMIT_DEFAULT);
	}
	//inform others
	if (NetPlay.isHost)
	{
		sendOptions();
	}

	changeTitleUI(parent);

	// make some noize.
	if (!ingame.localOptionsReceived)
	{
		displayRoomSystemMessage(_("Limits reset to default values"));
	}
	else
	{
		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::LimitsReset);
	}

	resetReadyStatus(false);
}

TITLECODE WzMultiLimitTitleUI::run()
{
	parent->frontendMultiMessages(false);							// network stuff.

	widgRunScreen(psWScreen);

	return TITLECODE_CONTINUE;
}

void WzMultiLimitTitleUI::render()
{
	widgDisplayScreen(psWScreen);						// show the widgets currently running
}

// ////////////////////////////////////////////////////////////////////////////
void createLimitSet()
{
	UDWORD			numchanges = 0;

	debug(LOG_NET, "LimitSet created");
	// free old limiter structure
	freeLimitSet();

	// don't bother creating if a challenge mode is active
	if (challengeActive)
	{
		return;
	}

	// Count the number of changes
	for (unsigned i = 0; i < numStructureStats; i++)
	{
		// If the limit differs from the default
		if (asStructureStats[i].upgrade[0].limit != LOTS_OF)
		{
			numchanges++;
		}
	}

	if (numchanges > 0)
	{
		// Allocate some memory for the changes
		ingame.structureLimits.reserve(numchanges);

		// Prepare chunk
		for (unsigned i = 0; i < numStructureStats; i++)
		{
			if (asStructureStats[i].upgrade[0].limit != LOTS_OF)
			{
				ASSERT_OR_RETURN(, ingame.structureLimits.size() < numchanges, "Bad number of changed limits");
				ingame.structureLimits.push_back(MULTISTRUCTLIMITS { i, asStructureStats[i].upgrade[0].limit });
			}
		}
	}

	if (NetPlay.isHost)
	{
		updateStructureDisabledFlags();
		sendOptions();

		NETsetLobbyLimitFlags(ingame.flags);
	}
}

// ////////////////////////////////////////////////////////////////////////////
bool applyLimitSet()
{
	if (ingame.structureLimits.empty())
	{
		return false;
	}

	// Get the limits and decode
	UBYTE flags = ingame.flags & MPFLAGS_FORCELIMITS;
	for (const auto& structLimit : ingame.structureLimits)
	{
		int id = structLimit.id;

		// So long as the ID is valid
		if (id < numStructureStats)
		{
			for (int player = 0; player < MAX_PLAYERS; player++)
			{
				asStructureStats[id].upgrade[player].limit = structLimit.limit;

				if (ingame.flags & MPFLAGS_FORCELIMITS)
				{
					while (asStructureStats[id].curCount[player] > asStructureStats[id].upgrade[player].limit)
					{
						mutating_list_iterate(gameWorld.objects.structures[player], [id](STRUCTURE* psStruct)
						{
							if (psStruct->pStructureType->type == asStructureStats[id].type)
							{
								removeStruct(psStruct, true, gameWorld);
								return IterationResult::BREAK_ITERATION;
							}
							return IterationResult::CONTINUE_ITERATION;
						});
					}
				}
			}
			if (asStructureStats[id].type == REF_VTOL_FACTORY && structLimit.limit == 0)
			{
				flags |= MPFLAGS_NO_VTOLS;
			}
			if (asStructureStats[id].type == REF_CYBORG_FACTORY && structLimit.limit == 0)
			{
				flags |= MPFLAGS_NO_CYBORGS;
			}
			if (asStructureStats[id].type == REF_LASSAT && structLimit.limit == 0)
			{
				flags |= MPFLAGS_NO_LASSAT;
			}
			if (asStructureStats[id].type == REF_SAT_UPLINK && structLimit.limit == 0)
			{
				flags |= MPFLAGS_NO_UPLINK;
			}
		}
	}

	// If structure limits are enforced and VTOLs are disabled, disable also AA structures
	if ((flags & (MPFLAGS_FORCELIMITS | MPFLAGS_NO_VTOLS)) == (MPFLAGS_FORCELIMITS | MPFLAGS_NO_VTOLS))
	{
		for (int i = 0; i < numStructureStats; i++)
		{
			if (asStructureStats[i].numWeaps > 0 && asStructureStats[i].psWeapStat[0]->surfaceToAir == SHOOT_IN_AIR)
			{
				for (int player = 0; player < MAX_PLAYERS; player++)
				{
					asStructureStats[i].upgrade[player].limit = 0;
				}
			}
		}
	}
	// Disable related research according to disabledWhen in research.json
	if (flags & MPFLAGS_FORCELIMITS)
	{
		RecursivelyDisableResearchByFlags(flags & ~(MPFLAGS_FORCELIMITS | MPFLAGS_NO_UPLINK));
	}
	/*
	  Special rules for LasSat and Uplink which do not produce units and have no upgrades:
	  - research can be disabled even if limits are not enforced
	  - because of the research path, only disable Uplink if also LasSat is disabled
	*/
	if (flags & MPFLAGS_NO_LASSAT)
	{
		RecursivelyDisableResearchByFlags(MPFLAGS_NO_LASSAT);
	}
	if ((flags & (MPFLAGS_NO_LASSAT | MPFLAGS_NO_UPLINK)) == (MPFLAGS_NO_LASSAT | MPFLAGS_NO_UPLINK))
	{
		RecursivelyDisableResearchByFlags(MPFLAGS_NO_UPLINK);
	}

	// A bit of a hack:
	// - We have to retain the `structureLimits` for saving in the replay, but the process of actually saving the replay init data
	//   happens *after* the scripts initialize and are sent eventGameInit, which calls applyLimitSet() - this function - which then
	//   calls `freeLimitSet` below (which clears ingame.structureLimits)
	// - While this should be refactored at some point... for now, just stash `structureLimits` in `lastAppliedStructureLimits`
	//   before clearing it, and then the replay init data can save `ingame.lastAppliedStructureLimits`
	ingame.lastAppliedStructureLimits = ingame.structureLimits;

	freeLimitSet();
	return true;
}

// ////////////////////////////////////////////////////////////////////////////

void resetLimits(void)
{
	for (unsigned i = 0; i < numStructureStats; ++i)
	{
		asStructureStats[i].upgrade[0].limit = asStructureStats[i].base.limit;
	}
}
