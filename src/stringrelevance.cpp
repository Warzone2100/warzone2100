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

#include "stringrelevance.h"

#include "lib/framework/wzstring.h"

#include <algorithm>
#include <vector>

int stringRelevance(std::string const &string, std::string const &search)
{
	WzString str = WzString::fromUtf8(string).normalized(WzString::NormalizationForm_KD);
	WzString sea = WzString::fromUtf8(search).normalized(WzString::NormalizationForm_KD);
	size_t strDim = static_cast<size_t>(str.size()) + 1;
	size_t seaDim = static_cast<size_t>(sea.size()) + 1;

	if (strDim > 10000 || seaDim > 10000 || strDim * seaDim > 100000)
	{
		return 0;
	}

	std::vector<unsigned> scores(strDim * seaDim);
	for (int sum = 0; sum <= str.size() + sea.size(); ++sum)
		for (int iStr = std::max(0, sum - sea.size()); iStr <= std::min(str.size(), sum - 0); ++iStr)
		{
			int iSea = sum - iStr;
			unsigned score = 0;
			if (iStr > 0 && iSea > 0)
			{
				score = (scores[iStr - 1 + (iSea - 1) * strDim] + 1) | 1;
				WzString::WzUniCodepointRef a = str[iStr - 1], b = sea[iSea - 1];
				if (a == b)
				{
					score += 100;
				}
				else if (a.value().caseFolded() == b.value().caseFolded())
				{
					score += 80;
				}
			}
			if (iStr > 0)
			{
				score = std::max(score, scores[iStr - 1 + iSea * strDim] & ~1);
			}
			if (iSea > 0)
			{
				score = std::max(score, scores[iStr + (iSea - 1) * strDim] & ~1);
			}
			scores[iStr + iSea * strDim] = score;
		}

	return scores[str.size() + sea.size() * strDim];
}
