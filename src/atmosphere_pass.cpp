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
 *  Draws smoke and haze in separate passes at a fraction of the scene's resolution.
 *
 *  The CPU writes one instance for each puff and each piece of a trail. The vertex shaders build and light the geometry.
 */

#include "atmosphere_pass.h"
#include "atmosphere.h"
#include "hazefield.h"
#include "smoketrails.h"
#include "terrain.h"

#include "display3d.h"
#include "display3d_render_graph.h"
#include "display3d_render_internal.h"
#include "game_world.h"
#include "lighting.h"
#include "map.h"
#include "perfcounters.h"
#include "warzoneconfig.h"

#include "lib/framework/math_ext.h"
#include "lib/framework/profiling.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/pielighting.h"
#include "lib/ivis_opengl/piefunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/render_graph/render_pass.h"

#include <glm/gtc/matrix_access.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace atmosphere_pass
{

/// Limits the opacity of all smoke and haze together
static constexpr float MAX_OPACITY = 0.7f;
/// Smoke is thinner when the camera is high up, by its distance
static constexpr float THIN_FROM_DISTANCE = 3200.f;
static constexpr float THIN_AT_DISTANCE = 7000.f;
static constexpr float THIN_WHEN_FAR = 0.6f;
/// Smoke is thinner when the camera looks along the ground, by the sine of its pitch
static constexpr float THIN_FROM_PITCH = 0.42f;
static constexpr float THIN_AT_PITCH = 0.12f;
static constexpr float THIN_WHEN_LOW = 0.55f;
/// Instances store the thickness of puffs out of this.
/// Must match SMOKE_PUFF_THICKNESS_SCALE in smoke_puff_vertex_common.glsl.
static constexpr float PUFF_THICKNESS_SCALE = 4.f;

/// Trail segments are split where their depth changes by more than this (world units), so that crossing trails sort correctly
static constexpr float PIECE_DEPTH = 45.f;
static constexpr int MOST_PIECES = 3;
/// Instances store the radii of trails out of this.
/// Must match SMOKE_TRAIL_RADIUS_SCALE in smoke_trail_vertex_common.glsl.
static constexpr float TRAIL_RADIUS_SCALE = 64.f;
/// Added up for the round ends of a piece. Must match smokeTrailVertex() in smoke_trail_vertex_common.glsl.
static constexpr uint8_t ROUND_FIRST_END = 85;
static constexpr uint8_t ROUND_LAST_END = 170;
static constexpr glm::vec3 TRAIL_ALBEDO(0.74f, 0.72f, 0.69f);
/// The part of a rocket's glow that smoke can hide (renderProjectile() draws the rest)
static constexpr float ROCKET_GLOW = 0.42f;
/// Must match SMOKE_GLOW_RADIUS in smoke_trail_vertex_common.glsl
static constexpr float GLOW_RADIUS = 30.f;

static constexpr float HAZE_HEIGHT = 120.f;
static constexpr float HAZE_THICKNESS = 1.f / 110.f;
static constexpr float HAZE_MAX_OPACITY = 0.42f;
static constexpr glm::vec3 HAZE_ALBEDO(0.62f, 0.60f, 0.57f);
/// Thinner haze and puffs than these are invisible, so they aren't drawn
static constexpr float LEAST_HAZE = 0.008f;
static constexpr float LEAST_THICKNESS = 0.012f;
/// The ground texture stores heights out of this
static constexpr float GROUND_MAX_HEIGHT = static_cast<float>(TILE_MAX_HEIGHT);

/// A buffer that is refilled each frame
class FrameBuffer
{
public:
	FrameBuffer(gfx_api::buffer::usage usage, const char* name)
		: m_usage(usage)
		, m_name(name)
	{}
	template <typename T>
	void fill(const std::vector<T>& data)
	{
		const size_t size = data.size() * sizeof(T);
		if (size == 0)
		{
			return;
		}
		if (m_buffer == nullptr)
		{
			m_buffer = gfx_api::context::get().create_buffer_object(m_usage, gfx_api::context::buffer_storage_hint::stream_draw, m_name);
		}
		while (m_capacity < size)
		{
			m_capacity = std::max<size_t>(m_capacity * 2, 4 * 1024);
		}
		// Orphan the storage, because the GPU may still be reading it
		m_buffer->upload(m_capacity, nullptr);
		m_buffer->update(0, size, data.data(), gfx_api::buffer::update_flag::non_overlapping_updates_promise);
	}
	void free()
	{
		delete m_buffer;
		m_buffer = nullptr;
		m_capacity = 0;
	}
	gfx_api::buffer* get() const { return m_buffer; }

private:
	gfx_api::buffer::usage m_usage;
	const char* m_name;
	gfx_api::buffer* m_buffer = nullptr;
	size_t m_capacity = 0;
};

static std::vector<Puff> s_puffs;

static std::vector<gfx_api::SmokePuffInstance> s_puffInstances;
static std::vector<gfx_api::SmokeTrailInstance> s_trailPieces;
static std::vector<float> s_pieceDepths;
static std::vector<gfx_api::SmokeTrailInstance> s_sortedPieces;    ///< back to front

static FrameBuffer s_puffBuffer(gfx_api::buffer::usage::vertex_buffer, "Smoke puffs");
static FrameBuffer s_trailBuffer(gfx_api::buffer::usage::vertex_buffer, "Smoke trails");

/// The parts of the screen that have smoke or haze. Only those are shaded and blended.
class Coverage
{
public:
	static constexpr int ACROSS = 64;
	static constexpr int DOWN = 36;

	void clear() { m_rows.fill(0); }
	void addAll() { m_rows.fill(~uint64_t(0)); }
	void add(const Coverage& other)
	{
		for (int y = 0; y < DOWN; ++y)
		{
			m_rows[y] |= other.m_rows[y];
		}
	}
	/// Adds a rectangle in normalized device coordinates, with y in framebuffer orientation. It may reach outside the screen.
	void add(const glm::vec2& least, const glm::vec2& most)
	{
		// Truncating is fine, because negative values are clamped to 0
		const int x0 = std::max(static_cast<int>((least.x + 1.f) * (ACROSS * 0.5f)), 0);
		const int y0 = std::max(static_cast<int>((least.y + 1.f) * (DOWN * 0.5f)), 0);
		const int x1 = std::min(static_cast<int>((most.x + 1.f) * (ACROSS * 0.5f)), ACROSS - 1);
		const int y1 = std::min(static_cast<int>((most.y + 1.f) * (DOWN * 0.5f)), DOWN - 1);
		if (x0 > x1 || y0 > y1 || most.x < -1.f || most.y < -1.f)
		{
			return;
		}
		const uint64_t columns = (~uint64_t(0) >> (ACROSS - 1 - (x1 - x0))) << x0;
		for (int y = y0; y <= y1; ++y)
		{
			m_rows[y] |= columns;
		}
	}
	/// One bit per cell
	uint64_t row(int y) const { return m_rows[y]; }

private:
	std::array<uint64_t, DOWN> m_rows {};
};
static Coverage s_smokeCoverage;                   ///< of puffs and haze
static Coverage s_coverage;                        ///< of puffs, haze and trails
static std::vector<glm::vec2> s_smokeCorners;      ///< triangles over s_smokeCoverage
static std::vector<glm::vec2> s_coveredCorners;    ///< triangles over s_coverage
static FrameBuffer s_smokeCornerBuffer(gfx_api::buffer::usage::vertex_buffer, "Smoke corners");
static FrameBuffer s_coveredBuffer(gfx_api::buffer::usage::vertex_buffer, "Smoke coverage");
/// The size of a world unit in normalized device coordinates, at a clip space w of 1
static glm::vec2 s_screenReach(0.f);
/// Room for filtering
static glm::vec2 s_coverageMargin(0.f);

/// The static geometry of an instance
struct Mesh
{
	gfx_api::buffer* vertices = nullptr;
	gfx_api::buffer* indices = nullptr;
	size_t indexCount = 0;

	void create(const std::vector<glm::vec2>& corners, const std::vector<uint16_t>& triangles, const char* name)
	{
		vertices = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, name);
		vertices->upload(corners.size() * sizeof(glm::vec2), corners.data());
		indices = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::index_buffer, gfx_api::context::buffer_storage_hint::static_draw, name);
		indices->upload(triangles.size() * sizeof(uint16_t), triangles.data());
		indexCount = triangles.size();
	}
	void free()
	{
		delete vertices;
		delete indices;
		*this = Mesh();
	}
};
static Mesh s_puffMesh;
static Mesh s_pieceMesh;

static gfx_api::texture* s_noiseTexture = nullptr;

/// Heights and haze densities around the view (see groundHaze() in smoke_resolve_common.glsl)
static gfx_api::texture* s_groundTexture = nullptr;
static iV_Image s_groundImage;
static bool s_hazeShows = false;
/// World space bounds of visible haze
struct HazeBox
{
	glm::vec3 least;
	glm::vec3 most;
};
static std::vector<HazeBox> s_hazeBoxes;

/// The frame's constants, without those that depend on the pass
static gfx_api::SmokeFrameConstants s_constants;
/// The depth range of the slices
static glm::vec2 s_sliceRange(0.f);

static glm::vec3 sceneColor(const glm::vec3& displayed)
{
	const bool linearLighting = s_constants.cameraUp.w > 0.5f;
	return linearLighting ? glm::vec3(srgbChannelToLinear(displayed.r), srgbChannelToLinear(displayed.g), srgbChannelToLinear(displayed.b)) : displayed;
}

static uint8_t unorm(float value)
{
	return static_cast<uint8_t>(glm::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
}

static glm::vec3 toRendered(const glm::vec3& mapPosition)
{
	return glm::vec3(mapPosition.x, mapPosition.y, -mapPosition.z);
}

/// How much of the smoke to show for this view
static float thinning(const InGame3DFrameContext& frame)
{
	const glm::vec3 toCamera = glm::normalize(-glm::vec3(glm::row(frame.viewMatrix, 2)));
	const float pitch = std::abs(toCamera.y);
	const float farShare = glm::smoothstep(THIN_FROM_DISTANCE, THIN_AT_DISTANCE, static_cast<float>(getViewDistance()));
	const float lowShare = 1.f - glm::smoothstep(THIN_AT_PITCH, THIN_FROM_PITCH, pitch);
	return glm::mix(1.f, THIN_WHEN_FAR, farShare) * glm::mix(1.f, THIN_WHEN_LOW, lowShare);
}

static void coverHaze(const glm::mat4& viewProjection)
{
	for (const HazeBox& box : s_hazeBoxes)
	{
		glm::vec2 least(std::numeric_limits<float>::max());
		glm::vec2 most(std::numeric_limits<float>::lowest());
		for (int corner = 0; corner < 8; ++corner)
		{
			const glm::vec4 clip = viewProjection * glm::vec4((corner & 1) ? box.most.x : box.least.x, (corner & 2) ? box.most.y : box.least.y, (corner & 4) ? box.most.z : box.least.z, 1.f);
			if (clip.w <= s_constants.cameraPos.w)
			{
				s_smokeCoverage.addAll();
				return;
			}
			const glm::vec2 at(clip.x / clip.w, clip.y / clip.w * s_constants.fogRange.z);
			least = glm::min(least, at);
			most = glm::max(most, at);
		}
		s_smokeCoverage.add(least - s_coverageMargin, most + s_coverageMargin);
	}
}

/// Lists triangles over the covered cells, with runs of cells and identical rows merged
static void listCorners(const Coverage& coverage, std::vector<glm::vec2>& corners)
{
	corners.clear();
	for (int top = 0; top < Coverage::DOWN;)
	{
		const uint64_t cells = coverage.row(top);
		int bottom = top + 1;
		while (bottom < Coverage::DOWN && coverage.row(bottom) == cells)
		{
			++bottom;
		}
		const float y0 = static_cast<float>(top) * 2.f / Coverage::DOWN - 1.f;
		const float y1 = static_cast<float>(bottom) * 2.f / Coverage::DOWN - 1.f;
		for (int x = 0; x < Coverage::ACROSS; ++x)
		{
			if (((cells >> x) & 1) == 0)
			{
				continue;
			}
			const float x0 = static_cast<float>(x) * 2.f / Coverage::ACROSS - 1.f;
			while (x < Coverage::ACROSS && ((cells >> x) & 1) != 0)
			{
				++x;
			}
			const float x1 = static_cast<float>(x) * 2.f / Coverage::ACROSS - 1.f;
			for (const glm::vec2& corner : {glm::vec2(x0, y0), glm::vec2(x1, y0), glm::vec2(x0, y1), glm::vec2(x0, y1), glm::vec2(x1, y0), glm::vec2(x1, y1)})
			{
				corners.push_back(corner);
			}
		}
		top = bottom;
	}
}

/// The visible part of a puff's radius, by its 8 bit thickness (see smokePuffBall() in smoke_puff_common.glsl)
static const std::array<float, 256>& visibleExtents()
{
	static const std::array<float, 256> extents = []() {
		std::array<float, 256> result {};
		for (size_t i = 1; i < result.size(); ++i)
		{
			const float thickness = static_cast<float>(i) * (PUFF_THICKNESS_SCALE / 255.f);
			result[i] = std::sqrt(std::max(1.f - std::pow(LEAST_THICKNESS / thickness, 2.f / 3.f), 0.f));
		}
		return result;
	}();
	return extents;
}

static void buildPuffs(const InGame3DFrameContext& frame)
{
	s_puffInstances.resize(s_puffs.size());
	const glm::mat4 rows = glm::transpose(frame.perspectiveViewMatrix);
	const float depthPerUnit = s_constants.cameraPos.w;
	glm::vec2 range(std::numeric_limits<float>::max(), 0.f);
	size_t count = 0;
	const std::array<float, 256>& extents = visibleExtents();
	for (const Puff& puff : s_puffs)
	{
		const glm::vec4 center(puff.position.x, puff.position.y, -puff.position.z, 1.f);
		const float depth = glm::dot(rows[3], center);
		const float across = glm::dot(rows[0], center);
		const float up = glm::dot(rows[1], center);
		if (depth < puff.radius * depthPerUnit * 0.5f
			|| std::abs(across) > depth + puff.radius * s_screenReach.x
			|| std::abs(up) > depth + puff.radius * s_screenReach.y)
		{
			continue;
		}
		const uint8_t thickness = unorm(puff.thickness / PUFF_THICKNESS_SCALE);
		if (thickness == 0)
		{
			continue;
		}
		const float nearness = 1.f / depth;
		const glm::vec2 middle(across * nearness, up * nearness * s_constants.fogRange.z);
		const glm::vec2 size = s_screenReach * (puff.radius * extents[thickness] * nearness) + s_coverageMargin;
		s_smokeCoverage.add(middle - size, middle + size);
		range = glm::vec2(std::min(range.x, depth), std::max(range.y, depth));
		gfx_api::SmokePuffInstance& instance = s_puffInstances[count++];
		instance.positionRadius = glm::vec4(glm::vec3(center), puff.radius);
		instance.look = {unorm(puff.albedo.r), unorm(puff.albedo.g), unorm(puff.albedo.b), thickness};
		instance.seed = {unorm(puff.seed), 0, 0, 0};
	}
	s_puffInstances.resize(count);
	if (count == 0)
	{
		return;
	}
	// Follow the range slowly, so that smoke doesn't jump between slices
	const float follow = 1.f - std::exp(-realTimeAdjustedIncrement(4.f));
	s_sliceRange = (s_sliceRange.y <= 0.f) ? range : glm::mix(s_sliceRange, range, follow);
}

static void addPiece(const gfx_api::SmokeTrailInstance& piece, float depth)
{
	s_trailPieces.push_back(piece);
	s_pieceDepths.push_back(depth);
}

static void addTrail(const SmokeTrails::Trail& trail, const glm::vec4& depthRow)
{
	// The two newest points are at the same place right after a point was added
	const bool newestIsApart = glm::distance(trail.newest().position, trail.points[trail.count - 2].position) > 1.f;
	const size_t count = (newestIsApart || trail.count == 2) ? trail.count : trail.count - 1;

	std::array<glm::vec4, SmokeTrails::Trail::MAX_POINTS> points;
	std::array<float, SmokeTrails::Trail::MAX_POINTS> depths;
	for (size_t i = 0; i < count; ++i)
	{
		points[i] = glm::vec4(toRendered(trail.points[i].position), trail.agedBy(trail.points[i]));
		depths[i] = glm::dot(depthRow, glm::vec4(glm::vec3(points[i]), 1.f));
	}

	const SmokeTrailStyle& style = *trail.style;
	const uint8_t seed = unorm(trail.seed);
	gfx_api::SmokeTrailInstance piece;
	piece.look = {unorm(style.startRadius / TRAIL_RADIUS_SCALE), unorm(style.endRadius / TRAIL_RADIUS_SCALE), unorm(style.opacity), seed};
	const float pieceDepth = PIECE_DEPTH * s_constants.cameraPos.w;
	for (size_t i = 0; i + 1 < count; ++i)
	{
		const float torn = trail.points[i].torn;
		const float nextTorn = trail.points[i + 1].torn;
		if (std::min(torn, nextTorn) > 0.99f)
		{
			continue;
		}
		piece.points = glm::mat4(points[i > 0 ? i - 1 : 0], points[i], points[i + 1], points[std::min(i + 2, count - 1)]);
		piece.points[0].w = torn;
		piece.points[3].w = nextTorn;
		piece.alongAndDrop = glm::vec4(trail.points[i].along, trail.points[i + 1].along, trail.points[i].drop, trail.points[i + 1].drop);
		const int parts = glm::clamp(static_cast<int>(std::abs(depths[i + 1] - depths[i]) / pieceDepth) + 1, 1, MOST_PIECES);
		for (int part = 0; part < parts; ++part)
		{
			const bool first = i == 0 && part == 0;
			const bool last = i + 2 == count && part + 1 == parts;
			const uint8_t roundEnds = static_cast<uint8_t>((first ? ROUND_FIRST_END : 0) + (last ? ROUND_LAST_END : 0));
			piece.part = {static_cast<uint8_t>(255 * part / parts), static_cast<uint8_t>(255 * (part + 1) / parts), roundEnds, 0};
			addPiece(piece, glm::mix(depths[i], depths[i + 1], (static_cast<float>(part) + 0.5f) / static_cast<float>(parts)));
		}
	}

	if (trail.attached && style.glow > 0.f)
	{
		piece.points = glm::mat4(points[count - 1], points[count - 1], points[count - 1], points[count - 1]);
		piece.look = {0, 0, unorm(ROCKET_GLOW * style.glow), seed};
		piece.part = {0, 0, 0, 255};
		addPiece(piece, depths[count - 1] - 1.f); // just in front of its own trail
	}
}

/// Returns whether a trail is in view, and marks the cells that it and its shadow cover.
/// `sunClip` is the clip space offset of one unit toward the sun.
static bool coverTrail(const SmokeTrails::Trail& trail, const glm::mat4& viewProjection, const glm::vec4& sunClip)
{
	// Out of view if all of it is outside the same edge
	std::array<glm::vec4, SmokeTrails::Trail::MAX_POINTS> clips;
	glm::vec4 inside(-1.f);
	float nearest = std::numeric_limits<float>::max();
	for (size_t i = 0; i < trail.count; ++i)
	{
		const glm::vec4 clip = viewProjection * glm::vec4(toRendered(trail.points[i].position), 1.f);
		clips[i] = clip;
		nearest = std::min(nearest, clip.w - sunClip.w * trail.points[i].drop);
		nearest = std::min(nearest, clip.w);
		const float edge = clip.w * 1.1f;
		inside = glm::max(inside, glm::vec4(clip.x + edge, edge - clip.x, clip.y + edge, edge - clip.y));
	}
	if (!glm::all(glm::greaterThan(inside, glm::vec4(0.f))))
	{
		return false;
	}
	if (nearest <= s_constants.cameraPos.w * 128.f)
	{
		s_coverage.addAll(); // too close to project
		return true;
	}

	// Covers a few points at a time. The radii match smoke_trail_vertex_common.glsl, with room for the curve between points.
	constexpr size_t STRIDE = 2;
	constexpr float SWING = 0.1f;
	const glm::vec2 upright(1.f, s_constants.fogRange.z);
	const glm::vec2 reach = s_screenReach / nearest;
	const float steepness = s_constants.sunDirection.y;
	const auto cover = [&](const glm::vec2& least, const glm::vec2& most, float radius) {
		const glm::vec2 margin = reach * radius + (most - least) * SWING + s_coverageMargin;
		s_coverage.add(least - margin, most + margin);
	};
	const auto screen = [&](const glm::vec4& clip) { return glm::vec2(clip) * upright * (1.f / clip.w); };
	for (size_t i = 0; i + 1 < trail.count; i += STRIDE)
	{
		const size_t end = std::min(i + STRIDE, trail.count - 1);
		glm::vec2 least(std::numeric_limits<float>::max());
		glm::vec2 most(std::numeric_limits<float>::lowest());
		glm::vec2 shadowLeast = least;
		glm::vec2 shadowMost = most;
		float torn = 0.f;
		float drop = 0.f;
		for (size_t p = i; p <= end; ++p)
		{
			const SmokeTrails::Point& point = trail.points[p];
			const glm::vec2 at = screen(clips[p]);
			least = glm::min(least, at);
			most = glm::max(most, at);
			const glm::vec2 below = screen(clips[p] - sunClip * point.drop);
			shadowLeast = glm::min(shadowLeast, below);
			shadowMost = glm::max(shadowMost, below);
			torn = std::max(torn, point.torn);
			drop = std::max(drop, point.drop);
		}
		const float widest = trail.style->radiusAt(trail.agedBy(trail.points[i])) * (1.f + 0.7f * torn);
		cover(least, most, (end + 1 == trail.count) ? std::max(widest, GLOW_RADIUS) : widest);
		if (steepness > 0.1f)
		{
			cover(shadowLeast, shadowMost, widest * 1.35f + drop * steepness * 0.05f + 3.f);
		}
	}
	return true;
}

/// Sorts the pieces from back to front, with a counting sort over depths rounded to a few world units
static void sortPieces()
{
	s_sortedPieces.resize(s_trailPieces.size());
	if (s_trailPieces.empty())
	{
		return;
	}
	constexpr size_t STEPS = 4096;
	const auto range = std::minmax_element(s_pieceDepths.begin(), s_pieceDepths.end());
	const float farthest = *range.second;
	const float scale = static_cast<float>(STEPS - 1) / std::max(farthest - *range.first, 1e-3f);
	const auto step = [&](float depth) { return static_cast<size_t>((farthest - depth) * scale); };
	std::array<uint32_t, STEPS + 1> starts {};
	for (float depth : s_pieceDepths)
	{
		++starts[step(depth) + 1];
	}
	for (size_t i = 1; i <= STEPS; ++i)
	{
		starts[i] += starts[i - 1];
	}
	for (size_t i = 0; i < s_trailPieces.size(); ++i)
	{
		s_sortedPieces[starts[step(s_pieceDepths[i])]++] = s_trailPieces[i];
	}
}

static void buildTrails(const InGame3DFrameContext& frame)
{
	s_trailPieces.clear();
	s_pieceDepths.clear();
	const glm::vec4 depthRow = glm::row(frame.perspectiveViewMatrix, 3);
	const glm::vec4 sunClip = frame.perspectiveViewMatrix * glm::vec4(glm::vec3(s_constants.sunDirection), 0.f);
	for (const SmokeTrails::Trail& trail : atmosphere::smokeTrails().trails())
	{
		if (coverTrail(trail, frame.perspectiveViewMatrix, sunClip))
		{
			addTrail(trail, depthRow);
			WZ_PERF_COUNT(C_smokeTrails, 1);
		}
	}
	sortPieces();
}

/// The shortest time between updates of the ground texture
static constexpr uint32_t GROUND_UPDATE_MS = 30;
static uint32_t s_groundUpdated = 0;

/// Finds the bounds of visible haze in the ground texture
static void boxHaze(const glm::ivec2& origin, const glm::ivec2& size)
{
	constexpr int BOX_TILES = 2; // along each side of a box
	constexpr float TILE = static_cast<float>(TILE_UNITS);
	s_hazeBoxes.clear();
	const uint8_t* texels = s_groundImage.bmp();
	const auto texel = [&](int x, int y) { return texels + (static_cast<size_t>(y) * size.x + x) * 4; };
	for (int top = 0; top < size.y; top += BOX_TILES)
	{
		for (int left = 0; left < size.x; left += BOX_TILES)
		{
			glm::ivec2 first(std::numeric_limits<int>::max());
			glm::ivec2 last(-1);
			int lowest = 255;
			int highest = 0;
			for (int y = top; y < std::min(top + BOX_TILES, size.y); ++y)
			{
				for (int x = left; x < std::min(left + BOX_TILES, size.x); ++x)
				{
					if (texel(x, y)[1] == 0)
					{
						continue;
					}
					first = glm::min(first, glm::ivec2(x, y));
					last = glm::max(last, glm::ivec2(x, y));
					// Filtering blends in the heights of the tiles around it
					for (int ny = std::max(y - 1, 0); ny <= std::min(y + 1, size.y - 1); ++ny)
					{
						for (int nx = std::max(x - 1, 0); nx <= std::min(x + 1, size.x - 1); ++nx)
						{
							const uint8_t* beside = texel(nx, ny);
							lowest = std::min<int>(lowest, beside[0]);
							highest = std::max<int>(highest, beside[0]);
						}
					}
				}
			}
			if (last.x < 0)
			{
				continue;
			}
			const glm::vec2 least = (glm::vec2(origin + first) - 0.5f) * TILE;
			const glm::vec2 most = (glm::vec2(origin + last) + 1.5f) * TILE;
			constexpr float HEIGHT_STEP = GROUND_MAX_HEIGHT / 255.f;
			s_hazeBoxes.push_back({
				glm::vec3(least.x, static_cast<float>(lowest - 1) * HEIGHT_STEP, -most.y),
				glm::vec3(most.x, static_cast<float>(highest + 1) * HEIGHT_STEP + HAZE_HEIGHT, -least.y)});
		}
	}
}

static void updateGroundTexture()
{
	const HazeField& haze = atmosphere::hazeField();
	if (!haze.any())
	{
		s_hazeShows = false;
		s_hazeBoxes.clear();
		return;
	}
	const uint32_t now = wzGetTicks();
	if (s_groundTexture != nullptr && now - s_groundUpdated < GROUND_UPDATE_MS)
	{
		return; // `groundWindow` stays the same too
	}
	s_groundUpdated = now;
	s_hazeShows = false;

	const glm::ivec2 size(atmosphere::viewTiles());
	const glm::ivec2 origin = glm::ivec2(playerPos.p.x, playerPos.p.z) / TILE_UNITS - size / 2;
	if (s_groundTexture != nullptr && s_groundImage.width() != static_cast<unsigned>(size.x))
	{
		delete s_groundTexture;
		s_groundTexture = nullptr;
	}
	if (s_groundTexture == nullptr)
	{
		if (!s_groundImage.allocate(static_cast<unsigned>(size.x), static_cast<unsigned>(size.y), 4))
		{
			return;
		}
		s_groundTexture = gfx_api::context::get().create_texture(1, s_groundImage.width(), s_groundImage.height(), s_groundImage.pixel_format(), "mem::groundAir");
		if (s_groundTexture == nullptr)
		{
			return;
		}
	}

	std::fill_n(s_groundImage.bmp_w(), static_cast<size_t>(size.x) * size.y * 4, static_cast<uint8_t>(0));
	const glm::ivec2 mapEnd(gameWorld.map.width - 1, gameWorld.map.height - 1);
	for (int y = 0; y < size.y; ++y)
	{
		// Filtering also reads the heights of the tiles around the haze
		HazeField::Span columns = haze.columns(origin.y + y);
		columns.include(haze.columns(origin.y + y - 1));
		columns.include(haze.columns(origin.y + y + 1));
		if (columns.empty())
		{
			continue;
		}
		const int first = std::max(columns.first - 1 - origin.x, 0);
		const int last = std::min(columns.last + 1 - origin.x, size.x - 1);
		uint8_t* ground = s_groundImage.bmp_w() + (static_cast<size_t>(y) * size.x + first) * 4;
		for (int x = first; x <= last; ++x, ground += 4)
		{
			const glm::ivec2 tile = origin + glm::ivec2(x, y);
			// The middle of a tile is about half way between two of its corners
			const glm::ivec2 corner = glm::clamp(tile, glm::ivec2(0), mapEnd);
			const glm::ivec2 opposite = glm::clamp(tile + 1, glm::ivec2(0), mapEnd);
			const MAPTILE* psTile = mapTile(gameWorld.map, corner.x, corner.y);
			const float height = static_cast<float>(psTile->height + mapTile(gameWorld.map, opposite.x, opposite.y)->height) * 0.5f;
			ground[0] = unorm(height / GROUND_MAX_HEIGHT);
			ground[3] = 255; // the height is known
			const HazeField::Tile here = haze.at(tile.x, tile.y);
			const float density = here.density();
			if (density <= 0.f)
			{
				continue;
			}
			// No more than the player sees of the ground (`level` is the brightness of the tile)
			const float shown = density * glm::smoothstep(20.f, 90.f, psTile->level) - LEAST_HAZE;
			if (shown <= 0.f)
			{
				continue;
			}
			ground[1] = unorm(shown / (1.f - LEAST_HAZE));
			ground[2] = unorm(here.dust / density);
			s_hazeShows = s_hazeShows || ground[1] > 0;
		}
	}
	if (!s_hazeShows)
	{
		return;
	}
	boxHaze(origin, size);
	s_groundTexture->upload(0, s_groundImage);
	const float tile = static_cast<float>(TILE_UNITS);
	s_constants.groundWindow = glm::vec4(glm::vec2(origin) * tile, 1.f / (glm::vec2(size) * tile));
}

/// The size of a haze light texel in world units. The texture covers the same area as the ground texture.
static float hazeLightPixel()
{
	const int tiles = static_cast<int>(s_groundImage.width());
	const int size = static_cast<int>(gfx_api::HAZE_LIGHT_SIZE);
	// Doubled as needed, so that texels keep their place in the world as the view moves by whole tiles
	float pixel = static_cast<float>(TILE_UNITS) / 4.f;
	while (static_cast<float>(size) * pixel < static_cast<float>(tiles * TILE_UNITS))
	{
		pixel *= 2.f;
	}
	return pixel;
}

/// Tileable noise with several octaves, scaled to 0 to 1
static std::vector<float> tilingNoise(int size, int coarsestCells, uint32_t seed)
{
	uint32_t state = seed;
	const auto random = [&state]() {
		state = state * 1664525u + 1013904223u;
		return static_cast<float>(state >> 8) / static_cast<float>(1u << 24);
	};
	std::vector<float> sum(static_cast<size_t>(size) * size, 0.f);
	float amplitude = 0.5f;
	for (int cells = coarsestCells; cells <= size / 2; cells *= 2, amplitude *= 0.55f)
	{
		std::vector<float> lattice(static_cast<size_t>(cells) * cells);
		for (float& value : lattice)
		{
			value = random();
		}
		const auto at = [&](int x, int y) { return lattice[static_cast<size_t>(y % cells) * cells + x % cells]; };
		for (int y = 0; y < size; ++y)
		{
			for (int x = 0; x < size; ++x)
			{
				const glm::vec2 position = glm::vec2(x, y) * (static_cast<float>(cells) / static_cast<float>(size));
				const glm::ivec2 cell(position);
				const glm::vec2 f = glm::smoothstep(glm::vec2(0.f), glm::vec2(1.f), position - glm::vec2(cell));
				const float top = glm::mix(at(cell.x, cell.y), at(cell.x + 1, cell.y), f.x);
				const float bottom = glm::mix(at(cell.x, cell.y + 1), at(cell.x + 1, cell.y + 1), f.x);
				sum[static_cast<size_t>(y) * size + x] += glm::mix(top, bottom, f.y) * amplitude;
			}
		}
	}
	const auto range = std::minmax_element(sum.begin(), sum.end());
	const float least = *range.first;
	const float scale = 1.f / std::max(*range.second - least, 1e-6f);
	for (float& value : sum)
	{
		value = (value - least) * scale;
	}
	return sum;
}

static void createNoiseTexture()
{
	constexpr int SIZE = 256;
	iV_Image image;
	if (!image.allocate(SIZE, SIZE, 4))
	{
		return;
	}
	const std::vector<float> coarse = tilingNoise(SIZE, 4, 0x2100u);
	const std::vector<float> fine = tilingNoise(SIZE, 11, 0x2077u);
	uint8_t* pixel = image.bmp_w();
	for (size_t i = 0; i < coarse.size(); ++i)
	{
		*pixel++ = unorm(coarse[i]);
		*pixel++ = unorm(fine[i]);
		*pixel++ = 0;
		*pixel++ = 255;
	}
	s_noiseTexture = gfx_api::context::get().create_texture(1, SIZE, SIZE, image.pixel_format(), "mem::smokeNoise");
	if (s_noiseTexture != nullptr)
	{
		s_noiseTexture->upload(0, image);
	}
}

static void createMeshes()
{
	s_puffMesh.create({{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}}, {0, 1, 2, 2, 1, 3}, "Smoke puff mesh");

	// One row for each round end, and four for the curve (see smoke_trail_vertex_common.glsl)
	constexpr uint16_t ROWS = 6;
	std::vector<glm::vec2> vertices;
	std::vector<uint16_t> indices;
	for (uint16_t row = 0; row < ROWS; ++row)
	{
		vertices.emplace_back(row, -1.f);
		vertices.emplace_back(row, 1.f);
		if (row + 1 < ROWS)
		{
			for (uint16_t corner : {0, 1, 2, 2, 1, 3})
			{
				indices.push_back(static_cast<uint16_t>(row * 2 + corner));
			}
		}
	}
	s_pieceMesh.create(vertices, indices, "Smoke trail piece mesh");
}

static void fillFrameConstants(const InGame3DFrameContext& frame, float shown)
{
	const RENDER_STATE renderState = getCurrentRenderState();
	const glm::mat4& viewProjection = frame.perspectiveViewMatrix;
	s_constants.viewProjectionMatrix = viewProjection;
	s_constants.invViewProjectionMatrix = glm::inverse(viewProjection);
	s_constants.modelUVLightmapMatrix = getModelUVLightmapMatrix();
	s_constants.cameraPos = glm::vec4(frame.cameraPos, glm::length(glm::vec3(glm::row(viewProjection, 3))));
	s_constants.cameraRight = glm::vec4(glm::normalize(glm::vec3(glm::row(frame.viewMatrix, 0))), std::fmod(static_cast<float>(graphicsTime) / GAME_TICKS_PER_SEC, 4096.f));
	s_constants.cameraUp = glm::vec4(glm::normalize(glm::vec3(glm::row(frame.viewMatrix, 1))), gfx_api::context::get().linearLightingEnabled() ? 1.f : 0.f);
	s_constants.sunDirection = glm::vec4(glm::normalize(-getTheSun()), MAX_OPACITY);
	s_constants.ambientLight = pie_GetSceneLighting0(LIGHT_AMBIENT);
	s_constants.sunLight = pie_GetSceneLighting0(LIGHT_DIFFUSE) * 0.7f;
	s_constants.trailAlbedo = glm::vec4(sceneColor(TRAIL_ALBEDO), 1.f);
	s_constants.fogColor = glm::vec4(glm::vec3(pie_SceneColourToVec4(pie_GetFogColour())), pie_GetFogEnabled() ? 1.f : 0.f);
	const glm::vec2 fogRange = glm::vec2(renderState.fogBegin, renderState.fogEnd) / s_constants.cameraPos.w;
	s_constants.fogRange = glm::vec4(fogRange, gfx_api::context::get().isYAxisInverted() ? -1.f : 1.f, 0.f);
	s_constants.depthParams = glm::vec4(frame.perspectiveMatrix[2][2], frame.perspectiveMatrix[3][2], 1.f, 1.f);
	const atmosphere::WindTexture wind = atmosphere::windTexture();
	s_constants.windWindow = wind.window;
	s_constants.drawParams = glm::vec4(shown, 0.f, wind.maxSpeed * wind.age, 0.f);
	s_constants.hazeColor = glm::vec4(sceneColor(HAZE_ALBEDO), wind.maxShift);
	s_constants.dustColor = glm::vec4(sceneColor(atmosphere::dustAlbedo()), 0.f);
}

/// Adds the constants that depend on the pass
static gfx_api::SmokeFrameConstants frameConstants(const gfx_api::RenderPassContext& passCtx, bool readsDepth)
{
	gfx_api::SmokeFrameConstants constants = s_constants;
	const std::pair<uint32_t, uint32_t> size = gfx_api::context::get().usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::AtmosphereColor);
	constants.depthParams.z = 1.f / static_cast<float>(std::max(size.first, 1u));
	constants.depthParams.w = 1.f / static_cast<float>(std::max(size.second, 1u));
	if (readsDepth)
	{
		display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.depthUvScaleClamp);
	}
	return constants;
}

/// Binds a pipeline that reads the point lights
template <typename Pso, SHADER_MODE Shader>
static void bindLit(Pso& pso, const gfx_api::SmokeFrameConstants& frame)
{
	const auto& lightGrid = getCurrentLightingManager().getPointLightGrid().grid;
	gfx_api::constant_buffer_type<Shader> constants {};
	constants.frame = frame;
	constants.lightGridArea = lightGrid.area();
	constants.lightGridCellSize = lightGrid.cellSize();
	pso.bind();
	pso.bind_constants(constants);
}

template <typename Pso>
static void drawInstances(Pso& pso, const Mesh& mesh, const FrameBuffer& instances, size_t count)
{
	pso.bind_vertex_buffers(mesh.vertices, instances.get());
	gfx_api::context::get().bind_index_buffer(*mesh.indices, gfx_api::index_type::u16);
	pso.draw_elements_instanced(mesh.indexCount, 0, count);
	gfx_api::context::get().unbind_index_buffer(*mesh.indices);
	pso.unbind_vertex_buffers(mesh.vertices, instances.get());
}

static bool readyToRecord()
{
	return pie_IsInGame3DFrameContextReady() && active() && s_noiseTexture != nullptr && s_puffMesh.vertices != nullptr;
}

static bool nothingToShow()
{
	return s_puffInstances.empty() && s_sortedPieces.empty() && !s_hazeShows;
}

bool active()
{
	return war_getSmokeStyle() == SMOKE_STYLE::ENHANCED && gfx_api::context::get().storedSceneEffectSurfaces().atmosphere
		&& gfx_api::context::get().supportsInstancedRendering();
}

void addPuff(const Puff& puff)
{
	if (puff.thickness >= LEAST_THICKNESS)
	{
		s_puffs.push_back(puff);
	}
}

void prepareFrame(const InGame3DFrameContext& frame)
{
	WZ_PROFILE_SCOPE(atmosphere_prepareFrame);
	WZ_PERF_SCOPE(T_smokeGeometry);
	if (!active())
	{
		s_puffs.clear();
		return;
	}
	if (s_noiseTexture == nullptr)
	{
		createNoiseTexture();
	}
	if (s_puffMesh.vertices == nullptr)
	{
		createMeshes();
	}

	const float shown = thinning(frame);
	fillFrameConstants(frame, shown);
	s_screenReach = glm::abs(glm::vec2(frame.perspectiveMatrix[0][0], frame.perspectiveMatrix[1][1])) * s_constants.cameraPos.w;
	const std::pair<uint32_t, uint32_t> size = gfx_api::context::get().usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::AtmosphereColor);
	s_coverageMargin = 4.f / glm::max(glm::vec2(size.first, size.second), glm::vec2(1.f));
	s_smokeCoverage.clear();
	s_coverage.clear();
	atmosphere::addLoosePuffs();
	buildPuffs(frame);
	WZ_PERF_COUNT(C_smokePuffs, s_puffInstances.size());
	s_puffs.clear();
	buildTrails(frame);
	updateGroundTexture();

	const float spacing = std::max((s_sliceRange.y - s_sliceRange.x) / 3.f, 64.f * s_constants.cameraPos.w);
	s_constants.sliceParams = glm::vec4(s_sliceRange.x, 1.f / spacing, spacing, 0.f);
	s_constants.hazeParams = glm::vec4(HAZE_HEIGHT, HAZE_THICKNESS, s_hazeShows ? HAZE_MAX_OPACITY * shown : 0.f, GROUND_MAX_HEIGHT);
	s_constants.drawParams.w = hazeLightPixel();

	if (s_hazeShows)
	{
		coverHaze(frame.perspectiveViewMatrix);
	}
	s_coverage.add(s_smokeCoverage);
	listCorners(s_smokeCoverage, s_smokeCorners);
	listCorners(s_coverage, s_coveredCorners);

	s_puffBuffer.fill(s_puffInstances);
	s_trailBuffer.fill(s_sortedPieces);
	s_smokeCornerBuffer.fill(s_smokeCorners);
	s_coveredBuffer.fill(s_coveredCorners);
}

void recordSmokeSlices(const gfx_api::RenderPassContext& passCtx)
{
	if (!readyToRecord() || s_puffInstances.empty())
	{
		return;
	}
	ASSERT(passCtx.readCount() == 1, "SmokeSlices: 0 prepass depth");
	gfx_api::abstract_texture* depth = passCtx.getRead(0);
	if (depth == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_SMOKE_SLICES> constants {};
	static_cast<gfx_api::SmokeFrameConstants&>(constants) = frameConstants(passCtx, true);
	auto& pso = gfx_api::SmokeSlicesPSO::get();
	pso.bind();
	pso.bind_constants(constants);
	pso.bind_textures(depth, s_noiseTexture);
	drawInstances(pso, s_puffMesh, s_puffBuffer, s_puffInstances.size());
}

void recordSmokeTint(const gfx_api::RenderPassContext& passCtx)
{
	gfx_api::abstract_texture* lightmap = getTerrainLightmapTexture();
	if (!readyToRecord() || s_puffInstances.empty() || lightmap == nullptr)
	{
		return;
	}
	auto& pso = gfx_api::SmokeTintPSO::get();
	bindLit<gfx_api::SmokeTintPSO, SHADER_SMOKE_TINT>(pso, frameConstants(passCtx, false));
	pso.bind_textures(lightmap);
	drawInstances(pso, s_puffMesh, s_puffBuffer, s_puffInstances.size());
}

void recordHazeLight(const gfx_api::RenderPassContext& passCtx)
{
	gfx_api::abstract_texture* lightmap = getTerrainLightmapTexture();
	gfx_api::buffer* screen = display3d_getScreenTriangleVBO();
	if (!readyToRecord() || !s_hazeShows || s_groundTexture == nullptr || lightmap == nullptr || screen == nullptr)
	{
		return;
	}
	auto& pso = gfx_api::SmokeHazeLightPSO::get();
	bindLit<gfx_api::SmokeHazeLightPSO, SHADER_SMOKE_HAZE_LIGHT>(pso, frameConstants(passCtx, false));
	pso.bind_textures(s_groundTexture, lightmap);
	pso.bind_vertex_buffers(screen);
	pso.draw(3, 0);
	pso.unbind_vertex_buffers(screen);
}

void recordShade(const gfx_api::RenderPassContext& passCtx)
{
	if (!readyToRecord() || nothingToShow())
	{
		return;
	}
	ASSERT(passCtx.readCount() >= 3, "AtmosphereShade: 0 prepass depth, 1 smoke slices, 2 smoke tint, 3 haze light (with Battle Haze)");
	gfx_api::abstract_texture* depth = passCtx.getRead(0);
	gfx_api::abstract_texture* slices = passCtx.getRead(1);
	gfx_api::abstract_texture* tint = passCtx.getRead(2);
	gfx_api::abstract_texture* hazeLight = (passCtx.readCount() > 3) ? passCtx.getRead(3) : s_noiseTexture;
	gfx_api::abstract_texture* lightmap = getTerrainLightmapTexture();
	if (depth == nullptr || slices == nullptr || tint == nullptr || hazeLight == nullptr || lightmap == nullptr)
	{
		return;
	}
	gfx_api::SmokeFrameConstants constants = frameConstants(passCtx, true);
	display3d_fillPassReadUvScaleClamp(passCtx, 1, constants.sliceUvScaleClamp);
	display3d_fillPassReadUvScaleClamp(passCtx, 2, constants.tintUvScaleClamp);

	if (!s_smokeCorners.empty())
	{
		// Unused without haze
		gfx_api::abstract_texture* ground = (s_groundTexture != nullptr) ? s_groundTexture : s_noiseTexture;
		gfx_api::abstract_texture* wind = atmosphere::windTexture().texture;
		auto& pso = gfx_api::SmokeResolvePSO::get();
		gfx_api::constant_buffer_type<SHADER_SMOKE_RESOLVE> resolveConstants {};
		static_cast<gfx_api::SmokeFrameConstants&>(resolveConstants) = constants;
		pso.bind();
		pso.bind_constants(resolveConstants);
		pso.bind_vertex_buffers(s_smokeCornerBuffer.get());
		pso.bind_textures(depth, s_noiseTexture, slices, tint, ground, (wind != nullptr) ? wind : s_noiseTexture, hazeLight);
		pso.draw(s_smokeCorners.size(), 0);
		pso.unbind_vertex_buffers(s_smokeCornerBuffer.get());
	}

	if (!s_sortedPieces.empty())
	{
		// The shadows are behind all of the trails, so they come first
		auto& pso = gfx_api::SmokeTrailPSO::get();
		for (float shadows : {1.f, 0.f})
		{
			constants.drawParams.y = shadows;
			bindLit<gfx_api::SmokeTrailPSO, SHADER_SMOKE_TRAIL>(pso, constants);
			pso.bind_textures(depth, s_noiseTexture, slices, lightmap);
			drawInstances(pso, s_pieceMesh, s_trailBuffer, s_sortedPieces.size());
		}
	}
}

void recordApply(const gfx_api::RenderPassContext& passCtx)
{
	if (!readyToRecord() || s_coveredCorners.empty())
	{
		return;
	}
	ASSERT(passCtx.readCount() == 2, "AtmosphereApply: 0 atmosphere, 1 prepass depth");
	gfx_api::abstract_texture* atmosphere = passCtx.getRead(0);
	gfx_api::abstract_texture* depth = passCtx.getRead(1);
	if (atmosphere == nullptr || depth == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_ATMOSPHERE_APPLY> constants {};
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.colorUvScaleClamp);
	display3d_fillPassReadUvScaleClamp(passCtx, 1, constants.depthUvScaleClamp);
	const std::pair<uint32_t, uint32_t> size = gfx_api::context::get().usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::AtmosphereColor);
	const glm::vec2 pixels(std::max(size.first, 1u), std::max(size.second, 1u));
	constants.atmosphereSize = glm::vec4(pixels, 1.f / pixels);
	constants.depthParams = glm::vec4(s_constants.depthParams.x, s_constants.depthParams.y, 24.f * s_constants.cameraPos.w, MAX_OPACITY);
	auto& pso = gfx_api::AtmosphereApplyPSO::get();
	pso.bind();
	pso.bind_constants(constants);
	pso.bind_vertex_buffers(s_coveredBuffer.get());
	pso.bind_textures(atmosphere, depth);
	pso.draw(s_coveredCorners.size(), 0);
	pso.unbind_vertex_buffers(s_coveredBuffer.get());
}

void shutdown()
{
	s_puffBuffer.free();
	s_trailBuffer.free();
	s_smokeCornerBuffer.free();
	s_coveredBuffer.free();
	s_puffMesh.free();
	s_pieceMesh.free();
	delete s_noiseTexture;
	s_noiseTexture = nullptr;
	delete s_groundTexture;
	s_groundTexture = nullptr;
	s_groundImage.clear();
	s_puffs.clear();
	s_puffInstances.clear();
	s_trailPieces.clear();
	s_pieceDepths.clear();
	s_sortedPieces.clear();
	s_hazeBoxes.clear();
	s_smokeCorners.clear();
	s_coveredCorners.clear();
	s_sliceRange = glm::vec2(0.f);
	s_hazeShows = false;
}

} // namespace atmosphere_pass
