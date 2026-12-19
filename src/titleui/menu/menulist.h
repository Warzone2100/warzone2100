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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENULIST_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENULIST_H__

/**
 * Scrolling lists and the list-and-detail layout.
 *
 * FadeScrollList: a scrolling list in the skin's way. Modern: rows cut by the ends fade out there (in the shaders),
 * and the overlay scroll bar (3 px, inside the right edge, taking no width, shown while scrolling and under the
 * pointer, and wider near it). Classic: rows cut at the ends, and the always-visible scroll bar. Touch drags scroll
 * it either way. Keyboard and gamepad focus scroll the focused row into view (menuEnsureVisible).
 *
 * ListDetail: a list beside the selected item's details. Where there is no room for both (the Compact layout, or a
 * narrow panel) one shows at a time: choosing an item shows its details, and Back returns to the list.
 */

#include "menuwidgets.h"

class ScrollableListWidget;

class MenuFadeScrollList : public WIDGET
{
public:
	static std::shared_ptr<MenuFadeScrollList> make();

	size_t addItem(const std::shared_ptr<WIDGET> &widget);
	void clear();
	size_t numItems() const;
	std::shared_ptr<WIDGET> getItemAtIdx(size_t index) const;
	void scrollToItem(size_t index);
	void scrollEnsureItemVisible(size_t index);
	/// Space between items (in UI pixels at the Regular size: scaled with the skin)
	void setItemSpacing(int spacing) { itemSpacing = spacing; applied = UINT32_MAX; }
	void setPadding(int top, int bottom) { padTop = top; padBottom = bottom; applied = UINT32_MAX; }
	/// Whether rows cut by the ends fade out where the skin fades them (ex. off for a list that shows whole lines)
	void setFadesEdges(bool value) { fadesEdges = value; applied = UINT32_MAX; }
	const std::shared_ptr<ScrollableListWidget> &list() const { return listWidget; }
	/// Its content's height (for a panel that sizes to its list)
	int32_t idealHeight() override;
	int32_t idealWidth() override;

	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;

private:
	void initialize();
	void applySkin(bool force);
	/// Gives the items their heights for their width (rows' heights come from the skin, a flow row's from its width)
	void measureItems();
	std::shared_ptr<ScrollableListWidget> listWidget;
	int itemSpacing = 2;
	int padTop = 0;
	int padBottom = 0;
	bool fadesEdges = true;
	uint32_t applied = UINT32_MAX;
	const MenuSkin *appliedSkin = nullptr;
	int measuredWidth = -1;
};

class MenuListDetail : public WIDGET
{
public:
	static std::shared_ptr<MenuListDetail> make(const std::shared_ptr<WIDGET> &list, const std::shared_ptr<WIDGET> &detail);

	/// The list's share of the width when both show (0.3 to 0.7)
	void setListFraction(float fraction);
	/// Whether only one pane shows at a time
	bool singlePane() const;
	/// In single-pane mode, show the details (or the list)
	void showDetail(bool value);
	bool showingDetail() const { return detailShown; }
	/// Back in single-pane mode: from the details to the list. False if there was nothing to go back to
	bool back();

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

private:
	void layOut();
	std::shared_ptr<WIDGET> listPane;
	std::shared_ptr<WIDGET> detailPane;
	float listFraction = 0.45f;
	bool detailShown = false;
	uint32_t skinGeneration = UINT32_MAX;
};

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENULIST_H__
