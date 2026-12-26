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

	------

	Portions of this file are derived from:
	https://github.com/SaschaWillems/Vulkan/blob/master/examples/shadowmappingcascade/shadowmappingcascade.cpp

	The MIT License (MIT)

	Copyright (c) 2016 Sascha Willems

	Permission is hereby granted, free of charge, to any person obtaining a copy
	of this software and associated documentation files (the "Software"), to deal
	in the Software without restriction, including without limitation the rights
	to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
	copies of the Software, and to permit persons to whom the Software is
	furnished to do so, subject to the following conditions:

	The above copyright notice and this permission notice shall be included in all
	copies or substantial portions of the Software.

	THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
	IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
	FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
	AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
	LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
	OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
	SOFTWARE.
*/

#include "shadowcascades.h"
#include "display.h"
#include "display3d.h"
#include "lib/framework/profiling.h"
#include "lib/framework/fixedpoint.h"
#include "lib/ivis_opengl/piematrix.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>
#include <glm/gtx/matrix_interpolation.hpp>

#include <algorithm>
#include <cmath>

float cascadeSplitLambda = 0.3f;

// Fraction of the shadow range. Any further, and the first cascade may not contain everything closer to the camera.
constexpr float MAX_FIRST_CASCADE_START = 0.3f;

// Fraction of the split depth. Must match WZ_SHADOW_CASCADE_BLEND in shadow_mapping.glsl.
constexpr float CASCADE_BLEND = 0.1f;

// Split position to start a single cascade at (its bounds usually contain everything closer to the camera)
constexpr float SINGLE_CASCADE_START = 2.f / 3.f;

// Calculate split depths based on view camera frustum
// Based on method presented in https://developer.nvidia.com/gpugems/GPUGems3/gpugems3_ch10.html
static float calculateSplitDepth(float minZ, float maxZ, float p)
{
	const float logDepth = minZ * std::pow(maxZ / minZ, p);
	const float uniformDepth = minZ + (maxZ - minZ) * p;
	return cascadeSplitLambda * (logDepth - uniformDepth) + uniformDepth;
}

void calculateShadowCascades(const iView *player, float terrainDistance, const glm::mat4& baseViewMatrix, const glm::vec3& lightInvDir, size_t SHADOW_MAP_CASCADE_COUNT, std::vector<Cascade>& output)
{
	WZ_PROFILE_SCOPE(calculateShadowCascades);
	output.clear();
	output.resize(SHADOW_MAP_CASCADE_COUNT);

	if (SHADOW_MAP_CASCADE_COUNT == 0)
	{
		return;
	}

	const float pitch = UNDEG(-player->r.x);

	const float nearClip = pie_getPerspectiveZClose();
	const float farClip = static_cast<float>((pow((1.57f - pitch) / 1.57f, 0.9f) * 4000.f) + 2000.f + terrainDistance);
	const float clipRange = farClip - nearClip;

	glm::vec3 frustumCorners[8] = {
		glm::vec3(-1.0f,  1.0f, -1.0f), // opengl
		glm::vec3( 1.0f,  1.0f, -1.0f),
		glm::vec3( 1.0f, -1.0f, -1.0f),
		glm::vec3(-1.0f, -1.0f, -1.0f),
		glm::vec3(-1.0f,  1.0f,  1.0f),
		glm::vec3( 1.0f,  1.0f,  1.0f),
		glm::vec3( 1.0f, -1.0f,  1.0f),
		glm::vec3(-1.0f, -1.0f,  1.0f),
	};

	// Project frustum corners into world space
	const glm::mat4 invCam = glm::inverse(pie_PerspectiveGetConstrained(nearClip, farClip) * (/*glm::translate(glm::vec3(0.f, 0.f, -distance)) * */ baseViewMatrix * glm::translate(glm::vec3(-player->p.x, 0, player->p.z))));
	for (auto& corner : frustumCorners)
	{
		const glm::vec4 invCorner = invCam * glm::vec4(corner, 1.0f);
		corner = invCorner / invCorner.w;
	}

	// Closest visible ground, leaving room for structures and hills
	// (relative to the camera, so that cascades keep their size when moving over uneven terrain)
	const float closestGroundHeight = static_cast<float>(player->p.y) - (CAMERA_PIVOT_HEIGHT / 2);
	float firstCascadeStart = MAX_FIRST_CASCADE_START;
	for (size_t i = 0; i < 4; ++i)
	{
		const float drop = frustumCorners[i].y - frustumCorners[i + 4].y;
		if (drop > 0.f)
		{
			firstCascadeStart = std::min(firstCascadeStart, (frustumCorners[i].y - closestGroundHeight) / drop);
		}
	}
	const float shadowsNear = nearClip + std::max(firstCascadeStart, 0.f) * clipRange;

	struct CascadeBounds
	{
		glm::vec3 center = glm::vec3(0.f);
		float radius = 0.f;
	};
	std::vector<CascadeBounds> cascadeBounds(SHADOW_MAP_CASCADE_COUNT);
	float cascadeStartDepth = (SHADOW_MAP_CASCADE_COUNT > 1) ? shadowsNear : calculateSplitDepth(nearClip, farClip, SINGLE_CASCADE_START);
	for (size_t iSplit = 0; iSplit < SHADOW_MAP_CASCADE_COUNT; ++iSplit)
	{
		const float splitDepth = calculateSplitDepth(shadowsNear, farClip, static_cast<float>(iSplit + 1) / static_cast<float>(SHADOW_MAP_CASCADE_COUNT));

		glm::vec3 cascadeCorners[8];
		for (size_t i = 0; i < 4; ++i)
		{
			const glm::vec3 dist = frustumCorners[i + 4] - frustumCorners[i];
			cascadeCorners[i] = frustumCorners[i] + dist * ((cascadeStartDepth - nearClip) / clipRange);
			cascadeCorners[i + 4] = frustumCorners[i] + dist * ((splitDepth - nearClip) / clipRange);
		}

		auto& bounds = cascadeBounds[iSplit];
		for (const auto& corner : cascadeCorners)
		{
			bounds.center += corner;
		}
		bounds.center /= 8.0f;

		for (const auto& corner : cascadeCorners)
		{
			bounds.radius = glm::max(bounds.radius, glm::length(corner - bounds.center));
		}
		bounds.radius = std::ceil(bounds.radius * 16.0f) / 16.0f;

		output[iSplit].splitDepth = splitDepth;
		cascadeStartDepth = splitDepth * (1.f - CASCADE_BLEND);
	}

	// Extend every cascade as far toward the sun as the largest one, to include tall terrain and aircraft
	const float sunwardExtent = cascadeBounds.back().radius;

	// Calculate orthographic projection matrix for each cascade
	const glm::vec3 lightDir = normalize(lightInvDir); //normalize(-lightPos);
	for (size_t iSplit = 0; iSplit < SHADOW_MAP_CASCADE_COUNT; ++iSplit)
	{
		const auto& bounds = cascadeBounds[iSplit];
		output[iSplit].viewMatrix = glm::lookAt(bounds.center + lightDir, bounds.center, glm::vec3(0.0f, 1.0f, 0.0f));
		output[iSplit].projectionMatrix = glm::ortho(-bounds.radius, bounds.radius, -bounds.radius, bounds.radius, -sunwardExtent, bounds.radius) * glm::scale(glm::vec3(1.f, 1.f, -1.f));
	}
}
