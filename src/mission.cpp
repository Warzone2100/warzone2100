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
/**
 * @file mission.c
 *
 * All the stuff relevant to a mission.
 */
#include <time.h>
#include <unordered_set>
#include <vector>

#include "hud/hudresults.h"
#include "mission.h"
#include "gamestate_harness.h" // continueLevels (test-only)

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/math_ext.h"
#include "lib/framework/object_list_iteration.h"
#include "lib/framework/physfs_ext.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/gamelib/gtime.h"
#include "lib/sound/audio.h"
#include "lib/sound/audio_id.h"
#include "lib/sound/cdaudio.h"
#include "lib/widget/label.h"
#include "lib/widget/widget.h"
#include "lib/widget/paneltabbutton.h"
#include "lib/netplay/netplay.h"

#include "game.h"
#include "gamestate_capture.h"
#include "projectile.h"
#include "power.h"
#include "lib/framework/resource_loading_controller.h"
#include "structure.h"
#include "message.h"
#include "research.h"
#include "hci.h"
#include "move.h"
#include "order.h"
#include "action.h"
#include "display3d.h"
#include "effects.h"
#include "radar.h"
#include "transporter.h"
#include "group.h"
#include "frontend.h"		// for displaytextoption.
#include "intdisplay.h"
#include "multimenu.h"		// for WzMultiMenuTabs.
#include "playerstatsgraph.h"
#include "researchlogviewer.h"
#include "main.h"
#include "display.h"
#include "pathfinding_backend.h"
#include "loadsave.h"
#include "cmddroid.h"
#include "warcam.h"
#include "wrappers.h"
#include "console.h"
#include "droid.h"
#include "data.h"
#include "multiplay.h"
#include "loop.h"
#include "visibility.h"
#include "mapgrid.h"
#include "selection.h"
#include "scores.h"
#include "texture.h"
#include "warzoneconfig.h"
#include "combat.h"
#include "qtscript.h"
#include "activity.h"
#include "lib/framework/wztime.h"
#include "keybind.h"
#include "campaigninfo.h"
#include "game_world.h"
#include "wzapi.h"
#include "screens/guidescreen.h"
#include "hud/hudskin.h"
#include "hud/hudpanelextension.h"
#include "hud/intel/intelmodel.h"
#include "lib/framework/loading_task.h"
#include "hud/hudlayout.h"
#include "titleui/library/ingamelibrary.h"

#define		IDMISSIONRES_TXT		11004
#define		IDMISSIONRES_LOAD		11005
#define		IDMISSIONRES_CONTINUE		11008
#define		IDMISSIONRES_BACKFORM		11013
#define		IDMISSIONRES_TITLE		11014
#define		IDMISSIONRES_TABS		11015
#define		IDMISSIONRES_STATSFORM		11016
#define		IDMISSIONRES_RESEARCHFORM	11017

/* Mission timer label position */
#define		TIMER_LABELX			15
#define		TIMER_LABELY			0

/* Transporter Timer form position */
#define		TRAN_FORM_X			STAT_X
#define		TRAN_FORM_Y			(TIMER_Y + SAFE_TOP)

/* Transporter Timer position */
#define		TRAN_TIMER_X			4
#define		TRAN_TIMER_Y			TIMER_LABELY
#define		TRAN_TIMER_WIDTH		25

#define		MISSION_1_X			5	// pos of text options in box.
#define		MISSION_1_Y			15
#define		MISSION_2_X			5
#define		MISSION_2_Y			35
#define		MISSION_3_X			5
#define		MISSION_3_Y			55

#define		MISSION_TEXT_W			MISSIONRES_W-10
#define		MISSION_TEXT_H			16

// These are used for mission countdown
#define TEN_MINUTES         (10 * 60 * GAME_TICKS_PER_SEC)
#define FIVE_MINUTES        (5 * 60 * GAME_TICKS_PER_SEC)
#define FOUR_MINUTES        (4 * 60 * GAME_TICKS_PER_SEC)
#define THREE_MINUTES       (3 * 60 * GAME_TICKS_PER_SEC)
#define TWO_MINUTES         (2 * 60 * GAME_TICKS_PER_SEC)
#define ONE_MINUTE          (1 * 60 * GAME_TICKS_PER_SEC)
#define NOT_PLAYED_ONE          0x01
#define NOT_PLAYED_TWO          0x02
#define NOT_PLAYED_THREE        0x04
#define NOT_PLAYED_FIVE         0x08
#define NOT_PLAYED_TEN          0x10
#define NOT_PLAYED_ACTIVATED    0x20

MISSION		mission;

bool		offWorldKeepLists;

/*lists of droids that are held separate over several missions. There should
only be selectedPlayer's droids but have possibility for MAX_PLAYERS -
also saves writing out list functions to cater for just one player*/
PerPlayerDroidLists apsLimboDroids;

//Where the Transporter lands for player 0 (sLandingZone[0]), and the rest are
//a list of areas that cannot be built on, used for landing the enemy transporters
static LANDING_ZONE		sLandingZone[MAX_NOGO_AREAS];

//flag to indicate when the droids in a Transporter are flown to safety and not the next mission
static bool             bDroidsToSafety;

static UBYTE   missionCountDown;
//flag to indicate whether the coded mission countdown is played
static UBYTE   bPlayCountDown;

//FUNCTIONS**************
static void addLandingLights(UDWORD x, UDWORD y);
static void resetHomeStructureObjects();
static LoadingTask<> startMissionOffClear(ResourceLoadingController& controller, GameLoadDetails gameToLoad);
static LoadingTask<> startMissionOffKeep(ResourceLoadingController& controller, GameLoadDetails gameToLoad);
static LoadingTask<> startMissionCampaignStart(ResourceLoadingController& controller, GameLoadDetails gameToLoad);
static LoadingTask<> startMissionCampaignChange(ResourceLoadingController& controller, GameLoadDetails gameToLoad);
static LoadingTask<> startMissionCampaignExpand(ResourceLoadingController& controller, GameLoadDetails gameToLoad);
static LoadingTask<> startMissionCampaignExpandLimbo(ResourceLoadingController& controller, GameLoadDetails gameToLoad);
static bool startMissionBetween();
static void endMissionCamChange();
static void endMissionOffClear();
static void endMissionOffKeep();
static void endMissionOffKeepLimbo();
static void endMissionExpandLimbo();

static void saveMissionData();
static void restoreMissionData();
static void saveCampaignData();
static void missionResetDroids();
static void saveMissionLimboData();
static void restoreMissionLimboData();
static void processMissionLimbo();

static void intUpdateMissionTimer(WIDGET *psWidget, const W_CONTEXT *psContext);
static bool intAddMissionTimer();
static void intUpdateTransporterTimer(WIDGET *psWidget, const W_CONTEXT *psContext);
static void adjustMissionPower();
static void saveMissionPower();
static UDWORD getHomeLandingX();
static UDWORD getHomeLandingY();
static void processPreviousCampDroids();
static bool intAddTransporterTimer();
static void clearCampaignUnits();
static void emptyTransporters(bool bOffWorld);

bool MissionResUp	= false;

static SDWORD		g_iReinforceTime = 0;


// Clear a droid's base structure, action targets and order target that match pred
template <typename Pred>
static void clearDroidTargetsIf(DROID *psDroid, Pred pred)
{
	if (psDroid->psBaseStruct && pred(psDroid->psBaseStruct))
	{
		setDroidBase(psDroid, nullptr);
	}
	for (unsigned i = 0; i < MAX_WEAPONS; i++)
	{
		if (psDroid->psActionTarget[i] && pred(psDroid->psActionTarget[i]))
		{
			setDroidActionTarget(psDroid, nullptr, i);
			// Clear action too if this requires a valid first action target
			if (i == 0
			    && psDroid->action != DACTION_MOVEFIRE
			    && psDroid->action != DACTION_TRANSPORTIN
			    && psDroid->action != DACTION_TRANSPORTOUT)
			{
				psDroid->action = DACTION_NONE;
			}
		}
	}
	if (psDroid->order.psObj && pred(psDroid->order.psObj))
	{
		setDroidTarget(psDroid, nullptr);
	}
}

// Clear a droid's queued and pending orders whose target matches pred
template <typename Pred>
static void clearDroidOrderListTargetsIf(DROID *psDroid, Pred pred)
{
	std::vector<BASE_OBJECT *> listTargets;
	for (const DroidOrder &order : psDroid->asOrderList)
	{
		if (order.psObj && pred(order.psObj))
		{
			listTargets.push_back(order.psObj);
		}
	}
	for (BASE_OBJECT *psTarget : listTargets)
	{
		orderClearTargetFromDroidList(psDroid, psTarget);
	}
}

// Call fn for every droid in the list, and for every droid carried by a transporter in it
template <typename Fn>
static void forEachDroidAndCargo(const DroidList &droids, Fn fn)
{
	for (DROID *psDroid : droids)
	{
		fn(psDroid);
		if (psDroid->isTransporter() && psDroid->psGroup)
		{
			for (DROID *psCargo : psDroid->psGroup->psList)
			{
				if (psCargo != psDroid)
				{
					fn(psCargo);
				}
			}
		}
	}
}

// Clear a structure's weapon targets that match pred
template <typename Pred>
static void clearStructureTargetsIf(STRUCTURE *psStruct, Pred pred)
{
	for (unsigned i = 0; i < MAX_WEAPONS; i++)
	{
		if (psStruct->psTarget[i] && pred(psStruct->psTarget[i]))
		{
			setStructureTarget(psStruct, nullptr, i, ORIGIN_UNKNOWN);
		}
	}
}

// Clear a repair facility's or rearm pad's target if it matches pred
template <typename Pred>
static void clearRepairAndRearmTargetsIf(STRUCTURE *psStruct, Pred pred)
{
	if (!psStruct->pFunctionality || !psStruct->pStructureType)
	{
		return;
	}
	if (psStruct->pStructureType->type == REF_REPAIR_FACILITY)
	{
		REPAIR_FACILITY *psRepairFac = &psStruct->pFunctionality->repairFacility;
		if (psRepairFac->psObj && pred(psRepairFac->psObj))
		{
			if (psRepairFac->state == RepairState::Repairing)
			{
				droidRepairStopped(castDroid(psRepairFac->psObj), psStruct);
			}
			psRepairFac->psObj = nullptr;
			psRepairFac->state = RepairState::Idle;
		}
	}
	else if (psStruct->pStructureType->type == REF_REARM_PAD)
	{
		REARM_PAD *psReArmPad = &psStruct->pFunctionality->rearmPad;
		if (psReArmPad->psObj && pred(psReArmPad->psObj))
		{
			psReArmPad->psObj = nullptr;
		}
	}
}

//Remove soon-to-be illegal references to objects for some structures before going offWorld.
static void resetHomeStructureObjects()
{
	for (unsigned int i = 0; i < MAX_PLAYERS; ++i)
	{
		for (STRUCTURE *psStruct : gameWorld.objects.structures[i])
		{
			clearRepairAndRearmTargetsIf(psStruct, [](const BASE_OBJECT *) { return true; });
		}
	}
}

// Remove references from the home base and limbo droids to the off-world objects
static void clearReferencesToOffWorldObjects()
{
	std::unordered_set<const BASE_OBJECT *> offWorldObjects;
	for (const auto &droids : gameWorld.objects.droids)
	{
		for (const DROID *psDroid : droids)
		{
			offWorldObjects.insert(psDroid);
			if (psDroid->isTransporter() && psDroid->psGroup)
			{
				offWorldObjects.insert(psDroid->psGroup->psList.begin(), psDroid->psGroup->psList.end());
			}
		}
	}
	for (const auto &structures : gameWorld.objects.structures)
	{
		offWorldObjects.insert(structures.begin(), structures.end());
	}
	for (const auto &features : gameWorld.objects.features)
	{
		offWorldObjects.insert(features.begin(), features.end());
	}
	auto isOffWorld = [&offWorldObjects](const BASE_OBJECT *psObj) {
		return psObj != nullptr && offWorldObjects.count(psObj) != 0;
	};

	auto clearDroidReferences = [&isOffWorld](DROID *psDroid) {
		clearDroidTargetsIf(psDroid, isOffWorld);
		clearDroidOrderListTargetsIf(psDroid, isOffWorld);
	};
	for (const PerPlayerDroidLists *droidLists : {&mission.gameWorld.objects.droids, &apsLimboDroids})
	{
		for (const auto &droids : *droidLists)
		{
			for (DROID *psDroid : droids)
			{
				clearDroidReferences(psDroid);
				if (psDroid->isTransporter() && psDroid->psGroup)
				{
					for (DROID *psCargo : psDroid->psGroup->psList)
					{
						if (psCargo != psDroid)
						{
							clearDroidReferences(psCargo);
						}
					}
				}
			}
		}
	}

	for (const auto &structures : mission.gameWorld.objects.structures)
	{
		for (STRUCTURE *psStruct : structures)
		{
			clearStructureTargetsIf(psStruct, isOffWorld);
			clearRepairAndRearmTargetsIf(psStruct, isOffWorld);
			if (!psStruct->pFunctionality || !psStruct->pStructureType)
			{
				continue;
			}
			switch (psStruct->pStructureType->type)
			{
			case REF_FACTORY:
			case REF_CYBORG_FACTORY:
			case REF_VTOL_FACTORY:
				if (isOffWorld(psStruct->pFunctionality->factory.psCommander))
				{
					assignFactoryCommandDroid(psStruct, nullptr);
				}
				break;
			case REF_POWER_GEN:
				for (auto &psExtractor : psStruct->pFunctionality->powerGenerator.apResExtractors)
				{
					if (isOffWorld(psExtractor))
					{
						psExtractor = nullptr;
					}
				}
				break;
			case REF_RESOURCE_EXTRACTOR:
				if (isOffWorld(psStruct->pFunctionality->resourceExtractor.psPowerGen))
				{
					psStruct->pFunctionality->resourceExtractor.psPowerGen = nullptr;
				}
				break;
			default:
				break;
			}
		}
	}

	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		if (isOffWorld(cmdDroidGetDesignator(player)))
		{
			cmdDroidClearDesignator(player);
		}
	}
}

//returns true if on an off world mission
bool missionIsOffworld()
{
	return ((mission.type == LEVEL_TYPE::LDS_MKEEP)
	        || (mission.type == LEVEL_TYPE::LDS_MCLEAR)
	        || (mission.type == LEVEL_TYPE::LDS_MKEEP_LIMBO)
	       );
}

//returns true if the correct type of mission for reinforcements
bool missionForReInforcements()
{
	if (mission.type == LEVEL_TYPE::LDS_CAMSTART || missionIsOffworld() || mission.type == LEVEL_TYPE::LDS_CAMCHANGE)
	{
		return true;
	}
	else
	{
		return false;
	}
}

//returns true if the correct type of mission and a reinforcement time has been set
bool missionCanReEnforce()
{
	if (mission.ETA >= 0)
	{
		if (missionForReInforcements())
		{
			return true;
		}
	}
	return false;
}

//returns true if the mission is a Limbo Expand mission
bool missionLimboExpand()
{
	return (mission.type == LEVEL_TYPE::LDS_EXPAND_LIMBO);
}

// mission initialisation game code
void initMission()
{
	debug(LOG_SAVE, "*** Init Mission ***");
	mission.type = LEVEL_TYPE::LDS_NONE;
	for (int inc = 0; inc < MAX_PLAYERS; inc++)
	{
		mission.gameWorld.objects.structures[inc].clear();
		mission.gameWorld.objects.droids[inc].clear();
		mission.gameWorld.objects.flags[inc].clear();
		mission.gameWorld.objects.extractors[inc].clear();
		apsLimboDroids[inc].clear();
	}
	mission.gameWorld.objects.features[0].clear();
	mission.gameWorld.objects.sensors[0].clear();
	mission.gameWorld.objects.oils[0].clear();
	offWorldKeepLists = false;
	mission.time = -1;
	mission.timerMode = TIMER_NONE;
	setMissionCountDown();

	mission.ETA = -1;
	mission.startTime = 0;
	mission.gameWorld.map.gateways.clear(); // just in case
	mission.gameWorld.map.height = 0;
	mission.gameWorld.map.width = 0;
	for (auto &i : mission.gameWorld.map.blockMap)
	{
		i.reset();
	}
	for (auto &i : mission.gameWorld.map.auxMap)
	{
		i.reset();
	}
	mission.gameWorld.corridorFlow = {};

	//init all the landing zones
	initNoGoAreas();

	bDroidsToSafety = false;
	setPlayCountDown(true);
}

//this is called everytime the game is quit
void releaseMission()
{
	/* mission.apsDroidLists may contain some droids that have been transferred from one campaign to the next */
	freeAllDroids(mission.gameWorld);

	/* apsLimboDroids may contain some droids that have been saved at the end of one mission and not yet used */
	freeAllLimboDroids();
}

//called to shut down when mid-mission on an offWorld map
bool missionShutDown()
{
	debug(LOG_SAVE, "called, mission is %s", missionIsOffworld() ? "off-world" : "main map");
	if (missionIsOffworld())
	{
		//clear out the audio
		audio_StopAll();

		freeAllDroids(gameWorld);
		freeAllStructs(gameWorld);
		freeAllFeatures(gameWorld);
		freeAllFlagPositions(gameWorld.objects);
		releaseAllProxDisp();
		removeSpotters();
		gwShutDown(gameWorld.map);

		// freeAll*() above flushed gameWorld's pending visibility removals
		// nothing should be left to strand when this world is overwritten by the swap
		ASSERT(gameWorld.objects.pendingVisRemoval.empty(), "pending visibility removals lost on world swap");
		fpathActiveBackend().waitForIdle();
		gameWorld = std::move(mission.gameWorld);
		mission.gameWorld = {};
	}
	keybindShutdown();
	// sorry if this breaks something - but it looks like it's what should happen - John
	mission.type = LEVEL_TYPE::LDS_NONE;

	return true;
}


// returns the current mode-aware mission timer value in game ticks
// - the time elapsed for a count-up timer
// - the frozen time for a paused timer
// - the time remaining (clamped to >= 0) for a countdown timer
// - or 0 if there is no timer
SDWORD missionTimeRemaining()
{
	switch (mission.timerMode)
	{
	case TIMER_COUNTUP:
		return (SDWORD)(gameTime - mission.startTime);
	case TIMER_PAUSE:
		return mission.time;
	case TIMER_NONE:
		return 0;
	case TIMER_COUNTDOWN:
	default:
		return MAX(mission.time - (SDWORD)(gameTime - mission.startTime), 0);
	}
}

// whether a mission timer currently exists (in any mode)
bool missionTimerActive()
{
	return mission.timerMode != TIMER_NONE;
}

// derive timerMode for a save written before it existed - see mission.h
void missionTimerRestoreFromLegacySave(bool wasChallenge, UDWORD legacyCheatTime)
{
	// older saves did not store the timer mode - challenges used a count-up (elapsed time) display,
	// and "no timer" was encoded as a countdown with a negative time value
	if (wasChallenge)
	{
		mission.timerMode = TIMER_COUNTUP;
	}
	else
	{
		mission.timerMode = (mission.time < 0) ? TIMER_NONE : TIMER_COUNTDOWN;
	}

	// old saves stored the 'time toggle' cheat as a separate frozen clock
	// convert it into a paused timer holding the value that was frozen on screen
	if (legacyCheatTime != 0)
	{
		// the cheat froze the clock by treating the cheat time as "now", so the
		// frozen value is whatever the timer displayed at that instant
		const SDWORD elapsedAtFreeze = (SDWORD)(legacyCheatTime - mission.startTime);
		switch (mission.timerMode)
		{
		case TIMER_COUNTDOWN:
			mission.time = MAX(mission.time - elapsedAtFreeze, 0);
			mission.timerMode = TIMER_PAUSE;
			break;
		case TIMER_COUNTUP:
			mission.time = MAX(elapsedAtFreeze, 0);
			mission.timerMode = TIMER_PAUSE;
			break;
		default:
			// TIMER_NONE: nothing to convert
			break;
		}
	}
}

/*on the PC - sets the countdown played flag*/
void setMissionCountDown()
{
	SDWORD		timeRemaining;

	timeRemaining = missionTimeRemaining();

	// Need to init the countdown played each time the mission time is changed
	missionCountDown = NOT_PLAYED_ONE | NOT_PLAYED_TWO | NOT_PLAYED_THREE | NOT_PLAYED_FIVE | NOT_PLAYED_TEN | NOT_PLAYED_ACTIVATED;

	if (timeRemaining < TEN_MINUTES - 1)
	{
		missionCountDown &= ~NOT_PLAYED_TEN;
	}
	if (timeRemaining < FIVE_MINUTES - 1)
	{
		missionCountDown &= ~NOT_PLAYED_FIVE;
	}
	if (timeRemaining < THREE_MINUTES - 1)
	{
		missionCountDown &= ~NOT_PLAYED_THREE;
	}
	if (timeRemaining < TWO_MINUTES - 1)
	{
		missionCountDown &= ~NOT_PLAYED_TWO;
	}
	if (timeRemaining < ONE_MINUTE - 1)
	{
		missionCountDown &= ~NOT_PLAYED_ONE;
	}
}

UBYTE getMissionCountDown()
{
	return missionCountDown;
}

void setMissionCountDownValue(UBYTE value)
{
	missionCountDown = value;
}


LoadingTask<> startMission(ResourceLoadingController& controller, LEVEL_TYPE missionType, GameLoadDetails gameDetails)
{
	bool	loaded = true;

	debug(LOG_SAVE, "type %d", (int)missionType);

	/* Player has (obviously) not failed at the start */
	setPlayerHasLost(false);
	setPlayerHasWon(false);

	/* and win/lose video is obviously not playing */
	setScriptWinLoseVideo(PLAY_NONE);

	// this inits the flag so that 'reinforcements have arrived' message isn't played for the first transporter load
	initFirstTransporterFlag();

	if (mission.type != LEVEL_TYPE::LDS_NONE)
	{
		/*mission type gets set to none when you have returned from a mission
		so don't want to go another mission when already on one! - so ignore*/
		debug(LOG_SAVE, "Already on a mission");
		co_return load_ok();
	}

	initEffectsSystem();

	//load the game file for all types of mission except a Between Mission
	if (missionType != LEVEL_TYPE::LDS_BETWEEN)
	{
		if (!(co_await loadGameInit(controller, gameDetails)))
		{
			co_return load_fail();
		}
	}

	//all proximity messages are removed between missions now
	releaseAllProxDisp();

	switch (missionType)
	{
	case LEVEL_TYPE::LDS_CAMSTART:
		if (!(co_await startMissionCampaignStart(controller, gameDetails)))
		{
			loaded = false;
		}
		break;
	case LEVEL_TYPE::LDS_MKEEP:
	case LEVEL_TYPE::LDS_MKEEP_LIMBO:
		if (!(co_await startMissionOffKeep(controller, gameDetails)))
		{
			loaded = false;
		}
		break;
	case LEVEL_TYPE::LDS_BETWEEN:
		//do anything?
		if (!startMissionBetween())
		{
			loaded = false;
		}
		break;
	case LEVEL_TYPE::LDS_CAMCHANGE:
		if (!(co_await startMissionCampaignChange(controller, gameDetails)))
		{
			loaded = false;
		}
		break;
	case LEVEL_TYPE::LDS_EXPAND:
		if (!(co_await startMissionCampaignExpand(controller, gameDetails)))
		{
			loaded = false;
		}
		break;
	case LEVEL_TYPE::LDS_EXPAND_LIMBO:
		if (!(co_await startMissionCampaignExpandLimbo(controller, gameDetails)))
		{
			loaded = false;
		}
		break;
	case LEVEL_TYPE::LDS_MCLEAR:
		if (!(co_await startMissionOffClear(controller, gameDetails)))
		{
			loaded = false;
		}
		break;
	default:
		//error!
		debug(LOG_ERROR, "Unknown Mission Type");

		loaded = false;
	}

	if (!loaded)
	{
		debug(LOG_ERROR, "Failed to start mission, missiontype = %d, game, %s", (int)missionType, gameDetails.filePath.c_str());
		co_return load_fail();
	}

	mission.type = missionType;

	if (missionIsOffworld())
	{
		//add what power have got from the home base
		adjustMissionPower();
	}

	if (missionCanReEnforce())
	{
		//add mission timer - if necessary
		addMissionTimerInterface();

		//add Transporter Timer
		addTransporterTimerInterface();
	}

	scoreInitSystem();

	co_return load_ok();
}


// initialise the mission stuff for a save game
bool startMissionSave(LEVEL_TYPE missionType)
{
	mission.type = missionType;

	return true;
}


/*checks the time has been set and then adds the timer if not already on
the display*/
void addMissionTimerInterface()
{
	//don't add if the timer hasn't been set
	if (!missionTimerActive())
	{
		return;
	}

	//check timer is not already on the screen
	if (!widgGetFromID(psWScreen, IDTIMER_FORM))
	{
		intAddMissionTimer();
	}
}

/*checks that the timer has been set and that a Transporter exists before
adding the timer button*/
void addTransporterTimerInterface()
{
	DROID           *psTransporter = nullptr;
	bool            bAddInterface = false;
	W_CLICKFORM     *psForm;

	//check if reinforcements are allowed
	if (mission.ETA >= 0 && selectedPlayer < MAX_PLAYERS)
	{
		//check the player has at least one Transporter back at base
		for (DROID *psDroid : mission.gameWorld.objects.droids[selectedPlayer])
		{
			if (psDroid->isTransporter())
			{
				psTransporter = psDroid;
				break;
			}
		}
		if (psTransporter)
		{
			bAddInterface = true;

			// Check that neither the timer nor the launch button are on screen
			if (!widgGetFromID(psWScreen, IDTRANTIMER_BUTTON) && !widgGetFromID(psWScreen, IDTRANS_LAUNCH))
			{
				intAddTransporterTimer();
			}

			//set the data for the transporter timer
			widgSetUserData(psWScreen, IDTRANTIMER_DISPLAY, (void *)psTransporter);

			// lock the button if necessary
			if (transporterFlying(psTransporter))
			{
				// disable the form so can't add any more droids into the transporter
				psForm = (W_CLICKFORM *)widgGetFromID(psWScreen, IDTRANTIMER_BUTTON);
				if (psForm)
				{
					psForm->setState(WBUT_LOCK);
				}
			}
		}
	}
	// if criteria not met
	if (!bAddInterface)
	{
		// make sure its not there!
		intRemoveTransporterTimer();
	}
}

#define OFFSCREEN_HEIGHT	600
#define	EDGE_SIZE	1

/* fly in transporters at start of level */
DROID *missionFlyTransportersIn(SDWORD iPlayer, bool bTrackTransporter)
{
	UWORD	iX, iY, iZ;
	SDWORD	iLandX, iLandY;
	DROID *psFlownIn = nullptr;

	ASSERT_OR_RETURN(nullptr, iPlayer < MAX_PLAYERS, "Flying nonexistent player %d's transporters in", iPlayer);

	iLandX = getLandingX(iPlayer);
	iLandY = getLandingY(iPlayer);
	missionGetTransporterEntry(iPlayer, &iX, &iY);
	iZ = (UWORD)(map_Height(gameWorld.map, iX, iY) + OFFSCREEN_HEIGHT);

	//get the droids for the mission
	mutating_list_iterate(mission.gameWorld.objects.droids[iPlayer], [iPlayer, bTrackTransporter, iX, iY, iZ, iLandX, iLandY, &psFlownIn](DROID* psTransporter)
	{
		SDWORD iDx, iDy;

		if (psTransporter->droidType == DROID_SUPERTRANSPORTER)
		{
			// Check that this transporter actually contains some droids
			if (psTransporter->psGroup && psTransporter->psGroup->refCount > 1)
			{
				// Remove map information from previous map
				psTransporter->watchedTiles.clear();

				// Remove out of stored list and add to current Droid list
				if (droidRemove(psTransporter, mission.gameWorld.objects.droids))
				{
					// Do not want to add it unless managed to remove it from the previous list
					addDroid(psTransporter, gameWorld.objects.droids);
				}

				/* set start position */
				psTransporter->pos.x = iX;
				psTransporter->pos.y = iY;
				psTransporter->pos.z = iZ;

				/* set start direction */
				iDx = iLandX - iX;
				iDy = iLandY - iY;

				psTransporter->rot.direction = iAtan2(iDx, iDy);

				// Camera track requested and it's the selected player.
				if ((bTrackTransporter == true) && (iPlayer == (SDWORD)selectedPlayer))
				{
					/* deselect all droids */
					selDroidDeselect(gameWorld.objects, selectedPlayer);

					if (getWarCamStatus())
					{
						camToggleStatus();
					}

					/* select transporter */
					psTransporter->selected = true;
					camToggleStatus();
				}

				//little hack to ensure all Transporters are fully repaired by time enter world
				psTransporter->body = psTransporter->originalBody;

				/* set fly-in order */
				orderDroidLoc(psTransporter, DORDER_TRANSPORTIN, iLandX, iLandY, ModeImmediate);

				audio_PlayObjDynamicTrack(psTransporter, ID_SOUND_BLIMP_FLIGHT, moveCheckDroidMovingAndVisible);

				psFlownIn = psTransporter;
				//only want to fly one transporter in at a time now - AB 14/01/99
				return IterationResult::BREAK_ITERATION;
			}
		}
		return IterationResult::CONTINUE_ITERATION;
	});
	return psFlownIn;
}

/* Saves the necessary data when moving from a home base Mission to an OffWorld mission */
static void saveMissionData()
{
	bool bRepairExists = false;
	bool bRearmPadExists = false;

	debug(LOG_SAVE, "called");

	keybindShutdown();

	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	//clear out the audio
	audio_StopAll();

	//set any structures currently being built to completed for the selected player
	mutating_list_iterate(gameWorld.objects.structures[selectedPlayer], [&bRepairExists, &bRearmPadExists](STRUCTURE* psStruct)
	{
		STRUCTURE* psStructBeingBuilt;
		if (psStruct->status == SS_BEING_BUILT)
		{
			//find a droid working on it
			for (const DROID* psDroid : gameWorld.objects.droids[selectedPlayer])
			{
				if ((psStructBeingBuilt = (STRUCTURE*)orderStateObj(psDroid, DORDER_BUILD))
					&& psStructBeingBuilt == psStruct)
				{
					// just give it all its build points
					structureBuild(gameWorld, psStruct, nullptr, structureBuildPointsToCompletion(*psStruct));
					//don't bother looking for any other droids working on it
					break;
				}
			}
		}
		//check if have a completed repair facility or rearming pad on home world
		if (psStruct->status == SS_BUILT && psStruct->pStructureType)
		{
			if (psStruct->pStructureType->type == REF_REPAIR_FACILITY)
			{
				bRepairExists = true;
			}
			else if (psStruct->pStructureType->type == REF_REARM_PAD)
			{
				bRearmPadExists = true;
			}
		}
		return IterationResult::CONTINUE_ITERATION;
	});

	//repair and rearm all droids back at home base if have a repair facility or rearming pad
	if (bRepairExists || bRearmPadExists)
	{
		for (DROID* psDroid : gameWorld.objects.droids[selectedPlayer])
		{
			bool vtolAndPadsExist = (psDroid->isVtol() && bRearmPadExists);
			if ((bRepairExists || vtolAndPadsExist) && psDroid->isDamaged())
			{
				psDroid->body = psDroid->originalBody;
			}
			if (vtolAndPadsExist)
			{
				fillVtolDroid(psDroid);
			}
		}
	}

	//clear droid orders for all droids except constructors still building
	for (DROID* psDroid : gameWorld.objects.droids[selectedPlayer])
	{
		STRUCTURE* psStructBeingBuilt;
		if ((psStructBeingBuilt = (STRUCTURE *)orderStateObj(psDroid, DORDER_BUILD)))
		{
			if (psStructBeingBuilt->status == SS_BUILT)
			{
				orderDroid(psDroid, DORDER_STOP, ModeImmediate);
			}
		}
		else
		{
			orderDroid(psDroid, DORDER_STOP, ModeImmediate);
		}
		resetObjectAnimationState(psDroid);
	}

	resetHomeStructureObjects(); //get rid of soon-to-be illegal references of droids in repair facilities and rearming pads.

	//save the mission data
	// NOTE:
	// - gameWorld's queue is preserved by the move into mission.gameWorld, but the (stale)
	//   mission.gameWorld being overwritten must have its own queue flushed first so nothing is
	//   stranded
	flushPendingVisRemoval(mission.gameWorld);
	fpathActiveBackend().waitForIdle();
	removeSpotters();
	mission.gameWorld = std::move(gameWorld);
	gameWorld = {};
	gridMarkDirty();  // The grid holds the objects of the world that just left

	// save the selectedPlayer's LZ
	mission.homeLZ_X = getLandingX(selectedPlayer);
	mission.homeLZ_Y = getLandingY(selectedPlayer);

	mission.playerX = playerPos.p.x;
	mission.playerY = playerPos.p.z;

	//save the power settings
	saveMissionPower();

	//init before loading in the new game
	initFactoryNumFlag();

	//clear all the effects from the map
	initEffectsSystem();

	resizeRadar(gameWorld.map);
}

/*
	This routine frees the memory for the offworld mission map (in the call to mapShutdown)

	- so when this routine is called we must still be set to the offworld map data
*/
void restoreMissionData()
{
	UDWORD		inc;

	debug(LOG_SAVE, "called");

	keybindShutdown();

	//clear out the audio
	audio_StopAll();

	//clear all the lists
	proj_ReleaseExpectedDamage();
	proj_FreeAllProjectiles();
	clearReferencesToOffWorldObjects();
	freeAllDroids(gameWorld);
	freeAllStructs(gameWorld);
	freeAllFeatures(gameWorld);
	freeAllFlagPositions(gameWorld.objects);
	removeSpotters();
	gwShutDown(gameWorld.map);
	if (game.type != LEVEL_TYPE::CAMPAIGN)
	{
		ASSERT(false, "game type isn't campaign, but we are in a campaign game!");
		game.type = LEVEL_TYPE::CAMPAIGN;	// fix the issue, since it is obviously a bug
	}
	//restore the game pointers.
	//swap mission data over
	// freeAllXXX above flushed gameWorld's pending visibility removals; nothing should be
	// left to strand when this world is overwritten by the swap.
	ASSERT(gameWorld.objects.pendingVisRemoval.empty(), "pending visibility removals lost on world swap");
	fpathActiveBackend().waitForIdle();
	gameWorld = std::move(mission.gameWorld);
	mission.gameWorld = {};
	gridMarkDirty();  // The grid holds the objects of the world that just left
	for (inc = 0; inc < MAX_PLAYERS; inc++)
	{
		for (DROID* psObj : gameWorld.objects.droids[inc])
		{
			psObj->died = false;	//make sure the died flag is not set
		}
	}

	//reset the current structure lists
	setCurrentStructQuantity(gameWorld.objects, false);

	initFactoryNumFlag();
	resetFactoryNumFlag(gameWorld.objects);

	offWorldKeepLists = false;

	resizeRadar(gameWorld.map);
}

/*Saves the necessary data when moving from one mission to a limbo expand Mission*/
void saveMissionLimboData()
{
	debug(LOG_SAVE, "called");

	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	//clear out the audio
	audio_StopAll();

	// before copy the pointers over check selectedPlayer's mission.droids since
	// there might be some from the previous camapign
	processPreviousCampDroids();

	// move droids properly - does all the clean up code
	mutating_list_iterate(gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
	{
		if (droidRemove(psDroid, gameWorld.objects.droids))
		{
			addDroid(psDroid, mission.gameWorld.objects.droids);
		}
		return IterationResult::CONTINUE_ITERATION;
	});
	gameWorld.objects.droids[selectedPlayer].clear();

	// any selectedPlayer's factories/research need to be put on holdProduction/holdresearch
	for (STRUCTURE* psStruct : gameWorld.objects.structures[selectedPlayer])
	{
		if (!psStruct)
		{
			continue;
		}
		if (psStruct->isFactory())
		{
			holdProduction(psStruct, ModeImmediate);
		}
		else if (psStruct->pStructureType->type == REF_RESEARCH)
		{
			holdResearch(psStruct, ModeImmediate);
		}
	}
}

//this is called via a script function to place the Limbo droids once the mission has started
void placeLimboDroids()
{
	debug(LOG_SAVE, "called");

	ASSERT_OR_RETURN(, selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	// Copy the droids across for the selected Player
	mutating_list_iterate(apsLimboDroids[selectedPlayer], [](DROID* psDroid)
	{
		UDWORD			droidX, droidY;
		PICKTILE		pickRes;

		if (droidRemove(psDroid, apsLimboDroids))
		{
			addDroid(psDroid, gameWorld.objects.droids);
			//KILL OFF TRANSPORTER - should never be one but....
			if (psDroid->isTransporter())
			{
				vanishDroid(psDroid, gameWorld.objects);
				return IterationResult::CONTINUE_ITERATION;
			}
			//set up location for each of the droids
			droidX = map_coord(getLandingX(LIMBO_LANDING));
			droidY = map_coord(getLandingY(LIMBO_LANDING));
			pickRes = pickHalfATile(gameWorld, &droidX, &droidY, LOOK_FOR_EMPTY_TILE);
			if (pickRes == NO_FREE_TILE)
			{
				ASSERT(false, "placeLimboUnits: Unable to find a free location");
			}
			psDroid->pos.x = (UWORD)world_coord(droidX);
			psDroid->pos.y = (UWORD)world_coord(droidY);
			ASSERT(worldOnMap(gameWorld.map, psDroid->pos.x, psDroid->pos.y), "limbo droid is not on the map");
			psDroid->pos.z = map_Height(gameWorld.map, psDroid->pos.x, psDroid->pos.y);
			updateDroidOrientation(psDroid, gameWorld.map);
			psDroid->selected = false;
			//this is mainly for VTOLs
			setDroidBase(psDroid, nullptr);
			//initialise the movement data
			initDroidMovement(psDroid);
			//make sure the died flag is not set
			psDroid->died = false;
			//update visibility
			visTilesUpdate(psDroid, gameWorld.map);
		}
		else
		{
			ASSERT(false, "placeLimboUnits: Unable to remove unit from Limbo list");
		}
		return IterationResult::CONTINUE_ITERATION;
	});
}

/*restores the necessary data on completion of a Limbo Expand mission*/
void restoreMissionLimboData()
{
	debug(LOG_SAVE, "called");

	ASSERT_OR_RETURN(, selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	/*the droids stored in the mission droid list need to be added back
	into the current droid list*/
	mutating_list_iterate(mission.gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
	{
		//remove out of stored list and add to current Droid list
		if (droidRemove(psDroid, mission.gameWorld.objects.droids))
		{
			addDroid(psDroid, gameWorld.objects.droids);
			//reset droid orders
			orderDroid(psDroid, DORDER_STOP, ModeImmediate);
			//the location of the droid should be valid!
			if (psDroid->pos.x != INVALID_XY && psDroid->pos.y != INVALID_XY)
			{
				visTilesUpdate(psDroid, gameWorld.map); //update visibility
			}
		}
		return IterationResult::CONTINUE_ITERATION;
	});
	ASSERT(mission.gameWorld.objects.droids[selectedPlayer].empty(), "list should be empty");
}

/*Saves the necessary data when moving from one campaign to the start of the
next - saves out the list of droids for the selected player*/
void saveCampaignData()
{
	debug(LOG_SAVE, "called");

	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	// If the droids have been moved to safety then get any Transporters that exist
	if (getDroidsToSafetyFlag())
	{
		// Move any Transporters into the mission list
		mutating_list_iterate(gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
		{
			if (psDroid->isTransporter())
			{
				// Empty the transporter into the mission list
				ASSERT_OR_RETURN(IterationResult::CONTINUE_ITERATION, psDroid->psGroup != nullptr, "Transporter does not have a group");

				mutating_list_iterate(psDroid->psGroup->psList, [psDroid](DROID* psCurr)
				{
					if (psCurr == psDroid)
					{
						return IterationResult::BREAK_ITERATION;
					}
					// Remove it from the transporter group
					psDroid->psGroup->remove(psCurr);
					// Cam change add droid
					psCurr->pos.x = INVALID_XY;
					psCurr->pos.y = INVALID_XY;
					// Add it back into current droid lists
					addDroid(psCurr, mission.gameWorld.objects.droids);

					return IterationResult::CONTINUE_ITERATION;
				});
				// Remove the transporter from the current list
				if (droidRemove(psDroid, gameWorld.objects.droids))
				{
					//cam change add droid
					psDroid->pos.x = INVALID_XY;
					psDroid->pos.y = INVALID_XY;
					addDroid(psDroid, mission.gameWorld.objects.droids);
				}
			}
			return IterationResult::CONTINUE_ITERATION;
		});
	}
	else
	{
		// Reserve the droids for selected player for start of next campaign
		mission.gameWorld.objects.droids[selectedPlayer] = std::move(gameWorld.objects.droids[selectedPlayer]);
		gameWorld.objects.droids[selectedPlayer].clear();
		for (DROID* psDroid : mission.gameWorld.objects.droids[selectedPlayer])
		{
			//cam change add droid
			psDroid->pos.x = INVALID_XY;
			psDroid->pos.y = INVALID_XY;
		}
	}

	//if the droids have been moved to safety then get any Transporters that exist
	if (getDroidsToSafetyFlag())
	{
		/*now that every unit for the selected player has been moved into the
		mission list - reverse it and fill the transporter with the first ten units*/
		mission.gameWorld.objects.droids[selectedPlayer].reverse();

		//find the *first* transporter
		mutating_list_iterate(mission.gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
		{
			if (psDroid->isTransporter())
			{
				//fill it with droids from the mission list
				mutating_list_iterate(mission.gameWorld.objects.droids[selectedPlayer], [psDroid](DROID* psSafeDroid)
				{
					if (psSafeDroid != psDroid)
					{
						//add to the Transporter, checking for when full
						if (checkTransporterSpace(psDroid, psSafeDroid))
						{
							if (droidRemove(psSafeDroid, mission.gameWorld.objects.droids))
							{
								psDroid->psGroup->add(psSafeDroid);
							}
						}
						else
						{
							return IterationResult::BREAK_ITERATION;
						}
					}
					return IterationResult::CONTINUE_ITERATION;
				});
				//only want to fill one transporter
				return IterationResult::BREAK_ITERATION;
			}
			return IterationResult::CONTINUE_ITERATION;
		});
	}

	//clear all other droids
	for (int inc = 0; inc < MAX_PLAYERS; inc++)
	{
		mutating_list_iterate(gameWorld.objects.droids[inc], [](DROID* d)
		{
			vanishDroid(d, gameWorld.objects);
			return IterationResult::CONTINUE_ITERATION;
		});
	}

	//clear out the audio
	audio_StopAll();

	//clear all other memory
	freeAllStructs(gameWorld);
	freeAllFeatures(gameWorld);
}


//start an off world mission - clearing the object lists
LoadingTask<> startMissionOffClear(ResourceLoadingController& controller, GameLoadDetails gameToLoad)
{
	debug(LOG_SAVE, "called for %s", gameToLoad.filePath.c_str());

	saveMissionData();

	//load in the new game clearing the lists
	if (!(co_await loadGame(controller, gameToLoad, !KEEPOBJECTS, !FREEMEM)))
	{
		co_return load_fail();
	}

	offWorldKeepLists = false;

	// The message should have been played at the between stage
	missionCountDown &= ~NOT_PLAYED_ACTIVATED;

	co_return load_ok();
}

//start an off world mission - keeping the object lists
LoadingTask<> startMissionOffKeep(ResourceLoadingController& controller, GameLoadDetails gameToLoad)
{
	debug(LOG_SAVE, "called for %s", gameToLoad.filePath.c_str());
	saveMissionData();

	//load in the new game clearing the lists
	if (!(co_await loadGame(controller, gameToLoad, !KEEPOBJECTS, !FREEMEM)))
	{
		co_return load_fail();
	}

	offWorldKeepLists = true;

	// The message should have been played at the between stage
	missionCountDown &= ~NOT_PLAYED_ACTIVATED;

	co_return load_ok();
}

LoadingTask<> startMissionCampaignStart(ResourceLoadingController& controller, GameLoadDetails gameToLoad)
{
	debug(LOG_SAVE, "called for %s", gameToLoad.filePath.c_str());

	// Clear out all intelligence screen messages
	freeMessages();
	hudIntelReset();

	// Check no units left with any settings that are invalid
	clearCampaignUnits();

	// Load in the new game details
	if (!(co_await loadGame(controller, gameToLoad, !KEEPOBJECTS, FREEMEM)))
	{
		co_return load_fail();
	}

	offWorldKeepLists = false;

	co_return load_ok();
}

LoadingTask<> startMissionCampaignChange(ResourceLoadingController& controller, GameLoadDetails gameToLoad)
{
	// Clear out all intelligence screen messages
	freeMessages();
	hudIntelReset();

	// Cancel any research active in a lab
	CancelAllResearch(selectedPlayer);

	// Check no units left with any settings that are invalid
	clearCampaignUnits();

	// Clear out the production run between campaigns
	changeProductionPlayer((UBYTE)selectedPlayer);

	saveCampaignData();

	//load in the new game details
	if (!(co_await loadGame(controller, gameToLoad, !KEEPOBJECTS, !FREEMEM)))
	{
		co_return load_fail();
	}

	offWorldKeepLists = false;

	co_return load_ok();
}

LoadingTask<> startMissionCampaignExpand(ResourceLoadingController& controller, GameLoadDetails gameToLoad)
{
	//load in the new game details
	if (!(co_await loadGame(controller, gameToLoad, KEEPOBJECTS, !FREEMEM)))
	{
		co_return load_fail();
	}

	offWorldKeepLists = false;
	co_return load_ok();
}

LoadingTask<> startMissionCampaignExpandLimbo(ResourceLoadingController& controller, GameLoadDetails gameToLoad)
{
	saveMissionLimboData();

	//load in the new game details
	if (!(co_await loadGame(controller, gameToLoad, KEEPOBJECTS, !FREEMEM)))
	{
		co_return load_fail();
	}

	offWorldKeepLists = false;

	co_return load_ok();
}

static bool startMissionBetween()
{
	offWorldKeepLists = false;

	return true;
}

//check no units left with any settings that are invalid
static void clearCampaignUnits()
{
	if (selectedPlayer >= MAX_PLAYERS) { return; }

	for (DROID *psDroid : gameWorld.objects.droids[selectedPlayer])
	{
		orderDroid(psDroid, DORDER_STOP, ModeImmediate);
		setDroidBase(psDroid, nullptr);
		visRemoveVisibilityOffWorld((BASE_OBJECT *)psDroid);
		CHECK_DROID(psDroid);
	}
}

/*This deals with droids at the end of an offworld mission*/
static void processMission()
{
	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	//and the rest on the mission map  - for now?
	mutating_list_iterate(gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
	{
		UDWORD			droidX, droidY;
		PICKTILE		pickRes;
		//reset order - do this to all the droids that are returning from offWorld
		orderDroid(psDroid, DORDER_STOP, ModeImmediate);
		// clean up visibility
		visRemoveVisibility((BASE_OBJECT*)psDroid, gameWorld.map);
		//remove out of stored list and add to current Droid list
		if (droidRemove(psDroid, gameWorld.objects.droids))
		{
			int	x, y;

			addDroid(psDroid, mission.gameWorld.objects.droids);
			droidX = getHomeLandingX();
			droidY = getHomeLandingY();

			pickRes = pickHalfATile(mission.gameWorld, &droidX, &droidY, LOOK_FOR_EMPTY_TILE);
			ASSERT(pickRes != NO_FREE_TILE, "processMission: Unable to find a free location");
			x = (UWORD)world_coord(droidX);
			y = (UWORD)world_coord(droidY);
			droidSetPosition(psDroid, mission.gameWorld.map, x, y);
			ASSERT(worldOnMap(mission.gameWorld.map, psDroid->pos.x, psDroid->pos.y), "the droid is not on the map");
			updateDroidOrientation(psDroid, mission.gameWorld.map);

			psDroid->selected = false;
			// This is mainly for VTOLs
			setDroidBase(psDroid, nullptr);
		}
		return IterationResult::CONTINUE_ITERATION;
	});
}


#define MAXLIMBODROIDS (999)

/*This deals with droids at the end of an offworld Limbo mission*/
void processMissionLimbo()
{
	UDWORD	numDroidsAddedToLimboList = 0;

	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	//all droids (for selectedPlayer only) are placed into the limbo list
	mutating_list_iterate(gameWorld.objects.droids[selectedPlayer], [&numDroidsAddedToLimboList](DROID* psDroid)
	{
		//KILL OFF TRANSPORTER - should never be one but....
		if (psDroid->isTransporter())
		{
			vanishDroid(psDroid, gameWorld.objects);
		}
		else
		{
			if (numDroidsAddedToLimboList >= MAXLIMBODROIDS)		// any room in limbo list
			{
				vanishDroid(psDroid, gameWorld.objects);
			}
			else
			{
				// Remove out of stored list and add to current Droid list
				if (droidRemove(psDroid, gameWorld.objects.droids))
				{
					// Limbo list invalidate XY
					psDroid->pos.x = INVALID_XY;
					psDroid->pos.y = INVALID_XY;
					addDroid(psDroid, apsLimboDroids);
					// This is mainly for VTOLs
					setDroidBase(psDroid, nullptr);
					orderDroid(psDroid, DORDER_STOP, ModeImmediate);
					numDroidsAddedToLimboList++;
				}
			}
		}
		return IterationResult::CONTINUE_ITERATION;
	});
}

void endMission()
{
	if (mission.type != LEVEL_TYPE::LDS_BETWEEN)
	{
		releaseAllFlicMessages(apsMessages); //Needed to remove mission objectives from offworld missions
		releaseObjectives = true;
	}
	else
	{
		releaseObjectives = false;
	}

	if (mission.type == LEVEL_TYPE::LDS_NONE)
	{
		//can't go back any further!!
		debug(LOG_SAVE, "Already returned from mission");
		return;
	}

	switch (mission.type)
	{
	case LEVEL_TYPE::LDS_CAMSTART:
		//any transporters that are flying in need to be emptied
		emptyTransporters(false);
		//when loading in a save game mid cam2a or cam3a it is loaded as a camstart
		endMissionCamChange();
		/*
			This is called at the end of every campaign mission
		*/
		break;
	case LEVEL_TYPE::LDS_MKEEP:
		//any transporters that are flying in need to be emptied
		emptyTransporters(true);
		endMissionOffKeep();
		break;
	case LEVEL_TYPE::LDS_EXPAND:
	case LEVEL_TYPE::LDS_BETWEEN:
		/*
			This is called at the end of every campaign mission
		*/

		break;
	case LEVEL_TYPE::LDS_CAMCHANGE:
		//any transporters that are flying in need to be emptied
		emptyTransporters(false);
		endMissionCamChange();
		break;
	/* left in so can skip the mission for testing...*/
	case LEVEL_TYPE::LDS_EXPAND_LIMBO:
		//shouldn't be any transporters on this mission but...who knows?
		endMissionExpandLimbo();
		break;
	case LEVEL_TYPE::LDS_MCLEAR:
		//any transporters that are flying in need to be emptied
		emptyTransporters(true);
		endMissionOffClear();
		break;
	case LEVEL_TYPE::LDS_MKEEP_LIMBO:
		//any transporters that are flying in need to be emptied
		emptyTransporters(true);
		endMissionOffKeepLimbo();
		break;
	default:
		debug(LOG_ERROR, "Unknown mission type: %d", static_cast<int>(mission.type));
		break;
	}

	intRemoveMissionTimer();
	intRemoveTransporterTimer();

	//at end of mission always do this
	intRemoveTransporterLaunch();

	// NOTE: A running timer deliberately carries over into the next mission (ex: the campaign's "between" levels)
	// Only clear an expired timer (frozen at zero by missionTimerUpdate) here
	if (mission.timerMode == TIMER_PAUSE && mission.time <= 0)
	{
		mission.time = -1;
		mission.timerMode = TIMER_NONE;
	}

	//reset the bSetPlayCountDown flag
	setPlayCountDown(true);


	//mission.type = MISSION_NONE;
	mission.type = LEVEL_TYPE::LDS_NONE;

	// reset the transporters
	initTransporters();
}

void endMissionCamChange()
{
	//get any droids remaining from the previous campaign
	processPreviousCampDroids();
}

void endMissionOffClear()
{
	processMission();
	restoreMissionData();

	//reset variables in Droids
	missionResetDroids();
}

void endMissionOffKeep()
{
	processMission();
	restoreMissionData();

	//reset variables in Droids
	missionResetDroids();
}

/*In this case any droids remaining (for selectedPlayer) go into a limbo list
for use in a future mission (expand type) */
void endMissionOffKeepLimbo()
{
	// Save any droids left 'alive'
	processMissionLimbo();

	// Set the lists back to the home base lists
	restoreMissionData();

	//reset variables in Droids
	missionResetDroids();
}

//This happens MID_MISSION now! but is left here in case the scripts fail but somehow get here...?
/*The selectedPlayer's droids which were separated at the start of the
mission need to merged back into the list*/
void endMissionExpandLimbo()
{
	restoreMissionLimboData();
}


//this is called mid Limbo mission via the script
void resetLimboMission()
{
	//add the units that were moved into the mission list at the start of the mission
	restoreMissionLimboData();
	//set the mission type to plain old expand...
	mission.type = LEVEL_TYPE::LDS_EXPAND;
}

/* The update routine for all droids left back at home base
Only interested in Transporters at present*/
void missionDroidUpdate(DROID *psDroid)
{
	ASSERT_OR_RETURN(, psDroid != nullptr, "Invalid unit pointer");

	/*This is required for Transporters that are moved offWorld so the
	saveGame doesn't try to set their position in the map - especially important
	for endCam2 where there isn't a valid map!*/
	if (psDroid->isTransporter())
	{
		psDroid->pos.x = INVALID_XY;
		psDroid->pos.y = INVALID_XY;
	}

	//ignore all droids except Transporters
	if (!psDroid->isTransporter()
	    || !(orderState(psDroid, DORDER_TRANSPORTOUT)  ||
	         orderState(psDroid, DORDER_TRANSPORTIN)     ||
	         orderState(psDroid, DORDER_TRANSPORTRETURN)))
	{
		return;
	}

	// NO ai update droid

	// update the droids order
	if (!orderUpdateDroid(psDroid))
	{
		ASSERT(false, "orderUpdateDroid returned false?");
	}

	// update the action of the droid
	actionUpdateDroid(psDroid);

	//NO move update
}

// Reset variables in Droids such as order and position
static void missionResetDroids()
{
	debug(LOG_SAVE, "called");

	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	for (unsigned int player = 0; player < MAX_PLAYERS; player++)
	{
		mutating_list_iterate(gameWorld.objects.droids[player], [](DROID* d)
		{
			// Reset order - unless constructor droid that is mid-build
			if ((d->droidType == DROID_CONSTRUCT
				|| d->droidType == DROID_CYBORG_CONSTRUCT)
				&& orderStateObj(d, DORDER_BUILD))
			{
				// Need to set the action time to ignore the previous mission time
				d->actionStarted = gameTime;
			}
			else
			{
				orderDroid(d, DORDER_STOP, ModeImmediate);
			}

			//KILL OFF TRANSPORTER
			if (d->isTransporter())
			{
				vanishDroid(d, gameWorld.objects);
			}
			else
			{
				if (d->pos.x != INVALID_XY && d->pos.y != INVALID_XY)
				{
					// update visibility
					visTilesUpdate(d, gameWorld.map);
				}
			}
			return IterationResult::CONTINUE_ITERATION;
		});
	}

	mutating_list_iterate(gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
	{
		bool	placed = false;

		//for all droids that have never left home base
		if (psDroid->pos.x == INVALID_XY && psDroid->pos.y == INVALID_XY)
		{
			STRUCTURE* psStruct = psDroid->psBaseStruct;
			FACTORY* psFactory = nullptr;

			if (psStruct && psStruct->isFactory())
			{
				psFactory = (FACTORY*)psStruct->pFunctionality;
			}
			//find a location next to the factory
			if (psFactory)
			{
				PICKTILE	pickRes;
				UDWORD		x, y;

				// Use factory DP if one
				if (psFactory->psAssemblyPoint)
				{
					x = map_coord(psFactory->psAssemblyPoint->coords.x);
					y = map_coord(psFactory->psAssemblyPoint->coords.y);
				}
				else
				{
					x = map_coord(psStruct->pos.x);
					y = map_coord(psStruct->pos.y);
				}
				pickRes = pickHalfATile(gameWorld, &x, &y, LOOK_FOR_EMPTY_TILE);
				if (pickRes == NO_FREE_TILE)
				{
					ASSERT(false, "missionResetUnits: Unable to find a free location");
				}
				else
				{
					int wx = world_coord(x);
					int wy = world_coord(y);

					droidSetPosition(psDroid, gameWorld.map, wx, wy);
					placed = true;
				}
			}
			else // if couldn't find the factory - try to place near HQ instead
			{
				for (const STRUCTURE* psStructure : gameWorld.objects.structures[psDroid->player])
				{
					if (psStructure->pStructureType->type == REF_HQ)
					{
						UDWORD		x = map_coord(psStructure->pos.x);
						UDWORD		y = map_coord(psStructure->pos.y);
						PICKTILE	pickRes = pickHalfATile(gameWorld, &x, &y, LOOK_FOR_EMPTY_TILE);

						if (pickRes == NO_FREE_TILE)
						{
							ASSERT(false, "missionResetUnits: Unable to find a free location");
						}
						else
						{
							int wx = world_coord(x);
							int wy = world_coord(y);

							droidSetPosition(psDroid, gameWorld.map, wx, wy);
							placed = true;
						}
						break;
					}
				}
			}
			if (placed)
			{
				// Do all the things in build droid that never did when it was built!
				// check the droid is a reasonable distance from the edge of the map
				if (psDroid->pos.x <= world_coord(EDGE_SIZE) ||
					psDroid->pos.y <= world_coord(EDGE_SIZE) ||
					psDroid->pos.x >= world_coord(gameWorld.map.width - EDGE_SIZE) ||
					psDroid->pos.y >= world_coord(gameWorld.map.height - EDGE_SIZE))
				{
					debug(LOG_ERROR, "missionResetUnits: unit too close to edge of map - removing");
					vanishDroid(psDroid, gameWorld.objects);
					return IterationResult::CONTINUE_ITERATION;
				}

				// People always stand upright
				if (psDroid->droidType != DROID_PERSON && !psDroid->isCyborg())
				{
					updateDroidOrientation(psDroid, gameWorld.map);
				}
				// Reset the selected flag
				psDroid->selected = false;

				// update visibility
				visTilesUpdate(psDroid, gameWorld.map);
			}
			else
			{
				//can't put it down so get rid of this droid!!
				ASSERT(false, "missionResetUnits: can't place unit - cancel to continue");
				vanishDroid(psDroid, gameWorld.objects);
			}
		}
		return IterationResult::CONTINUE_ITERATION;
	});
}

/*unloads the Transporter passed into the mission at the specified x/y */
void unloadTransporter(DROID *psTransporter, UDWORD x, UDWORD y)
{
	static std::vector<DROID *> disembarkedDroids;
	PerPlayerDroidLists* ppCurrentList;
	UDWORD droidX, droidY;
	optional<UDWORD> lastDroidX, lastDroidY;
	DROID_GROUP	*psGroup;

	ASSERT_OR_RETURN(, psTransporter != nullptr, "Invalid transporter");
	ppCurrentList = &gameWorld.objects.droids;

	disembarkedDroids.clear();

	//unload all the droids from within the current Transporter
	if (psTransporter->isTransporter())
	{
		ASSERT(psTransporter->psGroup != nullptr, "psTransporter->psGroup is null??");
		for (DROID* psDroid : psTransporter->psGroup->psList)
		{
			if (psDroid == psTransporter)
			{
				break;
			}

			//starting point...based around the value passed in
			droidX = map_coord(x);
			droidY = map_coord(y);
			if (!pickATileGen(gameWorld, &droidX, &droidY, LOOK_FOR_EMPTY_TILE, zonedPAT))
			{
				if (!bMultiPlayer)
				{
					// try to avoid failing to unload a transporter in campaign mode - stack units on top of each other if needed
					if (lastDroidX.has_value() && lastDroidY.has_value())
					{
						debug(LOG_INFO, "unloadTransporter: Stacking units due to lack of space");
						droidX = lastDroidX.value();
						droidY = lastDroidY.value();
					}
					else
					{
						ASSERT(false, "unloadTransporter: Unable to find a valid location");
						break;
					}
				}
				else
				{
					// in skirmish / MP, a full or partial failure to unload may occur - log and continue with possibly partial disembark
					debug(LOG_INFO, "unloadTransporter: Only room to unload %zu units", disembarkedDroids.size());
					break;
				}
			}
			lastDroidX = droidX;
			lastDroidY = droidY;

			//add it back into current droid lists
			addDroid(psDroid, *ppCurrentList);

			droidSetPosition(psDroid, gameWorld.map, world_coord(droidX), world_coord(droidY));
			updateDroidOrientation(psDroid, gameWorld.map);

			//reset droid orders
			orderDroid(psDroid, DORDER_STOP, ModeImmediate);
			psDroid->selected = false;
			if (!bMultiPlayer)
			{
				// So VTOLs don't try to rearm on another map
				setDroidBase(psDroid, nullptr);
			}

			disembarkedDroids.push_back(psDroid);
		}

		if (!bMultiPlayer || !disembarkedDroids.empty())
		{
			/* trigger script callback detailing group about to disembark */
			triggerEvent(TRIGGER_TRANSPORTER_LANDED, psTransporter);
		}

		/* remove droids from transporter group if not already transferred to script group */
		mutating_list_iterate(psTransporter->psGroup->psList, [&psGroup, psTransporter](DROID* psDroid)
		{
			if (psDroid == psTransporter)
			{
				return IterationResult::BREAK_ITERATION;
			}

			if (std::find(disembarkedDroids.begin(), disembarkedDroids.end(), psDroid) == disembarkedDroids.end())
			{
				// not found in list of disembarked droids - skip removing from the transporter group
				return IterationResult::CONTINUE_ITERATION;
			}

			// a commander needs to get it's group back
			if (psDroid->droidType == DROID_COMMAND)
			{
				psGroup = grpCreate();
				psGroup->add(psDroid);
				clearCommandDroidFactory(psDroid);
				return IterationResult::CONTINUE_ITERATION;
			}
			psTransporter->psGroup->remove(psDroid);

			return IterationResult::CONTINUE_ITERATION;
		});
	}

	// Don't do this in multiPlayer
	if (!bMultiPlayer)
	{
		// Send all transporter Droids back to home base if off world
		{
			/* Stop the camera following the transporter */
			psTransporter->selected = false;

			/* Send transporter offworld */
			UDWORD iX = 0, iY = 0;
			missionGetTransporterExit(psTransporter->player, &iX, &iY);
			orderDroidLoc(psTransporter, DORDER_TRANSPORTRETURN, iX, iY, ModeImmediate);

			// Set the launch time so the transporter doesn't just disappear for CAMSTART/CAMCHANGE
			transporterSetLaunchTime(gameTime);
		}
	}

	disembarkedDroids.clear();
}

void missionMoveTransporterOffWorld(DROID *psTransporter)
{
	W_CLICKFORM     *psForm;

	if (psTransporter->droidType == DROID_SUPERTRANSPORTER)
	{
		/* trigger script callback */
		triggerEvent(TRIGGER_TRANSPORTER_EXIT, psTransporter);

		if (droidRemove(psTransporter, gameWorld.objects.droids))
		{
			addDroid(psTransporter, mission.gameWorld.objects.droids);
		}

		//stop the droid moving - the moveUpdate happens AFTER the orderUpdate and can cause problems if the droid moves from one tile to another
		moveReallyStopDroid(psTransporter);

		// clear targets / action targets
		setDroidTarget(psTransporter, nullptr);
		for (int i = 0; i < MAX_WEAPONS; i++)
		{
			setDroidActionTarget(psTransporter, nullptr, i);
		}

		//if offworld mission, then add the timer
		//if (mission.type == LDS_MKEEP || mission.type == LDS_MCLEAR)
		if (missionCanReEnforce() && psTransporter->player == selectedPlayer)
		{
			addTransporterTimerInterface();
			//set the data for the transporter timer label
			widgSetUserData(psWScreen, IDTRANTIMER_DISPLAY, (void *)psTransporter);

			//make sure the button is enabled
			psForm = (W_CLICKFORM *)widgGetFromID(psWScreen, IDTRANTIMER_BUTTON);
			if (psForm)
			{
				psForm->setState(WBUT_PLAIN);
			}
		}
		//need a callback for when all the selectedPlayers' reinforcements have been delivered
		if (psTransporter->player == selectedPlayer)
		{
			ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);
			auto droidIt = std::find_if(mission.gameWorld.objects.droids[selectedPlayer].begin(), mission.gameWorld.objects.droids[selectedPlayer].end(), [](DROID* d)
			{
				return !d->isTransporter();
			});
			if (droidIt == mission.gameWorld.objects.droids[selectedPlayer].end())
			{
				triggerEvent(TRIGGER_TRANSPORTER_DONE, psTransporter);
			}
		}
	}
	else
	{
		debug(LOG_SAVE, "droid type not transporter!");
	}
}


//add the Mission timer into the top  right hand corner of the screen
bool intAddMissionTimer()
{
	//check to see if it exists already
	if (widgGetFromID(psWScreen, IDTIMER_FORM) != nullptr)
	{
		return true;
	}

	// Add the background
	W_FORMINIT sFormInit;

	sFormInit.formID = 0;
	sFormInit.id = IDTIMER_FORM;
	sFormInit.style = WFORM_PLAIN;

	sFormInit.width = iV_GetImageWidth(IntImages, IMAGE_MISSION_CLOCK); //TIMER_WIDTH;
	sFormInit.height = iV_GetImageHeight(IntImages, IMAGE_MISSION_CLOCK); //TIMER_HEIGHT;
	sFormInit.x = (SWORD)(RADTLX + RADWIDTH - sFormInit.width);
	sFormInit.y = (SWORD)(TIMER_Y + SAFE_TOP);
	sFormInit.calcLayout = LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->move((SWORD)(RADTLX + RADWIDTH - psWidget->width() - 18), TIMER_Y + SAFE_TOP);
	});
	sFormInit.UserData = PACKDWORD_TRI(0, IMAGE_MISSION_CLOCK, IMAGE_MISSION_CLOCK_UP);
	sFormInit.pDisplay = intDisplayMissionClock;

	if (!widgAddForm(psWScreen, &sFormInit))
	{
		return false;
	}

	//add labels for the time display
	W_LABINIT sLabInit;
	sLabInit.formID = IDTIMER_FORM;
	sLabInit.id = IDTIMER_DISPLAY;
	sLabInit.style = WLAB_PLAIN | WIDG_HIDDEN;
	sLabInit.x = TIMER_LABELX;
	sLabInit.y = TIMER_LABELY;
	sLabInit.width = sFormInit.width;//TIMER_WIDTH;
	sLabInit.height = sFormInit.height;//TIMER_HEIGHT;
	sLabInit.calcLayout = LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->move(TIMER_LABELX + currentHudSkin().timerIconGutter(), TIMER_LABELY);
	});
	sLabInit.pText = WzString::fromUtf8("00:00:00");
	sLabInit.pCallback = intUpdateMissionTimer;

	W_LABEL *psTime = widgAddLabel(psWScreen, &sLabInit);
	if (!psTime)
	{
		return false;
	}
	hudSetSkinPlacedWidget(psTime->shared_from_this());

	return true;
}

//add the Transporter timer into the top left hand corner of the screen
bool missionShowTimerRowForTests(bool launch)
{
	bool ok = intAddMissionTimer();
	if (!launch)
	{
		return intAddTransporterTimer() && ok;
	}
	// (the launch button is campaign only)
	const bool multiPlayer = bMultiPlayer;
	bMultiPlayer = false;
	ok = intAddTransporterLaunch(nullptr) && ok;
	bMultiPlayer = multiPlayer;
	return ok;
}

bool intAddTransporterTimer()
{
	// Make sure that Transporter Launch button isn't up as well
	intRemoveTransporterLaunch();

	//check to see if it exists already
	if (widgGetFromID(psWScreen, IDTRANTIMER_BUTTON) != nullptr)
	{
		return true;
	}

	// Add the button form - clickable
	W_FORMINIT sFormInit;
	sFormInit.formID = 0;
	sFormInit.id = IDTRANTIMER_BUTTON;
	sFormInit.style = WFORM_CLICKABLE | WFORM_NOCLICKMOVE;
	sFormInit.x = hudTransporterButtonX(TRAN_FORM_X);
	sFormInit.y = TRAN_FORM_Y;
	sFormInit.calcLayout = LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->move(hudTransporterButtonX(TRAN_FORM_X), TRAN_FORM_Y);
	});
	sFormInit.width = iV_GetImageWidth(IntImages, IMAGE_TRANSETA_UP);
	sFormInit.height = iV_GetImageHeight(IntImages, IMAGE_TRANSETA_UP);
	sFormInit.pTip = _("Load Transport");
	sFormInit.pDisplay = intDisplayTransporterButton;
	sFormInit.UserData = PACKDWORD_TRI(0, IMAGE_TRANSETA_DOWN, IMAGE_TRANSETA_UP);

	W_FORM * pForm = widgAddForm(psWScreen, &sFormInit);
	if (!pForm)
	{
		return false;
	}

	pForm->setHelp(WidgetHelp()
				   .setTitle(_("Load Transport"))
				   .setDescription(_("Shows the number of units currently loaded into the mission transporter, and the total capacity."))
				   .addInteraction({WidgetHelp::InteractionTriggers::PrimaryClick}, _("Open the Transporter Load Menu")));

	//add labels for the time display
	W_LABINIT sLabInit;
	sLabInit.formID = IDTRANTIMER_BUTTON;
	sLabInit.id = IDTRANTIMER_DISPLAY;
	sLabInit.style = WIDG_HIDDEN;
	sLabInit.x = TRAN_TIMER_X;
	sLabInit.y = TRAN_TIMER_Y;
	sLabInit.width = TRAN_TIMER_WIDTH;
	sLabInit.height = sFormInit.height;
	sLabInit.pCallback = intUpdateTransporterTimer;
	if (!widgAddLabel(psWScreen, &sLabInit))
	{
		return false;
	}

	//add the capacity label
	sLabInit = W_LABINIT();
	sLabInit.formID = IDTRANTIMER_BUTTON;
	sLabInit.id = IDTRANS_CAPACITY;
	sLabInit.x = 70;
	sLabInit.y = 1;
	sLabInit.width = 16;
	sLabInit.height = 16;
	sLabInit.pText = WzString::fromUtf8("00/10");
	sLabInit.pCallback = intUpdateTransCapacity;
	auto psCapacityLabel = widgAddLabel(psWScreen, &sLabInit);
	if (!psCapacityLabel)
	{
		return false;
	}
	psCapacityLabel->setTransparentToMouse(true);

	return true;
}

void missionSetReinforcementTime(UDWORD iTime)
{
	g_iReinforceTime = iTime;
}

UDWORD  missionGetReinforcementTime()
{
	return g_iReinforceTime;
}

//fills in a hours(if bHours = true), minutes and seconds display for a given time in 1000th sec
static void fillTimeDisplay(W_LABEL &Label, UDWORD time, bool bHours)
{
	char psText[100];
	//this is only for the transporter timer - never have hours!
	if (time == LZ_COMPROMISED_TIME)
	{
		strcpy(psText, "--:--");
	}
	else
	{
		struct tm tmp = getUtcTime(static_cast<time_t>(time / GAME_TICKS_PER_SEC));
		strftime(psText, sizeof(psText), bHours ? "%H:%M:%S" : "%M:%S", &tmp);
	}
	Label.setString(WzString::fromUtf8(psText));
}


//update function for the mission timer
void intUpdateMissionTimer(WIDGET *psWidget, const W_CONTEXT *psContext)
{
	W_LABEL		*Label = (W_LABEL *)psWidget;
	SDWORD		timeRemaining;

	timeRemaining = missionTimeRemaining();

	fillTimeDisplay(*Label, timeRemaining, true);
	Label->show();  // Make sure its visible

	if (mission.timerMode != TIMER_COUNTDOWN)
	{
		return;	// all done - flashing and countdown audio only apply to a countdown timer
	}

	//make timer flash if time remaining < 5 minutes
	if (timeRemaining < FIVE_MINUTES)
	{
		flashMissionButton(IDTIMER_FORM);
	}
	//stop timer from flashing when gets to < 4 minutes
	if (timeRemaining < FOUR_MINUTES)
	{
		stopMissionButtonFlash(IDTIMER_FORM);
	}
	//play audio the first time the timed mission is started
	if (timeRemaining && (missionCountDown & NOT_PLAYED_ACTIVATED))
	{
		audio_QueueTrack(ID_SOUND_MISSION_TIMER_ACTIVATED);
		missionCountDown &= ~NOT_PLAYED_ACTIVATED;
	}
	//play some audio for mission countdown - start at 10 minutes remaining
	if (getPlayCountDown() && timeRemaining < TEN_MINUTES)
	{
		if (timeRemaining < TEN_MINUTES && (missionCountDown & NOT_PLAYED_TEN))
		{
			audio_QueueTrack(ID_SOUND_10_MINUTES_REMAINING);
			missionCountDown &= ~NOT_PLAYED_TEN;
		}
		else if (timeRemaining < FIVE_MINUTES && (missionCountDown & NOT_PLAYED_FIVE))
		{
			audio_QueueTrack(ID_SOUND_5_MINUTES_REMAINING);
			missionCountDown &= ~NOT_PLAYED_FIVE;
		}
		else if (timeRemaining < THREE_MINUTES && (missionCountDown & NOT_PLAYED_THREE))
		{
			audio_QueueTrack(ID_SOUND_3_MINUTES_REMAINING);
			missionCountDown &= ~NOT_PLAYED_THREE;
		}
		else if (timeRemaining < TWO_MINUTES && (missionCountDown & NOT_PLAYED_TWO))
		{
			audio_QueueTrack(ID_SOUND_2_MINUTES_REMAINING);
			missionCountDown &= ~NOT_PLAYED_TWO;
		}
		else if (timeRemaining < ONE_MINUTE && (missionCountDown & NOT_PLAYED_ONE))
		{
			audio_QueueTrack(ID_SOUND_1_MINUTE_REMAINING);
			missionCountDown &= ~NOT_PLAYED_ONE;
		}
	}
}

#define	TRANSPORTER_REINFORCE_LEADIN	10*GAME_TICKS_PER_SEC

/* Each tick, after the droids and the mission timer (gameStateUpdate):
   reinforcements the player launched during an off-world mission (their transporter waits at the home base,
   DACTION_TRANSPORTWAITTOFLYIN) start flying in TRANSPORTER_REINFORCE_LEADIN before the reinforcement time is up,
   so they land about when the transporter timer reaches 0. */
void missionReinforcementUpdate()
{
	if (selectedPlayer >= MAX_PLAYERS || mission.ETA < 0 || mission.ETA == LZ_COMPROMISED_TIME)
	{
		return;
	}
	const auto &homeDroids = mission.gameWorld.objects.droids[selectedPlayer];
	const auto waiting = std::find_if(homeDroids.begin(), homeDroids.end(), [](const DROID *psDroid) {
		return psDroid->isTransporter() && psDroid->action == DACTION_TRANSPORTWAITTOFLYIN;
	});
	if (waiting == homeDroids.end())
	{
		return;
	}
	const SDWORD timeRemaining = mission.ETA - static_cast<SDWORD>(gameTime - g_iReinforceTime);
	if (timeRemaining >= TRANSPORTER_REINFORCE_LEADIN)
	{
		return;
	}
	// (An empty transporter, sent to move droids to safety, isn't flown in: the action update brings it back
	// when the time is up)
	if (DROID *psTransporter = missionFlyTransportersIn(selectedPlayer, false))
	{
		executeFnAndProcessScriptQueuedRemovals([psTransporter]()
		{
			triggerEvent(TRIGGER_TRANSPORTER_ARRIVED, psTransporter);
		});
	}
}

//update function for the transporter timer (display only: missionReinforcementUpdate flies the reinforcements in)
void intUpdateTransporterTimer(WIDGET *psWidget, const W_CONTEXT *psContext)
{
	W_LABEL		*Label = (W_LABEL *)psWidget;
	DROID		*psTransporter;
	SDWORD		timeRemaining;
	SDWORD		ETA;

	ETA = mission.ETA;
	if (ETA < 0)
	{
		ETA = 0;
	}

	// Get the object associated with this widget.
	psTransporter = (DROID *)Label->pUserData;
	if (psTransporter != nullptr)
	{
		ASSERT(psTransporter != nullptr,
		       "intUpdateTransporterTimer: invalid Droid pointer");

		if (psTransporter->action == DACTION_TRANSPORTIN ||
		    psTransporter->action == DACTION_TRANSPORTWAITTOFLYIN)
		{
			if (mission.ETA == LZ_COMPROMISED_TIME)
			{
				timeRemaining = LZ_COMPROMISED_TIME;
			}
			else
			{
				timeRemaining = mission.ETA - (gameTime - g_iReinforceTime);
				if (timeRemaining < 0)
				{
					timeRemaining = 0;
				}
			}
			fillTimeDisplay(*Label, timeRemaining, false);
		}
		else
		{
			fillTimeDisplay(*Label, ETA, false);
		}
	}
	else
	{
		if (missionCanReEnforce())  // ((mission.type == LDS_MKEEP) || (mission.type == LDS_MCLEAR)) & (mission.ETA >= 0) ) {
		{
			fillTimeDisplay(*Label, ETA, false);
		}
		else
		{

			fillTimeDisplay(*Label, 0, false);

		}
	}

	//minutes
	/*calcTime = timeRemaining / (60*GAME_TICKS_PER_SEC);
	Label->aText[0] = (UBYTE)('0'+ calcTime / 10);
	Label->aText[1] = (UBYTE)('0'+ calcTime % 10);
	timeElapsed -= calcTime * (60*GAME_TICKS_PER_SEC);
	//separator
	Label->aText[3] = (UBYTE)(':');
	//seconds
	calcTime = timeRemaining / GAME_TICKS_PER_SEC;
	Label->aText[3] = (UBYTE)('0'+ calcTime / 10);
	Label->aText[4] = (UBYTE)('0'+ calcTime % 10);*/

	Label->show();
}

/* Remove the Mission Timer widgets from the screen*/
void intRemoveMissionTimer()
{
	// Check it's up.
	if (widgGetFromID(psWScreen, IDTIMER_FORM) != nullptr)
	{
		//and remove it.
		widgDelete(psWScreen, IDTIMER_FORM);
	}
}

/* Remove the Transporter Timer widgets from the screen*/
void intRemoveTransporterTimer()
{

	//remove main screen
	if (widgGetFromID(psWScreen, IDTRANTIMER_BUTTON) != nullptr)
	{
		widgDelete(psWScreen, IDTRANTIMER_BUTTON);
	}
}



// ////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////
// mission result functions for the interface.



// Inner padding of the research log viewer within its form
constexpr int MISSIONRES_RESEARCH_PADDING = 10;

// The currently-selected mission results screen tab (0 = "Summary", 1 = "Player Stats", 2 = "Research")
// (any tab but "Summary" suppresses the score data painted onto the backdrop)
static int missionResSelectedTab = 0;

static void intDisplayMissionBackDrop(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	// Any widget using intDisplayMissionBackDrop must have its pUserData initialized to a (ScoreDataToScreenCache*)
	assert(psWidget->pUserData != nullptr);
	ScoreDataToScreenCache& cache = *static_cast<ScoreDataToScreenCache *>(psWidget->pUserData);

	if (missionResSelectedTab == 0)
	{
		scoreDataToScreen(psWidget, cache);
	}
}

static void missionResetInGameState()
{
	// Add the background
	// get rid of reticule etc..
	intResetScreen(false);

	//stop the game if in single player mode
	setMissionPauseState();

	// reset the input state
	resetInput();

	forceHidePowerBar();
	intRemoveReticule();
	intRemoveMissionTimer();
	intRemoveTransporterTimer();
	intHideInGameOptionsButton();
	intHideGroupSelectionMenu();
}

static void intDestroyMissionResultWidgets()
{
	widgDelete(psWScreen, IDMISSIONRES_TITLE);
	widgDelete(psWScreen, IDMISSIONRES_FORM);
	widgDelete(psWScreen, IDMISSIONRES_TABS);
	widgDelete(psWScreen, IDMISSIONRES_STATSFORM);
	widgDelete(psWScreen, IDMISSIONRES_RESEARCHFORM);
	widgDelete(psWScreen, IDMISSIONRES_BACKFORM);
	missionResSelectedTab = 0;
}

// Add the "Summary" / "Player Stats" / "Research" tabs and the (initially hidden) stats / research forms
static void intAddMissionResultStats(W_FORM *missionResBackForm)
{
	// player stats form, shown when the "Player Stats" tab is selected
	auto statsForm = std::make_shared<IntFormAnimated>(false);
	missionResBackForm->attach(statsForm);
	statsForm->id = IDMISSIONRES_STATSFORM;
	statsForm->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(MISSIONRES_STATS_X, MISSIONRES_STATS_Y, MISSIONRES_STATS_W, MISSIONRES_STATS_H);
	}));
	statsForm->hide();

	auto statsGraphForm = PlayerStatsGraphForm::make();
	statsForm->attach(statsGraphForm);
	statsGraphForm->setGeometry(0, 0, MISSIONRES_STATS_W, MISSIONRES_STATS_H);

	// research log form, shown when the "Research" tab is selected
	auto researchForm = std::make_shared<IntFormAnimated>(false);
	missionResBackForm->attach(researchForm);
	researchForm->id = IDMISSIONRES_RESEARCHFORM;
	researchForm->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(MISSIONRES_STATS_X, MISSIONRES_STATS_Y, MISSIONRES_STATS_W, MISSIONRES_STATS_H);
	}));
	researchForm->hide();

	auto researchLogViewer = GameResearchLogViewerWidget::make();
	researchForm->attach(researchLogViewer);
	researchLogViewer->setGeometry(MISSIONRES_RESEARCH_PADDING, MISSIONRES_RESEARCH_PADDING,
	                               MISSIONRES_STATS_W - MISSIONRES_RESEARCH_PADDING * 2, MISSIONRES_STATS_H - MISSIONRES_RESEARCH_PADDING * 2);

	// tabs, above the title form
	auto tabs = std::make_shared<WzMultiMenuTabs>(0);
	missionResBackForm->attach(tabs);
	tabs->id = IDMISSIONRES_TABS;
	tabs->setButtonAlignment(MultibuttonWidget::ButtonAlignment::CENTER_ALIGN);
	tabs->addButton(0, WzPanelTabButton::make(_("Summary")));
	tabs->addButton(1, WzPanelTabButton::make(_("Player Stats")));
	tabs->addButton(2, WzPanelTabButton::make(_("Research")));
	tabs->choose(0);
	tabs->addOnChooseHandler([](MultibuttonWidget& widget, int newValue) {
		// Switch actively-displayed tab
		widgScheduleTask([newValue]() {
			missionResSelectedTab = newValue;
			WIDGET *statsForm = widgGetFromID(psWScreen, IDMISSIONRES_STATSFORM);
			ASSERT_OR_RETURN(, statsForm != nullptr, "No stats form?");
			statsForm->show(newValue == 1);
			WIDGET *researchForm = widgGetFromID(psWScreen, IDMISSIONRES_RESEARCHFORM);
			ASSERT_OR_RETURN(, researchForm != nullptr, "No research form?");
			researchForm->show(newValue == 2);
		});
	});
	tabs->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		auto psParent = psWidget->parent();
		ASSERT_OR_RETURN(, psParent != nullptr, "No parent");
		int tabsWidth = psWidget->idealWidth();
		psWidget->setGeometry((psParent->width() - tabsWidth) / 2, 0, tabsWidth, MISSIONRES_TABS_H);
	}));
}

void intMissionResultsUpdateButtons()
{
	if (!MissionResUp)
	{
		return;
	}

	const bool multiplayerHostQuit = bMultiPlayer && NetPlay.bComms && !NetPlay.isHost && !NetPlay.isHostAlive;

	if (multiplayerHostQuit)
	{
		// the game can't continue without the host
		widgDeleteLater(psWScreen, IDMISSIONRES_CONTINUE);
	}
}

static bool _intAddMissionResult(bool result, bool bPlaySuccess, bool showBackDrop, const char *customTitle)
{
	// ensure the guide screen is closed
	closeGuideScreen();

	missionResetInGameState();
	scoreUpdateVar(WD_MISSION_ENDED); //Store completion time for this mission

	W_FORMINIT sFormInit;

	// add some funky beats
	cdAudio_PlayTrack(SONG_FRONTEND);

	if (!bMultiPlayer && result && showBackDrop)
	{
		if (!screen_GetBackDrop())
		{
			pie_LoadBackDrop(SCREEN_MISSIONEND);
		}
		screen_RestartBackDrop();
	}

	// ensure these widgets are deleted before attempting to create
	intDestroyMissionResultWidgets();

	if (hudResultsEnabled())
	{
		// the Modern skin's screens, with the same buttons (and ids) as below
		const bool multiplayerHostQuit = bMultiPlayer && NetPlay.bComms && !NetPlay.isHost && !NetPlay.isHostAlive;
		std::vector<HudResultsButton> buttons;
		if (result || bMultiPlayer)
		{
			// (in multiplayer, the game can't go on for long once over: only in a skirmish)
			if ((!bMultiPlayer && !testPlayerHasWon()) || (bMultiPlayer && !NetPlay.bComms && !multiplayerHostQuit))
			{
				buttons.push_back({IDMISSIONRES_CONTINUE, _("Continue Game"), !bMultiPlayer, nullptr});
			}
			if (bMultiPlayer || testPlayerHasWon())
			{
				buttons.push_back({IDMISSIONRES_QUIT, _("Quit To Main Menu"), true, nullptr});
			}
		}
		else
		{
			buttons.push_back({IDMISSIONRES_QUIT, _("Quit To Main Menu"), false, nullptr});
			buttons.push_back({IDMISSIONRES_LOAD, _("Load Saved Game"), true, nullptr});
		}
		auto root = bMultiPlayer ? hudMakeGameResults(false, result, customTitle ? customTitle : "", std::move(buttons))
		                         : hudMakeCampaignResults(result, std::move(buttons));
		root->id = IDMISSIONRES_BACKFORM;
		if (!root->children().empty())
		{
			root->children().front()->id = IDMISSIONRES_FORM;
		}
		psWScreen->psForm->attach(root);
		intMode = INT_MISSIONRES;
		MissionResUp = true;
		if (result && bPlaySuccess)
		{
			audio_QueueTrack(ID_SOUND_OBJECTIVE_ACCOMPLISHED);
		}
		return true;
	}

	sFormInit.formID		= 0;
	sFormInit.id			= IDMISSIONRES_BACKFORM;
	sFormInit.style			= WFORM_PLAIN;
	sFormInit.pDisplay		= intDisplayMissionBackDrop;
	sFormInit.pUserData = new ScoreDataToScreenCache();
	sFormInit.onDelete = [](WIDGET *psWidget) {
		assert(psWidget->pUserData != nullptr);
		delete static_cast<ScoreDataToScreenCache *>(psWidget->pUserData);
		psWidget->pUserData = nullptr;
	};
	W_FORM *missionResBackForm = widgAddForm(psWScreen, &sFormInit);
	ASSERT_OR_RETURN(false, missionResBackForm != nullptr, "Failed to create IDMISSIONRES_BACKFORM");
	missionResBackForm->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(0 + D_W, 0 + D_H, 640, 480);
	}));

	// TITLE
	auto missionResTitle = std::make_shared<IntFormAnimated>();
	missionResBackForm->attach(missionResTitle);
	missionResTitle->id = IDMISSIONRES_TITLE;
	missionResTitle->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(MISSIONRES_TITLE_X, MISSIONRES_TITLE_Y, MISSIONRES_TITLE_W, MISSIONRES_TITLE_H);
	}));

	// add form
	auto missionResForm = std::make_shared<IntFormAnimated>();
	missionResBackForm->attach(missionResForm);
	missionResForm->id = IDMISSIONRES_FORM;
	missionResForm->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(MISSIONRES_X, MISSIONRES_Y, MISSIONRES_W, MISSIONRES_H);
	}));

	// for non-campaign games, add the "Summary" / "Player Stats" / "Research" tabs and the stats graph / research log view
	if (bMultiPlayer)
	{
		intAddMissionResultStats(missionResBackForm);
	}

	// description of success/fail
	W_LABINIT sLabInit;
	sLabInit.formID = IDMISSIONRES_TITLE;
	sLabInit.id = IDMISSIONRES_TXT;
	sLabInit.style = WLAB_ALIGNCENTRE;
	sLabInit.x = 0;
	sLabInit.y = 12;
	sLabInit.width = MISSIONRES_TITLE_W;
	sLabInit.height = 16;
	if (customTitle)
	{
		sLabInit.pText = WzString::fromUtf8(customTitle);
	}
	else if (result)
	{

		//don't bother adding the text if haven't played the audio
		if (bPlaySuccess)
		{
			sLabInit.pText = WzString::fromUtf8(Cheated ? _("OBJECTIVE ACHIEVED by cheating!") : _("OBJECTIVE ACHIEVED"));//"Objective Achieved";
		}

	}
	else
	{
		sLabInit.pText = WzString::fromUtf8(Cheated ? _("OBJECTIVE FAILED--and you cheated!") : _("OBJECTIVE FAILED")); //"Objective Failed;
	}
	sLabInit.FontID = font_regular;
	if (!widgAddLabel(psWScreen, &sLabInit))
	{
		return false;
	}
	// options.
	W_BUTINIT sButInit;
	sButInit.formID		= IDMISSIONRES_FORM;
	sButInit.style		= WBUT_TXTCENTRE;
	sButInit.width		= MISSION_TEXT_W;
	sButInit.height		= MISSION_TEXT_H;
	sButInit.pDisplay	= displayTextOption;
	sButInit.initPUserDataFunc = []() -> void * { return new DisplayTextOptionCache(); };
	sButInit.onDelete = [](WIDGET *psWidget) {
		assert(psWidget->pUserData != nullptr);
		delete static_cast<DisplayTextOptionCache *>(psWidget->pUserData);
		psWidget->pUserData = nullptr;
	};
	// the game can't continue without the host
	bool multiplayerHostQuit = bMultiPlayer && NetPlay.bComms && !NetPlay.isHost && !NetPlay.isHostAlive;

	//if won
	if (result || bMultiPlayer)
	{
		// Finished the mission, so display "Continue Game"
		if ((!testPlayerHasWon() || bMultiPlayer) && !multiplayerHostQuit)
		{
			sButInit.x			= MISSION_1_X;
			sButInit.y			= MISSION_1_Y;
			sButInit.id			= IDMISSIONRES_CONTINUE;
			sButInit.pText		= _("Continue Game");//"Continue Game";
			widgAddButton(psWScreen, &sButInit);
		}

		// Won the game, so display "Quit to main menu"
		if (bMultiPlayer || (testPlayerHasWon() && !bMultiPlayer))
		{
			sButInit.x			= MISSION_2_X;
			sButInit.y			= MISSION_2_Y;
			sButInit.id			= IDMISSIONRES_QUIT;
			sButInit.pText		= _("Quit To Main Menu");
			widgAddButton(psWScreen, &sButInit);
		}

		// NOTE: There used to be a "Save Game" option here, but it was long disabled because of
		// serious issues with savegames at the *END* of some missions (example: the CAM2->CAM3
		// transition) that loaded but had incorrect state. It used the now-deprecated
		// GTYPE_SAVE_START path and has been removed.
	}
	else
	{
		//load
		sButInit.id			= IDMISSIONRES_LOAD;
		sButInit.x			= MISSION_1_X;
		sButInit.y			= MISSION_1_Y;
		sButInit.pText		= _("Load Saved Game");//"Load Saved Game";
		widgAddButton(psWScreen, &sButInit);
		//quit
		sButInit.id			= IDMISSIONRES_QUIT;
		sButInit.x			= MISSION_2_X;
		sButInit.y			= MISSION_2_Y;
		sButInit.pText		= _("Quit To Main Menu");//"Quit to Main Menu";
		widgAddButton(psWScreen, &sButInit);
	}

	intMode		= INT_MISSIONRES;
	MissionResUp = true;

	/* play result audio */
	if (result == true && bPlaySuccess)
	{
		audio_QueueTrack(ID_SOUND_OBJECTIVE_ACCOMPLISHED);
	}

	return true;
}


bool intAddMissionResult(bool result, bool bPlaySuccess, bool showBackDrop, const char *customTitle)
{
	ActivityManager::instance().completedMission(result, collectEndGameStatsData(), Cheated);
	return _intAddMissionResult(result, bPlaySuccess, showBackDrop, customTitle);
}

void intRemoveMissionResultNoAnim()
{
	intDestroyMissionResultWidgets();

	cdAudio_Stop();

	MissionResUp	 	= false;
	intMode				= INT_NORMAL;

	//reset the pauses
	resetMissionPauseState();

	// add back the reticule and power bar.
	intAddReticule();

	intShowPowerBar();
	intShowGroupSelectionMenu();
}

void intSetMissionResultVisible(bool visible)
{
	if (WIDGET *results = widgGetFromID(psWScreen, IDMISSIONRES_BACKFORM))
	{
		results->show(visible);
	}
}

void intRunMissionResult()
{
	wzSetCursor(CURSOR_DEFAULT);

	if (bLoadSaveUp)
	{
		if (runLoadSave(false)) // check for file name.
		{
			if (strlen(sRequestResult))
			{
				debug(LOG_SAVE, "Returned %s", sRequestResult);

				if (!bRequestLoad)
				{
					// NOTE: this mission-results save path is currently unreachable (FUTURE TODO: remove)
					// (the "Save Game" button is no longer added)
					// GTYPE_SAVE_START is deprecated, so use MIDMISSION
					// At the next safe point (see gamestate_capture.h)
					std::string path = sRequestResult;
					requestGameStateCapture([path]() {
						char msg[256] = {'\0'};
						saveGame(path.c_str(), GTYPE_SAVE_MIDMISSION);
						sstrcpy(msg, _("GAME SAVED :"));
						sstrcat(msg, savegameWithoutExtension(path.c_str()));
						addConsoleMessage(msg, LEFT_JUSTIFY, NOTIFY_MESSAGE);
					});
				}
			}
		}
	}
}

static void missionContineButtonPressed()
{
	if (nextMissionType == LEVEL_TYPE::LDS_CAMSTART
	    || nextMissionType == LEVEL_TYPE::LDS_BETWEEN
	    || nextMissionType == LEVEL_TYPE::LDS_EXPAND
	    || nextMissionType == LEVEL_TYPE::LDS_EXPAND_LIMBO)
	{
		launchMission();
	}
	widgDelete(psWScreen, IDMISSIONRES_FORM);	//close option box.

	if (bMultiPlayer)
	{
		intRemoveMissionResultNoAnim();
	}
}

void intProcessMissionResult(UDWORD id)
{
	switch (id)
	{
	case IDMISSIONRES_LOAD:
		inGameLibraryShow(LibraryMode::Load, InGameLibraryFrom::MissionResults);
		break;
	case IDMISSIONRES_SAVE:
		inGameLibraryShow(LibraryMode::Save, InGameLibraryFrom::MissionResults);
		if (widgGetFromID(psWScreen, IDMISSIONRES_QUIT) == nullptr)
		{
			//Add Quit Button now save has been pressed
			W_BUTINIT sButInit;
			sButInit.formID		= IDMISSIONRES_FORM;
			sButInit.style		= WBUT_TXTCENTRE;
			sButInit.width		= MISSION_TEXT_W;
			sButInit.height		= MISSION_TEXT_H;
			sButInit.pDisplay	= displayTextOption;
			sButInit.pUserData = new DisplayTextOptionCache();
			sButInit.onDelete = [](WIDGET *psWidget) {
				assert(psWidget->pUserData != nullptr);
				delete static_cast<DisplayTextOptionCache *>(psWidget->pUserData);
				psWidget->pUserData = nullptr;
			};
			sButInit.id			= IDMISSIONRES_QUIT;
			sButInit.x			= MISSION_3_X;
			sButInit.y			= MISSION_3_Y;
			sButInit.pText		= _("Quit To Main Menu");
			widgAddButton(psWScreen, &sButInit);
		}
		break;
	case IDMISSIONRES_QUIT:
		// catered for by hci.c.
		break;
	case IDMISSIONRES_CONTINUE:
		if (bLoadSaveUp)
		{
			closeLoadSave();				// close save interface if it's up.
		}
		missionContineButtonPressed();
		break;

	default:
		break;
	}
}

// end of interface stuff.
// ////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////

/*builds a droid back at the home base whilst on a mission - stored in a list made
available to the transporter interface*/
DROID *buildMissionDroid(DROID_TEMPLATE *psTempl, UDWORD x, UDWORD y, UDWORD player)
{
	DROID		*psNewDroid;

	// XXX: gameWorld.map - should be mission.gameWorld.map really (but keeping it for now to ensure it works exactly as before)
	psNewDroid = buildDroid(gameWorld, psTempl, world_coord(x), world_coord(y), player, true, nullptr);
	if (!psNewDroid)
	{
		return nullptr;
	}
	addDroid(psNewDroid, mission.gameWorld.objects.droids);
	//set its x/y to impossible values so can detect when return from mission
	psNewDroid->pos.x = INVALID_XY;
	psNewDroid->pos.y = INVALID_XY;

	//set all the droids to selected from when return
	psNewDroid->selected = isSelectable(psNewDroid);

	// Set died parameter correctly
	psNewDroid->died = NOT_CURRENT_LIST;

	return psNewDroid;
}

//this causes the new mission data to be loaded up - only if startMission has been called
void launchMission()
{
	//if (mission.type == MISSION_NONE)
	if (mission.type == LEVEL_TYPE::LDS_NONE)
	{
		// tell the loop that a new level has to be loaded up
		loopMissionState = LMS_NEWLEVEL;
	}
	else
	{
		debug(LOG_SAVE, "Start Mission has not been called");
	}
}


//sets up the game to start a new mission
bool setUpMission(LEVEL_TYPE type)
{
	// Close the interface
	intResetScreen(true);

	/* The last mission must have been successful otherwise endgame would have been called */
	endMission();

	//release the level data for the previous mission
	if (!levReleaseMissionData())
	{
		return false;
	}

	if (type == LEVEL_TYPE::LDS_CAMSTART)
	{
		// Another one of those lovely hacks!!
		bool    bPlaySuccess = true;

		// We don't want the 'mission accomplished' audio/text message at end of cam1
		if (getCampaignNumber() == 2)
		{
			bPlaySuccess = false;
		}
		// --gamestate-test-continue-levels: go on as the continue button does,
		// with game updates paused as the result screen pauses them until stageThreeInitialise
		// (no frame may draw the world before the next level starts).
		// Game time isn't paused, as only the result screen's removal would start it again.
		if (gamestate::harness::continueLevels())
		{
			clearCampaignName();
			setGameUpdatePause(true);
			launchMission();
			return true;
		}
		// Give the option of save/continue
		if (!intAddMissionResult(true, bPlaySuccess, true))
		{
			return false;
		}
		clearCampaignName();
		loopMissionState = LMS_SAVECONTINUE;
	}
	else if (type == LEVEL_TYPE::LDS_MKEEP
	         || type == LEVEL_TYPE::LDS_MCLEAR
	         || type == LEVEL_TYPE::LDS_MKEEP_LIMBO)
	{
		launchMission();
	}
	else
	{
		if (!getWidgetsStatus())
		{
			setWidgetsStatus(true);
			intResetScreen(false);
		}

		// --gamestate-test-continue-levels: go on as the continue button does,
		// with game updates paused as the result screen pauses them until stageThreeInitialise
		// (no frame may draw the world before the next level starts).
		// Game time isn't paused, as only the result screen's removal would start it again.
		if (gamestate::harness::continueLevels())
		{
			setGameUpdatePause(true);
			launchMission();
			return true;
		}
		// Give the option of save / continue
		if (!intAddMissionResult(true, true, true))
		{
			return false;
		}
		loopMissionState = LMS_SAVECONTINUE;
	}

	return true;
}

//save the power settings before loading in the new map data
void saveMissionPower()
{
	UDWORD	inc;

	for (inc = 0; inc < MAX_PLAYERS; inc++)
	{
		mission.asCurrentPower[inc] = getPower(inc);
	}
}

//add the power from the home base to the current power levels for the mission map
void adjustMissionPower()
{
	UDWORD	inc;

	for (inc = 0; inc < MAX_PLAYERS; inc++)
	{
		addPower(inc, mission.asCurrentPower[inc]);
	}
}

/*sets the appropriate pause states for when the interface is up but the
game needs to be paused*/
void setMissionPauseState()
{
	if (!bMultiPlayer)
	{
		gameTimeStop();
		setGameUpdatePause(true);
		setAudioPause(true);
		setScriptPause(true);
		setConsolePause(true);
	}
}

/*resets the pause states */
void resetMissionPauseState()
{
	if (!bMultiPlayer)
	{
		setGameUpdatePause(false);
		setAudioPause(false);
		setScriptPause(false);
		setConsolePause(false);
		gameTimeStart();
	}
}

//gets the coords for a no go area
LANDING_ZONE *getLandingZone(SDWORD i)
{
	ASSERT((i >= 0) && (i < MAX_NOGO_AREAS), "getLandingZone out of range.");
	return &sLandingZone[i];
}

//Initialises all the nogo areas to 0
void initNoGoAreas()
{
	for (unsigned int i = 0; i < MAX_NOGO_AREAS; ++i)
	{
		sLandingZone[i].x1 = sLandingZone[i].y1 = sLandingZone[i].x2 = sLandingZone[i].y2 = 0;
	}
}

//sets the coords for a no go area
void setNoGoArea(UBYTE x1, UBYTE y1, UBYTE x2, UBYTE y2, UBYTE area)
{
	// make sure that x2 > x1 and y2 > y1
	if (x2 < x1)
	{
		std::swap(x1, x2);
	}
	if (y2 < y1)
	{
		std::swap(y1, y2);
	}

	sLandingZone[area].x1 = x1;
	sLandingZone[area].x2 = x2;
	sLandingZone[area].y1 = y1;
	sLandingZone[area].y2 = y2;

	if (area == 0 && x1 && y1)
	{
		addLandingLights(getLandingX(area) + 64, getLandingY(area) + 64);
	}
}

static inline void addLandingLight(int x, int y, LAND_LIGHT_SPEC spec, bool lit)
{
	// The height the landing lights should be above the ground
	static const unsigned int AboveGround = 16;
	Vector3i pos;

	if (x < 0 || y < 0)
	{
		return;
	}

	pos.x = x;
	pos.z = y;
	pos.y = map_Height(gameWorld.map, x, y) + AboveGround;

	effectSetLandLightSpec(spec);

	addEffect(&pos, EFFECT_EXPLOSION, EXPLOSION_TYPE_LAND_LIGHT, false, nullptr, lit);
}

static void addLandingLights(UDWORD x, UDWORD y)
{
	addLandingLight(x, y, LL_MIDDLE, true);                 // middle

	addLandingLight(x + 128, y + 128, LL_OUTER, true);     // outer
	addLandingLight(x + 128, y - 128, LL_OUTER, true);
	addLandingLight(x - 128, y + 128, LL_OUTER, true);
	addLandingLight(x - 128, y - 128, LL_OUTER, true);

	addLandingLight(x + 64, y + 64, LL_INNER, true);       // inner
	addLandingLight(x + 64, y - 64, LL_INNER, true);
	addLandingLight(x - 64, y + 64, LL_INNER, true);
	addLandingLight(x - 64, y - 64, LL_INNER, true);
}

/*	checks the x,y passed in are not within the boundary of any Landing Zone
	x and y in tile coords*/
bool withinLandingZone(const WorldMapState& mapState, UDWORD x, UDWORD y)
{
	UDWORD		inc;

	ASSERT(x < mapState.width, "withinLandingZone: x coord bigger than mapWidth");
	ASSERT(y < mapState.height, "withinLandingZone: y coord bigger than mapHeight");


	for (inc = 0; inc < MAX_NOGO_AREAS; inc++)
	{
		if ((x >= (UDWORD)sLandingZone[inc].x1 && x <= (UDWORD)sLandingZone[inc].x2) &&
		    (y >= (UDWORD)sLandingZone[inc].y1 && y <= (UDWORD)sLandingZone[inc].y2))
		{
			return true;
		}
	}
	return false;
}

//returns the x coord for where the Transporter can land (for player 0)
UWORD getLandingX(SDWORD iPlayer)
{
	ASSERT_OR_RETURN(0, iPlayer < MAX_NOGO_AREAS, "getLandingX: player %d out of range", iPlayer);
	return (UWORD)world_coord((sLandingZone[iPlayer].x1 + (sLandingZone[iPlayer].x2 -
	                           sLandingZone[iPlayer].x1) / 2));
}

//returns the y coord for where the Transporter can land
UWORD getLandingY(SDWORD iPlayer)
{
	ASSERT_OR_RETURN(0, iPlayer < MAX_NOGO_AREAS, "getLandingY: player %d out of range", iPlayer);
	return (UWORD)world_coord((sLandingZone[iPlayer].y1 + (sLandingZone[iPlayer].y2 -
	                           sLandingZone[iPlayer].y1) / 2));
}

//returns the x coord for where the Transporter can land back at home base
UDWORD getHomeLandingX()
{
	return map_coord(mission.homeLZ_X);
}

//returns the y coord for where the Transporter can land back at home base
UDWORD getHomeLandingY()
{
	return map_coord(mission.homeLZ_Y);
}

void missionSetTransporterEntry(SDWORD iPlayer, SDWORD iEntryTileX, SDWORD iEntryTileY)
{
	ASSERT_OR_RETURN(, iPlayer < MAX_PLAYERS, "missionSetTransporterEntry: player %i too high", iPlayer);

	if ((iEntryTileX > gameWorld.map.scroll.minX) && (iEntryTileX < gameWorld.map.scroll.maxX))
	{
		mission.iTranspEntryTileX[iPlayer] = (UWORD) iEntryTileX;
	}
	else
	{
		debug(LOG_SAVE, "entry point x %i outside scroll limits %i->%i", iEntryTileX, gameWorld.map.scroll.minX, gameWorld.map.scroll.maxX);
		mission.iTranspEntryTileX[iPlayer] = (UWORD)(gameWorld.map.scroll.minX + EDGE_SIZE);
	}

	if ((iEntryTileY > gameWorld.map.scroll.minY) && (iEntryTileY < gameWorld.map.scroll.maxY))
	{
		mission.iTranspEntryTileY[iPlayer] = (UWORD) iEntryTileY;
	}
	else
	{
		debug(LOG_SAVE, "entry point y %i outside scroll limits %i->%i", iEntryTileY, gameWorld.map.scroll.minY, gameWorld.map.scroll.maxY);
		mission.iTranspEntryTileY[iPlayer] = (UWORD)(gameWorld.map.scroll.minY + EDGE_SIZE);
	}
}

void missionSetTransporterExit(SDWORD iPlayer, SDWORD iExitTileX, SDWORD iExitTileY)
{
	ASSERT_OR_RETURN(, iPlayer < MAX_PLAYERS, "missionSetTransporterExit: player %i too high", iPlayer);

	if ((iExitTileX > gameWorld.map.scroll.minX) && (iExitTileX < gameWorld.map.scroll.maxX))
	{
		mission.iTranspExitTileX[iPlayer] = (UWORD) iExitTileX;
	}
	else
	{
		debug(LOG_SAVE, "entry point x %i outside scroll limits %i->%i", iExitTileX, gameWorld.map.scroll.minX, gameWorld.map.scroll.maxX);
		mission.iTranspExitTileX[iPlayer] = (UWORD)(gameWorld.map.scroll.minX + EDGE_SIZE);
	}

	if ((iExitTileY > gameWorld.map.scroll.minY) && (iExitTileY < gameWorld.map.scroll.maxY))
	{
		mission.iTranspExitTileY[iPlayer] = (UWORD) iExitTileY;
	}
	else
	{
		debug(LOG_SAVE, "entry point y %i outside scroll limits %i->%i", iExitTileY, gameWorld.map.scroll.minY, gameWorld.map.scroll.maxY);
		mission.iTranspExitTileY[iPlayer] = (UWORD)(gameWorld.map.scroll.minY + EDGE_SIZE);
	}
}

void missionGetTransporterEntry(SDWORD iPlayer, UWORD *iX, UWORD *iY)
{
	ASSERT_OR_RETURN(, iPlayer < MAX_PLAYERS, "missionGetTransporterEntry: player %i too high", iPlayer);

	*iX = (UWORD) world_coord(mission.iTranspEntryTileX[iPlayer]);
	*iY = (UWORD) world_coord(mission.iTranspEntryTileY[iPlayer]);
}

void missionGetTransporterExit(SDWORD iPlayer, UDWORD *iX, UDWORD *iY)
{
	ASSERT_OR_RETURN(, iPlayer < MAX_PLAYERS, "missionGetTransporterExit: player %i too high", iPlayer);

	*iX = world_coord(mission.iTranspExitTileX[iPlayer]);
	*iY = world_coord(mission.iTranspExitTileY[iPlayer]);
}

/*update routine for mission details */
void missionTimerUpdate()
{
	//Want a mission timer on all types of missions now - AB 26/01/99
	//only a countdown timer can expire (a paused timer holds mission.time but never runs out)
	if (mission.timerMode == TIMER_COUNTDOWN)
	{
		//check if time is up
		if ((SDWORD)(gameTime - mission.startTime) > mission.time)
		{
			// freeze the expired timer at zero so the timeout only triggers once and getMissionTime() cannot go negative
			// scripts can still set a new timer from the event handler
			mission.timerMode = TIMER_PAUSE;
			mission.time = 0;
			mission.startTime = gameTime;
			// the script can call the end game cos have failed!
			executeFnAndProcessScriptQueuedRemovals([]() { triggerEvent(TRIGGER_MISSION_TIMEOUT); });
		}
	}
}


// Remove any objects left ie walls,structures and droids that are not the selected player.
//
void missionDestroyObjects()
{
	UBYTE Player;

	debug(LOG_SAVE, "called");
	proj_ReleaseExpectedDamage();
	proj_FreeAllProjectiles();
	for (Player = 0; Player < MAX_PLAYERS; Player++)
	{
		if (Player != selectedPlayer)
		{
			// AI player, clear out old data

			mutating_list_iterate(gameWorld.objects.droids[Player], [](DROID* d)
			{
				removeDroidBase(d, gameWorld.objects);
				return IterationResult::CONTINUE_ITERATION;
			});

			//clear out the mission lists as well to make sure no Transporters exist
			gameWorld.objects.droids[Player] = std::move(mission.gameWorld.objects.droids[Player]);

			mutating_list_iterate(gameWorld.objects.droids[Player], [](DROID* psDroid)
			{
				//make sure its died flag is not set since we've swapped the apsDroidList pointers over
				psDroid->died = false;
				removeDroidBase(psDroid, gameWorld.objects);
				return IterationResult::CONTINUE_ITERATION;
			});
			mission.gameWorld.objects.droids[Player].clear();

			mutating_list_iterate(gameWorld.objects.structures[Player], [](STRUCTURE* s)
			{
				removeStruct(s, true, gameWorld);
				return IterationResult::CONTINUE_ITERATION;
			});
		}
	}

	// human player, check that we do not reference the cleared out data
	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);
	Player = selectedPlayer;

	auto isDead = [](const BASE_OBJECT *psObj) { return psObj->died != 0; };
	for (DROID* psDroid : gameWorld.objects.droids[Player])
	{
		clearDroidTargetsIf(psDroid, isDead);
	}

	for (STRUCTURE* psStruct : gameWorld.objects.structures[Player])
	{
		clearStructureTargetsIf(psStruct, isDead);
	}

	// The objects removed above are freed below with no tick in between,
	// so no droid update clears its references to them.
	// NOTE: only what is being freed is cleared, not a droid that merely left the current list.
	auto isBeingFreed = [](const BASE_OBJECT *psObj) { return ::isDead(psObj); };
	auto clearReferencesToFreed = [&isBeingFreed](DROID *psDroid) {
		clearDroidTargetsIf(psDroid, isBeingFreed);
		clearDroidOrderListTargetsIf(psDroid, isBeingFreed);
	};
	for (const PerPlayerDroidLists *droidLists : {&gameWorld.objects.droids, &mission.gameWorld.objects.droids, &apsLimboDroids})
	{
		for (const DroidList &droids : *droidLists)
		{
			forEachDroidAndCargo(droids, clearReferencesToFreed);
		}
	}

	if (!psDestroyedObj.empty())
	{
		debug(LOG_INFO, "%zu destroyed objects", psDestroyedObj.size());
	}
	// The level is ending: free every object pending destruction.
	// (objmemUpdate() would miss those removed by a GAME_DEBUG_REMOVE_* message after the last tick,
	// which die at gameTime + 1.)
	objmemFreeAllDestroyed();
}

void processPreviousCampDroids()
{
	ASSERT(selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " exceeds MAX_PLAYERS", selectedPlayer);

	// See if any are left
	if (!mission.gameWorld.objects.droids[selectedPlayer].empty())
	{
		mutating_list_iterate(mission.gameWorld.objects.droids[selectedPlayer], [](DROID* psDroid)
		{
			// We want to kill off all droids now! - AB 27/01/99
			// KILL OFF TRANSPORTER
			if (droidRemove(psDroid, mission.gameWorld.objects.droids))
			{
				addDroid(psDroid, gameWorld.objects.droids);
				vanishDroid(psDroid, gameWorld.objects);
			}
			return IterationResult::CONTINUE_ITERATION;
		});
	}
}

//access functions for droidsToSafety flag - so we don't have to end the mission when a Transporter fly's off world
void setDroidsToSafetyFlag(bool set)
{
	bDroidsToSafety = set;
}

bool getDroidsToSafetyFlag()
{
	return bDroidsToSafety;
}


//access functions for bPlayCountDown flag - true = play coded mission count down
void setPlayCountDown(UBYTE set)
{
	bPlayCountDown = set;
}

bool getPlayCountDown()
{
	return bPlayCountDown;
}


//checks to see if the player has any droids (except Transporters left)
bool missionDroidsRemaining(UDWORD player)
{
	ASSERT_OR_RETURN(false, player < MAX_PLAYERS, "invalid player: %" PRIu32 "", player);
	for (const DROID *psDroid : gameWorld.objects.droids[player])
	{
		if (!psDroid->isTransporter())
		{
			return true;
		}
	}
	return false;
}

/*called when a Transporter gets to the edge of the world and the droids are
being flown to safety. The droids inside the Transporter are placed into the
mission list for later use*/
void moveDroidsToSafety(DROID *psTransporter)
{
	ASSERT_OR_RETURN(, psTransporter->isTransporter(), "unit not a Transporter");

	if (psTransporter->psGroup != nullptr)
	{
		//move droids out of Transporter into mission list
		mutating_list_iterate(psTransporter->psGroup->psList, [psTransporter](DROID* psDroid)
		{
			if (psDroid == psTransporter)
			{
				return IterationResult::BREAK_ITERATION;
			}
			psTransporter->psGroup->remove(psDroid);
			//cam change add droid
			psDroid->pos.x = INVALID_XY;
			psDroid->pos.y = INVALID_XY;
			addDroid(psDroid, mission.gameWorld.objects.droids);

			return IterationResult::CONTINUE_ITERATION;
		});
	}

	//move the transporter into the mission list also
	if (droidRemove(psTransporter, gameWorld.objects.droids))
	{
		addDroid(psTransporter, mission.gameWorld.objects.droids);
	}
}

void clearMissionWidgets()
{
	//remove any widgets that are up due to the missions
	if (missionTimerActive())
	{
		intRemoveMissionTimer();
	}

	if (mission.ETA >= 0)
	{
		intRemoveTransporterTimer();
	}

	intRemoveTransporterLaunch();
}

/**
 * Try to find a transporter among the player's droids, or in the mission list (transporter waiting to come back).
 */
static DROID *find_transporter()
{
	if (selectedPlayer >= MAX_PLAYERS)
	{
		return nullptr;
	}

	for (DROID* droid : gameWorld.objects.droids[selectedPlayer])
	{
		if (droid->isTransporter())
		{
			return droid;
		}
	}
	for (DROID* droid : mission.gameWorld.objects.droids[selectedPlayer])
	{
		if (droid->isTransporter())
		{
			return droid;
		}
	}

	return nullptr;
}

void resetMissionWidgets()
{
	if (mission.type == LEVEL_TYPE::LDS_NONE)
	{
		return;
	}

	//add back any widgets that should be up due to the missions
	if (missionTimerActive())
	{
		intAddMissionTimer();
		//make sure its not flashing when added
		stopMissionButtonFlash(IDTIMER_FORM);
	}

	DROID* transporter = find_transporter();

	// Check if not a reinforcement type mission and we have an transporter
	if (!missionForReInforcements() && transporter != nullptr && !transporterFlying(transporter))
	{
		// Show launch button if the transporter has not already been launched
		intAddTransporterLaunch(transporter);
	}
	else if (mission.ETA >= 0)
	{
		addTransporterTimerInterface();
	}

}

/*deals with any selectedPlayer's transporters that are flying in when the
mission ends. bOffWorld is true if the Mission is currently offWorld*/
void emptyTransporters(bool bOffWorld)
{
	ASSERT_OR_RETURN(, selectedPlayer < MAX_PLAYERS, "selectedPlayer %" PRIu32 " >= MAX_PLAYERS", selectedPlayer);

	//see if there are any Transporters in the world
	mutating_list_iterate(gameWorld.objects.droids[selectedPlayer], [bOffWorld](DROID* psTransporter)
	{
		if (psTransporter->isTransporter())
		{
			//if flying in, empty the contents
			if (orderState(psTransporter, DORDER_TRANSPORTIN))
			{
				/* if we're offWorld, all we need to do is put the droids into the apsDroidList
				and processMission() will assign them a location etc */
				if (bOffWorld)
				{
					mutating_list_iterate(psTransporter->psGroup->psList, [psTransporter](DROID* psDroid)
					{
						if (psDroid == psTransporter)
						{
							return IterationResult::BREAK_ITERATION;
						}
						//take it out of the Transporter group
						psTransporter->psGroup->remove(psDroid);
						//add it back into current droid lists
						addDroid(psDroid, gameWorld.objects.droids);

						return IterationResult::CONTINUE_ITERATION;
					});
				}
				/* we're not offWorld so add to mission.apsDroidList to be
				processed by the endMission function */
				else
				{
					mutating_list_iterate(psTransporter->psGroup->psList, [psTransporter](DROID* psDroid)
					{
						if (psDroid == psTransporter)
						{
							return IterationResult::BREAK_ITERATION;
						}
						//take it out of the Transporter group
						psTransporter->psGroup->remove(psDroid);
						//add it back into current droid lists
						addDroid(psDroid, mission.gameWorld.objects.droids);

						return IterationResult::CONTINUE_ITERATION;
					});
				}
				//now kill off the Transporter
				vanishDroid(psTransporter, gameWorld.objects);
			}
			else if (!bOffWorld && orderState(psTransporter, DORDER_TRANSPORTRETURN))
			{
				//also destroy transporters in the process of flying back and we're not offWorld
				vanishDroid(psTransporter, gameWorld.objects);
			}
		}
		return IterationResult::CONTINUE_ITERATION;
	});

	//deal with any transporters that are waiting to come over
	mutating_list_iterate(mission.gameWorld.objects.droids[selectedPlayer], [](DROID* psTransporter)
	{
		if (psTransporter->isTransporter())
		{
			//for each droid within the transporter...
			mutating_list_iterate(psTransporter->psGroup->psList, [psTransporter](DROID* psDroid)
			{
				if (psDroid == psTransporter)
				{
					return IterationResult::BREAK_ITERATION;
				}
				//take it out of the Transporter group
				psTransporter->psGroup->remove(psDroid);
				//add it back into mission droid lists
				addDroid(psDroid, mission.gameWorld.objects.droids);

				return IterationResult::CONTINUE_ITERATION;
			});
		}
		//don't need to destroy the transporter here - it is dealt with by the endMission process
		return IterationResult::CONTINUE_ITERATION;
	});
}

// the 'time toggle' cheat:
// freeze a running countdown by converting it into a paused timer holding the remaining time, and convert back to resume it
bool toggleMissionTimerPause()
{
	if (mission.timerMode != TIMER_COUNTDOWN && mission.timerMode != TIMER_PAUSE)
	{
		return false;	// only a countdown timer can be paused and resumed
	}
	if (mission.timerMode == TIMER_PAUSE && mission.time <= 0)
	{
		// an expired timer freezes at TIMER_PAUSE/time 0, and a countdown paused at exactly 0 would expire the instant it resumed
		// refuse either so we never fire TRIGGER_MISSION_TIMEOUT a second time
		return false;
	}
	if (mission.timerMode == TIMER_COUNTDOWN)
	{
		mission.time = missionTimeRemaining();
		mission.timerMode = TIMER_PAUSE;
	}
	else
	{
		mission.timerMode = TIMER_COUNTDOWN;
	}
	mission.startTime = gameTime;
	return true;
}
