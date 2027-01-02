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
 *  The density of battle haze over each tile.
 */

#include "hazefield.h"

#include <algorithm>
#include <cmath>

/// Every row is updated once in this time
static constexpr float ROUND_SECONDS = 0.5f;
/// How long it takes for half of it to clear
static constexpr float SMOKE_HALF_LIFE = 28.f;
static constexpr float DUST_HALF_LIFE = 9.f;
/// The share of the difference to its neighbors that a tile gives up per second
static constexpr float SPREAD = 0.10f;
/// Less haze than this counts as none
static constexpr float LEAST = 1.f / 4096.f;

static float clearing(float halfLife, float seconds)
{
	return std::exp2(-seconds / halfLife);
}

void HazeField::resize(int width, int height)
{
	m_width = std::max(width, 0);
	m_height = std::max(height, 0);
	clear();
}

void HazeField::clear()
{
	m_tiles.assign(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), Tile());
	m_rowSpans.assign(static_cast<size_t>(m_height), Span());
	for (RowCopy* copy : {&m_rowAbove, &m_rowBefore})
	{
		copy->tiles.assign(static_cast<size_t>(m_width), Tile());
		copy->span = Span();
	}
	m_nextRow = 0;
	m_owedRows = 0.f;
	m_any = false;
}

void HazeField::add(glm::vec2 center, float radius, const Tile& amount, float most)
{
	const int left = std::max(static_cast<int>(std::floor(center.x - radius)), 0);
	const int right = std::min(static_cast<int>(std::ceil(center.x + radius)), m_width - 1);
	const int top = std::max(static_cast<int>(std::floor(center.y - radius)), 0);
	const int bottom = std::min(static_cast<int>(std::ceil(center.y + radius)), m_height - 1);
	for (int y = top; y <= bottom; ++y)
	{
		for (int x = left; x <= right; ++x)
		{
			const float distance = glm::length(glm::vec2(x, y) + 0.5f - center) / std::max(radius, 0.5f);
			const float share = 1.f - glm::smoothstep(0.f, 1.f, distance);
			if (share <= 0.f)
			{
				continue;
			}
			Tile& tile = m_tiles[static_cast<size_t>(y) * m_width + x];
			const float room = std::max(1.f - tile.density() / most, 0.f);
			tile.smoke += amount.smoke * share * room;
			tile.dust += amount.dust * share * room;
			m_rowSpans[y].include({x, x});
			m_any = true;
		}
	}
}

void HazeField::update(float seconds)
{
	if (!m_any || m_height == 0)
	{
		return;
	}
	m_owedRows = std::min(m_owedRows + seconds / ROUND_SECONDS * static_cast<float>(m_height), static_cast<float>(m_height));
	while (m_owedRows >= 1.f)
	{
		m_owedRows -= 1.f;
		const int y = m_nextRow;
		const Span before = m_rowSpans[y];
		m_rowBefore.hold(&m_tiles[static_cast<size_t>(y) * m_width], before);
		// At the edges of the map, a row is its own neighbor
		const RowCopy& above = (y > 0) ? m_rowAbove : m_rowBefore;
		Span columns = before.widened(m_width);
		columns.include(above.span);
		if (y + 1 < m_height)
		{
			columns.include(m_rowSpans[y + 1]);
		}
		if (!columns.empty())
		{
			m_rowSpans[y] = updateRow(y, above.tiles.data(), columns, ROUND_SECONDS);
		}
		std::swap(m_rowAbove, m_rowBefore);
		if (++m_nextRow == m_height)
		{
			m_nextRow = 0;
			m_any = std::any_of(m_rowSpans.begin(), m_rowSpans.end(), [](const Span& span) { return !span.empty(); });
			if (!m_any)
			{
				return;
			}
		}
	}
}

/// Expects the row from before its update in `m_rowBefore`. Returns the columns that still have haze.
HazeField::Span HazeField::updateRow(int y, const Tile* above, const Span& columns, float seconds)
{
	const float smokeLeft = clearing(SMOKE_HALF_LIFE, seconds);
	const float dustLeft = clearing(DUST_HALF_LIFE, seconds);
	const float spread = SPREAD * seconds;
	const Tile* before = m_rowBefore.tiles.data();
	Tile* row = &m_tiles[static_cast<size_t>(y) * m_width];
	const Tile* below = (y + 1 < m_height) ? row + m_width : before;
	Span left;
	for (int x = columns.first; x <= columns.last; ++x)
	{
		const Tile& here = before[x];
		const Tile& west = before[std::max(x - 1, 0)];
		const Tile& east = before[std::min(x + 1, m_width - 1)];
		const float smoke = here.smoke + (west.smoke + east.smoke + above[x].smoke + below[x].smoke - 4.f * here.smoke) * spread;
		const float dust = here.dust + (west.dust + east.dust + above[x].dust + below[x].dust - 4.f * here.dust) * spread;
		row[x].smoke = (smoke * smokeLeft < LEAST) ? 0.f : smoke * smokeLeft;
		row[x].dust = (dust * dustLeft < LEAST) ? 0.f : dust * dustLeft;
		if (row[x].smoke > 0.f || row[x].dust > 0.f)
		{
			left.include({x, x});
		}
	}
	return left;
}

void HazeField::RowCopy::hold(const Tile* row, const Span& columns)
{
	std::fill(tiles.begin() + span.first, tiles.begin() + (span.last + 1), Tile());
	std::copy(row + columns.first, row + (columns.last + 1), tiles.begin() + columns.first);
	span = columns;
}

void HazeField::Span::include(const Span& other)
{
	if (empty())
	{
		*this = other;
	}
	else if (!other.empty())
	{
		first = std::min(first, other.first);
		last = std::max(last, other.last);
	}
}

HazeField::Span HazeField::Span::widened(int width) const
{
	return empty() ? Span() : Span{std::max(first - 1, 0), std::min(last + 1, width - 1)};
}

HazeField::Span HazeField::columns(int y) const
{
	return (y < 0 || y >= m_height) ? Span() : m_rowSpans[static_cast<size_t>(y)];
}

HazeField::Tile HazeField::at(int x, int y) const
{
	if (x < 0 || y < 0 || x >= m_width || y >= m_height)
	{
		return Tile();
	}
	return m_tiles[static_cast<size_t>(y) * m_width + x];
}
