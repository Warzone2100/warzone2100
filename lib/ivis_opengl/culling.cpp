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
#include <limits>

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
