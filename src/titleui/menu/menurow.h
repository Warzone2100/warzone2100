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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUROW_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUROW_H__

/**
 * A list row: an icon, a title and a second line, and at the right a value, a badge, a chevron or a control (a
 * toggle, a stepper...). Hover, pressed, selected and focused states come from the skin. The selected row is lit.
 * In the Compact layout the second line drops (unless kept), so rows keep their touch height in less space.
 */

#include "menuwidgets.h"

class MenuRow : public MenuControl
{
public:
	static std::shared_ptr<MenuRow> make(const WzString &title, const WzString &subtitle = WzString(), nonstd::optional<MenuIcon> icon = nonstd::nullopt);

	void setTitle(const WzString &title);
	void setSubtitle(const WzString &subtitle);
	void setIcon(nonstd::optional<MenuIcon> newIcon) { icon = newIcon; }
	/// The title's font (MenuFont::RowValue unless set)
	void setTitleFont(MenuFont role) { title.setRole(role); }
	/// Text at the right (ex. the current choice)
	void setValue(const WzString &value);
	void setBadge(const WzString &label, MenuTone tone = MenuTone::Accent);
	void setChevron(bool on) { chevron = on; }
	/// A control at the right (ex. a toggle): activating the row activates it, and it takes Left and Right
	void setAccessory(const std::shared_ptr<WIDGET> &widget);
	const std::shared_ptr<WIDGET> &getAccessory() const { return accessory; }
	/// A divider under the row
	void setDivider(bool on) { divider = on; }
	/// The title in the second text color (ex. a label beside the control that holds its value)
	void setTitleMuted(bool on) { titleMuted = on; }
	/// The title in the main menu items' colors (MenuSkin::navTextColor)
	void setNavText(bool on) { navText = on; }
	/// Keep the second line in the Compact layout
	void setKeepSubtitleWhenCompact(bool keep) { keepSubtitleWhenCompact = keep; }
	bool showsSubtitle() const;

	void activate() override;
	bool handleKey(MenuKey key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	void layOutAccessory();
	int accessoryWidth();
	MenuText title{MenuFont::RowValue};
	MenuText subtitle{MenuFont::RowSub};
	MenuText value{MenuFont::Small};
	MenuText badge{MenuFont::Badge};
	MenuTone badgeTone = MenuTone::Accent;
	nonstd::optional<MenuIcon> icon;
	std::shared_ptr<WIDGET> accessory;
	bool chevron = false;
	bool divider = false;
	bool titleMuted = false;
	bool navText = false;
	bool keepSubtitleWhenCompact = false;
	uint32_t skinGeneration = UINT32_MAX;
};

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUROW_H__
