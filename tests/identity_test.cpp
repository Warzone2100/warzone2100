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

// Checks lib/framework/identity: the ID of known keys, mldsa-native against its own ML-DSA-65 vector, and signing
// and checking with every key.

#include "lib/framework/identity.h"
#include "lib/framework/wzapp.h"

#include <sodium.h>
#include <mldsa_native.h>

#include <cstdio>
#include <cstring>
#include <string>

// Stubs for the SDL-backend symbols framework/debug.cpp references (as in tests/framework_linktest.cpp)
bool wzIsFullscreen()
{
	return false;
}

bool wzChangeWindowMode(WINDOW_MODE, bool)
{
	return true;
}

void wzDisplayDialog(DialogType, const char*, const char*)
{
}

// Thread stubs for framework/background_tasks.cpp, which debug.cpp pulls in (no background task runs here)
WZ_THREAD* wzThreadCreate(int (*)(void*), void*, const char*)
{
	return nullptr;
}

int wzThreadJoin(WZ_THREAD*)
{
	return 0;
}

void wzThreadStart(WZ_THREAD*)
{
}

void wzThreadDetach(WZ_THREAD*)
{
}

static int failed = 0;

static void expect(bool ok, std::string const &what)
{
	if (!ok)
	{
		++failed;
		printf("FAIL %s\n", what.c_str());
	}
}

static std::string toHex(uint8_t const *data, size_t size)
{
	std::string out(size * 2 + 1, '\0');
	sodium_bin2hex(&out[0], out.size(), data, size);
	out.pop_back();
	return out;
}

static std::string sha256Hex(std::vector<uint8_t> const &bytes)
{
	uint8_t hash[crypto_hash_sha256_BYTES];
	crypto_hash_sha256(hash, bytes.data(), bytes.size());
	return toHex(hash, sizeof(hash));
}

static std::vector<uint8_t> fromHex(std::string const &hex)
{
	std::vector<uint8_t> out(hex.size() / 2);
	size_t len = 0;
	sodium_hex2bin(out.data(), out.size(), hex.c_str(), hex.size(), nullptr, &len, nullptr);
	out.resize(len);
	return out;
}

// The fake keys of the lobby brief's vector: they're only valid for the hash.
static std::vector<IdentityPublicKey> fakeKeys()
{
	std::vector<uint8_t> ed25519(32);
	for (size_t i = 0; i < ed25519.size(); ++i)
	{
		ed25519[i] = static_cast<uint8_t>(i + 1);
	}
	std::vector<uint8_t> mlDsa(1952);
	for (size_t i = 0; i < mlDsa.size(); ++i)
	{
		mlDsa[i] = static_cast<uint8_t>((7 * i + 3) % 256);
	}
	return { {IdentityAlgorithm::Ed25519, ed25519}, {IdentityAlgorithm::MlDsa65, mlDsa} };
}

static void testIdOfKnownKeys()
{
	auto keys = fakeKeys();
	expect(identityIdText(keys[0].bytes) == "AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyA=", "fake Ed25519 key text");
	expect(sha256Hex(keys[1].bytes) == "95b953982194adb7b5c29489011daa76e23eaace5e7134089124808cf97e8b00", "fake ML-DSA key hash");
	IdentityId id = identityIdOfKeys(keys);
	expect(id.size() == IDENTITY_ID_BYTES && id.back() == IDENTITY_ID_FORMAT, "the ID is 33 bytes ending in the format byte");
	expect(identityIdText(id) == "rzpsv+1UTvZKMnEK5Sn1DdvwNnVNc8fG0vfi4lrmL8QB", "ID of the fake keys");

	auto identity = Identity::fromPublicKeys(keys);
	expect(identity.has_value() && identity->idText() == identityIdText(id), "a public identity has the same ID");
	expect(identity.has_value() && identity->oldId() == keys[0].bytes, "the old ID is the Ed25519 key");
	expect(identity.has_value() && !identity->hasPrivate(), "a public identity has no private keys");

	auto parsed = identityIdFromText("rzpsv+1UTvZKMnEK5Sn1DdvwNnVNc8fG0vfi4lrmL8QB");
	expect(parsed.has_value() && parsed.value() == id, "an ID reads back from its text");
	auto old = identityIdFromText("AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyA=");
	expect(old.has_value() && isOldIdentityId(old.value()), "an old ID reads back from its text");
	expect(!identityIdFromText("rzpsv+1UTvZKMnEK5Sn1DdvwNnVNc8fG0vfi4lrmL8Q").has_value(), "43 characters isn't an ID");
	expect(!identityIdFromText("rzpsv+1UTvZKMnEK5Sn1DdvwNnVNc8fG0vfi4lrmL8QC").has_value(), "another format byte isn't an ID");
	expect(!identityIdFromText("AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyB=").has_value(), "non-canonical base64 isn't an old ID");

	expect(!Identity::fromPublicKeys({keys[0]}).has_value(), "one key isn't an identity");
	expect(!Identity::fromPublicKeys({keys[1], keys[0]}).has_value(), "keys out of order aren't an identity");
	auto shortKey = keys;
	shortKey[1].bytes.pop_back();
	expect(!Identity::fromPublicKeys(shortKey).has_value(), "a short key isn't an identity");
}

// mldsa-native's own ML-DSA-65 vector (examples/basic_deterministic in mldsa-native v2.1.0)
static void testMlDsaVector()
{
	auto seed = fromHex("934d60b35624d740b30a7f227af2ae7c678e4e04e13c5f509eade2b79aea77e2");
	std::vector<uint8_t> pk(MLDSA65_PUBLICKEYBYTES), sk(MLDSA65_SECRETKEYBYTES), sig(MLDSA65_BYTES);
	expect(wz2100_mldsa_keypair_internal(pk.data(), sk.data(), seed.data()) == 0, "ML-DSA-65 key generation");
	expect(sha256Hex(pk) == "b9918158309a18dc8a969009a9dd3fdac3128c297c080329b9188ecf07db6fe9", "ML-DSA-65 public key");
	expect(sha256Hex(sk) == "13ba3e12033bdddf09dda4b16565a7d548860444a9c214e5c812f0eeba1b2659", "ML-DSA-65 secret key");

	const std::string message = "This is a test message for ML-DSA digital signature algorithm!";
	const std::string context = "test_context_123";
	std::vector<uint8_t> prefix = { 0, static_cast<uint8_t>(context.size()) };
	prefix.insert(prefix.end(), context.begin(), context.end());
	expect(wz2100_mldsa_signature_internal(sig.data(), reinterpret_cast<uint8_t const *>(message.data()), message.size(),
		prefix.data(), prefix.size(), seed.data(), sk.data(), 0) == 0, "ML-DSA-65 signing");
	expect(sha256Hex(sig) == "cc531f1081f2721e5e8ae030f074f0a05e31700b7102c649ec2a00be9e92f335", "ML-DSA-65 signature");
	expect(wz2100_mldsa_verify(sig.data(), reinterpret_cast<uint8_t const *>(message.data()), message.size(),
		reinterpret_cast<uint8_t const *>(context.data()), context.size(), pk.data()) == 0, "ML-DSA-65 verification");
}

static void testSeeds()
{
	Identity::Seed edSeed, mlSeed;
	for (size_t i = 0; i < edSeed.size(); ++i)
	{
		edSeed[i] = static_cast<uint8_t>(i);
		mlSeed[i] = static_cast<uint8_t>(255 - i);
	}
	auto a = Identity::fromSeeds({ {IdentityAlgorithm::Ed25519, edSeed}, {IdentityAlgorithm::MlDsa65, mlSeed} });
	auto b = Identity::fromSeeds({ {IdentityAlgorithm::Ed25519, edSeed}, {IdentityAlgorithm::MlDsa65, mlSeed} });
	expect(a.has_value() && b.has_value() && a->id() == b->id(), "the same seeds give the same ID");
	expect(a.has_value() && a->hasPrivate() && a->seed(IdentityAlgorithm::MlDsa65) == mlSeed, "the seeds are kept");
	expect(a.has_value() && a->idText().size() == 44 && a->idText().back() == 'B', "the ID text is 44 characters ending in B");
	expect(a.has_value() && a->oldId().size() == 32 && identityIdText(a->oldId()).back() == '=', "the old ID ends in =");
	expect(!Identity::fromSeeds({ {IdentityAlgorithm::Ed25519, edSeed} }).has_value(), "one seed isn't an identity");
	expect(!Identity::fromSeeds({ {IdentityAlgorithm::MlDsa65, mlSeed}, {IdentityAlgorithm::Ed25519, edSeed} }).has_value(), "seeds out of order");
	if (!a.has_value())
	{
		return;
	}

	Identity rerolled = a->withNewKey(IdentityAlgorithm::MlDsa65);
	expect(rerolled.hasPrivate() && rerolled.id() != a->id(), "a new ML-DSA key gives a new ID");
	expect(rerolled.oldId() == a->oldId(), "a new ML-DSA key keeps the Ed25519 key");

	expect(a->continuedOldId().empty(), "a new identity carries on from no old ID");
	expect(a->setPreviousIds({a->oldId()}), "the old ID can be carried on from");
	expect(a->continuedOldId() == a->oldId(), "then it continues the old ID");
	expect(!a->setPreviousIds({b->id()}), "a 33-byte ID can't be carried on from");
	Identity other = Identity::generate();
	expect(!a->setPreviousIds({other.oldId()}), "someone else's old ID can't be carried on from");
	expect(a->previousIds().size() == 1, "a refused list leaves the old one");
	expect(a->withNewKey(IdentityAlgorithm::MlDsa65).previousIds().size() == 1, "a new ML-DSA key keeps the link");
	expect(a->withNewKey(IdentityAlgorithm::Ed25519).previousIds().empty(), "a new Ed25519 key loses the link");
	expect(a->withNewKey(IdentityAlgorithm::Ed25519).continuedOldId().empty(), "and continues no old ID");
}

static void testSigning()
{
	Identity identity = Identity::generate();
	Identity other = Identity::generate();
	expect(identity.hasPrivate() && identity.id() != other.id(), "two new identities differ");

	auto message = IdentityMessage("WZ:test:1").add(std::string("hello")).add(identity.id()).bytes();
	auto signatures = identity.sign(message);
	expect(signatures.size() == 2, "one signature per key");
	expect(identity.verify(signatures, message), "the signatures check");

	auto publicOnly = Identity::fromPublicKeys(identity.publicKeys());
	expect(publicOnly.has_value() && publicOnly->verify(signatures, message), "the signatures check with the public keys");
	expect(!other.verify(signatures, message), "the signatures don't check with another identity");

	auto changed = message;
	changed.back() ^= 1;
	expect(!identity.verify(signatures, changed), "a changed message fails");

	for (size_t i = 0; i < signatures.size(); ++i)
	{
		auto bad = signatures;
		bad[i].bytes[0] ^= 1;
		expect(!identity.verify(bad, message), std::string("a bad ") + identityAlgorithmName(bad[i].algorithm) + " signature fails");
		auto missing = signatures;
		missing.erase(missing.begin() + static_cast<ptrdiff_t>(i));
		expect(!identity.verify(missing, message), std::string("a missing ") + identityAlgorithmName(signatures[i].algorithm) + " signature fails");
		auto doubled = signatures;
		doubled[1 - i] = signatures[i];
		expect(!identity.verify(doubled, message), "two signatures from one algorithm fail");
	}
	auto extra = signatures;
	extra.push_back(signatures[0]);
	expect(!identity.verify(extra, message), "an extra signature fails");
	auto swapped = signatures;
	std::swap(swapped[0], swapped[1]);
	expect(identity.verify(swapped, message), "the signatures check in either order");

	// the messages a tag and lengths keep apart
	auto ab = IdentityMessage("WZ:test:1").add(std::string("ab")).add(std::string("c")).bytes();
	auto abc = IdentityMessage("WZ:test:1").add(std::string("a")).add(std::string("bc")).bytes();
	expect(ab != abc, "the fields carry their lengths");
	auto tagged = IdentityMessage("WZ:test:2").add(std::string("hello")).add(identity.id()).bytes();
	expect(!identity.verify(signatures, tagged), "a signature doesn't check under another tag");

	EcKey ed = identity.ed25519Key();
	expect(ed.hasPrivate() && ed.toBytes(EcKey::Public) == identity.oldId(), "the Ed25519 half as an EcKey");
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	if (sodium_init() < 0)
	{
		printf("FAIL libsodium\n");
		return 1;
	}
	testIdOfKnownKeys();
	testMlDsaVector();
	testSeeds();
	testSigning();
	if (failed)
	{
		printf("%d check(s) failed\n", failed);
		return 1;
	}
	printf("All identity checks passed\n");
	return 0;
}
