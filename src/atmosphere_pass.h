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
 *  - Puffs (plumes, dust, explosion smoke) accumulate in four depth slices in any order, and are shaded once per pixel.
 *  - Trails are ribbons, drawn from back to front.
 *  - Haze comes from a small top-down texture.
 *
 *  The result is blended over the scene before the range rings and the interface.
 */

#pragma once

#include "lib/framework/vector.h"

#include <glm/glm.hpp>

struct InGame3DFrameContext;

namespace gfx_api
{
class RenderPassContext;
}

namespace atmosphere_pass
{

/// Whether smoke is drawn here instead of as sprites
bool active();

/// A puff of smoke in the current frame
struct Puff
{
	glm::vec3 position = glm::vec3(0.f);    ///< x, height, y in map coordinates
	float radius = 0.f;                     ///< in world units
	float thickness = 0.f;                  ///< optical depth through its center
	glm::vec3 albedo = glm::vec3(1.f);      ///< as displayed (sRGB)
	float seed = 0.f;                       ///< 0 to 1, the same in every frame
};
void addPuff(const Puff& puff);

/// Call after adding all puffs and before recording the passes
void prepareFrame(const InGame3DFrameContext& frame);

void recordSmokeSlices(const gfx_api::RenderPassContext& passCtx);
void recordSmokeTint(const gfx_api::RenderPassContext& passCtx);
void recordHazeLight(const gfx_api::RenderPassContext& passCtx);
void recordShade(const gfx_api::RenderPassContext& passCtx);
void recordApply(const gfx_api::RenderPassContext& passCtx);

/// Frees the buffers and textures
void shutdown();

} // namespace atmosphere_pass
