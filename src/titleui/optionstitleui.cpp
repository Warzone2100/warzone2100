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
 *  Options Title UI.
 */

#include "optionstitleui.h"
#include "../frontend.h"
#include "../multiint.h"
#include "../hci.h"
#include "../frend.h"
#include "../intdisplay.h"
#include "lib/widget/margin.h"
#include "menu/menuframe.h"
#include "widgets/optionsbrowserparts.h"

// MARK: -

WzOptionsTitleUI::WzOptionsTitleUI(std::shared_ptr<WzTitleUI> parent)
	: parent(parent)
{
	screen = W_SCREEN::make();
}

WzOptionsTitleUI::~WzOptionsTitleUI()
{
	// currently a no-op
}

void WzOptionsTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	screen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

void WzOptionsTitleUI::start()
{
	if (bAlreadyStarted)
	{
		screenSizeDidChange(screenWidth, screenHeight, screenWidth, screenHeight);
		return;
	}

	bAlreadyStarted = true;

	addBackdrop(screen);

	auto weakSelf = std::weak_ptr<WzOptionsTitleUI>(std::dynamic_pointer_cast<WzOptionsTitleUI>(shared_from_this()));

	optionsBrowserForm = createOptionsBrowser(false);
	optionsBrowserForm->setHeaderBarExternal(true);

	frame = MenuScreenFrame::make(_("Options"), MenuPanelWidth::Wide);
	frame->setBreadcrumb({_("Main Menu")});
	frame->setOnBack([weakSelf]() {
		widgScheduleTask([weakSelf]() {
			auto strongSelf = weakSelf.lock();
			ASSERT_OR_RETURN(, strongSelf != nullptr, "No parent");
			changeTitleUI(strongSelf->parent); // go back
		});
	});
	// The section jump bar and Search settings take the header right of the page rail
	frame->setHeaderAccessory(optionsBrowserForm->getHeaderBar());
	frame->setHeaderAccessoryInset(optionsBrowserForm->headerBarInset());
	frame->setContent(optionsBrowserForm);
	// Right goes from the page rail into the page, and Esc back out to the rail
	std::weak_ptr<OptionsBrowserForm> weakBrowser = optionsBrowserForm;
	std::weak_ptr<MenuScreenFrame> weakFocusFrame = frame;
	frame->setFocusRouter([weakBrowser, weakFocusFrame](const std::shared_ptr<MenuControl>& focused, MenuFocusKey key) -> std::shared_ptr<MenuControl> {
		auto browser = weakBrowser.lock();
		if (!browser)
		{
			return nullptr;
		}
		if (auto to = browser->routeFocus(focused, key))
		{
			return to;
		}
		// (another page's rail item: the focus stays on it until its page is open)
		if (key == MenuFocusKey::Right && browser->openPageForFocus(focused, [weakFocusFrame](const std::shared_ptr<MenuControl>& control) {
			if (auto strongFrame = weakFocusFrame.lock())
			{
				strongFrame->setFocusedControl(control);
			}
		}))
		{
			return focused;
		}
		return nullptr;
	});
	// The help card goes beside the panel
	std::weak_ptr<MenuScreenFrame> weakFrame = frame;
	optionsBrowserForm->setHelpAnchor([weakFrame]() -> WzRect {
		auto strongFrame = weakFrame.lock();
		return strongFrame ? strongFrame->panelRect() : WzRect();
	});
	frame->addAction(MenuKeyHints::make({
		{_("Esc"), _("Back")},
		{WzString::fromUtf8("\u2191\u2193"), _("Move")},
		{WzString::fromUtf8("\u2190\u2192"), _("Change")},
	}), true);
	frame->addAction(optionsBrowserForm->makeOpenConfigDirButton());
	screen->psForm->attach(frame);
}

std::shared_ptr<WzTitleUI> WzOptionsTitleUI::getParentTitleUI()
{
	return parent;
}

TITLECODE WzOptionsTitleUI::run()
{
	widgRunScreen(screen);

	if (frame)
	{
		// (the rail is narrower in the Compact size)
		frame->setHeaderAccessoryInset(optionsBrowserForm->headerBarInset());
	}

	return TITLECODE_CONTINUE;
}

void WzOptionsTitleUI::render()
{
	widgDisplayScreen(screen); // show the widgets currently running
}
