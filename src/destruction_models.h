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
/** @file destruction_models.h
 * The models the Remastered destruction effects throw, cut from the game's own: a structure's fragments,
 * each side of a propulsion model, and the smaller pieces anything thrown breaks into.
 *
 * They are cut on worker threads while a match loads, or once Remastered is chosen during one, for the factions in play,
 * and kept until it ends.
 * The first time a structure's pieces are thrown they are made into one mesh for the GPU (see PieceBatch), or, where
 * meshes are not drawn instanced, each into a display model. Their meshes are freed then.
 */

#pragma once

#include "lib/framework/vector.h"
#include <glm/vec4.hpp>
#include "fragment_mesh.h"

#include <memory>
#include <vector>

struct iIMDShape;
namespace gfx_api { struct buffer; }

/// Structures with at least this many tiles collapse into the ground, throwing fragments only from the top and edges
constexpr int DESTRUCTION_COLLAPSE_TILES = 4;

/// Where a cut piece sits in its model's coordinates, kept after its mesh is freed
struct CutPlace
{
	glm::vec3 lo = glm::vec3(0.f);  ///< Its bounds
	glm::vec3 hi = glm::vec3(0.f);
	uint16_t batchPiece = 0;        ///< Its number in its structure's PieceBatch, if it has one
	glm::vec3 centre() const { return 0.5f * (lo + hi); }
};

/// A solid piece cut from a model: a closed slab of its surface, in the model's coordinates
struct CutMesh
{
	FragmentMesh mesh;
	CutPlace place;
};

/// The 2 to 4 pieces a thrown model breaks into on a hard landing, or none
struct Shards
{
	const iIMDShape *source = nullptr; ///< The model whose polygons the meshes' triangles came from
	std::vector<CutMesh> meshes;       ///< Freed once they are made into models or a PieceBatch
	std::vector<CutPlace> places;      ///< Where each is
	std::vector<std::unique_ptr<iIMDShape>> models;
	bool made = false;
};

/// A point on a patch of a structure's surface, in the model's coordinates, for rubble where the patch is not thrown
struct RubblePoint
{
	glm::vec3 position;
	glm::vec3 normal; ///< Out of the model
};

/// A fragment a destroyed structure throws, with what it breaks into
struct CutFragment
{
	const iIMDShape *level = nullptr;  ///< The model level it was cut from
	CutPlace place;
	FragmentMesh mesh;                 ///< Freed once it is made into a model or a PieceBatch
	std::unique_ptr<iIMDShape> model;
	Shards shards;
	std::vector<RubblePoint> rubble;   ///< Used where the fragment is not thrown
};

/// Every piece cut from a structure model, fragments and what they break into, in one mesh for the GPU.
/// Each vertex is around its piece's middle, and carries its piece's number in its texture coordinates' third value.
/// Normals point out of the pieces. Corners that match are welded into one vertex.
/// The pieces' indices are in the order of their numbers, the fragments first, so any range of pieces can be drawn alone.
struct PieceBatch
{
	std::unique_ptr<gfx_api::buffer> positions;
	std::unique_ptr<gfx_api::buffer> normals;
	std::unique_ptr<gfx_api::buffer> texcoords;
	/// With `tangentSpace`, each vertex's tangent and handedness, as for a model with file normals. Otherwise the normal
	/// of the surface whose texture it shows (see FragmentTriangle::shown), for an object-space normal map.
	std::unique_ptr<gfx_api::buffer> tangents;
	std::unique_ptr<gfx_api::buffer> indices;  ///< 32 bits each
	std::vector<uint32_t> pieceIndices;        ///< Where each piece's indices start, and at the end, how many there are
	uint16_t pieceCount = 0;
	uint16_t fragmentPieces = 0;               ///< Pieces numbered below this are fragments
	bool tangentSpace = false;                 ///< Cut from a model with file normals, whose normal map is in tangent space
	const iIMDShape *textures = nullptr;       ///< The model level whose textures it is drawn with
	PieceBatch();
	~PieceBatch();
};

/// A structure's pieces in one mesh, before it goes to the GPU as a PieceBatch
struct BatchMesh
{
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<glm::vec4> texcoords;
	std::vector<glm::vec4> tangents;
	std::vector<uint32_t> indices;
	std::vector<uint32_t> pieceIndices;
	uint16_t pieceCount = 0;
	uint16_t fragmentPieces = 0;
	bool tangentSpace = false;
};

/// The fragments a structure drawn with one model throws when destroyed
struct StructureCut
{
	std::vector<CutFragment> fragments;
	std::vector<RubblePoint> rubble;   ///< Spread over the surface it never throws. None for a collapsing structure, drawn whole.
	std::unique_ptr<BatchMesh> mesh;   ///< Made when it is cut, where pieces are drawn together, and freed once uploaded
	std::unique_ptr<PieceBatch> batch;
	bool batchTried = false;
};

/// One side of a propulsion model, thrown on its own
struct PropulsionSide
{
	std::vector<uint32_t> polys; ///< Of the propulsion model
	bool open = false;           ///< Split through a piece of mesh, so drawn from both sides
	std::unique_ptr<iIMDShape> model;
	Shards shards;
};

/// A propulsion model's sides, or none for a model of one side
struct PropulsionCut
{
	std::vector<PropulsionSide> sides;
};

/// Starts cutting, on worker threads, every model the Remastered destruction effects may throw in this match:
/// the structures of the factions in play, and every droid turret, mount and propulsion. Nothing for Classic or headless.
void destructionModelsBeginPreparing();

/// Waits for the cutting to finish and keeps what it cut
void destructionModelsFinishPreparing();
/// Whether cutting them has been started since they were last released
bool destructionModelsPrepared();
/// Keeps what was cut once the workers have finished it all, without waiting. For cutting started during a match.
void destructionModelsCollect();

/// Frees every cut model and its GPU buffers. Nothing thrown may still use them.
void destructionModelsRelease();

/// The fragments a destroyed structure drawn with `model` throws. Cut now if it was not on the workers.
StructureCut& destructionStructureCut(const iIMDShape *model, bool collapses);

/// A propulsion model's sides. Cut now if it was not on the workers.
PropulsionCut& destructionPropulsionCut(const iIMDShape *model);

/// What a whole thrown model breaks into. Cut now if it was not on the workers.
Shards& destructionShards(const iIMDShape *model);

/// All of a structure's pieces in one mesh on the GPU, uploaded the first time. Null if they can't share one, as levels with
/// different textures can't. The cut's meshes are freed once it is made.
const PieceBatch *destructionStructureBatch(StructureCut& cut);

/// A fragment's display model, made the first time
const iIMDShape *destructionFragmentModel(CutFragment& fragment);

/// A propulsion side's display model, made the first time
const iIMDShape *destructionSideModel(PropulsionSide& side, const iIMDShape& propulsion);

/// The display models of what something breaks into, made the first time
const std::vector<std::unique_ptr<iIMDShape>>& destructionShardModels(Shards& shards);
