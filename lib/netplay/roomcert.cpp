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
 *  Room certificates (see roomcert.h).
 */

#include "roomcert.h"
#include "lib/framework/displayname.h"

#include <sodium.h>

#include <cstring>

static const char roomCertTag[] = "WZ:room-cert:1";

static void appendUint32(std::vector<uint8_t> &out, uint32_t value)
{
	for (int shift = 24; shift >= 0; shift -= 8)
	{
		out.push_back(static_cast<uint8_t>(value >> shift));
	}
}

static uint32_t readUint32(uint8_t const *data)
{
	return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) | (static_cast<uint32_t>(data[2]) << 8) | data[3];
}

static_assert(MAX_PLAYER_NAME_BYTES == ROOM_CERT_MAX_NAME_BYTES, "A certificate holds any valid player name");

bool roomProfileNameIsValid(std::string const &name)
{
	return playerNameIsValid(name);
}

static IdentityMessage roomCertificateBody(Identity const &identity, NoiseKey const &roomKey, RoomCertHash const &hostCertificate, RoomProfile const &profile,
	uint32_t capabilities)
{
	IdentityMessage body(roomCertTag);
	const uint8_t suite = ROOM_CERT_SUITE;
	body.add(&suite, 1);
	std::vector<uint8_t> field;
	appendUint32(field, capabilities);
	body.add(field);
	const uint8_t keyCount = static_cast<uint8_t>(identity.publicKeys().size());
	body.add(&keyCount, 1);
	for (auto const &key : identity.publicKeys())
	{
		const uint8_t algorithm = static_cast<uint8_t>(key.algorithm);
		body.add(&algorithm, 1);
		body.add(key.bytes);
	}
	const uint8_t previousCount = static_cast<uint8_t>(identity.previousIds().size());
	body.add(&previousCount, 1);
	for (auto const &previousId : identity.previousIds())
	{
		body.add(previousId);
	}
	body.add(roomKey.data(), roomKey.size());
	body.add(hostCertificate.data(), hostCertificate.size());
	body.add(profile.name);
	field.clear();
	for (uint32_t value : {profile.played, profile.wins, profile.losses, profile.kills, profile.score})
	{
		appendUint32(field, value);
	}
	body.add(field);
	return body;
}

/// Appends a signature count, then the algorithm and bytes of each signature, each as a field
static void appendSignatures(std::vector<uint8_t> &out, std::vector<IdentitySignature> const &signatures)
{
	auto addField = [&out](uint8_t const *data, size_t size) {
		appendUint32(out, static_cast<uint32_t>(size));
		out.insert(out.end(), data, data + size);
	};
	const uint8_t signatureCount = static_cast<uint8_t>(signatures.size());
	addField(&signatureCount, 1);
	for (auto const &signature : signatures)
	{
		const uint8_t algorithm = static_cast<uint8_t>(signature.algorithm);
		addField(&algorithm, 1);
		addField(signature.bytes.data(), signature.bytes.size());
	}
}

std::vector<uint8_t> makeRoomCertificate(Identity const &identity, NoiseKey const &roomKey, RoomCertHash const &hostCertificate,
	RoomProfile const &profile, uint32_t capabilities)
{
	if (!identity.hasPrivate() || !roomProfileNameIsValid(profile.name))
	{
		return {};
	}
	IdentityMessage body = roomCertificateBody(identity, roomKey, hostCertificate, profile, capabilities);
	auto signatures = identity.sign(body.bytes());
	if (signatures.size() != identity.publicKeys().size())
	{
		return {};
	}
	std::vector<uint8_t> out = body.bytes();
	appendSignatures(out, signatures);
	if (out.size() > ROOM_CERT_MAX_BYTES)
	{
		return {};
	}
	return out;
}

namespace
{
/// Reads the length-prefixed fields of a certificate, stopping for good at the first one that doesn't fit
class FieldReader
{
public:
	FieldReader(std::vector<uint8_t> const &bytes_, size_t offset_) : bytes(bytes_), offset(offset_) {}

	optional<std::vector<uint8_t>> field(size_t maxSize)
	{
		if (failed || bytes.size() - offset < 4)
		{
			failed = true;
			return nullopt;
		}
		const uint32_t size = readUint32(bytes.data() + offset);
		if (size > maxSize || bytes.size() - offset - 4 < size)
		{
			failed = true;
			return nullopt;
		}
		std::vector<uint8_t> out(bytes.begin() + offset + 4, bytes.begin() + offset + 4 + size);
		offset += 4 + size;
		return out;
	}

	optional<uint8_t> byteField()
	{
		auto value = field(1);
		if (!value.has_value() || value->size() != 1)
		{
			failed = true;
			return nullopt;
		}
		return value->front();
	}

	size_t position() const { return offset; }
	bool atEnd() const { return !failed && offset == bytes.size(); }

private:
	std::vector<uint8_t> const &bytes;
	size_t offset;
	bool failed = false;
};
}

/// The signatures appendSignatures() wrote
static optional<std::vector<IdentitySignature>> readSignatures(FieldReader &reader)
{
	auto signatureCount = reader.byteField();
	if (!signatureCount.has_value())
	{
		return nullopt;
	}
	std::vector<IdentitySignature> signatures;
	for (uint8_t i = 0; i < signatureCount.value(); ++i)
	{
		auto algorithm = reader.byteField();
		auto signature = reader.field(ROOM_SIGNATURE_MAX_BYTES);
		if (!algorithm.has_value() || !signature.has_value())
		{
			return nullopt;
		}
		signatures.push_back(IdentitySignature{static_cast<IdentityAlgorithm>(algorithm.value()), std::move(signature.value())});
	}
	return signatures;
}

optional<RoomCertificate> readRoomCertificate(std::vector<uint8_t> const &bytes)
{
	const size_t tagSize = sizeof(roomCertTag);   // including the zero byte
	if (bytes.size() > ROOM_CERT_MAX_BYTES || bytes.size() < tagSize || memcmp(bytes.data(), roomCertTag, tagSize) != 0)
	{
		return nullopt;
	}
	FieldReader reader(bytes, tagSize);
	RoomCertificate cert;
	auto suite = reader.byteField();
	if (!suite.has_value() || suite.value() != ROOM_CERT_SUITE)
	{
		return nullopt;
	}
	cert.suite = suite.value();
	auto capabilities = reader.field(4);
	if (!capabilities.has_value() || capabilities->size() != 4)
	{
		return nullopt;
	}
	cert.capabilities = readUint32(capabilities->data());
	auto keyCount = reader.byteField();
	if (!keyCount.has_value())
	{
		return nullopt;
	}
	std::vector<IdentityPublicKey> keys;
	for (uint8_t i = 0; i < keyCount.value(); ++i)
	{
		auto algorithm = reader.byteField();
		auto key = reader.field(ROOM_CERT_MAX_BYTES);
		if (!algorithm.has_value() || !key.has_value())
		{
			return nullopt;
		}
		keys.push_back(IdentityPublicKey{static_cast<IdentityAlgorithm>(algorithm.value()), std::move(key.value())});
	}
	auto identity = Identity::fromPublicKeys(keys);
	if (!identity.has_value())
	{
		return nullopt;
	}
	auto previousCount = reader.byteField();
	if (!previousCount.has_value())
	{
		return nullopt;
	}
	std::vector<IdentityId> previousIds;
	for (uint8_t i = 0; i < previousCount.value(); ++i)
	{
		auto previousId = reader.field(IDENTITY_ID_BYTES);
		if (!previousId.has_value())
		{
			return nullopt;
		}
		previousIds.push_back(std::move(previousId.value()));
	}
	if (!identity->setPreviousIds(std::move(previousIds)))
	{
		return nullopt;
	}
	auto roomKey = reader.field(NOISE_KEY_BYTES);
	auto hostCertificate = reader.field(ROOM_CERT_HASH_BYTES);
	auto name = reader.field(ROOM_CERT_MAX_NAME_BYTES);
	auto stats = reader.field(20);
	if (!roomKey.has_value() || roomKey->size() != NOISE_KEY_BYTES || !hostCertificate.has_value() || hostCertificate->size() != ROOM_CERT_HASH_BYTES
		|| !name.has_value() || !stats.has_value() || stats->size() != 20)
	{
		return nullopt;
	}
	std::copy(roomKey->begin(), roomKey->end(), cert.roomKey.begin());
	std::copy(hostCertificate->begin(), hostCertificate->end(), cert.hostCertificate.begin());
	cert.profile.name.assign(name->begin(), name->end());
	if (!roomProfileNameIsValid(cert.profile.name))
	{
		return nullopt;
	}
	cert.profile.played = readUint32(stats->data());
	cert.profile.wins = readUint32(stats->data() + 4);
	cert.profile.losses = readUint32(stats->data() + 8);
	cert.profile.kills = readUint32(stats->data() + 12);
	cert.profile.score = readUint32(stats->data() + 16);

	const size_t signedSize = reader.position();
	auto signatures = readSignatures(reader);
	if (!signatures.has_value() || !reader.atEnd() || !identity->verify(signatures.value(), std::vector<uint8_t>(bytes.begin(), bytes.begin() + signedSize)))
	{
		return nullopt;
	}
	cert.identity = std::move(identity.value());
	cert.bytes = bytes;
	return cert;
}

RoomCertHash roomCertificateHash(std::vector<uint8_t> const &bytes)
{
	RoomCertHash hash;
	crypto_hash_sha256(hash.data(), bytes.data(), bytes.size());
	return hash;
}

std::vector<uint8_t> makeRoomSignature(Identity const &identity, IdentityMessage const &message)
{
	auto signatures = identity.sign(message.bytes());
	if (signatures.empty() || signatures.size() != identity.publicKeys().size())
	{
		return {};
	}
	std::vector<uint8_t> out;
	appendSignatures(out, signatures);
	return out;
}

bool checkRoomSignature(Identity const &identity, IdentityMessage const &message, std::vector<uint8_t> const &signature)
{
	if (signature.size() > ROOM_SIGNATURE_MAX_BYTES)
	{
		return false;
	}
	FieldReader reader(signature, 0);
	auto signatures = readSignatures(reader);
	return signatures.has_value() && reader.atEnd() && identity.verify(signatures.value(), message.bytes());
}
