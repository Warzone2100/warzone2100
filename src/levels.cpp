// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/*
 * Levels.c
 *
 * Control the data loading for game levels
 *
 */

#include <ctype.h>
#include <string.h>

#include "lib/framework/frame.h"
#include "lib/framework/frameresource.h"
#include "lib/framework/file.h"
#include "lib/framework/crc.h"
#include "lib/framework/physfs_ext.h"
#include "lib/gamelib/gtime.h"
#include "lib/exceptionhandler/dumpinfo.h"
#include "clparse.h"
#include "init.h"
#include "objects.h"
#include "hci.h"
#include "levels.h"
#include "movebench.h"
#include "map.h"
#include "mission.h"
#include "levelint.h"
#include "game.h"
#include "gamestate_savegame.h"
#include "lib/framework/resource_loading_controller.h"
#include "lib/framework/loading_task.h"
#include "lib/ivis_opengl/piestate.h"
#include "data.h"
#include "research.h"
#include "lib/framework/lexer_input.h"
#include "effects.h"
#include "main.h"
#include "multiint.h"
#include "qtscript.h"
#include "wrappers.h"
#include "activity.h"
#include "hud/intel/intelmodel.h"
#include "objectives.h"
#include "hud/intel/objectivescard.h"
#include <wzmaplib/map_package.h>

#include <algorithm>
#include <unordered_set>
#include <vector>

#include "3rdparty/gsl_finally.h"

extern int lev_get_lineno();
extern char *lev_get_text();
extern int lev_lex();
extern void lev_set_extra(YY_EXTRA_TYPE user_defined);
extern int lev_lex_destroy();

// block ID number start for the current level data (as opposed to a dataset)
#define CURRENT_DATAID		LEVEL_MAXFILES

static	char	currentLevelName[32] = { "main" };

// the current level descriptions
LEVEL_LIST psLevels;

// the currently loaded data set
static LEVEL_DATASET	*psBaseData = nullptr;
static LEVEL_DATASET	*psCurrLevel = nullptr;

// dummy level data for single WRF loads
static LEVEL_DATASET	sSingleWRF = LEVEL_DATASET();

// return values from the lexer
char *pLevToken;
LEVEL_TYPE levVal;
static GAME_TYPE levelLoadType;

// modes for the parser
enum LEVELPARSER_STATE
{
	LP_START,		// no input received
	LP_LEVEL,		// level token received
	LP_LEVELDONE,	// defined a level waiting for players/type/data
	LP_PLAYERS,		// players token received
	LP_TYPE,		// type token received
	LP_DATASET,		// dataset token received
	LP_WAITDATA,	// defining level data, waiting for data token
	LP_DATA,		// data token received
	LP_GAME,		// game token received
};

void LEVEL_DATASET::reset()
{
	type = static_cast<LEVEL_TYPE>(0);
	players = 0;
	game = 0;
	pName.clear();
	dataDir = mod_clean;
	for (auto &apDataFile : apDataFiles)
	{
		apDataFile.clear();
	}
	psBaseData = nullptr;
	psChange = nullptr;
	if (realFileName)
	{
		free(realFileName);
	}
	realFileName = nullptr;
	realFileHash.setZero();
	if (customMountPoint)
	{
		free(customMountPoint);
	}
	customMountPoint = nullptr;
}

// initialise the level system
bool levInitialise()
{
	psLevels.clear();
	psBaseData = nullptr;
	psCurrLevel = nullptr;

	return true;
}

SDWORD getLevelLoadType()
{
	return levelLoadType;
}

static inline void freeLevel(LEVEL_DATASET* toDelete)
{
	toDelete->reset();
	delete toDelete;
}

// shutdown the level system
void levShutDown()
{
	for (auto toDelete : psLevels)
	{
		freeLevel(toDelete);
	}
	psLevels.clear();
}

// error report function for the level parser
void lev_error(const char *msg)
{
	debug(LOG_ERROR, "Level File parse error: `%s` at line `%d` text `%s`", msg, lev_get_lineno(), lev_get_text());
}

/** Find a level dataset with the given name.
 *  @param name the name of the dataset to search for.
 *  @return a dataset with associated with the given @c name, or NULL if none
 *          could be found.
 */
LEVEL_DATASET *levFindDataSet(char const *name, Sha256 const *hash)
{
	if (hash != nullptr && hash->isZero())
	{
		hash = nullptr;  // Don't check hash if it's just 0000000000000000000000000000000000000000000000000000000000000000. Assuming real map files probably won't have that particular SHA-256 hash.
	}

	for (auto psNewLevel : psLevels)
	{
		if (!psNewLevel->pName.empty() && strcmp(psNewLevel->pName.c_str(), name) == 0)
		{
			if (hash == nullptr || levGetFileHash(psNewLevel) == *hash)
			{
				return psNewLevel;
			}
		}
	}

	return nullptr;
}

LEVEL_DATASET *levFindMapDataSet(LEVEL_DATASET *level)
{
	if (level == nullptr || (level->type != LEVEL_TYPE::LDS_EXPAND && level->type != LEVEL_TYPE::LDS_EXPAND_LIMBO))
	{
		return level;
	}
	auto it = std::find(psLevels.begin(), psLevels.end(), level);
	while (it != psLevels.begin())
	{
		--it;
		if ((*it)->type == LEVEL_TYPE::LDS_CAMSTART || (*it)->type == LEVEL_TYPE::LDS_CAMCHANGE)
		{
			return *it;
		}
	}
	return nullptr;
}

LEVEL_DATASET *levFindDataSetByRealFileName(char const *realFileName, Sha256 const *hash)
{
	if (hash != nullptr && hash->isZero())
	{
		hash = nullptr;  // Don't check hash if it's just 0000000000000000000000000000000000000000000000000000000000000000. Assuming real map files probably won't have that particular SHA-256 hash.
	}

	for (auto psNewLevel : psLevels)
	{
		if (psNewLevel->realFileName && strcmp(psNewLevel->realFileName, realFileName) == 0)
		{
			if (hash == nullptr || levGetFileHash(psNewLevel) == *hash)
			{
				return psNewLevel;
			}
		}
	}

	return nullptr;
}

bool levRemoveDataSetByRealFileName(char const *realFileName, Sha256 const *hash)
{
	if (hash != nullptr && hash->isZero())
	{
		hash = nullptr;  // Don't check hash if it's just 0000000000000000000000000000000000000000000000000000000000000000. Assuming real map files probably won't have that particular SHA-256 hash.
	}

	size_t numRemoved = 0;
	for (auto it = psLevels.begin(); it != psLevels.end();)
	{
		LEVEL_DATASET *level = *it;
		if (level && level->realFileName && strcmp(level->realFileName, realFileName) == 0)
		{
			if (hash == nullptr || levGetFileHash(level) == *hash)
			{
				if (psCurrLevel == *it)
				{
					ASSERT(false, "Trying to remove what is still the current level");
					++it;
					continue;
				}

				LEVEL_DATASET* toDelete = *it;
				it = psLevels.erase(it);
				freeLevel(toDelete);
				++numRemoved;
				continue;
			}
		}
		++it;
	}

	return numRemoved > 0;
}

Sha256 levGetFileHash(LEVEL_DATASET *level)
{
	if (level->realFileName != nullptr && level->realFileHash.isZero())
	{
		level->realFileHash = findHashOfFile(level->realFileName);
		debug(LOG_WZ, "Hash of file \"%s\" is %s.", level->realFileName, level->realFileHash.toString().c_str());
	}
	return level->realFileHash;
}

bool levSetFileHashByRealFileName(char const *realFileName, Sha256 const &hash)
{
	size_t numAffected = 0;
	for (auto psNewLevel : psLevels)
	{
		if (psNewLevel && psNewLevel->realFileName && strcmp(psNewLevel->realFileName, realFileName) == 0)
		{
			ASSERT(psNewLevel->realFileHash.isZero(), "Level already has a hash??");
			psNewLevel->realFileHash = hash;
			++numAffected;
		}
	}
	return numAffected > 0;
}

Sha256 levGetMapNameHash(char const *mapName)
{
	LEVEL_DATASET *level = levFindDataSet(mapName, nullptr);
	if (level == nullptr)
	{
		debug(LOG_WARNING, "Couldn't find map \"%s\" to hash.", mapName);
		Sha256 zero;
		zero.setZero();
		return zero;
	}
	return levGetFileHash(level);
}

LEVEL_DATASET* levFindBaseTileset(MAP_TILESET tileset)
{
	switch (tileset)
	{
		case MAP_TILESET::ARIZONA:
			return levFindDataSet("MULTI_CAM_1");
		case MAP_TILESET::URBAN:
			return levFindDataSet("MULTI_CAM_2");
		case MAP_TILESET::ROCKIES:
			return levFindDataSet("MULTI_CAM_3");
	}
	return nullptr;
}

bool levParse_JSON(const std::string& mountPoint, const std::string& filename, searchPathMode pathMode, char const *realFileName)
{
	WzMapPhysFSIO mapIO(mountPoint);
	auto levelDetails = WzMap::loadLevelDetails_JSON(filename, mapIO);
	if (!levelDetails.has_value())
	{
		debug(LOG_ERROR, "Level File JSON load error: Failed to load JSON: %s", filename.c_str());
		return false;
	}

	return levAddWzMap(levelDetails.value(), pathMode, realFileName);
}

bool levAddWzMap(const WzMap::LevelDetails& levelDetails, searchPathMode pathMode, char const *realFileName, bool frontOfList)
{
	// start a new level data set
	LEVEL_DATASET *psDataSet = new LEVEL_DATASET();
	if (!psDataSet)
	{
		debug(LOG_FATAL, "Out of memory");
		abort();
		return false;
	}

	psDataSet->players = 1;
	psDataSet->game = -1;
	psDataSet->dataDir = pathMode;
	psDataSet->realFileName = realFileName != nullptr ? strdup(realFileName) : nullptr;
	psDataSet->realFileHash.setZero();  // The hash is only calculated on demand; for example, if the map name matches.

	WzMapPhysFSIO mapIO;

	const auto& mapFolderPath = levelDetails.mapFolderPath;
	std::string customMountPoint;
	if (mapFolderPath.empty())
	{
		// support "flattened" plain maps
		// must be mounted within the virtual filesystem at the appropriate location (not at the root)
		if (levelDetails.name.empty())
		{
			debug(LOG_ERROR, "Level File map load error: Map has empty name??: %s", (realFileName) ? realFileName : "");
			delete psDataSet;
			return false;
		}
		switch (levelDetails.type)
		{
			case WzMap::MapType::CAMPAIGN:
			case WzMap::MapType::SAVEGAME:
				// FUTURE TODO: Support other map types
				debug(LOG_ERROR, "Level File map load error: Unsupported map type: %d", (int)levelDetails.type);
				delete psDataSet;
				return false;
			case WzMap::MapType::SKIRMISH:
				customMountPoint = std::string("multiplay/maps/") + levelDetails.name;
				break;
		}
	}

	switch (levelDetails.type)
	{
		case WzMap::MapType::CAMPAIGN:
		case WzMap::MapType::SAVEGAME:
			// FUTURE TODO: Support other map types
			debug(LOG_ERROR, "Level File map load error: Unsupported map type: %d", (int)levelDetails.type);
			delete psDataSet;
			return false;
		case WzMap::MapType::SKIRMISH:
			psDataSet->type = LEVEL_TYPE::SKIRMISH;
			break;
	}
	psDataSet->players = static_cast<SWORD>(levelDetails.players);
	psDataSet->pName = levelDetails.name;
	auto gamFilePath = mapIO.pathJoin(mapIO.pathDirName(customMountPoint), levelDetails.gamFilePath());
	psDataSet->apDataFiles[0] = gamFilePath;
	psDataSet->game = 0;
	psDataSet->psBaseData = levFindBaseTileset(levelDetails.tileset);
	if (psDataSet->psBaseData == nullptr)
	{
		debug(LOG_ERROR, "Level File map load error: Failed to find base tileset for: %d", (int)levelDetails.tileset);
		delete psDataSet;
		return false;
	}
	if (!customMountPoint.empty())
	{
		psDataSet->customMountPoint = strdup(customMountPoint.c_str());
	}

	if (!frontOfList)
	{
		psLevels.push_back(psDataSet);
	}
	else
	{
		ASSERT(psDataSet->realFileName != nullptr, "Inserting built-in map at front??");
		psLevels.insert(psLevels.begin(), psDataSet);
	}
	return true;
}

// parse a level description data file
// the ignoreWrf hack is for compatibility with old maps that try to link in various
// data files that we have removed
bool levParse(const char *buffer, size_t size, searchPathMode pathMode, bool ignoreWrf, char const *realFileName)
{
	lexerinput_t input;
	LEVELPARSER_STATE state;
	int token, currData = -1;
	LEVEL_DATASET	*psDataSet = nullptr;
	LEVEL_DATASET	*psCamChangeOwner = nullptr;

	auto commitDataSet = [&]()
	{
		if (psCamChangeOwner != nullptr)
		{
			psCamChangeOwner->psChange = psDataSet;
			psCamChangeOwner = nullptr;
		}
		psLevels.push_back(psDataSet);
		psDataSet = nullptr;
	};

	input.type = LEXINPUT_BUFFER;
	input.input.buffer.begin = buffer;
	input.input.buffer.end = &buffer[size];

	lev_set_extra(&input);

	state = LP_START;
	auto always_destroy_on_return = gsl::finally([] { lev_lex_destroy(); });

	for (token = lev_lex(); token != 0; token = lev_lex())
	{
		switch (token)
		{
		case LTK_LEVEL:
		case LTK_CAMPAIGN:
		case LTK_CAMSTART:
		case LTK_CAMCHANGE:
		case LTK_EXPAND:
		case LTK_BETWEEN:
		case LTK_MKEEP:
		case LTK_MCLEAR:
		case LTK_EXPAND_LIMBO:
		case LTK_MKEEP_LIMBO:
			if (state == LP_START || state == LP_WAITDATA)
			{
				if (psDataSet)
				{
					// push the previous level onto the level list
					commitDataSet();
				}

				// start a new level data set
				psDataSet = new LEVEL_DATASET();
				if (!psDataSet)
				{
					debug(LOG_FATAL, "Out of memory");
					abort();
					return false;
				}
				psDataSet->players = 1;
				psDataSet->game = -1;
				psDataSet->dataDir = pathMode;
				psDataSet->realFileName = realFileName != nullptr ? strdup(realFileName) : nullptr;
				psDataSet->realFileHash.setZero();  // The hash is only calculated on demand; for example, if the map name matches.
				currData = 0;

				// set the dataset type
				switch (token)
				{
				case LTK_LEVEL:
					psDataSet->type = LEVEL_TYPE::LDS_COMPLETE;
					break;
				case LTK_CAMPAIGN:
					psDataSet->type = LEVEL_TYPE::LDS_CAMPAIGN;
					break;
				case LTK_CAMSTART:
					psDataSet->type = LEVEL_TYPE::LDS_CAMSTART;
					break;
				case LTK_BETWEEN:
					psDataSet->type = LEVEL_TYPE::LDS_BETWEEN;
					break;
				case LTK_MKEEP:
					psDataSet->type = LEVEL_TYPE::LDS_MKEEP;
					break;
				case LTK_CAMCHANGE:
					psDataSet->type = LEVEL_TYPE::LDS_CAMCHANGE;
					break;
				case LTK_EXPAND:
					psDataSet->type = LEVEL_TYPE::LDS_EXPAND;
					break;
				case LTK_MCLEAR:
					psDataSet->type = LEVEL_TYPE::LDS_MCLEAR;
					break;
				case LTK_EXPAND_LIMBO:
					psDataSet->type = LEVEL_TYPE::LDS_EXPAND_LIMBO;
					break;
				case LTK_MKEEP_LIMBO:
					psDataSet->type = LEVEL_TYPE::LDS_MKEEP_LIMBO;
					break;
				default:
					ASSERT(false, "eh?");
					break;
				}
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			state = LP_LEVEL;
			break;
		case LTK_PLAYERS:
			if (state == LP_LEVELDONE &&
			    (psDataSet->type == LEVEL_TYPE::LDS_COMPLETE || psDataSet->type >= LEVEL_TYPE::LDS_MULTI_TYPE_START))
			{
				state = LP_PLAYERS;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		case LTK_TYPE:
			if (state == LP_LEVELDONE && psDataSet->type == LEVEL_TYPE::LDS_COMPLETE)
			{
				state = LP_TYPE;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		case LTK_INTEGER:
			if (state == LP_PLAYERS)
			{
				psDataSet->players = (SWORD)levVal;
			}
			else if (state == LP_TYPE)
			{
				if (levVal < LEVEL_TYPE::LDS_MULTI_TYPE_START)
				{
					lev_error("invalid type number");
					if (psDataSet) { delete psDataSet; }
					return false;
				}

				psDataSet->type = levVal;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			state = LP_LEVELDONE;
			break;
		case LTK_DATASET:
			if (state == LP_LEVELDONE && psDataSet->type != LEVEL_TYPE::LDS_COMPLETE)
			{
				state = LP_DATASET;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		case LTK_DATA:
			if (state == LP_WAITDATA)
			{
				state = LP_DATA;
			}
			else if (state == LP_LEVELDONE)
			{
				if (psDataSet->type == LEVEL_TYPE::LDS_CAMSTART ||
				    psDataSet->type == LEVEL_TYPE::LDS_MKEEP
				    || psDataSet->type == LEVEL_TYPE::LDS_CAMCHANGE ||
				    psDataSet->type == LEVEL_TYPE::LDS_EXPAND ||
				    psDataSet->type == LEVEL_TYPE::LDS_MCLEAR ||
				    psDataSet->type == LEVEL_TYPE::LDS_EXPAND_LIMBO ||
				    psDataSet->type == LEVEL_TYPE::LDS_MKEEP_LIMBO
				   )
				{
					lev_error("Missing dataset command");
					if (psDataSet) { delete psDataSet; }
					return false;
				}
				state = LP_DATA;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		case LTK_GAME:
			if ((state == LP_WAITDATA || state == LP_LEVELDONE) &&
			    psDataSet->game == -1 && psDataSet->type != LEVEL_TYPE::LDS_CAMPAIGN)
			{
				state = LP_GAME;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		case LTK_IDENT:
			if (state == LP_LEVEL)
			{
				if (psDataSet->type == LEVEL_TYPE::LDS_CAMCHANGE)
				{
					// This is a campaign change dataset, we need to find the full data set.
					LEVEL_DATASET *const psFoundData = levFindDataSet(pLevToken);

					if (psFoundData == nullptr)
					{
						lev_error("Cannot find full data set for camchange");
						if (psDataSet) { delete psDataSet; }
						return false;
					}

					if (psFoundData->type != LEVEL_TYPE::LDS_CAMSTART)
					{
						lev_error("Invalid data set name for cam change");
						if (psDataSet) { delete psDataSet; }
						return false;
					}
					psCamChangeOwner = psFoundData;
				}
				// store the level name
				psDataSet->pName = pLevToken;

				state = LP_LEVELDONE;
			}
			else if (state == LP_DATASET)
			{
				// find the dataset
				psDataSet->psBaseData = levFindDataSet(pLevToken);

				if (psDataSet->psBaseData == nullptr)
				{
					lev_error("Unknown dataset");
					if (psDataSet) { delete psDataSet; }
					return false;
				}
				state = LP_WAITDATA;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		case LTK_STRING:
			if (state == LP_DATA || state == LP_GAME)
			{
				if (currData >= LEVEL_MAXFILES)
				{
					lev_error("Too many data files");
					if (psDataSet) { delete psDataSet; }
					return false;
				}

				// note the game index if necessary
				if (state == LP_GAME)
				{
					psDataSet->game = (SWORD)currData;
				}
				else if (ignoreWrf)
				{
					state = LP_WAITDATA;
					break;	// ignore this wrf line
				}

				// store the data name
				psDataSet->apDataFiles[currData] = pLevToken;

				resToLower(pLevToken);

				currData += 1;
				state = LP_WAITDATA;
			}
			else
			{
				lev_error("Syntax Error");
				if (psDataSet) { delete psDataSet; }
				return false;
			}
			break;
		default:
			lev_error("Unexpected token");
			break;
		}
	}

	// Accept empty files when parsing (indicated by currData < 0)
	if (currData >= 0
	    && (state != LP_WAITDATA
	        || currData == 0))
	{
		lev_error("Unexpected end of file");
		if (psDataSet) { delete psDataSet; }
		return false;
	}

	if (psDataSet)
	{
		commitDataSet();
	}

	return true;
}


// free the data for the current mission
bool levReleaseMissionData()
{
	// release old data if any was loaded
	if (psCurrLevel != nullptr)
	{
		if (!stageThreeShutDown())
		{
			return false;
		}

		// free up the old data
		for (int i = LEVEL_MAXFILES - 1; i >= 0; i--)
		{
			if (i == psCurrLevel->game)
			{
				if (psCurrLevel->psBaseData == nullptr)
				{
					if (!stageTwoShutDown())
					{
						return false;
					}
				}
			}
			else// if (psCurrLevel->apDataFiles[i])
			{
				resReleaseBlockData(i + CURRENT_DATAID);
			}
		}
	}
	releaseObjectives = true; // allow releasing mission objectives after quitting / saveload
	return true;
}


// free the currently loaded dataset
bool levReleaseAll(bool forceOnError)
{
	// clear out old effect data first
	initEffectsSystem();

	// release old data if any was loaded
	bool didLoadLevel = (psCurrLevel != nullptr);
	bool didLoadBaseLevel = (psBaseData != nullptr);

	if (didLoadLevel)
	{
		if (!levReleaseMissionData())
		{
			debug(LOG_ERROR, "Failed to unload mission data");
			return false;
		}
	}

	if (didLoadLevel || didLoadBaseLevel || forceOnError)
	{
		// release the base game data
		if (psBaseData != nullptr || (psCurrLevel != nullptr && psCurrLevel->psBaseData != nullptr))
		{
			if (!stageTwoShutDown())
			{
				debug(LOG_ERROR, "Failed stage two shutdown");
				return false;
			}
		}

		if (psBaseData)
		{
			for (int i = LEVEL_MAXFILES - 1; i >= 0; i--)
			{
				if (!psBaseData->apDataFiles[i].empty())
				{
					resReleaseBlockData(i);
				}
			}
		}

		if (psCurrLevel && psCurrLevel->psBaseData && psCurrLevel->psBaseData != psBaseData) // can this even happen?
		{
			debug(LOG_INFO, "psCurrLevel->psBaseData != psBaseData");
			for (int i = LEVEL_MAXFILES - 1; i >= 0; i--)
			{
				if (!psCurrLevel->psBaseData->apDataFiles[i].empty())
				{
					resReleaseBlockData(i);
				}
			}
		}

		psBaseData = nullptr;
		psCurrLevel = nullptr;
	}

	if (didLoadLevel || didLoadBaseLevel || forceOnError)
	{
		if (!stageOneShutDown())
		{
			debug(LOG_ERROR, "Failed stage one shutdown");
			return false;
		}
	}

	return true;
}

// load up a single wrf file
static LoadingTask<> levLoadSingleWRF(ResourceLoadingController& controller, const char *name)
{
	// free the old data
	if (!levReleaseAll())
	{
		co_return load_fail();
	}

	// create the dummy level data
	sSingleWRF.reset();
	sSingleWRF.pName = (name) ? std::string(name) : std::string();

	// load up the WRF
	if (!stageOneInitialise())
	{
		co_return load_fail();
	}

	// load the data
	debug(LOG_WZ, "Loading %s ...", name);
	if (!(co_await resLoad(controller, name, 0))) {
		co_return load_fail();
	}

	if (!(co_await stageThreeInitialiseTask(controller)))
	{
		co_return load_fail();
	}

	psCurrLevel = &sSingleWRF;

	co_return load_ok();
}

const char *getLevelName()
{
	return currentLevelName;
}

static GameLoadDetails levConstructGameLoadDetails(LEVEL_DATASET* psNewLevel, SWORD scenarioIndex, bool skipObjectPlacement)
{
	GameLoadDetails details = (psNewLevel->realFileName != nullptr)
		? GameLoadDetails::makeMapPackageLoad(psNewLevel->realFileName)
		: GameLoadDetails::makeLevelFileLoad(psNewLevel->apDataFiles[scenarioIndex]);
	return details.setSkipObjectPlacement(skipObjectPlacement);
}

struct LevLoadContext
{
	std::string              name;
	std::optional<Sha256>    hash;
	char*                    pSaveName = nullptr;
	GAME_TYPE      saveType = GTYPE_SCENARIO_START;
	LEVEL_DATASET* psNewLevel = nullptr;
	LEVEL_DATASET* psChangeLevel = nullptr;
	bool           reconstructFromSnapshot = false; ///< New-format cold load: rebuild the world from the GameState snapshot instead of placing scenario units.
};

enum class LevDatasetResolveResult
{
	Failed,
	SingleWRF,
	Ok,
};

// Call after base WRF data is loaded: preload alternate faction PIE models referenced by the loaded set.
static void levPreloadFactionModelsFromLoadedSet()
{
	std::unordered_set<FactionID> enabledNonNormalFactions = getEnabledFactions(true);
	if (enabledNonNormalFactions.empty())
	{
		return;
	}
	struct FactionModelInfo
	{
		WzString factionModel;
		WzString normalModel;
	};
	std::vector<FactionModelInfo> factionModelsToLoad;
	enumerateLoadedModels([enabledNonNormalFactions, &factionModelsToLoad](const std::string &modelName, iIMDBaseShape &s){
		for (const auto& faction : enabledNonNormalFactions)
		{
			auto wzModelName = WzString::fromUtf8(modelName);
			auto factionModel = getFactionModelName(faction, wzModelName);
			if (factionModel.has_value())
			{
				factionModelsToLoad.push_back({factionModel.value(), wzModelName});
			}
		}
	});
	for (const auto& factionModelInfo : factionModelsToLoad)
	{
		iIMDBaseShape *retval = modelGet(factionModelInfo.factionModel);
		ASSERT(retval != nullptr, "Cannot find the faction PIE model %s (for normal model: %s)",
			   factionModelInfo.factionModel.toUtf8().c_str(), factionModelInfo.normalModel.toUtf8().c_str());
	}
}

// Whether a level type plays on the map that the _previous_ level loaded (instead of one of its own).
// (An expand level's .gam holds no map data, and loadGame skips the map load for it (GTYPE_SCENARIO_EXPAND).)
static bool levelKeepsPreviousMap(LEVEL_TYPE type)
{
	return type == LEVEL_TYPE::LDS_EXPAND || type == LEVEL_TYPE::LDS_EXPAND_LIMBO;
}

static LoadingTask<> levStartMissionForLevelType(ResourceLoadingController& controller, LEVEL_DATASET* psNewLevel, SWORD i, bool reconstructFromSnapshot)
{
	switch (psNewLevel->type)
	{
	case LEVEL_TYPE::LDS_COMPLETE:
	case LEVEL_TYPE::LDS_CAMSTART:
		debug(LOG_WZ, "LDS_COMPLETE / LDS_CAMSTART");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_CAMSTART, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_CAMSTART), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();
	case LEVEL_TYPE::LDS_BETWEEN:
		debug(LOG_WZ, "LDS_BETWEEN");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_BETWEEN, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_BETWEEN), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();

	case LEVEL_TYPE::LDS_MKEEP:
		debug(LOG_WZ, "LDS_MKEEP");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_MKEEP, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_MKEEP), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();
	case LEVEL_TYPE::LDS_CAMCHANGE:
		debug(LOG_WZ, "LDS_CAMCHANGE");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_CAMCHANGE, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_CAMCHANGE), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();

	case LEVEL_TYPE::LDS_EXPAND:
		debug(LOG_WZ, "LDS_EXPAND");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_EXPAND, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_EXPAND), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();
	case LEVEL_TYPE::LDS_EXPAND_LIMBO:
		debug(LOG_WZ, "LDS_LIMBO");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_EXPAND_LIMBO, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_EXPAND_LIMBO), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();

	case LEVEL_TYPE::LDS_MCLEAR:
		debug(LOG_WZ, "LDS_MCLEAR");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_MCLEAR, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_MCLEAR), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();
	case LEVEL_TYPE::LDS_MKEEP_LIMBO:
		debug(LOG_WZ, "LDS_MKEEP_LIMBO");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_MKEEP_LIMBO, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s)!", static_cast<int8_t>(LEVEL_TYPE::LDS_MKEEP_LIMBO), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();
	default:
		ASSERT(psNewLevel->type >= LEVEL_TYPE::LDS_MULTI_TYPE_START, "Unexpected mission type");
		debug(LOG_WZ, "default (MULTIPLAYER)");
		if (!(co_await startMission(controller, LEVEL_TYPE::LDS_CAMSTART, levConstructGameLoadDetails(psNewLevel, i, reconstructFromSnapshot))))
		{
			debug(LOG_ERROR, "Failed startMission(%d, %s) (default)!", static_cast<int8_t>(LEVEL_TYPE::LDS_CAMSTART), psNewLevel->apDataFiles[i].c_str());
			co_return load_fail();
		}
		co_return load_ok();
	}
}

static LoadingTask<> levLoadBaseDatasetAndStageOne(ResourceLoadingController& controller, LEVEL_DATASET* psNewLevel)
{
	// initialise if necessary
	if (psNewLevel->type == LEVEL_TYPE::LDS_COMPLETE || psBaseData != nullptr)
	{
		debug(LOG_WZ, "Calling stageOneInitialise!");
		if (!stageOneInitialise())
		{
			debug(LOG_ERROR, "Failed stageOneInitialise!");
			co_return load_fail();
		}
	}

	// load up a base dataset if necessary
	if (psBaseData != nullptr)
	{
		debug(LOG_WZ, "Loading base dataset %s", psBaseData->pName.c_str());
		for (int i = 0; i < LEVEL_MAXFILES; i++)
		{
			if (!psBaseData->apDataFiles[i].empty())
			{
				// load the data
				debug(LOG_WZ, "Loading [directory: %s] %s ...", WZ_PHYSFS_getRealDir_String(psBaseData->apDataFiles[i].c_str()).c_str(), psBaseData->apDataFiles[i].c_str());
				if (!(co_await resLoad(controller, psBaseData->apDataFiles[i].c_str(), i))) {
					debug(LOG_ERROR, "Failed resLoad(%s)!", psBaseData->apDataFiles[i].c_str());
					co_return load_fail();
				}
			}
		}
	}

	// preload faction IMDs
	levPreloadFactionModelsFromLoadedSet();
	co_return load_ok();
}

static bool levPrepareLoadEnvironment(LEVEL_DATASET* psNewLevel, char* pSaveName)
{
	if (!rebuildSearchPath(psNewLevel->dataDir, true))
	{
		debug(LOG_ERROR, "Failed to rebuild search path");
		return false;
	}

	// reset the old mission data if necessary
	if (psCurrLevel != nullptr)
	{
		debug(LOG_WZ, "Resetting old mission data");
		if (!levReleaseMissionData())
		{
			debug(LOG_ERROR, "Failed to unload old mission data");
			return false;
		}
	}

	// need to free the current map and droids etc for a save game
	if (psBaseData == nullptr && pSaveName != nullptr)
	{
		if (!saveGameReset())
		{
			debug(LOG_ERROR, "Failed to saveGameReset()!");
			return false;
		}
	}

	return true;
}

static LevDatasetResolveResult levResolveDatasetForLoad(LevLoadContext& ctx)
{
	/* Keep a copy of the present level name */
	sstrcpy(currentLevelName, ctx.name.c_str());

	// find the level dataset
	ctx.psNewLevel = levFindDataSet(ctx.name.c_str(), ctx.hash.has_value() ? &ctx.hash.value() : nullptr);
	if (ctx.psNewLevel == nullptr)
	{
		debug(LOG_INFO, "Dataset %s not found - trying to load as WRF", ctx.name.c_str());
		return LevDatasetResolveResult::SingleWRF;
	}
	debug(LOG_WZ, "** Data set found is %s type %d", ctx.psNewLevel->pName.c_str(), (int)ctx.psNewLevel->type);

	// select the change dataset if there is one
	ctx.psChangeLevel = nullptr;
	if ((ctx.psNewLevel->psChange != nullptr) && (psCurrLevel != nullptr))
	{
		//store the level name
		debug(LOG_WZ, "Found CAMCHANGE dataset");
		ctx.psChangeLevel = ctx.psNewLevel;
		ctx.psNewLevel = ctx.psNewLevel->psChange;
	}

	if (ctx.psNewLevel->type == LEVEL_TYPE::LDS_CAMPAIGN)
	{
		debug(LOG_ERROR, "Cannot load a campaign dataset (%s)", ctx.psNewLevel->pName.c_str());
		return LevDatasetResolveResult::Failed;
	}

	// ensure the correct dataset is loaded
	if (psCurrLevel != nullptr)
	{
		if ((psCurrLevel->psBaseData != ctx.psNewLevel->psBaseData) ||
		    (psCurrLevel->type < LEVEL_TYPE::LDS_NONE && ctx.psNewLevel->type >= LEVEL_TYPE::LDS_NONE) ||
		    (psCurrLevel->type >= LEVEL_TYPE::LDS_NONE && ctx.psNewLevel->type < LEVEL_TYPE::LDS_NONE))
		{
			// there is a dataset loaded but it isn't the correct one
			debug(LOG_WZ, "Incorrect base dataset loaded (%p != %p, %d - %d)",
			      static_cast<void *>(psCurrLevel->psBaseData), static_cast<void *>(ctx.psNewLevel->psBaseData), (int)psCurrLevel->type, (int)ctx.psNewLevel->type);
			if (!levReleaseAll())	// this sets psCurrLevel to NULL
			{
				debug(LOG_ERROR, "Failed to release old data");
				return LevDatasetResolveResult::Failed;
			}
		}
		else
		{
			debug(LOG_WZ, "Correct base dataset already loaded.");
		}
	}

	// setup the correct dataset to load if necessary
	if (psCurrLevel == nullptr)
	{
		if (ctx.psNewLevel->psBaseData != nullptr)
		{
			debug(LOG_WZ, "Setting base dataset to load: %s", ctx.psNewLevel->psBaseData->pName.c_str());
		}
		psBaseData = ctx.psNewLevel->psBaseData;
	}
	else
	{
		debug(LOG_WZ, "No base dataset to load");
		psBaseData = nullptr;
	}

	return LevDatasetResolveResult::Ok;
}

static LoadingTask<> levLoadMissionBranchesBeforeMainLoop(ResourceLoadingController& controller, LevLoadContext& ctx)
{
	LEVEL_DATASET *psNewLevel = ctx.psNewLevel;

	if (psNewLevel->type == LEVEL_TYPE::LDS_CAMCHANGE)
	{
		if (!campaignReset())
		{
			debug(LOG_ERROR, "Failed campaignReset()!");
			co_return load_fail();
		}
	}
	if (psNewLevel->game == -1)  //no .gam file to load - BETWEEN missions (for Editor games only)
	{
		ASSERT(psNewLevel->type == LEVEL_TYPE::LDS_BETWEEN, "Only BETWEEN missions do not need a .gam file");
		debug(LOG_WZ, "No .gam file for level: BETWEEN mission");
		if (ctx.pSaveName != nullptr)
		{
			if (psBaseData != nullptr)
			{
				if (!stageTwoInitialise())
				{
					debug(LOG_ERROR, "Failed stageTwoInitialise()!");
					co_return load_fail();
				}
			}

			//set the mission type before the saveGame data is loaded
			if (ctx.saveType == GTYPE_SAVE_MIDMISSION)
			{
				debug(LOG_WZ, "Init mission stuff");
				if (!startMissionSave(psNewLevel->type))
				{
					debug(LOG_ERROR, "Failed startMissionSave(%d)!", static_cast<int8_t>(psNewLevel->type));
					co_return load_fail();
				}

				debug(LOG_NEVER, "dataSetSaveFlag");
				dataSetSaveFlag();
			}

			debug(LOG_NEVER, "Loading savegame: %s", ctx.pSaveName);
			if (!(co_await loadGame(controller, GameLoadDetails::makeUserSaveGameLoad(ctx.pSaveName), false, true)))
			{
				debug(LOG_ERROR, "Failed loadGame(%s)!", ctx.pSaveName);
				co_return load_fail();
			}
		}

		if (ctx.pSaveName == nullptr)
		{
			// A cold load of a save made during the between phase arrives here (a between level has no .gam,
			// so no other branch initializes it) and starts with no world at all.
			// The snapshot restore below provides the world, and stage two must run first just as it does
			// before a legacy between-save load above.
			if (ctx.reconstructFromSnapshot && psBaseData != nullptr)
			{
				if (!stageTwoInitialise())
				{
					debug(LOG_ERROR, "Failed stageTwoInitialise() [reconstruct]!");
					co_return load_fail();
				}
			}

			debug(LOG_NEVER, "Start mission - no .gam");
			if (!(co_await startMission(controller, (LEVEL_TYPE)psNewLevel->type, GameLoadDetails::makeLevelFileLoad(""))))
			{
				debug(LOG_ERROR, "Failed startMission(%d)!", static_cast<int8_t>(psNewLevel->type));
				co_return load_fail();
			}

			if (ctx.reconstructFromSnapshot)
			{
				if (!gamestate::savegame::coldLoadRestoreWorld())
				{
					co_return load_fail();
				}
				// With no scenario map load to have built the display layer, build it from the restored terrain and tileset.
				if (!(co_await mapSnapshotDisplayInit(controller, gameWorld.map)))
				{
					debug(LOG_ERROR, "Failed mapSnapshotDisplayInit()!");
					co_return load_fail();
				}
			}
		}
	}

	co_return load_ok();
}

static LoadingTask<> levLoadMissionDataLoop(ResourceLoadingController& controller, LevLoadContext& ctx)
{
	LEVEL_DATASET *psNewLevel = ctx.psNewLevel;

	// load the new data
	debug(LOG_NEVER, "Loading mission dataset: %s", psNewLevel->pName.c_str());
	for (int i = 0; i < LEVEL_MAXFILES; i++)
	{
		if (psNewLevel->game == i)
		{
			// do some more initialising if necessary
			if (psNewLevel->type == LEVEL_TYPE::LDS_COMPLETE || psNewLevel->type >= LEVEL_TYPE::LDS_MULTI_TYPE_START || (psBaseData != nullptr))
			{
				if (!stageTwoInitialise())
				{
					debug(LOG_ERROR, "Failed stageTwoInitialise() [newdata]!");
					co_return load_fail();
				}
			}

			// load a savegame if there is one - but not if already done so
			if (ctx.pSaveName != nullptr)
			{
				//set the mission type before the saveGame data is loaded
				if (ctx.saveType == GTYPE_SAVE_MIDMISSION)
				{
					debug(LOG_WZ, "Init mission stuff");
					if (!startMissionSave(psNewLevel->type))
					{
						debug(LOG_ERROR, "Failed startMissionSave(%d)!", static_cast<uint8_t>(psNewLevel->type));
						co_return load_fail();
					}

					debug(LOG_NEVER, "dataSetSaveFlag");
					dataSetSaveFlag();
				}

				debug(LOG_NEVER, "Loading save game %s", ctx.pSaveName);
				if (!(co_await loadGame(controller, GameLoadDetails::makeUserSaveGameLoad(ctx.pSaveName), false, true)))
				{
					debug(LOG_ERROR, "Failed loadGame(%s)!", ctx.pSaveName);
					co_return load_fail();
				}
			}

			if (ctx.pSaveName == nullptr)
			{
				// load the game
				debug(LOG_WZ, "Loading scenario file %s", psNewLevel->apDataFiles[i].c_str());
				if (!(co_await levStartMissionForLevelType(controller, psNewLevel, i, ctx.reconstructFromSnapshot)))
				{
					co_return load_fail();
				}
			}

			// New-format cold load (RECONSTRUCT mode): the scenario load above placed the map (so the display
			// layer - tileset/textures/ground/lightmap - comes from the proven map-load path) plus its
			// starting units. Now replace the world from the GameState snapshot: clear those units +
			// overwrite the terrain in place + rebuild the saved objects. Runs here, before
			// stageThreeInitialise in levFinalizeLevelLoad, so prepareScripts/TRIGGER_GAME_LOADED see the
			// restored world, exactly as a legacy save load does.
			if (ctx.reconstructFromSnapshot)
			{
				if (!gamestate::savegame::coldLoadRestoreWorld())
				{
					co_return load_fail();
				}

				// The scenario load above loaded no map for an expand level, so it built no display layer either.
				// A cold load enters at the expand level with no earlier level to have loaded one,
				// so build the display layer from the _snapshot's_ terrain (like the between-mission branch does).
				if (levelKeepsPreviousMap(psNewLevel->type))
				{
					if (!(co_await mapSnapshotDisplayInit(controller, gameWorld.map)))
					{
						debug(LOG_ERROR, "Failed mapSnapshotDisplayInit() (expand)");
						co_return load_fail();
					}
				}
			}
		}
		else if (!psNewLevel->apDataFiles[i].empty())
		{
			// load the data
			debug(LOG_WZ, "Loading %s", psNewLevel->apDataFiles[i].c_str());
			if (!(co_await resLoad(controller, psNewLevel->apDataFiles[i].c_str(), i + CURRENT_DATAID))) {
				debug(LOG_ERROR, "Failed resLoad(%s, %d) (default)!", psNewLevel->apDataFiles[i].c_str(), i + CURRENT_DATAID);
				co_return load_fail();
			}
		}
	}

	co_return load_ok();
}

static LoadingTask<> levFinalizeLevelLoad(ResourceLoadingController& controller, LevLoadContext& ctx)
{
	LEVEL_DATASET *psNewLevel = ctx.psNewLevel;

	if (bMultiPlayer)
	{
		// This calls resLoadFile("SMSG", "multiplay.txt"). Must be before loadMissionExtras, which calls loadSaveMessage, which calls getViewData.
		loadMultiScripts();
	}

	// New-format cold load: the messages section was deferred during the early world restore (its VIEWDATA
	// was not yet loaded). Replay it now that all level data has loaded, matching the legacy loadSaveMessage
	// timing below and before the deferred scripting pass in stageThreeInitialise.
	if (ctx.reconstructFromSnapshot)
	{
		gamestate::savegame::applyDeferredColdLoadMessages();
	}

	if (ctx.pSaveName != nullptr)
	{
		//load MidMission Extras
		if (!loadMissionExtras(ctx.pSaveName, psNewLevel->type))
		{
			debug(LOG_ERROR, "Failed loadMissionExtras(%s, %d)!", ctx.pSaveName, static_cast<int8_t>(psNewLevel->type));
			co_return load_fail();
		}
	}

	if (ctx.pSaveName != nullptr && ctx.saveType == GTYPE_SAVE_MIDMISSION)
	{
		//load script stuff
		// load the event system state here for a save game
		debug(LOG_SAVE, "Loading script system state");
		if (!loadScriptState(ctx.pSaveName))
		{
			debug(LOG_ERROR, "Failed loadScriptState(%s)!", ctx.pSaveName);
			co_return load_fail();
		}
	}

	// New-format cold load: restore the scripting section now, at the same point the legacy loadScriptState
	// above runs. All level data (and thus the script instances) is loaded, but this is still before
	// stageThreeInitialise/prepareScripts, so prepareScripts' queued research-event replay sees the restored
	// script globals (the campaign eventResearched handlers depend on them).
	if (ctx.reconstructFromSnapshot)
	{
		gamestate::savegame::applyDeferredScripting();
	}
	// this will trigger upgrades
	if (!(co_await stageThreeInitialiseTask(controller)))
	{
		debug(LOG_ERROR, "Failed stageThreeInitialiseTask()!");
		co_return load_fail();
	}

	dataClearSaveFlag();

	//restore the level name for comparisons on next mission load up
	if (ctx.psChangeLevel == nullptr)
	{
		psCurrLevel = psNewLevel;
	}
	else
	{
		psCurrLevel = ctx.psChangeLevel;
	}

	// Copy this info to be used by the crash handler for the dump file
	char buf[256];
	ssprintf(buf, "Current Level/map is %s", psCurrLevel->pName.c_str());
	addDumpInfo(buf);

	if (autogame_enabled() && getHostLaunch() != HostLaunch::LoadReplay)
	{
		if (bMultiPlayer && NetPlay.bComms)
		{
			debug(LOG_INFO, "Ignoring --autogame in a networked multiplayer game");
		}
		else
		{
			// Watched bench runs are meant to be followed, so they default to normal speed.
			gameTimeSetMod(movementBenchWatching() ? Rational(static_cast<int>(movementBenchWatchSpeed()), 100) : Rational(500));
			if (getLevelLoadType() == GTYPE_SAVE_MIDMISSION)
			{
				// A loaded game keeps the AIs (and AI script state) it was saved with: adding a fresh AI for the
				// local player would make it play differently from the game that wrote the save.
				debug(LOG_INFO, "Not adding an autogame AI for selectedPlayer %" PRIu32 " to a loaded game", selectedPlayer);
			}
			else if (getHostLaunch() != HostLaunch::Skirmish) // tests will specify the AI manually
			{
				if (selectedPlayer < MAX_PLAYERS && !NetPlay.players[selectedPlayer].isSpectator)
				{
					jsAutogameSpecific("multiplay/skirmish/semperfi.js", selectedPlayer, AIDifficulty::DEFAULT);
				}
				else
				{
					debug(LOG_INFO, "Skipping autogame auto-AI for selectedPlayer %" PRIu32 "", selectedPlayer);
				}
			}
		}
	}

	ActivityManager::instance().loadedLevel(psCurrLevel->type, mapNameWithoutTechlevel(getLevelName()));
	co_return load_ok();
}

namespace
{

struct LevLoadJobParams
{
	std::string              name;
	std::optional<Sha256>    hash;
	char                    *pSaveName = nullptr;
	GAME_TYPE                saveType = GTYPE_SCENARIO_START;
	bool                     reconstructFromSnapshot = false;
};

LoadingTask<> levLoadDataTask(ResourceLoadingController &controller, LevLoadJobParams params)
{
	co_await setLoadingDomain(_("Level data"));

	if (params.name.empty())
	{
		co_return load_fail();
	}

	debug(LOG_WZ, "Loading level %s hash %s (%s, type %d)", params.name.c_str(),
	      !params.hash.has_value() ? "builtin" : params.hash->toString().c_str(),
	      params.pSaveName == nullptr ? "<none>" : params.pSaveName,
	      static_cast<int>(params.saveType));

	if (params.saveType == GTYPE_SAVE_MIDMISSION)
	{
		if (!levReleaseAll())
		{
			debug(LOG_ERROR, "Failed to unload old data");
			co_return load_fail();
		}
	}

	// Ensure that the LC_NUMERIC locale setting is "C"
	ASSERT(strcmp(setlocale(LC_NUMERIC, NULL), "C") == 0,
	       "The LC_NUMERIC locale is not \"C\" - this may break level-data parsing depending on the user's system locale settings");

	levelLoadType = params.saveType;
	objectivesReset();   // (A save brings its own)
	hudObjectivesLevelStarts(params.pSaveName != nullptr);
	if (params.pSaveName != nullptr)
	{
		// (The save's own log, if it has one, comes with its local state)
		hudIntelReset();
	}

	LevLoadContext ctx;
	ctx.name = std::move(params.name);
	ctx.hash = std::move(params.hash);
	ctx.pSaveName = params.pSaveName;
	ctx.saveType = params.saveType;
	ctx.reconstructFromSnapshot = params.reconstructFromSnapshot;

	co_await controller.yieldFrame();

	switch (levResolveDatasetForLoad(ctx))
	{
	case LevDatasetResolveResult::Failed:
		co_return load_fail();
	case LevDatasetResolveResult::SingleWRF:
		co_return co_await levLoadSingleWRF(controller, ctx.name.c_str());
	case LevDatasetResolveResult::Ok:
		break;
	}

	// The map load consults these when loading terrain types (see mapLoadTertiles), so they must be set from
	// the resolved level dataset on every path that loads a level, or a multiplayer desync could occur.
	// (Loading a savegame may overwrite them with the values stored in the save file.)
	builtInMap = (ctx.psNewLevel->realFileName == nullptr);
	useTerrainOverrides = builtInMap && shouldLoadTerrainTypeOverrides(ctx.psNewLevel->pName);

	co_await controller.yieldFrame();

	if (!levPrepareLoadEnvironment(ctx.psNewLevel, ctx.pSaveName))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	if (!(co_await levLoadBaseDatasetAndStageOne(controller, ctx.psNewLevel)))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	if (!(co_await levLoadMissionBranchesBeforeMainLoop(controller, ctx)))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	if (!(co_await levLoadMissionDataLoop(controller, ctx)))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	co_return co_await levFinalizeLevelLoad(controller, ctx);
}

} // anonymous namespace

LoadingTask<> makeLevLoadDataLoadingTask(ResourceLoadingController &controller,
                                       std::string name,
                                       std::optional<Sha256> hash,
                                       char *pSaveName,
                                       GAME_TYPE saveType,
                                       bool reconstructFromSnapshot)
{
	LevLoadJobParams params{std::move(name), std::move(hash), pSaveName, saveType, reconstructFromSnapshot};
	return levLoadDataTask(controller, std::move(params));
}

std::string mapNameWithoutTechlevel(const char *mapName)
{
	ASSERT_OR_RETURN("", mapName != nullptr, "null mapName provided");
	std::string result(mapName);
	WzMap::trimTechLevelFromMapName(result);
	return result;
}

/// returns maps of the right 'type'
LEVEL_LIST enumerateMultiMaps(int camToUse, int numPlayers)
{
	LEVEL_LIST list;

	if (game.type == LEVEL_TYPE::SKIRMISH)
	{
		// Add maps with exact match to type
		for (auto lev : psLevels)
		{
			int cam = 1;
			if (lev->type == LEVEL_TYPE::MULTI_SKIRMISH2)
			{
				cam = 2;
			}
			else if (lev->type == LEVEL_TYPE::MULTI_SKIRMISH3)
			{
				cam = 3;
			}
			else if (lev->type == LEVEL_TYPE::MULTI_SKIRMISH4)
			{
				cam = 4;
			}

			if ((lev->type == LEVEL_TYPE::SKIRMISH || lev->type == LEVEL_TYPE::MULTI_SKIRMISH2 || lev->type == LEVEL_TYPE::MULTI_SKIRMISH3 || lev->type == LEVEL_TYPE::MULTI_SKIRMISH4)
			    && (numPlayers == 0 || numPlayers == lev->players)
			    && cam == camToUse)
			{
				list.push_back(lev);
			}
		}
		// Also add maps where only the tech level is different, if a more specific map has not been added
		for (auto lev : psLevels)
		{
			if ((lev->type == LEVEL_TYPE::SKIRMISH || lev->type == LEVEL_TYPE::MULTI_SKIRMISH2 || lev->type == LEVEL_TYPE::MULTI_SKIRMISH3 || lev->type == LEVEL_TYPE::MULTI_SKIRMISH4)
			    && (numPlayers == 0 || numPlayers == lev->players)
			    && !lev->pName.empty())
			{
				bool already_added = false;
				for (auto map : list)
				{
					if (map->pName.empty())
					{
						continue;
					}
					std::string levelBaseName = mapNameWithoutTechlevel(lev->pName.c_str());
					std::string mapBaseName = mapNameWithoutTechlevel(map->pName.c_str());
					if (strcmp(levelBaseName.c_str(), mapBaseName.c_str()) == 0)
					{
						already_added = true;
						break;
					}
				}
				if (!already_added)
				{
					list.push_back(lev);
				}
			}
		}
	}

	return list;
}
