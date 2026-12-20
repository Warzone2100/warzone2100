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

#include "chip_motion.h"

#include <algorithm>
#include <cmath>

/// The hops after the first landing
struct HopSchedule
{
	float e;       ///< restitution
	float u1;      ///< impact speed relative to the ground plane
	float a;       ///< 2 * u1 / g, the first hop's duration divided by e
	int hops;
	float hopsEnd; ///< time after the first landing when the last hop ends
};

static HopSchedule hopSchedule(const ChipPath& path)
{
	const float g = CHIP_GRAVITY;
	HopSchedule h;
	h.e = std::clamp(path.restitution, 0.05f, 0.8f);
	const glm::vec3 v1 = path.v0 - glm::vec3(0.f, g * path.t1, 0.f);
	h.u1 = -(v1.y - glm::dot(path.slope, glm::vec2(v1.x, v1.z)));
	h.a = 2.f * std::max(h.u1, 0.f) / g;
	h.hops = (h.u1 > CHIP_REST_SPEED)
		? std::min(path.maxHops, static_cast<int>(std::floor(std::log(CHIP_REST_SPEED / h.u1) / std::log(h.e))))
		: 0;
	h.hopsEnd = h.a * h.e * (1.f - std::pow(h.e, static_cast<float>(h.hops))) / (1.f - h.e);
	return h;
}

int chipContactTimes(const ChipPath& path, float *times, int capacity)
{
	const HopSchedule h = hopSchedule(path);
	for (int k = 0; k <= h.hops && k < capacity; ++k)
	{
		times[k] = path.t1 + h.a * h.e * (1.f - std::pow(h.e, static_cast<float>(k))) / (1.f - h.e);
	}
	return h.hops + 1;
}

// Each hop is an ordinary ballistic arc in the height above the ground plane, whatever the slope,
// because the horizontal velocity is constant within a hop.
// With a constant restitution e the hop times form a geometric series,
// so the hop at a given time follows from one logarithm.
ChipPose chipMotion(const ChipPath& path, float age)
{
	const float g = CHIP_GRAVITY;
	if (age < path.t1)
	{
		const glm::vec3 pos = path.p0 + path.v0 * age - glm::vec3(0.f, 0.5f * g * age * age, 0.f);
		return {pos, path.spin * age, 0.f, false};
	}

	const HopSchedule schedule = hopSchedule(path);
	const float e = schedule.e;
	const float f = std::clamp(path.retention, 0.f, 0.95f);
	const float s = CHIP_SPIN_RETENTION;
	const glm::vec3 v1 = path.v0 - glm::vec3(0.f, g * path.t1, 0.f);
	const glm::vec3 landing = path.p0 + path.v0 * path.t1 - glm::vec3(0.f, 0.5f * g * path.t1 * path.t1, 0.f);
	const glm::vec2 v1xz(v1.x, v1.z);
	const float groundAtLanding = landing.y - path.radius;
	const float u1 = schedule.u1;
	const float tau = age - path.t1;
	const float a = schedule.a;
	const int hops = schedule.hops;
	const float hopsEnd = schedule.hopsEnd;

	float n, tauHop, u, settle;
	glm::vec2 h;
	glm::vec2 slide(0.f);
	if (tau < hopsEnd)
	{
		n = std::floor(std::log(1.f - tau * (1.f - e) / (a * e)) / std::log(e));
		n = std::clamp(n, 0.f, static_cast<float>(hops - 1));
		tauHop = tau - a * e * (1.f - std::pow(e, n)) / (1.f - e);
		u = std::pow(e, n + 1.f) * u1;
		h = std::pow(f, n + 1.f) * v1xz;
		settle = (n == static_cast<float>(hops - 1)) ? std::clamp(tauHop / (2.f * u / g), 0.f, 1.f) : 0.f;
	}
	else
	{
		n = static_cast<float>(hops);
		tauHop = 0.f;
		u = 0.f;
		h = glm::vec2(0.f);
		settle = 1.f;
		// The last contact keeps a share of the horizontal speed, which friction then brings to a stop
		const glm::vec2 slideVelocity = std::pow(f, n + 1.f) * v1xz;
		const float speed = glm::length(slideVelocity);
		if (speed > 0.f)
		{
			const float t = std::min(tau - hopsEnd, speed / CHIP_SKID_DECELERATION);
			slide = slideVelocity / speed * (speed * t - 0.5f * CHIP_SKID_DECELERATION * t * t);
		}
	}

	// The height above the ground eases from the bounding radius to the resting one over the last hop
	const float r = path.radius + (path.restRadius - path.radius) * settle;
	const float fe = f * e;
	const glm::vec2 travelled = a * v1xz * fe * (1.f - std::pow(fe, n)) / (1.f - fe);
	const glm::vec2 xz = glm::vec2(landing.x, landing.z) + travelled + h * tauHop + slide;
	const float ground = groundAtLanding + glm::dot(path.slope, xz - glm::vec2(landing.x, landing.z));
	const float y = ground + r + u * tauHop - 0.5f * g * tauHop * tauHop;

	const float se = s * e;
	const float angle = path.spin * path.t1
		+ path.spin * a * se * (1.f - std::pow(se, n)) / (1.f - se)
		+ path.spin * std::pow(s, n + 1.f) * tauHop;
	return {glm::vec3(xz.x, y, xz.y), angle, settle, true};
}

bool chipSolveLanding(const glm::vec3& p0, const glm::vec3& v0, float radius, float gravity,
                      const std::function<float (float x, float z)>& groundHeight, float& t1)
{
	// Solve against the height under the spawn point, then again against the height where that lands
	float ground = groundHeight(p0.x, p0.z);
	for (int i = 0; i < 2; ++i)
	{
		const float drop = p0.y - ground - radius;
		const float disc = v0.y * v0.y + 2.f * gravity * drop;
		if (disc < 0.f)
		{
			return false;
		}
		t1 = (v0.y + std::sqrt(disc)) / gravity;
		if (t1 < 0.f)
		{
			return false;
		}
		ground = groundHeight(p0.x + v0.x * t1, p0.z + v0.z * t1);
	}
	const float disc = v0.y * v0.y + 2.f * gravity * (p0.y - ground - radius);
	if (disc < 0.f)
	{
		return false;
	}
	t1 = (v0.y + std::sqrt(disc)) / gravity;
	return t1 >= 0.f;
}

bool chipFollowToLanding(const glm::vec3& p0, const glm::vec3& v0, float radius, float gravity,
                         const std::function<float (float x, float z)>& groundHeight, float& t1)
{
	const float step = 1.f / 60.f;
	auto above = [&](float t) {
		const float y = p0.y + v0.y * t - 0.5f * gravity * t * t;
		return y - radius - groundHeight(p0.x + v0.x * t, p0.z + v0.z * t);
	};
	for (float t = step; t < 5.f; t += step)
	{
		if (above(t) <= 0.f)
		{
			float lo = t - step;
			float hi = t;
			for (int i = 0; i < 8; ++i)
			{
				const float middle = 0.5f * (lo + hi);
				(above(middle) > 0.f ? lo : hi) = middle;
			}
			t1 = hi;
			return true;
		}
	}
	return false;
}

glm::vec2 chipGroundSlope(const std::function<float(float x, float z)>& groundHeight, float x, float z, const glm::vec2& lo, const glm::vec2& hi)
{
	const float d = 16.f;
	const float px = std::clamp(x, lo.x, hi.x);
	const float pz = std::clamp(z, lo.y, hi.y);
	const float x0 = std::max(px - d, lo.x);
	const float x1 = std::min(px + d, hi.x);
	const float z0 = std::max(pz - d, lo.y);
	const float z1 = std::min(pz + d, hi.y);
	return {(x1 > x0) ? (groundHeight(x1, pz) - groundHeight(x0, pz)) / (x1 - x0) : 0.f,
	        (z1 > z0) ? (groundHeight(px, z1) - groundHeight(px, z0)) / (z1 - z0) : 0.f};
}
