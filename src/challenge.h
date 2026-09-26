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

#ifndef __INCLUDED_SRC_CHALLENGE_H__
#define __INCLUDED_SRC_CHALLENGE_H__

#include "lib/framework/wzstring.h"

#include <string>
#include <vector>

#define CHALLENGE_SCORES "scores.json"

struct ChallengeHighScore
{
	std::string player;
	bool victory = false;
	int seconds = 0;
};

struct ChallengeEntry
{
	WzString name;
	WzString map;
	WzString difficulty;
	WzString description;
	WzString filePath;			// PHYSFS path, ex. "challenges/two-faced.json"
	int maxPlayers = 0;
	// The matchup, counted from the player_N slots' teams (0 without team data):
	// the human (player_0) and the allied AI slots, against the rest
	int alliedSlots = 0;
	int enemySlots = 0;
	bool hasHighScore = false;
	ChallengeHighScore highScore;	// valid when hasHighScore

	bool won() const { return hasHighScore && highScore.victory; }
};

// Every challenge file with its best score (scores.json), sorted by name (leaving out those without a name or map)
std::vector<ChallengeEntry> enumerateChallenges();

// Makes a challenge the active one, as selecting it does before its lobby opens (its name, file and challengeActive)
void challenge_setActive(const std::string& name, const WzString& filePath);

bool addChallenges();
bool closeChallenges();
bool runChallenges();
bool displayChallenges();
void updateChallenge(bool gameWon);

extern bool challengesUp;
extern bool challengeActive;
extern WzString challengeFileName;

const char* currentChallengeName();

void challengesScreenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight);

#endif // __INCLUDED_SRC_CHALLENGE_H__
