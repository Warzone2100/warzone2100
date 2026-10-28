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

// Where a challenge file comes from
enum class ChallengeSource
{
	BuiltIn,		// the game's own (data/mp/challenges)
	Folder,			// the challenges folder in the configuration directory
	Mod,			// a mod
};

// An AI slot of a challenge, as its file sets it
struct ChallengeAISlot
{
	WzString ai;				// the AI's script, ex. "multiplay/skirmish/nexus.js"
	WzString difficulty;		// ex. "Hard"
	bool allied = false;		// on the human's team
};

struct ChallengeEntry
{
	WzString name;
	WzString map;
	WzString difficulty;
	WzString description;
	WzString filePath;			// PHYSFS path, ex. "challenges/two-faced.json"
	ChallengeSource source = ChallengeSource::BuiltIn;
	int maxPlayers = 0;
	// The matchup, counted from the player_N slots' teams (0 without team data):
	// the human (player_0) and the allied AI slots, against the rest
	int alliedSlots = 0;
	int enemySlots = 0;
	std::vector<ChallengeAISlot> aiSlots;
	// The game settings the file fixes, -1 where it leaves the lobby's
	int bases = -1;				// as game.base (0 none, 1 bases, 2 advanced bases)
	int scavengers = -1;		// as game.scavengers (a ScavType)
	int techLevel = -1;
	int powerLevel = -1;
	bool positionsLocked = false;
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
