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

#include "lib/framework/frame.h"
#include "lib/framework/math_ext.h"

#include "light_grid.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

static constexpr int32_t tileWidth = 128;
static constexpr int32_t noSplitHeight = std::numeric_limits<int32_t>::min();
// Sunken models and displaced terrain can be a little below the ground
static constexpr float groundMargin = 64.f;

static int32_t cellAt(float mapCoord, int32_t cellWidth)
{
	return static_cast<int32_t>(std::floor(mapCoord / static_cast<float>(cellWidth)));
}

/// First column, first row, last column and last row
static glm::ivec4 cellsInReach(const Cone& reach, int32_t cellWidth)
{
	const BoundingBox box = boundingBoxOfCone(reach);
	return {cellAt(box.minimum.x, cellWidth), cellAt(-box.maximum.z, cellWidth), cellAt(box.maximum.x, cellWidth), cellAt(-box.minimum.z, cellWidth)};
}

static float distanceOutside(float value, float lo, float hi)
{
	return std::max({lo - value, value - hi, 0.f});
}

/// The attenuation of pointLightEnergyAtPosition() in the shaders
static float attenuation(float distanceSq, float rangeSq)
{
	const float normalized = distanceSq / rangeSq;
	const float remaining = std::max(1.f - normalized, 0.f);
	return remaining * remaining / (1.f + 2.f * normalized);
}

void LightGrid::clear()
{
	cellArea = glm::ivec4(0);
	cellWidth = tileWidth;
	packedData.clear();
}

void LightGrid::build(const std::vector<Light>& lights, const LowestGround& lowestGround)
{
	clear();
	ASSERT_OR_RETURN(, lights.size() <= std::numeric_limits<uint16_t>::max(), "Too many lights (%zu)", lights.size());
	if (lights.empty())
	{
		return;
	}

	while (true)
	{
		glm::ivec2 first(std::numeric_limits<int32_t>::max());
		glm::ivec2 last(std::numeric_limits<int32_t>::min());
		for (const auto& light : lights)
		{
			const glm::ivec4 cells = cellsInReach(light.reach, cellWidth);
			first = glm::min(first, glm::ivec2(cells.x, cells.y));
			last = glm::max(last, glm::ivec2(cells.z, cells.w));
		}
		cellArea = glm::ivec4(first, last - first + 1);
		if (static_cast<size_t>(cellArea.z) * static_cast<size_t>(cellArea.w) <= maxCells)
		{
			break;
		}
		cellWidth *= 2;
	}

	findHits(lights, lowestGround);
	packLists();
}

void LightGrid::findHits(const std::vector<Light>& lights, const LowestGround& lowestGround)
{
	const size_t cellCount = static_cast<size_t>(cellArea.z) * static_cast<size_t>(cellArea.w);
	const int32_t tilesPerCell = cellWidth / tileWidth;
	const float width = static_cast<float>(cellWidth);

	hits.clear();
	listLengths.assign(cellCount * 2, 0);
	splitHeights.assign(cellCount, noSplitHeight);

	for (size_t i = 0; i < lights.size(); ++i)
	{
		const Cone& reach = lights[i].reach;
		const float rangeSq = reach.range * reach.range;
		const bool narrow = reach.cosHalfAngle > 0.f;
		const glm::ivec4 cells = cellsInReach(reach, cellWidth);
		for (int32_t row = cells.y; row <= cells.w; ++row)
		{
			const float y0 = static_cast<float>(row) * width;
			const float outsideY = distanceOutside(-reach.apex.z, y0, y0 + width);
			for (int32_t column = cells.x; column <= cells.z; ++column)
			{
				const float x0 = static_cast<float>(column) * width;
				const float outsideX = distanceOutside(reach.apex.x, x0, x0 + width);
				const float asideSq = outsideX * outsideX + outsideY * outsideY;
				if (asideSq >= rangeSq)
				{
					continue;
				}

				const size_t cell = static_cast<size_t>(row - cellArea.y) * static_cast<size_t>(cellArea.z)
					+ static_cast<size_t>(column - cellArea.x);
				if (splitHeights[cell] == noSplitHeight)
				{
					const int32_t split = lowestGround(column * tilesPerCell, row * tilesPerCell, tilesPerCell) + groundListHeight;
					splitHeights[cell] = clip<int32_t>(split, std::numeric_limits<int16_t>::min(), std::numeric_limits<int16_t>::max());
				}
				const float split = static_cast<float>(splitHeights[cell]);

				// The ground list has no bottom, and the air list has no top
				const auto addHit = [&](size_t list, float outsideHeight, float lo, float hi) {
					const float distanceSq = asideSq + outsideHeight * outsideHeight;
					if (distanceSq >= rangeSq)
					{
						return;
					}
					if (narrow)
					{
						lo = std::min(std::max(lo, reach.apex.y - reach.range), hi);
						const glm::vec3 half(width * 0.5f, (hi - lo) * 0.5f, width * 0.5f);
						const glm::vec3 center(x0 + half.x, lo + half.y, -(y0 + half.z));
						if (sphereOutsideCone(reach, center, glm::length(half)))
						{
							return;
						}
					}
					const float strength = lights[i].brightness * attenuation(distanceSq, rangeSq);
					hits.push_back({static_cast<uint32_t>(list), static_cast<uint16_t>(i), strength});
					++listLengths[list];
				};
				const float top = reach.apex.y + reach.range;
				const float bottom = split - static_cast<float>(groundListHeight) - groundMargin;
				addHit(cell * 2, std::max(reach.apex.y - split, 0.f), bottom, std::min(split, top));
				addHit(cell * 2 + 1, std::max(split - reach.apex.y, 0.f), split, std::max(split, top));
			}
		}
	}
}

void LightGrid::packLists()
{
	const size_t cellCount = splitHeights.size();
	const size_t entryBudget = (maxDataInts - cellCount * 2) * 2;

	// Raise the limit of every list together until they no longer fit
	std::array<size_t, maxLightsPerList + 1> listsOfLength = {};
	for (const uint32_t length : listLengths)
	{
		++listsOfLength[std::min<size_t>(length, maxLightsPerList)];
	}
	size_t limit = 0;
	size_t entryCount = 0;
	size_t longerLists = listLengths.size() - listsOfLength[0];
	while (limit < maxLightsPerList && entryCount + longerLists <= entryBudget)
	{
		entryCount += longerLists;
		++limit;
		longerLists -= listsOfLength[limit];
	}

	listStarts.resize(listLengths.size());
	uint32_t start = 0;
	for (size_t list = 0; list < listLengths.size(); ++list)
	{
		listStarts[list] = start;
		start += listLengths[list];
	}
	hitsByList.resize(hits.size());
	for (const Hit& hit : hits)
	{
		hitsByList[listStarts[hit.list]++] = hit;
	}

	packedData.assign(cellCount * 2 + (entryCount + 1) / 2, 0);
	size_t entry = cellCount * 4;
	const auto appendList = [&](size_t list) -> size_t {
		// The scatter above has moved each start to the end of its list
		const auto end = hitsByList.begin() + listStarts[list];
		const auto begin = end - listLengths[list];
		const size_t length = std::min<size_t>(listLengths[list], limit);
		if (length < listLengths[list])
		{
			std::nth_element(begin, begin + length, end, [](const Hit& a, const Hit& b) {
				return a.strength != b.strength ? a.strength > b.strength : a.light < b.light;
			});
		}
		for (size_t i = 0; i < length; ++i, ++entry)
		{
			packedData[entry / 2] |= static_cast<int32_t>(static_cast<uint32_t>(begin[i].light) << ((entry % 2) * 16));
		}
		return length;
	};
	for (size_t cell = 0; cell < cellCount; ++cell)
	{
		packedData[cell * 2] = static_cast<int32_t>(entry);
		const size_t groundLength = appendList(cell * 2);
		const size_t airLength = appendList(cell * 2 + 1);
		const uint32_t split = static_cast<uint32_t>(splitHeights[cell] == noSplitHeight ? 0 : splitHeights[cell]);
		const uint32_t lengths = static_cast<uint32_t>(groundLength | airLength << 8);
		packedData[cell * 2 + 1] = static_cast<int32_t>(lengths | split << 16);
	}
}
