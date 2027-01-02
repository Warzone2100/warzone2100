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
/** @file effects_destruction.h
 * The Remastered destruction effects (the Destruction Effects graphics option): destroyed objects break apart along
 * the hit that killed them, in place of Classic's generic bouncing debris.
 *
 * A thrown piece is one or more of the object's own models moving as one, or a fragment cut from a structure's model.
 * The CPU evaluates its motion each frame with the debris chips' closed form (chip_motion.h).
 * Where meshes are drawn instanced, a destroyed structure's pieces are drawn together from one mesh, in one draw call
 * each pass, their poses reaching the vertex shader in a small texture. Anything else is drawn with the other meshes.
 * A piece that lands hard breaks into smaller ones, and each crumbles into debris chips after lying a few seconds.
 */

#pragma once

#include "lib/framework/vector.h"
#include <glm/fwd.hpp>
#include <functional>
#include <vector>

struct DROID;
struct STRUCTURE;
struct ImpactContext;
enum class MeshDepthPassMode;

/// True when Destruction Effects is Remastered and the game is drawn
bool destructionRemastered();

/// Throws a destroyed droid's turrets and propulsion from where they are drawn, if that is near the screen.
/// `kill`, when given, says which way and how hard the killing hit throws them.
void destructionThrowDroid(const DROID *psDroid, const ImpactContext *kill, unsigned effectTime);

/// Breaks a destroyed structure into solid fragments cut from its model (see destruction_models.h), and throws its turrets,
/// if it is near the screen.
/// A large one instead collapses into the ground, throwing fragments only from its top and edges.
/// `kill`, when given, says which way and how hard the killing hit throws them.
void destructionThrowStructure(const STRUCTURE *psStructure, const ImpactContext *kill, unsigned effectTime);

/// Breaks the thrown pieces that land hard, crumbles away those that have lain long enough,
/// and throws up dust around collapsing structures. Before the chips' frame begins, since it throws chips.
void destructionUpdate();

/// Calls `visit` with where each piece in the air was `seconds` ago, where it is now (drawn coordinates) and its largest side
void destructionVisitFlying(float seconds, const std::function<void(const glm::vec3& from, const glm::vec3& to, float size)>& visit);

/// Queues the thrown pieces and collapsing structures with the other meshes, or writes the poses of the pieces drawn
/// together, and forgets collapses that are done
void destructionDrawPieces(const glm::mat4& viewMatrix);

/// The pipelines a mesh pass draws destroyed structures' pieces with, for the current options
void destructionDeclarePipelines(MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out);

/// Whether destroyed structures' pieces are drawn together (needs instanced mesh rendering), which the pipelines go by
bool destructionPiecesBatched();

/// Starts cutting the models to throw when Remastered was just chosen during a match (see destruction_models.h)
void destructionStyleChanged();

/// Frees the GPU resources the pieces are drawn with (the game is shutting down)
void destructionShutdown();

/// Forgets every thrown piece and collapsing structure (destruction_models.h keeps the cut models until the match ends)
void destructionReset();
