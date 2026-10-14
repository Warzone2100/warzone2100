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

#include "menupopups.h"

#include <algorithm>
#include <cmath>

// MARK: - MenuPopupItem

std::shared_ptr<MenuPopupItem> MenuPopupItem::make(const WzString &label, nonstd::optional<MenuIcon> icon)
{
	auto item = std::make_shared<MenuPopupItem>();
	item->text.setText(label);
	item->icon = icon;
	item->setGeometry(0, 0, item->idealWidth(), item->idealHeight());
	return item;
}

void MenuPopupItem::released(W_CONTEXT *, WIDGET_KEY key)
{
	if (key == WKEY_PRIMARY && onClick)
	{
		onClick();
	}
}

void MenuPopupItem::activate()
{
	if (auto audioCallback = WidgGetAudioCallback())
	{
		audioCallback(WidgGetClickedAudioID());
	}
	if (onClick)
	{
		onClick();
	}
}

void MenuPopupItem::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	MenuState state;
	state.hover = hover || keyLit;
	if (drawsHover && state.hover)
	{
		skin.drawRow(rect, state, false);
	}
	int x0 = rect.x() + m.fieldPadX;
	if (icon.has_value())
	{
		const int size = m.smallIconSize;
		skin.drawIcon(icon.value(), WzRect(x0, rect.y() + (rect.height() - size) / 2, size, size), skin.iconColor(state));
		x0 += size + m.gap;
	}
	text.drawLeft(skin, WzRect(x0, rect.y(), rect.right() - m.fieldPadX - x0, rect.height()), skin.rowTextColor(state));
}

int32_t MenuPopupItem::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	return text.naturalWidth(skin) + 2 * m.fieldPadX + (icon.has_value() ? m.smallIconSize + m.gap : 0);
}

int32_t MenuPopupItem::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return std::max(m.fieldHeight, m.minTouchHeight);
}

// MARK: - Dropdown

void menuStyleDropdown(DropdownWidget &dropdown)
{
	DropdownLook look;
	look.drawBox = [](const WzRect &rect, bool open, bool hover, bool disabled) {
		MenuSkin &skin = currentMenuSkin();
		MenuState state;
		state.hover = hover && !disabled;
		state.selected = open;
		state.disabled = disabled;
		skin.drawField(rect, state);
		// The chevron (in place of the caret image)
		const int size = skin.metrics().chevronSize;
		skin.drawIcon(open ? MenuIcon::ChevronUp : MenuIcon::ChevronDown, WzRect(rect.right() - skin.metrics().fieldPadX - size, rect.y() + (rect.height() - size) / 2, size, size), disabled ? skin.colors().label : skin.colors().text2);
	};
	look.drawList = [](const WzRect &rect) {
		currentMenuSkin().drawDialogFrame(rect, MenuShapeKind::Card);
	};
	// (the frame draws its shadow)
	look.dropShadow = false;
	look.drawItem = [](const WzRect &rect, bool selected, bool hover) {
		MenuState state;
		state.selected = selected;
		state.hover = hover;
		currentMenuSkin().drawRow(WzRect(rect.x() + 2, rect.y(), rect.width() - 4, rect.height()), state, false);
	};
	dropdown.setLook(look);
	const MenuMetrics &m = currentMenuSkin().metrics();
	// (room at the right for the chevron)
	dropdown.setDropdownCaretSpace(WzSize(m.chevronSize, m.chevronSize), Padding{0, static_cast<uint32_t>(m.fieldPadX), 0, static_cast<uint32_t>(m.gap)});
	// The open list scrolls in the skin's way (see MenuFadeScrollList)
	const ScrollBarStyle style = currentMenuSkin().scrollbarStyle();
	const int barWidth = (style == ScrollBarStyle::Overlay) ? m.scrollbarHitWidth : std::max(8, static_cast<int>(std::lround(12.f * m.scale)));
	dropdown.setListScrollbar(style, currentMenuSkin().scrollbarOverlayLook(), barWidth);
}

std::shared_ptr<DropdownWidget> menuMakeDropdown(const std::vector<WzString> &labels, size_t selected)
{
	auto dropdown = std::make_shared<DropdownWidget>();
	dropdown->setStyle(DropdownWidget::DropdownMenuStyle::Separate);
	menuStyleDropdown(*dropdown);
	const MenuMetrics &m = currentMenuSkin().metrics();
	int width = 0;
	for (const auto &label : labels)
	{
		auto item = MenuPopupItem::make(label);
		width = std::max(width, item->idealWidth());
		dropdown->addItem(item);
	}
	const int itemH = std::max(m.fieldHeight, m.minTouchHeight);
	dropdown->setListHeight(static_cast<uint32_t>(std::min<size_t>(labels.size(), 6) * static_cast<size_t>(itemH) + 4));
	if (!labels.empty())
	{
		dropdown->setSelectedIndex(std::min(selected, labels.size() - 1));
	}
	dropdown->setGeometry(0, 0, width + m.chevronSize + m.fieldPadX + m.gap, m.fieldHeight);
	return dropdown;
}

// MARK: - Popover menu

std::shared_ptr<PopoverMenuWidget> menuMakePopoverMenu()
{
	auto menu = PopoverMenuWidget::make();
	const uint32_t pad = static_cast<uint32_t>(std::max(3, currentMenuSkin().metrics().gap / 2));
	menu->setPadding(Padding{pad, pad, pad, pad});
	menu->setBackgroundDisplay([](const WzRect &rect) {
		currentMenuSkin().drawDialogFrame(rect, MenuShapeKind::Card);
	});
	// (the frame draws its shadow)
	menu->setDrawsDropShadow(false);
	return menu;
}

void menuAddPopoverItem(PopoverMenuWidget &menu, const std::shared_ptr<MenuPopupItem> &item)
{
	item->setDrawsHover(true);
	menu.addMenuItem(item, true);
	menu.setGeometry(menu.x(), menu.y(), menu.idealWidth(), menu.idealHeight());
}
