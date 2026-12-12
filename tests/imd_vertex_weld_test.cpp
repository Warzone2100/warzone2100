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

// Unit tests for ImdVertexWelder (lib/ivis_opengl/imdvertexweld.h).
// Build with -DWZ_BUILD_IMD_VERTEX_WELD_TEST=ON (target: imd_vertex_weld_test). Exits nonzero on failure.

#include "lib/ivis_opengl/imdvertexweld.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>

using Key = ImdVertexWelder::Key;

/// The loop the welder replaced.
static std::vector<std::pair<uint16_t, bool>> reference(const std::vector<Key> &keys)
{
	std::vector<std::pair<uint16_t, bool>> out;
	std::vector<Key> unique;
	for (const Key &key : keys)
	{
		bool found = false;
		for (size_t j = 0; j < unique.size() && !found; ++j)
		{
			bool equal = true;
			for (size_t c = 0; c < key.size(); ++c)
			{
				equal = equal && unique[j][c] == key[c];
			}
			if (equal)
			{
				out.emplace_back(static_cast<uint16_t>(j), false);
				found = true;
			}
		}
		if (!found)
		{
			out.emplace_back(static_cast<uint16_t>(unique.size()), true);
			unique.push_back(key);
		}
	}
	return out;
}

static int failures = 0;
static int checks = 0;

static void check(const char *what, const std::vector<Key> &keys)
{
	++checks;
	ImdVertexWelder welder;
	welder.reset(keys.size());
	std::vector<std::pair<uint16_t, bool>> actual;
	for (const Key &key : keys)
	{
		actual.push_back(welder.add(key));
	}
	if (actual != reference(keys))
	{
		++failures;
		std::printf("FAIL: %s (%zu vertices)\n", what, keys.size());
	}
}

int main()
{
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const Key a = {0.25f, 0.5f, 0.f, 0.f, 1.f, 2.f, 3.f, 0.f, 1.f, 0.f};
	Key aNegativeZero = a;
	aNegativeZero[2] = -0.f;
	aNegativeZero[7] = -0.f;
	Key b = a;
	b[4] = 1.5f;
	Key withNaN = a;
	withNaN[9] = nan;

	check("empty", {});
	check("one", {a});
	check("repeats", {a, b, a, b, b, a});
	check("-0 equals +0", {a, aNegativeZero, aNegativeZero, a});
	check("NaN is never welded", {withNaN, withNaN, a, withNaN});
	check("degenerate triangle, zero normal", {Key{0, 0, 0, 0, 5, 5, 5, 0, 0, 0}, Key{0, 0, 0, 0, 5, 5, 5, -0.f, 0, -0.f}});

	// Random models: components from a small pool, so that many vertices repeat, including -0, +0 and NaN.
	std::mt19937 rng(2100);
	const float pool[] = {0.f, -0.f, 1.f, -1.f, 0.5f, 0.25f, 128.f, -64.5f, 1e-30f, nan};
	for (int i = 0; i < 2000; ++i)
	{
		const size_t poolSize = (i % 3 == 0) ? 9 : 10;   // some runs without NaN
		const size_t distinct = 1 + rng() % poolSize;
		std::vector<Key> keys(rng() % 600);
		for (Key &key : keys)
		{
			for (float &c : key)
			{
				c = pool[rng() % distinct];
			}
		}
		check("random", keys);
	}

	// The largest level the loader accepts: 8192 triangles, 24576 vertices.
	std::vector<Key> big(24576);
	for (size_t i = 0; i < big.size(); ++i)
	{
		big[i] = a;
		big[i][4] = static_cast<float>(i % 9000);
	}
	check("largest level", big);

	std::printf("%d of %d checks failed\n", failures, checks);
	return failures == 0 ? 0 : 1;
}
