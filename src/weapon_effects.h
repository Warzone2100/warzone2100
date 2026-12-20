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
/** @file weapon_effects.h
 * The weapon-aware effects entry point. The classic graphics keep going through addEffect().
 * This adds what only the weapon and the impact know, once per impact (not once per explosion).
 */

#ifndef __INCLUDED_SRC_WEAPON_EFFECTS_H__
#define __INCLUDED_SRC_WEAPON_EFFECTS_H__

#include "lib/framework/vector.h"
#include "lib/ivis_opengl/pietypes.h"

struct BASE_OBJECT;
struct PROJECTILE;
struct WEAPON_STATS;

enum class WeaponEffectSlot : uint8_t
{
	Hit,
	Miss,
	Water,
};

enum class ImpactSurface : uint8_t
{
	Ground,
	Water,
	Droid,
	Cyborg,
	Structure,
	Feature,
	Air,       // a miss that ends well above the ground
};

/// Structures and features are drawn at this brightness, so their chips are too
constexpr float OBJECT_CHIP_SHADE = 200.f / 255.f;
/// A destroyed structure is drawn at half that. Its chips show freshly broken faces, so they darken only half as much.
constexpr float DESTROYED_STRUCTURE_CHIP_SHADE = 0.75f * OBJECT_CHIP_SHADE;

/// What hit what, as plain data with no object pointers
struct ImpactContext
{
	/// The projectile's travel at impact, unit length (x, height, map y), or zero.
	/// For a destroyed object, which way the killing hit pushes it.
	Vector3f direction = Vector3f(0.f, 0.f, 0.f);
	ImpactSurface surface = ImpactSurface::Ground;
	uint8_t terrainType = 0;                     ///< TYPE_OF_TERRAIN of the impact tile
	uint8_t objectType = 0;                      ///< STRUCTURE_TYPE or FEATURE_TYPE of what was hit
	PIELIGHT paint = PIELIGHT();                 ///< The hit droid's player color (alpha 0 if none)
	float shade = 1.f;                           ///< Darkens the chips to go with what they come from (1: as they are)
	uint32_t seed = 0;                           ///< Per impact, for the effects' own random numbers
	float weight = 0.f;                          ///< How heavy the killing hit was, from 0 to 1 (destroyed objects only)
};

/// What the effects need to know about an impact: which way the shot went, and what it hit
ImpactContext makeImpactContext(const PROJECTILE *psObj);

/// Which way and how hard a killing hit throws `target`'s debris, from the hit's raw damage and the target's original body.
/// False when nothing would show it: Classic Destruction Effects, the target out of sight, or no projectile.
bool makeKillContext(const PROJECTILE *psProjectile, const BASE_OBJECT *target, unsigned damage, unsigned originalBody, ImpactContext& kill);

/// Called once per impact, at the impact position (x, height, map y),
/// behind the same visibility checks as the classic graphics
void addWeaponEffect(const WEAPON_STATS& stats, WeaponEffectSlot slot, const Vector3i& position, unsigned effectTime, const ImpactContext* impact);

#endif // __INCLUDED_SRC_WEAPON_EFFECTS_H__
