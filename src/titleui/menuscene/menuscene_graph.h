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
/** @file menuscene_graph.h
 * Design Bay render-graph record functions (see frame_render_init.cpp).
 */

#pragma once

#include "lib/framework/geometry.h"
#include "lib/ivis_opengl/render_graph/render_pass.h"
#include "lib/ivis_opengl/render_graph/pipeline_prewarm.h"

/// One step of the frosted-glass blur chain
void menuScene_RecordBlur(const gfx_api::RenderPassContext& passCtx);
/// Depth of field (reads the scene color and depth)
void menuScene_RecordDof(const gfx_api::RenderPassContext& passCtx);
void menuScene_RecordDetail(const gfx_api::RenderPassContext& passCtx);
/// The contact shading at half resolution (reads the scene's depth, the detail pass upsamples it)
void menuScene_RecordContact(const gfx_api::RenderPassContext& passCtx);
/// The key light beam's haze at half resolution (reads the scene's depth and the shadow atlas, the detail pass adds it)
void menuScene_RecordHaze(const gfx_api::RenderPassContext& passCtx);
/// The floor's shadows at half resolution (reads the shadow atlas, the background samples them)
void menuScene_RecordFloorShadow(const gfx_api::RenderPassContext& passCtx);
void menuScene_RecordAccum(const gfx_api::RenderPassContext& passCtx);
/// The floor reflection (the glossy floor's source)
void menuScene_RecordReflection(const gfx_api::RenderPassContext& passCtx);
/// Anti-aliasing (SMAA, with the game's SMAA passes' shaders and parameters)
void menuScene_RecordSmaaEdges(const gfx_api::RenderPassContext& passCtx);
void menuScene_RecordSmaaWeights(const gfx_api::RenderPassContext& passCtx);
void menuScene_RecordSmaaBlend(const gfx_api::RenderPassContext& passCtx);
/// The (tonemapped) scene into the swapchain: grade, vignette, grain, lens dirt (from the blur chain).
void menuScene_RecordComposite(const gfx_api::RenderPassContext& passCtx);
/// The lens dirt and the anamorphic streaks at a quarter of the resolution
/// (reads the glow level, the composite samples them)
void menuScene_RecordLensFx(const gfx_api::RenderPassContext& passCtx);
void menuScene_ShutdownGraphResources();
/// The pipelines each of the title scene's passes may bind (for building them ahead: menuScene_Prepare)
void menuScene_RegisterPassPipelines(gfx_api::PassPipelineTable& table);
