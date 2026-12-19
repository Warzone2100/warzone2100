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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUPOPUPS_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUPOPUPS_H__

/**
 * The existing dropdown and popover menu (lib/widget), restyled by the skin: a field-like box with a chevron, the
 * list or menu in the skin's dialog frame, and items lit as rows are.
 */

#include "menuwidgets.h"

#include "lib/widget/dropdown.h"
#include "lib/widget/popovermenu.h"

/// An item for a menu dropdown or popover menu: a label, and an optional icon before it
class MenuPopupItem : public WIDGET
{
public:
	static std::shared_ptr<MenuPopupItem> make(const WzString &label, nonstd::optional<MenuIcon> icon = nonstd::nullopt);
	const WzString &label() const { return text.getText(); }
	/// Draw its own hover (in a popover menu: a dropdown draws it for its items)
	void setDrawsHover(bool value) { drawsHover = value; }
	void setOnClick(const std::function<void ()> &handler) { onClick = handler; }
	/// Show it highlighted, as the keyboard's choice (the popover menu has no keys of its own: the screen that opened
	/// it moves this), and run its click handler for the keyboard
	void setKeyLit(bool value) { keyLit = value; }
	bool isKeyLit() const { return keyLit; }
	void activate();

	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void highlight(W_CONTEXT *psContext) override { hover = true; }
	void highlightLost() override { hover = false; }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	MenuText text{MenuFont::Body};
	nonstd::optional<MenuIcon> icon;
	std::function<void ()> onClick;
	bool drawsHover = false;
	bool hover = false;
	bool keyLit = false;
};

/// A dropdown in the skin's look, with these items (MenuPopupItem)
std::shared_ptr<DropdownWidget> menuMakeDropdown(const std::vector<WzString> &labels, size_t selected = 0);
/// Gives an existing dropdown the skin's look
void menuStyleDropdown(DropdownWidget &dropdown);

/// A popover menu in the skin's look, for MenuPopupItems (setDrawsHover is set for them)
std::shared_ptr<PopoverMenuWidget> menuMakePopoverMenu();
/// Adds an item, and sizes the menu to fit its items (the popover opens at the menu's size)
void menuAddPopoverItem(PopoverMenuWidget &menu, const std::shared_ptr<MenuPopupItem> &item);

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUPOPUPS_H__
