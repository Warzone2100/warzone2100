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
/** \file
 *  The air over the battlefield: what stirs it and what drifts on it.
 *
 *  It's display only: it reads the game state but never changes it, and uses nothing synchronized.
 *  Only visible objects may stir the air, because a swirl without a visible cause would reveal a hidden unit.
 */

#pragma once

#include "lib/framework/vector.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

class HazeField;
class SmokeTrails;

struct WEAPON_STATS;

namespace gfx_api
{
struct texture;
}

namespace atmosphere
{

/// What the scene's size is divided by for the smoke and haze passes
uint32_t resolutionDivisor(uint32_t sceneHeight);

/// Clears everything (when a level is loaded or left)
void reset();

/// Call once per drawn frame, before processing effects
void update();

/// Reports an explosion effect, which moves air and tears trails. `size` is roughly its radius in world units.
/// `force` (0 to 1) is how much dust and smoke it throws up. It's 0 for the graphics of hits, which noteImpact() reports.
/// `time` is when it starts in graphicsTime, which may be slightly in the future.
void noteExplosion(const Vector3f &position, float size, float force, uint32_t time);

/// Reports that a projectile hits something, once per hit. `onObject` is whether that's a unit, structure or feature.
void noteImpact(const Vector3f &position, const WEAPON_STATS &stats, bool onObject, uint32_t time);

/// Lets steam out of a vent at `position` during this frame
void noteSteam(const Vector3f &position);

/// How fast stirred air carries something light at `position` (x, height, y in map coordinates) along the ground,
/// in world units per second
glm::vec2 stirredAirAt(const Vector3f &position);

/// Spreads and thins a puff of smoke that stirred air carried `pushed` world units
void spreadByAir(float pushed, float &radius, float &thickness);

const SmokeTrails &smokeTrails();
const HazeField &hazeField();
/// The color of all dust in the haze
glm::vec3 dustAlbedo();
/// Whether atmosphere_pass draws the trails of rockets and shells (instead of smoke effects)
bool drawsTrails();
/// Whether the weapon's projectiles have a glowing trail
bool hasGlowingTrail(const WEAPON_STATS *psStats);

/// Passes the frame's dust, snow and spray to atmosphere_pass
void addLoosePuffs();

/// Reports that something burns at `position` during this frame. `amount` is about 1 for a burning tile.
void noteBurning(const Vector3f &position, float amount);

/// Reports that a structure collapses into the ground. Call several times while it does.
/// `middle` and `halfSize` are those of its footprint in map coordinates.
void noteCollapse(glm::vec2 middle, glm::vec2 halfSize);

/// Something that melts snow, or briefly keeps rain away
struct HotSpot
{
	glm::vec3 position;     ///< x, height, y in map coordinates
	float radius;
	uint32_t start;         ///< in graphicsTime
	uint32_t end;
	bool burning;           ///< a fire, not an explosion
};
/// Those of the last few seconds
const std::vector<HotSpot> &hotSpots();

/// The air around the view as a texture
struct WindTexture
{
	gfx_api::texture *texture = nullptr;    ///< see WindGrid::writeWindow(), null until something reads it
	glm::vec4 window = glm::vec4(0.f);      ///< xy = origin in map coordinates, zw = 1 / size
	float maxSpeed = 0.f;                   ///< in world units per second
	float maxShift = 0.f;                   ///< in world units
	float age = 0.f;                        ///< seconds since it was written
};
WindTexture windTexture();

/// The size of the area that the textures cover, in tiles along each side.
/// It changes in steps, so that zooming rarely replaces them. The outermost tile in view range can be left out, which is dark.
int viewTiles();

/// Frees the textures
void shutdown();

} // namespace atmosphere
