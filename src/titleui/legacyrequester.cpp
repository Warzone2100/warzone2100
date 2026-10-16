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

#include "legacyrequester.h"
#include "mainmenu.h"

#include "lib/framework/frame.h"

#include "../challenge.h"
#include "../configuration.h"
#include "../frontend.h"
#include "../loadsave.h"
#include "../multiplay.h"

WzLegacyRequesterTitleUI::WzLegacyRequesterTitleUI(std::shared_ptr<WzTitleUI> returnTo, LegacyRequester requester)
	: returnTo(std::move(returnTo))
	, requester(requester)
{
}

void WzLegacyRequesterTitleUI::start()
{
	if (opened)
	{
		// Back here from a screen the requester opened (ex. a challenge's lobby): nothing is open any more
		return;
	}
	opened = true;
	// As the Single Player menu did, before each
	challengeActive = false;
	challengeFileName = "";
	switch (requester)
	{
	case LegacyRequester::None:
		break;
	case LegacyRequester::LoadCampaign:
		SPinit(LEVEL_TYPE::CAMPAIGN);
		addLoadSave(LOAD_FRONTEND_MISSION, _("Load Campaign Saved Game"));
		break;
	case LegacyRequester::LoadSkirmish:
		SPinit(LEVEL_TYPE::SKIRMISH);
		bMultiPlayer = true;
		addLoadSave(LOAD_FRONTEND_SKIRMISH, _("Load Skirmish Saved Game"));
		break;
	case LegacyRequester::SkirmishReplay:
		SPinit(LEVEL_TYPE::SKIRMISH);
		bMultiPlayer = true;
		addLoadSave(LOADREPLAY_FRONTEND_SKIRMISH, _("Load Skirmish Replay"));
		break;
	case LegacyRequester::MultiplayerReplay:
		SPinit(LEVEL_TYPE::SKIRMISH);
		bMultiPlayer = true;
		game.maxPlayers = DEFAULTSKIRMISHMAPMAXPLAYERS;
		addLoadSave(LOADREPLAY_FRONTEND_MULTI, _("Load Multiplayer Replay"));
		break;
	case LegacyRequester::Challenges:
		SPinit(LEVEL_TYPE::SKIRMISH);
		addChallenges();
		break;
	}
}

void WzLegacyRequesterTitleUI::goBack()
{
	if (returnTo)
	{
		changeTitleUI(returnTo);
	}
	else
	{
		changeTitleUI(std::make_shared<WzMainMenuTitleUI>());
	}
}

TITLECODE WzLegacyRequesterTitleUI::run()
{
	auto self = shared_from_this(); // (a choice may replace this screen)
	if (bLoadSaveUp)
	{
		if (runLoadSave(false))
		{
			frontendLoadRequestedSave();
		}
	}
	else if (challengesUp)
	{
		runChallenges();
	}
	if (!bLoadSaveUp && !challengesUp && wzTitleUICurrent == self)
	{
		// Closed without starting anything
		goBack();
	}
	return TITLECODE_CONTINUE;
}

void WzLegacyRequesterTitleUI::render()
{
	if (bLoadSaveUp)
	{
		displayLoadSave();
	}
	else if (challengesUp)
	{
		displayChallenges();
	}
}
