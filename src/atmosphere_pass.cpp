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
 *  Draws smoke in separate passes at a fraction of the scene's resolution.
 *
 *  The CPU writes one instance for each puff. The vertex shaders build and light the geometry.
 */

#include "atmosphere_pass.h"
#include "atmosphere.h"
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

/// Limits the opacity of all smoke together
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

/// Thinner puffs than this are invisible, so they aren't drawn
static constexpr float LEAST_THICKNESS = 0.012f;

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

static FrameBuffer s_puffBuffer(gfx_api::buffer::usage::vertex_buffer, "Smoke puffs");

/// The parts of the screen that have smoke. Only those are shaded and blended.
class Coverage
{
public:
	static constexpr int ACROSS = 64;
	static constexpr int DOWN = 36;

	void clear() { m_rows.fill(0); }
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
static Coverage s_coverage;
static std::vector<glm::vec2> s_coveredCorners; ///< triangles over s_coverage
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

static gfx_api::texture* s_noiseTexture = nullptr;

/// The frame's constants, without those that depend on the pass
static gfx_api::SmokeFrameConstants s_constants;
/// The depth range of the slices
static glm::vec2 s_sliceRange(0.f);

static uint8_t unorm(float value)
{
	return static_cast<uint8_t>(glm::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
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
		s_coverage.add(middle - size, middle + size);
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

static void createMesh()
{
	s_puffMesh.create({{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}}, {0, 1, 2, 2, 1, 3}, "Smoke puff mesh");
}

static void fillFrameConstants(const InGame3DFrameContext& frame, float shown)
{
	const RENDER_STATE renderState = getCurrentRenderState();
	const glm::mat4& viewProjection = frame.perspectiveViewMatrix;
	s_constants.viewProjectionMatrix = viewProjection;
	s_constants.modelUVLightmapMatrix = getModelUVLightmapMatrix();
	s_constants.cameraPos = glm::vec4(frame.cameraPos, glm::length(glm::vec3(glm::row(viewProjection, 3))));
	s_constants.cameraRight = glm::vec4(glm::normalize(glm::vec3(glm::row(frame.viewMatrix, 0))), std::fmod(static_cast<float>(graphicsTime) / GAME_TICKS_PER_SEC, 4096.f));
	s_constants.cameraUp = glm::vec4(glm::normalize(glm::vec3(glm::row(frame.viewMatrix, 1))), gfx_api::context::get().linearLightingEnabled() ? 1.f : 0.f);
	s_constants.sunDirection = glm::vec4(glm::normalize(-getTheSun()), MAX_OPACITY);
	s_constants.ambientLight = pie_GetSceneLighting0(LIGHT_AMBIENT);
	s_constants.sunLight = pie_GetSceneLighting0(LIGHT_DIFFUSE) * 0.7f;
	s_constants.fogColor = glm::vec4(glm::vec3(pie_SceneColourToVec4(pie_GetFogColour())), pie_GetFogEnabled() ? 1.f : 0.f);
	s_constants.fogRange = glm::vec4(renderState.fogBegin, renderState.fogEnd, gfx_api::context::get().isYAxisInverted() ? -1.f : 1.f, 0.f);
	s_constants.depthParams = glm::vec4(frame.perspectiveMatrix[2][2], frame.perspectiveMatrix[3][2], 1.f, 1.f);
	s_constants.drawParams = glm::vec4(shown, 0.f, 0.f, 0.f);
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
		createMesh();
	}

	fillFrameConstants(frame, thinning(frame));
	s_screenReach = glm::abs(glm::vec2(frame.perspectiveMatrix[0][0], frame.perspectiveMatrix[1][1])) * s_constants.cameraPos.w;
	const std::pair<uint32_t, uint32_t> size = gfx_api::context::get().usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::AtmosphereColor);
	s_coverageMargin = 4.f / glm::max(glm::vec2(size.first, size.second), glm::vec2(1.f));
	s_coverage.clear();
	buildPuffs(frame);
	WZ_PERF_COUNT(C_smokePuffs, s_puffInstances.size());
	s_puffs.clear();

	const float spacing = std::max((s_sliceRange.y - s_sliceRange.x) / 3.f, 64.f * s_constants.cameraPos.w);
	s_constants.sliceParams = glm::vec4(s_sliceRange.x, 1.f / spacing, spacing, 0.f);

	listCorners(s_coverage, s_coveredCorners);

	s_puffBuffer.fill(s_puffInstances);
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

void recordShade(const gfx_api::RenderPassContext& passCtx)
{
	if (!readyToRecord() || s_coveredCorners.empty())
	{
		return;
	}
	ASSERT(passCtx.readCount() == 2, "AtmosphereShade: 0 smoke slices, 1 smoke tint");
	gfx_api::abstract_texture* slices = passCtx.getRead(0);
	gfx_api::abstract_texture* tint = passCtx.getRead(1);
	if (slices == nullptr || tint == nullptr)
	{
		return;
	}
	auto& pso = gfx_api::SmokeResolvePSO::get();
	gfx_api::constant_buffer_type<SHADER_SMOKE_RESOLVE> constants {};
	static_cast<gfx_api::SmokeFrameConstants&>(constants) = frameConstants(passCtx, false);
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.sliceUvScaleClamp);
	display3d_fillPassReadUvScaleClamp(passCtx, 1, constants.tintUvScaleClamp);
	pso.bind();
	pso.bind_constants(constants);
	pso.bind_vertex_buffers(s_coveredBuffer.get());
	pso.bind_textures(slices, tint);
	pso.draw(s_coveredCorners.size(), 0);
	pso.unbind_vertex_buffers(s_coveredBuffer.get());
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
	s_coveredBuffer.free();
	s_puffMesh.free();
	delete s_noiseTexture;
	s_noiseTexture = nullptr;
	s_puffs.clear();
	s_puffInstances.clear();
	s_coveredCorners.clear();
	s_sliceRange = glm::vec2(0.f);
}

} // namespace atmosphere_pass
