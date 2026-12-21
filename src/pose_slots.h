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
/**
 * @file
 * Where the poses of destroyed structures' pieces go in the pose texture (see destruction_piece.glsl).
 * It is laid out anew each frame, with slots only for the pieces that show, so nothing holds on to space.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

/// Consecutive pieces of a PieceBatch, from the first one showing to the last
struct PieceRange
{
	uint16_t first = 0;
	uint16_t end = 0; ///< One past the last, or 0 for none

	void add(uint16_t piece)
	{
		first = (end == 0) ? piece : std::min(first, piece);
		end = std::max<uint16_t>(end, static_cast<uint16_t>(piece + 1));
	}
	size_t size() const { return static_cast<size_t>(end - first); }
	bool operator==(const PieceRange& other) const { return first == other.first && end == other.end; }
};

/// Hands out a frame's slots, one after another
class PoseSlots
{
public:
	explicit PoseSlots(size_t capacity) : capacity(capacity) {}

	/// Starts a new frame
	void clear() { taken = 0; }

	/// Takes a slot for each piece of a range. `base` is set to where piece 0's would be, so piece n's slot is base + n.
	/// It is negative where the range's first slot comes before its first piece's number. False if there is no room.
	bool take(const PieceRange& range, int& base)
	{
		if (range.size() > capacity - taken)
		{
			return false;
		}
		base = static_cast<int>(taken) - static_cast<int>(range.first);
		taken += range.size();
		return true;
	}

	/// Slots taken this frame, from the first
	size_t used() const { return taken; }

private:
	size_t capacity;
	size_t taken = 0;
};
