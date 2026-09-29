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
 *  Checks for names that people see (see displayname.h).
 */

#include "displayname.h"
#include "frame.h"

#include <utf8proc/utf8proc.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdlib>
#include <cstring>

#include "displayname_data.inc"

using ScriptSet = std::bitset<256>;

// MARK: - Code points

/// Code points in visible categories that render as blank cells
static bool isBlankGlyph(uint32_t cp)
{
	switch (cp)
	{
		case 0x115F:  // HANGUL CHOSEONG FILLER
		case 0x1160:  // HANGUL JUNGSEONG FILLER
		case 0x3164:  // HANGUL FILLER
		case 0xFFA0:  // HALFWIDTH HANGUL FILLER
		case 0x2800:  // BRAILLE PATTERN BLANK
		case 0xFFFC:  // OBJECT REPLACEMENT CHARACTER
		case 0x1D159: // MUSICAL SYMBOL NULL NOTEHEAD
		case 0x16FE4: // KHITAN SMALL SCRIPT FILLER
			return true;
		default:
			return false;
	}
}

static bool isNoncharacter(uint32_t cp)
{
	return (cp >= 0xFDD0 && cp <= 0xFDEF) || (cp & 0xFFFE) == 0xFFFE;
}

static utf8proc_category_t categoryOf(uint32_t cp)
{
	return utf8proc_category(static_cast<utf8proc_int32_t>(cp));
}

/// A nonspacing or enclosing mark, which stacks on the character before it
static bool isStackingMark(uint32_t cp)
{
	auto category = categoryOf(cp);
	return category == UTF8PROC_CATEGORY_MN || category == UTF8PROC_CATEGORY_ME;
}

static bool isSpacingMark(uint32_t cp)
{
	return categoryOf(cp) == UTF8PROC_CATEGORY_MC;
}

/// ASCII punctuation (and symbols) that removeWildcards() replaces
static bool isLimitedAsciiPunctuation(uint32_t cp)
{
	if (cp >= 0x80 || cp <= 0x20 || cp == 0x7F)
	{
		return false;
	}
	const char c = static_cast<char>(cp);
	return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		|| c == '-' || c == '+' || c == '[' || c == ']' || c == '_');
}

static bool classifyCodepoint(uint32_t cp, const DisplayNameLimits &limits, DisplayNameProblem &out)
{
	if (cp == ' ')
	{
		return false;
	}
	if (limits.limitAsciiPunctuation && isLimitedAsciiPunctuation(cp))
	{
		out = DisplayNameProblem::Punctuation;
		return true;
	}
	switch (categoryOf(cp))
	{
		case UTF8PROC_CATEGORY_CC: out = DisplayNameProblem::ControlChar; return true;
		case UTF8PROC_CATEGORY_CF: out = DisplayNameProblem::FormatChar; return true;
		default: break;
	}
	if (isBlankGlyph(cp))
	{
		out = DisplayNameProblem::BlankGlyph;
		return true;
	}
	if (utf8proc_get_property(static_cast<utf8proc_int32_t>(cp))->ignorable) // Default_Ignorable_Code_Point
	{
		out = DisplayNameProblem::DefaultIgnorable;
		return true;
	}
	switch (categoryOf(cp))
	{
		case UTF8PROC_CATEGORY_ZS:
		case UTF8PROC_CATEGORY_ZL:
		case UTF8PROC_CATEGORY_ZP: out = DisplayNameProblem::NonASCIISpace; return true;
		case UTF8PROC_CATEGORY_CO: out = DisplayNameProblem::PrivateUse; return true;
		case UTF8PROC_CATEGORY_CS:
		case UTF8PROC_CATEGORY_CN: out = DisplayNameProblem::Unassigned; return true;
		default: break;
	}
	if (isNoncharacter(cp))
	{
		out = DisplayNameProblem::Unassigned;
		return true;
	}
	if (cp == 0xFFFD)
	{
		out = DisplayNameProblem::ReplacementChar;
		return true;
	}
	return false;
}

static bool isDisallowed(uint32_t cp, const DisplayNameLimits &limits)
{
	DisplayNameProblem unused;
	return classifyCodepoint(cp, limits, unused);
}

/// Decodes the code point at \p pos, or returns 0 for invalid UTF-8
static size_t decodeAt(const std::string &text, size_t pos, uint32_t &cp)
{
	utf8proc_int32_t value = -1;
	auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data()) + pos, static_cast<utf8proc_ssize_t>(text.size() - pos), &value);
	if (n <= 0 || value < 0)
	{
		return 0;
	}
	cp = static_cast<uint32_t>(value);
	return static_cast<size_t>(n);
}

static std::vector<uint32_t> decodeValid(const std::string &text)
{
	std::vector<uint32_t> out;
	out.reserve(text.size());
	for (size_t pos = 0; pos < text.size();)
	{
		uint32_t cp = 0;
		size_t n = decodeAt(text, pos, cp);
		if (n == 0)
		{
			++pos;
			continue;
		}
		out.push_back(cp);
		pos += n;
	}
	return out;
}

static void appendUtf8(std::string &out, uint32_t cp)
{
	utf8proc_uint8_t bytes[4];
	auto n = utf8proc_encode_char(static_cast<utf8proc_int32_t>(cp), bytes);
	out.append(reinterpret_cast<const char *>(bytes), static_cast<size_t>(n));
}

/// \p text mapped by utf8proc with \p options, or \p text as it is if utf8proc refuses it
static std::string utf8procMap(const std::string &text, int options)
{
	utf8proc_uint8_t *mapped = nullptr;
	auto n = utf8proc_map(reinterpret_cast<const utf8proc_uint8_t *>(text.data()), static_cast<utf8proc_ssize_t>(text.size()), &mapped, static_cast<utf8proc_option_t>(options));
	if (n < 0 || mapped == nullptr)
	{
		free(mapped);
		return text;
	}
	std::string out(reinterpret_cast<const char *>(mapped), static_cast<size_t>(n));
	free(mapped);
	return out;
}

static std::string toNFC(const std::string &text)
{
	return utf8procMap(text, UTF8PROC_STABLE | UTF8PROC_COMPOSE);
}

// MARK: - Scripts

/// The code point's Script_Extensions, with Common and Inherited as every script, and Han, Hiragana, Katakana,
/// Hangul and Bopomofo augmented as UTS #39 has them
static ScriptSet augmentedScripts(uint32_t cp)
{
	using namespace displayname_data;
	auto range = std::upper_bound(std::begin(scriptRanges), std::end(scriptRanges), cp, [](uint32_t value, const ScriptRange &r) {
		return value < r.first;
	});
	ScriptSet set;
	if (range == std::begin(scriptRanges))
	{
		return set;
	}
	const uint16_t index = std::prev(range)->set;
	for (uint16_t i = scriptSetOffsets[index]; i < scriptSetOffsets[index + 1]; ++i)
	{
		const uint8_t script = scriptSetData[i];
		if (script == SCRIPT_ZYYY || script == SCRIPT_ZINH)
		{
			return ScriptSet().set();
		}
		set.set(script);
		if (script == SCRIPT_HANI)
		{
			set.set(SCRIPT_HANB).set(SCRIPT_JPAN).set(SCRIPT_KORE);
		}
		else if (script == SCRIPT_HIRA || script == SCRIPT_KANA)
		{
			set.set(SCRIPT_JPAN);
		}
		else if (script == SCRIPT_HANG)
		{
			set.set(SCRIPT_KORE);
		}
		else if (script == SCRIPT_BOPO)
		{
			set.set(SCRIPT_HANB);
		}
	}
	return set;
}

/// UTS #39's Moderately Restrictive level, without its identifier profile
static bool scriptsMixAllowed(const std::vector<uint32_t> &cps)
{
	using namespace displayname_data;
	if (std::all_of(cps.begin(), cps.end(), [](uint32_t cp) { return cp < 0x80; }))
	{
		return true;
	}
	ScriptSet resolved = ScriptSet().set();
	ScriptSet resolvedWithoutLatin = ScriptSet().set();
	for (uint32_t cp : cps)
	{
		const ScriptSet scripts = augmentedScripts(cp);
		resolved &= scripts;
		if (!scripts.test(SCRIPT_LATN))
		{
			resolvedWithoutLatin &= scripts;
		}
	}
	// (a single script, or Latin with Han and Kana, Han and Bopomofo, or Han and Hangul)
	if (resolved.any() || resolvedWithoutLatin.test(SCRIPT_HANB) || resolvedWithoutLatin.test(SCRIPT_JPAN) || resolvedWithoutLatin.test(SCRIPT_KORE))
	{
		return true;
	}
	// (or Latin with one other script, other than Cyrillic, Greek and Cherokee)
	return resolvedWithoutLatin.any() && !resolvedWithoutLatin.test(SCRIPT_CYRL) && !resolvedWithoutLatin.test(SCRIPT_GREK)
		&& !resolvedWithoutLatin.test(SCRIPT_CHER);
}

// MARK: - Checking

std::vector<DisplayNameProblem> checkDisplayName(const std::string &name, const DisplayNameLimits &limits)
{
	std::vector<DisplayNameProblem> problems;
	auto add = [&problems](DisplayNameProblem p) {
		if (std::find(problems.begin(), problems.end(), p) == problems.end())
		{
			problems.push_back(p);
		}
	};

	if (name.empty())
	{
		add(DisplayNameProblem::Empty);
		return problems;
	}
	if (name.size() > limits.maxBytes)
	{
		add(DisplayNameProblem::TooLong);
	}

	bool valid = true;
	size_t chars = 0, visible = 0, marks = 0;
	int64_t prev = -1;
	for (size_t pos = 0; pos < name.size();)
	{
		uint32_t cp = 0;
		const size_t n = decodeAt(name, pos, cp);
		if (n == 0)
		{
			add(DisplayNameProblem::InvalidUTF8);
			valid = false;
			pos += 1;
			prev = 0xFFFD;
			marks = 0;
			++chars;
			continue;
		}
		pos += n;

		DisplayNameProblem problem;
		const bool disallowed = classifyCodepoint(cp, limits, problem);
		if (disallowed)
		{
			add(problem);
		}

		if (isStackingMark(cp))
		{
			++marks;
			if (prev == -1 || prev == ' ')
			{
				add(DisplayNameProblem::OrphanMark);
			}
			else if (marks > limits.maxStackedMarks)
			{
				add(DisplayNameProblem::TooManyMarks);
			}
		}
		else
		{
			if (isSpacingMark(cp) && (prev == -1 || prev == ' '))
			{
				add(DisplayNameProblem::OrphanMark);
			}
			marks = 0;
			++chars;
			if (cp != ' ' && !disallowed)
			{
				++visible;
			}
		}
		if (cp == ' ' && prev == ' ')
		{
			add(DisplayNameProblem::RepeatedSpace);
		}
		prev = cp;
	}

	if (name.front() == ' ')
	{
		add(DisplayNameProblem::LeadingSpace);
	}
	if (name.size() > 1 && prev == ' ')
	{
		add(DisplayNameProblem::TrailingSpace);
	}
	if (chars > limits.maxChars)
	{
		add(DisplayNameProblem::TooLong);
	}
	if (visible == 0)
	{
		add(DisplayNameProblem::TooFewVisible);
	}
	if (valid && toNFC(name) != name)
	{
		add(DisplayNameProblem::NotNormalized);
	}
	if (valid && limits.limitScripts && !scriptsMixAllowed(decodeValid(name)))
	{
		add(DisplayNameProblem::MixedScripts);
	}
	return problems;
}

// MARK: - Sanitizing

/// One pass: drops invalid bytes and refused code points, then normalizes, then drops leading, trailing and
/// repeated spaces and orphan or excess marks, and cuts to the limits
static std::string sanitizeOnce(const std::string &name, const DisplayNameLimits &limits)
{
	std::string kept;
	kept.reserve(name.size());
	for (uint32_t cp : decodeValid(name))
	{
		if (limits.limitAsciiPunctuation && isLimitedAsciiPunctuation(cp))
		{
			cp = '_';
		}
		if (!isDisallowed(cp, limits))
		{
			appendUtf8(kept, cp);
		}
	}
	kept = toNFC(kept);

	std::string out;
	size_t chars = 0, marks = 0, visible = 0;
	int64_t prev = -1;
	for (size_t pos = 0; pos < kept.size();)
	{
		uint32_t cp = 0;
		const size_t n = decodeAt(kept, pos, cp);
		if (n == 0)
		{
			++pos;
			continue;
		}
		const char *src = kept.data() + pos;
		pos += n;

		if (cp == ' ' && (prev == -1 || prev == ' '))
		{
			continue;
		}
		const bool mark = isStackingMark(cp);
		if ((mark || isSpacingMark(cp)) && (prev == -1 || prev == ' '))
		{
			continue;
		}
		if (mark && marks >= limits.maxStackedMarks)
		{
			continue;
		}
		if (!mark && chars >= limits.maxChars)
		{
			break;
		}
		if (out.size() + n > limits.maxBytes)
		{
			break;
		}
		out.append(src, n);
		if (mark)
		{
			++marks;
		}
		else
		{
			marks = 0;
			++chars;
			if (cp != ' ')
			{
				++visible;
			}
		}
		prev = cp;
	}
	while (!out.empty() && out.back() == ' ')
	{
		out.pop_back();
	}
	if (visible == 0)
	{
		out.clear();
	}
	return out;
}

std::string sanitizeDisplayName(const std::string &name, const DisplayNameLimits &limits)
{
	// (dropping a mark can let the marks after it compose, so this repeats until nothing changes)
	std::string out = sanitizeOnce(name, limits);
	for (int pass = 0; pass < 8; ++pass)
	{
		std::string next = sanitizeOnce(out, limits);
		if (next == out)
		{
			return out;
		}
		out = std::move(next);
	}
	ASSERT(false, "Sanitizing a name didn't settle");
	return std::string();
}

// MARK: - Matching

/// UTS #39's skeleton: NFD, each confusable replaced with its prototype, then NFD again
static std::string skeleton(const std::string &text)
{
	using namespace displayname_data;
	const std::string decomposed = utf8procMap(text, UTF8PROC_STABLE | UTF8PROC_DECOMPOSE);
	std::string mapped;
	mapped.reserve(decomposed.size());
	for (uint32_t cp : decodeValid(decomposed))
	{
		auto it = std::lower_bound(std::begin(confusables), std::end(confusables), cp, [](const Confusable &c, uint32_t value) {
			return c.cp < value;
		});
		if (it != std::end(confusables) && it->cp == cp)
		{
			mapped.append(reinterpret_cast<const char *>(confusableTargets) + it->offset, it->length);
		}
		else
		{
			appendUtf8(mapped, cp);
		}
	}
	return utf8procMap(mapped, UTF8PROC_STABLE | UTF8PROC_DECOMPOSE);
}

/// The keys two names share if they look alike.
/// The first takes the skeleton before folding case too, as some capitals only look like Latin ones
/// (ex. Cyrillic В), and the second folds case first, as the skeletons of some capitals and their small letters
/// differ (ex. Cyrillic В and в).
static std::array<std::string, 2> matchKeys(const std::string &name)
{
	const std::string compatible = utf8procMap(name, UTF8PROC_STABLE | UTF8PROC_COMPOSE | UTF8PROC_COMPAT);
	const int fold = UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD;
	return {skeleton(utf8procMap(skeleton(compatible), fold)), skeleton(utf8procMap(compatible, fold))};
}

bool displayNamesLookAlike(const std::string &a, const std::string &b)
{
	const auto keysA = matchKeys(a);
	const auto keysB = matchKeys(b);
	return keysA[0] == keysB[0] || keysA[1] == keysB[1];
}

// MARK: - Text

const char *displayNameProblemToString(DisplayNameProblem problem)
{
	switch (problem)
	{
		case DisplayNameProblem::Empty: return _("The name is empty.");
		case DisplayNameProblem::TooLong: return _("The name is too long.");
		case DisplayNameProblem::InvalidUTF8: return _("The name isn't valid text.");
		case DisplayNameProblem::NotNormalized: return _("The name isn't in its normal form.");
		case DisplayNameProblem::ControlChar: return _("The name has a control character.");
		case DisplayNameProblem::FormatChar: return _("The name has an invisible formatting character.");
		case DisplayNameProblem::DefaultIgnorable: return _("The name has an invisible character.");
		case DisplayNameProblem::BlankGlyph: return _("The name has a blank-looking character.");
		case DisplayNameProblem::NonASCIISpace: return _("The name has a space other than a plain space.");
		case DisplayNameProblem::PrivateUse: return _("The name has a private-use character.");
		case DisplayNameProblem::Unassigned: return _("The name has an unassigned character.");
		case DisplayNameProblem::ReplacementChar: return _("The name has a replacement character (\xEF\xBF\xBD).");
		case DisplayNameProblem::Punctuation: return _("The name has punctuation other than - + [ ] _");
		case DisplayNameProblem::LeadingSpace: return _("The name starts with a space.");
		case DisplayNameProblem::TrailingSpace: return _("The name ends with a space.");
		case DisplayNameProblem::RepeatedSpace: return _("The name has two spaces in a row.");
		case DisplayNameProblem::OrphanMark: return _("The name has an accent or mark with no letter before it.");
		case DisplayNameProblem::TooManyMarks: return _("The name has too many accents or marks on one letter.");
		case DisplayNameProblem::TooFewVisible: return _("The name has no visible characters.");
		case DisplayNameProblem::MixedScripts: return _("The name mixes alphabets, such as Latin with Cyrillic.");
	}
	return "";
}

const char *displayNameUnicodeVersion()
{
	return DISPLAYNAME_UNICODE_VERSION;
}
