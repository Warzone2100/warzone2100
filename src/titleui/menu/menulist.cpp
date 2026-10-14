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

#include "menulist.h"

#include "lib/widget/scrollablelist.h"

#include <algorithm>
#include <cmath>

// MARK: - MenuFadeScrollList

std::shared_ptr<MenuFadeScrollList> MenuFadeScrollList::make()
{
	auto widget = std::make_shared<MenuFadeScrollList>();
	widget->initialize();
	return widget;
}

void MenuFadeScrollList::initialize()
{
	listWidget = ScrollableListWidget::make();
	listWidget->setBackgroundColor(pal_RGBA(0, 0, 0, 0));
	attach(listWidget);
	applySkin(true);
}

void MenuFadeScrollList::applySkin(bool force)
{
	MenuSkin &skin = currentMenuSkin();
	if (!force && applied == skin.generation() && appliedSkin == &skin)
	{
		return;
	}
	applied = skin.generation();
	appliedSkin = &skin;
	const MenuMetrics &m = skin.metrics();
	const ScrollBarStyle barStyle = skin.scrollbarStyle();
	listWidget->setScrollbarStyle(barStyle);
	if (barStyle == ScrollBarStyle::Overlay)
	{
		listWidget->setScrollbarOverlayLook(skin.scrollbarOverlayLook());
		listWidget->setScrollbarWidth(m.scrollbarHitWidth);
	}
	else
	{
		listWidget->setScrollbarWidth(std::max(8, static_cast<int>(std::lround(12.f * m.scale))));
	}
	if (fadesEdges && skin.fadesListEdges())
	{
		listWidget->setEdgeFades(static_cast<float>(m.fadeTop), static_cast<float>(m.fadeBottom));
	}
	else
	{
		listWidget->setEdgeFades(0.f, 0.f);
	}
	listWidget->setItemSpacing(static_cast<uint32_t>(std::max(0, static_cast<int>(std::lround(static_cast<float>(itemSpacing) * m.scale)))));
	listWidget->setPadding({static_cast<uint32_t>(padTop), 0, static_cast<uint32_t>(padBottom), 0});
	measuredWidth = -1;
}

void MenuFadeScrollList::measureItems()
{
	const MenuSkin &skin = currentMenuSkin();
	const int itemWidth = std::max(0, width() - (skin.scrollbarStyle() == ScrollBarStyle::Overlay ? 0 : listWidget->getScrollbarWidth()));
	if (itemWidth == measuredWidth)
	{
		return;
	}
	measuredWidth = itemWidth;
	for (const auto &item : listWidget->getItems())
	{
		item->setGeometry(item->x(), item->y(), itemWidth, item->height());
		item->setGeometry(item->x(), item->y(), itemWidth, item->idealHeight());
	}
	listWidget->setLayoutDirty();
}

size_t MenuFadeScrollList::addItem(const std::shared_ptr<WIDGET> &widget)
{
	widget->setGeometry(0, 0, width(), widget->height());
	widget->setGeometry(0, 0, width(), widget->idealHeight());
	measuredWidth = -1;
	return listWidget->addItem(widget);
}

void MenuFadeScrollList::clear()
{
	listWidget->clear();
}

size_t MenuFadeScrollList::numItems() const
{
	return listWidget->numItems();
}

std::shared_ptr<WIDGET> MenuFadeScrollList::getItemAtIdx(size_t index) const
{
	return listWidget->getItemAtIdx(index);
}

void MenuFadeScrollList::scrollToItem(size_t index)
{
	listWidget->scrollToItem(index);
}

void MenuFadeScrollList::scrollEnsureItemVisible(size_t index)
{
	listWidget->scrollEnsureItemVisible(index);
}

int32_t MenuFadeScrollList::idealHeight()
{
	applySkin(false);
	return listWidget->idealHeight();
}

int32_t MenuFadeScrollList::idealWidth()
{
	return listWidget->idealWidth();
}

void MenuFadeScrollList::run(W_CONTEXT *)
{
	applySkin(false);
	measureItems();
}

void MenuFadeScrollList::geometryChanged()
{
	// (a spacing or padding set since the last run applies now, as a list shown before it first runs has none yet)
	applySkin(false);
	listWidget->setGeometry(0, 0, width(), height());
	measuredWidth = -1;
	measureItems();
}

// MARK: - MenuListDetail

std::shared_ptr<MenuListDetail> MenuListDetail::make(const std::shared_ptr<WIDGET> &list, const std::shared_ptr<WIDGET> &detail)
{
	auto widget = std::make_shared<MenuListDetail>();
	widget->listPane = list;
	widget->detailPane = detail;
	widget->attach(list);
	widget->attach(detail);
	return widget;
}

void MenuListDetail::setListFraction(float fraction)
{
	listFraction = std::max(0.3f, std::min(0.7f, fraction));
	layOut();
}

bool MenuListDetail::singlePane() const
{
	const MenuSkin &skin = currentMenuSkin();
	return skin.size() == MenuSize::Compact ? width() < 560 : width() < 520;
}

void MenuListDetail::showDetail(bool value)
{
	detailShown = value;
	layOut();
}

bool MenuListDetail::back()
{
	if (singlePane() && detailShown)
	{
		showDetail(false);
		return true;
	}
	return false;
}

void MenuListDetail::layOut()
{
	if (!listPane || !detailPane)
	{
		return;
	}
	const MenuMetrics &m = currentMenuSkin().metrics();
	if (singlePane())
	{
		listPane->setGeometry(0, 0, width(), height());
		detailPane->setGeometry(0, 0, width(), height());
		listPane->show(!detailShown);
		detailPane->show(detailShown);
		return;
	}
	const int gap = m.gap + m.gap / 2;
	const int listW = static_cast<int>(std::lround(static_cast<float>(width() - gap) * listFraction));
	listPane->setGeometry(0, 0, listW, height());
	detailPane->setGeometry(listW + gap, 0, width() - listW - gap, height());
	listPane->show();
	detailPane->show();
}

void MenuListDetail::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut();
	}
}

void MenuListDetail::display(int xOffset, int yOffset)
{
	if (detailPane && detailPane->visible())
	{
		// The details on a card
		currentMenuSkin().drawCard(WzRect(xOffset + x() + detailPane->x(), yOffset + y() + detailPane->y(), detailPane->width(), detailPane->height()), MenuState());
	}
}

void MenuListDetail::geometryChanged()
{
	layOut();
}
