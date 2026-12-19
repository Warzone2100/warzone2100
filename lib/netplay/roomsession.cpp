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
 *  Room session messages (see roomsession.h).
 */

#include "roomsession.h"
#include "lib/framework/identity.h"

#include <sodium.h>

#include <algorithm>

std::vector<uint8_t> roomSessionPrologue(std::vector<uint8_t> const &initiatorId, std::vector<uint8_t> const &responderId, std::vector<uint8_t> const &hostId,
	uint8_t initiatorSlot, uint8_t responderSlot, std::vector<uint8_t> const &joinChallenge)
{
	IdentityMessage prologue("WZ:noise-kk:1");
	prologue.add(initiatorId).add(responderId).add(hostId);
	prologue.add(&initiatorSlot, 1).add(&responderSlot, 1);
	prologue.add(joinChallenge);
	return prologue.bytes();
}

BlindCommitment roomSessionBlindCommitment(BlindSalt const &salt, std::vector<uint8_t> const &certificate)
{
	IdentityMessage message("WZ:blind-commit:1");
	message.add(salt.data(), salt.size()).add(certificate);
	BlindCommitment out;
	crypto_hash_sha256(out.data(), message.bytes().data(), message.bytes().size());
	return out;
}

IdentityMessage roomSessionJoinMessage(std::vector<uint8_t> const &handshakeHash)
{
	IdentityMessage message("WZ:room-join:1");
	message.add(handshakeHash);
	return message;
}

IdentityMessage roomSessionJoinReplyMessage(std::vector<uint8_t> const &handshakeHash)
{
	IdentityMessage message("WZ:room-join-reply:1");
	message.add(handshakeHash);
	return message;
}

IdentityMessage roomSessionPairConfirmMessage(std::vector<uint8_t> const &handshakeHash, uint8_t signerSlot)
{
	IdentityMessage message("WZ:pair-confirm:1");
	message.add(handshakeHash).add(&signerSlot, 1);
	return message;
}

IdentityMessage roomSessionBlindSessionsMessage(std::vector<uint8_t> const &handshakeHashes)
{
	IdentityMessage message("WZ:blind-sessions:1");
	message.add(handshakeHashes);
	return message;
}

static std::vector<uint8_t> securedHeader(uint8_t type, uint64_t counter)
{
	std::vector<uint8_t> header;
	header.push_back(type);
	for (int shift = 56; shift >= 0; shift -= 8)
	{
		header.push_back(static_cast<uint8_t>(counter >> shift));
	}
	return header;
}

SecuredChannel::SecuredChannel(NoiseTransportKeys const &keys)
	: hash(keys.handshakeHash)
	, sendKey(keys.send)
	, receiveKey(keys.receive)
{ }

SecuredChannel::~SecuredChannel()
{
	sodium_memzero(sendKey.data(), sendKey.size());
	sodium_memzero(receiveKey.data(), receiveKey.size());
}

std::vector<uint8_t> SecuredChannel::seal(uint8_t type, uint8_t const *payload, size_t size, size_t paddedSize)
{
	if (paddedSize < 2 || size > paddedSize - 2 || size > UINT16_MAX || sendCounter == UINT64_MAX)
	{
		return {};
	}
	std::vector<uint8_t> plaintext(paddedSize, 0);
	plaintext[0] = static_cast<uint8_t>(size >> 8);
	plaintext[1] = static_cast<uint8_t>(size);
	std::copy(payload, payload + size, plaintext.begin() + 2);
	const uint64_t counter = sendCounter++;
	std::vector<uint8_t> message = securedHeader(type, counter);
	auto ciphertext = noiseEncrypt(sendKey, counter, message, plaintext.data(), plaintext.size());
	message.insert(message.end(), ciphertext.begin(), ciphertext.end());
	return message;
}

optional<std::pair<uint8_t, std::vector<uint8_t>>> SecuredChannel::open(uint8_t const *message, size_t size)
{
	if (size < ROOM_SESSION_HEADER_BYTES + 2 + NOISE_TAG_BYTES)
	{
		return nullopt;
	}
	const uint8_t type = message[0];
	uint64_t counter = 0;
	for (size_t i = 1; i < ROOM_SESSION_HEADER_BYTES; ++i)
	{
		counter = (counter << 8) | message[i];
	}
	if (lastReceived.has_value() && counter <= lastReceived.value())
	{
		return nullopt;
	}
	auto plaintext = noiseDecrypt(receiveKey, counter, securedHeader(type, counter), message + ROOM_SESSION_HEADER_BYTES, size - ROOM_SESSION_HEADER_BYTES);
	if (!plaintext.has_value())
	{
		return nullopt;
	}
	const size_t payloadSize = (static_cast<size_t>((*plaintext)[0]) << 8) | (*plaintext)[1];
	if (payloadSize > plaintext->size() - 2
		|| std::any_of(plaintext->begin() + 2 + static_cast<ptrdiff_t>(payloadSize), plaintext->end(), [](uint8_t b) { return b != 0; }))
	{
		return nullopt;
	}
	lastReceived = counter;
	std::vector<uint8_t> payload(plaintext->begin() + 2, plaintext->begin() + 2 + static_cast<ptrdiff_t>(payloadSize));
	sodium_memzero(plaintext->data(), plaintext->size());
	return std::make_pair(type, std::move(payload));
}
