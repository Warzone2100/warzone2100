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

#include "objectpick.h"

#include "lib/framework/frame.h"
#include "lib/framework/fixedpoint.h"
#include "lib/ivis_opengl/ivisdef.h"

#include "baseobject.h"
#include "component.h"
#include "display.h"
#include "display3d.h"
#include "droid.h"
#include "feature.h"
#include "game_world.h"
#include "geometry.h"
#include "groundview.h"
#include "map.h"
#include "miscimd.h"
#include "structure.h"
#include "uiobjectrefs.h"
#include "worldpoint.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/glm.hpp>
#include <glm/gtx/transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

// All of this works in the space that model matrices place things in: x = world x, y = height, z = -world y.

/// How far around a droid's models still counts as the droid when nothing else is hit: the larger of the two
constexpr float DROID_PADDING = 4.f;        ///< in world units
constexpr float DROID_PADDING_PIXELS = 3.f;
/// How far past a droid's body its other models can reach
constexpr float DROID_PARTS_REACH = 90.f;
/// A model's bounds are rounded
constexpr float BOUNDS_ROUNDING = 1.f;
/// How far behind the ground a hit still counts, as models can stand in it
constexpr float GROUND_TOLERANCE = 8.f;

constexpr float NO_HIT = std::numeric_limits<float>::max();

struct PickRay
{
	SightLine sight;
	SightLine beside;  ///< the sight line through the next pixel
	glm::vec3 origin;
	glm::vec3 dir;     ///< normalized, so distances along it are in world units
	float length;      ///< length of the sight line

	/// How far a point is along the ray
	float distanceOf(const glm::vec3 &point) const
	{
		return glm::dot(point - origin, dir);
	}
	bool passesWithin(float radius, const glm::vec3 &point) const
	{
		const glm::vec3 away = glm::cross(point - origin, dir);
		return glm::dot(away, away) <= radius * radius;
	}
	/// How large a pixel is at a distance, in world units
	float pixelSize(float distance) const
	{
		const double t = distance / length;
		return static_cast<float>(glm::length(beside.at(t) - sight.at(t)));
	}
};

/// Where a ray meets an object, as distances along the ray
struct PickHit
{
	float model;             ///< its nearest triangle. It starts as the distance that has to be beaten
	float padding = NO_HIT;  ///< the nearest box around one of its models, with the padding
};

struct PickCache
{
	UDWORD frame = 0;
	Vector2i screen = Vector2i(-1, -1);
	nonstd::optional<Vector2i> ground;
	BASE_OBJECT *psResult = nullptr;
	bool valid = false;
};

static PickCache pickCache;

struct DrawnDroid
{
	DROID *psDroid;
	glm::vec3 position;
	float reach;  ///< how far its models can be from there
};

/// The droids that the last frame shows.
static std::vector<DrawnDroid> drawnDroids;

static glm::vec3 toModelSpace(const glm::dvec3 &onMap)
{
	return glm::vec3(onMap.x, onMap.z, -onMap.y);
}

static glm::vec3 toModelSpace(const Position &onMap)
{
	return glm::vec3(onMap.x, onMap.z, -onMap.y);
}

static nonstd::optional<PickRay> pickRayAt(Vector2i screen)
{
	const auto sight = getLineOfSight(screen);
	const auto beside = getLineOfSight(screen + Vector2i(1, 0));
	if (!sight.has_value() || !beside.has_value())
	{
		return nonstd::nullopt;
	}
	const float length = static_cast<float>(glm::length(sight->along));
	return PickRay{*sight, *beside, toModelSpace(sight->from), toModelSpace(sight->along) / length, length};
}

/// Where the ray enters the box, if it hits it in front of its origin
static float rayBox(const glm::vec3 &origin, const glm::vec3 &dir, const glm::vec3 &lo, const glm::vec3 &hi)
{
	float enter = 0.f;
	float leave = NO_HIT;
	for (int axis = 0; axis < 3; ++axis)
	{
		if (std::abs(dir[axis]) < 1e-6f)
		{
			if (origin[axis] < lo[axis] || origin[axis] > hi[axis])
			{
				return NO_HIT;
			}
			continue;
		}
		const float a = (lo[axis] - origin[axis]) / dir[axis];
		const float b = (hi[axis] - origin[axis]) / dir[axis];
		enter = std::max(enter, std::min(a, b));
		leave = std::min(leave, std::max(a, b));
	}
	return (enter <= leave) ? enter : NO_HIT;
}

/// Where the ray crosses the triangle, from either side
static float rayTriangle(const glm::vec3 &origin, const glm::vec3 &dir, const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c)
{
	const glm::vec3 ab = b - a;
	const glm::vec3 ac = c - a;
	const glm::vec3 p = glm::cross(dir, ac);
	const float det = glm::dot(ab, p);
	if (det == 0.f)
	{
		return NO_HIT;
	}
	const glm::vec3 s = origin - a;
	const glm::vec3 q = glm::cross(s, ab);
	const float u = glm::dot(s, p) / det;
	const float v = glm::dot(dir, q) / det;
	const float distance = glm::dot(ac, q) / det;
	return (u >= 0.f && v >= 0.f && u + v <= 1.f && distance >= 0.f) ? distance : NO_HIT;
}

static void testLevel(const PickRay &ray, const iIMDShape &level, const glm::mat4 &matrix, float padding, PickHit &hit)
{
	const glm::mat4 toLevel = glm::inverse(matrix);
	const glm::vec3 origin(toLevel * glm::vec4(ray.origin, 1.f));
	const glm::vec3 dir(toLevel * glm::vec4(ray.dir, 0.f));  // not normalized, to keep the ray's distances

	const glm::vec3 lo(level.min);
	const glm::vec3 hi(level.max);
	const float box = rayBox(origin, dir, lo - padding, hi + padding);
	hit.padding = std::min(hit.padding, box);
	if (box >= hit.model || rayBox(origin, dir, lo - BOUNDS_ROUNDING, hi + BOUNDS_ROUNDING) >= hit.model)
	{
		return;
	}
	for (const iIMDPoly &poly : level.polys)
	{
		hit.model = std::min(hit.model, rayTriangle(origin, dir, level.points[poly.pindex[0]], level.points[poly.pindex[1]], level.points[poly.pindex[2]]));
	}
}

/// Tests every level of a model
static void testModel(const PickRay &ray, const iIMDShape *psModel, const glm::mat4 &matrix, float padding, PickHit &hit)
{
	for (; psModel != nullptr; psModel = psModel->next.get())
	{
		testLevel(ray, *psModel, matrix, padding, hit);
	}
}

/// `distance` is how far away the droid is. Only models that are nearer than `nearest` matter.
static PickHit testDroid(const PickRay &ray, const DROID *psDroid, uint32_t time, float distance, float nearest)
{
	PickHit hit{nearest};
	const float padding = std::max(DROID_PADDING, DROID_PADDING_PIXELS * ray.pixelSize(distance));
	if (psDroid->visibleForLocalDisplay() != UBYTE_MAX)
	{
		// A radar contact
		testModel(ray, getDisplayImdFromIndex(MI_BLIP), droidDisplayModelMatrix(psDroid, interpolateObjectSpacetime(psDroid, time)), padding, hit);
		return hit;
	}
	for (const DroidPartModel &part : droidPartModels(psDroid, time))
	{
		if (part.part == DroidPartModel::BODY)
		{
			testLevel(ray, *part.shape, part.matrix, padding, hit);
		}
		else
		{
			testModel(ray, part.shape, part.matrix, padding, hit);
		}
	}
	return hit;
}

/// Follows renderStructure()
static PickHit testStructure(const PickRay &ray, const STRUCTURE *psStructure, uint32_t time, float nearest)
{
	PickHit hit{nearest};
	const float padding = BOUNDS_ROUNDING;
	const STRUCTURE_STATS *psStats = psStructure->pStructureType;
	if (psStructure->visibleForLocalDisplay() != UBYTE_MAX || psStructure->sDisplay.imd == nullptr)
	{
		return hit;
	}

	const glm::vec3 position(psStructure->pos.x, psStructure->pos.z - gateCurrentOpenHeight(psStructure, time, 1), -psStructure->pos.y);
	const glm::mat4 matrix = glm::translate(position) * glm::rotate(UNDEG(-psStructure->rot.direction), glm::vec3(0.f, 1.f, 0.f));
	if (psStats->pBaseIMD != nullptr && psStats->type != REF_DEFENSE)
	{
		testModel(ray, psStats->pBaseIMD->displayModel(), matrix, padding, hit);
	}

	const iIMDShape *psModel = psStructure->sDisplay.imd->displayModel();
	if (psStructure->status == SS_BEING_BUILT)
	{
		if (psStructure->prebuiltImd != nullptr)
		{
			testModel(ray, psStructure->prebuiltImd->displayModel(), matrix, padding, hit);
		}
		testModel(ray, psModel, matrix * glm::scale(glm::vec3(1.f, structHeightScale(psStructure), 1.f)), padding, hit);
		return hit;
	}

	if (const iIMDBaseShape *psAnimated = psModel->objanimpie[psStructure->animationEvent])
	{
		psModel = psAnimated->displayModel();
	}
	for (; psModel != nullptr; psModel = psModel->next.get())
	{
		if (const auto animated = getAnimatedLevelMatrix(psModel, psStructure->timeAnimationStarted, time))
		{
			testLevel(ray, *psModel, matrix * animated.value(), padding, hit);
		}
		for (int slot = 0; slot < std::max<int>(psStructure->numWeaps, 1); ++slot)
		{
			for (const TurretModel &model : structureTurretModels(psStructure, psModel, matrix, slot, time))
			{
				testModel(ray, model.shape, model.matrix, padding, hit);
			}
		}
	}
	return hit;
}

/// Follows renderFeature(). Only for features to build on or to collect.
/// The others would be in the way of what is behind them.
static PickHit testFeature(const PickRay &ray, const FEATURE *psFeature, float nearest)
{
	PickHit hit{nearest};
	const FEATURE_TYPE type = psFeature->psStats->subType;
	if ((type != FEAT_OIL_RESOURCE && type != FEAT_GEN_ARTE && type != FEAT_OIL_DRUM) || psFeature->sDisplay.imd == nullptr)
	{
		return hit;
	}
	const glm::mat4 matrix = glm::translate(glm::vec3(psFeature->pos.x, psFeature->pos.z, -psFeature->pos.y)) *
		glm::rotate(UNDEG(-psFeature->rot.direction), glm::vec3(0.f, 1.f, 0.f)) *
		glm::rotate(UNDEG(psFeature->rot.pitch), glm::vec3(1.f, 0.f, 0.f)) *
		glm::rotate(UNDEG(psFeature->rot.roll), glm::vec3(0.f, 0.f, 1.f));
	testModel(ray, psFeature->sDisplay.imd->displayModel(), matrix, BOUNDS_ROUNDING, hit);
	return hit;
}

static BASE_OBJECT *pick(const WorldPoint &at)
{
	const auto tile = at.tile();
	const auto ray = pickRayAt(at.screen());
	if (!ray.has_value() || (tile.has_value() && !tileOnMap(gameWorld.map, *tile)))
	{
		return nullptr;
	}
	const uint32_t time = getLastDrawnTime();

	// With no ground under the point (ex. the sky), nothing hides an object
	float farthest = ray->length;
	if (at.ground().has_value())
	{
		const Vector2i ground = *at.ground();
		farthest = ray->distanceOf(toModelSpace(Position(ground, map_Height(gameWorld.map, ground.x, ground.y)))) + GROUND_TOLERANCE;
	}

	BASE_OBJECT *psHit = nullptr;
	float nearest = farthest;
	DROID *psNearMiss = nullptr;
	float nearestMiss = farthest;
	for (const DrawnDroid &drawn : drawnDroids)
	{
		const float distance = ray->distanceOf(drawn.position);
		if (distance < 0.f || distance - drawn.reach > nearest || !ray->passesWithin(drawn.reach, drawn.position))
		{
			continue;
		}
		DROID *psDroid = drawn.psDroid;
		if (psDroid->died != 0 || !psDroid->visibleForLocalDisplay() || !DrawnInLastFrame(psDroid->sDisplay.frameNumber))
		{
			continue;
		}
		const PickHit hit = testDroid(*ray, psDroid, time, distance, nearest);
		if (hit.model < nearest)
		{
			nearest = hit.model;
			psHit = psDroid;
		}
		if (hit.padding < nearestMiss)
		{
			nearestMiss = hit.padding;
			psNearMiss = psDroid;
		}
	}

	// Structures and features stand on the tiles that the ray passes over
	const TileRange wholeMap {Vector2i(0, 0), Vector2i(gameWorld.map.width - 1, gameWorld.map.height - 1)};
	const BASE_OBJECT *psLast = nullptr;
	ray->sight.visitTiles(wholeMap, GROUND_MIN_HEIGHT, OBJECT_MAX_HEIGHT, [&](const Vector2i &on, double enter, double) {
		if (enter * ray->length > nearest)
		{
			return true;
		}
		BASE_OBJECT *psObj = getTileOccupier(gameWorld.map, on.x, on.y);
		if (psObj == nullptr || psObj == psLast)
		{
			return false;
		}
		psLast = psObj;
		PickHit hit{nearest};
		if (psObj->type == OBJ_STRUCTURE)
		{
			hit = testStructure(*ray, static_cast<const STRUCTURE *>(psObj), time, nearest);
		}
		else if (psObj->type == OBJ_FEATURE)
		{
			hit = testFeature(*ray, static_cast<const FEATURE *>(psObj), nearest);
		}
		if (hit.model < nearest)
		{
			nearest = hit.model;
			psHit = psObj;
		}
		return false;
	});

	if (psHit != nullptr)
	{
		return psHit;
	}
	if (psNearMiss != nullptr)
	{
		return psNearMiss;
	}
	return (tile.has_value()) ? getTileOccupier(gameWorld.map, tile->x, tile->y) : nullptr;
}

void objectPickNewFrame()
{
	drawnDroids.clear();
}

void objectPickAddDroid(DROID *psDroid, const Position &pos)
{
	const iIMDBaseShape *psBody = BODY_IMD(psDroid, psDroid->player);
	const float reach = DROID_PARTS_REACH + ((psBody != nullptr) ? psBody->sradius : 0);
	drawnDroids.push_back({psDroid, toModelSpace(pos), reach});
}

BASE_OBJECT *objectPickAt(const WorldPoint &at)
{
	const UDWORD frame = frameGetFrameNumber();
	if (!pickCache.valid || pickCache.frame != frame || pickCache.screen != at.screen() || pickCache.ground != at.ground())
	{
		pickCache.psResult = pick(at);
		pickCache.frame = frame;
		pickCache.screen = at.screen();
		pickCache.ground = at.ground();
		pickCache.valid = true;
	}
	return pickCache.psResult;
}

void objectPickVisitUiObjectRefs(const UiObjectRefVisitor &visit)
{
	if (visitUiObjectRef(pickCache.psResult, visit))
	{
		pickCache.valid = false;
	}
	drawnDroids.erase(std::remove_if(drawnDroids.begin(), drawnDroids.end(), [&](const DrawnDroid &drawn) { return visit(drawn.psDroid); }), drawnDroids.end());
}
