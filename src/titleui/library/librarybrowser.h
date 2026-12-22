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

#ifndef __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYBROWSER_H__
#define __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYBROWSER_H__

/**
 * The Load game, Save game and Replays screens: one wide panel with the saves (or replays) at the left, grouped by
 * when they were made, and the selected one's preview and details at the right.
 *
 * Load game has a tab for each kind of save (Campaign, Skirmish, Challenges), Replays one for each kind of replay.
 * Save game lists the saves of the game being played's kind, under a field for a new save's name: Save makes a new
 * save (asking first if one has that name), Overwrite replaces the selected one. The search field filters by name and
 * map. Click selects, double click (or Enter) loads, Del deletes (after asking). Where there's no room for both panes,
 * the details show in place of the list, and Back returns to it.
 *
 * The browser is a menu frame's content. It reads the listing when it's made, and each row's details and preview as
 * the row comes into view (LibraryPreviews).
 */

#include "lib/widget/widget.h"
#include "../../loadsave.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class LibraryDetail;
struct LibraryItem;
class LibraryListPane;
class LibraryPreviews;
class LibraryRow;
class LibrarySaveNote;
class MenuButton;
class MenuChoiceBar;
class MenuFadeScrollList;
class MenuHeaderBar;
class MenuKeyHints;
class MenuListDetail;
class MenuScreenFrame;
class MenuSearchField;
class MenuSectionLabel;

enum class LibraryMode : uint8_t
{
	Load,
	Save,
	Replays,
};

struct LibraryBrowserSpec
{
	LibraryMode mode = LibraryMode::Load;
	/// Over a game being played (no Design Bay behind it)
	bool inGame = false;
	std::vector<WzString> breadcrumb;
	/// Load: the tab it opens on (0 Campaign, 1 Skirmish, 2 Challenges). Replays: (0 All, 1 Skirmish, 2 Multiplayer)
	size_t initialTab = 0;
	std::function<void ()> onBack;
	std::function<void (const SavedGameEntry &entry)> onLoad;
	/// Save: the name to save as, and the saves it replaces (those that have that name)
	std::function<void (const std::string &name, const std::vector<SavedGameEntry> &replacing)> onSave;
	std::function<void (const ReplayEntry &entry)> onWatch;
};

/// One part of a library screen, for tests: what it is, where (screen coordinates), its state
struct LibraryPart
{
	std::string name;  ///< ex. "panel", "tab:1", "row:3", "group:0", "detail", "button:load"
	WzRect rect;
	bool shown = true;
	bool selected = false;
	int minHeight = 0; ///< the least height it may have (touch targets), 0 if none
	std::string text;
};

class LibraryBrowser : public WIDGET
{
public:
	/// The screen's frame, with the browser as its content
	static std::shared_ptr<MenuScreenFrame> makeScreen(const LibraryBrowserSpec &spec);
	/// The browser in a frame made by makeScreen
	static std::shared_ptr<LibraryBrowser> fromScreen(const std::shared_ptr<MenuScreenFrame> &frame);

	LibraryMode mode() const { return spec.mode; }
	/// Reads the listing again
	void reload();

	// For tests
	std::vector<LibraryPart> describe() const;
	size_t tabCount() const;
	void selectTab(size_t index);
	size_t rowCount() const { return rows.size(); }
	void selectRow(size_t index);
	void setSearch(const std::string &text);
	/// Single pane: the details in place of the list (or back to the list)
	void showDetails(bool value);

	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;

private:
	void build();
	void buildActions();
	void layOut();
	void placeHeader(bool tabsInHeader);
	void loadItems();
	void rebuildList();
	void updateTabLabels();
	bool inTab(const LibraryItem &item, size_t index) const;
	bool matchesSearch(const LibraryItem &item) const;
	void refreshRow(LibraryRow &row);
	void itemChanged(const std::string &path);
	void select(const std::shared_ptr<LibraryRow> &row, bool showDetailPane);
	std::shared_ptr<LibraryRow> selectedRow() const;
	void open(const std::shared_ptr<const LibraryItem> &item);
	void saveNew();
	void confirmDelete();
	void deleteItem(const std::shared_ptr<const LibraryItem> &item);
	WzString rowTitle(const LibraryItem &item) const;

	LibraryBrowserSpec spec;
	std::weak_ptr<MenuScreenFrame> frame;
	std::shared_ptr<LibraryPreviews> previews;
	std::vector<std::shared_ptr<const LibraryItem>> items; ///< all of them, newest first
	std::vector<std::shared_ptr<LibraryRow>> rows;  ///< the ones in the list, in order
	std::vector<std::shared_ptr<MenuSectionLabel>> groupLabels;
	std::shared_ptr<MenuChoiceBar> tabs;
	std::shared_ptr<LibrarySaveNote> saveNote;
	std::shared_ptr<MenuSearchField> searchField;
	std::shared_ptr<MenuHeaderBar> headerBar; ///< Compact: holds the tabs and the search
	int tabsInHeader = -1;
	std::shared_ptr<MenuSearchField> nameField;
	std::shared_ptr<MenuButton> saveButton;
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<LibraryListPane> listPane;
	std::shared_ptr<LibraryDetail> detail;
	std::shared_ptr<MenuListDetail> listDetail;
	std::shared_ptr<MenuKeyHints> keyHints;
	std::shared_ptr<MenuButton> folderButton;
	std::shared_ptr<W_SCREEN> dialog;
	std::string selectedKey;
	std::string search;
	size_t tab = 0;
	bool actionsCompact = false;
	bool actionsBuilt = false;
	bool actionsRebuildScheduled = false;
	uint32_t skinGeneration = UINT32_MAX;
};

/// When a save or replay was made: "21:14" (today), "Thu 22:47" (this week) or the date, or in a sentence ("today at
/// 21:14")
std::string libraryFormatWhen(int64_t epoch, bool sentence = false);
/// "6 h 41 min" or "38 min", for game time in milliseconds
std::string libraryFormatPlayed(uint32_t gameTime);

#endif // __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYBROWSER_H__
