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
 *  The sessions of the current room: this client's room key and certificate, what it knows of every other player
 *  (a certificate, or only a room key in a blind room) and a Noise KK session with each of them.
 *
 *  A session made in a pair handshake is bound to both players' slots, and a player's seat is confirmed while
 *  such a session holds. The join handshake with the host isn't bound to a slot, so the pair handshake follows it.
 *  The player with the lower ID starts a pair handshake. In a blind room, a player other than the host is known
 *  by its room key in place of its ID.
 *
 *  Each identity signs the handshake hash of its sessions: the joiner and the host sign the join handshake, and
 *  both players sign a pair session (NET_PAIR_CONFIRM), which confirms the seat once the other player's signature
 *  checks. In a blind room, two players other than the host don't sign their pair sessions for each other. Each
 *  sends the host a signed list of those sessions' hashes when its game starts, and again when a session completes
 *  later (NET_BLIND_SESSIONS). The host sends the latest list with the reveal.
 */

#ifndef __INCLUDED_LIB_NETPLAY_NETSESSIONS_H__
#define __INCLUDED_LIB_NETPLAY_NETSESSIONS_H__

#include "roomcert.h"
#include "roomsession.h"
#include "nettypes.h"

#include <cstdint>
#include <vector>

// What a NET_ROOM_CERTIFICATE holds
#define ROOM_CERTIFICATE_NONE	0	///< the player has left
#define ROOM_CERTIFICATE_FULL	1	///< the certificate
#define ROOM_CERTIFICATE_BLIND	2	///< only the room key, while the room is blind

/// Starts a room with a fresh room key, and a certificate for \p identity (which must have its private keys).
/// \p hostCertificate is the hash of the host's certificate, or zeros when this client hosts.
bool NETsessionsBeginRoom(Identity const &identity, RoomProfile const &profile, RoomCertHash const &hostCertificate);
/// Wipes the room key and every session.
void NETsessionsEndRoom();
/// The game starts: a pair handshake that gave up stays given up.
void NETsessionsBeginGame();
bool NETsessionsInRoom();
std::vector<uint8_t> const &NETsessionsLocalCertificate();
IdentityId const &NETsessionsLocalId();
NoiseKeyPair const &NETsessionsLocalRoomKey();
/// The salt of this client's blind commitments, which only the host learns before the reveal.
BlindSalt const &NETsessionsLocalBlindSalt();
/// A room signature from this client's identity over \p message. Empty outside a room.
std::vector<uint8_t> NETsessionsSign(IdentityMessage const &message);

/// What \p player is known by. Ends the player's session unless the certificate is the one it already had.
void NETsessionsSetCertificate(uint8_t player, RoomCertificate cert);
/// A player in the room, or this client, has the ID \p id.
bool NETsessionsIdentityInRoom(IdentityId const &id);
void NETsessionsSetBlindRoomKey(uint8_t player, NoiseKey const &roomKey);
/// The certificate of \p player, or null (always null for a blind player before the reveal).
RoomCertificate const *NETsessionsCertificate(uint8_t player);
/// The room key \p player played with, from its certificate or from the host in a blind room.
optional<NoiseKey> NETsessionsRoomKey(uint8_t player);
void NETsessionsClearPlayer(uint8_t player);
/// Moves what's known of two players with their slots, and ends every session bound to either slot.
void NETsessionsSwapPlayers(uint8_t playerA, uint8_t playerB);

/// The ID \p player is known by in handshakes: its ID, or its room key when blind.
std::vector<uint8_t> NETsessionsHandshakeId(uint8_t player);

/// Installs the keys of a completed handshake with \p player. \p seatBound when the handshake had both slots.
void NETsessionsInstall(uint8_t player, NoiseTransportKeys const &keys, bool seatBound);
bool NETsessionsHasSession(uint8_t player);
/// The seat's occupant completed a pair handshake bound to it, sent a message on the session if this client
/// answered the handshake, and signed the session where it signs one (always true for this client's own seat).
bool NETsessionsSeatConfirmed(uint8_t player);
/// The player's certificate came, and their identity has gone unverified to this client for longer than the
/// handshakes take (never for the host, or on the host).
bool NETsessionsConfirmOverdue(uint8_t player);
/// Handles a NET_PAIR_CONFIRM.
void NETsessionsReceivePairConfirm(NETQUEUE queue);

/// Starts a pair handshake with every player this client should start one with and has no session with yet.
void NETsessionsStartHandshakes();
/// Starts pair handshakes that couldn't start before, and restarts those that got no answer.
void NETsessionsUpdate();
/// Handles a NET_PEER_HANDSHAKE.
void NETsessionsReceiveHandshake(NETQUEUE queue);

/// The salt of \p player's blind commitments, which the host keeps from the join for the reveal.
void NETsessionsSetBlindSalt(uint8_t player, BlindSalt const &salt);
optional<BlindSalt> NETsessionsBlindSalt(uint8_t player);
/// The commitment \p player sent in its pair handshake in a blind room.
optional<BlindCommitment> NETsessionsBlindCommitment(uint8_t player);

/// The handshake hashes and signature of a blind player's NET_BLIND_SESSIONS
struct BlindSessions
{
	std::vector<uint8_t> hashes;
	std::vector<uint8_t> signature;
};
/// Sends the host this client's NET_BLIND_SESSIONS, when it's a blind player. A seat bound session that completes later
/// sends a new list from NETsessionsUpdate().
void NETsessionsSendBlindSessions();
/// Handles a NET_BLIND_SESSIONS, on the host. True when it kept a list for the sender.
bool NETsessionsReceiveBlindSessions(NETQUEUE queue);
/// The list the host keeps for \p player.
optional<BlindSessions> NETsessionsBlindSessions(uint8_t player);
/// True when \p sessions is signed by \p identity and holds the hash of this client's latest pair session with
/// \p player.
bool NETsessionsBlindSessionsMatch(uint8_t player, Identity const &identity, BlindSessions const &sessions);

/// A secured message for \p player holding \p message. Empty when there's no session, or the type can't be secured.
std::vector<uint8_t> NETsessionsSeal(uint8_t player, uint8_t type, uint8_t const *payload, size_t size);
/// The type and payload of a secured message from \p player.
optional<std::pair<uint8_t, std::vector<uint8_t>>> NETsessionsOpen(uint8_t player, uint8_t const *message, size_t size, const char *&failureReason);
/// Whether the host passes on a secured message from \p sender to \p receiver: its type may travel secured
/// between players, it has that type's padded size, and the sender is within that type's rate.
bool NETsessionsHostMayForward(uint8_t sender, uint8_t receiver, uint8_t const *message, size_t size);
/// Whether the host passes on a NET_PEER_HANDSHAKE from \p sender to \p receiver: the sender is within the rate.
bool NETsessionsHostMayForwardHandshake(uint8_t sender, uint8_t receiver);
bool NETsessionsTypeMayBeSecured(uint8_t type);

#endif // __INCLUDED_LIB_NETPLAY_NETSESSIONS_H__
