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


#include "hudscrollinggrid.h"

#include "hudsettings.h"
#include "hudskin.h"

#include "lib/widget/cliprect.h"
#include "lib/widget/scrollablelist.h"

#include <algorithm>

static constexpr int CLASSIC_SCROLLBAR_WIDTH = 8;	///< for a skin without the overlay scroll bar
static constexpr float EDGE_FADE = 12.f;
/// The overlay thumb at rest, in the room right of the rows
static constexpr float REST_OPACITY = 0.5f;
static constexpr float REST_WIDTH = 2.5f;
static constexpr float EDGE_INSET = 1.f;

/// A row of items, left-aligned
class HudScrollingGrid::Row : public WIDGET
{
public:
	Row(int childWidth, int childHeight, int spacingX)
		: childWidth(childWidth), childHeight(childHeight), spacingX(spacingX) {}

	void layoutItems()
	{
		const auto &items = children();
		for (size_t i = 0; i < items.size(); ++i)
		{
			items[i]->setGeometry(static_cast<int>(i) * (childWidth + spacingX), 0, childWidth, childHeight);
		}
	}

	// Rows out of view don't run (as a paged list's hidden pages don't)
	void runRecursive(W_CONTEXT *psContext) override
	{
		auto view = std::dynamic_pointer_cast<ClipRectWidget>(parent());
		if (view != nullptr)
		{
			const int top = static_cast<int>(view->getTopOffset());
			if (y() + height() <= top || y() >= top + view->height())
			{
				return;
			}
		}
		WIDGET::runRecursive(psContext);
	}

protected:
	void geometryChanged() override
	{
		layoutItems();
	}

private:
	const int childWidth;
	const int childHeight;
	const int spacingX;
};

std::shared_ptr<HudScrollingGrid> HudScrollingGrid::make(size_t columns, int childWidth, int childHeight, int spacingX, int spacingY)
{
	class make_shared_enabler: public HudScrollingGrid {};
	auto grid = std::make_shared<make_shared_enabler>();
	grid->columns = std::max<size_t>(columns, 1);
	grid->childWidth = childWidth;
	grid->childHeight = childHeight;
	grid->spacingX = spacingX;
	grid->spacingY = spacingY;
	grid->list = ScrollableListWidget::make();
	grid->attach(grid->list);
	grid->list->setItemSpacing(static_cast<uint32_t>(std::max(spacingY, 0)));
	grid->list->setEdgeFades(EDGE_FADE, EDGE_FADE);
	grid->list->setEdgeFadesOnCutItems(true);
	grid->list->setSettleOnItems(true);
	grid->restyle();
	return grid;
}

void HudScrollingGrid::restyle()
{
	// (an overlay bar ignores this)
	list->setScrollbarWidth(CLASSIC_SCROLLBAR_WIDTH);
	hudStyleScrollableList(*list);
	if (list->getScrollbarStyle() == ScrollBarStyle::Overlay)
	{
		ScrollBarOverlayLook look = currentHudSkin().scrollbarOverlayLook();
		look.restOpacity = REST_OPACITY;
		look.restWidth = REST_WIDTH;
		look.edgeInset = EDGE_INSET;
		if (hudReduceMotion())
		{
			look.fadeMs = 0;
		}
		list->setScrollbarOverlayLook(look);
	}
	list->setAnimateScrolling(!hudReduceMotion());
	list->setLayoutDirty();
}

void HudScrollingGrid::setFlashOnOpen(bool flash)
{
	flashNext = flash;
}

void HudScrollingGrid::run(W_CONTEXT *)
{
	const bool scrollable = list->isScrollable();
	if (scrollable && !wasScrollable)
	{
		if (flashNext)
		{
			list->flashScrollbar();
		}
		flashNext = true;
	}
	wasScrollable = scrollable;
}

int HudScrollingGrid::rowsInView() const
{
	const int pitch = std::max(childHeight + spacingY, 1);
	return std::max(1, (list->height() + spacingY) / pitch);
}

void HudScrollingGrid::geometryChanged()
{
	list->setGeometry(0, 0, width(), height());
}

std::shared_ptr<HudScrollingGrid::Row> HudScrollingGrid::lastRow() const
{
	if (list->numItems() == 0)
	{
		return nullptr;
	}
	return std::static_pointer_cast<Row>(list->getItemAtIdx(list->numItems() - 1));
}

void HudScrollingGrid::addWidget(const std::shared_ptr<WIDGET> &widget)
{
	auto row = lastRow();
	if (row == nullptr || row->children().size() >= columns)
	{
		row = std::make_shared<Row>(childWidth, childHeight, spacingX);
		row->setGeometry(0, 0, width(), childHeight);
		list->addItem(row);
	}
	row->attach(widget);
	row->layoutItems();
	++count;
}

void HudScrollingGrid::removeLastWidget()
{
	auto row = lastRow();
	if (row == nullptr || row->children().empty())
	{
		return;
	}
	row->detach(row->children().back());
	--count;
	if (row->children().empty())
	{
		row->parent()->detach(row);
		list->setLayoutDirty();
		// Clamps the position to the shorter list
		list->setScrollPosition(list->getScrollPosition());
	}
}

void HudScrollingGrid::clear()
{
	list->clear();
	count = 0;
}

void HudScrollingGrid::scrollToChild(size_t index)
{
	const size_t rowIndex = index / columns;
	if (rowIndex >= list->numItems())
	{
		return;
	}
	// (the rows are all the same height, so their positions are known before the list lays them out)
	const int64_t pitch = childHeight + spacingY;
	const int64_t rowTop = static_cast<int64_t>(rowIndex) * pitch;
	const int64_t position = list->targetScrollPosition();
	const int64_t lastRowShown = position + (rowsInView() - 1) * pitch;
	int64_t target = position;
	if (rowTop < position)
	{
		target = rowTop;
	}
	else if (rowTop > lastRowShown)
	{
		target = rowTop - (rowsInView() - 1) * pitch;
	}
	if (target != position)
	{
		list->scrollToPosition(static_cast<uint32_t>(std::max<int64_t>(target, 0)));
	}
}

uint32_t HudScrollingGrid::scrollPosition() const
{
	return list->targetScrollPosition();
}

void HudScrollingGrid::setScrollPosition(uint32_t position)
{
	list->setScrollPosition(position);
}
