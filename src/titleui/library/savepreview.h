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

#ifndef __INCLUDED_SRC_TITLEUI_LIBRARY_SAVEPREVIEW_H__
#define __INCLUDED_SRC_TITLEUI_LIBRARY_SAVEPREVIEW_H__

#include <functional>
#include <string>

/**
 * The screenshot a save made from the menus carries, for the load screen. It's taken from the frame drawn as the
 * Esc menu is asked for (the menu shows from the frame after), then cut to the middle of the view, scaled and
 * encoded on a worker, and kept until the save is written.
 *
 * NOTE: The frame is the whole screen, HUD included. Taking the middle of it leaves out most of the HUD, which sits
 * at the edges.
 */

/// Take a screenshot of the game from the next frame drawn, in place of any kept one
void savePreviewCaptureGame();
/// Write the kept screenshot into a save's folder and name it in its sidecar (once it's ready, if it isn't yet).
/// Does nothing if there's none.
void savePreviewWrite(const std::string &folderPath);
/// Drop the kept screenshot
void savePreviewForget();
/// Writes a screenshot into a save's folder (once it's ready, if it isn't yet)
using SavePreviewWriter = std::function<void (const std::string &folderPath)>;
/// Take a screenshot of the game from the next frame drawn, for a save not yet written (ex. an autosave), apart from
/// the kept one
SavePreviewWriter savePreviewCaptureForSave();
/// Whether a screenshot is kept and ready to write (for tests)
bool savePreviewReady();

#endif // __INCLUDED_SRC_TITLEUI_LIBRARY_SAVEPREVIEW_H__
