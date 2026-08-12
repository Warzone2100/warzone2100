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

bool menuBackdrop_DrawFrostedRect(float x0, float y0, float x1, float y1, PIELIGHT tint, float tintAmount)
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
	gfx_api::MenuFrostedPSO::get().bind();
	gfx_api::MenuFrostedPSO::get().bind_constants(constants);
	gfx_api::MenuFrostedPSO::get().bind_textures(blur.texture);
	gfx_api::MenuFrostedPSO::get().bind_vertex_buffers(frostedQuad);
	gfx_api::MenuFrostedPSO::get().draw(4, 0);
	gfx_api::MenuFrostedPSO::get().unbind_vertex_buffers(frostedQuad);
	return true;
}
