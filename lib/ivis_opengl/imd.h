// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
#ifndef _imd_
#define _imd_

#include "lib/framework/wzstring.h"
#include "lib/framework/loading_task_fwd.h"
#include "lib/framework/vector.h"
#include <glm/vec4.hpp>
#include <functional>
#include <memory>
#include <vector>

class ResourceLoadingController;

struct iIMDPoly;
struct iIMDShape;
struct iIMDBaseShape;
struct iIMDShapeTextures;

#define PIE_NAME				"PIE"  // Pumpkin image export data file
#define PIE_VER				2
#define PIE_FLOAT_VER		3
#define PIE_VER_4			4

#define PIE_MIN_VER			PIE_VER
#define PIE_MAX_VER			4

//*************************************************************************

// PIE model flags
// premultiplied implies additive
#define iV_IMD_NO_ADDITIVE     0x00000001
#define iV_IMD_ADDITIVE        0x00000002
#define iV_IMD_PREMULTIPLIED   0x00000004
// pitch to camera implies roll to camera
#define iV_IMD_ROLL_TO_CAMERA  0x00000010
#define iV_IMD_PITCH_TO_CAMERA 0x00000020
#define iV_IMD_NOSTRETCH       0x00001000
#define iV_IMD_TCMASK          0x00010000

// polygon flags	b0..b7: col, b24..b31: anim index

#define iV_IMD_TEX 0x00000200		// this is both a polygon and pie flag
#define iV_IMD_TEXANIM 0x00004000 // iV_IMD_TEX must be set also

//*************************************************************************

void modelShutdown();
/// Bumped by every modelShutdown(): any model pointer obtained under an older generation is gone
size_t modelCacheGeneration();

void modelUpdateTilesetIdx(size_t tilesetIdx);

// Enumerate over loaded models
void enumerateLoadedModels(const std::function<void (const std::string& modelName, iIMDBaseShape& model)>& func);

LoadingTask<> imdLoadLevelTexturesTask(ResourceLoadingController& controller, const iIMDShape& s, size_t tilesetIdx, iIMDShapeTextures& output);
/// Starts preparing the textures of the models loaded so far, and of those loaded from now on, for this
/// tileset, in the background (see iV_PrefetchTexturePages()), ahead of preloadAllModelTexturesTask(),
/// which ends the prefetch (as does modelEndTexturePrefetch(), or shutting the models down)
void modelPrefetchTextures(size_t tilesetIdx);
void modelEndTexturePrefetch();
LoadingTask<> preloadAllModelTexturesTask(ResourceLoadingController& controller);

/// Get filename of model pointer. This is really slow, so do not abuse for logging
/// purposes, for example.
const WzString &modelName(const iIMDShape *model);

/// A new display model made of `polys` (indices into `source.polys`) of one level of `source`, with its textures and flags,
/// and its corner normals and tangents if it has them.
/// With `doubleSided`, each polygon is also added facing the other way, so a piece cut out of a model has no see-through side.
/// Display only. Null if `polys` is empty or invalid.
std::unique_ptr<iIMDShape> iV_DisplayModelPart(const iIMDShape &source, const std::vector<uint32_t> &polys, bool doubleSided);

/// A new display model of `points` and `polys`, in `source`'s model coordinates, with `source`'s textures and flags.
/// With `cornerNormals` (outward, three per polygon) it gets tangents, as a model with file normals does.
/// Without `normalMap` it leaves out `source`'s normal map. Shadows use all of it. Display only. Null if `polys` is empty or invalid.
std::unique_ptr<iIMDShape> iV_DisplayModelFromPolys(const iIMDShape &source, std::vector<Vector3f> points, std::vector<iIMDPoly> polys,
	std::vector<Vector3f> cornerNormals = {}, bool normalMap = true);

/// Tangents for separate triangles (three corners each, with outward normals), made as for a model with file normals:
/// the direction of the texture's u in xyz and the handedness in w. Empty if they can't be made.
std::vector<glm::vec4> iV_TriangleTangents(const std::vector<glm::vec3> &positions, const std::vector<glm::vec3> &cornerNormals, const std::vector<glm::vec2> &uvs);

iIMDBaseShape *modelGet(const WzString &filename);

void modelReloadAllModelTextures();

bool debugReloadDisplayModelsForBaseModel(iIMDBaseShape& baseModel);
void debugReloadAllDisplayModels();

size_t getModelLoadingErrorCount();
size_t getModelTextureLoadingFailuresCount();

#endif
