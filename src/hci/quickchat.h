// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2023-2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/

#pragma once

#include "lib/widget/widget.h"
#include "lib/widget/form.h"

#include <unordered_set>
#include <unordered_map>
#include <chrono>
#include <string>
#include <vector>

#define FOREACH_QUICKCHATMSG(MSG) \
	/* LOBBY ONLY */ \
	MSG(LOBBY_GREETING_WAVE) \
	MSG(LOBBY_GREETING_WELCOME) \
	MSG(LOBBY_DESIRE_TO_SPECTATE) \
	MSG(LOBBY_DESIRE_TO_PLAY) \
	MSG(LOBBY_DESIRE_TO_SWITCH_TEAMS) \
	MSG(LOBBY_REQUEST_CHECK_READY) \
	\
	/* ALL (lobby + in-game global *and* team) */ \
	\
	MSG(REQUEST_PLEASE_WAIT) \
	MSG(REQUEST_LETS_GO) \
	\
	MSG(NOTICE_ALMOST_READY) \
	MSG(NOTICE_READY) \
	MSG(NOTICE_BRB) \
	MSG(NOTICE_I_AM_BACK) \
	\
	MSG(REACTIONS_YES) \
	MSG(REACTIONS_NO) \
	MSG(REACTIONS_MAYBE) \
	MSG(REACTIONS_NOT_YET) \
	MSG(REACTIONS_SOON) \
	MSG(REACTIONS_THANK_YOU) \
	MSG(REACTIONS_NO_PROBLEM) \
	\
	/* In-game reactions (global + team) */ \
	MSG(REACTIONS_WELL_PLAYED) \
	MSG(REACTIONS_CENSORED) \
	MSG(REACTIONS_SORRY_DO_NOT_UNDERSTAND_PLEASE_USE_QUICK_CHAT) \
	\
	/* Global Taunts */ \
	MSG(REACTIONS_TAUNT_GET_READY) \
	MSG(REACTIONS_TAUNT_YOURE_GOING_TO_REGRET_THAT) \
	MSG(REACTIONS_TAUNT_BARELY_A_SCRATCH) \
	\
	/* Team communication */ \
	MSG(TEAM_REQUEST_ATTACK_NOW) \
	MSG(TEAM_REQUEST_GROUP_UP) \
	MSG(TEAM_REQUEST_SPLIT_UP) \
	MSG(TEAM_REQUEST_FOCUS_ATTACKS_WHERE_MARKED) \
	MSG(TEAM_REQUEST_RETREAT) \
	MSG(TEAM_REQUEST_NEED_HELP) \
	MSG(TEAM_REQUEST_LEFT_SIDE) \
	MSG(TEAM_REQUEST_RIGHT_SIDE) \
	MSG(TEAM_REQUEST_TRANSFER_UNITS) \
	MSG(TEAM_REQUEST_TRANSFER_REBUILD) \
	\
	MSG(TEAM_NOTICE_ATTACKING_NOW) \
	MSG(TEAM_NOTICE_ON_MY_WAY) \
	MSG(TEAM_NOTICE_OPPONENTS_COMING) \
	MSG(TEAM_NOTICE_BEING_ATTACKED) \
	MSG(TEAM_NOTICE_RUSHING_OILS) \
	MSG(TEAM_NOTICE_OPPONENTS_RUSHING_OILS) \
	MSG(TEAM_NOTICE_DONT_HAVE_POWER) \
	\
	MSG(TEAM_SUGGESTION_BUILD_MORE_UNITS) \
	MSG(TEAM_SUGGESTION_BUILD_DIFFERENT_UNITS) \
	MSG(TEAM_SUGGESTION_CHECK_TEAM_STRATEGY) \
	MSG(TEAM_SUGGESTION_RESEARCH_DIFFERENT_TECH) \
	MSG(TEAM_SUGGESTION_KEEP_RESEARCH_BUSY) \
	MSG(TEAM_SUGGESTION_BUILD_ANTI_AIR) \
	MSG(TEAM_SUGGESTION_REPAIR_UNITS) \
	MSG(TEAM_SUGGESTION_BUILD_REPAIR_FACILITIES) \
	MSG(TEAM_SUGGESTION_BUILD_POWER_GEN) \
	MSG(TEAM_SUGGESTION_BUILD_CAPTURE_OILS) \
	\
	/* Team reactions */ \
	MSG(REACTIONS_TEAM_THAT_DIDNT_GO_WELL) \
	MSG(REACTIONS_TEAM_I_HAVE_ANOTHER_PLAN) \
	\
	/* End game reactions */ \
	MSG(REACTIONS_ENDGAME_GOOD_GAME) \
	MSG(REACTIONS_ENDGAME_I_GIVE_UP) \
	MSG(REACTIONS_ENDGAME_SORRY_HAVE_TO_LEAVE) \
	\
	/* FROM THIS POINT ON - ONLY INTERNAL MESSAGES! */ \
	/* WZ-generated internal messages - not for users to deliberately send */ \
	MSG(INTERNAL_MSG_DELIVERY_FAILURE_TRY_AGAIN) /* This should always be the first internal message! */ \
	MSG(INTERNAL_LOBBY_NOTICE_MAP_DOWNLOADED) \
	MSG(INTERNAL_ADMIN_ACTION_NOTICE) \
	MSG(INTERNAL_LOCALIZED_LOBBY_NOTICE) \
	MSG(INTERNAL_LOCALIZED_HOST_NOTICE) \
	MSG(INTERNAL_LOBBY_COMMAND_RESPONSE)

#define GENERATE_ENUM(ENUM) ENUM,

enum class WzQuickChatMessage : uint32_t
{
	FOREACH_QUICKCHATMSG(GENERATE_ENUM)
	// Always last
	MESSAGE_COUNT
};

constexpr uint32_t WzQuickChatMessage_FIRST_INTERNAL_MSG_VALUE = static_cast<uint32_t>(WzQuickChatMessage::INTERNAL_MSG_DELIVERY_FAILURE_TRY_AGAIN);

const char* to_display_string(WzQuickChatMessage msg);
bool to_WzQuickChatMessage(uint32_t value, WzQuickChatMessage& output);

std::unordered_map<std::string, uint32_t> getWzQuickChatMessageValueMap();

enum class WzQuickChatContext
{
	Lobby,
	InGame
};

enum class WzQuickChatMode
{
	Global,
	Team,
	Cheats,
	EndGame
};

struct WzQuickChatTargeting
{
	bool all = false;
	bool humanTeammates = false;
	bool aiTeammates = false;
	std::unordered_set<uint32_t> specificPlayers;

public:
	static WzQuickChatTargeting targetAll();

public:
	void reset();
	bool noTargets() const;
};

struct WzQuickChatMessageData
{
	uint32_t dataContext = 0;
	uint32_t dataA = 0;
	uint32_t dataB = 0;
};

// Begin: DataContext Enums for specific messages
namespace WzQuickChatDataContexts {

// - INTERNAL_ADMIN_ACTION_NOTICE
namespace INTERNAL_ADMIN_ACTION_NOTICE {
	enum class Context : uint32_t
	{
		Invalid = 0,
		Team,
		Position,
		Color,
		Faction,
		// For the following contexts: the last parameter is the target player index
		Kick,
		Ban,
		MoveToSpectators,
		AskSpectatorToPlay,
		// For the following contexts: the last parameter is the new value of the setting (not a target player index)
		Scavengers,
		Alliances,
		Power,
		Base,
		// Sent only to the admin that requested an action (the last parameter is unused)
		RequestFailed
	};
	WzQuickChatMessageData constructMessageData(Context ctx, uint32_t responsiblePlayerIdx, uint32_t targetPlayerIdxOrValue);
} // namespace INTERNAL_ADMIN_ACTION_NOTICE

// - INTERNAL_LOCALIZED_LOBBY_NOTICE
namespace INTERNAL_LOCALIZED_LOBBY_NOTICE {
	enum class Context : uint32_t
	{
		Invalid = 0,
		NotReadyKickWarning,
		NotReadyKicked,
		PlayerShouldCheckReadyNotice
	};
	WzQuickChatMessageData constructMessageData(Context ctx, uint32_t targetPlayerIdx, uint32_t additionalData);
} // namespace INTERNAL_LOCALIZED_LOBBY_NOTICE

// - INTERNAL_LOCALIZED_HOST_NOTICE
namespace INTERNAL_LOCALIZED_HOST_NOTICE {
	enum class Context : uint32_t
	{
		Invalid = 0,
		LagKickWarning,
		LagKicked,
		DesyncKickWarning,
		DesyncKicked,
		DataIntegrityKicked,
		IncompatibleModKicked,
		InvalidCommandKicked,
		InvalidMessageKicked,
		AccessLevelKicked,
		IndexChangeNotAckedKicked,
		VoteKickFor,
		VoteKickAgainst,
		VoteKickSucceeded,
		VoteKickFailed,
		VoteKickTimedOut,
		MapChangeVoteAllowed,
		SpectatorMovedToPlayers,
		PlayerMovedToSpectators,
		MoveToPlayersFailedNoSlot,
		HostKickedPlayer,
		HostBannedPlayer,
		HostMovedPlayerToSpectators,
		MovingPlayerToSpectators,
		AskingSpectatorToMoveToPlayers,
		KickingPlayer,
		AdminKickedPlayer,
		AdminBannedPlayer,
		HostStartingGame,
		MinPlayersToStart,
		LimitsReset,
		LobbySlashCommandsEnabled
	};
	WzQuickChatMessageData constructMessageData(Context ctx, uint32_t additionalData = 0, optional<uint32_t> targetPlayerIdx = nullopt);
} // namespace INTERNAL_LOCALIZED_HOST_NOTICE

// - INTERNAL_LOBBY_COMMAND_RESPONSE
namespace INTERNAL_LOBBY_COMMAND_RESPONSE {
	enum class Command : uint32_t
	{
		None = 0,
		Help,
		Admin,
		Me,
		Team,
		HostExit,
		Kick,
		Ban,
		Swap,
		Base,
		Alliance,
		Scav,
		MakeSpec,
		MakePlayer,
		Mute,
		Unmute
	};
	enum class Context : uint32_t
	{
		Invalid = 0,
		Help,
		AdminList,
		MyInfo,
		WaitingForSync,
		AdminOnly,
		HostOnly,
		Usage,
		InvalidValue,
		CannotTargetHost,
		UseUIToMoveSelf,
		CommandFailed,
		TeamChanged,
		Swapped,
		BaseSet,
		AllianceSet,
		ScavSet
	};
	WzQuickChatMessageData constructMessageData(Context ctx, Command cmd = Command::None, uint32_t additionalData = 0);
} // namespace INTERNAL_LOBBY_COMMAND_RESPONSE

} // namespace WzQuickChatDataContexts

void sendAdminActionNotice(WzQuickChatDataContexts::INTERNAL_ADMIN_ACTION_NOTICE::Context ctx, uint32_t responsiblePlayerIdx, uint32_t targetPlayerIdxOrValue, optional<uint32_t> receiver = nullopt);
void sendHostNotice(WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context ctx, uint32_t additionalData = 0, optional<uint32_t> targetPlayerIdx = nullopt);
void sendHostNoticeToPlayer(uint32_t receiver, WzQuickChatDataContexts::INTERNAL_LOCALIZED_HOST_NOTICE::Context ctx, uint32_t additionalData = 0, optional<uint32_t> targetPlayerIdx = nullopt);
void sendLobbyCommandResponse(optional<uint32_t> receiver, WzQuickChatDataContexts::INTERNAL_LOBBY_COMMAND_RESPONSE::Context ctx, WzQuickChatDataContexts::INTERNAL_LOBBY_COMMAND_RESPONSE::Command cmd = WzQuickChatDataContexts::INTERNAL_LOBBY_COMMAND_RESPONSE::Command::None, uint32_t additionalData = 0);

struct WzQuickChatSectionInfo
{
	std::string title;
	std::vector<WzQuickChatMessage> messages;
};
// The in-game messages of a mode (Global, Team or EndGame), by section, as the quick chat panel shows them
std::vector<WzQuickChatSectionInfo> quickChatInGameSections(WzQuickChatMode mode);
// The local player's teammates and allies, humans and AIs (the Team mode's recipients)
std::vector<uint32_t> quickChatTeammates();
// The Team mode's recipients until the player chooses: human teammates in a networked game, AI teammates in a skirmish
WzQuickChatTargeting quickChatDefaultTeamTargeting();

std::shared_ptr<W_FORM> createQuickChatForm(WzQuickChatContext context, const std::function<void ()>& onQuickChatSent, optional<WzQuickChatMode> startingPanel = nullopt);

void quickChatInitInGame();

struct NETQUEUE;
void sendQuickChat(WzQuickChatMessage message, uint32_t fromPlayer, WzQuickChatTargeting targeting, optional<WzQuickChatMessageData> messageData = nullopt);
bool recvQuickChat(NETQUEUE queue);

// message throttling, spam prevention
void recordPlayerMessageSent(uint32_t playerIdx);
optional<std::chrono::steady_clock::time_point> playerSpamMutedUntil(uint32_t playerIdx);
void playerSpamMuteNotifyIndexSwap(uint32_t playerIndexA, uint32_t playerIndexB);
void playerSpamMuteReset(uint32_t playerIndex);
