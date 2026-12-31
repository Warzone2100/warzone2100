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

// Unit tests for the wind grid (src/windgrid.cpp).
// Build with -DWZ_BUILD_WINDGRID_TEST=ON (target: windgrid_test). Exits nonzero on failure.
// Run with --bench to time it instead.

#include "src/windgrid.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char *what)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL %s\n", what);
	}
}

static void checkNear(float actual, float expected, float tolerance, const char *what)
{
	++checks;
	if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance)
	{
		++failures;
		std::printf("FAIL %s: got %g, expected %g (tolerance %g)\n", what, actual, expected, tolerance);
	}
}

static constexpr int TILE = 128;
static const WindArea EVERYWHERE = {glm::vec2(-1e6f), glm::vec2(1e6f)};

static WindGrid makeGrid(int tiles = 64)
{
	WindGrid grid;
	grid.resize(tiles * TILE, tiles * TILE);
	return grid;
}

static void testStillAir()
{
	WindGrid grid = makeGrid();
	grid.update(1.f / 60.f, EVERYWHERE);
	check(grid.awakeBlockCount() == 0, "a new grid is asleep");
	check(glm::length(grid.at(glm::vec2(1000.f)).velocity) == 0.f, "a new grid is still");
	check(grid.cellsWide() == 128 && grid.cellsHigh() == 128, "half-tile cells");

	WindGrid empty;
	empty.addBlast(glm::vec2(100.f), 200.f, 100.f);
	empty.stirWake(glm::vec2(0.f), glm::vec2(100.f), 200.f, 100.f, 0.f, 1.f);
	empty.update(0.1f, EVERYWHERE);
	check(glm::length(empty.at(glm::vec2(100.f)).velocity) == 0.f, "a grid without a size ignores everything");
}

static void testWake()
{
	WindGrid grid = makeGrid();
	grid.stirWake(glm::vec2(3000.f, 4000.f), glm::vec2(4000.f, 4000.f), 200.f, 200.f, 150.f, 1.f);
	check(grid.at(glm::vec2(3500.f, 4000.f)).velocity.x > 100.f, "a wake moves with the object that made it");
	check(grid.at(glm::vec2(3500.f, 4090.f)).velocity.y > 20.f, "a wake moves apart on one side");
	check(grid.at(glm::vec2(3500.f, 3910.f)).velocity.y < -20.f, "a wake moves apart on the other side");
	checkNear(glm::length(grid.at(glm::vec2(3500.f, 4600.f)).velocity), 0.f, 0.f, "a wake ends at its radius");
	grid.stirWake(glm::vec2(100.f), glm::vec2(100.f), 200.f, 200.f, 150.f, 1.f);
	check(std::isfinite(grid.at(glm::vec2(100.f)).velocity.x), "a wake that went nowhere does nothing");
}

static void testOutflow()
{
	WindGrid grid = makeGrid();
	const glm::vec2 center(4096.f, 4096.f);
	grid.addBlast(center, 400.f, 200.f);
	const glm::vec2 right = grid.at(center + glm::vec2(130.f, 0.f)).velocity;
	const glm::vec2 left = grid.at(center - glm::vec2(130.f, 0.f)).velocity;
	const glm::vec2 down = grid.at(center + glm::vec2(0.f, 130.f)).velocity;
	check(right.x > 100.f && left.x < -100.f && down.y > 100.f, "a blast pushes outwards");
	checkNear(right.x, -left.x, 0.01f, "a blast is symmetric in x");
	checkNear(right.x, down.y, 0.01f, "a blast is as strong in y as in x");
	for (int i = 0; i < 100; ++i)
	{
		grid.addBlast(center, 400.f, 200.f);
	}
	checkNear(grid.at(center + glm::vec2(130.f, 0.f)).velocity.x, right.x, 0.01f, "blasts in one place don't add up");
}

/// Flies something across the grid at a frame rate, then waits
static WindGrid::Air flyAcross(float framesPerSecond)
{
	WindGrid grid = makeGrid();
	const float step = 1.f / framesPerSecond;
	const float speed = 1500.f;
	glm::vec2 position(2000.f, 4000.f);
	for (float t = 0.f; t < 1.f - step * 0.5f; t += step)
	{
		const glm::vec2 next = position + glm::vec2(speed * step, 0.f);
		grid.stirWake(position, next, 160.f, 180.f, 140.f, WindGrid::blendForTime(12.f, step));
		grid.update(step, EVERYWHERE);
		position = next;
	}
	return grid.at(glm::vec2(2900.f, 4060.f));
}

static void testFrameRate()
{
	const WindGrid::Air slow = flyAcross(30.f);
	const WindGrid::Air mid = flyAcross(60.f);
	const WindGrid::Air fast = flyAcross(240.f);
	const float size = glm::length(mid.velocity);
	check(size > 5.f, "a pass leaves air moving");
	checkNear(glm::length(slow.velocity - mid.velocity) / size, 0.f, 0.25f, "30 and 60 fps agree on the velocity");
	checkNear(glm::length(fast.velocity - mid.velocity) / size, 0.f, 0.25f, "240 and 60 fps agree on the velocity");
	const float shift = glm::length(mid.shift);
	check(shift > 5.f, "a pass carries what hangs in the air");
	checkNear(glm::length(slow.shift - mid.shift) / shift, 0.f, 0.25f, "30 and 60 fps agree on the shift");
	checkNear(glm::length(fast.shift - mid.shift) / shift, 0.f, 0.25f, "240 and 60 fps agree on the shift");
}

static void testSettles()
{
	WindGrid grid = makeGrid();
	grid.addBlast(glm::vec2(4000.f), 600.f, 400.f);
	check(grid.awakeBlockCount() > 0, "a blast wakes blocks");
	int steps = 0;
	while (grid.awakeBlockCount() > 0 && steps < 60 * 30)
	{
		grid.update(1.f / 60.f, EVERYWHERE);
		++steps;
	}
	check(grid.awakeBlockCount() == 0, "the air settles");
	check(steps > 60, "the air doesn't settle at once");
	std::vector<uint8_t> window(128 * 128 * 4);
	grid.addBlast(glm::vec2(100.f), 100.f, 0.f); // wakes a block
	grid.writeWindow(0, 0, 128, 128, window.data());
	bool still = true;
	for (uint8_t value : window)
	{
		still = still && value == 128;
	}
	check(still, "settled air is exactly still");
}

static void testHitchAndEdges()
{
	WindGrid grid = makeGrid(20);
	for (int i = 0; i < 50; ++i)
	{
		grid.addBlast(glm::vec2(0.f, 0.f), 500.f, 500.f);
		grid.addBlast(glm::vec2(20.f * TILE, 20.f * TILE), 500.f, 500.f);
		grid.addBlast(glm::vec2(-1e9f, 1e9f), 500.f, 500.f);
		grid.stirWake(glm::vec2(-900.f, 300.f), glm::vec2(30000.f, 300.f), 300.f, 500.f, 500.f, 1.f);
		grid.update(5.f, EVERYWHERE);
	}
	bool finite = true;
	for (float y = -500.f; y < 3500.f; y += 37.f)
	{
		for (float x = -500.f; x < 3500.f; x += 37.f)
		{
			const WindGrid::Air air = grid.at(glm::vec2(x, y));
			finite = finite && std::isfinite(air.velocity.x + air.velocity.y + air.shift.x + air.shift.y) && glm::length(air.velocity) < 2.f * WindGrid::WINDOW_MAX_SPEED;
		}
	}
	check(finite, "long frames and the map's edges keep the air finite");
	check(glm::length(grid.at(glm::vec2(std::nanf(""), 0.f)).velocity) == 0.f, "an invalid position has still air");
}

static void testView()
{
	WindGrid grid = makeGrid();
	grid.addBlast(glm::vec2(1000.f), 300.f, 300.f);
	grid.addBlast(glm::vec2(7000.f), 300.f, 300.f);
	grid.update(1.f / 60.f, {glm::vec2(0.f), glm::vec2(2000.f)});
	check(glm::length(grid.at(glm::vec2(1100.f, 1000.f)).velocity) > 50.f, "air in view moves on");
	check(glm::length(grid.at(glm::vec2(7100.f, 7000.f)).velocity) == 0.f, "air out of view is stilled");
}

static void testWindow()
{
	WindGrid grid = makeGrid();
	grid.addBlast(glm::vec2(4096.f), 400.f, 200.f);
	for (int i = 0; i < 10; ++i)
	{
		grid.update(1.f / 60.f, EVERYWHERE);
	}
	const int x0 = 40, y0 = 50, size = 48;
	std::vector<uint8_t> window(size * size * 4);
	grid.writeWindow(x0, y0, size, size, window.data());
	float worst = 0.f;
	for (int y = 0; y < size; ++y)
	{
		for (int x = 0; x < size; ++x)
		{
			const WindGrid::Air air = grid.at((glm::vec2(x0 + x, y0 + y) + 0.5f) * static_cast<float>(WindGrid::CELL_SIZE));
			const uint8_t *texel = &window[(y * size + x) * 4];
			worst = std::max(worst, std::abs((texel[0] - 128) / 127.f * WindGrid::WINDOW_MAX_SPEED - air.velocity.x));
			worst = std::max(worst, std::abs((texel[3] - 128) / 127.f * WindGrid::WINDOW_MAX_SHIFT - air.shift.y));
		}
	}
	checkNear(worst, 0.f, WindGrid::WINDOW_MAX_SPEED / 127.f, "a window holds the air it covers");

	std::vector<uint8_t> outside(8 * 8 * 4);
	grid.writeWindow(-100, -100, 8, 8, outside.data());
	check(outside[0] == 128 && outside.back() == 128, "a window outside the world is still");
}

static void bench()
{
	for (int fights : {1, 3, 12})
	{
		WindGrid grid = makeGrid(256);
		std::mt19937 random(3);
		std::uniform_real_distribution<float> world(2000.f, 30000.f), spread(-1500.f, 1500.f);
		std::vector<glm::vec2> centers;
		for (int i = 0; i < fights; ++i)
		{
			centers.push_back(glm::vec2(world(random), world(random)));
		}
		double total = 0.0;
		size_t awake = 0;
		const int frames = 600, warmUp = 200;
		for (int frame = 0; frame < frames; ++frame)
		{
			const auto start = std::chrono::steady_clock::now();
			for (int i = 0; i < 128; ++i)
			{
				const glm::vec2 from = centers[i % fights] + glm::vec2(spread(random), spread(random));
				grid.stirWake(from, from + glm::vec2(30.f, 10.f), 160.f, 180.f, 140.f, 0.2f);
			}
			grid.update(1.f / 60.f, EVERYWHERE);
			if (frame >= warmUp)
			{
				total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
				awake += grid.awakeBlockCount();
			}
		}
		std::printf("256x256 tiles, %2d fights, 128 wakes a frame: %.3f ms, %zu of 1024 blocks awake\n", fights,
			total / (frames - warmUp), awake / (frames - warmUp));
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && std::strcmp(argv[1], "--bench") == 0)
	{
		bench();
		return 0;
	}
	testStillAir();
	testWake();
	testOutflow();
	testFrameRate();
	testSettles();
	testHitchAndEdges();
	testView();
	testWindow();
	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
