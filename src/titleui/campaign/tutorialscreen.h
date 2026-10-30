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

#ifndef __INCLUDED_SRC_TITLEUI_CAMPAIGN_TUTORIALSCREEN_H__
#define __INCLUDED_SRC_TITLEUI_CAMPAIGN_TUTORIALSCREEN_H__

/**
 * The Tutorial screen: a list of the ways to learn the game (the tutorial and Fast Play), each row with its map,
 * what it is and who it's for. Choosing a row (a click, the arrow keys) changes what the Start button starts, and
 * Enter or a double click starts it.
 */

#include "playwidgets.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class MenuButton;
class MenuFadeScrollList;
class MenuScreenFrame;
class TutorialRow;

enum class TutorialChoice : uint8_t
{
	Tutorial = 0,
	FastPlay = 1,
};

class TutorialScreen : public WIDGET
{
public:
	typedef std::function<void (TutorialChoice choice)> OnStart;
	static std::shared_ptr<MenuScreenFrame> makeScreen(const std::function<void ()> &onBack, const OnStart &onStart);
	static std::shared_ptr<TutorialScreen> fromScreen(const std::shared_ptr<MenuScreenFrame> &frame);

	void choose(TutorialChoice choice);
	TutorialChoice chosen() const { return choice; }
	void start();

	// For tests
	std::vector<PlayPart> describe() const;

	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;

private:
	void build();
	void buildActions();

	std::weak_ptr<MenuScreenFrame> frame;
	OnStart onStart;
	std::shared_ptr<PlayMapThumbnails> thumbnails;
	std::shared_ptr<MenuFadeScrollList> list;
	std::vector<std::shared_ptr<TutorialRow>> rows;
	std::shared_ptr<MenuKeyHints> keyHints;
	std::shared_ptr<MenuButton> startButton;
	TutorialChoice choice = TutorialChoice::Tutorial;
	bool actionsCompact = false;
	bool actionsBuilt = false;
	bool actionsRebuildScheduled = false;
};

class WzTutorialTitleUI : public WzPlayTitleUI
{
public:
	explicit WzTutorialTitleUI(std::shared_ptr<WzTitleUI> parent) : WzPlayTitleUI(parent) {}
	std::shared_ptr<TutorialScreen> getTutorialScreen() const { return TutorialScreen::fromScreen(getFrame()); }

protected:
	std::shared_ptr<MenuScreenFrame> makeFrame() override;
	const char *activityName() const override { return "Tutorial"; }
};

#endif // __INCLUDED_SRC_TITLEUI_CAMPAIGN_TUTORIALSCREEN_H__
