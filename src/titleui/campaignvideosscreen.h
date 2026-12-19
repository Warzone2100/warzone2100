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


#ifndef __INCLUDED_SRC_TITLEUI_CAMPAIGNVIDEOSSCREEN_H__
#define __INCLUDED_SRC_TITLEUI_CAMPAIGNVIDEOSSCREEN_H__

/**
 * The Campaign videos screen: picks a quality and downloads the campaign videos (campaignvideos.h), shows the
 * download's progress (it goes on in the background when the screen is left), and switches or removes the videos
 * the game downloaded. On the title screens it's a menu screen of its own, and over a game it's a page of the in-game
 * Options window (with its buttons at the bottom of the page).
 */

#include "lib/framework/frame.h"
#include "lib/framework/geometry.h"
#include "lib/widget/widget.h"

#include "campaign/playwidgets.h"

#include <memory>
#include <string>
#include <vector>

/// Opens the screen: on the title screens over the current title UI, over a game in the in-game Options window
void showCampaignVideosScreen(const std::shared_ptr<W_SCREEN> &currentScreen);

/// The screen's content. `ingame`: for the in-game Options window
std::shared_ptr<WIDGET> makeCampaignVideosForm(bool ingame);

/// The card at the top of Options' Video Playback section: the videos' state, and a button to the screen
std::shared_ptr<WIDGET> makeCampaignVideosOptionsCard();

/// The packages' sizes, ex. "167 MB or 520 MB"
std::string campaignVideoSizesText();

/// Whether the Campaign screen shows the strip for the Original Campaign (the videos are missing, and the game can
/// download them)
bool campaignVideosStripWanted();
/// The strip: that the videos are missing (or downloading), with a button to the Campaign videos screen
std::shared_ptr<WIDGET> makeCampaignVideosStrip();

class WzCampaignVideosTitleUI : public WzPlayTitleUI
{
public:
	/// `breadcrumb`: the screens it was opened from (ex. Options / Interface), if any
	WzCampaignVideosTitleUI(std::shared_ptr<WzTitleUI> parent, const std::vector<WzString> &breadcrumb = {})
		: WzPlayTitleUI(parent), breadcrumb(breadcrumb) {}

protected:
	std::shared_ptr<MenuScreenFrame> makeFrame() override;
	const char *activityName() const override { return "Campaign Videos"; }

private:
	std::vector<WzString> breadcrumb;
};

/// For tests: the parts of a Campaign videos form (ex. "hero", "quality:enhanced", "progress", "button:primary")
std::vector<PlayPart> campaignVideosDescribe(const std::shared_ptr<WIDGET> &form);

#endif // __INCLUDED_SRC_TITLEUI_CAMPAIGNVIDEOSSCREEN_H__
