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

#include "hudlayout.h"
#include "hud.h"
#include "hudheadermenu.h"
#include "hudsettings.h"
#include "hudskin.h"

#include "lib/ivis_opengl/pieclip.h"
#include "lib/widget/widget.h"

#include "../hci.h"
#include "../hci/groups.h"
#include "../hci/objects_stats.h"
#include "../transporter.h"
#include "../game_world.h"
#include "../radar.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace
{

constexpr int AUTO_COMPACT_BELOW = 480;
constexpr int AUTO_COMPACT_BELOW_LARGER_TARGETS = 510;
constexpr int COMPACT_TOP = 2;
/// Compact: the stats panel's header controls' height (without Larger Touch Targets), and the gap below them
constexpr int STATS_HEADER_CONTROLS = 13;
constexpr int STATS_HEADER_GAP = 4;
constexpr int STATS_ROW = STAT_BUTHEIGHT + STAT_GAP;
constexpr int STATS_MAX_ROWS = 6;
/// With the reticule's band: the rows its height gives back
constexpr int STATS_MAX_ROWS_RETICULE_BAND = 8;
constexpr float BAND_PAD = 4.f;
constexpr float BAND_GAP = 2.f;
/// The widest the band grows with Larger Touch Targets (past this, it reaches the design screen's templates at 360 high)
constexpr int BAND_GROWN_WIDTH = 176;
/// The reticule's images' height for their width
constexpr float HEX_ASPECT = 60.f / 76.f;
constexpr int RETICULE_GAP = 2;
constexpr int SLIM_GROUPS_HEIGHT = 24;
constexpr int TOUCH_HEADER_GROWTH = 6;
constexpr float RADAR_MAX_FRACTION = 0.4f;

bool laidOutCompact = false;
bool laidOutLargerTargets = false;
bool laidOutCompactReticule = false;

/// The band: five columns of a honeycomb, as the cluster's hexes flattened (the cancel hex in the middle, Commanders
/// and Build at the ends, the others above and below between them), BAND_GAP apart across every edge
struct ReticuleBand
{
	float hexWidth;
	float hexHeight;
	float column;   ///< from one column to the next
	float half;     ///< from a column's middle to its hexes above and below
	float left;
	float height;
};

/// The screen's height inside the safe area
int safeHeight()
{
	return static_cast<int>(pie_GetVideoBufferHeight()) - SAFE_TOP - SAFE_BOTTOM;
}

/// Compact: the stats panel's top
int compactTop()
{
	return COMPACT_TOP + SAFE_TOP;
}

/// The band's width: with Larger Touch Targets, it grows into the room left of the objects panel
int reticuleBandWidth()
{
	if (!hudLargerTouchTargets())
	{
		return RET_FORMWIDTH;
	}
	const int room = static_cast<int>(OBJ_BACKX) - BASE_GAP - RET_X;
	return std::clamp(room, RET_FORMWIDTH, BAND_GROWN_WIDTH);
}

ReticuleBand reticuleBand()
{
	// Across a slanted edge the next hex is (0.75w, h/2) along, plus the gap in that direction
	const float diagonal = std::hypot(0.75f, HEX_ASPECT / 2.f);
	const float alongX = 0.75f / diagonal;
	const float alongY = (HEX_ASPECT / 2.f) / diagonal;
	const float width = static_cast<float>(reticuleBandWidth());
	ReticuleBand band;
	band.hexWidth = (width - 2.f * BAND_PAD - 4.f * BAND_GAP * alongX) / 4.f;
	band.hexHeight = band.hexWidth * HEX_ASPECT;
	band.column = 0.75f * band.hexWidth + BAND_GAP * alongX;
	band.half = band.hexHeight / 2.f + BAND_GAP * alongY;
	band.left = (width - band.hexWidth - 4.f * band.column) / 2.f;
	band.height = std::ceil(2.f * band.half + band.hexHeight + 2.f * BAND_PAD);
	return band;
}

}

bool hudCompactLayout()
{
	switch (hudSettings().layout)
	{
	case HudLayoutChoice::Standard:
		return false;
	case HudLayoutChoice::Compact:
		return true;
	case HudLayoutChoice::Auto:
		break;
	}
	const int below = hudLargerTouchTargets() ? AUTO_COMPACT_BELOW_LARGER_TARGETS : AUTO_COMPACT_BELOW;
	return safeHeight() < below;
}

bool hudLargerTouchTargets()
{
	return hudSettings().largerTouchTargets;
}

bool hudCompactReticule()
{
	switch (hudSettings().reticule)
	{
	case HudReticuleChoice::Full:
		return false;
	case HudReticuleChoice::Compact:
		return true;
	case HudReticuleChoice::Auto:
		break;
	}
	return hudCompactLayout();
}

WzRect hudReticuleRect()
{
	if (!hudCompactReticule())
	{
		return WzRect(RET_X, RET_Y, RET_FORMWIDTH, RET_FORMHEIGHT);
	}
	const int height = static_cast<int>(reticuleBand().height);
	return WzRect(RET_X, RET_Y + RET_FORMHEIGHT - height, reticuleBandWidth(), height);
}

WzRect hudReticuleBandButtonRect(int slot, int width, int height)
{
	const ReticuleBand band = reticuleBand();
	int column = 2;
	int row = 0;
	switch (slot)
	{
	case RETBUT_COMMAND: column = 0; break;
	case RETBUT_FACTORY: column = 1; row = -1; break;
	case RETBUT_INTELMAP: column = 1; row = 1; break;
	case RETBUT_CANCEL: column = 2; break;
	case RETBUT_RESEARCH: column = 3; row = -1; break;
	case RETBUT_DESIGN: column = 3; row = 1; break;
	case RETBUT_BUILD: column = 4; break;
	default: break;
	}
	const float cellX = band.left + column * band.column;
	const float cellY = (band.height - band.hexHeight) / 2.f + row * band.half;
	// The image's own shape, as large as fits the hex's place
	const float scale = (width > 0 && height > 0) ? std::min(band.hexWidth / width, band.hexHeight / height) : 1.f;
	const float w = width * scale;
	const float h = height * scale;
	return WzRect(static_cast<int>(std::lround(cellX + (band.hexWidth - w) / 2.f)), static_cast<int>(std::lround(cellY + (band.hexHeight - h) / 2.f)),
	              static_cast<int>(std::lround(w)), static_cast<int>(std::lround(h)));
}

bool hudCompactHeaderMenu()
{
	return hudCompactLayout() && hudLargerTouchTargets();
}

int hudTouchHeaderGrowth()
{
	return hudLargerTouchTargets() && !hudCompactLayout() ? TOUCH_HEADER_GROWTH : 0;
}

int hudDesignTouchHeaderGrowth()
{
	return hudLargerTouchTargets() ? TOUCH_HEADER_GROWTH : 0;
}

int hudCompactStatsHeaderTop()
{
	// (below the skin's frame)
	return std::max(STAT_SLDY, currentHudSkin().panelTopPadding());
}

int hudCompactStatsHeaderHeight()
{
	const int controls = hudLargerTouchTargets() ? HUD_TOUCH_HEADER_CONTROL_HEIGHT : STATS_HEADER_CONTROLS;
	return hudCompactStatsHeaderTop() + controls + STATS_HEADER_GAP;
}

int hudCompactStatsRows()
{
	// (the column is left of the object row, so it reaches down to the reticule)
	const int bottom = hudReticuleRect().y() - RETICULE_GAP;
	const int availableHeight = bottom - compactTop() - hudCompactStatsHeaderHeight() + STAT_GAP;
	return std::max(1, std::min(hudCompactReticule() ? STATS_MAX_ROWS_RETICULE_BAND : STATS_MAX_ROWS, availableHeight / STATS_ROW));
}

WzRect hudStatsPanelRect()
{
	if (!hudCompactLayout())
	{
		return WzRect(STAT_X, STAT_Y, STAT_WIDTH, STAT_HEIGHT);
	}
	return WzRect(STAT_X, compactTop(), STAT_WIDTH, hudCompactStatsHeaderHeight() + hudCompactStatsRows() * STATS_ROW);
}

WzRect hudGroupsPanelRect()
{
	const WzRect classic(GROUP_BACKX, GROUP_BACKY, GROUP_BACKWIDTH, GROUP_BACKHEIGHT);
	if (!hudCompactLayout())
	{
		return classic;
	}
	return WzRect(classic.x(), classic.bottom() - SLIM_GROUPS_HEIGHT, classic.width(), SLIM_GROUPS_HEIGHT);
}

WzRect hudObjectsPanelRect()
{
	const bool groups = getGroupButtonEnabled();
	int y = OBJ_BACKY - (groups ? 80 : 0);
	if (groups && hudCompactLayout())
	{
		// Down onto the room the slim groups bar leaves
		y += GROUP_BACKHEIGHT - SLIM_GROUPS_HEIGHT;
	}
	return WzRect(OBJ_BACKX, y, OBJ_BACKWIDTH, OBJ_BACKHEIGHT);
}

size_t hudRadarMaxSize()
{
	if (!hudCompactLayout())
	{
		return 0;
	}
	return static_cast<size_t>(static_cast<float>(safeHeight()) * RADAR_MAX_FRACTION);
}

// The panels noted as opening in the stats panel's column, and whether one is in the widget tree
static std::vector<std::weak_ptr<WIDGET>> statsColumnPanels;
static bool statsColumnPanelOpen = false;

void hudNoteStatsColumnPanel(const std::shared_ptr<WIDGET> &panel)
{
	statsColumnPanels.push_back(panel);
}

int hudTransporterButtonX(int classicX)
{
	// Right of the stats panel's column, while a panel is open there
	return (hudCompactLayout() && statsColumnPanelOpen) ? STAT_X + STAT_WIDTH + BASE_GAP : classicX;
}

void hudPlaceTransporterButtons()
{
	// (a panel that's gone, however it was removed, has expired or has no parent)
	bool open = false;
	statsColumnPanels.erase(std::remove_if(statsColumnPanels.begin(), statsColumnPanels.end(),
		[&open](const std::weak_ptr<WIDGET> &weakPanel) {
			const auto panel = weakPanel.lock();
			open = open || (panel != nullptr && panel->parent() != nullptr);
			return panel == nullptr;
		}), statsColumnPanels.end());
	if (open == statsColumnPanelOpen)
	{
		return;
	}
	statsColumnPanelOpen = open;
	if (!hudCompactLayout() || psWScreen == nullptr)
	{
		return;
	}
	for (UDWORD id : { IDTRANTIMER_BUTTON, IDTRANS_LAUNCH })
	{
		if (WIDGET *button = widgGetFromID(psWScreen, id))
		{
			button->callCalcLayout();
		}
	}
}

void hudLayoutSettingsChanged()
{
	if (psWScreen != nullptr)
	{
		const int width = static_cast<int>(pie_GetVideoBufferWidth());
		const int height = static_cast<int>(pie_GetVideoBufferHeight());
		psWScreen->screenSizeDidChange(width, height, width, height);
		resizeRadar(gameWorld.map);
	}
	hudLayoutScreenSizeChanged();
}

void hudLayoutBuilt()
{
	laidOutCompact = hudCompactLayout();
	laidOutLargerTargets = hudLargerTouchTargets();
	laidOutCompactReticule = hudCompactReticule();
}

void hudLayoutScreenSizeChanged()
{
	const bool compact = hudCompactLayout();
	const bool largerTargets = hudLargerTouchTargets();
	const bool compactReticule = hudCompactReticule();
	if (compact != laidOutCompact || largerTargets != laidOutLargerTargets || compactReticule != laidOutCompactReticule)
	{
		laidOutCompact = compact;
		laidOutLargerTargets = largerTargets;
		laidOutCompactReticule = compactReticule;
		hudRequestRebuild();
	}
}
