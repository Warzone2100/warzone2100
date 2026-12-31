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

// Unit tests for GroundView (src/groundview.h).
// Build via CMake with -DWZ_BUILD_GROUNDVIEW_TEST=ON (target: groundview_test).
// Exits nonzero on failure.

#include "src/groundview.h"

#include <wzmaplib/map.h>

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...) \
	do { \
		checks++; \
		if (!(cond)) { \
			failures++; \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__); \
			std::printf("\n"); \
		} \
	} while (0)

static constexpr int MAP_SIZE = 64;
static constexpr double MIN_HEIGHT = -TILE_UNITS;

struct TestMap
{
	std::vector<int32_t> heights;

	int32_t operator()(int32_t x, int32_t y) const
	{
		return (x >= 0 && y >= 0 && x < MAP_SIZE && y < MAP_SIZE) ? heights[x + y * MAP_SIZE] : 0;
	}
	/// The same surface as map_Height(), written differently from GroundView's
	double at(double x, double y) const
	{
		const int tx = static_cast<int>(std::floor(x / TILE_UNITS)), ty = static_cast<int>(std::floor(y / TILE_UNITS));
		const double u = x / TILE_UNITS - tx, v = y / TILE_UNITS - ty;
		const double a = (*this)(tx, ty), b = (*this)(tx + 1, ty), c = (*this)(tx, ty + 1), d = (*this)(tx + 1, ty + 1);
		const double middle = (a + b + c + d) / 4.;
		// From the center to the border through (u, v)
		const double reach = std::max(std::abs(u - 0.5), std::abs(v - 0.5)) * 2.;
		if (reach == 0.)
		{
			return middle;
		}
		const double bu = 0.5 + (u - 0.5) / reach, bv = 0.5 + (v - 0.5) / reach;
		const double border = (std::abs(u - 0.5) > std::abs(v - 0.5))
			? ((u < 0.5) ? a + (c - a) * bv : b + (d - b) * bv)
			: ((v < 0.5) ? a + (b - a) * bu : c + (d - c) * bu);
		return middle + (border - middle) * reach;
	}
};

struct Camera
{
	Vector2i target;
	glm::mat4 viewProjection;

	/// The clip space position of a point on the map
	glm::dvec4 project(double x, double y, double height) const
	{
		return glm::dmat4(viewProjection) * glm::dvec4(x - target.x, height, -(y - target.y), 1.);
	}
	bool shows(double x, double y, double height) const
	{
		const glm::dvec4 p = project(x, y, height);
		return p.w > 0. && std::abs(p.x) <= p.w && std::abs(p.y) <= p.w && std::abs(p.z) <= p.w;
	}
};

/// A camera like the game's (see drawTiles())
static Camera makeCamera(Vector2i target, float distance, float pitchDegrees, float yawDegrees, float aspect)
{
	const float scale = 1.5f;
	const glm::mat4 view =
		glm::translate(glm::mat4(1.f), glm::vec3(0.f, 0.f, distance)) *
		glm::scale(glm::mat4(1.f), glm::vec3(scale)) *
		glm::rotate(glm::mat4(1.f), glm::radians(-pitchDegrees), glm::vec3(1.f, 0.f, 0.f)) *
		glm::rotate(glm::mat4(1.f), glm::radians(yawDegrees), glm::vec3(0.f, 1.f, 0.f)) *
		glm::translate(glm::mat4(1.f), glm::vec3(0.f, -700.f, 0.f));
	const glm::mat4 projection = glm::translate(glm::mat4(1.f), glm::vec3(0.f, 168.f / 360.f, 0.f)) *
		glm::frustum(-120.f * aspect, 120.f * aspect, -120.f, 120.f, 330.f, 45000.f) * glm::scale(glm::mat4(1.f), glm::vec3(1.f, 1.f, -1.f));
	return {target, projection * view};
}

static void testRandomViews()
{
	std::mt19937 rng(2100);
	auto random = [&](double low, double high) { return std::uniform_real_distribution<double>(low, high)(rng); };
	int hits = 0, misses = 0;
	double worst = 0.;
	for (int round = 0; round < 300; ++round)
	{
		TestMap map;
		const double roughness = (round % 3 == 0) ? 0. : random(20., 255.);
		for (int i = 0; i < MAP_SIZE * MAP_SIZE; ++i)
		{
			const double wave = std::sin(i % MAP_SIZE * 0.35) * std::cos(i / MAP_SIZE * 0.27);
			map.heights.push_back(static_cast<int32_t>(std::lround(glm::clamp(250. + wave * 150. + random(-roughness, roughness) * 0.5, 0., static_cast<double>(TILE_MAX_HEIGHT)))));
		}
		const Camera camera = makeCamera(Vector2i(static_cast<int>(random(0, MAP_SIZE * TILE_UNITS)), static_cast<int>(random(0, MAP_SIZE * TILE_UNITS))),
			static_cast<float>(random(1300., 9000.)), static_cast<float>(random(2., 88.)), static_cast<float>(random(0., 360.)), static_cast<float>(random(0.5, 3.6)));
		const GroundView view(camera.viewProjection, camera.target);

		// Every point of the ground that is in view is on one of the tiles in view
		const TileRange tiles = view.tilesInView(MIN_HEIGHT, TILE_MAX_HEIGHT);
		for (int i = 0; i < 2000; ++i)
		{
			const double x = random(0., (MAP_SIZE - 1) * TILE_UNITS), y = random(0., (MAP_SIZE - 1) * TILE_UNITS);
			if (camera.shows(x, y, map.at(x, y)))
			{
				CHECK(tiles.contains(map_coord(static_cast<int>(x)), map_coord(static_cast<int>(y))), "round %d: (%.0f, %.0f) is in view, but its tile isn't in the range", round, x, y);
			}
		}

		// The ground under a screen position is the first that the line of sight meets
		const TileRange onMap = tiles.clippedTo({Vector2i(0, 0), Vector2i(MAP_SIZE - 2, MAP_SIZE - 2)});
		for (int i = 0; i < 40; ++i)
		{
			const double sx = random(-1., 1.), sy = random(-1., 1.);
			const auto ground = view.lineOfSight(sx, sy).findGround(onMap, MIN_HEIGHT, TILE_MAX_HEIGHT, map);
			const glm::dmat4 inverse = glm::inverse(glm::dmat4(camera.viewProjection));
			glm::dvec4 a = inverse * glm::dvec4(sx, sy, -1., 1.), b = inverse * glm::dvec4(sx, sy, 1., 1.);
			a /= a.w;
			b /= b.w;
			// Small steps
			const double length = glm::length(glm::dvec3(b - a));
			bool above = false, found = false;
			glm::dvec2 expected(0.);
			for (double d = 0.; d < length && !found; d += 1.)
			{
				const glm::dvec3 p = glm::dvec3(a) + glm::dvec3(b - a) * (d / length);
				if (b.y < a.y && p.y > TILE_MAX_HEIGHT + 2.)
				{
					d += std::max(0., (p.y - TILE_MAX_HEIGHT - 2.) / ((a.y - b.y) / length) - 1.);
					continue;
				}
				if (p.y < -2.)
				{
					break;
				}
				const double x = camera.target.x + p.x, y = camera.target.y - p.z;
				if (!onMap.contains(static_cast<int>(std::floor(x / TILE_UNITS)), static_cast<int>(std::floor(y / TILE_UNITS))))
				{
					above = false;
					continue;
				}
				const double gap = p.y - map.at(x, y);
				found = above && gap <= 0.;
				above = gap > 0.;
				expected = glm::dvec2(x, y);
			}
			(found ? hits : misses)++;
			if (found && ground.has_value())
			{
				const double off = glm::length(glm::dvec2(ground.value()) - expected);
				worst = std::max(worst, off);
				// A line that just touches a hill can be judged either way
				if (off > 4.)
				{
					const double x = ground->x + 0.5, y = ground->y + 0.5;
					const glm::dvec4 p = camera.project(x, y, map.at(x, y));
					CHECK(std::abs(p.x / p.w - sx) < 0.01 && std::abs(p.y / p.w - sy) < 0.01, "round %d: (%.3f, %.3f) gave (%d, %d) instead of (%.0f, %.0f)", round, sx, sy, ground->x, ground->y, expected.x, expected.y);
				}
				else
				{
					CHECK(true, " ");
				}
			}
			else if (ground.has_value() != found)
			{
				// Only by a hair: just touching a hill, or right at the border of the tiles
				const glm::dvec2 at = (found) ? expected : glm::dvec2(ground.value());
				const double border = std::min(std::min(at.x - world_coord(onMap.min.x), world_coord(onMap.max.x + 1) - at.x), std::min(at.y - world_coord(onMap.min.y), world_coord(onMap.max.y + 1) - at.y));
				const bool grazing = view.lineOfSight(sx, sy + 0.004).findGround(onMap, MIN_HEIGHT, TILE_MAX_HEIGHT, map).has_value() != view.lineOfSight(sx, sy - 0.004).findGround(onMap, MIN_HEIGHT, TILE_MAX_HEIGHT, map).has_value();
				CHECK(border < 4. || grazing, "round %d: (%.3f, %.3f) found %d instead of %d at (%.0f, %.0f)", round, sx, sy, ground.has_value(), found, at.x, at.y);
			}
		}
	}
	CHECK(hits > 3000 && misses > 300, "too few cases: %d hits, %d misses", hits, misses);
	std::printf("%d hits (largest difference %.1f units), %d misses\n", hits, worst, misses);
}

static void testStraightDown()
{
	TestMap map;
	map.heights.assign(MAP_SIZE * MAP_SIZE, 0);
	map.heights[20 + 20 * MAP_SIZE] = 400;
	const Vector2i peak(20 * TILE_UNITS, 20 * TILE_UNITS);
	const Camera camera = makeCamera(peak, 3000.f, 90.f, 0.f, 16.f / 9.f);
	const GroundView view(camera.viewProjection, camera.target);
	const TileRange tiles = view.tilesInView(MIN_HEIGHT, TILE_MAX_HEIGHT);
	const glm::dvec4 p = camera.project(peak.x, peak.y, 400.);
	const auto ground = view.lineOfSight(p.x / p.w, p.y / p.w).findGround(tiles, MIN_HEIGHT, TILE_MAX_HEIGHT, map);
	CHECK(ground.has_value() && std::abs(ground->x - peak.x) <= 1 && std::abs(ground->y - peak.y) <= 1, "the peak isn't under its screen position");
	CHECK(!view.lineOfSight(0., 0.).findGround({}, MIN_HEIGHT, TILE_MAX_HEIGHT, map).has_value(), "ground was found on an empty range");
}

static void testSky()
{
	TestMap map;
	map.heights.assign(MAP_SIZE * MAP_SIZE, 100);
	const Camera camera = makeCamera(Vector2i(4000, 4000), 5000.f, 2.f, 30.f, 16.f / 9.f);
	const GroundView view(camera.viewProjection, camera.target);
	const TileRange tiles {Vector2i(0, 0), Vector2i(MAP_SIZE - 2, MAP_SIZE - 2)};
	CHECK(!view.lineOfSight(0., 0.99).findGround(tiles, MIN_HEIGHT, TILE_MAX_HEIGHT, map).has_value(), "ground was found in the sky");
}

/// Every tile on the line of sight is visited, in order, and with the part of the line that is over it
static void testVisitTiles()
{
	const TileRange tiles {Vector2i(0, 0), Vector2i(MAP_SIZE - 1, MAP_SIZE - 1)};
	std::mt19937 rng(7);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	int visited = 0;
	for (int i = 0; i < 2000; ++i)
	{
		const Vector2i target(static_cast<int>(unit(rng) * MAP_SIZE * TILE_UNITS), static_cast<int>(unit(rng) * MAP_SIZE * TILE_UNITS));
		const Camera camera = makeCamera(target, 1000.f + 6000.f * unit(rng), 5.f + 85.f * unit(rng), 360.f * unit(rng), 16.f / 9.f);
		const SightLine line = GroundView(camera.viewProjection, camera.target).lineOfSight(2.f * unit(rng) - 1.f, 2.f * unit(rng) - 1.f);
		double last = -1.;
		bool inOrder = true, inside = true;
		line.visitTiles(tiles, MIN_HEIGHT, TILE_MAX_HEIGHT, [&](const Vector2i &tile, double enter, double leave) {
			inOrder = inOrder && enter <= leave && (last < 0. || enter == last);
			last = leave;
			for (const double t : {enter, (enter + leave) / 2., leave})
			{
				const glm::dvec3 p = line.at(t);
				inside = inside && std::abs(p.x - world_coord(tile.x) - TILE_UNITS / 2) < TILE_UNITS / 2 + 0.01
				         && std::abs(p.y - world_coord(tile.y) - TILE_UNITS / 2) < TILE_UNITS / 2 + 0.01
				         && p.z > MIN_HEIGHT - 0.01 && p.z < TILE_MAX_HEIGHT + 0.01;
			}
			++visited;
			return false;
		});
		CHECK(inOrder, "line %d skips a part between two tiles", i);
		CHECK(inside, "line %d isn't over a tile it visits", i);
		// It ends where the line leaves the map or the heights
		if (last >= 0. && last < 1.)
		{
			const glm::dvec3 p = line.at(last + 1e-6);
			CHECK(p.z < MIN_HEIGHT + 1. || p.z > TILE_MAX_HEIGHT - 1. || p.x < 1. || p.y < 1.
			      || p.x > MAP_SIZE * TILE_UNITS - 1. || p.y > MAP_SIZE * TILE_UNITS - 1., "line %d ends too early", i);
		}
	}
	CHECK(visited > 5000, "too few tiles: %d", visited);
}

int main()
{
	testVisitTiles();
	testRandomViews();
	testStraightDown();
	testSky();
	std::printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
