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

// Unit tests for SpawnRing's bookkeeping (src/spawn_ring.h), without a GPU buffer.
// Build with -DWZ_BUILD_SPAWN_RING_TEST=ON (target: spawn_ring_test). Exits nonzero on failure.

#include "src/spawn_ring.h"

#include <cstdio>

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char *what)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL: %s\n", what);
	}
}

struct TestRecord
{
	uint32_t id = 0;
};

static void appendRecords(SpawnRing<TestRecord>& ring, uint32_t count, uint32_t firstEndTime)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		ring.append(TestRecord{i}, firstEndTime + i);
	}
}

int main()
{
	// Records expire at their end time, oldest first
	{
		SpawnRing<TestRecord> ring(8);
		ring.append(TestRecord{1}, 1000);
		ring.append(TestRecord{2}, 2000);
		ring.flush(500);
		check(ring.liveCount() == 2, "both records are live before their end times");
		ring.flush(1000);
		check(ring.liveCount() == 1, "the first record expires at its end time");
		ring.flush(2500);
		check(ring.liveCount() == 0, "the second record expires");
	}

	// New records that have already expired take no space, so the live ones behind them fit
	{
		SpawnRing<TestRecord> ring(4);
		appendRecords(ring, 6, 100);
		appendRecords(ring, 2, 2000);
		ring.flush(1000);
		check(ring.liveCount() == 2, "only the records still alive are kept");
		check(ring.droppedCount() == 0, "the expired records cause no drops");
		ring.flush(1001);
		check(ring.liveCount() == 2, "the records kept are the live ones");
	}

	// A full ring drops the newest spawns and never overwrites live records
	{
		SpawnRing<TestRecord> ring(4);
		appendRecords(ring, 6, 2000);
		ring.flush(1000);
		check(ring.liveCount() == 4, "the ring fills");
		check(ring.droppedCount() == 2, "the spawns past the capacity are dropped");
		ring.append(TestRecord{9}, 5000);
		ring.flush(1000);
		check(ring.droppedCount() == 3, "nothing fits while the ring is full");
		ring.append(TestRecord{10}, 5000);
		ring.flush(2001);
		check(ring.liveCount() == 3, "space frees up as records expire");
	}

	// The live window wraps around the end of the ring
	{
		SpawnRing<TestRecord> ring(4);
		appendRecords(ring, 3, 100);
		ring.flush(0);
		ring.append(TestRecord{3}, 1000);
		ring.append(TestRecord{4}, 1000);
		ring.append(TestRecord{5}, 1000);
		ring.flush(101);
		const auto ranges = ring.liveRanges();
		check(ring.liveCount() == 4, "the ring refills after two records expire");
		check(ranges[0].first == 2 && ranges[0].second == 2, "the first range runs from the oldest record to the end");
		check(ranges[1].first == 0 && ranges[1].second == 2, "the second range starts at the beginning");
	}

	// End times compare across the wrap of the 32-bit millisecond clock
	{
		SpawnRing<TestRecord> ring(4);
		const uint32_t now = 0xFFFFFF00u;
		ring.append(TestRecord{1}, now + 0x200u);
		ring.append(TestRecord{2}, now - 1u);
		ring.flush(now);
		check(ring.liveCount() == 1, "an end time past the wrap is in the future, and one just before now has expired");
		ring.flush(now + 0x1FFu);
		check(ring.liveCount() == 1, "the record lives until its end time past the wrap");
		ring.flush(now + 0x200u);
		check(ring.liveCount() == 0, "the record expires at its end time past the wrap");
	}

	// clear() empties the ring and what is staged
	{
		SpawnRing<TestRecord> ring(4);
		appendRecords(ring, 2, 1000);
		ring.flush(0);
		ring.append(TestRecord{7}, 1000);
		ring.clear();
		ring.flush(0);
		check(ring.liveCount() == 0, "nothing is live after clear()");
	}

	// Records that last longer don't hold back shorter-lived ones
	{
		LifetimeRings<TestRecord> rings(8, {1000, 2000});
		rings.append(TestRecord{1}, 5000, 5000);
		rings.append(TestRecord{2}, 1000, 1000);
		rings.append(TestRecord{3}, 1001, 1001);
		rings.flush(0);
		check(rings.liveCount() == 3, "each record is live");
		check(rings.all().size() == 3 && rings.all()[0].liveCount() == 1 && rings.all()[1].liveCount() == 1 && rings.all()[2].liveCount() == 1,
			"each goes to the ring for its lifetime, up to and including the longest that ring takes");
		rings.flush(1500);
		check(rings.liveCount() == 1, "the shorter-lived expire though a longer-lived one came first");
	}

	// The rings share one limit, and the shorter-lived records take the space first
	{
		LifetimeRings<TestRecord> rings(4, {1000});
		for (uint32_t i = 0; i < 3; ++i)
		{
			rings.append(TestRecord{i}, 5000, 5000);
			rings.append(TestRecord{i}, 500, 500);
		}
		rings.flush(0);
		check(rings.liveCount() == 4 && rings.droppedCount() == 2, "together they hold no more than the limit");
		check(rings.all()[0].liveCount() == 3 && rings.all()[1].liveCount() == 1, "the shorter-lived go first");
		rings.setLimit(2);
		rings.append(TestRecord{9}, 5000, 5000);
		rings.flush(500);
		check(rings.liveCount() == 2, "space freed in one ring can be used in another");
		rings.append(TestRecord{9}, 500, 1000);
		rings.flush(500);
		check(rings.liveCount() == 2 && rings.droppedCount() == 3, "a lowered limit drops new records");
	}

	std::printf("%d checks, %d failures\n", checks, failures);
	return (failures == 0) ? 0 : 1;
}
