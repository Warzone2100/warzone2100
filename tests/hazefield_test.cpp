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

// Unit tests for the battle haze (src/hazefield.cpp).
// Build with -DWZ_BUILD_HAZEFIELD_TEST=ON (target: hazefield_test). Exits nonzero on failure.
// Run with --bench to time it instead.

#include "src/hazefield.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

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

static float total(const HazeField &field, int width, int height)
{
	float sum = 0.f;
	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			sum += field.at(x, y).density();
		}
	}
	return sum;
}

static void run(HazeField &field, float seconds, float framesPerSecond)
{
	const int frames = static_cast<int>(std::lround(seconds * framesPerSecond));
	for (int i = 0; i < frames; ++i)
	{
		field.update(1.f / framesPerSecond);
	}
}

static void testAdd()
{
	HazeField field;
	field.resize(40, 30);
	check(!field.any(), "a new field is clear");
	field.add(glm::vec2(20.f, 15.f), 3.f, {0.3f, 0.1f});
	check(field.any(), "adding makes haze");
	check(field.at(19, 14).density() > field.at(17, 14).density(), "haze is densest in the middle");
	check(field.at(10, 14).density() == 0.f, "there is no haze far away");
	for (int i = 0; i < 500; ++i)
	{
		field.add(glm::vec2(20.f, 15.f), 3.f, {0.3f, 0.1f});
	}
	check(field.at(19, 14).density() <= 1.0001f, "the density never exceeds 1");

	HazeField limited;
	limited.resize(40, 30);
	for (int i = 0; i < 200; ++i)
	{
		limited.add(glm::vec2(19.5f, 14.5f), 3.f, {0.1f, 0.05f}, 0.4f);
	}
	check(limited.at(19, 14).density() > 0.35f && limited.at(19, 14).density() <= 0.4001f, "adding stops at the limit");
	limited.add(glm::vec2(19.5f, 14.5f), 3.f, {0.5f, 0.f});
	const float thick = limited.at(19, 14).density();
	limited.add(glm::vec2(19.5f, 14.5f), 3.f, {0.1f, 0.05f}, 0.4f);
	check(thick > 0.6f && limited.at(19, 14).density() == thick, "adding doesn't reduce haze that is over the limit");
	field.add(glm::vec2(-1.f, -1.f), 4.f, {0.5f, 0.f});
	field.add(glm::vec2(41.f, 31.f), 4.f, {0.5f, 0.f});
	field.add(glm::vec2(-500.f, 3000.f), 4.f, {0.5f, 0.f});
	check(field.at(-1, 0).density() == 0.f && field.at(40, 0).density() == 0.f, "there is no haze outside the map");
}

static void testClears()
{
	HazeField field;
	field.resize(40, 30);
	field.add(glm::vec2(20.f, 15.f), 3.f, {0.5f, 0.f});
	const float before = total(field, 40, 30);
	const float middle = field.at(19, 14).smoke;
	run(field, 28.f, 60.f);
	const float after = total(field, 40, 30);
	check(after > before * 0.35f && after < before * 0.65f, "half of the haze clears in its half life");
	check(field.at(19, 14).smoke < middle * 0.5f, "haze spreads");
	check(std::abs(field.at(18, 14).smoke - field.at(21, 15).smoke) < 0.02f, "haze spreads evenly");
	run(field, 600.f, 30.f);
	check(!field.any(), "all haze clears eventually");
	check(total(field, 40, 30) == 0.f, "a cleared field holds nothing");
}

static void testFrameRate()
{
	float results[2];
	const float rates[2] = {12.f, 240.f};
	for (int i = 0; i < 2; ++i)
	{
		HazeField field;
		field.resize(64, 64);
		field.add(glm::vec2(30.f, 30.f), 4.f, {0.5f, 0.3f});
		run(field, 10.f, rates[i]);
		results[i] = total(field, 64, 64);
	}
	check(std::abs(results[0] - results[1]) < results[0] * 0.05f, "the frame rate makes no difference");
}

/// Rows without haze are skipped, which must not affect the others
static void testSkippedRows()
{
	HazeField alone, together;
	for (HazeField *field : {&alone, &together})
	{
		field->resize(40, 60);
		field->add(glm::vec2(20.f, 20.f), 3.f, {0.5f, 0.2f});
	}
	together.add(glm::vec2(10.f, 59.f), 3.f, {0.5f, 0.2f});
	together.add(glm::vec2(10.f, 0.f), 2.f, {0.5f, 0.2f});
	run(alone, 12.f, 60.f);
	run(together, 12.f, 60.f);
	float worst = 0.f;
	for (int x = 0; x < 40; ++x)
	{
		worst = std::max(worst, std::abs(alone.at(x, 20).density() - together.at(x, 20).density()));
	}
	check(worst < 0.002f, "haze elsewhere makes no difference");
	const float up = alone.at(20, 15).density();
	const float down = alone.at(20, 24).density();
	check(up > 0.f && std::abs(up - down) < 0.25f * up, "haze spreads into empty rows in both directions");

	// All haze has to be within the columns that its row reports
	bool holds = true;
	for (int y = 0; y < 60; ++y)
	{
		const HazeField::Span columns = together.columns(y);
		for (int x = 0; x < 40; ++x)
		{
			holds = holds && (together.at(x, y).density() == 0.f || (x >= columns.first && x <= columns.last));
		}
	}
	check(holds, "all haze is within the columns of its row");
	check(alone.columns(20).first > 5 && alone.columns(20).last < 35, "the columns are no wider than needed");
	check(alone.columns(59).empty() && alone.columns(-1).empty() && alone.columns(60).empty(), "rows without haze have no columns");
	run(together, 900.f, 30.f);
	check(!together.any() && total(together, 40, 60) == 0.f, "haze clears at the edges of the map");
}

static void bench()
{
	HazeField field;
	field.resize(256, 256);
	constexpr int FRAMES = 2000;
	double micros = 0.0;
	for (int i = 0; i < FRAMES; ++i)
	{
		field.add(glm::vec2(100 + i % 50, 120), 3.f, {0.05f, 0.05f});
		const auto start = std::chrono::steady_clock::now();
		field.update(1.f / 60.f);
		micros += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
	}
	std::printf("256x256 tiles at 60 frames per second: %.1f us per frame\n", micros / FRAMES);
}

int main(int argc, char **argv)
{
	if (argc > 1 && std::strcmp(argv[1], "--bench") == 0)
	{
		bench();
		return 0;
	}
	testAdd();
	testClears();
	testFrameRate();
	testSkippedRows();
	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
