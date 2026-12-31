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
 */

#include "windgrid.h"

#include <algorithm>
#include <cmath>

/// How quickly moving air settles, and how quickly its shift decays (per second)
static constexpr float VELOCITY_DECAY = 1.5f;
static constexpr float SHIFT_DECAY = 1.1f;
/// Air is still when it's below both of these (world units per second, and world units)
static constexpr float STILL_SPEED = 2.f;
static constexpr float STILL_SHIFT = 1.f;
/// Longer steps are clamped to this
static constexpr float MAX_STEP_SECONDS = 0.1f;

/// 1 at the center, 0 at the rim, smooth at both
static float falloff(float distanceSqOverRadiusSq)
{
	const float w = 1.f - distanceSqOverRadiusSq;
	return w * w;
}

/// The speed of outflowing air at `distance` from the center, as shares of its top speed and the radius.
/// Zero at the center and at the rim, and fastest a third of the way out.
static float outflowProfile(float distance)
{
	return 6.75f * distance * (1.f - distance) * (1.f - distance);
}

/// Encodes one row of a block as (value / maximum) * 127 + 128. Written so that compilers can vectorize it.
static void encodeRow(const float* values, uint8_t* bytes)
{
	constexpr int COUNT = WindGrid::BLOCK_CELLS * 4;
	constexpr float SPEED_SCALE = 127.f / WindGrid::WINDOW_MAX_SPEED;
	constexpr float SHIFT_SCALE = 127.f / WindGrid::WINDOW_MAX_SHIFT;
	int encoded[COUNT];
	for (int i = 0; i < COUNT; i += 4)
	{
		encoded[i] = static_cast<int>(values[i] * SPEED_SCALE + 128.5f);
		encoded[i + 1] = static_cast<int>(values[i + 1] * SPEED_SCALE + 128.5f);
		encoded[i + 2] = static_cast<int>(values[i + 2] * SHIFT_SCALE + 128.5f);
		encoded[i + 3] = static_cast<int>(values[i + 3] * SHIFT_SCALE + 128.5f);
	}
	for (int i = 0; i < COUNT; ++i)
	{
		const int value = encoded[i] < 1 ? 1 : encoded[i];
		bytes[i] = static_cast<uint8_t>(value > 255 ? 255 : value);
	}
}

float WindGrid::blendForTime(float ratePerSecond, float seconds)
{
	return 1.f - std::exp(-ratePerSecond * std::max(seconds, 0.f));
}

void WindGrid::resize(int worldWidth, int worldHeight)
{
	auto blocksFor = [](int worldSize) {
		constexpr int blockSize = CELL_SIZE * BLOCK_CELLS;
		return (std::max(worldSize, 0) + blockSize - 1) / blockSize;
	};
	m_blocksWide = blocksFor(worldWidth);
	m_blocksHigh = blocksFor(worldHeight);
	m_width = m_blocksWide * BLOCK_CELLS;
	m_height = m_blocksHigh * BLOCK_CELLS;
	clear();
}

void WindGrid::clear()
{
	const size_t cells = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
	const size_t blocks = static_cast<size_t>(m_blocksWide) * static_cast<size_t>(m_blocksHigh);
	m_cells.assign(cells, Air());
	m_nextCells.assign(cells, Air());
	m_awake.assign(blocks, 0);
	m_nextAwake.assign(blocks, 0);
	m_awakeCount = 0;
}

WindGrid::CellRange WindGrid::cellsWithin(glm::vec2 min, glm::vec2 max) const
{
	// Clamped as floats, because a position far outside the world could overflow an int
	auto cell = [](float world, int count) {
		return static_cast<int>(std::floor(std::clamp(world / CELL_SIZE - 0.5f, -2.f, static_cast<float>(count) + 2.f)));
	};
	return {
		std::max(cell(min.x, m_width), 0),
		std::max(cell(min.y, m_height), 0),
		std::min(cell(max.x, m_width) + 1, m_width - 1),
		std::min(cell(max.y, m_height) + 1, m_height - 1),
	};
}

void WindGrid::wake(const CellRange& cells)
{
	for (int by = cells.y0 / BLOCK_CELLS; by <= cells.y1 / BLOCK_CELLS; ++by)
	{
		for (int bx = cells.x0 / BLOCK_CELLS; bx <= cells.x1 / BLOCK_CELLS; ++bx)
		{
			uint8_t& awake = m_awake[static_cast<size_t>(by) * m_blocksWide + bx];
			m_awakeCount += (awake == 0) ? 1 : 0;
			awake = 1;
		}
	}
}

void WindGrid::stirWake(glm::vec2 from, glm::vec2 to, float radius, float forwardSpeed, float sideSpeed, float blend)
{
	const glm::vec2 path = to - from;
	const float length = glm::length(path);
	if (length < 1e-3f || radius <= 0.f)
	{
		return;
	}
	const CellRange cells = cellsWithin(glm::min(from, to) - radius, glm::max(from, to) + radius);
	if (cells.empty())
	{
		return;
	}
	wake(cells);

	const glm::vec2 along = path / length;
	const glm::vec2 side(-along.y, along.x);
	for (int y = cells.y0; y <= cells.y1; ++y)
	{
		for (int x = cells.x0; x <= cells.x1; ++x)
		{
			const glm::vec2 offset = (glm::vec2(x, y) + 0.5f) * static_cast<float>(CELL_SIZE) - from;
			const float t = std::clamp(glm::dot(offset, along), 0.f, length);
			const glm::vec2 fromPath = offset - along * t;
			const float distanceSq = glm::dot(fromPath, fromPath) / (radius * radius);
			if (distanceSq >= 1.f)
			{
				continue;
			}
			// Which side of the path this is on, fading to zero on the path itself
			const float across = std::clamp(glm::dot(fromPath, side) / (radius * 0.5f), -1.f, 1.f);
			const glm::vec2 target = along * forwardSpeed + side * (across * sideSpeed);
			glm::vec2& velocity = m_cells[static_cast<size_t>(y) * m_width + x].velocity;
			velocity += (target - velocity) * (falloff(distanceSq) * blend);
		}
	}
}

void WindGrid::stirOutflow(glm::vec2 center, float radius, float speed, float swirl, float blend)
{
	const CellRange cells = cellsWithin(center - radius, center + radius);
	if (radius <= 0.f || cells.empty())
	{
		return;
	}
	wake(cells);
	for (int y = cells.y0; y <= cells.y1; ++y)
	{
		for (int x = cells.x0; x <= cells.x1; ++x)
		{
			const glm::vec2 offset = (glm::vec2(x, y) + 0.5f) * static_cast<float>(CELL_SIZE) - center;
			const float distance = glm::length(offset) / radius;
			if (distance >= 1.f || distance < 1e-4f)
			{
				continue;
			}
			const float profile = outflowProfile(distance);
			const glm::vec2 outwards = offset / (distance * radius);
			const glm::vec2 target = (outwards + glm::vec2(-outwards.y, outwards.x) * swirl) * (speed * profile);
			glm::vec2& velocity = m_cells[static_cast<size_t>(y) * m_width + x].velocity;
			velocity += (target - velocity) * (std::min(1.f, 2.f * (1.f - distance)) * blend);
		}
	}
}

void WindGrid::addBlast(glm::vec2 center, float radius, float speed)
{
	const CellRange cells = cellsWithin(center - radius, center + radius);
	if (radius <= 0.f || cells.empty())
	{
		return;
	}
	wake(cells);
	for (int y = cells.y0; y <= cells.y1; ++y)
	{
		for (int x = cells.x0; x <= cells.x1; ++x)
		{
			const glm::vec2 offset = (glm::vec2(x, y) + 0.5f) * static_cast<float>(CELL_SIZE) - center;
			const float distance = glm::length(offset) / radius;
			if (distance >= 1.f || distance < 1e-4f)
			{
				continue;
			}
			glm::vec2& velocity = m_cells[static_cast<size_t>(y) * m_width + x].velocity;
			const glm::vec2 out = offset / (distance * radius);
			const float profile = outflowProfile(distance);
			// Only what is missing, so that several blasts in one place don't add up
			velocity += out * std::max(speed * profile - std::max(glm::dot(velocity, out), 0.f), 0.f);
		}
	}
}

void WindGrid::still(int blockX, int blockY)
{
	for (int y = blockY * BLOCK_CELLS; y < (blockY + 1) * BLOCK_CELLS; ++y)
	{
		const size_t row = static_cast<size_t>(y) * m_width + static_cast<size_t>(blockX) * BLOCK_CELLS;
		std::fill_n(m_cells.begin() + row, BLOCK_CELLS, Air());
		std::fill_n(m_nextCells.begin() + row, BLOCK_CELLS, Air());
	}
}

/// Moves a block's air along with itself. Returns whether any of it is still moving.
bool WindGrid::advanceBlock(int blockX, int blockY, float seconds, float velocityKept, float shiftKept)
{
	const float cellsPerUnit = seconds / CELL_SIZE;
	const float maxX = static_cast<float>(m_width) - 1.001f;
	const float maxY = static_cast<float>(m_height) - 1.001f;
	float fastestSq = 0.f;
	float furthestSq = 0.f;
	for (int y = blockY * BLOCK_CELLS; y < (blockY + 1) * BLOCK_CELLS; ++y)
	{
		const size_t row = static_cast<size_t>(y) * m_width;
		for (int x = blockX * BLOCK_CELLS; x < (blockX + 1) * BLOCK_CELLS; ++x)
		{
			const glm::vec2 here = m_cells[row + x].velocity;
			const float sourceX = std::clamp(static_cast<float>(x) - here.x * cellsPerUnit, 0.f, maxX);
			const float sourceY = std::clamp(static_cast<float>(y) - here.y * cellsPerUnit, 0.f, maxY);
			const int x0 = static_cast<int>(sourceX);
			const int y0 = static_cast<int>(sourceY);
			const float u = sourceX - static_cast<float>(x0);
			const float v = sourceY - static_cast<float>(y0);
			const Air* top = &m_cells[static_cast<size_t>(y0) * m_width + x0];
			const Air* bottom = top + m_width;
			const float w00 = (1.f - u) * (1.f - v);
			const float w10 = u * (1.f - v);
			const float w01 = (1.f - u) * v;
			const float w11 = u * v;
			Air& next = m_nextCells[row + x];
			next.velocity = (top[0].velocity * w00 + top[1].velocity * w10 + bottom[0].velocity * w01 + bottom[1].velocity * w11) * velocityKept;
			next.shift = (top[0].shift * w00 + top[1].shift * w10 + bottom[0].shift * w01 + bottom[1].shift * w11 + here * seconds) * shiftKept;
			fastestSq = std::max(fastestSq, glm::dot(next.velocity, next.velocity));
			furthestSq = std::max(furthestSq, glm::dot(next.shift, next.shift));
		}
	}
	return fastestSq > STILL_SPEED * STILL_SPEED || furthestSq > STILL_SHIFT * STILL_SHIFT;
}

void WindGrid::update(float seconds, const WindArea& view)
{
	if (m_awakeCount == 0 || seconds <= 0.f)
	{
		return;
	}
	seconds = std::min(seconds, MAX_STEP_SECONDS);
	const float velocityKept = std::exp(-VELOCITY_DECAY * seconds);
	const float shiftKept = std::exp(-SHIFT_DECAY * seconds);

	const CellRange viewCells = cellsWithin(view.min, view.max);
	auto inView = [&viewCells](int bx, int by) {
		return !viewCells.empty()
			&& bx >= viewCells.x0 / BLOCK_CELLS && bx <= viewCells.x1 / BLOCK_CELLS
			&& by >= viewCells.y0 / BLOCK_CELLS && by <= viewCells.y1 / BLOCK_CELLS;
	};

	// Still the blocks that left the view before their neighbors read them
	for (int by = 0; by < m_blocksHigh; ++by)
	{
		for (int bx = 0; bx < m_blocksWide; ++bx)
		{
			uint8_t& awake = m_awake[static_cast<size_t>(by) * m_blocksWide + bx];
			if (awake != 0 && !inView(bx, by))
			{
				still(bx, by);
				awake = 0;
			}
		}
	}

	std::fill(m_nextAwake.begin(), m_nextAwake.end(), static_cast<uint8_t>(0));
	for (int by = 0; by < m_blocksHigh; ++by)
	{
		for (int bx = 0; bx < m_blocksWide; ++bx)
		{
			if (m_awake[static_cast<size_t>(by) * m_blocksWide + bx] == 0
				|| !advanceBlock(bx, by, seconds, velocityKept, shiftKept))
			{
				continue;
			}
			// Air may flow into the neighboring blocks
			for (int y = std::max(by - 1, 0); y <= std::min(by + 1, m_blocksHigh - 1); ++y)
			{
				for (int x = std::max(bx - 1, 0); x <= std::min(bx + 1, m_blocksWide - 1); ++x)
				{
					m_nextAwake[static_cast<size_t>(y) * m_blocksWide + x] = inView(x, y) ? 1 : 0;
				}
			}
		}
	}

	// Still a settled block in both copies, because sleeping blocks are read but never written
	m_awakeCount = 0;
	for (int by = 0; by < m_blocksHigh; ++by)
	{
		for (int bx = 0; bx < m_blocksWide; ++bx)
		{
			const size_t block = static_cast<size_t>(by) * m_blocksWide + bx;
			if (m_awake[block] != 0 && m_nextAwake[block] == 0)
			{
				still(bx, by);
			}
			m_awakeCount += m_nextAwake[block];
		}
	}
	m_cells.swap(m_nextCells);
	m_awake.swap(m_nextAwake);
}

WindGrid::Air WindGrid::at(glm::vec2 position) const
{
	const glm::vec2 cell = position / static_cast<float>(CELL_SIZE) - 0.5f;
	if (m_awakeCount == 0 || !(cell.x > -1.f && cell.y > -1.f && cell.x < static_cast<float>(m_width) && cell.y < static_cast<float>(m_height)))
	{
		return Air();
	}
	const float x = std::clamp(cell.x, 0.f, static_cast<float>(m_width) - 1.001f);
	const float y = std::clamp(cell.y, 0.f, static_cast<float>(m_height) - 1.001f);
	const int x0 = static_cast<int>(x);
	const int y0 = static_cast<int>(y);
	const float u = x - static_cast<float>(x0);
	const float v = y - static_cast<float>(y0);
	const Air* top = &m_cells[static_cast<size_t>(y0) * m_width + x0];
	const Air* bottom = top + m_width;
	Air result;
	result.velocity = glm::mix(glm::mix(top[0].velocity, top[1].velocity, u), glm::mix(bottom[0].velocity, bottom[1].velocity, u), v);
	result.shift = glm::mix(glm::mix(top[0].shift, top[1].shift, u), glm::mix(bottom[0].shift, bottom[1].shift, u), v);
	return result;
}

void WindGrid::writeWindow(int cellX, int cellY, int width, int height, uint8_t* rgba) const
{
	std::fill_n(rgba, static_cast<size_t>(width) * static_cast<size_t>(height) * 4, static_cast<uint8_t>(128));
	if (m_awakeCount == 0)
	{
		return;
	}
	static_assert(sizeof(Air) == 4 * sizeof(float), "Air is encoded as four floats");
	const int x0 = std::max(cellX, 0);
	const int x1 = std::min(cellX + width, m_width);
	for (int y = std::max(cellY, 0); y < std::min(cellY + height, m_height); ++y)
	{
		const uint8_t* rowAwake = &m_awake[static_cast<size_t>(y / BLOCK_CELLS) * m_blocksWide];
		const Air* row = &m_cells[static_cast<size_t>(y) * m_width];
		uint8_t* texels = rgba + static_cast<size_t>(y - cellY) * width * 4;
		for (int block = x0 / BLOCK_CELLS; block * BLOCK_CELLS < x1; ++block)
		{
			if (rowAwake[block] == 0)
			{
				continue;
			}
			const int first = block * BLOCK_CELLS;
			uint8_t bytes[BLOCK_CELLS * 4];
			encodeRow(&row[first].velocity.x, bytes);
			const int from = std::max(first, x0);
			const int to = std::min(first + BLOCK_CELLS, x1);
			std::copy(bytes + (from - first) * 4, bytes + (to - first) * 4, texels + (from - cellX) * 4);
		}
	}
}
