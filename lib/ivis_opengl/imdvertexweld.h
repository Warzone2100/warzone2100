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
 *  Finds identical vertices while a PIE model level is turned into vertex buffers.
 */

#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

/// Welds identical vertices: same position, normal, texture coordinates and texture animation.
///
/// Components are compared with ==, so -0 and +0 are equal and a vertex with a NaN component is never welded.
class ImdVertexWelder
{
public:
	using Key = std::array<float, 10>;

	/// Forget all vertices. maxVertices is the most that add() will be called with before the next reset().
	void reset(size_t maxVertices)
	{
		size_t capacity = 16;
		while (capacity < maxVertices * 2)
		{
			capacity <<= 1;
		}
		m_slots.assign(capacity, EMPTY_SLOT);
		m_mask = capacity - 1;
		m_keys.clear();
		m_keys.reserve(maxVertices);
	}

	/// The index of the vertex, and whether it is new (true) or an earlier identical one (false).
	/// New vertices are numbered 0, 1, 2, ... in the order they are added.
	std::pair<uint16_t, bool> add(const Key &key)
	{
		uint64_t hash = 0x9E3779B97F4A7C15ull;
		for (float component : key)
		{
			hash = (hash ^ bitsOf(component)) * 0xFF51AFD7ED558CCDull;
			hash ^= hash >> 32;
		}

		size_t slot = static_cast<size_t>(hash) & m_mask;
		for (; m_slots[slot] != EMPTY_SLOT; slot = (slot + 1) & m_mask)
		{
			// std::array's == compares the floats with ==, so a key with a NaN never matches
			if (m_keys[m_slots[slot]] == key)
			{
				return {m_slots[slot], false};
			}
		}
		const uint16_t newIndex = static_cast<uint16_t>(m_keys.size());
		m_slots[slot] = newIndex;
		m_keys.push_back(key);
		return {newIndex, true};
	}

private:
	static constexpr uint16_t EMPTY_SLOT = 0xFFFF;

	/// The bits of f, with -0 turned into +0 so that equal values hash the same.
	static uint32_t bitsOf(float f)
	{
		if (f == 0.f)
		{
			f = 0.f;
		}
		uint32_t bits;
		std::memcpy(&bits, &f, sizeof(bits));
		return bits;
	}

	std::vector<uint16_t> m_slots; ///< vertex index per slot, or EMPTY_SLOT
	std::vector<Key> m_keys;       ///< by vertex index
	size_t m_mask = 0;
};
