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

#include "menurow.h"

#include <algorithm>
#include <cmath>

std::shared_ptr<MenuRow> MenuRow::make(const WzString &titleText, const WzString &subtitleText, nonstd::optional<MenuIcon> icon)
{
	auto row = std::make_shared<MenuRow>();
	row->title.setText(titleText);
	row->subtitle.setText(subtitleText);
	row->icon = icon;
	row->setGeometry(0, 0, row->idealWidth(), row->idealHeight());
	return row;
}

void MenuRow::setTitle(const WzString &titleText)
{
	title.setText(titleText);
}

void MenuRow::setSubtitle(const WzString &subtitleText)
{
	subtitle.setText(subtitleText);
}

void MenuRow::setValue(const WzString &valueText)
{
	value.setText(valueText);
}

void MenuRow::setBadge(const WzString &label, MenuTone tone)
{
	badge.setText(label);
	badgeTone = tone;
}

void MenuRow::setAccessory(const std::shared_ptr<WIDGET> &widget)
{
	if (accessory)
	{
		detach(accessory);
	}
	accessory = widget;
	if (accessory)
	{
		attach(accessory);
		layOutAccessory();
	}
}

bool MenuRow::showsSubtitle() const
{
	return !subtitle.empty() && (keepSubtitleWhenCompact || currentMenuSkin().size() != MenuSize::Compact);
}

void MenuRow::activate()
{
	if (disabled)
	{
		return;
	}
	auto control = std::dynamic_pointer_cast<MenuControl>(accessory);
	if (!onClick && control)
	{
		control->activate();
		return;
	}
	MenuControl::activate();
}

bool MenuRow::handleKey(MenuKey key)
{
	if (auto control = std::dynamic_pointer_cast<MenuControl>(accessory))
	{
		if ((key == MenuKey::Left || key == MenuKey::Right) && control->handleKey(key))
		{
			return true;
		}
	}
	return MenuControl::handleKey(key);
}

std::string MenuRow::getTip()
{
	if (tip.empty() && title.truncated())
	{
		return title.getText().toUtf8();
	}
	return tip;
}

void MenuRow::layOutAccessory()
{
	if (!accessory)
	{
		return;
	}
	const MenuMetrics &m = currentMenuSkin().metrics();
	const int w = accessoryWidth();
	const int h = std::min(accessory->idealHeight(), height());
	accessory->setGeometry(width() - m.rowPadX - w, (height() - h) / 2, w, h);
}

int MenuRow::accessoryWidth()
{
	// Half the row, or all the room its title doesn't need (when nothing else shares the row)
	const int half = std::max(0, width() / 2);
	if (chevron || !badge.empty() || !value.empty())
	{
		return std::min(accessory->idealWidth(), half);
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int lead = icon.has_value() ? m.iconSize + m.rowGap : 0;
	const int titleW = std::max(title.naturalWidth(skin), showsSubtitle() ? subtitle.naturalWidth(skin) : 0);
	const int spare = width() - 2 * m.rowPadX - lead - titleW - m.rowGap;
	return std::min(accessory->idealWidth(), std::max(half, spare));
}

void MenuRow::geometryChanged()
{
	layOutAccessory();
}

void MenuRow::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	// A control whose text changed (ex. a menu's chip showing a new choice) is fitted to its new width
	if (skin.generation() != skinGeneration || (accessory && accessory->width() != accessoryWidth()))
	{
		skinGeneration = skin.generation();
		layOutAccessory();
	}
	if (auto control = std::dynamic_pointer_cast<MenuControl>(accessory))
	{
		control->setDisabled(disabled);
	}
}

void MenuRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	MenuState state = menuState();
	if (auto control = std::dynamic_pointer_cast<MenuControl>(accessory))
	{
		// (pointing at its control lights the row too)
		state.hover = state.hover || control->menuState().hover;
	}
	skin.drawRow(rect, state, divider);

	int x0 = rect.x() + m.rowPadX;
	int x1 = rect.right() - m.rowPadX;
	if (icon.has_value())
	{
		const int size = m.iconSize;
		skin.drawIcon(icon.value(), WzRect(x0, rect.y() + (rect.height() - size) / 2, size, size), skin.iconColor(state));
		x0 += size + m.rowGap;
	}
	if (chevron)
	{
		const int size = m.chevronSize;
		skin.drawIcon(MenuIcon::ChevronRight, WzRect(x1 - size, rect.y() + (rect.height() - size) / 2, size, size), state.hover ? skin.colors().text : skin.colors().label);
		x1 -= size + m.rowGap / 2;
	}
	if (accessory && accessory->visible())
	{
		x1 = std::min(x1, rect.x() + accessory->x() - m.rowGap);
	}
	if (!badge.empty())
	{
		const WzSize size = MenuBadge::sizeFor(badge, skin);
		const int w = std::min(size.width(), std::max(0, (x1 - x0) / 2));
		MenuBadge::draw(badge, badgeTone, WzRect(x1 - w, rect.y() + (rect.height() - size.height()) / 2, w, size.height()), skin);
		x1 -= w + m.rowGap / 2;
	}
	if (!value.empty())
	{
		const int w = std::min(value.naturalWidth(skin), std::max(0, (x1 - x0) * 2 / 5));
		value.drawRight(skin, WzRect(x1 - w, rect.y(), w, rect.height()), state.disabled ? skin.colors().label : skin.colors().text2);
		x1 -= w + m.rowGap;
	}
	PIELIGHT titleColour = navText ? skin.navTextColor(state) : skin.rowTextColor(state);
	if (titleMuted && !state.disabled && !state.hover && !state.selected)
	{
		titleColour = skin.colors().text2;
	}
	if (showsSubtitle())
	{
		const int titleH = title.lineSize(skin);
		const int subH = subtitle.lineSize(skin);
		const int top = rect.y() + (rect.height() - titleH - subH) / 2;
		title.drawLeft(skin, WzRect(x0, top, x1 - x0, titleH), titleColour);
		subtitle.drawLeft(skin, WzRect(x0, top + titleH, x1 - x0, subH), state.disabled ? skin.colors().label : skin.colors().text2);
	}
	else
	{
		title.drawLeft(skin, WzRect(x0, rect.y(), x1 - x0, rect.height()), titleColour);
	}
	// The ring on the row's own edge (a list would cut it outside)
	const int inset = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
	drawFocus(WzRect(rect.x() + inset, rect.y() + inset, rect.width() - 2 * inset, rect.height() - 2 * inset));
}

int32_t MenuRow::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	int width = 2 * m.rowPadX + std::max(title.naturalWidth(skin), showsSubtitle() ? subtitle.naturalWidth(skin) : 0);
	if (icon.has_value())
	{
		width += m.iconSize + m.rowGap;
	}
	if (!value.empty())
	{
		width += value.naturalWidth(skin) + m.rowGap;
	}
	if (accessory)
	{
		width += accessory->idealWidth() + m.rowGap;
	}
	return width;
}

int32_t MenuRow::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return showsSubtitle() ? m.rowHeight : m.rowHeightOneLine;
}
