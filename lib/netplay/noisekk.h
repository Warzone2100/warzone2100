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
 *  Noise_KK_25519_ChaChaPoly_BLAKE2b (Noise revision 34): both sides know each other's static X25519 key before
 *  the handshake. Two messages, "-> e, es, ss" from the initiator and "<- e, ee, se" from the responder, give a key
 *  for each direction.
 */

#ifndef __INCLUDED_LIB_NETPLAY_NOISEKK_H__
#define __INCLUDED_LIB_NETPLAY_NOISEKK_H__

#include <array>
#include <cstdint>
#include <vector>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

#define NOISE_KEY_BYTES		32
#define NOISE_HASH_BYTES	64
#define NOISE_TAG_BYTES		16

typedef std::array<uint8_t, NOISE_KEY_BYTES> NoiseKey;

/// An X25519 key pair. The secret is wiped when it goes.
struct NoiseKeyPair
{
	NoiseKey secret = {};
	NoiseKey publicKey = {};

	static NoiseKeyPair generate();
	static NoiseKeyPair fromSecret(NoiseKey const &secret);
	~NoiseKeyPair();
};

/// The keys a completed handshake gives
struct NoiseTransportKeys
{
	NoiseKey send = {};
	NoiseKey receive = {};
	std::vector<uint8_t> handshakeHash;

	~NoiseTransportKeys();
};

class NoiseKKHandshake
{
public:
	/// \p prologue must be the same on both sides, or the handshake fails.
	NoiseKKHandshake(bool initiator, NoiseKeyPair const &localStatic, NoiseKey const &remoteStatic, std::vector<uint8_t> const &prologue);
	~NoiseKKHandshake();
	NoiseKKHandshake(NoiseKKHandshake const &) = delete;
	NoiseKKHandshake &operator=(NoiseKKHandshake const &) = delete;

	/// Sets the ephemeral key the next write uses, in place of a random one (for test vectors).
	void setEphemeral(NoiseKey const &secret);

	bool initiator() const { return isInitiator; }
	/// The next message to write: the initiator's first, or the responder's after it has read one.
	optional<std::vector<uint8_t>> writeMessage(std::vector<uint8_t> const &payload);
	/// The payload of the other side's message, or nullopt when it doesn't check. A message that doesn't check
	/// leaves the handshake as it was.
	optional<std::vector<uint8_t>> readMessage(std::vector<uint8_t> const &message);
	bool complete() const { return step == 2; }
	/// The handshake hash so far, which covers the prologue and every message written or read.
	std::vector<uint8_t> handshakeHash() const { return std::vector<uint8_t>(hash.begin(), hash.end()); }
	/// Only once complete. The handshake can't be used after.
	NoiseTransportKeys split();

private:
	void mixHash(uint8_t const *data, size_t size);
	bool mixKey(uint8_t const *inputKeyMaterial, size_t size);
	bool mixDH(NoiseKey const &secret, NoiseKey const &publicKey);
	std::vector<uint8_t> encryptAndHash(std::vector<uint8_t> const &plaintext);
	optional<std::vector<uint8_t>> decryptAndHash(uint8_t const *ciphertext, size_t size);

	bool isInitiator;
	int step = 0;                 ///< messages written or read so far
	bool failed = false;
	NoiseKeyPair localStatic;
	NoiseKey remoteStatic;
	optional<NoiseKeyPair> localEphemeral;
	NoiseKey remoteEphemeral = {};
	std::array<uint8_t, NOISE_HASH_BYTES> chainingKey = {};
	std::array<uint8_t, NOISE_HASH_BYTES> hash = {};
	NoiseKey cipherKey = {};
	bool hasCipherKey = false;
	uint64_t nonce = 0;
};

/// ChaCha20-Poly1305 as Noise uses it, with \p nonce as the 64-bit counter. Gives the ciphertext and its tag.
std::vector<uint8_t> noiseEncrypt(NoiseKey const &key, uint64_t nonce, std::vector<uint8_t> const &associatedData, uint8_t const *plaintext, size_t size);
optional<std::vector<uint8_t>> noiseDecrypt(NoiseKey const &key, uint64_t nonce, std::vector<uint8_t> const &associatedData, uint8_t const *ciphertext, size_t size);

#endif // __INCLUDED_LIB_NETPLAY_NOISEKK_H__
