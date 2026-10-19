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

#ifndef __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYTITLEUI_H__
#define __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYTITLEUI_H__

/**
 * The Load game and Replays screens, from the main menu. Loading a save or watching a replay starts it, Back returns
 * to the screen that opened it.
 */

#include "../titleui.h"
#include "librarybrowser.h"

#include <memory>

class MenuScreenFrame;
struct W_SCREEN;

class WzLibraryTitleUI : public WzTitleUI
{
public:
	/// `initialTab`: as LibraryBrowserSpec's
	WzLibraryTitleUI(std::shared_ptr<WzTitleUI> parent, LibraryMode mode, size_t initialTab);
	void start() override;
	TITLECODE run() override;
	void render() override;
	void screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;

	// For tests
	const std::shared_ptr<W_SCREEN> &getScreen() const { return screen; }
	const std::shared_ptr<MenuScreenFrame> &getFrame() const { return frame; }
	std::shared_ptr<LibraryBrowser> getBrowser() const;

private:
	std::shared_ptr<WzTitleUI> parent;
	LibraryMode mode;
	size_t initialTab;
	std::shared_ptr<W_SCREEN> screen;
	std::shared_ptr<MenuScreenFrame> frame;
};

#endif // __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYTITLEUI_H__
