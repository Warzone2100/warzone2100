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

// Unit tests for boundingBoxOutsideClipVolume() (lib/ivis_opengl/culling.h).
// Build with -DWZ_BUILD_CULLING_TEST=ON (target: culling_test). Exits nonzero on failure.

#include "lib/ivis_opengl/culling.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstdio>
#include <random>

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

static BoundingBox makeBox(const glm::vec3& lo, const glm::vec3& hi)
{
	return {lo, hi};
}

static bool pointInClipVolume(const glm::mat4& matrix, const glm::vec3& point)
{
	const glm::vec4 p = matrix * glm::vec4(point, 1.f);
	return p.x >= -p.w && p.x <= p.w && p.y >= -p.w && p.y <= p.w && p.z >= -p.w && p.z <= p.w;
}

// Like pie_PerspectiveGetConstrained()
static glm::mat4 cameraProjection()
{
	return glm::frustum(-320.f, 320.f, -180.f, 180.f, 330.f, 45000.f) * glm::scale(glm::mat4(1.f), glm::vec3(1.f, 1.f, -1.f));
}

// Like calculateShadowCascades()
static glm::mat4 cascadeProjection(float radius)
{
	return glm::ortho(-radius, radius, -radius, radius, -radius, radius) * glm::scale(glm::mat4(1.f), glm::vec3(1.f, 1.f, -1.f));
}

static void testEachPlane()
{
	const glm::mat4 matrix(1.f);
	CHECK(!boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(-0.5f), glm::vec3(0.5f))), "a box inside the volume was culled");
	CHECK(!boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(-9.f), glm::vec3(9.f))), "a box around the volume was culled");
	for (int axis = 0; axis < 3; axis++)
	{
		for (float side : {-1.f, 1.f})
		{
			glm::vec3 center(0.f);
			center[axis] = side * 2.f;
			CHECK(boundingBoxOutsideClipVolume(matrix, makeBox(center - 0.9f, center + 0.9f)), "a box beyond axis %d side %g was kept", axis, side);
			CHECK(!boundingBoxOutsideClipVolume(matrix, makeBox(center - 1.1f, center + 1.1f)), "a box across axis %d side %g was culled", axis, side);
		}
	}
}

// Boxes near the light have a negative z in an orthographic projection
static void testNearHalfOfCascade()
{
	const glm::mat4 matrix = cascadeProjection(1000.f);
	for (float z = -950.f; z <= 950.f; z += 100.f)
	{
		CHECK(!boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(-10.f, -10.f, z - 10.f), glm::vec3(10.f, 10.f, z + 10.f))), "a box in the cascade was culled at z %g", z);
	}
}

// A box that reaches behind the eye has corners with w <= 0
static void testBoxAcrossEyePlane()
{
	const glm::mat4 matrix = cameraProjection();
	CHECK(!boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(-5000.f), glm::vec3(5000.f))), "a box around the eye was culled");
	CHECK(!boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(-10.f, -10.f, -5000.f), glm::vec3(10.f, 10.f, 5000.f))), "a box through the eye was culled");
	CHECK(boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(-10.f, -10.f, -5000.f), glm::vec3(10.f, 10.f, -10.f))), "a box behind the eye was kept");
	CHECK(boundingBoxOutsideClipVolume(matrix, makeBox(glm::vec3(3000.f, -10.f, -500.f), glm::vec3(4000.f, 10.f, 500.f))), "a box beside the eye was kept");
}

// A box with a point in view must never be culled
static void testRandomBoxes()
{
	std::mt19937 rng(1234567);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	auto range = [&](float lo, float hi) { return lo + (hi - lo) * unit(rng); };

	int visible = 0, culled = 0, keptUnseen = 0;
	for (int n = 0; n < 20000; n++)
	{
		const glm::mat4 view = glm::rotate(glm::mat4(1.f), range(-1.57f, 0.f), glm::vec3(1.f, 0.f, 0.f)) // looking down
			* glm::rotate(glm::mat4(1.f), range(0.f, 6.28f), glm::vec3(0.f, 1.f, 0.f))
			* glm::translate(glm::mat4(1.f), glm::vec3(range(-9000.f, 9000.f), range(-5000.f, 0.f), range(-9000.f, 9000.f)));
		const glm::mat4 matrix = ((n % 2) ? cameraProjection() : cascadeProjection(range(500.f, 6000.f))) * view;
		const glm::vec3 lo(range(-9000.f, 9000.f), range(-100.f, 200.f), range(-9000.f, 9000.f));
		const glm::vec3 size(range(100.f, 2100.f), range(50.f, 700.f), range(100.f, 2100.f));

		bool seen = false;
		for (int i = 0; i < 400 && !seen; i++)
		{
			seen = pointInClipVolume(matrix, lo + size * glm::vec3(unit(rng), unit(rng), unit(rng)));
		}
		const bool outside = boundingBoxOutsideClipVolume(matrix, makeBox(lo, lo + size));
		CHECK(!(seen && outside), "box %d has a point in view but was culled", n);
		visible += seen;
		culled += outside;
		keptUnseen += !seen && !outside;
	}
	CHECK(visible > 1000 && culled > 1000, "the random boxes cover too little: %d visible, %d culled", visible, culled);
	CHECK(keptUnseen < culled / 4, "too many boxes that are out of view were kept: %d (%d culled)", keptUnseen, culled);
	std::printf("random boxes: %d visible, %d culled, %d kept with no sampled point in view\n", visible, culled, keptUnseen);
}

// A box must be kept if any point that it sweeps is in view
static void testMovedBoxes()
{
	std::mt19937 rng(7654321);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	auto range = [&](float lo, float hi) { return lo + (hi - lo) * unit(rng); };

	int visible = 0, onlyShadowVisible = 0, culled = 0, keptUnseen = 0;
	for (int n = 0; n < 20000; n++)
	{
		const glm::mat4 view = glm::rotate(glm::mat4(1.f), range(-1.57f, -0.4f), glm::vec3(1.f, 0.f, 0.f)) // looking down
			* glm::rotate(glm::mat4(1.f), range(0.f, 6.28f), glm::vec3(0.f, 1.f, 0.f))
			* glm::translate(glm::mat4(1.f), glm::vec3(range(-6000.f, 6000.f), range(-5000.f, -1000.f), range(-6000.f, 6000.f)));
		const glm::mat4 matrix = cameraProjection() * view;
		const glm::vec3 lo(range(-6000.f, 6000.f), range(-100.f, 200.f), range(-6000.f, 6000.f));
		const glm::vec3 size(range(100.f, 2100.f), range(50.f, 700.f), range(100.f, 2100.f));
		const float height = lo.y + size.y + 100.f;
		const glm::vec3 movement = glm::vec3(range(-3.f, 3.f), -1.f, range(-3.f, 3.f)) * height;

		bool boxSeen = false, seen = false;
		for (int i = 0; i < 400; i++)
		{
			const glm::vec3 point = lo + size * glm::vec3(unit(rng), unit(rng), unit(rng));
			boxSeen = boxSeen || pointInClipVolume(matrix, point);
			seen = seen || boxSeen || pointInClipVolume(matrix, point + movement * unit(rng));
		}
		const BoundingBox box = makeBox(lo, lo + size);
		const bool outside = movedBoundingBoxOutsideClipVolume(matrix, box, movement);
		CHECK(!(seen && outside), "box %d or its shadow has a point in view but was culled", n);
		CHECK(!outside || boundingBoxOutsideClipVolume(matrix, box), "box %d was culled, but it isn't without its shadow", n);
		CHECK(movedBoundingBoxOutsideClipVolume(matrix, box, glm::vec3(0.f)) == boundingBoxOutsideClipVolume(matrix, box), "box %d: not moving makes a difference", n);
		visible += seen;
		onlyShadowVisible += seen && !boxSeen;
		culled += outside;
		keptUnseen += !seen && !outside;
	}
	CHECK(visible > 1000 && onlyShadowVisible > 200 && culled > 1000, "the random boxes cover too little: %d visible, %d with only the shadow visible, %d culled", visible, onlyShadowVisible, culled);
	CHECK(keptUnseen < culled / 3, "too many boxes that are out of view were kept: %d (%d culled)", keptUnseen, culled);
	std::printf("moved boxes: %d visible (%d only by their shadow), %d culled, %d kept with no sampled point in view\n", visible, onlyShadowVisible, culled, keptUnseen);
}

int main()
{
	testEachPlane();
	testNearHalfOfCascade();
	testBoxAcrossEyePlane();
	testRandomBoxes();
	testMovedBoxes();
	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
