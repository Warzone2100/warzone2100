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
/** \file
 *  Lists the point lights that can reach each square of the map, in the layout that the shaders read.
 *
 *  A cell has one list for the ground and what stands on it, and one for everything above that.
 */
#pragma once

#include "culling.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

class LightGrid
{
public:
	struct Light
	{
		Cone reach;                ///< in world space (z negated)
		float brightness = 0.f;    ///< decides which lights an overfull list keeps
	};

	/// Returns the lowest ground in a square of tiles, given its first column, first row and size
	using LowestGround = std::function<int32_t(int32_t tileX, int32_t tileY, int32_t tiles)>;

	/// The smallest limit OpenGL allows for the size of a buffer texture
	static constexpr size_t maxDataInts = 65536;
	static constexpr size_t maxCells = 16384;
	static constexpr size_t maxLightsPerList = 32;
	/// How far the ground list reaches above the lowest ground in a cell
	static constexpr int32_t groundListHeight = 200;

	void clear();
	void build(const std::vector<Light>& lights, const LowestGround& lowestGround);

	/// First column, first row, columns and rows. (The rows run along -z.)
	/// No light reaches outside it.
	const glm::ivec4& area() const { return cellArea; }

	/// The width of a cell, in world units
	int32_t cellSize() const { return cellWidth; }

	/// Two ints per cell, then the lists as light indices, packed two to an int.
	/// - the first: where the cell's ground list starts, in indices from the start of the data
	/// - the second: the length of the ground list (bits 0-7), the length of the air list (bits 8-15), which follows it,
	///   and the height at which the air list takes over (bits 16-31, signed)
	const std::vector<int32_t>& data() const { return packedData; }

private:
	struct Hit
	{
		uint32_t list;
		uint16_t light;
		float strength;
	};

	void findHits(const std::vector<Light>& lights, const LowestGround& lowestGround);
	void packLists();

	glm::ivec4 cellArea = glm::ivec4(0);
	int32_t cellWidth = 128;
	std::vector<int32_t> packedData;

	// Reused across frames
	std::vector<Hit> hits;                 ///< every light that reaches a list. (Cell i has lists i * 2 and i * 2 + 1.)
	std::vector<uint32_t> listLengths;
	std::vector<uint32_t> listStarts;
	std::vector<Hit> hitsByList;
	std::vector<int32_t> splitHeights;     ///< for each cell
};
