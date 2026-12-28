// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2024-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

#pragma once

#include <array>
#include <glm/glm.hpp>
#include <algorithm>

/// Axis aligned, in world space
struct BoundingBox
{
	glm::vec3 minimum = glm::vec3(0.f);
	glm::vec3 maximum = glm::vec3(0.f);
};

/// Axis aligned extent of a clip space bounding box
struct ClipSpaceBounds
{
	glm::vec3 minimum = glm::vec3(0.f);
	glm::vec3 maximum = glm::vec3(0.f);
};

struct BoundingSphere
{
	glm::vec3 center = glm::vec3(0.f);
	float radius = 0.f;
};

/// The space within range of the apex and within the half angle of the direction.
struct Cone
{
	glm::vec3 apex = glm::vec3(0.f);
	glm::vec3 direction = glm::vec3(0.f, 0.f, 1.f); ///< unit length
	float range = 0.f;
	float cosHalfAngle = -1.f; ///< -1 for a whole sphere
};

BoundingSphere boundingSphereOfCone(const Cone& cone);
BoundingBox boundingBoxOfCone(const Cone& cone);

/// True if no part of the sphere is inside the cone, whose half angle has to be under 90 degrees.
/// (It may still be false for a sphere just outside the apex or the rim.)
bool sphereOutsideCone(const Cone& cone, const glm::vec3& center, float radius);

/// The four side planes of a view and the plane through the eye, with unit normals that point into the view.
using ViewPlanes = std::array<glm::vec4, 5>;

ViewPlanes viewPlanesOfMatrix(const glm::mat4& worldViewProjectionMatrix);

/// True if the sphere is wholly outside one of the planes.
bool sphereOutsideView(const ViewPlanes& planes, const glm::vec3& center, float radius);

/// Project a world space bounding box and return its axis aligned clip space extent.
/// A corner at or behind the eye plane has no meaningful projection, so such a box is
/// reported as covering everything, which is conservative and true of a box around the eye.
/// NOTE: That includes a box wholly behind the eye, so cull those first with sphereOutsideView().
ClipSpaceBounds clipSpaceBoundsOfBoundingBox(const glm::mat4& worldViewProjectionMatrix,
	const BoundingBox& worldSpaceBoundingBox);

/// True unless the bounds lie wholly outside the clip space region
/// [x0, x1] x [y0, y1] x [-1, 1]. Culling regions are axis aligned, so comparing
/// extents answers this exactly.
bool boundsOverlapClipRegion(const ClipSpaceBounds& bounds, float x0, float x1, float y0, float y1);

/// True if the box lies wholly outside one plane of the clip volume (x, y and z in [-w, w]).
/// May be false for an unseen box near a corner of the volume.
/// Unlike clipSpaceBoundsOfBoundingBox(), this can also reject boxes that reach behind the eye.
bool boundingBoxOutsideClipVolume(const glm::mat4& worldViewProjectionMatrix, const BoundingBox& worldSpaceBoundingBox);

/// Same as boundingBoxOutsideClipVolume(), for the volume that the box sweeps when it moves by `movement`
bool movedBoundingBoxOutsideClipVolume(const glm::mat4& worldViewProjectionMatrix, const BoundingBox& worldSpaceBoundingBox, const glm::vec3& movement);
