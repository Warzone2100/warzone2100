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
 *  Hybrid identities (see identity.h).
 */

#include "identity.h"
#include "debug.h"

#include <sodium.h>
#include <mldsa_native.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>

static const char identityIdTag[] = "WZ:identity-v1";

static_assert(MLDSA65_PUBLICKEYBYTES == 1952, "Unexpected ML-DSA-65 public key size");
static_assert(MLDSA65_BYTES == 3309, "Unexpected ML-DSA-65 signature size");
static_assert(MLDSA_SEEDBYTES == IDENTITY_SEED_BYTES, "Unexpected ML-DSA seed size");
static_assert(crypto_sign_ed25519_SEEDBYTES == IDENTITY_SEED_BYTES, "Unexpected Ed25519 seed size");
static_assert(crypto_sign_ed25519_PUBLICKEYBYTES == IDENTITY_OLD_ID_BYTES, "Unexpected Ed25519 public key size");

std::vector<IdentityAlgorithm> const &identityRequiredAlgorithms()
{
	static const std::vector<IdentityAlgorithm> required = { IdentityAlgorithm::Ed25519, IdentityAlgorithm::MlDsa65 };
	return required;
}

char const *identityAlgorithmName(IdentityAlgorithm algorithm)
{
	switch (algorithm)
	{
		case IdentityAlgorithm::Ed25519: return "ed25519";
		case IdentityAlgorithm::MlDsa65: return "ml-dsa-65";
	}
	return "";
}

optional<IdentityAlgorithm> identityAlgorithmFromName(std::string const &name)
{
	for (auto algorithm : identityRequiredAlgorithms())
	{
		if (name == identityAlgorithmName(algorithm))
		{
			return algorithm;
		}
	}
	return nullopt;
}

size_t identityPublicKeySize(IdentityAlgorithm algorithm)
{
	switch (algorithm)
	{
		case IdentityAlgorithm::Ed25519: return crypto_sign_ed25519_PUBLICKEYBYTES;
		case IdentityAlgorithm::MlDsa65: return MLDSA65_PUBLICKEYBYTES;
	}
	return 0;
}

size_t identitySignatureSize(IdentityAlgorithm algorithm)
{
	switch (algorithm)
	{
		case IdentityAlgorithm::Ed25519: return crypto_sign_ed25519_BYTES;
		case IdentityAlgorithm::MlDsa65: return MLDSA65_BYTES;
	}
	return 0;
}

std::string identityIdText(IdentityId const &id)
{
	return base64Encode(id);
}

optional<IdentityId> identityIdFromText(std::string const &text)
{
	if (text.size() != 44)
	{
		return nullopt;
	}
	IdentityId id = base64Decode(text);
	const bool valid = (id.size() == IDENTITY_ID_BYTES && id.back() == IDENTITY_ID_FORMAT) || id.size() == IDENTITY_OLD_ID_BYTES;
	if (!valid || identityIdText(id) != text)
	{
		return nullopt;
	}
	return id;
}

static void appendBigEndian32(std::vector<uint8_t> &out, size_t value)
{
	const uint32_t v = static_cast<uint32_t>(value);
	out.push_back(static_cast<uint8_t>(v >> 24));
	out.push_back(static_cast<uint8_t>(v >> 16));
	out.push_back(static_cast<uint8_t>(v >> 8));
	out.push_back(static_cast<uint8_t>(v));
}

IdentityId identityIdOfKeys(std::vector<IdentityPublicKey> const &keys)
{
	std::vector<uint8_t> message(identityIdTag, identityIdTag + sizeof(identityIdTag) - 1);
	message.push_back(0);
	for (auto const &key : keys)
	{
		message.push_back(static_cast<uint8_t>(key.algorithm));
		appendBigEndian32(message, key.bytes.size());
		message.insert(message.end(), key.bytes.begin(), key.bytes.end());
	}
	IdentityId id(crypto_hash_sha256_BYTES);
	crypto_hash_sha256(id.data(), message.data(), message.size());
	id.push_back(IDENTITY_ID_FORMAT);
	return id;
}

IdentityMessage::IdentityMessage(char const *tag)
	: data(tag, tag + strlen(tag))
{
	data.push_back(0);
}

IdentityMessage &IdentityMessage::add(void const *bytes, size_t size)
{
	appendBigEndian32(data, size);
	auto begin = static_cast<uint8_t const *>(bytes);
	data.insert(data.end(), begin, begin + size);
	return *this;
}

// ---- Identity -------------------------------------------------------------------------------------

struct Identity::PrivateKeys
{
	Seed ed25519Seed = {};
	std::array<uint8_t, crypto_sign_ed25519_SECRETKEYBYTES> ed25519Secret = {};
	Seed mlDsaSeed = {};
	std::array<uint8_t, MLDSA65_SECRETKEYBYTES> mlDsaSecret = {};

	~PrivateKeys()
	{
		sodium_memzero(ed25519Seed.data(), ed25519Seed.size());
		sodium_memzero(ed25519Secret.data(), ed25519Secret.size());
		sodium_memzero(mlDsaSeed.data(), mlDsaSeed.size());
		sodium_memzero(mlDsaSecret.data(), mlDsaSecret.size());
	}
};

Identity::Identity()
{ }

void Identity::setPublicKeys(std::vector<IdentityPublicKey> newKeys)
{
	keys = std::move(newKeys);
	identityId = identityIdOfKeys(keys);
}

static Identity::Seed randomSeed()
{
	Identity::Seed seed;
	randombytes_buf(seed.data(), seed.size());
	return seed;
}

Identity Identity::generate()
{
	std::vector<std::pair<IdentityAlgorithm, Seed>> seeds;
	for (auto algorithm : identityRequiredAlgorithms())
	{
		seeds.emplace_back(algorithm, randomSeed());
	}
	auto identity = fromSeeds(seeds);
	for (auto &seed : seeds)
	{
		sodium_memzero(seed.second.data(), seed.second.size());
	}
	ASSERT(identity.has_value(), "Couldn't make an identity");
	return identity.value_or(Identity());
}

optional<Identity> Identity::fromSeeds(std::vector<std::pair<IdentityAlgorithm, Seed>> const &seeds)
{
	auto const &required = identityRequiredAlgorithms();
	if (seeds.size() != required.size())
	{
		return nullopt;
	}
	auto privateKeys = std::make_shared<PrivateKeys>();
	std::vector<IdentityPublicKey> publicKeys;
	for (size_t i = 0; i < required.size(); ++i)
	{
		if (seeds[i].first != required[i])
		{
			return nullopt;
		}
		IdentityPublicKey publicKey { required[i], std::vector<uint8_t>(identityPublicKeySize(required[i])) };
		switch (required[i])
		{
			case IdentityAlgorithm::Ed25519:
				privateKeys->ed25519Seed = seeds[i].second;
				if (crypto_sign_ed25519_seed_keypair(publicKey.bytes.data(), privateKeys->ed25519Secret.data(), privateKeys->ed25519Seed.data()) != 0)
				{
					return nullopt;
				}
				break;
			case IdentityAlgorithm::MlDsa65:
				privateKeys->mlDsaSeed = seeds[i].second;
				if (wz2100_mldsa_keypair_internal(publicKey.bytes.data(), privateKeys->mlDsaSecret.data(), privateKeys->mlDsaSeed.data()) != 0)
				{
					return nullopt;
				}
				break;
		}
		publicKeys.push_back(std::move(publicKey));
	}
	Identity identity;
	identity.setPublicKeys(std::move(publicKeys));
	identity.privateKeys = std::move(privateKeys);
	return identity;
}

optional<Identity> Identity::fromPublicKeys(std::vector<IdentityPublicKey> const &publicKeys)
{
	auto const &required = identityRequiredAlgorithms();
	if (publicKeys.size() != required.size())
	{
		return nullopt;
	}
	for (size_t i = 0; i < required.size(); ++i)
	{
		if (publicKeys[i].algorithm != required[i] || publicKeys[i].bytes.size() != identityPublicKeySize(required[i]))
		{
			return nullopt;
		}
	}
	Identity identity;
	identity.setPublicKeys(publicKeys);
	return identity;
}

Identity Identity::fromId(IdentityId const &id)
{
	Identity identity;
	if (id.size() == IDENTITY_ID_BYTES || id.size() == IDENTITY_OLD_ID_BYTES)
	{
		identity.identityId = id;
	}
	return identity;
}

bool Identity::empty() const
{
	return identityId.empty();
}

bool Identity::hasPrivate() const
{
	return privateKeys != nullptr;
}

IdentityId const &Identity::id() const
{
	return identityId;
}

std::string Identity::idText() const
{
	return empty() ? std::string() : identityIdText(identityId);
}

std::string Identity::idHashString(size_t truncateToLength) const
{
	if (identityId.empty())
	{
		return std::string();
	}
	std::string hash = sha256Sum(identityId.data(), identityId.size()).toString();
	if (truncateToLength > 0 && truncateToLength < hash.size())
	{
		hash.resize(truncateToLength);
	}
	return hash;
}

std::vector<IdentityPublicKey> const &Identity::publicKeys() const
{
	return keys;
}

std::vector<uint8_t> Identity::publicKey(IdentityAlgorithm algorithm) const
{
	for (auto const &key : keys)
	{
		if (key.algorithm == algorithm)
		{
			return key.bytes;
		}
	}
	return {};
}

IdentityId Identity::oldId() const
{
	return publicKey(IdentityAlgorithm::Ed25519);
}

IdentityId Identity::continuedOldId() const
{
	IdentityId old = oldId();
	if (old.empty() || std::find(previous.begin(), previous.end(), old) == previous.end())
	{
		return IdentityId();
	}
	return old;
}

bool identityCanContinue(Identity const &identity, IdentityId const &previousId)
{
	return isOldIdentityId(previousId) && previousId == identity.oldId();
}

bool Identity::setPreviousIds(std::vector<IdentityId> ids)
{
	for (auto const &id : ids)
	{
		if (!identityCanContinue(*this, id))
		{
			return false;
		}
	}
	previous = std::move(ids);
	return true;
}

optional<Identity::Seed> Identity::seed(IdentityAlgorithm algorithm) const
{
	if (!privateKeys)
	{
		return nullopt;
	}
	switch (algorithm)
	{
		case IdentityAlgorithm::Ed25519: return privateKeys->ed25519Seed;
		case IdentityAlgorithm::MlDsa65: return privateKeys->mlDsaSeed;
	}
	return nullopt;
}

Identity Identity::withNewKey(IdentityAlgorithm algorithm) const
{
	ASSERT_OR_RETURN(*this, hasPrivate(), "Can't replace a key without the private keys");
	std::vector<std::pair<IdentityAlgorithm, Seed>> seeds;
	for (auto const &key : keys)
	{
		seeds.emplace_back(key.algorithm, (key.algorithm == algorithm) ? randomSeed() : seed(key.algorithm).value());
	}
	auto replaced = fromSeeds(seeds);
	for (auto &s : seeds)
	{
		sodium_memzero(s.second.data(), s.second.size());
	}
	ASSERT_OR_RETURN(*this, replaced.has_value(), "Couldn't replace a key");
	std::vector<IdentityId> kept;
	for (auto const &id : previous)
	{
		if (identityCanContinue(replaced.value(), id))
		{
			kept.push_back(id);
		}
	}
	replaced->previous = std::move(kept);
	return replaced.value();
}

std::vector<IdentitySignature> Identity::sign(std::vector<uint8_t> const &message) const
{
	std::vector<IdentitySignature> signatures;
	if (!privateKeys)
	{
		return signatures;
	}
	for (auto const &key : keys)
	{
		IdentitySignature signature { key.algorithm, std::vector<uint8_t>(identitySignatureSize(key.algorithm)) };
		int result = -1;
		switch (key.algorithm)
		{
			case IdentityAlgorithm::Ed25519:
				result = crypto_sign_ed25519_detached(signature.bytes.data(), nullptr, message.data(), message.size(), privateKeys->ed25519Secret.data());
				break;
			case IdentityAlgorithm::MlDsa65:
				result = wz2100_mldsa_signature(signature.bytes.data(), message.data(), message.size(), nullptr, 0, privateKeys->mlDsaSecret.data());
				break;
		}
		if (result != 0)
		{
			debug(LOG_ERROR, "Signing with %s failed", identityAlgorithmName(key.algorithm));
			return {};
		}
		signatures.push_back(std::move(signature));
	}
	return signatures;
}

bool Identity::verify(std::vector<IdentitySignature> const &signatures, std::vector<uint8_t> const &message) const
{
	if (keys.empty() || signatures.size() != keys.size())
	{
		return false;
	}
	for (auto const &key : keys)
	{
		auto matches = std::count_if(signatures.begin(), signatures.end(), [&](IdentitySignature const &s) { return s.algorithm == key.algorithm; });
		auto signature = std::find_if(signatures.begin(), signatures.end(), [&](IdentitySignature const &s) { return s.algorithm == key.algorithm; });
		if (matches != 1 || signature->bytes.size() != identitySignatureSize(key.algorithm))
		{
			return false;
		}
		switch (key.algorithm)
		{
			case IdentityAlgorithm::Ed25519:
				if (crypto_sign_ed25519_verify_detached(signature->bytes.data(), message.data(), message.size(), key.bytes.data()) != 0)
				{
					return false;
				}
				break;
			case IdentityAlgorithm::MlDsa65:
				if (wz2100_mldsa_verify(signature->bytes.data(), message.data(), message.size(), nullptr, 0, key.bytes.data()) != 0)
				{
					return false;
				}
				break;
		}
	}
	return true;
}

EcKey Identity::ed25519Key() const
{
	EcKey key;
	if (privateKeys)
	{
		std::vector<uint8_t> secret(privateKeys->ed25519Secret.begin(), privateKeys->ed25519Secret.end());
		key.fromBytes(secret, EcKey::Private);
		sodium_memzero(secret.data(), secret.size());
	}
	else if (!keys.empty())
	{
		key.fromBytes(publicKey(IdentityAlgorithm::Ed25519), EcKey::Public);
	}
	return key;
}

void to_json(nlohmann::json &j, Identity const &identity)
{
	j = identity.idText();
}

void from_json(nlohmann::json const &j, Identity &identity)
{
	auto id = j.is_string() ? identityIdFromText(j.get<std::string>()) : nullopt;
	identity = id.has_value() ? Identity::fromId(id.value()) : Identity();
}
