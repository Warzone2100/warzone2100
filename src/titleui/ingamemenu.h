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

#ifndef __INCLUDED_SRC_TITLEUI_INGAMEMENU_H__
#define __INCLUDED_SRC_TITLEUI_INGAMEMENU_H__

/**
 * The in-game Esc menu: a short column at the left, over the game (which ingameop.cpp pauses where it can): Resume,
 * View guide, Save game, Load game, Options, then Quit to main menu (Host quit for a multiplayer game's host), which
 * asks first. The arrow keys move the highlight, Enter picks, Esc resumes.
 */

#include "lib/framework/frame.h"
#include "lib/framework/geometry.h"
#include "lib/framework/wzstring.h"

#include <functional>
#include <string>
#include <vector>

struct InGameMenuSpec
{
	WzString eyebrow;     ///< over the title, ex. "Campaign"
	WzString title;       ///< ex. "Paused"
	bool guide = false;   ///< View guide
	bool save = false;    ///< Save game
	bool load = false;    ///< Load game
	bool hostQuit = false;
	/// The quit's confirmation (none if the title is empty)
	WzString quitTitle;
	WzString quitMessage;
	std::function<void ()> onResume;
	std::function<void ()> onGuide;
	std::function<void ()> onSave;
	std::function<void ()> onLoad;
	std::function<void ()> onOptions;
	std::function<void ()> onQuit;
};

/// Shows the menu over the game, from the next frame on (the frame drawn now is still the game's alone)
void inGameMenuShow(const InGameMenuSpec &spec);
void inGameMenuClose();
bool inGameMenuShown();

/// One part of the menu, for tests: its name (ex. "panel", "row:resume") and screen rectangle
struct InGameMenuPart
{
	std::string name;
	WzRect rect;
	bool focused = false;
};
std::vector<InGameMenuPart> inGameMenuDescribe();
/// For tests: moves the highlight as the Down key would, `steps` times, or asks to quit
void inGameMenuMoveHighlight(int steps);
void inGameMenuAskToQuit();

#endif // __INCLUDED_SRC_TITLEUI_INGAMEMENU_H__
