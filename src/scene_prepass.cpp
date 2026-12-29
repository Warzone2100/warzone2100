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
/** @file scene_prepass.cpp
 * Scene prepass for SSAO, SSR, deferred fog, and forward transparents:
 * depth + view-space normals when needed (ex: SSAO, SSR), depth alone otherwise.
 */

#include "scene_prepass.h"

#include "contact_shadows.h"
#include "display3d_render_graph.h"
#include "ssr.h"
#include "terrain.h"

#include "lib/ivis_opengl/piedraw.h"
#include "lib/ivis_opengl/scene_lighting_inputs.h"

void recordScenePrepass(const gfx_api::RenderPassContext& passCtx)
{
	if (!pie_IsInGame3DFrameContextReady())
	{
		return;
	}

	const auto& fc = pie_GetInGame3DFrameContext();
	const Vector3f cameraPos{fc.cameraPos.x, fc.cameraPos.y, fc.cameraPos.z};

	// The blueprint attaches the normals color target only when an enabled post-effect needs it (PrepassNeed::Normals, i.e. SSAO / SSR).
	// Follow the pass's actual attachments rather than re-deriving the config, so record and blueprint can never disagree:
	// with no color attachment bound, rasterize depth alone through the depth-only PSOs (empty fragment stage, no normals
	// bandwidth - many GPUs rasterize depth-only at increased rate).
	const bool writesNormals = passCtx.writeCount() > 0;

	if (writesNormals)
	{
		drawTerrainDepthNormalPrepass(fc.perspectiveViewMatrix, fc.viewMatrix);
		const bool writeSsrWaterNormals = gfx_api::context::get().storedSceneEffectSurfaces().ssr;
		const bool waterInView = drawWaterDepthNormalPrepass(fc.perspectiveMatrix, fc.viewMatrix, writeSsrWaterNormals);
		ssr::setReflectorsInView(waterInView);
	}
	else
	{
		drawTerrainDepthOnlyPrepass(fc.perspectiveViewMatrix, fc.viewMatrix);
		drawWaterDepthOnlyPrepass(fc.perspectiveMatrix, fc.viewMatrix);
	}
	pie_DrawAllMeshes(fc.currentGameFrame, fc.perspectiveMatrix, fc.viewMatrix,
		cameraPos, fc.shadowCascadesInfo,
		gfx_api::SceneLightingInputs::dummy(nullptr, contact_shadows::dummyLitTexture()),
		writesNormals ? MeshDepthPassMode::ScenePrepass : MeshDepthPassMode::ScenePrepassDepthOnly);
}
