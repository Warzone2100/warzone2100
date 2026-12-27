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
	LightGrid::LowestGround lowestGround;
};

class ILightingManager
{
public:
	//! The lights that reach the shaders, with lists for each part of the map
	struct PointLightGrid
	{
		//! three vec4 per light:
		//! - the position, then the inverse of the squared range
		//! - the color, then the intensity
		//! - the scaled cone axis, then the offset (or 0 and 1 for no cone)
		std::vector<glm::vec4> lights;
		LightGrid grid;
	};

	virtual ~ILightingManager() = default;

	void SetFrameStart()
	{
		currentPointLightGrid.lights.clear();
		currentPointLightGrid.grid.clear();
	}

	virtual void ComputeFrameData(const LightingData& data, LightMap& lightmap, const glm::mat4& worldViewProjectionMatrix, const LightingSceneInfo& scene) = 0;

	const PointLightGrid& getPointLightGrid() const
	{
		return currentPointLightGrid;
	}

protected:
	PointLightGrid currentPointLightGrid;
};

/// Set the active lighting manager. Ownership stays with the caller, so the manager
/// (and its cached containers) can persist across frames.
void setLightingManager(ILightingManager* manager);

ILightingManager& getCurrentLightingManager();
