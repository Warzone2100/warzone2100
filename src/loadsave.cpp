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
/*
 * loadsave.c
 * load and save Popup screens.
 *
 * these don't actually do any loading or saving, but just
 * return a filename to use for the ops.
 */

#include <physfs.h>
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include <ctime>

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/stdio_ext.h"
#include "lib/framework/wztime.h"
#include "lib/framework/wzapp.h"
#include "lib/widget/widget.h"
#include "lib/ivis_opengl/piepalette.h"		// for predefined colours.
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"		// for boxfill
#include "hci.h"
#include "loadsave.h"
#include "multiplay.h"
#include "game.h"
#include "gamestate_capture.h"
#include "lib/sound/audio_id.h"
#include "lib/sound/audio.h"
#include "frontend.h"
#include "display.h"
#include "lib/netplay/netplay.h"
#include "loop.h"
#include "intdisplay.h"
#include "mission.h"
#include "lib/gamelib/gtime.h"
#include "console.h"
#include "keybind.h"
#include "qtscript.h"
#include "challenge.h"
#include "clparse.h"
#include "ingameop.h"
#include "game.h"
#include "campaigninfo.h"
#include "version.h"
#include "lib/netplay/netreplay.h"
#include "gamestate_savegame.h"
#include "titleui/library/savepreview.h"

#include <nlohmann/json.hpp>

char				saveGameName[256];          //the name of the save game to load from the front end
char				sRequestResult[PATH_MAX];   // filename returned;
bool				autosaveEnabled = true;
static const char *sSaveGameExtension = ".gam";
static const char *sSaveReplayExtension = ".wzrp";
/// How many autosaves a folder keeps (the oldest is replaced by a new one)
static constexpr unsigned MAX_AUTOSAVES = 36;

// ////////////////////////////////////////////////////////////////////////////
// return whether the specified filename looks like a saved game file, i.e. ends with .gam
// Note: this is left for backward compatibiiliy. Remove it later.
static bool isASavedGamefile(const char *filename, const char *extension)
{
	if (nullptr == filename)
	{
		return false;
	}

	size_t filenameLength = strlen(filename);
	size_t extensionLength = strlen(extension);
	// reject filename of insufficient length to contain "<anything>.gam"
	return extensionLength < filenameLength && 0 == strcmp(filename + filenameLength - extensionLength, extension);
}

// ////////////////////////////////////////////////////////////////////////////
// Savegame listing

static TagVer buildTagVerForSaves()
{
	auto latestTagResult = version_extractVersionNumberFromTag(version_getLatestTag());
	ASSERT(latestTagResult.has_value(), "No extractable latest tag?? - Please try re-downloading the latest official source bundle");
	return latestTagResult.value_or(TagVer());
}

static void enumerateSavedGamesIn(SAVEGAME_LOC loc, const TagVer& buildTagVer, std::vector<SavedGameEntry>& output)
{
	const std::string dirPath = std::string(SaveGameLocToPath[loc]) + "/";
	WZ_PHYSFS_enumerateFolders(dirPath, [loc, &dirPath, &buildTagVer, &output](const char* dirName) {
		if (strcmp(dirName, "auto") == 0)
		{
			return true; // continue - the autosave folder is its own location
		}
		const auto saveInfoFilename = dirPath + dirName + "/save-info.json";

		// avoid spamming stdout if doesn't exist
		if (!PHYSFS_exists(saveInfoFilename.c_str())) return true;

		const auto saveInfoDataOpt = parseJsonFile(saveInfoFilename.c_str());
		if (!saveInfoDataOpt.has_value())
		{
			return true;
		}
		const auto& saveInfoData = saveInfoDataOpt.value();
		try
		{
			// decide what savegames are viewable/loadable
			// assume that we can safely load games older than current version
			const auto saveLatestTagArray = saveInfoData.at("latestTagArray").get<std::vector<uint16_t>>();
			if (saveLatestTagArray.size() != 3)
			{
				debug(LOG_ERROR, "not showing savegame '%s', because its version is invalid", saveInfoFilename.c_str());
				return true;
			}
			TagVer saveTagVer(saveLatestTagArray, "");
			if (!(saveTagVer <= buildTagVer))
			{
				debug(LOG_SAVEGAME, "not showing savegame '%s', because version is higher than this game", saveInfoFilename.c_str());
				return true;
			}
			SavedGameEntry entry;
			entry.loc = loc;
			entry.name = dirName;
			entry.epoch = saveInfoData.at("epoch").get<int64_t>();
			auto challengeIt = saveInfoData.find("challenge");
			entry.isChallenge = (challengeIt != saveInfoData.end() && challengeIt->is_boolean() && challengeIt->get<bool>());
			output.push_back(std::move(entry));
		}
		catch (const nlohmann::json::exception &e)
		{
			// a single broken save-info.json doesn't stop the listing
			debug(LOG_ERROR, "not showing savegame '%s': %s", saveInfoFilename.c_str(), e.what());
		}
		return true;
	});
}

static void sortSavedGamesMostRecentFirst(std::vector<SavedGameEntry>& entries)
{
	std::stable_sort(entries.begin(), entries.end(), [](const SavedGameEntry& a, const SavedGameEntry& b) { return a.epoch > b.epoch; });
}

std::vector<SavedGameEntry> enumerateSavedGames(SAVEGAME_LOC loc)
{
	std::vector<SavedGameEntry> result;
	enumerateSavedGamesIn(loc, buildTagVerForSaves(), result);
	sortSavedGamesMostRecentFirst(result);
	return result;
}

std::vector<SavedGameEntry> enumerateSavedGames(bool skirmish, bool includeAutosaves)
{
	std::vector<SavedGameEntry> result;
	const TagVer buildTagVer = buildTagVerForSaves();
	enumerateSavedGamesIn(skirmish ? SAVEGAME_LOC_SKI : SAVEGAME_LOC_CAM, buildTagVer, result);
	if (includeAutosaves)
	{
		enumerateSavedGamesIn(skirmish ? SAVEGAME_LOC_SKI_AUTO : SAVEGAME_LOC_CAM_AUTO, buildTagVer, result);
	}
	sortSavedGamesMostRecentFirst(result);
	return result;
}

nonstd::optional<SavedGameEntry> findNewestSavedGame()
{
	std::vector<SavedGameEntry> all;
	const TagVer buildTagVer = buildTagVerForSaves();
	for (SAVEGAME_LOC loc : {SAVEGAME_LOC_CAM, SAVEGAME_LOC_CAM_AUTO, SAVEGAME_LOC_SKI, SAVEGAME_LOC_SKI_AUTO})
	{
		enumerateSavedGamesIn(loc, buildTagVer, all);
	}
	if (all.empty())
	{
		return nonstd::nullopt;
	}
	// the first of equal epochs wins, in the order above (as findLastSave() always did)
	auto newest = std::max_element(all.begin(), all.end(), [](const SavedGameEntry& a, const SavedGameEntry& b) { return a.epoch < b.epoch; });
	return *newest;
}

// ////////////////////////////////////////////////////////////////////////////
// Replay listing

static void readReplaySettings(ReplayEntry& entry)
{
	nlohmann::json settings;
	if (!NETreplayLoadSettingsPreamble(entry.path, settings))
	{
		return;
	}
	try
	{
		auto gameOptionsIt = settings.find("gameOptions");
		if (gameOptionsIt == settings.end() || !gameOptionsIt->is_object())
		{
			return;
		}
		const auto& gameOptions = *gameOptionsIt;
		entry.isChallenge = gameOptions.value("challenge", false);
		if (gameOptions.contains("netplay.isHost"))
		{
			entry.wasHost = gameOptions.at("netplay.isHost").get<bool>();
		}
		else if (gameOptions.contains("selectedPlayer") && gameOptions.contains("netplay.hostPlayer"))
		{
			// replays from before the isHost field: the recording client was
			// the host if it held the host slot
			entry.wasHost = gameOptions.at("selectedPlayer").get<uint32_t>() == gameOptions.at("netplay.hostPlayer").get<uint32_t>();
		}
		entry.versionString = gameOptions.value("versionString", "");
		auto gameIt = gameOptions.find("game");
		if (gameIt != gameOptions.end() && gameIt->is_object())
		{
			entry.mapName = gameIt->value("map", "");
		}
		entry.settingsRead = true;
	}
	catch (const std::exception &e)
	{
		debug(LOG_WZ, "Failed to read replay metadata from %s: %s", entry.path.c_str(), e.what());
		ReplayEntry reset;
		reset.name = std::move(entry.name);
		reset.path = std::move(entry.path);
		reset.modTime = entry.modTime;
		entry = std::move(reset);
	}
}

static std::string replayDirectory(bool multiplayer)
{
	return astringf("%s%s/", ReplayPath, multiplayer ? "multiplay" : "skirmish");
}

std::vector<ReplayEntry> enumerateReplays(bool multiplayer, bool readSettings)
{
	const std::string dir = replayDirectory(multiplayer);
	const size_t extensionLen = strlen(sSaveReplayExtension);
	std::vector<ReplayEntry> result;
	WZ_PHYSFS_enumerateFiles(dir.c_str(), [&](const char *file) -> bool {
		if (!isASavedGamefile(file, sSaveReplayExtension))
		{
			return true; // continue
		}
		ReplayEntry entry;
		entry.name = std::string(file, strlen(file) - extensionLen);
		entry.path = dir + file;
		entry.modTime = static_cast<int64_t>(WZ_PHYSFS_getLastModTime(entry.path.c_str()));
		if (readSettings)
		{
			readReplaySettings(entry);
		}
		result.push_back(std::move(entry));
		return true;
	});
	// most recent first
	std::stable_sort(result.begin(), result.end(), [](const ReplayEntry& a, const ReplayEntry& b) { return a.modTime > b.modTime; });
	return result;
}

bool loadSavedGameMetadata(const SavedGameEntry& entry, gamestate::savegame::SavegameMetadata& outMeta)
{
	return gamestate::savegame::readSavegameMetadata(entry.folderPath(), outMeta);
}

// ////////////////////////////////////////////////////////////////////////////
// Loading and saving for the menus

SAVEGAME_LOC currentGameSaveLocation()
{
	return bMultiPlayer ? SAVEGAME_LOC_SKI : SAVEGAME_LOC_CAM;
}

bool canSaveCurrentGame()
{
	if ((bMultiPlayer && NetPlay.bComms) || bInTutorial || NETisReplay())
	{
		return false;
	}
	return bMultiPlayer || !getCamTweakOption_AutosavesOnly();
}

bool canLoadDuringCurrentGame()
{
	return !((bMultiPlayer && NetPlay.bComms) || bInTutorial || NETisReplay());
}

std::string cleanSaveName(const std::string &name)
{
	char buffer[MAX_STR_LENGTH] = {};
	sstrcpy(buffer, WzString::fromUtf8(name).trimmed().toUtf8().c_str());
	removeWildcards(buffer);
	return buffer;
}

std::string suggestCurrentGameSaveName()
{
	const std::string folder = std::string(SaveGameLocToPath[currentGameSaveLocation()]) + "/";
	return suggestSaveName(folder.c_str()).toStdString();
}

bool saveCurrentGameAs(const std::string &name, const std::vector<SavedGameEntry> &replacing, const std::function<void (const std::string &folderPath)> &onSaved)
{
	if (WzString::fromUtf8(name).trimmed().isEmpty())
	{
		return false;
	}
	const SavedGameEntry target{currentGameSaveLocation(), cleanSaveName(name), 0, false};
	const std::string gamPath = target.gamPath();
	std::vector<std::string> replacedFolders;
	for (const auto &entry : replacing)
	{
		replacedFolders.push_back(entry.folderPath());
	}
	// At the next safe point (see gamestate_capture.h). The saves this one replaces are only deleted then, so a
	// dropped capture keeps them
	requestGameStateCapture([gamPath, replacedFolders, onSaved, target]() {
		for (const auto &folder : replacedFolders)
		{
			deleteSaveGame(folder);
		}
		if (saveGame(gamPath.c_str(), GTYPE_SAVE_MIDMISSION))
		{
			std::string message = std::string(_("GAME SAVED: ")) + target.name;
			addConsoleMessage(message.c_str(), LEFT_JUSTIFY, NOTIFY_MESSAGE);
			if (onSaved)
			{
				onSaved(target.folderPath());
			}
		}
		else
		{
			ASSERT(false, "saveGame(\"%s\") failed", gamPath.c_str());
			addConsoleMessage(_("Could not save game!"), LEFT_JUSTIFY, NOTIFY_MESSAGE);
			deleteSaveGame(target.folderPath());
		}
	});
	return true;
}

void loadSavedGameInGame(const SavedGameEntry &entry)
{
	// The save's own mode, which may not be the one being played (stopGameLoop() keeps these for LMS_LOADGAME)
	if (entry.isSkirmish())
	{
		SPinit(LEVEL_TYPE::SKIRMISH);
		bMultiPlayer = true;
	}
	else
	{
		SPinit(LEVEL_TYPE::CAMPAIGN);
	}
	challengeActive = false;
	sstrcpy(saveGameName, entry.gamPath().c_str());
	loopMissionState = LMS_LOADGAME;
}

void deleteSavedGame(const SavedGameEntry &entry)
{
	deleteSaveGame(entry.folderPath());
}

bool deleteReplay(const ReplayEntry &entry)
{
	if (PHYSFS_delete(entry.path.c_str()) == 0)
	{
		debug(LOG_ERROR, "Could not delete %s: %s", entry.path.c_str(), WZ_PHYSFS_getLastError());
		return false;
	}
	return true;
}

std::string savedGamesFolder(bool skirmish)
{
	return SaveGameLocToPath[skirmish ? SAVEGAME_LOC_SKI : SAVEGAME_LOC_CAM];
}

std::string replaysFolder(bool multiplayer)
{
	return replayDirectory(multiplayer);
}

/***************************************************************************
	Delete a savegame.  fileName should be a .gam extension save game
	filename reference.  We delete this file, any .es file with the same
	name, and any files in the directory with the same name.
***************************************************************************/
// TODO: Replace the old uses of .gam files with the savegame folder and call deleteSaveGame directly?
void deleteSaveGame_classic(const char *gamFileName)
{
	ASSERT_OR_RETURN(, gamFileName != nullptr, "Null gamFileName");
	std::string gamFolderPath = gamFileName;

	// Old method of stripping file extension - makes lots of assumptions (like there *is* a file extension and it has a length of 4 including the period)
	ASSERT_OR_RETURN(, gamFolderPath.size() > 4, "Input gamFileName too short?: %s", gamFileName);
	gamFolderPath.resize(gamFolderPath.size() - 4);

	deleteSaveGame(gamFolderPath);
}

void deleteSaveGame(std::string saveGameFolderPath)
{
	// Remove any trailing path separators (/)
	while (!saveGameFolderPath.empty() && (saveGameFolderPath.rfind("/", std::string::npos) == (saveGameFolderPath.length() - 1)))
	{
		saveGameFolderPath.resize(saveGameFolderPath.length() - 1); // Remove trailing path separators
	}

	// First, check if some old files in the parent directory (named the same as this directory, but with specific extensions) exist
	// (since we removed trailing directory separators above, we can just append the appropriate file extensions)
	std::string oldParentFile = saveGameFolderPath + ".gam";
	if (PHYSFS_exists(WzString::fromUtf8(oldParentFile)) != 0)
	{
		PHYSFS_delete(oldParentFile.c_str());
	}
	oldParentFile = saveGameFolderPath + ".es"; // ancient script data file
	if (PHYSFS_exists(WzString::fromUtf8(oldParentFile)) != 0)
	{
		PHYSFS_delete(oldParentFile.c_str());
	}

	// check for a directory and remove that too.
	WZ_PHYSFS_enumerateFiles(saveGameFolderPath.c_str(), [saveGameFolderPath](const char *i) -> bool {
		// Construct the full path to the file by appending the
		// filename to the directory it is in.
		std::string del_file = astringf("%s/%s", saveGameFolderPath.c_str(), i);

		debug(LOG_SAVE, "Deleting [%s].", del_file.c_str());

		// Delete the file
		if (!PHYSFS_delete(del_file.c_str()))
		{
			debug(LOG_ERROR, "Warning [%s] could not be deleted due to PhysicsFS error: %s", del_file.c_str(), WZ_PHYSFS_getLastError());
		}
		return true; // continue
	});

	if (WZ_PHYSFS_isDirectory(saveGameFolderPath.c_str()) && !PHYSFS_delete(saveGameFolderPath.c_str()))		// now (should be)empty directory
	{
		debug(LOG_ERROR, "Warning directory[%s] could not be deleted because %s", saveGameFolderPath.c_str(), WZ_PHYSFS_getLastError());
	}
}

SaveGamePath_t lastSavePath;
bool lastSaveMP;

bool findLastSave()
{
	auto newest = findNewestSavedGame();
	if (!newest.has_value())
	{
		lastSaveMP = false;
		return false;
	}
	lastSavePath = newest->savePath();
	lastSaveMP = newest->isSkirmish();
	debug(LOG_SAVEGAME, "found last saved game: %s", newest->gamPath().c_str());
	return true;
}

WzString suggestSaveName(const char *saveGamePath)
{
	const WzString levelName = getLevelName();
	const std::string levelNameStr = levelName.toStdString();
	const std::string cheatedSuffix = Cheated ? _("cheated") : "";
	char saveNamePartial[64] = "\0";

	if (!bMultiPlayer)
	{
		std::string campaignName;
		std::string missionName = levelName.toStdString();
		std::string endName = "End"; //last mission for one the campaigns
		std::vector<std::string> levelNames = {};

		if (levelName.startsWith("CAM_1") || levelName.startsWith("SUB_1"))
		{
			campaignName = "Alpha";
			levelNames = {
				"CAM_1A", "CAM_1B", "SUB_1_1", "SUB_1_2", "SUB_1_3", "CAM_1C",
				"CAM_1CA", "SUB_1_4A", "SUB_1_5", "CAM_1A-C", "SUB_1_7", "SUB_1_D", "CAM_1END"
			};
		}
		else if (levelName.startsWith("CAM_2") || levelName.startsWith("SUB_2"))
		{
			campaignName = "Beta";
			levelNames = {
				"CAM_2A", "SUB_2_1", "CAM_2B", "SUB_2_2", "CAM_2C", "SUB_2_5",
				"SUB_2D", "SUB_2_6", "SUB_2_7", "SUB_2_8", "CAM_2END"
			};
		}
		else if (levelName.startsWith("CAM_3") || levelName.startsWith("CAM3") || levelName.startsWith("SUB_3"))
		{
			campaignName = "Gamma";
			levelNames = {
				"CAM_3A", "SUB_3_1", "CAM_3B", "SUB_3_2", "CAM3A-B",
				"CAM3C", "CAM3A-D1", "CAM3A-D2", "CAM_3_4"
			};
		}

		for (size_t i = 0; i < levelNames.size(); ++i)
		{
			std::string fullMapName = levelNames[i];
			if (levelNameStr.find(fullMapName) != std::string::npos)
			{
				bool endsWithS = levelNameStr[levelNameStr.length() - 1] == 'S';
				if (!endsWithS && (levelNameStr.compare(fullMapName) != 0))
				{
					continue;
				}
				missionName = std::to_string(i + 1);
				if ((i + 1) == levelNames.size())
				{
					missionName = endName;
				}
				if ((missionName.compare(endName) == 0) && !levelName.startsWith("CAM_3")) //Gamma end is an exception
				{
					break;
				}
				if (endsWithS)
				{
					missionName += " Base"; // The Project's base for the campaign map.
				}
				break;
			}
		}

		ssprintf(saveNamePartial, "%s %s %s", campaignName.c_str(), missionName.c_str(), cheatedSuffix.c_str());
	}
	else
	{
		ssprintf(saveNamePartial, "%s %s", mapNameWithoutTechlevel(levelNameStr.c_str()).c_str(), cheatedSuffix.c_str());
	}

	WzString saveName = WzString(saveNamePartial).trimmed();
	int similarSaveGames = 0;
	std::vector<int> suffixArr;
	WZ_PHYSFS_enumerateFolders(saveGamePath, [&saveName, &similarSaveGames, &suffixArr](const char *dirName) {
		std::string dirNameStr = WzString(dirName).toStdString();
		std::string saveNameStr = saveName.toStdString();
		size_t pos = dirNameStr.find(saveNameStr);

		if (pos == std::string::npos)
		{
			return true; //An original save name
		}

		std::string restOfSaveName = dirNameStr.substr(pos);
		if (restOfSaveName.compare(saveNameStr) == 0)
		{
			++similarSaveGames; //direct match
			return true;
		}

		//chop off at the last space+number, if it exists, and compare again
		size_t lastSpace = restOfSaveName.find_last_of(" ");
		if (lastSpace != std::string::npos)
		{
			// Get the suffix number
			int converted = atoi(restOfSaveName.substr(lastSpace).c_str());
			if (converted != 0) {
				// Suffix is a number
				suffixArr.push_back(converted);
			}
		}

		return true;
	});
	if (similarSaveGames > 0)
	{
		// Sorting the suffix numbers and determining missing saves
		int curSaveNum = 2;
		std::sort(suffixArr.begin(), suffixArr.end());
		bool foundStart = false;
		for (auto it = suffixArr.begin(); it < suffixArr.end(); it++)
		{
			if (*it == 2) foundStart = true;
			if (!foundStart && *it != 2) continue;
			if (*it == curSaveNum) curSaveNum+=1;
		}
		saveName += " " + WzString::number(curSaveNum);
	}

	return saveName;
}

// ////////////////////////////////////////////////////////////////////////////
// char HANDLER, replaces dos wildcards in a string with harmless chars.
void removeWildcards(char *pStr)
{
	UDWORD i;

	// Remember never to allow: < > : " / \ | ? *

	// Whitelist: Get rid of any characters except:
	// a-z A-Z 0-9 - + ! , = ^ @ # $ % & ' ( ) [ ] (and space and unicode characters ≥ 0x80)
	for (i = 0; i < strlen(pStr); i++)
	{
		if (!isalnum(static_cast<unsigned char>(pStr[i]))
		    && (pStr[i] != ' ' || i == 0 || pStr[i - 1] == ' ')
		    // We allow spaces as long as they aren't the first char, or two spaces in a row
		    && pStr[i] != '-'
		    && pStr[i] != '+'
		    && pStr[i] != '[' && pStr[i] != ']'
		    && (pStr[i] & 0x80) != 0x80 // á é í ó ú α β γ δ ε
		   )
		{
			pStr[i] = '_';
		}
	}

	if (strlen(pStr) >= MAX_SAVE_NAME)
	{
		pStr[MAX_SAVE_NAME - 1] = 0;
	}
	else if (strlen(pStr) == 0)
	{
		pStr[0] = '!';
		pStr[1] = 0;
		return;
	}
	// Trim trailing spaces
	for (i = strlen(pStr); i > 0 && pStr[i - 1] == ' '; --i)
	{}
	pStr[i] = 0;

	// If that leaves us with a blank string, replace with '!'
	if (pStr[0] == 0)
	{
		pStr[0] = '!';
		pStr[1] = 0;
	}
}

// ////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////
// DISPLAY FUNCTIONS

void drawBlueBoxInset(UDWORD x, UDWORD y, UDWORD w, UDWORD h)
{
	pie_BoxFill(x, y, x + w, y + h, WZCOL_MENU_BORDER);
	pie_BoxFill(x + 1, y + 1, x + w - 1, y + h - 1, WZCOL_MENU_BACKGROUND);
}

/**
 * Same as drawBlueBoxInset, but the rectangle is overflown by one pixel.
 */
void drawBlueBox(UDWORD x, UDWORD y, UDWORD w, UDWORD h)
{
	drawBlueBoxInset(x - 1, y - 1, w + 2, h + 2);
}

// Note: remove later at some point
// returns true if something was deleted
static bool freeAutoSaveSlot_old(const char *path)
{
	return WZ_PHYSFS_cleanupOldFilesInFolder(path, sSaveGameExtension, -1, [](const char *fileName){ deleteSaveGame_classic(fileName); return true; }) > 0;
}

static void freeAutoSaveSlot(SAVEGAME_LOC loc)
{
	const char *path = SaveGameLocToPath[loc];
	int64_t oldestEpoch = INT64_MAX;
	std::string oldestKey;
	unsigned count = 0;
	try
	{
		WZ_PHYSFS_enumerateFolders(path, [path, &oldestKey, &oldestEpoch, &count](const char* dirName){
			if (!dirName) { return true; }
			if (strcmp(dirName, "auto") == 0)
			{
				return true; // continue
			}
			count++;
			const auto saveInfoFilename = std::string(path) + "/" + dirName + "/save-info.json";
			auto saveInfoDataOpt = parseJsonFile(saveInfoFilename.c_str());
			if (!saveInfoDataOpt.has_value() || !PHYSFS_exists(saveInfoFilename.c_str()))
			{
				// nothing to do, this has been handled by old routine
				return true;
			}
			const auto saveInfoData = saveInfoDataOpt.value();
			if (!saveInfoData.is_object())
			{
				// just overwrite this (apparently) corrupt autosave
				oldestEpoch = 0;
				oldestKey = std::string(dirName);
				return true;
			}
			const auto epoch = saveInfoData.at("epoch").get<int64_t>();
			if (epoch < oldestEpoch)
			{
				oldestEpoch = epoch;
				oldestKey = std::string(dirName);
			}
			return true;
		});
	} catch (nlohmann::json::exception &e)
	{
		debug(LOG_ERROR, "failed to remove an autosave game: %s", e.what());
		return;
	}

	if (count < MAX_AUTOSAVES)
	{
		return;
	}
	ASSERT_OR_RETURN(, oldestKey.size() > 0, "Bug: oldestKey can't be empty here");
	char savefile[PATH_MAX];
	snprintf(savefile, sizeof(savefile), "%s/%s.gam", path, oldestKey.c_str());
	debug(LOG_SAVEGAME, "deleting the oldest autosave file %s", savefile);
	deleteSaveGame_classic(savefile);
}

static bool doAutoSave(const SavePreviewWriter &writePreview)
{
	if (levelChangePending())
	{
		// Queued (by autoSave()) just before a level change was requested: saveGame() would refuse, so don't free an
		// autosave slot for it
		debug(LOG_INFO, "Skipping autosave: a level change or a savegame load is pending");
		return false;
	}
	const char *dir = bMultiPlayer ? SAVEGAME_SKI_AUTO : SAVEGAME_CAM_AUTO;
	// Backward compatibility: remove later
	if (!freeAutoSaveSlot_old(dir))
	{
		// no old .gam found: check for new saves
		freeAutoSaveSlot(bMultiPlayer ? SAVEGAME_LOC_SKI_AUTO : SAVEGAME_LOC_CAM_AUTO);
	}

	time_t now = time(nullptr);
	struct tm timeinfo = getLocalTime(now);
	char savedate[PATH_MAX];
	strftime(savedate, sizeof(savedate), "%F_%H%M%S", &timeinfo);

	std::string suggestedName = suggestSaveName(dir).toStdString();
	char savefile[PATH_MAX];
	snprintf(savefile, sizeof(savefile), "%s/%s_%s.gam", dir, suggestedName.c_str(), savedate);
	if (saveGame(savefile, GTYPE_SAVE_MIDMISSION, true))
	{
		writePreview(savegameWithoutExtension(savefile));
		console(_("AutoSave %s"), savegameWithoutExtension(savefile));
		return true;
	}
	else
	{
		console(_("AutoSave %s failed"), savegameWithoutExtension(savefile));
		return false;
	}
}

bool autoSave(bool force)
{
	// Bail out if we're running a _true_ multiplayer game or are playing a tutorial/debug/cheating/autogames
	const DebugInputManager& dbgInputManager = gInputManager.debugManager();
	if (!autosaveEnabled || runningMultiplayer() || bInTutorial || dbgInputManager.debugMappingsAllowed() || Cheated || autogame_enabled())
	{
		return false;
	}
	// Bail out if we're running a replay
	if (NETisReplay())
	{
		return false;
	}
	// Bail out if autosaves only mode and not forced
	if (getCamTweakOption_AutosavesOnly() && !force)
	{
		return false;
	}
	// (see saveGame())
	if (levelChangePending())
	{
		return false;
	}

	SavePreviewWriter writePreview = savePreviewCaptureForSave();
	console(_("AutoSaving..."));
	// queue for next main loop run, so we have a chance to render the "AutoSaving..." message before a potential delay while autosaving
	wzAsyncExecOnMainThread([writePreview]() {
		ASSERT_OR_RETURN(, gameInitialised, "Skipping autosave - game no longer initialized");
		requestGameStateCapture([writePreview]() { doAutoSave(writePreview); });  // at the next safe point (see gamestate_capture.h)
	});

	return true; // autosave queued
}
