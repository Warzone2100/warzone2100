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
#include "titleui/menuscene/menuscene.h"
#include "multilimit.h"
#include "lib/ivis_opengl/piemode.h"
#include "challenge.h"
#include "objmem.h"
#include "titleui/titleui.h"
#include "titleui/menu/menuframe.h"
#include "titleui/menu/menulist.h"
#include "titleui/menu/menurow.h"
#include "titleui/widgets/optionsbrowserparts.h"
#include "game_world.h"
#include "hci/quickchat.h"

// ////////////////////////////////////////////////////////////////////////////
static inline void freeLimitSet()
{
	// Free the old set if required
	ingame.structureLimits.clear();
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
	frame = MenuScreenFrame::make(_("Structure limits"), MenuPanelWidth::Wide);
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
