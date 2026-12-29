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
/** @file ssr.h
 * Screen-space reflections (SSR) game-side module (water-only v1).
 */

#pragma once

#include "lib/ivis_opengl/gfx_api.h"
#include "warzoneconfig.h"

namespace ssr
{

/// Discrete quality preset: on/off, march/blur cost, and target-size divisors.
/// Analog look (ray length, thickness, intensity) stays in Tuning inside ssr.cpp.
struct SsrSettings
{
	bool enabled = false;
	uint32_t generateDivisor = 1; // 1 = full res; 2 = half; 4 = quarter
	uint32_t blurDivisor = 1;     // >= generateDivisor (never upsample before blur)
	int stepCount = 16;
	int blurTapPairs = 4;         // 2 -> 5-tap, 4 -> 9-tap
};

SsrSettings settingsFor(SSR_MODE mode);
/// settingsFor(war_getSsrMode()), then disabled unless Normal Mapping terrain has water.
SsrSettings activeSettings();
/// Whether the scene prepass drew any water this frame. If not, the SSR passes draw nothing,
/// and their output must not be sampled. They stay in the render graph, so panning across a shore doesn't rebuild it.
void setReflectorsInView(bool inView);
bool reflectorsInView();
float composeIntensity();
float composeF0();

void init();
void shutdown();

void recordGenerate(const gfx_api::RenderPassContext& passCtx);
void recordDownsample(const gfx_api::RenderPassContext& passCtx);
void recordBlurH(const gfx_api::RenderPassContext& passCtx);
void recordBlurV(const gfx_api::RenderPassContext& passCtx);

} // namespace ssr
