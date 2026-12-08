/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
 * @file ingameop.c
 * Ingame options screen.
 * Pumpkin Studios. 98
 */

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/widget/widget.h"
#include "lib/netplay/netplay.h"
#include "lib/sound/audio.h"					// for sound.
#include "lib/sound/mixer.h"

#include "display3d.h"
#include "hci.h"			// for wFont def.& intmode.
#include "loop.h"
#include "lib/framework/cursors.h"
#include "frontend.h"		// for textdisplay function
#include "loadsave.h"		// for textdisplay function
#include "console.h"		// to add console message
#include "keybind.h"
#include "multiplay.h"
#include "musicmanager.h"
#include "ingameop.h"
#include "mission.h"
#include "notifications.h"
#include "wrappers.h"
#include "warzoneconfig.h"
#include "qtscript.h"		// for bInTutorial
#include "radar.h"
#include "seqdisp.h"
#include "campaigninfo.h"
#include "challenge.h"
#include "hci/groups.h"
#include "screens/netpregamescreen.h"
#include "screens/guidescreen.h"
#include "screens/ingameopscreen.h"
#include "screens/spectatorgameoverscreen.h"
#include "titleui/ingamemenu.h"
#include "titleui/library/ingamelibrary.h"
#include "titleui/library/savepreview.h"
#include "titleui/options/optionsforms.h"

bool hostQuitConfirmation = true;

bool	InGameOpUp		= false;
static bool inGameHostQuitHandled = false;
static bool menuPausedGame = false; // whether opening the menu paused the game

// ////////////////////////////////////////////////////////////////////////////
// functions

// ////////////////////////////////////////////////////////////////////////////

// ////////////////////////////////////////////////////////////////////////////

static bool startIGOptionsMenu();

/// What the Esc menu shows and does, for the game being played
static InGameMenuSpec inGameMenuSpec()
{
	const bool realMultiplayer = bMultiPlayer && NetPlay.bComms;
	InGameMenuSpec spec;
	if (NETisReplay())
	{
		spec.eyebrow = WzString::fromUtf8(_("Replay"));
	}
	else if (realMultiplayer)
	{
		spec.eyebrow = WzString::fromUtf8(_("Multiplayer"));
	}
	else if (challengeActive)
	{
		spec.eyebrow = WzString::fromUtf8(_("Challenge"));
	}
	else if (bMultiPlayer)
	{
		spec.eyebrow = WzString::fromUtf8(_("Skirmish"));
	}
	else
	{
		spec.eyebrow = WzString::fromUtf8(bInTutorial ? _("Tutorial") : _("Campaign"));
	}
	// (a networked game goes on behind the menu)
	spec.title = WzString::fromUtf8(gamePaused() ? _("Paused") : _("Game menu"));
	spec.guide = hasGameGuideTopics();
	spec.save = canSaveCurrentGame();
	spec.load = canLoadDuringCurrentGame();
	spec.hostQuit = NetPlay.isHost && realMultiplayer;
	if (spec.hostQuit)
	{
		if (hostQuitConfirmation)
		{
			spec.quitTitle = WzString::fromUtf8(_("End the game for everyone?"));
			spec.quitMessage = WzString::fromUtf8(_("You're the host. If you quit, the game ends for everyone!"));
		}
	}
	else
	{
		spec.quitTitle = WzString::fromUtf8(_("Quit to the main menu?"));
		if (NETisReplay())
		{
			spec.quitMessage = WzString::fromUtf8(_("The replay stops."));
		}
		else if (realMultiplayer)
		{
			spec.quitMessage = WzString::fromUtf8(_("You leave the game."));
		}
		else
		{
			spec.quitMessage = WzString::fromUtf8(_("Any unsaved progress will be lost."));
		}
	}
	spec.onResume = []() { intCloseInGameOptions(true); };
	spec.onGuide = []() {
		intCloseInGameOptions(false);
		showGuideScreen([]() {
			if (psWScreen != nullptr)
			{
				resetMissionWidgets();
			}
		}, true);
	};
	spec.onSave = []() {
		intCloseInGameOptions(false);
		inGameLibraryShow(LibraryMode::Save, InGameLibraryFrom::EscMenu);
	};
	spec.onLoad = []() {
		intCloseInGameOptions(false);
		inGameLibraryShow(LibraryMode::Load, InGameLibraryFrom::EscMenu);
	};
	spec.onOptions = []() {
		intCloseInGameOptions(false);
		startIGOptionsMenu();
	};
	spec.onQuit = []() { intRequestQuitToMainMenu(); };
	return spec;
}

static bool _intAddInGameOptions()
{
	audio_StopAll();

	//clear out any mission widgets - timers etc that may be on the screen
	clearMissionWidgets();

	setWidgetsStatus(true);

	//if already open, then close!
	if (inGameMenuShown())
	{
		intCloseInGameOptions(true);
		return true;
	}
	// (Load game and Save game go back to the menu themselves)
	if (inGameLibraryShown())
	{
		return true;
	}

	setReticulesEnabled(false);

	// hide the spectator game over screen (if it's up) while the menu is open, so it doesn't block the menu
	setSpectatorGameOverScreenVisible(false);
	// and the results (the Modern skin's, which stay under the menu)
	intSetMissionResultVisible(false);

	// Pause the game.
	menuPausedGame = !gamePaused();
	if (!gamePaused())
	{
		kf_TogglePauseMode();
	}

	const InGameMenuSpec spec = inGameMenuSpec();
	if (spec.save)
	{
		// (from the frame drawn now: the menu shows from the next one)
		savePreviewCaptureGame();
	}
	inGameMenuShow(spec);

	intMode		= INT_INGAMEOP;			// change interface mode.
	InGameOpUp	= true;					// inform interface.

	wzSetCursor(CURSOR_DEFAULT);

	return true;
}

bool intAddInGameOptions()
{
	return _intAddInGameOptions();
}

//
// Quick hack to throw up a ingame 'popup' for when the host drops connection.
//
void resetInGameHostQuit()
{
	inGameHostQuitHandled = false;
}

void handleInGameHostQuit()
{
	if (inGameHostQuitHandled)
	{
		return;
	}
	inGameHostQuitHandled = true;

	WZ_Notification notification;
	notification.duration = GAME_TICKS_PER_SEC * 10;
	notification.contentTitle = _("Host has quit the game!");
	notification.contentText = _("The game can't continue without the host.");
	notification.tag = "hostQuitInGame";
	addNotification(notification, WZ_Notification_Trigger::Immediate());

	addConsoleMessage(_("Host has quit the game!"), DEFAULT_JUSTIFY, SYSTEM_MESSAGE, false, MAX_CONSOLE_MESSAGE_DURATION);

	if (!ingame.endTime.has_value())
	{
		ingame.endTime = std::chrono::steady_clock::now();
	}

	shutdownGameStartScreen();

	if (MissionResUp || intMode == INT_MISSIONRES)
	{
		// after-game results are already being displayed
		intMissionResultsUpdateButtons();
		return;
	}

	if (NetPlay.players[selectedPlayer].isSpectator)
	{
		// Special message for spectators to inform them that the game is fully over
		addConsoleMessage(_("GAME OVER"), CENTRE_JUSTIFY, SYSTEM_MESSAGE, false, MAX_CONSOLE_MESSAGE_DURATION);
		addConsoleMessage(_("The battle is over - you can leave the room."), CENTRE_JUSTIFY, SYSTEM_MESSAGE, false, MAX_CONSOLE_MESSAGE_DURATION);
		return;
	}

	audio_StopAll();

	//clear out any mission widgets - timers etc that may be on the screen
	clearMissionWidgets();

	// Display the after-game results, without recording a win/loss for an aborted game
	intAddMissionResult(testPlayerHasWon(), false, false, _("Host has quit the game!"));
}

// ////////////////////////////////////////////////////////////////////////////

static void ProcessOptionFinished()
{
	// (back to the results, if they stayed under the menu)
	intMode		= MissionResUp ? INT_MISSIONRES : INT_NORMAL;

	// (a campaign mission's results keep their own pause)
	if (gamePaused() && (!MissionResUp || menuPausedGame))
	{
		kf_TogglePauseMode();
	}

	setReticulesEnabled(true);

	// re-show the spectator game over screen (if it's up), and the results
	setSpectatorGameOverScreenVisible(true);
	intSetMissionResultVisible(true);
}

void intCloseInGameOptionsNoAnim()
{
	inGameMenuClose();
	InGameOpUp = false;

	ProcessOptionFinished();
	resetMissionWidgets();
}

// ////////////////////////////////////////////////////////////////////////////
bool intCloseInGameOptions(bool bResetMissionWidgets)
{
	if (inGameMenuShown())
	{
		inGameMenuClose();
		InGameOpUp = false;
	}

	ProcessOptionFinished();

	//don't add the widgets if the load/save screen is put up or exiting to front end
	if (bResetMissionWidgets)
	{
		//put any widgets back on for the missions
		resetMissionWidgets();
	}

	// the setting for group menu display may have been modified
	intShowGroupSelectionMenu();
	return true;
}

void intReopenMenuWithoutUnPausing()
{
	inGameMenuClose();
	intAddInGameOptions();
}

static bool startIGOptionsMenu()
{
	showInGameOptionsScreen(psWScreen, createOptionsBrowser(true), _("Options"), []() {
		// the setting for group menu display may have been modified
		intShowGroupSelectionMenu();

		// put back the mission widgets
		resetMissionWidgets();
	});
	return true;
}
