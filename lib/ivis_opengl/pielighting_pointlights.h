// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2024-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

#pragma once

#include "pielighting.h"
#include "culling.h"
#include <climits>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace renderingRemastered
{
	struct TileCoordsHasher
	{
		std::size_t operator()(const std::pair<int32_t, int32_t>& p) const
		{
			return std::hash<long long>()(static_cast<long long>(p.first) * (static_cast<long long>(INT_MAX) + 1) + p.second);
		}
	};

	//! Culls and sorts the point lights for the per-pixel lighting shaders
	class LightingManager final : public ILightingManager
	{
	public:
		void ComputeFrameData(const LightingData& data, LightMap& lightmap, const glm::mat4& worldViewProjectionMatrix, const LightingSceneInfo& scene) override;

		struct CalculatedPointLight
		{
			glm::vec3 position = glm::vec3(0, 0, 0);
			glm::vec3 colour;
			float range;
			float intensity = 1.f;
			glm::vec3 direction = glm::vec3(0, 0, 0);
			float cosOuter = LIGHT_OMNIDIRECTIONAL;
			bool omnidirectional() const { return cosOuter <= LIGHT_OMNIDIRECTIONAL; }
		};

		struct CulledLightInfo
		{
			CalculatedPointLight light;
			ClipSpaceBounds clipSpaceBounds;
			float importance = 0.f;
		};
	private:
		void fillPointLightGrid(const LightingSceneInfo& scene);

		// cached containers to avoid frequent reallocations
		std::vector<CulledLightInfo> culledLights;
		//! tile coordinates to indices into culledLights, rebuilt per frame
		std::unordered_map<std::pair<int32_t, int32_t>, std::vector<size_t>, TileCoordsHasher> tileRangeLights;
		//! candidate lists and scores for each region of the screen, reused across frames
		std::vector<std::vector<std::pair<float, size_t>>> regionCandidates;
		//! selection bookkeeping, reused across frames
		std::vector<bool> selectedLights;
		std::vector<size_t> nextCandidate;
		std::vector<LightGrid::Light> gridLights;
	};
}
