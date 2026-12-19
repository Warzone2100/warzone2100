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
 *  Starred ("favorite") maps, kept in favoriteMaps.json in the config folder as favoriteStructures.json is
 *  (user data, not in the cache database, which is pruned).
 *
 *  Each record holds the map's display name and its package hash when known, and a map is starred if either matches.
 *  The name links the sources: built-in and random maps never have a hash,
 *  installed custom maps get one once the hash scan reaches them, and online entries always have one.
 *  Main thread only.
 */

#ifndef __INCLUDED_SRC_MAPFAVORITES_H__
#define __INCLUDED_SRC_MAPFAVORITES_H__

#include "lib/framework/wzstring.h"

#include <string>

// hashHex may be empty (matches by name only). Loads the file on the first call.
bool mapFavorites_isStarred(const WzString& displayName, const std::string& hashHex);

// Stars or unstars a map, and saves at once. Starring records the name and the hash (if given),
// and unstarring removes every record matching either.
void mapFavorites_setStarred(const WzString& displayName, const std::string& hashHex, bool starred);

// Fills in the hash on records starred by this name that have none
// (a record with a hash keeps it, as the installed copy may be another version of the map)
void mapFavorites_recordHashForName(const WzString& displayName, const std::string& hashHex);

#endif // __INCLUDED_SRC_MAPFAVORITES_H__
