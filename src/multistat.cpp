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
 * MultiStat.c
 *
 * Alex Lee , pumpkin studios, EIDOS
 *
 * load / update / store multiplayer statistics for league tables etc...
 */

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "lib/framework/file.h"
#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/i18n.h"
#include "lib/netplay/nettypes.h"

#include "activity.h"
#include "clparse.h"
#include "main.h"
#include "mission.h" // for cheats
#include "multistat.h"
#include "profiles.h"
#include "urlrequest.h"
#include "stdinreader.h"
#include "multilobbycommands.h"
#include "lib/netplay/netsessions.h"
#include "lib/framework/displayname.h"

#include <ctime>
#include <utility>
#include <memory>
#include <chrono>
#include <SQLiteCpp/SQLiteCpp.h>

// ////////////////////////////////////////////////////////////////////////////
// STATS STUFF
// ////////////////////////////////////////////////////////////////////////////
static PLAYERSTATS playerStats[MAX_CONNECTED_PLAYERS];

static Identity hostVerifiedJoinIdentities[MAX_CONNECTED_PLAYERS];
static bool unsignedReveal[MAX_CONNECTED_PLAYERS] = {};   ///< on a client, the player's list didn't hold its session with this client
static optional<std::chrono::steady_clock::time_point> revealDeadline;   ///< on the host, while reveals wait for lists


PlayerStatsRank getPlayerStatsRank(const PLAYERSTATS &stats)
{
	PlayerStatsRank rank;
	rank.newPlayer = stats.played < 5;
	rank.stars[0] = stats.totalKills > 600 ? 1 : stats.totalKills > 300 ? 2 : stats.totalKills > 150 ? 3 : 0;
	rank.stars[1] = stats.played > 200 ? 1 : stats.played > 100 ? 2 : stats.played > 50 ? 3 : 0;
	rank.stars[2] = stats.wins > 80 ? 1 : stats.wins > 40 ? 2 : stats.wins > 10 ? 3 : 0;
	rank.medal = stats.wins >= 24 && stats.wins > 8 * stats.losses ? 1 : stats.wins >= 12 && stats.wins > 4 * stats.losses ? 2 : stats.wins >= 6 && stats.wins > 2 * stats.losses ? 3 : 0;
	return rank;
}

// ////////////////////////////////////////////////////////////////////////////
// Get Player's stats
PLAYERSTATS const &getMultiStats(UDWORD player)
{
	return playerStats[player];
}

const Identity& getVerifiedJoinIdentity(UDWORD player)
{
	ASSERT(player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", player);
	if (NetPlay.isHost)
	{
		return hostVerifiedJoinIdentities[player];
	}
	else
	{
		if (game.blindMode == BLIND_MODE::NONE && ingame.VerifiedIdentity[player])
		{
			return playerStats[player].identity;
		}
		else if (unsignedReveal[player])
		{
			static const Identity none;
			return none;
		}
		else
		{
			return hostVerifiedJoinIdentities[player];
		}
	}
}

bool isVerifiedJoinIdentity(UDWORD player, const Identity& identity)
{
	ASSERT_OR_RETURN(false, player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", player);
	const Identity& joinIdentity = getVerifiedJoinIdentity(player);
	return !joinIdentity.empty() && !identity.empty() && joinIdentity.id() == identity.id();
}

// In blind games, it returns the verified join identity (if executed on the host, or on all clients after the reveal)
// In regular games, it returns the player's identity
TrueIdentity getTruePlayerIdentity(UDWORD player)
{
	if (game.blindMode != BLIND_MODE::NONE)
	{
		// In blind games, always output the join identity (other players only know the room key until the reveal)
		return {hostVerifiedJoinIdentities[player], !hostVerifiedJoinIdentities[player].empty() && !unsignedReveal[player]};
	}
	else
	{
		return {playerStats[player].identity, ingame.VerifiedIdentity[player]};
	}
}

// Should be used when a player identity is to be output (in logs, or otherwise accessible to the user)
const Identity& getOutputPlayerIdentity(UDWORD player)
{
	return getTruePlayerIdentity(player).identity;
}

bool swapPlayerMultiStatsLocal(uint32_t playerIndexA, uint32_t playerIndexB)
{
	if (playerIndexA >= MAX_CONNECTED_PLAYERS || playerIndexB >= MAX_CONNECTED_PLAYERS)
	{
		return false;
	}
	std::swap(playerStats[playerIndexA], playerStats[playerIndexB]);
	std::swap(hostVerifiedJoinIdentities[playerIndexA], hostVerifiedJoinIdentities[playerIndexB]);
	std::swap(unsignedReveal[playerIndexA], unsignedReveal[playerIndexB]);

	// sessions are bound to slots, so every one with a moved player is made again
	NETsessionsSwapPlayers(static_cast<uint8_t>(playerIndexA), static_cast<uint8_t>(playerIndexB));
	NETsessionsStartHandshakes();
	return true;
}

// ////////////////////////////////////////////////////////////////////////////
// Set Player's stats
bool setMultiStats(uint32_t playerIndex, PLAYERSTATS plStats)
{
	if (playerIndex >= MAX_CONNECTED_PLAYERS)
	{
		return true;
	}
	playerStats[playerIndex] = std::move(plStats);
	return true;
}

bool clearPlayerMultiStats(uint32_t playerIndex)
{
	setMultiStats(playerIndex, PLAYERSTATS());
	NETsessionsClearPlayer(static_cast<uint8_t>(playerIndex));
	if (NetPlay.isHost)
	{
		hostVerifiedJoinIdentities[playerIndex] = Identity();
	}
	return true;
}

bool multiStatsBeginRoom(PLAYERSTATS const &stats, char const *name, std::vector<uint8_t> const &hostCertificate)
{
	const Identity &identity = stats.identity;
	if (!identity.hasPrivate())
	{
		ASSERT(false, "No private keys for the local identity");
		return false;
	}
	Profile const *active = activeProfile();
	if (!active || active->id() != identity.id())
	{
		debug(LOG_ERROR, "Hosting or joining a game needs a saved profile");
		return false;
	}
	RoomProfile profile;
	profile.name = sanitizePlayerName(name);
	if (!roomProfileNameIsValid(profile.name))
	{
		// (ex. a name from before that mixes scripts, which sanitizing can't fix)
		debug(LOG_WARNING, "Joining as \"Player\": \"%s\" isn't a valid player name", profile.name.c_str());
		profile.name = "Player";
	}
	profile.played = stats.played;
	profile.wins = stats.wins;
	profile.losses = stats.losses;
	profile.kills = stats.totalKills;
	profile.score = stats.totalScore;
	revealDeadline.reset();
	return NETsessionsBeginRoom(identity, profile, hostCertificate.empty() ? RoomCertHash() : roomCertificateHash(hostCertificate));
}

/// Takes the identity, name and stats of \p playerIndex from its certificate (or clears them, while blind)
static void multiStatsUseCertificate(uint32_t playerIndex, RoomCertificate const *cert)
{
	if (cert)
	{
		sstrcpy(NetPlay.players[playerIndex].name, cert->profile.name.c_str());
	}
	PLAYERSTATS &stats = playerStats[playerIndex];
	const IdentityId previousId = stats.identity.id();
	stats.identity = cert ? cert->identity : Identity();
	stats.played = cert ? cert->profile.played : 0;
	stats.wins = cert ? cert->profile.wins : 0;
	stats.losses = cert ? cert->profile.losses : 0;
	stats.totalKills = cert ? cert->profile.kills : 0;
	stats.totalScore = cert ? cert->profile.score : 0;
	if (stats.identity.id() == previousId)
	{
		return;
	}
	ingame.VerifiedIdentity[playerIndex] = false;
	ingame.PingTimes[playerIndex] = PING_LIMIT;
	if (!ingame.muteChat[playerIndex] && cert)
	{
		// check if the identity was muted before
		auto playerOptions = getStoredPlayerOptions(NetPlay.players[playerIndex].name, stats.identity);
		if (playerOptions.has_value() && playerOptions.value().mutedTime.has_value())
		{
			ingame.muteChat[playerIndex] = (playerOptions.value().mutedTime.value().time_since_epoch().count() > 0);
		}
	}
}

/// A player's certificate holds the hash of the host's certificate, which this client has from the join
static bool madeForThisRoom(RoomCertificate const &cert)
{
	RoomCertificate const *hostCert = NETsessionsCertificate(static_cast<uint8_t>(NetPlay.hostPlayer));
	return hostCert && cert.hostCertificate == roomCertificateHash(hostCert->bytes);
}

static void sendRoomCertificate(uint32_t playerIndex, NETQUEUE queue)
{
	uint8_t player = static_cast<uint8_t>(playerIndex);
	uint8_t kind = ROOM_CERTIFICATE_NONE;
	std::vector<uint8_t> data;
	RoomCertificate const *cert = NETsessionsCertificate(player);
	auto roomKey = NETsessionsRoomKey(player);
	if (playerIndex == realSelectedPlayer && NETsessionsInRoom())
	{
		data = NETsessionsLocalCertificate();
		kind = ROOM_CERTIFICATE_FULL;
	}
	else if (cert && isBlindPlayerInfoState() && playerIndex != NetPlay.hostPlayer)
	{
		data.assign(cert->roomKey.begin(), cert->roomKey.end());
		kind = ROOM_CERTIFICATE_BLIND;
	}
	else if (cert)
	{
		data = cert->bytes;
		kind = ROOM_CERTIFICATE_FULL;
	}
	else if (roomKey.has_value())
	{
		data.assign(roomKey->begin(), roomKey->end());
		kind = ROOM_CERTIFICATE_BLIND;
	}
	auto w = NETbeginEncode(queue, NET_ROOM_CERTIFICATE);
	NETuint8_t(w, player);
	NETuint8_t(w, kind);
	NETbytes(w, data, ROOM_CERT_MAX_BYTES);
	NETend(w);
}

void sendRoomCertificates(uint32_t newcomer)
{
	ASSERT_HOST_ONLY(return);
	for (uint32_t i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		if (i != newcomer && NetPlay.players[i].allocated && i != NetPlay.hostPlayer)
		{
			sendRoomCertificate(i, NETnetQueue(newcomer));
		}
	}
	sendRoomCertificate(newcomer, NETbroadcastQueue(newcomer));
}

bool recvRoomCertificate(NETQUEUE queue)
{
	uint8_t player = 0;
	uint8_t kind = ROOM_CERTIFICATE_NONE;
	std::vector<uint8_t> data;
	auto r = NETbeginDecode(queue, NET_ROOM_CERTIFICATE);
	NETuint8_t(r, player);
	NETuint8_t(r, kind);
	NETbytes(r, data, ROOM_CERT_MAX_BYTES);
	if (!NETend(r) || queue.index != NetPlay.hostPlayer || NetPlay.isHost || player >= MAX_CONNECTED_PLAYERS || player == realSelectedPlayer)
	{
		return false;
	}
	if (player == NetPlay.hostPlayer)
	{
		// (the host's certificate came with the join handshake)
		debug(LOG_INFO, "The host sent a room certificate for itself");
		return false;
	}
	if (kind == ROOM_CERTIFICATE_FULL && game.blindMode != BLIND_MODE::NONE)
	{
		// (a blind player's certificate only comes in the reveal, checked against the player's commitment)
		debug(LOG_INFO, "The host sent a room certificate for blind player %u", static_cast<unsigned>(player));
		return false;
	}
	if (kind == ROOM_CERTIFICATE_FULL)
	{
		auto cert = readRoomCertificate(data);
		if (!cert.has_value() || !madeForThisRoom(cert.value()))
		{
			debug(LOG_INFO, "The host sent an invalid room certificate for player %u", static_cast<unsigned>(player));
			return false;
		}
		NETsessionsSetCertificate(player, std::move(cert.value()));
		multiStatsUseCertificate(player, NETsessionsCertificate(player));
	}
	else if (kind == ROOM_CERTIFICATE_BLIND && data.size() == NOISE_KEY_BYTES && game.blindMode != BLIND_MODE::NONE)
	{
		NoiseKey roomKey;
		std::copy(data.begin(), data.end(), roomKey.begin());
		NETsessionsSetBlindRoomKey(player, roomKey);
		multiStatsUseCertificate(player, nullptr);
	}
	else
	{
		NETsessionsClearPlayer(player);
		multiStatsUseCertificate(player, nullptr);
	}
	NETsessionsStartHandshakes();
	return true;
}

void sendRoomReveal(uint32_t playerIndex)
{
	ASSERT_HOST_ONLY(return);
	ASSERT_OR_RETURN(, !isBlindPlayerInfoState(), "Not time to reveal yet");
	RoomCertificate const *cert = NETsessionsCertificate(static_cast<uint8_t>(playerIndex));
	auto salt = NETsessionsBlindSalt(static_cast<uint8_t>(playerIndex));
	if (!cert || !salt.has_value())
	{
		return;
	}
	uint8_t player = static_cast<uint8_t>(playerIndex);
	std::vector<uint8_t> saltBytes(salt->begin(), salt->end());
	BlindSessions sessions = NETsessionsBlindSessions(player).value_or(BlindSessions());
	auto w = NETbeginEncode(NETbroadcastQueue(), NET_ROOM_REVEAL);
	NETuint8_t(w, player);
	NETbytes(w, cert->bytes, ROOM_CERT_MAX_BYTES);
	NETbytes(w, saltBytes);
	NETbytes(w, sessions.hashes, MAX_CONNECTED_PLAYERS * NOISE_HASH_BYTES);
	NETbytes(w, sessions.signature, ROOM_SIGNATURE_MAX_BYTES);
	NETend(w);
}

bool recvRoomReveal(NETQUEUE queue)
{
	uint8_t player = 0;
	std::vector<uint8_t> certBytes;
	std::vector<uint8_t> saltBytes;
	BlindSessions sessions;
	auto r = NETbeginDecode(queue, NET_ROOM_REVEAL);
	NETuint8_t(r, player);
	NETbytes(r, certBytes, ROOM_CERT_MAX_BYTES);
	NETbytes(r, saltBytes, 64);
	NETbytes(r, sessions.hashes, MAX_CONNECTED_PLAYERS * NOISE_HASH_BYTES);
	NETbytes(r, sessions.signature, ROOM_SIGNATURE_MAX_BYTES);
	if (!NETend(r) || queue.index != NetPlay.hostPlayer || NetPlay.isHost || player >= MAX_CONNECTED_PLAYERS || game.blindMode == BLIND_MODE::NONE)
	{
		return false;
	}
	auto cert = readRoomCertificate(certBytes);
	auto roomKey = NETsessionsRoomKey(player);
	auto commitment = NETsessionsBlindCommitment(player);
	BlindSalt salt = {};
	if (saltBytes.size() == salt.size())
	{
		std::copy(saltBytes.begin(), saltBytes.end(), salt.begin());
	}
	if (player == realSelectedPlayer)
	{
		// (this client's own certificate, as the host revealed it)
		if (certBytes == NETsessionsLocalCertificate())
		{
			hostVerifiedJoinIdentities[player] = playerStats[player].identity;
		}
		return true;
	}
	// the certificate must be made for this room, for the room key played against in that slot, and match the slot's
	// commitment
	if (!cert.has_value() || !madeForThisRoom(cert.value()) || saltBytes.size() != salt.size() || !roomKey.has_value() || cert->roomKey != roomKey.value()
		|| !commitment.has_value() || roomSessionBlindCommitment(salt, certBytes) != commitment.value())
	{
		debug(LOG_INFO, "The host's reveal for player %u doesn't match what they played with", static_cast<unsigned>(player));
		hostVerifiedJoinIdentities[player] = Identity();
		unsignedReveal[player] = false;
		return false;
	}
	// (only the player's own list of its sessions shows it played the session with this client)
	const bool signedByPlayer = NETsessionsBlindSessionsMatch(player, cert->identity, sessions);
	if (!signedByPlayer)
	{
		debug(LOG_INFO, "Player %u didn't sign the session with this client", static_cast<unsigned>(player));
	}
	hostVerifiedJoinIdentities[player] = cert->identity;
	unsignedReveal[player] = !signedByPlayer;
	return true;
}

#define REVEAL_WAIT		std::chrono::seconds(10)

void multiStatsBeginReveal()
{
	ASSERT_HOST_ONLY(return);
	revealDeadline = std::chrono::steady_clock::now() + REVEAL_WAIT;
	multiStatsUpdateReveal();
}

/// Whether the host holds a list from the player with a session for every other player who joined with a certificate
static bool hasFullBlindSessions(uint8_t player)
{
	auto sessions = NETsessionsBlindSessions(player);
	if (!sessions.has_value())
	{
		return false;
	}
	size_t others = 0;
	for (uint8_t idx = 0; idx < MAX_CONNECTED_PLAYERS; ++idx)
	{
		if (idx != player && idx != NetPlay.hostPlayer && NETsessionsCertificate(idx))
		{
			++others;
		}
	}
	return sessions->hashes.size() / NOISE_HASH_BYTES >= others;
}

void multiStatsUpdateReveal()
{
	if (!NetPlay.isHost || !revealDeadline.has_value())
	{
		return;
	}
	// (a client checks a reveal against its session with the player, so every pair must be in place first)
	if (std::chrono::steady_clock::now() < revealDeadline.value())
	{
		for (uint8_t idx = 0; idx < MAX_CONNECTED_PLAYERS; ++idx)
		{
			if (idx != NetPlay.hostPlayer && NETsessionsCertificate(idx) && !hasFullBlindSessions(idx))
			{
				return;
			}
		}
	}
	revealDeadline.reset();
	for (uint32_t idx = 0; idx < MAX_CONNECTED_PLAYERS; ++idx)
	{
		sendRoomReveal(idx);
	}
}

void multiStatsSetVerifiedIdentityFromJoin(uint32_t playerIndex, const Identity &identity)
{
	ASSERT_HOST_ONLY(return);
	ASSERT_OR_RETURN(, playerIndex != NetPlay.hostPlayer, "playerIndex is hostPlayer? (%" PRIu32 ")", NetPlay.hostPlayer);
	multiStatsUseCertificate(playerIndex, NETsessionsCertificate(static_cast<uint8_t>(playerIndex)));
	hostVerifiedJoinIdentities[playerIndex] = identity;
	ingame.VerifiedIdentity[playerIndex] = true;
	NetPlay.players[playerIndex].isAdmin = identityMatchesAdmin(identity);
	// Do not broadcast player info here, as it's assumed caller will do it
}

void multiStatsSetVerifiedHostIdentityFromJoin(RoomCertificate const &hostCertificate)
{
	ASSERT_OR_RETURN(, NetPlay.isHostAlive, "Unexpected state when called");
	NETsessionsSetCertificate(static_cast<uint8_t>(NetPlay.hostPlayer), hostCertificate);
	multiStatsUseCertificate(NetPlay.hostPlayer, NETsessionsCertificate(static_cast<uint8_t>(NetPlay.hostPlayer)));
	hostVerifiedJoinIdentities[NetPlay.hostPlayer] = hostCertificate.identity;
}

void multiStatsSetVerifiedHostIdentityAsHost()
{
	ASSERT_HOST_ONLY(return);
	hostVerifiedJoinIdentities[NetPlay.hostPlayer] = playerStats[NetPlay.hostPlayer].identity;
}

// ////////////////////////////////////////////////////////////////////////////
// Load Player Stats

bool loadMultiStats(char *sPlayerName, PLAYERSTATS *st)
{
	// preserve current player identity (if loaded)
	Identity currentIdentity = (st) ? st->identity : Identity();

	*st = PLAYERSTATS();  // clear in case we don't get to load

	// (callers pass a buffer of at least StringSize bytes, and a sanitized name always fits)
	std::string name = sanitizePlayerName(sPlayerName);
	if (name.empty())
	{
		name = sanitizePlayerName(_("Player"));
	}
	if (name.empty())
	{
		name = "Player";
	}
	static_assert(MAX_PLAYER_NAME_BYTES < StringSize, "A sanitized name fits StringSize bytes");
	memcpy(sPlayerName, name.c_str(), name.size() + 1);

	Profile *profile = activeProfile();
	if (profile)
	{
		profile->useName(sPlayerName, static_cast<int64_t>(std::time(nullptr)));
		st->played = profile->stats.played;
		st->wins = profile->stats.wins;
		st->losses = profile->stats.losses;
		st->totalKills = profile->stats.kills;
		st->totalScore = profile->stats.score;
		st->identity = profile->identity;
		saveActiveProfile();
	}
	else
	{
		// Before the player has set up a profile (ex. a campaign), one identity lasts for this session only
		static Identity sessionIdentity;
		if (!sessionIdentity.hasPrivate())
		{
			sessionIdentity = currentIdentity.hasPrivate() ? currentIdentity : Identity::generate();
		}
		st->identity = sessionIdentity;
	}

	return true;
}

// ////////////////////////////////////////////////////////////////////////////
// Save Player Stats
bool saveMultiStats(const char *sFileName, const char *sPlayerName, const PLAYERSTATS *st)
{
	if (Cheated)
	{
		return false;
	}
	Profile *profile = activeProfile();
	if (!profile || st->identity.empty() || st->identity.id() != profile->id())
	{
		return false;
	}
	profile->useName(sPlayerName, static_cast<int64_t>(std::time(nullptr)));
	profile->stats.played = st->played;
	profile->stats.wins = st->wins;
	profile->stats.losses = st->losses;
	profile->stats.kills = st->totalKills;
	profile->stats.score = st->totalScore;
	return saveActiveProfile();
}

// ////////////////////////////////////////////////////////////////////////////
// score update functions

// update players damage stats.
void updateMultiStatsDamage(UDWORD attacker, UDWORD defender, UDWORD inflicted)
{
	if (defender == PLAYER_FEATURE)
	{
		// damaging features like skyscrapers does not count
		return;
	}

	ASSERT_OR_RETURN(, attacker < MAX_PLAYERS, "invalid attacker: %" PRIu32 "", attacker);
	ASSERT_OR_RETURN(, defender < MAX_PLAYERS, "invalid defender: %" PRIu32 "", defender);

	if (NetPlay.bComms)
	{
		if ((attacker == scavengerSlot()) || (defender == scavengerSlot()))
		{
			return; // damaging and getting damaged by scavengers does not influence scores in MP games
		}
		playerStats[attacker].totalScore  += 2 * inflicted;
		playerStats[defender].totalScore  -= inflicted;
	}

	playerStats[attacker].recentScore += 2 * inflicted;
	playerStats[defender].recentScore -= inflicted;
}

// update games played.
void updateMultiStatsGames()
{
	if (selectedPlayer >= MAX_PLAYERS)
	{
		return;
	}
	++playerStats[selectedPlayer].played;
}

// games won
void updateMultiStatsWins()
{
	if (selectedPlayer >= MAX_PLAYERS)
	{
		return;
	}
	++playerStats[selectedPlayer].wins;
}

//games lost.
void updateMultiStatsLoses()
{
	if (selectedPlayer >= MAX_PLAYERS)
	{
		return;
	}
	++playerStats[selectedPlayer].losses;
}

static inline uint32_t calcObjectCost(const BASE_OBJECT *psObj)
{
	switch (psObj->type)
	{
		case OBJ_DROID:
			return calcDroidPower((const DROID *)psObj);
		case OBJ_STRUCTURE:
		{
			auto psStruct = static_cast<const STRUCTURE *>(psObj);
			ASSERT_OR_RETURN(0, psStruct->pStructureType != nullptr, "pStructureType is null?");
			return psStruct->pStructureType->powerToBuild;
		}
		case OBJ_FEATURE:
			return 0;
		default:
			ASSERT(false, "No such supported object type: %d", static_cast<int>(psObj->type));
			break;
	}
	return 0;
}

void incrementMultiStatsResearchPerformance(UDWORD player)
{
	if (player >= MAX_PLAYERS)
	{
		return;
	}
	// printf("Increment performance, player %d was %ld\n", player, playerStats[player].recentResearchPerformance);
	playerStats[player].recentResearchPerformance += 1;
}

void incrementMultiStatsResearchPotential(UDWORD player)
{
	if (player >= MAX_PLAYERS)
	{
		return;
	}
	// printf("Increment potential, player %d was %ld\n", player, playerStats[player].recentResearchPotential);
	playerStats[player].recentResearchPotential += 1;
}

// update kills
void updateMultiStatsKills(BASE_OBJECT *psKilled, UDWORD player)
{
	if (player >= MAX_PLAYERS)
	{
		return;
	}
	if (bMultiPlayer)
	{
		if (psKilled != nullptr)
		{
			if (psKilled->player == scavengerSlot())
			{
				return; // killing scavengers does not count in MP games
			}
			if (psKilled->player < MAX_PLAYERS)
			{
				uint64_t pwrCost = static_cast<uint64_t>(calcObjectCost(psKilled));
				playerStats[psKilled->player].recentPowerLost += pwrCost;
				playerStats[player].recentPowerWon += pwrCost;

				if (isDroid(psKilled))
				{
					playerStats[psKilled->player].recentDroidPowerLost += pwrCost;
					playerStats[psKilled->player].recentDroidsLost++;
					playerStats[player].recentDroidsKilled++;
				}
				else if (isStructure(psKilled))
				{
					playerStats[psKilled->player].recentStructurePowerLost += pwrCost;
					playerStats[psKilled->player].recentStructuresLost++;
					playerStats[player].recentStructuresKilled++;
				}
			}
			if (NetPlay.bComms)
			{
				++playerStats[player].totalKills;
			}
			++playerStats[player].recentKills;
		}
		return;
	}
	++playerStats[player].recentKills;
}

void updateMultiStatsBuilt(BASE_OBJECT *psBuilt)
{
	if (psBuilt->player >= MAX_PLAYERS)
	{
		return;
	}

	if (isDroid(psBuilt))
	{
		playerStats[psBuilt->player].recentDroidsBuilt++;
	}
	else if (isStructure(psBuilt))
	{
		playerStats[psBuilt->player].recentStructuresBuilt++;
	}
}

void updateMultiStatsResearchComplete(RESEARCH *psResearch, UDWORD player)
{
	if (player >= MAX_PLAYERS)
	{
		return;
	}

	playerStats[player].recentResearchComplete++;
}

class KnownPlayersDB {
public:
	struct PlayerInfo {
		int64_t local_id;
		std::string name;
		IdentityId pk;
	};

	struct PlayerOptions {
		std::string name;
		IdentityId pk;
		optional<std::chrono::system_clock::time_point> mutedTime;
		optional<std::chrono::system_clock::time_point> bannedTime;
	};

public:
	// Caller is expected to handle thrown exceptions
	KnownPlayersDB(const std::string& knownPlayersDBPath)
	{
		db = std::make_unique<SQLite::Database>(knownPlayersDBPath, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		db->exec("PRAGMA journal_mode=WAL");
		createKnownPlayersDBTables();
		query_findPlayerIdentityByName = std::make_unique<SQLite::Statement>(*db, "SELECT local_id, name, pk FROM known_players WHERE name = ?");
		query_insertNewKnownPlayer = std::make_unique<SQLite::Statement>(*db, "INSERT OR IGNORE INTO known_players(name, pk) VALUES(?, ?)");
		query_updateKnownPlayerKey = std::make_unique<SQLite::Statement>(*db, "UPDATE known_players SET pk = ? WHERE name = ?");
		query_findPlayerOptionsByPK = std::make_unique<SQLite::Statement>(*db, "SELECT name, muted, banned FROM player_options WHERE pk = ?");
		query_insertNewPlayerOptions = std::make_unique<SQLite::Statement>(*db, "INSERT OR IGNORE INTO player_options(pk, name, muted, banned) VALUES(?, ?, ?, ?)");
		query_updatePlayerOptionsMuted = std::make_unique<SQLite::Statement>(*db, "UPDATE player_options SET muted = ? WHERE pk = ? AND name = ?");
	}

public:
	optional<PlayerInfo> findPlayerIdentityByName(const std::string& name)
	{
		if (name.empty())
		{
			return nullopt;
		}
		cleanupCache();
		const auto i = findPlayerCache.find(name);
		if (i != findPlayerCache.end())
		{
			return i->second.first;
		}
		optional<PlayerInfo> result;
		try {
			query_findPlayerIdentityByName->bind(1, name);
			if (query_findPlayerIdentityByName->executeStep())
			{
				PlayerInfo data;
				data.local_id = query_findPlayerIdentityByName->getColumn(0).getInt64();
				data.name = query_findPlayerIdentityByName->getColumn(1).getString();
				std::string publicKeyb64 = query_findPlayerIdentityByName->getColumn(2).getString();
				data.pk = base64Decode(publicKeyb64);
				result = data;
			}
		}
		catch (const std::exception& e) {
			debug(LOG_ERROR, "Failure to query database for player; error: %s", e.what());
			result = nullopt;
		}
		try {
			query_findPlayerIdentityByName->reset();
		}
		catch (const std::exception& e) {
			debug(LOG_ERROR, "Failed to reset prepared statement; error: %s", e.what());
		}
		// add to the current in-memory cache
		findPlayerCache[name] = std::pair<optional<PlayerInfo>, UDWORD>(result, realTime);
		return result;
	}

	// Note: May throw on database error!
	void addKnownPlayerIdentity(std::string const &name, Identity const &key, bool overrideCurrentKey)
	{
		if (key.empty())
		{
			return;
		}

		std::string publicKeyb64 = key.idText();

		// Begin transaction
		SQLite::Transaction transaction(*db);

		query_insertNewKnownPlayer->bind(1, name);
		query_insertNewKnownPlayer->bind(2, publicKeyb64);
		if (query_insertNewKnownPlayer->exec() == 0 && overrideCurrentKey)
		{
			query_updateKnownPlayerKey->bind(1, publicKeyb64);
			query_updateKnownPlayerKey->bind(2, name);
			if (query_updateKnownPlayerKey->exec() == 0)
			{
				debug(LOG_WARNING, "Failed to update known_player (%s)", name.c_str());
			}
			query_updateKnownPlayerKey->reset();
		}
		query_insertNewKnownPlayer->reset();

		// remove from the current in-memory cache
		findPlayerCache.erase(name);

		// Commit transaction
		transaction.commit();
	}

public:
	std::vector<PlayerOptions> findPlayerOptions(const std::string& name, Identity const &key)
	{
		if (key.empty())
		{
			return {};
		}

		std::string publicKeyb64 = key.idText();

		std::vector<PlayerOptions> result;
		try {
			query_findPlayerOptionsByPK->bind(1, publicKeyb64);
			while (query_findPlayerOptionsByPK->executeStep())
			{
				PlayerOptions data;
				data.name = query_findPlayerOptionsByPK->getColumn(0).getString();
				data.pk = key.id();
				auto mutedTime = std::chrono::seconds(query_findPlayerOptionsByPK->getColumn(1).getInt64());
				if (mutedTime.count() > 0)
				{
					data.mutedTime = std::chrono::system_clock::time_point(mutedTime);
				}
				auto bannedTime = std::chrono::seconds(query_findPlayerOptionsByPK->getColumn(2).getInt64());
				if (bannedTime.count() > 0)
				{
					data.bannedTime = std::chrono::system_clock::time_point(bannedTime);
				}
				if (data.name == name)
				{
					// if we find an exact match (for both pk *and* name), use it!
					result.clear();
					result.push_back(data);
					break;
				}
				result.push_back(data);
			}
		}
		catch (const std::exception& e) {
			debug(LOG_ERROR, "Failure to query database for player; error: %s", e.what());
			result.clear();
		}
		try {
			query_findPlayerOptionsByPK->reset();
		}
		catch (const std::exception& e) {
			debug(LOG_ERROR, "Failed to reset prepared statement; error: %s", e.what());
		}

		return result;
	}

	// Note: May throw on database error!
	void setPlayerMuted(std::string const &name, Identity const &key, optional<std::chrono::system_clock::time_point> mutedTime)
	{
		std::string publicKeyb64;
		if (!key.empty())
		{
			publicKeyb64 = key.idText();
		}

		// Begin transaction
		SQLite::Transaction transaction(*db);

		int64_t mutedTimeValue = static_cast<int64_t>(mutedTime.has_value() ? mutedTime.value().time_since_epoch().count() : 0);

		query_insertNewPlayerOptions->bind(1, publicKeyb64);
		query_insertNewPlayerOptions->bind(2, name);
		query_insertNewPlayerOptions->bind(3, mutedTimeValue);
		query_insertNewPlayerOptions->bind(4, -1); // default "never set" is -1, not 0
		if (query_insertNewPlayerOptions->exec() == 0)
		{
			query_updatePlayerOptionsMuted->bind(1, mutedTimeValue);
			query_updatePlayerOptionsMuted->bind(2, publicKeyb64);
			query_updatePlayerOptionsMuted->bind(3, name);
			if (query_updatePlayerOptionsMuted->exec() == 0)
			{
				debug(LOG_WARNING, "Failed to update player_options (%s)", name.c_str());
			}
			query_updatePlayerOptionsMuted->reset();
		}
		query_insertNewPlayerOptions->reset();

		// Commit transaction
		transaction.commit();
	}

private:
	void createKnownPlayersDBTables()
	{
		SQLite::Transaction transaction(*db);
		if (!db->tableExists("known_players"))
		{
			// used to store association of name and known player key
			db->exec("CREATE TABLE known_players (local_id INTEGER PRIMARY KEY, name TEXT UNIQUE, pk TEXT)");
		}
		int dbVersion = db->execAndGet("PRAGMA user_version").getInt();
		// database schema upgrades
		switch (dbVersion)
		{
			case 0:
				// used to store player_options that may be associated with a player identity
				// NOTE: In this case, "name" does *NOT* have a unique constraint
				db->exec("CREATE TABLE player_options (local_id INTEGER PRIMARY KEY, pk TEXT NOT NULL, name TEXT NOT NULL, muted INTEGER, banned INTEGER)");
				db->exec("CREATE UNIQUE INDEX idx_player_options_pk_name ON player_options (pk, name)");
				db->exec("PRAGMA user_version = 1");
				dbVersion = 1;
				// fall-through
			default:
				// done
				break;
		}
		transaction.commit();
	}

	void cleanupCache()
	{
		const UDWORD CACHE_CLEAN_INTERAL = 10 * GAME_TICKS_PER_SEC;
		if (realTime - lastCacheClean > CACHE_CLEAN_INTERAL)
		{
			findPlayerCache.clear();
			lastCacheClean = realTime;
		}
	}

private:
	std::unique_ptr<SQLite::Database> db; // Must be the first-listed member variable so it is destructed last
	std::unique_ptr<SQLite::Statement> query_findPlayerIdentityByName;
	std::unique_ptr<SQLite::Statement> query_insertNewKnownPlayer;
	std::unique_ptr<SQLite::Statement> query_updateKnownPlayerKey;
	std::unordered_map<std::string, std::pair<optional<PlayerInfo>, UDWORD>> findPlayerCache;
	std::unique_ptr<SQLite::Statement> query_findPlayerOptionsByPK;
	std::unique_ptr<SQLite::Statement> query_insertNewPlayerOptions;
	std::unique_ptr<SQLite::Statement> query_updatePlayerOptionsMuted;
	UDWORD lastCacheClean = 0;
};

static std::unique_ptr<KnownPlayersDB> knownPlayersDB;

void initKnownPlayers()
{
	if (!knownPlayersDB)
	{
		const char *pWriteDir = PHYSFS_getWriteDir();
		ASSERT_OR_RETURN(, pWriteDir, "PHYSFS_getWriteDir returned null");
		std::string knownPlayersDBPath = std::string(pWriteDir) + "/" + "knownPlayers.db";
		try {
			knownPlayersDB = std::make_unique<KnownPlayersDB>(knownPlayersDBPath);
		}
		catch (std::exception& e) {
			// error loading SQLite database
			debug(LOG_ERROR, "Unable to load or initialize SQLite3 database (%s); error: %s", knownPlayersDBPath.c_str(), e.what());
			return;
		}
	}
}

void shutdownKnownPlayers()
{
	knownPlayersDB.reset();
}

bool isLocallyKnownPlayer(std::string const &name, Identity const &key)
{
	ASSERT_OR_RETURN(false, knownPlayersDB.operator bool(), "knownPlayersDB is uninitialized");
	if (key.empty())
	{
		return false;
	}
	auto result = knownPlayersDB->findPlayerIdentityByName(name);
	if (!result.has_value())
	{
		return false;
	}
	return result.value().pk == key.id();
}

void addKnownPlayer(std::string const &name, Identity const &key, bool override)
{
	if (key.empty())
	{
		return;
	}
	ASSERT_OR_RETURN(, knownPlayersDB.operator bool(), "knownPlayersDB is uninitialized");

	try {
		knownPlayersDB->addKnownPlayerIdentity(name, key, override);
	}
	catch (const std::exception& e) {
		debug(LOG_ERROR, "Failed to add known_player with error: %s", e.what());
	}
}

optional<StoredPlayerOptions> getStoredPlayerOptions(std::string const &name, Identity const &key)
{
	ASSERT_OR_RETURN(nullopt, knownPlayersDB.operator bool(), "knownPlayersDB is uninitialized");
	auto results = knownPlayersDB->findPlayerOptions(name, key);
	if (results.empty())
	{
		return nullopt;
	}
	// findPlayerOptions may have returned more than one result, so sort through and find the "newest" for each setting
	StoredPlayerOptions playerOptions;
	for (const auto& result : results)
	{
		if (result.mutedTime.has_value())
		{
			playerOptions.mutedTime = std::max(result.mutedTime.value(), playerOptions.mutedTime.value_or(std::chrono::system_clock::time_point()));
		}
		if (result.bannedTime.has_value())
		{
			playerOptions.bannedTime = std::max(result.bannedTime.value(), playerOptions.bannedTime.value_or(std::chrono::system_clock::time_point()));
		}
	}
	return playerOptions;
}

void storePlayerMuteOption(std::string const &name, Identity const &key, bool muted)
{
	ASSERT_OR_RETURN(, knownPlayersDB.operator bool(), "knownPlayersDB is uninitialized");
	optional<std::chrono::system_clock::time_point> mutedTime;
	if (muted)
	{
		mutedTime = std::chrono::system_clock::now();
	}
	try {
		knownPlayersDB->setPlayerMuted(name, key, mutedTime);
	}
	catch (const std::exception& e) {
		debug(LOG_ERROR, "Failed to store player mute option with error: %s", e.what());
	}
}

uint32_t getMultiPlayUnitsKilled(uint32_t player)
{
	return getMultiStats(player).recentKills;
}

void setMultiPlayUnitsKilled(uint32_t player, uint32_t kills)
{
	playerStats[player].recentKills = kills;
}

uint32_t getMultiPlayRecentScore(uint32_t player)
{
	return getMultiStats(player).recentScore;
}

void setMultiPlayRecentScore(uint32_t player, uint32_t score)
{
	playerStats[player].recentScore = score;
}

uint32_t getSelectedPlayerUnitsKilled()
{
	if (ActivityManager::instance().getCurrentGameMode() != ActivitySink::GameMode::CAMPAIGN)
	{
		return getMultiPlayUnitsKilled(selectedPlayer);
	}
	else
	{
		return missionData.unitsKilled;
	}
}

void setMultiPlayRecentDroidsKilled(uint32_t player, uint32_t value)
{
	playerStats[player].recentDroidsKilled = value;
}

void setMultiPlayRecentDroidsLost(uint32_t player, uint32_t value)
{
	playerStats[player].recentDroidsLost = value;
}

void setMultiPlayRecentDroidsBuilt(uint32_t player, uint32_t value)
{
	playerStats[player].recentDroidsBuilt = value;
}

void setMultiPlayRecentStructuresKilled(uint32_t player, uint32_t value)
{
	playerStats[player].recentStructuresKilled = value;
}

void setMultiPlayRecentStructuresLost(uint32_t player, uint32_t value)
{
	playerStats[player].recentStructuresLost = value;
}

void setMultiPlayRecentStructuresBuilt(uint32_t player, uint32_t value)
{
	playerStats[player].recentStructuresBuilt = value;
}

void setMultiPlayRecentPowerLost(uint32_t player, uint64_t powerLost)
{
	playerStats[player].recentPowerLost = powerLost;
}

void setMultiPlayRecentDroidPowerLost(uint32_t player, uint64_t powerLost)
{
	playerStats[player].recentDroidPowerLost = powerLost;
}

void setMultiPlayRecentStructurePowerLost(uint32_t player, uint64_t powerLost)
{
	playerStats[player].recentStructurePowerLost = powerLost;
}

void setMultiPlayRecentPowerWon(uint32_t player, uint64_t powerWon)
{
	playerStats[player].recentPowerWon = powerWon;
}

void setMultiPlayRecentResearchComplete(uint32_t player, uint32_t value)
{
	playerStats[player].recentResearchComplete = value;
}

void setMultiPlayRecentResearchPotential(uint32_t player, uint64_t value)
{
	playerStats[player].recentResearchPotential = value;
}

void setMultiPlayRecentResearchPerformance(uint32_t player, uint64_t value)
{
	playerStats[player].recentResearchPerformance = value;
}

void resetRecentScoreData()
{
	for (unsigned int i = 0; i < MAX_CONNECTED_PLAYERS; ++i)
	{
		playerStats[i].recentKills = 0;
		playerStats[i].recentDroidsKilled = 0;
		playerStats[i].recentDroidsLost = 0;
		playerStats[i].recentDroidsBuilt = 0;
		playerStats[i].recentStructuresKilled = 0;
		playerStats[i].recentStructuresLost = 0;
		playerStats[i].recentStructuresBuilt = 0;
		playerStats[i].recentScore = 0;
		playerStats[i].recentResearchComplete = 0;
		playerStats[i].recentPowerLost = 0;
		playerStats[i].recentDroidPowerLost = 0;
		playerStats[i].recentStructurePowerLost = 0;
		playerStats[i].recentPowerWon = 0;
		playerStats[i].recentResearchPerformance = 0;
		playerStats[i].recentResearchPotential = 0;
		playerStats[i].identity = Identity();

		hostVerifiedJoinIdentities[i] = Identity();
		unsignedReveal[i] = false;
	}
	revealDeadline.reset();
}

// MARK: -


inline void to_json(nlohmann::json& j, const PLAYERSTATS& p) {
	j = nlohmann::json::object();
	j["played"] = p.played;
	j["wins"] = p.wins;
	j["losses"] = p.losses;
	j["totalKills"] = p.totalKills;
	j["totalScore"] = p.totalScore;
	j["recentKills"] = p.recentKills;
	j["recentDroidsKilled"] = p.recentDroidsKilled;
	j["recentDroidsLost"] = p.recentDroidsLost;
	j["recentDroidsBuilt"] = p.recentDroidsBuilt;
	j["recentStructuresKilled"] = p.recentStructuresKilled;
	j["recentStructuresLost"] = p.recentStructuresLost;
	j["recentStructuresBuilt"] = p.recentStructuresBuilt;
	j["recentScore"] = p.recentScore;
	j["recentResearchComplete"] = p.recentResearchComplete;
	j["recentPowerLost"] = p.recentPowerLost;
	j["recentDroidPowerLost"] = p.recentDroidPowerLost;
	j["recentStructurePowerLost"] = p.recentStructurePowerLost;
	j["recentPowerWon"] = p.recentPowerWon;
	j["recentResearchPotential"] = p.recentResearchPotential;
	j["recentResearchPerformance"] = p.recentResearchPerformance;
	j["identity"] = p.identity;
}

template <typename T>
optional<T> optGetJSONValue(const nlohmann::json& j, const std::string& key)
{
	auto it = j.find(key);
	if (it == j.end())
	{
		return nullopt;
	}
	return it->get<T>();
}

inline void from_json(const nlohmann::json& j, PLAYERSTATS& k) {
	k.played = j.at("played").get<uint32_t>();
	k.wins = j.at("wins").get<uint32_t>();
	k.losses = j.at("losses").get<uint32_t>();
	k.totalKills = j.at("totalKills").get<uint32_t>();
	k.totalScore = j.at("totalScore").get<uint32_t>();
	k.recentKills = j.at("recentKills").get<uint32_t>();
	k.recentScore = j.at("recentScore").get<uint32_t>();
	k.recentPowerLost = j.at("recentPowerLost").get<uint64_t>();
	k.identity = j.at("identity").get<Identity>();
	// WZ 4.4.0+:
	k.recentDroidsKilled = optGetJSONValue<uint32_t>(j, "recentDroidsKilled").value_or(0);
	k.recentDroidsLost = optGetJSONValue<uint32_t>(j, "recentDroidsLost").value_or(0);
	k.recentDroidsBuilt = optGetJSONValue<uint32_t>(j, "recentDroidsBuilt").value_or(0);
	k.recentStructuresKilled = optGetJSONValue<uint32_t>(j, "recentStructuresKilled").value_or(0);
	k.recentStructuresLost = optGetJSONValue<uint32_t>(j, "recentStructuresLost").value_or(0);
	k.recentStructuresBuilt = optGetJSONValue<uint32_t>(j, "recentStructuresBuilt").value_or(0);
	k.recentResearchComplete = optGetJSONValue<uint32_t>(j, "recentResearchComplete").value_or(0);
	k.recentDroidPowerLost = optGetJSONValue<uint64_t>(j, "recentDroidPowerLost").value_or(0);
	k.recentStructurePowerLost = optGetJSONValue<uint64_t>(j, "recentStructurePowerLost").value_or(0);
	k.recentPowerWon = optGetJSONValue<uint64_t>(j, "recentPowerWon").value_or(0);
	k.recentResearchPotential = optGetJSONValue<uint64_t>(j, "recentResearchPotential").value_or(0);
	k.recentResearchPerformance = optGetJSONValue<uint64_t>(j, "recentResearchPerformance").value_or(0);
}

/// The stats a replay keeps for a player: the counts of the game, without their identity or profile stats
static PLAYERSTATS replayPlayerStats(PLAYERSTATS stats)
{
	stats.played = 0;
	stats.wins = 0;
	stats.losses = 0;
	stats.totalKills = 0;
	stats.totalScore = 0;
	stats.identity = Identity();
	return stats;
}

bool saveMultiStatsToJSON(nlohmann::json& json)
{
	json = nlohmann::json::array();

	for (size_t idx = 0; idx < MAX_CONNECTED_PLAYERS; idx++)
	{
		json.push_back(replayPlayerStats(playerStats[idx]));
	}

	return true;
}

bool loadMultiStatsFromJSON(const nlohmann::json& json)
{
	if (!json.is_array())
	{
		debug(LOG_ERROR, "Expecting an array");
		return false;
	}
	if (json.size() > MAX_CONNECTED_PLAYERS)
	{
		debug(LOG_ERROR, "Array size is too large: %zu", json.size());
		return false;
	}

	for (size_t idx = 0; idx < json.size(); idx++)
	{
		playerStats[idx] = replayPlayerStats(json.at(idx).get<PLAYERSTATS>());
	}

	return true;
}
