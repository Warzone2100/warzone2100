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
 *  Noise KK handshakes (see noisekk.h).
 */

#include "noisekk.h"

#include <sodium.h>

#include <cstring>

static const char noiseProtocolName[] = "Noise_KK_25519_ChaChaPoly_BLAKE2b";

static_assert(crypto_scalarmult_BYTES == NOISE_KEY_BYTES && crypto_scalarmult_SCALARBYTES == NOISE_KEY_BYTES, "X25519 sizes");
static_assert(crypto_aead_chacha20poly1305_ietf_KEYBYTES == NOISE_KEY_BYTES, "ChaChaPoly key size");
static_assert(crypto_aead_chacha20poly1305_ietf_ABYTES == NOISE_TAG_BYTES, "ChaChaPoly tag size");
static_assert(crypto_generichash_BYTES_MAX == NOISE_HASH_BYTES, "BLAKE2b-512");

#define NOISE_BLOCK_BYTES	128

NoiseKeyPair NoiseKeyPair::generate()
{
	NoiseKey secret;
	randombytes_buf(secret.data(), secret.size());
	NoiseKeyPair pair = fromSecret(secret);
	sodium_memzero(secret.data(), secret.size());
	return pair;
}

NoiseKeyPair NoiseKeyPair::fromSecret(NoiseKey const &secret)
{
	NoiseKeyPair pair;
	pair.secret = secret;
	crypto_scalarmult_base(pair.publicKey.data(), pair.secret.data());
	return pair;
}

NoiseKeyPair::~NoiseKeyPair()
{
	sodium_memzero(secret.data(), secret.size());
}

NoiseTransportKeys::~NoiseTransportKeys()
{
	sodium_memzero(send.data(), send.size());
	sodium_memzero(receive.data(), receive.size());
}

// ---- BLAKE2b, HMAC and HKDF ----------------------------------------------------------------------

typedef std::array<uint8_t, NOISE_HASH_BYTES> NoiseHash;

static NoiseHash blake2b(std::initializer_list<std::pair<uint8_t const *, size_t>> parts)
{
	crypto_generichash_state state;
	crypto_generichash_init(&state, nullptr, 0, NOISE_HASH_BYTES);
	for (auto const &part : parts)
	{
		crypto_generichash_update(&state, part.first, part.second);
	}
	NoiseHash out;
	crypto_generichash_final(&state, out.data(), out.size());
	sodium_memzero(&state, sizeof(state));
	return out;
}

static NoiseHash hmacBlake2b(NoiseHash const &key, uint8_t const *data, size_t size)
{
	uint8_t inner[NOISE_BLOCK_BYTES] = {};
	uint8_t outer[NOISE_BLOCK_BYTES] = {};
	memcpy(inner, key.data(), key.size());
	memcpy(outer, key.data(), key.size());
	for (size_t i = 0; i < NOISE_BLOCK_BYTES; ++i)
	{
		inner[i] ^= 0x36;
		outer[i] ^= 0x5c;
	}
	NoiseHash innerHash = blake2b({{inner, sizeof(inner)}, {data, size}});
	NoiseHash out = blake2b({{outer, sizeof(outer)}, {innerHash.data(), innerHash.size()}});
	sodium_memzero(inner, sizeof(inner));
	sodium_memzero(outer, sizeof(outer));
	sodium_memzero(innerHash.data(), innerHash.size());
	return out;
}

static void hkdf2(NoiseHash const &chainingKey, uint8_t const *inputKeyMaterial, size_t size, NoiseHash &output1, NoiseHash &output2)
{
	NoiseHash tempKey = hmacBlake2b(chainingKey, inputKeyMaterial, size);
	const uint8_t one = 0x01;
	output1 = hmacBlake2b(tempKey, &one, 1);
	uint8_t second[NOISE_HASH_BYTES + 1];
	memcpy(second, output1.data(), output1.size());
	second[NOISE_HASH_BYTES] = 0x02;
	output2 = hmacBlake2b(tempKey, second, sizeof(second));
	sodium_memzero(second, sizeof(second));
	sodium_memzero(tempKey.data(), tempKey.size());
}

// ---- ChaChaPoly ----------------------------------------------------------------------------------

static void noiseNonce(uint64_t n, uint8_t (&out)[crypto_aead_chacha20poly1305_ietf_NPUBBYTES])
{
	memset(out, 0, sizeof(out));
	for (int i = 0; i < 8; ++i)
	{
		out[4 + i] = static_cast<uint8_t>(n >> (8 * i));
	}
}

std::vector<uint8_t> noiseEncrypt(NoiseKey const &key, uint64_t nonce, std::vector<uint8_t> const &associatedData, uint8_t const *plaintext, size_t size)
{
	uint8_t npub[crypto_aead_chacha20poly1305_ietf_NPUBBYTES];
	noiseNonce(nonce, npub);
	std::vector<uint8_t> out(size + NOISE_TAG_BYTES);
	unsigned long long outLen = 0;
	crypto_aead_chacha20poly1305_ietf_encrypt(out.data(), &outLen, plaintext, size, associatedData.data(), associatedData.size(), nullptr, npub, key.data());
	out.resize(static_cast<size_t>(outLen));
	return out;
}

optional<std::vector<uint8_t>> noiseDecrypt(NoiseKey const &key, uint64_t nonce, std::vector<uint8_t> const &associatedData, uint8_t const *ciphertext, size_t size)
{
	if (size < NOISE_TAG_BYTES)
	{
		return nullopt;
	}
	uint8_t npub[crypto_aead_chacha20poly1305_ietf_NPUBBYTES];
	noiseNonce(nonce, npub);
	std::vector<uint8_t> out(size - NOISE_TAG_BYTES);
	unsigned long long outLen = 0;
	if (crypto_aead_chacha20poly1305_ietf_decrypt(out.data(), &outLen, nullptr, ciphertext, size, associatedData.data(), associatedData.size(), npub, key.data()) != 0)
	{
		return nullopt;
	}
	out.resize(static_cast<size_t>(outLen));
	return out;
}

// ---- the handshake -------------------------------------------------------------------------------

NoiseKKHandshake::NoiseKKHandshake(bool initiator, NoiseKeyPair const &localStatic_, NoiseKey const &remoteStatic_, std::vector<uint8_t> const &prologue)
	: isInitiator(initiator)
	, localStatic(localStatic_)
	, remoteStatic(remoteStatic_)
{
	static_assert(sizeof(noiseProtocolName) - 1 <= NOISE_HASH_BYTES, "The protocol name is used as the first hash");
	memcpy(hash.data(), noiseProtocolName, sizeof(noiseProtocolName) - 1);
	chainingKey = hash;
	mixHash(prologue.data(), prologue.size());
	// the pre-messages: the initiator's static key, then the responder's
	NoiseKey const &initiatorStatic = isInitiator ? localStatic.publicKey : remoteStatic;
	NoiseKey const &responderStatic = isInitiator ? remoteStatic : localStatic.publicKey;
	mixHash(initiatorStatic.data(), initiatorStatic.size());
	mixHash(responderStatic.data(), responderStatic.size());
}

NoiseKKHandshake::~NoiseKKHandshake()
{
	sodium_memzero(chainingKey.data(), chainingKey.size());
	sodium_memzero(cipherKey.data(), cipherKey.size());
}

void NoiseKKHandshake::setEphemeral(NoiseKey const &secret)
{
	localEphemeral = NoiseKeyPair::fromSecret(secret);
}

void NoiseKKHandshake::mixHash(uint8_t const *data, size_t size)
{
	hash = blake2b({{hash.data(), hash.size()}, {data, size}});
}

bool NoiseKKHandshake::mixKey(uint8_t const *inputKeyMaterial, size_t size)
{
	NoiseHash output1, output2;
	hkdf2(chainingKey, inputKeyMaterial, size, output1, output2);
	chainingKey = output1;
	memcpy(cipherKey.data(), output2.data(), cipherKey.size());
	hasCipherKey = true;
	nonce = 0;
	sodium_memzero(output1.data(), output1.size());
	sodium_memzero(output2.data(), output2.size());
	return true;
}

bool NoiseKKHandshake::mixDH(NoiseKey const &secret, NoiseKey const &publicKey)
{
	NoiseKey shared;
	// (fails on a low-order public key, which gives all zeros)
	if (crypto_scalarmult(shared.data(), secret.data(), publicKey.data()) != 0)
	{
		return false;
	}
	mixKey(shared.data(), shared.size());
	sodium_memzero(shared.data(), shared.size());
	return true;
}

std::vector<uint8_t> NoiseKKHandshake::encryptAndHash(std::vector<uint8_t> const &plaintext)
{
	std::vector<uint8_t> ciphertext = noiseEncrypt(cipherKey, nonce++, std::vector<uint8_t>(hash.begin(), hash.end()), plaintext.data(), plaintext.size());
	mixHash(ciphertext.data(), ciphertext.size());
	return ciphertext;
}

optional<std::vector<uint8_t>> NoiseKKHandshake::decryptAndHash(uint8_t const *ciphertext, size_t size)
{
	auto plaintext = noiseDecrypt(cipherKey, nonce, std::vector<uint8_t>(hash.begin(), hash.end()), ciphertext, size);
	if (!plaintext.has_value())
	{
		return nullopt;
	}
	++nonce;
	mixHash(ciphertext, size);
	return plaintext;
}

optional<std::vector<uint8_t>> NoiseKKHandshake::writeMessage(std::vector<uint8_t> const &payload)
{
	if (failed || step != (isInitiator ? 0 : 1))
	{
		return nullopt;
	}
	if (!localEphemeral.has_value())
	{
		localEphemeral = NoiseKeyPair::generate();
	}
	std::vector<uint8_t> message(localEphemeral->publicKey.begin(), localEphemeral->publicKey.end());
	mixHash(localEphemeral->publicKey.data(), localEphemeral->publicKey.size());
	bool ok;
	if (isInitiator)
	{
		ok = mixDH(localEphemeral->secret, remoteStatic)   // es
			&& mixDH(localStatic.secret, remoteStatic);     // ss
	}
	else
	{
		ok = mixDH(localEphemeral->secret, remoteEphemeral) // ee
			&& mixDH(localEphemeral->secret, remoteStatic); // se
	}
	if (!ok)
	{
		failed = true;
		return nullopt;
	}
	auto ciphertext = encryptAndHash(payload);
	message.insert(message.end(), ciphertext.begin(), ciphertext.end());
	++step;
	return message;
}

optional<std::vector<uint8_t>> NoiseKKHandshake::readMessage(std::vector<uint8_t> const &message)
{
	if (failed || step != (isInitiator ? 1 : 0) || message.size() < NOISE_KEY_BYTES + NOISE_TAG_BYTES)
	{
		return nullopt;
	}
	// (restored when the message doesn't check)
	const NoiseKey savedRemoteEphemeral = remoteEphemeral;
	auto savedChainingKey = chainingKey;
	const auto savedHash = hash;
	NoiseKey savedCipherKey = cipherKey;
	const bool savedHasCipherKey = hasCipherKey;
	const uint64_t savedNonce = nonce;
	memcpy(remoteEphemeral.data(), message.data(), NOISE_KEY_BYTES);
	mixHash(remoteEphemeral.data(), remoteEphemeral.size());
	bool ok;
	if (isInitiator)
	{
		ok = mixDH(localEphemeral->secret, remoteEphemeral) // ee
			&& mixDH(localStatic.secret, remoteEphemeral);  // se
	}
	else
	{
		ok = mixDH(localStatic.secret, remoteEphemeral)     // es
			&& mixDH(localStatic.secret, remoteStatic);     // ss
	}
	auto payload = ok ? decryptAndHash(message.data() + NOISE_KEY_BYTES, message.size() - NOISE_KEY_BYTES) : nullopt;
	if (!payload.has_value())
	{
		remoteEphemeral = savedRemoteEphemeral;
		chainingKey = savedChainingKey;
		hash = savedHash;
		cipherKey = savedCipherKey;
		hasCipherKey = savedHasCipherKey;
		nonce = savedNonce;
	}
	sodium_memzero(savedChainingKey.data(), savedChainingKey.size());
	sodium_memzero(savedCipherKey.data(), savedCipherKey.size());
	if (!payload.has_value())
	{
		return nullopt;
	}
	++step;
	return payload;
}

NoiseTransportKeys NoiseKKHandshake::split()
{
	NoiseTransportKeys keys;
	if (!complete() || failed)
	{
		return keys;
	}
	NoiseHash output1, output2;
	hkdf2(chainingKey, nullptr, 0, output1, output2);
	// the first key is for messages from the initiator
	memcpy((isInitiator ? keys.send : keys.receive).data(), output1.data(), NOISE_KEY_BYTES);
	memcpy((isInitiator ? keys.receive : keys.send).data(), output2.data(), NOISE_KEY_BYTES);
	keys.handshakeHash.assign(hash.begin(), hash.end());
	sodium_memzero(output1.data(), output1.size());
	sodium_memzero(output2.data(), output2.size());
	sodium_memzero(chainingKey.data(), chainingKey.size());
	failed = true;
	return keys;
}
