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
/** @file scene_compose.cpp
 * Fullscreen pass that applies SSAO, SSR and distance fog to the opaque scene.
 */

#include "scene_compose.h"

#include "display3d_render_graph.h"
#include "display3d_render_internal.h"
#include "ssao.h"
#include "ssr.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/piestate.h"

#include <glm/gtc/matrix_inverse.hpp>

namespace scene_compose
{

void recordApply(const gfx_api::RenderPassContext& passCtx)
{
	using gfx_api::PipelineSurfaceId;

	if (passCtx.readCount() == 0 || !pie_IsInGame3DFrameContextReady())
	{
		return;
	}

	gfx_api::constant_buffer_type<SHADER_SCENE_COMPOSE> constants {};

	// Read 0 is the scene color. The others depend on which effects are on.
	gfx_api::abstract_texture* scene = passCtx.getRead(0);
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.sceneUvScaleClamp);
	gfx_api::abstract_texture* depth = nullptr;
	gfx_api::abstract_texture* normals = nullptr;
	gfx_api::abstract_texture* ao = nullptr;
	gfx_api::abstract_texture* reflections = nullptr;
	for (size_t i = 1; i < passCtx.readCount(); ++i)
	{
		const auto surface = passCtx.resolvedRead(i).pipelineSurfaceId;
		ASSERT_OR_RETURN(, surface.has_value(), "SceneCompose: read %zu is not a pipeline surface", i);
		switch (*surface)
		{
		case PipelineSurfaceId::ScenePrepassDepth:
			depth = passCtx.getRead(i);
			display3d_fillPassReadUvScaleClamp(passCtx, i, constants.depthUvScaleClamp);
			break;
		case PipelineSurfaceId::ScenePrepassNormals:
			normals = passCtx.getRead(i);
			display3d_fillPassReadUvScaleClamp(passCtx, i, constants.normalsUvScaleClamp);
			break;
		case PipelineSurfaceId::SSAORaw:
		case PipelineSurfaceId::SSAOBlurred:
			ao = passCtx.getRead(i);
			display3d_fillPassReadUvScaleClamp(passCtx, i, constants.ssaoUvScaleClamp);
			break;
		case PipelineSurfaceId::SsrRaw:
		case PipelineSurfaceId::SsrBlurred:
			reflections = passCtx.getRead(i);
			display3d_fillPassReadUvScaleClamp(passCtx, i, constants.ssrUvScaleClamp);
			break;
		default:
			ASSERT(false, "SceneCompose: unexpected read %zu", i);
			break;
		}
	}
	if (scene == nullptr)
	{
		return;
	}

	const auto& fc = pie_GetInGame3DFrameContext();
	constants.invProjectionMatrix = glm::inverse(fc.perspectiveMatrix);
	constants.linearLighting = gfx_api::context::get().linearLightingEnabled() ? 1.f : 0.f;
	constants.sceneMsaa = gfx_api::context::get().isSceneMSAAEnabled() ? 1.f : 0.f;
	if (ao != nullptr && normals != nullptr)
	{
		constants.ssaoIntensity = ssao::intensity();
	}
	if (ssr::reflectorsInView() && reflections != nullptr && normals != nullptr && depth != nullptr)
	{
		constants.ssrIntensity = ssr::composeIntensity();
		constants.ssrF0 = ssr::composeF0();
	}
	if (gfx_api::context::get().storedSceneEffectSurfaces().fog && depth != nullptr)
	{
		const RENDER_STATE renderState = getCurrentRenderState();
		constants.fogEnabled = 1.f;
		constants.fogColor = pie_SceneColourToVec4(pie_GetFogColour());
		constants.fogBegin = renderState.fogBegin;
		constants.fogEnd = renderState.fogEnd;
	}

	display3d_drawFullscreenTriangle<gfx_api::SceneComposePSO>(constants, scene, depth, normals, ao, reflections);
}

} // namespace scene_compose
