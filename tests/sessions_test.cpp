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
// Checks the room sessions: Noise KK against its published test vector, room certificates, slot binding,
// secured messages and blind commitments.

#include "lib/netplay/noisekk.h"
#include "lib/netplay/roomcert.h"
#include "lib/netplay/roomsession.h"
#include "lib/framework/wzapp.h"

#include <sodium.h>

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

static std::vector<uint8_t> fromHex(char const *hex)
{
	std::vector<uint8_t> out(strlen(hex) / 2);
	size_t len = 0;
	sodium_hex2bin(out.data(), out.size(), hex, strlen(hex), nullptr, &len, nullptr);
	out.resize(len);
	return out;
}

static NoiseKey keyFromHex(char const *hex)
{
	auto bytes = fromHex(hex);
	NoiseKey key = {};
	memcpy(key.data(), bytes.data(), std::min(bytes.size(), key.size()));
	return key;
}

/// Noise_KK_25519_ChaChaPoly_BLAKE2b from the cacophony test vectors
static void testNoiseVector()
{
	const auto prologue = fromHex("4a6f686e2047616c74");
	const auto initiatorStatic = NoiseKeyPair::fromSecret(keyFromHex("e61ef9919cde45dd5f82166404bd08e38bceb5dfdfded0a34c8df7ed542214d1"));
	const auto responderStatic = NoiseKeyPair::fromSecret(keyFromHex("4a3acbfdb163dec651dfa3194dece676d437029c62a408b4c5ea9114246e4893"));
	expect(responderStatic.publicKey == keyFromHex("31e0303fd6418d2f8c0e78b91f22e8caed0fbe48656dcf4767e4834f701b8f62"), "vector: responder static key");
	expect(initiatorStatic.publicKey == keyFromHex("6bc3822a2aa7f4e6981d6538692b3cdf3e6df9eea6ed269eb41d93c22757b75a"), "vector: initiator static key");

	NoiseKKHandshake initiator(true, initiatorStatic, responderStatic.publicKey, prologue);
	NoiseKKHandshake responder(false, responderStatic, initiatorStatic.publicKey, prologue);
	initiator.setEphemeral(keyFromHex("893e28b9dc6ca8d611ab664754b8ceb7bac5117349a4439a6b0569da977c464a"));
	responder.setEphemeral(keyFromHex("bbdb4cdbd309f1a1f2e1456967fe288cadd6f712d65dc7b7793d5e63da6b375b"));

	struct Message { char const *payload; char const *ciphertext; };
	static const Message messages[] = {
		{"4c756477696720766f6e204d69736573", "ca35def5ae56cec33dc2036731ab14896bc4c75dbb07a61f879f8e3afa4c7944f79a1d4b21fc3ea4a0c87213b8b4f0599d758682c26a3ae5e09195a3e742bc74"},
		{"4d757272617920526f746862617264", "95ebc60d2b1fa672c1f46a8aa265ef51bfe38e7ccb39ec5be34069f144808843e20b1bf85731f75d7e21b5d54baaa66341de4292c3d42571c1bd7e7f1abe38"},
		{"462e20412e20486179656b", "25bfaa58833b07cdd6af7c07f2c51daac681a8ac0a02dd373259bd"},
		{"4361726c204d656e676572", "ef586cff556dec8ef0053871ff0d4bf3f2c72e842487ec6d1da69f"},
		{"4a65616e2d426170746973746520536179", "3265d50513550a354425d0218ba1e5f25d4994ce8990e6964398dba5982dbcbd85"},
		{"457567656e2042f6686d20766f6e2042617765726b", "f11c02d5c3223d7b9281b52e1b134962b91bc3bfbd1646354dab9fc19b66bf6c1e0a6f431e"},
	};

	auto message1 = initiator.writeMessage(fromHex(messages[0].payload));
	expect(message1.has_value() && message1.value() == fromHex(messages[0].ciphertext), "vector: message 1");
	auto payload1 = message1.has_value() ? responder.readMessage(message1.value()) : nullopt;
	expect(payload1.has_value() && payload1.value() == fromHex(messages[0].payload), "vector: message 1 read");
	auto message2 = responder.writeMessage(fromHex(messages[1].payload));
	expect(message2.has_value() && message2.value() == fromHex(messages[1].ciphertext), "vector: message 2");
	auto payload2 = message2.has_value() ? initiator.readMessage(message2.value()) : nullopt;
	expect(payload2.has_value() && payload2.value() == fromHex(messages[1].payload), "vector: message 2 read");
	expect(initiator.complete() && responder.complete(), "vector: complete");

	NoiseTransportKeys initiatorKeys = initiator.split();
	NoiseTransportKeys responderKeys = responder.split();
	const auto handshakeHash = fromHex("76dbc866183c8ee7363dbf0ebab8d6355010245f9817aa78359818a03a052586d7e8b4bb2ae5622a1a61212df90af04bb2b2cc189ce0e819ba0c4970c9f71805");
	expect(initiatorKeys.handshakeHash == handshakeHash && responderKeys.handshakeHash == handshakeHash, "vector: handshake hash");
	expect(initiatorKeys.send == responderKeys.receive && initiatorKeys.receive == responderKeys.send, "vector: split keys");

	// transport messages alternate, starting with the initiator, each direction counting from 0
	uint64_t nonces[2] = {0, 0};
	for (size_t i = 2; i < sizeof(messages) / sizeof(messages[0]); ++i)
	{
		const bool fromInitiator = (i % 2) == 0;
		NoiseKey const &key = fromInitiator ? initiatorKeys.send : responderKeys.send;
		const auto payload = fromHex(messages[i].payload);
		const uint64_t nonce = nonces[fromInitiator ? 0 : 1]++;
		auto ciphertext = noiseEncrypt(key, nonce, {}, payload.data(), payload.size());
		expect(ciphertext == fromHex(messages[i].ciphertext), "vector: transport message " + std::to_string(i + 1));
		NoiseKey const &receiveKey = fromInitiator ? responderKeys.receive : initiatorKeys.receive;
		auto plaintext = noiseDecrypt(receiveKey, nonce, {}, ciphertext.data(), ciphertext.size());
		expect(plaintext.has_value() && plaintext.value() == payload, "vector: transport message read " + std::to_string(i + 1));
	}
}

/// A different prologue on each side fails the first message
static void testNoisePrologue()
{
	const auto a = NoiseKeyPair::generate();
	const auto b = NoiseKeyPair::generate();
	NoiseKKHandshake initiator(true, a, b.publicKey, {1, 2, 3});
	NoiseKKHandshake responder(false, b, a.publicKey, {1, 2, 4});
	auto message1 = initiator.writeMessage({});
	expect(message1.has_value() && !responder.readMessage(message1.value()).has_value(), "prologue: a different prologue fails");
	NoiseKKHandshake wrongKey(false, NoiseKeyPair::generate(), a.publicKey, {1, 2, 3});
	expect(!wrongKey.readMessage(message1.value()).has_value(), "prologue: another static key fails");
}

/// A reply that doesn't check leaves the handshake as it was, and the real reply then completes it
static void testNoiseStrayReply()
{
	const auto a = NoiseKeyPair::generate();
	const auto b = NoiseKeyPair::generate();
	NoiseKKHandshake earlierAttempt(true, a, b.publicKey, {1});
	auto earlierMessage1 = earlierAttempt.writeMessage({});
	NoiseKKHandshake initiator(true, a, b.publicKey, {1});
	auto message1 = initiator.writeMessage({});
	const auto hashAfterWrite = initiator.handshakeHash();
	NoiseKKHandshake responder(false, b, a.publicKey, {1});
	auto read1 = responder.readMessage(message1.value());
	expect(read1.has_value() && responder.handshakeHash() == hashAfterWrite, "stray reply: both sides hash message 1 alike");
	NoiseKKHandshake earlierResponder(false, b, a.publicKey, {1});
	earlierResponder.readMessage(earlierMessage1.value());
	auto strayReply = earlierResponder.writeMessage({});
	auto reply = responder.writeMessage({});
	expect(!initiator.readMessage(strayReply.value()).has_value(), "stray reply: a reply to an earlier attempt fails");
	expect(initiator.handshakeHash() == hashAfterWrite, "stray reply: the hash is unchanged");
	expect(initiator.readMessage(reply.value()).has_value() && initiator.complete(), "stray reply: the real reply completes");
	expect(initiator.handshakeHash() == responder.handshakeHash(), "stray reply: both sides end with the same hash");
}

/// A certificate reads back as made, and any change to it fails
static void testRoomCertificate()
{
	const Identity identity = Identity::generate();
	const NoiseKeyPair roomKey = NoiseKeyPair::generate();
	RoomProfile profile;
	profile.name = "Commander \xc3\x9c";
	profile.played = 12;
	profile.wins = 7;
	profile.losses = 5;
	profile.kills = 300;
	profile.score = 4567;
	const RoomCertHash hostCertificate = roomCertificateHash({1, 2, 3});
	auto bytes = makeRoomCertificate(identity, roomKey.publicKey, hostCertificate, profile, 0x5);
	expect(!bytes.empty() && bytes.size() <= ROOM_CERT_MAX_BYTES, "certificate: made");
	auto cert = readRoomCertificate(bytes);
	expect(cert.has_value(), "certificate: reads");
	if (cert.has_value())
	{
		expect(cert->identity.id() == identity.id() && !cert->identity.hasPrivate(), "certificate: identity");
		expect(cert->roomKey == roomKey.publicKey, "certificate: room key");
		expect(cert->hostCertificate == hostCertificate && !roomCertificateIsHosts(cert.value()), "certificate: host certificate hash");
		expect(cert->profile.name == profile.name && cert->profile.played == 12 && cert->profile.wins == 7 && cert->profile.losses == 5
			&& cert->profile.kills == 300 && cert->profile.score == 4567, "certificate: profile");
		expect(cert->capabilities == 0x5 && cert->suite == ROOM_CERT_SUITE, "certificate: suite and capabilities");
	}

	auto trailing = bytes;
	trailing.push_back(0);
	expect(!readRoomCertificate(trailing).has_value(), "certificate: trailing byte fails");
	auto truncated = bytes;
	truncated.pop_back();
	expect(!readRoomCertificate(truncated).has_value(), "certificate: truncated fails");
	bool anyChangeRead = false;
	for (size_t i = 0; i < bytes.size(); i += 97)
	{
		auto changed = bytes;
		changed[i] ^= 0x01;
		anyChangeRead = anyChangeRead || readRoomCertificate(changed).has_value();
	}
	expect(!anyChangeRead, "certificate: every changed byte fails");

	// previous IDs must be the identity's own old ID
	Identity continued = identity;
	expect(continued.setPreviousIds({identity.oldId()}), "certificate: old ID continues");
	auto continuedCert = readRoomCertificate(makeRoomCertificate(continued, roomKey.publicKey, RoomCertHash(), profile));
	expect(continuedCert.has_value() && continuedCert->identity.previousIds().size() == 1
		&& continuedCert->identity.previousIds().front() == identity.oldId(), "certificate: previous IDs");
	expect(continuedCert.has_value() && roomCertificateIsHosts(continuedCert.value()), "certificate: zeros mark the host's own");

	RoomProfile badName = profile;
	badName.name = "tab\tname";
	expect(makeRoomCertificate(identity, roomKey.publicKey, hostCertificate, badName).empty(), "certificate: control character refused");
	badName.name = std::string(ROOM_CERT_MAX_NAME_BYTES + 1, 'a');
	expect(makeRoomCertificate(identity, roomKey.publicKey, hostCertificate, badName).empty(), "certificate: long name refused");
	expect(!roomProfileNameIsValid("\xc0\xaf") && !roomProfileNameIsValid("\xed\xa0\x80"), "certificate: overlong and surrogate UTF-8 refused");
	expect(makeRoomCertificate(Identity::fromPublicKeys(identity.publicKeys()).value(), roomKey.publicKey, hostCertificate, profile).empty(),
		"certificate: needs the private keys");
}

/// A room signature checks only for its own identity and message, and needs the private keys
static void testRoomSignature()
{
	const Identity identity = Identity::generate();
	IdentityMessage message("WZ:test:1");
	message.add(std::vector<uint8_t>{1, 2, 3});
	auto signature = makeRoomSignature(identity, message);
	expect(!signature.empty() && signature.size() <= ROOM_SIGNATURE_MAX_BYTES, "signature: made");
	const Identity publicOnly = Identity::fromPublicKeys(identity.publicKeys()).value();
	expect(checkRoomSignature(publicOnly, message, signature), "signature: checks");
	IdentityMessage otherMessage("WZ:test:1");
	otherMessage.add(std::vector<uint8_t>{1, 2, 4});
	expect(!checkRoomSignature(publicOnly, otherMessage, signature), "signature: another message fails");
	IdentityMessage otherTag("WZ:test:2");
	otherTag.add(std::vector<uint8_t>{1, 2, 3});
	expect(!checkRoomSignature(publicOnly, otherTag, signature), "signature: another tag fails");
	expect(!checkRoomSignature(Identity::generate(), message, signature), "signature: another identity fails");
	auto trailing = signature;
	trailing.push_back(0);
	expect(!checkRoomSignature(publicOnly, message, trailing), "signature: trailing byte fails");
	auto changed = signature;
	changed[changed.size() / 2] ^= 0x01;
	expect(!checkRoomSignature(publicOnly, message, changed), "signature: a changed byte fails");
	expect(makeRoomSignature(publicOnly, message).empty(), "signature: needs the private keys");
}

/// Runs a handshake where each side has its own view of the slots, and gives both sides' keys when it completes
static bool runHandshake(NoiseKeyPair const &a, NoiseKeyPair const &b, std::vector<uint8_t> const &prologueA, std::vector<uint8_t> const &prologueB,
	optional<NoiseTransportKeys> *keysA = nullptr, optional<NoiseTransportKeys> *keysB = nullptr)
{
	NoiseKKHandshake initiator(true, a, b.publicKey, prologueA);
	NoiseKKHandshake responder(false, b, a.publicKey, prologueB);
	auto message1 = initiator.writeMessage({});
	auto payload1 = message1.has_value() ? responder.readMessage(message1.value()) : nullopt;
	auto message2 = payload1.has_value() ? responder.writeMessage({}) : nullopt;
	auto payload2 = message2.has_value() ? initiator.readMessage(message2.value()) : nullopt;
	if (!payload2.has_value())
	{
		return false;
	}
	if (keysA)
	{
		keysA->emplace();
		auto split = initiator.split();
		(*keysA)->send = split.send;
		(*keysA)->receive = split.receive;
	}
	if (keysB)
	{
		keysB->emplace();
		auto split = responder.split();
		(*keysB)->send = split.send;
		(*keysB)->receive = split.receive;
	}
	return true;
}

/// A handshake only completes when both sides agree on both players' slots
static void testSlotBinding()
{
	const auto a = NoiseKeyPair::generate();
	const auto b = NoiseKeyPair::generate();
	const std::vector<uint8_t> idA(33, 1), idB(33, 2), host(33, 3);
	expect(runHandshake(a, b, roomSessionPrologue(idA, idB, host, 3, 5, {}), roomSessionPrologue(idA, idB, host, 3, 5, {})), "slots: same slots complete");
	expect(!runHandshake(a, b, roomSessionPrologue(idA, idB, host, 3, 5, {}), roomSessionPrologue(idA, idB, host, 4, 5, {})), "slots: a different initiator slot fails");
	expect(!runHandshake(a, b, roomSessionPrologue(idA, idB, host, 3, 5, {}), roomSessionPrologue(idA, idB, host, 3, 6, {})), "slots: a different responder slot fails");
	expect(!runHandshake(a, b, roomSessionPrologue(idA, idB, host, 3, 5, {}), roomSessionPrologue(idA, idB, idB, 3, 5, {})), "slots: a different host fails");
	expect(!runHandshake(a, b, roomSessionPrologue(idA, idB, host, ROOM_SESSION_NO_SLOT, 0, {9}), roomSessionPrologue(idA, idB, host, ROOM_SESSION_NO_SLOT, 0, {8})),
		"slots: another join challenge fails");
}

/// Secured messages: padding, counters, replays and a changed type
static void testSecuredMessages()
{
	const auto a = NoiseKeyPair::generate();
	const auto b = NoiseKeyPair::generate();
	const auto prologue = roomSessionPrologue({1}, {2}, {3}, 0, 1, {});
	optional<NoiseTransportKeys> keysA, keysB;
	expect(runHandshake(a, b, prologue, prologue, &keysA, &keysB), "secured: handshake");
	if (!keysA.has_value() || !keysB.has_value())
	{
		return;
	}
	SecuredChannel channelA(keysA.value());
	SecuredChannel channelB(keysB.value());
	const std::vector<uint8_t> shortPayload = {1, 2, 3};
	const std::vector<uint8_t> longPayload(60, 7);
	auto message1 = channelA.seal(42, shortPayload.data(), shortPayload.size(), 64);
	auto message2 = channelA.seal(42, longPayload.data(), longPayload.size(), 64);
	expect(message1.size() == securedMessageSize(64) && message2.size() == securedMessageSize(64), "secured: padded to one size");
	expect(channelA.seal(42, longPayload.data(), longPayload.size(), 32).empty(), "secured: a payload too long is refused");

	auto changedType = message1;
	changedType[0] = 43;
	expect(!channelB.open(changedType.data(), changedType.size()).has_value(), "secured: a changed type fails");
	auto opened1 = channelB.open(message1.data(), message1.size());
	expect(opened1.has_value() && opened1->first == 42 && opened1->second == shortPayload, "secured: opens");
	expect(!channelB.open(message1.data(), message1.size()).has_value(), "secured: a replay fails");
	auto message3 = channelA.seal(42, shortPayload.data(), shortPayload.size(), 64);
	auto opened3 = channelB.open(message3.data(), message3.size());
	expect(opened3.has_value(), "secured: a later counter opens");
	expect(!channelB.open(message2.data(), message2.size()).has_value(), "secured: an earlier counter fails");
	auto reply = channelB.seal(7, shortPayload.data(), shortPayload.size(), 64);
	expect(channelA.open(reply.data(), reply.size()).has_value(), "secured: the other direction opens");
	expect(!channelB.open(reply.data(), reply.size()).has_value(), "secured: a message doesn't open in its own direction");
}

/// A commitment matches only its own salt and certificate
static void testBlindCommitment()
{
	BlindSalt salt;
	randombytes_buf(salt.data(), salt.size());
	const std::vector<uint8_t> cert = {1, 2, 3, 4};
	const auto commitment = roomSessionBlindCommitment(salt, cert);
	expect(commitment == roomSessionBlindCommitment(salt, cert), "blind: commitment repeats");
	BlindSalt otherSalt = salt;
	otherSalt[0] ^= 1;
	expect(commitment != roomSessionBlindCommitment(otherSalt, cert), "blind: another salt differs");
	expect(commitment != roomSessionBlindCommitment(salt, {1, 2, 3, 5}), "blind: another certificate differs");
}

int main()
{
	if (sodium_init() < 0)
	{
		printf("FAIL sodium_init\n");
		return 1;
	}
	testNoiseVector();
	testNoisePrologue();
	testNoiseStrayReply();
	testRoomCertificate();
	testRoomSignature();
	testSlotBinding();
	testSecuredMessages();
	testBlindCommitment();
	if (failed)
	{
		printf("%d session checks failed\n", failed);
		return 1;
	}
	printf("All session checks passed\n");
	return 0;
}
