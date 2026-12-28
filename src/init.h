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
/** @file
 *  Interface to the initialisation routines.
 */

#ifndef __INCLUDED_SRC_INIT_H__
#define __INCLUDED_SRC_INIT_H__

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "terrain_defs.h"
#include "lib/framework/loading_task_fwd.h"

struct IMAGEFILE;
class ResourceLoadingController;
class WzMapZipIO;

// the size of the file loading buffer
// FIXME Totally inappropriate place for this.
#define FILE_LOAD_BUFFER_SIZE (1024*1024*4)
extern char fileLoadBuffer[];

bool systemInitialise(unsigned int horizScalePercentage, unsigned int vertScalePercentage);
void systemShutdown();
LoadingTask<> frontendInitTask(ResourceLoadingController &controller, bool onInitialStartup = false);
bool frontendInitialiseSetup();
bool frontendInitialiseFinalize();
bool frontendShutdown();
bool stageOneInitialise();
bool stageOneShutDown();
bool stageTwoInitialise();
bool stageTwoShutDown();
LoadingTask<> stageThreeInitialiseTask(ResourceLoadingController& controller);
bool stageThreeShutDown();

// Reset the game between campaigns
bool campaignReset();
// Reset the game when loading a save game
bool saveGameReset();

struct wzSearchPath
{
	std::string path;
	unsigned int priority = 0;
};

enum searchPathMode { mod_clean, mod_campaign, mod_multiplay };

void registerSearchPath(const std::string& path, unsigned int priority);
void unregisterSearchPath(const std::string& path);
void debugOutputSearchPaths();
void debugOutputSearchPathMountErrors();
bool rebuildSearchPath(searchPathMode mode, bool force);
/// Whether the file is part of the game's own data (base and multiplayer), and not of a mod, a map or the user's folder
bool isGameDataFile(const char *path);
bool rebuildExistingSearchPathWithGraphicsOptionChange();

bool buildMapList(bool campaignOnly = false);
bool isLevelListCampaignOnly();
/// Goes back to the player's own mods and the full level list, after a game or a savegame that changed them
void restoreMenuModsAndLevelList();
bool CheckForMod(char const *mapFile);
bool CheckForRandom(char const *mapFile, char const *mapDataFile0);
bool setSpecialInMemoryMap(std::vector<uint8_t>&& mapArchiveData);
std::shared_ptr<WzMapZipIO> getSpecialInMemoryMapArchive(const std::string& mapName);
bool clearSpecialInMemoryMap();

std::vector<TerrainShaderQuality> getAvailableTerrainShaderQualityTextures();

bool loadLevFile(const std::string& filename, searchPathMode datadir, bool ignoreWrf, char const *realFileName);

extern IMAGEFILE	*FrontImages;

enum MODS_PATHS: size_t
{
	MODS_MUSIC,
	MODS_GLOBAL,
	MODS_AUTOLOAD,
	MODS_CAMPAIGN,
	MODS_MULTIPLAY,
	MODS_PATHS_MAX
};
const char* versionedModsPath(MODS_PATHS type);

#endif // __INCLUDED_SRC_INIT_H__
