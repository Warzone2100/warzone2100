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

#include "hudwindow.h"

#include "hudskin.h"

#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/textdraw.h"

#include <cmath>

bool hudWindowSkinned()
{
	return currentHudSkin().id() != HudSkinId::Classic;
}

void hudDrawWindowFrame(const WzRect &rect)
{
	HudSkin &skin = currentHudSkin();
	PIELIGHT backing = skin.colors().panelBackgroundBottom;
	backing.byte.a = 255;
	pie_DrawRoundedBox(static_cast<float>(rect.x()), static_cast<float>(rect.y()), static_cast<float>(rect.right()),
	                   static_cast<float>(rect.bottom()), backing, skin.metrics().panelRadius);
	skin.drawPanelFrame(rect, rect);
}

void hudDrawWindowTitleBar(const WzRect &bar, WzText &title, int titleX)
{
	HudSkin &skin = currentHudSkin();
	const float center = static_cast<float>(bar.y()) + static_cast<float>(bar.height()) / 2.f;
	title.render(static_cast<float>(titleX), std::round(center - static_cast<float>(title.lineSize()) / 2.f - static_cast<float>(title.aboveBase())), skin.colors().textPrimary);
	// (the intelligence screen's divider)
	pie_UniTransBoxFill(static_cast<float>(bar.x()), static_cast<float>(bar.bottom() - 1), static_cast<float>(bar.right()),
	                    static_cast<float>(bar.bottom()), pal_RGBA(120, 150, 190, 48));
}

WzRect hudWindowCloseRect(int barWidth, int barHeight)
{
	return WzRect(barWidth - HUD_WINDOW_CLOSE_SIZE - HUD_WINDOW_PAD_X, (barHeight - HUD_WINDOW_CLOSE_SIZE) / 2, HUD_WINDOW_CLOSE_SIZE, HUD_WINDOW_CLOSE_SIZE);
}

void hudDrawWindowCloseButton(const WzRect &rect, bool highlighted)
{
	currentHudSkin().drawCloseButton(rect.x(), rect.y(), rect.width(), rect.height(), highlighted);
}
