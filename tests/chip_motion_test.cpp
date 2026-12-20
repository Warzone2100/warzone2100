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

// Unit tests for the closed-form debris chip motion (src/chip_motion.cpp).
// It must match a stepped simulation of the same bounce rule, come to rest without jumps,
// and stay finite at the edges.
// Build with -DWZ_BUILD_CHIP_MOTION_TEST=ON (target: chip_motion_test). Exits nonzero on failure.

#include "src/chip_motion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char *what, double value)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL: %s (%g)\n", what, value);
	}
}

// The same rule in small steps: bounce off the plane through the landing point, then slide to rest
static glm::dvec3 stepped(const ChipPath& p, double age)
{
	const glm::vec3 landing = p.p0 + p.v0 * p.t1 - glm::vec3(0.f, 0.5f * CHIP_GRAVITY * p.t1 * p.t1, 0.f);
	auto plane = [&](double x, double z) { return (landing.y - p.radius) + p.slope.x * (x - landing.x) + p.slope.y * (z - landing.z); };
	glm::dvec3 x = p.p0, v = p.v0;
	const double dt = 2e-6;
	int hops = 0;
	bool rest = false;
	for (double t = 0.0; t < age; t += dt)
	{
		if (rest)
		{
			// Slide on, slowing at a constant rate
			const double speed = std::sqrt(v.x * v.x + v.z * v.z);
			if (speed > 0.0)
			{
				const double slower = std::max(0.0, speed - CHIP_SKID_DECELERATION * dt);
				v.x *= slower / speed;
				v.z *= slower / speed;
			}
			x.x += v.x * dt;
			x.z += v.z * dt;
			x.y = plane(x.x, x.z) + p.radius;
			continue;
		}
		v.y -= CHIP_GRAVITY * dt;
		x += v * dt;
		const double relative = v.y - p.slope.x * v.x - p.slope.y * v.z;
		if (t > p.t1 * 0.5 && x.y - plane(x.x, x.z) < p.radius && relative < 0.0)
		{
			const double u = -relative;
			++hops;
			if (hops > p.maxHops || p.restitution * u < CHIP_REST_SPEED)
			{
				rest = true;
				x.y = plane(x.x, x.z) + p.radius;
				v.x *= p.retention;
				v.z *= p.retention;
			}
			else
			{
				v.x *= p.retention;
				v.z *= p.retention;
				v.y = p.restitution * u + p.slope.x * v.x + p.slope.y * v.z;
			}
		}
	}
	return x;
}

int main()
{
	std::mt19937 rng(3);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	auto flat = [](float, float) { return 0.f; };

	double worst = 0.0, worstStep = 0.0;
	for (int trial = 0; trial < 120; ++trial)
	{
		ChipPath p;
		p.slope = {unit(rng) * 0.6f - 0.3f, unit(rng) * 0.6f - 0.3f};
		p.restitution = 0.25f + unit(rng) * 0.35f;
		p.retention = 0.4f + unit(rng) * 0.4f;
		p.radius = 4.f;
		p.restRadius = 4.f;
		p.spin = 5.f;
		p.p0 = {0.f, 30.f, 0.f};
		p.v0 = {unit(rng) * 400.f - 200.f, 150.f + unit(rng) * 230.f, unit(rng) * 400.f - 200.f};
		check(chipSolveLanding(p.p0, p.v0, p.radius, CHIP_GRAVITY, flat, p.t1), "landing solved", 0.0);
		for (double age : {0.2, p.t1 + 0.03, p.t1 + 0.2, p.t1 + 0.45, p.t1 + 0.8, p.t1 + 2.0})
		{
			const ChipPose pose = chipMotion(p, static_cast<float>(age));
			const double d = glm::length(glm::dvec3(pose.position) - stepped(p, age));
			worst = std::max(worst, d);
		}
		// The contact times are when the chip is down on the ground plane, and it is up between them
		float contacts[8];
		const int contactCount = chipContactTimes(p, contacts, 8);
		check(contactCount >= 1 && contactCount <= p.maxHops + 1, "contact count", contactCount);
		check(std::fabs(contacts[0] - p.t1) < 1e-6f, "the first contact is the landing", contacts[0] - p.t1);
		const glm::vec3 landing = p.p0 + p.v0 * p.t1 - glm::vec3(0.f, 0.5f * CHIP_GRAVITY * p.t1 * p.t1, 0.f);
		auto aboveGround = [&](float age) {
			const glm::vec3 at = chipMotion(p, age).position;
			const float plane = (landing.y - p.radius) + glm::dot(p.slope, glm::vec2(at.x - landing.x, at.z - landing.z));
			return at.y - plane - p.radius;
		};
		for (int k = 0; k < std::min(contactCount, 8); ++k)
		{
			check(std::fabs(aboveGround(contacts[k])) < 0.05f, "down on the ground at each contact (units)", aboveGround(contacts[k]));
			if (k > 0)
			{
				check(contacts[k] > contacts[k - 1], "contacts in order", contacts[k] - contacts[k - 1]);
				check(aboveGround(0.5f * (contacts[k - 1] + contacts[k])) > 0.f, "up between contacts", aboveGround(0.5f * (contacts[k - 1] + contacts[k])));
			}
		}
		check(chipMotion(p, contacts[std::min(contactCount, 8) - 1] + 0.001f).settle == 1.f, "settled after the last contact", 0.0);

		// No jump in height when it comes to rest, even with a resting height below the bounding radius
		ChipPath q = p;
		q.restRadius = 1.5f;
		for (float a = q.t1; a < q.t1 + 2.f; a += 0.001f)
		{
			worstStep = std::max(worstStep, static_cast<double>(std::fabs(chipMotion(q, a + 0.001f).position.y - chipMotion(q, a).position.y)));
		}
	}
	check(worst < 0.05, "matches the stepped simulation (units)", worst);
	check(worstStep < 0.5, "no height jump over 1 ms (units)", worstStep);

	// Edges: grazing (no upward speed), the bounciest allowed, a launch that never comes down to the ground
	ChipPath z;
	z.p0 = {0.f, 10.f, 0.f};
	z.v0 = {50.f, 0.f, 0.f};
	check(chipSolveLanding(z.p0, z.v0, z.radius, CHIP_GRAVITY, flat, z.t1), "grazing landing solved", 0.0);
	z.restitution = 0.8f;
	z.v0 = {0.f, 400.f, 0.f};
	chipSolveLanding(z.p0, z.v0, z.radius, CHIP_GRAVITY, flat, z.t1);
	bool finite = true;
	for (float a = 0.f; a < 5.f; a += 0.01f)
	{
		const ChipPose pose = chipMotion(z, a);
		finite = finite && std::isfinite(pose.position.x) && std::isfinite(pose.position.y) && std::isfinite(pose.angle);
	}
	check(finite, "finite at the edges", 0.0);
	float t1 = 0.f;
	check(!chipSolveLanding(glm::vec3(0.f, -50.f, 0.f), glm::vec3(0.f, 10.f, 0.f), 4.f, 800.f, flat, t1), "below the ground: no landing", 0.0);

	// The slope at the edge of the map: heights are only known on it, and what lands there stays near the ground
	const glm::vec2 lo(0.f, -1000.f), hi(1000.f, 0.f);
	auto onMap = [&](float x, float z) {
		return (x < lo.x || x > hi.x || z < lo.y || z > hi.y) ? -100000.f : 100.f + 0.25f * x - 0.5f * z;
	};
	for (const glm::vec2& at : {glm::vec2(500.f, -500.f), glm::vec2(0.f, 0.f), glm::vec2(1000.f, -1000.f), glm::vec2(3.f, -500.f), glm::vec2(500.f, -995.f), glm::vec2(-5.f, 5.f)})
	{
		const glm::vec2 slope = chipGroundSlope(onMap, at.x, at.y, lo, hi);
		check(std::fabs(slope.x - 0.25f) < 1e-3f && std::fabs(slope.y + 0.5f) < 1e-3f, "slope at the edge of the map", slope.x);
	}
	ChipPath edge;
	edge.p0 = {900.f, 400.f, -500.f};
	edge.v0 = {96.f, 100.f, 0.f};
	check(chipSolveLanding(edge.p0, edge.v0, edge.radius, CHIP_GRAVITY, [](float x, float) { return (x > 1000.f) ? -100000.f : 100.f; }, edge.t1), "landing by the edge solved", 0.0);
	edge.slope = chipGroundSlope([](float x, float) { return (x > 1000.f) ? -100000.f : 100.f; }, edge.p0.x + edge.v0.x * edge.t1, edge.p0.z, lo, hi);
	const float restHeight = chipMotion(edge, edge.t1 + 5.f).position.y;
	check(std::fabs(restHeight - 100.f) < 10.f, "rests by the edge at the ground's height", restHeight);

	// Thrown into a hillside higher than it flies: the solver gives up there, following it finds where they meet
	auto hill = [](float x, float) { return (x > 50.f) ? 2.f * (x - 50.f) : 0.f; };
	const glm::vec3 from(0.f, 10.f, 0.f), at(200.f, 100.f, 0.f);
	check(!chipSolveLanding(from, at, 4.f, CHIP_GRAVITY, hill, t1), "no landing solved on a hillside", 0.0);
	check(chipFollowToLanding(from, at, 4.f, CHIP_GRAVITY, hill, t1), "a hillside is met", 0.0);
	const float above = from.y + at.y * t1 - 0.5f * CHIP_GRAVITY * t1 * t1 - 4.f - hill(from.x + at.x * t1, 0.f);
	check(std::fabs(above) < 0.1f, "on the hillside when they meet", above);
	check(!chipFollowToLanding(from, at, 4.f, CHIP_GRAVITY, [](float, float) { return -100000.f; }, t1), "no ground off the map", 0.0);

	std::printf("%d checks, %d failures (worst %.4f units, largest step %.3f)\n", checks, failures, worst, worstStep);
	return failures == 0 ? 0 : 1;
}
