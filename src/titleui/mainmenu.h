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

#ifndef __INCLUDED_SRC_TITLEUI_MAINMENU_H__
#define __INCLUDED_SRC_TITLEUI_MAINMENU_H__

/**
 * The main menu, the game's title screen.
 *
 * A column at the left (the Design Bay showing at its right): the logo, the Play rows (Campaign, Skirmish,
 * Multiplayer, Challenges) and the Library rows (Load game, Replays, Tutorial), then at the foot the
 * Continue card (the newest save), a hint line for whatever is highlighted, Options, Intro and Quit, and the
 * Community, Donate and website links. The build and renderer card sits at the top right, the copyright line at the
 * bottom. In the Compact size: no hint line or links, Options and Quit beside a smaller logo.
 *
 * One highlight: the pointer moves it, as do the arrow keys and a gamepad's directions (the last one used owns it,
 * and a gamepad's cursor hops to it).
 */

#include "titleui.h"
#include "lib/framework/geometry.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <nonstd/optional.hpp>

struct W_SCREEN;
class MenuLayout;
class MainMenuForm;

/// How much the rows say about themselves
enum class MainMenuSubtitles : uint8_t
{
	Always = 0,   ///< a second line under each row
	HintLine = 1, ///< one line at the foot, for the highlighted row or button (the default)
	Off = 2,
};

/// Which logo the menus show
enum class MenuLogoChoice : uint8_t
{
	Auto = 0,    ///< the skin's: the steel logo (tinted with the accent) for Modern, the original for Classic
	Modern = 1,
	Classic = 2,
};

struct MainMenuSettings
{
	MainMenuSubtitles subtitles = MainMenuSubtitles::HintLine;
	MenuLogoChoice logo = MenuLogoChoice::Auto;
};

const MainMenuSettings &mainMenuSettings();
void mainMenuSetSettings(const MainMenuSettings &settings);
/// Config file I/O (src/configuration.cpp)
void mainMenuLoadSettings(const std::function<nonstd::optional<int> (const std::string &key)> &getInteger);
void mainMenuSaveSettings(const std::function<void (const std::string &key, int value)> &setInteger);

/// The main menu's panel for a screen (also where the Design Bay keeps clear of before the menu's first frame)
WzRect mainMenuPanelRect(const MenuLayout &layout);

/// One part of the main menu, for tests: what it is, where (screen coordinates), and its state
struct MainMenuPart
{
	std::string name;  ///< ex. "panel", "row:campaign", "button:quit", "hint"
	WzRect rect;
	bool shown = true;
	bool lit = false;  ///< it has the highlight
	int minHeight = 0; ///< the least height it may have (touch targets), 0 if none
	std::string text;  ///< its text, if any (the hint line's, a row's title)
};

class WzMainMenuTitleUI : public WzTitleUI
{
public:
	WzMainMenuTitleUI();
	void start() override;
	TITLECODE run() override;
	void render() override;
	void screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;

	// For tests
	const std::shared_ptr<W_SCREEN> &getScreen() const { return screen; }
	const std::shared_ptr<MainMenuForm> &getForm() const { return form; }
	std::vector<MainMenuPart> describe() const;
	/// Moves the highlight as the arrow keys would (+1 down, -1 up), or to the part named (ex. "row:skirmish")
	void moveHighlight(int direction);
	bool highlightPart(const std::string &name);
	/// Builds the menu again (for the current data and settings), with the highlight where it starts if `resetHighlight`
	void rebuild(bool resetHighlight);

private:
	std::shared_ptr<W_SCREEN> screen;
	std::shared_ptr<MainMenuForm> form;
};

#endif // __INCLUDED_SRC_TITLEUI_MAINMENU_H__
