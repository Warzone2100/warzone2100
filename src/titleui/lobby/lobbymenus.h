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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYMENUS_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYMENUS_H__

/**
 * The lobby's popover menus: a player's menu (team, color, faction, chat, and the moves, kick and ban), the seat
 * menu (open, closed, an AI), difficulties, your status, and Chat options. A LobbyMenu is a column of rows in the
 * skin's dialog frame: a header, labeled choices (segments, color flags, switches), notes and actions. It scrolls
 * when it's taller than the screen. A click outside it or Esc closes it.
 */

#include "src/titleui/menu/menuwidgets.h"

#include "lib/widget/popover.h"

#include <functional>
#include <memory>
#include <vector>

class MenuFadeScrollList;

/// Rows in a LobbyMenu that scroll on their own: where the menu would be taller than the screen, the list gives up the
/// height (down to a few rows), so the rest of the menu stays in view
class LobbyMenuList : public WIDGET
{
public:
	static std::shared_ptr<LobbyMenuList> make();
	void addRow(const std::shared_ptr<WIDGET> &row);
	bool empty() const;
	/// Its rows' height
	int contentHeight();
	/// The most it takes, or 0 for all its rows (the menu sets it)
	void setHeightLimit(int limit) { heightLimit = limit; }
	int32_t idealHeight() override;
	void geometryChanged() override;

private:
	void initialize();
	std::shared_ptr<MenuFadeScrollList> list;
	int heightLimit = 0;
};

class LobbyMenu : public WIDGET
{
public:
	/// A menu `width` wide at the Regular size (scaled with the skin)
	static std::shared_ptr<LobbyMenu> make(int width);

	/// The title, a badge after it, a line under it and a note at the right
	void addHeader(const WzString &title, const WzString &badge = WzString(), MenuTone badgeTone = MenuTone::Accent, const WzString &subtitle = WzString(), const WzString &right = WzString());
	/// A label (and a note after it, smaller) with a control at the right
	void addRow(const WzString &label, const WzString &note, const std::shared_ptr<WIDGET> &control);
	/// Segments: `onChange` gets the chosen index. Disabled: shown, not changeable
	std::shared_ptr<MenuChoiceBar> addChoices(const WzString &label, const WzString &note, const std::vector<WzString> &labels, size_t selected, const std::function<void (size_t)> &onChange, bool enabled = true);
	std::shared_ptr<MenuToggle> addToggle(const WzString &label, const WzString &note, bool on, const std::function<void (bool)> &onChange, bool enabled = true);
	/// An action: closes the menu, then runs `onClick`
	void addAction(MenuIcon icon, const WzString &label, const WzString &hint, const std::function<void ()> &onClick, bool danger = false, bool enabled = true);
	/// A choice in a list of them (ex. an AI): lit if `selected`, closes the menu when picked
	void addPick(const WzString &label, const WzString &hint, bool selected, const std::function<void ()> &onClick, nonstd::optional<MenuIcon> icon = nonstd::nullopt, const std::string &tip = std::string());
	/// A choice with what it does wrapped under its name (ex. a game option's values)
	void addChoice(const WzString &label, const WzString &description, bool selected, const std::function<void ()> &onClick);
	void addSection(const WzString &label);
	void addParagraph(const WzString &text);
	void addDivider();
	/// Empty space, \p gaps times the skin's gap high (ex. between a status line and a field)
	void addSpace(float gaps = 1.f);
	void addWidget(const std::shared_ptr<WIDGET> &widget);
	/// Rows that scroll on their own where the menu would be taller than the screen (one such list in a menu)
	void addList(const std::shared_ptr<LobbyMenuList> &rows);
	/// Puts the notes of the rows added after this under their labels (else after the label, on its line)
	void setNotesBelowLabels(bool value) { notesBelow = value; }
	/// Widens it to give its items \p contentWidth pixels, if that's wider (it still fits the screen)
	void fitContentWidth(int contentWidth);

	/// Opens it under `anchor` (its right edge on the anchor's, or its left edge), closing any lobby menu open
	void open(WIDGET &anchor, bool alignRight = true);
	void close();
	bool isOpen() const;

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	void initialize(int width);
	int padding() const;

	int measureItems();
	int regularWidth = 360;
	bool notesBelow = false;
	std::shared_ptr<MenuFadeScrollList> list;
	std::weak_ptr<LobbyMenuList> shrinkingList;
	std::weak_ptr<PopoverWidget> popover;
};

/// The lobby menu that is open now, if any
std::shared_ptr<LobbyMenu> lobbyOpenMenu();
void lobbyCloseMenu();

/// A row of color flags to pick from (Left and Right move the choice when it has the focus)
class LobbyColourPicker : public MenuControl
{
public:
	typedef std::function<void (int colour)> OnPick;
	/// `available[c]`: color c may be picked
	static std::shared_ptr<LobbyColourPicker> make(int selected, const std::vector<bool> &available, const OnPick &onPick);
	/// Shows \p colour as the chosen one, without calling onPick (ex. the host turned a pick down)
	void setSelected(int colour) { selected = colour; }
	bool handleKey(MenuKey key) override;
	void activate() override {}
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	int colourAt(int localX) const;
	int cell() const;
	void pick(int colour);
	int selected = 0;
	int hoverColour = -1;
	std::vector<bool> available;
	OnPick onPick;
};

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYMENUS_H__
