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
 *  A coarse 2D grid over the map of how the air near the ground is moving.
 *
 *  Moving objects stir it, and smoke, weather and haze drift on it.
 *  It's display only and never part of the game state.
 *  Only blocks of cells where the air is moving are updated.
 *
 *  It has no engine dependencies, so tests/windgrid_test.cpp can build it alone.
 */

#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

/// An area of the world, in world units
struct WindArea
{
	glm::vec2 min = glm::vec2(0.f);
	glm::vec2 max = glm::vec2(0.f);
};

class WindGrid
{
public:
	/// In world units (half a tile)
	static constexpr int CELL_SIZE = 64;
	/// Cells along each side of a block
	static constexpr int BLOCK_CELLS = 16;
	/// writeWindow() clamps speeds to this (world units per second)
	static constexpr float WINDOW_MAX_SPEED = 512.f;
	/// writeWindow() clamps shifts to this (world units)
	static constexpr float WINDOW_MAX_SHIFT = 160.f;

	struct Air
	{
		/// World units per second
		glm::vec2 velocity = glm::vec2(0.f);
		/// How far the air has recently carried things, decaying to zero.
		/// It offsets weather particles, which have no stored position.
		glm::vec2 shift = glm::vec2(0.f);
	};

	/// Covers a world of this size with still air
	void resize(int worldWidth, int worldHeight);
	/// Stills all the air
	void clear();

	int cellsWide() const { return m_width; }
	int cellsHigh() const { return m_height; }
	size_t awakeBlockCount() const { return m_awakeCount; }

	/// Something passed from `from` to `to`. The air within `radius` of its path moves toward `forwardSpeed` along the path
	/// and `sideSpeed` away from it. `blend` is how close it gets (0 to 1, see blendForTime).
	void stirWake(glm::vec2 from, glm::vec2 to, float radius, float forwardSpeed, float sideSpeed, float blend);
	/// Air flows out from a point (downwash), with `swirl` times `speed` around it
	void stirOutflow(glm::vec2 center, float radius, float speed, float swirl, float blend);
	/// Air is thrown out from a point at once (an explosion)
	void addBlast(glm::vec2 center, float radius, float speed);

	/// Moves the air on by `seconds`, and stills everything outside `view`
	void update(float seconds, const WindArea& view);

	/// The air at a point, interpolated between cells. Still outside the world.
	Air at(glm::vec2 position) const;

	/// Writes `width` x `height` cells from cell (`cellX`, `cellY`) as RGBA8, with the velocity in RG and the shift in BA.
	/// Each is (value / maximum) * 127 + 128, so still air is exactly 128. Cells outside the world are still.
	void writeWindow(int cellX, int cellY, int width, int height, uint8_t* rgba) const;

	static float blendForTime(float ratePerSecond, float seconds);

private:
	struct CellRange
	{
		int x0, y0, x1, y1;
		bool empty() const { return x0 > x1 || y0 > y1; }
	};
	CellRange cellsWithin(glm::vec2 min, glm::vec2 max) const;
	void wake(const CellRange& cells);
	void still(int blockX, int blockY);
	bool advanceBlock(int blockX, int blockY, float seconds, float velocityKept, float shiftKept);

	int m_width = 0;       ///< in cells, a multiple of BLOCK_CELLS
	int m_height = 0;
	int m_blocksWide = 0;
	int m_blocksHigh = 0;
	std::vector<Air> m_cells;
	std::vector<Air> m_nextCells;
	std::vector<uint8_t> m_awake;
	std::vector<uint8_t> m_nextAwake;
	size_t m_awakeCount = 0;
};
