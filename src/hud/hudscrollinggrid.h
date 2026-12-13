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


/** @file
 *  Same-sized items in rows, in a vertically scrolling list that comes to rest on row edges
 *  (the stats panels' Scrolling Panel Lists).
 */

#ifndef __INCLUDED_SRC_HUD_HUDSCROLLINGGRID_H__
#define __INCLUDED_SRC_HUD_HUDSCROLLINGGRID_H__

#include "lib/widget/widget.h"

#include <memory>

class ScrollableListWidget;

class HudScrollingGrid : public WIDGET
{
public:
	/// `columns` items per row
	static std::shared_ptr<HudScrollingGrid> make(size_t columns, int childWidth, int childHeight, int spacingX, int spacingY);

	/// Appends an item, and sets its geometry
	void addWidget(const std::shared_ptr<WIDGET> &widget);
	void removeLastWidget();
	void clear();
	size_t childrenSize() const { return count; }

	/// Scrolls the item at `index` into view, clear of the edge fades
	void scrollToChild(size_t index);
	/// Where it is, or is scrolling to
	uint32_t scrollPosition() const;
	void setScrollPosition(uint32_t position);

	/// Whether the scroll bar flashes the first time the list becomes scrollable (it always does after that)
	void setFlashOnOpen(bool flash);
	/// How many whole rows fit in its height
	int rowsInView() const;

	/// Applies the HUD skin's scroll bar look
	void restyle();

protected:
	HudScrollingGrid() = default;
	void geometryChanged() override;
	void run(W_CONTEXT *psContext) override;

private:
	class Row;

	std::shared_ptr<Row> lastRow() const;

	std::shared_ptr<ScrollableListWidget> list;
	size_t columns = 1;
	int childWidth = 0;
	int childHeight = 0;
	int spacingX = 0;
	int spacingY = 0;
	size_t count = 0;
	bool wasScrollable = false;
	bool flashNext = true;
};

#endif // __INCLUDED_SRC_HUD_HUDSCROLLINGGRID_H__
