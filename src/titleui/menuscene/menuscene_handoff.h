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
/** @file menuscene_handoff.h
 * The Design Bay's last frame kept for the loading screen that follows the title, so the scene stays on screen as a
 * game loads.
 */

#pragma once

#include "lib/ivis_opengl/render_graph/render_pass.h"

#include <cstdint>

/// Keep this frame's image (the scene, without the title UI) for the loading screen, which then opens on the next
/// frame. False when there is nothing to keep (the classic backdrop, the direct path): open it at once.
bool menuScene_BeginHandoff();
/// Whether the loading screen should wait a frame to open: the frame that was to keep the image wasn't drawn (ex. the
/// window was resizing). Gives up after a few frames, and drops the handoff (the classic backdrop then).
bool menuScene_HandoffWaiting();
/// Drop the kept image (the loading screen closed)
void menuScene_EndHandoff();
/// The kept image's size, for the surface catalog (0 = none)
uint32_t menuScene_HandoffWidth();
uint32_t menuScene_HandoffHeight();
/// This frame's title graph keeps its image (TitleSceneHandoff)
bool menuScene_HandoffCapturing();
/// The loading screen shows the kept image: it was taken and its surface still holds it
bool menuScene_HandoffShowing();

/// TitleSceneHandoff: the composite, into the kept image
void menuScene_RecordHandoff(const gfx_api::RenderPassContext& passCtx);
/// The loading screen's backdrop: the kept image, stretched to the window
void menuScene_DrawHandoff(const gfx_api::RenderPassContext& passCtx);
