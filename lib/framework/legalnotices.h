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
 *  The license texts built into the game (with LF line endings), and answers that show a build has them.
 *
 *  An answer is a BLAKE2b-256 hash, keyed with a challenge, of:
 *  - "WZ:legal-notices:1" and a zero byte
 *  - the purpose
 *  - each notice's name and text, in order
 *
 *  The purpose, names and texts each follow their length (4 bytes, big-endian).
 */

#ifndef __INCLUDED_LIB_FRAMEWORK_LEGALNOTICES_H__
#define __INCLUDED_LIB_FRAMEWORK_LEGALNOTICES_H__

#include <cstddef>
#include <cstdint>
#include <vector>

#define LEGAL_NOTICES_ANSWER_BYTES	32

struct LegalNotice
{
	const char *name;    ///< file name
	const char *text;    ///< zero-terminated
	size_t size;         ///< without the terminator
};

std::vector<LegalNotice> const &legalNotices();

/// What an answer is for, and the challenge it's keyed with
enum class LegalNoticesPurpose
{
	Join,          ///< joiner to host: the join handshake's hash after the joiner's message
	JoinReply,     ///< host to joiner: the join handshake's hash after the host's message
	Lobby,         ///< to the lobby: the SHA-256 of the signed message so far
};

/// Empty if \p challenge isn't 32 or 64 bytes
std::vector<uint8_t> legalNoticesAnswer(LegalNoticesPurpose purpose, std::vector<uint8_t> const &challenge);
/// (for tests)
std::vector<uint8_t> legalNoticesAnswer(LegalNoticesPurpose purpose, std::vector<uint8_t> const &challenge, std::vector<LegalNotice> const &notices);
bool checkLegalNoticesAnswer(LegalNoticesPurpose purpose, std::vector<uint8_t> const &challenge, std::vector<uint8_t> const &answer);

#endif // __INCLUDED_LIB_FRAMEWORK_LEGALNOTICES_H__
