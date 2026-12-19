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

#ifndef __INCLUDED_SRC_TITLEUI_CAMPAIGN_CAMPAIGNSCREEN_H__
#define __INCLUDED_SRC_TITLEUI_CAMPAIGN_CAMPAIGNSCREEN_H__

/**
 * The Campaign screen: the campaigns at the left (the original campaign, then the campaign mods in mods/campaign),
 * and the selected one's banner, description and start options at the right: the difficulty, the balance (the
 * original campaign's), the level to start at and the tweak options, which a dialog edits. Start game starts it.
 *
 * The campaign mods are read on a thread: the original campaign shows at once, and the mods join the list when
 * they've been read.
 */

#include "playwidgets.h"
#include "../campaign.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct CampaignEntry;
class CampaignDetail;
class CampaignRow;
class CampaignOptionRow;
class CampaignTweaksControl;
class CampaignDialog;
class MenuButton;
class MenuFadeScrollList;
class MenuParagraph;
class MenuScreenFrame;
class MenuSectionLabel;

class CampaignScreen : public WIDGET
{
public:
	/// The screen's frame, with the campaign screen as its content
	static std::shared_ptr<MenuScreenFrame> makeScreen(const std::function<void ()> &onBack);
	static std::shared_ptr<CampaignScreen> fromScreen(const std::shared_ptr<MenuScreenFrame> &frame);
	~CampaignScreen() override;

	/// Starts the selected campaign with the chosen options
	void startGame();
	void openTweaks();
	/// Shows what the original campaign's balances are
	void openBalanceHelp();
	void closeDialog();

	// For tests
	std::vector<PlayPart> describe() const;
	bool modsLoaded() const { return modsRead; }
	size_t campaignCount() const { return rows.size(); }
	void selectCampaign(size_t index);
	bool dialogOpen() const;

	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;

private:
	void build();
	void buildActions();
	void layOut();
	void setCampaignMods(std::vector<WzCampaignModInfo> mods);
	void rebuildList();
	void select(const std::shared_ptr<CampaignRow> &row);
	void showDetail(const std::shared_ptr<CampaignEntry> &entry);
	std::shared_ptr<CampaignRow> selectedRow() const;
	void balanceChanged(size_t index);
	void tweaksChanged();
	/// Shows a dialog over the screen
	void showDialog(const std::shared_ptr<CampaignDialog> &shownDialog);

	std::weak_ptr<MenuScreenFrame> frame;
	std::vector<std::shared_ptr<CampaignEntry>> entries;
	std::vector<WzCampaignModInfo> campaignMods;
	std::vector<CampaignBalanceChoice> balances;  ///< the available ones
	size_t balanceIndex = 0;
	size_t startIndex = 0;
	std::vector<std::shared_ptr<CampaignRow>> rows;
	std::shared_ptr<MenuSectionLabel> modsLabel;
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<CampaignDetail> detail;
	std::shared_ptr<CampaignOptionRow> tweaksRow;
	std::shared_ptr<CampaignTweaksControl> tweaksControl;
	std::shared_ptr<MenuKeyHints> keyHints;
	std::shared_ptr<MenuButton> startButton;
	std::shared_ptr<W_SCREEN> dialogScreen;
	std::weak_ptr<CampaignDialog> dialog;
	std::shared_ptr<std::vector<WzCampaignTweakOptionSetting>> tweaks;
	bool modsRead = false;
	bool actionsCompact = false;
	bool actionsBuilt = false;
	bool actionsRebuildScheduled = false;
	uint32_t skinGeneration = UINT32_MAX;
};

class WzCampaignScreenTitleUI : public WzPlayTitleUI
{
public:
	explicit WzCampaignScreenTitleUI(std::shared_ptr<WzTitleUI> parent) : WzPlayTitleUI(parent) {}
	std::shared_ptr<CampaignScreen> getCampaignScreen() const { return CampaignScreen::fromScreen(getFrame()); }

	void start() override;

protected:
	std::shared_ptr<MenuScreenFrame> makeFrame() override;
	const char *activityName() const override { return "Campaign"; }
};

#endif // __INCLUDED_SRC_TITLEUI_CAMPAIGN_CAMPAIGNSCREEN_H__
