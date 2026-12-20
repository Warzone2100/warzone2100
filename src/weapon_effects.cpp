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

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/piepalette.h"
#include "weapon_effects.h"
#include "component.h"
#include "effects_chips.h"
#include "effects_destruction.h"
#include "game_world.h"
#include "map.h"
#include "projectiledef.h"
#include "structure.h"

#include <algorithm>

/// A hit pushes a destroyed object fully heavy at a quarter of its original body in one hit
static constexpr float KILL_HEAVY_BODY_SHARE = 0.25f;
/// Splash radii from a cannon's (64) to a heavy howitzer's (256) take a kill from light to fully heavy
static constexpr float KILL_LIGHT_SPLASH_RADIUS = 64.f;
static constexpr float KILL_HEAVY_SPLASH_RADIUS = 256.f;

static Vector3f unitOrZero(const Vector3f& v)
{
	return (glm::length(v) > 0.f) ? glm::normalize(v) : Vector3f(0.f, 0.f, 0.f);
}

/// The projectile's travel at impact (x, height, map y), unit length, or zero
static Vector3f projectileTravel(const PROJECTILE *psObj)
{
	const Position travelled = psObj->pos - psObj->prevSpacetime.pos;
	Vector3f direction(static_cast<float>(travelled.x), static_cast<float>(travelled.z), static_cast<float>(travelled.y));
	if (glm::length(direction) <= 0.f)
	{
		const Vector3i aimed = psObj->dst - psObj->src;
		direction = Vector3f(static_cast<float>(aimed.x), static_cast<float>(aimed.z), static_cast<float>(aimed.y));
	}
	return unitOrZero(direction);
}

ImpactContext makeImpactContext(const PROJECTILE *psObj)
{
	ImpactContext impact;
	impact.direction = projectileTravel(psObj);
	impact.terrainType = terrainType(mapTile(gameWorld.map, map_coord(psObj->pos.x), map_coord(psObj->pos.y)));
	impact.seed = psObj->id * 2654435761u ^ psObj->time;

	const BASE_OBJECT *dest = psObj->psDest;
	if (dest == nullptr)
	{
		if (psObj->pos.z > map_Height(gameWorld.map, psObj->pos.xy()) + TILE_UNITS / 2)
		{
			impact.surface = ImpactSurface::Air;
		}
		else
		{
			impact.surface = (impact.terrainType == TER_WATER) ? ImpactSurface::Water : ImpactSurface::Ground;
		}
	}
	else if (dest->type == OBJ_DROID)
	{
		const DROID *droid = static_cast<const DROID *>(dest);
		impact.surface = droid->isCyborg() ? ImpactSurface::Cyborg : ImpactSurface::Droid;
		impact.paint = pal_GetTeamColour(getPlayerColour(dest->player));
	}
	else if (dest->type == OBJ_STRUCTURE)
	{
		impact.surface = ImpactSurface::Structure;
		const STRUCTURE *structure = static_cast<const STRUCTURE *>(dest);
		impact.objectType = static_cast<uint8_t>(structure->pStructureType->type);
		impact.shade = glm::mix(OBJECT_CHIP_SHADE, DESTROYED_STRUCTURE_CHIP_SHADE, static_cast<float>(getStructureDamage(structure)) / 65536.f);
	}
	else
	{
		impact.surface = ImpactSurface::Feature;
		impact.objectType = static_cast<uint8_t>(static_cast<const FEATURE *>(dest)->psStats->subType);
		impact.shade = OBJECT_CHIP_SHADE;
	}
	return impact;
}

bool makeKillContext(const PROJECTILE *psProjectile, const BASE_OBJECT *target, unsigned damage, unsigned originalBody, ImpactContext& kill)
{
	if (psProjectile == nullptr || target == nullptr || !destructionRemastered() || !target->visibleForLocalDisplay())
	{
		return false;
	}
	if (psProjectile->psDest == target)
	{
		// A direct hit pushes along the shot
		kill.direction = projectileTravel(psProjectile);
	}
	else
	{
		// Splash pushes away from the blast, and up when the blast is below
		const Vector3i away = target->pos - psProjectile->pos;
		kill.direction = unitOrZero(Vector3f(static_cast<float>(away.x), static_cast<float>(away.z), static_cast<float>(away.y)));
	}
	const float bodyShare = (originalBody > 0) ? static_cast<float>(damage) / (KILL_HEAVY_BODY_SHARE * originalBody) : 1.f;
	float splash = 0.f;
	if (psProjectile->psWStats != nullptr)
	{
		const float radius = static_cast<float>(psProjectile->psWStats->upgrade[psProjectile->player].radius);
		splash = (radius - KILL_LIGHT_SPLASH_RADIUS) / (KILL_HEAVY_SPLASH_RADIUS - KILL_LIGHT_SPLASH_RADIUS);
	}
	kill.weight = std::clamp(std::max(bodyShare, splash), 0.f, 1.f);
	return true;
}

void addWeaponEffect(const WEAPON_STATS& stats, WeaponEffectSlot slot, const Vector3i& position, unsigned effectTime, const ImpactContext* impact)
{
	if (impact == nullptr || slot == WeaponEffectSlot::Water)
	{
		return;
	}
	chipsSpawnImpact(stats, position, *impact, effectTime);
}
