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
 *  Hybrid identities: a list of signing keys, one per algorithm, and the ID that covers them all.
 *
 *  The ID is SHA-256 of "WZ:identity-v1", a zero byte and each key (its algorithm byte, its length as 4 bytes
 *  big-endian and its bytes) in algorithm order, followed by the format byte 0x01: 33 bytes, or 44 base64
 *  characters ending in "B". An old ID is the raw Ed25519 public key an identity had before (32 bytes, ending
 *  in "=").
 *
 *  Every key signs the same bytes, and a signature only checks with one from every key. Each signed message
 *  starts with its own tag and a zero byte (see IdentityMessage). ML-DSA signs with an empty context string.
 */

#ifndef __INCLUDED_LIB_FRAMEWORK_IDENTITY_H__
#define __INCLUDED_LIB_FRAMEWORK_IDENTITY_H__

#include "crc.h"

#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

#define IDENTITY_ID_BYTES		33
#define IDENTITY_OLD_ID_BYTES	32
#define IDENTITY_SEED_BYTES		32
#define IDENTITY_ID_FORMAT		0x01

enum class IdentityAlgorithm : uint8_t
{
	Ed25519 = 1,
	MlDsa65 = 2,
};

/// The algorithms every identity holds in this release, in order.
std::vector<IdentityAlgorithm> const &identityRequiredAlgorithms();
/// The name in profile files ("ed25519", "ml-dsa-65"), and back. Unknown names give nullopt.
char const *identityAlgorithmName(IdentityAlgorithm algorithm);
optional<IdentityAlgorithm> identityAlgorithmFromName(std::string const &name);
/// The exact sizes for a known algorithm.
size_t identityPublicKeySize(IdentityAlgorithm algorithm);
size_t identitySignatureSize(IdentityAlgorithm algorithm);

/// An ID (33 bytes), or an old ID (32 bytes).
typedef std::vector<uint8_t> IdentityId;

/// Standard base64, 44 characters.
std::string identityIdText(IdentityId const &id);
/// The ID or old ID in \p text, or nullopt when it's neither.
optional<IdentityId> identityIdFromText(std::string const &text);
inline bool isOldIdentityId(IdentityId const &id) { return id.size() == IDENTITY_OLD_ID_BYTES; }
/// For maps of IDs: std::less, without the memcmp that GCC 13 wrongly warns about at -O3 (stringop-overread)
struct IdentityIdLess
{
	bool operator()(IdentityId const &a, IdentityId const &b) const
	{
		return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
	}
};

struct IdentityPublicKey
{
	IdentityAlgorithm algorithm;
	std::vector<uint8_t> bytes;

	bool operator==(IdentityPublicKey const &other) const { return algorithm == other.algorithm && bytes == other.bytes; }
};

struct IdentitySignature
{
	IdentityAlgorithm algorithm;
	std::vector<uint8_t> bytes;
};

/// The ID of \p keys, which must already be in algorithm order. Doesn't check the keys themselves.
IdentityId identityIdOfKeys(std::vector<IdentityPublicKey> const &keys);

/// A message for every key of an identity to sign: a tag, a zero byte, then fields that are each 4 bytes of
/// big-endian length followed by the bytes.
class IdentityMessage
{
public:
	explicit IdentityMessage(char const *tag);

	IdentityMessage &add(void const *data, size_t size);
	IdentityMessage &add(std::vector<uint8_t> const &bytes) { return add(bytes.data(), bytes.size()); }
	IdentityMessage &add(std::string const &text) { return add(text.data(), text.size()); }

	std::vector<uint8_t> const &bytes() const { return data; }

private:
	std::vector<uint8_t> data;
};

class Identity
{
public:
	typedef std::array<uint8_t, IDENTITY_SEED_BYTES> Seed;

	Identity();

	/// A new identity, with a fresh random seed for each required algorithm.
	static Identity generate();
	/// The identity of these seeds, which must be for exactly the required algorithms.
	static optional<Identity> fromSeeds(std::vector<std::pair<IdentityAlgorithm, Seed>> const &seeds);
	/// A public identity, which must have exactly the required algorithms, in order, with keys of the right size.
	static optional<Identity> fromPublicKeys(std::vector<IdentityPublicKey> const &keys);
	/// An identity known only by its ID (or old ID), with no keys, as replays and saves hold it.
	static Identity fromId(IdentityId const &id);

	bool empty() const;
	bool hasPrivate() const;

	IdentityId const &id() const;
	std::string idText() const;
	/// Lowercase hex SHA-256 of the ID, cut to \p truncateToLength characters when that's shorter.
	std::string idHashString(size_t truncateToLength = 0) const;
	std::vector<IdentityPublicKey> const &publicKeys() const;
	/// The public key for \p algorithm (empty when this identity has none).
	std::vector<uint8_t> publicKey(IdentityAlgorithm algorithm) const;
	/// The old ID: the Ed25519 public key.
	IdentityId oldId() const;

	/// The IDs this identity carries on from (see identityCanContinue()).
	std::vector<IdentityId> const &previousIds() const { return previous; }
	/// The old ID, when it's one of the previous IDs (an imported identity), otherwise empty.
	IdentityId continuedOldId() const;
	/// False, with nothing changed, when one of \p ids can't be computed from this identity's keys.
	bool setPreviousIds(std::vector<IdentityId> ids);

	/// The seed for \p algorithm, when this identity has its private keys.
	optional<Seed> seed(IdentityAlgorithm algorithm) const;
	/// This identity with a fresh random seed for \p algorithm, and every other key kept.
	Identity withNewKey(IdentityAlgorithm algorithm) const;

	/// A signature from every key. Empty when this identity has no private keys.
	std::vector<IdentitySignature> sign(std::vector<uint8_t> const &message) const;
	/// True when \p signatures holds exactly one signature per key, and every one checks.
	bool verify(std::vector<IdentitySignature> const &signatures, std::vector<uint8_t> const &message) const;

	/// The Ed25519 key on its own, with its private half when this identity has one.
	EcKey ed25519Key() const;

	bool operator==(Identity const &other) const { return id() == other.id(); }
	bool operator!=(Identity const &other) const { return !(*this == other); }

private:
	struct PrivateKeys;
	void setPublicKeys(std::vector<IdentityPublicKey> keys);

	std::vector<IdentityPublicKey> keys;
	IdentityId identityId;
	std::vector<IdentityId> previous;
	std::shared_ptr<const PrivateKeys> privateKeys;
};

/// The ID's text, and back (an identity known only by its ID).
void to_json(nlohmann::json &j, Identity const &identity);
void from_json(nlohmann::json const &j, Identity &identity);

/// True when \p previousId can be computed from \p identity's keys. Today the only such ID is its old ID.
bool identityCanContinue(Identity const &identity, IdentityId const &previousId);

#endif // __INCLUDED_LIB_FRAMEWORK_IDENTITY_H__
