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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENULAYOUT_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENULAYOUT_H__

/**
 * Where the menus' panels go for the screen's size, and the size set (MenuSize) they draw at.
 *
 * A screen asks for a panel width: Column (the main menu's and most screens' column at the left, the Design Bay showing
 * to its right), Wide (a centered panel for screens with two panes, the bay dimmed behind), Full (the whole screen
 * but the margins) or Dialog (a large dialog over another screen, inset from the screen's edges, less on screens a
 * little smaller than 1280 x 720, and Full on Small screens). Below 480 high the layout is Compact: smaller sizes, less
 * margin above and below the panels, Wide becomes Full when it doesn't fit, and Dialog is always Full.
 * Each frame the panel's screen tells the Design Bay where it is (menuScene_SetLayoutHints), and when a screen changes
 * width its panel's edge slides there (MenuPanelSlide).
 */

#include "lib/framework/frame.h"
#include "lib/framework/geometry.h"
#include "lib/framework/wzapp.h"

#include "menuskin.h"

#include <vector>

enum class MenuPanelWidth : uint8_t
{
	Column = 0,
	Wide = 1,
	Full = 2,
	Dialog = 3,
};

class MenuLayout
{
public:
	/// The layout for the screen's current size
	static const MenuLayout &current();
	/// The layout for a screen of w x h UI pixels, with the safe area's insets (for tests)
	static MenuLayout forScreen(int width, int height, const WzScreenInsets &insets = WzScreenInsets());

	int screenWidth() const { return width; }
	int screenHeight() const { return height; }
	/// The screen less the safe area's insets (wzGetSafeAreaInsets()): the menus lay out in it, and only the Design
	/// Bay and the scrims go past it
	WzRect safeArea() const;
	/// The safe area less the margin at each side: where panels, dialogs and popovers go
	WzRect area() const;
	MenuSize size() const { return menuSize; }
	bool compact() const { return menuSize == MenuSize::Compact; }
	int margin() const { return screenMargin; }
	WzRect panelRect(MenuPanelWidth panelWidth) const;
	/// Whether the Design Bay shows beside a panel of this width (else it's dimmed behind it)
	bool baySideBySide(MenuPanelWidth panelWidth) const;
	/// Whether a Wide panel goes at the left, the Design Bay framed to its right (else it's centered): with the Wide at
	/// Left option (for testing), over the bay (not in a game), and when the bay keeps a third of the screen beside it
	bool wideAtLeft() const;

	/// Tells the Design Bay, for this frame, where the panel is (and any other boxes in front of it)
	void publishHints(const WzRect &panel, MenuPanelWidth panelWidth, const std::vector<WzRect> &others = {}) const;
	/// Where a dialog `dialogWidth` wide goes across: centered on the panel showing now (the one last published, if it
	/// was published lately and the dialog fits on it), else on the safe area
	int dialogX(int dialogWidth) const;
	/// Where a dialog `dialogHeight` high goes down: centered on the safe area
	int dialogY(int dialogHeight) const;

private:
	int width = 0;
	int height = 0;
	WzScreenInsets insets;
	MenuSize menuSize = MenuSize::Regular;
	int screenMargin = 20;
	int screenMarginY = 20; ///< above and below
	int columnWidth = 400;
	int wideWidth = 780;
	int wideLeftWidth = 0; ///< a Wide panel's width at the left (it grows with the screen), 0 if the bay has no room
};

/// The size the menus draw at now (MenuLayout::current().size())
MenuSize menuLayoutSize();

/// A panel's rectangle as it slides from one width to another: its edges move to the new rectangle over a short time
/// (at once with Reduce Motion, or the first time)
class MenuPanelSlide
{
public:
	/// The rectangle to draw this frame, moving toward `target`
	WzRect update(const WzRect &target);
	/// Jump to the target next time
	void reset() { started = false; }
	bool moving() const;

private:
	WzRect from;
	WzRect to;
	uint32_t startedAt = 0;
	bool started = false;
};

/// Whether motion should be kept to a minimum (the HUD's Reduce Motion option)
bool menuReduceMotion();

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENULAYOUT_H__
