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
 *  Interface defines/externs for warzone frontend.
 */

#ifndef __INCLUDED_SRC_MULTIINT_H__
#define __INCLUDED_SRC_MULTIINT_H__

#include "lib/ivis_opengl/ivisdef.h"
#include "lib/netplay/netplay.h"
#include "lib/widget/widgbase.h"
#include "lib/widget/form.h"
#include "lib/widget/button.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <set>
#include "lib/framework/wzstring.h"
#include "lib/framework/loading_task_fwd.h"
#include "titleui/multiplayer.h"
#include "faction.h"
#include "multilobbyactions.h"

#include <array>
#include <ctime>

#define MAX_LEN_AI_NAME   40
#define AI_CUSTOM        127
#define AI_OPEN           -2
#define AI_CLOSED         -1
#define AI_NOT_FOUND     -99
#define DEFAULT_SKIRMISH_AI_SCRIPT_NAME "nexus.js"

// WzMultiplayerOptionsTitleUI is in titleui.h to prevent dependency explosions

enum RoomMessageType {
	RoomMessagePlayer,
	RoomMessageSystem,
	RoomMessageNotify
};

struct RoomMessage
{
	std::shared_ptr<PlayerReference> sender = nullptr;
	std::string text;
	std::time_t time = std::time(nullptr);
	RoomMessageType type;

	static RoomMessage player(uint32_t messageSender, std::string messageText)
	{
		auto message = RoomMessage(RoomMessagePlayer, messageText);
		message.sender = NetPlay.playerReferences[messageSender];
		return message;
	}

	static RoomMessage system(std::string messageText)
	{
		return RoomMessage(RoomMessageSystem, messageText);
	}

	static RoomMessage notify(std::string messageText)
	{
		return RoomMessage(RoomMessageNotify, messageText);
	}

private:
	RoomMessage(RoomMessageType messageType, std::string messageText)
	{
		type = messageType;
		text = messageText;
	}
};

struct WzMultiButton : public W_BUTTON
{
	WzMultiButton() : W_BUTTON() {}

	void display(int xOffset, int yOffset) override;

	AtlasImage imNormal;
	AtlasImage imDown;
	unsigned doHighlight;
	unsigned tc;
	uint8_t alpha = 255;
	unsigned downStateMask = WBUT_DOWN | WBUT_LOCK | WBUT_CLICKLOCK;
	unsigned greyStateMask = WBUT_DISABLE;
	optional<bool> drawBlueBorder;
};

void calcBackdropLayoutForMultiplayerOptionsTitleUI(WIDGET *psWidget);
void readAIs();	///< step 1, load AI definition files
void retranslateAIs();
void loadMultiScripts();	///< step 2, load the actual AI scripts

/// The settings file whose "scripts" group (extra / rules scripts) the current game was started with, and the
/// directory those scripts are in: a challenge, or a --skirmish test or --autohost configuration. Both empty for other
/// games. Recorded in savegames and replays, so that they run the same scripts.
const WzString &getLaunchScriptsIni();
const WzString &getLaunchScriptsPath();
/// Set by a savegame or replay load: the next loadMultiScripts uses these when the game was not itself launched with them.
void setRestoredLaunchScripts(const WzString &ini, const WzString &path);
/// Forgets the settings file, and any a load restored, so the next game or its saves don't get it.
void clearLaunchScripts();
const char *getAIName(int player);	///< only run this -after- readAIs() is called
/// Script (js file name) of the AI in a player's slot, the same on every machine in the game; empty if the slot has no
/// (known) AI. Use this, not getAIData()[NetPlay.players[player].ai], which differs when machines have different AI lists.
std::string getPlayerAIScript(uint32_t player);
const std::vector<WzString> getAINames();
int matchAIbyName(const char* name);	///< only run this -after- readAIs() is called

struct AIDATA
{
	AIDATA() : name{0}, js{0}, tip{0}, difficultyTips{0}, assigned(0) {}
	char name[MAX_LEN_AI_NAME];
	char js[MAX_LEN_AI_NAME];
	char tip[255 + 128];            ///< may contain optional AI tournament data
	char difficultyTips[5][255];    ///< optional difficulty level info
	int assigned;                   ///< How many AIs have we assigned of this type
	std::string nameSource;
	std::string tipSource;
	std::string difficultyTipSources[5];
	int wins = 0;
	int losses = 0;
	int draws = 0;
};
const std::vector<AIDATA>& getAIData();

struct MultiplayOptionsLocked
{
	bool scavengers;
	bool alliances;
	bool teams;
	bool power;
	bool difficulty;
	bool ai;
	bool position;
	bool bases;
	bool spectators;
	bool name;
	bool readybeforefull;
	bool cheats;
	bool unitLimit;

	bool operator==(const MultiplayOptionsLocked& other) const
	{
		return scavengers == other.scavengers
			&& alliances == other.alliances
			&& teams == other.teams
			&& power == other.power
			&& difficulty == other.difficulty
			&& ai == other.ai
			&& position == other.position
			&& bases == other.bases
			&& spectators == other.spectators
			&& name == other.name
			&& readybeforefull == other.readybeforefull
			&& cheats == other.cheats
			&& unitLimit == other.unitLimit;
	}
};
const MultiplayOptionsLocked& getLockedOptions();
bool updateLockedOptionsOnHost(const MultiplayOptionsLocked& newOpts);
bool updateLockedOptionsFromHost(const MultiplayOptionsLocked& newOpts);

/// The unit limit the host chose, which game.unitLimitSetting follows (within the cap for the slots in use)
void setDesiredUnitLimitSetting(uint16_t value);
uint16_t getDesiredUnitLimitSetting();
/// The player slots that aren't closed, over which the unit limit's cap is shared
uint32_t unitLimitSlotsInUse();
/// Returns whether game.unitLimitSetting changed
bool applyDesiredUnitLimitSetting();

const char* getDifficultyListStr(size_t idx);
size_t getDifficultyListCount();

bool isHostOrAdmin();
bool isPlayerHostOrAdmin(uint32_t playerIdx);
bool isSpectatorOnlySlot(UDWORD playerIdx);

void printBlindModeHelpMessagesToConsole();

/**
 * Checks if all players are on the same team. If so, return that team; if not, return -1;
 * if there are no players, return team MAX_PLAYERS.
 */
int allPlayersOnSameTeam(int except);

bool multiplayPlayersCanCheckReady();
bool multiplayPlayersShouldCheckReady();
void handlePossiblePlayersShouldCheckReadyChange(bool previousPlayersShouldCheckReadyValue);

bool multiplayPlayersReady();
bool multiplayIsStartingGame();

bool sendReadyRequest(UBYTE player, bool bReady);

/**
 * Updates structure limit flags. Flags indicate which structures are disabled.
 */
void updateStructureDisabledFlags();

std::shared_ptr<W_BUTTON> addMultiBut(WIDGET &parent, UDWORD id, UDWORD x, UDWORD y, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc = MAX_PLAYERS, uint8_t alpha = 255);
/**
 * @deprecated use `addMultiBut(WIDGET &parent, UDWORD id, UDWORD x, UDWORD y, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc = MAX_PLAYERS, uint8_t alpha = 255)` instead
 **/
std::shared_ptr<W_BUTTON> addMultiBut(const std::shared_ptr<W_SCREEN> &screen, UDWORD formid, UDWORD id, UDWORD x, UDWORD y, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc = MAX_PLAYERS, uint8_t alpha = 255);
std::shared_ptr<WzMultiButton> makeMultiBut(UDWORD id, UDWORD width, UDWORD height, const char *tipres, UDWORD norm, UDWORD down, UDWORD hi, unsigned tc, uint8_t alpha = 255);

AtlasImage mpwidgetGetFrontHighlightImage(AtlasImage image);
bool changeColour(unsigned player, int col, uint32_t responsibleIdx);

// The lobby's requests. The host applies them at once. A client sends them to the host, whose handler checks them.
// Screens call them through the checks in multilobbyactions.h.
bool SendTeamRequest(UBYTE player, UBYTE chosenTeam);
bool SendPositionRequest(UBYTE player, UBYTE position);
bool SendFactionRequest(UBYTE player, UBYTE faction);
bool SendPlayerSlotTypeRequest(uint32_t player, bool isSpectator);
// Host only: what the AI and difficulty choosers do. Screens call them through the checks in multilobbyactions.h.
/// Make the slot open (AI_OPEN, for players or, with isSpectatorSlot, for spectators) or closed (AI_CLOSED)
void multiLobbyHostSetSlotEmpty(uint32_t player, int8_t ai, bool isSpectatorSlot);
/// Put the AI with index `ai` in the slot
void multiLobbyHostSetSlotAI(uint32_t player, int8_t ai);
/// Give every other AI player the slot's AI and difficulty
void multiLobbyHostCopyAIToOthers(uint32_t player);
/// Set the slot's AI difficulty
void multiLobbyHostSetDifficulty(uint32_t player, AIDifficulty difficulty);
/// Set a match option, without checking the locks. Screens call them through the checks in multilobbyactions.h.
void multiLobbyApplyScavengers(int value);
void multiLobbyApplyAlliances(int value);
void multiLobbyApplyPower(int value);
void multiLobbyApplyBases(int value);
void multiLobbyApplyTechLevel(int value);
void multiLobbyApplyUnitLimit(int value);
/// Host only: what the /mute and /unmute lobby commands do
bool multiLobbyHostSetFreeChat(uint32_t player, bool freeChatEnabled);
void sendRoomChatMessage(char const *text, bool skipLocalDisplay = false);

extern char sPlayer[128];
extern bool multiintDisableLobbyRefresh; // gamefind
extern std::string defaultSkirmishAI;

void frontendCycleAIs();
void setDefaultSkirmishAI(const std::string& name);
std::string getDefaultSkirmishAI(const bool& displayNameOnly=false);

void kickPlayer(uint32_t player_id, const char *reason, LOBBY_ERROR_TYPES type, bool banPlayer = false);
void displayKickReasonPopup(const std::string &reason);

struct Sha256;
class ResourceLoadingController;

/// Loads the lobby's preview of the game's map on a background task
void multiLobbyRequestMapPreview();
/// Drops the requests made so far (their previews won't be shown)
void multiLobbyCancelMapPreview();

bool changeReadyStatus(UBYTE player, bool bReady);
WzString formatGameName(WzString name);
void sendRoomSystemMessage(char const *text);
void sendRoomNotifyMessage(char const *text);
void sendRoomSystemMessageToSingleReceiver(char const *text, uint32_t receiver, bool skipLocalDisplay = false);
void displayRoomSystemMessage(char const *text);
void displayRoomNotifyMessage(char const *text);
void displayLobbyDisabledNotification();

void multiLobbyHandleHostOptionsChanges(const std::array<bool, MAX_CONNECTED_PLAYERS>& priorHostChatPermissions);

void multiLobbyRandomizeOptions();

bool SendColourRequest(UBYTE player, UBYTE col);

void handleAutoReadyRequest();

void multiClearHostRequestMoveToPlayer(uint32_t playerIdx);
void lobbyRequestRateLimitsNotifyIndexSwap(uint32_t playerIndexA, uint32_t playerIndexB);
void lobbyRequestRateLimitsReset(uint32_t playerIndex);
bool lobbyNameChangeRequestAllowed(uint32_t sender);
bool lobbyPresenceRequestAllowed(uint32_t sender);

// MARK: - The lobby's actions, as the lobby screens take them

// Each checks its rule (multilobbyactions.h) first, then does what the lobby always did around the request:
// resetting Ready, and the host's notice to the room.
bool multiLobbyChooseTeam(uint32_t player, uint32_t team);
bool multiLobbyChooseColour(uint32_t player, uint32_t colour);
bool multiLobbyChooseFaction(uint32_t player, FactionID faction);
/// Kick or ban the player (host)
bool multiLobbyKickPlayer(uint32_t player, bool ban);
/// The host moves the player to the spectators. A player asks the host to move them
bool multiLobbyMoveToSpectators(uint32_t player);
/// A spectator asks the host to play. The host asks a spectator to play
bool multiLobbyMoveToPlayers(uint32_t player);
/// The host swaps the spectator into the player slot `target` (when no player slot is open)
bool multiLobbySwapSpectatorIntoSlot(uint32_t spectator, uint32_t target);
/// The host empties the slot (open, closed or open to spectators) or puts an AI in it, if no player joined it since
bool multiLobbySetSlotEmpty(uint32_t player, LobbyEmptySlot kind);
bool multiLobbySetSlotAI(uint32_t player, int8_t ai);
/// Flips the player's Ready, and the host starts the game once everyone is ready. False if the rules refused it.
/// `beforeRequest` runs once the rules allow it, before the request goes out (ex. to lock the Ready button).
bool multiLobbyToggleReady(uint32_t player, const std::function<void ()> &beforeRequest = nullptr);

// MARK: - What the lobby screens show

/// Room messages go to the sink instead of the lobby's chat box, while one is set
typedef std::function<void (const RoomMessage &)> RoomMessageSink;

struct MultiLobbyPresence
{
	LOBBY_PRESENCE status = LOBBY_PRESENCE::HERE;
	uint32_t backAt = 0; ///< realTime they said they'd be back (0: not said)
};

/// The player's lobby status (HERE for an empty slot)
MultiLobbyPresence multiLobbyPresence(uint32_t player);
/// Asks the host to show this computer's player as stepped away, or back (through the lobby rules)
bool multiLobbySetPresence(LOBBY_PRESENCE status, uint32_t backInSeconds);
/// NET_LOBBY_STATUS_REQUEST (host only)
bool recvLobbyPresenceRequest(NETQUEUE queue);

/// What a lobby admin asks the host to do (NET_ADMIN_ACTION_REQUEST). The values go over the network.
enum class LobbyAdminAction : uint8_t
{
	SetScavengers = 0,
	SetAlliances = 1,
	SetPower = 2,
	SetBases = 3,
	KickPlayer = 4,
	BanPlayer = 5,
};
constexpr LobbyAdminAction LOBBY_ADMIN_ACTION_LAST = LobbyAdminAction::BanPlayer;
/// An admin's computer asks the host: `value` is the match option's new value, and `target` the player to kick or
/// ban. Screens call it through the checks in multilobbyactions.h.
bool sendLobbyAdminActionRequest(LobbyAdminAction action, uint32_t target, int32_t value);
/// NET_ADMIN_ACTION_REQUEST, on the host: the sender must be a verified admin, and is limited in how often they
/// ask. The host then does what they ask if the lobby rules allow it from their slot, and tells the room.
bool recvLobbyAdminActionRequest(NETQUEUE queue);
void multiLobbySetRoomMessageSink(const RoomMessageSink &sink);
RoomMessage buildMessage(int32_t sender, const char *text);

/// The map preview: the map's picture and where each player starts on it
struct MultiLobbyMapPreview
{
	iV_Image image;                                ///< RGB (empty without a map to show)
	std::array<Vector2i, MAX_PLAYERS> starts;      ///< each player's start, in the image's pixels (-1 if none)
	bool known = false;                            ///< the map is here (else it may still be downloading)
	Vector2i mapSize = Vector2i(0, 0);             ///< in tiles
	int tileset = -1;                              ///< a MAP_TILESET (-1 if unknown)
	uint32_t generation = 0;                       ///< changes with each new preview
};
const MultiLobbyMapPreview &multiLobbyMapPreview();
/// The map preview goes to multiLobbyMapPreview() only, instead of the screen's backdrop
void multiLobbySetPreviewOffBackdrop(bool value);

// ////////////////////////////////////////////////////////////////
// CONNECTION SCREEN

#define CON_TYPESID_START	10105
#define CON_TYPESID_END		10128

#define CON_SETTINGS		10130
#define CON_SETTINGS_LABEL	10131
#define CON_SETTINGSX		220 + D_W
#define	CON_SETTINGSY		190 + D_H
#define CON_SETTINGSWIDTH	200
#define CON_SETTINGSHEIGHT	100

#define CON_OK				10101
#define CON_OKX				CON_SETTINGSWIDTH-MULTIOP_OKW*2-13
#define CON_OKY				CON_SETTINGSHEIGHT-MULTIOP_OKH-3

#define CON_CANCEL			10102

#define CON_PHONE			10132
#define CON_PHONEX			20

#define CON_IP				10133
#define CON_IPX				20
#define CON_IPY				45

#define CON_IP_CANCEL		10134

#define CON_SPECTATOR_BOX	10135

//for clients
#define CON_PASSWORD		10139
#define CON_PASSWORDYES		10141
#define CON_PASSWORDNO		10142


// ////////////////////////////////////////////////////////////////
// GAME FIND SCREEN

#define GAMES_GAMEHEADER	10200
#define GAMES_GAMELIST		10201
#define GAMES_MAX           100
#define GAMES_GAMEWIDTH		525
#define GAMES_GAMEHEIGHT	28
// We can have a max of 4 icons for status, current icon size if 36x25.
#define GAMES_STATUS_START 378
#define GAMES_GAMENAME_START 2
#define GAMES_MAPNAME_START 168
#define GAMES_MODNAME_START 168 + 6		// indent a bit
#define GAMES_PLAYERS_START 342

// ////////////////////////////////////////////////////////////////
// GAME OPTIONS SCREEN

#define MULTIOP_PLAYERS			10231
#define MULTIOP_PLAYERSX		315
#define MULTIOP_PLAYERSY		1
#define MULTIOP_PLAYER_START	102350		//list of players
#define MULTIOP_PLAYER_END		102381
#define MULTIOP_PLAYERSW		298
#define MULTIOP_PLAYERS_TABS	10232
#define MULTIOP_PLAYERS_TABS_H	24
#define MULTIOP_PLAYERSH		(384 + MULTIOP_PLAYERS_TABS_H + 1)
#define MULTIOP_BLIND_WAITING_ROOM	10233

#define MULTIOP_ROW_WIDTH		298

//Team chooser
#define MULTIOP_TEAMS_START		102310			//List of teams
#define MULTIOP_TEAMS_END		102341
#define MULTIOP_TEAMSWIDTH		28
#define	MULTIOP_TEAMSHEIGHT		38

#define MULTIOP_TEAMCHOOSER_FORM		102800
#define MULTIOP_TEAMCHOOSER				102810
#define MULTIOP_TEAMCHOOSER_END     	102841
#define MULTIOP_TEAMCHOOSER_KICK		10289
#define MULTIOP_TEAMCHOOSER_SPECTATOR	10288
#define MULTIOP_TEAMCHOOSER_BAN			10287

#define MULTIOP_INLINE_OVERLAY_ROOT_FRM	10286

// 'Ready' button
#define MULTIOP_READY_FORM_ID		102900
#define MULTIOP_READY_START         (MULTIOP_READY_FORM_ID + MAX_CONNECTED_PLAYERS + 1)
#define	MULTIOP_READY_END           (MULTIOP_READY_START + MAX_CONNECTED_PLAYERS - 1)
#define MULTIOP_READY_WIDTH			41
#define MULTIOP_READY_HEIGHT		38

#define MULTIOP_PLAYERWIDTH		282
#define	MULTIOP_PLAYERHEIGHT	38

#define MULTIOP_OPTIONS			10250
#define MULTIOP_OPTIONSX		32
#define MULTIOP_OPTIONSY		1
#define MULTIOP_OPTIONSW		284
#define MULTIOP_OPTIONSH		MULTIOP_PLAYERSH

#define MULTIOP_EDITBOXW		201
#define	MULTIOP_EDITBOXH		30

#define	MULTIOP_BLUEFORMW		231

#define	MROW1					6

#define MCOL0					45
#define MCOL1					(MCOL0+26+10)	// rem 10 for 4 lines.
#define MCOL2					(MCOL1+38)
#define MCOL3					(MCOL2+38)
#define MCOL4					(MCOL3+38)

#define MULTIOP_PNAME_ICON		10252
#define MULTIOP_PNAME			10253

#define MULTIOP_REFRESH			10275

#define MULTIOP_FILTER_TOGGLE   30277

#define MULTIOP_STRUCTLIMITS	21277	// we are using 10277 already

#define MULTIOP_CANCELX			6
#define MULTIOP_CANCELY			6

#define MULTIOP_CHATBOX			10278
#define MULTIOP_CHATBOXX		MULTIOP_OPTIONSX
#define MULTIOP_CHATBOXY		MULTIOP_PLAYERSH
#define MULTIOP_CHATBOXW		((MULTIOP_PLAYERSX+MULTIOP_PLAYERSW) - MULTIOP_OPTIONSX)

#define MULTIOP_CONSOLEBOX		0x1A001		// TODO: these should be enums!
#define MULTIOP_CONSOLEBOXX		MULTIOP_OPTIONSX
#define MULTIOP_CONSOLEBOXY		422
#define MULTIOP_CONSOLEBOXW		((MULTIOP_PLAYERSX + MULTIOP_PLAYERSW) - MULTIOP_OPTIONSX)
#define MULTIOP_CONSOLEBOXH		64

#define MULTIOP_CHATEDIT		10279
#define MULTIOP_CHATEDITX		4
#define MULTIOP_CHATEDITH		20
#define	MULTIOP_CHATEDITW		(MULTIOP_CHATBOXW - 8)

#define MULTIOP_COLCHOOSER_FORM         10280
#define MULTIOP_COLCHOOSER              102711 //10281
#define MULTIOP_COLCHOOSER_END          102742 //10288

#define MULTIOP_COLOUR_START		10332
#define MULTIOP_COLOUR_END		(MULTIOP_COLOUR_START + MAX_PLAYERS)
#define MULTIOP_COLOUR_WIDTH		29

#define MULTIOP_AI_FORM			(MULTIOP_COLOUR_END + 1)
#define MULTIOP_AI_START		(MULTIOP_AI_FORM + 1)
#define MULTIOP_AI_END			(MULTIOP_AI_START * MAX_PLAYERS)
#define MULTIOP_AI_OPEN			(MULTIOP_AI_END + 1)
#define MULTIOP_AI_CLOSED		(MULTIOP_AI_END + 2)
#define MULTIOP_AI_SPECTATOR	(MULTIOP_AI_END + 3)

#define MULTIOP_DIFFICULTY_INIT_START	(MULTIOP_AI_END + 4)
#define	MULTIOP_DIFFICULTY_INIT_END	(MULTIOP_DIFFICULTY_INIT_START + MAX_PLAYERS)

#define MULTIOP_DIFFICULTY_CHOOSE_START	(MULTIOP_DIFFICULTY_INIT_END + 1)
#define MULTIOP_DIFFICULTY_CHOOSE_END	(MULTIOP_DIFFICULTY_CHOOSE_START + MAX_PLAYERS)

#define MULTIOP_ADD_SPECTATOR_SLOTS	(MULTIOP_DIFFICULTY_CHOOSE_END + 1)

#define MULTIOP_FACTION_START		(MULTIOP_ADD_SPECTATOR_SLOTS + 100000)
#define MULTIOP_FACTION_END		(MULTIOP_FACTION_START + MAX_PLAYERS)
#define MULTIOP_FACTION_WIDTH		31
#define MULTIOP_FACCHOOSER		(MULTIOP_FACTION_END + 1)
#define MULTIOP_FACCHOOSER_END		(MULTIOP_FACCHOOSER + NUM_FACTIONS)
#define MULTIOP_FACCHOOSER_FORM		(MULTIOP_FACCHOOSER_END+1)


// ///////////////////////////////
// Many Button Variations..

#define	CON_NAMEBOXWIDTH		CON_SETTINGSWIDTH-CON_PHONEX
#define	CON_NAMEBOXHEIGHT		15

#define MULTIOP_OKW			37
#define MULTIOP_OKH			24

#define MULTIOP_BUTW			35
#define MULTIOP_BUTH			24

#endif // __INCLUDED_SRC_MULTIINT_H__
