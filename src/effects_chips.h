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
/** @file effects_chips.h
 * Debris chips: small pieces of ground, rock or metal thrown out by hits (the Impact Debris graphics option)
 * and by destroyed objects (Remastered Destruction Effects), which tumble, bounce in shrinking hops, settle flat and sink away.
 *
 * The CPU solves each chip's first landing once, at spawn, and writes one record.
 * After that the vertex shader evaluates the chip's whole life in closed form,
 * and it is drawn with the opaque meshes, lit like them.
 */

#ifndef __INCLUDED_SRC_EFFECTS_CHIPS_H__
#define __INCLUDED_SRC_EFFECTS_CHIPS_H__

#include "lib/framework/vector.h"

#include <vector>

struct WEAPON_STATS;
struct ImpactContext;
enum class MeshDepthPassMode;

/// True when Impact Debris is on or Destruction Effects is Remastered, the game is drawn,
/// and creating the chips' GPU resources hasn't failed
bool chipsActive();

/// The pipelines the chips may bind in this mesh pass, with the current options (to build them ahead: see
/// render_graph/pipeline_prewarm.h): they go by chipsActive()
void chipsDeclarePipelines(MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out);

/// Throws chips from an impact at `position` (x, height, map y)
void chipsSpawnImpact(const WEAPON_STATS& stats, const Vector3i& position, const ImpactContext& impact, unsigned effectTime);

/// Throws chips out of a destroyed droid, structure or feature at `position` (x, height, map y),
/// along `object.direction` and harder with `object.weight` when it has a direction
void chipsSpawnDestruction(const ImpactContext& object, const Vector3i& position, unsigned effectTime);

/// Throws a little rubble where a piece thrown by the Remastered destruction effects breaks or crumbles away,
/// at `position` (drawn coordinates: x, height, -map y), more for a bigger piece (`size` across).
/// `object` is the destroyed droid or structure the piece came from, with the piece's shade.
void chipsSpawnCrumble(const ImpactContext& object, const glm::vec3& position, float size, unsigned effectTime);

/// Where a chip of rubble starts (drawn coordinates: x, height, -map y)
struct RubbleSource
{
	glm::vec3 position;
	glm::vec3 normal;   ///< Out of the surface it breaks from
	glm::vec3 velocity; ///< What it is carried along with, before its profile's speed around the normal
};

/// Throws a chip from each of `sources`, where a destroyed structure's surface is not thrown as pieces. None glow hot.
/// `object` is as for chipsSpawnCrumble().
void chipsSpawnRubble(const ImpactContext& object, const std::vector<RubbleSource>& sources, unsigned effectTime);

/// The ground's height at a drawn position (x, height, -map y), far below everything off the map
float drawnGroundHeight(float x, float z);
/// The ground's gradient at a drawn position, along x and z. At the edge of the map it is that of the ground on it.
glm::vec2 drawnGroundSlope(float x, float z);

/// Re-reads the chip sections of the particle data folder
void chipsReloadData();

/// Once per frame: uploads this frame's spawns and expires old chips
void chipsBeginFrame();

/// Clears every chip and re-reads the particle data folder (level load, mission swaps, save load)
void chipsReset();

/// Releases GPU resources (program shutdown)
void chipsShutdown();

#endif // __INCLUDED_SRC_EFFECTS_CHIPS_H__
