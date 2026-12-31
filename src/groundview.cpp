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

#include "groundview.h"

#include <wzmaplib/map.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

GroundView::GroundView(const glm::mat4 &viewProjection, const Vector2i &origin)
	: inverse(glm::inverse(glm::dmat4(viewProjection)))
	, origin(origin)
{ }

glm::dvec3 GroundView::unproject(double screenX, double screenY, double depth) const
{
	const glm::dvec4 p = inverse * glm::dvec4(screenX, screenY, depth, 1.);
	// The scene's z is the map's y, negated
	return glm::dvec3(origin.x + p.x / p.w, origin.y - p.z / p.w, p.y / p.w);
}

SightLine GroundView::lineOfSight(double screenX, double screenY) const
{
	const glm::dvec3 from = unproject(screenX, screenY, -1.);
	return {from, unproject(screenX, screenY, 1.) - from};
}

TileRange GroundView::tilesInView(double minHeight, double maxHeight) const
{
	std::array<glm::dvec3, 8> corners;
	for (int i = 0; i < 8; ++i)
	{
		corners[i] = unproject((i & 1) ? 1. : -1., (i & 2) ? 1. : -1., (i & 4) ? 1. : -1.);
	}

	// The part of the view between the heights is a convex solid, and all of its corners are on the view's 12 edges
	glm::dvec2 low(std::numeric_limits<double>::max());
	glm::dvec2 high(std::numeric_limits<double>::lowest());
	for (int i = 0; i < 8; ++i)
	{
		for (int axis = 1; axis < 8; axis <<= 1)
		{
			if (i & axis)
			{
				continue; // each edge once
			}
			const glm::dvec3 &a = corners[i];
			const glm::dvec3 &b = corners[i | axis];
			if (std::max(a.z, b.z) < minHeight || std::min(a.z, b.z) > maxHeight)
			{
				continue;
			}
			for (const double height : {a.z, b.z})
			{
				const double t = (a.z != b.z) ? (std::min(std::max(height, minHeight), maxHeight) - a.z) / (b.z - a.z) : 0.;
				const glm::dvec2 p = glm::dvec2(a) + t * (glm::dvec2(b) - glm::dvec2(a));
				low = glm::min(low, p);
				high = glm::max(high, p);
			}
		}
	}
	if (low.x > high.x)
	{
		return {}; // none in view
	}
	return {Vector2i(glm::floor(low / static_cast<double>(TILE_UNITS))), Vector2i(glm::floor(high / static_cast<double>(TILE_UNITS)))};
}

namespace
{

/// A tile's surface as map_Height() has it: four triangles that meet at the center
struct TileSurface
{
	double topLeft, topRight, bottomLeft, bottomRight;

	double center() const
	{
		return (topLeft + topRight + bottomLeft + bottomRight) / 4.;
	}
	double highest() const
	{
		return std::max(std::max(topLeft, topRight), std::max(bottomLeft, bottomRight));
	}
	/// The height at a position on the tile (from 0 to 1)
	double at(double x, double y) const
	{
		// The triangle's edge that is on the tile's border, how far along it, and how far from it (0.5 at the center)
		double start, end, along, inwards;
		if (y > x)
		{
			const bool left = y < 1. - x;
			start = (left) ? topLeft : bottomLeft;
			end = (left) ? bottomLeft : bottomRight;
			along = (left) ? y : x;
			inwards = (left) ? x : 1. - y;
		}
		else
		{
			const bool right = x > 1. - y;
			start = (right) ? topRight : topLeft;
			end = (right) ? bottomRight : topRight;
			along = (right) ? y : x;
			inwards = (right) ? 1. - x : y;
		}
		return start * (1. - along - inwards) + end * (along - inwards) + center() * 2. * inwards;
	}
};

} // namespace

void SightLine::visitTiles(const TileRange &tiles, double minHeight, double maxHeight, const TileVisitor &visit) const
{
	// The part of the line that is over the tiles, and between the heights
	double start = 0., end = 1.;
	const glm::dvec3 low(world_coord(tiles.min.x), world_coord(tiles.min.y), minHeight);
	const glm::dvec3 high(world_coord(tiles.max.x + 1), world_coord(tiles.max.y + 1), maxHeight);
	for (int axis = 0; axis < 3; ++axis)
	{
		if (along[axis] == 0.)
		{
			if (from[axis] < low[axis] || from[axis] > high[axis])
			{
				return;
			}
			continue;
		}
		const double a = (low[axis] - from[axis]) / along[axis];
		const double b = (high[axis] - from[axis]) / along[axis];
		start = std::max(start, std::min(a, b));
		end = std::min(end, std::max(a, b));
	}
	if (!(start < end))
	{
		return;
	}

	Vector2i tile = glm::clamp(Vector2i(glm::floor(glm::dvec2(at(start)) / static_cast<double>(TILE_UNITS))), tiles.min, tiles.max);
	Vector2i step(0, 0);
	glm::dvec2 next(std::numeric_limits<double>::infinity()); // where the line leaves the tile
	glm::dvec2 perTile(0.);
	for (int axis = 0; axis < 2; ++axis)
	{
		if (along[axis] != 0.)
		{
			step[axis] = (along[axis] > 0.) ? 1 : -1;
			next[axis] = (world_coord(tile[axis] + ((step[axis] > 0) ? 1 : 0)) - from[axis]) / along[axis];
			perTile[axis] = TILE_UNITS / std::abs(along[axis]);
		}
	}

	for (double t = start; t < end && tiles.contains(tile.x, tile.y);)
	{
		const double leave = std::max(t, std::min(end, std::min(next.x, next.y)));
		if (visit(tile, t, leave))
		{
			return;
		}
		t = leave;
		const int axis = (next.x < next.y) ? 0 : 1;
		if (step[axis] == 0)
		{
			return;
		}
		tile[axis] += step[axis];
		next[axis] += perTile[axis];
	}
}

nonstd::optional<Vector2i> SightLine::findGround(const TileRange &tiles, double minHeight, double maxHeight,
                                                const TileHeightFunction &heightOf) const
{
	nonstd::optional<Vector2i> ground;
	bool above = false; // only ground that is seen from above counts
	double lastT = 0., lastGap = 0.;
	visitTiles(tiles, minHeight, maxHeight, [&](const Vector2i &tile, double enter, double leave) {
		const TileSurface surface {
			static_cast<double>(heightOf(tile.x, tile.y)), static_cast<double>(heightOf(tile.x + 1, tile.y)),
			static_cast<double>(heightOf(tile.x, tile.y + 1)), static_cast<double>(heightOf(tile.x + 1, tile.y + 1))
		};
		if (std::min(at(enter).z, at(leave).z) > surface.highest())
		{
			above = true;
			lastT = leave;
			lastGap = 0.;
			return false;
		}

		const glm::dvec2 corner(world_coord(tile.x), world_coord(tile.y));
		// The surface is flat between the points where the line crosses the tile's diagonals
		std::array<double, 4> stops = {enter, leave, leave, leave};
		const glm::dvec2 p = glm::dvec2(at(enter)) - corner;
		const double diagonals[2][2] = {{p.x - p.y, along.x - along.y}, {p.x + p.y - TILE_UNITS, along.x + along.y}};
		for (int i = 0; i < 2; ++i)
		{
			const double crossing = (diagonals[i][1] != 0.) ? enter - diagonals[i][0] / diagonals[i][1] : enter;
			stops[i + 1] = std::min(std::max(crossing, enter), leave);
		}
		std::sort(stops.begin(), stops.end());
		for (const double stop : stops)
		{
			const glm::dvec3 q = at(stop);
			const glm::dvec2 onTile = glm::clamp((glm::dvec2(q) - corner) / static_cast<double>(TILE_UNITS), glm::dvec2(0.), glm::dvec2(1.));
			const double gap = q.z - surface.at(onTile.x, onTile.y);
			if (above && gap <= 0.)
			{
				const double hit = (lastGap > 0.) ? lastT + (stop - lastT) * lastGap / (lastGap - gap) : stop;
				ground = Vector2i(glm::floor(glm::dvec2(at(hit))));
				return true;
			}
			above = gap > 0.;
			lastT = stop;
			lastGap = gap;
		}
		return false;
	});
	return ground;
}
