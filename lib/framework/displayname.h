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
 *  Checks for names that people see: player names, aliases and game names.
 *
 *  A name is valid UTF-8 in NFC, with no control, formatting, invisible, blank-looking, private-use or
 *  unassigned code points, no space other than U+0020 (and none leading, trailing or doubled), and at least one
 *  visible character. Its limits can also hold ASCII punctuation to what removeWildcards() leaves, and hold mixed
 *  scripts to UTS #39's Moderately Restrictive level (so "Вuddy", Cyrillic with Latin, is refused).
 *
 *  displayNamesLookAlike() compares names ignoring case, compatibility forms and UTS #39 confusables.
 *
 *  The script and confusable data come from the same Unicode version as utf8proc (see displayname_data.inc).
 */

#ifndef __INCLUDED_LIB_FRAMEWORK_DISPLAYNAME_H__
#define __INCLUDED_LIB_FRAMEWORK_DISPLAYNAME_H__

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class DisplayNameProblem
{
	Empty,
	TooLong,
	InvalidUTF8,
	NotNormalized,
	ControlChar,
	FormatChar,
	DefaultIgnorable,
	BlankGlyph,
	NonASCIISpace,
	PrivateUse,
	Unassigned,
	ReplacementChar,
	Punctuation,
	LeadingSpace,
	TrailingSpace,
	RepeatedSpace,
	OrphanMark,
	TooManyMarks,
	TooFewVisible,
	MixedScripts,
};

struct DisplayNameLimits
{
	size_t maxBytes;
	size_t maxChars;              ///< characters, not counting nonspacing and enclosing marks
	size_t maxStackedMarks;       ///< nonspacing and enclosing marks on one character
	bool limitAsciiPunctuation;   ///< only - + [ ] _ among ASCII punctuation, as removeWildcards() leaves
	bool limitScripts;            ///< scripts mixed only as UTS #39's Moderately Restrictive level allows
};

#define MAX_PLAYER_NAME_BYTES	63
#define MAX_PLAYER_NAME_CHARS	15

static constexpr DisplayNameLimits PLAYER_NAME_LIMITS = {MAX_PLAYER_NAME_BYTES, MAX_PLAYER_NAME_CHARS, 3, true, true};

/// Every problem \p name has, each once, in the order found (empty for a valid name)
std::vector<DisplayNameProblem> checkDisplayName(const std::string &name, const DisplayNameLimits &limits);

/// \p name with what checkDisplayName() refuses dropped (or, for ASCII punctuation, replaced with '_'), cut to the
/// limits at a character boundary, and in NFC. Empty if nothing visible is left.
/// NOTE: Mixed scripts are left as they are, as there's no telling which script was meant.
std::string sanitizeDisplayName(const std::string &name, const DisplayNameLimits &limits);

/// Whether two names look alike (ex. "Buddy", "BUDDY", "Вuddy" and "Ｂｕｄｄｙ", or "Вася" and "ВАСЯ")
bool displayNamesLookAlike(const std::string &a, const std::string &b);

/// The problem, translated, for showing beside a name field
const char *displayNameProblemToString(DisplayNameProblem problem);

/// The Unicode version of the script and confusable data
const char *displayNameUnicodeVersion();

inline std::vector<DisplayNameProblem> checkPlayerName(const std::string &name)
{
	return checkDisplayName(name, PLAYER_NAME_LIMITS);
}

inline bool playerNameIsValid(const std::string &name)
{
	return checkDisplayName(name, PLAYER_NAME_LIMITS).empty();
}

inline std::string sanitizePlayerName(const std::string &name)
{
	return sanitizeDisplayName(name, PLAYER_NAME_LIMITS);
}

#endif // __INCLUDED_LIB_FRAMEWORK_DISPLAYNAME_H__
