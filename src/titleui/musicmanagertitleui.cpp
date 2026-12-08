// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025  Warzone 2100 Project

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
/** \file
 *  Music Manager Title UI.
 */

#include "musicmanagertitleui.h"

#include "../frontend.h"
#include "lib/widget/form.h"
#include "menu/menuframe.h"

#include "../musicmanager.h"

WzMusicManagerTitleUI::WzMusicManagerTitleUI(std::shared_ptr<WzTitleUI> parent)
	: parent(parent)
{
	screen = W_SCREEN::make();
}

WzMusicManagerTitleUI::~WzMusicManagerTitleUI()
{
	// currently a no-op
}

void WzMusicManagerTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	screen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

void WzMusicManagerTitleUI::start()
{
	if (musicManagerForm)
	{
		screenSizeDidChange(screenWidth, screenHeight, screenWidth, screenHeight);
		return;
	}

	addBackdrop(screen);

	auto weakSelf = std::weak_ptr<WzMusicManagerTitleUI>(std::dynamic_pointer_cast<WzMusicManagerTitleUI>(shared_from_this()));

	frame = MenuScreenFrame::make(_("Music Manager"), MenuPanelWidth::Wide);
	frame->setBreadcrumb({_("Options"), _("Audio")});
	frame->setPreferredPanelWidth(900);
	frame->setOnBack([weakSelf]() {
		widgScheduleTask([weakSelf]() {
			auto strongSelf = weakSelf.lock();
			ASSERT_OR_RETURN(, strongSelf != nullptr, "No parent");
			changeTitleUI(strongSelf->parent); // go back
		});
	});

	musicManagerForm = makeMusicManagerForm(false);
	frame->setContent(musicManagerForm);
	screen->psForm->attach(frame);
}

std::shared_ptr<WzTitleUI> WzMusicManagerTitleUI::getParentTitleUI()
{
	return parent;
}

TITLECODE WzMusicManagerTitleUI::run()
{
	widgRunScreen(screen);
	return TITLECODE_CONTINUE;
}

void WzMusicManagerTitleUI::render()
{
	widgDisplayScreen(screen); // show the widgets currently running
}
