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
/** @file menuscene_handoff.cpp
 * The Design Bay's last frame kept for the loading screen that follows the title.
 *
 * On the frame a game is chosen, the title graph runs the composite a second time, into MenuHandoff: a persistent
 * surface at that frame's size, which the Design Bay's shutdown leaves alone. The loading screen opens on the next
 * frame and draws it as its backdrop (a read of what an earlier frame wrote), until the loading screen closes.
 */

#include "menuscene_handoff.h"

#include "menuscene.h"
#include "menuscene_graph.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_pipelines.h"

#include "../../display3d_render_internal.h"
#include "../../scene_effect_surfaces.h"

namespace
{

/// How many frames the loading screen waits for one that keeps the image
constexpr uint32_t kMaxWaitFrames = 10;

enum class HandoffState
{
	None,
	/// The surface is allocated, for this frame's title graph to fill
	Capturing,
	/// The title graph filled it
	Taken,
};

struct Handoff
{
	HandoffState state = HandoffState::None;
	uint32_t width = 0;
	uint32_t height = 0;
	/// The surface's allocation the image went into
	uint64_t generation = 0;
	/// Frames the loading screen waited for the image
	uint32_t framesWaited = 0;
};

Handoff handoff;

gfx_api::abstract_texture* handoffSurface()
{
	return gfx_api::context::get().getPipelineSurface(gfx_api::PipelineSurfaceId::MenuHandoff);
}

} // anonymous namespace

bool menuScene_BeginHandoff()
{
	menuScene_EndHandoff();
	// (only the title scene's passes have a composite to keep)
	if (!menuScene_UsesOffscreenPasses())
	{
		return false;
	}
	const auto drawable = gfx_api::context::get().getDrawableDimensions();
	if (drawable.first == 0 || drawable.second == 0)
	{
		return false;
	}
	handoff.state = HandoffState::Capturing;
	handoff.width = drawable.first;
	handoff.height = drawable.second;
	applySceneEffectSurfaces();
	if (handoffSurface() == nullptr)
	{
		menuScene_EndHandoff();
		return false;
	}
	return true;
}

bool menuScene_HandoffWaiting()
{
	if (handoff.state != HandoffState::Capturing)
	{
		return false;
	}
	if (handoffSurface() != nullptr && ++handoff.framesWaited <= kMaxWaitFrames)
	{
		return true;
	}
	menuScene_EndHandoff();
	return false;
}

void menuScene_EndHandoff()
{
	if (handoff.state == HandoffState::None)
	{
		return;
	}
	handoff = Handoff();
	applySceneEffectSurfaces();
}

uint32_t menuScene_HandoffWidth()
{
	return handoff.width;
}

uint32_t menuScene_HandoffHeight()
{
	return handoff.height;
}

bool menuScene_HandoffCapturing()
{
	return handoff.state == HandoffState::Capturing && handoffSurface() != nullptr;
}

bool menuScene_HandoffShowing()
{
	return handoff.state == HandoffState::Taken && handoffSurface() != nullptr
		&& gfx_api::context::get().pipelineSurfaceGeneration(gfx_api::PipelineSurfaceId::MenuHandoff) == handoff.generation;
}

void menuScene_RecordHandoff(const gfx_api::RenderPassContext& passCtx)
{
	menuScene_RecordComposite(passCtx);
	handoff.state = HandoffState::Taken;
	handoff.generation = gfx_api::context::get().pipelineSurfaceGeneration(gfx_api::PipelineSurfaceId::MenuHandoff);
}

void menuScene_DrawHandoff(const gfx_api::RenderPassContext& passCtx)
{
	ASSERT_OR_RETURN(, passCtx.readCount() == 1, "LoadingBackdrop: expected the kept image");
	gfx_api::abstract_texture* image = passCtx.getRead(0);
	// (the Design Bay's shutdown released the screen triangle: the game's 3D view makes it again, and keeps it)
	if (image == nullptr || display3d_ensureScreenTriangleVBO() == nullptr)
	{
		return;
	}
	gfx_api::constant_buffer_type<SHADER_BILINEAR_RESAMPLE> constants {};
	display3d_fillPassReadUvScaleClamp(passCtx, 0, constants.uvScaleClamp);
	display3d_drawFullscreenTriangle<gfx_api::BilinearResamplePSO>(constants, image);
}
