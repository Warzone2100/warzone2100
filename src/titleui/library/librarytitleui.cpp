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

#include "librarytitleui.h"

#include "lib/framework/frame.h"
#include "lib/widget/form.h"
#include "lib/widget/widget.h"

#include "../mainmenu.h"
#include "../menu/menuframe.h"
#include "../../activity.h"
#include "../../frontend.h"
#include "../../hci.h"

WzLibraryTitleUI::WzLibraryTitleUI(std::shared_ptr<WzTitleUI> parent, LibraryMode mode, size_t initialTab)
	: parent(parent)
	, mode(mode)
	, initialTab(initialTab)
{
	screen = W_SCREEN::make();
}

void WzLibraryTitleUI::start()
{
	if (frame)
	{
		return;
	}
	intRemoveReticule();
	ActivityManager::instance().navigateToMenu(mode == LibraryMode::Replays ? "Replays" : "Load Game");
	LibraryBrowserSpec spec;
	spec.mode = mode;
	spec.breadcrumb = {WzString::fromUtf8(_("Library"))};
	spec.initialTab = initialTab;
	std::weak_ptr<WzTitleUI> weakParent = parent;
	spec.onBack = [weakParent]() {
		auto returnTo = weakParent.lock();
		changeTitleUI(returnTo ? returnTo : std::make_shared<WzMainMenuTitleUI>());
	};
	spec.onLoad = [](const SavedGameEntry &entry) { frontendLoadSavedGame(entry); };
	spec.onWatch = [](const ReplayEntry &entry) { frontendLoadReplay(entry.path); };
	frame = LibraryBrowser::makeScreen(spec);
	screen->psForm->attach(frame);
}

TITLECODE WzLibraryTitleUI::run()
{
	widgRunScreen(screen);
	return TITLECODE_CONTINUE;
}

void WzLibraryTitleUI::render()
{
	widgDisplayScreen(screen);
}

void WzLibraryTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	screen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

std::shared_ptr<LibraryBrowser> WzLibraryTitleUI::getBrowser() const
{
	return LibraryBrowser::fromScreen(frame);
}
