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

#ifndef __INCLUDED_SRC_LOADSAVE_H__
#define __INCLUDED_SRC_LOADSAVE_H__
#include "main.h"
#include "lib/framework/wzstring.h"

#include <nonstd/optional.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
/***************************************************************************/
/*
 *	Global Definitions
 */
/***************************************************************************/

enum LOADSAVE_MODE
{
	LOAD_FRONTEND_MISSION,
	LOAD_MISSIONEND,
	LOAD_INGAME_MISSION,
	LOAD_FRONTEND_SKIRMISH,
	LOAD_INGAME_SKIRMISH,
	SAVE_MISSIONEND,
	SAVE_INGAME_MISSION,
	SAVE_INGAME_SKIRMISH,
	LOADREPLAY_FRONTEND_SKIRMISH,
	LOADREPLAY_FRONTEND_MULTI,
	LOAD_FRONTEND_MISSION_AUTO = 16,// internal use only
	LOAD_MISSIONEND_AUTO,		// internal use only
	LOAD_INGAME_MISSION_AUTO,	// internal use only
	LOAD_FRONTEND_SKIRMISH_AUTO,	// internal use only
	LOAD_INGAME_SKIRMISH_AUTO,      // internal use only
};

// The longest savegame name, with the terminating null (removeWildcards() clamps to it)
#define MAX_SAVE_NAME			60

// A loadable savegame on disk: its folder has a save-info.json, and the game that wrote it isn't newer than this one
struct SavedGameEntry
{
	SAVEGAME_LOC loc = SAVEGAME_LOC_CAM;
	std::string name;			// the savegame folder name
	int64_t epoch = 0;			// when it was saved (save-info.json)
	bool isChallenge = false;	// save-info.json "challenge" (absent in older saves = false)

	bool isAutosave() const { return loc == SAVEGAME_LOC_CAM_AUTO || loc == SAVEGAME_LOC_SKI_AUTO; }
	bool isSkirmish() const { return loc == SAVEGAME_LOC_SKI || loc == SAVEGAME_LOC_SKI_AUTO; }
	SaveGamePath_t savePath() const { return SaveGamePath_t{loc, name}; }
	// The path loading takes (saveGameName, loadGameInit): the legacy ".gam" form the savegame code keys on
	std::string gamPath() const { return savePath().toPath(SaveGamePath_t::Extension::GAM); }
	// The savegame's folder (for deleteSaveGame)
	std::string folderPath() const { return std::string(SaveGameLocToPath[loc]) + "/" + name; }
};

namespace gamestate { namespace savegame { struct SavegameMetadata; } }

// The metadata newer saves write next to save-info.json (gamestate-info.json: save type, level, game time,
// player count, build and the mods it needs), read without opening the save. False for saves from before it.
// Reads one small file per call.
bool loadSavedGameMetadata(const SavedGameEntry& entry, gamestate::savegame::SavegameMetadata& outMeta);

// The loadable savegames in one location, newest first.
// Reads one small save-info.json per save, and a broken one skips only that save.
std::vector<SavedGameEntry> enumerateSavedGames(SAVEGAME_LOC loc);

// Campaign or skirmish savegames, with or without that mode's autosaves, newest first
std::vector<SavedGameEntry> enumerateSavedGames(bool skirmish, bool includeAutosaves);

// The most recent loadable savegame in any of the four locations
nonstd::optional<SavedGameEntry> findNewestSavedGame();

// A replay file in one of the replay folders
struct ReplayEntry
{
	std::string name;			// filename without the .wzrp extension
	std::string path;			// full PhysFS path
	int64_t modTime = 0;		// file modification time
	// Read from the replay's settings preamble (valid when settingsRead)
	bool settingsRead = false;
	bool isChallenge = false;	// "challenge" (absent in older replays = false)
	bool wasHost = false;		// "netplay.isHost", or for older replays whether the recording player held the host slot
	std::string mapName;
	std::string versionString;	// the game version that recorded it
};

// The replays in the skirmish or the multiplayer replay folder, newest first.
// With readSettings, each file's settings preamble is read too (a small JSON document, not the recording).
// Without it, no file is opened.
std::vector<ReplayEntry> enumerateReplays(bool multiplayer, bool readSettings = true);

// Loading and saving for the menus

/// Where saves of the game being played go (SAVEGAME_LOC_CAM or SAVEGAME_LOC_SKI)
SAVEGAME_LOC currentGameSaveLocation();
/// Whether the game being played can be saved now (not in a networked game, the tutorial, a replay, or a campaign
/// with the autosaves-only tweak)
bool canSaveCurrentGame();
/// Whether a save can be loaded in place of the game being played
bool canLoadDuringCurrentGame();
/// A save name as the save's folder takes it (unsafe characters replaced, cut to MAX_SAVE_NAME)
std::string cleanSaveName(const std::string &name);
/// The name a new save of the game being played is offered (ex. "Beta 3", "Highground 2")
std::string suggestCurrentGameSaveName();
/// Saves the game being played as `name` at the next safe point, deleting the saves it replaces just before.
/// onSaved gets the new save's folder. False (and nothing saved) if the name is blank
bool saveCurrentGameAs(const std::string &name, const std::vector<SavedGameEntry> &replacing, const std::function<void (const std::string &folderPath)> &onSaved = nullptr);
/// Loads a save in place of the game being played (in its own mode, which may differ)
void loadSavedGameInGame(const SavedGameEntry &entry);
void deleteSavedGame(const SavedGameEntry &entry);
bool deleteReplay(const ReplayEntry &entry);
/// The PhysFS folders saves and replays are in (for "Open folder")
std::string savedGamesFolder(bool skirmish);
std::string replaysFolder(bool multiplayer);

/***************************************************************************/
/*
 *	Global Variables
 */
/***************************************************************************/

extern bool bLoadSaveUp;							// true when interface is up and should be run.
//the name of the save game to load from the front end
extern char saveGameName[256];
extern SaveGamePath_t lastSavePath;
extern bool lastSaveMP;
extern char sRequestResult[PATH_MAX];
extern bool bRequestLoad;
extern bool autosaveEnabled;
extern bool bRequestLoadReplay;

/***************************************************************************/
/*
 *	Global ProtoTypes
 */
/***************************************************************************/

void drawBlueBox(UDWORD x, UDWORD y, UDWORD w, UDWORD h);
void drawBlueBoxInset(UDWORD x, UDWORD y, UDWORD w, UDWORD h);

bool addLoadSave(LOADSAVE_MODE mode, const char *title);
bool closeLoadSave(bool goBack = false);
bool closeLoadSaveOnShutdown();
bool runLoadSave(bool bResetMissionWidgets);
bool displayLoadSave();

void removeWildcards(char *pStr);

// Suggests a name for a new save in the given folder, from the current level and not taken by a save there
WzString suggestSaveName(const char *saveGamePath);

// return whether the save screen was displayed in the mission results screen
bool saveInMissionRes();

// return whether the save screen was displayed in the middle of a mission
bool saveMidMission();

void deleteSaveGame_classic(const char *fileName);
void deleteSaveGame(std::string saveGameFolderPath);

void loadSaveScreenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight);

bool findLastSave();

bool autoSave(bool force = false);

#endif // __INCLUDED_SRC_LOADSAVE_H__
