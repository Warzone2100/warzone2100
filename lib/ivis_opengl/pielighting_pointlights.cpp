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

#include "pielighting_pointlights.h"
#include "gfx_api.h"
#include "piestate.h"
#include <array>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>
#include "culling.h"
#include "lib/framework/profiling.h"

//! In world space (z negated)
template <typename Light>
static Cone getLightCone(const Light& light)
{
	Cone cone;
	cone.apex = glm::vec3(light.position.x, light.position.y, -light.position.z);
	cone.direction = glm::vec3(light.direction.x, light.direction.y, -light.direction.z);
	cone.range = static_cast<float>(light.range);
	cone.cosHalfAngle = light.cosOuter;
	return cone;
}

/* The shift on a world coordinate to get the tile coordinate */
#define TILE_SHIFT 7

static inline int32_t pielight_maptile_coord(int32_t worldCoord)
{
	return worldCoord >> TILE_SHIFT;
}

//! Point light intensities were tuned for the classic path, where light added in display space looks much
//! brighter than in linear. Raise them under linear lighting, a little short of the classic brightness.
static constexpr float LINEAR_POINT_LIGHT_INTENSITY_GAIN = 1.5f;
static float pointLightShaderIntensityGain()
{
	return gfx_api::context::get().linearLightingEnabled() ? LINEAR_POINT_LIGHT_INTENSITY_GAIN : 1.f;
}

//! Point light colors are display values and are added straight into lit output, so under linear lighting
//! they are decoded on the way to the GPU (ranking and folding use the encoded values).
static glm::vec3 pointLightShaderColour(const glm::vec3& colour)
{
	if (!gfx_api::context::get().linearLightingEnabled())
	{
		return colour;
	}
	return glm::vec3(srgbChannelToLinear(colour.r), srgbChannelToLinear(colour.g), srgbChannelToLinear(colour.b));
}

//! The cone as a scaled axis and an offset.
//! The dot product of a direction with the axis, plus the offset, runs from 0 at the rim to 1 where the cone is fully lit.
static glm::vec4 coneForShader(const glm::vec3& direction, float cosOuter)
{
	if (cosOuter <= LIGHT_OMNIDIRECTIONAL)
	{
		return glm::vec4(0.f, 0.f, 0.f, 1.f);
	}
	// A wide falloff, because a hard rim on the ground makes a cone read as a hard beam rather than as something glowing.
	// (At 0.5 a 60 degree cone fades from about 40 degrees.)
	constexpr float coneSoftness = 0.5f;
	const float scale = 1.f / std::max((1.f - cosOuter) * coneSoftness, 1e-4f);
	return glm::vec4(direction * scale, -cosOuter * scale);
}

static std::array<glm::vec4, 3> pointLightForShader(const renderingRemastered::LightingManager::CalculatedPointLight& light)
{
	return {
		glm::vec4(light.position, 1.f / (light.range * light.range)),
		glm::vec4(pointLightShaderColour(light.colour), light.intensity * pointLightShaderIntensityGain()),
		coneForShader(light.direction, light.cosOuter)
	};
}

// Folding one light into another has to keep two things apart: the hue, and how much light there is.
// The energy goes into the intensity (which is what the shader multiplies by) and the color becomes
// the energy-weighted average of the two, so the hue survives in a reasonable manner.
static void foldLightInto(renderingRemastered::LightingManager::CalculatedPointLight& base,
	const glm::vec3& color, float intensity, float weight)
{
	const float addedEnergy = intensity * weight;
	const float totalEnergy = base.intensity + addedEnergy;
	if (totalEnergy > 0.f)
	{
		base.colour = (base.colour * base.intensity + color * addedEnergy) / totalEnergy;
	}
	base.intensity = totalEnergy;
}

// strongest channel rather than luminance, which would score red lights far too low, multiplied by
// the intensity (which is where a light's brightness actually lives)
static float pointLightBrightness(const renderingRemastered::LightingManager::CalculatedPointLight& light)
{
	return std::max({light.colour.x, light.colour.y, light.colour.z}) * std::max(light.intensity, 0.f);
}

// Rough measure of how much a light matters this frame: reach against distance, then (for the
// screen buckets) discounted for lights hanging further above the terrain than their own range.
// Screen coverage is deliberately not used, as it just rewards proximity to the camera.
static float pointLightImportance(const renderingRemastered::LightingManager::CalculatedPointLight& light,
	const LightingSceneInfo& scene)
{
	const float intensity = pointLightBrightness(light);
	const float range = std::max(light.range, 1.f);

	// light positions keep the raw coordinates, world space negates z
	const glm::vec3 lightWorldPos(light.position.x, light.position.y, -light.position.z);
	const glm::vec3 toCamera = lightWorldPos - scene.cameraPosition;
	const float distanceSq = std::max(glm::dot(toCamera, toCamera), 1.f);

	float importance = (range * range) * intensity / distanceSq;

	if (scene.groundHeightAt && !gfx_api::activeLightCapacity().usesLightGrid)
	{
		const float groundHeight = static_cast<float>(
			scene.groundHeightAt(static_cast<int32_t>(light.position.x), static_cast<int32_t>(light.position.z)));
		const float heightAboveGround = std::max(0.f, light.position.y - groundHeight);
		// fades out once the light is its own range above the terrain
		importance *= std::max(0.f, 1.f - heightAboveGround / range);
	}
	return importance;
}

// How many buckets of a dim x dim grid a light's bounds touch. Bounds reaching the eye
// plane clamp to the whole grid, which is what they do in fact cover.
static size_t pointLightBucketFootprint(const ClipSpaceBounds& bounds, size_t bucketDimension)
{
	if (bounds.maximum.z < -1.f || bounds.minimum.z > 1.f)
	{
		return 0;
	}
	const auto cellIndex = [bucketDimension](float coord) -> size_t {
		const float clamped = std::min(std::max(coord, -1.f), 1.f);
		const long index = static_cast<long>(std::floor((clamped + 1.f) * 0.5f * static_cast<float>(bucketDimension)));
		return static_cast<size_t>(std::min<long>(std::max<long>(index, 0), static_cast<long>(bucketDimension) - 1));
	};
	const size_t spanX = cellIndex(bounds.maximum.x) - cellIndex(bounds.minimum.x) + 1;
	const size_t spanY = cellIndex(bounds.maximum.y) - cellIndex(bounds.minimum.y) + 1;
	return spanX * spanY;
}

// The first and last bucket that a light's bounds may touch along one axis.
// Padded by one bucket at each end, so the caller still has to test the overlap.
static std::pair<size_t, size_t> pointLightBucketSpan(float minimum, float maximum, size_t bucketDimension)
{
	const auto cell = [bucketDimension](float coord) -> float {
		return std::floor((std::min(std::max(coord, -1.f), 1.f) + 1.f) * 0.5f * static_cast<float>(bucketDimension));
	};
	const float last = static_cast<float>(bucketDimension - 1);
	return {static_cast<size_t>(std::min(std::max(cell(minimum) - 1.f, 0.f), last)),
		static_cast<size_t>(std::min(cell(maximum) + 1.f, last))};
}

// How much a light matters at one part of the screen rather than overall, weighting its
// global score by how central the region is within the light's extent. A wide light
// crossing a region delivers little there, so it should not outrank one sitting on it.
static float pointLightLocalImportance(const renderingRemastered::LightingManager::CulledLightInfo& light,
	float regionCentreX, float regionCentreY)
{
	const glm::vec3& lo = light.clipSpaceBounds.minimum;
	const glm::vec3& hi = light.clipSpaceBounds.maximum;
	const float radiusX = (hi.x - lo.x) * 0.5f;
	const float radiusY = (hi.y - lo.y) * 0.5f;
	if (!(radiusX > 0.f) || !(radiusY > 0.f))
	{
		return 0.f;
	}
	if (std::isinf(radiusX) || std::isinf(radiusY))
	{
		// The light reaches the eye plane, so it has no center on screen to measure from
		return light.importance;
	}
	const float offsetX = (regionCentreX - (lo.x + hi.x) * 0.5f) / radiusX;
	const float offsetY = (regionCentreY - (lo.y + hi.y) * 0.5f) / radiusY;
	const float normalisedDistance = std::sqrt(offsetX * offsetX + offsetY * offsetY);
	return light.importance * std::max(0.f, 1.f - normalisedDistance);
}

static float pointLightDistanceCalc(const renderingRemastered::LightingManager::CalculatedPointLight& a, const LIGHT& b)
{
	glm::vec3 pointLightVector = a.position - glm::vec3(b.position);
	auto length = glm::length(pointLightVector);
	return length;
}

void renderingRemastered::LightingManager::ComputeFrameData(const LightingData& data, LightMap&, const glm::mat4& worldViewProjectionMatrix, const LightingSceneInfo& scene)
{
	const auto& lightCapacity = gfx_api::activeLightCapacity();
	const bool yAxisInverted = gfx_api::context::get().isYAxisInverted();

	constexpr size_t maxRangedLightsPerTile = 16;
	constexpr size_t minLightRange = 5;
	constexpr float distanceCalcCombineThreshold = 32.f;
	size_t lightsCombined = 0;
	size_t lightsSkipped = 0;
	size_t tinyLightsSkipped = 0;

	const ViewPlanes viewPlanes = viewPlanesOfMatrix(worldViewProjectionMatrix);
	const auto& rawLights = data.lights;

	culledLights.clear();
	tileRangeLights.clear();
	for (const auto& light : rawLights)
	{
		const Cone reach = getLightCone(light);
		const BoundingSphere reachSphere = boundingSphereOfCone(reach);
		if (sphereOutsideView(viewPlanes, reachSphere.center, reachSphere.radius))
		{
			continue;
		}

		const ClipSpaceBounds clipSpaceBounds =
			clipSpaceBoundsOfBoundingBox(worldViewProjectionMatrix, boundingBoxOfCone(reach));
		// The view is [-1, 1] on x and y, which mirrors onto itself when y is inverted
		if (!boundsOverlapClipRegion(clipSpaceBounds, -1.f, 1.f, -1.f, 1.f))
		{
			continue;
		}

		if (light.range >= minLightRange)
		{
			std::pair<int32_t, int32_t> lightTileCoords(pielight_maptile_coord(light.position.x), pielight_maptile_coord(light.position.z));
			auto it = tileRangeLights.find(lightTileCoords);
			if (it != tileRangeLights.end())
			{
				// merge point lights (if possible)
				bool combinedLight = false;
				for (auto& o : it->second)
				{
					auto& existingLight = culledLights[o];
					auto newLightRange = static_cast<float>(light.range);
					auto distanceCalc = pointLightDistanceCalc(existingLight.light, light);
					// Merging blends two colors into one light - which only makes sense when neither carries a cone
					const bool bothOmnidirectional = existingLight.light.omnidirectional()
						&& (light.cosOuter <= LIGHT_OMNIDIRECTIONAL);
					if (bothOmnidirectional
						&& (distanceCalc < distanceCalcCombineThreshold)
						&& (distanceCalc < (existingLight.light.range + newLightRange)))
					{
						// Found two lights close to each other - combine them
						if (newLightRange > existingLight.light.range)
						{
							// If the new light has a greater range, use that as the "base"
							CalculatedPointLight calcLight;
							calcLight.position = glm::vec3(light.position.x,  light.position.y, light.position.z);
							calcLight.colour = glm::vec3(light.colour.byte.r / 255.f, light.colour.byte.g / 255.f, light.colour.byte.b / 255.f);
							calcLight.range = light.range;
							calcLight.intensity = light.intensity;
							calcLight.direction = glm::vec3(light.direction.x, light.direction.y, light.direction.z);
							calcLight.cosOuter = light.cosOuter;

							float weight = existingLight.light.range / calcLight.range;
							foldLightInto(calcLight, existingLight.light.colour, existingLight.light.intensity, weight);

							existingLight.light = calcLight;
							existingLight.clipSpaceBounds = clipSpaceBounds;
							existingLight.importance = pointLightImportance(existingLight.light, scene);
						}
						else
						{
							float weight = light.range / existingLight.light.range;
							foldLightInto(existingLight.light,
								glm::vec3(light.colour.byte.r / 255.f, light.colour.byte.g / 255.f, light.colour.byte.b / 255.f),
								light.intensity, weight);
							existingLight.importance = pointLightImportance(existingLight.light, scene);
						}
						combinedLight = true;
						break;
					}
				}
				if (combinedLight)
				{
					++lightsCombined;
					continue;
				}
				if (it->second.size() >= maxRangedLightsPerTile)
				{
					++lightsSkipped;
					continue;
				}

				it->second.push_back(culledLights.size());
			}
			else
			{
				tileRangeLights[lightTileCoords].push_back(culledLights.size());
			}
		}
		else
		{
			++tinyLightsSkipped;
			continue;
		}

		CalculatedPointLight calcLight;
		calcLight.position = glm::vec3(light.position.x,  light.position.y, light.position.z);
		calcLight.colour = glm::vec3(light.colour.byte.r / 255.f, light.colour.byte.g / 255.f, light.colour.byte.b / 255.f);
		calcLight.range = light.range;
		calcLight.intensity = light.intensity;
		calcLight.direction = glm::vec3(light.direction.x, light.direction.y, light.direction.z);
		calcLight.cosOuter = light.cosOuter;

		const float importance = pointLightImportance(calcLight, scene);
		culledLights.push_back({std::move(calcLight), clipSpaceBounds, importance});
	}

	if (lightsSkipped > 0 || lightsCombined > 0 || tinyLightsSkipped > 0)
	{
		// debug(LOG_INFO, "Point lights - merged: %zu, skipped (tile limit): %zu, skipped (tiny): %zu", lightsCombined, lightsSkipped, tinyLightsSkipped);
	}

	// order by significance so any later truncation drops the least noticeable lights
	std::sort(culledLights.begin(), culledLights.end(),
		[](const CulledLightInfo& a, const CulledLightInfo& b) { return a.importance > b.importance; });
	if (culledLights.size() > lightCapacity.maxLights)
	{
		// More lights survived culling than can be uploaded. Keeping the globally highest
		// scoring bunches the winners near the camera and darkens the rest of the screen,
		// so instead deal each region its best remaining light in turn, ranked by what
		// each contributes there. Lights stay whole, so no edge appears at a bucket
		// boundary.
		const size_t selectionDimension = lightCapacity.usesLightGrid ? 16 : gfx_api::bucket_dimension;
		constexpr size_t maxDealtPerBucket = 16;
		// clear rather than reassign, to keep the per bucket capacity
		bucketCandidates.resize(selectionDimension * selectionDimension);
		for (auto& candidates : bucketCandidates)
		{
			candidates.clear();
		}
		const size_t culledLightsSize = culledLights.size();
		for (size_t lightIndex = 0; lightIndex < culledLightsSize; lightIndex++)
		{
			const auto& light = culledLights[lightIndex];
			const auto& bounds = light.clipSpaceBounds;
			const auto columns = pointLightBucketSpan(bounds.minimum.x, bounds.maximum.x, selectionDimension);
			const auto rows = yAxisInverted ? pointLightBucketSpan(-bounds.maximum.y, -bounds.minimum.y, selectionDimension)
				: pointLightBucketSpan(bounds.minimum.y, bounds.maximum.y, selectionDimension);
			for (size_t i = columns.first; i <= columns.second; i++)
			{
				const float x0 = -1.f + 2 * static_cast<float>(i) / selectionDimension;
				const float x1 = -1.f + 2 * static_cast<float>(i + 1) / selectionDimension;
				for (size_t j = rows.first; j <= rows.second; j++)
				{
					const float rawY0 = -1.f + 2 * static_cast<float>(j) / selectionDimension;
					const float rawY1 = -1.f + 2 * static_cast<float>(j + 1) / selectionDimension;
					const float y0 = yAxisInverted ? -rawY1 : rawY0;
					const float y1 = yAxisInverted ? -rawY0 : rawY1;
					if (boundsOverlapClipRegion(bounds, x0, x1, y0, y1))
					{
						// score once and order by it, so dealing is a cursor walk
						bucketCandidates[i * selectionDimension + j].emplace_back(
							pointLightLocalImportance(light, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f), lightIndex);
					}
				}
			}
		}
		for (auto& candidates : bucketCandidates)
		{
			// dealing takes only the leading few, so a full sort would be wasted
			const size_t keepPerBucket = std::min<size_t>(candidates.size(), maxDealtPerBucket);
			std::partial_sort(candidates.begin(), candidates.begin() + keepPerBucket,
				candidates.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
			candidates.resize(keepPerBucket);
		}

		selectedLights.assign(culledLights.size(), false);
		nextCandidate.assign(bucketCandidates.size(), 0);
		auto& selected = selectedLights;
		size_t selectedCount = 0;
		bool dealtThisRound = true;
		while (selectedCount < lightCapacity.maxLights && dealtThisRound)
		{
			dealtThisRound = false;
			for (size_t bucket = 0; bucket < bucketCandidates.size(); bucket++)
			{
				if (selectedCount >= lightCapacity.maxLights)
				{
					break;
				}
				const auto& candidates = bucketCandidates[bucket];
				size_t& cursor = nextCandidate[bucket];
				while (cursor < candidates.size() && selected[candidates[cursor].second])
				{
					++cursor;
				}
				if (cursor < candidates.size())
				{
					selected[candidates[cursor].second] = true;
					++cursor;
					++selectedCount;
					dealtThisRound = true;
				}
			}
		}

		// dealing can run out early if the lights crowd into few buckets, so top up
		for (size_t i = 0; i < culledLights.size() && selectedCount < lightCapacity.maxLights; i++)
		{
			if (!selected[i])
			{
				selected[i] = true;
				++selectedCount;
			}
		}

		size_t writeIndex = 0;
		for (size_t readIndex = 0; readIndex < culledLights.size(); readIndex++)
		{
			if (selected[readIndex])
			{
				culledLights[writeIndex++] = culledLights[readIndex];
			}
		}
		culledLights.resize(writeIndex);
	}

	if (lightCapacity.usesLightGrid)
	{
		fillPointLightGrid(scene);
		return;
	}

	// Reuse last frame's storage rather than allocating a fresh set every frame
	PointLightBuckets result = std::move(currentPointLightBuckets);
	result.reset();

	// Pick the finest grid whose index demand fits, then admit whole lights. A light's
	// index count follows from its bounds, so the grid can be chosen up front rather than
	// by binning and starting over. Coarsening drops no light, it just spends fewer
	// entries on each. Lights are admitted whole, since dropping one from a single bucket
	// would leave an edge along that boundary.
	size_t bucketDimension = gfx_api::bucket_dimension;
	{
		constexpr size_t minBucketDimension = 4;
		const size_t indexBudget = gfx_api::max_indexed_lights * 4;
		const auto totalFootprint = [this](size_t dimension) {
			size_t total = 0;
			for (const auto& culled : culledLights)
			{
				total += pointLightBucketFootprint(culled.clipSpaceBounds, dimension);
			}
			return total;
		};
		while (bucketDimension > minBucketDimension && totalFootprint(bucketDimension) > indexBudget)
		{
			--bucketDimension;
		}

		size_t indicesUsed = 0;
		size_t admittedLights = 0;
		for (const auto& culled : culledLights)
		{
			const size_t footprint = pointLightBucketFootprint(culled.clipSpaceBounds, bucketDimension);
			if (indicesUsed + footprint > indexBudget)
			{
				break;
			}
			indicesUsed += footprint;
			++admittedLights;
		}
		culledLights.resize(admittedLights);
	}

	for (size_t lightIndex = 0, end = culledLights.size(); lightIndex < end; lightIndex++)
	{
		const auto light = pointLightForShader(culledLights[lightIndex].light);
		result.positionAndInverseRangeSq[lightIndex] = light[0];
		result.colorAndIntensity[lightIndex] = light[1];
		result.coneAxisAndOffset[lightIndex] = light[2];
	}

	// Every list starts where the one before it ends, with its lights in significance order
	const auto bucketEdge = [bucketDimension](size_t index) {
		return -1.f + 2 * static_cast<float>(index) / static_cast<float>(bucketDimension);
	};
	const size_t entryLimit = result.light_index.size() * 4;
	size_t entryCount = 0;
	for (size_t bucket = 0; bucket < bucketDimension * bucketDimension; ++bucket)
	{
		const size_t column = bucket / bucketDimension;
		const size_t row = bucket % bucketDimension;
		const float x0 = bucketEdge(column);
		const float x1 = bucketEdge(column + 1);
		// mirror the bucket's y span so it matches the stored bounds
		const float y0 = yAxisInverted ? -bucketEdge(row + 1) : bucketEdge(row);
		const float y1 = yAxisInverted ? -bucketEdge(row) : bucketEdge(row + 1);

		const size_t firstEntry = entryCount;
		// The entry limit is a guard only, the admission above already guarantees the fit
		for (size_t i = 0; i < culledLights.size() && entryCount < entryLimit; ++i)
		{
			if (boundsOverlapClipRegion(culledLights[i].clipSpaceBounds, x0, x1, y0, y1))
			{
				// std140 would pad each int of an array to 16 bytes, so an ivec4 holds four
				result.light_index[entryCount / 4][entryCount % 4] = static_cast<int>(i);
				++entryCount;
			}
		}
		result.bucketOffsetAndSize[bucket] = glm::ivec4(firstEntry, entryCount - firstEntry, 0, 0);
	}

	result.bucketDimensionUsed = bucketDimension;
	result.lightsUsed = culledLights.size();
	result.indexEntriesUsed = entryCount;

	currentPointLightBuckets = std::move(result);
}

void renderingRemastered::LightingManager::fillPointLightGrid(const LightingSceneInfo& scene)
{
	auto& lights = currentPointLightGrid.lights;
	lights.clear();
	gridLights.clear();
	for (const auto& culled : culledLights)
	{
		const auto light = pointLightForShader(culled.light);
		lights.insert(lights.end(), light.begin(), light.end());
		gridLights.push_back({getLightCone(culled.light), pointLightBrightness(culled.light)});
	}
	currentPointLightGrid.grid.build(gridLights, scene.lowestGround);
}

gfx_api::light_lookup_table ILightingManager::getLightLookup() const
{
	if (!gfx_api::activeLightCapacity().usesLightGrid)
	{
		return currentPointLightBuckets.bucketOffsetAndSize;
	}
	gfx_api::light_lookup_table lookup = {};
	lookup[0] = currentPointLightGrid.grid.area();
	lookup[1].x = currentPointLightGrid.grid.cellSize();
	return lookup;
}
