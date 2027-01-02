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
 * MultiInt.c
 *
 * Alex Lee, 98. Pumpkin Studios, Bath.
 * Functions to display and handle the multiplayer interface screens,
 * along with connection and game options.
 */

#include "lib/framework/wzapp.h"
#include "lib/framework/background_tasks.h"
#include "lib/framework/wzconfig.h"
#include "lib/framework/wzpaths.h"

#include <time.h>

#include "lib/framework/frameresource.h"
#include "lib/framework/file.h"
#include "lib/framework/stdio_ext.h"
#include "lib/framework/physfs_ext.h"

#include <wzmaplib/map.h>
#include <wzmaplib/map_package.h>
#include <wzmaplib/map_preview.h>
#include <ZipIOProvider.h>

/* Includes direct access to render library */
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/pietypes.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/piemode.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/screen.h"

#include "lib/sound/audio.h"
#include "lib/sound/audio_id.h"

#include "lib/gamelib/gtime.h"
#include "lib/netplay/netplay.h"
#include "lib/netplay/netpermissions.h"
#include "lib/netplay/netsessions.h"
#include "lib/netplay/port_mapping_manager.h"
#include "lib/widget/button.h"
#include "lib/widget/widget.h"
#include "lib/widget/widgint.h"
#include "lib/widget/label.h"

#include "challenge.h"
#include "corridordump.h"
#include "main.h"
#include "levels.h"
#include "objects.h"
#include "display.h"// pal stuff
#include "display3d.h"
#include "objmem.h"
#include "gateway.h"
#include "clparse.h"
#include "configuration.h"
#include "intdisplay.h"
#include "design.h"
#include "hci.h"
#include "power.h"
#include "loadsave.h"			// for blueboxes.
#include "component.h"
#include "map.h"
#include "console.h"			// chat box stuff
#include "frend.h"
#include "advvis.h"
#include "frontend.h"
#include "data.h"
#include "game.h"
#include "warzoneconfig.h"
#include "modding.h"
#include "movebench.h"
#include "qtscript.h"
#include "random.h"
#include "gamestate_harness.h"
#include "notifications.h"
#include "radar.h"
#include "lib/framework/resource_loading_controller.h"
#include "resource_loading_dispatch.h"
#include "lib/framework/loading_task.h"
#include "lib/framework/crc.h"
#include "lib/framework/wztime.h"

#include "multiplay.h"
#include "multiint.h"
#include "multijoin.h"
#include "buildprovenance/wzdatacheck.h"
#include "multistat.h"
#include "knownplayers.h"
#include "multirecv.h"
#include "multimenu.h"
#include "multilimit.h"
#include "multigifts.h"

#include "titleui/lobby/lobbychat.h"
#include "titleui/lobby/lobbyhostoptions.h"
#include "titleui/lobby/lobbyscreen.h"
#include "titleui/mapbrowser.h"
#include "titleui/menu/menuframe.h"
#include "titleui/titleui.h"
#include "titleui/campaign/challengebrowser.h"
#include "titleui/multiplayerhub.h"
#include "mapbrowserinstalled.h"	// guessMapTilesetType
#include "wzphysfszipioprovider.h"

#include "warzoneconfig.h"

#include "init.h"
#include "levels.h"
#include "titleui/menuscene/menuscene.h"
#include "wrappers.h"
#include "faction.h"
#include "multilobbycommands.h"
#include "multilobbyactions.h"
#include "stdinreader.h"
#include "urlhelpers.h"
#include "hci/quickchat.h"
#include "hci/teamstrategy.h"
#include "multivote.h"
#include "campaigninfo.h"
#include "screens/joiningscreen.h"

#include "activity.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <optional>
#include <set>
#include "3rdparty/gsl_finally.h"

#define LOBBY_DISABLED_TAG       "lobbyDisabled"
#define KICK_REASON_TAG          "kickReason"
#define SLOTTYPE_TAG_PREFIX      "slotType"
#define SLOTTYPE_REQUEST_TAG     SLOTTYPE_TAG_PREFIX "::request"
#define SLOTTYPE_NOTIFICATION_ID_PREFIX SLOTTYPE_REQUEST_TAG "::"

// ////////////////////////////////////////////////////////////////////////////
// vars
extern char	MultiCustomMapsPath[PATH_MAX];
extern char	MultiPlayersPath[PATH_MAX];
extern bool bSendingMap;			// used to indicate we are sending a map

char sPlayer[128] = {'\0'}; // player name (to be used)
bool multiintDisableLobbyRefresh = false; // if we allow lobby to be refreshed or not.
std::string defaultSkirmishAI = "";

static bool bInActualHostedLobby = false;
static bool bRequestedSelfMoveToPlayers = false;
static std::vector<bool> bHostRequestedMoveToPlayers = std::vector<bool>(MAX_CONNECTED_PLAYERS, false);

static std::weak_ptr<WzMultiplayerOptionsTitleUI> currentMultiOptionsTitleUI;
static std::weak_ptr<LobbyScreen> activeLobbyScreen;

/// Has the lobby screen read the room again, if it is up
static void refreshLobbyScreen()
{
	if (auto screen = activeLobbyScreen.lock())
	{
		screen->refresh();
	}
}

/// end of globals.
// ////////////////////////////////////////////////////////////////////////////
// Function protos

static	void	SendFireUp();

static	void	decideWRF();

bool changeReadyStatus(UBYTE player, bool bReady);
static void stopJoining(std::shared_ptr<WzTitleUI> parent, LOBBY_ERROR_TYPES errorResult);


static bool multiplayLacksEnoughPlayersToAutostart();

// ////////////////////////////////////////////////////////////////////////////
// map previews..

static std::array<const char *, 5> difficultyList = { N_("Super Easy"), N_("Easy"), N_("Medium"), N_("Hard"), N_("Insane") };
static const AIDifficulty difficultyValue[] = { AIDifficulty::SUPEREASY, AIDifficulty::EASY, AIDifficulty::MEDIUM, AIDifficulty::HARD, AIDifficulty::INSANE };
static MultiplayOptionsLocked locked;
static bool spectatorHost = false;
static uint16_t defaultOpenSpectatorSlots = 0;
static uint16_t desiredUnitLimitSetting = UNIT_LIMIT_DEFAULT;
static std::vector<AIDATA> aidata;

const std::vector<AIDATA>& getAIData() { return aidata; }
const MultiplayOptionsLocked& getLockedOptions() { return locked; }

bool updateLockedOptionsOnHost(const MultiplayOptionsLocked& newOpts)
{
	ASSERT_HOST_ONLY(return false);
	if (newOpts == locked)
	{
		return false;
	}
	locked = newOpts;
	sendHostConfig();
	return true;
}

bool updateLockedOptionsFromHost(const MultiplayOptionsLocked& newOpts)
{
	ASSERT_OR_RETURN(false, !NetPlay.isHost, "Should not be called for the host");
	if (newOpts == locked)
	{
		return false;
	}
	locked = newOpts;
	return true;
}

void setDesiredUnitLimitSetting(uint16_t value)
{
	desiredUnitLimitSetting = clampUnitLimitSetting(value);
	applyDesiredUnitLimitSetting();
}

uint16_t getDesiredUnitLimitSetting()
{
	return desiredUnitLimitSetting;
}

uint32_t unitLimitSlotsInUse()
{
	uint32_t slots = 0;
	for (uint32_t i = 0; i < std::min<uint32_t>(game.maxPlayers, MAX_PLAYERS); ++i)
	{
		if (NetPlay.players[i].ai != AI_CLOSED)
		{
			++slots;
		}
	}
	return slots;
}

bool applyDesiredUnitLimitSetting()
{
	const uint16_t previous = game.unitLimitSetting;
	game.unitLimitSetting = clampUnitLimitSettingForSlots(desiredUnitLimitSetting, unitLimitSlotsInUse());
	return game.unitLimitSetting != previous;
}

const char* getDifficultyListStr(size_t idx)
{
	ASSERT_OR_RETURN("", idx < difficultyList.size(), "Invalid idx: %zu", idx);
	return difficultyList[idx];
}
size_t getDifficultyListCount()
{
	return difficultyList.size();
}

static RoomMessageSink roomMessageSink;

void multiLobbySetRoomMessageSink(const RoomMessageSink &sink)
{
	roomMessageSink = sink;
}

void displayRoomMessage(RoomMessage const &message)
{
	if (roomMessageSink)
	{
		roomMessageSink(message);
	}
}

void displayRoomSystemMessage(char const *text)
{
	displayRoomMessage(RoomMessage::system(text));
}

void displayRoomNotifyMessage(char const *text)
{
	displayRoomMessage(RoomMessage::notify(text));
}

const std::vector<WzString> getAINames()
{
	std::vector<WzString> l;
	for (const auto &i : aidata)
	{
		if (i.js[0] != '\0')
		{
			l.push_back(WzString::fromUtf8(i.js));
		}
	}
	return l;
}

void frontendCycleAIs()
{
	std::string currAI = getDefaultSkirmishAI();

	for (size_t i = 0; i < aidata.size(); ++i)
	{
		if (aidata[i].js == currAI)
		{
			size_t idx = ((i + 1) >= aidata.size()) ? 0 : (i + 1);
			setDefaultSkirmishAI(aidata[idx].js);
			break;
		}
	}
}

void setDefaultSkirmishAI(const std::string& name)
{
	defaultSkirmishAI = name;
}

std::string getDefaultSkirmishAI(const bool& displayNameOnly/*=false*/)
{
	const std::string fallbackAI = DEFAULT_SKIRMISH_AI_SCRIPT_NAME;
	size_t fallbackIdx = 0;
	std::string name = "";

	for (size_t i = 0; i < aidata.size(); ++i)
	{
		if (aidata[i].js == fallbackAI)
		{
			fallbackIdx = i;
		}
		if (aidata[i].js == defaultSkirmishAI)
		{
			name = (displayNameOnly) ? aidata[i].name : aidata[i].js;
		}
	}

	// Something weird happened, config messed with, or mod AI missing?
	if (name.empty() && aidata.size() > 0)
	{
		setDefaultSkirmishAI(aidata[fallbackIdx].js);
		name = (displayNameOnly) ? aidata[fallbackIdx].name : aidata[fallbackIdx].js;
	}

	return name;
}

std::string getPlayerAIScript(uint32_t player)
{
	ASSERT_OR_RETURN("", player < NetPlay.players.size(), "Invalid player: %" PRIu32, player);
	const PLAYER &p = NetPlay.players[player];
	if (p.ai < 0 || p.ai == AI_CUSTOM)
	{
		return "";
	}
	if (!p.aiScript.empty())
	{
		// Set by the host (or restored from a replay): our own AI list may be ordered differently, or lack this AI
		return p.aiScript;
	}
	if (static_cast<size_t>(p.ai) < aidata.size())
	{
		return aidata[p.ai].js;
	}
	return "";
}

const char *getAIName(int player)
{
	if (NetPlay.players[player].ai >= 0 && NetPlay.players[player].ai != AI_CUSTOM)
	{
		// The index is into the host's AI list: look up the AI by its script where the host told us it
		const std::string &aiScript = NetPlay.players[player].aiScript;
		if (!aiScript.empty())
		{
			auto it = std::find_if(aidata.begin(), aidata.end(), [&aiScript](const AIDATA &ai) { return aiScript == ai.js; });
			if (it != aidata.end())
			{
				return it->name;
			}
		}
		ASSERT_OR_RETURN(_("Commander"), NetPlay.players[player].ai < aidata.size(), "Invalid AI (index: %" PRIi8 ", num AIs: %zu)", NetPlay.players[player].ai, aidata.size());
		return aidata[NetPlay.players[player].ai].name;
	}
	else
	{
		return _("Commander");
	}
}

static WzString launchScriptsIni;
static WzString launchScriptsPath;
static WzString restoredLaunchScriptsIni;
static WzString restoredLaunchScriptsPath;

const WzString &getLaunchScriptsIni()
{
	return launchScriptsIni;
}

const WzString &getLaunchScriptsPath()
{
	return launchScriptsPath;
}

void setRestoredLaunchScripts(const WzString &ini, const WzString &path)
{
	restoredLaunchScriptsIni = ini;
	restoredLaunchScriptsPath = path;
}

void clearLaunchScripts()
{
	launchScriptsIni.clear();
	launchScriptsPath.clear();
	restoredLaunchScriptsIni.clear();
	restoredLaunchScriptsPath.clear();
}

void loadMultiScripts()
{
	bool defaultRules = true;
	char aFileName[256];
	char aPathName[256];
	LEVEL_DATASET *psLevel = levFindDataSet(game.map, &game.hash);
	ASSERT_OR_RETURN(, psLevel, "No level found for %s", game.map);
	ASSERT_OR_RETURN(, psLevel->game >= 0 && psLevel->game < LEVEL_MAXFILES, "Invalid psLevel->game: %" PRIi16 " - may be a corrupt level load (%s; hash: %s)", psLevel->game, game.map, game.hash.toString().c_str());
	sstrcpy(aFileName, psLevel->apDataFiles[psLevel->game].c_str());
	aFileName[std::max<size_t>(strlen(aFileName), 4) - 4] = '\0';
	sstrcpy(aPathName, aFileName);
	sstrcat(aFileName, ".json");
	sstrcat(aPathName, "/");
	WzString ininame;
	WzString path;
	bool loadExtra = false;

	if (challengeFileName.length() > 0)
	{
		ininame = challengeFileName;
		path = "challenges/";
		loadExtra = true;
	}

	if (getHostLaunch() == HostLaunch::Skirmish)
	{
		ininame = "tests/" + WzString::fromUtf8(wz_skirmish_test());
		path = "tests/";
		loadExtra = true;
	}

	if (getHostLaunch() == HostLaunch::Autohost)
	{
		ininame = "autohost/" + WzString::fromUtf8(wz_skirmish_test());
		path = "autohost/";
		loadExtra = true;
	}

	// A savegame or replay of a game launched with such a settings file runs its scripts too
	launchScriptsIni.clear();
	launchScriptsPath.clear();
	if (challengeFileName.length() > 0 || getHostLaunch() == HostLaunch::Skirmish || getHostLaunch() == HostLaunch::Autohost)
	{
		launchScriptsIni = ininame;
		launchScriptsPath = path;
	}
	else if (!loadExtra && !restoredLaunchScriptsIni.isEmpty())
	{
		ininame = launchScriptsIni = restoredLaunchScriptsIni;
		path = launchScriptsPath = restoredLaunchScriptsPath;
		loadExtra = true;
	}
	restoredLaunchScriptsIni.clear();
	restoredLaunchScriptsPath.clear();

	// Reset assigned counter
	for (auto it = aidata.begin(); it < aidata.end(); ++it)
	{
		(*it).assigned = 0;
	}

	// Load map scripts
	if (loadExtra && PHYSFS_exists(ininame.toUtf8().c_str()))
	{
		WzConfig ini(ininame, WzConfig::ReadOnly);
		debug(LOG_SAVE, "Loading map scripts");
		if (ini.beginGroup("scripts"))
		{
			if (ini.contains("extra"))
			{
				loadGlobalScript(path + ini.value("extra").toWzString());
			}
			if (ini.contains("rules"))
			{
				loadGlobalScript(path + ini.value("rules").toWzString());
				defaultRules = false;
			}
		}
		ini.endGroup();
	}

	// Load multiplayer rules
	resForceBaseDir("messages/");
	resLoadFile("SMSG", "multiplay.txt");
	if (defaultRules)
	{
		debug(LOG_SAVE, "Loading default rules");
		loadGlobalScript("multiplay/script/rules/init.js");
	}

	// Load AI players for skirmish games
	resForceBaseDir("multiplay/skirmish/");
	if (bMultiPlayer && game.type == LEVEL_TYPE::SKIRMISH)
	{
		for (unsigned i = 0; i < game.maxPlayers; i++)
		{
			// Skip human players. Do not skip local player for autogames
			const bool bIsLocalPlayer = i == selectedPlayer;
			const bool bShouldSkipThisPlayer = !bIsLocalPlayer || !autogame_enabled();
			if (NetPlay.players[i].allocated && bShouldSkipThisPlayer)
			{
				continue;
			}

			// Make sure local player has an AI in autogames
			if (/*NetPlay.players[i].ai < 0 &&*/ bIsLocalPlayer && autogame_enabled())
			{
				//NetPlay.players[i].ai = 0;
				// levLoadData handles making sure the local player has an AI in autogames
				// TODO: clean this mess up, and pick one place to handle initializing the AI in autogames
				continue;
			}

			if (NetPlay.players[i].ai >= 0 && static_cast<size_t>(NetPlay.players[i].ai) < aidata.size() && myResponsibility(i))
			{
				if (aidata[NetPlay.players[i].ai].js[0] != '\0')
				{
					debug(LOG_SAVE, "Loading javascript AI for player %d", i);
					if (!loadPlayerScript(WzString("multiplay/skirmish/") + aidata[NetPlay.players[i].ai].js, i, NetPlay.players[i].difficulty, wzapi::ScriptBinding::PlayerAI))
					{
						debug(LOG_ERROR, "Failed to load AI!: %s", aidata[NetPlay.players[i].ai].js);
					}
				}
			}
		}
	}

	// Load scavengers
	if (game.scavengers != NO_SCAVENGERS && myResponsibility(scavengerPlayer()))
	{
		debug(LOG_SAVE, "Loading scavenger AI for player %d", scavengerPlayer());
		loadPlayerScript("multiplay/script/scavengers/init.js", scavengerPlayer(), AIDifficulty::EASY, wzapi::ScriptBinding::PlayerAI);
	}

	// Reset resource path, otherwise things break down the line
	resForceBaseDir("");
}

MAP_TILESET guessMapTilesetType(LEVEL_DATASET *psLevel)
{
	unsigned t = 0, c = 0;

	if (psLevel->psBaseData && !psLevel->psBaseData->pName.empty())
	{
		if (sscanf(psLevel->psBaseData->pName.c_str(), "MULTI_CAM_%u", &c) != 1)
		{
			sscanf(psLevel->psBaseData->pName.c_str(), "MULTI_T%u_C%u", &t, &c);
		}
	}

	switch (c)
	{
	case 1:
		return MAP_TILESET::ARIZONA;
		break;
	case 2:
		return MAP_TILESET::URBAN;
		break;
	case 3:
		return MAP_TILESET::ROCKIES;
		break;
	}

	debug(LOG_MAP, "Could not guess map tileset, using ARIZONA.");
	return MAP_TILESET::ARIZONA;
}

static MultiLobbyMapPreview lobbyMapPreview;
static bool previewOffBackdrop = false;

const MultiLobbyMapPreview &multiLobbyMapPreview()
{
	return lobbyMapPreview;
}

void multiLobbySetPreviewOffBackdrop(bool value)
{
	previewOffBackdrop = value;
}

/// Keeps `width` x `height` of the RGB backdrop image for the lobby screens
static void storeLobbyMapPreview(const iV_Image &backdrop, int width, int height, const Vector2i *playerpos, bool known)
{
	lobbyMapPreview.image.clear();
	if (width > 0 && height > 0 && lobbyMapPreview.image.allocate(static_cast<unsigned>(width), static_cast<unsigned>(height), 3))
	{
		const unsigned char *src = backdrop.bmp();
		unsigned char *dst = lobbyMapPreview.image.bmp_w();
		for (int y = 0; y < height; ++y)
		{
			memcpy(dst + 3 * y * width, src + 3 * y * BACKDROP_HACK_WIDTH, 3 * static_cast<size_t>(width));
		}
	}
	for (size_t i = 0; i < MAX_PLAYERS; ++i)
	{
		const bool none = playerpos[i].x == 0x77777777;
		lobbyMapPreview.starts[i] = none ? Vector2i(-1, -1) : playerpos[i];
	}
	lobbyMapPreview.known = known;
	lobbyMapPreview.mapSize = Vector2i(0, 0);
	lobbyMapPreview.tileset = -1;
	++lobbyMapPreview.generation;
}

static void loadEmptyMapPreview(bool withQuestionMarks = true)
{
	// No map is available to preview, so improvise.
	iV_Image bckImage;
	if (!bckImage.allocate(BACKDROP_HACK_WIDTH, BACKDROP_HACK_HEIGHT, 3, true))
	{
		debug(LOG_ERROR, "Failed to allocate memory for map preview");
		return;
	}
	unsigned char *imageData = bckImage.bmp_w();
	memset(imageData, 0, BACKDROP_HACK_WIDTH * BACKDROP_HACK_HEIGHT * 3); //dunno about background color
	int const ex = 100, ey = 100;
	if (withQuestionMarks)
	{
		int const bx = 5, by = 8;
		for (unsigned n = 0; n < 125; ++n)
		{
			int sx = rand() % (ex - bx), sy = rand() % (ey - by);
			char col[3] = {char(rand() % 256), char(rand() % 256), char(rand() % 256)};
			for (unsigned y = 0; y < by; ++y)
				for (unsigned x = 0; x < bx; ++x)
					if (("\2\1\261\11\6"[x] >> y & 1) == 1) // ?
					{
						memcpy(imageData + 3 * (sx + x + BACKDROP_HACK_WIDTH * (sy + y)), col, 3);
					}
		}
	}

	// Slight hack to init array with a special value used to determine how many players on map
	Vector2i playerpos[MAX_PLAYERS];
	for (size_t i = 0; i < MAX_PLAYERS; ++i)
	{
		playerpos[i] = Vector2i(0x77777777, 0x77777777);
	}

	storeLobbyMapPreview(bckImage, (withQuestionMarks) ? ex : 0, (withQuestionMarks) ? ey : 0, playerpos, false);
	if (previewOffBackdrop)
	{
		return;
	}

	screen_enableMapPreview(ex, ey, playerpos);

	screen_Upload(std::move(bckImage));
}

static inline WzMap::MapPreviewColor PIELIGHT_to_MapPreviewColor(PIELIGHT color)
{
	WzMap::MapPreviewColor previewColor;
	previewColor.r = color.byte.r;
	previewColor.g = color.byte.g;
	previewColor.b = color.byte.b;
	previewColor.a = color.byte.a;
	return previewColor;
}

// MARK: - The lobby's map preview

/// The map a lobby preview is of
struct LobbyPreviewMap
{
	std::string packagePath;			///< PHYSFS path of the map's package (empty for a level in a folder)
	std::string levelFolderPath;		///< the level's folder (empty for a map in a package)
	Sha256 fileHash;					///< hash of the package
	WzMap::MapType mapType = WzMap::MapType::SKIRMISH;
	uint32_t mapMaxPlayers = 0;
	uint32_t mapSeed = 0;				///< drawn once per map choice (used by script-generated maps)

	bool sameMap(const LobbyPreviewMap &other) const // ignores mapSeed
	{
		return packagePath == other.packagePath && levelFolderPath == other.levelFolderPath && fileHash == other.fileHash
			&& mapType == other.mapType && mapMaxPlayers == other.mapMaxPlayers;
	}
	bool operator==(const LobbyPreviewMap &other) const
	{
		return sameMap(other) && mapSeed == other.mapSeed;
	}
};

/// Everything the preview task reads (it must not touch the level list, game or NetPlay)
struct LobbyMapPreviewJob
{
	LobbyPreviewMap map;
	std::string levelName;
	std::string levelFilePath;			///< the level's game file
	MAP_TILESET tileset = MAP_TILESET::ARIZONA;
	unsigned scavengerSlot = 0;
	WzMap::MapPreviewColor hqColor = {};
	WzMap::MapPreviewColor oilResourceColor = {};
	WzMap::MapPreviewColor oilBarrelColor = {};
	std::array<WzMap::MapPreviewColor, MAX_PLAYERS> playerColors = {};	///< by position on the map
	std::array<bool, MAX_PLAYERS> positionTaken = {};					///< whether a player has that position
	uint32_t epoch = 0;					///< LobbyMapPreviewLoader::epoch when the job was made
};

struct LobbyMapPreviewResult
{
	bool stopped = false;								///< the task was told to stop
	bool mapLoaded = false;
	std::unique_ptr<WzMap::MapPreviewImage> preview;	///< null if the map or its preview failed
};

class WzLobbyPreviewPlayerColorProvider : public WzMap::MapPlayerColorProvider
{
public:
	explicit WzLobbyPreviewPlayerColorProvider(const LobbyMapPreviewJob &job) : job(job) { }
	~WzLobbyPreviewPlayerColorProvider() { }

	// -1 = scavs
	virtual WzMap::MapPreviewColor getPlayerColor(int8_t mapPlayer) override
	{
		unsigned player = mapPlayer == -1? job.scavengerSlot : mapPlayer;
		if (player >= MAX_PLAYERS)
		{
			debug(LOG_ERROR, "Bad player");
			return MapPlayerColorProvider::getPlayerColor(mapPlayer);
		}
		ASSERT(job.positionTaken[player], "Found no player position for player %d", (int)player);
		return job.playerColors[player];
	}
private:
	const LobbyMapPreviewJob &job;
};

static void takeLobbyPlayerColors(LobbyMapPreviewJob &job)
{
	for (UDWORD position = 0; position < MAX_PLAYERS; ++position)
	{
		// Remaps old player number based on position on map to new owner
		UDWORD player = position;
		bool taken = true;
		if (game.type != LEVEL_TYPE::CAMPAIGN)		// don't remap for SP games
		{
			player = 0;
			taken = false;
			for (UDWORD i = 0; i < MAX_PLAYERS; i++)
			{
				if (position == NetPlay.players[i].position)
				{
					player = i;
					taken = true;
					break;
				}
			}
		}
		unsigned playerid = getPlayerColour(player);
		// kludge to fix black, so you can see it on some maps.
		PIELIGHT color = playerid == 3? WZCOL_GREY : radarClanColour(playerid);
		job.playerColors[position] = PIELIGHT_to_MapPreviewColor(color);
		job.positionTaken[position] = taken;
	}
}

/// Returns nullopt (and shows the empty preview) if there's no map to load
static std::optional<LobbyMapPreviewJob> prepareLobbyMapPreview(const std::string &mapName, const Sha256 &mapHash)
{
	// absurd hack, since there is a problem with updating this crap piece of info, we're setting it to
	// true by default for now, like it used to be
	// TODO: Is this still needed at all?
	game.mapHasScavengers = true; // this is really the wrong place for it, but this is where it has to be

	if (isBlindSimpleLobby(game.blindMode) && !NetPlay.isHost)
	{
		loadEmptyMapPreview(false);
		return std::nullopt;
	}

	// load the terrain types
	LEVEL_DATASET *psLevel = levFindDataSet(mapName.c_str(), &mapHash);
	if (psLevel == nullptr)
	{
		debug(LOG_INFO, "Could not find level dataset \"%s\" %s. We %s waiting for a download.", mapName.c_str(), mapHash.toString().c_str(), !NET_getDownloadingWzFiles().empty() ? "are" : "aren't");
		loadEmptyMapPreview();
		return std::nullopt;
	}
	if (psLevel->game < 0 || psLevel->game >= LEVEL_MAXFILES)
	{
		debug(LOG_ERROR, "apDataFiles index (%" PRIi16 ") is out of bounds for: \"%s\" %s.", psLevel->game, mapName.c_str(), mapHash.toString().c_str());
		loadEmptyMapPreview();
		return std::nullopt;
	}
	if (psLevel->realFileName == nullptr)
	{
		debug(LOG_WZ, "Loading map preview: \"%s\" builtin t%d", psLevel->pName.c_str(), psLevel->dataDir);
	}
	else
	{
		debug(LOG_WZ, "Loading map preview: \"%s\" in (%s)\"%s\"  %s t%d", psLevel->pName.c_str(), WZ_PHYSFS_getRealDir_String(psLevel->realFileName).c_str(), psLevel->realFileName, psLevel->realFileHash.toString().c_str(), psLevel->dataDir);
	}
	rebuildSearchPath(psLevel->dataDir, false); // (if this rebuilds it, it first waits for a running preview task)
	if (psLevel->apDataFiles[psLevel->game].empty())
	{
		debug(LOG_ERROR, "No path for level \"%s\"? (%s)", psLevel->pName.c_str(), (psLevel->realFileName) ? psLevel->realFileName : "null");
		loadEmptyMapPreview();
		return std::nullopt;
	}

	LobbyMapPreviewJob job;
	job.levelName = psLevel->pName;
	job.levelFilePath = psLevel->apDataFiles[psLevel->game];
	if (psLevel->realFileName)
	{
		job.map.packagePath = psLevel->realFileName;
		job.map.fileHash = psLevel->realFileHash;
	}
	else
	{
		job.map.levelFolderPath = GameLoadDetails::makeLevelFileLoad(job.levelFilePath).getMapFolderPath();
	}
	job.map.mapType = (game.type == LEVEL_TYPE::CAMPAIGN) ? WzMap::MapType::CAMPAIGN : WzMap::MapType::SKIRMISH;
	job.map.mapMaxPlayers = game.maxPlayers;
	job.tileset = guessMapTilesetType(psLevel);
	job.scavengerSlot = scavengerSlot();
	job.hqColor = PIELIGHT_to_MapPreviewColor(WZCOL_MAP_PREVIEW_HQ);
	job.oilResourceColor = PIELIGHT_to_MapPreviewColor(WZCOL_MAP_PREVIEW_OIL);
	job.oilBarrelColor = PIELIGHT_to_MapPreviewColor(WZCOL_MAP_PREVIEW_BARREL);
	takeLobbyPlayerColors(job);
	return job;
}

/// Loads the entire map just to show a picture of it (on a background thread)
static LobbyMapPreviewResult makeLobbyMapPreview(const LobbyMapPreviewJob &job, const std::atomic<bool> &stop)
{
	LobbyMapPreviewResult result;
	std::shared_ptr<WzMap::LoggingProtocol> logger = std::make_shared<WzMapDebugLogger>();
	const WzMap::StopCheck shouldStop = [&stop]() { return stop.load(); };

	// load the map data
	std::shared_ptr<WzMap::Map> data;
	if (!job.map.packagePath.empty())
	{
		auto zipReadSource = WzZipIOPHYSFSSourceReadProvider::make(job.map.packagePath);
		auto mapZipIO = WzMapZipIO::openZipArchiveReadIOProvider(zipReadSource);
		if (!mapZipIO)
		{
			debug(LOG_ERROR, "Failed to open map package: %s", job.map.packagePath.c_str());
			return result;
		}
		auto package = WzMap::MapPackage::loadPackage("", logger, mapZipIO);
		if (package)
		{
			data = package->loadMap(job.map.mapSeed, logger, shouldStop);
		}
	}
	else
	{
		data = WzMap::Map::loadFromPath(job.map.levelFolderPath, job.map.mapType, job.map.mapMaxPlayers, job.map.mapSeed, logger, std::make_shared<WzMapPhysFSIO>(), shouldStop);
	}
	if (stop.load())
	{
		result.stopped = true;
		return result;
	}
	if (!data)
	{
		return result;
	}
	result.mapLoaded = true;

	WzMap::MapPreviewColorScheme previewColorScheme;
	previewColorScheme.hqColor = job.hqColor;
	previewColorScheme.oilResourceColor = job.oilResourceColor;
	previewColorScheme.oilBarrelColor = job.oilBarrelColor;
	previewColorScheme.playerColorProvider = std::make_unique<WzLobbyPreviewPlayerColorProvider>(job);
	switch (job.tileset)
	{
	case MAP_TILESET::ARIZONA:
		previewColorScheme.tilesetColors = WzMap::TilesetColorScheme::TilesetArizona();
		break;
	case MAP_TILESET::URBAN:
		previewColorScheme.tilesetColors = WzMap::TilesetColorScheme::TilesetUrban();
		break;
	case MAP_TILESET::ROCKIES:
		previewColorScheme.tilesetColors = WzMap::TilesetColorScheme::TilesetRockies();
		break;
//	default:
//		debug(LOG_FATAL, "Invalid tileset type");
//		// silence warnings
//		abort();
//		return;
	}

	result.preview = WzMap::generate2DMapPreview(*data, previewColorScheme, WzMap::MapStatsConfiguration(WzMap::MapType::SKIRMISH), logger.get());
	return result;
}

/// Returns false if it showed the empty preview instead
static bool showLobbyMapPreview(const LobbyMapPreviewJob &job, const LobbyMapPreviewResult &result)
{
	if (!result.mapLoaded)
	{
		debug(LOG_ERROR, "Failed to load map from path: %s", job.levelFilePath.c_str());
		loadEmptyMapPreview();
		return false;
	}
	const auto &mapPreviewResult = result.preview;
	if (!mapPreviewResult || mapPreviewResult->width == 0 || mapPreviewResult->height == 0)
	{
		// Failed to generate map preview
		debug(LOG_ERROR, "Failed to generate map preview for: %s", job.levelName.c_str());
		loadEmptyMapPreview();
		return false;
	}

	// Slight hack to init array with a special value used to determine how many players on map
	Vector2i playerpos[MAX_PLAYERS];	// Will hold player positions
	for (size_t i = 0; i < MAX_PLAYERS; ++i)
	{
		playerpos[i] = Vector2i(0x77777777, 0x77777777);
	}

	// for the backdrop, we currently need to copy this to the top-left of an image that's BACKDROP_HACK_WIDTH x BACKDROP_HACK_HEIGHT
	iV_Image bckImage;
	if (!bckImage.allocate(BACKDROP_HACK_WIDTH, BACKDROP_HACK_HEIGHT, 3, true))
	{
		debug(LOG_FATAL, "Failed to allocate memory for map preview");
		abort();	// should be a fatal error ?
		return false;
	}
	unsigned char *backdropData = bckImage.bmp_w();
	if (!backdropData)
	{
		debug(LOG_FATAL, "Out of memory for texture!");
		abort();	// should be a fatal error ?
		return false;
	}
	ASSERT(mapPreviewResult->width <= BACKDROP_HACK_WIDTH, "mapData width somehow exceeds backdrop width?");
	memset(backdropData, 0, sizeof(char) * BACKDROP_HACK_WIDTH * BACKDROP_HACK_HEIGHT * 3); //dunno about background color
	const unsigned char *imageData = mapPreviewResult->imageData.data();
	for (uint32_t y = 0; y < mapPreviewResult->height; ++y)
	{
		const unsigned char *pSrc = imageData + (3 * (y * mapPreviewResult->width));
		unsigned char *pDst = backdropData + (3 * (y * BACKDROP_HACK_WIDTH));
		memcpy(pDst, pSrc, std::min<size_t>(mapPreviewResult->width, BACKDROP_HACK_WIDTH) * 3);
	}

	for (auto kv : mapPreviewResult->playerHQPosition)
	{
		int8_t mapPlayer = kv.first;
		unsigned player = mapPlayer == -1? job.scavengerSlot : mapPlayer;
		if (player >= MAX_PLAYERS)
		{
			debug(LOG_ERROR, "Bad player");
			continue;
		}
		playerpos[player] = Vector2i(kv.second.first, kv.second.second);
	}

	storeLobbyMapPreview(bckImage, static_cast<int>(std::min<size_t>(mapPreviewResult->width, BACKDROP_HACK_WIDTH)), static_cast<int>(std::min<size_t>(mapPreviewResult->height, BACKDROP_HACK_HEIGHT)), playerpos, true);
	lobbyMapPreview.mapSize = Vector2i(static_cast<int>(mapPreviewResult->width), static_cast<int>(mapPreviewResult->height));
	lobbyMapPreview.tileset = static_cast<int>(job.tileset);
	if (previewOffBackdrop)
	{
		return true;
	}

	screen_enableMapPreview(mapPreviewResult->width, mapPreviewResult->height, playerpos);

	screen_Upload(std::move(bckImage));
	return true;
}

/// Makes the lobby's map card draw its placeholder
static void clearLobbyMapPreviewPicture()
{
	Vector2i playerpos[MAX_PLAYERS];
	for (size_t i = 0; i < MAX_PLAYERS; ++i)
	{
		playerpos[i] = Vector2i(0x77777777, 0x77777777);
	}
	storeLobbyMapPreview(iV_Image(), 0, 0, playerpos, false);
}

/// How long another map's picture stays up while the chosen map loads
static const uint32_t LOBBY_PREVIEW_OLD_PICTURE_MS = 200;

/// The lobby's map preview requests (main thread only).
/// One task runs at a time. It's only told to stop when another map is chosen or the requests are cancelled.
struct LobbyMapPreviewLoader
{
	bool requested = false;							///< a request waits for beginLobbyMapPreview()
	bool beginQueued = false;						///< beginLobbyMapPreview() is queued on the main thread
	uint32_t epoch = 0;								///< incremented by multiLobbyCancelMapPreview()
	std::optional<LobbyPreviewMap> map;				///< the chosen map, with its seed
	std::optional<LobbyPreviewMap> pictureOf;		///< the map whose picture is shown
	uint32_t mapChosenAt = 0;						///< wzGetTicks() when map was chosen while another map's picture was shown
	bool oldPictureCheckQueued = false;				///< dropOldLobbyMapPicture() is queued on the main thread
	std::shared_ptr<wz::BackgroundTask> task;		///< the running task
	std::shared_ptr<std::atomic<bool>> taskStop;	///< the running task's stop flag
	std::optional<LobbyMapPreviewJob> waiting;		///< the newest request's job (it starts when task ends)

	bool anotherMapsPictureShown() const
	{
		return map.has_value() && pictureOf.has_value() && !(pictureOf.value() == map.value());
	}
};
static LobbyMapPreviewLoader lobbyMapPreviewLoader;

static void lobbyMapPreviewTaskEnded(const LobbyMapPreviewJob &job, const LobbyMapPreviewResult &result);

static void startLobbyMapPreviewTask(LobbyMapPreviewJob &&jobToRun)
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	ASSERT(loader.task == nullptr, "A map preview task is already running");
	auto job = std::make_shared<const LobbyMapPreviewJob>(std::move(jobToRun));
	auto result = std::make_shared<LobbyMapPreviewResult>();
	auto stop = std::make_shared<std::atomic<bool>>(false);
	loader.taskStop = stop;
	loader.task = wz::deferToBackground([job, result, stop]() {
		try
		{
			*result = makeLobbyMapPreview(*job, *stop);
		}
		catch (const std::exception &e)
		{
			debug(LOG_ERROR, "Loading the map preview for \"%s\" failed: %s", job->levelName.c_str(), e.what());
			*result = LobbyMapPreviewResult();
		}
		catch (...)
		{
			debug(LOG_ERROR, "Loading the map preview for \"%s\" failed", job->levelName.c_str());
			*result = LobbyMapPreviewResult();
		}
		wzAsyncExecOnMainThread([job, result]() {
			lobbyMapPreviewTaskEnded(*job, *result);
		});
	});
	if (wz::backgroundWorkerCount() == 0)
	{
		loader.task->wait(); // without workers, a task only runs when it's waited for
	}
}

static void lobbyMapPreviewTaskEnded(const LobbyMapPreviewJob &job, const LobbyMapPreviewResult &result)
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	loader.task.reset();
	loader.taskStop.reset();
	if (!result.stopped && job.epoch == loader.epoch && loader.map.has_value() && job.map == loader.map.value())
	{
		if (showLobbyMapPreview(job, result))
		{
			loader.pictureOf = job.map;
		}
		else
		{
			loader.pictureOf.reset();
		}
	}
	if (loader.waiting.has_value())
	{
		LobbyMapPreviewJob next = std::move(loader.waiting.value());
		loader.waiting.reset();
		startLobbyMapPreviewTask(std::move(next));
	}
}

static void forgetLobbyPreviewMap()
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	loader.map.reset();
	loader.waiting.reset();
	if (loader.taskStop)
	{
		loader.taskStop->store(true);
	}
}

/// Takes another map's picture down once the chosen map has been loading for LOBBY_PREVIEW_OLD_PICTURE_MS
static void dropOldLobbyMapPicture()
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	if (!loader.anotherMapsPictureShown())
	{
		loader.oldPictureCheckQueued = false;
		return;
	}
	if (wzGetTicks() - loader.mapChosenAt < LOBBY_PREVIEW_OLD_PICTURE_MS || (loader.task && loader.task->done()))
	{
		// look again next frame (a finished task's picture is on its way)
		wzAsyncExecOnMainThread([]() {
			dropOldLobbyMapPicture();
		});
		return;
	}
	loader.oldPictureCheckQueued = false;
	clearLobbyMapPreviewPicture();
	loader.pictureOf.reset();
}

static void queueOldLobbyMapPictureCheck()
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	if (loader.oldPictureCheckQueued || !loader.anotherMapsPictureShown())
	{
		return;
	}
	loader.oldPictureCheckQueued = true;
	wzAsyncExecOnMainThread([]() {
		dropOldLobbyMapPicture();
	});
}

/// Starts loading the preview that was requested during the last frame
static void beginLobbyMapPreview()
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	loader.beginQueued = false;
	if (!loader.requested)
	{
		return; // cancelled
	}
	loader.requested = false;

	std::optional<LobbyMapPreviewJob> job = prepareLobbyMapPreview(game.map, game.hash);
	if (!job.has_value())
	{
		forgetLobbyPreviewMap();
		loader.pictureOf.reset();
		return;
	}
	if (loader.map.has_value() && loader.map->sameMap(job->map))
	{
		job->map.mapSeed = loader.map->mapSeed;
	}
	else
	{
		const bool pictureAlreadyOutdated = loader.anotherMapsPictureShown();
		forgetLobbyPreviewMap();
		job->map.mapSeed = rand();
		loader.map = job->map;
		if (!pictureAlreadyOutdated)
		{
			loader.mapChosenAt = wzGetTicks();
		}
	}
	queueOldLobbyMapPictureCheck();
	job->epoch = loader.epoch;
	if (loader.task)
	{
		loader.waiting = std::move(job);
	}
	else
	{
		startLobbyMapPreviewTask(std::move(job.value()));
	}
}

void multiLobbyRequestMapPreview()
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	loader.requested = true;
	if (!loader.beginQueued)
	{
		// The lobby may request the preview before it has finished changing the players, so the load starts next frame
		loader.beginQueued = true;
		wzAsyncExecOnMainThread([]() {
			beginLobbyMapPreview();
		});
	}
}

void multiLobbyCancelMapPreview()
{
	LobbyMapPreviewLoader &loader = lobbyMapPreviewLoader;
	loader.requested = false;
	++loader.epoch;
	loader.waiting.reset();
	if (loader.taskStop)
	{
		loader.taskStop->store(true);
	}
	// loader.map is kept, so the same seed is used when the lobby asks again
}

// ////////////////////////////////////////////////////////////////////////////
// helper func

void refreshMultiplayerOptionsTitleUIIfActive()
{
	auto psCurr = std::dynamic_pointer_cast<WzMultiplayerOptionsTitleUI>(wzTitleUICurrent);
	if (psCurr)
	{
		psCurr->updateGameOptions();
	}
}

int matchAIbyName(const char *name)
{
	int i = 0;

	if (name[0] == '\0')
	{
		return AI_CLOSED;
	}
	for (auto it = aidata.cbegin(); it < aidata.cend(); ++it, i++)
	{
		if (strncasecmp(name, (*it).name, MAX_LEN_AI_NAME) == 0)
		{
			return i;
		}
	}
	return AI_NOT_FOUND;
}

static void translateAI(AIDATA &ai)
{
	sstrcpy(ai.name, _(ai.nameSource.c_str()));
	for (int i = 0; i < ARRAY_SIZE(ai.difficultyTips); i++)
	{
		// note that the empty string "" must never be translated
		sstrcpy(ai.difficultyTips[i], ai.difficultyTipSources[i].empty() ? "" : _(ai.difficultyTipSources[i].c_str()));
	}
	sstrcpy(ai.tip, _(ai.tipSource.c_str()));

	int total = ai.wins + ai.losses + ai.draws;
	if (total)
	{
		float win_percentage = static_cast<float>(ai.wins) / total * 100;
		float loss_percentage = static_cast<float>(ai.losses) / total * 100;
		float draw_percentage = static_cast<float>(ai.draws) / total * 100;
		sstrcat(ai.tip, "\n");
		char statistics[127];
		ssprintf(statistics, _("AI tournament: %3.1f%% wins, %3.1f%% losses, %3.1f%% draws"), win_percentage, loss_percentage, draw_percentage);
		sstrcat(ai.tip, statistics);
	}
}

void readAIs()
{
	char basepath[PATH_MAX];
	const char *sSearchPath = "multiplay/skirmish/";

	aidata.clear();

	sstrcpy(basepath, sSearchPath);
	WZ_PHYSFS_enumerateFiles(basepath, [&](const char *file) -> bool {
		char path[PATH_MAX];
		// See if this filename contains the extension we're looking for
		if (!strstr(file, ".json"))
		{
			return true; // continue;
		}
		sstrcpy(path, basepath);
		sstrcat(path, file);
		WzConfig aiconf(path, WzConfig::ReadOnly);
		AIDATA ai;
		aiconf.beginGroup("AI");

		ai.nameSource = aiconf.contains("name") ? aiconf.value("name", "").toWzString().toUtf8() : N_("MISSING AI NAME");

		sstrcpy(ai.js, aiconf.value("js", "").toWzString().toUtf8().c_str());

		const char *difficultyKeys[] = { "supereasy_dummy_tip", "easy_tip", "medium_tip", "hard_tip", "insane_tip" };
		for (int i = 0; i < ARRAY_SIZE(difficultyKeys); i++)
		{
			if (aiconf.contains(difficultyKeys[i]))
			{
				ai.difficultyTipSources[i] = aiconf.value(difficultyKeys[i], "").toWzString().toUtf8();
			}
		}

		ai.tipSource = aiconf.contains("tip") ? aiconf.value("tip", "").toWzString().toUtf8() : N_("MISSING AI DESCRIPTION");

		ai.wins = aiconf.value("wins", 0).toInt();
		ai.losses = aiconf.value("losses", 0).toInt();
		ai.draws = aiconf.value("draws", 0).toInt();

		translateAI(ai);

		if (strcmp(ai.js, defaultSkirmishAI.c_str()) == 0)
		{
			aidata.insert(aidata.begin(), ai);
		}
		else
		{
			aidata.push_back(ai);
		}
		aiconf.endGroup();
		return true; // continue
	});
}

void retranslateAIs()
{
	for (AIDATA &ai : aidata)
	{
		translateAI(ai);
	}
}

//sets sWRFILE form game.map
static void decideWRF()
{
	// try and load it from the maps directory first,
	sstrcpy(aLevelName, MultiCustomMapsPath);
	sstrcat(aLevelName, game.map);
	sstrcat(aLevelName, ".wrf");
	debug(LOG_WZ, "decideWRF: %s", aLevelName);
	//if the file exists in the downloaded maps dir then use that one instead.
	// FIXME: Try to incorporate this into physfs setup somehow for sane paths
	if (!PHYSFS_exists(aLevelName))
	{
		sstrcpy(aLevelName, game.map);		// doesn't exist, must be a predefined one.
	}
}

void to_json(nlohmann::json& j, const JoinConnectionDescription::JoinConnectionType& v)
{
	j = JoinConnectionDescription::connectiontype_to_string(v);
}

void from_json(const nlohmann::json& j, JoinConnectionDescription::JoinConnectionType& v)
{
	auto str = j.get<std::string>();
	auto result = JoinConnectionDescription::connectiontype_from_string(str);
	if (result.has_value())
	{
		v = result.value();
	}
	else
	{
		throw nlohmann::json::type_error::create(302, "JoinConnectionType value is unknown: \"" + str + "\"", &j);
	}
}

void to_json(nlohmann::json& j, const JoinConnectionDescription& v)
{
	j = nlohmann::json::object();
	j["h"] = v.host;
	j["p"] = v.port;
	j["t"] = v.type;
}

void from_json(const nlohmann::json& j, JoinConnectionDescription& v)
{
	v.host = j.at("h").get<std::string>();
	v.port = j.at("p").get<int32_t>();
	v.type = j.at("t").get<JoinConnectionDescription::JoinConnectionType>();
}

// ////////////////////////////////////////////////////////////////////////////
// Game Options Screen.

// ////////////////////////////////////////////////////////////////////////////

struct LimitIcon
{
	char const *stat;
	char const *desc;
	int         icon;
};

static std::array<LimitIcon, 6> limitIcons = {
	LimitIcon{"A0LightFactory",  N_("Tanks disabled!!"),  IMAGE_NO_TANK},
	LimitIcon{"A0CyborgFactory", N_("Cyborgs disabled."), IMAGE_NO_CYBORG},
	LimitIcon{"A0VTolFactory1",  N_("VTOLs disabled."),   IMAGE_NO_VTOL},
	LimitIcon{"A0Sat-linkCentre", N_("Satellite Uplink disabled."), IMAGE_NO_UPLINK},
	LimitIcon{"A0LasSatCommand",  N_("Laser Satellite disabled."),  IMAGE_NO_LASSAT},
	LimitIcon{nullptr,  N_("Structure Limits Enforced."),  IMAGE_DARK_LOCKED}
};

void updateStructureDisabledFlags()
{
	// The host works out the flags.
	if (ingame.side != InGameSide::HOST_OR_SINGLEPLAYER)
	{
		return;
	}

	unsigned flags = ingame.flags & MPFLAGS_FORCELIMITS;

	static_assert(MPFLAGS_FORCELIMITS == (1 << (static_cast<unsigned>(limitIcons.size()) - 1)), "");
	for (unsigned i = 0; i < static_cast<unsigned>(limitIcons.size()) - 1; ++i)	// skip last item, MPFLAGS_FORCELIMITS
	{
		int stat = getStructStatFromName(limitIcons[i].stat);
		bool disabled = stat >= 0 && asStructureStats[stat].upgrade[0].limit == 0;
		flags |= disabled << i;
	}

	ingame.flags = flags;
}

WzString formatGameName(WzString name)
{
	WzString withoutTechlevel = WzString::fromUtf8(mapNameWithoutTechlevel(name.toUtf8().c_str()));
	return withoutTechlevel + " (T" + WzString::number(game.techLevel) + " " + WzString::number(game.maxPlayers) + "P)";
}

static bool canChangeMapOrRandomize()
{
	ASSERT_HOST_ONLY(return false);

	if (!ingame.localJoiningInProgress)  // Only if game hasn't actually started yet.
	{
		debug(LOG_INFO, "Cannot randomize match options after game has started");
		return false;
	}

	uint8_t numHumans = NET_numHumanPlayers();
	bool allowed = (static_cast<float>(getLobbyChangeVoteTotal()) / static_cast<float>(numHumans)) > 0.5f;

	resetLobbyChangeVoteData(); //So the host can only do one change every vote session

	if (numHumans == 1)
	{
		return true;
	}

	if (!allowed)
	{
		startLobbyChangeVote();
		displayRoomSystemMessage(_("Not enough votes to randomize or change the map."));
	}

	return allowed;
}

void multiLobbyHandleHostOptionsChanges(const std::array<bool, MAX_CONNECTED_PLAYERS>& priorHostChatPermissions)
{
	refreshLobbyScreen();
}

bool isHostOrAdmin()
{
	return NetPlay.isHost || NetPlay.players[selectedPlayer].isAdmin;
}

bool isPlayerHostOrAdmin(uint32_t playerIdx)
{
	ASSERT_OR_RETURN(false, playerIdx < MAX_CONNECTED_PLAYERS, "Invalid player idx: %" PRIu32, playerIdx);
	return (playerIdx == NetPlay.hostPlayer) || NetPlay.players[playerIdx].isAdmin;
}

static bool shouldInformOfAdminAction(uint32_t targetPlayerIdx, uint32_t responsibleIdx)
{
	ASSERT_OR_RETURN(false, targetPlayerIdx < MAX_CONNECTED_PLAYERS, "Invalid targetPlayerIdx: %" PRIu32, targetPlayerIdx);
	ASSERT_OR_RETURN(false, responsibleIdx < MAX_CONNECTED_PLAYERS, "Invalid responsibleIdx: %" PRIu32, responsibleIdx);

	if (responsibleIdx == targetPlayerIdx)
	{
		return false; // do not inform about self-action
	}
	if (!isPlayerHostOrAdmin(responsibleIdx))
	{
		return false;
	}
	if (!NetPlay.players[targetPlayerIdx].allocated)
	{
		return false; // do not inform if target isn't a human player
	}

	return true;
}


// ////////////////////////////////////////////////////////////////////////////
// Colour functions

static int getPlayerTeam(int i)
{
	return alliancesSetTeamsBeforeGame(game.alliance) ? NetPlay.players[i].team : i;
}

/**
 * Checks if all players are on the same team. If so, return that team; if not, return -1;
 * if there are no players, return team MAX_PLAYERS.
 */
int allPlayersOnSameTeam(int except)
{
	int minTeam = MAX_PLAYERS, maxTeam = 0;
	for (unsigned i = 0; i < game.maxPlayers; ++i)
	{
		if (i != except && (!NetPlay.players[i].isSpectator) && (NetPlay.players[i].allocated || NetPlay.players[i].ai >= 0))
		{
			int team = getPlayerTeam(i);
			minTeam = std::min(minTeam, team);
			maxTeam = std::max(maxTeam, team);
		}
	}
	if (minTeam == MAX_PLAYERS || minTeam == maxTeam)
	{
		return minTeam;  // Players all on same team.
	}
	return -1;  // Players not all on same team.
}

static void changeAI(uint32_t player, int8_t ai)
{
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "Invalid player: %" PRIu32, player);

	bool previousPlayersShouldCheckReadyValue = multiplayPlayersShouldCheckReady();

	NetPlay.players[player].ai = ai;

	if (ingame.localJoiningInProgress)  // Only if game hasn't actually started yet.
	{
		handlePossiblePlayersShouldCheckReadyChange(previousPlayersShouldCheckReadyValue);
	}
}

void multiLobbyHostSetSlotEmpty(uint32_t player, int8_t ai, bool isSpectatorSlot)
{
	ASSERT_HOST_ONLY(return);
	ASSERT_OR_RETURN(, ai == AI_OPEN || ai == AI_CLOSED, "Not an empty slot type: %d", static_cast<int>(ai));
	changeAI(player, ai);
	NetPlay.players[player].isSpectator = isSpectatorSlot;

	// common code
	NetPlay.players[player].difficulty = AIDifficulty::DISABLED; // disable AI for this slot
	NETBroadcastPlayerInfo(player);
	if (applyDesiredUnitLimitSetting())
	{
		sendOptions();
	}
	resetReadyStatus(false, isBlindSimpleLobby(game.blindMode));
}

void multiLobbyHostSetSlotAI(uint32_t player, int8_t ai)
{
	ASSERT_HOST_ONLY(return);
	NetPlay.players[player].isSpectator = false;
	changeAI(player, ai);
	setPlayerName(player, getAIName(player));
	// Difficulty is preserved when switching open AI slots.
	if (NetPlay.players[player].difficulty == AIDifficulty::DISABLED)
	{
		NetPlay.players[player].difficulty = AIDifficulty::DEFAULT;
	}
	NETBroadcastPlayerInfo(player);
	if (applyDesiredUnitLimitSetting())
	{
		sendOptions();
	}
	resetReadyStatus(false);
}

void multiLobbyHostCopyAIToOthers(uint32_t player)
{
	ASSERT_HOST_ONLY(return);
	ASSERT_OR_RETURN(, player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
	bool previousPlayersShouldCheckReadyValue = multiplayPlayersShouldCheckReady();
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		// Don't change open/closed slots or humans or spectator-only slots
		if (NetPlay.players[i].ai >= 0 && i != player && !isHumanPlayer(i) && !isSpectatorOnlySlot(i))
		{
			NetPlay.players[i].ai = NetPlay.players[player].ai;
			NetPlay.players[i].isSpectator = NetPlay.players[player].isSpectator;
			NetPlay.players[i].difficulty = NetPlay.players[player].difficulty;
			setPlayerName(i, getAIName(player));
			NETBroadcastPlayerInfo(i);
		}
	}
	if (ingame.localJoiningInProgress)  // Only if game hasn't actually started yet.
	{
		handlePossiblePlayersShouldCheckReadyChange(previousPlayersShouldCheckReadyValue);
	}
}

void multiLobbyHostSetDifficulty(uint32_t player, AIDifficulty difficulty)
{
	ASSERT_HOST_ONLY(return);
	NetPlay.players[player].difficulty = difficulty;
	NETBroadcastPlayerInfo(player);
	resetReadyStatus(false, isBlindSimpleLobby(game.blindMode));
}

void WzMultiplayerOptionsTitleUI::updatePlayers()
{
	refreshLobbyScreen();
}

void WzMultiplayerOptionsTitleUI::updateGameOptions()
{
	refreshLobbyScreen();
}

// MARK: - Applying the match options

// These don't check the locks: callers go through multilobbyactions.h.

void multiLobbyApplyScavengers(int value)
{
	if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		game.scavengers = value;
		resetReadyStatus(false);
		if (NetPlay.isHost)
		{
			sendOptions();
		}
	}
}

void multiLobbyApplyAlliances(int value)
{
	if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		game.alliance = value;

		resetReadyStatus(false);
		netPlayersUpdated = true;

		if (NetPlay.isHost)
		{
			sendOptions();

			NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
		}
	}
}

void multiLobbyApplyPower(int value)
{
	if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		game.power = value;
		resetReadyStatus(false);

		if (NetPlay.isHost)
		{
			sendOptions();

			NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
		}
	}
}

void multiLobbyApplyUnitLimit(int value)
{
	if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		setDesiredUnitLimitSetting(clampUnitLimitSetting(static_cast<uint32_t>(std::max(value, 0))));
		war_setMPUnitLimitSetting(getDesiredUnitLimitSetting());
		resetReadyStatus(false);

		if (NetPlay.isHost)
		{
			sendOptions();
		}
	}
}

void multiLobbyApplyBases(int value)
{
	if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		game.base = value;

		resetReadyStatus(false);

		if (NetPlay.isHost)
		{
			sendOptions();

			NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
		}
	}
}

void multiLobbyApplyTechLevel(int value)
{
	if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
	{
		game.techLevel = value;

		resetReadyStatus(false);

		if (NetPlay.isHost)
		{
			sendOptions();

			NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
		}
	}
}

// MARK: - Stepping away

// On the host: sets a player's status, and tells everyone
static void setPresence(uint32_t player, LOBBY_PRESENCE status, uint32_t backInSeconds)
{
	NetPlay.players[player].presence = status;
	NetPlay.players[player].presenceBackAt = (status != LOBBY_PRESENCE::HERE && backInSeconds > 0) ? wzGetTicks() + backInSeconds * 1000 : 0;
	NETBroadcastPlayerInfo(player);
	netPlayersUpdated = true;
}

MultiLobbyPresence multiLobbyPresence(uint32_t player)
{
	if (player >= MAX_CONNECTED_PLAYERS || !NetPlay.players[player].allocated)
	{
		return MultiLobbyPresence();
	}
	MultiLobbyPresence presence;
	presence.status = NetPlay.players[player].presence;
	presence.backAt = NetPlay.players[player].presenceBackAt;
	return presence;
}

bool multiLobbySetPresence(LOBBY_PRESENCE status, uint32_t backInSeconds)
{
	if (!lobbyActionAllowed(LobbyRules::canSetPresence(currentLobbyRulesState()), "status change", selectedPlayer))
	{
		return false;
	}
	backInSeconds = std::min(backInSeconds, LOBBY_PRESENCE_MAX_BACK_IN);
	if (NetPlay.isHost)
	{
		setPresence(selectedPlayer, status, backInSeconds);
		return true;
	}
	auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_LOBBY_STATUS_REQUEST);
	uint32_t player = selectedPlayer;
	uint8_t statusValue = static_cast<uint8_t>(status);
	NETuint32_t(w, player);
	NETuint8_t(w, statusValue);
	NETuint32_t(w, backInSeconds);
	NETend(w);
	return true;
}

bool recvLobbyPresenceRequest(NETQUEUE queue)
{
	auto r = NETbeginDecode(queue, NET_LOBBY_STATUS_REQUEST);
	uint32_t player = 0;
	uint8_t status = 0;
	uint32_t seconds = 0;
	NETuint32_t(r, player);
	NETuint8_t(r, status);
	NETuint32_t(r, seconds);
	if (!NETend(r))
	{
		return false;
	}
	if (!NetPlay.isHost)
	{
		debug(LOG_INFO, "Ignoring NET_LOBBY_STATUS_REQUEST from %" PRIu8 ": we aren't the host", queue.index);
		return false;
	}
	if (player >= MAX_CONNECTED_PLAYERS || status > static_cast<uint8_t>(LOBBY_PRESENCE::AWAY) || seconds > LOBBY_PRESENCE_MAX_BACK_IN)
	{
		debug(LOG_INFO, "Bad NET_LOBBY_STATUS_REQUEST from %" PRIu8 " (player: %" PRIu32 ", status: %" PRIu8 ")", queue.index, player, status);
		return false;
	}
	// Only the player's own computer may ask
	LobbyRules::State state = currentLobbyRulesState();
	state.self = player;
	if (player != queue.index || !LobbyRules::canSetPresence(state))
	{
		debug(LOG_INFO, "Ignoring NET_LOBBY_STATUS_REQUEST from %" PRIu8 " for player %" PRIu32, queue.index, player);
		return false;
	}
	if (!lobbyPresenceRequestAllowed(player))
	{
		debug(LOG_NET, "Too many NET_LOBBY_STATUS_REQUEST from %" PRIu32, player);
		return false;
	}
	setPresence(player, static_cast<LOBBY_PRESENCE>(status), seconds);
	return true;
}

// MARK: - The lobby's actions

bool multiLobbyChooseTeam(uint32_t player, uint32_t team)
{
	if (!lobbyActionAllowed(LobbyRules::canChooseTeam(currentLobbyRulesState(), player, team), "team change", player))
	{
		return false;
	}
	resetReadyStatus(false, isBlindSimpleLobby(game.blindMode));		// will reset only locally if not a host
	return lobbyRequestTeam(player, team);
}

bool multiLobbyChooseColour(uint32_t player, uint32_t colour)
{
	if (!lobbyActionAllowed(lobbyColourRule(currentLobbyRulesState(), player, colour), "colour change", player))
	{
		return false;
	}
	resetReadyStatus(false, true);		// will reset only locally if not a host
	return lobbyRequestColour(player, colour);
}

bool multiLobbyChooseFaction(uint32_t player, FactionID faction)
{
	ASSERT_OR_RETURN(false, static_cast<unsigned>(faction) < NUM_FACTIONS, "Invalid faction: %u", static_cast<unsigned>(faction));
	if (!lobbyActionAllowed(LobbyRules::canChangeFaction(currentLobbyRulesState(), player), "faction change", player))
	{
		return false;
	}
	resetReadyStatus(false, true);
	return lobbyRequestFaction(player, static_cast<uint8_t>(faction));
}

bool multiLobbyKickPlayer(uint32_t player, bool ban)
{
	if (!lobbyKickPlayer(player, ban))
	{
		return false;
	}
	if (!NetPlay.isHost)
	{
		return true; // (an admin asked the host, who tells the room)
	}
	auto notice = (ban) ? WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::HostBannedPlayer
		: WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::HostKickedPlayer;
	sendHostNotice(notice, 0, player);
	resetReadyStatus(true);		//reset and send notification to all clients
	return true;
}

bool multiLobbyMoveToSpectators(uint32_t player)
{
	if (!NetPlay.isHost)
	{
		// Send net message to host asking to be a spectator, as host is responsible for these changes
		return lobbyRequestSpectatorMove(player, true);
	}

	std::string playerName = getPlayerName(player, true);
	auto newSpectatorIdx = lobbyHostMovePlayerToSpectators(player);
	if (!newSpectatorIdx.has_value())
	{
		std::string msg = astringf(_("Failed to move %s to Spectators"), playerName.c_str());
		displayRoomSystemMessage(msg.c_str());
		return false;
	}
	sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::HostMovedPlayerToSpectators, 0, newSpectatorIdx);
	resetReadyStatus(true);		//reset and send notification to all clients
	return true;
}

bool multiLobbyMoveToPlayers(uint32_t player)
{
	// The host asks the spectator if they are okay with the move. A spectator asks the host, who makes the change
	return lobbyRequestSpectatorMove(player, false);
}

bool multiLobbySwapSpectatorIntoSlot(uint32_t spectator, uint32_t target)
{
	optional<uint32_t> newPlayerIdx = target;
	auto result = lobbyHostSwapSpectatorIntoSlot(spectator, newPlayerIdx);
	if (result.has_value())
	{
		resetReadyStatus(true, isBlindSimpleLobby(game.blindMode));		//reset and send notification to all clients
	}
	if (result == SpectatorToPlayerMoveResult::SUCCESS)
	{
		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::SpectatorMovedToPlayers, 0, newPlayerIdx);
		return true;
	}
	return false;
}

bool multiLobbySetSlotEmpty(uint32_t player, LobbyEmptySlot kind)
{
	if (NetPlay.players[player].allocated)
	{
		debug(LOG_INFO, "Player joined slot %d while chooser was open", player);
		return false;
	}
	bool result = lobbySetSlotEmpty(player, kind);
	ActivityManager::instance().updateMultiplayGameData(game, ingame, NETGameIsLocked());
	return result;
}

bool multiLobbySetSlotAI(uint32_t player, int8_t ai)
{
	if (NetPlay.players[player].allocated)
	{
		debug(LOG_INFO, "Player joined slot %d while chooser was open", player);
		return false;
	}
	bool result = lobbySetSlotAI(player, ai);
	ActivityManager::instance().updateMultiplayGameData(game, ingame, NETGameIsLocked());
	return result;
}

bool multiLobbyToggleReady(uint32_t player, const std::function<void ()> &beforeRequest)
{
	if (!LobbyRules::canToggleReady(currentLobbyRulesState(), player)) // Your own box (spectators can never take back Ready)
	{
		return false;
	}

	bool sent = false;
	const bool ready = !NetPlay.players[player].ready;
	if (lobbyActionAllowed(LobbyRules::canSetReady(currentLobbyRulesState(), player, ready), "ready change", player))
	{
		if (beforeRequest)
		{
			beforeRequest();
		}
		sent = lobbyRequestReady(player, ready);
	}

	// if hosting try to start the game if everyone is ready
	if (NetPlay.isHost && multiplayPlayersReady())
	{
		startMultiplayerGame();
		// reset flag in case people dropped/quit on join screen
		NETsetPlayerConnectionStatus(CONNECTIONSTATUS_NORMAL, NET_ALL_PLAYERS);
	}
	return sent;
}

void WzMultiplayerOptionsTitleUI::openMapChooser()
{
	std::weak_ptr<WzMultiplayerOptionsTitleUI> weakSelf = std::static_pointer_cast<WzMultiplayerOptionsTitleUI>(shared_from_this());
	MapBrowserRequest request;
	request.context = WzString::fromUtf8(NetPlay.bComms ? _("Multiplayer") : _("Skirmish"));
	request.currentMap = game.map;
	request.onSelect = [weakSelf](LEVEL_DATASET *level) {
		auto self = weakSelf.lock();
		if (!self || !self->applySelectedMap(level))
		{
			return false;
		}
		self->updatePlayers();
		return true;
	};
	mapBrowserOpen(request, psWScreen);
}

// defined later in this file
static void updateMapSettings(LEVEL_DATASET *mapData);
static bool loadMapChallengeAndPlayerSettings(bool forceLoadPlayers = false);
static void resetPlayerPositions();
static unsigned int repositionHumanSlots();
static bool changePosition(UBYTE player, UBYTE position, uint32_t responsibleIdx);

bool WzMultiplayerOptionsTitleUI::applySelectedMap(LEVEL_DATASET *mapData)
{
	ASSERT_OR_RETURN(false, mapData != nullptr, "Null mapData");

	if (NetPlay.bComms && NetPlay.isHost)
	{
		uint8_t numHumans = NET_numHumanPlayers();
		if (numHumans > mapData->players)
		{
			displayRoomSystemMessage(_("Cannot change to a map with too few slots for all players."));
			return false;
		}
		if (mapData->players < game.maxPlayers)
		{
			displayRoomSystemMessage(_("Cannot change to a map with fewer slots."));
			return false;
		}
		if (!canChangeMapOrRandomize())
		{
			return false;
		}
	}

	uint8_t oldMaxPlayers = game.maxPlayers;
	updateMapSettings(mapData);

	multiLobbyRequestMapPreview();
	loadMapChallengeAndPlayerSettings();
	debug(LOG_INFO, "Switching map: %s (builtin: %d)", (!mapData->pName.empty()) ? mapData->pName.c_str() : "n/a", (int)builtInMap);

	//Reset player slots if it's a smaller map.
	if (NetPlay.isHost && NetPlay.bComms && oldMaxPlayers > game.maxPlayers)
	{
		resetPlayerPositions();
		repositionHumanSlots();

		const std::vector<uint8_t>& humans = NET_getHumanPlayers();
		size_t playerInc = 0;

		for (uint8_t slotInc = 0; slotInc < game.maxPlayers && playerInc < humans.size(); ++slotInc)
		{
			changePosition(humans[playerInc], slotInc, realSelectedPlayer);
			++playerInc;
		}
	}

	updateGameOptions();

	if (NetPlay.isHost && NetPlay.bComms)
	{
		sendOptions();
		NETsetLobbyOptField(game.map, NET_LOBBY_OPT_FIELD::MAPNAME);
	}

	wz_command_interface_output_room_status_json(true);
	return true;
}

static void informIfAdminChangedOtherTeam(uint32_t targetPlayerIdx, uint32_t responsibleIdx)
{
	if (!shouldInformOfAdminAction(targetPlayerIdx, responsibleIdx))
	{
		return;
	}

	sendQuickChat(WzQuickChatMessage::INTERNAL_ADMIN_ACTION_NOTICE, realSelectedPlayer, WzQuickChatTargeting::targetAll(), WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::constructMessageData(WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context::Team, responsibleIdx, targetPlayerIdx));

	std::string senderPublicKeyB64 = getOutputPlayerIdentity(responsibleIdx).idText();
	debug(LOG_INFO, "Admin %s (%s) changed team of player ([%u] %s) to: %d", getPlayerName(responsibleIdx), senderPublicKeyB64.c_str(), NetPlay.players[targetPlayerIdx].position, getPlayerName(targetPlayerIdx), NetPlay.players[targetPlayerIdx].team);
}

void handlePossiblePlayersShouldCheckReadyChange(bool previousPlayersShouldCheckReadyValue)
{
	bool currentPlayersShouldCheckReadyValue = multiplayPlayersShouldCheckReady();
	if (previousPlayersShouldCheckReadyValue != currentPlayersShouldCheckReadyValue)
	{
		if (currentPlayersShouldCheckReadyValue)
		{
			debug(LOG_NET, "Starting to track not-ready time");

			// Player should now check ready
			// Update ingame.lastNotReadyTimes for all not-ready players to "now"
			auto now = std::chrono::steady_clock::now();
			for (size_t i = 0; i < NetPlay.players.size(); i++)
			{
				if (!isHumanPlayer(i)) { continue; }
				if (!NetPlay.players[i].ready)
				{
					ingame.lastNotReadyTimes[i] = now;
				}
			}

			if (NetPlay.isHost && bMultiPlayer && NetPlay.bComms)
			{
				auto autoNotReadyKickSeconds = war_getAutoNotReadyKickSeconds();
				sendQuickChat(WzQuickChatMessage::INTERNAL_LOCALIZED_LOBBY_NOTICE, realSelectedPlayer, WzQuickChatTargeting::targetAll(), WzQuickChatDataContexts::INTERNAL_LOCALIZED_LOBBY_NOTICE::constructMessageData(WzQuickChatDataContexts::INTERNAL_LOCALIZED_LOBBY_NOTICE::Context::PlayerShouldCheckReadyNotice, NetPlay.hostPlayer, (autoNotReadyKickSeconds > 0) ? static_cast<uint32_t>(autoNotReadyKickSeconds) : 0));
			}
		}
		else
		{
			debug(LOG_NET, "Stopping not-ready time tracking");
			bool shouldAccumulateNotReadyTime = isBlindSimpleLobby(game.blindMode);

			// Players are no longer required to check ready
			auto now = std::chrono::steady_clock::now();
			for (size_t i = 0; i < NetPlay.players.size(); i++)
			{
				if (!isHumanPlayer(i)) { continue; }
				if (shouldAccumulateNotReadyTime)
				{
					// Update ingame.secondsNotReady for all not-ready players
					if (!NetPlay.players[i].ready)
					{
						// accumulate time spent not ready while they _could_ check ready
						if (ingame.lastNotReadyTimes[i].has_value())
						{
							ingame.secondsNotReady[i] += std::chrono::duration_cast<std::chrono::seconds>(now - ingame.lastNotReadyTimes[i].value()).count();
						}
					}
				}
				else
				{
					// Reset the not-ready time for all players
					// (time will start accumulating again when multiplayPlayersShouldCheckReady becomes true)
					ingame.secondsNotReady[i] = 0;
				}
				// Reset ingame.lastNotReadyTimes to nullopt
				ingame.lastNotReadyTimes[i].reset();
			}
		}
		wz_command_interface_output_room_status_json(true);
	}
}

static bool changeTeam(UBYTE player, UBYTE team, uint32_t responsibleIdx)
{
	if (team >= MAX_CONNECTED_PLAYERS)
	{
		return false;
	}

	if (player >= MAX_CONNECTED_PLAYERS)
	{
		return false;
	}

	if (NetPlay.players[player].team == team)
	{
		NETBroadcastPlayerInfo(player); // we do this regardless, in case of sync issues // FUTURE TODO: Doublecheck if this is still needed?
		return false;  // Nothing to do.
	}

	bool previousPlayersShouldCheckReadyValue = multiplayPlayersShouldCheckReady();

	NetPlay.players[player].team = team;
	debug(LOG_WZ, "set %d as new team for player %d", team, player);
	NETBroadcastPlayerInfo(player);
	informIfAdminChangedOtherTeam(player, responsibleIdx);

	handlePossiblePlayersShouldCheckReadyChange(previousPlayersShouldCheckReadyValue);

	netPlayersUpdated = true;
	return true;
}

bool SendTeamRequest(UBYTE player, UBYTE chosenTeam)
{
	if (NetPlay.isHost)			// do or request the change.
	{
		changeTeam(player, chosenTeam, realSelectedPlayer);	// do the change, remember only the host can do this to avoid confusion.
	}
	else
	{
		auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_TEAMREQUEST);
		NETuint8_t(w, player);
		NETuint8_t(w, chosenTeam);
		NETend(w);

	}
	return true;
}

class LobbyRequestRateLimit
{
public:
	LobbyRequestRateLimit(size_t maxRequests, std::chrono::milliseconds period)
	: maxRequests(maxRequests)
	, period(period)
	{ }

	bool allow(uint32_t sender)
	{
		if (sender >= requestTimes.size())
		{
			return false;
		}
		const auto now = std::chrono::steady_clock::now();
		auto &times = requestTimes[sender];
		while (!times.empty() && now - times.front() >= period)
		{
			times.pop_front();
		}
		if (times.size() >= maxRequests)
		{
			return false;
		}
		times.push_back(now);
		return true;
	}

	void swap(uint32_t playerA, uint32_t playerB)
	{
		ASSERT_OR_RETURN(, playerA < requestTimes.size() && playerB < requestTimes.size(), "Invalid players: %" PRIu32 ", %" PRIu32, playerA, playerB);
		std::swap(requestTimes[playerA], requestTimes[playerB]);
	}

	void reset(uint32_t player)
	{
		ASSERT_OR_RETURN(, player < requestTimes.size(), "Invalid player: %" PRIu32, player);
		requestTimes[player].clear();
	}

private:
	size_t maxRequests;
	std::chrono::milliseconds period;
	std::array<std::deque<std::chrono::steady_clock::time_point>, MAX_CONNECTED_PLAYERS> requestTimes;
};

static LobbyRequestRateLimit teamRequestLimit(3, std::chrono::seconds(5));
static LobbyRequestRateLimit slotTypeRequestLimit(1, std::chrono::seconds(5));
static LobbyRequestRateLimit nameChangeRequestLimit(3, std::chrono::seconds(10));
static LobbyRequestRateLimit adminActionRequestLimit(10, std::chrono::seconds(5));
static LobbyRequestRateLimit presenceRequestLimit(5, std::chrono::seconds(10));

void lobbyRequestRateLimitsNotifyIndexSwap(uint32_t playerIndexA, uint32_t playerIndexB)
{
	teamRequestLimit.swap(playerIndexA, playerIndexB);
	slotTypeRequestLimit.swap(playerIndexA, playerIndexB);
	nameChangeRequestLimit.swap(playerIndexA, playerIndexB);
	adminActionRequestLimit.swap(playerIndexA, playerIndexB);
	presenceRequestLimit.swap(playerIndexA, playerIndexB);
}

void lobbyRequestRateLimitsReset(uint32_t playerIndex)
{
	teamRequestLimit.reset(playerIndex);
	slotTypeRequestLimit.reset(playerIndex);
	nameChangeRequestLimit.reset(playerIndex);
	adminActionRequestLimit.reset(playerIndex);
	presenceRequestLimit.reset(playerIndex);
}

// MARK: - Admins' requests

bool sendLobbyAdminActionRequest(LobbyAdminAction action, uint32_t target, int32_t value)
{
	ASSERT_OR_RETURN(false, NetPlay.bComms && !NetPlay.isHost, "Only a client asks the host");
	auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_ADMIN_ACTION_REQUEST);
	uint8_t actionValue = static_cast<uint8_t>(action);
	std::string name; // (a name, which none of these actions uses)
	NETuint8_t(w, actionValue);
	NETuint32_t(w, target);
	NETint32_t(w, value);
	NETstring(w, name, MAX_LEN_AI_NAME);
	NETend(w);
	return true;
}

static LobbyRules::Option adminActionOption(LobbyAdminAction action)
{
	switch (action)
	{
	case LobbyAdminAction::SetScavengers: return LobbyRules::Option::Scavengers;
	case LobbyAdminAction::SetAlliances: return LobbyRules::Option::Alliances;
	case LobbyAdminAction::SetPower: return LobbyRules::Option::Power;
	default: return LobbyRules::Option::Bases;
	}
}

static int currentOptionValue(LobbyAdminAction action)
{
	switch (action)
	{
	case LobbyAdminAction::SetScavengers: return game.scavengers;
	case LobbyAdminAction::SetAlliances: return game.alliance;
	case LobbyAdminAction::SetPower: return game.power;
	default: return game.base;
	}
}

static void refuseAdminRequest(uint32_t admin, WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::LobbyAdminRefusal why)
{
	sendHostNoticeToPlayer(admin, WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::AdminRequestRefused, static_cast<uint32_t>(why));
}

static void refuseAdminRequest(uint32_t admin, LobbyAdminAction action, const LobbyRules::Result &result)
{
	debug(LOG_INFO, "Refused admin action %u from player %" PRIu32 ": %s", static_cast<unsigned>(action), admin, LobbyRules::reasonName(result.reason));
	refuseAdminRequest(admin, (result.reason == LobbyRules::Reason::Locked) ? WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::LobbyAdminRefusal::Locked
		: WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::LobbyAdminRefusal::NotPossible);
}

static void tellRoomOfAdminAction(WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context ctx, uint32_t admin, uint32_t targetOrValue)
{
	sendQuickChat(WzQuickChatMessage::INTERNAL_ADMIN_ACTION_NOTICE, realSelectedPlayer, WzQuickChatTargeting::targetAll(), WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::constructMessageData(ctx, admin, targetOrValue));
}

/// Does what the admin asked, if the rules allow it from their slot
static void doAdminAction(uint32_t admin, LobbyAdminAction action, uint32_t target, int32_t value)
{
	using AdminNotice = WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context;
	const LobbyRules::State state = lobbyRulesStateForAdmin(admin);
	const std::string adminKey = getOutputPlayerIdentity(admin).idText();
	switch (action)
	{
	case LobbyAdminAction::SetScavengers:
	case LobbyAdminAction::SetAlliances:
	case LobbyAdminAction::SetPower:
	case LobbyAdminAction::SetBases:
		{
			const LobbyRules::Result result = LobbyRules::canSetOption(state, adminActionOption(action), value);
			if (!result)
			{
				refuseAdminRequest(admin, action, result);
				return;
			}
			if (value == currentOptionValue(action))
			{
				return; // (nothing to change)
			}
			AdminNotice notice = AdminNotice::Bases;
			switch (action)
			{
			case LobbyAdminAction::SetScavengers: multiLobbyApplyScavengers(value); notice = AdminNotice::Scavengers; break;
			case LobbyAdminAction::SetAlliances: multiLobbyApplyAlliances(value); notice = AdminNotice::Alliances; break;
			case LobbyAdminAction::SetPower: multiLobbyApplyPower(value); notice = AdminNotice::Power; break;
			default: multiLobbyApplyBases(value); break;
			}
			tellRoomOfAdminAction(notice, admin, static_cast<uint32_t>(value));
			debug(LOG_INFO, "Admin %s (%s) set match option %u to %d", getPlayerName(admin), adminKey.c_str(), static_cast<unsigned>(action), value);
			break;
		}
	case LobbyAdminAction::KickPlayer:
	case LobbyAdminAction::BanPlayer:
		{
			const LobbyRules::Result result = LobbyRules::canKick(state, target);
			if (!result)
			{
				refuseAdminRequest(admin, action, result);
				return;
			}
			const bool ban = action == LobbyAdminAction::BanPlayer;
			// (the room hears it before the player leaves, while their name is known)
			tellRoomOfAdminAction((ban) ? AdminNotice::Banned : AdminNotice::Kicked, admin, target);
			debug(LOG_INFO, "Admin %s (%s) %s player %" PRIu32 " (%s)", getPlayerName(admin), adminKey.c_str(), (ban) ? "banned" : "kicked", target, getPlayerName(target));
			kickPlayer(target, (ban) ? _("An admin has banned you from the game.") : _("An admin has kicked you from the game."), ERROR_KICKED, ban);
			resetReadyStatus(true);
			break;
		}
	}
	wz_command_interface_output_room_status_json(true);
}

bool recvLobbyAdminActionRequest(NETQUEUE queue)
{
	auto r = NETbeginDecode(queue, NET_ADMIN_ACTION_REQUEST);
	uint8_t actionValue = 0;
	uint32_t target = 0;
	int32_t value = 0;
	std::string name;
	NETuint8_t(r, actionValue);
	NETuint32_t(r, target);
	NETint32_t(r, value);
	NETstring(r, name, MAX_LEN_AI_NAME);
	if (!NETend(r) || actionValue > static_cast<uint8_t>(LOBBY_ADMIN_ACTION_LAST))
	{
		if (recordInvalidMessage(queue.index, NET_ADMIN_ACTION_REQUEST))
		{
			debug(LOG_INFO, "Bad NET_ADMIN_ACTION_REQUEST from %" PRIu8 " (action: %" PRIu8 ")", queue.index, actionValue);
		}
		return false;
	}
	if (!NetPlay.isHost)
	{
		debug(LOG_INFO, "Ignoring NET_ADMIN_ACTION_REQUEST from %" PRIu8 ": we aren't the host", queue.index);
		return false;
	}
	const uint32_t sender = queue.index;
	// Not an admin: ignored and logged, but not a reason to kick (they may have just lost admin rights)
	if (sender == NetPlay.hostPlayer || !lobbyCommandSenderHasAdminPrivs(sender))
	{
		debug(LOG_INFO, "Ignoring NET_ADMIN_ACTION_REQUEST from %" PRIu32 ", who isn't a verified admin", sender);
		return false;
	}
	// (after the admin check, so others can't use up an admin's requests)
	if (!adminActionRequestLimit.allow(sender))
	{
		debug(LOG_NET, "Too many NET_ADMIN_ACTION_REQUESTs from %" PRIu32, sender);
		refuseAdminRequest(sender, WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::LobbyAdminRefusal::TooManyRequests);
		return false;
	}
	doAdminAction(sender, static_cast<LobbyAdminAction>(actionValue), target, value);
	return true;
}

bool lobbyNameChangeRequestAllowed(uint32_t sender)
{
	return nameChangeRequestLimit.allow(sender);
}

bool lobbyPresenceRequestAllowed(uint32_t sender)
{
	return presenceRequestLimit.allow(sender);
}

bool recvTeamRequest(NETQUEUE queue)
{
	ASSERT_HOST_ONLY(return true);

	auto r = NETbeginDecode(queue, NET_TEAMREQUEST);

	UBYTE player, team;
	NETuint8_t(r, player);
	NETuint8_t(r, team);
	NETend(r);

	if (player >= MAX_PLAYERS || team >= MAX_PLAYERS)
	{
		debug(LOG_NET, "NET_TEAMREQUEST invalid, player %d team, %d", (int) player, (int) team);
		debug(LOG_ERROR, "Invalid NET_TEAMREQUEST from player %d: Tried to change player %d (team %d)",
		      queue.index, (int)player, (int)team);
		return false;
	}

	if (whosResponsible(player) != queue.index && !NetPlay.players[queue.index].isAdmin)
	{
		HandleBadParam("NET_TEAMREQUEST given incorrect params.", player, queue.index);
		return false;
	}

	if (locked.teams)
	{
		return false;
	}

	if (!alliancesSetTeamsBeforeGame(game.alliance))
	{
		return false;
	}

	if (NetPlay.players[player].team != team)
	{
		if (queue.index != NetPlay.hostPlayer && player == queue.index && !teamRequestLimit.allow(queue.index))
		{
			debug(LOG_NET, "Ignoring NET_TEAMREQUEST from %" PRIu8 ": too many requests", queue.index);
			return false;
		}
		resetReadyStatus(false);
	}
	debug(LOG_NET, "%s is now part of team: %d", getPlayerName(player), (int) team);
	return changeTeam(player, team, queue.index); // we do this regardless, in case of sync issues
}

bool sendReadyRequest(UBYTE player, bool bReady)
{
	if (NetPlay.isHost)			// do or request the change.
	{
		bool changedValue = changeReadyStatus(player, bReady);
		if (changedValue && wz_command_interface_enabled())
		{
			const auto& identity = getOutputPlayerIdentity(player);
			std::string playerPublicKeyB64 = identity.idText();
			std::string playerIdentityHash = identity.idHashString();
			std::string playerVerifiedStatus = (ingame.VerifiedIdentity[player]) ? "V" : "?";
			std::string playerName = getPlayerName(player);
			std::string playerNameB64 = base64Encode(std::vector<unsigned char>(playerName.begin(), playerName.end()));
			wz_command_interface_output("WZEVENT: readyStatus=%d: %" PRIu32 " %s %s %s %s %s %s\n", bReady ? 1 : 0, player, playerPublicKeyB64.c_str(), playerIdentityHash.c_str(), playerVerifiedStatus.c_str(), playerNameB64.c_str(), NetPlay.players[player].IPtextAddress, wz_command_interface_old_id(identity).c_str());

			wz_command_interface_output_room_status_json();
		}
		return changedValue;
	}
	else
	{
		auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_READY_REQUEST);
		NETuint8_t(w, player);
		NETbool(w, bReady);
		NETend(w);
	}
	return true;
}

bool recvReadyRequest(NETQUEUE queue)
{
	ASSERT_HOST_ONLY(return true);

	auto r = NETbeginDecode(queue, NET_READY_REQUEST);

	UBYTE player;
	bool bReady = false;
	NETuint8_t(r, player);
	NETbool(r, bReady);
	NETend(r);

	if (player >= MAX_CONNECTED_PLAYERS)
	{
		debug(LOG_ERROR, "Invalid NET_READY_REQUEST from player %d: player id = %d",
		      queue.index, (int)player);
		return false;
	}

	if (whosResponsible(player) != queue.index)
	{
		HandleBadParam("NET_READY_REQUEST given incorrect params.", player, queue.index);
		return false;
	}

	// do not allow players to select 'ready' if we are sending a map to them!
	// TODO: make a new icon to show this state?
	if (NetPlay.players[player].fileSendInProgress())
	{
		return false;
	}

	// Sanity-check: players should always have an identity to check "ready"
	const PLAYERSTATS& stats = getMultiStats(player);
	if (stats.identity.empty() && bReady && !NetPlay.players[player].isSpectator)
	{
		// log this!
		debug(LOG_INFO, "Player has empty identity: (player: %u, name: \"%s\", IP: %s)", (unsigned)player, getPlayerName(player), NetPlay.players[player].IPtextAddress);

		// kick the player
		HandleBadParam("NET_READY_REQUEST failed due to player empty identity.", player, queue.index);
		return false;
	}

	if (!NetPlay.players[player].isSpectator && !multiplayPlayersCanCheckReady())
	{
		// silently ignore players trying to check ready when they shouldn't - refresh player info with current state
		NETBroadcastPlayerInfo(player);
		return false;
	}

	bool changedValue = changeReadyStatus((UBYTE)player, bReady);
	if (changedValue && wz_command_interface_enabled())
	{
		const auto& identity = getOutputPlayerIdentity(player);
		std::string playerPublicKeyB64 = identity.idText();
		std::string playerIdentityHash = identity.idHashString();
		std::string playerVerifiedStatus = (ingame.VerifiedIdentity[player]) ? "V" : "?";
		std::string playerName = getPlayerName(player);
		std::string playerNameB64 = base64Encode(std::vector<unsigned char>(playerName.begin(), playerName.end()));
		wz_command_interface_output("WZEVENT: readyStatus=%d: %" PRIu32 " %s %s %s %s %s %s\n", bReady ? 1 : 0, player, playerPublicKeyB64.c_str(), playerIdentityHash.c_str(), playerVerifiedStatus.c_str(), playerNameB64.c_str(), NetPlay.players[player].IPtextAddress, wz_command_interface_old_id(identity).c_str());

		wz_command_interface_output_room_status_json();
	}
	return changedValue;
}

static bool changeReadyStatusImpl(UBYTE player, bool bReady, bool skipBroadcastUpdate)
{
	bool changedValue = NetPlay.players[player].ready != bReady;
	NetPlay.players[player].ready = bReady;
	if (changedValue)
	{
		if (bReady)
		{
			// (a player who's ready is back)
			NetPlay.players[player].presence = LOBBY_PRESENCE::HERE;
			NetPlay.players[player].presenceBackAt = 0;
			auto now = std::chrono::steady_clock::now();
			if (ingame.lastNotReadyTimes[player].has_value())
			{
				// accumulate time spent since the player last went "not ready"
				ingame.secondsNotReady[player] += std::chrono::duration_cast<std::chrono::seconds>(now - ingame.lastNotReadyTimes[player].value()).count();
				ingame.lastNotReadyTimes[player].reset();
			}
			ingame.lastReadyTimes[player] = now;
		}
		else
		{
			if (multiplayPlayersShouldCheckReady())
			{
				ingame.lastNotReadyTimes[player] = std::chrono::steady_clock::now();
			}
		}
	}
	if (!skipBroadcastUpdate)
	{
		NETBroadcastPlayerInfo(player);
	}
	netPlayersUpdated = true;
	// Player is fast! Clicked the "Ready" button before we had a chance to ping him/her
	// change PingTime to some value less than PING_LIMIT, so that multiplayPlayersReady
	// doesnt block
	ingame.PingTimes[player] = ingame.PingTimes[player] == PING_LIMIT ? 1 : ingame.PingTimes[player];
	return changedValue;
}

bool changeReadyStatus(UBYTE player, bool bReady)
{
	return changeReadyStatusImpl(player, bReady, false);
}

static void informIfAdminChangedOtherPosition(uint32_t targetPlayerIdx, uint32_t responsibleIdx)
{
	if (!shouldInformOfAdminAction(targetPlayerIdx, responsibleIdx))
	{
		return;
	}

	sendQuickChat(WzQuickChatMessage::INTERNAL_ADMIN_ACTION_NOTICE, realSelectedPlayer, WzQuickChatTargeting::targetAll(), WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::constructMessageData(WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context::Position, responsibleIdx, targetPlayerIdx));

	std::string senderPublicKeyB64 = getOutputPlayerIdentity(responsibleIdx).idText();
	debug(LOG_INFO, "Admin %s (%s) changed position of player (%s) to: %d", getPlayerName(responsibleIdx), senderPublicKeyB64.c_str(), getPlayerName(targetPlayerIdx), NetPlay.players[targetPlayerIdx].position);
}

static bool changePosition(UBYTE player, UBYTE position, uint32_t responsibleIdx)
{
	ASSERT_HOST_ONLY(return false);
	ASSERT_OR_RETURN(false, player < MAX_PLAYERS, "Invalid player idx: %" PRIu8, player);
	int i;

	if (NetPlay.players[player].position == position)
	{
		// nothing to do
		return false;
	}

	for (i = 0; i < MAX_PLAYERS; i++)
	{
		if (NetPlay.players[i].position == position)
		{
			if (!isHumanPlayer(i) || isPlayerHostOrAdmin(responsibleIdx))
			{
				debug(LOG_NET, "Swapping positions between players %d(%d) and %d(%d)",
					  player, NetPlay.players[player].position, i, NetPlay.players[i].position);
				std::swap(NetPlay.players[i].position, NetPlay.players[player].position);
				std::swap(NetPlay.players[i].team, NetPlay.players[player].team);
				if (NetPlay.players[player].ready && isHumanPlayer(player) && ingame.JoiningInProgress[player])
				{
					changeReadyStatusImpl(player, false, true);
				}
				if (NetPlay.players[i].ready && isHumanPlayer(i) && ingame.JoiningInProgress[i])
				{
					changeReadyStatusImpl(i, false, true);
				}
				NETBroadcastTwoPlayerInfo(player, i);
				informIfAdminChangedOtherPosition(player, responsibleIdx);
				netPlayersUpdated = true;
				return true;
			}
			else
			{
				debug(LOG_INFO, "Unable to swap positions between players %d(%d) and %d(%d) - lack of privileges",
					  player, NetPlay.players[player].position, i, NetPlay.players[i].position);
				return false;
			}
		}
	}
	debug(LOG_ERROR, "Failed to swap positions for player %d, position %d", (int)player, (int)position);
	if (player < game.maxPlayers && position < game.maxPlayers)
	{
		debug(LOG_NET, "corrupted positions: player (%u) new position (%u) old position (%d)", player, position, NetPlay.players[player].position);
		// Positions were corrupted. Attempt to fix.
		NetPlay.players[player].position = position;
		if (NetPlay.players[player].ready && isHumanPlayer(player) && ingame.JoiningInProgress[player])
		{
			changeReadyStatusImpl(player, false, true);
		}
		NETBroadcastPlayerInfo(player);
		informIfAdminChangedOtherPosition(player, responsibleIdx);
		netPlayersUpdated = true;
		return true;
	}
	return false;
}

static void informIfAdminChangedOtherColor(uint32_t targetPlayerIdx, uint32_t responsibleIdx)
{
	if (!shouldInformOfAdminAction(targetPlayerIdx, responsibleIdx))
	{
		return;
	}

	sendQuickChat(WzQuickChatMessage::INTERNAL_ADMIN_ACTION_NOTICE, realSelectedPlayer, WzQuickChatTargeting::targetAll(), WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::constructMessageData(WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context::Color, responsibleIdx, targetPlayerIdx));

	std::string senderPublicKeyB64 = getOutputPlayerIdentity(responsibleIdx).idText();
	debug(LOG_INFO, "Admin %s (%s) changed color of player ([%u] %s) to: [%d] %s", getPlayerName(responsibleIdx), senderPublicKeyB64.c_str(), NetPlay.players[targetPlayerIdx].position, getPlayerName(targetPlayerIdx), NetPlay.players[targetPlayerIdx].colour, getPlayerColourName(targetPlayerIdx));
}

bool changeColour(unsigned player, int col, uint32_t responsibleIdx)
{
	if (col < 0 || col >= MAX_PLAYERS_IN_GUI)
	{
		return false;
	}

	if (player >= MAX_PLAYERS)
	{
		return false;
	}

	if (getPlayerColour(player) == col)
	{
		return false;  // Nothing to do.
	}

	for (unsigned i = 0; i < MAX_PLAYERS; ++i)
	{
		if (getPlayerColour(i) == col)
		{
			if (!isPlayerHostOrAdmin(responsibleIdx) && NetPlay.players[i].allocated)
			{
				return false;  // May not swap.
			}

			debug(LOG_NET, "Swapping colours between players %d(%d) and %d(%d)",
			      player, getPlayerColour(player), i, getPlayerColour(i));
			setPlayerColour(i, getPlayerColour(player));
			setPlayerColour(player, col);
			NETBroadcastTwoPlayerInfo(player, i);
			informIfAdminChangedOtherColor(player, responsibleIdx);
			netPlayersUpdated = true;
			return true;
		}
	}
	debug(LOG_ERROR, "Failed to swap colours for player %d, colour %d", (int)player, (int)col);
	if (player < game.maxPlayers && col < MAX_PLAYERS)
	{
		// Colours were corrupted. Attempt to fix.
		debug(LOG_NET, "corrupted colours: player (%u) new colour (%u) old colour (%d)", player, col, NetPlay.players[player].colour);
		setPlayerColour(player, col);
		NETBroadcastPlayerInfo(player);
		informIfAdminChangedOtherColor(player, responsibleIdx);
		netPlayersUpdated = true;
		return true;
	}
	return false;
}

bool SendColourRequest(UBYTE player, UBYTE col)
{
	if (NetPlay.isHost)			// do or request the change
	{
		return changeColour(player, col, realSelectedPlayer);
	}
	else
	{
		// clients tell the host which color they want
		auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_COLOURREQUEST);
		NETuint8_t(w, player);
		NETuint8_t(w, col);
		NETend(w);
	}
	return true;
}

static void informIfAdminChangedOtherFaction(uint32_t targetPlayerIdx, uint32_t responsibleIdx)
{
	if (!shouldInformOfAdminAction(targetPlayerIdx, responsibleIdx))
	{
		return;
	}

	sendQuickChat(WzQuickChatMessage::INTERNAL_ADMIN_ACTION_NOTICE, realSelectedPlayer, WzQuickChatTargeting::targetAll(), WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::constructMessageData(WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context::Faction, responsibleIdx, targetPlayerIdx));

	std::string senderPublicKeyB64 = getOutputPlayerIdentity(responsibleIdx).idText();
	debug(LOG_INFO, "Admin %s (%s) changed faction of player ([%u] %s) to: %s", getPlayerName(responsibleIdx), senderPublicKeyB64.c_str(), NetPlay.players[targetPlayerIdx].position, getPlayerName(targetPlayerIdx), to_localized_string(static_cast<FactionID>(NetPlay.players[targetPlayerIdx].faction)));
}

bool changeFaction(unsigned player, FactionID faction, uint32_t responsibleIdx)
{
	if (player >= MAX_PLAYERS)
	{
		return false;
	}

	if (NetPlay.players[player].faction == faction)
	{
		return false;  // Nothing to do.
	}

	NetPlay.players[player].faction = static_cast<FactionID>(faction);
	NETBroadcastPlayerInfo(player);

	informIfAdminChangedOtherFaction(player, responsibleIdx);

	return true;
}

bool SendFactionRequest(UBYTE player, UBYTE faction)
{
	// TODO: needs to be rewritten from scratch
	ASSERT_OR_RETURN(false, faction <= static_cast<UBYTE>(MAX_FACTION_ID), "Invalid faction: %u", (unsigned int)faction);
	if (NetPlay.isHost)			// do or request the change
	{
		changeFaction(player, static_cast<FactionID>(faction), realSelectedPlayer);
		return true;
	}
	else
	{
		// clients tell the host which color they want
		auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_FACTIONREQUEST);
		NETuint8_t(w, player);
		NETuint8_t(w, faction);
		NETend(w);
	}
	return true;
}

bool SendPositionRequest(UBYTE player, UBYTE position)
{
	if (NetPlay.isHost)			// do or request the change
	{
		return changePosition(player, position, realSelectedPlayer);
	}
	else
	{
		debug(LOG_NET, "Requesting the host to change our position. From %d to %d", player, position);
		// clients tell the host which position they want
		auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_POSITIONREQUEST);
		NETuint8_t(w, player);
		NETuint8_t(w, position);
		NETend(w);
	}
	return true;
}

bool recvFactionRequest(NETQUEUE queue)
{
	ASSERT_HOST_ONLY(return true);

	auto r = NETbeginDecode(queue, NET_FACTIONREQUEST);

	UBYTE player, faction;
	NETuint8_t(r, player);
	NETuint8_t(r, faction);
	NETend(r);

	if (player >= MAX_PLAYERS)
	{
		debug(LOG_ERROR, "Invalid NET_FACTIONREQUEST from player %d: Tried to change player %d to faction %d",
		      queue.index, (int)player, (int)faction);
		return false;
	}

	if (whosResponsible(player) != queue.index && !NetPlay.players[queue.index].isAdmin)
	{
		HandleBadParam("NET_FACTIONREQUEST given incorrect params.", player, queue.index);
		return false;
	}

	auto newFactionId = uintToFactionID(faction);
	if (!newFactionId.has_value())
	{
		HandleBadParam("NET_FACTIONREQUEST given incorrect params.", player, queue.index);
		return false;
	}

	return changeFaction(player, newFactionId.value(), queue.index);
}

bool recvColourRequest(NETQUEUE queue)
{
	ASSERT_HOST_ONLY(return true);

	auto r = NETbeginDecode(queue, NET_COLOURREQUEST);

	UBYTE player, col;
	NETuint8_t(r, player);
	NETuint8_t(r, col);
	NETend(r);

	if (player >= MAX_PLAYERS)
	{
		debug(LOG_ERROR, "Invalid NET_COLOURREQUEST from player %d: Tried to change player %d to colour %d",
		      queue.index, (int)player, (int)col);
		return false;
	}

	if (whosResponsible(player) != queue.index && !NetPlay.players[queue.index].isAdmin)
	{
		HandleBadParam("NET_COLOURREQUEST given incorrect params.", player, queue.index);
		return false;
	}

	return changeColour(player, col, queue.index);
}

bool recvPositionRequest(NETQUEUE queue)
{
	ASSERT_HOST_ONLY(return true);

	auto r = NETbeginDecode(queue, NET_POSITIONREQUEST);

	UBYTE	player, position;
	NETuint8_t(r, player);
	NETuint8_t(r, position);
	NETend(r);
	debug(LOG_NET, "Host received position request from player %d to %d", player, position);

	if (player >= MAX_PLAYERS)
	{
		if (recordInvalidMessage(queue.index, NET_POSITIONREQUEST))
		{
			debug(LOG_INFO, "Invalid NET_POSITIONREQUEST from player %d: Tried to change player %d to %d - further ones will not be logged",
			      queue.index, (int)player, (int)position);
		}
		return false;
	}
	if (position >= game.maxPlayers)
	{
		debug(LOG_NET, "NET_POSITIONREQUEST from player %d for position %d, which isn't available", queue.index, (int)position);
		return false;
	}

	if (whosResponsible(player) != queue.index && !NetPlay.players[queue.index].isAdmin)
	{
		HandleBadParam("NET_POSITIONREQUEST given incorrect params.", player, queue.index);
		return false;
	}

	if (locked.position)
	{
		return false;
	}

	if (!changePosition(player, position, queue.index))
	{
		return false;
	}

	wz_command_interface_output_room_status_json(true);
	return true;
}

bool SendPlayerSlotTypeRequest(uint32_t player, bool isSpectator)
{
	const char* originalPlayerSlotType = (NetPlay.players[player].isSpectator) ? "Spectator" : "Player";
	const char* desiredPlayerSlotType = (isSpectator) ? "Spectator" : "Player";

	// If I'm a spectator, and I ask to be a player, record locally that I gave permission for such a change
	if (!NetPlay.isHost && NetPlay.players[player].isSpectator && !isSpectator)
	{
		bRequestedSelfMoveToPlayers = true;
	}
	if (NetPlay.isHost && NetPlay.players[player].isSpectator && !isSpectator)
	{
		// If the host asks the spectator if they want to be a player, record this so we can appropriately flag that later move as "host initiated"
		bHostRequestedMoveToPlayers[player] = true;
	}

	debug(LOG_NET, "Requesting the host to change our slot type. From %s to %s", originalPlayerSlotType, desiredPlayerSlotType);
	// clients tell the host which player slot type they want (but the host may not allow)
	auto w = NETbeginEncode(NETnetQueue((!NetPlay.isHost) ? NetPlay.hostPlayer : player), NET_PLAYER_SLOTTYPE_REQUEST);
	NETuint32_t(w, player);
	NETbool(w, isSpectator);
	NETend(w);
	return true;
}

static bool recvPlayerSlotTypeRequestAndPop(WzMultiplayerOptionsTitleUI& titleUI, NETQUEUE queue)
{
	// A player is requesting a slot type change
	// ex. player -> spectator

	uint32_t playerIndex;
	bool desiredIsSpectator = false;
	auto r = NETbeginDecode(queue, NET_PLAYER_SLOTTYPE_REQUEST);
	NETuint32_t(r, playerIndex);
	NETbool(r, desiredIsSpectator);
	NETend(r);

	NETpop(queue); // this function *must* handle popping the message itself since, if a player index switch occurs, the queue may be invalidated

	// Basic parameter validation

	if (!ingame.localJoiningInProgress)  // Only if game hasn't actually started yet.
	{
		debug(LOG_WARNING, "Player indexes cannot be swapped after game has started");
		return false;
	}

	if (playerIndex >= MAX_CONNECTED_PLAYERS)
	{
		debug(LOG_ERROR, "Invalid NET_PLAYER_SLOTTYPE_REQUEST from player %" PRIu32 ": Tried to change player %" PRIu32 "",
			  queue.index, playerIndex);
		return false;
	}

	if (whosResponsible(playerIndex) != queue.index && !(queue.index == NetPlay.hostPlayer && whosResponsible(playerIndex) == selectedPlayer && selectedPlayer != NetPlay.hostPlayer))
	{
		HandleBadParam("NET_PLAYER_SLOTTYPE_REQUEST given incorrect params.", playerIndex, queue.index);
		return false;
	}

	if (desiredIsSpectator == NetPlay.players[playerIndex].isSpectator)
	{
		// no-op change - this may be a response to a request
		if (NetPlay.isHost)
		{
			if (!desiredIsSpectator || !bHostRequestedMoveToPlayers.at(playerIndex))
			{
				debug(LOG_NET, "Ignoring unrequested no-op NET_PLAYER_SLOTTYPE_REQUEST from %" PRIu8, queue.index);
				return false;
			}
			bHostRequestedMoveToPlayers[playerIndex] = false;
		}
		std::string playerName = getPlayerName(playerIndex);
		std::string text;
		if (NetPlay.isHost)
		{
			// client sending response
			if (desiredIsSpectator)
			{
				text = astringf(_("Spectator %s wants to remain a Spectator"), playerName.c_str());
			}
			else
			{
				text = astringf(_("Player %s wants to remain a Player"), playerName.c_str());
			}
		}
		else
		{
			// host sending a denial
			if (desiredIsSpectator)
			{
				text = _("Host has declined to switch you to a Player");
			}
			else
			{
				text = _("Unable to switch to Spectator");
			}
		}
		displayRoomSystemMessage(text.c_str());
		return false;
	}

	if (!NetPlay.isHost)
	{
		// Client-only message handling
		// The host can ask a client (us) if we want to switch player slot type
		if (queue.index != NetPlay.hostPlayer)
		{
			// Only the host can ask!
			debug(LOG_ERROR, "Invalid NET_PLAYER_SLOTTYPE_REQUEST from player %" PRIu32 "", queue.index);
			return false;
		}

		if (!hasNotificationsWithTag(SLOTTYPE_REQUEST_TAG))
		{
			WZ_Notification notification;
			notification.duration = 0;
			std::string contentTitle;
			std::string contentText;
			std::string proceedButtonText;
			std::string notificationId;
			if (desiredIsSpectator)
			{
				contentTitle = _("Do you want to spectate?");
				contentText = _("The host of this game wants to know if you're willing to spectate?");
				contentText += "\n";
				contentText += _("You are currently a Player.");
				proceedButtonText = _("Yes, I will spectate!");
				notificationId = "spectate";
			}
			else
			{
				contentTitle = _("Do you want to play?");
				contentText = _("The host of this game wants to know if you'd like to play?");
				contentText += "\n";
				contentText += _("You are currently a Spectator.");
				proceedButtonText = _("Yes, I want to play!");
				notificationId = "play";
			}
			notification.contentTitle = contentTitle;
			notification.contentText = contentText;
			notification.action = WZ_Notification_Action(proceedButtonText, [desiredIsSpectator](const WZ_Notification&) {
				SendPlayerSlotTypeRequest(selectedPlayer, desiredIsSpectator);
			});
			notification.onDismissed = [](const WZ_Notification&, WZ_Notification_Dismissal_Reason reason) {
				if (reason != WZ_Notification_Dismissal_Reason::USER_DISMISSED) { return; }
				// Notify the host that the answer is "no" by sending a no-op PlayerSlotTypeRequest
				SendPlayerSlotTypeRequest(selectedPlayer, NetPlay.players[selectedPlayer].isSpectator);
			};
			const std::string notificationIdentifierPrefix = SLOTTYPE_NOTIFICATION_ID_PREFIX;
			const std::string notificationIdentifier = notificationIdentifierPrefix + notificationId;
			notification.displayOptions = WZ_Notification_Display_Options::makeIgnorable(notificationIdentifier, 2);
			notification.onIgnored = [](const WZ_Notification&) {
				// Notify the host that the answer is "no" by sending a no-op PlayerSlotTypeRequest
				SendPlayerSlotTypeRequest(selectedPlayer, NetPlay.players[selectedPlayer].isSpectator);
			};
			notification.tag = SLOTTYPE_REQUEST_TAG;

			addNotification(notification, WZ_Notification_Trigger::Immediate());
		}

		return true;
	}

	// Host-only message handling

	ASSERT_HOST_ONLY(return false);

	if (locked.spectators)
	{
		return false;
	}

	const bool answersHostRequest = !desiredIsSpectator && bHostRequestedMoveToPlayers.at(playerIndex);
	if (queue.index != NetPlay.hostPlayer && !answersHostRequest && !slotTypeRequestLimit.allow(queue.index))
	{
		debug(LOG_NET, "Ignoring NET_PLAYER_SLOTTYPE_REQUEST from %" PRIu8 ": too many requests", queue.index);
		// Notify the player that the answer is "no" by sending a no-op PlayerSlotTypeRequest
		SendPlayerSlotTypeRequest(playerIndex, NetPlay.players[playerIndex].isSpectator);
		return false;
	}

	if (desiredIsSpectator)
	{
		auto newSpectatorIdx = NETmovePlayerToSpectatorOnlySlot(playerIndex, false);
		if (!newSpectatorIdx.has_value())
		{
			// Notify the player that the answer is "no" / the move failed by sending a no-op PlayerSlotTypeRequest
			SendPlayerSlotTypeRequest(playerIndex, NetPlay.players[playerIndex].isSpectator);
			return false;
		}

		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::PlayerMovedToSpectators, 0, newSpectatorIdx);
		resetReadyStatus(true);		//reset and send notification to all clients
	}
	else
	{
		// Spectator wants to switch to a player slot

		// Try a move to any open player slot
		optional<uint32_t> newPlayerIdx;
		auto result = NETmoveSpectatorToPlayerSlot(playerIndex, newPlayerIdx, bHostRequestedMoveToPlayers.at(playerIndex));
		bHostRequestedMoveToPlayers[playerIndex] = false;
		switch (result)
		{
			case SpectatorToPlayerMoveResult::SUCCESS:
			{
				// Was able to move spectator to an open player slot automatically
				sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::SpectatorMovedToPlayers, 0, newPlayerIdx);
				resetReadyStatus(true);		//reset and send notification to all clients
				break;
			}
			case SpectatorToPlayerMoveResult::NEEDS_SLOT_SELECTION:
			{
				if (headlessGameMode())
				{
					// displaying a UI won't work
					// so instead, send a room message about the failure
					sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::MoveToPlayersFailedNoSlot, 0, playerIndex);
					return true; // and immediately return
				}

				// Display a notification that a spectator would like to switch to a player
				std::string notificationTag = SLOTTYPE_REQUEST_TAG;
				notificationTag += "::" + std::to_string(playerIndex);
				if (hasNotificationsWithTag(notificationTag))
				{
					// no nagging permitted - there's already a notification queued for this player index
					break;
				}
				auto playerSlotSwapChooserUp = titleUI.playerSlotSwapChooserOpenForPlayer();
				if (playerSlotSwapChooserUp.has_value() && playerSlotSwapChooserUp.value() == playerIndex)
				{
					// no nagging permitted - the host already has the player slot swap chooser up for this player!
					break;
				}
				WZ_Notification notification;
				notification.duration = 0;
				std::string contentTitle = _("Spectator would like to become a Player");
				std::string contentText = astringf(_("Spectator \"%s\" would like to become a player."), getPlayerName(playerIndex)); // NOTE: Do not pass true as second parameter, as this only gets shown on the host
				contentText += "\n";
				contentText += _("However, there are currently no open Player slots.");
				contentText += "\n\n";
				contentText += _("Would you like to swap this Spectator with a Player?");
				std::string proceedButtonText = _("Yes, select Player slot");
				notification.contentTitle = contentTitle;
				notification.contentText = contentText;
				std::weak_ptr<WzMultiplayerOptionsTitleUI> weakTitleUI(std::dynamic_pointer_cast<WzMultiplayerOptionsTitleUI>(titleUI.shared_from_this()));
				notification.action = WZ_Notification_Action(proceedButtonText, [playerIndex, weakTitleUI](const WZ_Notification&) {
					auto strongTitleUI = weakTitleUI.lock();
					ASSERT_OR_RETURN(, strongTitleUI != nullptr, "Expected Title UI is gone");
					widgScheduleTask([weakTitleUI, playerIndex] {
						auto strongTitleUI = weakTitleUI.lock();
						ASSERT_OR_RETURN(, strongTitleUI != nullptr, "Expected Title UI is gone");
						strongTitleUI->openPlayerSlotSwapChooser(playerIndex);
					});
				});
				notification.onDismissed = [playerIndex](const WZ_Notification&, WZ_Notification_Dismissal_Reason reason) {
					if (reason != WZ_Notification_Dismissal_Reason::USER_DISMISSED) { return; }
					// Notify the player that the answer is "no" by sending a no-op PlayerSlotTypeRequest
					SendPlayerSlotTypeRequest(playerIndex, NetPlay.players[playerIndex].isSpectator);
				};
				notification.tag = notificationTag;

				addNotification(notification, WZ_Notification_Trigger::Immediate());
				// "handled" - now up to the host to decide what happens, so return true below
				break;
			}
			case SpectatorToPlayerMoveResult::FAILED:
			{
				// Notify the player that the answer is "no" by sending a no-op PlayerSlotTypeRequest
				SendPlayerSlotTypeRequest(playerIndex, NetPlay.players[playerIndex].isSpectator);
				return false;
			}
		}
	}

	return true;
}

enum class SwapPlayerIndexesResult
{
	SUCCESS,
	FAILURE,
	ERROR_HOST_MADE_US_PLAYER_WITHOUT_PERMISSION,
};

static SwapPlayerIndexesResult recvSwapPlayerIndexes(NETQUEUE queue, const std::shared_ptr<WzTitleUI>& parent)
{
	// A special message that can be triggered by the host to queue-up a player index swap (for example, converting a player to a spectator-only slot - really should only be used for converting between player and spectator slots in the lobby)
	// For the player being moved, this simulates a lot of the effects of a join, followed by a (quiet / virtual) "leave" of the old slot
	// For other players, this provides a message and a (quiet / virtual) "leave" of the old slot
	// Everyone then waits for the host to provide updated NET_PLAYER_INFO

	ASSERT_OR_RETURN(SwapPlayerIndexesResult::FAILURE, queue.index == NetPlay.hostPlayer, "Message received from non-host user");

	uint32_t playerIndexA;
	uint32_t playerIndexB;

	auto r = NETbeginDecode(queue, NET_PLAYER_SWAP_INDEX);
	NETuint32_t(r, playerIndexA);
	NETuint32_t(r, playerIndexB);
	NETend(r);

	if (!ingame.localJoiningInProgress)  // Only if game hasn't actually started yet.
	{
		debug(LOG_ERROR, "Player indexes cannot be swapped after game has started");
		return SwapPlayerIndexesResult::FAILURE;
	}
	if (NetPlay.isHost)
	{
		debug(LOG_ERROR, "Should never be called for the host");
		return SwapPlayerIndexesResult::FAILURE;
	}

	if (playerIndexA >= MAX_CONNECTED_PLAYERS)
	{
		debug(LOG_ERROR, "Bad player number (%" PRIu32 ") received from host!", playerIndexA);
		return SwapPlayerIndexesResult::FAILURE;
	}

	if (playerIndexB >= MAX_CONNECTED_PLAYERS)
	{
		debug(LOG_ERROR, "Bad player number (%" PRIu32 ") received from host!", playerIndexB);
		return SwapPlayerIndexesResult::FAILURE;
	}

	// Make sure neither is the host index, as this is *not* supported for the host
	if (playerIndexA == NetPlay.hostPlayer || playerIndexB == NetPlay.hostPlayer)
	{
		debug(LOG_ERROR, "Cannot swap host slot! (players: %" PRIu32 ", %" PRIu32 ")!", playerIndexA, playerIndexB);
		return SwapPlayerIndexesResult::FAILURE;
	}

	// Backup some data
	std::array<bool, 2> wasSpectator = {NetPlay.players[playerIndexA].isSpectator, NetPlay.players[playerIndexB].isSpectator};

	// 1.) Simulate the old slots "leaving" (quietly)
	// From handling of NET_PLAYER_DROPPED (to cleanup old player indexes - wait for new player info from host)
	std::array<uint32_t, 2> playerIndexes = {playerIndexA, playerIndexB};
	for (auto playerIndex : playerIndexes)
	{
		// From MultiPlayerLeave()
		//  From clearPlayer() - this is needed to disconnect PlayerReferences so, for example, old chat messages are still associated with the proper player
		NetPlay.playerReferences[playerIndex]->disconnect();
		NetPlay.playerReferences[playerIndex] = std::make_shared<PlayerReference>(playerIndex);

//		NetPlay.players[playerIndex].difficulty = AIDifficulty::DISABLED;
		//
		NET_InitPlayer(playerIndex, false);
		NETsetPlayerConnectionStatus(CONNECTIONSTATUS_PLAYER_DROPPED, playerIndex); // needed??
		if (playerIndex < MAX_PLAYERS)
		{
			resetLobbyChangePlayerVote(playerIndex);
		}
	}
	std::swap(ingame.hostChatPermissions[playerIndexA], ingame.hostChatPermissions[playerIndexB]);
	std::swap(ingame.muteChat[playerIndexA], ingame.muteChat[playerIndexB]);
	std::swap(ingame.VerifiedIdentity[playerIndexA], ingame.VerifiedIdentity[playerIndexB]);
	std::swap(ingame.PingTimes[playerIndexA], ingame.PingTimes[playerIndexB]);
	playerSpamMuteNotifyIndexSwap(playerIndexA, playerIndexB);
	invalidMessageLogNotifyIndexSwap(playerIndexA, playerIndexB);
	lobbyRequestRateLimitsNotifyIndexSwap(playerIndexA, playerIndexB);
	multiSyncPlayerSwap(playerIndexA, playerIndexB);
	multiOptionPrefValuesSwap(playerIndexA, playerIndexB);

	if (playerIndexA == selectedPlayer || playerIndexB == selectedPlayer)
	{
		uint32_t oldPlayerIndex = selectedPlayer;
		uint32_t newPlayerIndex = (playerIndexA == selectedPlayer) ? playerIndexB : playerIndexA;
		bool selectedPlayerWasSpectator = wasSpectator[(playerIndexA == selectedPlayer) ? 0 : 1];

		// Send an acknowledgement that we received and are processing the player index swap for us
		auto w = NETbeginEncode(NETnetQueue(NetPlay.hostPlayer), NET_PLAYER_SWAP_INDEX_ACK);
		NETuint32_t(w, oldPlayerIndex);
		NETuint32_t(w, newPlayerIndex);
		NETend(w);

		// 1.) Basically what happens in NETjoinGame after receiving NET_ACCEPTED

		selectedPlayer = newPlayerIndex;
		realSelectedPlayer = selectedPlayer;
		debug(LOG_NET, "NET_PLAYER_SWAP_INDEX received for me. Switching from player %" PRIu32 " to player %" PRIu32 "", oldPlayerIndex,newPlayerIndex);

		// Must be called *after* we swap the selectedPlayer / realSelectedPlayer
		swapPlayerMultiStatsLocal(playerIndexA, playerIndexB);

		NetPlay.players[selectedPlayer].allocated = true;
		setPlayerName(selectedPlayer, sPlayer);
		NetPlay.players[selectedPlayer].heartbeat = true;

		// Ensure name is set properly (and re-send to host)
		NETchangePlayerName(selectedPlayer, (char *)sPlayer);			// update since we're simulating re-joining

		// 2.) Basically what happens in joinGameInternalConnect after successful NETjoinGame

		// Move my stats to the new player slot, and then broadcast
		PLAYERSTATS	playerStats;
		loadMultiStats(sPlayer, &playerStats);
		setMultiStats(selectedPlayer, playerStats);

		if (selectedPlayer < MAX_PLAYERS && war_getMPcolour() >= 0)
		{
			SendColourRequest(selectedPlayer, war_getMPcolour());
		}

		if (selectedPlayerWasSpectator != NetPlay.players[selectedPlayer].isSpectator)
		{
			// Spectator status of player slot changed
			debug(LOG_NET, "Spectator status changed! From %s to %s", (selectedPlayerWasSpectator) ? "true" : "false", (NetPlay.players[selectedPlayer].isSpectator) ? "true" : "false");
			if (!NetPlay.players[selectedPlayer].isSpectator)
			{
				if (!bRequestedSelfMoveToPlayers)
				{
					// Host moved us from spectators to players, but we never asked for the move
					debug(LOG_NET, "The host tried to move us to Players, but we never gave permission.");
					return SwapPlayerIndexesResult::ERROR_HOST_MADE_US_PLAYER_WITHOUT_PERMISSION;
				}
				else
				{
					// We did indeed give permission for the move, so reset the flag
					bRequestedSelfMoveToPlayers = false;
				}
			}
		}

		if ((game.blindMode != BLIND_MODE::NONE) && (selectedPlayer < MAX_PLAYERS))
		{
			std::string blindLobbyMessage = _("BLIND LOBBY NOTICE:");
			blindLobbyMessage += "\n- ";
			blindLobbyMessage += astringf(_("You have been assigned the codename: \"%s\""), getPlayerGenericName(selectedPlayer));
			displayRoomNotifyMessage(blindLobbyMessage.c_str());
		}
	}
	else
	{
		swapPlayerMultiStatsLocal(playerIndexA, playerIndexB);

		// TODO: display a textual description of the move
		// just wait for the new player info to be broadcast by the host
	}

	ActivityManager::instance().updateMultiplayGameData(game, ingame, NETGameIsLocked());
	netPlayersUpdated = true;	// update the player box.

	return SwapPlayerIndexesResult::SUCCESS;
}

// ////////////////////////////////////////////////////////////////////////////

void WzMultiplayerOptionsTitleUI::openPlayerSlotSwapChooser(uint32_t playerIndex)
{
	if (lobbyScreen)
	{
		lobbyScreen->startSpectatorSwap(playerIndex);
	}
}

optional<uint32_t> WzMultiplayerOptionsTitleUI::playerSlotSwapChooserOpenForPlayer() const
{
	if (lobbyScreen)
	{
		return lobbyScreen->spectatorSwap();
	}
	return nullopt;
}

/*
 * Notify all players of host launching the game
 */
static void SendFireUp()
{
	// A forced backend from the command line wins over the lobby and config, for
	// testing a run under a specific planner. Applied here so it is in place
	// before the first tick.
	if (cli_pathfinding_backend() >= 0)
	{
		game.pathfindingBackend = static_cast<uint32_t>(cli_pathfinding_backend());
	}

	// Pick a random random seed for the synchronised random number generator.
	// The movement benchmark pins it instead, so a scenario reproduces exactly.
	// (So does --gamestate-test-seed.)
	const auto testSeed = gamestate::harness::testGameSeed();
	uint32_t randomSeed = movementBenchActive() ? movementBenchSeed() : testSeed.has_value() ? testSeed.value() : rand();
	if (testSeed.has_value())
	{
		debug(LOG_INFO, "Game random seed: %u (--gamestate-test-seed)", randomSeed);
	}

	debug(LOG_INFO, "Sending NET_FIREUP");

	auto w = NETbeginEncode(NETbroadcastQueue(), NET_FIREUP);
	NETuint32_t(w, randomSeed);
	NETend(w);
	printSearchPath();
	gameSRand(randomSeed);  // Set the seed for the synchronised random number generator. The clients will use the same seed.
}

void to_json(nlohmann::json& j, const KickRedirectInfo& v)
{
	j = nlohmann::json::object();
	j["c"] = v.connList;
	if (v.gamePassword.has_value())
	{
		j["p"] = v.gamePassword.value();
	}
	j["s"] = (v.asSpectator) ? 1 : 0;
}

void from_json(const nlohmann::json& j, KickRedirectInfo& v)
{
	v.connList = j.at("c").get<std::vector<JoinConnectionDescription>>();
	v.gamePassword = nullopt;
	auto it = j.find("p");
	if (it != j.end())
	{
		v.gamePassword = it.value().get<std::string>();
	}
	v.asSpectator = false;
	it = j.find("s");
	if (it != j.end())
	{
		v.asSpectator = it.value().get<uint32_t>() != 0;
	}
}

// host kicks a player from a game.
void kickPlayer(uint32_t player_id, const char *reason, LOBBY_ERROR_TYPES type, bool banPlayer)
{
	ASSERT_HOST_ONLY(return);
	ASSERT_OR_RETURN(, player_id < MAX_CONNECTED_PLAYERS, "Invalid player_id: %" PRIu32, player_id);
	ASSERT_OR_RETURN(, player_id != NetPlay.hostPlayer, "Can't kick the host");
	if (NETplayerWasKicked(player_id))
	{
		debug(LOG_NET, "Player %" PRIu32 " was already kicked", player_id);
		return;
	}

	debug(LOG_INFO, "Kicking player %u (%s). Reason: %s", (unsigned int)player_id, getPlayerName(player_id), reason);

	// send a kick msg
	auto w = NETbeginEncode(NETbroadcastQueue(), NET_KICK);
	NETuint32_t(w, player_id);
	NETstring(w, reason, MAX_KICK_REASON);
	NETenum(w, type);
	NETend(w);
	NETflush();

	ActivityManager::instance().hostKickPlayer(NetPlay.players[player_id], type, reason);

	if (banPlayer && NetPlay.players[player_id].allocated)
	{
		addIPToBanList(NetPlay.players[player_id].IPtextAddress, NetPlay.players[player_id].name);
	}

	NETplayerKicked(player_id);
}

bool kickRedirectPlayer(uint32_t player_id, const KickRedirectInfo& redirectInfo)
{
	ASSERT_HOST_ONLY(return false);
	ASSERT_OR_RETURN(false, player_id < NetPlay.players.size(), "Invalid player_id: %" PRIu32, player_id);
	ASSERT_OR_RETURN(false, player_id != NetPlay.hostPlayer, "Can't kick the host");
	ASSERT_OR_RETURN(false, ingame.localJoiningInProgress, "Only if the game hasn't started yet");

	std::string redirectStr;
	try {
		nlohmann::json obj = redirectInfo;
		redirectStr = obj.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
	}
	catch (const std::exception& e) {
		debug(LOG_ERROR, "Failed to encode redirect string with error: %s", e.what());
		return false;
	}

	if (redirectStr.size() >= MAX_KICK_REASON)
	{
		debug(LOG_ERROR, "Encoded redirect string length (%zu) exceeds maximum supported - redirect failed", redirectStr.size());
		return false;
	}

	// send a kick msg, with redirect info, to the player
	LOBBY_ERROR_TYPES type = ERROR_REDIRECT;
	auto w = NETbeginEncode(NETnetQueue(player_id), NET_KICK);
	NETuint32_t(w, player_id);
	NETstring(w, redirectStr.c_str(), MAX_KICK_REASON);
	NETenum(w, type);
	NETend(w);

	// send a kick about this player to everyone else (without the redirect string)
	w = NETbeginEncode(NETbroadcastQueue(player_id), NET_KICK);
	NETuint32_t(w, player_id);
	char emptyReason[1] = {};
	NETstring(w, emptyReason, 0);
	NETenum(w, type);
	NETend(w);

	// flush
	NETflush();

	ActivityManager::instance().hostKickPlayer(NetPlay.players[player_id], type, redirectStr);
	NETplayerKicked(player_id);
	return true;
}

bool kickRedirectPlayer(uint32_t player_id, JoinConnectionDescription::JoinConnectionType connectionType, uint16_t newPort, bool asSpectator, optional<std::string> gamePassword)
{
	ASSERT_HOST_ONLY(return false);

	KickRedirectInfo redirectInfo;
	redirectInfo.connList.push_back(JoinConnectionDescription(connectionType, "=", newPort)); // special "=" value is treated as "same address" on the client side
	redirectInfo.gamePassword = gamePassword;
	redirectInfo.asSpectator = asSpectator;

	return kickRedirectPlayer(player_id, redirectInfo);
}

void displayKickReasonPopup(const std::string &reason)
{
	WZ_Notification notification;
	notification.duration = GAME_TICKS_PER_SEC * 10;
	notification.contentTitle = _("Kicked from game");
	notification.contentText = reason;
	notification.tag = KICK_REASON_TAG;

	addNotification(notification, WZ_Notification_Trigger(GAME_TICKS_PER_SEC * 1));
}

RoomMessage buildMessage(int32_t sender, const char *text)
{
	switch (sender)
	{
	case SYSTEM_MESSAGE:
		return RoomMessage::system(text);
	case NOTIFY_MESSAGE:
		return RoomMessage::notify(text);
	default:
		if (sender >= 0 && sender < MAX_CONNECTED_PLAYERS)
		{
			return RoomMessage::player(sender, text);
		}

		debug(LOG_ERROR, "Invalid message sender %d.", sender);
		return RoomMessage::system(text);
	}
}

// ////////////////////////////////////////////////////////////////////////////
static void updateInActualHostedLobby(bool value)
{
	bInActualHostedLobby = value;
	refreshLobbyScreen();
}

////////////////////////////////////////////////////////////////////////////
static void stopJoining(std::shared_ptr<WzTitleUI> parent, LOBBY_ERROR_TYPES errorResult)
{
	updateInActualHostedLobby(false);

	reloadMPConfig(); // reload own settings
	cancelOrDismissVoteNotifications();
	cancelOrDismissNotificationIfTag([](const std::string& tag) {
		return (tag.rfind(SLOTTYPE_TAG_PREFIX, 0) == 0);
	});

	debug(LOG_NET, "player %u (Host is %s) stopping.", selectedPlayer, NetPlay.isHost ? "true" : "false");

	pie_LoadBackDrop(SCREEN_RANDOMBDROP);

	if (NetPlay.isHost) // cancel a hosted game.
	{
		// annouce we are leaving...
		debug(LOG_NET, "Host is quitting game...");
		auto w = NETbeginEncode(NETbroadcastQueue(), NET_HOST_DROPPED);
		NETend(w);
		sendLeavingMsg();								// say goodbye
		NETclose();										// quit running game.
		ActivityManager::instance().hostLobbyQuit(errorResult);
		changeTitleUI(wzTitleUICurrent);				// refresh options screen.
		ingame.localJoiningInProgress = false;
		return;
	}
	else if (ingame.localJoiningInProgress)				// cancel a joined game.
	{
		auto origInGameSide = ingame.side;

		debug(LOG_NET, "Canceling game...");
		sendLeavingMsg();								// say goodbye
		NETclose();										// quit running game.

		NET_clearDownloadingWZFiles();
		ingame.localJoiningInProgress = false;			// reset local flags
		ingame.localOptionsReceived = false;

		if (origInGameSide == InGameSide::MULTIPLAYER_CLIENT)
		{
			saveMultiOptionPrefValues(sPlayer, selectedPlayer); // persist any changes to multioption preferences

			ingame.side = InGameSide::HOST_OR_SINGLEPLAYER; // must reset to default so that rebuildSearchPath properly rebuilds local mods paths
			bool needsLevReload = !game.modHashes.empty();
			game.modHashes.clear(); // must clear this so that when search paths are reloaded we don't reload mods downloaded for the last game
			rebuildSearchPath(mod_multiplay, true);
			if (needsLevReload)
			{
				// Clear & reload level list
				levShutDown();
				levInitialise();
				pal_Init(); // Update palettes.
				if (!buildMapList(false))
				{
					debug(LOG_FATAL, "Failed to rebuild map / level list?");
				}
			}
		}

		// joining and host was transferred.
		if (origInGameSide == InGameSide::MULTIPLAYER_CLIENT && NetPlay.isHost)
		{
			NetPlay.isHost = false;
		}

		ActivityManager::instance().joinedLobbyQuit(errorResult);
		if (parent)
		{
			changeTitleUI(parent);
		}
		else
		{
			changeTitleMode(MULTI);
		}

		selectedPlayer = 0;
		realSelectedPlayer = 0;
		return;
	}
	debug(LOG_NET, "We have stopped joining.");
	ActivityManager::instance().joinedLobbyQuit(errorResult);
	NETremRedirects();
	changeTitleUI(parent);
	selectedPlayer = 0;
	realSelectedPlayer = 0;
	for (auto& player : NetPlay.players)
	{
		player.resetAll();
	}
	NetPlay.players.resize(MAX_CONNECTED_PLAYERS);
	for (size_t i = 0; i < NetPlay.scriptSetPlayerDataStrings.size(); i++)
	{
		NetPlay.scriptSetPlayerDataStrings[i].clear();
	}
}

static void resetPlayerPositions()
{
	// Reset players' positions or bad things could happen to scavenger slot

	for (unsigned int i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		NetPlay.players[i].position = i;
		NetPlay.players[i].team = i;
		NETBroadcastPlayerInfo(i);
	}
}

static unsigned int repositionHumanSlots()
{
	unsigned int pos = 0;

	// First, put human players at the top
	for (unsigned int i = 0; i < MAX_PLAYERS; ++i)
	{
		if (isHumanPlayer(i))
		{
			// Skip the scavenger slot
			if (game.mapHasScavengers && pos == scavengerSlot())
			{
				++pos;
			}
			NetPlay.players[i].position = pos;
			NETBroadcastPlayerInfo(i);
			++pos;
		}
	}

	return pos;
}

static void updateMapSettings(LEVEL_DATASET *mapData)
{
	ASSERT_OR_RETURN(, mapData != nullptr, "Invalid mapData?");
	sstrcpy(game.map, mapData->pName.c_str());
	game.hash = levGetFileHash(mapData);
	game.maxPlayers = mapData->players;
	game.isMapMod = CheckForMod(mapData->realFileName);
	game.isRandom = CheckForRandom(mapData->realFileName, mapData->apDataFiles[0].c_str());
	applyDesiredUnitLimitSetting();
}

bool blindModeFromStr(const WzString& str, BLIND_MODE& mode_output)
{
	const std::unordered_map<WzString, BLIND_MODE> mappings = {
		{"none", BLIND_MODE::NONE},
		{"blind_lobby", BLIND_MODE::BLIND_LOBBY},
		{"blind_lobby_simple_lobby", BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY},
		{"blind_game", BLIND_MODE::BLIND_GAME},
		{"blind_game_simple_lobby", BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY},
	};

	auto it = mappings.find(str);
	if (it != mappings.end())
	{
		mode_output = it->second;
		return true;
	}

	mode_output = BLIND_MODE::NONE;
	return false;
}

static uint16_t loadUnitLimitSetting(WzConfig& ini, uint16_t defaultValue)
{
	int value = ini.value("unitLimit", defaultValue).toInt();
	if (value < UNIT_LIMIT_MIN || value > UNIT_LIMIT_MAX)
	{
		debug(LOG_ERROR, "Invalid unitLimit (%d) specified in config .json - clamping to [%u, %u]", value, (unsigned)UNIT_LIMIT_MIN, (unsigned)UNIT_LIMIT_MAX);
	}
	return clampUnitLimitSetting(static_cast<uint32_t>(std::max(value, 0)));
}

static bool loadMapChallengeSettings(WzConfig& ini)
{
	ini.beginGroup("locked"); // GUI lockdown
	{
		locked.power = ini.value("power", challengeActive).toBool();
		locked.alliances = ini.value("alliances", challengeActive).toBool();
		locked.teams = ini.value("teams", challengeActive).toBool();
		locked.difficulty = ini.value("difficulty", challengeActive).toBool();
		locked.ai = ini.value("ai", challengeActive).toBool();
		locked.scavengers = ini.value("scavengers", challengeActive).toBool();
		locked.position = ini.value("position", challengeActive).toBool();
		locked.bases = ini.value("bases", challengeActive).toBool();
		locked.spectators = ini.value("spectators", challengeActive).toBool();
		locked.name = ini.value("name", false).toBool();
		locked.readybeforefull = ini.value("readybeforefull", (getHostLaunch() == HostLaunch::Autohost)).toBool();
		locked.cheats = ini.value("cheats", false).toBool();
		locked.unitLimit = ini.value("unitLimit", challengeActive).toBool();
	}
	ini.endGroup();

	const bool bIsAutoHostOrAutoGame = getHostLaunch() == HostLaunch::Skirmish || getHostLaunch() == HostLaunch::Autohost;
	if (challengeActive || bIsAutoHostOrAutoGame)
	{
		ini.beginGroup("challenge");
		{
			char mapName[256] = {0};
			sstrcpy(mapName, ini.value("map", game.map).toWzString().toUtf8().c_str());
			if (corridorDumpActive())
			{
				sstrcpy(mapName, corridorDumpMapName());   // dump the map named on the command line, not the config placeholder
			}
			Sha256 mapHash = levGetMapNameHash(mapName);

			LEVEL_DATASET* mapData = levFindDataSet(mapName, &mapHash);
			if (!mapData)
			{
				code_part log_level = (bIsAutoHostOrAutoGame) ? LOG_ERROR : LOG_FATAL;
				debug(log_level, "Map %s not found!", mapName);
				if (wz_command_interface_enabled())
				{
					std::string mapNameB64 = base64Encode(std::vector<unsigned char>(mapName, mapName + strlen(mapName)));
					wz_command_interface_output("WZEVENT: mapNotFound: %s %s\n", mapNameB64.c_str(), mapHash.toString().c_str());
				}
				if (bIsAutoHostOrAutoGame && headlessGameMode())
				{
					wzQuit(1);
				}
				return false;
			}
			sstrcpy(game.map, mapName);
			game.hash = mapHash;
			game.maxPlayers = mapData->players;

			uint8_t configuredMaxPlayers = ini.value("maxPlayers", game.maxPlayers).toUInt();
			if (getHostLaunch() == HostLaunch::Autohost)
			{
				// always use the autohost config - if it specifies an invalid number of players, this is a bug in the config
				// however, maxPlayers must still be limited to MAX_PLAYERS
				ASSERT(configuredMaxPlayers < MAX_PLAYERS, "Configured maxPlayers (%" PRIu8 ") exceeds MAX_PLAYERS (%d)", configuredMaxPlayers, (int)MAX_PLAYERS);
				configuredMaxPlayers = std::min<uint8_t>(configuredMaxPlayers, MAX_PLAYERS);
				game.maxPlayers = std::max((uint8_t)1u, configuredMaxPlayers);
			}
			else
			{
				game.maxPlayers = std::min(std::max((uint8_t)1u, configuredMaxPlayers), game.maxPlayers);
			}
			game.scavengers = ini.value("scavengers", game.scavengers).toInt();
			game.alliance = ini.value("alliances", ALLIANCES_TEAMS).toInt();
			game.power = ini.value("powerLevel", game.power).toInt();
			game.base = ini.value("bases", game.base + 1).toInt() - 1;		// count from 1 like the humans do
			sstrcpy(game.name, ini.value("name").toWzString().toUtf8().c_str());
			game.techLevel = ini.value("techLevel", game.techLevel).toInt();
			game.pathfindingBackend = ini.value("pathfindingBackend", game.pathfindingBackend).toUInt();
			setDesiredUnitLimitSetting(loadUnitLimitSetting(ini, (challengeActive) ? UNIT_LIMIT_DEFAULT : getDesiredUnitLimitSetting()));

			// Allow making the host a spectator (for MP games)
			spectatorHost = ini.value("spectatorHost", false).toBool();

			// Allow configuring of open spectator slots (for MP games)
			unsigned int openSpectatorSlots_uint = ini.value("openSpectatorSlots", 0).toUInt();
			defaultOpenSpectatorSlots = static_cast<uint16_t>(std::min<unsigned int>(openSpectatorSlots_uint, MAX_SPECTATOR_SLOTS));

			// Allow setting "blind mode"
			WzString blindMode_str = ini.value("blindMode", "none").toWzString();
			if (!blindModeFromStr(blindMode_str, game.blindMode))
			{
				debug(LOG_ERROR, "Invalid blindMode (%s) specified in config .json - ignoring", blindMode_str.toUtf8().c_str());
			}

			// Allow setting gamePassword
			WzString gamePass_str = ini.value("gamePassword", "").toWzString();
			if (!gamePass_str.isEmpty())
			{
				NETsetGamePassword(gamePass_str.toUtf8().c_str());
			}

			// DEPRECATED: This seems to have been odd workaround for not having the locked group handled.
			//             Keeping it around in case mods use it.
			locked.position = !ini.value("allowPositionChange", !locked.position).toBool();
		}
		ini.endGroup();
	}
	else
	{
		ini.beginGroup("defaults");
		{
			game.scavengers = ini.value("scavengers", game.scavengers).toInt();
			game.base = ini.value("bases", game.base).toInt();
			game.alliance = ini.value("alliances", game.alliance).toInt();
			game.power = ini.value("powerLevel", game.power).toInt();
			setDesiredUnitLimitSetting(loadUnitLimitSetting(ini, getDesiredUnitLimitSetting()));
		}
		ini.endGroup();
	}

	return true;
}


static void resolveAIForPlayer(int player, WzString& aiValue)
{
	if (aiValue.compare("null") == 0)
	{
		return;
	}

	// strip given path down to filename
	WzString filename = WzString::fromUtf8(WzPathInfo::fromPlatformIndependentPath(aiValue.toUtf8()).fileName().c_str());

	// look up AI value in vector of known skirmish AIs
	for (unsigned ai = 0; ai < aidata.size(); ++ai)
	{
		if (filename == aidata[ai].js || aiValue == aidata[ai].js)
		{
			NetPlay.players[player].ai = ai;
			return;
		}
	}

	// did not find from known skirmish AIs, assume custom AI
	NetPlay.players[player].ai = AI_CUSTOM;
}

static void loadMapPlayerSettings(WzConfig& ini)
{
	for (int i = 0; i < MAX_PLAYERS; i++)
	{
		ini.beginGroup("player_" + WzString::number(i));
		if (ini.contains("team"))
		{
			NetPlay.players[i].team = ini.value("team").toInt();
		}
		else if (challengeActive) // team is a required key for challenges
		{
			NetPlay.players[i].ai = AI_CLOSED;
		}

		/* Load pre-configured AIs */
		if (ini.contains("ai"))
		{
			WzString val = ini.value("ai").toWzString();
			resolveAIForPlayer(i, val);
		}

		/* Try finding a name field, if not found use AI names for AI players if in SP skirmish */
		if (ini.contains("name"))
		{
			setPlayerName(i, ini.value("name").toWzString().toUtf8().c_str());
		}
		else if (!NetPlay.bComms && i != selectedPlayer)
		{
			setPlayerName(i, getAIName(i));
		}

		NetPlay.players[i].position = MAX_PLAYERS;  // Invalid value, fix later.
		if (ini.contains("position"))
		{
			NetPlay.players[i].position = std::min(std::max(ini.value("position").toInt(), 0), MAX_PLAYERS);
		}
		if (ini.contains("difficulty"))
		{
			/* If difficulty is set, but we have no AI, use default */
			if (!ini.contains("ai"))
			{
				NetPlay.players[i].ai = 0;
			}

			WzString value = ini.value("difficulty", "Medium").toWzString();
			for (unsigned j = 0; j < difficultyList.size(); ++j)
			{
				if (strcasecmp(difficultyList[j], value.toUtf8().c_str()) == 0)
				{
					NetPlay.players[i].difficulty = difficultyValue[j];
				}
			}
		}
		if (ini.contains("faction"))
		{
			WzString value = ini.value("faction", "Normal").toWzString();
			for (uint8_t f_id = 0; f_id < NUM_FACTIONS; ++f_id)
			{
				const FACTION* faction = getFactionByID(static_cast<FactionID>(f_id));
				if (faction->name == value)
				{
					NetPlay.players[i].faction = static_cast<FactionID>(f_id);
				}
			}
		}
		if (ini.contains("spectator") && !challengeActive)
		{
			NetPlay.players[i].isSpectator = ini.value("spectator", false).toBool();
			if (NetPlay.players[i].isSpectator)
			{
				ASSERT(!ini.contains("ai"), "Player %d is set to be a spectator, but also has the \"ai\" key specified - this is unsupported", i);
				NetPlay.players[i].ai = AI_OPEN;
			}
		}

		if (ini.contains("closed"))
		{
			if (ini.value("closed").toBool())
			{
				NetPlay.players[i].ai = AI_CLOSED;
			}
		}
		ini.endGroup();
	}

	// Fix duplicate or unset player positions.
	PlayerMask havePosition = 0;
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		if (NetPlay.players[i].position < MAX_PLAYERS)
		{
			PlayerMask old = havePosition;
			havePosition |= PlayerMask(1) << NetPlay.players[i].position;
			if (havePosition == old)
			{
				ASSERT(false, "Duplicate position %d at index: %d", NetPlay.players[i].position, i);
				NetPlay.players[i].position = MAX_PLAYERS;
			}
		}
	}
	int pos = 0;
	for (int i = 0; i < MAX_PLAYERS; ++i)
	{
		if (NetPlay.players[i].position >= MAX_PLAYERS)
		{
			while ((havePosition & (PlayerMask(1) << pos)) != 0)
			{
				++pos;
			}
			NetPlay.players[i].position = pos;
			++pos;
		}
	}
}

static int playersPerTeam()
{
	for (unsigned numTeams = game.maxPlayers - 1; numTeams > 1; --numTeams)
	{
		if (game.maxPlayers % numTeams == 0)
		{
			return numTeams;
		}
	}
	return 1;
}

static void swapPlayerColours(uint32_t player1, uint32_t player2)
{
	ASSERT_OR_RETURN(, player1 < MAX_PLAYERS && player2 < MAX_PLAYERS, "player1 (%" PRIu32 ") & player2 (%" PRIu32 ") must be < MAX_PLAYERS", player1, player2);
	auto player1Colour = getPlayerColour(player1);
	setPlayerColour(player1, getPlayerColour(player2));
	setPlayerColour(player2, player1Colour);
}

/**
 * Resets all player difficulties, positions, teams and colors etc.
 */
static void resetPlayerConfiguration(const bool bShouldResetLocal = false)
{
	auto selectedPlayerPosition = bShouldResetLocal? 0: NetPlay.players[selectedPlayer].position;
	for (unsigned playerIndex = 0; playerIndex < MAX_PLAYERS_IN_GUI; playerIndex++)
	{
		setPlayerColour(playerIndex, playerIndex);
		swapPlayerColours(playerIndex, rand() % (playerIndex + 1));
		NetPlay.players[playerIndex].position = playerIndex;

		if (!bShouldResetLocal && playerIndex == selectedPlayer)
		{
			continue;
		}

		NetPlay.players[playerIndex].team = playerIndex / playersPerTeam();

		if (NetPlay.bComms)
		{
			NetPlay.players[playerIndex].difficulty =  AIDifficulty::DISABLED;
			NetPlay.players[playerIndex].ai = AI_OPEN;
			clearPlayerName(playerIndex);
			if (playerIndex == PLAYER_FEATURE)
			{
				NetPlay.players[playerIndex].ai = AI_CLOSED;
			}
		}
		else
		{
			NetPlay.players[playerIndex].difficulty = AIDifficulty::DEFAULT;
			NetPlay.players[playerIndex].ai = 0;

			/* ensure all players have a name in One Player Skirmish games */
			setPlayerName(playerIndex, getAIName(playerIndex));
		}
	}

	for (unsigned playerIndex = MAX_PLAYERS_IN_GUI; playerIndex < MAX_CONNECTED_PLAYERS; playerIndex++)
	{
		clearPlayerName(playerIndex);
	}

	if (!bShouldResetLocal && selectedPlayerPosition < game.maxPlayers && selectedPlayer != selectedPlayerPosition) {
		std::swap(NetPlay.players[selectedPlayer].position, NetPlay.players[selectedPlayerPosition].position);
	}

	setPlayerName(selectedPlayer, sPlayer);

	if (selectedPlayer < MAX_PLAYERS)
	{
		for (unsigned playerIndex = 0; playerIndex < MAX_PLAYERS; playerIndex++)
		{
			if (getPlayerColour(playerIndex) == war_getMPcolour())
			{
				swapPlayerColours(selectedPlayer, playerIndex);
				break;
			}
		}
	}
}

/**
 * Loads challenge and player configurations from level/autohost/test .json-files.
 */
static bool loadMapChallengeAndPlayerSettings(bool forceLoadPlayers)
{
	char aFileName[256];
	LEVEL_DATASET* psLevel = levFindDataSet(game.map, &game.hash);

	ASSERT_OR_RETURN(false, psLevel, "No level found for %s", game.map);
	ASSERT_OR_RETURN(false, psLevel->game >= 0 && psLevel->game < LEVEL_MAXFILES, "Invalid psLevel->game: %" PRIi16 " - may be a corrupt level load (%s; hash: %s)", psLevel->game, game.map, game.hash.toString().c_str());
	sstrcpy(aFileName, psLevel->apDataFiles[psLevel->game].c_str());
	aFileName[std::max<size_t>(strlen(aFileName), 4) - 4] = '\0';
	sstrcat(aFileName, ".json");

	WzString ininame = challengeActive ? challengeFileName : WzString(aFileName);
	bool warnIfMissing = false;
	if (getHostLaunch() == HostLaunch::Skirmish)
	{
		ininame = "tests/" + WzString::fromUtf8(wz_skirmish_test());
		warnIfMissing = true;
	}
	if (getHostLaunch() == HostLaunch::Autohost)
	{
		ininame = "autohost/" + WzString::fromUtf8(wz_skirmish_test());
		warnIfMissing = true;
	}

	const bool bIsOnline = NetPlay.bComms && NetPlay.isHost;
	if (!PHYSFS_exists(ininame.toUtf8().c_str()))
	{
		if (warnIfMissing)
		{
			debug(LOG_ERROR, "Missing specified file: %s", ininame.toUtf8().c_str());
		}

		/* Just reset the players if config is not found and host is not started yet */
		if (!bIsOnline) {
			resetPlayerConfiguration();
		}

		return !warnIfMissing; // not treated as fatal failure unless warnIfMissing
	}
	WzConfig ini(ininame, WzConfig::ReadOnly);

	bool retVal = loadMapChallengeSettings(ini);

	/* Do not load player settings if we are already hosting an online match */
	if (!bIsOnline || forceLoadPlayers)
	{
		loadMapPlayerSettings(ini);
	}

	return retVal;
}

static void randomizeLimit(const char *name)
{
	int stat = getStructStatFromName(name);
	ASSERT_OR_RETURN(, stat >= 0, "Invalid struct stat name: %s", (name) ? name : "");
	if (rand() % 2 == 0)
	{
		asStructureStats[stat].upgrade[0].limit = asStructureStats[stat].base.limit;
	}
	else
	{
		asStructureStats[stat].upgrade[0].limit = 0;
	}
}

/* Generate random options */
void multiLobbyRandomizeOptions()
{
	RUN_ONLY_ON_SIDE(InGameSide::HOST_OR_SINGLEPLAYER)

	if (NetPlay.bComms && NetPlay.isHost && !canChangeMapOrRandomize())
	{
		return;
	}

	resetPlayerPositions();

	// Reset and randomize player positions, also to guard
	// against case where in the previous map some players
	// took slots, which aren't available anymore

	unsigned pos = repositionHumanSlots();

	// Fill with AIs if places remain
	for (int i = 0; i < current_numplayers; i++)
	{
		if (!isHumanPlayer(i) && !(game.mapHasScavengers && NetPlay.players[i].position == scavengerSlot()))
		{
			// Skip the scavenger slot
			if (game.mapHasScavengers && pos == scavengerSlot())
			{
				pos++;
			}
			NetPlay.players[i].position = pos;
			NETBroadcastPlayerInfo(i);
			pos++;
		}
	}

	// Randomize positions
	for (int i = 0; i < current_numplayers; i++)
	{
		SendPositionRequest(i, NetPlay.players[rand() % current_numplayers].position);
	}

	// Structure limits are simply 0 or max, only for NO_TANK, NO_CYBORG, NO_VTOL, NO_UPLINK, NO_LASSAT.
	if (!bLimiterLoaded || !asStructureStats)
	{
		auto& controller = ResourceLoadingController::instance();
		ResourceLoadingController::FramePolicy policy;
		policy.showLoadingScreen = true;
		if (runBlockingResourceLoad(resLoad(controller, "wrf/limiter_data.wrf", 503), policy))
		{
			bLimiterLoaded = true;
		}
	}
	resetLimits();
	for (int i = 0; i < static_cast<unsigned>(limitIcons.size()) - 1; ++i)	// skip last item, MPFLAGS_FORCELIMITS
	{
		randomizeLimit(limitIcons[i].stat);
	}
	if (rand() % 2 == 0)
	{
		ingame.flags |= MPFLAGS_FORCELIMITS;
	}
	else
	{
		ingame.flags &= ~MPFLAGS_FORCELIMITS;
	}
	createLimitSet();
	updateStructureDisabledFlags();

	// Game options
	if (!locked.scavengers && game.mapHasScavengers)
	{
		game.scavengers = static_cast<uint8_t>(static_cast<uint32_t>(rand()) % (static_cast<uint32_t>(SCAV_TYPE_MAX) + 1));
	}

	if (!locked.alliances)
	{
		game.alliance = static_cast<uint8_t>(static_cast<uint32_t>(rand()) % (static_cast<uint32_t>(ALLIANCE_TYPE_MAX) + 1));
	}
	if (!locked.power)
	{
		game.power = static_cast<uint32_t>(rand()) % (static_cast<uint32_t>(POWER_SETTING_MAX) + 1);
	}
	if (!locked.bases)
	{
		game.base = static_cast<uint8_t>(static_cast<uint32_t>(rand()) % (static_cast<uint32_t>(CAMP_TYPE_MAX) + 1));
	}

	game.techLevel = (static_cast<uint32_t>(rand()) % static_cast<uint32_t>(TECH_LEVEL_MAX)) + TECH_LEVEL_MIN;

	if (NetPlay.isHost)
	{
		resetReadyStatus(true);
	}

	refreshMultiplayerOptionsTitleUIIfActive();

	NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
}

void displayLobbyDisabledNotification()
{
	if (!hasNotificationsWithTag(LOBBY_DISABLED_TAG))
	{
		WZ_Notification notification;
		notification.duration = 0;
		notification.contentTitle = _("Multiplayer Lobby Support Unavailable");

		notification.contentText = _("Your client cannot connect to the mutiplayer lobby.");
		notification.contentText += "\n\n";
		notification.contentText += _("Please click the button below for more information on how to fix it.");

		std::string infoLink = NET_getLobbyDisabledInfoLinkURL();
		notification.action = WZ_Notification_Action(_("More Information"), [infoLink](const WZ_Notification&) {
			// Open the infoLink url
			wzAsyncExecOnMainThread([infoLink]{
				if (!openURLInBrowser(infoLink.c_str()))
				{
					debug(LOG_ERROR, "Failed to open url in browser: \"%s\"", infoLink.c_str());
				}
			});
		});
		notification.tag = LOBBY_DISABLED_TAG;

		addNotification(notification, WZ_Notification_Trigger::Immediate());
	}
}

bool WzMultiplayerOptionsTitleUI::startHost()
{
	debug(LOG_NET, "MULTIOP_HOST enabled");
	resetLobbyChangeVoteData();
	resetDataHash();
	resetReadyStatus(false);
	removeWildcards((char*)sPlayer);
	for (size_t i = 0; i < MAX_CONNECTED_PLAYERS; i++)
	{
		ingame.PingTimes[i] = 0;
		ingame.VerifiedIdentity[i] = false;
		ingame.LagCounter[i] = 0;
		ingame.DesyncCounter[i] = 0;
		ingame.lastSentPlayerDataCheck2[i].reset();
		ingame.muteChat[i] = false;
	}
	resetAllMultiOptionPrefValues();
	multiSyncResetAllChallenges();

	const bool bIsAutoHostOrAutoGame = getHostLaunch() == HostLaunch::Skirmish || getHostLaunch() == HostLaunch::Autohost;
	if (!hostCampaign((char*)game.name, (char*)sPlayer, spectatorHost, bIsAutoHostOrAutoGame, defaultOpenSpectatorSlots))
	{
		displayRoomSystemMessage(_("Sorry! Failed to host the game."));
		wz_command_interface_output("WZEVENT: hostingFailed\n");
		if (bIsAutoHostOrAutoGame && headlessGameMode())
		{
			wzQuit(1);
		}
		return false;
	}

	if (NET_getLobbyDisabled())
	{
		displayLobbyDisabledNotification();
	}

	updateInActualHostedLobby(true);
	ingame.localOptionsReceived = true;
	updateGameOptions();

	if (game.blindMode != BLIND_MODE::NONE)
	{
		printBlindModeHelpMessagesToConsole();
	}

	return true;
}

void WzMultiplayerOptionsTitleUI::leave()
{
	resetHostLaunch(); // Dont load the autohost file on subsequent hosts
	performedFirstStart = false; // Reset everything
	if (!challengeActive)
	{
		if (NetPlay.bComms && ingame.side == InGameSide::MULTIPLAYER_CLIENT && !NetPlay.isHost)
		{
			// remove a potential "allow" vote if we gracefully leave
			sendLobbyChangeVoteData(0);
		}
		NETGameLocked(false);		// reset status on a cancel
		if (!NetPlay.bComms && NetPlay.isHost)
		{
			// A skirmish's room was opened at once (start()): close it, so leaving goes back instead of opening a
			// new skirmish as a host's Close lobby does
			NETclose();
			ingame.localJoiningInProgress = false;
		}
		stopJoining(parent, ERROR_NOERROR);
	}
	else
	{
		NETclose();
		ingame.localJoiningInProgress = false;
		changeTitleUI(std::make_shared<WzChallengesTitleUI>(nullptr));
	}
}

bool WzMultiplayerOptionsTitleUI::getOption_SpectatorHost()
{
	return spectatorHost;
}

void WzMultiplayerOptionsTitleUI::setOption_SpectatorHost(bool value)
{
	spectatorHost = value;
	if (!spectatorHost)
	{
		// disable blind mode options (which are only available when spectator host)
		game.blindMode = BLIND_MODE::NONE;
	}
}

/* Start a multiplayer or skirmish game */
void startMultiplayerGame()
{
	ASSERT_HOST_ONLY(return);

	wz_command_interface_output("WZEVENT: startMultiplayerGame\n");
	debug(LOG_INFO, "startMultiplayerGame");

	cancelOrDismissNotificationsWithTag(LOBBY_DISABLED_TAG);
	cancelOrDismissNotificationIfTag([](const std::string& tag) {
		return (tag.rfind(SLOTTYPE_TAG_PREFIX, 0) == 0);
	});

	decideWRF();										// set up swrf & game.map
	bMultiPlayer = true;
	bMultiMessages = true;
	NETsetPlayerConnectionStatus(CONNECTIONSTATUS_NORMAL, NET_ALL_PLAYERS);  // reset disconnect conditions
	// With the Design Bay on screen, the loading screen opens as the title mode changes, with the Design Bay's last
	// frame as its backdrop
	const bool keepDesignBay = menuScene_UsesOffscreenPasses();
	if (!keepDesignBay)
	{
		initLoadingScreen(true);
	}
	if (NetPlay.isHost)
	{
		// This sets the limits to whatever the defaults are for the limiter screen
		// If host sets limits, then we do not need to do the following routine.
		if (!bLimiterLoaded)
		{
			debug(LOG_NET, "limiter was NOT activated, setting defaults");

			auto& controller = ResourceLoadingController::instance();
			ResourceLoadingController::FramePolicy policy;
			policy.showLoadingScreen = !keepDesignBay;
			if (!runBlockingResourceLoad(resLoad(controller, "wrf/limiter_data.wrf", 503), policy))
			{
				debug(LOG_INFO, "Unable to load limiter_data.");
			}
			else
			{
				bLimiterLoaded = true;
			}
		}
		else
		{
			debug(LOG_NET, "limiter was activated");
		}

		resetDataHash();	// need to reset it, since host's data has changed.
		createLimitSet();
		debug(LOG_NET, "sending our options to all clients");
		sendOptions();
		NEThaltJoining(true);						// stop new players entering.
		NETsessionsBeginGame();
		ingame.TimeEveryoneIsInGame = nullopt;
		ingame.cheatsLocked = getLockedOptions().cheats;
		ingame.endTime = nullopt;
		ingame.isAllPlayersDataOK = false;
		memset(&ingame.DataIntegrity, 0x0, sizeof(ingame.DataIntegrity));	//clear all player's array
		SendFireUp();								//bcast a fireup message
	}

	debug(LOG_NET, "title mode STARTGAME is set--Starting Game!");
	changeTitleMode(STARTGAME);

	if (NetPlay.isHost)
	{
		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::HostStartingGame);
	}
}

// ////////////////////////////////////////////////////////////////////////////
// Net message handling

void handleAutoReadyRequest()
{
	if (NetPlay.isHost)
	{
		return; // no-op for host (currently)
	}

	if (GetGameMode() == GS_NORMAL)
	{
		return; // don't bother sending anything - the game is starting / started...
	}

	bool desiredReadyState = NetPlay.players[selectedPlayer].ready;

	// Spectators should automatically become ready as soon as necessary files are downloaded
	// and not-ready when files remain to be downloaded
	if (NetPlay.players[selectedPlayer].isSpectator)
	{
		bool haveData = NET_getDownloadingWzFiles().empty();
		desiredReadyState = haveData;
	}

	if (desiredReadyState != NetPlay.players[selectedPlayer].ready)
	{
		// Automatically set ready status
		sendReadyRequest(selectedPlayer, desiredReadyState);
	}
}

void multiClearHostRequestMoveToPlayer(uint32_t playerIdx)
{
	ASSERT_OR_RETURN(, playerIdx < MAX_CONNECTED_PLAYERS, "Invalid playerIdx: %" PRIu32 "", playerIdx);
	if (!NetPlay.isHost) { return; }
	bHostRequestedMoveToPlayers[playerIdx] = false;
}

class WzHostLobbyOperationsInterface : public HostLobbyOperationsInterface
{
public:
	virtual ~WzHostLobbyOperationsInterface() { }

public:
	virtual bool changeTeam(uint32_t player, uint8_t team, uint32_t responsibleIdx) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
		ASSERT_OR_RETURN(false, team < MAX_PLAYERS, "Invalid team: %" PRIu8, team);
		if (locked.teams)
		{
			debug(LOG_INFO, "Unable to change team - teams are locked");
			return false;
		}
		if (NetPlay.players[player].team == team)
		{
			// no-op - nothing to do
			return true;
		}
		::changeTeam(player, team, responsibleIdx);
		resetReadyStatus(false, isBlindSimpleLobby(game.blindMode));
		return true;
	}
	virtual bool changePosition(uint32_t player, uint8_t position, uint32_t responsibleIdx) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
		ASSERT_OR_RETURN(false, position < game.maxPlayers, "Invalid position: %" PRIu8, position);
		if (locked.position)
		{
			debug(LOG_INFO, "Unable to change position - positions are locked");
			return false;
		}
		if (NetPlay.players[player].position == position)
		{
			// no-op request - nothing to do
			return true;
		}
		if (!::changePosition(player, position, responsibleIdx))
		{
			return false;
		}
		wz_command_interface_output_room_status_json(true);
		return true;
	}
	virtual bool changeBase(uint8_t baseValue) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, baseValue == CAMP_CLEAN || baseValue == CAMP_BASE || baseValue == CAMP_WALLS, "Invalid baseValue: %" PRIu8, baseValue);
		if (locked.bases)
		{
			debug(LOG_INFO, "Unable to change bases to %" PRIu8 " - bases are locked", baseValue);
			return false;
		}
		game.base = baseValue;
		resetReadyStatus(false);
		sendOptions();
		refreshMultiplayerOptionsTitleUIIfActive(); //refresh to see the proper tech level in the map name
		NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
		return true;
	}
	virtual bool changeAlliances(uint8_t allianceValue) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, allianceValue == NO_ALLIANCES || allianceValue == ALLIANCES || allianceValue == ALLIANCES_UNSHARED || allianceValue == ALLIANCES_TEAMS, "Invalid allianceValue: %" PRIu8, allianceValue);
		if (locked.alliances)
		{
			debug(LOG_INFO, "Unable to change alliances to %" PRIu8 " - alliances are locked", allianceValue);
			return false;
		}
		game.alliance = static_cast<AllianceType>(allianceValue);
		resetReadyStatus(false);
		netPlayersUpdated = true;
		sendOptions();
		refreshMultiplayerOptionsTitleUIIfActive(); //refresh to see the proper tech level in the map name
		NETsetLobbyConfigFlagsFields(game.alliance, game.techLevel, game.power, game.base);
		return true;
	}
	virtual bool changeScavengers(uint8_t scavsValue) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, scavsValue == NO_SCAVENGERS || scavsValue == SCAVENGERS || scavsValue == ULTIMATE_SCAVENGERS, "Invalid scavsValue: %" PRIu8, scavsValue);
		if (locked.scavengers)
		{
			debug(LOG_INFO, "Unable to change scavengers to %" PRIu8 " - scavengers are locked", scavsValue);
			return false;
		}
		game.scavengers = scavsValue;
		resetReadyStatus(false);
		netPlayersUpdated = true;
		sendOptions();
		refreshMultiplayerOptionsTitleUIIfActive(); //refresh to see the proper tech level in the map name
		return true;
	}
	virtual bool kickPlayer(uint32_t player, const char *reason, bool ban, uint32_t requester) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, player != NetPlay.hostPlayer, "Unable to kick the host");
		ASSERT_OR_RETURN(false, player < MAX_CONNECTED_PLAYERS, "Invalid player id: %" PRIu32, player);
		if (!NetPlay.players[player].allocated)
		{
			debug(LOG_INFO, "Unable to kick player: %" PRIu32 " - not a connected human player", player);
			return false;
		}
		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::KickingPlayer, (NetPlay.players[player].isSpectator) ? 1 : 0, player);
		::kickPlayer(player, reason, ERROR_KICKED, ban);
		resetReadyStatus(false, shouldSkipReadyResetOnPlayerJoinLeaveEvent());
		return true;
	}
	virtual bool changeHostChatPermissions(uint32_t player, bool freeChatEnabled) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, player != NetPlay.hostPlayer, "Unable to mute the host");
		ASSERT_OR_RETURN(false, player < MAX_CONNECTED_PLAYERS, "Invalid player id: %" PRIu32, player);
		if (!NetPlay.players[player].allocated)
		{
			debug(LOG_INFO, "Unable to mute / unmute player: %" PRIu32 " - not a connected human player", player);
			return false;
		}
		if (ingame.hostChatPermissions[player] == freeChatEnabled)
		{
			// no change - nothing to do
			return true;
		}
		ingame.hostChatPermissions[player] = freeChatEnabled;
		sendHostConfig();

		// other clients will automatically display a notice of the change, but display one locally for the host as well
		const char *pPlayerName = getPlayerName(player);
		std::string playerNameStr = (pPlayerName) ? pPlayerName : (std::string("[p") + std::to_string(player) + "]");
		std::string msg;
		if (freeChatEnabled)
		{
			msg = astringf(_("Host: Free chat enabled for: %s"), playerNameStr.c_str());
		}
		else
		{
			msg = astringf(_("Host: Free chat muted for: %s"), playerNameStr.c_str());
		}
		displayRoomSystemMessage(msg.c_str());

		if (wz_command_interface_enabled())
		{
			const auto& identity = getOutputPlayerIdentity(player);
			std::string playerPublicKeyB64 = identity.idText();
			std::string playerIdentityHash = identity.idHashString();
			std::string playerVerifiedStatus = (ingame.VerifiedIdentity[player]) ? "V" : "?";
			std::string playerName = getPlayerName(player);
			std::string playerNameB64 = base64Encode(std::vector<unsigned char>(playerName.begin(), playerName.end()));
			wz_command_interface_output("WZEVENT: hostChatPermissions=%s: %" PRIu32 " %" PRIu32 " %s %s %s %s %s %s\n", (freeChatEnabled) ? "Y" : "N", player, gameTime, playerPublicKeyB64.c_str(), playerIdentityHash.c_str(), playerVerifiedStatus.c_str(), playerNameB64.c_str(), NetPlay.players[player].IPtextAddress, wz_command_interface_old_id(identity).c_str());
		}

		return true;
	}
	virtual bool movePlayerToSpectators(uint32_t player) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, player != NetPlay.hostPlayer, "Unable to move the host");
		ASSERT_OR_RETURN(false, player < MAX_PLAYER_SLOTS, "Invalid player id: %" PRIu32, player);
		if (!isHumanPlayer(player))
		{
			debug(LOG_INFO, "Unable to move player: %" PRIu32 " - not a connected human player", player);
			return false;
		}
		auto newSpectatorIdx = NETmovePlayerToSpectatorOnlySlot(player, true);
		if (!newSpectatorIdx.has_value())
		{
			// failure is already logged by NETmovePlayerToSpectatorOnlySlot
			return false;
		}
		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::MovingPlayerToSpectators, 0, newSpectatorIdx);
		resetReadyStatus(true);		//reset and send notification to all clients
		return true;
	}
	virtual bool requestMoveSpectatorToPlayers(uint32_t player) override
	{
		ASSERT_HOST_ONLY(return false);
		ASSERT_OR_RETURN(false, player != NetPlay.hostPlayer, "Unable to move the host");
		ASSERT_OR_RETURN(false, player < MAX_CONNECTED_PLAYERS, "Invalid player id: %" PRIu32, player);
		if (!isHumanPlayer(player))
		{
			debug(LOG_INFO, "Unable to move player: %" PRIu32 " - not a connected human player", player);
			return false;
		}

		if (!NetPlay.players[player].isSpectator)
		{
			debug(LOG_INFO, "Unable to move to players: %" PRIu32 " (not a spectator)", player);
			return false;
		}

		// Ask the spectator if they are okay with a move from spectator -> player?
		SendPlayerSlotTypeRequest(player, false);

		sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::AskingSpectatorToMoveToPlayers, 0, player);
		return true;
	}
	virtual void quitGame(int exitCode) override
	{
		ASSERT_HOST_ONLY(return);
		wzAsyncExecOnMainThread([exitCode]() {
			auto psStrongMultiOptionsTitleUI = currentMultiOptionsTitleUI.lock();
			if (psStrongMultiOptionsTitleUI)
			{
				stopJoining(psStrongMultiOptionsTitleUI->getParentTitleUI(), ERROR_NOERROR);
			}
			wzQuit(exitCode);
		});
	}
};

static WzHostLobbyOperationsInterface cmdInterface;

bool multiLobbyHostSetFreeChat(uint32_t player, bool freeChatEnabled)
{
	return cmdInterface.changeHostChatPermissions(player, freeChatEnabled);
}

static int getBoundedMinAutostartPlayerCount()
{
	int minAutoStartPlayerCount = min_autostart_player_count();
	if (minAutoStartPlayerCount <= 0)
	{
		// there is no minimum configured
		return -1;
	}
	int numAIPlayers = 0;
	int maxPlayerSlots = 0;
	for (int j = 0; j < MAX_PLAYERS; j++)
	{
		if ((NetPlay.players[j].allocated || NetPlay.players[j].ai == AI_OPEN) && NetPlay.players[j].position < game.maxPlayers)
		{
			maxPlayerSlots++;
		}
		else if (!NetPlay.players[j].allocated && NetPlay.players[j].ai >= 0)
		{
			numAIPlayers++;
		}
	}
	if (minAutoStartPlayerCount > maxPlayerSlots)
	{
		debug(LOG_WARNING, "startplayers (%d) exceeds maxPlayerSlots (%d) - using the latter; (game.maxPlayers: %" PRIu8 ", # ai players: %d)", minAutoStartPlayerCount, maxPlayerSlots, game.maxPlayers, numAIPlayers);
		minAutoStartPlayerCount = maxPlayerSlots;
	}

	return minAutoStartPlayerCount;
}

optional<KickRedirectInfo> parseKickRedirectInfo(const std::string& redirectString, const std::string& currHostAddress)
{
	// Parse the redirect string (should be a valid json object containing an array of connection descriptions and other connection options)
	KickRedirectInfo redirectInfo;
	try {
		auto obj = nlohmann::json::parse(redirectString);
		redirectInfo = obj.get<KickRedirectInfo>();
	}
	catch (const std::exception&) {
		debug(LOG_ERROR, "Invalid redirect string - could not be processed: %s", redirectString.c_str());
		return nullopt;
	}

	// Process & verify the connection descriptions
	for (auto& conn : redirectInfo.connList)
	{
		if (conn.host.empty() || conn.host == "=")
		{
			// replace with the same host's address
			conn.host = currHostAddress;
		}
	}
	redirectInfo.connList.erase(std::remove_if(redirectInfo.connList.begin(), redirectInfo.connList.end(), [&currHostAddress](const JoinConnectionDescription& desc) {
		return desc.host != currHostAddress || desc.port <= 1024;
	}), redirectInfo.connList.end());

	return redirectInfo;
}

void WzMultiplayerOptionsTitleUI::handleKickRedirect(uint8_t kickerPlayerIdx, const std::string& redirectString)
{
	ASSERT_OR_RETURN(, !NetPlay.isHost, "Host shouldn't be processing kick redirect");
	ASSERT_OR_RETURN(, (GetGameMode() != GS_NORMAL), "Game must not be started");

	if (kickerPlayerIdx < NetPlay.players.size())
	{
		ActivityManager::instance().wasKickedByPlayer(NetPlay.players[kickerPlayerIdx], ERROR_REDIRECT, redirectString);
	}

	// Get the info for the host we're currently connected to
	auto optCurrHostAddress = NET_getCurrentHostTextAddress();
	IdentityId hostId = getVerifiedJoinIdentity(NetPlay.hostPlayer).id();
	const WzString hostName = WzString::fromUtf8(getPlayerName(NetPlay.hostPlayer));

	if (!optCurrHostAddress.has_value())
	{
		debug(LOG_ERROR, "Unable to get current host's address?");
		stopJoining(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("Unable to handle host redirect")), parent), ERROR_REDIRECT);
		return;
	}

	// Parse the redirect string (should be a valid json object containing an array of connection descriptions and other connection options)
	auto redirectInfo = parseKickRedirectInfo(redirectString, optCurrHostAddress.value());
	if (!redirectInfo.has_value())
	{
		debug(LOG_ERROR, "Unable to parse kick redirect info");
		stopJoining(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("Unable to process redirect")), parent), ERROR_REDIRECT);
		return;
	}
	if (redirectInfo->connList.empty())
	{
		// No valid connection descriptions!
		debug(LOG_ERROR, "No valid connection descriptions in redirect: %s", redirectString.c_str());
		stopJoining(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("Unable to process redirect")), parent), ERROR_REDIRECT);
		return;
	}

	// Stop current joining
	stopJoining(parent, ERROR_REDIRECT);

	// Attempt a redirect join
	ExpectedHostProperties expectedHostProps;
	expectedHostProps.hostId = hostId;
	expectedHostProps.gamePassword = redirectInfo->gamePassword;
	if (!startJoinRedirectAttempt(sPlayer, redirectInfo->connList, redirectInfo->asSpectator, expectedHostProps, hostName))
	{
		// Display a message box about being kicked, and unable to rejoin
		debug(LOG_INFO, "startJoinRedirectAttempt failed");
		changeTitleUI(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("Unable to process repeated or invalid redirects")), parent));
	}
}

WzMultiplayerOptionsTitleUI::MultiMessagesResult WzMultiplayerOptionsTitleUI::frontendMultiMessages(bool running)
{
	NETQUEUE queue;
	uint8_t type;
	bool ignoredMessage = false;

	while (NETrecvNet(&queue, &type))
	{
		if (!shouldProcessMessage(queue, type))
		{
			continue;
		}

		// Copy the message to the global one used by the new NET API
		switch (type)
		{
		case NET_FILE_REQUESTED:
			recvMapFileRequested(queue);
			break;

		case NET_FILE_PAYLOAD:
			{
				if (NetPlay.hostPlayer != queue.index)
				{
					HandleBadParam("NET_FILE_PAYLOAD given incorrect params.", 255, queue.index);
					ignoredMessage = true;
					break;
				}

				bool done = recvMapFileData(queue);
				if (done)
				{
					refreshMultiplayerOptionsTitleUIIfActive(); //refresh to see the proper tech level in the map name
				}
				// spectators should automatically become ready as soon as necessary files are downloaded
				// and not-ready when files remain to be downloaded
				handleAutoReadyRequest();
				break;
			}

		case NET_FILE_CANCELLED:
			{
				ASSERT_HOST_ONLY(break);

				Sha256 hash;
				hash.setZero();

				auto r = NETbeginDecode(queue, NET_FILE_CANCELLED);
				NETbin(r, hash.bytes, hash.Bytes);
				NETend(r);

				debug(LOG_WARNING, "Received file cancel request from player %u, they weren't expecting the file.", queue.index);
				auto &pWzFiles = NetPlay.players[queue.index].wzFiles;
				if (pWzFiles == nullptr)
				{
					ASSERT(false, "Null wzFiles (player: %" PRIu8 ")", queue.index);
					break;
				}
				auto &wzFiles = *pWzFiles;
				wzFiles.erase(std::remove_if(wzFiles.begin(), wzFiles.end(), [&](WZFile const &file) { return file.hash == hash; }), wzFiles.end());
			}
			break;

		case NET_OPTIONS:					// incoming options file.
		{
			if (NetPlay.hostPlayer != queue.index)
			{
				HandleBadParam("NET_OPTIONS should be sent by host", 255, queue.index);
				ignoredMessage = true;
				break;
			}
			if (!recvOptions(queue))
			{
				// supplied NET_OPTIONS are not valid
				stopJoining(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("Host supplied invalid options")), parent), ERROR_INVALID);
				return MultiMessagesResult::StoppedJoining;
			}
			updateInActualHostedLobby(true);
			ingame.localOptionsReceived = true;

			handleAutoReadyRequest();

			updateGameOptions();
			break;
		}

		case NET_HOST_CONFIG:
		{
			if (NetPlay.hostPlayer != queue.index)
			{
				HandleBadParam("NET_HOST_CONFIG should be sent by host", 255, queue.index);
				ignoredMessage = true;
				break;
			}
			if (!recvHostConfig(queue))
			{
				// supplied NET_HOST_CONFIG is not valid
				stopJoining(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("Host supplied invalid host config")), parent), ERROR_INVALID);
				return MultiMessagesResult::StoppedJoining;
			}
			updateGameOptions();
			break;
		}

		case NET_COLOURREQUEST:
			if (multiplayIsStartingGame())
			{
				debug(LOG_NET, "Ignoring %s while the game is starting", messageTypeToString(type));
				break;
			}
			recvColourRequest(queue);
			break;

		case NET_FACTIONREQUEST:
			if (multiplayIsStartingGame())
			{
				debug(LOG_NET, "Ignoring %s while the game is starting", messageTypeToString(type));
				break;
			}
			recvFactionRequest(queue);
			break;

		case NET_POSITIONREQUEST:
			if (multiplayIsStartingGame())
			{
				debug(LOG_NET, "Ignoring %s while the game is starting", messageTypeToString(type));
				break;
			}
			recvPositionRequest(queue);
			break;

		case NET_TEAMREQUEST:
			if (multiplayIsStartingGame())
			{
				debug(LOG_NET, "Ignoring %s while the game is starting", messageTypeToString(type));
				break;
			}
			recvTeamRequest(queue);
			break;

		case NET_READY_REQUEST:
			{
				if (multiplayIsStartingGame())
				{
					debug(LOG_NET, "Ignoring %s while the game is starting", messageTypeToString(type));
					break;
				}
				const bool readyStatusChanged = recvReadyRequest(queue);

				// If hosting and game not yet started, try to start the game if everyone is ready.
				if (NetPlay.isHost && multiplayPlayersReady())
				{
					if (!multiplayLacksEnoughPlayersToAutostart())
					{
						startMultiplayerGame();

						// Start the game before processing more messages.
						// (startMultiplayerGame transitions to new TitleUI)
						NETpop(queue);
						return MultiMessagesResult::StoppedJoining;
					}
					else
					{
						int minAutoStartPlayerCount = getBoundedMinAutostartPlayerCount();
						static optional<std::chrono::steady_clock::time_point> lastMinPlayersNotice;
						const auto now = std::chrono::steady_clock::now();
						if (minAutoStartPlayerCount > 0 && readyStatusChanged
							&& (!lastMinPlayersNotice.has_value() || now - lastMinPlayersNotice.value() >= std::chrono::seconds(10)))
						{
							lastMinPlayersNotice = now;
							sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context::MinPlayersToStart, minAutoStartPlayerCount);
						}
					}
				}
				break;
			}

		case NET_PING:						// diagnostic ping msg.
			recvPing(queue);
			break;

		case NET_PLAYER_DROPPED:		// remote player got disconnected
			{
				uint32_t player_id = MAX_CONNECTED_PLAYERS;

				auto r = NETbeginDecode(queue, NET_PLAYER_DROPPED);
				{
					NETuint32_t(r, player_id);
				}
				NETend(r);

				if (player_id >= MAX_CONNECTED_PLAYERS)
				{
					debug(LOG_INFO, "** player %u has dropped - huh?", player_id);
					break;
				}

				if (queue.index != NetPlay.hostPlayer)
				{
					HandleBadParam("NET_PLAYER_DROPPED given incorrect params.", player_id, queue.index);
					break;
				}

				resetReadyStatus(false, shouldSkipReadyResetOnPlayerJoinLeaveEvent());

				debug(LOG_INFO, "** player %u has dropped!", player_id);

				MultiPlayerLeave(player_id);		// get rid of their stuff
				NET_InitPlayer(player_id, false);           // sets index player's array to false
				NETsetPlayerConnectionStatus(CONNECTIONSTATUS_PLAYER_DROPPED, player_id);
				if (player_id < MAX_PLAYERS)
				{
					resetLobbyChangePlayerVote(player_id);
				}
				resetMultiOptionPrefValues(player_id);
				ActivityManager::instance().updateMultiplayGameData(game, ingame, NETGameIsLocked());
				if (player_id == NetPlay.hostPlayer || player_id == selectedPlayer)	// if host quits or we quit, abort out
				{
					stopJoining(parent, ERROR_NOERROR);
				}
				updateGameOptions();
				break;
			}
		case NET_FIREUP:					// campaign game started.. can fire the whole shebang up...
			cancelOrDismissVoteNotifications(); // don't need vote notifications anymore
			cancelOrDismissNotificationsWithTag(LOBBY_DISABLED_TAG);
			cancelOrDismissNotificationIfTag([](const std::string& tag) {
				return (tag.rfind(SLOTTYPE_TAG_PREFIX, 0) == 0);
			});
			if (NetPlay.hostPlayer != queue.index)
			{
				HandleBadParam("NET_FIREUP given incorrect params.", 255, queue.index);
				break;
			}
			debug(LOG_INFO, "NET_FIREUP was received ...");
			if (ingame.localOptionsReceived)
			{
				uint32_t randomSeed = 0;
				auto r = NETbeginDecode(queue, NET_FIREUP);
				NETuint32_t(r, randomSeed);
				NETend(r);

				saveMultiOptionPrefValues(sPlayer, selectedPlayer); // persist any changes to multioption preferences

				gameSRand(randomSeed);  // Set the seed for the synchronised random number generator, using the seed given by the host.

				debug(LOG_NET, "& local Options Received (MP game)");
				ingame.TimeEveryoneIsInGame = nullopt;			// reset time
				ingame.cheatsLocked = getLockedOptions().cheats;
				ingame.endTime = nullopt;
				resetDataHash();
				decideWRF();

				bMultiPlayer = true;
				bMultiMessages = true;
				NETsessionsBeginGame();
				changeTitleMode(STARTGAME);

				// Start the game before processing more messages.
				NETpop(queue);
				return MultiMessagesResult::StoppedJoining;
			}
			ASSERT(false, "NET_FIREUP was received, but !ingame.localOptionsReceived.");
			break;

		case NET_KICK:						// player is forcing someone to leave
			{
				uint32_t player_id = MAX_CONNECTED_PLAYERS;
				char reason[MAX_KICK_REASON];
				LOBBY_ERROR_TYPES KICK_TYPE = ERROR_NOERROR;

				auto r = NETbeginDecode(queue, NET_KICK);
				NETuint32_t(r, player_id);
				NETstring(r, reason, MAX_KICK_REASON);
				NETenum(r, KICK_TYPE, ERROR_REDIRECT);
				NETend(r);

				if (player_id >= MAX_CONNECTED_PLAYERS)
				{
					if (recordInvalidMessage(queue.index, NET_KICK))
					{
						debug(LOG_INFO, "NET_KICK message from %" PRIu8 " with invalid player_id: (%" PRIu32") - further ones will not be logged", queue.index, player_id);
					}
					break;
				}

				if (player_id < MAX_PLAYERS && queue.index == NetPlay.hostPlayer)
				{
					resetLobbyChangePlayerVote(player_id);
				}

				if (player_id == NetPlay.hostPlayer)
				{
					char buf[250] = {'\0'};

					ssprintf(buf, "*Player %d (%s : %s) tried to kick %u", (int) queue.index, getPlayerName(queue.index, true), NetPlay.players[queue.index].IPtextAddress, player_id);
					NETlogEntry(buf, SYNC_FLAG, 0);
					debug(LOG_ERROR, "%s", buf);
					if (NetPlay.isHost)
					{
						NETplayerKicked((unsigned int) queue.index);
					}
					break;
				}

				if (selectedPlayer == player_id)	// we've been told to leave.
				{
					std::string kickReasonStr = reason;
					if (KICK_TYPE != ERROR_REDIRECT)
					{
						// normal kick
						size_t maxLinePos = nthOccurrenceOfChar(kickReasonStr, '\n', 10);
						if (maxLinePos != std::string::npos)
						{
							kickReasonStr = kickReasonStr.substr(0, maxLinePos);
						}
						const auto next = makeLobbyLeftTitleUI(parent, LobbyLeftReason::Kicked, WzString(_("You have been kicked: ")), WzString::fromUtf8(kickReasonStr));
						stopJoining(next, KICK_TYPE);
						debug(LOG_INFO, "You have been kicked, because %s ", kickReasonStr.c_str());
						if (next != parent)
						{
							// (the Multiplayer screen says it in a dialog)
							displayKickReasonPopup(kickReasonStr.c_str());
						}
						ActivityManager::instance().wasKickedByPlayer(NetPlay.players[queue.index], KICK_TYPE, reason);
					}
					else
					{
						// kick_redirect
						// (the kickReasonStr is expected to be a formatted string)
						NETpop(queue);
						handleKickRedirect(queue.index, kickReasonStr);
						return MultiMessagesResult::StoppedJoining;
					}
				}
				else if (!NetPlay.isHost)
				{
					NETplayerKicked(player_id, KICK_TYPE == ERROR_REDIRECT);
				}
				break;
			}
		case NET_HOST_DROPPED:
		{
			auto r = NETbeginDecode(queue, NET_HOST_DROPPED);
			NETend(r);
			if (queue.index != NetPlay.hostPlayer)
			{
				if (recordInvalidMessage(queue.index, NET_HOST_DROPPED))
				{
					debug(LOG_INFO, "Ignoring NET_HOST_DROPPED from %d - further ones will not be logged", (int)queue.index);
				}
				break;
			}
			stopJoining(makeLobbyLeftTitleUI(parent, LobbyLeftReason::HostQuit, WzString(_("Connection lost:")), WzString(_("No connection to host."))), ERROR_HOSTDROPPED);
			debug(LOG_NET, "The host has quit!");
			break;
		}
		case NET_TEXTMSG:					// Chat message
			if (ingame.localOptionsReceived)
			{
				NetworkTextMessage message;
				if (message.receive(queue)) {

					bool isHostFreeText = (message.sender < 0);
					if (isHostFreeText)
					{
						message.sender = NetPlay.hostPlayer;
					}

					bool displayedMessage = false;
					const bool hidden = isHostFreeText ? shouldHideHostFreeText() : shouldHideFreeChatFrom(message.sender);
					if (!hidden && (isHostFreeText || !playerSpamMutedUntil(message.sender).has_value()))
					{
						displayRoomMessage(buildMessage(message.sender, message.text));
						audio_PlayTrack(FE_AUDIO_MESSAGEEND);
						displayedMessage = true;
						if (!isHostFreeText)
						{
							recordPlayerMessageSent(message.sender);
						}
					}

					bool isLobbySlashCommand = false;
					const bool senderIsAdmin = isHostFreeText || lobbyCommandSenderHasAdminPrivs(static_cast<uint32_t>(message.sender));
					if (lobby_slashcommands_enabled() && (senderIsAdmin || !playerSpamMutedUntil(message.sender).has_value()))
					{
						isLobbySlashCommand = processChatLobbySlashCommands(message, cmdInterface);
						if (isLobbySlashCommand && !displayedMessage)
						{
							if (!senderIsAdmin)
							{
								recordPlayerMessageSent(message.sender);
							}
							// display it anyway, even though user is muted, because it was a processed slash command
							displayRoomMessage(buildMessage(message.sender, message.text));
							audio_PlayTrack(FE_AUDIO_MESSAGEEND);
							displayedMessage = true;
						}
					}
					if (hidden && !displayedMessage)
					{
						noteHiddenFreeChat(static_cast<uint32_t>(message.sender)); // (the chat counts what it didn't show)
					}

					if (!isLobbySlashCommand)
					{
						cmdInterfaceLogChatMsg(message, "WZCHATLOB");
					}
				}
			}
			break;

		case NET_QUICK_CHAT_MSG:
			if (ingame.localOptionsReceived)
			{
				recvQuickChat(queue);
			}
			break;

		case NET_VOTE:
			if (NetPlay.isHost && ingame.localOptionsReceived)
			{
				if (recvVote(queue, true))
				{
					refreshMultiplayerOptionsTitleUIIfActive();
				}
			}
			break;

		case NET_VOTE_REQUEST:
			if (!NetPlay.isHost && !NetPlay.players[selectedPlayer].isSpectator)
			{
				recvVoteRequest(queue);
			}
			break;

		case NET_LOBBY_STATUS_REQUEST:
			recvLobbyPresenceRequest(queue);
			break;

		case NET_ADMIN_ACTION_REQUEST:
			if (multiplayIsStartingGame())
			{
				debug(LOG_NET, "Ignoring %s while the game is starting", messageTypeToString(type));
				break;
			}
			recvLobbyAdminActionRequest(queue);
			break;

		case NET_PLAYER_SLOTTYPE_REQUEST:
			{
				// Note: Because this may trigger a player index + queue swap,
				// it handles NETpop(queue) itself and we must immediately continue to the next loop iteration
				// i.e. Don't use `queue` after recvPlayerSlotTypeRequestAndPop is called
				recvPlayerSlotTypeRequestAndPop(*this, queue);
				continue; // loop for next queue that has a message
			}
		case NET_PLAYER_SWAP_INDEX:
			{
				auto result = recvSwapPlayerIndexes(queue, parent);
				if (result != SwapPlayerIndexesResult::SUCCESS)
				{
					ignoredMessage = true;
					if (result == SwapPlayerIndexesResult::ERROR_HOST_MADE_US_PLAYER_WITHOUT_PERMISSION)
					{
						// Leave the badly behaved (likely modified) host!
						sendRoomChatMessage(_("The host moved me to Players, but I never gave permission for this change. Bye!"));
						debug(LOG_INFO, "Leaving game because host moved us to Players, but we never gave permission.");
						stopJoining(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Disconnected from host:")), WzString(_("The host tried to move us to Players, but we never gave permission.")), parent), ERROR_HOSTDROPPED);
						return MultiMessagesResult::StoppedJoining;
					}
				}
				break;
			}

		// Note: NET_PLAYER_SWAP_INDEX_ACK is handled in netplay

		default:
			ignoredMessage = true;
			break;
		}

		if (ignoredMessage)
		{
			if (recordInvalidMessage(queue.index, type))
			{
				debug(LOG_INFO, "Didn't handle %s message from %d - further ones will not be logged", messageTypeToString(type), (int)queue.index);
			}
			ignoredMessage = false;
		}

		NETpop(queue);
	}

	multiSyncSendPendingPingReplies();

	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	autoLagKickRoutine(now);
	autoLobbyNotReadyKickRoutine(now);

	return MultiMessagesResult::Continue;
}

TITLECODE WzMultiplayerOptionsTitleUI::run()
{
	static UDWORD	lastrefresh = 0;
	PLAYERSTATS		playerStats;

	bool isHeadless = headlessGameMode();

	if (frontendMultiMessages(true) == MultiMessagesResult::StoppedJoining)
	{
		// shortcut any further processing - stopped joining, this title UI is about to go away
		return TITLECODE_CONTINUE;
	}
	if (NetPlay.isHost)
	{
		// send it for each player that needs it
		sendMap();
	}

	// update boxes?
	if (netPlayersUpdated || (NetPlay.isHost && mouseDown(MOUSE_LMB) && gameTime - lastrefresh > 500))
	{
		netPlayersUpdated = false;
		lastrefresh = gameTime;
		if ((NetPlay.isHost || ingame.localJoiningInProgress) && !isHeadless)
		{
			multiLobbyRequestMapPreview();
			updatePlayers();
		}
	}


	// update pings if far enough into the game
	if (ingame.localOptionsReceived && ingame.localJoiningInProgress)
	{
		sendPing();
	}

	// console message history handling
	while (getNumberConsoleMessages() > getConsoleLineInfo())
	{
		removeTopConsoleMessage();
	}
	updateConsoleMessages();								// run the chatbox

	// widget handling

	if (isHeadless)
	{
		return TITLECODE_CONTINUE; // shortcut everything after this in headless mode
	}

	widgRunScreen(psWScreen);

	if (!NetPlay.isHostAlive && ingame.side == InGameSide::MULTIPLAYER_CLIENT)
	{
		cancelOrDismissVoteNotifications();
		cancelOrDismissNotificationsWithTag(LOBBY_DISABLED_TAG);
		cancelOrDismissNotificationIfTag([](const std::string& tag) {
			return (tag.rfind(SLOTTYPE_TAG_PREFIX, 0) == 0);
		});
		stopJoining(makeLobbyLeftTitleUI(parent, LobbyLeftReason::HostQuit, WzString(_("Connection lost:")), WzString(_("The host has quit."))), ERROR_HOSTDROPPED);
		pie_LoadBackDrop(SCREEN_RANDOMBDROP);
	}

	return TITLECODE_CONTINUE;
}

void WzMultiplayerOptionsTitleUI::render()
{
	widgDisplayScreen(psWScreen);									// show the widgets currently running
}

WzMultiplayerOptionsTitleUI::WzMultiplayerOptionsTitleUI(std::shared_ptr<WzTitleUI> parent)
	: parent(parent)
{
}

WzMultiplayerOptionsTitleUI::~WzMultiplayerOptionsTitleUI()
{
	dropLobbyScreen();
	bInActualHostedLobby = false; // don't bother calling updateInActualHostedLobby here because we're destroying everything
}

void WzMultiplayerOptionsTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
}

static void printHostHelpMessagesToConsole()
{
	char buf[512] = { '\0' };
	if (challengeActive)
	{
		ssprintf(buf, "%s", _("Hit the ready box to begin your challenge!"));
		displayRoomNotifyMessage(buf);
	}
	else if (!NetPlay.isHost)
	{
		ssprintf(buf, "%s", _("Press the start hosting button to begin hosting a game."));
		displayRoomNotifyMessage(buf);
	}
	if (NetPlay.bComms)
	{
		if (NetPlay.isPortMappingEnabled)
		{
			if (!ipv4MappingRequest)
			{
				return;
			}
			switch (PortMappingManager::instance().get_status(ipv4MappingRequest))
			{
			// rely on callbacks / output in NETaddRedirects() for everything except pending
			case PortMappingDiscoveryStatus::IN_PROGRESS:
				ssprintf(buf, "%s", _("Port mapping creation is in progress..."));
				displayRoomNotifyMessage(buf);
				break;
			default:
				break;
			};
		}
		else
		{
			ssprintf(buf, _("Port mapping disabled by user. Autoconfig of port %d will not happen."), NETgetGameserverPort());
			displayRoomNotifyMessage(buf);
		}
	}
}

void printBlindModeHelpMessagesToConsole()
{
	if (game.blindMode == BLIND_MODE::NONE)
	{
		return;
	}

	WzString blindLobbyMessage;
	if (game.blindMode >= BLIND_MODE::BLIND_GAME)
	{
		blindLobbyMessage = _("BLIND GAME NOTICE:");
		blindLobbyMessage += "\n- ";
		blindLobbyMessage += _("Player names will not be visible to other players (until the game is over)");
	}
	else
	{
		blindLobbyMessage = _("BLIND LOBBY NOTICE:");
		blindLobbyMessage += "\n- ";
		blindLobbyMessage += _("Player names will not be visible to other players (until the game has started)");
	}
	if (NetPlay.hostPlayer < MAX_PLAYERS)
	{
		blindLobbyMessage += "\n- ";
		blindLobbyMessage += _("IMPORTANT: The host is a player, and can see and configure other players (!)");
	}
	else
	{
		blindLobbyMessage += "\n- ";
		blindLobbyMessage += _("The host is a spectator, and can see player identities and configure players / teams");
	}
	displayRoomNotifyMessage(blindLobbyMessage.toUtf8().c_str());
	if (selectedPlayer < MAX_PLAYERS)
	{
		std::string blindLobbyCodenameMessage = "- ";
		blindLobbyCodenameMessage += astringf(_("You have been assigned the codename: \"%s\""), getPlayerGenericName(selectedPlayer));
		displayRoomNotifyMessage(blindLobbyCodenameMessage.c_str());
	}
}

void calcBackdropLayoutForMultiplayerOptionsTitleUI(WIDGET *psWidget)
{
	auto height = screenHeight - 80;
	CLIP(height, HIDDEN_FRONTEND_HEIGHT, HIDDEN_FRONTEND_WIDTH);

	psWidget->setGeometry(
		((screenWidth - HIDDEN_FRONTEND_WIDTH) / 2),
		((screenHeight - height) / 2),
		HIDDEN_FRONTEND_WIDTH - 1,
		height
	);
}

#if defined(__GNUC__) && !defined(__INTEL_COMPILER) && !defined(__clang__) && (12 <= __GNUC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wstringop-overflow" // Ignore on GCC 12+`
#endif

void WzMultiplayerOptionsTitleUI::start()
{
	const bool bReenter = performedFirstStart;
	performedFirstStart = true;
	netPlayersUpdated = true;

	addBackdrop();
	makeLobbyScreen(bReenter);

	/* Entering the first time */
	if (!bReenter)
	{
		currentMultiOptionsTitleUI = std::dynamic_pointer_cast<WzMultiplayerOptionsTitleUI>(shared_from_this());
		bRequestedSelfMoveToPlayers = false;
		bHostRequestedMoveToPlayers.assign(MAX_CONNECTED_PLAYERS, false);
		initKnownPlayers();
		knownPlayersBeginMeeting();
		resetPlayerConfiguration(true);
		memset(&locked, 0, sizeof(locked));
		if (ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
		{
			spectatorHost = false;
			game.blindMode = BLIND_MODE::NONE;
			setDesiredUnitLimitSetting(war_getMPUnitLimitSetting());
		}
		defaultOpenSpectatorSlots = war_getMPopenSpectatorSlots();
		if (!loadMapChallengeAndPlayerSettings(true))
		{
			if (challengeActive)
			{
				changeTitleUI(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Failed to load challenge:")), WzString(_("Failed to load the challenge's map or config")), parent));
				return;
			}
			if (getHostLaunch() == HostLaunch::Autohost)
			{
				changeTitleUI(std::make_shared<WzMsgBoxTitleUI>(WzString(_("Failed to process autohost config:")), WzString::format(_("Failed to load the autohost map or config from: %s"), wz_skirmish_test().c_str()), parent));
				resetHostLaunch(); // Don't load the autohost file on subsequent hosts
				return;
			}
			// otherwise, treat as non-fatal...
		}
		game.isMapMod = false;
		game.isRandom = false;
		game.mapHasScavengers = true; // FIXME, should default to false

		const std::string notificationIdentifierPrefix = SLOTTYPE_NOTIFICATION_ID_PREFIX;
		removeNotificationPreferencesIf([&notificationIdentifierPrefix](const std::string &uniqueNotificationIdentifier) -> bool {
			bool hasPrefix = (strncmp(uniqueNotificationIdentifier.c_str(), notificationIdentifierPrefix.c_str(), notificationIdentifierPrefix.size()) == 0);
			return hasPrefix;
		});

		ingame.localOptionsReceived = false;

		if (NetPlay.bComms && ingame.side == InGameSide::HOST_OR_SINGLEPLAYER)
		{
			getCoreDataModifiedCheck([](const CoreDataCheckResult& result) {
				if (!result.checkPerformed || result.modifiedArchives.empty())
				{
					return;
				}
				std::string archiveNames;
				for (const auto& name : result.modifiedArchives)
				{
					if (!archiveNames.empty())
					{
						archiveNames += ", ";
					}
					archiveNames += name;
				}
				std::string message = astringf(_("WARNING: Your core data files are modified (%s)."), archiveNames.c_str());
				message += "\n";
				message += _("These changes are not distributed to other players, and will likely cause desyncs.");
				message += "\n";
				message += _("Package changes as a mod instead.");
				displayRoomSystemMessage(message.c_str());
			});
		}

		PLAYERSTATS	playerStats;

		loadMultiStats((char*)sPlayer, &playerStats);
		setMultiStats(selectedPlayer, playerStats); // so that the identity is cached, if changing name

		/* Entering the first time with challenge, immediately start the host */
		if (challengeActive)
		{
			if (!startHost())
			{
				debug(LOG_ERROR, "Failed to host the challenge.");
				return;
			}
		}
		else if (!NetPlay.bComms && ingame.side == InGameSide::HOST_OR_SINGLEPLAYER && !headlessGameMode())
		{
			// A skirmish's room is only this computer: open it at once, so the players show
			startHost();
		}
	}

	multiLobbyRequestMapPreview();

	const bool hostOrSingle = ingame.side == InGameSide::HOST_OR_SINGLEPLAYER;
	/* Re-entering or entering without a challenge */
	if ((bReenter || !challengeActive) && hostOrSingle)
	{
		printHostHelpMessagesToConsole();
	}
	if (!bReenter && challengeActive && hostOrSingle)
	{
		printHostHelpMessagesToConsole(); // Print the challenge text the first time
	}
	if (!bReenter && game.blindMode != BLIND_MODE::NONE && ingame.side == InGameSide::MULTIPLAYER_CLIENT)
	{
		printBlindModeHelpMessagesToConsole();
	}

	/* Reset structure limits if we are entering the first time or if we have a challenge */
	if (!bReenter || challengeActive)
	{
		resetLimits();
		ingame.flags &= ~MPFLAGS_FORCELIMITS;
		createLimitSet(); // should effectively just free it
		updateStructureDisabledFlags();
		updateGameOptions();
	}

	// (it was made before the room was set up above, ex. a challenge's players)
	if (lobbyScreen)
	{
		lobbyScreen->readRoom();
	}

	if (autogame_enabled() || getHostLaunch() == HostLaunch::Autohost)
	{
		if (!ingame.localJoiningInProgress)
		{
			startHost();
		}
		if (!getHostLaunchStartNotReady())
		{
			sendReadyRequest(selectedPlayer, true);
		}
		if (getHostLaunch() == HostLaunch::Skirmish)
		{
			startMultiplayerGame();
			// reset flag in case people dropped/quit on join screen
			NETsetPlayerConnectionStatus(CONNECTIONSTATUS_NORMAL, NET_ALL_PLAYERS);
		}
	}
}

#if defined(__GNUC__) && !defined(__INTEL_COMPILER) && !defined(__clang__) && (12 <= __GNUC__)
# pragma GCC diagnostic pop
#endif

void WzMultiplayerOptionsTitleUI::makeLobbyScreen(bool bReenter)
{
	dropLobbyScreen();
	if (!bReenter)
	{
		LobbyChat::clearHistory();
	}
	if (headlessGameMode())
	{
		return; // (nobody would see it: no screen, rows or chat to keep up)
	}

	std::weak_ptr<WzMultiplayerOptionsTitleUI> weakSelf = std::static_pointer_cast<WzMultiplayerOptionsTitleUI>(shared_from_this());
	LobbyScreenActions actions;
	actions.leave = [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->leave();
		}
	};
	actions.startHosting = [weakSelf]() {
		auto self = weakSelf.lock();
		if (!self || !LobbyRules::canStartHosting(currentLobbyRulesState()))
		{
			return false;
		}
		return self->startHost();
	};
	actions.changeMap = [weakSelf]() {
		auto self = weakSelf.lock();
		if (self && LobbyRules::canChangeOption(currentLobbyRulesState(), LobbyRules::Option::Map))
		{
			self->openMapChooser();
		}
	};
	actions.openLimits = [weakSelf]() {
		if (LobbyRules::canChangeOption(currentLobbyRulesState(), LobbyRules::Option::StructureLimits))
		{
			if (auto self = weakSelf.lock())
			{
				changeTitleUI(std::make_shared<WzMultiLimitTitleUI>(self));
			}
			return;
		}
		printStructureLimitsInfo(ingame.structureLimits, [](const std::string& line) {
			displayRoomSystemMessage(line.c_str());
		});
	};
	actions.openHostOptions = [weakSelf]() {
		if (LobbyRules::canChangeLocks(currentLobbyRulesState()))
		{
			lobbyShowHostOptions(weakSelf, psWScreen);
		}
	};
	actions.spectatorHost = [weakSelf]() {
		auto self = weakSelf.lock();
		return self && self->getOption_SpectatorHost();
	};
	// Host role and blind mode are fixed once hosting starts
	actions.setHostRole = [weakSelf](bool spectator) {
		auto self = weakSelf.lock();
		if (self && LobbyRules::canStartHosting(currentLobbyRulesState()))
		{
			self->setOption_SpectatorHost(spectator);
		}
	};
	actions.setBlindMode = [weakSelf](BLIND_MODE mode) {
		auto self = weakSelf.lock();
		if (!self || !LobbyRules::canStartHosting(currentLobbyRulesState()))
		{
			return;
		}
		if (mode != BLIND_MODE::NONE && !self->getOption_SpectatorHost())
		{
			return; // blind modes need a spectator host
		}
		game.blindMode = mode;
	};

	lobbyScreen = LobbyScreen::make(actions);
	lobbyFrame = lobbyScreen->takeFrame();
	lobbyFrame->id = FRONTEND_SCREEN_FRAME; // (removed with the screen when the title screen changes)
	psWScreen->psForm->attach(lobbyFrame);
	activeLobbyScreen = lobbyScreen;

	multiLobbySetPreviewOffBackdrop(true);
	std::weak_ptr<LobbyChat> weakChat = lobbyScreen->chat();
	multiLobbySetRoomMessageSink([weakChat](const RoomMessage &message) {
		if (auto chat = weakChat.lock())
		{
			chat->addMessage(message);
		}
	});
	setHiddenFreeChatListener([weakChat](uint32_t sender) {
		if (auto chat = weakChat.lock())
		{
			chat->noteHidden(sender);
		}
	});

	if (!bReenter && !getModList().empty())
	{
		WzString modListMessage = _("Mod: ");
		modListMessage += getModList().c_str();
		displayRoomSystemMessage(modListMessage.toUtf8().c_str());
	}
}

void WzMultiplayerOptionsTitleUI::dropLobbyScreen()
{
	multiLobbyCancelMapPreview(); // a picture arriving after this would go to the backdrop
	if (!lobbyScreen)
	{
		return;
	}
	multiLobbySetRoomMessageSink(nullptr);
	setHiddenFreeChatListener(nullptr);
	multiLobbySetPreviewOffBackdrop(false);
	if (lobbyFrame && lobbyFrame->parent())
	{
		lobbyFrame->parent()->detach(lobbyFrame);
	}
	lobbyFrame.reset();
	lobbyScreen.reset();
}

std::shared_ptr<WzTitleUI> WzMultiplayerOptionsTitleUI::getParentTitleUI()
{
	return parent;
}

/////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////
// Drawing functions

AtlasImage mpwidgetGetFrontHighlightImage(AtlasImage image)
{
	if (image.isNull())
	{
		return AtlasImage();
	}
	switch (image.width())
	{
	case 30: return AtlasImage(FrontImages, IMAGE_HI34);
	case 60: return AtlasImage(FrontImages, IMAGE_HI64);
	case 19: return AtlasImage(FrontImages, IMAGE_HI23);
	case 27: return AtlasImage(FrontImages, IMAGE_HI31);
	case 35: return AtlasImage(FrontImages, IMAGE_HI39);
	case 37: return AtlasImage(FrontImages, IMAGE_HI41);
	case 56: return AtlasImage(FrontImages, IMAGE_HI56);
	}
	return AtlasImage();
}

void WzMultiButton::display(int xOffset, int yOffset)
{
	int x0 = xOffset + x();
	int y0 = yOffset + y();
	AtlasImage hiToUse(nullptr, 0);

	// FIXME: This seems to be a way to conserve space, so you can use a
	// transparent icon with these edit boxes.
	// hack for multieditbox
	if (imNormal.id == IMAGE_EDIT_MAP || imNormal.id == IMAGE_EDIT_GAME || imNormal.id == IMAGE_EDIT_PLAYER
	    || imNormal.id == IMAGE_LOCK_BLUE || imNormal.id == IMAGE_UNLOCK_BLUE || drawBlueBorder.value_or(false))
	{
		if (drawBlueBorder.value_or(true)) // if drawBlueBox is explicitly set to false, don't draw the box
		{
			::drawBlueBox(x0 - 2, y0 - 2, height(), height());  // box on end.
		}
	}

	// evaluate auto-frame
	bool highlight = (getState() & WBUT_HIGHLIGHT) != 0;

	// evaluate auto-frame
	if (doHighlight == 1 && highlight)
	{
		hiToUse = mpwidgetGetFrontHighlightImage(imNormal);
	}

	bool down = (getState() & downStateMask) != 0;
	bool grey = (getState() & greyStateMask) != 0;

	AtlasImage toDraw[3];
	int numToDraw = 0;

	// now display
	toDraw[numToDraw++] = imNormal;

	// hilights etc..
	if (down)
	{
		toDraw[numToDraw++] = imDown;
	}
	if (highlight && !grey && hiToUse.images != nullptr)
	{
		toDraw[numToDraw++] = hiToUse;
	}

	for (int n = 0; n < numToDraw; ++n)
	{
		AtlasImage tcImage(toDraw[n].images, toDraw[n].id + 1);
		if (tc == MAX_PLAYERS)
		{
			iV_DrawImageImage(toDraw[n], x0, y0, alpha);
		}
		else if (tc == MAX_PLAYERS + 1)
		{
			const int scale = 4000;
			int f = realTime % scale;
			PIELIGHT mix;
			mix.byte.r = 128 + iSinR(65536 * f / scale + 65536 * 0 / 3, 127);
			mix.byte.g = 128 + iSinR(65536 * f / scale + 65536 * 1 / 3, 127);
			mix.byte.b = 128 + iSinR(65536 * f / scale + 65536 * 2 / 3, 127);
			mix.byte.a = 255;
			iV_DrawImageTc(toDraw[n], tcImage, x0, y0, mix);
		}
		else
		{
			iV_DrawImageTc(toDraw[n], tcImage, x0, y0, pal_GetTeamColour(tc));
		}
	}

	if (grey)
	{
		// disabled, render something over it!
		iV_TransBoxFill(x0, y0, x0 + width(), y0 + height());
	}
}

/////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////
// common widgets

void updateMultiBut(std::shared_ptr<WzMultiButton> button, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc, uint8_t alpha = 255)
{
	button->setGeometry(button->x(), button->y(), width, height);
	button->setTip((tipres != nullptr) ? std::string(tipres) : std::string());
	button->imNormal = AtlasImage(FrontImages, norm);
	button->imDown = AtlasImage(FrontImages, down);
	button->doHighlight = hi;
	button->tc = tc;
	button->alpha = alpha;
}

std::shared_ptr<WzMultiButton> makeMultiBut(UDWORD id, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc, uint8_t alpha)
{
	auto button = std::make_shared<WzMultiButton>();
	button->id = id;
	updateMultiBut(button, width, height, tipres, norm, down, hi, tc, alpha);
	return button;
}

/////////////////////////////////////////////////////////////////////////////////////////
std::shared_ptr<W_BUTTON> addMultiBut(WIDGET &parent, UDWORD id, UDWORD x, UDWORD y, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc, uint8_t alpha)
{
	std::shared_ptr<WzMultiButton> button;
	auto existingWidget = widgFormGetFromID(parent.shared_from_this(), id);
	if (existingWidget)
	{
		button = std::dynamic_pointer_cast<WzMultiButton>(existingWidget);
	}
	if (button == nullptr)
	{
		button = std::make_shared<WzMultiButton>();
		parent.attach(button);
		button->id = id;
	}
	button->move(x, y);
	updateMultiBut(button, width, height, tipres, norm, down, hi, tc, alpha);
	return button;
}

std::shared_ptr<W_BUTTON> addMultiBut(const std::shared_ptr<W_SCREEN> &screen, UDWORD formid, UDWORD id, UDWORD x, UDWORD y, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc, uint8_t alpha)
{
	WIDGET *pWidget = widgGetFromID(screen, formid);
	ASSERT(pWidget != nullptr, "Unable to find formID: %" PRIu32, formid);
	return addMultiBut(*pWidget, id, x, y, width, height, tipres, norm, down, hi, tc, alpha);
}

static bool multiplayHasOpenPlayerSlot()
{
	for (int j = 0; j < MAX_PLAYERS; j++)
	{
		if (NetPlay.players[j].ai == AI_OPEN && !NetPlay.players[j].allocated && NetPlay.players[j].position < game.maxPlayers)
		{
			return true;
		}
	}
	return false;
}

bool multiplayPlayersCanCheckReady()
{
	// Players in a blind simple lobby can always check Ready. Others can't while readybeforefull is locked and a
	// slot is open, nor while all players are on one team
	return static_cast<bool>(LobbyRules::canCheckReady(currentLobbyRulesState()));
}

bool multiplayPlayersShouldCheckReady()
{
	if (!multiplayPlayersCanCheckReady())
	{
		return false;
	}
	return isBlindSimpleLobby(game.blindMode) || !multiplayHasOpenPlayerSlot();
}

static bool multiplayLacksEnoughPlayersToAutostart()
{
	if (!NetPlay.isHost)
	{
		// host does not share min autostart player count with clients,
		// so just assume it's disabled (and host will start/autostart when appropriate)
		return false;
	}
	bool allowStart = true;
	int minAutoStartPlayerCount = getBoundedMinAutostartPlayerCount();
	if (minAutoStartPlayerCount > 0)
	{
		int playersPresent = 0;
		for (int j = 0; j < MAX_PLAYERS; j++)
		{
			if (!NetPlay.players[j].allocated)
			{
				continue;
			}
			playersPresent++;
		}
		if (playersPresent < minAutoStartPlayerCount)
		{
			allowStart = false;
		}
	}
	return !allowStart;
}

/* Returns true if the multiplayer game can start (i.e. all players are ready) */
bool multiplayPlayersReady()
{
	bool bReady = true;
	size_t numReadyPlayers = 0;

	for (size_t player = 0; player < NetPlay.players.size(); player++)
	{
		// check if this human player is ready, ignore AIs
		if (NetPlay.players[player].allocated)
		{
			if ((!NetPlay.players[player].ready || ingame.PingTimes[player] >= PING_LIMIT))
			{
				bReady = false;
			}
			else
			{
				numReadyPlayers++;
			}
		}
		else if (NetPlay.players[player].ai >= 0)
		{
			numReadyPlayers++;
		}
	}

	return bReady && (numReadyPlayers > 1) && (allPlayersOnSameTeam(-1) == -1);
}

bool multiplayIsStartingGame()
{
	return bInActualHostedLobby && multiplayPlayersReady() && !multiplayLacksEnoughPlayersToAutostart();
}

void sendRoomSystemMessage(char const *text)
{
	ASSERT_HOST_ONLY(return);
	NetworkTextMessage message(SYSTEM_MESSAGE, text);
	displayRoomSystemMessage(text);
	message.enqueue(NETbroadcastQueue());
}

void sendRoomNotifyMessage(char const *text)
{
	ASSERT_HOST_ONLY(return);
	NetworkTextMessage message(NOTIFY_MESSAGE, text);
	displayRoomSystemMessage(text);
	message.enqueue(NETbroadcastQueue());
}

void sendRoomSystemMessageToSingleReceiver(char const *text, uint32_t receiver, bool skipLocalDisplay)
{
	ASSERT_OR_RETURN(, isHumanPlayer(receiver), "Invalid receiver: %" PRIu32 "", receiver);
	NetworkTextMessage message(SYSTEM_MESSAGE, text);
	if (!skipLocalDisplay || receiver == selectedPlayer)
	{
		displayRoomSystemMessage(text);
	}
	message.enqueue(NETnetQueue(receiver));
}

void sendRoomChatMessage(char const *text, bool skipLocalDisplay)
{
	if (NetPlay.bComms)
	{
		auto mutedUntil = playerSpamMutedUntil(selectedPlayer);
		if (mutedUntil.has_value())
		{
			auto currentTime = std::chrono::steady_clock::now();
			addConsoleMessage(_("You have sent too many messages in the last few seconds. Please wait and try again."), DEFAULT_JUSTIFY, INFO_MESSAGE, false, static_cast<UDWORD>(std::chrono::duration_cast<std::chrono::milliseconds>(mutedUntil.value() - currentTime).count()));
			return;
		}
		recordPlayerMessageSent(selectedPlayer);
	}

	NetworkTextMessage message(selectedPlayer, text);
	if (!skipLocalDisplay)
	{
		displayRoomMessage(RoomMessage::player(selectedPlayer, text));
	}
	if (NetPlay.isHost)
	{
		// Always allow the host to execute lobby slash commands
		if (processChatLobbySlashCommands(message, cmdInterface))
		{
			// consume the message
			return;
		}
	}
	if (strncmp(message.text, LOBBY_COMMAND_PREFIX "hostmsg", LOBBY_COMMAND_PREFIX_LENGTH + 7) == 0)
	{
		// send the message to the host only
		message.enqueue(NETnetQueue(NetPlay.hostPlayer));
	}
	else
	{
		message.enqueue(NETbroadcastQueue());
	}
}

// NOTE: Pass in the index in the NetPlay.players array
bool isSpectatorOnlySlot(UDWORD playerIdx)
{
	ASSERT_OR_RETURN(false, playerIdx < NetPlay.players.size(), "Invalid playerIdx: %" PRIu32 "", playerIdx);
	return playerIdx >= MAX_PLAYERS || NetPlay.players[playerIdx].position >= game.maxPlayers;
}

//// NOTE: Pass in NetPlay.players[i].position
//static inline bool isSpectatorOnlyPosition(UDWORD playerPosition)
//{
//	return playerPosition >= game.maxPlayers;
//}

// MARK: -

#include "version.h"
#include "lib/framework/file.h"

inline void to_json(nlohmann::json& j, const Sha256& p) {
	j = p.toString();
}

inline void from_json(const nlohmann::json& j, Sha256& p) {
	std::string str = j.get<std::string>();
	p.fromString(str);
}

inline void to_json(nlohmann::json& j, const MULTIPLAYERGAME& p) {
	j = nlohmann::json::object();
	j["type"] = p.type;
	j["scavengers"] = p.scavengers;
	j["map"] = WzString::fromUtf8(p.map).toStdString(); // Wrap this in WzString to handle invalid UTF-8 before adding to json object
	j["maxPlayers"] = p.maxPlayers;
	j["name"] = WzString::fromUtf8(p.name).toStdString(); // Wrap this in WzString to handle invalid UTF-8 before adding to json object
	j["hash"] = p.hash;
	j["modHashes"] = p.modHashes;
	j["power"] = p.power;
	j["base"] = p.base;
	j["alliance"] = p.alliance;
	j["mapHasScavengers"] = p.mapHasScavengers;
	j["isMapMod"] = p.isMapMod;
	j["isRandom"] = p.isRandom;
	j["techLevel"] = p.techLevel;
	j["inactivityMinutes"] = p.inactivityMinutes;
	j["gameTimeLimitMinutes"] = p.gameTimeLimitMinutes;
	j["playerLeaveMode"] = p.playerLeaveMode;
	j["playerReconnectWaitSeconds"] = p.playerReconnectWaitSeconds;
	j["blindMode"] = p.blindMode;
	j["pathfindingBackend"] = p.pathfindingBackend;
	j["unitLimitSetting"] = p.unitLimitSetting;
}

inline void from_json(const nlohmann::json& j, MULTIPLAYERGAME& p) {
	p.type = j.at("type").get<LEVEL_TYPE>();
	p.scavengers = j.at("scavengers").get<uint8_t>();
	std::string str = j.at("map").get<std::string>();
	sstrcpy(p.map, str.c_str());
	p.maxPlayers = j.at("maxPlayers").get<uint8_t>();
	str = j.at("name").get<std::string>();
	sstrcpy(p.name, str.c_str());
	p.hash = j.at("hash").get<Sha256>();
	p.modHashes = j.at("modHashes").get<std::vector<Sha256>>();
	p.power = j.at("power").get<uint32_t>();
	p.base = j.at("base").get<uint8_t>();
	p.alliance = j.at("alliance").get<uint8_t>();
	p.mapHasScavengers = j.at("mapHasScavengers").get<bool>();
	p.isMapMod = j.at("isMapMod").get<bool>();
	p.isRandom = j.at("isRandom").get<bool>();
	p.techLevel = j.at("techLevel").get<uint32_t>();
	if (j.contains("inactivityMinutes"))
	{
		p.inactivityMinutes = j.at("inactivityMinutes").get<uint32_t>();
	}
	else
	{
		// default to the old (4.2.0 beta-era) value of 4 minutes
		p.inactivityMinutes = 4;
	}
	if (j.contains("gameTimeLimitMinutes"))
	{
		p.gameTimeLimitMinutes = j.at("gameTimeLimitMinutes").get<uint32_t>();
	}
	else
	{
		// default to the old (pre-4.4.0) default value of 0 minutes (disabled)
		p.gameTimeLimitMinutes = 0;
	}
	if (j.contains("playerLeaveMode"))
	{
		p.playerLeaveMode = j.at("playerLeaveMode").get<PLAYER_LEAVE_MODE>();
	}
	else
	{
		// default to the old (pre-4.4.0) behavior of destroy resources
		p.playerLeaveMode = PLAYER_LEAVE_MODE::DESTROY_RESOURCES;
	}
	if (j.contains("playerReconnectWaitSeconds"))
	{
		p.playerReconnectWaitSeconds = clampPlayerReconnectWaitSeconds(j.at("playerReconnectWaitSeconds").get<uint32_t>());
	}
	else
	{
		// default to no reconnect wait (prior behavior: a dropped player was declared left immediately)
		p.playerReconnectWaitSeconds = 0;
	}
	if (j.contains("blindMode"))
	{
		p.blindMode = j.at("blindMode").get<BLIND_MODE>();
	}
	else
	{
		// default to the old (pre-4.6.0) behavior (no blind mode)
		p.blindMode = BLIND_MODE::NONE;
	}
	// default to the legacy A* planner for replays recorded before this setting existed
	p.pathfindingBackend = j.value("pathfindingBackend", static_cast<uint32_t>(0));
	p.unitLimitSetting = clampUnitLimitSetting(j.value("unitLimitSetting", static_cast<uint32_t>(UNIT_LIMIT_DEFAULT)));
}

inline void to_json(nlohmann::json& j, const MULTISTRUCTLIMITS& p) {
	j = nlohmann::json::object();
	j["id"] = p.id;
	j["limit"] = p.limit;
}

inline void from_json(const nlohmann::json& j, MULTISTRUCTLIMITS& p) {
	p.id = j.at("id").get<uint32_t>();
	p.limit = j.at("limit").get<uint32_t>();
}

inline void to_json(nlohmann::json& j, const InGameSide& p) {
	j = static_cast<bool>(p);
}

inline void from_json(const nlohmann::json& j, InGameSide& p) {
	auto val = j.get<bool>();
	p = static_cast<InGameSide>(val);
}


inline void to_json(nlohmann::json& j, const MULTIPLAYERINGAME& p) {
	j = nlohmann::json::object();

//	auto joiningInProgress = nlohmann::json::array();
//	for (size_t idx = 0; idx < MAX_CONNECTED_PLAYERS; idx++)
//	{
//		joiningInProgress.push_back(p.JoiningInProgress[idx]);
//	}
//	j["JoiningInProgress"] = joiningInProgress;
	j["side"] = p.side;
	j["structureLimits"] = p.lastAppliedStructureLimits; // See applyLimitSet() for why we save `lastAppliedStructureLimits` as `structureLimits`
	j["flags"] = p.flags;
	if (p.cheatsLocked.has_value())
	{
		j["cheatsLocked"] = p.cheatsLocked.value();
	}
}

inline void from_json(const nlohmann::json& j, MULTIPLAYERINGAME& p) {
//	auto joiningInProgress = j["JoiningInProgress"];
//	ASSERT(joiningInProgress.is_array(), "joiningInProgress should be an array");
//	for (size_t idx = 0; idx < joiningInProgress.size(); idx++)
//	{
//		if (idx >= MAX_CONNECTED_PLAYERS)
//		{
//			debug(LOG_ERROR, "Unexpected size: %zu", joiningInProgress.size());
//			break;
//		}
//		p.JoiningInProgress[idx] = joiningInProgress[idx].get<bool>();
//	}
	p.side = j.at("side").get<InGameSide>();
	p.structureLimits = j.at("structureLimits").get<std::vector<MULTISTRUCTLIMITS>>();
	p.flags = j.at("flags").get<uint8_t>();
	if (j.contains("cheatsLocked"))
	{
		p.cheatsLocked = j.at("cheatsLocked").get<bool>();
	}
}

inline void to_json(nlohmann::json& j, const PLAYER& p) {

	j = nlohmann::json::object();
	j["name"] = WzString::fromUtf8(p.name).toStdString(); // Wrap this in WzString to handle invalid UTF-8 before adding to json object
	j["position"] = p.position;
	j["colour"] = p.colour;
	j["allocated"] = p.allocated;
	j["heartattacktime"] = p.heartattacktime;
	j["heartbeat"] = p.heartbeat;
	j["kick"] = false; // Store fixed false value for now (PLAYER.kick removed in WZ 4.6.2)
	j["team"] = p.team;
	j["ready"] = p.ready;
	j["ai"] = p.ai;
	if (!p.aiScript.empty())
	{
		j["aiScript"] = p.aiScript;
	}
	j["difficulty"] = static_cast<int8_t>(p.difficulty);
	//j["autoGame"] = p.autoGame; // MAYBE NOT?
	// Do not persist wzFiles
	// Do not persist IPtextAddress
	j["faction"] = static_cast<uint8_t>(p.faction);
	j["isSpectator"] = p.isSpectator;
	j["isAdmin"] = p.isAdmin;
}

inline void from_json(const nlohmann::json& j, PLAYER& p) {
	std::string str = j.at("name").get<std::string>();
	sstrcpy(p.name, str.c_str());
	p.position = j.at("position").get<int32_t>();
	p.colour = j.at("colour").get<int32_t>();
	p.allocated = j.at("allocated").get<bool>();
	p.heartattacktime = j.at("heartattacktime").get<uint32_t>();
	p.heartbeat = j.at("heartbeat").get<bool>();
	p.team = j.at("team").get<int32_t>();
	p.ready = j.at("ready").get<bool>();
	p.ai = j.at("ai").get<int8_t>();
	p.aiScript.clear();
	if (j.contains("aiScript"))
	{
		p.aiScript = j.at("aiScript").get<std::string>();
	}
	auto difficultyInt = j.at("difficulty").get<int8_t>();
	p.difficulty = static_cast<AIDifficulty>(difficultyInt); // TODO CHECK
	// autoGame // MAYBE NOT?
	// Do not persist wzFiles
	if (p.wzFiles)
	{
		p.wzFiles->clear();
	}
	else
	{
		ASSERT(false, "Null wzFiles?");
	}
	// Do not persist IPtextAddress
	auto factionUint = j.at("faction").get<uint8_t>();
	p.faction = uintToFactionID(factionUint).value_or(FACTION_NORMAL);
	p.isSpectator = j.at("isSpectator").get<bool>();
	if (j.contains("isAdmin"))
	{
		p.isAdmin = j.at("isAdmin").get<bool>();
	}
	else
	{
		// default to the old (pre-4.5.4) default value of false
		p.isAdmin = false;
	}
}

static nlohmann::json DataHashToJSON()
{
	auto jsonArray = nlohmann::json::array();
	for (size_t i = 0; i < DATA_MAXDATA; ++i)
	{
		jsonArray.push_back(DataHash[i]);
	}
	return jsonArray;
}

//static std::vector<uint32_t> DataHashFromJSON(const nlohmann::json& j)
//{
//	std::vector<uint32_t> result(DATA_MAXDATA, 0);
//
//	if (!j.is_array())
//	{
//		debug(LOG_ERROR, "Expecting an array");
//		return result;
//	}
//
//	size_t readSize = std::min<size_t>(j.size(), DATA_MAXDATA);
//	for (size_t idx = 0; idx < readSize; ++idx)
//	{
//		result[idx] = j.at(idx).get<uint32_t>();
//	}
//
//	return result;
//}

bool WZGameReplayOptionsHandler::saveOptions(nlohmann::json& object) const
{
	// random seed
	object["randSeed"] = gameRand_GetSeed();

	// Save versionString
	object["versionString"] = version_getVersionString();

	// Save DataHash here, so we can provide a warning on load (after all data / the game is loaded) in the future
	object["dataHash"] = DataHashToJSON();

	// Save `game`
	object["game"] = game;

	// Save `ingame` (? all of it? some of it?)
	object["ingame"] = ingame;

	// Save `selectedPlayer` (even though we don't actually use it on restore - for now)
	object["selectedPlayer"] = selectedPlayer;

	// Save campaignName
	object["campaignName"] = getCampaignName();

	// Save the settings file whose scripts the game runs (a challenge, --skirmish or --autohost), if any
	if (!getLaunchScriptsIni().isEmpty())
	{
		object["launchScriptsIni"] = getLaunchScriptsIni().toUtf8();
		object["launchScriptsPath"] = getLaunchScriptsPath().toUtf8();
	}

	// Save tweakOptions
	object["tweakOptions"] = getCamTweakOptions();

	// ? Do not need to save alliances (?)

	// Save `NetPlay.players` -- possibly recreate NetPlay.playerReferences on load?
	object["netplay.players"] = NetPlay.players;
	// `ai` indexes this machine's AI list, which a machine viewing the replay may not share, so also store each AI's script
	for (size_t i = 0; i < NetPlay.players.size(); ++i)
	{
		const std::string aiScript = getPlayerAIScript(static_cast<uint32_t>(i));
		if (!aiScript.empty())
		{
			object["netplay.players"][i]["aiScript"] = aiScript;
		}
	}

	// Save `NetPlay.hostPlayer`
	object["netplay.hostPlayer"] = NetPlay.hostPlayer;

	// Save `NetPlay.bComms`
	object["netplay.bComms"] = NetPlay.bComms;

	// Save `NetPlay.isHost` (not loaded: replay lists use it to tell hosted from joined games,
	// and fall back to selectedPlayer == hostPlayer for replays from before it)
	object["netplay.isHost"] = NetPlay.isHost;

	// Save whether a challenge is being played (not loaded, as the replay's savegame restores it: replay lists use it)
	object["challenge"] = challengeActive;

	// multistats
	auto multiStatsJson = nlohmann::json::array();
	if (!saveMultiStatsToJSON(multiStatsJson))
	{
		debug(LOG_ERROR, "Failed to save multistats info to JSON");
		return false;
	}
	object["multistats"] = multiStatsJson;

	return true;
}

bool WZGameReplayOptionsHandler::optionsUpdatePlayerInfo(nlohmann::json& object) const
{
	// update player names
	auto& netPlayers = object.at("netplay.players");
	if (!netPlayers.is_array())
	{
		debug(LOG_ERROR, "Invalid netplay.players (not an array)");
		return false;
	}
	if (netPlayers.size() > NetPlay.players.size())
	{
		debug(LOG_ERROR, "Unsupported netplay.players size (%zu)", netPlayers.size());
		return false;
	}
	for (size_t i = 0; i < netPlayers.size(); ++i)
	{
		PLAYER p = netPlayers.at(i).get<PLAYER>();
		sstrcpy(p.name, NetPlay.players[i].name);
		netPlayers[i] = p;
	}

	return true;
}

constexpr PHYSFS_sint64 MAX_REPLAY_EMBEDDED_MAP_SIZE_LIMIT = 150 * 1024;

size_t WZGameReplayOptionsHandler::maximumEmbeddedMapBufferSize() const
{
	return MAX_REPLAY_EMBEDDED_MAP_SIZE_LIMIT;
}

bool WZGameReplayOptionsHandler::saveMap(EmbeddedMapData& embeddedMapData) const
{
	ASSERT_OR_RETURN(false, embeddedMapData.mapBinaryData.empty(), "Non empty output buffer?");

	// Provide "version" for this data, just in case it needs to change in the future
	embeddedMapData.dataVersion = 1;

	if (game.isMapMod)
	{
		// do not store map-mods in the replay as they are (a) deprecated and (b) may be huge
		return true;
	}

	LEVEL_DATASET *mapData = levFindDataSet(game.map, &game.hash);
	ASSERT_OR_RETURN(false, mapData != nullptr, "Unable to find map??");

	if (!mapData->realFileName)
	{
		// built-in maps don't have realFileNames for the map archives, nor do we want to save them
		return true;
	}

	PHYSFS_file *mapFileHandle = PHYSFS_openRead(mapData->realFileName);
	if (mapFileHandle == nullptr)
	{
		debug(LOG_INFO, "Unable to open for reading: %s; error: %s", mapData->realFileName, WZ_PHYSFS_getLastError());
		return false;
	}
	{
		auto free_map_handle_ref = gsl::finally([mapFileHandle] { PHYSFS_close(mapFileHandle); });  // establish exit action

		PHYSFS_sint64 filesize = PHYSFS_fileLength(mapFileHandle);
		ASSERT_OR_RETURN(false, filesize > 0, "Invalid filesize");
		if (filesize > MAX_REPLAY_EMBEDDED_MAP_SIZE_LIMIT)
		{
			// currently, an expected failure
			return true;
		}
		// resize the mapBinaryData to be able to contain the map data
		embeddedMapData.mapBinaryData.resize(static_cast<size_t>(filesize));
		auto readBytes = WZ_PHYSFS_readBytes(mapFileHandle, embeddedMapData.mapBinaryData.data(), static_cast<PHYSFS_uint32>(filesize));
		ASSERT_OR_RETURN(false, readBytes == filesize, "Read failed");
	}

	return true;
}

size_t WZGameReplayOptionsHandler::desiredBufferSize() const
{
	auto currentGameMode = ActivityManager::instance().getCurrentGameMode();
	switch (currentGameMode)
	{
		case ActivitySink::GameMode::MENUS:
			// should not happen
			break;
		case ActivitySink::GameMode::CAMPAIGN:
			// replays not currently supported
			break;
		case ActivitySink::GameMode::CHALLENGE:
		case ActivitySink::GameMode::SKIRMISH:
			return 0; // use default
		case ActivitySink::GameMode::MULTIPLAYER:
			// big games need a big buffer
			return std::numeric_limits<size_t>::max();
		default:
			debug(LOG_INFO, "Unhandled case: %u", (unsigned int)currentGameMode);
	}
	return 0;
}

bool WZGameReplayOptionsHandler::restoreOptions(const nlohmann::json& object, EmbeddedMapData&& embeddedMapData, uint32_t replay_netcodeMajor, uint32_t replay_netcodeMinor)
{
	// random seed
	uint32_t rand_seed = object.at("randSeed").get<uint32_t>();
	gameSRand(rand_seed);

	// compare version_string and throw a pop-up warning if not equal
	auto replayVersionStr = object.at("versionString").get<std::string>();
	auto expectedVersionStr = version_getVersionString();
	bool nonMatchingVersionString = replayVersionStr != expectedVersionStr;
	bool nonMatchingNetcodeVersion = !NETisCorrectVersion(replay_netcodeMajor, replay_netcodeMinor);
	if (nonMatchingVersionString || nonMatchingNetcodeVersion)
	{
		if (nonMatchingVersionString)
		{
			debug(LOG_INFO, "Version string mismatch: (replay: %s) - (current: %s)", replayVersionStr.c_str(), expectedVersionStr);
		}
		std::string mismatchVersionDescription = _("The version of Warzone 2100 used to save this replay file does not match the currently-running version.");
		mismatchVersionDescription += "\n\n";
		mismatchVersionDescription += astringf(_("Replay File Saved With: \"%s\""), replayVersionStr.c_str());
		mismatchVersionDescription += "\n";
		if (nonMatchingVersionString)
		{
			mismatchVersionDescription += astringf(_("Current Warzone 2100 Version: \"%s\""), expectedVersionStr);
		}
		else
		{
			// only a netcode mismatch - weird, but display the netcode version info
			mismatchVersionDescription += astringf("Replay File NetcodeVer: (0x%" PRIx32 ", 0x%" PRIx32 ")", replay_netcodeMajor, replay_netcodeMinor);
			mismatchVersionDescription += "\n";
			mismatchVersionDescription += astringf("Current Warzone 2100 NetcodeVer: (0x%" PRIx32 ", 0x%" PRIx32 ")", NETGetMajorVersion(), NETGetMinorVersion());
		}
		mismatchVersionDescription += "\n\n";
		mismatchVersionDescription += _("Replays should usually be played back with the same version used to save the replay.");
		mismatchVersionDescription += "\n";
		mismatchVersionDescription += _("The replay may not playback successfully, or there may be differences in the simulation.");
		wzDisplayDialog((nonMatchingVersionString) ? Dialog_Warning : Dialog_Error, _("Replay Version Mismatch"), mismatchVersionDescription.c_str());
	}

	// restore `game`
	auto replayGame = object.at("game").get<MULTIPLAYERGAME>();
	if (replayGame.maxPlayers == 0 || replayGame.maxPlayers > MAX_PLAYERS)
	{
		debug(LOG_ERROR, "Invalid maxPlayers (%u)", static_cast<unsigned>(replayGame.maxPlayers));
		return false;
	}
	game = std::move(replayGame);

	// restore `ingame`
	ingame = object.at("ingame").get<MULTIPLAYERINGAME>();

	// restore `campaignName`
	if (object.contains("campaignName"))
	{
		auto restoredCampaignName = object.at("campaignName").get<std::string>();
		if (!restoredCampaignName.empty())
		{
			setCampaignName(restoredCampaignName);
		}
		else
		{
			clearCampaignName();
		}
	}
	else
	{
		clearCampaignName();
	}

	// restore the settings file's scripts (loadMultiScripts() runs them)
	setRestoredLaunchScripts(WzString::fromUtf8(object.value("launchScriptsIni", std::string())),
	                         WzString::fromUtf8(object.value("launchScriptsPath", std::string())));

	// restore `tweakOptions`
	if (object.contains("tweakOptions"))
	{
		auto tweakOptionsJSON = object.at("tweakOptions");
		std::unordered_map<std::string, nlohmann::json> tweakOptionsJSONMap;
		for (auto it : tweakOptionsJSON.items())
		{
			tweakOptionsJSONMap[it.key()] = it.value();
		}
		setCamTweakOptions(tweakOptionsJSONMap);
	}
	else
	{
		clearCamTweakOptions();
	}

	// ? Do not need to restore alliances (?)

	// restore NetPlay.players
	auto netPlayers = object.at("netplay.players");
	if (!netPlayers.is_array())
	{
		debug(LOG_ERROR, "Invalid netplay.players (not an array)");
		return false;
	}
	if (netPlayers.size() > NetPlay.players.size())
	{
		debug(LOG_ERROR, "Unsupported netplay.players size (%zu)", netPlayers.size());
		return false;
	}
	std::vector<PLAYER> restoredPlayers;
	restoredPlayers.reserve(netPlayers.size());
	for (size_t i = 0; i < netPlayers.size(); ++i)
	{
		PLAYER player = NetPlay.players[i];
		from_json(netPlayers.at(i), player);
		if (player.position < 0 || player.position >= MAX_CONNECTED_PLAYERS)
		{
			debug(LOG_ERROR, "Invalid position (%" PRIi32 ") for player %zu", player.position, i);
			return false;
		}
		// (getPlayerColour() only reads the player slots)
		if (i < MAX_PLAYERS && (player.colour < 0 || player.colour >= 16))  // as setPlayerColour() allows
		{
			debug(LOG_ERROR, "Invalid colour (%" PRIi32 ") for player %zu", player.colour, i);
			return false;
		}
		restoredPlayers.push_back(std::move(player));
	}

	// restore NetPlay.hostPlayer
	const uint32_t hostPlayer = object.at("netplay.hostPlayer").get<uint32_t>();
	if (hostPlayer >= MAX_CONNECTED_PLAYERS)
	{
		debug(LOG_ERROR, "Invalid netplay.hostPlayer (%" PRIu32 ")", hostPlayer);
		return false;
	}
	std::move(restoredPlayers.begin(), restoredPlayers.end(), NetPlay.players.begin());
	NetPlay.hostPlayer = hostPlayer;

	// restore `NetPlay.bComms` (?)
	NetPlay.bComms = object.at("netplay.bComms").get<bool>();

	// restore multistats
	if (!loadMultiStatsFromJSON(object.at("multistats")))
	{
		debug(LOG_ERROR, "Failed to load multistats info from JSON");
		return false;
	}

	// Now verify the info - especially that we can load the level!

	// clear out the old level list.
	levShutDown();
	levInitialise();
	rebuildSearchPath(mod_multiplay, true);	// MUST rebuild search path for the new maps we just got!
	pal_Init(); //Update palettes.
	if (!buildMapList())
	{
		debug(LOG_ERROR, "Failed to build map list");
		return false;
	}

	if (embeddedMapData.dataVersion == 1)
	{
		if (!embeddedMapData.mapBinaryData.empty())
		{
			if (embeddedMapData.mapBinaryData.size() <= MAX_REPLAY_EMBEDDED_MAP_SIZE_LIMIT)
			{
				setSpecialInMemoryMap(std::move(embeddedMapData.mapBinaryData));
			}
			else
			{
				debug(LOG_ERROR, "Embedded map data size (%zu) exceeds maximum supported size", embeddedMapData.mapBinaryData.size());
			}
		}
	}

	LEVEL_DATASET *mapData = levFindDataSet(game.map, &game.hash);
	// See if we have the map or not
	if (mapData == nullptr)
	{
		// Failed to load map
		debug(LOG_POPUP, "Missing map used for replay: \"%s\" (hash: %s)", game.map, game.hash.toString().c_str());
		return false;
	}
	for (Sha256 &hash : game.modHashes)
	{
		// TODO: Actually check the loaded mods??

		char filename[256];
		ssprintf(filename, "mods/downloads/%s", hash.toString().c_str());

		if (!PHYSFS_exists(filename))
		{
			debug(LOG_ERROR, "Downloaded mod does not exist: %s", filename);
			return false;
		}
		else if (findHashOfFile(filename) != hash)
		{
			debug(LOG_ERROR, "Downloaded mod is incomplete or corrupt: %s", filename);
			return false;
		}
		else
		{
			// Have the file!
			debug(LOG_INFO, "Downloaded mod found: %s", filename);
		}
	}

	if (mapData && CheckForMod(mapData->realFileName))
	{
		game.isMapMod = true;
	}
	game.isRandom = mapData && CheckForRandom(mapData->realFileName, mapData->apDataFiles[0].c_str());

	// Set various other initialization things (see NET_FIREUP)
	ingame.TimeEveryoneIsInGame = nullopt;			// reset time
	ingame.endTime = nullopt;
	resetDataHash();
	decideWRF();

	// set selectedPlayer to a *new* spectator slot
	if (NetPlay.players.size() != MAX_CONNECTED_PLAYERS)
	{
		// NetPlay.players.size() should always start at MAX_CONNECTED_PLAYERS before this is called
		debug(LOG_ERROR, "Unexpected NetPlay.players.size(): %zu", NetPlay.players.size());
		return false;
	}
	NetPlay.players.push_back(PLAYER());
	size_t replaySpectatorIndex = NetPlay.players.size() - 1;
	NET_InitPlayer(replaySpectatorIndex, false);  // re-init everything
	NetPlay.players[replaySpectatorIndex].allocated = true;
	sstrcpy(NetPlay.players[replaySpectatorIndex].name, "Replay Viewer"); //setPlayerName() asserts cause this index is now equal to MAX_CONNECTED_PLAYERS
	NetPlay.players[replaySpectatorIndex].isSpectator = true;

	selectedPlayer = replaySpectatorIndex;
	realSelectedPlayer = selectedPlayer;

	// Need to initialize net/game queues here before we try to add messages to them
	for (unsigned i = 0; i < MAX_GAMEQUEUE_SLOTS; ++i)
	{
		NETinitQueue(NETgameQueue(i));
		NETsetNoSendOverNetwork(NETgameQueue(i));
	}

	// simulate "NET_PLAYERRESPONDING" sent by all clients
	// ensure that all humans players are set to "joined"
	for (size_t i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		if (isHumanPlayer(i) && ingame.JoiningInProgress[i])
		{
			ingame.JoiningInProgress[i] = false;
		}
	}
	NetPlay.isHostAlive = true; // lie and say the host is alive for multiplayer games

	return true;
}
