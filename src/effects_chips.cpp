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
#include "effects_chips.h"

#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/piedraw.h"
#include "lib/ivis_opengl/pietypes.h"
#include "chip_motion.h"
#include "display3d.h"
#include "game_world.h"
#include "map.h"
#include "spawn_ring.h"
#include "statsdef.h"
#include "warzoneconfig.h"
#include "weapon_effects.h"
#include "wrappers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

static constexpr uint32_t TIME_WRAP = 1u << 24;  // record times are milliseconds modulo 2^24 (exact in a float)
static constexpr size_t RING_CAPACITY = 8192;
static constexpr int MAX_HOPS = 3;
static constexpr float SMALL_CHIP_SIZE = 14.f;    // chips smaller across than this get a simpler shape (about 5 pixels at the usual zoom)
static constexpr int SPAWN_MARGIN = 4;           // chips are thrown on screen and this many tiles around it

enum ChipFamily : uint32_t
{
	FAMILY_CLOD = 0,
	FAMILY_ROCK = 1,
	FAMILY_FLAKE = 2,
	FAMILY_SPLINTER = 3,
};

enum ChipFlags : uint32_t
{
	CHIP_SINK = 1,
	CHIP_VANISH = 2,
	CHIP_CRUMBLE = 4,
};

struct Range
{
	float lo, hi;
	float at(float t) const { return lo + (hi - lo) * t; }
};

struct ChipMaterial
{
	uint8_t lo[3], hi[3];
	ChipFamily family;
	float bounce;       // scales restitution
	bool crumble;       // breaks up on landing
	float paintShare;   // share of chips in the hit droid's player color
	float scorchShare;  // share of chips burned dark by explosive rounds
};

enum MaterialId
{
	MAT_SAND, MAT_EARTH, MAT_ROCK, MAT_CONCRETE, MAT_SNOW, MAT_METAL, MAT_COUNT
};

// Ground materials are darker than the terrain they come from, like freshly turned soil
static const ChipMaterial materials[MAT_COUNT] = {
	{{150, 124, 88},  {178, 150, 110}, FAMILY_CLOD, 0.8f, true, 0.f, 0.f},    // sand
	{{66, 50, 38},    {100, 76, 58},   FAMILY_CLOD, 0.85f, false, 0.f, 0.f},  // earth, clay, mud
	{{84, 78, 72},    {124, 114, 104}, FAMILY_ROCK, 1.f, false, 0.f, 0.f},    // rock
	{{108, 106, 100}, {148, 144, 138}, FAMILY_ROCK, 0.95f, false, 0.f, 0.f},  // concrete, asphalt
	{{168, 178, 190}, {204, 212, 222}, FAMILY_CLOD, 0.6f, true, 0.f, 0.f},    // snow, ice
	{{92, 94, 98},    {150, 152, 158}, FAMILY_FLAKE, 1.15f, false, 0.4f, 0.15f} // metal
};

struct ChipSettings
{
	Range size = {6.f, 24.f};         // across, world units
	float sizeExponent = 1.5f;        // of the truncated power law sizes are drawn from
	Range restitution = {0.4f, 0.5f};
	float retention = 0.55f;
	Range count = {3.f, 6.f};
	Range speed = {220.f, 380.f};
	float cone = 45.f;                // half-angle around the spray axis, degrees
	float skew = 0.6f;                // how far the spray leans along the shot
	Range life = {1.8f, 3.0f};        // seconds
	Range spin = {6.f, 19.f};         // rad/s
};

static const std::vector<uint32_t> RING_LIFETIMES = {1600, 2000, 2800}; // ms (see LifetimeRings)

/// Chips drawn with the same number of corners
struct ChipSet
{
	ChipSet(size_t capacity, int rimCorners) : rings(capacity, RING_LIFETIMES), rimCorners(rimCorners) {}
	LifetimeRings<gfx_api::ChipSpawnRecord> rings;
	std::unique_ptr<gfx_api::buffer> corners;
	std::unique_ptr<gfx_api::buffer> sharedCorners; // for the depth prepass
	std::unique_ptr<gfx_api::buffer> sharedIndices;
	int rimCorners;                    // around the rim, at most
	int cornerCount() const { return rimCorners * 2 * 3; } // a triangle to each of the two apexes for each rim edge
};

struct ChipsState
{
	ChipSet largeChips{RING_CAPACITY / 2, 7};
	ChipSet smallChips{RING_CAPACITY, 4};
	std::array<ChipSet *, 2> sets() { return {&largeChips, &smallChips}; }
	size_t liveCount() const { return largeChips.rings.liveCount() + smallChips.rings.liveCount(); }
	void clear()
	{
		largeChips.rings.clear();
		smallChips.rings.clear();
	}
	std::unique_ptr<gfx_api::texture> grime;
	std::unique_ptr<gfx_api::texture> gloss;
	bool gpuReady = false;
	bool gpuFailed = false;
	bool drawRegistered = false;
	ChipSettings settings;
};

static ChipsState& chipsState()
{
	static ChipsState s;
	return s;
}

// ---------------------------------------------------------------- terrain

static bool renderOnMap(float x, float z)
{
	return worldOnMap(gameWorld.map, static_cast<int>(x), static_cast<int>(-z));
}

/// Ground height at a drawn position (x, height, -map y)
static float groundHeight(float x, float z)
{
	if (!renderOnMap(x, z))
	{
		return -100000.f;
	}
	return static_cast<float>(map_Height(gameWorld.map, static_cast<int>(x), static_cast<int>(-z)));
}

static glm::vec2 groundSlope(float x, float z)
{
	const float maxX = static_cast<float>((gameWorld.map.width << TILE_SHIFT) - 1);
	const float maxY = static_cast<float>((gameWorld.map.height << TILE_SHIFT) - 1);
	return chipGroundSlope(groundHeight, x, z, {0.f, -maxY}, {maxX, 0.f});
}

static glm::vec3 groundNormal(const glm::vec2& slope)
{
	return glm::normalize(glm::vec3(-slope.x, 1.f, -slope.y));
}

static MaterialId groundMaterial(uint8_t terrainType)
{
	switch (terrainType)
	{
	case TER_SAND:
	case TER_SANDYBRUSH:
		return MAT_SAND;
	case TER_PINKROCK:
	case TER_CLIFFFACE:
		return MAT_ROCK;
	case TER_ROAD:
	case TER_RUBBLE:
		return MAT_CONCRETE;
	case TER_SHEETICE:
	case TER_SLUSH:
		return MAT_SNOW;
	default:
		return MAT_EARTH;
	}
}

// ---------------------------------------------------------------- spawning

/// A direction within `halfAngle` of `axis`, uniform over the cap
static glm::vec3 coneDirection(const glm::vec3& axis, float halfAngle, std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	const float cosT = 1.f - unit(rng) * (1.f - std::cos(halfAngle));
	const float sinT = std::sqrt(std::max(0.f, 1.f - cosT * cosT));
	const float phi = 6.2831853f * unit(rng);
	const glm::vec3 helper = std::fabs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
	const glm::vec3 u = glm::normalize(glm::cross(axis, helper));
	const glm::vec3 v = glm::cross(axis, u);
	return glm::normalize(axis * cosT + (u * std::cos(phi) + v * std::sin(phi)) * sinT);
}

/// Size from a truncated power law between the bounds: small chips are more common
static float drawSize(const Range& bounds, float exponent, float u)
{
	if (std::fabs(exponent - 1.f) < 0.01f)
	{
		return bounds.lo * std::pow(bounds.hi / bounds.lo, u);
	}
	const float lo = std::pow(bounds.lo, 1.f - exponent);
	const float hi = std::pow(bounds.hi, 1.f - exponent);
	return std::pow(lo + u * (hi - lo), 1.f / (1.f - exponent));
}

/// Chips per impact relative to the setting's count, by weapon class (0: none)
static float weaponChipScale(const WEAPON_STATS& stats)
{
	switch (stats.weaponSubClass)
	{
	case WSC_MORTARS:
	case WSC_HOWITZERS:
	case WSC_BOMB:
		return 1.5f;
	case WSC_CANNON:
	case WSC_ROCKET:
	case WSC_MISSILE:
	case WSC_SLOWMISSILE:
	case WSC_SLOWROCKET:
	case WSC_GAUSS:
	case WSC_AAGUN:
		return 1.f;
	case WSC_MGUN:
		return 1.f;  // a single chip on some hits (see chipsSpawnImpact)
	default:
		return 0.f;  // energy, flame, electronic: nothing solid to throw
	}
}

static bool weaponIsExplosive(const WEAPON_STATS& stats)
{
	return stats.weaponSubClass != WSC_MGUN && stats.weaponSubClass != WSC_GAUSS && stats.weaponSubClass != WSC_AAGUN;
}

static uint32_t packRgb(float r, float g, float b)
{
	auto channel = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.f, 255.f) + 0.5f); };
	return (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

/// The chip's base color (sRGB): the material's range, or for chips from a droid, its paint or burned dark
static uint32_t chipColor(const ChipMaterial& material, const ImpactContext& impact, bool explosive, std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	const float pick = unit(rng);
	const float t = unit(rng);
	const float shade = std::min(impact.shade, 1.f);
	auto shaded = [shade](const glm::vec3& c) { return packRgb(c.r * shade, c.g * shade, c.b * shade); };
	if (impact.surface == ImpactSurface::Droid && impact.paint.byte.a != 0 && pick < material.paintShare)
	{
		// Painted metal: the player color, a little darker and less saturated than the vehicle's highlights
		const glm::vec3 paint(impact.paint.byte.r, impact.paint.byte.g, impact.paint.byte.b);
		const float luma = glm::dot(paint, glm::vec3(0.3f, 0.59f, 0.11f));
		const glm::vec3 c = glm::mix(glm::vec3(luma), paint, 0.85f) * (0.6f + 0.2f * t);
		return shaded(c);
	}
	if (explosive && pick > 1.f - material.scorchShare)
	{
		return packRgb(22.f + 26.f * t, 20.f + 22.f * t, 18.f + 20.f * t);
	}
	return shaded(glm::mix(glm::vec3(material.lo[0], material.lo[1], material.lo[2]), glm::vec3(material.hi[0], material.hi[1], material.hi[2]), t));
}

bool chipsActive()
{
	return war_getImpactDebris() && !headlessGameMode() && !chipsState().gpuFailed;
}

void chipsSpawnImpact(const WEAPON_STATS& stats, const Vector3i& position, const ImpactContext& impact, unsigned effectTime)
{
	if (!chipsActive())
	{
		return;
	}
	if (!clipXYNear(position.x, position.z, SPAWN_MARGIN))
	{
		return; // far off screen they would only take space from those that can be seen
	}
	ChipsState& s = chipsState();
	const ChipSettings& settings = s.settings;
	std::mt19937 rng(impact.seed);
	std::uniform_real_distribution<float> unit(0.f, 1.f);

	const float scale = weaponChipScale(stats);
	if (scale <= 0.f || impact.surface == ImpactSurface::Water || impact.surface == ImpactSurface::Cyborg
		|| impact.surface == ImpactSurface::Air)
	{
		return;
	}
	int count = static_cast<int>(std::round(settings.count.at(unit(rng)) * scale));
	if (stats.weaponSubClass == WSC_MGUN)
	{
		count = (unit(rng) < 0.3f) ? 1 : 0;
	}
	if (count <= 0)
	{
		return;
	}

	// Drawn coordinates: x, height, -map y
	const glm::vec3 impactPos(position.x, position.y, -static_cast<float>(position.z));
	glm::vec3 travel(impact.direction.x, impact.direction.y, -impact.direction.z);
	travel = glm::length(travel) > 0.f ? glm::normalize(travel) : glm::vec3(0.f, -1.f, 0.f);
	const glm::vec3 travelFlat(travel.x, 0.f, travel.z);

	MaterialId materialId;
	glm::vec3 axis;
	glm::vec3 start = impactPos;
	float coneScale = 1.f;
	switch (impact.surface)
	{
	case ImpactSurface::Droid:
		materialId = MAT_METAL;
		break;
	case ImpactSurface::Structure:
		materialId = MAT_CONCRETE;
		break;
	case ImpactSurface::Feature:
		materialId = MAT_ROCK;
		break;
	default:
		materialId = groundMaterial(impact.terrainType);
		break;
	}
	if (impact.surface == ImpactSurface::Ground)
	{
		// Around the ground normal, leaning along the shot: low hits throw forward, steep ones a crown
		axis = glm::normalize(groundNormal(groundSlope(impactPos.x, impactPos.z)) + settings.skew * travelFlat);
		start.y = std::max(impactPos.y, groundHeight(impactPos.x, impactPos.z));
	}
	else
	{
		// Back toward the shooter and up, rather than through the hull
		axis = glm::normalize(-0.8f * travelFlat + glm::vec3(0.f, 1.f, 0.f));
		coneScale = 1.3f;
	}
	const ChipMaterial& material = materials[materialId];
	const bool explosive = weaponIsExplosive(stats);
	const float coneAngle = glm::radians(settings.cone) * coneScale;

	for (int i = 0; i < count; ++i)
	{
		const float size = drawSize(settings.size, settings.sizeExponent, unit(rng));
		const float sizeT = (size - settings.size.lo) / std::max(1.f, settings.size.hi - settings.size.lo);

		ChipPath path;
		path.radius = 0.5f * size;
		path.p0 = start + glm::vec3(0.f, path.radius + 2.f, 0.f);
		path.v0 = coneDirection(axis, coneAngle, rng) * settings.speed.at(unit(rng)) * (1.f - 0.25f * sizeT);
		path.maxHops = MAX_HOPS;
		path.restitution = std::min(0.8f, settings.restitution.at(unit(rng)) * material.bounce);
		path.retention = settings.retention;
		path.spin = settings.spin.at(unit(rng)) * (1.f - 0.4f * sizeT);
		if (!chipSolveLanding(path.p0, path.v0, path.radius, CHIP_GRAVITY, groundHeight, path.t1))
		{
			continue;
		}
		const glm::vec2 landing(path.p0.x + path.v0.x * path.t1, path.p0.z + path.v0.z * path.t1);
		if (!renderOnMap(landing.x, landing.y))
		{
			continue;
		}
		path.slope = groundSlope(landing.x, landing.y);

		// What the chip lands on
		uint32_t flags = 0;
		const MAPTILE *tile = mapTile(gameWorld.map, map_coord(static_cast<int>(landing.x)), map_coord(static_cast<int>(-landing.y)));
		if (terrainType(tile) == TER_WATER)
		{
			flags |= CHIP_SINK;
		}
		else if (TileHasStructure(tile))
		{
			flags |= CHIP_VANISH;
		}
		else if (material.crumble)
		{
			flags |= CHIP_CRUMBLE;
		}
		int hops = MAX_HOPS;
		if (terrainType(tile) == TER_CLIFFFACE || glm::length(path.slope) > 0.9f)
		{
			hops = 0; // too steep to bounce: it slides to rest
		}

		const float life = std::max(settings.life.at(unit(rng)), path.t1 / 0.6f);
		const uint32_t lifeMs = static_cast<uint32_t>(life * 1000.f);
		const uint32_t packed = static_cast<uint32_t>(material.family)
			| (flags << 2)
			| (static_cast<uint32_t>(hops) << 6)
			| (static_cast<uint32_t>(std::round(path.restitution * 255.f)) << 8)
			| (static_cast<uint32_t>(std::round(path.retention * 255.f)) << 16);
		const uint32_t seed = (impact.seed + static_cast<uint32_t>(i) * 0x9e3779b9u) & 0xffffffu;

		gfx_api::ChipSpawnRecord record;
		record.c0 = glm::vec4(path.p0, static_cast<float>(effectTime % TIME_WRAP));
		record.c1 = glm::vec4(path.v0, static_cast<float>(lifeMs));
		record.c2 = glm::vec4(path.t1, path.slope.x, path.slope.y, static_cast<float>(packed));
		record.c3 = glm::vec4(path.radius, path.spin, static_cast<float>(seed), static_cast<float>(chipColor(material, impact, explosive, rng)));
		(size < SMALL_CHIP_SIZE ? s.smallChips : s.largeChips).rings.append(record, lifeMs, effectTime + lifeMs);
	}
}

// ---------------------------------------------------------------- GPU resources

/// Per vertex: rim index, apex side, corner within the triangle, rim corners at most (see chip.glsl)
static bool createCorners(ChipSet& set)
{
	std::vector<glm::vec4> corners;
	corners.reserve(static_cast<size_t>(set.cornerCount()));
	for (float side : {1.f, -1.f})
	{
		for (int k = 0; k < set.rimCorners; ++k)
		{
			for (int c = 0; c < 3; ++c)
			{
				corners.emplace_back(static_cast<float>(k), side, static_cast<float>(c), static_cast<float>(set.rimCorners));
			}
		}
	}
	// The rim's corners, then both apexes
	const float most = static_cast<float>(set.rimCorners);
	std::vector<glm::vec4> shared;
	for (int k = 0; k < set.rimCorners; ++k)
	{
		shared.emplace_back(static_cast<float>(k), 1.f, 3.f, most);
	}
	shared.emplace_back(0.f, 1.f, 0.f, most);
	shared.emplace_back(0.f, -1.f, 0.f, most);
	std::vector<uint16_t> indices;
	for (int apex : {set.rimCorners, set.rimCorners + 1})
	{
		for (int k = 0; k < set.rimCorners; ++k)
		{
			indices.push_back(static_cast<uint16_t>(apex));
			indices.push_back(static_cast<uint16_t>(k));
			indices.push_back(static_cast<uint16_t>((k + 1) % set.rimCorners));
		}
	}
	auto upload = [](gfx_api::buffer::usage usage, const auto& data, const char *name) {
		std::unique_ptr<gfx_api::buffer> buffer(gfx_api::context::get().create_buffer_object(usage, gfx_api::context::buffer_storage_hint::static_draw, name));
		if (buffer)
		{
			buffer->upload(data.size() * sizeof(data[0]), data.data());
		}
		return buffer;
	};
	set.corners = upload(gfx_api::buffer::usage::vertex_buffer, corners, "chip corners");
	set.sharedCorners = upload(gfx_api::buffer::usage::vertex_buffer, shared, "chip shared corners");
	set.sharedIndices = upload(gfx_api::buffer::usage::index_buffer, indices, "chip shared corner indices");
	return set.corners && set.sharedCorners && set.sharedIndices;
}

static float hashNoise(int x, int y)
{
	uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return static_cast<float>((h ^ (h >> 16)) & 0xffff) / 65535.f;
}

/// Each chip triangle maps its corners to (0,0), (1,0) and (0,1) of one half of these.
/// The grime darkens toward the edges.
/// The gloss is low in the lower half and high in the upper (metal) half.
static std::unique_ptr<gfx_api::texture> createChipTexture(bool gloss, const char *name)
{
	const unsigned int w = 64, h = 128;
	iV_Image image;
	if (!image.allocate(w, h, 4))
	{
		return nullptr;
	}
	unsigned char *px = image.bmp_w();
	for (unsigned int y = 0; y < h; ++y)
	{
		const bool upperHalf = y >= h / 2;
		const float v = (static_cast<float>(y % (h / 2)) + 0.5f) / static_cast<float>(h / 2);
		for (unsigned int x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float edge = std::max(0.f, std::min({u, v, 1.f - u - v}));
			const float noise = hashNoise(static_cast<int>(x), static_cast<int>(y));
			float value;
			if (gloss)
			{
				value = (upperHalf ? 0.3f : 0.05f) * (0.8f + 0.2f * noise);
			}
			else
			{
				const float t = std::clamp(edge / 0.16f, 0.f, 1.f);
				value = (0.62f + 0.38f * t * t * (3.f - 2.f * t)) * (0.94f + 0.06f * noise);
			}
			const unsigned char c = static_cast<unsigned char>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
			unsigned char *p = px + 4 * (y * w + x);
			p[0] = p[1] = p[2] = c;
			p[3] = 255;
		}
	}
	std::unique_ptr<gfx_api::texture> texture(gfx_api::context::get().create_texture(1, w, h, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, name));
	if (!texture || !texture->upload(0, image))
	{
		return nullptr;
	}
	return texture;
}

// ---------------------------------------------------------------- drawing

static void drawChips(const MeshPassContext& pass)
{
	ChipsState& s = chipsState();
	if (s.liveCount() == 0 || !s.gpuReady)
	{
		return;
	}
	const float now = static_cast<float>(graphicsTime % TIME_WRAP);

	auto drawRanges = [&](auto& pso, bool shareCorners) {
		for (const ChipSet *set : s.sets())
		{
			gfx_api::buffer *corners = shareCorners ? set->sharedCorners.get() : set->corners.get();
			if (shareCorners)
			{
				gfx_api::context::get().bind_index_buffer(*set->sharedIndices, gfx_api::index_type::u16);
			}
			for (const auto& ring : set->rings.all())
			{
				if (ring.liveCount() == 0)
				{
					continue;
				}
				for (const auto& range : ring.liveRanges())
				{
					if (range.second == 0)
					{
						continue;
					}
					gfx_api::context::get().bind_vertex_buffers(0, {std::make_tuple(corners, size_t(0)),
						std::make_tuple(ring.gpuBuffer(), range.first * sizeof(gfx_api::ChipSpawnRecord))});
					if (shareCorners)
					{
						pso.draw_elements_instanced(set->cornerCount(), 0, range.second);
					}
					else
					{
						pso.draw_instanced(set->cornerCount(), 0, range.second);
					}
				}
				pso.unbind_vertex_buffers(corners, ring.gpuBuffer());
			}
			if (shareCorners)
			{
				gfx_api::context::get().unbind_index_buffer(*set->sharedIndices);
			}
		}
	};

	switch (pass.depthPassMode)
	{
	case MeshDepthPassMode::None:
	{
		// The mesh pass's own lighting, with the chip clock
		gfx_api::Draw3DShapeInstancedGlobalUniforms globals = pass.globalUniforms;
		globals.chipTime = now;
		const gfx_api::Draw3DShapeInstancedPerMeshUniforms mesh {
			0, 0, 1, 0, 0, static_cast<int>(gfx_api::ForwardFogOutput::Disabled),
			gfx_api::context::get().linearLightingEnabled() ? 1 : 0
		};
		auto& pso = gfx_api::ChipPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(globals);
		pso.set_uniforms_at<1>(mesh);
		pso.bind_textures(s.grime.get(), nullptr, nullptr, s.gloss.get(), pass.lighting.shadowMap, pass.lightmapTexture, pass.lighting.contactShadow);
		drawRanges(pso, false);
		break;
	}
	case MeshDepthPassMode::ScenePrepass:
	{
		auto& pso = gfx_api::ChipDepthPrepassPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(gfx_api::ChipDepthGlobalUniforms{pass.globalUniforms.ProjectionMatrix, pass.globalUniforms.ViewMatrix, glm::vec4(now, 0.f, 0.f, 0.f)});
		drawRanges(pso, true);
		break;
	}
	case MeshDepthPassMode::ScenePrepassDepthOnly:
	{
		auto& pso = gfx_api::ChipDepthPrepassDepthOnlyPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(gfx_api::ChipDepthGlobalUniforms{pass.globalUniforms.ProjectionMatrix, pass.globalUniforms.ViewMatrix, glm::vec4(now, 0.f, 0.f, 0.f)});
		drawRanges(pso, true);
		break;
	}
	case MeshDepthPassMode::ShadowMap:
		break;
	}
}

void chipsDeclarePipelines(MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out)
{
	if (!chipsActive())
	{
		return;
	}
	switch (depthPassMode)
	{
	case MeshDepthPassMode::None:
		out.push_back(&gfx_api::ChipPSO::prewarm);
		break;
	case MeshDepthPassMode::ScenePrepass:
		out.push_back(&gfx_api::ChipDepthPrepassPSO::prewarm);
		break;
	case MeshDepthPassMode::ScenePrepassDepthOnly:
		out.push_back(&gfx_api::ChipDepthPrepassDepthOnlyPSO::prewarm);
		break;
	case MeshDepthPassMode::ShadowMap:
		break;
	}
}

static bool ensureGpu(ChipsState& s)
{
	if (s.gpuReady)
	{
		return true;
	}
	const bool ringsReady = s.largeChips.rings.create("chip ring") && s.smallChips.rings.create("small chip ring");
	const bool cornersReady = createCorners(s.largeChips) && createCorners(s.smallChips);
	s.grime = createChipTexture(false, "chip grime");
	s.gloss = createChipTexture(true, "chip gloss");
	s.gpuReady = ringsReady && cornersReady && s.grime && s.gloss;
	if (!s.gpuReady)
	{
		debug(LOG_ERROR, "Couldn't create the debris chips' GPU resources: no debris chips");
		s.gpuFailed = true;
	}
	return s.gpuReady;
}

void chipsBeginFrame()
{
	ChipsState& s = chipsState();
	if (!chipsActive())
	{
		if (s.drawRegistered)
		{
			pie_SetExtraOpaqueMeshDraw(nullptr);
			s.drawRegistered = false;
		}
		s.clear();
		return;
	}
	if (!ensureGpu(s))
	{
		s.clear();
		return;
	}
	if (!s.drawRegistered)
	{
		pie_SetExtraOpaqueMeshDraw(drawChips);
		s.drawRegistered = true;
	}
	for (ChipSet *set : s.sets())
	{
		set->rings.flush(graphicsTime);
	}
}

void chipsReset()
{
	chipsState().clear();
}

void chipsShutdown()
{
	ChipsState& s = chipsState();
	if (s.drawRegistered)
	{
		pie_SetExtraOpaqueMeshDraw(nullptr);
		s.drawRegistered = false;
	}
	for (ChipSet *set : s.sets())
	{
		set->rings.destroy();
		set->corners.reset();
		set->sharedCorners.reset();
		set->sharedIndices.reset();
	}
	s.grime.reset();
	s.gloss.reset();
	s.gpuReady = false;
	s.gpuFailed = false;
}
