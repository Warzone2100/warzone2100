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
 *  Room certificates: for each room, a player's identity signs a fresh X25519 room key and the profile the player
 *  shows there. The host forwards a certificate unchanged, and players then prove they hold the room key in a
 *  Noise KK handshake (see noisekk.h).
 *
 *  A certificate is the tag "WZ:room-cert:1" and a zero byte, then fields that are each 4 bytes of big-endian length
 *  followed by the bytes: the suite, the capability bits, the keys, the previous IDs, the room key, the host
 *  certificate hash, the name and the stats. A signature from every key follows, over everything before it.
 *
 *  The host certificate hash is the SHA-256 of the certificate of the host the player joins. The host's own
 *  certificate has zeros there.
 *
 *  A room signature is a signature from every key over an IdentityMessage, in the same form as a certificate's.
 */

#ifndef __INCLUDED_LIB_NETPLAY_ROOMCERT_H__
#define __INCLUDED_LIB_NETPLAY_ROOMCERT_H__

#include "lib/framework/identity.h"
#include "noisekk.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#define ROOM_CERT_MAX_BYTES			16384
#define ROOM_CERT_MAX_NAME_BYTES	63
#define ROOM_CERT_SUITE				1		///< X25519 room keys with Noise_KK_25519_ChaChaPoly_BLAKE2b
#define ROOM_CERT_HASH_BYTES		32
#define ROOM_SIGNATURE_MAX_BYTES	4096

typedef std::array<uint8_t, ROOM_CERT_HASH_BYTES> RoomCertHash;

struct RoomProfile
{
	std::string name;
	uint32_t played = 0;
	uint32_t wins = 0;
	uint32_t losses = 0;
	uint32_t kills = 0;
	uint32_t score = 0;
};

struct RoomCertificate
{
	Identity identity;              ///< public keys and previous IDs only
	NoiseKey roomKey = {};
	RoomCertHash hostCertificate = {};   ///< zeros in the host's own certificate
	RoomProfile profile;
	uint8_t suite = ROOM_CERT_SUITE;
	uint32_t capabilities = 0;
	std::vector<uint8_t> bytes;     ///< as signed, which is what's forwarded
};

/// A certificate signed by every key of \p identity, which must have its private keys. \p hostCertificate is the
/// hash of the host's certificate, or zeros for the host's own. Empty on failure.
std::vector<uint8_t> makeRoomCertificate(Identity const &identity, NoiseKey const &roomKey, RoomCertHash const &hostCertificate,
	RoomProfile const &profile, uint32_t capabilities = 0);
/// The certificate in \p bytes, when it's whole, has nothing after it and every signature checks.
optional<RoomCertificate> readRoomCertificate(std::vector<uint8_t> const &bytes);
/// The SHA-256 of a certificate's bytes, which a joiner's certificate holds for the host's.
RoomCertHash roomCertificateHash(std::vector<uint8_t> const &bytes);
inline bool roomCertificateIsHosts(RoomCertificate const &cert) { return cert.hostCertificate == RoomCertHash(); }

/// A signature from every key of \p identity over \p message. Empty when \p identity has no private keys.
std::vector<uint8_t> makeRoomSignature(Identity const &identity, IdentityMessage const &message);
/// True when \p signature is whole, has one signature from every key of \p identity, and each checks.
bool checkRoomSignature(Identity const &identity, IdentityMessage const &message, std::vector<uint8_t> const &signature);

/// A name a certificate can hold: a valid player name (see checkPlayerName())
bool roomProfileNameIsValid(std::string const &name);

#endif // __INCLUDED_LIB_NETPLAY_ROOMCERT_H__
