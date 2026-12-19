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

#include "mapbrowserwidgets.h"
#include "mapthumbnailcache.h"
#include "menu/menukeyhints.h"
#include "menu/menulist.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/scrollablelist.h"

#include <algorithm>
#include <cmath>

static WzRect screenRectOf(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

static int scaledPx(float px, const MenuSkin &skin)
{
	return static_cast<int>(std::lround(px * skin.metrics().scale));
}

WzString mapBrowserTilesetName(MAP_TILESET tileset)
{
	switch (tileset)
	{
	case MAP_TILESET::ARIZONA: return _("Arizona");
	case MAP_TILESET::URBAN: return _("Urban");
	case MAP_TILESET::ROCKIES: return _("Rockies");
	}
	return WzString();
}

WzString mapBrowserSizeName(MapSizeFilter size)
{
	switch (size)
	{
	case MapSizeFilter::Any: break;
	case MapSizeFilter::Tiny: return _("Tiny");
	case MapSizeFilter::Small: return _("Small");
	case MapSizeFilter::Medium: return _("Medium");
	case MapSizeFilter::Large: return _("Large");
	}
	return WzString();
}

WzString mapBrowserFileSize(uint64_t bytes)
{
	if (bytes >= 1024 * 1024)
	{
		return WzString::fromUtf8(astringf(_("%.1f MB"), static_cast<double>(bytes) / (1024.0 * 1024.0)));
	}
	return WzString::fromUtf8(astringf(_("%u KB"), static_cast<unsigned>((bytes + 1023) / 1024)));
}

void mapBrowserDrawThumbnail(MenuSkin &skin, const std::string &key, const WzRect &rect, bool unknown, MenuText &questionMark)
{
	pie_UniTransBoxFill(rect.left(), rect.top(), rect.right(), rect.bottom(), skin.colors().wellSolid);
	unsigned w = 0;
	unsigned h = 0;
	gfx_api::texture *texture = unknown ? nullptr : MapThumbnailCache::instance().texture(key, w, h);
	if (texture == nullptr || w == 0 || h == 0)
	{
		questionMark.drawCentered(skin, rect, skin.colors().label);
		return;
	}
	// Fitted, keeping the map's proportions
	const float scale = std::min(static_cast<float>(rect.width()) / static_cast<float>(w), static_cast<float>(rect.height()) / static_cast<float>(h));
	const float dw = static_cast<float>(w) * scale;
	const float dh = static_cast<float>(h) * scale;
	const int dx = rect.x() + static_cast<int>(std::lround((static_cast<float>(rect.width()) - dw) / 2.f));
	const int dy = rect.y() + static_cast<int>(std::lround((static_cast<float>(rect.height()) - dh) / 2.f));
	iV_DrawTextureTinted(*texture, Vector2f(static_cast<float>(dx), static_cast<float>(dy)), Vector2f(dw, dh), WZCOL_WHITE);
}

// MARK: - MapSourceTabs

std::shared_ptr<MapSourceTabs> MapSourceTabs::make()
{
	return std::make_shared<MapSourceTabs>();
}

void MapSourceTabs::setTab(size_t index, const WzString &label, MenuIcon icon)
{
	ASSERT_OR_RETURN(, index < tabs.size(), "Bad tab %zu", index);
	tabs[index].label.setText(label);
	tabs[index].icon = icon;
}

void MapSourceTabs::setCount(size_t index, const WzString &count)
{
	ASSERT_OR_RETURN(, index < tabs.size(), "Bad tab %zu", index);
	tabs[index].count.setText(count);
}

void MapSourceTabs::setSelectedIndex(size_t index, bool notify)
{
	if (index >= tabs.size() || index == selectedIndex)
	{
		return;
	}
	selectedIndex = index;
	if (notify && onChange)
	{
		onChange(*this, index);
	}
}

int MapSourceTabs::tabWidth(Tab &tab, const MenuSkin &skin)
{
	const MenuMetrics &m = skin.metrics();
	int w = 2 * m.tabPadX + m.smallIconSize + m.gap * 3 / 4 + tab.label.naturalWidth(skin);
	if (!tab.count.empty())
	{
		w += m.gap / 2 + tab.count.naturalWidth(skin);
	}
	return w;
}

std::array<WzRect, 2> MapSourceTabs::tabRects()
{
	const MenuSkin &skin = currentMenuSkin();
	const int gap = skin.metrics().gap / 2;
	const int w0 = tabWidth(tabs[0], skin);
	const int w1 = tabWidth(tabs[1], skin);
	const int total = w0 + gap + w1;
	// (squeezed evenly when there isn't room)
	const float k = total > width() ? static_cast<float>(width() - gap) / static_cast<float>(w0 + w1) : 1.f;
	const int a = static_cast<int>(static_cast<float>(w0) * k);
	const int b = static_cast<int>(static_cast<float>(w1) * k);
	const int x0 = std::max(0, width() - (a + gap + b));
	return {WzRect(x0, 0, a, height()), WzRect(x0 + a + gap, 0, b, height())};
}

int MapSourceTabs::tabAt(int localX, int localY)
{
	const auto rects = tabRects();
	for (size_t i = 0; i < rects.size(); ++i)
	{
		if (rects[i].contains(localX, localY))
		{
			return static_cast<int>(i);
		}
	}
	return -1;
}

bool MapSourceTabs::handleKey(MenuKey key)
{
	if (key == MenuKey::Left && selectedIndex > 0)
	{
		setSelectedIndex(selectedIndex - 1, true);
		return true;
	}
	if (key == MenuKey::Right && selectedIndex + 1 < tabs.size())
	{
		setSelectedIndex(selectedIndex + 1, true);
		return true;
	}
	if (key == MenuKey::Activate)
	{
		setSelectedIndex(1 - selectedIndex, true);
		return true;
	}
	return false;
}

void MapSourceTabs::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
	pressedIndex = pressed ? tabAt(psContext->mx - x(), psContext->my - y()) : -1;
}

void MapSourceTabs::released(W_CONTEXT *psContext, WIDGET_KEY)
{
	if (pressed && pressedIndex >= 0 && tabAt(psContext->mx - x(), psContext->my - y()) == pressedIndex)
	{
		setSelectedIndex(static_cast<size_t>(pressedIndex), true);
	}
	pressed = false;
	pressedIndex = -1;
}

void MapSourceTabs::run(W_CONTEXT *psContext)
{
	hoverIndex = hover ? tabAt(psContext->mx - x(), psContext->my - y()) : -1;
}

void MapSourceTabs::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = screenRectOf(*this, xOffset, yOffset);
	const auto rects = tabRects();
	for (size_t i = 0; i < tabs.size(); ++i)
	{
		const WzRect tab(rect.x() + rects[i].x(), rect.y() + rects[i].y(), rects[i].width(), rects[i].height());
		MenuState state;
		state.selected = i == selectedIndex;
		state.hover = static_cast<int>(i) == hoverIndex;
		state.pressed = pressed && static_cast<int>(i) == pressedIndex;
		skin.drawTab(tab, state);
		const PIELIGHT textColour = state.selected ? skin.colors().text : skin.colors().text2;
		int x = tab.x() + m.tabPadX;
		const int iconY = tab.y() + (tab.height() - m.smallIconSize) / 2;
		skin.drawIcon(tabs[i].icon, WzRect(x, iconY, m.smallIconSize, m.smallIconSize), state.selected ? skin.colors().accentText : skin.colors().text2);
		x += m.smallIconSize + m.gap * 3 / 4;
		const int labelW = std::min(tabs[i].label.naturalWidth(skin), tab.right() - m.tabPadX - x);
		tabs[i].label.drawLeft(skin, WzRect(x, tab.y(), labelW, tab.height()), textColour);
		x += labelW + m.gap / 2;
		if (!tabs[i].count.empty() && x < tab.right() - m.tabPadX)
		{
			tabs[i].count.drawLeft(skin, WzRect(x, tab.y(), tab.right() - m.tabPadX - x, tab.height()), skin.colors().label);
		}
		if (focused && i == selectedIndex)
		{
			skin.drawFocusRing(tab, MenuShapeKind::Button);
		}
	}
}

int32_t MapSourceTabs::idealWidth()
{
	const MenuSkin &skin = currentMenuSkin();
	return tabWidth(tabs[0], skin) + skin.metrics().gap / 2 + tabWidth(tabs[1], skin);
}

int32_t MapSourceTabs::idealHeight()
{
	return currentMenuSkin().metrics().buttonHeight;
}

// MARK: - MapViewToggle

std::shared_ptr<MapViewToggle> MapViewToggle::make()
{
	return std::make_shared<MapViewToggle>();
}

void MapViewToggle::setGrid(bool value, bool notify)
{
	if (value == grid)
	{
		return;
	}
	grid = value;
	if (notify && onChange)
	{
		onChange(*this, grid);
	}
}

int MapViewToggle::segmentAt(int localX) const
{
	if (localX < 0 || localX >= width())
	{
		return -1;
	}
	return localX < width() / 2 ? 0 : 1;
}

bool MapViewToggle::handleKey(MenuKey key)
{
	if ((key == MenuKey::Left && grid) || (key == MenuKey::Right && !grid))
	{
		setGrid(!grid, true);
		return true;
	}
	if (key == MenuKey::Activate)
	{
		activate();
		return true;
	}
	return false;
}

void MapViewToggle::activate()
{
	setGrid(!grid, true);
}

void MapViewToggle::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
	pressedIndex = pressed ? segmentAt(psContext->mx - x()) : -1;
}

void MapViewToggle::released(W_CONTEXT *psContext, WIDGET_KEY)
{
	if (pressed && pressedIndex >= 0 && segmentAt(psContext->mx - x()) == pressedIndex)
	{
		setGrid(pressedIndex == 1, true);
	}
	pressed = false;
	pressedIndex = -1;
}

void MapViewToggle::run(W_CONTEXT *psContext)
{
	hoverIndex = hover ? segmentAt(psContext->mx - x()) : -1;
}

void MapViewToggle::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = screenRectOf(*this, xOffset, yOffset);
	skin.drawSegmentTrack(rect);
	const int inset = m.segmentInset;
	const int segW = (rect.width() - 2 * inset) / 2;
	for (int i = 0; i < 2; ++i)
	{
		const WzRect seg(rect.x() + inset + i * segW, rect.y() + inset, segW, rect.height() - 2 * inset);
		MenuState state;
		state.selected = (i == 1) == grid;
		state.hover = i == hoverIndex;
		state.pressed = pressed && i == pressedIndex;
		skin.drawSegment(seg, state);
		const int icon = m.smallIconSize;
		skin.drawIcon(i == 0 ? MenuIcon::List : MenuIcon::Grid, WzRect(seg.x() + (seg.width() - icon) / 2, seg.y() + (seg.height() - icon) / 2, icon, icon), state.selected ? skin.colors().text : skin.colors().text2);
	}
	drawFocus(rect);
}

int32_t MapViewToggle::idealWidth()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return 2 * (m.smallIconSize + 2 * m.segmentPadX * 3 / 4) + 2 * m.segmentInset;
}

int32_t MapViewToggle::idealHeight()
{
	return currentMenuSkin().metrics().chipHeight;
}

// MARK: - MapStarButton

std::shared_ptr<MapStarButton> MapStarButton::make()
{
	return std::make_shared<MapStarButton>();
}

void MapStarButton::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = screenRectOf(*this, xOffset, yOffset);
	const MenuState state = menuState();
	skin.drawButton(rect, MenuButtonKind::Secondary, state);
	const int icon = skin.metrics().iconSize * 4 / 5;
	const WzRect iconRect(rect.x() + (rect.width() - icon) / 2, rect.y() + (rect.height() - icon) / 2, icon, icon);
	skin.drawIcon(on ? MenuIcon::StarFilled : MenuIcon::Star, iconRect, on ? skin.colors().gold : skin.buttonTextColor(MenuButtonKind::Secondary, state));
	drawFocus(rect);
}

int32_t MapStarButton::idealWidth()
{
	return currentMenuSkin().metrics().buttonHeight;
}

int32_t MapStarButton::idealHeight()
{
	return currentMenuSkin().metrics().buttonHeight;
}

std::string MapStarButton::getTip()
{
	return on ? _("Unstar this map") : _("Star this map");
}

// MARK: - MapListView

std::shared_ptr<MapListView> MapListView::make(const std::weak_ptr<MapListDelegate> &delegate)
{
	auto view = std::make_shared<MapListView>();
	view->delegate = delegate;
	view->questionMark.setText("?");
	view->menuAnchor = std::make_shared<WIDGET>();
	view->menuAnchor->setTransparentToMouse(true);
	view->menuAnchor->hide();
	view->attach(view->menuAnchor);
	return view;
}

MapListView::Geometry MapListView::geometryFor(const MenuSkin &skin) const
{
	const MenuMetrics &m = skin.metrics();
	Geometry g;
	g.gap = m.gap;
	g.rowHeight = skin.size() == MenuSize::Compact ? m.rowHeight : std::max(m.rowHeight, scaledPx(54.f, skin));
	if (grid)
	{
		const int minCard = skin.size() == MenuSize::Large ? scaledPx(170.f, skin) : scaledPx(150.f, skin);
		g.columns = std::max(1, (width() + g.gap) / (minCard + g.gap));
		g.cardWidth = std::max(1, (width() - (g.columns - 1) * g.gap) / g.columns);
		const int pad = std::max(4, scaledPx(7.f, skin));
		const int textH = iV_GetTextLineSize(skin.font(MenuFont::BodyBold)) + iV_GetTextLineSize(skin.font(MenuFont::Small));
		g.cardHeight = (g.cardWidth - 2 * pad) + pad + textH + pad;
	}
	return g;
}

WzRect MapListView::itemRect(size_t index) const
{
	const Geometry g = geometryFor(currentMenuSkin());
	if (!grid)
	{
		return WzRect(0, static_cast<int>(index) * g.rowHeight, width(), g.rowHeight);
	}
	const int column = static_cast<int>(index % static_cast<size_t>(g.columns));
	const int row = static_cast<int>(index / static_cast<size_t>(g.columns));
	return WzRect(column * (g.cardWidth + g.gap), row * (g.cardHeight + g.gap), g.cardWidth, g.cardHeight);
}

int32_t MapListView::idealHeight()
{
	if (itemCount == 0)
	{
		return 1;
	}
	const Geometry g = geometryFor(currentMenuSkin());
	if (!grid)
	{
		return static_cast<int32_t>(itemCount) * g.rowHeight;
	}
	const int rows = static_cast<int>((itemCount + static_cast<size_t>(g.columns) - 1) / static_cast<size_t>(g.columns));
	return rows * g.cardHeight + std::max(0, rows - 1) * g.gap;
}

int32_t MapListView::idealWidth()
{
	return width();
}

std::pair<size_t, size_t> MapListView::visibleRange() const
{
	if (itemCount == 0)
	{
		return {0, 0};
	}
	int top = 0;
	int viewHeight = height();
	if (auto list = scrollList.lock())
	{
		top = static_cast<int>(list->list()->getScrollPosition());
		viewHeight = list->height();
	}
	const Geometry g = geometryFor(currentMenuSkin());
	const int stride = grid ? g.cardHeight + g.gap : g.rowHeight;
	const size_t perRow = grid ? static_cast<size_t>(g.columns) : 1;
	const size_t firstRow = static_cast<size_t>(std::max(0, top / std::max(1, stride)));
	const size_t lastRow = static_cast<size_t>(std::max(0, (top + viewHeight) / std::max(1, stride))) + 1;
	return {std::min(itemCount, firstRow * perRow), std::min(itemCount, lastRow * perRow)};
}

nonstd::optional<size_t> MapListView::itemAt(int localX, int localY) const
{
	if (localX < 0 || localY < 0 || localX >= width())
	{
		return nonstd::nullopt;
	}
	const Geometry g = geometryFor(currentMenuSkin());
	size_t index = 0;
	if (!grid)
	{
		index = static_cast<size_t>(localY / std::max(1, g.rowHeight));
	}
	else
	{
		const int column = localX / (g.cardWidth + g.gap);
		const int row = localY / (g.cardHeight + g.gap);
		if (column >= g.columns || localX - column * (g.cardWidth + g.gap) >= g.cardWidth || localY - row * (g.cardHeight + g.gap) >= g.cardHeight)
		{
			return nonstd::nullopt;
		}
		index = static_cast<size_t>(row) * static_cast<size_t>(g.columns) + static_cast<size_t>(column);
	}
	if (index >= itemCount)
	{
		return nonstd::nullopt;
	}
	return index;
}

WzRect MapListView::starRect(const WzRect &item) const
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (grid)
	{
		const int pad = std::max(4, scaledPx(7.f, skin));
		const int size = std::max(m.smallIconSize, scaledPx(20.f, skin));
		return WzRect(item.x() + pad, item.y() + pad, size, size);
	}
	const int size = std::max(m.smallIconSize, m.rowHeightOneLine / 2) + 8;
	const int x = item.right() - m.rowPadX - rightColumnWidth(skin) - m.rowGap - size;
	return WzRect(x, item.y() + (item.height() - size) / 2, size, size);
}

int MapListView::rightColumnWidth(const MenuSkin &skin) const
{
	if (rightColumnGeneration != skin.generation())
	{
		rightColumnGeneration = skin.generation();
		const std::string widest = astringf("10 %s", npgettext("map browser", "player", "players", 10));
		rightColumn = std::max(scaledPx(70.f, skin), static_cast<int>(iV_GetTextWidth(widest.c_str(), skin.font(MenuFont::Small))) + skin.metrics().gap);
	}
	return rightColumn;
}

bool MapListView::inStar(size_t index, int localX, int localY) const
{
	return starRect(itemRect(index)).contains(localX, localY);
}

void MapListView::setGrid(bool value)
{
	if (grid == value)
	{
		return;
	}
	grid = value;
	texts.clear();
	updateHeight();
}

void MapListView::updateHeight()
{
	auto list = scrollList.lock();
	if (!list || width() <= 0)
	{
		return;
	}
	const int h = idealHeight();
	if (h != height())
	{
		setGeometry(x(), y(), width(), h);
		list->list()->setLayoutDirty();
	}
}

void MapListView::setCount(size_t count)
{
	itemCount = count;
	texts.clear();
	if (litIndex && *litIndex >= count)
	{
		litIndex = nonstd::nullopt;
	}
	hoverIndex = nonstd::nullopt;
	pressedIndex = nonstd::nullopt;
	updateHeight();
}

void MapListView::setLit(nonstd::optional<size_t> index, bool scrollIntoView)
{
	if (index && *index >= itemCount)
	{
		index = nonstd::nullopt;
	}
	litIndex = index;
	if (scrollIntoView)
	{
		scrollToLit();
	}
}

void MapListView::scrollToLit()
{
	auto list = scrollList.lock();
	if (!list || !litIndex)
	{
		return;
	}
	const WzRect item = itemRect(*litIndex);
	const int top = static_cast<int>(list->list()->getScrollPosition());
	const int viewHeight = list->height();
	const MenuMetrics &m = currentMenuSkin().metrics();
	// (clear of the edge fades)
	const int fadeTop = currentMenuSkin().fadesListEdges() ? m.fadeTop / 2 : 0;
	const int fadeBottom = currentMenuSkin().fadesListEdges() ? m.fadeBottom / 2 : 0;
	if (item.height() + fadeTop + fadeBottom > viewHeight)
	{
		// (a list hardly taller than a card: the card in the middle, as whole as it can be)
		list->list()->setScrollPosition(static_cast<uint32_t>(std::max(0, item.top() - (viewHeight - item.height()) / 2)));
	}
	else if (item.top() - fadeTop < top)
	{
		list->list()->setScrollPosition(static_cast<uint32_t>(std::max(0, item.top() - fadeTop)));
	}
	else if (item.bottom() + fadeBottom > top + viewHeight)
	{
		list->list()->setScrollPosition(static_cast<uint32_t>(std::max(0, item.bottom() + fadeBottom - viewHeight)));
	}
}

void MapListView::moveLit(int by)
{
	if (itemCount == 0)
	{
		return;
	}
	const int from = litIndex ? static_cast<int>(*litIndex) : (by > 0 ? -1 : static_cast<int>(itemCount));
	const int to = std::max(0, std::min(static_cast<int>(itemCount) - 1, from + by));
	setLit(static_cast<size_t>(to), true);
	if (auto strong = delegate.lock())
	{
		strong->mapListLitChanged(static_cast<size_t>(to));
	}
}

bool MapListView::handleKey(MenuKey key)
{
	if (itemCount == 0)
	{
		return false;
	}
	const Geometry g = geometryFor(currentMenuSkin());
	const int lit = litIndex ? static_cast<int>(*litIndex) : -1;
	const int columns = grid ? g.columns : 1;
	switch (key)
	{
	case MenuKey::Up:
		if (lit < 0 || lit - columns < 0)
		{
			// (at the top, the focus moves on)
			return false;
		}
		moveLit(-columns);
		return true;
	case MenuKey::Down:
		if (lit >= 0 && lit + columns >= static_cast<int>(itemCount))
		{
			return false;
		}
		moveLit(lit < 0 ? 1 : columns);
		return true;
	case MenuKey::Left:
		if (!grid || lit <= 0 || lit % columns == 0)
		{
			return false;
		}
		moveLit(-1);
		return true;
	case MenuKey::Right:
		if (!grid || lit < 0 || lit % columns == columns - 1 || lit + 1 >= static_cast<int>(itemCount))
		{
			return false;
		}
		moveLit(1);
		return true;
	case MenuKey::Activate:
		activate();
		return true;
	}
	return false;
}

void MapListView::activate()
{
	if (!litIndex)
	{
		moveLit(1);
		return;
	}
	if (auto strong = delegate.lock())
	{
		strong->mapListActivated(*litIndex, false);
	}
}

void MapListView::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	const int lx = psContext->mx - x();
	const int ly = psContext->my - y();
	if (key == WKEY_SECONDARY)
	{
		secondaryIndex = itemAt(lx, ly);
		return;
	}
	MenuControl::clicked(psContext, key);
	pressedIndex = pressed ? itemAt(lx, ly) : nonstd::nullopt;
	pressedOnStar = pressedIndex && inStar(*pressedIndex, lx, ly);
	touchPressAt = (pressedIndex && inputLastPointerInputWasTouch()) ? std::max<uint32_t>(1, wzGetTicks()) : 0;
	touchPressPos = Vector2i(mouseX(), mouseY());
}

void MapListView::requestMenu(size_t index, int localX, int localY)
{
	auto strong = delegate.lock();
	if (!strong)
	{
		return;
	}
	if (litIndex != index)
	{
		litIndex = index;
		strong->mapListLitChanged(index);
	}
	menuAnchor->setGeometry(localX, localY, 1, 1);
	strong->mapListMenuRequested(index, menuAnchor);
}

void MapListView::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
	const int lx = psContext->mx - x();
	const int ly = psContext->my - y();
	const auto index = itemAt(lx, ly);
	touchPressAt = 0;
	if (key == WKEY_SECONDARY)
	{
		if (secondaryIndex && index == secondaryIndex)
		{
			requestMenu(*index, lx, ly);
		}
		secondaryIndex = nonstd::nullopt;
		return;
	}
	auto strong = delegate.lock();
	if (pressed && pressedIndex && index == pressedIndex && strong)
	{
		const size_t i = *index;
		const uint32_t now = wzGetTicks();
		if (pressedOnStar && inStar(i, lx, ly))
		{
			strong->mapListStarClicked(i);
		}
		else if (choosesOnClick)
		{
			lastReleaseIndex = nonstd::nullopt;
			if (litIndex != index)
			{
				litIndex = index;
				strong->mapListLitChanged(i);
			}
			strong->mapListActivated(i, true);
		}
		else if (lastReleaseIndex == index && litIndex == index && now - lastReleaseAt < 400)
		{
			lastReleaseIndex = nonstd::nullopt;
			strong->mapListActivated(i, false);
		}
		else
		{
			lastReleaseAt = now;
			lastReleaseIndex = index;
			if (litIndex != index)
			{
				litIndex = index;
				strong->mapListLitChanged(i);
			}
		}
	}
	pressed = false;
	pressedIndex = nonstd::nullopt;
	pressedOnStar = false;
}

void MapListView::run(W_CONTEXT *psContext)
{
	const int lx = psContext->mx - x();
	const int ly = psContext->my - y();
	hoverIndex = hover ? itemAt(lx, ly) : nonstd::nullopt;
	hoverOnStar = hoverIndex && inStar(*hoverIndex, lx, ly);
	// A touch held on a map opens its menu (a drag that scrolls the list takes the press away first)
	static constexpr uint32_t TOUCH_MENU_DELAY_MS = 500;
	const int touchSlop = std::max(6, currentMenuSkin().metrics().gap);
	if (touchPressAt != 0 && (std::abs(mouseX() - touchPressPos.x) > touchSlop || std::abs(mouseY() - touchPressPos.y) > touchSlop))
	{
		touchPressAt = 0;
	}
	if (touchPressAt != 0 && pressed && pressedIndex && !pressedOnStar && wzGetTicks() - touchPressAt >= TOUCH_MENU_DELAY_MS)
	{
		const size_t index = *pressedIndex;
		touchPressAt = 0;
		pressed = false;
		pressedIndex = nonstd::nullopt;
		if (itemAt(lx, ly) == index)
		{
			requestMenu(index, lx, ly);
		}
	}
	else if (!pressed)
	{
		touchPressAt = 0;
	}
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration || width() != laidOutWidth)
	{
		skinGeneration = skin.generation();
		laidOutWidth = width();
		// (the rows' heights or the grid's columns may have changed)
		updateHeight();
	}
	if (isFocused() && !wasFocused)
	{
		// (gaining the focus scrolled the list to its top, as for any control: the highlighted map comes back in view)
		scrollToLit();
	}
	wasFocused = isFocused();
	// Thumbnails for the maps in view (and the next screenful), nearest first
	auto strong = delegate.lock();
	if (!strong)
	{
		return;
	}
	const auto range = visibleRange();
	const size_t ahead = std::min(itemCount, range.second + (range.second - range.first));
	for (size_t i = range.first; i < ahead; ++i)
	{
		const MapBrowserEntry &entry = strong->mapListEntry(i);
		if (!MapThumbnailCache::instance().known(strong->mapListThumbnailKey(entry, grid)))
		{
			strong->mapListNeedsThumbnail(i, grid);
		}
	}
}

void MapListView::geometryChanged()
{
	laidOutWidth = -1;
}

MapListView::ItemTexts &MapListView::textsFor(size_t index, const MapBrowserEntry &entry)
{
	ItemTexts &t = texts[index];
	if (t.revision == textRevision && t.displayName == entry.displayName && t.hashHex == entry.hashHex)
	{
		return t;
	}
	t.revision = textRevision;
	t.displayName = entry.displayName;
	t.hashHex = entry.hashHex;
	t.name.setText(entry.displayName);
	WzString sub;
	if (grid)
	{
		if (entry.detailsKnown && entry.detailsLoaded)
		{
			sub = WzString::fromUtf8(astringf("%u × %u · %s", entry.mapWidth, entry.mapHeight, mapBrowserTilesetName(entry.tileset).toUtf8().c_str()));
		}
		else
		{
			sub = mapBrowserTilesetName(entry.tileset);
		}
	}
	else if (!entry.detailsKnown)
	{
		sub = _("Analyzing…");
	}
	else
	{
		std::vector<std::string> parts;
		if (!entry.author.isEmpty())
		{
			parts.push_back(astringf(_("by %s"), entry.author.toUtf8().c_str()));
		}
		if (entry.detailsLoaded)
		{
			parts.push_back(astringf("%u × %u", entry.mapWidth, entry.mapHeight));
			parts.push_back(mapBrowserTilesetName(entry.tileset).toUtf8());
			parts.push_back(astringf(_("%u oil"), entry.oilWellsTotal));
		}
		else
		{
			parts.push_back(_("Couldn't be read"));
		}
		std::string joined;
		for (size_t i = 0; i < parts.size(); ++i)
		{
			joined += (i > 0 ? " · " : "") + parts[i];
		}
		sub = WzString::fromUtf8(joined);
	}
	t.sub.setText(sub);
	t.players.setText(grid ? WzString::fromUtf8(astringf(_("%dp"), entry.players)) : WzString::number(entry.players));
	t.playersLabel.setText(WzString::fromUtf8(npgettext("map browser", "player", "players", entry.players)));
	t.badge.setText(entry.isMapMod ? _("MOD") : WzString());
	if (online)
	{
		t.extra.setText(entry.onlineInstalledLocally ? WzString(_("Installed")) : (entry.downloadSize > 0 ? mapBrowserFileSize(entry.downloadSize) : WzString()));
	}
	return t;
}

void MapListView::drawRow(MenuSkin &skin, size_t index, const WzRect &rect)
{
	auto strong = delegate.lock();
	const MapBrowserEntry &entry = strong->mapListEntry(index);
	ItemTexts &t = textsFor(index, entry);
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	MenuState state;
	state.selected = litIndex == index;
	state.hover = hoverIndex == index && !hoverOnStar;
	state.pressed = pressed && pressedIndex == index && !pressedOnStar;
	const bool nextLit = litIndex && *litIndex == index + 1;
	skin.drawRow(rect, state, !state.selected && !nextLit && index + 1 < itemCount);

	// Thumbnail: 3:2 at the left
	const int thumbH = rect.height() - 2 * std::max(4, scaledPx(7.f, skin));
	const int thumbW = thumbH * 3 / 2;
	const int padLeft = std::max(4, m.rowPadX * 2 / 3);
	const WzRect thumb(rect.x() + padLeft, rect.y() + (rect.height() - thumbH) / 2, thumbW, thumbH);
	const bool unknown = !online && !entry.detailsKnown;
	mapBrowserDrawThumbnail(skin, strong->mapListThumbnailKey(entry, false), thumb, unknown, questionMark);

	// Right column: the players, and for online maps the size, Installed, or the progress
	const int columnWidth = rightColumnWidth(skin);
	const int right = rect.right() - m.rowPadX;
	// (below 0: not downloading)
	const float progress = online ? strong->mapListDownloadProgress(entry).value_or(-1.f) : -1.f;
	const bool twoLines = online && (progress >= 0.f || !t.extra.empty());
	const int lineH = iV_GetTextLineSize(skin.font(MenuFont::Small));
	const int top = twoLines ? rect.y() + (rect.height() - 2 * lineH) / 2 : rect.y() + (rect.height() - lineH) / 2;
	const int labelW = t.playersLabel.naturalWidth(skin);
	t.playersLabel.drawRight(skin, WzRect(right - labelW, top, labelW, lineH), c.label);
	const int numberW = t.players.naturalWidth(skin);
	t.players.drawRight(skin, WzRect(right - labelW - m.gap / 3 - numberW, top, numberW, lineH), c.text);
	if (twoLines)
	{
		const WzRect line(right - columnWidth, top + lineH, columnWidth, lineH);
		if (progress >= 0.f)
		{
			t.progress.setText(WzString::fromUtf8(astringf("%d%%", static_cast<int>(progress * 100.f))));
			t.progress.drawRight(skin, line, c.label);
		}
		else if (entry.onlineInstalledLocally)
		{
			const int textW = t.extra.naturalWidth(skin);
			t.extra.drawRight(skin, line, c.good);
			const int icon = std::max(8, lineH * 2 / 3);
			skin.drawIcon(MenuIcon::Check, WzRect(right - textW - icon - 2, line.y() + (lineH - icon) / 2, icon, icon), c.good);
		}
		else
		{
			t.extra.drawRight(skin, line, c.label);
		}
	}

	// The star
	const WzRect star = starRect(rect);
	const int iconSize = std::max(m.smallIconSize - 2, star.height() - 8);
	const WzRect starIcon(star.x() + (star.width() - iconSize) / 2, star.y() + (star.height() - iconSize) / 2, iconSize, iconSize);
	const bool starHover = hoverIndex == index && hoverOnStar;
	skin.drawIcon(entry.starred ? MenuIcon::StarFilled : MenuIcon::Star, starIcon, entry.starred ? c.gold : (starHover ? c.text : c.label));

	// Name (with the script and mod marks after it) and the second line
	const int textX = thumb.right() + m.rowGap;
	const int textRight = star.x() - m.gap;
	const int nameH = iV_GetTextLineSize(skin.font(MenuFont::BodyBold));
	const int subH = iV_GetTextLineSize(skin.font(MenuFont::RowSub));
	const bool showSub = skin.size() != MenuSize::Compact || rect.height() >= nameH + subH;
	const int textTop = showSub ? rect.y() + (rect.height() - nameH - subH) / 2 : rect.y() + (rect.height() - nameH) / 2;
	int markW = 0;
	const int markGap = m.gap * 2 / 3;
	if (entry.isScriptGenerated)
	{
		markW += markGap + m.smallIconSize;
	}
	WzSize badgeSize(0, 0);
	if (!t.badge.empty())
	{
		badgeSize = MenuBadge::sizeFor(t.badge, skin);
		markW += markGap + badgeSize.width();
	}
	const int nameW = std::min(t.name.naturalWidth(skin), std::max(0, textRight - textX - markW));
	t.name.drawLeft(skin, WzRect(textX, textTop, nameW, nameH), c.text);
	int markX = textX + nameW + markGap;
	if (entry.isScriptGenerated)
	{
		skin.drawIcon(MenuIcon::Shuffle, WzRect(markX, textTop + (nameH - m.smallIconSize) / 2, m.smallIconSize, m.smallIconSize), c.accentText);
		markX += m.smallIconSize + markGap;
	}
	if (!t.badge.empty())
	{
		MenuBadge::draw(t.badge, MenuTone::Muted, WzRect(markX, textTop + (nameH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
	}
	if (showSub)
	{
		t.sub.drawLeft(skin, WzRect(textX, textTop + nameH, std::max(0, textRight - textX), subH), c.text2);
	}

	if (progress >= 0.f)
	{
		const int barH = std::max(2, scaledPx(3.f, skin));
		pie_UniTransBoxFill(rect.left(), rect.bottom() - barH, rect.left() + static_cast<int>(static_cast<float>(rect.width()) * progress), rect.bottom(), c.accent);
	}
	if (focused && state.selected)
	{
		// The ring on the row's own edge (the list would cut it outside)
		const int inset = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
		skin.drawFocusRing(WzRect(rect.x() + inset, rect.y() + inset, rect.width() - 2 * inset, rect.height() - 2 * inset), MenuShapeKind::Row);
	}
}

void MapListView::drawCard(MenuSkin &skin, size_t index, const WzRect &rect)
{
	auto strong = delegate.lock();
	const MapBrowserEntry &entry = strong->mapListEntry(index);
	ItemTexts &t = textsFor(index, entry);
	const MenuColors &c = skin.colors();
	MenuState state;
	state.selected = litIndex == index;
	state.hover = hoverIndex == index;
	state.pressed = pressed && pressedIndex == index;
	skin.drawCard(rect, state);
	const int pad = std::max(4, scaledPx(7.f, skin));
	const int side = rect.width() - 2 * pad;
	const WzRect thumb(rect.x() + pad, rect.y() + pad, side, side);
	const bool unknown = !online && !entry.detailsKnown;
	mapBrowserDrawThumbnail(skin, strong->mapListThumbnailKey(entry, true), thumb, unknown, questionMark);

	// The player count at the top right, the star at the top left
	const WzSize chip = MenuBadge::sizeFor(t.players, skin);
	const WzRect chipRect(thumb.right() - pad / 2 - chip.width(), thumb.y() + pad / 2, chip.width(), chip.height());
	pie_UniTransBoxFill(chipRect.left(), chipRect.top(), chipRect.right(), chipRect.bottom(), pal_RGBA(5, 7, 10, 190));
	t.players.drawCentered(skin, chipRect, c.text);
	const WzRect star = starRect(rect);
	if (entry.starred || (hoverIndex == index))
	{
		skin.drawIcon(entry.starred ? MenuIcon::StarFilled : MenuIcon::Star, star, entry.starred ? c.gold : (hoverOnStar ? c.text : c.label));
	}

	const int nameH = iV_GetTextLineSize(skin.font(MenuFont::BodyBold));
	const int subH = iV_GetTextLineSize(skin.font(MenuFont::Small));
	t.name.setRole(MenuFont::BodyBold);
	t.sub.setRole(MenuFont::Small);
	t.name.drawLeft(skin, WzRect(thumb.x() + 2, thumb.bottom() + pad / 2, side - 4, nameH), c.text);
	t.sub.drawLeft(skin, WzRect(thumb.x() + 2, thumb.bottom() + pad / 2 + nameH, side - 4, subH), c.text2);

	// (below 0: not downloading)
	const float progress = online ? strong->mapListDownloadProgress(entry).value_or(-1.f) : -1.f;
	if (progress >= 0.f)
	{
		const int barH = std::max(2, scaledPx(3.f, skin));
		pie_UniTransBoxFill(thumb.left(), thumb.bottom() - barH, thumb.left() + static_cast<int>(static_cast<float>(thumb.width()) * progress), thumb.bottom(), c.accent);
	}
	else if (online && entry.onlineInstalledLocally)
	{
		const int icon = std::max(10, chip.height());
		const WzRect check(thumb.right() - pad / 2 - icon, thumb.bottom() - pad / 2 - icon, icon, icon);
		pie_UniTransBoxFill(check.left(), check.top(), check.right(), check.bottom(), pal_RGBA(5, 7, 10, 190));
		skin.drawIcon(MenuIcon::Check, check, c.good);
	}
	if (focused && state.selected)
	{
		skin.drawFocusRing(rect, MenuShapeKind::Card);
	}
}

void MapListView::display(int xOffset, int yOffset)
{
	auto strong = delegate.lock();
	if (!strong || itemCount == 0)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const auto range = visibleRange();
	for (size_t i = range.first; i < range.second; ++i)
	{
		const WzRect local = itemRect(i);
		const WzRect rect(xOffset + x() + local.x(), yOffset + y() + local.y(), local.width(), local.height());
		if (grid)
		{
			drawCard(skin, i, rect);
		}
		else
		{
			drawRow(skin, i, rect);
		}
	}
	// Texts are kept only for the maps in view (and a few beyond)
	const size_t keepFrom = range.first > 16 ? range.first - 16 : 0;
	const size_t keepTo = range.second + 16;
	if (texts.size() > (range.second - range.first) + 40)
	{
		for (auto it = texts.begin(); it != texts.end();)
		{
			if (it->first < keepFrom || it->first >= keepTo)
			{
				it = texts.erase(it);
			}
			else
			{
				++it;
			}
		}
	}
}

// MARK: - MapDetailsPane

std::shared_ptr<MapDetailsPane> MapDetailsPane::make()
{
	auto pane = std::make_shared<MapDetailsPane>();
	pane->initialize();
	return pane;
}

void MapDetailsPane::initialize()
{
	questionMark.setText("?");
	emptyText.setText(_("Choose a map to see its details"));
	tableTitle.setText(_("Starting counts (per player)"));
	noCounts.setText(_("Not known for this map"));
	action = MenuButton::make(_("Select map"), MenuButtonKind::Primary, MenuIcon::Check);
	star = MapStarButton::make();
	trash = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Trash);
	trash->setTip(_("Delete this map"));
	std::weak_ptr<MapDetailsPane> weakSelf = std::static_pointer_cast<MapDetailsPane>(shared_from_this());
	action->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->onAction)
		{
			self->onAction();
		}
	});
	star->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->onStar)
		{
			self->onStar();
		}
	});
	trash->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->onDelete)
		{
			self->onDelete();
		}
	});
	attach(action);
	attach(star);
	attach(trash);
	trash->hide();
	setEntry(nullptr, WzString(), std::string());
}

int MapDetailsPane::previewSize(const MenuSkin &skin, int forWidth) const
{
	const int wanted = skin.size() == MenuSize::Large ? scaledPx(150.f, skin) : scaledPx(124.f, skin);
	return std::max(32, std::min(wanted, forWidth * 2 / 5));
}

int MapDetailsPane::minimumHeight(int forWidth, bool wholeTable) const
{
	// (the most facts a map has: size, oil, tileset, scavengers, start, file and license. Not counted: an author line,
	// which can push the last rows of the counts into the fade)
	static constexpr int MOST_FACTS = 7;
	static constexpr int COUNT_ROWS = 9;
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.panelPadX * 2 / 3;
	const int factH = iV_GetTextLineSize(skin.font(MenuFont::Small)) + std::max(1, scaledPx(2.f, skin));
	const int text = iV_GetTextLineSize(skin.font(MenuFont::RowValue)) + m.gap / 2 + MOST_FACTS * factH;
	const int head = std::max(previewSize(skin, forWidth), text);
	const int eyebrowH = iV_GetTextLineSize(skin.font(MenuFont::Eyebrow)) + 4;
	const int rowH = iV_GetTextLineSize(skin.font(MenuFont::Small)) + std::max(2, scaledPx(5.f, skin));
	// (the column heads and the rows, or the first row)
	const int table = eyebrowH + m.gap / 2 + rowH * (wholeTable ? COUNT_ROWS + 1 : 2);
	return pad + head + m.gap + 2 + table + m.gap + m.buttonHeight + pad;
}

void MapDetailsPane::setEntry(const MapBrowserEntry *entry, const WzString &fileLine, const std::string &key)
{
	shown = entry != nullptr;
	action->show(shown);
	star->show(shown);
	if (!entry)
	{
		trash->hide();
		facts.clear();
		countRows.clear();
		columnHeads.clear();
		return;
	}
	previewKey = key;
	analyzing = entry->source == MapBrowserSource::Installed && !entry->detailsKnown;
	name.setText(entry->displayName);
	author.setText(entry->author.isEmpty() ? WzString() : WzString::fromUtf8(astringf(_("by %s"), entry->author.toUtf8().c_str())));
	star->setOn(entry->starred);

	facts.clear();
	auto fact = [this](const char *label, const WzString &value) {
		auto f = std::make_unique<Fact>();
		f->label.setText(WzString::fromUtf8(label));
		f->value.setText(value);
		facts.push_back(std::move(f));
	};
	const bool known = entry->detailsKnown && entry->detailsLoaded;
	const WzString unknown = analyzing ? WzString(_("Analyzing…")) : WzString(_("Unknown"));
	fact(_("Size"), known ? WzString::fromUtf8(astringf("%u × %u · %s", entry->mapWidth, entry->mapHeight, mapBrowserSizeName(mapSizeBucket(entry->mapWidth, entry->mapHeight)).toUtf8().c_str())) : unknown);
	fact(_("Oil"), known ? WzString::fromUtf8(astringf(_("%u (%.1f per player)"), entry->oilWellsTotal, entry->players > 0 ? static_cast<double>(entry->oilWellsTotal) / entry->players : 0.0)) : unknown);
	fact(_("Tileset"), mapBrowserTilesetName(entry->tileset));
	fact(_("Scavengers"), known ? WzString(entry->hasScavengers ? _("Yes") : _("No")) : unknown);
	fact(_("Start"), known ? WzString(entry->balancedStart ? _("Balanced") : _("Unbalanced")) : unknown);
	if (!fileLine.isEmpty())
	{
		fact(_("File"), fileLine);
	}
	if (!entry->license.isEmpty())
	{
		fact(_("License"), entry->license);
	}

	countRows.clear();
	columnHeads.clear();
	const MapStartCounts &counts = entry->startCounts;
	if (counts.valid)
	{
		const std::pair<const char *, const MapPlayerCountRange *> rows[] = {
			{_("Units"), &counts.units},
			{_("Structures"), &counts.structures},
			{_("Oil derricks"), &counts.resourceExtractors},
			{_("Factories"), &counts.regFactories},
			{_("Cyborg factories"), &counts.cyborgFactories},
			{_("VTOL factories"), &counts.vtolFactories},
			{_("Power generators"), &counts.powerGenerators},
			{_("Research centers"), &counts.researchCenters},
			{_("Defenses"), &counts.defenseStructures},
		};
		// One column: each count, or its range where the players start differently
		const int columns = 1;
		auto head = std::make_unique<MenuText>(MenuFont::Eyebrow);
		head->setText(WzString(_("Per player")));
		columnHeads.push_back(std::move(head));
		for (const auto &row : rows)
		{
			auto r = std::make_unique<CountRow>();
			r->label.setText(WzString::fromUtf8(row.first));
			const MapPlayerCountRange &range = *row.second;
			const WzString value = range.eq || range.min == range.max ? WzString::number(range.min) : WzString::fromUtf8(astringf("%u–%u", range.min, range.max));
			for (int i = 0; i < columns; ++i)
			{
				auto cell = std::make_unique<MenuText>(MenuFont::Small);
				cell->setText(value);
				r->values.push_back(std::move(cell));
			}
			countRows.push_back(std::move(r));
		}
	}
	layOut();
}

void MapDetailsPane::setAction(const WzString &label, MenuIcon icon, bool enabled)
{
	action->setLabel(label);
	action->setIcon(icon);
	action->setDisabled(!enabled);
}

void MapDetailsPane::setStarred(bool value)
{
	star->setOn(value);
}

void MapDetailsPane::setCanDelete(bool value)
{
	trash->show(value && shown);
	layOut();
}

void MapDetailsPane::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	const int pad = m.panelPadX * 2 / 3;
	const int buttonH = m.buttonHeight;
	const int y = height() - pad - buttonH;
	int right = width() - pad;
	if (trash->visible())
	{
		trash->setGeometry(right - buttonH, y, buttonH, buttonH);
		right -= buttonH + m.gap / 2;
	}
	star->setGeometry(right - buttonH, y, buttonH, buttonH);
	right -= buttonH + m.gap;
	action->setGeometry(pad, y, std::max(0, right - pad), buttonH);
}

void MapDetailsPane::geometryChanged()
{
	layOut();
}

void MapDetailsPane::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		layOut();
	}
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect = screenRectOf(*this, xOffset, yOffset);
	MenuState cardState;
	skin.drawCard(rect, cardState);
	if (!shown)
	{
		emptyText.drawCentered(skin, rect, c.label);
		return;
	}
	const int pad = m.panelPadX * 2 / 3;
	const int inner = rect.width() - 2 * pad;

	// The preview, and beside it the name, author and facts
	const int preview = previewSize(skin, width());
	const WzRect previewRect(rect.x() + pad, rect.y() + pad, preview, preview);
	mapBrowserDrawThumbnail(skin, previewKey, previewRect, analyzing, questionMark);
	const int textX = previewRect.right() + m.gap + 2;
	const int textW = std::max(0, rect.right() - pad - textX);
	int y = rect.y() + pad;
	const int nameH = iV_GetTextLineSize(skin.font(MenuFont::RowValue));
	name.drawLeft(skin, WzRect(textX, y, textW, nameH), c.text);
	y += nameH;
	if (!author.empty())
	{
		const int authorH = iV_GetTextLineSize(skin.font(MenuFont::RowSub));
		author.drawLeft(skin, WzRect(textX, y, textW, authorH), c.text2);
		y += authorH;
	}
	y += m.gap / 2;
	const int factH = iV_GetTextLineSize(skin.font(MenuFont::Small)) + std::max(1, scaledPx(2.f, skin));
	for (auto &f : facts)
	{
		const int labelW = std::min(f->label.naturalWidth(skin), textW / 2);
		f->label.drawLeft(skin, WzRect(textX, y, labelW, factH), c.text2);
		f->value.drawRight(skin, WzRect(textX + labelW + m.gap / 2, y, std::max(0, textW - labelW - m.gap / 2), factH), c.text);
		y += factH;
	}

	lastHeadRect = WzRect(rect.x() + pad, rect.y() + pad, inner, std::max(previewRect.bottom(), y) - rect.y() - pad);

	// The starting counts, cut (and faded) where the buttons begin
	const int tableTop = std::max(previewRect.bottom(), y) + m.gap + 2;
	const int tableBottom = action->y() + yOffset + this->y() - m.gap;
	lastTableRect = WzRect(rect.x() + pad, tableTop, inner, std::max(0, tableBottom - tableTop));
	lastTableCut = false;
	if (tableBottom - tableTop < factH)
	{
		lastTableCut = !countRows.empty();
		return;
	}
	const int eyebrowH = iV_GetTextLineSize(skin.font(MenuFont::Eyebrow)) + 4;
	const int rowH = iV_GetTextLineSize(skin.font(MenuFont::Small)) + std::max(2, scaledPx(5.f, skin));
	const int needed = eyebrowH + (countRows.empty() ? rowH : rowH * static_cast<int>(countRows.size() + 1) + m.gap / 2);
	lastTableCut = needed > tableBottom - tableTop;
	UiClipFade fade;
	fade.bottom = lastTableCut ? static_cast<float>(rowH) : 0.f;
	pie_PushUIClip(WzRect(rect.x(), tableTop, rect.width(), tableBottom - tableTop), fade);
	tableTitle.drawLeft(skin, WzRect(rect.x() + pad, tableTop, inner, eyebrowH), c.label);
	int ty = tableTop + eyebrowH;
	if (countRows.empty())
	{
		noCounts.drawLeft(skin, WzRect(rect.x() + pad, ty, inner, rowH), c.text2);
	}
	else
	{
		int labelW = 0;
		for (auto &row : countRows)
		{
			labelW = std::max(labelW, row->label.naturalWidth(skin));
		}
		labelW = std::min(labelW + m.gap, inner / 2);
		const int columns = static_cast<int>(columnHeads.size());
		const int cellW = std::max(1, (inner - labelW) / std::max(1, columns));
		const int cellsX = rect.x() + pad + inner - cellW * columns;
		ty += m.gap / 2;
		for (int i = 0; i < columns; ++i)
		{
			columnHeads[static_cast<size_t>(i)]->drawCentered(skin, WzRect(cellsX + i * cellW, ty, cellW, rowH), c.label);
		}
		ty += rowH;
		skin.drawDivider(rect.x() + pad, rect.right() - pad, ty);
		for (size_t r = 0; r < countRows.size(); ++r)
		{
			CountRow &row = *countRows[r];
			row.label.drawLeft(skin, WzRect(rect.x() + pad, ty, labelW, rowH), c.text2);
			for (int i = 0; i < columns; ++i)
			{
				row.values[static_cast<size_t>(i)]->drawCentered(skin, WzRect(cellsX + i * cellW, ty, cellW, rowH), c.text);
			}
			ty += rowH;
			if (r + 1 < countRows.size())
			{
				skin.drawDivider(rect.x() + pad, rect.right() - pad, ty);
			}
		}
	}
	pie_PopUIClip();
}

// MARK: - MapBrowserStatus

std::shared_ptr<MapBrowserStatus> MapBrowserStatus::make()
{
	return std::make_shared<MapBrowserStatus>();
}

void MapBrowserStatus::setText(const WzString &text, bool isBusy)
{
	note.setText(text);
	busy = isBusy;
}

void MapBrowserStatus::setKeys(const std::vector<std::pair<WzString, WzString>> &newKeys)
{
	keys.clear();
	for (const auto &key : newKeys)
	{
		auto k = std::make_unique<Key>();
		k->cap.setText(key.first);
		k->what.setText(key.second);
		keys.push_back(std::move(k));
	}
	gamepadHints.set(newKeys);
}

int32_t MapBrowserStatus::idealWidth()
{
	// As wide as the action bar lets it be: the note changes, and the keys show when there's room after it
	return 10000;
}

int32_t MapBrowserStatus::idealHeight()
{
	return currentMenuSkin().metrics().buttonHeight;
}

void MapBrowserStatus::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect = screenRectOf(*this, xOffset, yOffset);
	int x = rect.x();
	const int right = rect.right();
	if (busy)
	{
		// A spinner: a dot going round a ring
		const int size = std::max(8, m.smallIconSize * 2 / 3);
		const float cx = static_cast<float>(x) + size / 2.f;
		const float cy = static_cast<float>(rect.y()) + rect.height() / 2.f;
		pie_DrawRoundedBox(cx - size / 2.f, cy - size / 2.f, cx + size / 2.f, cy + size / 2.f, pal_RGBA(0, 0, 0, 0), size / 2.f, c.panelBorder, std::max(1.5f, 2.f * m.scale));
		const float angle = static_cast<float>(wzGetTicks() % 1000) / 1000.f * 6.2831853f;
		const float dot = std::max(2.f, size / 4.f);
		const float dx = cx + std::cos(angle) * (size / 2.f - dot / 2.f);
		const float dy = cy + std::sin(angle) * (size / 2.f - dot / 2.f);
		pie_DrawRoundedBox(dx - dot, dy - dot, dx + dot, dy + dot, c.accent, dot);
		x += size + m.gap * 2 / 3;
	}
	if (!note.empty())
	{
		const int w = std::min(note.naturalWidth(skin), right - x);
		note.drawLeft(skin, WzRect(x, rect.y(), w, rect.height()), c.label);
		x += w + m.gap * 3 / 2;
	}
	if (!showsKeys)
	{
		return;
	}
	if (menuKeyHintsShowGamepad())
	{
		gamepadHints.draw(skin, WzRect(x, rect.y(), std::max(0, right - x), rect.height()));
		return;
	}
	for (auto &k : keys)
	{
		const int w = menuKeyHintWidth(skin, k->cap, k->what);
		if (x + w > right)
		{
			break;
		}
		menuDrawKeyHint(skin, k->cap, k->what, WzRect(x, rect.y(), w, rect.height()));
		x += w + menuKeyHintSpacing(skin);
	}
}
