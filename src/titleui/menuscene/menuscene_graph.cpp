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
/** @file menuscene_graph.cpp
 * Design Bay render-graph record functions (blur chain, composite) and the frosted-glass panel source.
 */

#include "menuscene_graph.h"
#include "menuscene_internal.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/render_graph/render_pass_id.h"

#include "../../display3d_render_internal.h"
#include "../../warzoneconfig.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <array>

namespace
{

// Which blur level frosted glass samples (more = softer)
constexpr gfx_api::PipelineSurfaceId kFrostedLevel = gfx_api::PipelineSurfaceId::MenuBlur16;

gfx_api::buffer* frostedQuad = nullptr;

glm::vec2 inverseTextureSize(gfx_api::abstract_texture* texture)
{
	const auto dims = gfx_api::context::get().getRenderTargetDimensions(texture)
		.value_or(std::pair<uint32_t, uint32_t>{1, 1});
	return glm::vec2(1.f / static_cast<float>(std::max<uint32_t>(dims.first, 1)),
		1.f / static_cast<float>(std::max<uint32_t>(dims.second, 1)));
}

bool surfaceUvScaleClamp(gfx_api::PipelineSurfaceId id, glm::vec4& uvScaleClamp, gfx_api::abstract_texture*& texture)
{
	auto& ctx = gfx_api::context::get();
	texture = ctx.getPipelineSurface(id);
	if (texture == nullptr)
	{
		return false;
	}
	const auto used = ctx.usedPipelineSurfaceExtent(id);
	const auto dims = ctx.getRenderTargetDimensions(texture).value_or(used);
	const float texW = static_cast<float>(std::max<uint32_t>(dims.first, 1));
	const float texH = static_cast<float>(std::max<uint32_t>(dims.second, 1));
	if (used.first == 0 || used.second == 0)
	{
		return false;
	}
	uvScaleClamp = glm::vec4(used.first / texW, used.second / texH, (used.first - 0.5f) / texW, (used.second - 0.5f) / texH);
	return true;
}

} // anonymous namespace

void menuScene_RecordBlur(const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "TitleSceneBlur: expected one read");
	gfx_api::abstract_texture* source = passCtx.getRead(0);
	if (source == nullptr)
	{
		return;
	}
	// (the frosted glass's chain: the scene straight to its 1/8 level first)
	if (passCtx.passId() == gfx_api::PassId::TitleSceneBlur8)
	{
		gfx_api::constant_buffer_type<SHADER_MENU_BLUR8> constants {};
		display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
		const glm::vec2 texel = inverseTextureSize(source);
		constants.params = glm::vec4(texel.x, texel.y, 0.f, 0.f);
		display3d_drawFullscreenTriangle<gfx_api::MenuBlur8PSO>(constants, source);
		return;
	}
	// The bloom downsample, without a threshold, is a good wide blur (13 taps per step)
	gfx_api::constant_buffer_type<SHADER_BLOOM_DOWNSAMPLE> constants {};
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
	glm::vec2 texel = inverseTextureSize(source);
	// (the reflection, from half resolution to a quarter: a little wider, for the narrower blur the floor takes as
	// halfway to it)
	if (passCtx.passId() == gfx_api::PassId::TitleSceneReflectionBlur)
	{
		texel *= 1.1f;
	}
	constants.params = glm::vec4(texel.x, texel.y, 0.f, 0.f);
	display3d_drawFullscreenTriangle<gfx_api::BloomDownsamplePSO>(constants, source);
}

void menuScene_RecordDof(const gfx_api::RenderPassContext& passCtx)
{
	using namespace menuscene;
	const Scene& s = scene();
	if (!menuScene_DrawsThisFrame())
	{
		// The scene skipped this frame (its depth was cleared): keep the last output
		return;
	}
	studioDrawDof(s.frame, passCtx);
}

void menuScene_RecordDetail(const gfx_api::RenderPassContext& passCtx)
{
	using namespace menuscene;
	const Scene& s = scene();
	if (!menuScene_DrawsThisFrame())
	{
		// The scene skipped this frame (its depth was cleared): keep the last output
		return;
	}
	studioDrawDetail(s.frame, passCtx);
}

void menuScene_RecordContact(const gfx_api::RenderPassContext& passCtx)
{
	using namespace menuscene;
	const Scene& s = scene();
	if (!menuScene_DrawsThisFrame())
	{
		// The scene skipped this frame (its depth was cleared): keep the last output
		return;
	}
	studioDrawContact(s.frame, passCtx);
}

void menuScene_RecordAccum(const gfx_api::RenderPassContext& passCtx)
{
	using namespace menuscene;
	Scene& s = scene();
	if (!menuScene_DrawsThisFrame() || s.accum.held)
	{
		// The scene skipped this frame, or the accumulated image is held: keep it
		return;
	}
	if (s.accum.index >= 0)
	{
		if (s.accum.recorded == s.accum.serial)
		{
			// (the same frame again: blending it in again would weigh it twice)
			return;
		}
		s.accum.recorded = s.accum.serial;
	}
	studioDrawAccum(s.frame, passCtx);
}

void menuScene_RecordSmaaEdges(const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "TitleSceneSmaaEdges: expected the scene");
	display3d_drawSmaaEdges(passCtx.getRead(0));
}

void menuScene_RecordSmaaWeights(const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "TitleSceneSmaaWeights: expected the edges");
	display3d_drawSmaaWeights(passCtx.getRead(0));
}

void menuScene_RecordSmaaBlend(const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 2, "TitleSceneSmaaBlend: expected the scene and the weights");
	display3d_drawSmaaBlend(passCtx.getRead(0), passCtx.getRead(1));
}

void menuScene_RecordComposite(const gfx_api::RenderPassContext& passCtx)
{
	menuscene::studioDrawComposite(menuscene::scene().frame, passCtx);
}

void menuScene_RecordLensFx(const gfx_api::RenderPassContext& passCtx)
{
	menuscene::studioDrawLensFx(menuscene::scene().frame, passCtx);
}

void menuScene_ShutdownGraphResources()
{
	delete frostedQuad;
	frostedQuad = nullptr;
}

bool menuBackdrop_GetBlur(MenuBackdropBlur& out)
{
	if (!menuScene_UsesOffscreenPasses() || !gfx_api::context::get().storedSceneEffectSurfaces().menuBlur)
	{
		return false;
	}
	gfx_api::abstract_texture* texture = nullptr;
	glm::vec4 uvScaleClamp;
	if (!surfaceUvScaleClamp(kFrostedLevel, uvScaleClamp, texture))
	{
		return false;
	}
	const auto drawable = gfx_api::context::get().getDrawableDimensions();
	out.texture = texture;
	out.uvScaleClamp = uvScaleClamp;
	out.drawableSize = glm::vec2(std::max<uint32_t>(drawable.first, 1), std::max<uint32_t>(drawable.second, 1));
	return true;
}

static bool drawFrosted(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount, const UiBoxStyle* shape);

bool menuBackdrop_DrawFrostedRect(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount)
{
	return drawFrosted(x0, y0, x1, y1, tint, tintAmount, nullptr);
}

bool menuBackdrop_DrawFrostedShape(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount, const UiBoxStyle& shape)
{
	return drawFrosted(x0, y0, x1, y1, tint, tintAmount, &shape);
}

static bool drawFrosted(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount, const UiBoxStyle* shape)
{
	MenuBackdropBlur blur;
	if (!menuBackdrop_GetBlur(blur) || x1 <= x0 || y1 <= y0)
	{
		return false;
	}
	if (frostedQuad == nullptr)
	{
		const gfx_api::gfxFloat corners[] = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f};
		frostedQuad = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "menuscene::frostedQuad");
		frostedQuad->upload(sizeof(corners), corners);
	}
	gfx_api::constant_buffer_type<SHADER_MENU_FROSTED> constants {};
	constants.transformationMatrix = defaultProjectionMatrix() * glm::translate(glm::vec3(x0, y0, 0.f)) * glm::scale(glm::vec3(x1 - x0, y1 - y0, 1.f));
	constants.uvScaleClamp = blur.uvScaleClamp;
	constants.drawable = glm::vec4(1.f / blur.drawableSize.x, 1.f / blur.drawableSize.y, 1.f, 0.f);
	constants.tint = glm::vec4(tint.byte.r / 255.f, tint.byte.g / 255.f, tint.byte.b / 255.f, tintAmount);
	constants.rect = glm::vec4(x0, y0, x1, y1);
	if (shape != nullptr)
	{
		glm::vec4 corners = shape->corners;
		if (shape->shape == UiBoxShape::HexEnds)
		{
			const float left = std::max(corners.x, corners.z);
			const float right = std::max(corners.y, corners.w);
			corners = glm::vec4(left, right, left, right);
		}
		const float soften = (shape->shape == UiBoxShape::Rounded) ? 0.f : std::max(shape->soften, 0.f);
		constants.shape = glm::vec4(static_cast<float>(static_cast<uint8_t>(shape->shape)), soften, 0.f, 1.f);
		constants.corners = corners;
	}
	gfx_api::MenuFrostedPSO::get().bind();
	gfx_api::MenuFrostedPSO::get().bind_constants(constants);
	gfx_api::MenuFrostedPSO::get().bind_textures(blur.texture);
	gfx_api::MenuFrostedPSO::get().bind_vertex_buffers(frostedQuad);
	gfx_api::MenuFrostedPSO::get().draw(4, 0);
	gfx_api::MenuFrostedPSO::get().unbind_vertex_buffers(frostedQuad);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------
// What each pass may bind, for building the pipelines ahead (each variant its draws can come to: a translucent part,
// the first particles, the accumulation's blend - for the quality in use)

namespace
{

using PrewarmList = std::vector<gfx_api::PipelinePrewarmFn>;
using menuscene::QualitySettings;
using menuscene::qualitySettings;

/// The units and the set, smoke, particles, sprites and sky discs (drawParts' opaque and translucent passes and the rest)
void objectPipelines(PrewarmList& out, bool shadowed)
{
	if (shadowed)
	{
		out.push_back(&gfx_api::MenuShowcaseShadowedOpaquePSO::prewarm);
		out.push_back(&gfx_api::MenuShowcaseShadowedAlphaPSO::prewarm);
	}
	else
	{
		out.push_back(&gfx_api::MenuShowcaseOpaquePSO::prewarm);
		out.push_back(&gfx_api::MenuShowcaseAlphaPSO::prewarm);
	}
	out.push_back(&gfx_api::MenuSkyPSO::prewarm);
	out.push_back(&gfx_api::MenuSkyAlphaPSO::prewarm);
	out.push_back(&gfx_api::MenuParticlePSO::prewarm);
	out.push_back(&gfx_api::MenuParticleAlphaPSO::prewarm);
	out.push_back(&gfx_api::MenuSpritePSO::prewarm);
}

/// The reflection's draws: the parts mirrored, the sprites
void mirroredPipelines(PrewarmList& out, bool shadowed)
{
	out.push_back(shadowed ? &gfx_api::MenuShowcaseShadowedMirroredPSO::prewarm : &gfx_api::MenuShowcaseMirroredPSO::prewarm);
	out.push_back(&gfx_api::MenuSpritePSO::prewarm);
}

/// The floor and the room (drawBackground), with what the floor's reflection draws when it isn't a pass of its own
/// (`reflectionPass`: it is)
void floorPipelines(PrewarmList& out, const QualitySettings& q, bool offscreen, bool reflectionPass)
{
	const bool shadowed = offscreen && q.atlasSize > 0;
	const bool reflection = offscreen && q.reflection;
	if (reflection && q.glossyFloor && shadowed && reflectionPass)
	{
		out.push_back(&gfx_api::MenuBackgroundGlossyPSO::prewarm);
		return;
	}
	if (reflection)
	{
		out.push_back(&gfx_api::MenuBackgroundPSO::prewarm);
		mirroredPipelines(out, shadowed);
		out.push_back(shadowed ? &gfx_api::MenuBackgroundShadowedAlphaPSO::prewarm : &gfx_api::MenuBackgroundAlphaPSO::prewarm);
	}
	out.push_back(shadowed ? &gfx_api::MenuBackgroundShadowedPSO::prewarm : &gfx_api::MenuBackgroundPSO::prewarm);
}

} // anonymous namespace

void menuScene_RegisterPassPipelines(gfx_api::PassPipelineTable& table)
{
	using gfx_api::PassId;
	using menuscene::qualitySettings;
	table.set(PassId::TitleSceneShadow, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuShowcaseDepthKeyPSO::prewarm); });
	table.set(PassId::TitleSceneShadowDome, [](const gfx_api::PassPipelineContext&, PrewarmList& out) {
		out.push_back(&gfx_api::MenuShowcaseDepthClearPSO::prewarm);
		out.push_back(&gfx_api::MenuShowcaseDepthPSO::prewarm);
	});
	table.set(PassId::TitleSceneFloorShadow, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuFloorShadowPSO::prewarm); });
	table.set(PassId::TitleSceneReflection, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { mirroredPipelines(out, qualitySettings().atlasSize > 0); });
	for (PassId id : {PassId::TitleSceneReflectionBlur, PassId::TitleSceneBlur16})
	{
		table.set(id, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::BloomDownsamplePSO::prewarm); });
	}
	table.set(PassId::TitleSceneBlur8, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuBlur8PSO::prewarm); });
	table.set(PassId::TitleScene, [](const gfx_api::PassPipelineContext& ctx, PrewarmList& out) {
		const QualitySettings& q = qualitySettings();
		floorPipelines(out, q, true, ctx.graphContains(PassId::TitleSceneReflection));
		objectPipelines(out, q.atlasSize > 0);
	});
	// (the Design Bay drawn straight into the backdrop pass: no shadows, no reflection)
	table.set(PassId::Backdrop, [](const gfx_api::PassPipelineContext&, PrewarmList& out) {
		if (war_getMenuSceneForceDirect())
		{
			floorPipelines(out, qualitySettings(), false, false);
			objectPipelines(out, false);
		}
	});
	table.set(PassId::TitleSceneContact, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuContactPSO::prewarm); });
	table.set(PassId::TitleSceneHaze, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuHazePSO::prewarm); });
	table.set(PassId::TitleSceneDetail, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuDetailPSO::prewarm); });
	table.set(PassId::TitleSceneDofVariation, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuDofVariationPSO::prewarm); });
	table.set(PassId::TitleSceneDofTiles, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuDofTilesPSO::prewarm); });
	table.set(PassId::TitleSceneDofReach, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuDofReachPSO::prewarm); });
	table.set(PassId::TitleSceneDofHalf, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuDofPSO::prewarm); });
	table.set(PassId::TitleSceneDof, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuDofPSO::prewarm); });
	table.set(PassId::TitleSceneAccum, [](const gfx_api::PassPipelineContext&, PrewarmList& out) {
		out.push_back(&gfx_api::MenuAccumCopyPSO::prewarm);
		out.push_back(&gfx_api::MenuAccumPSO::prewarm);
	});
	table.set(PassId::TitleSceneSmaaEdges, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::SmaaEdgesPSO::prewarm); });
	table.set(PassId::TitleSceneSmaaWeights, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::SmaaWeightsPSO::prewarm); });
	table.set(PassId::TitleSceneSmaaBlend, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::SmaaBlendPSO::prewarm); });
	table.set(PassId::TitleSceneLensFx, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuLensFxPSO::prewarm); });
	for (PassId id : {PassId::TitleSceneComposite, PassId::TitleSceneHandoff})
	{
		table.set(id, [](const gfx_api::PassPipelineContext&, PrewarmList& out) { out.push_back(&gfx_api::MenuCompositePSO::prewarm); });
	}
	// The title UI over the scene: the frosted glass behind its panels, and what the widgets draw with
	table.set(PassId::TitleUI, [](const gfx_api::PassPipelineContext&, PrewarmList& out) {
		out.push_back(&gfx_api::MenuFrostedPSO::prewarm);
		out.push_back(&gfx_api::DrawImagePSO::prewarm);
		out.push_back(&gfx_api::DrawImageAnisotropicPSO::prewarm);
		out.push_back(&gfx_api::DrawImageTextPSO::prewarm);
		out.push_back(&gfx_api::BoxFillPSO::prewarm);
		out.push_back(&gfx_api::UniTransBoxPSO::prewarm);
		out.push_back(&gfx_api::UIBoxPSO::prewarm);
		out.push_back(&gfx_api::ShadowBox2DPSO::prewarm);
		out.push_back(&gfx_api::LinePSO::prewarm);
	});
}
