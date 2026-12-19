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
 * The challenge files, their best scores and the active challenge.
 *
 */

#include <physfs.h>
#include <ctime>
#include <string>

#include "lib/framework/frame.h"
#include "lib/framework/wzconfig.h"
#include "lib/framework/physfs_ext.h"
#include "lib/netplay/netplay.h"
#include "lib/gamelib/gtime.h"

#include "challenge.h"
#include "frontend.h"
#include "multiplay.h"
#include "lib/framework/wztime.h"

bool		challengeActive = false;	///< Whether we are running a challenge
static std::string challengeName;
WzString challengeFileName;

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
		entry.unitLimit = challenge.value("unitLimit", -1).toInt();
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
