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
/* Simple short file - only because there was nowhere else for it logically to go */
/**
 * @file difficulty.c
 * Handes the difficulty level effects on gameplay.
 */


/*
	Changed to allow separate modifiers for enemy and player damage.
*/

#include "lib/framework/frame.h"
#include "difficulty.h"
#include "src/multiplay.h"
#include "campaigninfo.h"


// ------------------------------------------------------------------------------------

static DIFFICULTY_LEVEL presDifLevel = DL_NORMAL;

static int fDifPlayerModifier;
static int fDifEnemyModifier;

void setDamageModifiers(int playerModifier, int enemyModifier)
{
	fDifPlayerModifier = std::max(1, playerModifier);
	fDifEnemyModifier = std::max(1, (!bMultiPlayer && getCamTweakOption_PS1Modifiers()) ? enemyModifier / 3 : enemyModifier);
}

// ------------------------------------------------------------------------------------
/* Sets the game difficulty level */
void setDifficultyLevel(DIFFICULTY_LEVEL lev)
{
	if (lev < DL_SUPER_EASY || lev > DL_INSANE)
	{
		debug(LOG_WARNING, "Unsupported / invalid difficulty level: %d; using normal", static_cast<int>(lev));
		lev = DL_NORMAL;
	}
	switch (lev)
	{
	case DL_SUPER_EASY:
		setDamageModifiers(150, 70);
		break;
	case DL_EASY:
		setDamageModifiers(125, 85);
		break;
	case DL_NORMAL:
		setDamageModifiers(100, 100);
		break;
	case DL_HARD:
		setDamageModifiers(90, 110);
		break;
	case DL_INSANE:
		setDamageModifiers(80, 120);
		break;
	}
	presDifLevel = lev;
}

// ------------------------------------------------------------------------------------
/* Returns the difficulty level */
DIFFICULTY_LEVEL getDifficultyLevel()
{
	return presDifLevel;
}

int modifyForDifficultyLevel(int basicVal, bool IsPlayer)
{
	if (IsPlayer)
	{
		return basicVal * fDifPlayerModifier / 100;
	}
	else
	{
		return basicVal * fDifEnemyModifier / 100;
	}
}

// reset damage modifiers changed by "double up" or "biffer baker" cheat and
// prevent campaign difficulty from influencing skirmish and multiplayer games
void resetDamageModifiers()
{
	if (bMultiPlayer)
	{
		setDamageModifiers(100, 100);
	}
	else
	{
		setDifficultyLevel(getDifficultyLevel());
	}
}
