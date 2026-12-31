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
 */

#include "atmosphere.h"
#include "atmosphere_pass.h"
#include "smoketrails.h"
#include "windgrid.h"

#include "effects_weather.h"
#include "warzoneconfig.h"
#include "display3d.h"
#include "droid.h"
#include "game_world.h"
#include "lighting.h"
#include "map.h"
#include "perfcounters.h"
#include "projectile.h"
#include "stats.h"

#include "lib/framework/profiling.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/gfx_api.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace atmosphere
{

/// Stirred air loses its effect between these heights above the ground (world units)
static constexpr float AIR_FADE_START = 300.f;
static constexpr float AIR_FADE_END = 800.f;
/// Projectiles stir less air between these heights above the ground
static constexpr float WAKE_FADE_START = 120.f;
static constexpr float WAKE_FADE_END = 450.f;

/// How a moving object stirs the air. Speeds are in world units per second.
/// `rate` is how quickly the air follows (per second).
struct Wake
{
	float radius;
	float forwardSpeed;
	float sideSpeed;
	float rate;
};

static constexpr Wake ROCKET_WAKE = {150.f, 190.f, 150.f, 16.f};
static constexpr Wake SHELL_WAKE = {120.f, 110.f, 90.f, 12.f};
static constexpr Wake VTOL_WAKE = {220.f, 130.f, 110.f, 7.f};
static constexpr Wake HOVER_WAKE = {150.f, 40.f, 100.f, 6.f};
/// Shares of the unit's speed
static constexpr float GROUND_WAKE_FORWARD = 0.4f;
static constexpr float GROUND_WAKE_SIDE = 0.35f;
static constexpr float GROUND_WAKE_MIN_SPEED = 20.f;

static constexpr SmokeTrailStyle ROCKET_TRAIL = {1.7f, 0.085f, 6.f, 40.f, 0.88f, 1.f};
static constexpr SmokeTrailStyle SHELL_TRAIL = {0.9f, 0.06f, 4.f, 19.f, 0.5f, 0.f};

struct Explosion
{
	glm::vec2 position;
	float size;
	uint32_t time;
};

static WindGrid s_grid;
static glm::ivec2 s_worldSize(0);
static std::vector<Explosion> s_explosions;
static SmokeTrails s_trails;
static bool s_inUse = false;       ///< something reads the air

/// The part of the grid around the view
static gfx_api::texture *s_windTexture = nullptr;
static iV_Image s_windImage;
static glm::ivec2 s_windowCell(0);         ///< of its first texel
static bool s_windTextureStill = false;    ///< it holds only still air
static bool s_windTextureBehind = true;    ///< the grid was updated since
static float s_airAge = 0.f;               ///< seconds since the grid was updated
static float s_windTextureAge = 0.f;       ///< seconds since the texture was written

/// The shortest time between updates of the grid. Until the next one, things keep drifting at their last speed.
static constexpr float AIR_STEP_SECONDS = 1.f / 40.f;

/// Air thrown out by an explosion, relative to its size
static constexpr float BLAST_RADIUS = 1.5f;
static constexpr float BLAST_MAX_RADIUS = 500.f;
static constexpr float BLAST_SPEED = 1.5f;
static constexpr float BLAST_MAX_SPEED = 280.f;
/// The share of the air's speed that moves trails. It's low because the grid doesn't know how high the air moves.
static constexpr float AIR_PUSHES_TRAILS = 0.15f;
/// How much wider smoke gets for each unit that stirred air carries it. It thins accordingly.
static constexpr float SPREAD_PER_PUSH = 0.5f;

static MAPTILE *tileAt(glm::vec2 position)
{
	const int x = map_coord(static_cast<int>(position.x));
	const int y = map_coord(static_cast<int>(position.y));
	return tileOnMap(gameWorld.map, x, y) ? mapTile(gameWorld.map, x, y) : nullptr;
}

static float groundHeight(glm::vec2 position)
{
	return static_cast<float>(map_Height(gameWorld.map, static_cast<int>(position.x), static_cast<int>(position.y)));
}

/// The share of the air's movement that is left at `height` above the ground
static float airShare(float height)
{
	return 1.f - glm::smoothstep(AIR_FADE_START, AIR_FADE_END, height);
}

/// The air's velocity at `position` (x, height, y in map coordinates), `height` above the ground
static glm::vec2 airAt(const glm::vec3 &position, float height)
{
	const glm::vec2 velocity = s_grid.at(glm::vec2(position.x, position.z)).velocity;
	return velocity * airShare(height);
}

void spreadByAir(float pushed, float &radius, float &thickness)
{
	const float wider = 1.f + pushed * SPREAD_PER_PUSH / std::max(radius, 1.f);
	radius *= wider;
	thickness /= wider * wider;
}

/// The visible area, with a margin
static WindArea viewArea()
{
	const glm::vec2 center(playerPos.p.x, playerPos.p.z);
	const glm::vec2 reach(world_coord(getViewRange() + 2));
	return {center - reach, center + reach};
}

static bool isInside(const WindArea &area, glm::vec2 position)
{
	return glm::all(glm::greaterThanEqual(position, area.min)) && glm::all(glm::lessThanEqual(position, area.max));
}

static glm::vec2 groundPosition(const Position &position)
{
	return glm::vec2(position.x, position.y);
}

static void stirWake(const Wake &wake, glm::vec2 from, glm::vec2 to, float seconds, float strength = 1.f)
{
	s_grid.stirWake(from, to, wake.radius, wake.forwardSpeed * strength, wake.sideSpeed * strength, WindGrid::blendForTime(wake.rate, seconds));
}

static void stirWithProjectiles(float seconds)
{
	const WindArea view = viewArea();
	const uint32_t before = graphicsTime - std::min(static_cast<uint32_t>(seconds * GAME_TICKS_PER_SEC + 0.5f), graphicsTime);
	for (PROJECTILE *psProj = proj_GetFirst(); psProj != nullptr; psProj = proj_GetNext())
	{
		if (!projectileIsShowing(psProj))
		{
			continue;
		}
		const Wake *wake = nullptr;
		switch (psProj->psWStats->weaponSubClass)
		{
		case WSC_ROCKET:
		case WSC_MISSILE:
		case WSC_SLOWROCKET:
		case WSC_SLOWMISSILE:
			wake = &ROCKET_WAKE;
			break;
		case WSC_FLAME:
			wake = &SHELL_WAKE;
			break;
		default:
			// Shells that arc, but not bullets (which are too small to show)
			wake = proj_Direct(psProj->psWStats) ? nullptr : &SHELL_WAKE;
			break;
		}
		if (wake == nullptr)
		{
			continue;
		}
		const Position to = interpolateObjectSpacetime(psProj, graphicsTime).pos;
		if (!isInside(view, groundPosition(to)))
		{
			continue;
		}
		const float height = static_cast<float>(to.z - map_Height(gameWorld.map, to.x, to.y));
		const float strength = 1.f - glm::smoothstep(WAKE_FADE_START, WAKE_FADE_END, height);
		if (strength <= 0.f)
		{
			continue;
		}
		const Position from = interpolateObjectSpacetime(psProj, std::max(before, psProj->prevSpacetime.time)).pos;
		stirWake(*wake, groundPosition(from), groundPosition(to), seconds, strength);
	}
}

/// Null if the weapon's projectiles leave no trail
static const SmokeTrailStyle *trailStyle(const WEAPON_STATS *psStats)
{
	switch (psStats->weaponSubClass)
	{
	case WSC_ROCKET:
	case WSC_MISSILE:
	case WSC_SLOWROCKET:
	case WSC_SLOWMISSILE:
		return &ROCKET_TRAIL;
	case WSC_FLAME:
	case WSC_COMMAND:
	case WSC_ELECTRONIC:
	case WSC_EMP:
		return nullptr;
	default:
		return proj_Direct(psStats) ? nullptr : &SHELL_TRAIL;
	}
}

/// The sine of the sun's elevation, with a minimum so that shadows end
static float sunSteepness()
{
	return std::max(glm::normalize(-getTheSun()).y, 0.1f);
}

/// The distance from `position` to the ground along the sunlight
static float dropToGround(const glm::vec3 &position)
{
	const glm::vec3 towardsSun = glm::normalize(-getTheSun()); // x, height, -y
	const float steepness = sunSteepness();
	const float straightDown = std::max(position.y - groundHeight(glm::vec2(position.x, position.z)), 0.f);
	// Refined with the ground's height at that point
	const float first = straightDown / steepness;
	const glm::vec2 below(position.x - towardsSun.x * first, position.z + towardsSun.z * first);
	const MAPTILE *psTile = tileAt(below);
	return (psTile != nullptr) ? std::max(position.y - groundHeight(below), 0.f) / steepness : first;
}

static void updateTrails(float seconds)
{
	if (!atmosphere_pass::active())
	{
		s_trails.clear();
		return;
	}
	const float steepness = sunSteepness();
	const WindArea view = viewArea();
	s_trails.update(seconds, view.min, view.max, [steepness](const glm::vec3 &position, float drop) { return airAt(position, drop * steepness) * AIR_PUSHES_TRAILS; }, dropToGround);
	const uint32_t lastFrame = graphicsTime - std::min(deltaGraphicsTime, graphicsTime);
	for (PROJECTILE *psProj = proj_GetFirst(); psProj != nullptr; psProj = proj_GetNext())
	{
		const SmokeTrailStyle *style = trailStyle(psProj->psWStats);
		if (style == nullptr || !projectileIsShowing(psProj))
		{
			continue;
		}
		if (!s_trails.has(psProj->id))
		{
			// Start where it was fired
			const Position start = interpolateObjectSpacetime(psProj, std::max(lastFrame, psProj->prevSpacetime.time)).pos;
			const glm::vec3 startPosition(start.x, start.z, start.y);
			s_trails.extend(psProj->id, *style, startPosition, dropToGround(startPosition));
		}
		const Position now = interpolateObjectSpacetime(psProj, graphicsTime).pos;
		const glm::vec3 position(now.x, now.z, now.y);
		s_trails.extend(psProj->id, *style, position, dropToGround(position));
	}
}

static void stirWithDroid(const DROID *psDroid, float seconds)
{
	const glm::vec2 position = groundPosition(interpolateObjectSpacetime(psDroid, graphicsTime).pos);
	const float speed = static_cast<float>(psDroid->sMove.speed);
	const glm::vec2 travelled = glm::vec2(iSinR(psDroid->sMove.moveDir, 4096), iCosR(psDroid->sMove.moveDir, 4096)) * (speed * seconds / 4096.f);

	if (psDroid->isFlying() || psDroid->isFlightBasedTransporter())
	{
		// The jets blow down and out along the ground, more so at low speed
		const bool transporter = psDroid->isTransporter();
		const float hovering = 1.f - glm::smoothstep(0.f, 400.f, speed);
		const float size = transporter ? 1.7f : 1.f;
		s_grid.stirOutflow(position, 300.f * size, (110.f + 120.f * hovering) * size, 0.35f, WindGrid::blendForTime(5.f, seconds));
		stirWake(VTOL_WAKE, position - travelled, position, seconds, size);
		return;
	}
	if (speed < GROUND_WAKE_MIN_SPEED)
	{
		return;
	}
	if (psDroid->getPropulsionStats()->propulsionType == PROPULSION_TYPE_HOVER)
	{
		stirWake(HOVER_WAKE, position - travelled, position, seconds);
		return;
	}
	const Wake wake = {110.f, speed * GROUND_WAKE_FORWARD, speed * GROUND_WAKE_SIDE, 5.f};
	stirWake(wake, position - travelled, position, seconds);
}

static void stirWithDroids(float seconds)
{
	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[player])
		{
			if (psDroid->visibleForLocalDisplay() && clipXY(psDroid->pos.x, psDroid->pos.y))
			{
				stirWithDroid(psDroid, seconds);
			}
		}
	}
}

static void stirWithExplosions()
{
	size_t waiting = 0;
	for (const Explosion &explosion : s_explosions)
	{
		if (explosion.time > graphicsTime)
		{
			s_explosions[waiting++] = explosion;
			continue;
		}
		s_grid.addBlast(explosion.position, std::min(explosion.size * BLAST_RADIUS, BLAST_MAX_RADIUS), std::min(explosion.size * BLAST_SPEED, BLAST_MAX_SPEED));
	}
	s_explosions.resize(waiting);
}

int viewTiles()
{
	return (getViewRange() + 2) / 4 * 8;
}

static void updateWindTexture()
{
	constexpr int CELLS_PER_TILE = TILE_UNITS / WindGrid::CELL_SIZE;
	const unsigned size = static_cast<unsigned>(viewTiles() * CELLS_PER_TILE);
	if (s_windTexture != nullptr && s_windImage.width() != size)
	{
		delete s_windTexture;
		s_windTexture = nullptr;
	}
	if (s_windTexture == nullptr)
	{
		if (!s_windImage.allocate(size, size, 4))
		{
			return;
		}
		s_windTexture = gfx_api::context::get().create_texture(1, size, size, s_windImage.pixel_format(), "mem::wind");
		s_windTextureStill = false;
		s_windTextureBehind = true;
	}
	const bool still = s_grid.awakeBlockCount() == 0;
	const glm::ivec2 windowCell = glm::ivec2(playerPos.p.x, playerPos.p.z) / WindGrid::CELL_SIZE - glm::ivec2(size) / 2;
	if (s_windTexture == nullptr || (still && s_windTextureStill) || (!s_windTextureBehind && windowCell == s_windowCell))
	{
		return;
	}
	s_windTextureBehind = false;
	s_windTextureAge = s_airAge;
	s_windowCell = windowCell;
	s_grid.writeWindow(s_windowCell.x, s_windowCell.y, static_cast<int>(size), static_cast<int>(size), s_windImage.bmp_w());
	s_windTexture->upload(0, s_windImage);
	s_windTextureStill = still;
}

void reset()
{
	s_grid.clear();
	s_explosions.clear();
	s_trails.clear();
}

uint32_t resolutionDivisor(uint32_t sceneHeight)
{
	if (war_getEffectsQuality() == EFFECTS_QUALITY::HIGH)
	{
		return 2;
	}
	// Keep about the same number of lines at higher resolutions
	constexpr uint32_t LINES = 360;
	return std::clamp<uint32_t>((sceneHeight + LINES / 2) / LINES, 2, 4);
}

void update()
{
	WZ_PROFILE_SCOPE(atmosphere_update);
	WZ_PERF_SCOPE(T_atmosphereUpdate);

	// The map may change without a reset
	const int worldWidth = world_coord(gameWorld.map.width);
	const int worldHeight = world_coord(gameWorld.map.height);
	if (s_worldSize != glm::ivec2(worldWidth, worldHeight))
	{
		s_worldSize = glm::ivec2(worldWidth, worldHeight);
		s_grid.resize(worldWidth, worldHeight);
	}

	const bool weatherFalls = weatherEnhanced() && weatherActive();
	if (!weatherFalls && !atmosphere_pass::active())
	{
		if (s_inUse)
		{
			reset();
			s_inUse = false;
		}
		s_explosions.clear();
		return;
	}
	s_inUse = true;

	const float seconds = graphicsTimeAdjustedIncrement(1.f);
	bool airMovedOn = false;
	if (seconds > 0.f) // not paused
	{
		s_airAge += seconds;
		s_windTextureAge += seconds;
		if (s_airAge >= AIR_STEP_SECONDS)
		{
			stirWithProjectiles(s_airAge);
			stirWithDroids(s_airAge);
			stirWithExplosions();
			s_grid.update(s_airAge, viewArea());
			s_airAge = 0.f;
			s_windTextureBehind = true;
			airMovedOn = true;
		}
		updateTrails(seconds);
	}
	// Only weather reads the texture. If possible, update it in a frame that doesn't also update the grid.
	if (weatherFalls && (!airMovedOn || seconds >= AIR_STEP_SECONDS))
	{
		updateWindTexture();
	}
	WZ_PERF_COUNT(C_windBlocksAwake, s_grid.awakeBlockCount());
}

void noteExplosion(const Vector3f &position, float size, uint32_t time)
{
	s_explosions.push_back({glm::vec2(position.x, position.z), size, time});
}

glm::vec2 stirredAirAt(const Vector3f &position)
{
	const glm::vec2 velocity = s_grid.at(glm::vec2(position.x, position.z)).velocity;
	if (velocity == glm::vec2(0.f))
	{
		return velocity;
	}
	const float height = position.y - groundHeight(glm::vec2(position.x, position.z));
	return velocity * airShare(height);
}

const SmokeTrails &smokeTrails()
{
	return s_trails;
}

bool hasGlowingTrail(const WEAPON_STATS *psStats)
{
	const SmokeTrailStyle *style = trailStyle(psStats);
	return style != nullptr && style->glow > 0.f;
}

bool drawsTrails()
{
	return atmosphere_pass::active();
}

WindTexture windTexture()
{
	const glm::vec2 cellSize(static_cast<float>(WindGrid::CELL_SIZE));
	const glm::vec2 size = glm::vec2(s_windImage.width(), s_windImage.height()) * cellSize;
	WindTexture result;
	result.texture = s_windTexture;
	result.window = glm::vec4(glm::vec2(s_windowCell) * cellSize, 1.f / glm::max(size, cellSize));
	result.maxSpeed = WindGrid::WINDOW_MAX_SPEED;
	result.maxShift = WindGrid::WINDOW_MAX_SHIFT;
	result.age = std::min(s_windTextureAge, 0.1f); // it isn't updated while nothing reads it
	return result;
}

void shutdown()
{
	delete s_windTexture;
	s_windTexture = nullptr;
	s_windImage.clear();
	s_windTextureBehind = true;
}

} // namespace atmosphere
