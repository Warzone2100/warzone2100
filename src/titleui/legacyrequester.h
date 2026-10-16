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

#ifndef __INCLUDED_SRC_TITLEUI_LEGACYREQUESTER_H__
#define __INCLUDED_SRC_TITLEUI_LEGACYREQUESTER_H__

/**
 * The old load, replay and challenge requesters, shown on their own until their new screens replace them (the
 * Single Player menu used to host them). When one closes without starting anything, the main menu comes back.
 */

#include "titleui.h"

#include <memory>

enum class LegacyRequester : uint8_t
{
	None,              ///< whichever one is opened after this screen starts (ex. the challenges, from the lobby)
	LoadCampaign,
	LoadSkirmish,
	SkirmishReplay,
	MultiplayerReplay,
	Challenges,
};

class WzLegacyRequesterTitleUI : public WzTitleUI
{
public:
	/// `returnTo`: the screen to go back to (the main menu if none)
	WzLegacyRequesterTitleUI(std::shared_ptr<WzTitleUI> returnTo, LegacyRequester requester);
	void start() override;
	TITLECODE run() override;
	void render() override;

private:
	void goBack();

	std::shared_ptr<WzTitleUI> returnTo;
	LegacyRequester requester;
	bool opened = false;
};

#endif // __INCLUDED_SRC_TITLEUI_LEGACYREQUESTER_H__
