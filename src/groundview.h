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

/**
 * @file
 * What the camera shows of the ground: the tiles in view, and the lines of sight to it.
 */

#ifndef __INCLUDED_SRC_GROUNDVIEW_H__
#define __INCLUDED_SRC_GROUNDVIEW_H__

#include "lib/framework/vector.h"
#include <glm/glm.hpp>
#include <nonstd/optional.hpp>

#include <functional>

/// A rectangle of map tiles, from min to max (both included)
struct TileRange
{
	Vector2i min = Vector2i(0, 0);
	Vector2i max = Vector2i(-1, -1);

	bool contains(int32_t x, int32_t y) const
	{
		return x >= min.x && y >= min.y && x <= max.x && y <= max.y;
	}
	/// This rectangle with a border of some tiles added
	TileRange expanded(int32_t tiles) const
	{
		return {min - Vector2i(tiles, tiles), max + Vector2i(tiles, tiles)};
	}
	/// The part of this rectangle that is also in another one
	TileRange clippedTo(const TileRange &other) const
	{
		return {glm::max(min, other.min), glm::min(max, other.max)};
	}
};

/// The line of sight through a screen position, from the near plane to the far plane.
/// Points are in map coordinates: x and y on the map, and the height as z.
struct SightLine
{
	/// The surface height of a tile's top left corner. Asked for corners off the map too.
	using TileHeightFunction = std::function<int32_t (int32_t tileX, int32_t tileY)>;
	/// Called with a tile, and where the line enters and leaves it. Returns true to stop.
	using TileVisitor = std::function<bool (const Vector2i &tile, double enter, double leave)>;

	glm::dvec3 from;
	glm::dvec3 along;

	/// The point at a position along the line (from 0 to 1)
	glm::dvec3 at(double t) const
	{
		return from + t * along;
	}
	/// Visits the tiles that the line crosses between the two heights, the nearest first
	void visitTiles(const TileRange &tiles, double minHeight, double maxHeight, const TileVisitor &visit) const;
	/// The nearest ground on the line, within some tiles. None if the line meets no ground there.
	nonstd::optional<Vector2i> findGround(const TileRange &tiles, double minHeight, double maxHeight, const TileHeightFunction &heightOf) const;
};

/// The camera's view of the ground.
/// Points are in map coordinates: x and y on the map, and the height as z.
class GroundView
{
public:
	GroundView() = default;
	/// viewProjection takes positions of the 3D scene (x, height, -y) relative to `origin` on the map
	GroundView(const glm::mat4 &viewProjection, const Vector2i &origin);

	/// The smallest range with every tile that has something between the two heights in view
	TileRange tilesInView(double minHeight, double maxHeight) const;

	/// The line of sight through a screen position (from -1 to 1, with y up)
	SightLine lineOfSight(double screenX, double screenY) const;

private:
	/// The point at a screen position and depth (from -1 at the near plane to 1 at the far plane)
	glm::dvec3 unproject(double screenX, double screenY, double depth) const;

	glm::dmat4 inverse = glm::dmat4(1.);
	glm::dvec2 origin = glm::dvec2(0., 0.);
};

#endif // __INCLUDED_SRC_GROUNDVIEW_H__
