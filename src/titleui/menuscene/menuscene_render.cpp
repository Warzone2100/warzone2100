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
/** @file menuscene_render.cpp
 * The studio renderer (menuscene_studio.h): the background (sky, pad, the key light's beam), the floor reflection,
 * the parts, smoke, particles and sprites, either straight into the swapchain or into a scene color target.
 * It also draws the shadow atlas (the key light's map and the sky-visibility maps, each light view in its own tile
 * of one depth surface), and the depth of field and composite passes. Everything comes from a StudioFrame.
 */

#include "menuscene_studio.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/piematrix.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/tex.h"
#include "lib/ivis_opengl/render_graph/render_pass.h"

#include "../../display3d_render_internal.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>

namespace menuscene
{

namespace
{

struct Resources
{
	gfx_api::texture* white = nullptr;
	gfx_api::texture* hazeNoise = nullptr;
	gfx_api::buffer* zeroTangents = nullptr;
	size_t zeroTangentsSize = 0;
	std::vector<gfx_api::buffer*> particleBuffers;
	std::vector<gfx_api::buffer*> smokeBuffers;
	std::vector<gfx_api::buffer*> spriteBuffers;
	std::vector<gfx_api::buffer*> mirroredSpriteBuffers;
	std::vector<gfx_api::buffer*> paperBuffers;
	std::vector<gfx_api::buffer*> skyBuffers;
	std::vector<gfx_api::MenuParticleVertex> vertices;
	gfx_api::buffer* atlasClearQuad = nullptr;
};

Resources& resources()
{
	static Resources r;
	return r;
}

gfx_api::texture& whiteTexture()
{
	Resources& res = resources();
	if (res.white == nullptr)
	{
		iV_Image image;
		image.allocate(4, 4, 4, true);
		unsigned char* data = image.bmp_w();
		for (size_t i = 0; i < 4 * 4 * 4; ++i)
		{
			data[i] = 255;
		}
		res.white = gfx_api::context::get().create_texture(1, 4, 4, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "mem::menuscene_white");
		res.white->upload(0, image);
	}
	return *res.white;
}

/// The haze's value noise (see menuHazeNoise3() in menu_haze_shading.glsl): a random value per texel in r, and in g
/// the one 37 x 17 texels on. Tiles every 256 texels.
gfx_api::texture& hazeNoiseTexture()
{
	Resources& res = resources();
	if (res.hazeNoise == nullptr)
	{
		constexpr unsigned size = 256;
		std::vector<uint8_t> values(size * size);
		uint32_t state = 0x9e3779b9u;
		for (uint8_t& value : values)
		{
			// (xorshift: the same noise everywhere, every run)
			state ^= state << 13;
			state ^= state >> 17;
			state ^= state << 5;
			value = static_cast<uint8_t>(state >> 24);
		}
		iV_Image image;
		image.allocate(size, size, 4, true);
		unsigned char* data = image.bmp_w();
		for (unsigned y = 0; y < size; ++y)
		{
			for (unsigned x = 0; x < size; ++x)
			{
				unsigned char* texel = data + 4 * (y * size + x);
				texel[0] = values[y * size + x];
				texel[1] = values[((y + 17) % size) * size + (x + 37) % size];
				texel[2] = 0;
				texel[3] = 255;
			}
		}
		res.hazeNoise = gfx_api::context::get().create_texture(1, size, size, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "mem::menuscene_hazenoise");
		res.hazeNoise->upload(0, image);
	}
	return *res.hazeNoise;
}

gfx_api::buffer* zeroTangents(size_t vertexCount)
{
	Resources& res = resources();
	const size_t needed = std::max<size_t>(vertexCount, 1) * 4 * sizeof(gfx_api::gfxFloat);
	if (res.zeroTangents == nullptr || res.zeroTangentsSize < needed)
	{
		delete res.zeroTangents;
		const size_t size = std::max<size_t>(needed, 4096 * 4 * sizeof(gfx_api::gfxFloat));
		std::vector<uint8_t> zeros(size, 0);
		res.zeroTangents = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "menuscene::zeroTangents");
		res.zeroTangents->upload(size, zeros.data());
		res.zeroTangentsSize = size;
	}
	return res.zeroTangents;
}

/// A ring of stream buffers (one per frame in flight, plus one)
gfx_api::buffer* streamBuffer(std::vector<gfx_api::buffer*>& ring, const char* name)
{
	auto& ctx = gfx_api::context::get();
	if (ring.empty())
	{
		ring.resize(ctx.maxFramesInFlight() + 1, nullptr);
		for (size_t i = 0; i < ring.size(); ++i)
		{
			ring[i] = ctx.create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::stream_draw, std::string(name) + "[" + std::to_string(i) + "]");
		}
	}
	return ring[ctx.current_FrameNum() % ring.size()];
}

// ---------------------------------------------------------------------------------------------------------------
// The shadow atlas: the key light's map (S x S) on the left, the sky-visibility maps (S/2 x S) on the right, in 4
// columns (32 directions in 4 x 8 square tiles, or 16 in 4 x 4 tiles twice as tall)

constexpr int kDomeColumns = 4;
static_assert(ShadowAtlasState::kMaxDome == gfx_api::MENU_DOME_MAX, "ShadowAtlasState holds a stamp per sky direction");

int domeRows(int count)
{
	return std::max(1, (std::min<int>(count, gfx_api::MENU_DOME_MAX) + kDomeColumns - 1) / kDomeColumns);
}

/// `count` directions over the hemisphere, evenly spread (a Fibonacci spiral, uniform in solid angle)
std::array<glm::vec3, gfx_api::MENU_DOME_MAX> domeDirections(int count)
{
	std::array<glm::vec3, gfx_api::MENU_DOME_MAX> d;
	d.fill(glm::vec3(0.f, 1.f, 0.f));
	const int n = std::max(1, std::min<int>(count, gfx_api::MENU_DOME_MAX));
	const float golden = 2.39996323f;
	for (int i = 0; i < n; ++i)
	{
		const float y = 0.03f + 0.955f * (1.f - (static_cast<float>(i) + 0.5f) / static_cast<float>(n));
		const float r = std::sqrt(std::max(0.f, 1.f - y * y));
		const float phi = static_cast<float>(i) * golden;
		d[static_cast<size_t>(i)] = glm::vec3(std::cos(phi) * r, y, std::sin(phi) * r);
	}
	return d;
}

// The sky occlusion's reach from the unit, in sky-view extents (the unit's half size, more when exploded).
// It fades out between these, with room for a unit high above the floor (a VTOL).
constexpr float kSkyReachStart = 2.5f;
constexpr float kSkyReachEnd = 3.5f;

struct AtlasLayout
{
	bool valid = false;
	float S = 0.f; // the key light map's side (= atlas height)
	float W = 0.f; // atlas width
	float keyScale = 1.f;
	glm::vec2 domeOrigin = glm::vec2(0.f);
	glm::vec2 tileSize = glm::vec2(0.f);
	float domeW = 0.f; // the width of the sky-visibility maps' target
};

AtlasLayout atlasLayout(const StudioSurfaces& surfaces, int domeCount)
{
	AtlasLayout layout;
	if (surfaces.shadowAtlas == nullptr || surfaces.shadowAtlasWidth == 0 || surfaces.shadowAtlasHeight == 0)
	{
		return layout;
	}
	layout.S = static_cast<float>(surfaces.shadowAtlasHeight);
	layout.W = static_cast<float>(surfaces.shadowAtlasWidth);
	layout.keyScale = layout.S / layout.W;
	// (the sky-visibility maps fill a target of their own)
	if (surfaces.shadowDome == nullptr || surfaces.shadowDomeWidth == 0 || surfaces.shadowDomeHeight == 0)
	{
		return layout;
	}
	layout.domeOrigin = glm::vec2(0.f);
	layout.tileSize = glm::vec2(1.f / kDomeColumns, 1.f / static_cast<float>(domeRows(domeCount)));
	layout.domeW = static_cast<float>(surfaces.shadowDomeWidth);
	layout.valid = true;
	return layout;
}

/// The atlas tile's transform in NDC (xy = scale, zw = offset), for a uv rectangle (origin, size)
glm::vec4 tileTransform(const glm::vec2& origin, const glm::vec2& size)
{
	return glm::vec4(size.x, size.y, 2.f * origin.x + size.x - 1.f, 2.f * origin.y + size.y - 1.f);
}

struct DomeFrame
{
	glm::vec3 center = glm::vec3(0.f);
	float extent = 1.f;    // orthographic half extent
	float depthHalf = 1.f; // half the depth range
	int count = 0;
};

DomeFrame domeFrame(const StudioFrame& f)
{
	DomeFrame dome;
	const float r = f.coverRadius;
	dome.center = glm::vec3(0.f, f.centerY + f.explode * 0.6f * r, 0.f);
	dome.extent = r * (1.2f + f.explode * 1.0f) * f.spread;
	dome.depthHalf = dome.extent * 1.6f;
	dome.count = std::min<int>(f.quality.domeCount, gfx_api::MENU_DOME_MAX);
	return dome;
}

/// The sky views the atlas holds: the frame's, or (when the atlas is kept across frames) the ones it was drawn with
DomeFrame atlasDomeFrame(const StudioFrame& f, const StudioSurfaces& surfaces)
{
	DomeFrame dome = domeFrame(f);
	const ShadowAtlasState* state = surfaces.atlasState;
	if (state != nullptr && state->valid && state->domeCount == dome.count)
	{
		dome.center = state->domeCenter;
		dome.extent = state->domeExtent;
		dome.depthHalf = dome.extent * 1.6f;
	}
	return dome;
}

glm::mat4 domeViewProj(const DomeFrame& dome, const glm::vec3& dir)
{
	const float L = dome.depthHalf * 2.f;
	const glm::mat4 view = glm::lookAt(dome.center + dir * L, dome.center, glm::vec3(0.f, 1.f, 0.f));
	const glm::mat4 proj = glm::ortho(-dome.extent, dome.extent, -dome.extent, dome.extent, L - dome.depthHalf, L + dome.depthHalf);
	return proj * view;
}

float keyExtent(const StudioFrame& f)
{
	return f.coverRadius * 2.6f * f.spread;
}

/// The key light's shadow map matrix (world -> clip)
glm::mat4 shadowLightViewProj(const StudioFrame& f)
{
	const float radius = f.radius;
	// Big enough for the exploded view and the pad around the unit (and the units around it: its depth range too)
	const float extent = keyExtent(f);
	const float reach = radius * f.spread;
	const glm::vec3 center(0.f, radius * 0.7f, 0.f);
	const glm::vec3 lightPos = center + f.rig.keyDir * reach * 8.f;
	const glm::mat4 view = glm::lookAt(lightPos, center, glm::vec3(0.f, 1.f, 0.f));
	const glm::mat4 proj = glm::ortho(-extent, extent, -extent, extent, reach * 2.f, reach * 14.f);
	return proj * view;
}

glm::mat4 shadowSamplingMatrix(const StudioFrame& f)
{
	const glm::mat4 bias(
		0.5f, 0.f, 0.f, 0.f,
		0.f, 0.5f, 0.f, 0.f,
		0.f, 0.f, 0.5f, 0.f,
		0.5f, 0.5f, 0.5f, 1.f);
	return bias * shadowLightViewProj(f);
}

/// What every shader of the frame shares about the lighting
gfx_api::MenuLightingConstants lightingConstants(const StudioFrame& f, const StudioSurfaces& surfaces, bool shadowed)
{
	const StudioRig& r = f.rig;
	const QualitySettings& quality = f.quality;
	const float radius = f.radius;
	gfx_api::MenuLightingConstants c {};

	if (shadowed)
	{
		const AtlasLayout layout = atlasLayout(surfaces, quality.domeCount);
		const float E = keyExtent(f);
		const float depthRange = radius * f.spread * 12.f;
		const float texelWorld = 2.f * E / std::max(layout.S, 1.f);
		c.shadowParams = glm::vec4(texelWorld * 2.f, 0.0008f,
			1.6f * radius * r.keyAngularRadius / (2.f * E),
			depthRange * r.keyAngularRadius / (2.f * E));
		c.atlas = glm::vec4(layout.keyScale, 1.f, 1.f / std::max(layout.W, 1.f), 1.f / std::max(layout.S, 1.f));
		c.domeTile = glm::vec4(layout.domeOrigin, layout.tileSize);
		const DomeFrame dome = atlasDomeFrame(f, surfaces);
		// (a tile's coarser side: its width)
		const float tileTexels = std::max(1.f, layout.tileSize.x * layout.domeW);
		c.domeParams = glm::vec4(static_cast<float>(dome.count), static_cast<float>(kDomeColumns), dome.depthHalf, 1.5f * 2.f * dome.extent / tileTexels);
		c.domeCenter = glm::vec4(dome.center, dome.extent);
		// The sky occlusion's reach: it fades out between these distances from the unit (in dome extents)
		c.skyReach = quality.boundedSky ? glm::vec4(kSkyReachStart * dome.extent, kSkyReachEnd * dome.extent, 0.f, 0.f) : glm::vec4(0.f);
		const auto dirs = domeDirections(dome.count);
		for (size_t i = 0; i < dirs.size(); ++i)
		{
			c.domeDirs[i] = glm::vec4(dirs[i], 0.f);
		}
		if (quality.volumeSteps > 0 && dome.count > 0)
		{
			// The beam: a cool back light from behind and above, along the sky direction closest to it
			const glm::vec3 wanted = glm::normalize(glm::vec3(-0.4f, 0.8f, -0.5f));
			int beamDir = 0;
			for (int i = 1; i < dome.count; ++i)
			{
				if (glm::dot(dirs[static_cast<size_t>(i)], wanted) > glm::dot(dirs[static_cast<size_t>(beamDir)], wanted))
				{
					beamDir = i;
				}
			}
			const float breathing = 1.f + 0.08f * f.ambient * std::sin(static_cast<float>(f.time) * 0.45f);
			// (its density per the beam's width: as bright, however wide what is on show makes it)
			c.volume = glm::vec4(static_cast<float>(quality.volumeSteps), r.beamDensity / (radius * f.spread) * (1.f - 0.5f * f.dim), 0.45f, 0.35f / radius);
			c.volumeColor = glm::vec4(r.beamColor * breathing, static_cast<float>(beamDir));
			c.beam = glm::vec4(dome.center, dome.extent * 0.95f);
		}
	}

	if (shadowed && r.hazeNoise > 0.f)
	{
		c.haze = glm::vec4(r.hazeNoise, r.hazeScale / std::max(radius, 1.f), r.hazeDrift * radius, f.minimalMotion ? 0.f : static_cast<float>(f.time));
	}
	if (shadowed && r.cookie > 0)
	{
		c.cookie = glm::vec4(static_cast<float>(r.cookie), r.cookieStripes, r.cookieSoftness, r.cookieDepth);
	}
	if (f.sweep.amount > 0.f)
	{
		c.sweep = glm::vec4(glm::normalize(f.sweep.dir), f.sweep.position);
		c.sweepCenter = glm::vec4(f.sweep.center, std::max(f.sweep.halfWidth, 0.01f));
		c.sweepColor = glm::vec4(f.sweep.colour * f.sweep.amount, 0.f);
	}
	if (f.pointLight.radius > 0.f)
	{
		c.pointPos = glm::vec4(f.pointLight.position, f.pointLight.radius);
		c.pointColor = glm::vec4(f.pointLight.colour, 0.f);
	}
	if (f.glowLight.radius > 0.f)
	{
		c.pointPos2 = glm::vec4(f.glowLight.position, f.glowLight.radius);
		c.pointColor2 = glm::vec4(f.glowLight.colour, 0.f);
	}
	return c;
}

// ---------------------------------------------------------------------------------------------------------------
// Models

template<typename PSO, SHADER_MODE Shader, bool Shadowed>
void drawShape(const iIMDShape* level, const gfx_api::MenuShowcaseConstants& base, gfx_api::abstract_texture* atlas, gfx_api::abstract_texture* dome = nullptr)
{
	const auto& textures = level->getTextures();
	if (textures.texpage == iV_TEX_INVALID || level->buffers[VBO_VERTEX] == nullptr || level->buffers[VBO_INDEX] == nullptr || level->polys.empty())
	{
		return;
	}
	gfx_api::constant_buffer_type<Shader> cb;
	static_cast<gfx_api::MenuShowcaseConstants&>(cb) = base;
	gfx_api::texture& white = whiteTexture();
	gfx_api::texture* tcmask = (textures.tcmaskpage != iV_TEX_INVALID) ? &pie_Texture(textures.tcmaskpage) : &white;
	gfx_api::texture* normal = (textures.normalpage != iV_TEX_INVALID) ? &pie_Texture(textures.normalpage) : &white;
	gfx_api::texture* specular = (textures.specularpage != iV_TEX_INVALID) ? &pie_Texture(textures.specularpage) : &white;
	const bool hasTangents = level->buffers[VBO_TANGENT] != nullptr;
	gfx_api::buffer* tangents = hasTangents ? level->buffers[VBO_TANGENT] : zeroTangents(level->vertexCount);
	cb.flags = glm::vec4(
		(textures.tcmaskpage != iV_TEX_INVALID) ? 1.f : 0.f,
		(textures.normalpage != iV_TEX_INVALID) ? 1.f : 0.f,
		(textures.specularpage != iV_TEX_INVALID) ? 1.f : 0.f,
		hasTangents ? 1.f : 0.f);

	PSO::get().bind();
	PSO::get().bind_constants(cb);
	if constexpr (Shadowed)
	{
		PSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normal, specular, atlas, (dome != nullptr) ? dome : atlas);
	}
	else
	{
		(void)atlas;
		(void)dome;
		PSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normal, specular);
	}
	PSO::get().bind_vertex_buffers(level->buffers[VBO_VERTEX], level->buffers[VBO_NORMAL], level->buffers[VBO_TEXCOORD], tangents);
	gfx_api::context::get().bind_index_buffer(*level->buffers[VBO_INDEX], gfx_api::index_type::u16);
	PSO::get().draw_elements(level->polys.size() * 3, 0);
	PSO::get().unbind_vertex_buffers(level->buffers[VBO_VERTEX], level->buffers[VBO_NORMAL], level->buffers[VBO_TEXCOORD], tangents);
	gfx_api::context::get().unbind_index_buffer(*level->buffers[VBO_INDEX]);
}

enum class PartsPass : uint8_t
{
	Opaque,
	Translucent,
	Mirrored, ///< the floor reflection (opaque parts, mirrored in the floor)
};

void drawParts(const StudioFrame& f, const StudioSurfaces& surfaces, PartsPass pass, bool shadowed, bool outputLinear, const gfx_api::MenuLightingConstants& lighting)
{
	const StudioRig& r = f.rig;
	auto& ctx = gfx_api::context::get();
	gfx_api::abstract_texture* atlas = shadowed ? surfaces.shadowAtlas : nullptr;
	if (shadowed && atlas == nullptr)
	{
		shadowed = false;
	}
	const float radius = f.radius;
	const bool volumetric = shadowed && lighting.volume.x > 0.5f;
	// (a glossy floor's reflection reaches higher: it blurs as it fades)
	const float reflectionFade = (f.quality.glossyFloor && surfaces.hasReflection()) ? 1.5f : 0.9f;

	gfx_api::MenuShowcaseConstants base {};
	base.projectionMatrix = f.camera.proj;
	base.viewMatrix = f.camera.view;
	base.shadowMatrix = shadowed ? shadowSamplingMatrix(f) : glm::mat4(1.f);
	base.cameraPos = glm::vec4(f.camera.position, 1.f);
	// (2: the reflection at half resolution, in its own pass, more simply lit)
	const bool simplyLit = shadowed && pass == PartsPass::Mirrored && surfaces.hasReflection();
	base.keyDir = glm::vec4(r.keyDir, shadowed ? (simplyLit ? 2.f : 1.f) : 0.f);
	base.keyColor = glm::vec4(r.keyColor, r.wrap);
	base.fillDir = glm::vec4(r.fillDir, 0.f);
	base.fillColor = glm::vec4(r.fillColor, 0.f);
	base.rimColor = glm::vec4(r.rimColor, r.rimPower);
	base.skyAmbient = glm::vec4(r.skyAmbient, r.environment);
	base.groundAmbient = glm::vec4(r.groundAmbient, 1.f);
	auto teamColour = [](int index) {
		const PIELIGHT team = pal_GetTeamColour(index);
		return glm::vec4(team.byte.r / 255.f, team.byte.g / 255.f, team.byte.b / 255.f, 1.f);
	};
	base.teamColour = teamColour(f.teamColour);
	base.params2 = glm::vec4(static_cast<float>(f.time), 0.09f, 0.f, r.aoStrength);
	base.clipPlane = glm::vec4(0.f);
	base.holoColor = glm::vec4(r.holoColor, r.scanlineFrequency);
	base.flags2 = glm::vec4(ctx.linearLightingEnabled() ? 1.f : 0.f, outputLinear ? 1.f : 0.f, 0.f, (pass == PartsPass::Mirrored) ? 1.f : 0.f);
	base.lighting = lighting;

	// The reflection: mirrored in the floor (y = 0)
	const glm::mat4 mirror = glm::scale(glm::vec3(1.f, -1.f, 1.f));

	for (const PartDraw& draw : f.draws)
	{
		const bool translucent = draw.holo > 0.001f || draw.alpha < 0.999f;
		if (draw.materialize <= 0.001f || draw.alpha <= 0.001f)
		{
			continue;
		}
		if ((pass == PartsPass::Translucent) != translucent)
		{
			continue;
		}
		gfx_api::MenuShowcaseConstants constants = base;
		const glm::mat4 model = (pass == PartsPass::Mirrored) ? mirror * draw.matrix : draw.matrix;
		constants.modelMatrix = model;
		constants.normalMatrix = glm::transpose(glm::inverse(glm::mat4(glm::mat3(model))));
		constants.params = glm::vec4(draw.materialize, draw.holo, draw.alpha, draw.flash);
		constants.flags2.z = draw.seed;
		constants.material = glm::vec4(r.microDetail, r.bumpHeight, 1.f, draw.damage);
		constants.extra = glm::vec4(radius * reflectionFade, (volumetric && pass == PartsPass::Opaque && !surfaces.hazePass) ? 1.f : 0.f, draw.ember, (draw.haze >= 0.f) ? draw.haze : (draw.hero ? 0.f : 0.28f));
		constants.tint = draw.tint;
		constants.emissive = draw.emissive;
		constants.flashColor = draw.flashColour;
		constants.slice = draw.slice;
		if (draw.teamColour >= 0)
		{
			constants.teamColour = teamColour(draw.teamColour);
		}
		for (const iIMDShape* level = draw.shape; level != nullptr; level = level->next.get())
		{
			switch (pass)
			{
			case PartsPass::Mirrored:
				if (shadowed)
				{
					drawShape<gfx_api::MenuShowcaseShadowedMirroredPSO, SHADER_MENU_SHOWCASE_SHADOWED, true>(level, constants, atlas, surfaces.shadowDome);
				}
				else
				{
					drawShape<gfx_api::MenuShowcaseMirroredPSO, SHADER_MENU_SHOWCASE, false>(level, constants, nullptr);
				}
				break;
			case PartsPass::Translucent:
				if (shadowed)
				{
					drawShape<gfx_api::MenuShowcaseShadowedAlphaPSO, SHADER_MENU_SHOWCASE_SHADOWED, true>(level, constants, atlas, surfaces.shadowDome);
				}
				else
				{
					drawShape<gfx_api::MenuShowcaseAlphaPSO, SHADER_MENU_SHOWCASE, false>(level, constants, nullptr);
				}
				break;
			case PartsPass::Opaque:
				if (shadowed)
				{
					drawShape<gfx_api::MenuShowcaseShadowedOpaquePSO, SHADER_MENU_SHOWCASE_SHADOWED, true>(level, constants, atlas, surfaces.shadowDome);
				}
				else
				{
					drawShape<gfx_api::MenuShowcaseOpaquePSO, SHADER_MENU_SHOWCASE, false>(level, constants, nullptr);
				}
				break;
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Background

enum class BackgroundMode : uint8_t
{
	Opaque,
	Clear,      ///< black + far depth (before the floor reflection)
	OverMirror, ///< blended over the floor reflection
	Glossy,     ///< opaque, sampling the reflection drawn in its own pass (and its blurs)
};

/// The background's constants (`shadowed`: with the shadow atlas)
gfx_api::MenuBackgroundConstants backgroundConstants(const StudioFrame& f, const StudioSurfaces& surfaces, BackgroundMode mode, bool shadowed, bool outputLinear, const gfx_api::MenuLightingConstants& lighting)
{
	const StudioRig& r = f.rig;
	const float radius = f.radius;
	const float camDistance = glm::length(f.camera.position - f.camera.target);

	gfx_api::MenuBackgroundConstants c {};
	c.viewProj = f.camera.viewProj;
	c.invViewProj = glm::inverse(f.camera.viewProj);
	c.shadowMatrix = shadowed ? shadowSamplingMatrix(f) : glm::mat4(1.f);
	c.cameraPos = glm::vec4(f.camera.position, 1.f);
	c.keyDir = glm::vec4(r.keyDir, shadowed ? 1.f : 0.f);
	const float breathing = 1.f + 0.06f * f.ambient * std::sin(static_cast<float>(f.time) * 0.45f);
	c.keyColor = glm::vec4(r.keyColor * breathing, 0.f);
	c.skyTop = glm::vec4(0.018f, 0.022f, 0.032f, 0.f);
	c.skyHorizon = glm::vec4(0.075f, 0.085f, 0.105f, 0.f);
	c.floorColor = glm::vec4(0.050f, 0.056f, 0.066f, 0.f);
	c.gridColor = glm::vec4(0.16f, 0.38f, 0.50f, std::max(6.f, radius * 0.22f));
	c.fogColor = glm::vec4(0.055f, 0.065f, 0.08f, f.fog * 0.85f);
	const float reach = radius * f.spread;
	c.params = glm::vec4(static_cast<float>(f.time), reach * 2.3f, 1.f / std::max(1.f, camDistance * 2.2f), 0.075f * breathing);
	c.params2 = glm::vec4(0.45f, f.dim, outputLinear ? 1.f : 0.f, 0.f);
	c.contact = glm::vec4(f.contactCenter.x, f.contactFade, f.contactCenter.z, f.contactRadius);
	for (size_t i = 0; i < gfx_api::MENU_CONTACT_MAX && i < f.contacts.size(); ++i)
	{
		c.contacts[i] = f.contacts[i];
	}
	c.ring = f.ring;
	c.shaft = glm::vec4(reach * 1.6f, reach * 7.5f, -reach * 2.6f, 0.17f);
	c.viewport = glm::vec4(f.minimalMotion ? 0.f : 1.f, r.aoStrength, (f.minimalMotion || f.hexPulse > 3.f) ? -1.f : f.hexPulse, 0.6f);
	const bool reflected = (mode == BackgroundMode::OverMirror || mode == BackgroundMode::Glossy);
	// (w: the beam's haze is drawn at half resolution by a pass of its own)
	c.floorParams = glm::vec4(reflected ? r.floorReflectivity : 0.f, (mode == BackgroundMode::Clear) ? 1.f : 0.f, 0.6f, (surfaces.hazePass && shadowed) ? 1.f : 0.f);
	for (size_t i = 0; i < 2; ++i)
	{
		c.reflectionUv[i] = surfaces.reflectionUv[i];
	}
	// (fully blurred at 1.2x the reflection's fade height, where the mirrored draws' alpha saturates,
	// and a little blur even at the contact)
	c.reflectionParams = glm::vec4(radius * 1.5f * 1.2f, 0.22f, 0.f, 0.f);
	// (the floor's shadows from their half resolution pass)
	c.floorShadowUv = (shadowed && surfaces.floorShadow != nullptr) ? surfaces.floorShadowUv : glm::vec4(0.f);
	c.lighting = lighting;
	return c;
}

void drawBackground(const StudioFrame& f, const StudioSurfaces& surfaces, BackgroundMode mode, bool shadowed, bool outputLinear, const gfx_api::MenuLightingConstants& lighting)
{
	gfx_api::abstract_texture* atlas = shadowed ? surfaces.shadowAtlas : nullptr;
	if (atlas == nullptr)
	{
		shadowed = false;
	}
	const gfx_api::MenuBackgroundConstants c = backgroundConstants(f, surfaces, mode, shadowed, outputLinear, lighting);
	// (the floor's shadows from their half resolution pass, or unused without it: the atlas again)
	gfx_api::abstract_texture* floorShadow = (surfaces.floorShadow != nullptr) ? surfaces.floorShadow : atlas;

	if (mode == BackgroundMode::Glossy && shadowed && surfaces.hasReflection())
	{
		gfx_api::constant_buffer_type<SHADER_MENU_BACKGROUND_GLOSSY> cb;
		static_cast<gfx_api::MenuBackgroundConstants&>(cb) = c;
		display3d_drawFullscreenTriangle<gfx_api::MenuBackgroundGlossyPSO>(cb, atlas, surfaces.reflection[0], surfaces.reflection[1], floorShadow, surfaces.shadowDome);
		return;
	}

	if (shadowed)
	{
		gfx_api::constant_buffer_type<SHADER_MENU_BACKGROUND_SHADOWED> cb;
		static_cast<gfx_api::MenuBackgroundConstants&>(cb) = c;
		if (mode == BackgroundMode::OverMirror)
		{
			display3d_drawFullscreenTriangle<gfx_api::MenuBackgroundShadowedAlphaPSO>(cb, atlas, floorShadow, surfaces.shadowDome);
		}
		else
		{
			display3d_drawFullscreenTriangle<gfx_api::MenuBackgroundShadowedPSO>(cb, atlas, floorShadow, surfaces.shadowDome);
		}
	}
	else
	{
		gfx_api::constant_buffer_type<SHADER_MENU_BACKGROUND> cb;
		static_cast<gfx_api::MenuBackgroundConstants&>(cb) = c;
		if (mode == BackgroundMode::OverMirror)
		{
			display3d_drawFullscreenTriangle<gfx_api::MenuBackgroundAlphaPSO>(cb);
		}
		else
		{
			display3d_drawFullscreenTriangle<gfx_api::MenuBackgroundPSO>(cb);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Particles and sprites

void pushQuad(std::vector<gfx_api::MenuParticleVertex>& vertices, const glm::vec3 corners[4], const glm::vec3& colour, float alpha)
{
	static const float uvs[4][2] = {{0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
	static const int order[6] = {0, 1, 2, 0, 2, 3};
	for (int i : order)
	{
		gfx_api::MenuParticleVertex v;
		v.pos[0] = corners[i].x; v.pos[1] = corners[i].y; v.pos[2] = corners[i].z;
		v.uv[0] = uvs[i][0]; v.uv[1] = uvs[i][1];
		v.colour[0] = colour.r; v.colour[1] = colour.g; v.colour[2] = colour.b; v.colour[3] = alpha;
		vertices.push_back(v);
	}
}

/// The point light at a point (as the shaders compute it), for particles lit on the CPU
glm::vec3 pointLightAt(const StudioPointLight& light, const glm::vec3& p)
{
	if (light.radius <= 0.f)
	{
		return glm::vec3(0.f);
	}
	const float x = glm::length(light.position - p) / light.radius;
	float window = std::clamp(1.f - x * x * x * x, 0.f, 1.f);
	window *= window;
	return light.colour * (window / (1.f + 18.f * x * x));
}

template<typename PSO>
void drawVertices(const StudioFrame& f, gfx_api::buffer* buffer, const std::vector<gfx_api::MenuParticleVertex>& vertices, bool outputLinear, bool alphaBlended)
{
	buffer->upload(vertices.size() * sizeof(gfx_api::MenuParticleVertex), vertices.data());
	gfx_api::constant_buffer_type<SHADER_MENU_PARTICLE> constants {};
	constants.viewProj = f.camera.viewProj;
	constants.params = glm::vec4(outputLinear ? 1.f : 0.f, alphaBlended ? 1.f : 0.f, 0.f, 0.f);
	PSO::get().bind();
	PSO::get().bind_constants(constants);
	PSO::get().bind_vertex_buffers(buffer);
	PSO::get().draw(vertices.size(), 0);
	PSO::get().unbind_vertex_buffers(buffer);
}

void drawSmoke(const StudioFrame& f, bool outputLinear)
{
	Resources& res = resources();
	const glm::mat4 invView = glm::inverse(f.camera.view);
	const glm::vec3 right = glm::vec3(invView[0]);
	const glm::vec3 up = glm::vec3(invView[1]);
	std::vector<const Particle*> smoke;
	for (const Particle& p : f.particles)
	{
		const ParticleStyle& style = particleStyle(p.kind);
		if (style.alphaBlended && style.shape == ParticleStyle::Shape::Dot)
		{
			smoke.push_back(&p);
		}
	}
	if (smoke.empty())
	{
		return;
	}
	// Back to front
	const glm::vec3 eye = f.camera.position;
	std::sort(smoke.begin(), smoke.end(), [&eye](const Particle* a, const Particle* b) {
		return glm::dot(a->pos - eye, a->pos - eye) > glm::dot(b->pos - eye, b->pos - eye);
	});
	auto& vertices = res.vertices;
	vertices.clear();
	for (const Particle* p : smoke)
	{
		const float t = std::clamp(p->age / std::max(p->life, 0.01f), 0.f, 1.f);
		const float opacity = p->intensity * std::sin(std::sqrt(t) * 3.1415926f) * (1.f - 0.5f * f.dim);
		if (opacity <= 0.003f)
		{
			continue;
		}
		const glm::vec3 lit = p->colour + (pointLightAt(f.pointLight, p->pos) + pointLightAt(f.glowLight, p->pos)) * 0.45f + glm::vec3(0.03f, 0.032f, 0.036f);
		const glm::vec3 a = right * p->size;
		const glm::vec3 b = up * p->size;
		const glm::vec3 corners[4] = {p->pos - a - b, p->pos + a - b, p->pos + a + b, p->pos - a + b};
		pushQuad(vertices, corners, lit, opacity);
	}
	if (!vertices.empty())
	{
		drawVertices<gfx_api::MenuParticleAlphaPSO>(f, streamBuffer(res.smokeBuffers, "menuscene::smoke"), vertices, outputLinear, true);
	}
}

/// What casts the key light's shadow, as spheres (center, radius): the parts' bounds, a little inside them
std::vector<glm::vec4> shadowOccluders(const StudioFrame& f)
{
	std::vector<glm::vec4> spheres;
	for (const PartDraw& d : f.draws)
	{
		if (!d.castsShadow || d.shape == nullptr || d.materialize < 0.5f)
		{
			continue;
		}
		const glm::vec3 size(d.shape->max.x - d.shape->min.x, d.shape->max.y - d.shape->min.y, d.shape->max.z - d.shape->min.z);
		const float scale = glm::length(glm::vec3(d.matrix[0]));
		spheres.emplace_back(d.anchor, 0.42f * glm::length(size) * scale);
	}
	return spheres;
}

/// How much of the key light reaches p, past the occluders (soft: 0.1 deep in a shadow .. 1)
float keyVisibility(const std::vector<glm::vec4>& occluders, const glm::vec3& p, const glm::vec3& toLight)
{
	float visible = 1.f;
	for (const glm::vec4& o : occluders)
	{
		const glm::vec3 v = glm::vec3(o) - p;
		const float along = glm::dot(v, toLight);
		if (along <= 0.f)
		{
			continue;
		}
		const float off = std::sqrt(std::max(glm::dot(v, v) - along * along, 0.f));
		const float r = o.w;
		const float t = std::clamp((off - 0.55f * r) / std::max(0.5f * r, 1e-3f), 0.f, 1.f);
		visible *= 1.f - 0.9f * (1.f - t * t * (3.f - 2.f * t));
	}
	return visible;
}

void drawParticles(const StudioFrame& f, bool outputLinear, const gfx_api::MenuLightingConstants& lighting)
{
	Resources& res = resources();
	if (f.particles.empty())
	{
		return;
	}
	// (dust: bright in the key light, dim in the shadows the parts cast)
	const std::vector<glm::vec4> occluders = shadowOccluders(f);
	const glm::vec3 toLight = glm::normalize(f.rig.keyDir);
	// (and they catch the back light's beam, where it is: a cylinder along a sky direction)
	const bool beam = lighting.volume.x > 0.5f && lighting.beam.w > 0.f;
	const glm::vec3 beamAxis = beam ? glm::vec3(lighting.domeDirs[static_cast<size_t>(lighting.volumeColor.w + 0.5f) % gfx_api::MENU_DOME_MAX]) : glm::vec3(0.f, 1.f, 0.f);
	// Camera facing quads
	const glm::mat4 invView = glm::inverse(f.camera.view);
	const glm::vec3 right = glm::vec3(invView[0]);
	const glm::vec3 up = glm::vec3(invView[1]);
	auto& vertices = res.vertices;
	vertices.clear();
	vertices.reserve(f.particles.size() * 6);
	for (const Particle& p : f.particles)
	{
		const ParticleStyle& style = particleStyle(p.kind);
		if (style.alphaBlended)
		{
			continue;
		}
		const float t = std::clamp(p.age / std::max(p.life, 0.01f), 0.f, 1.f);
		float intensity = p.intensity * particleFade(style, t) * (style.ambientScaled ? f.ambient : 1.f);
		if (style.keyLit && intensity > 0.002f)
		{
			intensity *= 0.2f + 1.05f * keyVisibility(occluders, p.pos, toLight);
			if (beam)
			{
				const glm::vec3 q = p.pos - glm::vec3(lighting.beam);
				const float radial = glm::length(q - beamAxis * glm::dot(q, beamAxis)) / lighting.beam.w;
				const float t2 = std::clamp((radial - 0.35f) / 0.65f, 0.f, 1.f);
				intensity *= 1.f + 1.4f * (1.f - t2 * t2 * (3.f - 2.f * t2));
			}
		}
		if (style.twinkle && t > 0.35f)
		{
			// (a firework's sparks twinkle out)
			const float h = std::sin(static_cast<float>(f.time) * 37.f + p.phase * 11.f);
			intensity *= (h > 0.2f) ? 1.f : 0.25f;
		}
		if (intensity <= 0.002f)
		{
			continue;
		}
		glm::vec3 colour = p.colour;
		if (style.cools)
		{
			// Welding sparks cool: white-yellow, orange, dark red
			colour = glm::mix(colour, glm::vec3(0.75f, 0.16f, 0.04f), std::min(1.f, t * 1.4f));
		}
		// Sparks stretch along their velocity
		glm::vec3 axisA = right * p.size;
		glm::vec3 axisB = up * p.size;
		if (style.stretch && glm::length(p.vel) > 1.f)
		{
			const glm::vec3 dir = glm::normalize(p.vel);
			axisB = dir * p.size * (1.f + glm::length(p.vel) * 0.035f);
			glm::vec3 side = glm::cross(dir, glm::normalize(f.camera.position - p.pos));
			axisA = (glm::length(side) > 1e-3f) ? glm::normalize(side) * p.size * 0.6f : axisA;
		}
		const glm::vec3 corners[4] = {p.pos - axisA - axisB, p.pos + axisA - axisB, p.pos + axisA + axisB, p.pos - axisA + axisB};
		pushQuad(vertices, corners, colour, intensity);
	}
	if (!vertices.empty())
	{
		drawVertices<gfx_api::MenuParticlePSO>(f, streamBuffer(res.particleBuffers, "menuscene::particles"), vertices, outputLinear, false);
	}
}

struct Batch
{
	size_t first = 0;
	size_t count = 0;
	ParticleStyle::Shape shape = ParticleStyle::Shape::Dot;
	bool alphaBlended = false;
	bool sky = false; ///< no depth test (drawn before anything that should cover it)
};

/// Uploads `vertices` once and draws each batch (its own shape and blending)
void drawBatches(const StudioFrame& f, gfx_api::buffer* buffer, const std::vector<gfx_api::MenuParticleVertex>& vertices, const std::vector<Batch>& batches, bool outputLinear)
{
	buffer->upload(vertices.size() * sizeof(gfx_api::MenuParticleVertex), vertices.data());
	for (const Batch& batch : batches)
	{
		if (batch.count == 0)
		{
			continue;
		}
		gfx_api::constant_buffer_type<SHADER_MENU_PARTICLE> constants {};
		constants.viewProj = f.camera.viewProj;
		constants.params = glm::vec4(outputLinear ? 1.f : 0.f, batch.alphaBlended ? 1.f : 0.f, static_cast<float>(batch.shape), 0.f);
		auto draw = [&](auto& pso) {
			pso.bind();
			pso.bind_constants(constants);
			pso.bind_vertex_buffers(buffer);
			pso.draw(batch.count, batch.first);
			pso.unbind_vertex_buffers(buffer);
		};
		if (batch.sky)
		{
			if (batch.alphaBlended)
			{
				draw(gfx_api::MenuSkyAlphaPSO::get());
			}
			else
			{
				draw(gfx_api::MenuSkyPSO::get());
			}
		}
		else if (batch.alphaBlended)
		{
			draw(gfx_api::MenuParticleAlphaPSO::get());
		}
		else
		{
			draw(gfx_api::MenuParticlePSO::get());
		}
	}
}

/// Confetti and petals: pieces of paper, tumbling (narrowing as they turn edge-on) and catching the key light
void drawPaper(const StudioFrame& f, bool outputLinear)
{
	Resources& res = resources();
	std::vector<const Particle*> paper;
	for (const Particle& p : f.particles)
	{
		if (particleStyle(p.kind).shape != ParticleStyle::Shape::Dot)
		{
			paper.push_back(&p);
		}
	}
	if (paper.empty())
	{
		return;
	}
	// Back to front, each shape in its own batch
	const glm::vec3 eye = f.camera.position;
	std::sort(paper.begin(), paper.end(), [&eye](const Particle* a, const Particle* b) {
		return glm::dot(a->pos - eye, a->pos - eye) > glm::dot(b->pos - eye, b->pos - eye);
	});
	const glm::mat4 invView = glm::inverse(f.camera.view);
	const glm::vec3 right = glm::vec3(invView[0]);
	const glm::vec3 up = glm::vec3(invView[1]);
	const float keyLevel = std::max(f.rig.keyColor.r, std::max(f.rig.keyColor.g, f.rig.keyColor.b));
	auto& vertices = res.vertices;
	vertices.clear();
	std::vector<Batch> batches;
	for (ParticleStyle::Shape shape : {ParticleStyle::Shape::Paper, ParticleStyle::Shape::Oval})
	{
		Batch batch;
		batch.first = vertices.size();
		batch.shape = shape;
		batch.alphaBlended = true;
		for (const Particle* p : paper)
		{
			const ParticleStyle& style = particleStyle(p->kind);
			if (style.shape != shape)
			{
				continue;
			}
			const float t = std::clamp(p->age / std::max(p->life, 0.01f), 0.f, 1.f);
			const float opacity = p->intensity * particleFade(style, t) * (1.f - 0.5f * f.dim);
			if (opacity <= 0.003f)
			{
				continue;
			}
			// Tumbling: turned in the screen plane, and foreshortened as it flips
			const float turn = p->phase * 0.6f + p->size * 3.f;
			const float flip = std::cos(p->phase);
			const glm::vec3 along = right * std::cos(turn) + up * std::sin(turn);
			const glm::vec3 across = up * std::cos(turn) - right * std::sin(turn);
			const float aspect = (shape == ParticleStyle::Shape::Oval) ? 0.55f : 0.62f;
			const glm::vec3 a = along * p->size * std::max(0.12f, std::abs(flip));
			const glm::vec3 b = across * p->size * aspect;
			// Lit: dim when edge-on, a glint as it faces the light
			const float facing = std::abs(flip);
			const float light = 0.32f + 0.62f * facing * keyLevel + 0.5f * std::pow(facing, 12.f) * keyLevel;
			const glm::vec3 lit = p->colour * light + (pointLightAt(f.pointLight, p->pos) + pointLightAt(f.glowLight, p->pos)) * 0.35f;
			const glm::vec3 corners[4] = {p->pos - a - b, p->pos + a - b, p->pos + a + b, p->pos - a + b};
			pushQuad(vertices, corners, glm::min(lit, glm::vec3(1.f)), std::min(1.f, opacity));
		}
		batch.count = vertices.size() - batch.first;
		batches.push_back(batch);
	}
	if (!vertices.empty())
	{
		drawBatches(f, streamBuffer(res.paperBuffers, "menuscene::paper"), vertices, batches, outputLinear);
	}
}

/// A moon: its soft halo (additive), then its disc. Drawn right after the background, with no depth test: what
/// looks like sky is mostly the far floor fading into the dark, and everything else is drawn over it
void drawSkyDiscs(const StudioFrame& f, bool outputLinear)
{
	Resources& res = resources();
	if (f.skyDiscs.empty())
	{
		return;
	}
	const glm::mat4 invView = glm::inverse(f.camera.view);
	const glm::vec3 right = glm::vec3(invView[0]);
	const glm::vec3 up = glm::vec3(invView[1]);
	auto& vertices = res.vertices;
	vertices.clear();
	Batch halos;
	halos.shape = ParticleStyle::Shape::Dot;
	halos.sky = true;
	for (const SkyDisc& disc : f.skyDiscs)
	{
		const glm::vec3 a = right * disc.radius * 3.2f;
		const glm::vec3 b = up * disc.radius * 3.2f;
		const glm::vec3 corners[4] = {disc.pos - a - b, disc.pos + a - b, disc.pos + a + b, disc.pos - a + b};
		pushQuad(vertices, corners, disc.haloColour * (1.f - 0.6f * f.dim), 1.f);
	}
	halos.count = vertices.size();
	Batch discs;
	discs.first = vertices.size();
	discs.shape = ParticleStyle::Shape::Oval; // (a circle, with a crisp edge)
	discs.alphaBlended = true;
	discs.sky = true;
	for (const SkyDisc& disc : f.skyDiscs)
	{
		const glm::vec3 a = right * disc.radius;
		const glm::vec3 b = up * disc.radius;
		const glm::vec3 corners[4] = {disc.pos - a - b, disc.pos + a - b, disc.pos + a + b, disc.pos - a + b};
		pushQuad(vertices, corners, disc.colour * (1.f - 0.5f * f.dim), 1.f);
	}
	discs.count = vertices.size() - discs.first;
	drawBatches(f, streamBuffer(res.skyBuffers, "menuscene::sky"), vertices, {halos, discs}, outputLinear);
}

/// The game's repair flash: its quad (an animated texture), turned to face the camera
/// `mirrored`: their reflection in the floor (only those placed by a matrix - a VTOL's exhaust - fading with height)
void drawSprites(const StudioFrame& f, bool outputLinear, bool mirrored = false)
{
	Resources& res = resources();
	if (f.sprites.empty())
	{
		return;
	}
	const glm::mat4 mirror = glm::scale(glm::vec3(1.f, -1.f, 1.f));
	const float fadeHeight = std::max(1.f, f.radius * (f.quality.glossyFloor ? 1.5f : 0.9f));
	const glm::mat4 invView = glm::inverse(f.camera.view);
	const glm::vec3 right = glm::vec3(invView[0]);
	const glm::vec3 up = glm::vec3(invView[1]);
	struct Range
	{
		size_t page;
		size_t first;
		size_t count;
	};
	std::vector<Range> ranges;
	auto& vertices = res.vertices;
	vertices.clear();
	for (const SpriteDraw& sprite : f.sprites)
	{
		if (mirrored && sprite.billboard)
		{
			continue;
		}
		const iIMDShape* shape = sprite.shape;
		if (shape == nullptr || shape->polys.empty() || shape->points.empty() || shape->getTextures().texpage == iV_TEX_INVALID)
		{
			continue;
		}
		const size_t first = vertices.size();
		const float height = static_cast<float>(shape->max.y - shape->min.y);
		for (const iIMDPoly& poly : shape->polys)
		{
			const float animW = std::min(poly.texAnim.x, 1.f);
			const int framesPerLine = (animW > 0.f) ? std::max(1, static_cast<int>(1.f / animW)) : 1;
			const glm::vec2 frameOffset = (animW > 0.f)
				? glm::vec2(static_cast<float>(sprite.frame % framesPerLine) * poly.texAnim.x, static_cast<float>(sprite.frame / framesPerLine) * poly.texAnim.y)
				: glm::vec2(0.f);
			for (int i = 0; i < 3; ++i)
			{
				const Vector3f& point = shape->points[poly.pindex[i]];
				glm::vec3 world = sprite.billboard
					? sprite.pos + right * (point.x * sprite.scale) + up * ((point.y - height * 0.5f) * sprite.scale)
					: glm::vec3(sprite.matrix * glm::vec4(point.x, point.y, point.z, 1.f));
				float intensity = sprite.intensity;
				if (mirrored)
				{
					// (the further above the floor, the fainter its reflection, as the models' reflections fade)
					intensity *= std::exp(-std::max(world.y, 0.f) / fadeHeight);
					world = glm::vec3(mirror * glm::vec4(world, 1.f));
				}
				gfx_api::MenuParticleVertex v;
				v.pos[0] = world.x; v.pos[1] = world.y; v.pos[2] = world.z;
				v.uv[0] = poly.texCoord[i].x + frameOffset.x;
				v.uv[1] = poly.texCoord[i].y + frameOffset.y;
				v.colour[0] = intensity; v.colour[1] = intensity; v.colour[2] = intensity; v.colour[3] = 1.f;
				vertices.push_back(v);
			}
		}
		ranges.push_back({shape->getTextures().texpage, first, vertices.size() - first});
	}
	if (vertices.empty())
	{
		return;
	}
	// (a ring of its own for the reflection: one buffer is uploaded once per frame)
	gfx_api::buffer* buffer = mirrored ? streamBuffer(res.mirroredSpriteBuffers, "menuscene::mirroredSprites") : streamBuffer(res.spriteBuffers, "menuscene::sprites");
	buffer->upload(vertices.size() * sizeof(gfx_api::MenuParticleVertex), vertices.data());
	gfx_api::constant_buffer_type<SHADER_MENU_SPRITE> constants {};
	constants.viewProj = f.camera.viewProj;
	constants.params = glm::vec4(outputLinear ? 1.f : 0.f, 0.f, 0.f, 0.f);
	auto& pso = gfx_api::MenuSpritePSO::get();
	pso.bind();
	pso.bind_constants(constants);
	pso.bind_vertex_buffers(buffer);
	for (const Range& range : ranges)
	{
		pso.bind_textures(&pie_Texture(range.page));
		pso.draw(range.count, range.first);
	}
	pso.unbind_vertex_buffers(buffer);
}

glm::vec2 inverseTextureSize(gfx_api::abstract_texture* texture)
{
	const auto dims = gfx_api::context::get().getRenderTargetDimensions(texture)
		.value_or(std::pair<uint32_t, uint32_t>{1, 1});
	return glm::vec2(1.f / static_cast<float>(std::max<uint32_t>(dims.first, 1)),
		1.f / static_cast<float>(std::max<uint32_t>(dims.second, 1)));
}

} // anonymous namespace

StudioDrawResult studioDrawScene(const StudioFrame& f, const StudioSurfaces& surfaces, bool directToSwapchain)
{
	StudioDrawResult result;
	if (!f.camera.valid)
	{
		return result;
	}
	auto& ctx = gfx_api::context::get();
	// A linear (HDR) scene target wants linear output, the swapchain display values
	const bool outputLinear = !directToSwapchain && ctx.linearLightingEnabled();
	const bool shadowed = !directToSwapchain && f.quality.atlasSize > 0 && atlasLayout(surfaces, f.quality.domeCount).valid;
	const bool reflection = !directToSwapchain && f.quality.reflection;
	const gfx_api::MenuLightingConstants lighting = lightingConstants(f, surfaces, shadowed);

	// The glossy floor: the reflection was drawn in its own pass (studioDrawReflection), and the floor samples it
	const bool glossy = reflection && f.quality.glossyFloor && shadowed && surfaces.hasReflection();

	pie_Begin3DScene();
	// The floor and the room (with the floor's reflection)
	if (glossy)
	{
		drawBackground(f, surfaces, BackgroundMode::Glossy, shadowed, outputLinear, lighting);
	}
	else if (reflection)
	{
		// The floor reflection first, then the floor blended over it
		drawBackground(f, surfaces, BackgroundMode::Clear, false, outputLinear, lighting);
		drawParts(f, surfaces, PartsPass::Mirrored, shadowed, outputLinear, lighting);
		drawSprites(f, outputLinear, true);
		drawBackground(f, surfaces, BackgroundMode::OverMirror, shadowed, outputLinear, lighting);
	}
	else
	{
		drawBackground(f, surfaces, BackgroundMode::Opaque, shadowed, outputLinear, lighting);
	}
	// The objects: the units and the set, smoke, particles and sprites
	drawSkyDiscs(f, outputLinear);
	drawParts(f, surfaces, PartsPass::Opaque, shadowed, outputLinear, lighting);
	drawParts(f, surfaces, PartsPass::Translucent, shadowed, outputLinear, lighting);
	drawSmoke(f, outputLinear);
	drawPaper(f, outputLinear);
	drawParticles(f, outputLinear, lighting);
	drawSprites(f, outputLinear);

	// The pipelines exist now (Vulkan builds them against the pass that first uses them).
	// Only the floor pipeline that drew is asked, as asking another would build it.
	result.pipelinesBroken = (glossy ? gfx_api::MenuBackgroundGlossyPSO::get().isBroken()
			: shadowed ? gfx_api::MenuBackgroundShadowedPSO::get().isBroken() : gfx_api::MenuBackgroundPSO::get().isBroken())
		|| (shadowed ? gfx_api::MenuShowcaseShadowedOpaquePSO::get().isBroken() : gfx_api::MenuShowcaseOpaquePSO::get().isBroken());
	return result;
}

void studioDrawReflection(const StudioFrame& f, const StudioSurfaces& surfaces)
{
	if (!f.camera.valid)
	{
		return;
	}
	auto& ctx = gfx_api::context::get();
	const bool outputLinear = ctx.linearLightingEnabled();
	const bool shadowed = f.quality.atlasSize > 0 && atlasLayout(surfaces, f.quality.domeCount).valid;
	const gfx_api::MenuLightingConstants lighting = lightingConstants(f, surfaces, shadowed);
	pie_Begin3DScene();
	drawParts(f, surfaces, PartsPass::Mirrored, shadowed, outputLinear, lighting);
	drawSprites(f, outputLinear, true);
}

namespace
{

/// A quad over a whole tile at the far plane (the clear pipeline writes it whatever the depth there)
gfx_api::buffer* atlasClearQuad()
{
	Resources& res = resources();
	if (res.atlasClearQuad == nullptr)
	{
		const std::array<glm::vec3, 6> corners = {
			glm::vec3(-1.f, -1.f, 1.f), glm::vec3(1.f, -1.f, 1.f), glm::vec3(1.f, 1.f, 1.f),
			glm::vec3(-1.f, -1.f, 1.f), glm::vec3(1.f, 1.f, 1.f), glm::vec3(-1.f, 1.f, 1.f)};
		res.atlasClearQuad = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "menuscene::atlasClearQuad");
		res.atlasClearQuad->upload(sizeof(corners), corners.data());
	}
	return res.atlasClearQuad;
}

/// The casters' state: their models and matrices
uint64_t castersHash(const std::vector<const iIMDShape*>& shapes, const std::vector<glm::mat4>& matrices)
{
	uint64_t h = 1469598103934665603ull; // FNV-1a
	auto mix = [&h](const void* data, size_t size) {
		const unsigned char* bytes = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < size; ++i)
		{
			h = (h ^ bytes[i]) * 1099511628211ull;
		}
	};
	for (size_t i = 0; i < shapes.size(); ++i)
	{
		mix(&shapes[i], sizeof(shapes[i]));
		mix(&matrices[i], sizeof(matrices[i]));
	}
	return h;
}

/// How far any corner of any caster's box moved between two sets of matrices (world units, the same models)
float castersMotion(const std::vector<const iIMDShape*>& shapes, const std::vector<glm::mat4>& before, const std::vector<glm::mat4>& now)
{
	float motion = 0.f;
	for (size_t i = 0; i < shapes.size(); ++i)
	{
		const iIMDShape* shape = shapes[i];
		for (int c = 0; c < 8; ++c)
		{
			const glm::vec4 corner(
				static_cast<float>((c & 1) ? shape->max.x : shape->min.x),
				static_cast<float>((c & 2) ? shape->max.y : shape->min.y),
				static_cast<float>((c & 4) ? shape->max.z : shape->min.z), 1.f);
			motion = std::max(motion, glm::length(glm::vec3(now[i] * corner) - glm::vec3(before[i] * corner)));
		}
	}
	return motion;
}

// While the casters move, a stale sky-visibility map may fall this far behind them before it is redrawn, as a
// fraction of the sky view's half size. Enough maps are redrawn each frame to keep every one within it.
constexpr float kDomeLag = 0.025f;
// ... and at least an eighth of them (none is more than 8 frames old)
constexpr int kDomeRefreshFrames = 8;

} // anonymous namespace

namespace
{

/// A light view drawn into the atlas, with its tile (NDC scale and offset)
struct AtlasView
{
	glm::mat4 viewProj;
	glm::vec4 tile;
};

/// Clears the views' tiles of the target (or all of it), at the far plane
void clearAtlasTiles(const std::vector<AtlasView>& views, bool all)
{
	gfx_api::buffer* quad = atlasClearQuad();
	gfx_api::MenuShowcaseDepthClearPSO::get().bind();
	gfx_api::MenuShowcaseDepthClearPSO::get().bind_vertex_buffers(quad);
	auto clearTile = [](const glm::vec4& tile) {
		gfx_api::constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH> constants {};
		constants.modelViewProjectionMatrix = glm::mat4(1.f);
		constants.tile = tile;
		gfx_api::MenuShowcaseDepthClearPSO::get().bind_constants(constants);
		gfx_api::MenuShowcaseDepthClearPSO::get().draw(6, 0);
	};
	if (all)
	{
		clearTile(tileTransform(glm::vec2(0.f), glm::vec2(1.f)));
	}
	else
	{
		for (const AtlasView& view : views)
		{
			clearTile(view.tile);
		}
	}
	gfx_api::MenuShowcaseDepthClearPSO::get().unbind_vertex_buffers(quad);
}

/// Draws the shadow casters into each view's tile
template<typename PSO, SHADER_MODE Shader>
void drawAtlasViews(const StudioFrame& f, const std::vector<AtlasView>& views)
{
	PSO::get().bind();
	for (const PartDraw& draw : f.draws)
	{
		if (!draw.castsShadow)
		{
			continue;
		}
		for (const iIMDShape* level = draw.shape; level != nullptr; level = level->next.get())
		{
			if (level->buffers[VBO_VERTEX] == nullptr || level->buffers[VBO_INDEX] == nullptr || level->polys.empty())
			{
				continue;
			}
			PSO::get().bind_vertex_buffers(level->buffers[VBO_VERTEX]);
			gfx_api::context::get().bind_index_buffer(*level->buffers[VBO_INDEX], gfx_api::index_type::u16);
			for (const AtlasView& view : views)
			{
				gfx_api::constant_buffer_type<Shader> constants {};
				constants.modelViewProjectionMatrix = view.viewProj * draw.matrix;
				constants.tile = view.tile;
				PSO::get().bind_constants(constants);
				PSO::get().draw_elements(level->polys.size() * 3, 0);
			}
			PSO::get().unbind_vertex_buffers(level->buffers[VBO_VERTEX]);
			gfx_api::context::get().unbind_index_buffer(*level->buffers[VBO_INDEX]);
		}
	}
}

} // anonymous namespace

void studioDrawShadowAtlas(const StudioFrame& f, const StudioSurfaces& surfaces, ShadowAtlasPart part)
{
	const int domeCount = std::min<int>(f.quality.domeCount, gfx_api::MENU_DOME_MAX);
	const AtlasLayout layout = atlasLayout(surfaces, domeCount);
	if (!layout.valid)
	{
		return;
	}
	static bool logged = false;
	if (!logged)
	{
		logged = true;
		debug(LOG_3D, "Studio: drawing the shadow atlas (%.0f x %.0f: key light %.0f px, %d sky directions)", layout.W, layout.S, layout.S, domeCount);
	}

	ShadowAtlasState fallback;
	ShadowAtlasState& state = (surfaces.atlasState != nullptr) ? *surfaces.atlasState : fallback;
	// (the sky-visibility maps chosen with the key light's map, in their own target, loaded)
	if (part == ShadowAtlasPart::Dome)
	{
		std::vector<AtlasView> views;
		for (size_t i = 0; i < state.pendingTiles.size(); ++i)
		{
			views.push_back({state.pendingViews[i], state.pendingTileTransforms[i]});
		}
		const bool clearAll = state.pendingClearAll;
		state.pendingTiles.clear();
		state.pendingViews.clear();
		state.pendingTileTransforms.clear();
		state.pendingClearAll = false;
		if (views.empty())
		{
			return;
		}
		clearAtlasTiles(views, clearAll);
		drawAtlasViews<gfx_api::MenuShowcaseDepthPSO, SHADER_MENU_SHOWCASE_DEPTH>(f, views);
		return;
	}

	// The casters
	std::vector<const iIMDShape*> shapes;
	std::vector<glm::mat4> matrices;
	for (const PartDraw& draw : f.draws)
	{
		if (draw.castsShadow && draw.shape != nullptr)
		{
			shapes.push_back(draw.shape);
			matrices.push_back(draw.matrix);
		}
	}
	const uint64_t casters = castersHash(shapes, matrices);
	const glm::mat4 keyViewProj = shadowLightViewProj(f);
	const DomeFrame wanted = domeFrame(f);
	const float texel = 2.f * wanted.extent / std::max(1.f, layout.tileSize.x * layout.domeW);

	// What to draw: which sky-visibility tiles, and whether to clear all of them first (the key light's map is drawn
	// every frame, into its target cleared by the pass)
	const bool sameLayout = state.valid && state.atlas == surfaces.shadowAtlas && state.width == surfaces.shadowAtlasWidth
		&& state.height == surfaces.shadowAtlasHeight && state.graphEpoch == gfx_api::context::get().getRenderGraphEpoch()
		&& state.domeCount == domeCount;
	const bool sameCasters = sameLayout && state.lastShapes == shapes;
	const float motion = sameCasters ? castersMotion(shapes, state.lastMatrices, matrices) : 1e6f;
	state.motionTexels = motion / texel;
	const bool domeMoved = !sameLayout
		|| glm::length(wanted.center - state.domeCenter) > 0.25f * texel
		|| std::abs(wanted.extent - state.domeExtent) > 0.25f * texel;
	// How many stale maps to redraw: a map waits domeCount / budget frames, moving `motion` in each
	const int fewest = std::max(1, (domeCount + kDomeRefreshFrames - 1) / kDomeRefreshFrames);
	int budget = domeCount;
	if (motion > 0.f)
	{
		const float needed = std::ceil(static_cast<float>(domeCount) * motion / (kDomeLag * wanted.extent));
		budget = (needed < static_cast<float>(domeCount)) ? std::max(fewest, static_cast<int>(needed)) : domeCount;
	}
	const bool slow = motion == 0.f || budget < domeCount;

	// (once the casters stop, the sky views catch up with where they are: the atlas then holds exactly what drawing it
	// whole would)
	const bool stoppedAway = motion == 0.f && (wanted.center != state.domeCenter || wanted.extent != state.domeExtent);

	bool clearAll = false;
	std::vector<int> tiles;
	if (!sameLayout || domeMoved || !slow || stoppedAway)
	{
		// Everything, with the sky views where the casters are now
		clearAll = !sameLayout;
		state.refresh = ShadowAtlasState::Refresh::All;
		state.domeCenter = wanted.center;
		state.domeExtent = wanted.extent;
		for (int i = 0; i < domeCount; ++i)
		{
			tiles.push_back(i);
		}
	}
	else
	{
		// The stale tiles, oldest first (round robin), or all of them once nothing moves (they catch up at once)
		for (int k = 0; k < domeCount && static_cast<int>(tiles.size()) < budget; ++k)
		{
			const int i = (state.nextTile + k) % domeCount;
			if (state.tileCasters[static_cast<size_t>(i)] != casters)
			{
				tiles.push_back(i);
			}
		}
		if (!tiles.empty())
		{
			state.nextTile = (tiles.back() + 1) % domeCount;
		}
		state.refresh = tiles.empty() ? ShadowAtlasState::Refresh::None : ShadowAtlasState::Refresh::Some;
	}
	state.atlas = surfaces.shadowAtlas;
	state.width = surfaces.shadowAtlasWidth;
	state.height = surfaces.shadowAtlasHeight;
	state.graphEpoch = gfx_api::context::get().getRenderGraphEpoch();
	state.domeCount = domeCount;
	state.valid = true;
	state.lastShapes = shapes;
	state.lastMatrices = matrices;

	// The sky views, each with its tile, kept for their own pass
	DomeFrame dome = wanted;
	dome.center = state.domeCenter;
	dome.extent = state.domeExtent;
	dome.depthHalf = dome.extent * 1.6f;
	const auto dirs = domeDirections(domeCount);
	state.pendingTiles = tiles;
	state.pendingViews.clear();
	state.pendingTileTransforms.clear();
	for (int i : tiles)
	{
		const glm::vec2 origin = layout.domeOrigin + glm::vec2(static_cast<float>(i % kDomeColumns), static_cast<float>(i / kDomeColumns)) * layout.tileSize;
		state.pendingViews.push_back(domeViewProj(dome, dirs[static_cast<size_t>(i)]));
		state.pendingTileTransforms.push_back(tileTransform(origin, layout.tileSize));
		state.tileCasters[static_cast<size_t>(i)] = casters;
	}
	state.pendingClearAll = clearAll;
	state.viewsDrawn = 1 + static_cast<int>(tiles.size());

	// The key light's map, in its target cleared by the pass (the view fills it: no tile to keep it in)
	const std::vector<AtlasView> key = {{keyViewProj, tileTransform(glm::vec2(0.f), glm::vec2(layout.keyScale, 1.f))}};
	drawAtlasViews<gfx_api::MenuShowcaseDepthKeyPSO, SHADER_MENU_SHOWCASE_DEPTH_KEY>(f, key);
}

namespace
{

/// The depth of field's constants, but for the textures' (its tiles and reach passes share them).
/// `scene` is the scene color, or its depth, of the same size (read 0).
gfx_api::constant_buffer_type<SHADER_MENU_DOF> dofConstants(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx, gfx_api::abstract_texture* scene, bool halfPass)
{
	gfx_api::constant_buffer_type<SHADER_MENU_DOF> constants {};
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
	const glm::vec2 texel = inverseTextureSize(scene);
	const auto& sceneRead = passCtx.resolvedRead(0);
	const auto used = sceneRead.pipelineSurfaceId.has_value()
		? gfx_api::context::get().usedPipelineSurfaceExtent(*sceneRead.pipelineSurfaceId)
		: std::pair<uint32_t, uint32_t>{1080, 1080};
	// Blur sizes scale with the resolution (tuned at 1080 lines)
	const float scale = std::max(0.5f, static_cast<float>(std::max<uint32_t>(used.second, 1)) / 1080.f);
	// (the largest blur, for what is far behind (the Repair Bay, the room): little enough that a present there still reads)
	const float maxRadius = std::max(3.f, 7.5f * scale);
	constants.params = glm::vec4(texel.x, texel.y, maxRadius, static_cast<float>(std::max(8, f.quality.dofTaps)));
	float focus = glm::length(f.camera.position - f.camera.target);
	float range = f.radius * (0.95f + 0.5f * f.explode) * f.spread;
	if (f.focusPull > 0.f)
	{
		// (a focus pull: to a part, with a shallower field)
		focus = glm::mix(focus, glm::length(f.camera.position - f.focusPoint), f.focusPull);
		range = glm::mix(range, f.focusRange, f.focusPull);
	}
	constants.lens = glm::vec4(f.camera.nearPlane, f.camera.farPlane, focus, range);
	// (a hexagonal aperture, and the highlights weighted up so the bokeh shows,
	// but not in minimal motion's calmer look)
	const bool shapedBokeh = !f.minimalMotion;
	constants.lens2 = glm::vec4(26.f * scale, 0.6f, shapedBokeh ? 1.f : 0.f, shapedBokeh ? 3.f : 0.f);
	// (out of focus, the colors blur by slightly different amounts: magenta rims in front, green behind)
	// (after the half resolution pass: its blur is used wholly from 3 texels, the gather here below 1.5,
	// as the half resolution resolves a blur of 2 texels or so)
	constants.lens3 = glm::vec4(f.quality.lensEffects ? 0.45f : 0.f, halfPass ? 1.f : 2.f, 3.f, 1.5f);
	return constants;
}

void fillDofReach(const gfx_api::RenderPassContext& passCtx, size_t read, gfx_api::abstract_texture* texture, gfx_api::constant_buffer_type<SHADER_MENU_DOF>& constants)
{
	display3d_fillPassReadUvScaleClamp(passCtx, read, constants.reachUv);
	const glm::vec2 texel = inverseTextureSize(texture);
	constants.reach = glm::vec4(0.f, 0.f, 1.f / texel.x, 1.f / texel.y);
}

} // anonymous namespace

void studioDrawDof(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx)
{
	auto& ctx = gfx_api::context::get();
	const gfx_api::PassId pass = passCtx.passId();
	// The largest blur in each 8x8 block of the scene (from its depth), then within reach of each block (from the
	// first): the gathers go only as far as it
	// (how the scene's colors vary in each 2x2 pixels first, where the scene is smooth enough for fewer taps)
	if (pass == gfx_api::PassId::TitleSceneDofVariation || pass == gfx_api::PassId::TitleSceneDofTiles || pass == gfx_api::PassId::TitleSceneDofReach)
	{
		const bool tiles = pass == gfx_api::PassId::TitleSceneDofTiles;
		ASSERT_OR_RETURN(, passCtx.readCount() == (tiles ? 2u : 1u), "Studio depth of field: expected the scene color, its depth and how its colors vary, or its tiles");
		gfx_api::abstract_texture* read = passCtx.getRead(0);
		if (read == nullptr)
		{
			return;
		}
		if (pass == gfx_api::PassId::TitleSceneDofVariation)
		{
			gfx_api::constant_buffer_type<SHADER_MENU_DOF_VARIATION> constants;
			static_cast<gfx_api::constant_buffer_type<SHADER_MENU_DOF>&>(constants) = dofConstants(f, passCtx, read, false);
			display3d_drawFullscreenTriangle<gfx_api::MenuDofVariationPSO>(constants, read);
		}
		else if (tiles)
		{
			gfx_api::constant_buffer_type<SHADER_MENU_DOF_TILES> constants;
			auto& base = static_cast<gfx_api::constant_buffer_type<SHADER_MENU_DOF>&>(constants);
			base = dofConstants(f, passCtx, read, false);
			// (with how the colors vary: reachUv / reach.zw are of that map)
			gfx_api::abstract_texture* variation = passCtx.getRead(1);
			if (variation == nullptr)
			{
				return;
			}
			fillDofReach(passCtx, 1, variation, base);
			display3d_drawFullscreenTriangle<gfx_api::MenuDofTilesPSO>(constants, read, variation);
		}
		else
		{
			// (the scene depth's texel size, which the depth of field's gathers use)
			gfx_api::abstract_texture* depth = ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuSceneDepth);
			ASSERT_OR_RETURN(, depth != nullptr, "Studio depth of field: no scene depth");
			gfx_api::constant_buffer_type<SHADER_MENU_DOF_REACH> constants;
			auto& base = static_cast<gfx_api::constant_buffer_type<SHADER_MENU_DOF>&>(constants);
			base = dofConstants(f, passCtx, read, false);
			const glm::vec2 texel = inverseTextureSize(depth);
			const auto used = ctx.usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::MenuSceneDepth);
			const float scale = std::max(0.5f, static_cast<float>(std::max<uint32_t>(used.second, 1)) / 1080.f);
			base.params.x = texel.x;
			base.params.y = texel.y;
			base.params.z = std::max(3.f, 7.5f * scale);
			fillDofReach(passCtx, 0, read, base);
			display3d_drawFullscreenTriangle<gfx_api::MenuDofReachPSO>(constants, read);
		}
		return;
	}
	// The half resolution pass (the out-of-focus field), or the full resolution pass after it (reading its output
	// too). Each reads the largest blur within reach too.
	const bool halfPass = pass == gfx_api::PassId::TitleSceneDofHalf;
	ASSERT_OR_RETURN(, passCtx.readCount() == (halfPass ? 3u : 4u), "Studio depth of field: expected the scene color and depth, (the half resolution pass,) and the largest blur within reach");
	gfx_api::abstract_texture* color = passCtx.getRead(0);
	gfx_api::abstract_texture* depth = passCtx.getRead(1);
	gfx_api::abstract_texture* half = halfPass ? color : passCtx.getRead(2);
	const size_t reachRead = halfPass ? 2 : 3;
	gfx_api::abstract_texture* reach = passCtx.getRead(reachRead);
	if (color == nullptr || depth == nullptr || half == nullptr || reach == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_MENU_DOF> constants = dofConstants(f, passCtx, color, halfPass);
	if (!halfPass)
	{
		display3d_fillPassReadUvScaleClamp(passCtx, 2, constants.halfUv);
	}
	fillDofReach(passCtx, reachRead, reach, constants);
	display3d_drawFullscreenTriangle<gfx_api::MenuDofPSO>(constants, color, depth, half, reach);
}

namespace
{

/// The detail pass's constants, but for the textures' (the contact shading pass shares them).
/// `scene` is the scene color, or its depth, of the same size.
gfx_api::constant_buffer_type<SHADER_MENU_DETAIL> detailConstants(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx, gfx_api::abstract_texture* scene)
{
	gfx_api::constant_buffer_type<SHADER_MENU_DETAIL> constants {};
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
	const glm::vec2 texel = inverseTextureSize(scene);
	const auto& sceneRead = passCtx.resolvedRead(0);
	const auto used = sceneRead.pipelineSurfaceId.has_value()
		? gfx_api::context::get().usedPipelineSurfaceExtent(*sceneRead.pipelineSurfaceId)
		: std::pair<uint32_t, uint32_t>{1080, 1080};
	const float height = static_cast<float>(std::max<uint32_t>(used.second, 1));
	// (the focal length in pixels: a unit of view-space slope across the screen)
	const float focalPixels = 0.5f * height * f.camera.proj[1][1];
	constants.params = glm::vec4(texel.x, texel.y, focalPixels, std::max(0.5f, height / 1080.f));
	// Contact shading over a fraction of the unit's size: where parts meet, not across the whole unit
	const float radius = std::max(1.f, 0.25f * f.radius);
	constants.lens = glm::vec4(f.camera.nearPlane, f.camera.farPlane, radius, f.quality.contactShading ? 0.6f : 0.f);
	constants.proj = glm::vec4(f.camera.proj[0][0], f.camera.proj[1][1], f.camera.proj[2][0], f.camera.proj[2][1]);
	constants.detail = glm::vec4(f.quality.contactShading ? 0.35f : 0.f, 0.f, 0.f, 0.f);
	return constants;
}

} // anonymous namespace

void studioDrawDetail(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx)
{
	// (and the beam's haze at half resolution, to add, with the contact shading in its alpha, or the contact shading
	// at half resolution: told apart by their surfaces)
	ASSERT_OR_RETURN(, passCtx.readCount() == 3, "Studio detail: expected the scene color and depth, and the haze or the contact shading");
	gfx_api::abstract_texture* color = passCtx.getRead(0);
	gfx_api::abstract_texture* depth = passCtx.getRead(1);
	if (color == nullptr || depth == nullptr)
	{
		return;
	}
	auto& ctx = gfx_api::context::get();
	gfx_api::abstract_texture* haze = nullptr;
	gfx_api::abstract_texture* contact = nullptr;
	size_t hazeRead = 0;
	size_t contactRead = 0;
	for (size_t i = 2; i < passCtx.readCount(); ++i)
	{
		gfx_api::abstract_texture* read = passCtx.getRead(i);
		if (read != nullptr && read == ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuHazeColor))
		{
			haze = read;
			hazeRead = i;
		}
		else if (read != nullptr && read == ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuContactShade))
		{
			contact = read;
			contactRead = i;
		}
	}
	gfx_api::constant_buffer_type<SHADER_MENU_DETAIL> constants = detailConstants(f, passCtx, color);
	// (the contact shading at half resolution in the haze's alpha, from its pass: see studioDrawHaze)
	if (contact == nullptr && haze != nullptr)
	{
		contact = haze;
		contactRead = hazeRead;
		constants.detail.z = 1.f;
	}
	if (contact == nullptr)
	{
		return;
	}
	display3d_fillPassReadUvScaleClamp(passCtx, contactRead, constants.contactUv);
	if (haze != nullptr)
	{
		display3d_fillPassReadUvScaleClamp(passCtx, hazeRead, constants.hazeUv);
		// (as the background had it: added in display space, then vignetted, dimmed and fogged)
		const float fog = f.fog * 0.85f;
		constants.haze = glm::vec4(1.f, ctx.linearLightingEnabled() ? 1.f : 0.f, 0.45f, (1.f - f.dim) * (1.f - fog));
	}
	display3d_drawFullscreenTriangle<gfx_api::MenuDetailPSO>(constants, color, depth, haze ? haze : color, contact);
}

void studioDrawContact(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "Studio contact shading: expected the scene depth");
	gfx_api::abstract_texture* depth = passCtx.getRead(0);
	if (depth == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_MENU_CONTACT> constants;
	static_cast<gfx_api::constant_buffer_type<SHADER_MENU_DETAIL>&>(constants) = detailConstants(f, passCtx, depth);
	display3d_drawFullscreenTriangle<gfx_api::MenuContactPSO>(constants, depth);
}

void studioDrawHaze(const StudioFrame& f, const StudioSurfaces& surfaces, const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 3, "Studio haze: expected the scene depth and the shadow atlas's two targets");
	gfx_api::abstract_texture* depth = passCtx.getRead(0);
	gfx_api::abstract_texture* atlas = passCtx.getRead(1);
	gfx_api::abstract_texture* dome = passCtx.getRead(2);
	if (depth == nullptr || atlas == nullptr || dome == nullptr || !f.camera.valid)
	{
		return;
	}
	const bool shadowed = f.quality.atlasSize > 0 && atlasLayout(surfaces, f.quality.domeCount).valid;
	gfx_api::MenuLightingConstants lighting = lightingConstants(f, surfaces, shadowed);
	if (!shadowed)
	{
		// (no beam to march: none)
		lighting.volume.x = 0.f;
	}
	gfx_api::constant_buffer_type<SHADER_MENU_HAZE> constants;
	static_cast<gfx_api::MenuBackgroundConstants&>(constants) = backgroundConstants(f, surfaces, BackgroundMode::Opaque, shadowed, false, lighting);
	// (the scene depth's uv scale and clamp, and its texel)
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.reflectionUv[0]);
	const glm::vec2 texel = inverseTextureSize(depth);
	constants.reflectionParams.z = texel.x;
	constants.reflectionParams.w = texel.y;
	// (the contact shading at half resolution too, into alpha: with the contact pass's constants)
	const gfx_api::constant_buffer_type<SHADER_MENU_DETAIL> contact = detailConstants(f, passCtx, depth);
	constants.contactScaleClamp = contact.uvScaleClamp;
	constants.contactParams = contact.params;
	constants.contactLens = contact.lens;
	constants.contactProj = contact.proj;
	display3d_drawFullscreenTriangle<gfx_api::MenuHazePSO>(constants, atlas, depth, &hazeNoiseTexture(), dome);
}

void studioDrawFloorShadow(const StudioFrame& f, const StudioSurfaces& surfaces, const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 2, "Studio floor shadow: expected the shadow atlas's two targets");
	gfx_api::abstract_texture* atlas = passCtx.getRead(0);
	gfx_api::abstract_texture* dome = passCtx.getRead(1);
	if (atlas == nullptr || dome == nullptr || !f.camera.valid)
	{
		return;
	}
	// (without the atlas laid out: none - the shader writes 1 where the key light isn't shadowed)
	const bool shadowed = f.quality.atlasSize > 0 && atlasLayout(surfaces, f.quality.domeCount).valid;
	const gfx_api::MenuLightingConstants lighting = lightingConstants(f, surfaces, shadowed);
	gfx_api::constant_buffer_type<SHADER_MENU_FLOOR_SHADOW> constants;
	static_cast<gfx_api::MenuBackgroundConstants&>(constants) = backgroundConstants(f, surfaces, BackgroundMode::Opaque, shadowed, false, lighting);
	display3d_drawFullscreenTriangle<gfx_api::MenuFloorShadowPSO>(constants, atlas, dome);
}

void studioDrawAccum(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "Studio accumulation: expected the scene");
	gfx_api::abstract_texture* color = passCtx.getRead(0);
	if (color == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_MENU_ACCUM> constants {};
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
	constants.params = glm::vec4(std::clamp(f.accumWeight, 0.f, 1.f), 0.f, 0.f, 0.f);
	if (f.accumWeight >= 1.f)
	{
		// A copy (moving, or the first frame of a mean): not blended over what the target held
		display3d_drawFullscreenTriangle<gfx_api::MenuAccumCopyPSO>(constants, color);
	}
	else
	{
		display3d_drawFullscreenTriangle<gfx_api::MenuAccumPSO>(constants, color);
	}
}

namespace
{

/// The composite's constants (the lens effects pass shares them)
gfx_api::constant_buffer_type<SHADER_MENU_COMPOSITE> compositeConstants(const StudioFrame& f, bool glow)
{
	gfx_api::constant_buffer_type<SHADER_MENU_COMPOSITE> constants {};
	const StudioGrade& g = f.grade;
	constants.grade = glm::vec4(g.contrast, g.saturation, g.splitTone, g.exposure);
	// (the lateral chromatic aberration: towards the edges, and on and around bright light)
	constants.lens = glm::vec4(g.vignette, g.grain, f.quality.lensEffects ? 0.6f : 0.f, f.quality.lensEffects ? 0.0028f : 0.f);
	constants.tint = glm::vec4(g.tint, 1.f);
	// Anamorphic streaks on very bright points (High only, with the depth of field, not in minimal motion)
	const bool streaks = f.quality.dof && f.quality.lensEffects && !f.minimalMotion;
	constants.fx = glm::vec4(g.scanlines, g.glitch, streaks ? 0.22f : 0.f, 0.32f);
	// Halation around the brightest light (with the lens effects)
	constants.fx2 = glm::vec4(f.quality.lensEffects ? 0.35f : 0.f, 0.f, 0.f, 0.f);
	const auto drawable = gfx_api::context::get().getDrawableDimensions();
	const float aspect = static_cast<float>(std::max<uint32_t>(drawable.first, 1)) / static_cast<float>(std::max<uint32_t>(drawable.second, 1));
	constants.params = glm::vec4(static_cast<float>(f.time), aspect, glow ? 1.f : 0.f, f.fade);
	return constants;
}

} // anonymous namespace

void studioDrawComposite(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() >= 1, "Studio composite: expected the scene");
	gfx_api::abstract_texture* source = passCtx.getRead(0);
	if (source == nullptr)
	{
		return;
	}
	gfx_api::abstract_texture* glow = (passCtx.readCount() >= 2) ? passCtx.getRead(1) : nullptr;
	// (and the lens dirt and the streaks from their low resolution pass)
	gfx_api::abstract_texture* lensFx = (passCtx.readCount() >= 3) ? passCtx.getRead(2) : nullptr;

	gfx_api::constant_buffer_type<SHADER_MENU_COMPOSITE> constants = compositeConstants(f, glow != nullptr);
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
	if (glow != nullptr)
	{
		display3d_fillPassReadUvScaleClamp(passCtx, 1, constants.glowUvScaleClamp);
	}
	if (lensFx != nullptr)
	{
		display3d_fillPassReadUvScaleClamp(passCtx, 2, constants.lensFxUv);
	}
	display3d_drawFullscreenTriangle<gfx_api::MenuCompositePSO>(constants, source, glow ? glow : source, lensFx ? lensFx : source);
}

void studioDrawLensFx(const StudioFrame& f, const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "Studio lens effects: expected the glow level");
	gfx_api::abstract_texture* glow = passCtx.getRead(0);
	if (glow == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_MENU_LENS_FX> constants;
	static_cast<gfx_api::constant_buffer_type<SHADER_MENU_COMPOSITE>&>(constants) = compositeConstants(f, true);
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.glowUvScaleClamp);
	display3d_drawFullscreenTriangle<gfx_api::MenuLensFxPSO>(constants, glow);
}

void studioRenderShutdown()
{
	Resources& res = resources();
	delete res.white;
	res.white = nullptr;
	delete res.hazeNoise;
	res.hazeNoise = nullptr;
	delete res.zeroTangents;
	res.zeroTangents = nullptr;
	res.zeroTangentsSize = 0;
	delete res.atlasClearQuad;
	res.atlasClearQuad = nullptr;
	for (auto* ring : {&res.particleBuffers, &res.smokeBuffers, &res.spriteBuffers, &res.mirroredSpriteBuffers, &res.paperBuffers, &res.skyBuffers})
	{
		for (auto* buffer : *ring)
		{
			delete buffer;
		}
		ring->clear();
	}
	res.vertices.clear();
}

bool CameraFrame::project(const glm::vec3& world, glm::vec2& out) const
{
	const glm::vec4 clip = viewProj * glm::vec4(world, 1.f);
	if (clip.w <= 1e-4f)
	{
		return false;
	}
	const glm::vec3 ndc = glm::vec3(clip) / clip.w;
	out.x = (ndc.x * 0.5f + 0.5f) * uiWidth;
	out.y = (1.f - (ndc.y * 0.5f + 0.5f)) * uiHeight;
	return true;
}

} // namespace menuscene
