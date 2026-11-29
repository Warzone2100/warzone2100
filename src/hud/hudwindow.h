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

#ifndef __INCLUDED_SRC_HUD_HUDWINDOW_H__
#define __INCLUDED_SRC_HUD_HUDWINDOW_H__

#include "lib/framework/geometry.h"

class WzText;

/// The in-game windows over the game (in-game Options, the research tree), framed by the HUD skin: its panel, and a
/// title bar with the title and a close button over a divider. In the Classic skin they keep their classic frame
bool hudWindowSkinned();

constexpr int HUD_WINDOW_TITLE_HEIGHT = 44;
constexpr int HUD_WINDOW_CLOSE_SIZE = 22;
constexpr int HUD_WINDOW_PAD_X = 16;

/// The window's panel, opaque
void hudDrawWindowFrame(const WzRect &rect);
/// The title bar's title, left at `titleX`, and the divider under the bar
void hudDrawWindowTitleBar(const WzRect &bar, WzText &title, int titleX);
/// Where the close button goes in a title bar of this size, in the bar's coordinates
WzRect hudWindowCloseRect(int barWidth, int barHeight);
void hudDrawWindowCloseButton(const WzRect &rect, bool highlighted);

#endif // __INCLUDED_SRC_HUD_HUDWINDOW_H__
