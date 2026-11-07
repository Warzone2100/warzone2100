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
 *  Splits the text of a PIE model file into the lines the loader parses, and reads the numbers in them.
 */

#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <system_error>

#include <fast_float/fast_float.h>

struct IMD_Line
{
	std::string lineContents;
	const char *pNextLineBegin = nullptr; // a pointer to the data after this line (including past any newline characters)

	void reset()
	{
		lineContents.clear();
		pNextLineBegin = nullptr;
	}
};

/// Read the next line from [pFileData, FileDataEnd) into output.
///
/// A '#' starts a comment, which runs to the end of the line and is left out of lineContents.
/// Lines that hold nothing but spaces, tabs and a comment are skipped, as are empty lines.
/// Returns false when no line with content is left.
inline bool imdGetNextLine(const char *pFileData, const char *FileDataEnd, IMD_Line &output)
{
	output.reset();
	if (pFileData == nullptr)
	{
		return false;
	}
	const auto isNewline = [](char c) { return c == '\n' || c == '\r'; };
	const auto isContent = [](char c) { return c != ' ' && c != '\t'; };

	for (const char *pLineBegin = pFileData; pLineBegin != FileDataEnd;)
	{
		const char *pLineEnd = std::find_if(pLineBegin, FileDataEnd, isNewline);
		const char *pNextLineBegin = std::find_if_not(pLineEnd, FileDataEnd, isNewline);
		const char *pContentEnd = std::find(pLineBegin, pLineEnd, '#');
		if (std::any_of(pLineBegin, pContentEnd, isContent))
		{
			output.lineContents.assign(pLineBegin, pContentEnd);
			output.pNextLineBegin = pNextLineBegin;
			return true;
		}
		pLineBegin = pNextLineBegin;
	}
	return false;
}

/// Reads the numbers on one line of a PIE file in turn, like sscanf's %f, %u, %d and %x.
///
/// Numbers are parsed by fast_float, so each float is the nearest one to the decimal number,
/// on every platform and in every locale.
/// Like sscanf, it skips spaces and tabs before a number, and accepts a leading '+' and, for hex, a "0x".
/// Unlike sscanf, it rejects NaN, infinity and numbers too large for their type.
class IMD_LineFields
{
public:
	explicit IMD_LineFields(const std::string &line)
	: m_pos(line.data())
	, m_end(line.data() + line.size())
	{ }
	/// Holds pointers into the line, so the line must outlive it.
	explicit IMD_LineFields(std::string &&line) = delete;

	bool readFloat(float &value)
	{
		const char *start = numberStart();
		float result = 0.f;
		const auto parsed = fast_float::from_chars(start, m_end, result);
		// out of range is accepted only for numbers that underflow to zero (as strtof does), not for ones that overflow
		if ((parsed.ec != std::errc() && parsed.ec != std::errc::result_out_of_range) || !std::isfinite(result))
		{
			return false;
		}
		value = result;
		m_pos = parsed.ptr;
		return true;
	}

	bool readUnsigned(uint32_t &value)
	{
		return readInteger(numberStart(), value, 10);
	}

	bool readInt(int &value)
	{
		return readInteger(numberStart(), value, 10);
	}

	bool readHex(uint32_t &value)
	{
		const char *start = numberStart();
		if (m_end - start > 2 && start[0] == '0' && (start[1] == 'x' || start[1] == 'X') && std::isxdigit(static_cast<unsigned char>(start[2])))
		{
			start += 2;
		}
		return readInteger(start, value, 16);
	}

private:
	/// Past any spaces and tabs, and past a '+' sign (which from_chars doesn't accept).
	const char *numberStart()
	{
		while (m_pos != m_end && (*m_pos == ' ' || *m_pos == '\t'))
		{
			++m_pos;
		}
		if (m_end - m_pos > 1 && m_pos[0] == '+' && m_pos[1] != '+' && m_pos[1] != '-')
		{
			return m_pos + 1;
		}
		return m_pos;
	}

	template <typename T>
	bool readInteger(const char *start, T &value, int base)
	{
		T result = 0;
		const auto parsed = fast_float::from_chars(start, m_end, result, base);
		if (parsed.ec != std::errc())
		{
			return false;
		}
		value = result;
		m_pos = parsed.ptr;
		return true;
	}

	const char *m_pos;
	const char *m_end;
};
