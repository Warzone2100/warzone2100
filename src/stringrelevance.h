// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/** \file
 *  Fuzzy search-relevance scoring for filtering/ordering lists by a search string.
 */

#ifndef __INCLUDED_SRC_STRINGRELEVANCE_H__
#define __INCLUDED_SRC_STRINGRELEVANCE_H__

#include <string>

// Scores how well `search` matches `string` (longest-common-subsequence style,
// case- and normalization-insensitive, exact-case matches score slightly higher).
// Higher is more relevant - only meaningful for ordering results of the same search.
int stringRelevance(std::string const &string, std::string const &search);

#endif // __INCLUDED_SRC_STRINGRELEVANCE_H__
