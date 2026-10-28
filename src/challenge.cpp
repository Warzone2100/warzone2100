/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/**
 * @file challenge.c
 * Run challenges dialog.
 *
 */

#include <physfs.h>
#include <ctime>
#include <string>

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/wzconfig.h"
#include "lib/framework/physfs_ext.h"
#include "lib/netplay/netplay.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/button.h"

#include "challenge.h"
#include "frontend.h"
#include "hci.h"
#include "intdisplay.h"
#include "loadsave.h"
#include "multiplay.h"
#include "lib/framework/wztime.h"
#include "titleui/titleui.h"
#include "titleui/multiplayer.h"

#define totalslots 36			// challenge slots
#define slotsInColumn 12		// # of slots in a column
#define totalslotspace 256		// max chars for slot strings.

#define CHALLENGE_X				D_W + 16
#define CHALLENGE_Y				D_H + 5
#define CHALLENGE_W				610
#define CHALLENGE_H				215

#define CHALLENGE_HGAP			9
#define CHALLENGE_VGAP			9
#define CHALLENGE_BANNER_DEPTH	40 		//top banner which displays either load or save

#define CHALLENGE_ENTRY_W				((CHALLENGE_W / 3 )-(3 * CHALLENGE_HGAP))
#define CHALLENGE_ENTRY_H				(CHALLENGE_H -(5 * CHALLENGE_VGAP )- (CHALLENGE_BANNER_DEPTH+CHALLENGE_VGAP) ) /5

#define ID_LOADSAVE				21000
#define CHALLENGE_FORM			ID_LOADSAVE+1		// back form.
#define CHALLENGE_CANCEL			ID_LOADSAVE+2		// cancel but.
#define CHALLENGE_LABEL			ID_LOADSAVE+3		// load/save
#define CHALLENGE_BANNER			ID_LOADSAVE+4		// banner.

#define CHALLENGE_ENTRY_START			ID_LOADSAVE+10		// each of the buttons.
#define CHALLENGE_ENTRY_END			ID_LOADSAVE+10 +totalslots  // must have unique ID hmm -Q

static std::shared_ptr<W_SCREEN> psRequestScreen = nullptr; // Widget screen for requester

bool		challengesUp = false;		///< True when interface is up and should be run.
bool		challengeActive = false;	///< Whether we are running a challenge
static std::string challengeName;
WzString challengeFileName;

static void displayLoadBanner(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	PIELIGHT col = WZCOL_GREEN;
	UDWORD	x = xOffset + psWidget->x();
	UDWORD	y = yOffset + psWidget->y();

	pie_BoxFill(x, y, x + psWidget->width(), y + psWidget->height(), col);
	pie_BoxFill(x + 2, y + 2, x + psWidget->width() - 2, y + psWidget->height() - 2, WZCOL_MENU_BACKGROUND);
}

const char* currentChallengeName()
{
	if (challengeActive)
	{
		return challengeName.c_str();
	}
	return nullptr;
}

void challenge_setActive(const std::string& name, const WzString& filePath)
{
	challengeName = name;
	challengeFileName = filePath;
	challengeActive = true;
}

static ChallengeSource challengeSourceOf(const char *path)
{
	const char *realDir = PHYSFS_getRealDir(path);
	const char *writeDir = PHYSFS_getWriteDir();
	if (realDir == nullptr)
	{
		return ChallengeSource::BuiltIn;
	}
	if (writeDir != nullptr && strcmp(realDir, writeDir) == 0)
	{
		return ChallengeSource::Folder;
	}
	const std::string dir = realDir;
	const std::string separator = PHYSFS_getDirSeparator();
	if (dir.find(separator + "mods" + separator) != std::string::npos)
	{
		return ChallengeSource::Mod;
	}
	return ChallengeSource::BuiltIn;
}

std::vector<ChallengeEntry> enumerateChallenges()
{
	std::vector<ChallengeEntry> results;
	const char *sSearchPath = "challenges";
	// One read of the scores for the whole listing
	WzConfig scores(CHALLENGE_SCORES, WzConfig::ReadOnly);

	WZ_PHYSFS_enumerateFiles(sSearchPath, [&](const char *i) -> bool {
		if (!strstr(i, ".json"))
		{
			return true; // continue
		}

		char sPath[PATH_MAX];
		ssprintf(sPath, "%s/%s", sSearchPath, i);
		WzConfig challenge(sPath, WzConfig::ReadOnlyAndRequired);
		ASSERT(challenge.contains("challenge"), "Invalid challenge file %s - no challenge section!", sPath);
		if (!challenge.contains("challenge"))
		{
			return true; // continue
		}
		challenge.beginGroup("challenge");
		ASSERT(challenge.contains("name"), "Invalid challenge file %s - no name", sPath);
		ASSERT(challenge.contains("map"), "Invalid challenge file %s - no map", sPath);

		ChallengeEntry entry;
		entry.name = challenge.value("name", "").toWzString();
		entry.map = challenge.value("map", "").toWzString();
		entry.difficulty = challenge.value("difficulty", "").toWzString();
		entry.description = challenge.value("description", "").toWzString();
		entry.maxPlayers = challenge.value("maxPlayers", 0).toInt();
		entry.filePath = WzString::fromUtf8(sPath);
		if (challenge.contains("bases"))
		{
			entry.bases = challenge.value("bases").toInt() - 1; // counted from 1 in the file
		}
		entry.scavengers = challenge.value("scavengers", -1).toInt();
		entry.techLevel = challenge.value("techLevel", -1).toInt();
		entry.powerLevel = challenge.value("powerLevel", -1).toInt();
		const bool allowPositionChange = challenge.value("allowPositionChange", true).toBool();
		challenge.endGroup();
		challenge.beginGroup("locked");
		entry.positionsLocked = challenge.value("position", true).toBool() || !allowPositionChange;
		challenge.endGroup();
		entry.source = challengeSourceOf(sPath);
		if (entry.name.isEmpty() || entry.map.isEmpty())
		{
			return true; // continue - skip invalid files
		}

		// The matchup: the human is player_0, and a slot without "team" is closed (as in loadMapPlayerSettings()).
		// Count the slots on the human's team (the human and allies) against everyone else.
		challenge.beginGroup("player_0");
		int humanTeam = challenge.value("team", -1).toInt();
		challenge.endGroup();
		if (humanTeam >= 0)
		{
			for (int playerIdx = 0; playerIdx < entry.maxPlayers; ++playerIdx)
			{
				challenge.beginGroup("player_" + WzString::number(playerIdx));
				int slotTeam = challenge.value("team", -1).toInt();
				ChallengeAISlot slot;
				slot.ai = challenge.value("ai", "").toWzString();
				slot.difficulty = challenge.value("difficulty", "").toWzString();
				challenge.endGroup();
				if (slotTeam < 0)
				{
					continue; // closed slot
				}
				if (slotTeam == humanTeam)
				{
					entry.alliedSlots++;
				}
				else
				{
					entry.enemySlots++;
				}
				if (playerIdx > 0)
				{
					slot.allied = slotTeam == humanTeam;
					entry.aiSlots.push_back(std::move(slot));
				}
			}
		}

		// High score: scores.json group name = challenge filename without .json
		WzString scoreGroup = WzString::fromUtf8(i);
		if (scoreGroup.endsWith(".json"))
		{
			scoreGroup.truncate(scoreGroup.length() - 5);
		}
		scores.beginGroup(scoreGroup);
		int seconds = scores.value("seconds", -1).toInt();
		if (seconds > 0)
		{
			entry.hasHighScore = true;
			entry.highScore.seconds = seconds;
			entry.highScore.victory = scores.value("victory", false).toBool();
			entry.highScore.player = scores.value("player", "").toWzString().toStdString();
		}
		scores.endGroup();

		results.push_back(std::move(entry));
		return true; // continue
	});

	std::stable_sort(results.begin(), results.end(), [](const ChallengeEntry& a, const ChallengeEntry& b) {
		return a.name.toLower().compare(b.name.toLower()) < 0;
	});
	return results;
}

void updateChallenge(bool gameWon)
{
	std::string fullName = challengeFileName.toStdString();
	ASSERT_OR_RETURN(, fullName.length() > 0, "Empty challengeFileName");

	std::string fName;
	size_t pos = fullName.find("/");
	if (pos != std::string::npos)
	{
		fName = fullName.substr(pos + 1);
	}
	else
	{
		fName = fullName; // Likely if challengeFileName no longer has the path included in it.
	}
	if (fName.empty())
	{
		debug(LOG_ERROR, "Bad path to challenge file (%s)", fName.c_str());
		return;
	}
	WzString sPath = WzString::fromUtf8(fName);
	// remove .json
	if (sPath.endsWith(".json"))
	{
		sPath.truncate(sPath.length() - 5);
	}

	// Open the file containing the scores
	WzConfig scores(CHALLENGE_SCORES, WzConfig::ReadAndWrite);

	// Read the old score
	const nlohmann::json oldScore = scores.json(sPath, nlohmann::json::object());
	const bool oldVictory = json_getValue(oldScore, "victory").toBool();
	const int oldSeconds = json_getValue(oldScore, "seconds").toInt();

	// Calculate new time
	const int newSeconds = gameTime / GAME_TICKS_PER_SEC;

	// Update score if the new score is "better":
	// - Old score was a loss, & New score is a victory
	// - Old score was a loss, & New score is a loss, with longer survival time
	// - Old score was a victory, & New score is a victory, with quicker time
	if ((!oldVictory && gameWon)
	    || (!oldVictory && !gameWon && newSeconds > oldSeconds)
	    || (oldVictory && gameWon && newSeconds < oldSeconds))
	{
		scores.beginGroup(sPath);
		scores.setValue("seconds", newSeconds);
		scores.setValue("victory", gameWon);
		scores.setValue("player", NetPlay.players[selectedPlayer].name);
		scores.endGroup();
	}
}

// ////////////////////////////////////////////////////////////////////////////

struct DisplayLoadSlotCache {
	std::string fullText;
	WzText wzText;
};

struct DisplayLoadSlotData {
	DisplayLoadSlotCache cache;
	const char * filename;
};

static void displayLoadSlot(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	// Any widget using displayLoadSlot must have its pUserData initialized to a (DisplayLoadSlotData*)
	assert(psWidget->pUserData != nullptr);
	DisplayLoadSlotData& data = *static_cast<DisplayLoadSlotData *>(psWidget->pUserData);

	UDWORD	x = xOffset + psWidget->x();
	UDWORD	y = yOffset + psWidget->y();
	char  butString[64];

	drawBlueBox(x, y, psWidget->width(), psWidget->height());	//draw box

	if (!((W_BUTTON *)psWidget)->pText.isEmpty())
	{
		sstrcpy(butString, ((W_BUTTON *)psWidget)->pText.toUtf8().c_str());

		if (data.cache.fullText != butString)
		{
			// Update cache
			while (iV_GetTextWidth(butString, font_regular) > psWidget->width())
			{
				butString[strlen(butString) - 1] = '\0';
			}
			data.cache.wzText.setText(butString, font_regular);
			data.cache.fullText = butString;
		}

		data.cache.wzText.render(x + 4, y + 17, WZCOL_FORM_TEXT);
	}
}

void challengesScreenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	if (psRequestScreen == nullptr) return;
	psRequestScreen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

//****************************************************************************************
// Challenge menu
//*****************************************************************************************
bool addChallenges()
{
	UDWORD			slotCount;
	static char		sSlotCaps[totalslots][totalslotspace];
	static char		sSlotTips[totalslots][totalslotspace];
	static char		sSlotFile[totalslots][totalslotspace];

	psRequestScreen = W_SCREEN::make(); // init the screen

	WIDGET *parent = psRequestScreen->psForm.get();

	/* add a form to place the tabbed form on */
	auto challengeForm = std::make_shared<IntFormAnimated>();

#if defined(WZ_CC_GNU) && !defined(WZ_CC_INTEL) && !defined(WZ_CC_CLANG) && (7 <= __GNUC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wnull-dereference"
#endif
	challengeForm->id = CHALLENGE_FORM;
#if defined(WZ_CC_GNU) && !defined(WZ_CC_INTEL) && !defined(WZ_CC_CLANG) && (7 <= __GNUC__)
# pragma GCC diagnostic pop
#endif
	parent->attach(challengeForm);
	challengeForm->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(CHALLENGE_X, CHALLENGE_Y, CHALLENGE_W, (slotsInColumn * CHALLENGE_ENTRY_H + CHALLENGE_HGAP * slotsInColumn) + CHALLENGE_BANNER_DEPTH + 20);
	}));

	// Add Banner
	W_FORMINIT sFormInit;
	sFormInit.formID = CHALLENGE_FORM;
	sFormInit.id = CHALLENGE_BANNER;
	sFormInit.style = WFORM_PLAIN;
	sFormInit.x = CHALLENGE_HGAP;
	sFormInit.y = CHALLENGE_VGAP;
	sFormInit.width = CHALLENGE_W - (2 * CHALLENGE_HGAP);
	sFormInit.height = CHALLENGE_BANNER_DEPTH;
	sFormInit.pDisplay = displayLoadBanner;
	sFormInit.UserData = 0;
	widgAddForm(psRequestScreen, &sFormInit);

	// Add Banner Label
	W_LABINIT sLabInit;
	sLabInit.formID		= CHALLENGE_BANNER;
	sLabInit.FontID		= font_large;
	sLabInit.id		= CHALLENGE_LABEL;
	sLabInit.style		= WLAB_ALIGNCENTRE;
	sLabInit.x		= 0;
	sLabInit.y		= 0;
	sLabInit.width		= CHALLENGE_W - (2 * CHALLENGE_HGAP);	//CHALLENGE_W;
	sLabInit.height		= CHALLENGE_BANNER_DEPTH;		//This looks right -Q
	sLabInit.pText		= WzString::fromUtf8("Challenge");
	widgAddLabel(psRequestScreen, &sLabInit);

	// add cancel.
	W_BUTINIT sButInit;
	sButInit.formID = CHALLENGE_BANNER;
	sButInit.x = 8;
	sButInit.y = 8;
	sButInit.width		= iV_GetImageWidth(IntImages, IMAGE_NRUTER);
	sButInit.height		= iV_GetImageHeight(IntImages, IMAGE_NRUTER);
	sButInit.UserData	= PACKDWORD_TRI(0, IMAGE_NRUTER , IMAGE_NRUTER);

	sButInit.id = CHALLENGE_CANCEL;
	sButInit.pTip = _("Close");
	sButInit.pDisplay = intDisplayImageHilight;
	widgAddButton(psRequestScreen, &sButInit);

	// add slots
	sButInit = W_BUTINIT();
	sButInit.formID		= CHALLENGE_FORM;
	sButInit.width		= CHALLENGE_ENTRY_W;
	sButInit.height		= CHALLENGE_ENTRY_H;
	sButInit.pDisplay	= displayLoadSlot;
	sButInit.initPUserDataFunc = []() -> void * { return new DisplayLoadSlotData(); };
	sButInit.onDelete = [](WIDGET *psWidget) {
		assert(psWidget->pUserData != nullptr);
		delete static_cast<DisplayLoadSlotData *>(psWidget->pUserData);
		psWidget->pUserData = nullptr;
	};

	for (slotCount = 0; slotCount < totalslots; slotCount++)
	{
		sButInit.id		= slotCount + CHALLENGE_ENTRY_START;

		if (slotCount < slotsInColumn)
		{
			sButInit.x	= 22 + CHALLENGE_HGAP;
			sButInit.y	= (SWORD)((CHALLENGE_BANNER_DEPTH + (2 * CHALLENGE_VGAP)) + (
			                          slotCount * (CHALLENGE_VGAP + CHALLENGE_ENTRY_H)));
		}
		else if (slotCount >= slotsInColumn && (slotCount < (slotsInColumn * 2)))
		{
			sButInit.x	= 22 + (2 * CHALLENGE_HGAP + CHALLENGE_ENTRY_W);
			sButInit.y	= (SWORD)((CHALLENGE_BANNER_DEPTH + (2 * CHALLENGE_VGAP)) + (
			                          (slotCount % slotsInColumn) * (CHALLENGE_VGAP + CHALLENGE_ENTRY_H)));
		}
		else
		{
			sButInit.x	= 22 + (3 * CHALLENGE_HGAP + (2 * CHALLENGE_ENTRY_W));
			sButInit.y	= (SWORD)((CHALLENGE_BANNER_DEPTH + (2 * CHALLENGE_VGAP)) + (
			                          (slotCount % slotsInColumn) * (CHALLENGE_VGAP + CHALLENGE_ENTRY_H)));
		}
		widgAddButton(psRequestScreen, &sButInit);
	}

	// fill slots, in file order as always (enumerateChallenges() sorts by name)
	std::vector<ChallengeEntry> challenges = enumerateChallenges();
	std::stable_sort(challenges.begin(), challenges.end(), [](const ChallengeEntry& a, const ChallengeEntry& b) {
		return a.filePath.compare(b.filePath) < 0;
	});
	slotCount = 0;
	for (const auto& entry : challenges)
	{
		WzString highscore = "no score";
		if (entry.hasHighScore)
		{
			char psTimeText[sizeof("HH:MM:SS")] = { 0 };
			struct tm tmp = getUtcTime(static_cast<time_t>(entry.highScore.seconds));
			strftime(psTimeText, sizeof(psTimeText), "%H:%M:%S", &tmp);
			WzString player = entry.highScore.player.empty() ? WzString("NO NAME") : WzString::fromUtf8(entry.highScore.player);
			highscore = WzString::fromUtf8(psTimeText) + " by " + player + " (" + WzString(entry.highScore.victory ? "Victory" : "Survived") + ")";
		}
		WzString difficulty = entry.difficulty.isEmpty() ? WzString("BAD DIFFICULTY") : entry.difficulty;
		WzString description = entry.map + ", " + difficulty + ", " + highscore + ".\n" + entry.description;

		W_BUTTON *button = (W_BUTTON *)widgGetFromID(psRequestScreen, CHALLENGE_ENTRY_START + slotCount);

		/* Set the button-text */
		sstrcpy(sSlotCaps[slotCount], entry.name.toUtf8().c_str());		// store it!
		sstrcpy(sSlotTips[slotCount], description.toUtf8().c_str());	// store it, too!
		sstrcpy(sSlotFile[slotCount], entry.filePath.toUtf8().c_str());	// store filename

		/* Add button */
		button->pTip = sSlotTips[slotCount];
		button->pText = WzString::fromUtf8(sSlotCaps[slotCount]);
		assert(button->pUserData != nullptr);
		static_cast<DisplayLoadSlotData *>(button->pUserData)->filename = sSlotFile[slotCount];
		slotCount++;		// go to next button...
		if (slotCount == totalslots)
		{
			break;
		}
	}

	challengesUp = true;

	return true;
}

// ////////////////////////////////////////////////////////////////////////////
bool closeChallenges()
{
	psRequestScreen = nullptr;
	// need to "eat" up the return key so it don't pass back to game.
	inputLoseFocus();
	challengesUp = false;
	return true;
}

// ////////////////////////////////////////////////////////////////////////////
// Returns true if cancel pressed or a valid game slot was selected.
// if when returning true strlen(sRequestResult) != 0 then a valid game
// slot was selected otherwise cancel was selected..
bool runChallenges()
{
	WidgetTriggers const &triggers = widgRunScreen(psRequestScreen);
	for (const auto &trigger : triggers)
	{
		unsigned id = trigger.widget->id;

		sstrcpy(sRequestResult, "");  // set returned filename to null;

		// cancel this operation...
		if (id == CHALLENGE_CANCEL || CancelPressed())
		{
			goto failure;
		}

		// clicked a load entry
		if (id >= CHALLENGE_ENTRY_START  &&  id <= CHALLENGE_ENTRY_END)
		{
			W_BUTTON * psWidget = static_cast<W_BUTTON *>(widgGetFromID(psRequestScreen, id));
			assert(psWidget != nullptr);
			if (!(psWidget->pText.isEmpty()))
			{
				DisplayLoadSlotData * data = static_cast<DisplayLoadSlotData *>(psWidget->pUserData);
				assert(data != nullptr);
				assert(data->filename != nullptr);
				sstrcpy(sRequestResult, data->filename);
				challenge_setActive(psWidget->pText.toStdString(), WzString::fromUtf8(sRequestResult));
			}
			else
			{
				goto failure;  // clicked on an empty box
			}
			goto success;
		}
	}

	return false;

// failed and/or cancelled..
failure:
	closeChallenges();
	challengeActive = false;
	challengeFileName = "";
	return false;

// success on load.
success:
	closeChallenges();
	challengeActive = true;
	ingame.side = InGameSide::HOST_OR_SINGLEPLAYER;
	changeTitleUI(std::make_shared<WzMultiplayerOptionsTitleUI>(wzTitleUICurrent));
	return true;
}

// ////////////////////////////////////////////////////////////////////////////
// should be done when drawing the other widgets.
bool displayChallenges()
{
	widgDisplayScreen(psRequestScreen);	// display widgets.
	return true;
}
