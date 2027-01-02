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
#include "hazefield.h"
#include "smoketrails.h"
#include "windgrid.h"

#include "atmos.h"
#include "effects_destruction.h"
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

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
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

/// Loose material on the ground
struct Powder
{
	float amount;       ///< how easily it comes off, 0 to 1
	glm::vec3 albedo;
	float life;         ///< in seconds
};
static constexpr glm::vec3 SNOW(0.93f, 0.95f, 1.f);
static constexpr glm::vec3 SPRAY(0.82f, 0.88f, 0.92f);

/// A puff of dust, snow, spray or smoke that moves by itself
struct LoosePuff
{
	glm::vec3 position;
	glm::vec3 velocity;
	float ground;           ///< the ground's height where it started
	glm::vec3 albedo;
	float age;
	float life;
	float startRadius;
	float endRadius;
	float thickness;
	float seed;
	float rise = -4.f;      ///< vertical speed once it has slowed down
	bool disperses = false; ///< also thins as it spreads
	float pushed = 0.f;     ///< how far stirred air carried it
};
static constexpr size_t MAX_LOOSE_PUFFS = 1200;

struct Explosion
{
	glm::vec2 position;
	float height;
	float size;
	float force;            ///< how much it throws up (0 to 1)
	uint32_t time;
};

static WindGrid s_grid;
static glm::ivec2 s_worldSize(0);
static std::vector<Explosion> s_explosions;
static SmokeTrails s_trails;
static HazeField s_haze;
static std::vector<LoosePuff> s_loosePuffs;
/// The thickness of what was thrown up over each tile. Wraps around.
static constexpr int CLOUD_TILES = 64;
static std::array<float, CLOUD_TILES * CLOUD_TILES> s_clouds;
static std::vector<SmokeTrails::Flight> s_flights;
static std::vector<HotSpot> s_hotSpots;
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
/// How far an explosion tears trails apart, and how fast the torn smoke flies off, relative to its size
static constexpr float TEAR_RADIUS = 1.2f;
static constexpr float TEAR_MAX_RADIUS = 280.f;
static constexpr float TEAR_SPEED = 2.2f;
static constexpr float TEAR_MAX_SPEED = 340.f;
/// About the most puffs that one explosion tears out of trails
static constexpr float MAX_TORN_PUFFS = 120.f;
/// The share of the air's speed that moves trails. It's low because the grid doesn't know how high the air moves.
static constexpr float AIR_PUSHES_TRAILS = 0.15f;
/// The radius within which things cut through trails (world units)
static constexpr float ROCKET_CORE = 12.f;
static constexpr float SHELL_CORE = 8.f;
static constexpr float VTOL_CORE = 45.f;
/// Thrown pieces that are smaller don't cut trails
static constexpr float MIN_CUTTING_SIZE = 20.f;
/// How much wider smoke gets for each unit that stirred air carries it. It thins accordingly.
static constexpr float SPREAD_PER_PUSH = 0.5f;
/// Smaller explosions (ex. of bullets) neither tear trails nor melt snow
static constexpr float MIN_EXPLOSION_SIZE = 30.f;
/// The energy of a hit is its damage. Hits with less than this (ex. machine guns) throw nothing up,
/// and heavier ones approach a force of 1.
static constexpr float LEAST_IMPACT_ENERGY = 30.f;
static constexpr float IMPACT_ENERGY_SCALE = 170.f;
/// The share of a direct hit's damage that goes into the ground
static constexpr float IMPACT_THROUGH_OBJECT = 0.5f;
/// Hits of less force leave no smoke
static constexpr float SMOKING_FORCE = 0.2f;
/// Nothing more is thrown up where clouds are this thick
static constexpr float MOST_CLOUDS = 0.4f;
/// How far explosions and fires melt snow, relative to their size
static constexpr float EXPLOSION_HEAT = 1.6f;
static constexpr float EXPLOSION_MAX_HEAT = 350.f;
static constexpr float FIRE_HEAT = 1.3f;
static constexpr uint32_t EXPLOSION_HEAT_TIME = 250;
/// Until snow that they have melted would have reached the ground
static constexpr uint32_t HEAT_KEPT_TIME = 5000;
static constexpr size_t MAX_HOT_SPOTS = 64;
/// Explosions don't make the haze denser than this
static constexpr float EXPLOSIONS_MOST_HAZE = 0.45f;

/// Display only, so it isn't synchronized
static float randomShare()
{
	static uint32_t state = 0x2100u;
	state = state * 1664525u + 1013904223u;
	return static_cast<float>(state >> 8) / static_cast<float>(1u << 24);
}

static float randomBetween(float least, float most)
{
	return least + (most - least) * randomShare();
}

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

/// What each type of ground throws up. The same type looks different in each tileset (ex. TER_SAND is grass in the Rockies).
static Powder dryPowder(MAP_TILESET tileset, unsigned type)
{
	constexpr size_t TILESETS = 3;
	constexpr glm::vec3 GRASS(0.42f, 0.43f, 0.35f);
	constexpr glm::vec3 DRY_GRASS(0.53f, 0.48f, 0.40f);
	constexpr glm::vec3 GRAVEL(0.58f, 0.56f, 0.54f);
	constexpr glm::vec3 DEBRIS(0.48f, 0.47f, 0.45f);
	static const std::array<std::array<Powder, TER_MAX>, TILESETS> POWDERS = {{
		{{ // Arizona
			{1.f, glm::vec3(0.72f, 0.60f, 0.44f), 1.6f},   // TER_SAND
			{0.7f, glm::vec3(0.64f, 0.55f, 0.41f), 1.4f},  // TER_SANDYBRUSH
			{0.9f, glm::vec3(0.66f, 0.52f, 0.38f), 1.6f},  // TER_BAKEDEARTH
			{0.25f, glm::vec3(0.45f, 0.42f, 0.32f), 1.f},  // TER_GREENMUD
			{0.6f, glm::vec3(0.60f, 0.44f, 0.34f), 1.4f},  // TER_REDBRUSH
			{0.5f, glm::vec3(0.66f, 0.50f, 0.44f), 1.2f},  // TER_PINKROCK
			{0.15f, glm::vec3(0.50f, 0.49f, 0.47f), 1.f},  // TER_ROAD
			{0.6f, SPRAY, 0.5f},                           // TER_WATER
			{0.3f, glm::vec3(0.50f, 0.47f, 0.43f), 1.f},   // TER_CLIFFFACE
			{0.5f, glm::vec3(0.52f, 0.50f, 0.47f), 1.2f},  // TER_RUBBLE
			{0.55f, SNOW, 1.1f},                           // TER_SHEETICE
			{0.8f, SNOW, 1.1f},                            // TER_SLUSH
		}},
		{{ // Urban
			{0.6f, glm::vec3(0.50f, 0.45f, 0.39f), 1.2f},  // TER_SAND
			{0.6f, DEBRIS, 1.2f},                          // TER_SANDYBRUSH
			{0.6f, DEBRIS, 1.2f},                          // TER_BAKEDEARTH
			{0.2f, GRASS, 1.f},                            // TER_GREENMUD
			{0.35f, glm::vec3(0.56f, 0.54f, 0.46f), 1.2f}, // TER_REDBRUSH
			{0.5f, DEBRIS, 1.2f},                          // TER_PINKROCK
			{0.15f, glm::vec3(0.42f), 1.f},                // TER_ROAD
			{0.6f, SPRAY, 0.5f},                           // TER_WATER
			{0.3f, glm::vec3(0.48f, 0.40f, 0.37f), 1.f},   // TER_CLIFFFACE
			{0.5f, glm::vec3(0.40f, 0.40f, 0.39f), 1.2f},  // TER_RUBBLE
			{0.55f, SNOW, 1.1f},                           // TER_SHEETICE
			{0.8f, SNOW, 1.1f},                            // TER_SLUSH
		}},
		{{ // Rockies
			{0.2f, GRASS, 1.f},                            // TER_SAND
			{0.5f, DRY_GRASS, 1.2f},                       // TER_SANDYBRUSH
			{0.6f, GRAVEL, 1.4f},                          // TER_BAKEDEARTH
			{0.2f, GRASS, 1.f},                            // TER_GREENMUD
			{0.5f, DRY_GRASS, 1.2f},                       // TER_REDBRUSH
			{0.5f, GRAVEL, 1.2f},                          // TER_PINKROCK
			{0.15f, glm::vec3(0.50f), 1.f},                // TER_ROAD
			{0.6f, SPRAY, 0.5f},                           // TER_WATER
			{0.3f, glm::vec3(0.60f), 1.f},                 // TER_CLIFFFACE
			{0.4f, glm::vec3(0.50f, 0.48f, 0.45f), 1.2f},  // TER_RUBBLE
			{0.55f, SNOW, 1.1f},                           // TER_SHEETICE
			{0.8f, SNOW, 1.1f},                            // TER_SLUSH
		}},
	}};
	const size_t set = std::min(static_cast<size_t>(tileset), TILESETS - 1);
	return (type < TER_MAX) ? POWDERS[set][type] : Powder{0.f, glm::vec3(0.f), 1.f};
}

static Powder powderAt(const MAPTILE *psTile)
{
	const WT_CLASS weather = atmosGetWeatherEnabled() ? atmosGetWeatherType() : WT_NONE;
	const unsigned type = terrainType(psTile);
	Powder powder = dryPowder(currentMapTileset, type);
	if (type == TER_WATER || type == TER_SHEETICE || type == TER_SLUSH)
	{
		return powder;
	}
	if (weather == WT_SNOWING)
	{
		// Only what has just fallen
		return {type == TER_ROAD ? 0.15f : 0.3f, SNOW, 1.1f};
	}
	if (weather == WT_RAINING)
	{
		// Wet ground holds on to it
		powder.amount *= 0.2f;
	}
	return powder;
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

static bool hazeOn()
{
	return atmosphere_pass::active() && war_getBattleHaze();
}

/// Adds haze around `position`, in world units (see HazeField::add)
static void addHaze(glm::vec2 position, float radiusTiles, HazeField::Tile amount, float most = 1.f)
{
	if (hazeOn())
	{
		s_haze.add(position / static_cast<float>(TILE_UNITS), radiusTiles, amount, most);
	}
}

static void addHotSpot(const HotSpot &spot)
{
	if (s_hotSpots.size() >= MAX_HOT_SPOTS)
	{
		s_hotSpots.erase(s_hotSpots.begin());
	}
	s_hotSpots.push_back(spot);
}

static bool weatherFalls()
{
	return weatherEnhanced() && weatherActive();
}

/// Fires next to each other count as one
static void noteFire(const glm::vec3 &position, float amount)
{
	if (!weatherFalls())
	{
		return;
	}
	const float radius = amount * TILE_UNITS * FIRE_HEAT;
	for (HotSpot &spot : s_hotSpots)
	{
		if (spot.burning && glm::distance(spot.position, position) < std::max(spot.radius, radius) * 0.4f)
		{
			spot.end = graphicsTime;
			spot.radius = std::max(spot.radius, radius);
			return;
		}
	}
	addHotSpot({position, radius, graphicsTime, graphicsTime, true});
}

static void removeColdSpots()
{
	s_hotSpots.erase(std::remove_if(s_hotSpots.begin(), s_hotSpots.end(), [](const HotSpot &spot) {
		return graphicsTime > spot.end + HEAT_KEPT_TIME;
	}), s_hotSpots.end());
}

static void addLoosePuff(const LoosePuff &puff)
{
	if (s_loosePuffs.size() < MAX_LOOSE_PUFFS)
	{
		s_loosePuffs.push_back(puff);
	}
}

static size_t cloudIndex(glm::vec2 position)
{
	const int x = static_cast<int>(std::floor(position.x / TILE_UNITS)) & (CLOUD_TILES - 1);
	const int y = static_cast<int>(std::floor(position.y / TILE_UNITS)) & (CLOUD_TILES - 1);
	return static_cast<size_t>(y * CLOUD_TILES + x);
}

/// The share of new dust and smoke that may be added at `position`
static float roomForClouds(glm::vec2 position)
{
	return std::max(1.f - s_clouds[cloudIndex(position)] / MOST_CLOUDS, 0.f);
}

/// Throws about `count` puffs of loose material out and up around `position`
static void kickUp(glm::vec2 position, float spread, float outSpeed, float upSpeed, float size, float thickness, float count)
{
	if (!atmosphere_pass::active())
	{
		return;
	}
	MAPTILE *psTile = tileAt(position);
	if (psTile == nullptr || !TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(psTile))
	{
		return;
	}
	const Powder powder = powderAt(psTile);
	count *= powder.amount * roomForClouds(position) * ((war_getEffectsQuality() == EFFECTS_QUALITY::LOW) ? 0.5f : 1.f);
	for (; count > 0.f; count -= 1.f)
	{
		if (count < 1.f && randomShare() >= count)
		{
			return;
		}
		const float angle = randomBetween(0.f, glm::two_pi<float>());
		const glm::vec2 out(std::cos(angle), std::sin(angle));
		const glm::vec2 from = position + out * (spread * std::sqrt(randomShare()));
		const float speed = outSpeed * randomBetween(0.5f, 1.f);
		LoosePuff puff;
		puff.ground = groundHeight(from);
		puff.position = glm::vec3(from.x, puff.ground + size * 0.35f, from.y);
		puff.velocity = glm::vec3(out.x * speed, upSpeed * randomBetween(0.5f, 1.2f), out.y * speed);
		puff.albedo = powder.albedo;
		puff.age = 0.f;
		puff.life = powder.life * randomBetween(0.7f, 1.3f);
		puff.startRadius = size * randomBetween(0.4f, 0.6f);
		puff.endRadius = size * randomBetween(1.1f, 1.6f);
		puff.thickness = thickness * randomBetween(0.6f, 1.f);
		puff.seed = randomShare();
		addLoosePuff(puff);
	}
}

void spreadByAir(float pushed, float &radius, float &thickness)
{
	const float wider = 1.f + pushed * SPREAD_PER_PUSH / std::max(radius, 1.f);
	radius *= wider;
	thickness /= wider * wider;
}

static float puffRadius(const LoosePuff &puff)
{
	return glm::mix(puff.startRadius, puff.endRadius, std::sqrt(puff.age / puff.life));
}

static void updateLoosePuffs(float seconds)
{
	const float slowing = std::exp(-3.2f * seconds);
	size_t kept = 0;
	s_clouds.fill(0.f);
	for (LoosePuff &puff : s_loosePuffs)
	{
		puff.age += seconds;
		if (puff.age >= puff.life)
		{
			continue;
		}
		// It slows down to the speed of the air, and settles or rises
		const glm::vec2 air = airAt(puff.position, puff.position.y - puff.ground) * 0.6f;
		puff.pushed += glm::length(air) * seconds;
		puff.velocity.x = air.x + (puff.velocity.x - air.x) * slowing;
		puff.velocity.z = air.y + (puff.velocity.z - air.y) * slowing;
		puff.velocity.y = puff.rise + (puff.velocity.y - puff.rise) * slowing;
		puff.position += puff.velocity * seconds;
		if (!puff.disperses)
		{
			// Spread over the tile. The factor is for the soft edge of puffs.
			const float age = puff.age / puff.life;
			const float radius = puffRadius(puff);
			s_clouds[cloudIndex(glm::vec2(puff.position.x, puff.position.z))] += puff.thickness * (1.f - age) * radius * radius * (0.4f * glm::pi<float>() / (TILE_UNITS * TILE_UNITS));
		}
		s_loosePuffs[kept++] = puff;
	}
	s_loosePuffs.resize(kept);
}

/// Adds a puff of smoke that was torn from a trail
static void addTornPuff(const SmokeTrails::Torn &piece, const glm::vec3 &position, const glm::vec3 &velocity, float ground, float thickness)
{
	LoosePuff puff;
	puff.position = position;
	puff.velocity = velocity;
	puff.ground = ground;
	puff.albedo = glm::vec3(0.72f, 0.70f, 0.67f);
	puff.age = 0.f;
	puff.life = randomBetween(1.1f, 1.8f);
	puff.startRadius = std::max(piece.radius * 1.3f, 12.f);
	puff.endRadius = glm::clamp(puff.startRadius * randomBetween(2.6f, 3.6f), 45.f, 95.f);
	puff.thickness = piece.opacity * thickness * randomBetween(0.8f, 1.2f);
	puff.seed = randomShare();
	puff.disperses = true;
	addLoosePuff(puff);
}

static void addFlight(uint32_t source, const Position &from, const Position &to, float radius)
{
	s_flights.push_back({source, glm::vec3(from.x, from.z, from.y), glm::vec3(to.x, to.z, to.y), radius});
}

/// Cuts and frays the trails that something flew through, and pulls some of their smoke along
static void flyThroughTrails()
{
	static std::vector<SmokeTrails::Torn> pieces;
	pieces.clear();
	s_trails.flyThrough(s_flights, pieces);
	s_flights.clear();
	for (const SmokeTrails::Torn &piece : pieces)
	{
		constexpr int PUFFS = 4;
		const float ground = groundHeight(glm::vec2(piece.from.x, piece.from.z));
		for (int i = 0; i < PUFFS; ++i)
		{
			const glm::vec3 astray(randomBetween(-1.f, 1.f), randomBetween(-1.f, 1.f), randomBetween(-1.f, 1.f));
			addTornPuff(piece, glm::mix(piece.from, piece.to, randomShare()), piece.flight * randomBetween(90.f, 330.f) + astray * 40.f, ground, 0.8f);
		}
	}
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
		const Position from = interpolateObjectSpacetime(psProj, std::max(before, psProj->prevSpacetime.time)).pos;
		addFlight(psProj->id, from, to, (wake == &ROCKET_WAKE) ? ROCKET_CORE : SHELL_CORE);
		const float height = static_cast<float>(to.z - map_Height(gameWorld.map, to.x, to.y));
		const float strength = 1.f - glm::smoothstep(WAKE_FADE_START, WAKE_FADE_END, height);
		if (strength <= 0.f)
		{
			continue;
		}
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

/// Wreckage that flies through trails cuts them
static void addThrownPieces(float seconds)
{
	const WindArea view = viewArea();
	destructionVisitFlying(seconds, [&view](const glm::vec3 &from, const glm::vec3 &to, float size) {
		constexpr glm::vec3 TO_MAP(1.f, 1.f, -1.f);
		if (size >= MIN_CUTTING_SIZE && isInside(view, glm::vec2(to.x, -to.z)))
		{
			s_flights.push_back({0, from * TO_MAP, to * TO_MAP, std::min(size * 0.4f, VTOL_CORE)});
		}
	});
}

static void stirWithDroid(const DROID *psDroid, float seconds)
{
	const Position now = interpolateObjectSpacetime(psDroid, graphicsTime).pos;
	const glm::vec2 position = groundPosition(now);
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
		addFlight(psDroid->id, now - Position(static_cast<int>(travelled.x), static_cast<int>(travelled.y), 0), now, VTOL_CORE * size);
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

/// Adds the dust, smoke and haze of an explosion or a hit
static void throwUp(const Explosion &explosion)
{
	MAPTILE *psTile = tileAt(explosion.position);
	if (explosion.force <= 0.f || !atmosphere_pass::active() || psTile == nullptr || !TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(psTile))
	{
		return;
	}
	// Less of it reaches the ground from higher up
	const float ground = groundHeight(explosion.position);
	const float reach = 60.f + 260.f * explosion.force;
	const float force = explosion.force * (1.f - glm::smoothstep(0.3f * reach, reach, explosion.height - ground));
	if (force <= 0.f)
	{
		return;
	}
	const float room = roomForClouds(explosion.position);
	kickUp(explosion.position, 10.f + 50.f * force, 70.f + 330.f * force, 25.f + 125.f * force, 24.f + 80.f * force, 0.4f + 0.22f * force, 1.f + 13.f * force);
	if (force >= SMOKING_FORCE)
	{
		// Heavy hits leave a cloud of smoke
		const float size = 60.f + 140.f * force;
		for (float puffs = (1.f + 2.5f * force) * room; puffs > randomShare(); puffs -= 1.f)
		{
			const float angle = randomBetween(0.f, glm::two_pi<float>());
			const float out = size * 0.3f * std::sqrt(randomShare());
			const glm::vec2 place = explosion.position + glm::vec2(std::cos(angle), std::sin(angle)) * out;
			LoosePuff puff;
			puff.ground = ground;
			puff.position = glm::vec3(place.x, ground + size * randomBetween(0.2f, 0.5f), place.y);
			puff.velocity = glm::vec3(std::cos(angle) * size * 0.4f, size * randomBetween(1.2f, 2.6f), std::sin(angle) * size * 0.4f);
			puff.albedo = glm::vec3(randomBetween(0.24f, 0.36f));
			puff.age = 0.f;
			puff.life = randomBetween(1.f, 1.7f) * (0.8f + 0.6f * force);
			puff.startRadius = size * randomBetween(0.22f, 0.32f);
			puff.endRadius = size * randomBetween(0.45f, 0.65f);
			puff.thickness = randomBetween(0.5f, 0.75f) * (0.7f + 0.5f * force);
			puff.seed = randomShare();
			addLoosePuff(puff);
		}
	}
	const bool onWater = terrainType(psTile) == TER_WATER;
	const float amount = 0.01f + 0.11f * force;
	addHaze(explosion.position, 1.4f + 2.f * force, {amount, onWater ? 0.f : amount * powderAt(psTile).amount * 0.8f}, EXPLOSIONS_MOST_HAZE);
}

/// Tears the trails around an explosion into puffs that fly off
static void tearTrails(const Explosion &explosion)
{
	if (explosion.size < MIN_EXPLOSION_SIZE || !atmosphere_pass::active())
	{
		return;
	}
	static std::vector<SmokeTrails::Torn> pieces;
	pieces.clear();
	const glm::vec3 center(explosion.position.x, explosion.height, explosion.position.y);
	const float reach = std::min(explosion.size * TEAR_RADIUS, TEAR_MAX_RADIUS);
	s_trails.tear(center, reach, pieces);
	const float speed = std::min(explosion.size * TEAR_SPEED, TEAR_MAX_SPEED);
	const float share = std::min(1.f, MAX_TORN_PUFFS / (static_cast<float>(pieces.size()) * 2.5f + 1.f));
	for (const SmokeTrails::Torn &piece : pieces)
	{
		const glm::vec2 middle((piece.from.x + piece.to.x) * 0.5f, (piece.from.z + piece.to.z) * 0.5f);
		const float ground = groundHeight(middle);
		const float length = glm::distance(piece.from, piece.to);
		const int puffs = glm::clamp(static_cast<int>(length / (piece.radius * 2.f + 12.f) + 0.5f), 1, 3);
		for (int i = 0; i < puffs; ++i)
		{
			if (randomShare() >= share)
			{
				continue;
			}
			const glm::vec3 position = glm::mix(piece.from, piece.to, (static_cast<float>(i) + randomShare()) / static_cast<float>(puffs));
			const glm::vec3 away = position - center;
			const float distance = std::max(glm::length(away), 1.f);
			const glm::vec3 astray(randomBetween(-1.f, 1.f), randomBetween(-0.6f, 1.f), randomBetween(-1.f, 1.f));
			glm::vec3 velocity = (away / distance * randomBetween(0.5f, 1.1f) + astray * 0.4f) * (speed * (1.f - 0.6f * std::min(distance / reach, 1.f)));
			velocity.y = velocity.y * 0.6f + 20.f;
			addTornPuff(piece, position, velocity, ground, 1.f);
		}
		if (piece.from.y - ground < 200.f)
		{
			// Some of it stays near the ground
			addHaze(middle, 1.6f, {0.02f * piece.opacity, 0.f}, EXPLOSIONS_MOST_HAZE);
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
		throwUp(explosion);
		tearTrails(explosion);
		if (explosion.size >= MIN_EXPLOSION_SIZE)
		{
			addHotSpot({glm::vec3(explosion.position.x, explosion.height, explosion.position.y), std::min(explosion.size * EXPLOSION_HEAT, EXPLOSION_MAX_HEAT),
				explosion.time, explosion.time + EXPLOSION_HEAT_TIME, false});
		}
		if (explosion.size > 0.f)
		{
			s_grid.addBlast(explosion.position, std::min(explosion.size * BLAST_RADIUS, BLAST_MAX_RADIUS), std::min(explosion.size * BLAST_SPEED, BLAST_MAX_SPEED));
		}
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
	s_haze.clear();
	s_loosePuffs.clear();
	s_hotSpots.clear();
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
		s_haze.resize(gameWorld.map.width, gameWorld.map.height);
	}

	if (!weatherFalls() && !atmosphere_pass::active())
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
			addThrownPieces(s_airAge);
			flyThroughTrails();
			removeColdSpots();
			stirWithExplosions();
			s_grid.update(s_airAge, viewArea());
			s_airAge = 0.f;
			s_windTextureBehind = true;
			airMovedOn = true;
		}
		updateLoosePuffs(seconds);
		if (hazeOn())
		{
			s_haze.update(seconds);
		}
		else if (s_haze.any())
		{
			s_haze.clear();
		}
		updateTrails(seconds);
	}
	// Only weather and haze read the texture. If possible, update it in a frame that doesn't also update the grid.
	const bool windIsRead = weatherFalls() || (atmosphere_pass::active() && s_haze.any());
	if (windIsRead && (!airMovedOn || seconds >= AIR_STEP_SECONDS))
	{
		updateWindTexture();
	}
	WZ_PERF_COUNT(C_windBlocksAwake, s_grid.awakeBlockCount());
}

void noteExplosion(const Vector3f &position, float size, float force, uint32_t time)
{
	s_explosions.push_back({glm::vec2(position.x, position.z), position.y, size, force, time});
}

void noteImpact(const Vector3f &position, const WEAPON_STATS &stats, bool onObject, uint32_t time)
{
	switch (stats.weaponSubClass)
	{
	case WSC_ENERGY:
	case WSC_FLAME:
	case WSC_ELECTRONIC:
	case WSC_EMP:
	case WSC_COMMAND:
		return;
	default:
		break;
	}
	// The base damage, because battles shouldn't get dustier with research
	const float direct = static_cast<float>(stats.base.damage) * (onObject ? IMPACT_THROUGH_OBJECT : 1.f);
	const float energy = direct + static_cast<float>(stats.base.radiusDamage);
	const float force = 1.f - std::exp(-std::max(energy - LEAST_IMPACT_ENERGY, 0.f) / IMPACT_ENERGY_SCALE);
	if (force > 0.f)
	{
		noteExplosion(position, 0.f, force, time);
	}
}

void noteSteam(const Vector3f &position)
{
	if (!isInside(viewArea(), glm::vec2(position.x, position.z)))
	{
		return;
	}
	// A jet of small puffs that slow down, spread and thin
	constexpr float PUFFS_PER_SECOND = 28.f;
	const float seconds = graphicsTimeAdjustedIncrement(1.f);
	for (float puffs = PUFFS_PER_SECOND * seconds; puffs > randomShare(); puffs -= 1.f)
	{
		LoosePuff puff;
		puff.velocity = glm::vec3(randomBetween(-9.f, 9.f), randomBetween(60.f, 125.f), randomBetween(-9.f, 9.f));
		puff.age = seconds * randomShare();
		puff.position = position + puff.velocity * puff.age;
		puff.ground = groundHeight(glm::vec2(position.x, position.z));
		puff.albedo = glm::vec3(0.90f, 0.92f, 0.94f);
		puff.life = randomBetween(0.8f, 1.5f);
		puff.startRadius = randomBetween(2.5f, 4.f);
		puff.endRadius = randomBetween(13.f, 20.f);
		puff.thickness = randomBetween(0.35f, 0.55f);
		puff.seed = randomShare();
		puff.rise = 28.f;
		puff.disperses = true;
		addLoosePuff(puff);
	}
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

const HazeField &hazeField()
{
	return s_haze;
}

glm::vec3 dustAlbedo()
{
	if (atmosGetWeatherEnabled() && atmosGetWeatherType() == WT_SNOWING)
	{
		return SNOW;
	}
	if (currentMapTileset == MAP_TILESET::ARIZONA)
	{
		// Paler than the sand, on which it couldn't be seen otherwise
		return glm::vec3(0.76f, 0.66f, 0.57f);
	}
	return dryPowder(currentMapTileset, TER_BAKEDEARTH).albedo;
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

void addLoosePuffs()
{
	for (const LoosePuff &loose : s_loosePuffs)
	{
		const float age = loose.age / loose.life;
		atmosphere_pass::Puff puff;
		puff.position = loose.position;
		puff.radius = puffRadius(loose);
		const float left = 1.f - age;
		puff.thickness = loose.thickness * (loose.disperses ? left * left * left : left) * std::min(1.f, 0.3f + age * 8.f);
		spreadByAir(loose.pushed, puff.radius, puff.thickness);
		puff.albedo = loose.albedo;
		puff.seed = loose.seed;
		atmosphere_pass::addPuff(puff);
	}
}

void noteBurning(const Vector3f &position, float amount)
{
	const glm::vec2 place(position.x, position.z);
	MAPTILE *psTile = tileAt(place);
	if (psTile == nullptr || !TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(psTile))
	{
		return;
	}
	noteFire(position, amount);
	addHaze(place, 1.8f, {0.02f * amount * graphicsTimeAdjustedIncrement(1.f), 0.f});
}

void noteCollapse(glm::vec2 middle, glm::vec2 halfSize)
{
	if (!atmosphere_pass::active())
	{
		return;
	}
	const int puffs = (war_getEffectsQuality() == EFFECTS_QUALITY::LOW) ? 7 : 14;
	for (int i = 0; i < puffs; ++i)
	{
		// From all over the footprint, which the structure covers at first
		const float angle = (static_cast<float>(i) + randomShare()) / static_cast<float>(puffs) * glm::two_pi<float>();
		const glm::vec2 out(std::cos(angle), std::sin(angle));
		const glm::vec2 from = middle + out * halfSize / std::max(std::abs(out.x), std::abs(out.y)) * randomBetween(0.25f, 1.f);
		const float speed = randomBetween(70.f, 220.f);
		LoosePuff puff;
		puff.ground = groundHeight(from);
		puff.position = glm::vec3(from.x, puff.ground + 20.f, from.y);
		puff.velocity = glm::vec3(out.x * speed, randomBetween(20.f, 90.f), out.y * speed);
		puff.albedo = glm::vec3(0.56f, 0.53f, 0.48f) * randomBetween(0.85f, 1.1f);
		puff.age = 0.f;
		puff.life = randomBetween(1.8f, 3.2f);
		puff.startRadius = randomBetween(28.f, 42.f);
		puff.endRadius = randomBetween(85.f, 130.f);
		puff.thickness = randomBetween(0.6f, 1.f);
		puff.seed = randomShare();
		addLoosePuff(puff);
	}
	addHaze(middle, 1.5f + glm::length(halfSize) / TILE_UNITS, {0.f, 0.05f}, EXPLOSIONS_MOST_HAZE);
}

const std::vector<HotSpot> &hotSpots()
{
	return s_hotSpots;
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
