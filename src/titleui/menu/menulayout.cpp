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

#include "menulayout.h"

#include "lib/framework/debug.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"

#include "src/hud/hudsettings.h"
#include "src/titleui/menuscene/menuscene.h"

#include <algorithm>
#include <cmath>

namespace
{

const char *menuSizeName(MenuSize size)
{
	switch (size)
	{
	case MenuSize::Compact: return "Compact";
	case MenuSize::Regular: return "Regular (0.92x)";
	case MenuSize::Large: return "Large (1.25x)";
	case MenuSize::Small: return "Small (0.85x)";
	}
	return "?";
}

constexpr uint32_t SLIDE_MS = 200;
/// How long a published panel counts as the one showing (it's published every frame it's drawn)
constexpr uint32_t PUBLISHED_PANEL_MS = 500;

WzRect publishedPanel;
uint32_t publishedPanelAt = 0;

}

MenuLayout MenuLayout::forScreen(int width, int height)
{
	MenuLayout layout;
	layout.width = std::max(1, width);
	layout.height = std::max(1, height);
	// How the screen compares with 1280 x 720 (the layouts' design size), by its tighter side
	const float fit = std::min(static_cast<float>(layout.width) / 1280.f, static_cast<float>(layout.height) / 720.f);
	if (layout.height < 480 || fit < 0.6f)
	{
		layout.menuSize = MenuSize::Compact;
		layout.screenMargin = 10;
		layout.columnWidth = 262;
		layout.wideWidth = 600;
	}
	else
	{
		// Regular where its sizes need at most 90% of the screen, and Small below that. (One size on every larger
		// screen too: a larger screen shows more, and the Display Scale option makes the menus larger)
		layout.menuSize = (fit < 0.9f * menuSizeScale(MenuSize::Regular)) ? MenuSize::Small : MenuSize::Regular;
		const float k = menuSizeScale(layout.menuSize);
		auto scaled = [k](int value) { return static_cast<int>(std::lround(static_cast<float>(value) * k)); };
		layout.screenMargin = scaled(20);
		layout.columnWidth = scaled(400);
		layout.wideWidth = scaled(780);
	}
	// A narrow screen: the column takes at most half of it (but not less than fits a row), and Wide what fits
	const int inner = layout.width - 2 * layout.screenMargin;
	layout.columnWidth = std::max(std::min(layout.columnWidth, inner), std::min(layout.columnWidth, std::max(inner / 2, 240)));
	layout.wideWidth = std::min(layout.wideWidth, inner);
	// Wide at the left grows with the screen: 61% of its width (780 of 1280, 940 of 1536), the Design Bay framed in
	// the rest. At least the centered panel's width (780, 663 in Small), at most 1200, and only where the bay keeps
	// a third of the screen
	const int besideBay = layout.width - layout.screenMargin - (layout.width + 2) / 3;
	const int grown = std::min(std::max(layout.width * 61 / 100, layout.wideWidth), 1200);
	layout.wideLeftWidth = (besideBay >= layout.wideWidth) ? std::min(grown, besideBay) : 0;
	return layout;
}

const MenuLayout &MenuLayout::current()
{
	static MenuLayout layout;
	const int w = static_cast<int>(pie_GetVideoBufferWidth());
	const int h = static_cast<int>(pie_GetVideoBufferHeight());
	if (w != layout.width || h != layout.height)
	{
		const MenuSize before = layout.menuSize;
		const bool first = layout.width == 0;
		layout = forScreen(w, h);
		if (first || layout.menuSize != before)
		{
			debug(LOG_WZ, "Menu size: %s for %dx%d", menuSizeName(layout.menuSize), w, h);
		}
	}
	return layout;
}

MenuSize menuLayoutSize()
{
	return MenuLayout::current().size();
}

WzRect MenuLayout::panelRect(MenuPanelWidth panelWidth) const
{
	const int top = screenMargin;
	const int panelHeight = height - 2 * screenMargin;
	switch (panelWidth)
	{
	case MenuPanelWidth::Column:
		return WzRect(screenMargin, top, columnWidth, panelHeight);
	case MenuPanelWidth::Wide:
		if (wideWidth >= width - 2 * screenMargin - 40)
		{
			break; // (as good as Full)
		}
		if (wideAtLeft())
		{
			return WzRect(screenMargin, top, wideLeftWidth, panelHeight);
		}
		return WzRect((width - wideWidth) / 2, top, wideWidth, panelHeight);
	case MenuPanelWidth::Full:
		break;
	case MenuPanelWidth::Dialog:
		if (menuSize == MenuSize::Compact || menuSize == MenuSize::Small)
		{
			break; // (the whole screen but the margins: a smaller screen has no room to spare around it)
		}
		{
			// The inset shrinks to the screen margin where the screen has less room than 1280 x 720 gives the panel
			const float scale = menuSizeScale(menuSize);
			const int insetX = std::max(screenMargin, std::min(static_cast<int>(90 * scale), (width - static_cast<int>(1100 * scale)) / 2));
			const int insetY = std::max(screenMargin, std::min(static_cast<int>(50 * scale), (height - static_cast<int>(620 * scale)) / 2));
			return WzRect(insetX, insetY, width - 2 * insetX, height - 2 * insetY);
		}
	}
	return WzRect(screenMargin, top, width - 2 * screenMargin, panelHeight);
}

bool MenuLayout::wideAtLeft() const
{
	return wideLeftWidth > 0 && menuSkinSettings().wideAtLeft && menuScene_WillShow();
}

bool MenuLayout::baySideBySide(MenuPanelWidth panelWidth) const
{
	if (panelWidth == MenuPanelWidth::Wide)
	{
		return wideAtLeft() && wideWidth < width - 2 * screenMargin - 40;
	}
	if (panelWidth != MenuPanelWidth::Column)
	{
		return false;
	}
	// The bay needs a fair share of the screen beside the column
	return width - (screenMargin + columnWidth) >= width / 3;
}

int MenuLayout::dialogX(int dialogWidth) const
{
	const bool fresh = publishedPanelAt != 0 && wzGetTicks() - publishedPanelAt <= PUBLISHED_PANEL_MS;
	if (fresh && publishedPanel.width() >= dialogWidth && publishedPanel.right() <= width)
	{
		return publishedPanel.left() + (publishedPanel.width() - dialogWidth) / 2;
	}
	return (width - dialogWidth) / 2;
}

void MenuLayout::publishHints(const WzRect &panel, MenuPanelWidth panelWidth, const std::vector<WzRect> &others) const
{
	publishedPanel = panel;
	publishedPanelAt = std::max<uint32_t>(wzGetTicks(), 1);
	MenuSceneLayoutHints hints;
	hints.valid = true;
	if (baySideBySide(panelWidth))
	{
		const int sceneLeft = std::max(0, panel.right() - 40);
		hints.sceneRect = WzRect(sceneLeft, 0, width - sceneLeft, height);
		hints.focus = MenuSceneLayoutHints::Focus::Showcase;
	}
	else
	{
		hints.sceneRect = WzRect(0, 0, width, height);
		hints.focus = MenuSceneLayoutHints::Focus::Background;
	}
	hints.occluders.push_back(panel);
	hints.occluders.insert(hints.occluders.end(), others.begin(), others.end());
	menuScene_SetLayoutHints(hints);
}

bool menuReduceMotion()
{
	return hudSettings().reduceMotion;
}

WzRect MenuPanelSlide::update(const WzRect &target)
{
	const uint32_t now = wzGetTicks();
	if (!started || menuReduceMotion())
	{
		from = to = target;
		started = true;
		startedAt = now - SLIDE_MS;
		return target;
	}
	if (target.left() != to.left() || target.top() != to.top() || target.right() != to.right() || target.bottom() != to.bottom())
	{
		// Start from wherever it is now
		const WzRect at = update(to);
		from = at;
		to = target;
		startedAt = now;
	}
	const float t = std::min(1.f, static_cast<float>(now - startedAt) / static_cast<float>(SLIDE_MS));
	const float eased = 1.f - std::pow(1.f - t, 3.f);
	auto lerp = [eased](int a, int b) { return static_cast<int>(std::lround(a + (b - a) * eased)); };
	return WzRect(glm::ivec2(lerp(from.left(), to.left()), lerp(from.top(), to.top())), glm::ivec2(lerp(from.right(), to.right()), lerp(from.bottom(), to.bottom())));
}

bool MenuPanelSlide::moving() const
{
	return started && wzGetTicks() - startedAt < SLIDE_MS;
}
