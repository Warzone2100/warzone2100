// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/**
 * @file
 * Functions for popover.
 */

#include "popover.h"
#include "widgbase.h"
#include "form.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"

#include <algorithm>

PopoverWidget::PopoverWidget()
{ }

PopoverWidget::~PopoverWidget()
{
	if (overlayScreen.lock())
	{
		close();
	}
}

std::shared_ptr<PopoverWidget> PopoverWidget::makePopover(const std::shared_ptr<WIDGET>& parent, std::shared_ptr<WIDGET> popoverContents, PopoverWidget::Style style, Alignment align, Vector2i positionOffset, const OnPopoverCloseHandlerFunc& onCloseHandler)
{
	class make_shared_enabler: public PopoverWidget { };
	auto result = std::make_shared<make_shared_enabler>();
	result->style = style;
	result->align = align;
	result->positionOffset = positionOffset;
	result->setGeometry(0, 0, popoverContents->width(), popoverContents->height());
	result->popoverContents = popoverContents;
	result->onCloseHandler = onCloseHandler;
	result->attach(popoverContents);
	result->open(parent);
	return result;
}

void PopoverWidget::repositionOnScreenRelativeToParent(const std::shared_ptr<WIDGET>& parent)
{
	// (the offset applies before the popover is kept on screen, inside the safe area)
	const WzScreenInsets safe = wzGetSafeAreaInsets();
	const int left = safe.left;
	const int top = safe.top;
	const int right = static_cast<int>(screenWidth) - safe.right;
	const int bottom = static_cast<int>(screenHeight) - safe.bottom;
	int popOverX0 = 0;
	switch (align)
	{
		case Alignment::LeftOfParent:
			// (Ideally, with its left aligned with the left side of the "parent" widget)
			popOverX0 = parent->screenPosX() + positionOffset.x;
			break;
		case Alignment::RightOfParent:
			// (Ideally, with its right aligned with the right side of the "parent" widget)
			popOverX0 = parent->screenPosX() + parent->width() - width() + positionOffset.x;
			break;
	}
	// Ensure full visibility on-screen (or, if it's wider than the screen, its left side's)
	popOverX0 = std::max(left, std::min(popOverX0, right - width()));

	// (Ideally, with its top aligned with the bottom of the "parent" widget)
	int popOverY0 = parent->screenPosY() + parent->height() + positionOffset.y;
	if (popOverY0 + height() > bottom)
	{
		// It doesn't fit below: above the "parent" widget, if it fits there
		const int aboveY0 = parent->screenPosY() - positionOffset.y - height();
		// Otherwise, as low as it fits (or, if it's taller than the screen, at the top)
		popOverY0 = (aboveY0 >= top) ? aboveY0 : std::max(top, bottom - height());
	}
	move(popOverX0, popOverY0);
}

void PopoverWidget::geometryChanged()
{
	if (popoverContents)
	{
		popoverContents->setGeometry(0, 0, width(), height());
	}
}

void PopoverWidget::open(const std::shared_ptr<WIDGET>& parent)
{
	if (overlayScreen.lock() != nullptr) { return; }
	std::shared_ptr<PopoverWidget> popoverWidget(std::dynamic_pointer_cast<PopoverWidget>(shared_from_this()));
	std::weak_ptr<WIDGET> weakParent = parent;

	widgScheduleTask([popoverWidget, weakParent]() {
		auto strongParent = weakParent.lock();

		auto lockedScreen = (strongParent) ? strongParent->screenPointer.lock() : nullptr;
		ASSERT(lockedScreen != nullptr, "The parent does not have an associated screen pointer?");
		if (lockedScreen == nullptr)
		{
			return;
		}

		auto psOverlayScreen = W_SCREEN::make();
		psOverlayScreen->psForm->hide();

		auto newRootFrm = W_FULLSCREENOVERLAY_CLICKFORM::make();
		if (popoverWidget->drawsDropShadow)
		{
			newRootFrm->displayFunction = displayChildDropShadows;
		}
		else
		{
			// (nothing dims the screen under it either, as with the drop shadow)
			newRootFrm->backgroundColor = pal_RGBA(0, 0, 0, 0);
		}
		std::weak_ptr<W_SCREEN> psWeakOverlayScreen(psOverlayScreen);
		std::weak_ptr<PopoverWidget> pWeakThis(popoverWidget);
		newRootFrm->onClickedFunc = [psWeakOverlayScreen, pWeakThis]() {
			if (auto popoverWidget = pWeakThis.lock())
			{
				popoverWidget->close();
			}
			if (auto psOverlayScreen = psWeakOverlayScreen.lock())
			{
				widgRemoveOverlayScreen(psOverlayScreen);
			}
		};
		newRootFrm->onCancelPressed = newRootFrm->onClickedFunc;
		if (popoverWidget->style == Style::NonInteractive)
		{
			newRootFrm->setTransparentToMouse(true);
			newRootFrm->setCustomHitTest([](const WIDGET *psWidget, int x, int y) -> bool {
				return false; // effectively: make this (and all of its children) unclickable
			});
			// It takes no events of its own, so it has no business taking the
			// keyboard from the screens it is floating over either
			newRootFrm->swallowsInput = false;
		}
		else if (popoverWidget->style == Style::MouseInteractive)
		{
			// findMouseTargetRecursive tries the children before it looks at the
			// form itself, so the contents stay clickable while a click anywhere
			// else falls through to the screen underneath
			newRootFrm->setTransparentToMouse(true);
			newRootFrm->swallowsInput = false;
			// Nothing outside can be clicked here, and Esc belongs to whoever
			// opened this rather than to a form covering the whole screen
			newRootFrm->onClickedFunc = nullptr;
			newRootFrm->onCancelPressed = nullptr;
		}
		psOverlayScreen->psForm->attach(newRootFrm);

		popoverWidget->overlayScreen = psOverlayScreen;
		newRootFrm->attach(popoverWidget);

		popoverWidget->setCalcLayout([weakParent](WIDGET *psWidget) {
			auto psParent = weakParent.lock();
			ASSERT_OR_RETURN(, psParent != nullptr, "parent is null");
			auto psPopoverWidget = std::static_pointer_cast<PopoverWidget>(psWidget->shared_from_this());
			psPopoverWidget->repositionOnScreenRelativeToParent(psParent);
		});

		widgRegisterOverlayScreenOnTopOfScreen(psOverlayScreen, lockedScreen);
	});
}

void PopoverWidget::closeImpl()
{
	auto strongOverlay = overlayScreen.lock();
	if (strongOverlay == nullptr)
	{
		return;
	}
	widgRemoveOverlayScreen(strongOverlay);
	overlayScreen.reset();
	if (onCloseHandler)
	{
		onCloseHandler();
	}
}

void PopoverWidget::close()
{
	// because open() uses widgScheduleTask to actually create the overlay screen,
	// widgScheduleTask must also be used to close it (otherwise, overlayScreen might be accessed before the scheduled open task creates it)
	std::shared_ptr<PopoverWidget> popoverWidget(std::dynamic_pointer_cast<PopoverWidget>(shared_from_this()));
	widgScheduleTask([popoverWidget]() {
		popoverWidget->closeImpl();
	});
}

void PopoverWidget::display(int xOffset, int yOffset)
{
	// currently, no-op
}

int32_t PopoverWidget::idealWidth()
{
	if (!popoverContents)
	{
		return 0;
	}
	return popoverContents->idealWidth();
}

int32_t PopoverWidget::idealHeight()
{
	if (!popoverContents)
	{
		return 0;
	}
	return popoverContents->idealHeight();
}
