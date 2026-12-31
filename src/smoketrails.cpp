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
#include <limits>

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

/// What flies past the smoke within this distance still frays it a little
static constexpr float NEAR_MISS = 30.f;
/// Smoke is cut if the sine of the angle to the flight is larger, and otherwise frayed
static constexpr float CUT_MIN_SINE = 0.45f;
/// Smoke that is torn more than this isn't cut again
static constexpr float CUT_MAX_TEARING = 0.2f;
/// How fast a flight pulls the smoke at a cut along (world units per second)
static constexpr float CUT_PULL = 260.f;
/// How fast the two sides of a cut move apart (world units per second)
static constexpr float CUT_SPREAD = 90.f;
/// How long smoke that was pushed keeps moving, in seconds
static constexpr float PUSH_SECONDS = 0.2f;
/// Existing points closer than this are used instead of new ones, because the curve overshoots if the spacing is too uneven
static constexpr float LEAST_SPACING = 40.f;

/// A point of a trail near a cut
struct CutPoint
{
	float offset;       ///< from the middle, in widths
	float tearing;
	float pull;
};
/// The middle of a cut, its edges, and where the trail is nearly undisturbed
static constexpr std::array<CutPoint, 5> CUT_SHAPE = {{
	{-3.2f, 0.05f, 0.05f},
	{-1.4f, 0.4f, 0.4f},
	{0.f, 1.f, 1.f},
	{1.4f, 0.4f, 0.4f},
	{3.2f, 0.05f, 0.05f},
}};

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
	m_longestSq = 0.f;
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
			point.position += point.push * seconds;
			point.push *= std::exp(-seconds / PUSH_SECONDS);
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
		for (size_t p = 1; p < trail.count; ++p)
		{
			const glm::vec3 segment = trail.points[p].position - trail.points[p - 1].position;
			m_longestSq = std::max(m_longestSq, glm::dot(segment, segment));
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
				trail.style->radiusAt(aged), trail.style->opacityAt(aged) * share, glm::vec3(0.f)});
		}
	}
}

/// How a flight passes a segment of a trail, at their closest points
struct Meeting
{
	float share;        ///< along the segment, 0 to 1
	bool passes;        ///< the flight is closest between its start and its end, which is only true in one step of it
	glm::vec3 away;     ///< from the flight to the smoke
	float distance;
	float cosine;       ///< of the angle between them
};

static Meeting meet(const glm::vec3& first, const glm::vec3& last, const glm::vec3& from, const glm::vec3& to)
{
	const glm::vec3 segment = last - first;
	const glm::vec3 path = to - from;
	const glm::vec3 offset = first - from;
	const float segmentSq = std::max(glm::dot(segment, segment), 1.f);
	const float pathSq = std::max(glm::dot(path, path), 1e-3f);
	const float turn = glm::dot(segment, path);
	const float offsetOnPath = glm::dot(offset, path);
	const float offsetOnSegment = glm::dot(offset, segment);
	const float crossing = std::max(segmentSq * pathSq - turn * turn, 1e-3f * segmentSq * pathSq);
	float t = glm::clamp((turn * offsetOnPath - pathSq * offsetOnSegment) / crossing, 0.f, 1.f);
	float s = (offsetOnPath + turn * t) / pathSq;
	Meeting result;
	result.passes = s >= 0.f && s < 1.f;
	s = glm::clamp(s, 0.f, 1.f);
	t = glm::clamp((turn * s - offsetOnSegment) / segmentSq, 0.f, 1.f);
	result.share = t;
	result.away = first + segment * t - (from + path * s);
	result.distance = glm::length(result.away);
	result.cosine = turn / std::sqrt(segmentSq * pathSq);
	return result;
}

/// Cuts a trail at `share` of the way along a segment
void SmokeTrails::cut(Trail& trail, size_t segment, float share, const glm::vec3& flight, float width, std::vector<Torn>& torn)
{
	const Point first = trail.points[segment];
	const Point last = trail.points[segment + 1];
	const float length = std::max(glm::distance(first.position, last.position), 1.f);
	const glm::vec3 along = (last.position - first.position) / length;
	const float middle = share * length;

	std::array<Point, CUT_SHAPE.size()> added;
	size_t count = 0;
	for (const CutPoint& shape : CUT_SHAPE)
	{
		const float at = middle + shape.offset * width;
		const glm::vec3 push = flight * (CUT_PULL * shape.pull) + along * (glm::sign(shape.offset) * CUT_SPREAD * shape.pull);
		const bool nearFirst = at < length * 0.5f;
		const float fromEnd = nearFirst ? at : length - at;
		if (fromEnd < LEAST_SPACING || trail.count + count >= Trail::MAX_POINTS)
		{
			Point& existing = trail.points[nearFirst ? segment : segment + 1];
			if (std::abs(fromEnd) < width * 1.5f && shape.tearing > existing.tearing)
			{
				existing.tearing = shape.tearing;
				existing.push += push;
			}
			continue;
		}
		const float t = at / length;
		Point& point = added[count++];
		point.position = glm::mix(first.position, last.position, t);
		point.age = glm::mix(first.age, last.age, t);
		point.along = glm::mix(first.along, last.along, t);
		point.drop = glm::mix(first.drop, last.drop, t);
		point.torn = glm::mix(first.torn, last.torn, t);
		point.tearing = std::max(shape.tearing, glm::mix(first.tearing, last.tearing, t));
		point.push = glm::mix(first.push, last.push, t) + push;
	}
	const auto after = trail.points.begin() + segment + 1;
	std::move_backward(after, trail.points.begin() + trail.count, trail.points.begin() + trail.count + count);
	std::copy_n(added.begin(), count, after);
	trail.count += count;

	const float aged = glm::mix(trail.agedBy(first), trail.agedBy(last), share);
	torn.push_back({first.position + along * std::max(middle - width, 0.f), first.position + along * std::min(middle + width, length),
		trail.style->radiusAt(aged), trail.style->opacityAt(aged), flight});
}

void SmokeTrails::flyThrough(const std::vector<Flight>& flights, std::vector<Torn>& torn)
{
	if (flights.empty() || m_trails.empty())
	{
		return;
	}
	// Lists the flights near each cell of a grid, which wraps around. A segment looks at the cell of its middle,
	// or at several cells along it if it's long.
	constexpr float CELL_SIZE = 128.f;
	constexpr float LONGEST_PART = 256.f;
	constexpr float LONGEST_FLIGHT = 400.f; // only the end counts after a long frame
	constexpr int CELLS = 64;
	constexpr uint16_t NONE = std::numeric_limits<uint16_t>::max();
	struct Entry
	{
		uint16_t flight;
		uint16_t next;
	};
	static std::array<uint16_t, CELLS * CELLS> cells;
	static std::vector<Entry> entries;
	static std::vector<Flight> ends;
	static std::vector<float> reachSq;  ///< from the middle of a flight to the middle of a part of a segment
	const auto cellAt = [](float position) { return static_cast<int>(std::floor(position / CELL_SIZE)); };
	const auto cellIndex = [](int x, int y) { return static_cast<size_t>((y & (CELLS - 1)) * CELLS + (x & (CELLS - 1))); };
	cells.fill(NONE);
	entries.clear();
	ends.clear();
	reachSq.clear();
	float widest = 0.f;
	for (const Trail& trail : m_trails)
	{
		widest = std::max(widest, trail.style->endRadius);
	}
	const float halfPart = std::min(std::sqrt(m_longestSq), LONGEST_PART) * 0.5f;
	for (size_t i = 0; i < flights.size(); ++i)
	{
		Flight flight = flights[i];
		float flown = glm::distance(flight.from, flight.to);
		if (flown > LONGEST_FLIGHT)
		{
			flight.from = glm::mix(flight.to, flight.from, LONGEST_FLIGHT / flown);
			flown = LONGEST_FLIGHT;
		}
		ends.push_back(flight);
		const float reach = flight.radius + widest + NEAR_MISS + halfPart;
		reachSq.push_back((reach + flown * 0.5f) * (reach + flown * 0.5f));
		if (flown < 1.f)
		{
			continue; // it has no direction
		}
		const glm::vec3 least = glm::min(flight.from, flight.to) - reach;
		const glm::vec3 most = glm::max(flight.from, flight.to) + reach;
		for (int y = cellAt(least.z); y <= cellAt(most.z); ++y)
		{
			for (int x = cellAt(least.x); x <= cellAt(most.x); ++x)
			{
				if (entries.size() < NONE)
				{
					uint16_t& cell = cells[cellIndex(x, y)];
					entries.push_back({static_cast<uint16_t>(i), cell});
					cell = static_cast<uint16_t>(entries.size() - 1);
				}
			}
		}
	}

	struct Cut
	{
		uint16_t flight;
		size_t segment;
		float share;
		float width;
		float distance;
	};
	static std::vector<Cut> cuts;
	for (Trail& trail : m_trails)
	{
		cuts.clear();
		// The newest point of an attached trail moves with the projectile
		const size_t count = trail.attached ? trail.count - 1 : trail.count;
		for (size_t p = 0; p + 1 < count; ++p)
		{
			const glm::vec3& start = trail.points[p].position;
			const glm::vec3& end = trail.points[p + 1].position;
			const int parts = 1 + static_cast<int>(glm::distance(start, end) / LONGEST_PART);
			for (int part = 0; part < parts; ++part)
			{
				const glm::vec3 middle = glm::mix(start, end, (static_cast<float>(part) + 0.5f) / static_cast<float>(parts));
				for (uint16_t i = cells[cellIndex(cellAt(middle.x), cellAt(middle.z))]; i != NONE; i = entries[i].next)
				{
					const Flight& flight = ends[entries[i].flight];
					const glm::vec3 apart = middle - (flight.from + flight.to) * 0.5f;
					if (flight.source == trail.source || glm::dot(apart, apart) > reachSq[entries[i].flight])
					{
						continue;
					}
					const Meeting meeting = meet(start, end, flight.from, flight.to);
					const Point& first = trail.points[p];
					const Point& last = trail.points[p + 1];
					const float smoke = trail.style->radiusAt(glm::mix(trail.agedBy(first), trail.agedBy(last), meeting.share));
					if (meeting.distance >= flight.radius + smoke + NEAR_MISS)
					{
						continue;
					}
					const float sine = std::sqrt(std::max(1.f - meeting.cosine * meeting.cosine, 0.f));
					if (sine > CUT_MIN_SINE)
					{
						if (meeting.passes && meeting.distance < flight.radius + smoke * 0.6f && glm::mix(first.tearing, last.tearing, meeting.share) < CUT_MAX_TEARING)
						{
							cuts.push_back({entries[i].flight, p, meeting.share, (flight.radius + smoke * 0.7f) / sine, meeting.distance});
						}
					}
					else if (meeting.cosine < 0.f)
					{
						// Frays some places more than others, so that it looks ragged
						Point& point = trail.points[(meeting.share < 0.5f) ? p : p + 1];
						const float nearness = 1.f - glm::smoothstep(flight.radius, flight.radius + smoke + NEAR_MISS, meeting.distance);
						const float fray = nearness * (0.1f + 0.35f * hash01(static_cast<uint32_t>(point.along) + flight.source));
						if (fray > point.tearing)
						{
							point.tearing = fray;
							point.push += meeting.away * (110.f * nearness / std::max(meeting.distance, 10.f)) + glm::normalize(flight.to - flight.from) * (60.f * nearness);
						}
					}
				}
			}
		}
		// One cut for each flight and segment, from the last to the first because cuts move the points after them
		std::sort(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) { return (a.segment != b.segment) ? a.segment > b.segment : a.distance < b.distance; });
		// Several parts of a segment may have found the same flight
		cuts.erase(std::unique(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) { return a.segment == b.segment && a.flight == b.flight; }), cuts.end());
		for (size_t i = 0; i < cuts.size(); ++i)
		{
			const Cut& cutHere = cuts[i];
			const bool isNearest = std::none_of(cuts.begin(), cuts.end(), [&](const Cut& other) {
				return &other != &cutHere && ((other.flight == cutHere.flight && other.distance < cutHere.distance) || (other.segment == cutHere.segment && other.distance < cutHere.distance));
			});
			if (isNearest)
			{
				const Flight& flight = ends[cutHere.flight];
				cut(trail, cutHere.segment, cutHere.share, glm::normalize(flight.to - flight.from), cutHere.width, torn);
			}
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
