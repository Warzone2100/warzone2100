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

#include "lobbymenus.h"
#include "lobbywidgets.h"

#include "lib/framework/input.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/widget/paragraph.h"
#include "lib/widget/widget.h"

#include "src/titleui/menu/menulayout.h"
#include "src/titleui/menu/menulist.h"

#include <algorithm>
#include <cmath>

static WzRect menuItemRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

static std::weak_ptr<LobbyMenu> openMenu;

std::shared_ptr<LobbyMenu> lobbyOpenMenu()
{
	auto menu = openMenu.lock();
	return (menu && menu->isOpen()) ? menu : nullptr;
}

void lobbyCloseMenu()
{
	if (auto menu = openMenu.lock())
	{
		menu->close();
	}
}

// MARK: - Items

namespace
{

/// The menu's header: title, badge, a line under it, a note at the right
class MenuHeaderItem : public WIDGET
{
public:
	MenuText title{MenuFont::RowValue};
	MenuText badge{MenuFont::Badge};
	MenuTone tone = MenuTone::Accent;
	MenuText subtitle{MenuFont::RowSub};
	MenuText right{MenuFont::Small};

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = menuItemRect(*this, xOffset, yOffset);
		const int titleH = title.lineSize(skin);
		const int subH = subtitle.empty() ? 0 : subtitle.lineSize(skin);
		const int top = rect.y() + (rect.height() - titleH - subH) / 2;
		int x1 = rect.right();
		if (!right.empty())
		{
			const int w = right.naturalWidth(skin);
			right.drawRight(skin, WzRect(x1 - w, top, w, titleH), skin.colors().text2);
			x1 -= w + m.gap;
		}
		const WzSize badgeSize = badge.empty() ? WzSize(0, 0) : MenuBadge::sizeFor(badge, skin);
		const int titleW = std::min(title.naturalWidth(skin), std::max(0, x1 - rect.x() - (badgeSize.width() > 0 ? badgeSize.width() + m.gap / 2 : 0)));
		title.drawLeft(skin, WzRect(rect.x(), top, titleW, titleH), skin.colors().text);
		if (badgeSize.width() > 0)
		{
			MenuBadge::draw(badge, tone, WzRect(rect.x() + titleW + m.gap / 2, top + (titleH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
		}
		if (subH > 0)
		{
			subtitle.drawLeft(skin, WzRect(rect.x(), top + titleH, rect.width(), subH), skin.colors().text2);
		}
	}

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return title.lineSize(skin) + (subtitle.empty() ? 0 : subtitle.lineSize(skin)) + skin.metrics().gap;
	}
};

/// A label and a note at the left, a control at the right
class MenuLabeledRow : public WIDGET
{
public:
	MenuText label{MenuFont::Body};
	MenuText note{MenuFont::Small};
	bool noteBelow = false;
	std::shared_ptr<WIDGET> control;

	void geometryChanged() override
	{
		if (!control)
		{
			return;
		}
		const int w = std::min(control->idealWidth(), width() * 2 / 3);
		const int h = std::min(control->idealHeight(), height());
		control->setGeometry(width() - w, (height() - h) / 2, w, h);
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = menuItemRect(*this, xOffset, yOffset);
		const int x1 = (control ? rect.x() + control->x() : rect.right()) - m.gap;
		const int labelW = std::min(label.naturalWidth(skin), std::max(0, x1 - rect.x()));
		if (noteBelow && !note.empty())
		{
			const int labelH = label.lineSize(skin);
			const int noteH = note.lineSize(skin);
			const int top = rect.y() + (rect.height() - labelH - noteGap() - noteH) / 2;
			label.drawLeft(skin, WzRect(rect.x(), top, labelW, labelH), skin.colors().text);
			note.drawLeft(skin, WzRect(rect.x(), top + labelH + noteGap(), std::max(0, x1 - rect.x()), noteH), skin.colors().label);
			return;
		}
		label.drawLeft(skin, WzRect(rect.x(), rect.y(), labelW, rect.height()), skin.colors().text);
		if (!note.empty() && rect.x() + labelW + m.gap / 2 < x1)
		{
			const int noteX = rect.x() + labelW + m.gap / 2;
			note.drawLeft(skin, WzRect(noteX, rect.y() + 1, x1 - noteX, rect.height()), skin.colors().label);
		}
	}

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		const int controlH = control ? control->idealHeight() : 0;
		const int textH = label.lineSize(skin) + ((noteBelow && !note.empty()) ? noteGap() + note.lineSize(skin) : 0);
		return std::max(controlH, textH) + skin.metrics().gap;
	}

	/// The label and the whole control, which gets up to two thirds of the row
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		const int controlW = control ? control->idealWidth() : 0;
		return std::max(label.naturalWidth(skin) + skin.metrics().gap + controlW, (controlW * 3 + 1) / 2);
	}

private:
	/// Between the label and a note under it
	static int noteGap() { return lobbyScaled(currentMenuSkin(), 3); }
};

/// An action or a pick: an icon, a label and a hint at the right
class MenuActionItem : public MenuControl
{
public:
	MenuText label{MenuFont::BodyBold};
	MenuText hint{MenuFont::Small};
	/// Wrapped under the label, in place of a hint at the right (ex. what a choice does)
	WzString description;
	nonstd::optional<MenuIcon> icon;
	bool danger = false;
	bool pick = false;

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = menuItemRect(*this, xOffset, yOffset);
		MenuState state = menuState();
		if (state.hover || state.pressed || state.selected || state.focused)
		{
			skin.drawRow(rect, state, false);
		}
		PIELIGHT colour = state.disabled ? skin.colors().label : (danger ? skin.colors().bad : skin.rowTextColor(state));
		int x = rect.x() + m.rowPadX / 2;
		// (with a description, the icon and the label share the first line)
		const int lineY = description.isEmpty() ? rect.y() : rect.y() + padY();
		const int lineH = description.isEmpty() ? rect.height() : label.lineSize(skin);
		if (icon.has_value())
		{
			const int size = m.smallIconSize;
			skin.drawIcon(icon.value(), WzRect(x, lineY + (lineH - size) / 2, size, size), danger && !state.disabled ? colour : skin.iconColor(state));
			x += size + m.gap;
		}
		else if (pick)
		{
			const int size = m.smallIconSize;
			if (state.selected)
			{
				skin.drawIcon(MenuIcon::Check, WzRect(x, lineY + (lineH - size) / 2, size, size), skin.colors().accentText);
			}
			x += size + m.gap;
		}
		int x1 = rect.right() - m.rowPadX / 2;
		if (!description.isEmpty())
		{
			label.drawLeft(skin, WzRect(x, lineY, std::max(0, x1 - x), lineH), colour);
			layOutDescription();
			int y = lineY + lineH + descriptionGap();
			for (const auto &line : descriptionLines)
			{
				line->render(static_cast<float>(x), static_cast<float>(y - line->aboveBase()), skin.colors().label);
				y += line->lineSize();
			}
			drawFocus(rect);
			return;
		}
		if (!hint.empty())
		{
			// (the label keeps its own width, and each keeps at least half the room when both are long)
			const int room = std::max(0, x1 - x - m.gap);
			const int w = std::min(hint.naturalWidth(skin), std::max(room / 2, room - label.naturalWidth(skin)));
			hint.drawRight(skin, WzRect(x1 - w, rect.y(), w, rect.height()), skin.colors().label);
			x1 -= w + m.gap;
		}
		label.drawLeft(skin, WzRect(x, rect.y(), std::max(0, x1 - x), rect.height()), colour);
		drawFocus(rect);
	}

	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		if (!description.isEmpty())
		{
			layOutDescription();
			int h = 2 * padY() + label.lineSize(skin) + descriptionGap();
			for (const auto &line : descriptionLines)
			{
				h += line->lineSize();
			}
			return std::max(m.minTouchHeight, h);
		}
		return std::max(m.minTouchHeight, m.rowHeightOneLine - m.gap);
	}

private:
	int padY() const { return std::max(4, currentMenuSkin().metrics().gap * 3 / 4); }
	int descriptionGap() const { return std::max(1, currentMenuSkin().metrics().gap / 4); }

	/// The description's lines, for the room right of the icon or check
	void layOutDescription()
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int textW = width() - m.rowPadX - ((icon.has_value() || pick) ? m.smallIconSize + m.gap : 0);
		if (textW == laidOutWidth && skin.generation() == laidOutGeneration)
		{
			return;
		}
		laidOutWidth = textW;
		laidOutGeneration = skin.generation();
		descriptionLines.clear();
		if (textW <= 0)
		{
			return;
		}
		const iV_fonts font = skin.font(MenuFont::Small);
		for (const auto &line : wzLayoutTextLines(description, font, static_cast<unsigned int>(textW)))
		{
			WzString joined;
			for (const auto &fragment : line)
			{
				joined.append(fragment.text);
			}
			descriptionLines.push_back(std::make_unique<WzText>(joined, font));
		}
	}

	std::vector<std::unique_ptr<WzText>> descriptionLines;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

/// A section's label: in capitals, at the rows' left edge, with space above it (less right under the header)
class MenuSectionItem : public WIDGET
{
public:
	MenuText label{MenuFont::Eyebrow};
	bool underHeader = false;

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = menuItemRect(*this, xOffset, yOffset);
		label.drawLeft(skin, WzRect(rect.x(), rect.y() + above(), rect.width(), label.lineSize(skin)), skin.colors().label);
	}

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return above() + label.lineSize(skin) + lobbyScaled(skin, 6);
	}

private:
	int above() const { return lobbyScaled(currentMenuSkin(), underHeader ? 6 : 12); }
};

class MenuSpaceItem : public WIDGET
{
public:
	float gaps = 1.f;
	int32_t idealHeight() override { return static_cast<int32_t>(std::lround(gaps * currentMenuSkin().metrics().gap)); }
};

class MenuDividerItem : public WIDGET
{
public:
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = menuItemRect(*this, xOffset, yOffset);
		skin.drawDivider(rect.x(), rect.right(), rect.y() + rect.height() / 2);
	}
	int32_t idealHeight() override { return currentMenuSkin().metrics().gap + 1; }
};

}

// MARK: - LobbyMenu

std::shared_ptr<LobbyMenu> LobbyMenu::make(int width)
{
	auto menu = std::make_shared<LobbyMenu>();
	menu->initialize(width);
	return menu;
}

void LobbyMenu::initialize(int width)
{
	regularWidth = width;
	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);
}

int LobbyMenu::padding() const
{
	return lobbyScaled(currentMenuSkin(), 14);
}

void LobbyMenu::addHeader(const WzString &title, const WzString &badge, MenuTone badgeTone, const WzString &subtitle, const WzString &right)
{
	auto item = std::make_shared<MenuHeaderItem>();
	item->title.setText(title);
	item->badge.setText(badge);
	item->tone = badgeTone;
	item->subtitle.setText(subtitle);
	item->right.setText(right);
	list->addItem(item);
}

void LobbyMenu::addRow(const WzString &label, const WzString &note, const std::shared_ptr<WIDGET> &control)
{
	auto item = std::make_shared<MenuLabeledRow>();
	item->label.setText(label);
	item->note.setText(note);
	item->noteBelow = notesBelow;
	item->control = control;
	if (control)
	{
		item->attach(control);
	}
	list->addItem(item);
}

std::shared_ptr<MenuChoiceBar> LobbyMenu::addChoices(const WzString &label, const WzString &note, const std::vector<WzString> &labels, size_t selected, const std::function<void (size_t)> &onChange, bool enabled)
{
	auto bar = MenuChoiceBar::makeSegments(labels);
	bar->setSelectedIndex(selected);
	bar->setDisabled(!enabled);
	bar->setOnChange([onChange](MenuChoiceBar &, size_t index) {
		if (onChange)
		{
			onChange(index);
		}
	});
	addRow(label, note, bar);
	return bar;
}

std::shared_ptr<MenuToggle> LobbyMenu::addToggle(const WzString &label, const WzString &note, bool on, const std::function<void (bool)> &onChange, bool enabled)
{
	auto toggle = MenuToggle::make(on);
	toggle->setDisabled(!enabled);
	toggle->setOnChange([onChange](MenuToggle &, bool value) {
		if (onChange)
		{
			onChange(value);
		}
	});
	addRow(label, note, toggle);
	return toggle;
}

void LobbyMenu::addAction(MenuIcon icon, const WzString &label, const WzString &hint, const std::function<void ()> &onClick, bool danger, bool enabled)
{
	auto item = std::make_shared<MenuActionItem>();
	item->icon = icon;
	item->label.setText(label);
	item->hint.setText(hint);
	item->danger = danger;
	item->setDisabled(!enabled);
	std::weak_ptr<LobbyMenu> weakSelf = std::static_pointer_cast<LobbyMenu>(shared_from_this());
	item->setOnClick([weakSelf, onClick](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->close();
		}
		if (onClick)
		{
			widgScheduleTask(onClick);
		}
	});
	list->addItem(item);
}

void LobbyMenu::addPick(const WzString &label, const WzString &hint, bool selected, const std::function<void ()> &onClick, nonstd::optional<MenuIcon> icon, const std::string &tip)
{
	auto item = std::make_shared<MenuActionItem>();
	item->icon = icon;
	item->pick = !icon.has_value();
	item->label.setText(label);
	item->label.setRole(MenuFont::Body);
	item->hint.setText(hint);
	item->setSelected(selected);
	item->setTip(tip);
	std::weak_ptr<LobbyMenu> weakSelf = std::static_pointer_cast<LobbyMenu>(shared_from_this());
	item->setOnClick([weakSelf, onClick](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->close();
		}
		if (onClick)
		{
			widgScheduleTask(onClick);
		}
	});
	list->addItem(item);
}

void LobbyMenu::addChoice(const WzString &label, const WzString &description, bool selected, const std::function<void ()> &onClick)
{
	auto item = std::make_shared<MenuActionItem>();
	item->pick = true;
	item->label.setText(label);
	item->description = description;
	item->setSelected(selected);
	std::weak_ptr<LobbyMenu> weakSelf = std::static_pointer_cast<LobbyMenu>(shared_from_this());
	item->setOnClick([weakSelf, onClick](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->close();
		}
		if (onClick)
		{
			widgScheduleTask(onClick);
		}
	});
	list->addItem(item);
}

void LobbyMenu::addSection(const WzString &label)
{
	auto item = std::make_shared<MenuSectionItem>();
	item->label.setText(label.toUpper());
	item->underHeader = list->numItems() > 0 && std::dynamic_pointer_cast<MenuHeaderItem>(list->getItemAtIdx(list->numItems() - 1)) != nullptr;
	list->addItem(item);
}

void LobbyMenu::addParagraph(const WzString &text)
{
	list->addItem(MenuParagraph::make(text, MenuFont::Small, true));
}

void LobbyMenu::addDivider()
{
	list->addItem(std::make_shared<MenuDividerItem>());
}

void LobbyMenu::addSpace(float gaps)
{
	auto item = std::make_shared<MenuSpaceItem>();
	item->gaps = gaps;
	list->addItem(item);
}

void LobbyMenu::addWidget(const std::shared_ptr<WIDGET> &widget)
{
	list->addItem(widget);
}

void LobbyMenu::addList(const std::shared_ptr<LobbyMenuList> &rows)
{
	shrinkingList = rows;
	list->addItem(rows);
}

void LobbyMenu::fitContentWidth(int contentWidth)
{
	const float scale = std::max(0.01f, currentMenuSkin().metrics().scale);
	regularWidth = std::max(regularWidth, static_cast<int>(std::ceil(static_cast<float>(contentWidth + 2 * padding()) / scale)));
}

int32_t LobbyMenu::idealWidth()
{
	const MenuSkin &skin = currentMenuSkin();
	int width = static_cast<int>(static_cast<float>(regularWidth) * skin.metrics().scale);
	for (size_t i = 0; i < list->numItems(); ++i)
	{
		// Wider for a row whose control would be cut short
		if (auto row = std::dynamic_pointer_cast<MenuLabeledRow>(list->getItemAtIdx(i)))
		{
			width = std::max(width, row->idealWidth() + 2 * padding());
		}
	}
	return std::min(width, MenuLayout::current().safeArea().width() - skin.metrics().screenMargin);
}

int LobbyMenu::measureItems()
{
	list->setGeometry(padding(), padding(), idealWidth() - 2 * padding(), list->height());
	int content = 0;
	for (size_t i = 0; i < list->numItems(); ++i)
	{
		auto item = list->getItemAtIdx(i);
		item->setGeometry(item->x(), item->y(), idealWidth() - 2 * padding(), item->idealHeight());
		content += item->height();
	}
	return content;
}

int32_t LobbyMenu::idealHeight()
{
	const int maxHeight = MenuLayout::current().safeArea().height() - currentMenuSkin().metrics().screenMargin;
	auto rows = shrinkingList.lock();
	if (rows)
	{
		rows->setHeightLimit(0);
	}
	int content = measureItems();
	if (rows && content + 2 * padding() > maxHeight)
	{
		// (the list gives up what's over, keeping a few rows)
		const int all = rows->contentHeight();
		const int few = std::min(all, 3 * currentMenuSkin().metrics().rowHeightOneLine);
		rows->setHeightLimit(std::max(few, all - (content + 2 * padding() - maxHeight)));
		content = measureItems();
	}
	return std::min(maxHeight, content + 2 * padding());
}

void LobbyMenu::geometryChanged()
{
	list->setGeometry(padding(), padding(), std::max(0, width() - 2 * padding()), std::max(0, height() - 2 * padding()));
}

void LobbyMenu::display(int xOffset, int yOffset)
{
	currentMenuSkin().drawDialogFrame(menuItemRect(*this, xOffset, yOffset), MenuShapeKind::Card);
}

void LobbyMenu::open(WIDGET &anchor, bool alignRight)
{
	lobbyCloseMenu();
	setGeometry(0, 0, idealWidth(), idealHeight());
	std::weak_ptr<LobbyMenu> weakSelf = std::static_pointer_cast<LobbyMenu>(shared_from_this());
	auto newPopover = PopoverWidget::makePopover(anchor.shared_from_this(), shared_from_this(), PopoverWidget::Style::Interactive, alignRight ? PopoverWidget::Alignment::RightOfParent : PopoverWidget::Alignment::LeftOfParent, Vector2i(0, 2));
	// (the frame draws its shadow)
	newPopover->setDrawsDropShadow(false);
	popover = newPopover;
	openMenu = weakSelf;
}

void LobbyMenu::close()
{
	if (auto strongPopover = popover.lock())
	{
		strongPopover->close();
	}
	popover.reset();
}

bool LobbyMenu::isOpen() const
{
	return !popover.expired();
}

// MARK: - LobbyMenuList

std::shared_ptr<LobbyMenuList> LobbyMenuList::make()
{
	auto rows = std::make_shared<LobbyMenuList>();
	rows->initialize();
	return rows;
}

void LobbyMenuList::initialize()
{
	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);
}

void LobbyMenuList::addRow(const std::shared_ptr<WIDGET> &row)
{
	list->addItem(row);
}

bool LobbyMenuList::empty() const
{
	return list->numItems() == 0;
}

int LobbyMenuList::contentHeight()
{
	return list->idealHeight();
}

int32_t LobbyMenuList::idealHeight()
{
	const int all = contentHeight();
	return heightLimit > 0 ? std::min(all, heightLimit) : all;
}

void LobbyMenuList::geometryChanged()
{
	list->setGeometry(0, 0, width(), height());
}

// MARK: - LobbyColourPicker

std::shared_ptr<LobbyColourPicker> LobbyColourPicker::make(int selected, const std::vector<bool> &available, const OnPick &onPick)
{
	auto picker = std::make_shared<LobbyColourPicker>();
	picker->selected = selected;
	picker->available = available;
	picker->onPick = onPick;
	return picker;
}

int LobbyColourPicker::cell() const
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return std::max(m.smallIconSize + 6, m.chipHeight - 4);
}

int32_t LobbyColourPicker::idealWidth()
{
	return cell() * static_cast<int>(available.size()) + 4;
}

int32_t LobbyColourPicker::idealHeight()
{
	return cell() + 4;
}

int LobbyColourPicker::colourAt(int localX) const
{
	if (available.empty())
	{
		return -1;
	}
	const int w = std::max(1, (width() - 4) / static_cast<int>(available.size()));
	const int index = (localX - 2) / w;
	return (index >= 0 && index < static_cast<int>(available.size())) ? index : -1;
}

void LobbyColourPicker::pick(int colour)
{
	if (colour < 0 || colour >= static_cast<int>(available.size()) || !available[colour] || colour == selected)
	{
		return;
	}
	selected = colour;
	if (onPick)
	{
		auto self = shared_from_this();
		onPick(colour);
	}
}

bool LobbyColourPicker::handleKey(MenuKey key)
{
	if (key != MenuKey::Left && key != MenuKey::Right)
	{
		return false;
	}
	const int step = (key == MenuKey::Left) ? -1 : 1;
	for (int c = selected + step; c >= 0 && c < static_cast<int>(available.size()); c += step)
	{
		if (available[c])
		{
			pick(c);
			return true;
		}
	}
	return true;
}

void LobbyColourPicker::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
}

void LobbyColourPicker::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
	if (pressed && key == WKEY_PRIMARY)
	{
		pick(colourAt(psContext->mx - x()));
	}
	pressed = false;
}

void LobbyColourPicker::run(W_CONTEXT *psContext)
{
	hoverColour = hover ? colourAt(psContext->mx - x()) : -1;
}

void LobbyColourPicker::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = menuItemRect(*this, xOffset, yOffset);
	skin.drawSegmentTrack(rect);
	if (available.empty())
	{
		return;
	}
	const int w = std::max(1, (rect.width() - 4) / static_cast<int>(available.size()));
	for (size_t c = 0; c < available.size(); ++c)
	{
		const WzRect item(rect.x() + 2 + static_cast<int>(c) * w, rect.y() + 2, w, rect.height() - 4);
		MenuState state;
		state.selected = static_cast<int>(c) == selected;
		state.hover = static_cast<int>(c) == hoverColour && available[c];
		state.disabled = !available[c];
		if (state.selected || state.hover)
		{
			skin.drawSegment(item, state);
		}
		const int inset = std::max(2, item.height() / 6);
		lobbyDrawFlag(skin, WzRect(item.x() + inset / 2, item.y() + inset, item.width() - inset, item.height() - 2 * inset), static_cast<int>(c), FACTION_NORMAL);
		if (state.disabled)
		{
			pie_BoxFill(item.x() + 2, item.y() + 2, item.right() - 2, item.bottom() - 2, menuWithAlpha(skin.colors().panelSolid, 150));
		}
	}
	drawFocus(rect);
}
