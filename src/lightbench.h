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
 *  Point light benchmark, compiled in by -DWZ_PERF_COUNTERS=ON and enabled at runtime by --lightbench=<file>.
 *
 *  Draws a fixed set of lights from a fixed view, writes one CSV row for each light count, and quits.
 *  It reveals the map, so it only runs in a single player game.
 */
#pragma once

#include "lib/framework/wzglobal.h" // required for config.h
#include "lib/framework/vector.h"

#include <glm/mat4x4.hpp>

struct LightingData;
class ILightingManager;
struct LightingSceneInfo;

#if defined(WZ_PERF_COUNTERS)

namespace lightbench
{
extern bool g_enabled;

bool open(const char *path);

void beginFrame();                                          ///< before the camera is read
void replaceLights(LightingData &lightData);                ///< right before the light manager runs
/// right after the light manager runs
void recordLists(const ILightingManager &lightManager, const glm::mat4 &viewProjection, const LightingSceneInfo &scene);
}

#else // !defined(WZ_PERF_COUNTERS)

namespace lightbench
{
constexpr bool g_enabled = false;

bool open(const char *path);  ///< logs an error and fails
inline void beginFrame() {}
inline void replaceLights(LightingData &) {}
inline void recordLists(const ILightingManager &, const glm::mat4 &, const LightingSceneInfo &) {}
}

#endif // defined(WZ_PERF_COUNTERS)
