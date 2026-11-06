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
 *  Splits the text of a PIE model file into the lines the loader parses.
 */

#pragma once

#include <algorithm>
#include <string>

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
