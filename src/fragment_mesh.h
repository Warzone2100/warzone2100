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
/** @file fragment_mesh.h
 * Cutting a model's surface into solid chunks, without the GPU or the game: subdivide the triangles,
 * group them around seeds spread over the surface, and close each group into a slab with some thickness.
 *
 * A triangle (a, b, c) faces along cross(c - a, b - a), as model polygons do (pie_SurfaceNormal3fv()), which is into the model.
 * Normals here point out of it, as a model file's do.
 */

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

struct FragmentTriangle
{
	std::array<uint32_t, 3> corner = {}; ///< Indices into FragmentMesh::points
	std::array<glm::vec2, 3> uv = {};
	uint32_t source = 0;                 ///< The model polygon it came from
	/// The normal at each corner, from the model file, or zero for the face's (see fragmentNormal())
	std::array<glm::vec3, 3> normal = {};
	/// The normal of the surface whose texture each corner shows, where that is not its own:
	/// a slab's back and sides show its front's. Zero elsewhere (see fragmentShownNormal()).
	std::array<glm::vec3, 3> shown = {};
};

struct FragmentMesh
{
	std::vector<glm::vec3> points;
	std::vector<FragmentTriangle> triangles;
};

/// The direction a triangle faces, with the length of twice its area
glm::vec3 fragmentFacing(const FragmentMesh& mesh, const FragmentTriangle& triangle);

/// The surface area
float fragmentArea(const FragmentMesh& mesh);

/// The normal at a corner: its own, or the face's. Zero for a triangle with no area and no normals.
glm::vec3 fragmentNormal(const FragmentMesh& mesh, const FragmentTriangle& triangle, int corner);

/// The normal of the surface whose texture a corner shows
glm::vec3 fragmentShownNormal(const FragmentMesh& mesh, const FragmentTriangle& triangle, int corner);

/// Halves every edge longer than `maxEdge` until none is. Triangles that share an edge share its midpoint,
/// so a closed surface stays closed. Normals at the midpoints are between those at the ends.
FragmentMesh fragmentSubdivide(const FragmentMesh& mesh, float maxEdge);

/// Groups the triangles around `count` seeds spread over the surface by farthest-point sampling,
/// each going to the seed nearest its centroid. No group is empty.
std::vector<std::vector<uint32_t>> fragmentClusters(const FragmentMesh& mesh, size_t count);

/// The triangles in `group`, with only the points they use
FragmentMesh fragmentPatch(const FragmentMesh& mesh, const std::vector<uint32_t>& group);

/// Fewer triangles for the same patch: down to `targetTriangles` if that keeps it within `maxError` (in model units) of
/// where it was, otherwise as few as that allows. Texture coordinates and normals count as part of where it was, so the
/// texture stays put, and texture or normal seams stay where they are. Its outline may move, within the error.
FragmentMesh fragmentSimplify(const FragmentMesh& patch, size_t targetTriangles, float maxError);

/// Closes a patch into a solid slab: a copy pushed `thickness` in along the point normals, facing the other way,
/// joined to the patch along its open edges. Side walls stretch the edge's texture across the thickness.
/// The back and sides take the face's normals, and show the front's (see FragmentTriangle::shown).
FragmentMesh fragmentThicken(const FragmentMesh& patch, float thickness);
