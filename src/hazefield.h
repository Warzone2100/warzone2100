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
 *
 *  It builds up from smoke and explosions, spreads, and clears over about a minute.
 *
 *  It has no engine dependencies, so tests/hazefield_test.cpp can build it alone.
 */

#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <vector>

class HazeField
{
public:
	/// The haze over one tile, each 0 to 1
	struct Tile
	{
		float smoke = 0.f;
		float dust = 0.f;

		float density() const { return glm::min(smoke + dust, 1.f); }
	};

	/// The first and last columns in a row that have haze
	struct Span
	{
		int first = 0;
		int last = -1;

		bool empty() const { return first > last; }
		void include(const Span& other);
		/// One more column on each side, clamped to 0 and `width`
		Span widened(int width) const;
	};

	void resize(int width, int height);
	void clear();

	/// Adds haze within `radius` tiles of `center` (in tiles), less the closer a tile already is to `most`
	void add(glm::vec2 center, float radius, const Tile& amount, float most = 1.f);
	/// Spreads and clears the haze, a few rows per call
	void update(float seconds);

	/// Empty outside the map
	Tile at(int x, int y) const;
	/// The columns of a row that have haze. Empty outside the map.
	Span columns(int y) const;
	/// Whether there is any haze
	bool any() const { return m_any; }

private:
	/// A row as it was before its update. Clear outside its span.
	struct RowCopy
	{
		std::vector<Tile> tiles;
		Span span;

		void hold(const Tile* row, const Span& columns);
	};
	Span updateRow(int y, const Tile* above, const Span& columns, float seconds);

	int m_width = 0;
	int m_height = 0;
	std::vector<Tile> m_tiles;
	std::vector<Span> m_rowSpans;
	RowCopy m_rowAbove;             ///< the row before the next one to update
	RowCopy m_rowBefore;            ///< the row that is being updated
	int m_nextRow = 0;
	float m_owedRows = 0.f;
	bool m_any = false;
};
