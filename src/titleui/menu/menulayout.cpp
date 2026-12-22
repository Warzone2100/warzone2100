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

MenuLayout MenuLayout::forScreen(int width, int height, const WzScreenInsets &screenInsets)
{
	MenuLayout layout;
	layout.width = std::max(1, width);
	layout.height = std::max(1, height);
	// (insets that leave less than a pixel are ignored)
	if (screenInsets.left + screenInsets.right < layout.width && screenInsets.top + screenInsets.bottom < layout.height)
	{
		layout.insets = screenInsets;
	}
	const WzRect safe = layout.safeArea();
	// How the safe area compares with 1280 x 720 (the layouts' design size), by its tighter side
	const float fit = std::min(static_cast<float>(safe.width()) / 1280.f, static_cast<float>(safe.height()) / 720.f);
	if (safe.height() < 480 || fit < 0.6f)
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
	layout.screenMarginY = (safe.height() < 480) ? 4 : layout.screenMargin;
	// A narrow screen: the column takes at most half of it (but not less than fits a row), and Wide what fits
	const int inner = safe.width() - 2 * layout.screenMargin;
	layout.columnWidth = std::max(std::min(layout.columnWidth, inner), std::min(layout.columnWidth, std::max(inner / 2, 240)));
	layout.wideWidth = std::min(layout.wideWidth, inner);
	// Wide at the left grows with the screen: 61% of its width (780 of 1280, 940 of 1536), the Design Bay framed in
	// the rest. At least the centered panel's width (780, 663 in Small), at most 1200, and only where the bay keeps
	// a third of the screen
	const int besideBay = std::min(layout.width - (layout.width + 2) / 3 - safe.left() - layout.screenMargin, inner);
	const int grown = std::min(std::max(layout.width * 61 / 100, layout.wideWidth), 1200);
	layout.wideLeftWidth = (besideBay >= layout.wideWidth) ? std::min(grown, besideBay) : 0;
	return layout;
}

const MenuLayout &MenuLayout::current()
{
	static MenuLayout layout;
	const int w = static_cast<int>(pie_GetVideoBufferWidth());
	const int h = static_cast<int>(pie_GetVideoBufferHeight());
	const WzScreenInsets insets = wzGetSafeAreaInsets();
	if (w != layout.width || h != layout.height || insets != layout.insets)
	{
		const MenuSize before = layout.menuSize;
		const bool first = layout.width == 0;
		layout = forScreen(w, h, insets);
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

WzRect MenuLayout::safeArea() const
{
	return WzRect(insets.left, insets.top, std::max(1, width - insets.left - insets.right), std::max(1, height - insets.top - insets.bottom));
}

WzRect MenuLayout::area() const
{
	const WzRect safe = safeArea();
	return WzRect(safe.x() + screenMargin, safe.y() + screenMarginY, std::max(0, safe.width() - 2 * screenMargin), std::max(0, safe.height() - 2 * screenMarginY));
}

WzRect MenuLayout::panelRect(MenuPanelWidth panelWidth) const
{
	const WzRect safe = safeArea();
	const WzRect inner = area();
	switch (panelWidth)
	{
	case MenuPanelWidth::Column:
		return WzRect(inner.x(), inner.y(), columnWidth, inner.height());
	case MenuPanelWidth::Wide:
		if (wideWidth >= inner.width() - 40)
		{
			break; // (as good as Full)
		}
		if (wideAtLeft())
		{
			return WzRect(inner.x(), inner.y(), wideLeftWidth, inner.height());
		}
		return WzRect(safe.x() + (safe.width() - wideWidth) / 2, inner.y(), wideWidth, inner.height());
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
			const int insetX = std::max(screenMargin, std::min(static_cast<int>(90 * scale), (safe.width() - static_cast<int>(1100 * scale)) / 2));
			const int insetY = std::max(screenMargin, std::min(static_cast<int>(50 * scale), (safe.height() - static_cast<int>(620 * scale)) / 2));
			return WzRect(safe.x() + insetX, safe.y() + insetY, safe.width() - 2 * insetX, safe.height() - 2 * insetY);
		}
	}
	return inner;
}

bool MenuLayout::wideAtLeft() const
{
	return wideLeftWidth > 0 && menuSkinSettings().wideAtLeft && menuScene_WillShow();
}

bool MenuLayout::baySideBySide(MenuPanelWidth panelWidth) const
{
	if (panelWidth == MenuPanelWidth::Wide)
	{
		return wideAtLeft() && wideWidth < area().width() - 40;
	}
	if (panelWidth != MenuPanelWidth::Column)
	{
		return false;
	}
	// The bay needs a fair share of the screen beside the column
	return width - (area().x() + columnWidth) >= width / 3;
}

int MenuLayout::dialogX(int dialogWidth) const
{
	const bool fresh = publishedPanelAt != 0 && wzGetTicks() - publishedPanelAt <= PUBLISHED_PANEL_MS;
	if (fresh && publishedPanel.width() >= dialogWidth && publishedPanel.right() <= width)
	{
		return publishedPanel.left() + (publishedPanel.width() - dialogWidth) / 2;
	}
	const WzRect safe = safeArea();
	return safe.x() + (safe.width() - dialogWidth) / 2;
}

int MenuLayout::dialogY(int dialogHeight) const
{
	const WzRect safe = safeArea();
	return safe.y() + (safe.height() - dialogHeight) / 2;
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
