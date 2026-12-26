/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2024  Warzone 2100 Project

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

#include "lib/ivis_opengl/pietypes.h"
#include "gfx_api.h"
#include "light_grid.h"
#include <glm/glm.hpp>
#include <memory>
#include <array>
#include <vector>
#include <functional>
#include <utility>

//! A light with no direction (encoded as cosOuter of -1)
constexpr float LIGHT_OMNIDIRECTIONAL = -1.f;

struct LIGHT
{
	Vector3i position = Vector3i(0, 0, 0);
	UDWORD range;
	PIELIGHT colour;
	//! Brightness, separate from range, which only says how far the light reaches
	float intensity = 1.f;
	//! Direction the cone points, normalized - Ignored if cosOuter is LIGHT_OMNIDIRECTIONAL
	Vector3f direction = Vector3f(0.f, 0.f, 0.f);
	//! Cosine of the half angle at which the cone has fallen off entirely
	float cosOuter = LIGHT_OMNIDIRECTIONAL;
};


struct LightMap
{
	PIELIGHT& operator()(int32_t x, int32_t y);
	const PIELIGHT& operator()(int32_t x, int32_t y) const;

	void reset(size_t width, size_t height);
private:
	std::unique_ptr<PIELIGHT[]> data = nullptr;
	int32_t mapWidth;
	int32_t mapHeight;
};

struct LightingData
{
	std::vector<LIGHT> lights;
};

LightingData& getCurrentLightingData();
LightMap& getCurrentLightmapData();




/// Scene facts the lighting managers need beyond the lights themselves.
struct LightingSceneInfo
{
	//! camera position in world space (z negated, matching getLightCone)
	glm::vec3 cameraPosition = glm::vec3(0.f);
	//! terrain height under a world XY, in raw light coordinates. Consulted once per
	//! candidate light, so the indirection here costs nothing measurable.
	std::function<int32_t(int32_t, int32_t)> groundHeightAt;
	LightGrid::LowestGround lowestGround;
};

class ILightingManager
{
public:
	//! The lights on the uniform block transport, with a list for each part of the screen
	struct PointLightBuckets
	{
		std::vector<glm::vec4> positionAndInverseRangeSq;
		std::vector<glm::vec4> colorAndIntensity;
		// xyz is the scaled cone axis, w the offset, or 0 and 1 for no cone
		std::vector<glm::vec4> coneAxisAndOffset;

		// z and y components are used for padding, keep ivec4 !
		gfx_api::light_lookup_table bucketOffsetAndSize = {};
		// Unfortunately due to std140 constraint, we pack indexes in glm::ivec4 and unpack them in shader later
		std::vector<glm::ivec4> light_index;

		size_t bucketDimensionUsed = gfx_api::bucket_dimension;

		//! How many entries of the arrays above a frame actually filled. (Everything past these is stale instead of cleared.)
		size_t lightsUsed = 0;
		size_t indexEntriesUsed = 0;

		//! Size the arrays to the active capacity.
		//! Sizing instead of clearing is safe because the bucket table is cleared in full, and bounds every read to the part the frame wrote, so anything
		//! remaining past that (from a prior frame) can never be indexed.
		void reset()
		{
			const auto& capacity = gfx_api::activeLightCapacity();
			positionAndInverseRangeSq.resize(capacity.maxLights);
			colorAndIntensity.resize(capacity.maxLights);
			coneAxisAndOffset.resize(capacity.maxLights);
			light_index.resize(gfx_api::max_indexed_lights);
			bucketOffsetAndSize = {};
			bucketDimensionUsed = gfx_api::bucket_dimension;
			lightsUsed = 0;
			indexEntriesUsed = 0;
		}
	};

	//! The lights on the buffer transports, with lists for each part of the map
	struct PointLightGrid
	{
		//! three vec4 per light, like those of PointLightBuckets
		std::vector<glm::vec4> lights;
		LightGrid grid;
	};

	virtual ~ILightingManager() = default;

	void SetFrameStart()
	{
		currentPointLightBuckets.reset();
		currentPointLightGrid.lights.clear();
		currentPointLightGrid.grid.clear();
	}

	virtual void ComputeFrameData(const LightingData& data, LightMap& lightmap, const glm::mat4& worldViewProjectionMatrix, const LightingSceneInfo& scene) = 0;

	const PointLightBuckets& getPointLightBuckets() const
	{
		return currentPointLightBuckets;
	}

	const PointLightGrid& getPointLightGrid() const
	{
		return currentPointLightGrid;
	}

	//! What the shaders need to find a fragment's list in either of these
	gfx_api::light_lookup_table getLightLookup() const;

protected:
	PointLightBuckets currentPointLightBuckets;
	PointLightGrid currentPointLightGrid;
};

/// Set the active lighting manager. Ownership stays with the caller, so the manager
/// (and its cached containers) can persist across frames.
void setLightingManager(ILightingManager* manager);

ILightingManager& getCurrentLightingManager();
