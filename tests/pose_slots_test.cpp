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
 * Checks the layout of the pose texture (src/pose_slots.h): every piece that shows has a slot of its own, however many
 * structures are destroyed at once and in whatever order their pieces go.
 */

#include "src/pose_slots.h"

#include <cstdio>
#include <random>
#include <vector>

static int checks = 0;
static int failures = 0;

static void check(bool ok, const char *what, double got)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL: %s (got %f)\n", what, got);
	}
}

int main()
{
	PieceRange range;
	check(range.size() == 0, "an empty range", static_cast<double>(range.size()));
	range.add(9);
	range.add(4);
	range.add(6);
	check(range.first == 4 && range.end == 10 && range.size() == 6, "a range from the first piece to the last", static_cast<double>(range.size()));

	// 200 structures of 110 pieces each, of which a few show: many times more pieces than slots
	std::mt19937 rng(1);
	PoseSlots slots(2048);
	for (int frame = 0; frame < 500; ++frame)
	{
		slots.clear();
		std::vector<int> owner(2048, -1);
		size_t expected = 0;
		for (int structure = 0; structure < 200; ++structure)
		{
			PieceRange shown;
			const int first = static_cast<int>(rng() % 100);
			for (int k = 0; k < 1 + static_cast<int>(rng() % 4); ++k)
			{
				shown.add(static_cast<uint16_t>(first + static_cast<int>(rng() % 10)));
			}
			int base = 0;
			const bool took = slots.take(shown, base);
			check(took, "every structure gets slots", structure);
			expected += shown.size();
			for (int piece = shown.first; took && piece < shown.end; ++piece)
			{
				const int slot = base + piece;
				const bool free = slot >= 0 && slot < 2048 && owner[static_cast<size_t>(slot)] < 0;
				check(free, "a slot of its own", slot);
				if (free)
				{
					owner[static_cast<size_t>(slot)] = structure;
				}
			}
		}
		check(slots.used() == expected, "no slots wasted", static_cast<double>(slots.used()));
	}

	// A full texture refuses more, and is empty again the next frame
	PoseSlots few(8);
	PieceRange six;
	six.add(20);
	six.add(25);
	int base = 0;
	check(few.take(six, base) && base == -20, "the first range starts at the first slot", base);
	check(!few.take(six, base), "no room for a second", 0.0);
	check(few.used() == 6, "a refused range takes nothing", static_cast<double>(few.used()));
	few.clear();
	check(few.take(six, base), "room again the next frame", 0.0);

	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
