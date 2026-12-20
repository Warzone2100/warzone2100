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
/** @file chip_motion.h
 * Closed-form motion of a debris chip: ballistic flight to a solved first landing,
 * then hops of shrinking height on a ground plane, then a short slide to rest.
 * The vertex shader evaluates the same function.
 *
 * Render space: +Y is up, the ground is XZ.
 */

#ifndef __INCLUDED_SRC_CHIP_MOTION_H__
#define __INCLUDED_SRC_CHIP_MOTION_H__

#include "lib/framework/vector.h" // sets the GLM configuration before any GLM header
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/geometric.hpp>
#include <functional>

/// The chip shader uses the same values
constexpr float CHIP_GRAVITY = 800.f;           ///< Downward acceleration (units/s^2)
constexpr float CHIP_REST_SPEED = 25.f;         ///< Bounces slower than this end in rest
constexpr float CHIP_SKID_DECELERATION = 600.f; ///< How fast the slide after the last bounce slows (units/s^2)
constexpr float CHIP_SPIN_RETENTION = 0.6f;     ///< Fraction of the spin rate kept at each bounce

/// What the spawn solve fixes for a chip's whole life
struct ChipPath
{
	glm::vec3 p0 = glm::vec3(0.f);    ///< Spawn position
	glm::vec3 v0 = glm::vec3(0.f);    ///< Launch velocity
	float t1 = 0.f;                   ///< Time of the first landing (s)
	glm::vec2 slope = glm::vec2(0.f); ///< Ground height gradient at the landing point, along x and z
	float restitution = 0.4f;         ///< Fraction of the ground-relative vertical speed kept at each bounce
	float retention = 0.6f;           ///< Fraction of the horizontal speed kept at each bounce
	float spin = 0.f;                 ///< Initial spin rate (rad/s)
	float radius = 1.f;               ///< Height of the center above the ground while bouncing
	float restRadius = 1.f;           ///< Height of the center above the ground at rest (half the thickness)
	int maxHops = 3;                  ///< Bounces before rest, at most
};

struct ChipPose
{
	glm::vec3 position;
	float angle;  ///< Tumble angle about the chip's spin axis (rad)
	float settle; ///< 0 while tumbling, rising to 1 over the last hop as the chip turns to lie flat
	bool landed;
};

ChipPose chipMotion(const ChipPath& path, float age);

/// The ground's gradient at a point, along x and z, from its heights a little to each side.
/// The points it samples stay between `lo` and `hi`, the edges of the map, where the height is known.
glm::vec2 chipGroundSlope(const std::function<float(float x, float z)>& groundHeight, float x, float z, const glm::vec2& lo, const glm::vec2& hi);

/// The times (since launch) the chip meets the ground: its first landing, then the end of each hop.
/// Writes at most `capacity` of them to `times` and returns how many there are.
int chipContactTimes(const ChipPath& path, float *times, int capacity);

/// Solves the first landing of a chip launched from p0 at v0, against the ground at the landing point.
/// Returns false if the trajectory never comes down to the ground there.
bool chipSolveLanding(const glm::vec3& p0, const glm::vec3& v0, float radius, float gravity,
                      const std::function<float (float x, float z)>& groundHeight, float& t1);

/// Follows a path until it first meets the ground. Slower than chipSolveLanding, but also finds where one meets a hillside
/// higher than it ever flies. Returns false if it meets no ground within a few seconds.
bool chipFollowToLanding(const glm::vec3& p0, const glm::vec3& v0, float radius, float gravity,
                         const std::function<float (float x, float z)>& groundHeight, float& t1);

#endif // __INCLUDED_SRC_CHIP_MOTION_H__
