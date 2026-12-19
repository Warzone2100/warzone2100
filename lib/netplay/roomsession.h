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
 *  The parts of room sessions that don't depend on the room: the Noise KK prologue, blind commitments, the messages
 *  identities sign for sessions, and secured messages.
 *
 *  A secured message is its inner type, an 8-byte big-endian counter and the ciphertext of a fixed-size plaintext
 *  (2 bytes of big-endian length, the payload, then zeros). The type and counter are the associated data, and the
 *  counter is the nonce. Only a counter higher than every one before it is accepted.
 */

#ifndef __INCLUDED_LIB_NETPLAY_ROOMSESSION_H__
#define __INCLUDED_LIB_NETPLAY_ROOMSESSION_H__

#include "noisekk.h"
#include "lib/framework/identity.h"

#include <array>
#include <cstdint>
#include <vector>

#define ROOM_SESSION_NO_SLOT		0xFF	///< the joiner's slot in the join handshake, before it has one
#define ROOM_SESSION_HEADER_BYTES	9		///< a secured message's type and counter

/// The Noise KK prologue: "WZ:noise-kk:1", then the initiator's ID, the responder's ID, the host's ID, the
/// initiator's slot, the responder's slot and the host's join challenge (empty outside the join), each as a field.
/// A blind player's ID is its room key.
std::vector<uint8_t> roomSessionPrologue(std::vector<uint8_t> const &initiatorId, std::vector<uint8_t> const &responderId, std::vector<uint8_t> const &hostId,
	uint8_t initiatorSlot, uint8_t responderSlot, std::vector<uint8_t> const &joinChallenge);

typedef std::array<uint8_t, 32> BlindCommitment;
typedef std::array<uint8_t, 32> BlindSalt;
/// SHA-256 of "WZ:blind-commit:1", the salt and the room certificate.
BlindCommitment roomSessionBlindCommitment(BlindSalt const &salt, std::vector<uint8_t> const &certificate);

/// What a joiner signs with its first join handshake message: "WZ:room-join:1", then the handshake hash.
IdentityMessage roomSessionJoinMessage(std::vector<uint8_t> const &handshakeHash);
/// What the host signs with its join handshake reply: "WZ:room-join-reply:1", then the handshake hash.
IdentityMessage roomSessionJoinReplyMessage(std::vector<uint8_t> const &handshakeHash);
/// What each player signs for a pair session: "WZ:pair-confirm:1", the session's handshake hash, then the signer's
/// slot.
IdentityMessage roomSessionPairConfirmMessage(std::vector<uint8_t> const &handshakeHash, uint8_t signerSlot);
/// What a blind player signs for the host to reveal: "WZ:blind-sessions:1", then the handshake hashes of its pair
/// sessions, one after another.
IdentityMessage roomSessionBlindSessionsMessage(std::vector<uint8_t> const &handshakeHashes);

/// The size of a secured message whose type pads to \p paddedSize.
inline size_t securedMessageSize(size_t paddedSize) { return ROOM_SESSION_HEADER_BYTES + paddedSize + NOISE_TAG_BYTES; }

/// The two directions of a completed session
class SecuredChannel
{
public:
	explicit SecuredChannel(NoiseTransportKeys const &keys);
	~SecuredChannel();

	/// A secured message holding \p payload, padded to \p paddedSize. Empty when the payload doesn't fit.
	std::vector<uint8_t> seal(uint8_t type, uint8_t const *payload, size_t size, size_t paddedSize);
	/// The type and payload of a secured message, when it checks and its counter is new.
	optional<std::pair<uint8_t, std::vector<uint8_t>>> open(uint8_t const *message, size_t size);
	/// The hash of the handshake that made the session.
	std::vector<uint8_t> const &handshakeHash() const { return hash; }

private:
	std::vector<uint8_t> hash;
	NoiseKey sendKey;
	NoiseKey receiveKey;
	uint64_t sendCounter = 0;
	optional<uint64_t> lastReceived;
};

#endif // __INCLUDED_LIB_NETPLAY_ROOMSESSION_H__
