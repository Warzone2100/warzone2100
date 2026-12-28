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

#include "culling.h"
#include <array>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

BoundingSphere boundingSphereOfCone(const Cone& cone)
{
	constexpr float cos45 = 0.70710678f;
	if (cone.cosHalfAngle <= 0.f)
	{
		return {cone.apex, cone.range};
	}
	if (cone.cosHalfAngle < cos45)
	{
		// Centered on the rim's circle
		const float sinHalfAngle = std::sqrt(1.f - cone.cosHalfAngle * cone.cosHalfAngle);
		return {cone.apex + cone.direction * (cone.range * cone.cosHalfAngle), cone.range * sinHalfAngle};
	}
	// Through the apex and the rim
	const float radius = cone.range / (2.f * cone.cosHalfAngle);
	return {cone.apex + cone.direction * radius, radius};
}

BoundingBox boundingBoxOfCone(const Cone& cone)
{
	const float cosHalfAngle = std::min(std::max(cone.cosHalfAngle, -1.f), 1.f);
	const float sinHalfAngle = std::sqrt(1.f - cosHalfAngle * cosHalfAngle);
	// How far the cone reaches along an axis, from the cosine of the angle between them
	const auto reachAlong = [&](float cosToAxis) {
		if (cosToAxis >= cosHalfAngle)
		{
			return cone.range;
		}
		// To the nearest point of the rim, or the apex
		const float sinToAxis = std::sqrt(std::max(1.f - cosToAxis * cosToAxis, 0.f));
		return cone.range * std::max(cosToAxis * cosHalfAngle + sinToAxis * sinHalfAngle, 0.f);
	};
	return {
		cone.apex - glm::vec3(reachAlong(-cone.direction.x), reachAlong(-cone.direction.y), reachAlong(-cone.direction.z)),
		cone.apex + glm::vec3(reachAlong(cone.direction.x), reachAlong(cone.direction.y), reachAlong(cone.direction.z))
	};
}

bool sphereOutsideCone(const Cone& cone, const glm::vec3& center, float radius)
{
	const glm::vec3 offset = center - cone.apex;
	const float along = glm::dot(offset, cone.direction);
	const float aside = std::sqrt(std::max(glm::dot(offset, offset) - along * along, 0.f));
	const float sinHalfAngle = std::sqrt(std::max(1.f - cone.cosHalfAngle * cone.cosHalfAngle, 0.f));
	return along < -radius
		|| along > cone.range + radius
		|| aside * cone.cosHalfAngle - along * sinHalfAngle > radius;
}

ViewPlanes viewPlanesOfMatrix(const glm::mat4& worldViewProjectionMatrix)
{
	// The planes of -w <= x <= w, -w <= y <= w and w >= 0
	const glm::mat4 rows = glm::transpose(worldViewProjectionMatrix);
	ViewPlanes planes = {
		rows[3] + rows[0],
		rows[3] - rows[0],
		rows[3] + rows[1],
		rows[3] - rows[1],
		rows[3]
	};
	for (auto& plane : planes)
	{
		plane /= glm::length(glm::vec3(plane));
	}
	return planes;
}

bool sphereOutsideView(const ViewPlanes& planes, const glm::vec3& center, float radius)
{
	return std::any_of(planes.begin(), planes.end(), [&](const glm::vec4& plane) {
		return glm::dot(plane, glm::vec4(center, 1.f)) < -radius;
	});
}

ClipSpaceBounds clipSpaceBoundsOfBoundingBox(const glm::mat4& worldViewProjectionMatrix,
	const BoundingBox& worldSpaceBoundingBox)
{
	constexpr float inf = std::numeric_limits<float>::infinity();
	ClipSpaceBounds bounds;
	bounds.minimum = glm::vec3(inf);
	bounds.maximum = glm::vec3(-inf);

	for (int corner = 0; corner < 8; ++corner)
	{
		const glm::vec3 position(
			(corner & 1) ? worldSpaceBoundingBox.maximum.x : worldSpaceBoundingBox.minimum.x,
			(corner & 2) ? worldSpaceBoundingBox.maximum.y : worldSpaceBoundingBox.minimum.y,
			(corner & 4) ? worldSpaceBoundingBox.maximum.z : worldSpaceBoundingBox.minimum.z);
		const glm::vec4 clipPos = worldViewProjectionMatrix * glm::vec4(position, 1.f);
		if (!(clipPos.w > 0.f))
		{
			// the box reaches the eye plane, so treat it as covering the whole region
			bounds.minimum = glm::vec3(-inf);
			bounds.maximum = glm::vec3(inf);
			return bounds;
		}
		const glm::vec3 ndcPos = glm::vec3(clipPos) / clipPos.w;
		bounds.minimum = glm::min(bounds.minimum, ndcPos);
		bounds.maximum = glm::max(bounds.maximum, ndcPos);
	}
	return bounds;
}

bool boundsOverlapClipRegion(const ClipSpaceBounds& bounds, float x0, float x1, float y0, float y1)
{
	if (bounds.maximum.x < x0 || bounds.minimum.x > x1)
	{
		return false;
	}
	if (bounds.maximum.y < y0 || bounds.minimum.y > y1)
	{
		return false;
	}
	if (bounds.maximum.z < -1.f || bounds.minimum.z > 1.f)
	{
		return false;
	}
	return true;
}

/// One bit per clip plane that all corners of the box are outside of
static unsigned planesWithBoxOutside(const glm::mat4& worldViewProjectionMatrix, const BoundingBox& worldSpaceBoundingBox, const glm::vec3& offset, unsigned outsideAll)
{
	for (int corner = 0; corner < 8 && outsideAll != 0; ++corner)
	{
		const glm::vec3 position(
			(corner & 1) ? worldSpaceBoundingBox.maximum.x : worldSpaceBoundingBox.minimum.x,
			(corner & 2) ? worldSpaceBoundingBox.maximum.y : worldSpaceBoundingBox.minimum.y,
			(corner & 4) ? worldSpaceBoundingBox.maximum.z : worldSpaceBoundingBox.minimum.z);
		const glm::vec4 p = worldViewProjectionMatrix * glm::vec4(position + offset, 1.f);
		unsigned outside = 0;
		outside |= (p.x < -p.w) ? 0x01 : 0;
		outside |= (p.x > p.w) ? 0x02 : 0;
		outside |= (p.y < -p.w) ? 0x04 : 0;
		outside |= (p.y > p.w) ? 0x08 : 0;
		outside |= (p.z < -p.w) ? 0x10 : 0;
		outside |= (p.z > p.w) ? 0x20 : 0;
		outsideAll &= outside;
	}
	return outsideAll;
}

bool boundingBoxOutsideClipVolume(const glm::mat4& worldViewProjectionMatrix, const BoundingBox& worldSpaceBoundingBox)
{
	return planesWithBoxOutside(worldViewProjectionMatrix, worldSpaceBoundingBox, glm::vec3(0.f), 0x3F) != 0;
}

bool movedBoundingBoxOutsideClipVolume(const glm::mat4& worldViewProjectionMatrix, const BoundingBox& worldSpaceBoundingBox, const glm::vec3& movement)
{
	// The swept volume is the convex hull of the box before and after the movement
	unsigned outsideAll = planesWithBoxOutside(worldViewProjectionMatrix, worldSpaceBoundingBox, glm::vec3(0.f), 0x3F);
	outsideAll = planesWithBoxOutside(worldViewProjectionMatrix, worldSpaceBoundingBox, movement, outsideAll);
	return outsideAll != 0;
}
