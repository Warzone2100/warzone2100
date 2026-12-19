// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/** \file
 *  The sessions of the current room (see netsessions.h).
 */

#include "netsessions.h"
#include "netplay.h"

#include "lib/framework/frame.h"
#include "src/multiplay.h"
#include "src/multistat.h"

#include <sodium.h>

#include <algorithm>
#include <chrono>
#include <memory>

#define HANDSHAKE_RETRY_AFTER	std::chrono::seconds(10)	///< multiplied by the attempts so far
#define HANDSHAKE_MAX_ATTEMPTS	3
#define HANDSHAKE_RESTART_AFTER	std::chrono::seconds(60)	///< from the last attempt's end, in the lobby
#define HANDSHAKE_BURST			8		///< NET_PEER_HANDSHAKEs a player sends one player at once
#define HANDSHAKE_PER_SECOND	0.25	///< NET_PEER_HANDSHAKEs a player sends one player each second, past the burst
#define PAIR_CONFIRM_PADDED_BYTES	3456	///< a room signature and its length
#define BLIND_SESSIONS_PADDED_BYTES	4864	///< a handshake hash for every other player, then a room signature
#define PAIR_CONFIRM_BURST			4		///< NET_PAIR_CONFIRMs this client signs for one player at once
#define PAIR_CONFIRM_PER_SECOND		0.1		///< NET_PAIR_CONFIRMs this client signs for one player each second, past the burst
#define RATE_SLACK					2		///< times those rates the host forwards, and a player reads, from one sender to one receiver
#define BLIND_SESSIONS_MAX_LISTS	4		///< NET_BLIND_SESSIONS a player sends, and the host takes, in a room
#define BLIND_SESSIONS_WAIT		std::chrono::seconds(2)	///< longest a new list waits for pair handshakes under way
#define CONFIRM_GRACE			std::chrono::seconds(10)	///< how long a player's identity stays unverified before it's overdue

namespace
{
struct SecuredTypeRule
{
	uint8_t type;
	size_t paddedSize;   ///< the plaintext size every message of this type is padded to
	double burst;        ///< messages the host forwards from a sender at once
	double perSecond;    ///< messages the host forwards from a sender each second after that
	bool perReceiver;    ///< the rate counts each receiver apart
	bool toHostOnly;     ///< the host never passes it on
};

struct RateBudget
{
	double tokens = -1;  ///< negative until the first message
	std::chrono::steady_clock::time_point last;
};

struct PeerState
{
	optional<RoomCertificate> certificate;
	optional<NoiseKey> blindRoomKey;
	std::unique_ptr<SecuredChannel> channel;
	std::unique_ptr<SecuredChannel> previousChannel;   ///< the session it replaced, until the new one carries a message
	std::unique_ptr<SecuredChannel> unconfirmed;       ///< from a pair handshake this client answered, until the first message on it
	std::vector<std::unique_ptr<SecuredChannel>> earlierUnconfirmed;   ///< from earlier attempts this client answered
	bool seatBound = false;
	std::unique_ptr<NoiseKKHandshake> pending;   ///< a pair handshake this client started
	std::vector<std::unique_ptr<NoiseKKHandshake>> earlierPending;   ///< earlier attempts, whose replies may only be late
	std::vector<uint8_t> earlyHandshake;   ///< a pair handshake's first message from the player, until this client can answer it
	RateBudget handshakeBudget;            ///< for the player's NET_PEER_HANDSHAKEs this client reads
	std::vector<RateBudget> handshakeForwards;   ///< on the host, for the player's NET_PEER_HANDSHAKEs to each player
	std::chrono::steady_clock::time_point pendingSince;
	std::chrono::steady_clock::time_point gaveUpAt;   ///< when the last attempt's wait ran out
	int attempts = 0;
	optional<BlindCommitment> commitment;
	optional<BlindSalt> salt;
	std::vector<RateBudget> budgets;
	bool peerSigned = false;            ///< the player's NET_PAIR_CONFIRM checked for the current session
	bool confirmDue = false;            ///< this client owes the player a NET_PAIR_CONFIRM for the current session
	bool confirmFailed = false;         ///< a NET_PAIR_CONFIRM from the player didn't check for the current session
	RateBudget confirmBudget;           ///< for this client's NET_PAIR_CONFIRMs to the player
	RateBudget checkBudget;             ///< for the player's NET_PAIR_CONFIRMs this client checks
	bool lastOpenedOnCurrent = false;   ///< the latest secured message from the player opened on the current session
	std::vector<uint8_t> seatHash;      ///< the handshake hash of the latest pair session, kept after it ends
	std::chrono::steady_clock::time_point unconfirmedSince;   ///< when the identity stopped counting as verified here
	optional<BlindSessions> blindSessions;   ///< on the host, the player's latest NET_BLIND_SESSIONS
	int blindSessionsReceived = 0;

	void endSession()
	{
		channel.reset();
		previousChannel.reset();
		unconfirmed.reset();
		earlierUnconfirmed.clear();
		seatBound = false;
		pending.reset();
		earlierPending.clear();
		attempts = 0;
		peerSigned = false;
		confirmDue = false;
		confirmFailed = false;
		lastOpenedOnCurrent = false;
	}

	/// Forgets what was kept of the seat's previous occupant
	void newOccupant()
	{
		endSession();
		commitment.reset();
		seatHash.clear();
		blindSessions.reset();
		blindSessionsReceived = 0;
	}
};
}

static const SecuredTypeRule securedTypeRules[] = {
	{NET_TEAM_STRATEGY, 128, 40, 10, false, false},
	{NET_QUICK_CHAT_MSG, 192, 40, 10, false, false},
	{NET_PING, 64, 2 * MAX_CONNECTED_PLAYERS, MAX_CONNECTED_PLAYERS, false, false},
	{NET_PAIR_CONFIRM, PAIR_CONFIRM_PADDED_BYTES, PAIR_CONFIRM_BURST * RATE_SLACK, PAIR_CONFIRM_PER_SECOND * RATE_SLACK, true, false},
	{NET_BLIND_SESSIONS, BLIND_SESSIONS_PADDED_BYTES, 0, 0, false, true},   // (never forwarded, and BLIND_SESSIONS_MAX_LISTS bounds it)
};

static optional<NoiseKeyPair> localRoomKey;
static Identity localIdentity;
static int blindSessionsSent = 0;   ///< NET_BLIND_SESSIONS this client sent in the room
static bool gameStarted = false;
/// When the first session completed after the latest list went out
static optional<std::chrono::steady_clock::time_point> blindSessionsDue;
static std::vector<uint8_t> localCertificate;
static IdentityId localId;
static BlindSalt localBlindSalt = {};
static std::array<PeerState, MAX_CONNECTED_PLAYERS> peers;

static SecuredTypeRule const *securedTypeRule(uint8_t type)
{
	for (auto const &rule : securedTypeRules)
	{
		if (rule.type == type)
		{
			return &rule;
		}
	}
	return nullptr;
}

bool NETsessionsTypeMayBeSecured(uint8_t type)
{
	return securedTypeRule(type) != nullptr;
}

/// Takes a token from \p budget, which refills at \p perSecond up to \p burst. False when none is left.
static bool takeToken(RateBudget &budget, double burst, double perSecond)
{
	const auto now = std::chrono::steady_clock::now();
	if (budget.tokens < 0)
	{
		budget.tokens = burst;
	}
	else
	{
		const double elapsed = std::chrono::duration<double>(now - budget.last).count();
		budget.tokens = std::min(burst, budget.tokens + elapsed * perSecond);
	}
	budget.last = now;
	if (budget.tokens < 1)
	{
		return false;
	}
	budget.tokens -= 1;
	return true;
}

bool NETsessionsBeginRoom(Identity const &identity, RoomProfile const &profile, RoomCertHash const &hostCertificate)
{
	NETsessionsEndRoom();
	NoiseKeyPair roomKey = NoiseKeyPair::generate();
	auto certificate = makeRoomCertificate(identity, roomKey.publicKey, hostCertificate, profile);
	if (certificate.empty())
	{
		debug(LOG_ERROR, "Couldn't make a room certificate");
		return false;
	}
	localRoomKey = roomKey;
	localCertificate = std::move(certificate);
	localIdentity = identity;
	localId = identity.id();
	randombytes_buf(localBlindSalt.data(), localBlindSalt.size());
	return true;
}

void NETsessionsBeginGame()
{
	gameStarted = true;
}

void NETsessionsEndRoom()
{
	localRoomKey.reset();
	localCertificate.clear();
	localIdentity = Identity();
	localId.clear();
	blindSessionsSent = 0;
	blindSessionsDue.reset();
	gameStarted = false;
	sodium_memzero(localBlindSalt.data(), localBlindSalt.size());
	for (auto &peer : peers)
	{
		peer = PeerState();
	}
}

bool NETsessionsInRoom()
{
	return localRoomKey.has_value();
}

std::vector<uint8_t> const &NETsessionsLocalCertificate()
{
	return localCertificate;
}

IdentityId const &NETsessionsLocalId()
{
	return localId;
}

NoiseKeyPair const &NETsessionsLocalRoomKey()
{
	static const NoiseKeyPair none;
	return localRoomKey.has_value() ? localRoomKey.value() : none;
}

BlindSalt const &NETsessionsLocalBlindSalt()
{
	return localBlindSalt;
}

std::vector<uint8_t> NETsessionsSign(IdentityMessage const &message)
{
	if (!localRoomKey.has_value())
	{
		return {};
	}
	return makeRoomSignature(localIdentity, message);
}

void NETsessionsSetCertificate(uint8_t player, RoomCertificate cert)
{
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", static_cast<unsigned>(player));
	auto &peer = peers[player];
	// (a session was bound to the ID and room key in the certificate it was made with)
	const bool same = peer.certificate.has_value() && peer.certificate->bytes == cert.bytes;
	peer.certificate = std::move(cert);
	if (!same)
	{
		peer.newOccupant();
		if (!NetPlay.isHost)
		{
			ingame.VerifiedIdentity[player] = false;
			peer.unconfirmedSince = std::chrono::steady_clock::now();
		}
	}
	peer.blindRoomKey.reset();
}

bool NETsessionsIdentityInRoom(IdentityId const &id)
{
	if (id.empty())
	{
		return false;
	}
	if (id == localId)
	{
		return true;
	}
	for (uint8_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		if (NetPlay.players[player].allocated && peers[player].certificate.has_value() && peers[player].certificate->identity.id() == id)
		{
			return true;
		}
	}
	return false;
}

void NETsessionsSetBlindRoomKey(uint8_t player, NoiseKey const &roomKey)
{
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", static_cast<unsigned>(player));
	auto &peer = peers[player];
	if (peer.blindRoomKey.has_value() && peer.blindRoomKey.value() == roomKey && !peer.certificate.has_value())
	{
		return;
	}
	peer.newOccupant();
	peer.certificate.reset();
	peer.blindRoomKey = roomKey;
}

RoomCertificate const *NETsessionsCertificate(uint8_t player)
{
	if (player >= MAX_CONNECTED_PLAYERS || !peers[player].certificate.has_value())
	{
		return nullptr;
	}
	return &peers[player].certificate.value();
}

optional<NoiseKey> NETsessionsRoomKey(uint8_t player)
{
	if (player >= MAX_CONNECTED_PLAYERS)
	{
		return nullopt;
	}
	if (player == realSelectedPlayer && localRoomKey.has_value())
	{
		return localRoomKey->publicKey;
	}
	if (peers[player].certificate.has_value())
	{
		return peers[player].certificate->roomKey;
	}
	return peers[player].blindRoomKey;
}

void NETsessionsClearPlayer(uint8_t player)
{
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", static_cast<unsigned>(player));
	peers[player] = PeerState();
}

void NETsessionsSwapPlayers(uint8_t playerA, uint8_t playerB)
{
	ASSERT_OR_RETURN(, playerA < MAX_CONNECTED_PLAYERS && playerB < MAX_CONNECTED_PLAYERS, "Invalid players: %u, %u", static_cast<unsigned>(playerA), static_cast<unsigned>(playerB));
	std::swap(peers[playerA], peers[playerB]);
	const bool movedSelf = playerA == realSelectedPlayer || playerB == realSelectedPlayer;
	for (uint8_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		// (every session was bound to this client's old slot, when it moved)
		if (movedSelf || player == playerA || player == playerB)
		{
			// (the hash, commitment and early message were bound to the old slots too)
			peers[player].endSession();
			peers[player].seatHash.clear();
			peers[player].commitment.reset();
			peers[player].earlyHandshake.clear();
			if (!NetPlay.isHost && player != realSelectedPlayer)
			{
				ingame.VerifiedIdentity[player] = false;
				peers[player].unconfirmedSince = std::chrono::steady_clock::now();
			}
		}
	}
}

static bool isBlindPeer(uint8_t player)
{
	return game.blindMode != BLIND_MODE::NONE && player != NetPlay.hostPlayer;
}

std::vector<uint8_t> NETsessionsHandshakeId(uint8_t player)
{
	if (isBlindPeer(player))
	{
		auto roomKey = NETsessionsRoomKey(player);
		return roomKey.has_value() ? std::vector<uint8_t>(roomKey->begin(), roomKey->end()) : std::vector<uint8_t>();
	}
	if (player == realSelectedPlayer)
	{
		return localId;
	}
	RoomCertificate const *cert = NETsessionsCertificate(player);
	return cert ? cert->identity.id() : std::vector<uint8_t>();
}

/// Both players sign their pair session: outside a blind room, and with the host, who knows everyone's certificate
static bool signsPairSession(uint8_t player)
{
	return game.blindMode == BLIND_MODE::NONE || player == NetPlay.hostPlayer || NetPlay.isHost;
}

static void installChannel(uint8_t player, std::unique_ptr<SecuredChannel> channel, bool seatBound)
{
	auto &peer = peers[player];
	peer.previousChannel = std::move(peer.channel);
	peer.channel = std::move(channel);
	peer.unconfirmed.reset();
	peer.earlierUnconfirmed.clear();
	peer.seatBound = seatBound;
	peer.pending.reset();
	peer.earlierPending.clear();
	peer.attempts = 0;
	peer.peerSigned = false;
	peer.confirmDue = false;
	peer.confirmFailed = false;
	if (seatBound)
	{
		peer.earlyHandshake.clear();
		peer.seatHash = peer.channel->handshakeHash();
		// (sent from NETsessionsUpdate(), and the seat waits for the player's own)
		peer.confirmDue = signsPairSession(player);
		// (a session that completes after the list went out goes in a new one)
		if (blindSessionsSent > 0 && player != NetPlay.hostPlayer)
		{
			blindSessionsDue = blindSessionsDue.value_or(std::chrono::steady_clock::now());
		}
	}
	else if (peer.certificate.has_value())
	{
		// (both sides signed the join handshake)
		ingame.VerifiedIdentity[player] = true;
	}
	debug(LOG_NET, "Session with player %u (%s)", static_cast<unsigned>(player), seatBound ? "seat bound" : "join");
}

void NETsessionsInstall(uint8_t player, NoiseTransportKeys const &keys, bool seatBound)
{
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", static_cast<unsigned>(player));
	installChannel(player, std::make_unique<SecuredChannel>(keys), seatBound);
}

bool NETsessionsHasSession(uint8_t player)
{
	return player < MAX_CONNECTED_PLAYERS && (peers[player].channel != nullptr || peers[player].unconfirmed != nullptr);
}

bool NETsessionsSeatConfirmed(uint8_t player)
{
	if (player == realSelectedPlayer)
	{
		return true;
	}
	return player < MAX_CONNECTED_PLAYERS && peers[player].channel != nullptr && peers[player].seatBound
		&& (peers[player].peerSigned || !signsPairSession(player));
}

bool NETsessionsConfirmOverdue(uint8_t player)
{
	if (NetPlay.isHost || player >= MAX_CONNECTED_PLAYERS || player == realSelectedPlayer || player == NetPlay.hostPlayer)
	{
		return false;
	}
	auto const &peer = peers[player];
	return peer.certificate.has_value() && !ingame.VerifiedIdentity[player]
		&& std::chrono::steady_clock::now() - peer.unconfirmedSince > CONFIRM_GRACE;
}

void NETsessionsReceivePairConfirm(NETQUEUE queue)
{
	auto r = NETbeginDecodeSecured(queue, NET_PAIR_CONFIRM);
	if (!r.has_value())
	{
		return;
	}
	std::vector<uint8_t> signature;
	NETbytes(r.value(), signature, ROOM_SIGNATURE_MAX_BYTES);
	if (!NETend(r.value()))
	{
		return;
	}
	const uint8_t player = static_cast<uint8_t>(queue.index);
	auto &peer = peers[player];
	// (a confirmation for a session that has since ended, a second one, one after a confirmation that didn't check, and
	// one past the budget are dropped)
	if (!peer.lastOpenedOnCurrent || !peer.channel || !peer.seatBound || peer.peerSigned || peer.confirmFailed || !peer.certificate.has_value()
		|| !signsPairSession(player) || !takeToken(peer.checkBudget, PAIR_CONFIRM_BURST * RATE_SLACK, PAIR_CONFIRM_PER_SECOND * RATE_SLACK))
	{
		debug(LOG_NET, "Ignoring a pair confirmation from %u", static_cast<unsigned>(player));
		return;
	}
	if (!checkRoomSignature(peer.certificate->identity, roomSessionPairConfirmMessage(peer.channel->handshakeHash(), player), signature))
	{
		debug(LOG_INFO, "The pair confirmation from %u doesn't check", static_cast<unsigned>(player));
		peer.confirmFailed = true;
		return;
	}
	debug(LOG_NET, "Player %u signed the pair session", static_cast<unsigned>(player));
	peer.peerSigned = true;
	ingame.VerifiedIdentity[player] = true;
	multiStatsSeatConfirmed(player);
}

/// Sends the NET_PAIR_CONFIRM this client owes \p player, unless it has signed too many for the player lately
static void sendPairConfirm(uint8_t player)
{
	auto &peer = peers[player];
	if (!peer.confirmDue || !peer.channel || !peer.seatBound || !takeToken(peer.confirmBudget, PAIR_CONFIRM_BURST, PAIR_CONFIRM_PER_SECOND))
	{
		return;
	}
	peer.confirmDue = false;
	auto signature = NETsessionsSign(roomSessionPairConfirmMessage(peer.channel->handshakeHash(), static_cast<uint8_t>(realSelectedPlayer)));
	auto w = NETbeginEncodeSecured(NETnetQueue(player), NET_PAIR_CONFIRM);
	if (signature.empty() || !w.has_value())
	{
		return;
	}
	NETbytes(w.value(), signature, ROOM_SIGNATURE_MAX_BYTES);
	NETend(w.value());
}

void NETsessionsSetBlindSalt(uint8_t player, BlindSalt const &salt)
{
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "Invalid player: %u", static_cast<unsigned>(player));
	peers[player].salt = salt;
}

optional<BlindSalt> NETsessionsBlindSalt(uint8_t player)
{
	return player < MAX_CONNECTED_PLAYERS ? peers[player].salt : nullopt;
}

optional<BlindCommitment> NETsessionsBlindCommitment(uint8_t player)
{
	return player < MAX_CONNECTED_PLAYERS ? peers[player].commitment : nullopt;
}

// ---- pair handshakes ------------------------------------------------------------------------------

/// The payload this client sends in a pair handshake: its blind commitment, when it's blind
static std::vector<uint8_t> handshakePayload()
{
	if (!isBlindPeer(static_cast<uint8_t>(realSelectedPlayer)))
	{
		return {};
	}
	auto commitment = roomSessionBlindCommitment(localBlindSalt, localCertificate);
	return std::vector<uint8_t>(commitment.begin(), commitment.end());
}

static bool acceptHandshakePayload(uint8_t player, std::vector<uint8_t> const &payload)
{
	if (!isBlindPeer(player))
	{
		return payload.empty();
	}
	if (payload.size() != std::tuple_size<BlindCommitment>::value)
	{
		return false;
	}
	BlindCommitment commitment;
	std::copy(payload.begin(), payload.end(), commitment.begin());
	peers[player].commitment = commitment;
	return true;
}

static std::vector<uint8_t> pairPrologue(uint8_t initiator, uint8_t responder)
{
	return roomSessionPrologue(NETsessionsHandshakeId(initiator), NETsessionsHandshakeId(responder), NETsessionsHandshakeId(static_cast<uint8_t>(NetPlay.hostPlayer)),
		initiator, responder, {});
}

/// This client starts the pair handshake with \p player (it has the lower ID)
static bool startsHandshakeWith(uint8_t player)
{
	auto own = NETsessionsHandshakeId(static_cast<uint8_t>(realSelectedPlayer));
	auto other = NETsessionsHandshakeId(player);
	return !own.empty() && !other.empty() && own < other;
}

static bool canHandshakeWith(uint8_t player)
{
	return localRoomKey.has_value() && player != realSelectedPlayer && realSelectedPlayer < MAX_CONNECTED_PLAYERS
		&& NetPlay.players[player].allocated && NETsessionsRoomKey(player).has_value()
		&& !NETsessionsHandshakeId(static_cast<uint8_t>(NetPlay.hostPlayer)).empty();
}

static void startHandshake(uint8_t player)
{
	auto &peer = peers[player];
	const auto me = static_cast<uint8_t>(realSelectedPlayer);
	peer.pending = std::make_unique<NoiseKKHandshake>(true, localRoomKey.value(), NETsessionsRoomKey(player).value(), pairPrologue(me, player));
	peer.pendingSince = std::chrono::steady_clock::now();
	++peer.attempts;
	auto message = peer.pending->writeMessage(handshakePayload());
	if (!message.has_value())
	{
		peer.pending.reset();
		return;
	}
	uint8_t step = 1;
	auto w = NETbeginEncode(NETnetQueue(player), NET_PEER_HANDSHAKE);
	NETuint8_t(w, step);
	NETbytes(w, message.value());
	NETend(w);
}

/// Answers the first message of a pair handshake from \p player
static void answerHandshake(uint8_t player, std::vector<uint8_t> const &message)
{
	auto &peer = peers[player];
	const auto me = static_cast<uint8_t>(realSelectedPlayer);
	// (a handshake from before a swap, with other slots, fails here)
	NoiseKKHandshake handshake(false, localRoomKey.value(), NETsessionsRoomKey(player).value(), pairPrologue(player, me));
	auto payload = handshake.readMessage(message);
	if (!payload.has_value() || !acceptHandshakePayload(player, payload.value()))
	{
		debug(LOG_NET, "Pair handshake from %u failed", static_cast<unsigned>(player));
		return;
	}
	auto reply = handshake.writeMessage(handshakePayload());
	if (!reply.has_value())
	{
		return;
	}
	// (message 1 could be a replay, so the seat is confirmed by the first message on the session, which may be
	// on the session of an earlier attempt when the initiator got that reply first)
	if (peer.unconfirmed)
	{
		peer.earlierUnconfirmed.push_back(std::move(peer.unconfirmed));
		if (peer.earlierUnconfirmed.size() > HANDSHAKE_MAX_ATTEMPTS)
		{
			peer.earlierUnconfirmed.erase(peer.earlierUnconfirmed.begin());
		}
	}
	peer.unconfirmed = std::make_unique<SecuredChannel>(handshake.split());
	uint8_t replyStep = 2;
	auto w = NETbeginEncode(NETnetQueue(player), NET_PEER_HANDSHAKE);
	NETuint8_t(w, replyStep);
	NETbytes(w, reply.value());
	NETend(w);
}

/// Whether this client has no pair handshake under way with a player other than the host
static bool pairHandshakesSettled()
{
	for (uint8_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		if (player != NetPlay.hostPlayer && (peers[player].pending || peers[player].unconfirmed))
		{
			return false;
		}
	}
	return true;
}

void NETsessionsStartHandshakes()
{
	for (uint8_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		auto &peer = peers[player];
		if (!canHandshakeWith(player) || (peer.channel && peer.seatBound) || peer.pending || !startsHandshakeWith(player))
		{
			continue;
		}
		peer.attempts = 0;
		startHandshake(player);
	}
}

void NETsessionsUpdate()
{
	const auto now = std::chrono::steady_clock::now();
	for (uint8_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		auto &peer = peers[player];
		if (!peer.earlyHandshake.empty() && canHandshakeWith(player))
		{
			auto message = std::move(peer.earlyHandshake);
			peer.earlyHandshake.clear();
			if (!startsHandshakeWith(player))
			{
				answerHandshake(player, message);
			}
		}
		if (peer.pending && now - peer.pendingSince > HANDSHAKE_RETRY_AFTER * peer.attempts)
		{
			if (peer.attempts < HANDSHAKE_MAX_ATTEMPTS && canHandshakeWith(player) && startsHandshakeWith(player))
			{
				// (the earlier attempt stays, in case its reply is only late)
				peer.earlierPending.push_back(std::move(peer.pending));
				startHandshake(player);
			}
			else
			{
				// (NETsessionsStartHandshakes() starts afresh, and so does a wait in the lobby)
				peer.pending.reset();
				peer.earlierPending.clear();
				peer.gaveUpAt = now;
			}
		}
		else if (!peer.pending && !(peer.channel && peer.seatBound) && canHandshakeWith(player) && startsHandshakeWith(player)
			&& (peer.attempts == 0 || (!gameStarted && now - peer.gaveUpAt > HANDSHAKE_RESTART_AFTER)))
		{
			// (a player this client couldn't start one with yet, ex. before the player's slot was allocated)
			peer.attempts = 0;
			startHandshake(player);
		}
		if (peer.confirmDue)
		{
			sendPairConfirm(player);
		}
	}
	// (one list covers the sessions that complete together,
	// and a handshake holds it back at most BLIND_SESSIONS_WAIT)
	if (blindSessionsDue.has_value() && (pairHandshakesSettled() || now - blindSessionsDue.value() > BLIND_SESSIONS_WAIT))
	{
		blindSessionsDue.reset();
		NETsessionsSendBlindSessions();
	}
}

/// The session this client answered that \p message opens on, taken from \p peer, with the message opened
static std::unique_ptr<SecuredChannel> openUnconfirmed(PeerState &peer, uint8_t const *message, size_t size,
	optional<std::pair<uint8_t, std::vector<uint8_t>>> *opened = nullptr)
{
	if (!peer.unconfirmed)
	{
		return nullptr;
	}
	auto result = peer.unconfirmed->open(message, size);
	if (result.has_value())
	{
		if (opened)
		{
			*opened = std::move(result);
		}
		return std::move(peer.unconfirmed);
	}
	for (auto &earlier : peer.earlierUnconfirmed)
	{
		result = earlier->open(message, size);
		if (result.has_value())
		{
			if (opened)
			{
				*opened = std::move(result);
			}
			return std::move(earlier);
		}
	}
	return nullptr;
}

void NETsessionsReceiveHandshake(NETQUEUE queue)
{
	uint8_t step = 0;
	std::vector<uint8_t> message;
	auto r = NETbeginDecode(queue, NET_PEER_HANDSHAKE);
	NETuint8_t(r, step);
	NETbytes(r, message, 256);
	if (!NETend(r))
	{
		return;
	}
	const uint8_t player = static_cast<uint8_t>(queue.index);
	if (player >= MAX_CONNECTED_PLAYERS)
	{
		return;
	}
	auto &peer = peers[player];
	if (!takeToken(peer.handshakeBudget, HANDSHAKE_BURST * RATE_SLACK, HANDSHAKE_PER_SECOND * RATE_SLACK))
	{
		debug(LOG_NET, "Ignoring a pair handshake message from %u, past the budget", static_cast<unsigned>(player));
		return;
	}
	if (!canHandshakeWith(player))
	{
		// (only the initiator starts again, so its first message waits for what this client lacks, ex. its certificate)
		if (step == 1)
		{
			peer.earlyHandshake = std::move(message);
		}
		return;
	}
	if (step == 1 && !startsHandshakeWith(player))
	{
		answerHandshake(player, message);
	}
	else if (step == 2 && peer.pending)
	{
		// (the reply may be to an earlier attempt, and a reply that doesn't check leaves an attempt as it was)
		auto payload = peer.pending->readMessage(message);
		for (auto it = peer.earlierPending.rbegin(); !payload.has_value() && it != peer.earlierPending.rend(); ++it)
		{
			payload = (*it)->readMessage(message);
			if (payload.has_value())
			{
				peer.pending = std::move(*it);
			}
		}
		if (!payload.has_value())
		{
			debug(LOG_NET, "Pair handshake reply from %u doesn't check", static_cast<unsigned>(player));
			return;
		}
		if (!acceptHandshakePayload(player, payload.value()))
		{
			debug(LOG_NET, "Pair handshake reply from %u failed", static_cast<unsigned>(player));
			peer.pending.reset();
			peer.earlierPending.clear();
			return;
		}
		NETsessionsInstall(player, peer.pending->split(), true);
		// the first message on the session, which confirms the seat to the responder
		const uint8_t nothing = 0;
		auto confirmation = peer.channel->seal(NET_PING, &nothing, 0, securedTypeRule(NET_PING)->paddedSize);
		uint8_t confirmStep = 3;
		auto w = NETbeginEncode(NETnetQueue(player), NET_PEER_HANDSHAKE);
		NETuint8_t(w, confirmStep);
		NETbytes(w, confirmation);
		NETend(w);
	}
	else if (step == 3 && peer.unconfirmed)
	{
		auto session = openUnconfirmed(peer, message.data(), message.size());
		if (!session)
		{
			debug(LOG_NET, "Pair handshake confirmation from %u failed", static_cast<unsigned>(player));
			return;
		}
		installChannel(player, std::move(session), true);
	}
}

// ---- secured messages -----------------------------------------------------------------------------

std::vector<uint8_t> NETsessionsSeal(uint8_t player, uint8_t type, uint8_t const *payload, size_t size)
{
	auto rule = securedTypeRule(type);
	if (player >= MAX_CONNECTED_PLAYERS || !rule)
	{
		return {};
	}
	auto &peer = peers[player];
	SecuredChannel *channel = peer.channel ? peer.channel.get() : peer.unconfirmed.get();
	return channel ? channel->seal(type, payload, size, rule->paddedSize) : std::vector<uint8_t>();
}

optional<std::pair<uint8_t, std::vector<uint8_t>>> NETsessionsOpen(uint8_t player, uint8_t const *message, size_t size, const char *&failureReason)
{
	if (player >= MAX_CONNECTED_PLAYERS || (!peers[player].channel && !peers[player].unconfirmed))
	{
		failureReason = "no session";
		return nullopt;
	}
	auto rule = size > 0 ? securedTypeRule(message[0]) : nullptr;
	if (!rule || size != securedMessageSize(rule->paddedSize))
	{
		failureReason = "type or size not allowed";
		return nullopt;
	}
	auto &peer = peers[player];
	optional<std::pair<uint8_t, std::vector<uint8_t>>> opened;
	peer.lastOpenedOnCurrent = false;
	if (peer.channel)
	{
		opened = peer.channel->open(message, size);
	}
	if (opened.has_value())
	{
		peer.previousChannel.reset();
		peer.lastOpenedOnCurrent = true;
	}
	else if (auto session = openUnconfirmed(peer, message, size, &opened))
	{
		// (the confirmation was lost, but the initiator has the session)
		installChannel(player, std::move(session), true);
		peer.previousChannel.reset();
		peer.lastOpenedOnCurrent = true;
	}
	else if (peer.previousChannel)
	{
		// (sent before the peer installed the new session)
		opened = peer.previousChannel->open(message, size);
	}
	if (!opened.has_value())
	{
		failureReason = "decryption failed";
	}
	return opened;
}

bool NETsessionsHostMayForward(uint8_t sender, uint8_t receiver, uint8_t const *message, size_t size)
{
	if (sender >= MAX_CONNECTED_PLAYERS || receiver >= MAX_CONNECTED_PLAYERS || size == 0)
	{
		return false;
	}
	auto rule = securedTypeRule(message[0]);
	if (!rule || rule->toHostOnly || size != securedMessageSize(rule->paddedSize))
	{
		return false;
	}
	auto &budgets = peers[sender].budgets;
	budgets.resize((sizeof(securedTypeRules) / sizeof(securedTypeRules[0])) * MAX_CONNECTED_PLAYERS);
	const size_t ruleIndex = static_cast<size_t>(rule - securedTypeRules);
	auto &budget = budgets[ruleIndex * MAX_CONNECTED_PLAYERS + (rule->perReceiver ? receiver : 0)];
	return takeToken(budget, rule->burst, rule->perSecond);
}

bool NETsessionsHostMayForwardHandshake(uint8_t sender, uint8_t receiver)
{
	if (sender >= MAX_CONNECTED_PLAYERS || receiver >= MAX_CONNECTED_PLAYERS)
	{
		return false;
	}
	auto &budgets = peers[sender].handshakeForwards;
	budgets.resize(MAX_CONNECTED_PLAYERS);
	return takeToken(budgets[receiver], HANDSHAKE_BURST * RATE_SLACK, HANDSHAKE_PER_SECOND * RATE_SLACK);
}

// ---- blind sessions -------------------------------------------------------------------------------

void NETsessionsSendBlindSessions()
{
	const auto me = static_cast<uint8_t>(realSelectedPlayer);
	if (NetPlay.isHost || !localRoomKey.has_value() || me >= MAX_CONNECTED_PLAYERS || !isBlindPeer(me)
		|| blindSessionsSent >= BLIND_SESSIONS_MAX_LISTS)
	{
		return;
	}
	std::vector<uint8_t> hashes;
	for (uint8_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		if (player != me && player != NetPlay.hostPlayer && peers[player].seatHash.size() == NOISE_HASH_BYTES)
		{
			hashes.insert(hashes.end(), peers[player].seatHash.begin(), peers[player].seatHash.end());
		}
	}
	auto signature = NETsessionsSign(roomSessionBlindSessionsMessage(hashes));
	auto w = NETbeginEncodeSecured(NETnetQueue(NetPlay.hostPlayer), NET_BLIND_SESSIONS);
	if (signature.empty() || !w.has_value())
	{
		return;
	}
	NETbytes(w.value(), hashes, MAX_CONNECTED_PLAYERS * NOISE_HASH_BYTES);
	NETbytes(w.value(), signature, ROOM_SIGNATURE_MAX_BYTES);
	NETend(w.value());
	++blindSessionsSent;
}

bool NETsessionsReceiveBlindSessions(NETQUEUE queue)
{
	auto r = NETbeginDecodeSecured(queue, NET_BLIND_SESSIONS);
	if (!r.has_value())
	{
		return false;
	}
	BlindSessions sessions;
	NETbytes(r.value(), sessions.hashes, MAX_CONNECTED_PLAYERS * NOISE_HASH_BYTES);
	NETbytes(r.value(), sessions.signature, ROOM_SIGNATURE_MAX_BYTES);
	if (!NETend(r.value()))
	{
		return false;
	}
	const uint8_t player = static_cast<uint8_t>(queue.index);
	auto &peer = peers[player];
	if (!NetPlay.isHost || !isBlindPeer(player) || !peer.certificate.has_value() || sessions.hashes.size() % NOISE_HASH_BYTES != 0
		|| peer.blindSessionsReceived >= BLIND_SESSIONS_MAX_LISTS)
	{
		debug(LOG_NET, "Ignoring a list of blind sessions from %u", static_cast<unsigned>(player));
		return false;
	}
	++peer.blindSessionsReceived;
	if (!checkRoomSignature(peer.certificate->identity, roomSessionBlindSessionsMessage(sessions.hashes), sessions.signature))
	{
		debug(LOG_INFO, "The list of blind sessions from %u doesn't check", static_cast<unsigned>(player));
		return false;
	}
	peer.blindSessions = std::move(sessions);
	return true;
}

optional<BlindSessions> NETsessionsBlindSessions(uint8_t player)
{
	return player < MAX_CONNECTED_PLAYERS ? peers[player].blindSessions : nullopt;
}

bool NETsessionsBlindSessionsMatch(uint8_t player, Identity const &identity, BlindSessions const &sessions)
{
	if (player >= MAX_CONNECTED_PLAYERS || peers[player].seatHash.size() != NOISE_HASH_BYTES || sessions.hashes.size() % NOISE_HASH_BYTES != 0
		|| !checkRoomSignature(identity, roomSessionBlindSessionsMessage(sessions.hashes), sessions.signature))
	{
		return false;
	}
	auto const &seatHash = peers[player].seatHash;
	for (size_t offset = 0; offset < sessions.hashes.size(); offset += NOISE_HASH_BYTES)
	{
		if (std::equal(seatHash.begin(), seatHash.end(), sessions.hashes.begin() + offset))
		{
			return true;
		}
	}
	return false;
}
