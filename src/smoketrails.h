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
 *
 *  It has no engine dependencies, so tests/smoketrails_test.cpp can build it alone.
 */

#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

/// How a kind of trail spreads and fades. Lengths are in world units and times in seconds.
struct SmokeTrailStyle
{
	float life = 1.f;           ///< how long the smoke lasts
	float spacing = 0.1f;       ///< time between points
	float startRadius = 1.f;
	float endRadius = 1.f;
	float opacity = 1.f;        ///< of new smoke
	float glow = 0.f;           ///< brightness of the glow around the projectile

	/// After a share of its life (0 to 1). These must match smoke_trail_vertex_common.glsl.
	float radiusAt(float aged) const;
	float opacityAt(float aged) const;
};

class SmokeTrails
{
public:
	/// Smoke released at one moment
	struct Point
	{
		glm::vec3 position = glm::vec3(0.f);    ///< x, height, y in map coordinates
		float age = 0.f;                        ///< in seconds
		float along = 0.f;                      ///< distance along the trail
		float drop = 0.f;                       ///< distance to the ground along the sunlight
		float tearing = 0.f;                    ///< share of the smoke that is torn away (0 to 1)
		float torn = 0.f;                       ///< share that is already gone
		glm::vec3 push = glm::vec3(0.f);        ///< velocity from what flew through it
	};

	struct Trail
	{
		static constexpr size_t MAX_POINTS = 48;

		uint32_t source = 0;
		const SmokeTrailStyle* style = nullptr;
		float seed = 0.f;               ///< 0 to 1
		bool attached = false;          ///< the projectile is still flying
		bool extended = false;          ///< since the last update
		std::array<Point, MAX_POINTS> points;   ///< oldest first
		size_t count = 0;

		const Point& newest() const { return points[count - 1]; }
		/// From 0 when a point's smoke is released to 1 when it's gone
		float agedBy(const Point& point) const { return glm::clamp(point.age / style->life, 0.f, 1.f); }
	};

	/// Smoke that was torn from a trail, between two of its points
	struct Torn
	{
		glm::vec3 from;
		glm::vec3 to;
		float radius;       ///< of the trail there
		float opacity;      ///< of the torn smoke
		glm::vec3 flight;   ///< direction of what flew through it, or zero for a blast
	};

	/// Something that flew from `from` to `to` since the last step
	struct Flight
	{
		uint32_t source;    ///< the trail with this source isn't affected
		glm::vec3 from;
		glm::vec3 to;
		float radius;
	};

	/// The air's velocity at a position that is `drop` from the ground along the sunlight
	using AirVelocity = std::function<glm::vec2(const glm::vec3& position, float drop)>;
	using DropToGround = std::function<float(const glm::vec3&)>;

	/// Ages the smoke and moves it with the air. Call once per frame before extend().
	/// Trails that weren't extended since the last update detach from their projectile and fade out.
	/// Smoke outside of `viewMin` to `viewMax` (x and y in map coordinates) only ages.
	void update(float seconds, const glm::vec2& viewMin, const glm::vec2& viewMax, const AirVelocity& airVelocity, const DropToGround& dropToGround);
	/// Extends the trail of projectile `source` to `position`, or starts one there
	void extend(uint32_t source, const SmokeTrailStyle& style, const glm::vec3& position, float drop);
	/// Tears smoke within `radius` of a blast out of the trails, all of it near the center and less farther out.
	/// Adds what it tears away to `torn`. The trails come apart over the next few updates.
	void tear(const glm::vec3& center, float radius, std::vector<Torn>& torn);
	/// Cuts the trails that flights cross, and frays the ones that they meet head-on. Adds what they tear away to `torn`.
	void flyThrough(const std::vector<Flight>& flights, std::vector<Torn>& torn);
	/// Whether `source` has a trail attached
	bool has(uint32_t source) const { return m_attached.count(source) != 0; }
	void clear();

	const std::vector<Trail>& trails() const { return m_trails; }

private:
	static void cut(Trail& trail, size_t segment, float share, const glm::vec3& flight, float width, std::vector<Torn>& torn);

	std::vector<Trail> m_trails;
	uint32_t m_round = 0;
	float m_longestSq = 0.f;    ///< squared length of the longest segment
	std::unordered_map<uint32_t, size_t> m_attached; ///< attached trails by source
};
