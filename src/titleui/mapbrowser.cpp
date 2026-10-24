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

#include "mapbrowser.h"

#include "mapbrowserwidgets.h"
#include "mapthumbnailcache.h"
#include "menu/menudialog.h"
#include "menu/menuframe.h"
#include "menu/menulist.h"
#include "menu/menupopups.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/widget/editbox.h"
#include "lib/widget/form.h"
#include "lib/widget/scrollablelist.h"
#include "lib/widget/widget.h"

#include "src/levels.h"
#include "src/mapbrowserinstalled.h"
#include "src/mapfavorites.h"
#include "src/mapgencachedb.h"
#include "src/mapsdatabaseclient.h"
#include "src/mapthumbnailworker.h"
#include "src/urlhelpers.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/// After the last key in the search field, the list filters
static constexpr uint32_t SEARCH_DELAY = 150;
/// A worker job that hasn't answered by then is asked for again (the worker drops jobs from a full queue)
static constexpr uint32_t JOB_EXPIRY = 4000;
/// Stats-only jobs out at once, for the maps the filters wait on
static constexpr size_t MAX_ANALYSIS_JOBS = 12;
static constexpr size_t MAX_PREVIEW_REQUESTS = 6;
static constexpr uint32_t PREVIEW_RETRY_DELAY = 5000;
static constexpr int MAX_PREVIEW_ATTEMPTS = 3;
/// A finished download's full bar shows this long before the list changes
static constexpr uint32_t INSTALL_HOLD = 200;
static constexpr unsigned FULL_THUMBNAIL_SIZE = 256;

static constexpr size_t TAB_INSTALLED = 0;
static constexpr size_t TAB_ONLINE = 1;

class MapBrowserForm;

static std::shared_ptr<W_SCREEN> browserScreen;
static std::weak_ptr<MapBrowserForm> browserForm;
/// This run's analyses (without their thumbnails), by level name, so the list opens with the maps' details
static std::unordered_map<std::string, std::shared_ptr<MapDetailsResult>> knownDetails;

static WzString text(const char *string)
{
	return WzString::fromUtf8(string);
}

static std::string thumbnailKey(const MapBrowserEntry &entry, bool full)
{
	std::string key = entry.source == MapBrowserSource::Online ? "online:" + entry.hashHex : (entry.level ? entry.level->pName : std::string());
	return full ? key + ":full" : key;
}

namespace
{

/// A filter's label (the skin's eyebrow) and its choices
class MapFilterGroup : public WIDGET
{
public:
	static std::shared_ptr<MapFilterGroup> make(const WzString &label, const std::vector<WzString> &choices)
	{
		auto group = std::make_shared<MapFilterGroup>();
		group->label.setText(label);
		group->bar = MenuChoiceBar::makeSegments(choices);
		group->bar->setEvenWidths(false);
		group->attach(group->bar);
		return group;
	}

	const std::shared_ptr<MenuChoiceBar> &choices() const { return bar; }

	int32_t idealWidth() override
	{
		return labelWidth() + bar->idealWidth() + trailingSpace();
	}

	int32_t idealHeight() override
	{
		return mapFilterHeight();
	}

	void geometryChanged() override
	{
		const int labelW = labelWidth();
		bar->setGeometry(labelW, 0, std::max(0, width() - labelW - trailingSpace()), height());
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		label.drawLeft(skin, WzRect(xOffset + x(), yOffset + y(), labelWidth(), height()), skin.colors().label);
	}

	/// The filters' height: less than a chip's, as the advanced filters are compact
	static int mapFilterHeight()
	{
		return currentMenuSkin().metrics().chipHeight - 2;
	}

	/// The space between the filters on a line, and between their lines
	static int spacing()
	{
		return currentMenuSkin().metrics().gap * 4 / 5;
	}

private:
	int labelWidth()
	{
		MenuSkin &skin = currentMenuSkin();
		return label.naturalWidth(skin) + skin.metrics().gap * 2 / 3;
	}

	/// (so groups on a line are twice the spacing apart, and a label doesn't read as the last group's)
	static int trailingSpace()
	{
		return spacing();
	}

	MenuText label{MenuFont::Eyebrow};
	std::shared_ptr<MenuChoiceBar> bar;
};

/// Clear all filters, at the filters' height on their last line
class MapFilterButtonSlot : public WIDGET
{
public:
	static std::shared_ptr<MapFilterButtonSlot> make(const std::shared_ptr<MenuButton> &button)
	{
		auto slot = std::make_shared<MapFilterButtonSlot>();
		slot->button = button;
		slot->attach(button);
		return slot;
	}

	int32_t idealWidth() override
	{
		return button->idealWidth();
	}

	int32_t idealHeight() override
	{
		return MapFilterGroup::mapFilterHeight();
	}

	void geometryChanged() override
	{
		button->setGeometry(0, 0, width(), height());
	}

private:
	std::shared_ptr<MenuButton> button;
};

}

class MapBrowserForm : public WIDGET, public MapListDelegate
{
public:
	static std::shared_ptr<MapBrowserForm> make(const MapBrowserRequest &request, const std::shared_ptr<MenuScreenFrame> &frame);
	~MapBrowserForm() override;

	const MapBrowserRequest &request() const { return spec; }

	const MapBrowserEntry &mapListEntry(size_t index) override;
	std::string mapListThumbnailKey(const MapBrowserEntry &entry, bool full) override;
	void mapListNeedsThumbnail(size_t index, bool full) override;
	nonstd::optional<float> mapListDownloadProgress(const MapBrowserEntry &entry) override;
	void mapListLitChanged(size_t index) override;
	void mapListActivated(size_t index, bool click) override;
	void mapListStarClicked(size_t index) override;
	void mapListMenuRequested(size_t index, const std::shared_ptr<WIDGET> &anchor) override;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;


private:
	enum class OnlineState
	{
		Idle,
		Loading,
		Ready,
		Failed,
		Disabled,
	};
	struct Download
	{
		WzString name;
		float progress = 0.f;
		bool finished = false;
		uint32_t finishedAt = 0;
		std::string installedPath;
	};

	void initialize(const MapBrowserRequest &request, const std::shared_ptr<MenuScreenFrame> &frame);
	void setActions();
	void layOut();
	std::vector<MapBrowserEntry> &entries() { return tab == TAB_ONLINE ? online : installed; }
	nonstd::optional<size_t> &litEntry() { return tab == TAB_ONLINE ? litOnline : litInstalled; }
	MapBrowserEntry *litMap();
	void selectTab(size_t index);
	void refilter();
	void readFilters();
	void clearFilters();
	void updateDetails();
	/// The status bar's keys, with Del where the highlighted map can be deleted
	void updateStatusKeys(bool canDelete);
	void updateEmptyState();
	void updateStatus();
	void updateCounts();
	void showNote(const WzString &note);

	std::unique_ptr<MapThumbnailWorker> makeWorker();
	void loadInstalled();
	void rescanInstalled();
	void requestJob(const MapBrowserEntry &entry, bool full, bool statsOnly, bool highPriority);
	void feedAnalysis();
	void expireJobs();
	void takeResult(const std::shared_ptr<MapDetailsResult> &result);
	void markOnlineInstalled();
	LEVEL_DATASET *installedLevelForHash(const std::string &hashHex);

	void loadOnline(bool forceRefresh);
	void takeIndex(const std::shared_ptr<OnlineMapsIndex> &index);
	void requestPreview(const MapBrowserEntry &entry, bool full);
	void takePreview(const std::string &key, std::unique_ptr<iV_Image> image, bool retryable);
	void startDownload(const MapBrowserEntry &entry);
	void takeDownloadProgress(const std::string &hashHex, uint64_t bytesNow, uint64_t bytesTotal);
	void takeDownloadResult(const std::string &hashHex, const std::shared_ptr<WzMapsDatabase::MapDownloadResult> &result);
	void finishInstall(const std::string &hashHex);

	void actOn(MapBrowserEntry &entry);
	void choose(LEVEL_DATASET *level);
	void toggleStar(MapBrowserEntry &entry);
	void confirmDelete();
	void deleteMap(const std::string &levelName);

	MapBrowserRequest spec;
	std::weak_ptr<MenuScreenFrame> frame;
	nonstd::optional<bool> statusKeysCanDelete;
	std::shared_ptr<MapSourceTabs> tabs;
	std::shared_ptr<MenuSearchField> search;
	MenuText playersLabel{MenuFont::Eyebrow};
	std::shared_ptr<MenuChoiceBar> players;
	std::shared_ptr<MenuChip> starred;
	std::shared_ptr<MenuChip> advanced;
	std::shared_ptr<MapViewToggle> viewToggle;
	std::shared_ptr<MenuFlowRow> advancedRow;
	/// (not a MenuFadeScrollList: its edge fades would cover most of a few lines)
	std::shared_ptr<ScrollableListWidget> advancedScroll;
	std::shared_ptr<MapFilterGroup> sizeFilter;
	std::shared_ptr<MapFilterGroup> oilFilter;
	std::shared_ptr<MapFilterGroup> scavengersFilter;
	std::shared_ptr<MapFilterGroup> startFilter;
	std::shared_ptr<MapFilterGroup> typeFilter;
	std::shared_ptr<MapFilterGroup> tilesetFilter;
	std::shared_ptr<MenuButton> clearButton;
	std::shared_ptr<MenuFadeScrollList> scroll;
	std::shared_ptr<MapListView> listView;
	std::shared_ptr<MapDetailsPane> details;
	std::shared_ptr<MenuParagraph> emptyMessage;
	std::shared_ptr<MenuButton> emptyButton;
	std::function<void ()> emptyAction;
	WzString emptyNote;
	std::shared_ptr<MapBrowserStatus> status;
	std::shared_ptr<MenuButton> cancelButton;
	std::shared_ptr<MenuButton> selectButton;

	std::vector<MapBrowserEntry> installed;
	std::vector<MapBrowserEntry> online;
	std::unordered_map<std::string, size_t> installedByLevel;
	std::unordered_set<std::string> installedHashes;
	std::vector<size_t> visible;
	std::vector<size_t> pending;
	nonstd::optional<size_t> litInstalled;
	nonstd::optional<size_t> litOnline;
	MapBrowserFilterState filter;
	size_t tab = TAB_INSTALLED;
	bool advancedOpen = false;
	bool compact = false;
	/// The details pane doesn't fit: a click on a map chooses it, and the footer has Select map
	bool footerSelect = false;
	bool actionsCompact = false;
	bool actionsSelect = false;
	bool actionsMade = false;
	bool actionsPending = false;
	int openScrolls = 0;
	bool focusPending = false;
	uint32_t refilterAt = 0;
	bool filterDirty = false;
	uint32_t lastFeed = 0;
	uint32_t skinGeneration = UINT32_MAX;
	uint32_t listSkinGeneration = UINT32_MAX;
	WzString note;
	uint32_t noteUntil = 0;
	WzRect playersLabelRect;
	WzRect listRect;

	std::unique_ptr<MapThumbnailWorker> worker;
	/// Worker jobs out, by level name and kind, with when they were asked for
	std::unordered_map<std::string, uint32_t> jobsAt;

	OnlineState onlineState = OnlineState::Idle;
	std::unordered_set<std::string> previewsOut;
	std::unordered_map<std::string, uint32_t> previewRetryAt;
	std::unordered_map<std::string, int> previewAttempts;
	std::unordered_map<std::string, Download> downloads;
	std::string selectAfterDownload;
};

std::shared_ptr<MapBrowserForm> MapBrowserForm::make(const MapBrowserRequest &request, const std::shared_ptr<MenuScreenFrame> &frame)
{
	auto form = std::make_shared<MapBrowserForm>();
	form->initialize(request, frame);
	return form;
}

MapBrowserForm::~MapBrowserForm()
{
	for (const auto &download : downloads)
	{
		if (!download.second.finished)
		{
			WzMapsDatabase::cancelMapDownload(download.first);
		}
	}
	// (joins the worker thread)
	worker.reset();
}

void MapBrowserForm::initialize(const MapBrowserRequest &request, const std::shared_ptr<MenuScreenFrame> &screenFrame)
{
	spec = request;
	frame = screenFrame;
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	auto refilterLater = [weakSelf](uint32_t delay) {
		if (auto self = weakSelf.lock())
		{
			self->readFilters();
			self->refilterAt = wzGetTicks() + delay;
			self->filterDirty = true;
		}
	};

	if (spec.allowOnline)
	{
		tabs = MapSourceTabs::make();
		tabs->setTab(TAB_INSTALLED, text(_("Installed")), MenuIcon::Folder);
		tabs->setTab(TAB_ONLINE, text(_("Online")), MenuIcon::Globe);
		tabs->setOnChange([weakSelf](MapSourceTabs &, size_t index) {
			if (auto self = weakSelf.lock())
			{
				self->selectTab(index);
			}
		});
		screenFrame->setHeaderAccessory(tabs);
	}

	search = MenuSearchField::make(text(_("Search by name or author")));
	search->setOnChange([refilterLater](MenuSearchField &, const WzString &) { refilterLater(SEARCH_DELAY); });
	attach(search);

	// TRANSLATORS: the map browser's filter by how many players a map is for
	playersLabel.setText(text(_("Players")).toUpper());
	std::vector<WzString> counts = {text(P_("players", "Any"))};
	for (int count = 2; count <= MAX_PLAYERS_IN_GUI; ++count)
	{
		counts.push_back(WzString::number(count));
	}
	players = MenuChoiceBar::makeSegments(counts);
	players->setSelectedIndex(spec.players >= 2 && spec.players <= MAX_PLAYERS_IN_GUI ? static_cast<size_t>(spec.players - 1) : 0);
	players->setOnChange([refilterLater](MenuChoiceBar &, size_t) { refilterLater(0); });
	attach(players);

	starred = MenuChip::make(text(_("Starred")));
	starred->setOnClick([refilterLater](MenuControl &) { refilterLater(0); });
	attach(starred);

	advanced = MenuChip::make(text(_("Advanced filters")), false);
	advanced->setOpensMenu(true);
	advanced->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->advancedOpen = !self->advancedOpen;
			self->advanced->setSelected(self->advancedOpen);
			self->layOut();
		}
	});
	attach(advanced);

	viewToggle = MapViewToggle::make();
	viewToggle->setOnChange([weakSelf](MapViewToggle &, bool grid) {
		if (auto self = weakSelf.lock())
		{
			self->listView->setGrid(grid);
			self->listView->scrollToLit();
		}
	});
	attach(viewToggle);

	sizeFilter = MapFilterGroup::make(text(_("Size")).toUpper(), {text(P_("size", "Any")), text(_("Up to 64 × 64")), text("65–128"), text("129–192"), text(_("Over 192"))});
	oilFilter = MapFilterGroup::make(text(_("Oil")).toUpper(), {text(P_("oil", "Any")), text(P_("oil", "Low")), text(P_("oil", "Normal")), text(P_("oil", "High"))});
	scavengersFilter = MapFilterGroup::make(text(_("Scavengers")).toUpper(), {text(P_("scavengers", "Any")), text(P_("scavengers", "With")), text(P_("scavengers", "Without"))});
	startFilter = MapFilterGroup::make(text(_("Start")).toUpper(), {text(P_("start", "Any")), text(P_("start", "Balanced")), text(P_("start", "Unbalanced"))});
	typeFilter = MapFilterGroup::make(text(_("Type")).toUpper(), {text(P_("map type", "Any")), text(P_("map type", "Normal")), text(P_("map type", "Script"))});
	tilesetFilter = MapFilterGroup::make(text(_("Tileset")).toUpper(), {text(P_("tileset", "Any")), mapBrowserTilesetName(MAP_TILESET::ARIZONA), mapBrowserTilesetName(MAP_TILESET::URBAN), mapBrowserTilesetName(MAP_TILESET::ROCKIES)});
	advancedRow = MenuFlowRow::make();
	for (const auto &group : {sizeFilter, oilFilter, scavengersFilter, startFilter, typeFilter, tilesetFilter})
	{
		group->choices()->setOnChange([refilterLater](MenuChoiceBar &, size_t) { refilterLater(0); });
		advancedRow->addWidget(group);
	}
	clearButton = MenuButton::make(text(_("Clear all filters")), MenuButtonKind::Ghost);
	clearButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->clearFilters();
		}
	});
	advancedRow->addWidget(MapFilterButtonSlot::make(clearButton));
	// (a few lines at most: the rest scroll)
	advancedScroll = ScrollableListWidget::make();
	advancedScroll->setBackgroundColor(pal_RGBA(0, 0, 0, 0));
	advancedScroll->setItemSpacing(0);
	// (lines cut by its edges draw cut, without fading)
	advancedScroll->setEdgeFades(0.f, 0.f);
	advancedScroll->addItem(advancedRow);
	attach(advancedScroll);

	scroll = MenuFadeScrollList::make();
	scroll->setItemSpacing(0);
	listView = MapListView::make(std::weak_ptr<MapListDelegate>(std::static_pointer_cast<MapBrowserForm>(shared_from_this())));
	listView->setScrollList(scroll);
	scroll->addItem(listView);
	attach(scroll);

	details = MapDetailsPane::make();
	details->setOnAction([weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			if (MapBrowserEntry *entry = self->litMap())
			{
				self->actOn(*entry);
			}
		}
	});
	details->setOnStar([weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			if (MapBrowserEntry *entry = self->litMap())
			{
				self->toggleStar(*entry);
			}
		}
	});
	details->setOnDelete([weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->confirmDelete();
		}
	});
	attach(details);

	emptyMessage = MenuParagraph::make(WzString(), MenuFont::Body, true);
	attach(emptyMessage);
	emptyButton = MenuButton::make(WzString());
	emptyButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			if (self->emptyAction)
			{
				auto action = self->emptyAction;
				action();
			}
		}
	});
	attach(emptyButton);

	status = MapBrowserStatus::make();
	updateStatusKeys(false);
	cancelButton = MenuButton::make(text(_("Cancel")));
	cancelButton->setOnClick([](MenuControl &) { mapBrowserClose(); });
	selectButton = MenuButton::make(text(_("Select map")), MenuButtonKind::Primary);
	selectButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			if (MapBrowserEntry *entry = self->litMap())
			{
				self->actOn(*entry);
			}
		}
	});

	worker = makeWorker();
	loadInstalled();
	for (size_t i = 0; i < installed.size(); ++i)
	{
		if (installed[i].level && installed[i].level->pName == spec.currentMap)
		{
			litInstalled = i;
			break;
		}
	}
	readFilters();
	refilter();
	if (spec.allowOnline)
	{
		loadOnline(false);
	}
	// (the scroll waits for the first layout, and the focus for the click that opened the browser to end)
	openScrolls = 3;
	focusPending = true;
}

void MapBrowserForm::setActions()
{
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	// (before the frame lays out again, which lays this out)
	actionsCompact = compact;
	actionsSelect = footerSelect;
	actionsMade = true;
	screenFrame->clearActions();
	status->setShowsKeys(!compact);
	if (!compact)
	{
		screenFrame->addAction(status, true);
	}
	if (footerSelect)
	{
		screenFrame->addAction(selectButton);
	}
	screenFrame->addAction(cancelButton);
}

void MapBrowserForm::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	compact = skin.size() == MenuSize::Compact;
	const int w = width();
	const int h = height();
	if (w <= 0 || h <= 0)
	{
		return;
	}
	const int gap = m.gap;
	const int rowH = std::max({search->idealHeight(), players->idealHeight(), starred->idealHeight(), viewToggle->idealHeight()});
	auto place = [rowH](const std::shared_ptr<WIDGET> &widget, int x, int y, int width) {
		const int height = std::min(widget->idealHeight(), rowH);
		widget->setGeometry(x, y + (rowH - height) / 2, width, height);
	};
	// The list keeps room for a few rows under the advanced filters
	const int minListH = 3 * m.rowHeight;
	const int filterLineH = MapFilterGroup::mapFilterHeight();
	const int filterSpacing = MapFilterGroup::spacing();
	const int filterPitch = filterLineH + filterSpacing;
	// (the top of a line under the last whole one shows there are more)
	const int filterPeek = filterLineH * 2 / 5;

	// The filter row: the search field takes what the others leave. When the player counts don't fit beside it, they
	// get their own line
	const int labelW = compact ? 0 : playersLabel.naturalWidth(skin) + gap * 2 / 3;
	players->setEvenWidths(false);
	const int playersW = players->idealWidth();
	const int starW = starred->idealWidth();
	const int toggleW = viewToggle->idealWidth();
	const int minSearch = static_cast<int>(180 * m.scale);
	const int maxSearch = static_cast<int>(300 * m.scale);
	auto othersWidth = [&](int advancedWidth) {
		return starW + (advancedWidth > 0 ? advancedWidth + gap : 0) + toggleW + 2 * gap;
	};
	auto fitsInline = [&](int advancedWidth) {
		return w - othersWidth(advancedWidth) - (labelW + playersW + gap) >= minSearch;
	};
	// The advanced filters are offered where two lines of them and a list a row longer than its least fit under the
	// filter row (not on the smallest screens)
	int advancedW = advanced->idealWidth();
	const int filtersH = fitsInline(advancedW) ? rowH + gap : 2 * (rowH + gap);
	if (h - filtersH < 2 * filterPitch + filterPeek + gap + minListH + m.rowHeight)
	{
		advancedW = 0;
	}
	const bool advancedShown = advancedW > 0;
	const bool playersInline = fitsInline(advancedW);
	int searchW = w - othersWidth(advancedW) - (playersInline ? labelW + playersW + gap : 0);
	searchW = std::max(std::min(searchW, maxSearch), std::min(minSearch, searchW));
	int x = 0;
	place(search, x, 0, searchW);
	x += searchW + gap;
	int y = 0;
	if (playersInline)
	{
		playersLabelRect = WzRect(x, 0, labelW, rowH);
		x += labelW;
		place(players, x, 0, playersW);
		x += playersW + gap;
	}
	else
	{
		playersLabelRect = WzRect();
	}
	place(starred, x, 0, starW);
	x += starW + gap;
	advanced->show(advancedShown);
	if (advancedShown)
	{
		place(advanced, x, 0, advancedW);
	}
	place(viewToggle, w - toggleW, 0, toggleW);
	y += rowH + gap;
	if (!playersInline)
	{
		players->setEvenWidths(true);
		playersLabelRect = WzRect(0, y, labelW, rowH);
		place(players, labelW, y, w - labelW);
		y += rowH + gap;
	}

	// (the list's height with the advanced filters closed)
	const int closedBodyH = h - y;
	// The advanced filters: compact lines, in at most two fifths of the room under the filter row (the rest scroll)
	const bool advancedRowShown = advancedOpen && advancedShown;
	advancedScroll->show(advancedRowShown);
	if (advancedRowShown)
	{
		// The skin's scroll bar, as MenuFadeScrollList has it
		const ScrollBarStyle barStyle = skin.scrollbarStyle();
		advancedScroll->setScrollbarStyle(barStyle);
		if (barStyle == ScrollBarStyle::Overlay)
		{
			advancedScroll->setScrollbarOverlayLook(skin.scrollbarOverlayLook());
			advancedScroll->setScrollbarWidth(m.scrollbarHitWidth);
		}
		else
		{
			advancedScroll->setScrollbarWidth(std::max(8, static_cast<int>(std::lround(12.f * m.scale))));
		}
		advancedRow->setSpacing(filterSpacing);
		// (at the width the scrolling list gives it)
		const int rowW = barStyle == ScrollBarStyle::Overlay ? w : w - advancedScroll->getScrollbarWidth();
		advancedRow->setGeometry(advancedRow->x(), advancedRow->y(), rowW, filterLineH);
		const int wholeH = advancedRow->idealHeight();
		advancedRow->setGeometry(advancedRow->x(), advancedRow->y(), rowW, wholeH);
		const int room = std::min((h - y) * 2 / 5, h - y - gap - minListH);
		int advancedH = wholeH;
		if (wholeH > room)
		{
			// Whole lines, and the top of the next
			const int lines = std::max(1, (room - filterPeek + filterSpacing) / filterPitch);
			advancedH = std::min(wholeH, lines * filterPitch + filterPeek);
		}
		advancedScroll->setGeometry(0, y, w, advancedH);
		advancedScroll->setLayoutDirty();
		y += advancedH + gap;
	}

	// The list, and the details pane at its right where it fits (never in Compact, where it's too narrow): its preview,
	// facts and buttons, and the starting counts (under the advanced filters, their first row at least: the rest fade
	// out). Where it doesn't, a click on a map chooses it
	const int detailsW = compact ? 0 : std::min(static_cast<int>(340 * m.scale), w * 9 / 20);
	const int bodyH = std::max(0, h - y);
	const bool detailsShown = detailsW > 0 && w - detailsW - gap >= static_cast<int>(400 * m.scale)
		&& closedBodyH >= details->minimumHeight(detailsW, true) && bodyH >= details->minimumHeight(detailsW, false);
	const int listW = detailsShown ? w - detailsW - gap : w;
	scroll->setGeometry(0, y, listW, bodyH);
	details->show(detailsShown);
	if (detailsShown)
	{
		details->setGeometry(listW + gap, y, detailsW, bodyH);
	}
	footerSelect = !detailsShown;
	listView->setChoosesOnClick(footerSelect);
	if (!(listRect == WzRect(0, y, listW, bodyH)) || skinGeneration != listSkinGeneration)
	{
		// (the highlighted map stays in view as the list's size or its rows' change: once they're laid out again)
		openScrolls = std::max(openScrolls, 2);
		listSkinGeneration = skinGeneration;
	}
	listRect = WzRect(0, y, listW, bodyH);
	updateEmptyState();
}

void MapBrowserForm::geometryChanged()
{
	layOut();
}

MapBrowserEntry *MapBrowserForm::litMap()
{
	const auto &lit = litEntry();
	if (!lit || *lit >= entries().size())
	{
		return nullptr;
	}
	return &entries()[*lit];
}

void MapBrowserForm::selectTab(size_t index)
{
	if (index == tab)
	{
		return;
	}
	tab = index;
	listView->setOnline(tab == TAB_ONLINE);
	if (tab == TAB_ONLINE && onlineState == OnlineState::Idle)
	{
		loadOnline(false);
	}
	refilter();
	scroll->list()->setScrollPosition(0);
	listView->scrollToLit();
}

void MapBrowserForm::readFilters()
{
	filter.searchText = search->getText();
	const size_t count = players->getSelectedIndex();
	filter.players = count == 0 ? 0 : static_cast<int>(count) + 1;
	filter.starredOnly = starred->isSelected();
	filter.size = static_cast<MapSizeFilter>(sizeFilter->choices()->getSelectedIndex());
	filter.oil = static_cast<MapOilFilter>(oilFilter->choices()->getSelectedIndex());
	filter.scavengers = static_cast<MapScavengersFilter>(scavengersFilter->choices()->getSelectedIndex());
	filter.balance = static_cast<MapBalanceFilter>(startFilter->choices()->getSelectedIndex());
	filter.mapType = static_cast<MapTypeFilter>(typeFilter->choices()->getSelectedIndex());
	filter.tileset = static_cast<MapTilesetFilter>(tilesetFilter->choices()->getSelectedIndex());
	advanced->setCount(filter.activeAdvancedCount() > 0 ? nonstd::optional<int>(static_cast<int>(filter.activeAdvancedCount())) : nonstd::nullopt);
}

void MapBrowserForm::clearFilters()
{
	search->setText(WzString());
	players->setSelectedIndex(0);
	starred->setSelected(false);
	for (const auto &group : {sizeFilter, oilFilter, scavengersFilter, startFilter, typeFilter, tilesetFilter})
	{
		group->choices()->setSelectedIndex(0);
	}
	readFilters();
	refilter();
}

void MapBrowserForm::refilter()
{
	refilterAt = 0;
	filterDirty = false;
	std::vector<MapBrowserEntry> &list = entries();
	MapBrowserFilterResult result = filterMapBrowserEntries(list, filter);
	visible = std::move(result.visibleIndices);
	pending = tab == TAB_INSTALLED ? std::move(result.pendingAnalysisIndices) : std::vector<size_t>();
	listView->setCount(visible.size());

	// The highlighted map stays highlighted while it shows, else the first one is
	auto &lit = litEntry();
	nonstd::optional<size_t> place;
	if (lit)
	{
		auto it = std::find(visible.begin(), visible.end(), *lit);
		if (it != visible.end())
		{
			place = static_cast<size_t>(it - visible.begin());
		}
	}
	if (!place && !visible.empty())
	{
		place = 0;
		lit = visible.front();
	}
	listView->setLit(place, true);
	feedAnalysis();
	updateDetails();
	updateEmptyState();
	updateStatus();
	updateCounts();
}

void MapBrowserForm::updateDetails()
{
	MapBrowserEntry *entry = litMap();
	if (!entry || visible.empty())
	{
		details->setEntry(nullptr, WzString(), std::string());
		selectButton->setDisabled(true);
		updateStatusKeys(false);
		return;
	}
	MapThumbnailCache &cache = MapThumbnailCache::instance();
	std::string previewKey = thumbnailKey(*entry, true);
	if (!cache.known(previewKey))
	{
		mapListNeedsThumbnail(*listView->lit(), true);
		// (the list's thumbnail until the full one comes)
		const std::string small = thumbnailKey(*entry, false);
		if (cache.known(small))
		{
			previewKey = small;
		}
	}
	WzString fileLine;
	if (entry->source == MapBrowserSource::Online)
	{
		fileLine = entry->downloadSize > 0 ? mapBrowserFileSize(entry->downloadSize) : WzString();
	}
	else if (entry->level && entry->level->realFileName)
	{
		PHYSFS_Stat stat;
		if (PHYSFS_stat(entry->level->realFileName, &stat) != 0 && stat.filesize > 0)
		{
			fileLine = mapBrowserFileSize(static_cast<uint64_t>(stat.filesize));
		}
	}
	else
	{
		fileLine = text(_("Built in"));
	}
	details->setEntry(entry, fileLine, previewKey);
	details->setStarred(entry->starred);
	const bool canDelete = entry->source == MapBrowserSource::Installed && mapBrowserCanDeleteInstalledMap(*entry);
	details->setCanDelete(canDelete);
	updateStatusKeys(canDelete);

	WzString label = text(_("Select map"));
	MenuIcon icon = MenuIcon::Check;
	bool enabled = true;
	if (entry->source == MapBrowserSource::Online)
	{
		if (downloads.count(entry->hashHex) > 0)
		{
			label = text(_("Cancel download"));
			icon = MenuIcon::Close;
			enabled = !downloads[entry->hashHex].finished;
		}
		else if (!entry->onlineInstalledLocally)
		{
			label = text(_("Download and select"));
			icon = MenuIcon::Download;
			enabled = !entry->downloadUrls.empty();
		}
	}
	else
	{
		enabled = entry->level != nullptr;
	}
	details->setAction(label, icon, enabled);
	selectButton->setLabel(label);
	selectButton->setDisabled(!enabled);
}

void MapBrowserForm::updateEmptyState()
{
	WzString message;
	WzString buttonLabel;
	emptyAction = nullptr;
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	if (tab == TAB_ONLINE && onlineState == OnlineState::Disabled)
	{
		message = text(_("Online maps aren't available for this version of the game."));
		if (!WzMapsDatabase::disabledInfoLink().empty())
		{
			buttonLabel = text(_("More info"));
			emptyAction = []() { openURLInBrowser(WzMapsDatabase::disabledInfoLink().c_str()); };
		}
	}
	else if (tab == TAB_ONLINE && onlineState == OnlineState::Failed)
	{
		message = text(_("Couldn't load the online maps. Check your connection and try again."));
		buttonLabel = text(_("Retry"));
		emptyAction = [weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->loadOnline(true);
			}
		};
	}
	else if (tab == TAB_ONLINE && onlineState == OnlineState::Loading)
	{
		message = text(_("Loading the online maps…"));
	}
	else if (visible.empty() && !pending.empty())
	{
		message = text(_("Checking which maps match…"));
	}
	else if (visible.empty())
	{
		const bool filtered = !filter.searchText.isEmpty() || filter.players != 0 || filter.activeAdvancedCount() > 0;
		if (filter.starredOnly && !filtered)
		{
			message = text(_("No starred maps yet. Star a map (S) to find it here."));
		}
		else if (filtered || filter.starredOnly)
		{
			message = text(_("No maps match these filters."));
			buttonLabel = text(_("Clear filters"));
			emptyAction = [weakSelf]() {
				if (auto self = weakSelf.lock())
				{
					self->clearFilters();
				}
			};
		}
		else
		{
			message = text(_("No maps found."));
		}
	}
	emptyNote = message;
	const bool shows = !message.isEmpty();
	emptyMessage->show(shows);
	emptyButton->show(shows && !buttonLabel.isEmpty());
	if (!shows)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	emptyMessage->setText(message);
	emptyButton->setLabel(buttonLabel);
	// (a short note centered, a long one wrapped)
	const int textW = std::min({listRect.width() - 2 * m.panelPadX, static_cast<int>(380 * m.scale), static_cast<int>(iV_GetTextWidth(message.toUtf8().c_str(), skin.font(MenuFont::Body))) + 2});
	emptyMessage->setGeometry(listRect.x() + (listRect.width() - textW) / 2, 0, std::max(0, textW), 10);
	const int textH = emptyMessage->idealHeight();
	const int buttonH = emptyButton->visible() ? m.buttonHeight + m.gap : 0;
	const int top = listRect.y() + std::max(0, (listRect.height() - textH - buttonH) / 3);
	emptyMessage->setGeometry(listRect.x() + (listRect.width() - textW) / 2, top, std::max(0, textW), textH);
	if (emptyButton->visible())
	{
		const int buttonW = emptyButton->idealWidth();
		emptyButton->setGeometry(listRect.x() + (listRect.width() - buttonW) / 2, top + textH + m.gap, buttonW, m.buttonHeight);
	}
}

void MapBrowserForm::showNote(const WzString &newNote)
{
	note = newNote;
	noteUntil = wzGetTicks() + 4000;
	updateStatus();
}

void MapBrowserForm::updateStatus()
{
	WzString line;
	bool busy = false;
	size_t analyzing = 0;
	if (tab == TAB_INSTALLED)
	{
		std::unordered_set<std::string> names;
		for (const auto &job : jobsAt)
		{
			const std::string name = job.first.substr(0, job.first.size() - 2);
			auto found = installedByLevel.find(name);
			if (found != installedByLevel.end() && !installed[found->second].detailsKnown)
			{
				names.insert(name);
			}
		}
		analyzing = std::max(pending.size(), names.size());
	}
	if (noteUntil != 0 && wzGetTicks() < noteUntil)
	{
		line = note;
	}
	else if (tab == TAB_INSTALLED && analyzing > 0)
	{
		line = WzString::fromUtf8(astringf(npgettext("map browser", "Analyzing %zu map…", "Analyzing %zu maps…", analyzing), analyzing));
		busy = true;
	}
	else if (tab == TAB_INSTALLED)
	{
		line = WzString::fromUtf8(astringf(npgettext("map browser", "%zu map", "%zu maps", visible.size()), visible.size()));
	}
	else
	{
		switch (onlineState)
		{
		case OnlineState::Idle:
		case OnlineState::Loading:
			line = text(_("Loading the online maps…"));
			busy = true;
			break;
		case OnlineState::Failed:
			line = text(_("Offline"));
			break;
		case OnlineState::Disabled:
			break;
		case OnlineState::Ready:
			line = WzString::fromUtf8(astringf(npgettext("map browser", "%zu map from maps.wz2100.net", "%zu maps from maps.wz2100.net", visible.size()), visible.size()));
			break;
		}
	}
	for (const auto &download : downloads)
	{
		if (download.second.finished)
		{
			continue;
		}
		const int percent = static_cast<int>(download.second.progress * 100.f);
		// TRANSLATORS: in the map browser's status line, ex. "downloading Startup, 62%"
		const WzString what = WzString::fromUtf8(astringf(_("downloading %s, %d%%"), download.second.name.toUtf8().c_str(), percent));
		line = line.isEmpty() ? what : line + text(" · ") + what;
		busy = true;
		break;
	}
	status->setText(line, busy);
}

void MapBrowserForm::updateCounts()
{
	if (!tabs)
	{
		return;
	}
	tabs->setCount(TAB_INSTALLED, WzString::number(static_cast<int>(installed.size())));
	tabs->setCount(TAB_ONLINE, onlineState == OnlineState::Ready ? WzString::number(static_cast<int>(online.size())) : WzString());
}

std::unique_ptr<MapThumbnailWorker> MapBrowserForm::makeWorker()
{
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	return std::make_unique<MapThumbnailWorker>([weakSelf](std::shared_ptr<MapDetailsResult> result) {
		if (auto self = weakSelf.lock())
		{
			self->takeResult(result);
		}
	});
}

void MapBrowserForm::loadInstalled()
{
	installed = enumerateInstalledMapEntries();
	installedByLevel.clear();
	for (size_t i = 0; i < installed.size(); ++i)
	{
		MapBrowserEntry &entry = installed[i];
		if (!entry.level)
		{
			continue;
		}
		installedByLevel[entry.level->pName] = i;
		auto known = knownDetails.find(entry.level->pName);
		if (known != knownDetails.end())
		{
			mapBrowserApplyDetails(entry, *known->second);
			entry.hashHex = known->second->packageHashHex;
		}
		if (entry.hashHex.empty())
		{
			if (auto hash = mapBrowserLookupIndexedPackageHash(entry))
			{
				entry.hashHex = *hash;
			}
		}
		if (!entry.hashHex.empty())
		{
			installedHashes.insert(entry.hashHex);
		}
		entry.starred = mapFavorites_isStarred(entry.displayName, entry.hashHex);
	}
	markOnlineInstalled();
}

void MapBrowserForm::rescanInstalled()
{
	// The worker's jobs were taken from the levels the rescan frees
	worker.reset();
	jobsAt.clear();
	std::string litName;
	if (litInstalled && *litInstalled < installed.size() && installed[*litInstalled].level)
	{
		litName = installed[*litInstalled].level->pName;
	}
	installed.clear();
	installedByLevel.clear();
	if (!mapBrowserRescanInstalledMaps())
	{
		debug(LOG_ERROR, "The map list couldn't be read again");
	}
	loadInstalled();
	worker = makeWorker();
	litInstalled = nonstd::nullopt;
	auto found = installedByLevel.find(litName);
	if (found != installedByLevel.end())
	{
		litInstalled = found->second;
	}
	updateCounts();
}

void MapBrowserForm::requestJob(const MapBrowserEntry &entry, bool full, bool statsOnly, bool highPriority)
{
	if (!entry.level || !worker)
	{
		return;
	}
	const std::string tag = entry.level->pName + (statsOnly ? "\ns" : (full ? "\nf" : "\nt"));
	if (jobsAt.count(tag) > 0)
	{
		return;
	}
	auto job = mapBrowserMakeMetadataJob(entry, statsOnly, full ? FULL_THUMBNAIL_SIZE : MapDetailsResult::MAP_THUMBNAIL_MAX_SIZE);
	if (!job)
	{
		return;
	}
	jobsAt[tag] = wzGetTicks();
	worker->request(*job, highPriority);
}

void MapBrowserForm::feedAnalysis()
{
	lastFeed = wzGetTicks();
	size_t out = 0;
	for (const auto &job : jobsAt)
	{
		out += job.first.back() == 's' ? 1 : 0;
	}
	auto feed = [this, &out](const MapBrowserEntry &entry) {
		if (out >= MAX_ANALYSIS_JOBS)
		{
			return false;
		}
		if (entry.level && jobsAt.count(entry.level->pName + "\ns") == 0)
		{
			requestJob(entry, false, true, false);
			++out;
		}
		return true;
	};
	if (tab == TAB_INSTALLED)
	{
		// The maps the filters wait on
		for (size_t index : pending)
		{
			if (index < installed.size() && !installed[index].detailsKnown && !feed(installed[index]))
			{
				break;
			}
		}
	}
	else if (onlineState == OnlineState::Ready)
	{
		// The downloaded maps whose package hash isn't known yet, to tell which online maps are installed
		for (const auto &entry : installed)
		{
			if (entry.level && entry.level->realFileName && entry.hashHex.empty() && !entry.detailsKnown && !feed(entry))
			{
				break;
			}
		}
	}
}

void MapBrowserForm::expireJobs()
{
	const uint32_t now = wzGetTicks();
	for (auto it = jobsAt.begin(); it != jobsAt.end();)
	{
		it = now - it->second > JOB_EXPIRY ? jobsAt.erase(it) : std::next(it);
	}
}

void MapBrowserForm::takeResult(const std::shared_ptr<MapDetailsResult> &result)
{
	if (!result)
	{
		return;
	}
	const std::string name = result->levelName;
	const bool wantedFull = jobsAt.erase(name + "\nf") > 0;
	const bool wantedSmall = jobsAt.erase(name + "\nt") > 0;
	jobsAt.erase(name + "\ns");

	MapThumbnailCache &cache = MapThumbnailCache::instance();
	if (!result->loaded)
	{
		cache.store(name, iV_Image());
		cache.store(name + ":full", iV_Image());
	}
	else if (!result->statsOnly)
	{
		iV_Image image = std::move(result->thumbnail);
		result->thumbnail.clear();
		const unsigned side = std::max(image.width(), image.height());
		if (side == 0)
		{
			if (wantedSmall)
			{
				cache.store(name, iV_Image());
			}
			if (wantedFull)
			{
				cache.store(name + ":full", iV_Image());
			}
		}
		else if (side > MapDetailsResult::MAP_THUMBNAIL_MAX_SIZE)
		{
			cache.store(name + ":full", std::move(image));
		}
		else
		{
			// A map this small has the same preview at both sizes
			if (wantedFull)
			{
				iV_Image copy;
				if (copy.duplicate(image))
				{
					cache.store(name + ":full", std::move(copy));
				}
			}
			cache.store(name, std::move(image));
		}
	}
	result->thumbnail.clear();
	knownDetails[name] = result;

	auto found = installedByLevel.find(name);
	if (found == installedByLevel.end())
	{
		return;
	}
	MapBrowserEntry &entry = installed[found->second];
	const bool wasKnown = entry.detailsKnown;
	mapBrowserApplyDetails(entry, *result);
	if (!result->packageHashHex.empty() && entry.hashHex != result->packageHashHex)
	{
		entry.hashHex = result->packageHashHex;
		installedHashes.insert(entry.hashHex);
		mapFavorites_recordHashForName(entry.displayName, entry.hashHex);
		entry.starred = mapFavorites_isStarred(entry.displayName, entry.hashHex);
		markOnlineInstalled();
	}
	listView->refreshTexts();
	if (!wasKnown && !pending.empty())
	{
		filterDirty = true;
	}
	if (tab == TAB_INSTALLED && litInstalled == found->second)
	{
		updateDetails();
	}
	updateStatus();
}

void MapBrowserForm::markOnlineInstalled()
{
	bool changed = false;
	for (auto &entry : online)
	{
		const bool has = !entry.hashHex.empty() && installedHashes.count(entry.hashHex) > 0;
		changed = changed || has != entry.onlineInstalledLocally;
		entry.onlineInstalledLocally = has;
	}
	if (changed && tab == TAB_ONLINE)
	{
		listView->refreshTexts();
		updateDetails();
	}
}

LEVEL_DATASET *MapBrowserForm::installedLevelForHash(const std::string &hashHex)
{
	for (const auto &entry : installed)
	{
		if (entry.hashHex == hashHex && entry.level)
		{
			return entry.level;
		}
	}
	return nullptr;
}

void MapBrowserForm::loadOnline(bool forceRefresh)
{
	if (WzMapsDatabase::isDisabled())
	{
		onlineState = OnlineState::Disabled;
	}
	else
	{
		onlineState = OnlineState::Loading;
		std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
		WzMapsDatabase::loadIndex(forceRefresh, [weakSelf](std::shared_ptr<OnlineMapsIndex> index) {
			if (auto self = weakSelf.lock())
			{
				self->takeIndex(index);
			}
		});
	}
	if (tab == TAB_ONLINE)
	{
		updateEmptyState();
		updateStatus();
	}
}

void MapBrowserForm::takeIndex(const std::shared_ptr<OnlineMapsIndex> &index)
{
	if (!index || !index->success)
	{
		debug(LOG_INFO, "The online maps couldn't be loaded: %s", index ? index->errorDetail.c_str() : "no index");
		onlineState = WzMapsDatabase::isDisabled() ? OnlineState::Disabled : OnlineState::Failed;
		if (tab == TAB_ONLINE)
		{
			refilter();
		}
		return;
	}
	onlineState = OnlineState::Ready;
	std::string litHash;
	if (litOnline && *litOnline < online.size())
	{
		litHash = online[*litOnline].hashHex;
	}
	online = std::move(index->maps);
	litOnline = nonstd::nullopt;
	for (size_t i = 0; i < online.size(); ++i)
	{
		MapBrowserEntry &entry = online[i];
		entry.starred = mapFavorites_isStarred(entry.displayName, entry.hashHex);
		if (!litHash.empty() && entry.hashHex == litHash)
		{
			litOnline = i;
		}
	}
	markOnlineInstalled();
	updateCounts();
	if (tab == TAB_ONLINE)
	{
		refilter();
	}
}

void MapBrowserForm::requestPreview(const MapBrowserEntry &entry, bool full)
{
	const std::string key = thumbnailKey(entry, full);
	if (previewsOut.count(key) > 0 || previewsOut.size() >= MAX_PREVIEW_REQUESTS)
	{
		return;
	}
	if (entry.previewUrl.empty() || entry.hashHex.empty())
	{
		MapThumbnailCache::instance().store(key, iV_Image());
		return;
	}
	auto retry = previewRetryAt.find(key);
	if (retry != previewRetryAt.end() && wzGetTicks() < retry->second)
	{
		return;
	}
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	auto onDone = [weakSelf, key](std::unique_ptr<iV_Image> image, bool retryable) {
		if (auto self = weakSelf.lock())
		{
			self->takePreview(key, std::move(image), retryable);
		}
		else if (image)
		{
			MapThumbnailCache::instance().store(key, std::move(*image));
		}
	};
	previewsOut.insert(key);
	const bool started = full ? WzMapsDatabase::requestPreviewFullSize(entry.hashHex, entry.previewUrl, onDone) : WzMapsDatabase::requestPreview(entry.hashHex, entry.previewUrl, onDone);
	if (!started)
	{
		// (one is out for this map already, at the other size)
		previewsOut.erase(key);
		previewRetryAt[key] = wzGetTicks() + 500;
	}
}

void MapBrowserForm::takePreview(const std::string &key, std::unique_ptr<iV_Image> image, bool retryable)
{
	previewsOut.erase(key);
	if (image)
	{
		MapThumbnailCache::instance().store(key, std::move(*image));
		previewRetryAt.erase(key);
		if (tab == TAB_ONLINE)
		{
			if (MapBrowserEntry *entry = litMap())
			{
				if (key == thumbnailKey(*entry, true))
				{
					updateDetails();
				}
			}
		}
		return;
	}
	if (retryable && ++previewAttempts[key] < MAX_PREVIEW_ATTEMPTS)
	{
		previewRetryAt[key] = wzGetTicks() + PREVIEW_RETRY_DELAY;
		return;
	}
	MapThumbnailCache::instance().store(key, iV_Image());
}

void MapBrowserForm::startDownload(const MapBrowserEntry &entry)
{
	if (entry.downloadUrls.empty() || downloads.count(entry.hashHex) > 0)
	{
		return;
	}
	const std::string hashHex = entry.hashHex;
	Download &download = downloads[hashHex];
	download.name = entry.displayName;
	selectAfterDownload = hashHex;
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	WzMapsDatabase::downloadAndInstallMap(entry, [weakSelf, hashHex](uint64_t bytesNow, uint64_t bytesTotal) {
		if (auto self = weakSelf.lock())
		{
			self->takeDownloadProgress(hashHex, bytesNow, bytesTotal);
		}
	}, [weakSelf, hashHex](std::shared_ptr<WzMapsDatabase::MapDownloadResult> result) {
		if (auto self = weakSelf.lock())
		{
			self->takeDownloadResult(hashHex, result);
		}
	});
	updateDetails();
	updateStatus();
}

void MapBrowserForm::takeDownloadProgress(const std::string &hashHex, uint64_t bytesNow, uint64_t bytesTotal)
{
	auto it = downloads.find(hashHex);
	if (it == downloads.end() || bytesTotal == 0)
	{
		return;
	}
	it->second.progress = std::min(1.f, static_cast<float>(static_cast<double>(bytesNow) / static_cast<double>(bytesTotal)));
	updateStatus();
}

void MapBrowserForm::takeDownloadResult(const std::string &hashHex, const std::shared_ptr<WzMapsDatabase::MapDownloadResult> &result)
{
	auto it = downloads.find(hashHex);
	if (it == downloads.end())
	{
		return;
	}
	if (!result || !result->success)
	{
		const WzString name = it->second.name;
		downloads.erase(it);
		if (selectAfterDownload == hashHex)
		{
			selectAfterDownload.clear();
		}
		if (result && result->cancelled)
		{
			showNote(text(_("Download cancelled")));
		}
		else
		{
			debug(LOG_INFO, "The map %s couldn't be downloaded: %s", name.toUtf8().c_str(), result ? result->errorDetail.c_str() : "no result");
			showNote(WzString::fromUtf8(astringf(_("Couldn't download %s"), name.toUtf8().c_str())));
		}
		listView->refreshTexts();
		updateDetails();
		return;
	}
	it->second.progress = 1.f;
	it->second.finished = true;
	it->second.finishedAt = wzGetTicks();
	it->second.installedPath = result->installedPath;
	updateDetails();
	updateStatus();
}

void MapBrowserForm::finishInstall(const std::string &hashHex)
{
	auto it = downloads.find(hashHex);
	if (it == downloads.end())
	{
		return;
	}
	const Download download = it->second;
	downloads.erase(it);
	rescanInstalled();
	LEVEL_DATASET *level = mapBrowserFindInstalledMap(download.installedPath);
	if (level)
	{
		auto found = installedByLevel.find(level->pName);
		if (found != installedByLevel.end())
		{
			installed[found->second].hashHex = hashHex;
		}
	}
	installedHashes.insert(hashHex);
	markOnlineInstalled();
	listView->refreshTexts();
	refilter();
	if (selectAfterDownload != hashHex)
	{
		showNote(WzString::fromUtf8(astringf(_("%s is installed"), download.name.toUtf8().c_str())));
		return;
	}
	selectAfterDownload.clear();
	if (!level)
	{
		debug(LOG_ERROR, "The downloaded map isn't in the map list: %s", download.installedPath.c_str());
		showNote(text(_("The map was downloaded, but couldn't be loaded")));
		return;
	}
	choose(level);
}

const MapBrowserEntry &MapBrowserForm::mapListEntry(size_t index)
{
	return entries()[visible[std::min(index, visible.size() - 1)]];
}

std::string MapBrowserForm::mapListThumbnailKey(const MapBrowserEntry &entry, bool full)
{
	MapThumbnailCache &cache = MapThumbnailCache::instance();
	const std::string key = thumbnailKey(entry, full);
	if (!cache.known(key))
	{
		// The other size, until this one comes
		const std::string other = thumbnailKey(entry, !full);
		if (cache.known(other) && !full)
		{
			return other;
		}
	}
	return key;
}

void MapBrowserForm::mapListNeedsThumbnail(size_t index, bool full)
{
	if (index >= visible.size())
	{
		return;
	}
	const MapBrowserEntry &entry = entries()[visible[index]];
	if (entry.source == MapBrowserSource::Online)
	{
		requestPreview(entry, full);
	}
	else
	{
		requestJob(entry, full, false, true);
	}
}

nonstd::optional<float> MapBrowserForm::mapListDownloadProgress(const MapBrowserEntry &entry)
{
	auto it = downloads.find(entry.hashHex);
	if (it == downloads.end())
	{
		return nonstd::nullopt;
	}
	return it->second.progress;
}

void MapBrowserForm::mapListLitChanged(size_t index)
{
	if (index < visible.size())
	{
		litEntry() = visible[index];
		updateDetails();
	}
}

void MapBrowserForm::updateStatusKeys(bool canDelete)
{
	if (statusKeysCanDelete == canDelete)
	{
		return;
	}
	statusKeysCanDelete = canDelete;
	std::vector<std::pair<WzString, WzString>> keys = {{text(_("Esc")), text(_("Cancel"))}, {text(_("Enter")), text(_("Select"))}, {text("S"), text(_("Star"))}};
	if (canDelete)
	{
		keys.push_back({text(_("Del")), text(_("Delete"))});
	}
	status->setKeys(keys);
}

void MapBrowserForm::mapListActivated(size_t index, bool click)
{
	if (index >= visible.size())
	{
		return;
	}
	litEntry() = visible[index];
	updateDetails();
	MapBrowserEntry &entry = entries()[visible[index]];
	// (a click on a map that's downloading doesn't cancel it: Enter or Cancel download does)
	if (click && downloads.count(entry.hashHex) > 0)
	{
		return;
	}
	actOn(entry);
}

void MapBrowserForm::mapListStarClicked(size_t index)
{
	if (index < visible.size())
	{
		toggleStar(entries()[visible[index]]);
	}
}

void MapBrowserForm::mapListMenuRequested(size_t index, const std::shared_ptr<WIDGET> &anchor)
{
	if (index >= visible.size())
	{
		return;
	}
	litEntry() = visible[index];
	updateDetails();
	const MapBrowserEntry &entry = entries()[visible[index]];
	WzString actionLabel = text(_("Select map"));
	MenuIcon actionIcon = MenuIcon::Check;
	if (entry.source == MapBrowserSource::Online)
	{
		if (downloads.count(entry.hashHex) > 0)
		{
			actionLabel = text(_("Cancel download"));
			actionIcon = MenuIcon::Close;
		}
		else if (!entry.onlineInstalledLocally)
		{
			actionLabel = text(_("Download and select"));
			actionIcon = MenuIcon::Download;
		}
	}
	// (each item acts on the highlighted map, which is this one while the menu is open)
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	auto menu = menuMakePopoverMenu();
	auto action = MenuPopupItem::make(actionLabel, actionIcon);
	action->setOnClick([weakSelf]() {
		widgScheduleTask([weakSelf]() {
			auto self = weakSelf.lock();
			MapBrowserEntry *lit = self ? self->litMap() : nullptr;
			if (lit)
			{
				self->actOn(*lit);
			}
		});
	});
	menuAddPopoverItem(*menu, action);
	auto star = MenuPopupItem::make(entry.starred ? text(_("Remove star")) : text(_("Star")), entry.starred ? MenuIcon::StarFilled : MenuIcon::Star);
	star->setOnClick([weakSelf]() {
		widgScheduleTask([weakSelf]() {
			auto self = weakSelf.lock();
			MapBrowserEntry *lit = self ? self->litMap() : nullptr;
			if (lit)
			{
				self->toggleStar(*lit);
			}
		});
	});
	menuAddPopoverItem(*menu, star);
	if (entry.source == MapBrowserSource::Installed && mapBrowserCanDeleteInstalledMap(entry))
	{
		auto remove = MenuPopupItem::make(text(_("Delete map")), MenuIcon::Trash);
		remove->setOnClick([weakSelf]() {
			widgScheduleTask([weakSelf]() {
				if (auto self = weakSelf.lock())
				{
					self->confirmDelete();
				}
			});
		});
		menuAddPopoverItem(*menu, remove);
	}
	menu->openMenu(anchor, PopoverWidget::Alignment::LeftOfParent);
}

void MapBrowserForm::actOn(MapBrowserEntry &entry)
{
	if (entry.source == MapBrowserSource::Installed)
	{
		choose(entry.level);
		return;
	}
	auto download = downloads.find(entry.hashHex);
	if (download != downloads.end())
	{
		if (!download->second.finished)
		{
			WzMapsDatabase::cancelMapDownload(entry.hashHex);
		}
		return;
	}
	if (entry.onlineInstalledLocally)
	{
		choose(installedLevelForHash(entry.hashHex));
		return;
	}
	startDownload(entry);
}

void MapBrowserForm::choose(LEVEL_DATASET *level)
{
	if (!level)
	{
		return;
	}
	// (after this frame's widgets ran: choosing rebuilds the lobby's)
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	const std::string levelName = level->pName;
	widgScheduleTask([weakSelf, levelName]() {
		auto self = weakSelf.lock();
		if (!self)
		{
			return;
		}
		auto found = self->installedByLevel.find(levelName);
		if (found == self->installedByLevel.end() || !self->installed[found->second].level)
		{
			return;
		}
		LEVEL_DATASET *chosen = self->installed[found->second].level;
		if (self->spec.onSelect && !self->spec.onSelect(chosen))
		{
			self->showNote(text(_("This map can't be used in this game")));
			return;
		}
		mapBrowserClose();
	});
}

void MapBrowserForm::toggleStar(MapBrowserEntry &entry)
{
	const bool on = !entry.starred;
	mapFavorites_setStarred(entry.displayName, entry.hashHex, on);
	// The same map on the other tab
	for (auto *list : {&installed, &online})
	{
		for (auto &other : *list)
		{
			if (other.displayName == entry.displayName || (!entry.hashHex.empty() && other.hashHex == entry.hashHex))
			{
				other.starred = mapFavorites_isStarred(other.displayName, other.hashHex);
			}
		}
	}
	entry.starred = on;
	listView->refreshTexts();
	if (filter.starredOnly)
	{
		refilter();
	}
	else
	{
		updateDetails();
	}
}

void MapBrowserForm::confirmDelete()
{
	MapBrowserEntry *entry = litMap();
	if (!entry || entry->source != MapBrowserSource::Installed || !entry->level || !mapBrowserCanDeleteInstalledMap(*entry))
	{
		return;
	}
	std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
	const std::string levelName = entry->level->pName;
	MenuConfirmDialog dialog;
	dialog.title = text(_("Delete map?"));
	dialog.message = WzString::fromUtf8(astringf(_("%s will be deleted from your maps folder."), entry->displayName.toUtf8().c_str()));
	dialog.confirmLabel = text(_("Delete"));
	dialog.destructive = true;
	dialog.onConfirm = [weakSelf, levelName]() {
		if (auto self = weakSelf.lock())
		{
			self->deleteMap(levelName);
		}
	};
	menuShowConfirmDialog(dialog, screenPointer.lock());
}

void MapBrowserForm::deleteMap(const std::string &levelName)
{
	auto found = installedByLevel.find(levelName);
	if (found == installedByLevel.end())
	{
		return;
	}
	const WzString name = installed[found->second].displayName;
	const std::string hashHex = installed[found->second].hashHex;
	switch (mapBrowserDeleteInstalledMap(installed[found->second]))
	{
	case MapDeleteResult::Deleted:
		break;
	case MapDeleteResult::IsSelectedMap:
		showNote(text(_("The game's current map can't be deleted")));
		return;
	case MapDeleteResult::NotDeletable:
	case MapDeleteResult::Failed:
		showNote(WzString::fromUtf8(astringf(_("Couldn't delete %s"), name.toUtf8().c_str())));
		return;
	}
	knownDetails.erase(levelName);
	if (!hashHex.empty())
	{
		installedHashes.erase(hashHex);
	}
	rescanInstalled();
	markOnlineInstalled();
	refilter();
	showNote(WzString::fromUtf8(astringf(_("%s was deleted"), name.toUtf8().c_str())));
}

void MapBrowserForm::run(W_CONTEXT *)
{
	const uint32_t now = wzGetTicks();
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	// The frame sizes the tabs and the buttons to their texts
	const bool tabsGrew = tabs && tabs->parent() && tabs->idealWidth() > tabs->width();
	const bool selectChanged = selectButton->parent() && selectButton->idealWidth() != selectButton->width();
	if (tabsGrew || selectChanged)
	{
		if (auto screenFrame = frame.lock())
		{
			screenFrame->geometryChanged();
		}
	}
	if ((!actionsMade || actionsCompact != compact || actionsSelect != footerSelect) && !actionsPending)
	{
		// (not while the frame runs its children: this changes them)
		actionsPending = true;
		std::weak_ptr<MapBrowserForm> weakSelf = std::static_pointer_cast<MapBrowserForm>(shared_from_this());
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->actionsPending = false;
				self->setActions();
			}
		});
	}
	if (openScrolls > 0 && scroll->height() > 0)
	{
		// (the list takes a few frames to lay out its height)
		--openScrolls;
		listView->updateHeight();
		listView->scrollToLit();
	}
	if (focusPending && !mouseDown(MOUSE_LMB) && !mousePressed(MOUSE_LMB))
	{
		focusPending = false;
		if (auto screenFrame = frame.lock())
		{
			screenFrame->setFocusedControl(listView);
		}
	}
	if (filterDirty && now >= refilterAt)
	{
		readFilters();
		refilter();
	}
	if (now - lastFeed > 250)
	{
		expireJobs();
		feedAnalysis();
		if (noteUntil != 0 && now >= noteUntil)
		{
			noteUntil = 0;
		}
		updateStatus();
	}
	std::vector<std::string> installedNow;
	for (const auto &download : downloads)
	{
		if (download.second.finished && now - download.second.finishedAt >= INSTALL_HOLD)
		{
			installedNow.push_back(download.first);
		}
	}
	for (const auto &hashHex : installedNow)
	{
		finishInstall(hashHex);
	}

	// S stars the highlighted map, Delete deletes it, Enter chooses it when no control has the focus
	auto screenFrame = frame.lock();
	if (W_EDITBOX::currentEditBox() != nullptr || menuOverlayOpen(screenPointer.lock()) || !screenFrame)
	{
		return;
	}
	// (after the pointer took the focus away, the arrow keys go back to the list)
	if (!screenFrame->focusedControl() && (keyPressed(KEY_UPARROW) || keyPressed(KEY_DOWNARROW)) && listView->count() > 0)
	{
		screenFrame->setFocusedControl(listView);
	}
	if (keyPressed(KEY_S))
	{
		if (MapBrowserEntry *entry = litMap())
		{
			toggleStar(*entry);
		}
	}
	else if (keyPressed(KEY_DELETE))
	{
		confirmDelete();
	}
	else if ((keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)) && !screenFrame->focusedControl())
	{
		inputLoseFocus();
		if (MapBrowserEntry *entry = litMap())
		{
			actOn(*entry);
		}
	}
}

void MapBrowserForm::display(int xOffset, int yOffset)
{
	if (playersLabelRect.width() > 0 && players->visible())
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect(xOffset + x() + playersLabelRect.x(), yOffset + y() + playersLabelRect.y(), playersLabelRect.width(), playersLabelRect.height());
		playersLabel.drawLeft(skin, rect, skin.colors().label);
	}
}

void mapBrowserOpen(const MapBrowserRequest &request, const std::shared_ptr<W_SCREEN> &over)
{
	if (browserScreen)
	{
		return;
	}
	// The keys are the browser's (ex. not the lobby's chat box's)
	if (auto editBox = W_EDITBOX::currentEditBox())
	{
		editBox->stopEditing();
	}
	browserScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	// (the frame handles Esc, and the screens under it get no input)
	scrim->onCancelPressed = nullptr;
	scrim->swallowsInput = true;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	browserScreen->psForm->attach(scrim);

	auto frame = MenuScreenFrame::make(text(_("Select map")), MenuPanelWidth::Dialog);
	frame->setMaxPanelWidth(1280);
	frame->setMaxPanelHeight(800);
	frame->setPublishesHints(false);
	if (!request.context.isEmpty())
	{
		frame->setBreadcrumb({request.context});
	}
	frame->setOnBack([]() { mapBrowserClose(); });
	scrim->attach(frame);
	auto form = MapBrowserForm::make(request, frame);
	frame->setContent(form);
	browserForm = form;

	if (over)
	{
		widgRegisterOverlayScreenOnTopOfScreen(browserScreen, over);
	}
	else
	{
		widgRegisterOverlayScreen(browserScreen, 900);
	}

	// Keeps the analysis cache within its size limit
	if (WzMapGenCacheDB *cacheDB = mapGenCacheDB())
	{
		cacheDB->pruneToBudget();
	}
}

void mapBrowserClose()
{
	if (!browserScreen)
	{
		return;
	}
	std::function<void ()> onClose;
	if (auto form = browserForm.lock())
	{
		onClose = form->request().onClose;
	}
	widgRemoveOverlayScreen(browserScreen);
	browserScreen.reset();
	browserForm.reset();
	MapThumbnailCache::instance().releaseTextures();
	if (onClose)
	{
		onClose();
	}
}

bool mapBrowserIsOpen()
{
	return browserScreen != nullptr;
}

void mapBrowserShutdown()
{
	mapBrowserClose();
	MapThumbnailCache::instance().clear();
	knownDetails.clear();
}
