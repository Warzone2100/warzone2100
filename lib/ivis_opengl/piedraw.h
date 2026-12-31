/*
	This file is part of Warzone 2100.
	Copyright (C) 2023  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h"
#include <glm/mat4x4.hpp>
#include "pietypes.h"
#include "shadows.h"
#include "gfx_api.h"
#include "scene_lighting_inputs.h"
#include <functional>

namespace gfx_api
{
	struct abstract_texture; // forward-declare
	struct texture; // forward-declare
}

/// How pie_DrawAllMeshes interprets the opaque bucket / depth-only PSO selection.
enum class MeshDepthPassMode
{
	None,                  ///< Normal lit scene draw
	ShadowMap,             ///< Shadow-casting shapes only, shadow depth PSO
	ScenePrepass,          ///< All opaque shapes, depth+normal prepass PSO
	ScenePrepassDepthOnly, ///< All opaque shapes, depth-only prepass PSO (no normals attachment bound)
};

/// Which lit mesh buckets a normal scene pass draws.
enum class MeshDrawParts : uint8_t
{
	Opaque      = 1u << 0, ///< and what lies on the ground (pie_GROUND)
	Translucent = 1u << 1,
	Additive    = 1u << 2,
	All         = (1u << 0) | (1u << 1) | (1u << 2),
};

constexpr MeshDrawParts operator|(MeshDrawParts a, MeshDrawParts b)
{
	return static_cast<MeshDrawParts>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}

/// Fog ownership for a mesh draw phase.
/// Opaque meshes are fogged later from prepass depth; transparent meshes must
/// fog each fragment before blending because that depth is not in the prepass.
enum class MeshFogMode : uint8_t
{
	Disabled,
	ForwardDistance,
};

/// What a draw added to the opaque meshes gets from the mesh pass it runs in
struct MeshPassContext
{
	MeshDepthPassMode depthPassMode;
	const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms;
	const gfx_api::SceneLightingInputs& lighting;
	gfx_api::texture* lightmapTexture;
};

/// Draws added to the opaque meshes, one in each slot
enum class ExtraMeshDraw : uint8_t
{
	Chips,
	DestructionPieces,
	Count
};

/// Registers a draw that runs right after the opaque meshes, in the scene pass and both prepass modes, and in the shadow
/// maps too if it casts shadows. Only with instanced rendering. Pass an empty function to remove it.
void pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw slot, std::function<void (const MeshPassContext&)> draw, bool castsShadows = false);

/// Whether meshes are drawn instanced, which the extra opaque mesh draws need
bool pie_InstancedMeshRendering();

void pie_StartMeshes();
void pie_UpdateLightmap(gfx_api::texture* lightmapTexture, const glm::mat4& modelUVLightmapMatrix);
void pie_FinalizeMeshes(uint64_t currentGameFrame);
/// The pipelines pie_DrawAllMeshes may bind for these arguments, with the current options (to build them ahead: see
/// render_graph/pipeline_prewarm.h): every variant a part could need - a translucent or additive one, a no-depth-write
/// one, lit or unlit - not only those on screen now
void pie_DeclareMeshPipelines(MeshDepthPassMode depthPassMode, MeshDrawParts drawFilter, std::vector<void (*)()>& out);
/// The pipelines pie_Draw3DButton binds (a model in the interface: a design or production button)
void pie_DeclareButtonPipelines(std::vector<void (*)()>& out);
/// What pie_DeclareMeshPipelines goes by besides its arguments (instancing, shadows, the stencil shadows' fallback):
/// when it changes, so may the pipelines
uint32_t pie_MeshPipelineVariant();
void pie_DrawAllMeshes(uint64_t currentGameFrame, const glm::mat4 &projectionMatrix, const glm::mat4 &viewMatrix, const Vector3f &cameraPos, const ShadowCascadesInfo& shadowMVPMatrix, const gfx_api::SceneLightingInputs& lighting, MeshDepthPassMode depthPassMode = MeshDepthPassMode::None, MeshDrawParts drawFilter = MeshDrawParts::All, MeshFogMode fogMode = MeshFogMode::Disabled);
