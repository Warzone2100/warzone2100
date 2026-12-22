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

#ifndef __INCLUDED_SRC_TITLEUI_CAMPAIGN_CHALLENGEBROWSER_H__
#define __INCLUDED_SRC_TITLEUI_CAMPAIGN_CHALLENGEBROWSER_H__

/**
 * The Challenges screen: the challenges at the left, grouped by where they come from (the game's own, the challenges
 * folder, mods), each with its map's thumbnail and the best result. At the right, the selected one's map, description,
 * best result and the settings it fixes. Tabs show all of them, those not won and those won. The search field
 * filters by name, map and description. Start challenge (Enter, or a double click) opens its lobby.
 */

#include "playwidgets.h"
#include "../../challenge.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class ChallengeDetail;
class ChallengeRow;
class MenuButton;
class MenuChoiceBar;
class MenuFadeScrollList;
class MenuHeaderBar;
class MenuParagraph;
class MenuScreenFrame;
class MenuSearchField;
class MenuSectionLabel;

class ChallengeBrowser : public WIDGET
{
public:
	typedef std::function<void (const ChallengeEntry &entry)> OnStart;
	static std::shared_ptr<MenuScreenFrame> makeScreen(const std::function<void ()> &onBack, const OnStart &onStart);
	static std::shared_ptr<ChallengeBrowser> fromScreen(const std::shared_ptr<MenuScreenFrame> &frame);

	/// Starts the selected challenge
	void startSelected();

	// For tests
	std::vector<PlayPart> describe() const;
	size_t tabCount() const;
	void selectTab(size_t index);
	size_t rowCount() const { return rows.size(); }
	void selectRow(size_t index);
	void setSearch(const std::string &text);

	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;

private:
	void build();
	void buildActions();
	void layOut();
	void placeHeader(bool tabsUp);
	void rebuildList();
	void updateTabLabels();
	bool inTab(const ChallengeEntry &entry, size_t index) const;
	bool matchesSearch(const ChallengeEntry &entry) const;
	void select(const std::shared_ptr<ChallengeRow> &row);
	std::shared_ptr<ChallengeRow> selectedRow() const;
	void thumbnailArrived(const std::string &levelName);

	std::weak_ptr<MenuScreenFrame> frame;
	OnStart onStart;
	std::shared_ptr<PlayMapThumbnails> thumbnails;
	std::vector<std::shared_ptr<const ChallengeEntry>> challenges;
	std::vector<std::shared_ptr<ChallengeRow>> rows;
	std::vector<std::shared_ptr<MenuSectionLabel>> groupLabels;
	std::shared_ptr<MenuParagraph> emptyNote;
	std::shared_ptr<MenuChoiceBar> tabs;
	std::shared_ptr<MenuSearchField> searchField;
	std::shared_ptr<MenuHeaderBar> headerBar; ///< Compact: holds the tabs
	int tabsInHeader = -1;
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<ChallengeDetail> detail;
	std::shared_ptr<MenuKeyHints> keyHints;
	std::shared_ptr<MenuButton> startButton;
	std::string selectedPath;
	std::string search;
	size_t tab = 0;
	bool actionsCompact = false;
	bool actionsBuilt = false;
	bool actionsRebuildScheduled = false;
	uint32_t skinGeneration = UINT32_MAX;
};

class WzChallengesTitleUI : public WzPlayTitleUI
{
public:
	explicit WzChallengesTitleUI(std::shared_ptr<WzTitleUI> parent) : WzPlayTitleUI(parent) {}
	std::shared_ptr<ChallengeBrowser> getBrowser() const { return ChallengeBrowser::fromScreen(getFrame()); }

protected:
	std::shared_ptr<MenuScreenFrame> makeFrame() override;
	const char *activityName() const override { return "Challenges"; }
};

#endif // __INCLUDED_SRC_TITLEUI_CAMPAIGN_CHALLENGEBROWSER_H__
