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

#ifndef __INCLUDED_SRC_TITLEUI_MAPBROWSERWIDGETS_H__
#define __INCLUDED_SRC_TITLEUI_MAPBROWSERWIDGETS_H__

/**
 * The map browser's own widgets, drawn by the menu skin: the Installed and Online tabs, the list and grid view
 * switch, the list of maps (rows or cards, only those in view drawn), the details pane, and the status line.
 */

#include "menu/menukeyhints.h"
#include "menu/menuwidgets.h"
#include "src/mapbrowsermodel.h"

#include <array>
#include <memory>
#include <unordered_map>

#include <nonstd/optional.hpp>

class MenuFadeScrollList;

/// A tileset's name, as the browser shows it
WzString mapBrowserTilesetName(MAP_TILESET tileset);
/// A size bucket's name (ex. "Tiny" for up to 64 x 64)
WzString mapBrowserSizeName(MapSizeFilter size);
/// A file size (ex. "96 KB", "1.4 MB")
WzString mapBrowserFileSize(uint64_t bytes);

/// Draws a map's thumbnail (by its key in the MapThumbnailCache) fitted in the rectangle, over the skin's well. While
/// the map is being analyzed (or has no image) the well shows a question mark
void mapBrowserDrawThumbnail(MenuSkin &skin, const std::string &key, const WzRect &rect, bool unknown, MenuText &questionMark);

/// The Installed and Online tabs: each an icon, a label and a count. Left and Right move between them
class MapSourceTabs : public MenuControl
{
public:
	typedef std::function<void (MapSourceTabs &, size_t index)> OnChange;

	static std::shared_ptr<MapSourceTabs> make();
	void setTab(size_t index, const WzString &label, MenuIcon icon);
	void setCount(size_t index, const WzString &count);
	void setSelectedIndex(size_t index, bool notify = false);
	size_t getSelectedIndex() const { return selectedIndex; }
	void setOnChange(const OnChange &handler) { onChange = handler; }
	/// Each tab's rectangle, in its own coordinates
	std::array<WzRect, 2> tabRects();

	bool handleKey(MenuKey key) override;
	void activate() override {}
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	struct Tab
	{
		MenuText label{MenuFont::BodyBold};
		MenuText count{MenuFont::Small};
		MenuIcon icon = MenuIcon::Folder;
	};
	int tabWidth(Tab &tab, const MenuSkin &skin);
	int tabAt(int localX, int localY);

	std::array<Tab, 2> tabs;
	size_t selectedIndex = 0;
	int hoverIndex = -1;
	int pressedIndex = -1;
	OnChange onChange;
};

/// The list or grid switch: two icon segments
class MapViewToggle : public MenuControl
{
public:
	typedef std::function<void (MapViewToggle &, bool grid)> OnChange;

	static std::shared_ptr<MapViewToggle> make();
	void setGrid(bool value, bool notify = false);
	bool isGrid() const { return grid; }
	void setOnChange(const OnChange &handler) { onChange = handler; }

	bool handleKey(MenuKey key) override;
	void activate() override;
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }

private:
	int segmentAt(int localX) const;

	bool grid = false;
	int hoverIndex = -1;
	int pressedIndex = -1;
	OnChange onChange;
};

/// A button with a star, gold when on (starring a map)
class MapStarButton : public MenuControl
{
public:
	static std::shared_ptr<MapStarButton> make();
	void setOn(bool value) { on = value; }
	bool isOn() const { return on; }

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	std::string getTip() override;

private:
	bool on = false;
};

/// What the list of maps asks the browser for each map it shows (by its place in the list)
class MapListDelegate
{
public:
	virtual ~MapListDelegate() = default;
	virtual const MapBrowserEntry &mapListEntry(size_t index) = 0;
	/// The map's thumbnail in the MapThumbnailCache, at the small (list) or full (grid) size
	virtual std::string mapListThumbnailKey(const MapBrowserEntry &entry, bool full) = 0;
	/// The map came into view and its thumbnail isn't known yet
	virtual void mapListNeedsThumbnail(size_t index, bool full) = 0;
	/// How far its download is (0 to 1), if it's downloading
	virtual nonstd::optional<float> mapListDownloadProgress(const MapBrowserEntry &entry) = 0;
	virtual void mapListLitChanged(size_t index) = 0;
	/// Chosen: Enter, a double-click, or a click where the list chooses on a click (`click` says which)
	virtual void mapListActivated(size_t index, bool click) = 0;
	virtual void mapListStarClicked(size_t index) = 0;
	/// A right-click or a touch long-press on a map: its menu opens under `anchor`
	virtual void mapListMenuRequested(size_t index, const std::shared_ptr<WIDGET> &anchor) = 0;
};

/// The maps, as rows or as cards in a grid. It sits in a MenuFadeScrollList as its one item (as tall as all its rows),
/// and draws and lays out text only for the maps in view.
/// One map is highlighted (clicked, or moved to with the arrow keys while the list has the focus)
class MapListView : public MenuControl
{
public:
	static std::shared_ptr<MapListView> make(const std::weak_ptr<MapListDelegate> &delegate);

	void setScrollList(const std::shared_ptr<MenuFadeScrollList> &list) { scrollList = list; }
	/// A click on a map chooses it (where nothing shows the highlighted map's details), not only highlights it
	void setChoosesOnClick(bool value) { choosesOnClick = value; }
	void setGrid(bool value);
	bool isGrid() const { return grid; }
	/// Online maps: the file size, Installed, or the download's progress under the player count
	void setOnline(bool value) { online = value; texts.clear(); }
	/// How many maps it shows (its texts are made again)
	void setCount(size_t count);
	size_t count() const { return itemCount; }
	void setLit(nonstd::optional<size_t> index, bool scrollIntoView);
	nonstd::optional<size_t> lit() const { return litIndex; }
	/// The maps' details changed: their texts are made again (only those in view, as they draw)
	void refreshTexts() { ++textRevision; }
	/// A map's rectangle, in its own coordinates
	WzRect itemRect(size_t index) const;
	/// Which maps are in view (first, one past the last)
	std::pair<size_t, size_t> visibleRange() const;
	void scrollToLit();
	/// Makes it as tall as its rows (after the count, the view or the width changed)
	void updateHeight();

	bool handleKey(MenuKey key) override;
	void activate() override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;
	int32_t idealWidth() override;

private:
	struct ItemTexts
	{
		MenuText name{MenuFont::BodyBold};
		MenuText sub{MenuFont::RowSub};
		MenuText players{MenuFont::SmallBold};
		MenuText playersLabel{MenuFont::Small};
		MenuText extra{MenuFont::Small};
		MenuText progress{MenuFont::Small};
		MenuText badge{MenuFont::Badge};
		uint32_t revision = UINT32_MAX;
		WzString displayName;
		std::string hashHex;
	};
	struct Geometry
	{
		int rowHeight = 54;
		int columns = 1;
		int cardWidth = 150;
		int cardHeight = 200;
		int gap = 10;
	};
	Geometry geometryFor(const MenuSkin &skin) const;
	nonstd::optional<size_t> itemAt(int localX, int localY) const;
	bool inStar(size_t index, int localX, int localY) const;
	WzRect starRect(const WzRect &item) const;
	/// The width of the rows' players column (made again when the skin changes)
	int rightColumnWidth(const MenuSkin &skin) const;
	ItemTexts &textsFor(size_t index, const MapBrowserEntry &entry);
	void drawRow(MenuSkin &skin, size_t index, const WzRect &rect);
	void drawCard(MenuSkin &skin, size_t index, const WzRect &rect);
	void moveLit(int by);
	void requestMenu(size_t index, int localX, int localY);

	std::weak_ptr<MapListDelegate> delegate;
	std::shared_ptr<WIDGET> menuAnchor; ///< where a map's menu opens (at the pointer)
	std::weak_ptr<MenuFadeScrollList> scrollList;
	std::unordered_map<size_t, ItemTexts> texts;
	MenuText questionMark{MenuFont::Title};
	size_t itemCount = 0;
	nonstd::optional<size_t> litIndex;
	nonstd::optional<size_t> hoverIndex;
	nonstd::optional<size_t> pressedIndex;
	bool pressedOnStar = false;
	bool hoverOnStar = false;
	nonstd::optional<size_t> secondaryIndex; ///< where a right-click went down
	uint32_t touchPressAt = 0;               ///< when a touch press went down (0: not a touch)
	Vector2i touchPressPos = Vector2i(0, 0);  ///< where it went down, on the screen
	uint32_t lastReleaseAt = 0;
	nonstd::optional<size_t> lastReleaseIndex;
	uint32_t textRevision = 0;
	uint32_t skinGeneration = UINT32_MAX;
	mutable uint32_t rightColumnGeneration = UINT32_MAX;
	mutable int rightColumn = 0;
	int laidOutWidth = -1;
	bool grid = false;
	bool online = false;
	bool choosesOnClick = false;
	bool wasFocused = false;
};

/// The highlighted map's details: its preview, facts, starting counts,
/// and the buttons to choose it, star it and delete it
class MapDetailsPane : public WIDGET
{
public:
	static std::shared_ptr<MapDetailsPane> make();

	/// The map to show (nullptr: none). `fileLine` says what its file is (ex. "96 KB · built in")
	void setEntry(const MapBrowserEntry *entry, const WzString &fileLine, const std::string &previewKey);
	void setAction(const WzString &label, MenuIcon icon, bool enabled);
	void setStarred(bool value);
	void setCanDelete(bool value);
	void setOnAction(const std::function<void ()> &handler) { onAction = handler; }
	void setOnStar(const std::function<void ()> &handler) { onStar = handler; }
	void setOnDelete(const std::function<void ()> &handler) { onDelete = handler; }
	const std::shared_ptr<MenuButton> &actionButton() const { return action; }
	const std::shared_ptr<MapStarButton> &starButton() const { return star; }
	const std::shared_ptr<MenuButton> &deleteButton() const { return trash; }
	bool hasEntry() const { return shown; }
	/// The height it needs at a width: for its preview, facts and buttons, and the whole starting counts or their
	/// first row
	int minimumHeight(int forWidth, bool wholeTable) const;
	/// Where the preview, name and facts drew last (screen coordinates)
	WzRect headRect() const { return lastHeadRect; }
	/// Where the starting counts table is (screen coordinates), and whether all of it shows
	WzRect tableRect() const { return lastTableRect; }
	bool tableCut() const { return lastTableCut; }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

private:
	void initialize();
	void layOut();
	int previewSize(const MenuSkin &skin, int forWidth) const;

	struct Fact
	{
		MenuText label{MenuFont::Small};
		MenuText value{MenuFont::Small};
	};
	struct CountRow
	{
		MenuText label{MenuFont::Small};
		std::vector<std::unique_ptr<MenuText>> values;
	};
	MenuText name{MenuFont::RowValue};
	MenuText author{MenuFont::RowSub};
	MenuText emptyText{MenuFont::Body};
	MenuText tableTitle{MenuFont::Eyebrow};
	MenuText noCounts{MenuFont::Small};
	MenuText questionMark{MenuFont::Title};
	std::vector<std::unique_ptr<Fact>> facts;
	std::vector<std::unique_ptr<MenuText>> columnHeads;
	std::vector<std::unique_ptr<CountRow>> countRows;
	std::string previewKey;
	bool analyzing = false;
	bool shown = false;
	std::shared_ptr<MenuButton> action;
	std::shared_ptr<MapStarButton> star;
	std::shared_ptr<MenuButton> trash;
	std::function<void ()> onAction;
	std::function<void ()> onStar;
	std::function<void ()> onDelete;
	WzRect lastHeadRect;
	WzRect lastTableRect;
	bool lastTableCut = false;
	uint32_t skinGeneration = UINT32_MAX;
};

/// The status line at the left of the action bar: a note (with a spinner while something loads), then the keys
class MapBrowserStatus : public WIDGET
{
public:
	static std::shared_ptr<MapBrowserStatus> make();
	void setText(const WzString &text, bool busy);
	const WzString &getText() const { return note.getText(); }
	void setKeys(const std::vector<std::pair<WzString, WzString>> &keys);
	void setShowsKeys(bool value) { showsKeys = value; }

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	struct Key
	{
		MenuText cap{MenuFont::SmallBold};
		MenuText what{MenuFont::Small};
	};
	MenuText note{MenuFont::Small};
	std::vector<std::unique_ptr<Key>> keys;
	MenuGamepadHints gamepadHints;
	bool busy = false;
	bool showsKeys = true;
};

#endif // __INCLUDED_SRC_TITLEUI_MAPBROWSERWIDGETS_H__
