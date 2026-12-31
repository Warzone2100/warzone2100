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
 *  The smoke trails that rockets and shells leave behind, each stored as a line of points.
 */

#include "smoketrails.h"

#include <algorithm>
#include <cmath>

/// How fast new smoke rises, slowing as it ages (world units per second)
static constexpr float RISE_SPEED = 16.f;
/// How fast each point drifts in its own direction (world units per second)
static constexpr float SCATTER_SPEED = 13.f;
/// Each point's distance to the ground is looked up once in this many updates
static constexpr uint32_t DROP_UPDATE_ROUNDS = 8;
/// A blast tears away all of the smoke within this share of its radius
static constexpr float TORN_WHOLE = 0.4f;
/// How long a torn trail takes to come apart, in seconds
static constexpr float TEAR_SECONDS = 0.22f;
/// Tearing away a smaller share than this only thins the smoke
static constexpr float LEAST_TORN = 0.15f;

/// A repeatable number from 0 to 1
static float hash01(uint32_t n)
{
	n = (n ^ 61u) ^ (n >> 16);
	n *= 9u;
	n = n ^ (n >> 4);
	n *= 0x27d4eb2du;
	n = n ^ (n >> 15);
	return static_cast<float>(n >> 8) / static_cast<float>(1u << 24);
}

void SmokeTrails::clear()
{
	m_trails.clear();
	m_attached.clear();
}

void SmokeTrails::update(float seconds, const glm::vec2& viewMin, const glm::vec2& viewMax, const AirVelocity& airVelocity, const DropToGround& dropToGround)
{
	m_attached.clear();
	++m_round;
	size_t kept = 0;
	for (size_t i = 0; i < m_trails.size(); ++i)
	{
		Trail& trail = m_trails[i];
		trail.attached = trail.attached && trail.extended;
		trail.extended = false;
		size_t gone = 0;
		for (size_t p = 0; p < trail.count; ++p)
		{
			Point& point = trail.points[p];
			point.age += seconds;
			// Keep an expired point while the next one is visible, so that the ribbon fades out toward it
			if (point.age >= trail.style->life && p + 1 < trail.count && trail.points[p + 1].age + seconds >= trail.style->life)
			{
				gone = p + 1;
				continue;
			}
			point.torn = std::min(point.tearing, point.torn + seconds / TEAR_SECONDS);
			if (point.position.x < viewMin.x || point.position.z < viewMin.y || point.position.x > viewMax.x || point.position.z > viewMax.y)
			{
				continue;
			}
			const glm::vec2 air = airVelocity(point.position, point.drop);
			const float loose = trail.agedBy(point);
			// The direction follows from the distance along the trail, which doesn't change when older points are removed
			const uint32_t which = static_cast<uint32_t>(point.along * 0.37f) + static_cast<uint32_t>(trail.seed * 65536.f) * 31u;
			const glm::vec3 scatter(hash01(which) - 0.5f, hash01(which + 1u) - 0.35f, hash01(which + 2u) - 0.5f);
			point.position += (glm::vec3(air.x, RISE_SPEED * (1.f - loose), air.y) + scatter * (2.f * SCATTER_SPEED * std::sqrt(loose))) * seconds;
			// Staggered, so that only some points look up the ground in each update
			if ((p + m_round) % DROP_UPDATE_ROUNDS == 0)
			{
				point.drop = dropToGround(point.position);
			}
		}
		if (gone > 0)
		{
			std::move(trail.points.begin() + gone, trail.points.begin() + trail.count, trail.points.begin());
			trail.count -= gone;
		}
		if (trail.count == 0 || trail.newest().age >= trail.style->life)
		{
			continue;
		}
		if (trail.attached)
		{
			m_attached[trail.source] = kept;
		}
		if (kept != i)
		{
			m_trails[kept] = m_trails[i];
		}
		++kept;
	}
	m_trails.resize(kept);
}

float SmokeTrailStyle::radiusAt(float aged) const
{
	return glm::mix(startRadius, endRadius, std::sqrt(aged));
}

float SmokeTrailStyle::opacityAt(float aged) const
{
	constexpr float THINNING = 0.43f; // at 1, twice the width would be half the opacity
	return opacity * (1.f - aged) * startRadius / glm::mix(startRadius, radiusAt(aged), THINNING);
}

void SmokeTrails::tear(const glm::vec3& center, float radius, std::vector<Torn>& torn)
{
	if (radius <= 0.f)
	{
		return;
	}
	for (Trail& trail : m_trails)
	{
		// The newest point of an attached trail moves with the projectile
		const size_t count = trail.attached ? trail.count - 1 : trail.count;
		float before = 0.f;
		for (size_t p = 0; p < count; ++p)
		{
			Point& point = trail.points[p];
			const float distance = glm::distance(point.position, center) / radius;
			const float tearing = 1.f - glm::smoothstep(TORN_WHOLE, 1.f, distance);
			const float more = std::max(tearing - point.tearing, 0.f);
			point.tearing += more;
			const float share = (before + more) * 0.5f;
			before = more;
			if (p == 0 || share < LEAST_TORN)
			{
				continue;
			}
			const Point& last = trail.points[p - 1];
			const float aged = (trail.agedBy(last) + trail.agedBy(point)) * 0.5f;
			torn.push_back({last.position, point.position,
				trail.style->radiusAt(aged), trail.style->opacityAt(aged) * share});
		}
	}
}

void SmokeTrails::extend(uint32_t source, const SmokeTrailStyle& style, const glm::vec3& position, float drop)
{
	const auto found = m_attached.find(source);
	if (found == m_attached.end())
	{
		Trail trail;
		trail.source = source;
		trail.style = &style;
		trail.seed = hash01(source);
		trail.attached = true;
		trail.extended = true;
		trail.points[0].position = position;
		trail.points[1].position = position;
		trail.points[0].drop = drop;
		trail.points[1].drop = drop;
		trail.count = 2;
		m_attached[source] = m_trails.size();
		m_trails.push_back(trail);
		return;
	}
	Trail& trail = m_trails[found->second];
	trail.extended = true;
	Point& head = trail.points[trail.count - 1];
	const Point& last = trail.points[trail.count - 2];
	head.position = position;
	head.drop = drop;
	head.age = 0.f;
	head.along = last.along + glm::length(position - last.position);
	if (last.age < style.spacing)
	{
		return;
	}
	// Leave a point here and continue from it
	if (trail.count == Trail::MAX_POINTS)
	{
		std::move(trail.points.begin() + 1, trail.points.begin() + trail.count, trail.points.begin());
		--trail.count;
	}
	trail.points[trail.count] = trail.points[trail.count - 1];
	++trail.count;
}
