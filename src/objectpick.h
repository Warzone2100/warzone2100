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
 *  Which droid, structure or feature is at a point in the 3D view (the cursor, or a touch).
 *
 *  A ray from the camera through the point is tested against the triangles of the models as they were last drawn,
 *  and the nearest hit wins.
 *  If it hits none, a droid whose models are within a few pixels is picked,
 *  and then whatever occupies the tile under the point.
 *
 *  Display only: it never affects the game state.
 */

#pragma once

#include "lib/framework/vector.h"

struct BASE_OBJECT;
struct DROID;
class WorldPoint;

/// Call before a frame's droids are drawn
void objectPickNewFrame();
/// Call for each droid that is drawn, with the position it is drawn at
void objectPickAddDroid(DROID *psDroid, const Position &pos);

/// The droid, structure or feature at a point in the 3D view, or nullptr.
/// Blueprints are not included. Computed at most once per frame and point.
BASE_OBJECT *objectPickAt(const WorldPoint &at);
