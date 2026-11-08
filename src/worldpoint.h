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

#ifndef __INCLUDED_SRC_WORLDPOINT_H__
#define __INCLUDED_SRC_WORLDPOINT_H__

#include "lib/framework/vector.h"

#include <nonstd/optional.hpp>

/// A point in the 3D view: where it is on screen, and the ground under it
class WorldPoint
{
public:
	/// The point at a screen position (logical pixels), with the ground under it from the last drawn frame
	static WorldPoint at(Vector2i screen);
	/// The pointer, with the ground the frame picked for it
	static WorldPoint pointer();

	Vector2i screen() const { return screenPos; }
	/// None when no terrain is drawn under the point (ex. the sky)
	const nonstd::optional<Vector2i> &ground() const { return groundPos; }
	nonstd::optional<Vector2i> tile() const;

private:
	WorldPoint(Vector2i screen, nonstd::optional<Vector2i> ground)
		: screenPos(screen), groundPos(ground)
	{ }

	Vector2i screenPos;
	nonstd::optional<Vector2i> groundPos;
};

#endif // __INCLUDED_SRC_WORLDPOINT_H__
