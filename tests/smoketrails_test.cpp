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

// Unit tests for smoke trails (src/smoketrails.cpp).
// Build with -DWZ_BUILD_SMOKETRAILS_TEST=ON (target: smoketrails_test). Exits nonzero on failure.

#include "src/smoketrails.h"

#include <cmath>
#include <cstdio>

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

static const SmokeTrailStyle STYLE = {1.5f, 0.08f, 6.f, 30.f, 1.f};
static const SmokeTrails::DropToGround ABOVE_GROUND = [](const glm::vec3 &position) { return position.y; };
static const glm::vec2 EVERYWHERE(1e9f);
static const SmokeTrails::AirVelocity STILL = [](const glm::vec3 &, float) { return glm::vec2(0.f); };

/// Flies a projectile along +x at 1500 units per second for `flight` seconds, then waits for `after` seconds
static SmokeTrails fly(float framesPerSecond, float flight, float after, const SmokeTrails::AirVelocity &air = STILL)
{
	SmokeTrails trails;
	const float step = 1.f / framesPerSecond;
	const int flightFrames = static_cast<int>(std::lround(flight * framesPerSecond));
	const int afterFrames = static_cast<int>(std::lround(after * framesPerSecond));
	for (int i = 0; i <= flightFrames + afterFrames; ++i)
	{
		trails.update(step, -EVERYWHERE, EVERYWHERE, air, ABOVE_GROUND);
		if (i <= flightFrames)
		{
			trails.extend(7, STYLE, glm::vec3(1500.f * i * step, 200.f, 1000.f), 200.f);
		}
	}
	return trails;
}

static void testFlight()
{
	for (float fps : {10.f, 30.f, 60.f, 240.f})
	{
		const SmokeTrails trails = fly(fps, 1.f, 0.f);
		check(trails.trails().size() == 1, "one projectile has one trail");
		const SmokeTrails::Trail &trail = trails.trails()[0];
		check(trail.attached, "a trail is attached while its projectile flies");
		check(std::abs(trail.newest().position.x - 1500.f) < 1.f, "the newest point is at the projectile");
		check(trail.points[0].position.x < 60.f, "the oldest point is where the flight began");
		check(trail.count > 6 && trail.count <= SmokeTrails::Trail::MAX_POINTS, "the number of points matches the spacing");
		check(std::abs(trail.newest().along - 1500.f) < 30.f, "the length matches the distance flown");
		bool inOrder = true;
		for (size_t i = 1; i < trail.count; ++i)
		{
			inOrder = inOrder && trail.points[i].age <= trail.points[i - 1].age && trail.points[i].along >= trail.points[i - 1].along;
		}
		check(inOrder, "the points are oldest first");
	}
}

static void testLongFlight()
{
	const SmokeTrails trails = fly(60.f, 6.f, 0.f);
	const SmokeTrails::Trail &trail = trails.trails()[0];
	check(trail.count <= SmokeTrails::Trail::MAX_POINTS, "a long flight stays within MAX_POINTS");
	check(trail.agedBy(trail.points[0]) > 0.95f, "the oldest point of a long flight has reached the end of its life");
	check(trail.points[0].position.x > 1500.f * 3.f, "a long flight drops old smoke");
}

static void testFades()
{
	const SmokeTrails landed = fly(60.f, 1.f, 0.5f);
	check(landed.trails().size() == 1 && !landed.trails()[0].attached, "a trail outlives its projectile");
	const SmokeTrails::Trail &trail = landed.trails()[0];
	check(trail.agedBy(trail.points[0]) > trail.agedBy(trail.newest()), "the far end is older");
	bool dropsFollow = true;
	for (size_t i = 0; i < trail.count; ++i)
	{
		dropsFollow = dropsFollow && std::abs(trail.points[i].drop - trail.points[i].position.y) < 4.f;
	}
	check(dropsFollow, "each point's distance to the ground stays up to date");
	check(fly(60.f, 1.f, 1.7f).trails().empty(), "a trail fades out eventually");
}

static void testWind()
{
	const SmokeTrails still = fly(60.f, 1.f, 0.5f);
	const SmokeTrails windy = fly(60.f, 1.f, 0.5f, [](const glm::vec3 &, float) { return glm::vec2(0.f, 100.f); });
	const float moved = windy.trails()[0].newest().position.z - still.trails()[0].newest().position.z;
	check(moved > 40.f && moved < 60.f, "smoke moves with the air");
}

static void testOutOfView()
{
	const auto wind = [](const glm::vec3 &, float) { return glm::vec2(0.f, 100.f); };
	SmokeTrails trails = fly(60.f, 1.f, 0.f);
	const SmokeTrails before = trails;
	// The view ends at half of the trail
	trails.update(0.1f, glm::vec2(-1e9f), glm::vec2(750.f, 1e9f), wind, ABOVE_GROUND);
	bool moved = true, aged = true;
	for (size_t i = 0; i + 1 < trails.trails()[0].count; ++i)
	{
		const SmokeTrails::Point &was = before.trails()[0].points[i];
		const SmokeTrails::Point &is = trails.trails()[0].points[i];
		moved = moved && (is.position != was.position) == (was.position.x <= 750.f);
		aged = aged && is.age > was.age;
	}
	check(moved, "only smoke in view moves");
	check(aged, "smoke out of view still ages");
}

static void testTearing()
{
	SmokeTrails trails = fly(60.f, 1.f, 0.1f);
	const SmokeTrails whole = trails;
	const glm::vec3 center = trails.trails()[0].points[trails.trails()[0].count / 2].position;
	std::vector<SmokeTrails::Torn> torn;
	trails.tear(center + glm::vec3(0.f, 0.f, 5000.f), 300.f, torn);
	check(torn.empty(), "a distant blast tears nothing");
	trails.tear(center, 300.f, torn);
	check(!torn.empty(), "a blast tears a trail next to it");
	bool within = true;
	for (const SmokeTrails::Torn &piece : torn)
	{
		within = within && glm::distance(piece.from, center) < 600.f && piece.opacity > 0.f && piece.radius > 0.f;
	}
	check(within, "a blast only tears smoke near it");
	const size_t pieces = torn.size();
	trails.tear(center, 300.f, torn);
	check(torn.size() == pieces, "the same smoke isn't torn away twice");
	check(trails.trails()[0].points[trails.trails()[0].count / 2].torn == 0.f, "smoke isn't torn right away");
	for (int i = 0; i < 20; ++i)
	{
		trails.update(1.f / 60.f, -EVERYWHERE, EVERYWHERE, STILL, ABOVE_GROUND);
	}
	const SmokeTrails::Trail &trail = trails.trails()[0];
	float most = 0.f;
	for (size_t i = 0; i < trail.count; ++i)
	{
		most = std::max(most, trail.points[i].torn);
	}
	check(most > 0.99f, "a torn trail has a gap");
	check(trail.newest().torn < 0.01f && trail.points[0].torn < 0.01f, "both ends of a torn trail stay intact");
	check(trails.trails().size() == whole.trails().size(), "tearing doesn't add trails");

	SmokeTrails flying = fly(60.f, 1.f, 0.f);
	flying.tear(flying.trails()[0].newest().position, 200.f, torn);
	check(flying.trails()[0].attached && flying.trails()[0].newest().tearing == 0.f, "a projectile that flies through a blast keeps its trail");
}

static void testCrossing()
{
	const SmokeTrails whole = fly(60.f, 1.f, 0.1f);
	const glm::vec3 middle = whole.trails()[0].points[whole.trails()[0].count / 2].position + glm::vec3(50.f, 0.f, 0.f);
	const auto cross = [&](SmokeTrails &trails, const glm::vec3 &offset, const glm::vec3 &direction, uint32_t source = 9) {
		std::vector<SmokeTrails::Torn> torn;
		for (int step = -10; step < 10; ++step)
		{
			trails.flyThrough({{source, middle + offset + direction * (step * 25.f), middle + offset + direction * ((step + 1) * 25.f), 12.f}}, torn);
		}
		return torn.size();
	};
	const auto mostTearing = [](const SmokeTrails &trails) {
		float most = 0.f;
		for (size_t i = 0; i < trails.trails()[0].count; ++i)
		{
			most = std::max(most, trails.trails()[0].points[i].tearing);
		}
		return most;
	};
	const glm::vec3 across(0.f, 0.f, 1.f);
	SmokeTrails cut = whole;
	check(cross(cut, glm::vec3(0.f), across) == 1, "a flight across a trail cuts it once");
	check(mostTearing(cut) == 1.f && cut.trails()[0].count > whole.trails()[0].count, "a cut adds points");
	check(cross(cut, glm::vec3(0.f), across, 10) == 0, "a cut isn't cut again in the same place");
	bool inOrder = true;
	for (size_t i = 1; i < cut.trails()[0].count; ++i)
	{
		inOrder = inOrder && cut.trails()[0].points[i].along >= cut.trails()[0].points[i - 1].along && cut.trails()[0].points[i].age <= cut.trails()[0].points[i - 1].age;
	}
	check(inOrder, "the points of a cut trail are oldest first");
	const float before = cut.trails()[0].points[cut.trails()[0].count / 2].position.z;
	for (int i = 0; i < 20; ++i)
	{
		cut.update(1.f / 60.f, -EVERYWHERE, EVERYWHERE, STILL, ABOVE_GROUND);
	}
	check(cut.trails()[0].points[cut.trails()[0].count / 2].position.z > before + 10.f, "the flight pulls smoke along");

	SmokeTrails above = whole;
	check(cross(above, glm::vec3(0.f, 200.f, 0.f), across) == 0 && mostTearing(above) == 0.f, "a flight far above a trail does nothing");
	SmokeTrails own = whole;
	check(cross(own, glm::vec3(0.f), across, own.trails()[0].source) == 0 && mostTearing(own) == 0.f, "a projectile doesn't cut its own trail");
	SmokeTrails same = whole;
	check(cross(same, glm::vec3(0.f, 10.f, 0.f), glm::vec3(1.f, 0.f, 0.f)) == 0 && mostTearing(same) == 0.f, "a flight in the same direction does nothing");
	SmokeTrails headOn = whole;
	check(cross(headOn, glm::vec3(0.f, 10.f, 0.f), glm::vec3(-1.f, 0.f, 0.f)) == 0, "a flight in the opposite direction doesn't cut");
	check(mostTearing(headOn) > 0.1f && mostTearing(headOn) < 0.5f, "a flight in the opposite direction frays");

	SmokeTrails hovered = whole;
	std::vector<SmokeTrails::Torn> torn;
	hovered.flyThrough({{9, middle, middle, 40.f}}, torn);
	hovered.update(1.f / 60.f, -EVERYWHERE, EVERYWHERE, STILL, ABOVE_GROUND);
	bool finite = torn.empty();
	for (size_t i = 0; i < hovered.trails()[0].count; ++i)
	{
		finite = finite && std::isfinite(glm::length(hovered.trails()[0].points[i].position));
	}
	check(finite && mostTearing(hovered) == 0.f, "something that doesn't move does nothing");

	SmokeTrails busy = whole;
	for (int i = 0; i < 40; ++i)
	{
		cross(busy, glm::vec3((i * 37 % 20 - 10) * 60.f, 0.f, 0.f), across, 100 + i);
	}
	check(busy.trails()[0].count <= SmokeTrails::Trail::MAX_POINTS, "many cuts stay within MAX_POINTS");

	// After long frames, trails have long segments
	SmokeTrails sparse;
	for (int i = 0; i < 4; ++i)
	{
		const glm::vec3 position(i * 1200.f, 100.f, 0.f);
		sparse.extend(1, STYLE, position, position.y);
		sparse.update(1.f, -EVERYWHERE, EVERYWHERE, STILL, ABOVE_GROUND);
	}
	torn.clear();
	sparse.flyThrough({{9, glm::vec3(3400.f, 100.f, -15.f), glm::vec3(3400.f, 100.f, 15.f), 12.f}}, torn);
	check(torn.size() == 1, "a flight cuts a long segment far from its middle once");
}

static void testMany()
{
	SmokeTrails trails;
	for (int frame = 0; frame < 400; ++frame)
	{
		trails.update(1.f / 60.f, -EVERYWHERE, EVERYWHERE, STILL, ABOVE_GROUND);
		for (uint32_t i = 0; i < 40; ++i)
		{
			// Each flies for a second before another replaces it
			const uint32_t flight = (frame + i * 7) / 60;
			trails.extend(i + flight * 1000, STYLE, glm::vec3(frame * 10.f, 100.f, i * 50.f), 100.f);
		}
	}
	trails.update(0.f, -EVERYWHERE, EVERYWHERE, STILL, ABOVE_GROUND); // detaches the ones that ended in the last frame
	size_t attached = 0;
	for (const SmokeTrails::Trail &trail : trails.trails())
	{
		attached += trail.attached ? 1 : 0;
		check(trail.count >= 2, "a trail has two ends");
	}
	check(attached == 40, "each flight has its own trail");
	check(trails.trails().size() <= 40 * 4, "finished trails are removed");
}

int main()
{
	testFlight();
	testLongFlight();
	testFades();
	testWind();
	testOutOfView();
	testTearing();
	testCrossing();
	testMany();
	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
