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

#include "ingamelibrary.h"
#include "savepreview.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/form.h"

#include "../menu/menuframe.h"
#include "../../challenge.h"
#include "../../console.h"
#include "../../hci.h"
#include "../../ingameop.h"
#include "../../keybind.h"
#include "../../loop.h"
#include "../../mission.h"
#include "../../multiplay.h"

/// Clicks this soon after it opens are ignored (the click that opened it, ex. on the Esc menu, can land on it)
static constexpr uint32_t OPEN_GUARD_MS = 250;

static std::shared_ptr<W_SCREEN> libraryScreen;
static std::weak_ptr<MenuScreenFrame> libraryFrame;
static InGameLibraryFrom openedFrom = InGameLibraryFrom::EscMenu;
static uint32_t openedAt = 0;
static bool stoppedGameTime = false;
static bool setPauseStates = false;

/// Pauses the game, as the Esc menu does but without its messages. The world goes on being drawn (the game update
/// isn't paused)
static void pauseIfNeeded()
{
	if (runningMultiplayer() || gameTimeIsStopped())
	{
		return;
	}
	gameTimeStop();
	stoppedGameTime = true;
	if (!gamePaused())
	{
		setGamePauseStatus(true);
		setConsolePause(true);
		setScriptPause(true);
		setAudioPause(true);
		setScrollPause(true);
		setPauseStates = true;
		wzReleaseMouse();
	}
}

static void unpauseIfNeeded()
{
	if (stoppedGameTime)
	{
		stoppedGameTime = false;
		if (!runningMultiplayer() && gameTimeIsStopped())
		{
			clearActiveConsole();
			gameTimeStart();
			resetMissionWidgets();
		}
	}
	if (setPauseStates)
	{
		setPauseStates = false;
		setGamePauseStatus(false);
		setConsolePause(false);
		setScriptPause(false);
		setAudioPause(false);
		setScrollPause(false);
		if (shouldTrapCursor())
		{
			wzGrabMouse();
		}
	}
}

static void removeScreen()
{
	if (libraryScreen)
	{
		widgRemoveOverlayScreen(libraryScreen);
		libraryScreen.reset();
	}
	InGameOpUp = false;
	inputLoseFocus();
}

static void goBack()
{
	if (wzGetTicks() - openedAt < OPEN_GUARD_MS)
	{
		return;
	}
	removeScreen();
	if (openedFrom == InGameLibraryFrom::EscMenu)
	{
		// Still paused: the Esc menu takes the pause over (and lifts it when it closes)
		stoppedGameTime = false;
		setPauseStates = false;
		intReopenMenuWithoutUnPausing();
		return;
	}
	unpauseIfNeeded();
}

/// Closes it at once, leaving the pause as it is (and the Esc menu's screenshot of the game, for a save made next)
static void closeLibrary()
{
	if (libraryScreen)
	{
		widgRemoveOverlayScreen(libraryScreen);
		libraryScreen.reset();
		InGameOpUp = false;
	}
	stoppedGameTime = false;
	setPauseStates = false;
}

void inGameLibraryShow(LibraryMode mode, InGameLibraryFrom from)
{
	closeLibrary();
	openedFrom = from;
	openedAt = wzGetTicks();

	LibraryBrowserSpec spec;
	spec.mode = mode;
	spec.inGame = true;
	spec.breadcrumb = {WzString::fromUtf8(from == InGameLibraryFrom::EscMenu ? _("Paused") : _("Mission results"))};
	spec.initialTab = challengeActive ? 2 : (bMultiPlayer ? 1 : 0);
	spec.onBack = []() { goBack(); };
	spec.onLoad = [](const SavedGameEntry &entry) {
		removeScreen();
		unpauseIfNeeded();
		loadSavedGameInGame(entry);
	};
	spec.onSave = [from](const std::string &name, const std::vector<SavedGameEntry> &replacing) {
		removeScreen();
		// (the game is saved at its next safe point, so it must be running)
		unpauseIfNeeded();
		// (the Esc menu took a screenshot of the game as it opened, the mission results have none)
		saveCurrentGameAs(name, replacing, from == InGameLibraryFrom::EscMenu ? savePreviewWrite : nullptr);
	};

	libraryScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	libraryScreen->psForm->attach(scrim);
	// (the frame runs before the scrim, which then clears the input: the game's keys don't act behind it)
	auto frame = LibraryBrowser::makeScreen(spec);
	scrim->attach(frame);
	libraryFrame = frame;
	widgRegisterOverlayScreenOnTopOfScreen(libraryScreen, psWScreen);

	pauseIfNeeded();
	InGameOpUp = true;
	wzSetCursor(CURSOR_DEFAULT);
}

bool inGameLibraryShown()
{
	return libraryScreen != nullptr;
}

void inGameLibraryClose()
{
	closeLibrary();
	savePreviewForget();
}

std::shared_ptr<LibraryBrowser> inGameLibraryBrowser()
{
	return LibraryBrowser::fromScreen(libraryFrame.lock());
}
