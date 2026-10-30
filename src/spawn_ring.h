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
/** @file spawn_ring.h
 * A persistent GPU vertex buffer of spawn records, used as a circular buffer.
 *
 * Records are written once, when spawned, and the vertex shader evaluates them against the current time.
 * New records are staged during the frame and flushed once per frame with at most two buffer updates.
 * Live records are never overwritten: when the ring is full, the newest spawns are dropped.
 */

#ifndef __INCLUDED_SRC_SPAWN_RING_H__
#define __INCLUDED_SRC_SPAWN_RING_H__

#include "lib/ivis_opengl/gfx_api.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

template<typename Record>
class SpawnRing
{
public:
	explicit SpawnRing(size_t capacity) : capacity(capacity), limit(capacity), endTimes(capacity, 0) {}

	/// Creates the GPU buffer (zeroed records, which the shaders treat as expired)
	void create(const std::string& name)
	{
		buffer.reset(gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer,
			gfx_api::context::buffer_storage_hint::dynamic_draw, name));
		std::vector<Record> zeros(capacity, Record{});
		buffer->upload(zeros.size() * sizeof(Record), zeros.data());
	}

	void destroy()
	{
		buffer.reset();
		clear();
	}

	/// At most this many records are live (up to the capacity). Lowering it drops new spawns until enough expire.
	void setLimit(size_t newLimit)
	{
		limit = std::min(newLimit, capacity);
	}

	/// Stages a record for this frame's flush. `endTime` is the graphicsTime (ms) after which it has expired.
	void append(const Record& record, uint32_t endTime)
	{
		staging.emplace_back(record, endTime);
	}

	/// Expires old records, from the oldest end (a long-lived record holds back later ones, which collapse in the shader)
	void expire(uint32_t now)
	{
		while (live > 0 && static_cast<int32_t>(now - endTimes[tail]) >= 0)
		{
			tail = (tail + 1) % capacity;
			--live;
		}
	}

	/// Expires old records and uploads this frame's new ones (without a buffer, it only does the bookkeeping)
	void flush(uint32_t now)
	{
		expire(now);
		// New records that have already expired take no space (ex. from ticks run back to back while fast-forwarding)
		staging.erase(std::remove_if(staging.begin(), staging.end(),
			[now](const std::pair<Record, uint32_t>& staged) { return static_cast<int32_t>(now - staged.second) >= 0; }),
			staging.end());
		if (staging.empty())
		{
			return;
		}
		size_t count = staging.size();
		const size_t space = (live < limit) ? limit - live : 0;
		if (count > space)
		{
			dropped += count - space;
			count = space;
		}
		records.clear();
		for (size_t i = 0; i < count; ++i)
		{
			records.push_back(staging[i].first);
			endTimes[(head + i) % capacity] = staging[i].second;
		}
		const size_t first = std::min(count, capacity - head);
		const size_t second = count - first;
		const auto flag = gfx_api::buffer::update_flag::non_overlapping_updates_promise;
		if (buffer && first > 0)
		{
			buffer->update(head * sizeof(Record), first * sizeof(Record), records.data(), flag);
		}
		if (buffer && second > 0)
		{
			buffer->update(0, second * sizeof(Record), records.data() + first, flag);
		}
		head = (head + count) % capacity;
		live += count;
		staging.clear();
	}

	/// The live window [tail, head), oldest first, as up to two (first record, count) ranges
	std::array<std::pair<size_t, size_t>, 2> liveRanges() const
	{
		std::array<std::pair<size_t, size_t>, 2> ranges = {{{tail, 0}, {0, 0}}};
		if (tail + live <= capacity)
		{
			ranges[0].second = live;
		}
		else
		{
			ranges[0].second = capacity - tail;
			ranges[1].second = live - ranges[0].second;
		}
		return ranges;
	}

	void clear()
	{
		staging.clear();
		head = tail = live = 0;
	}

	gfx_api::buffer* gpuBuffer() const { return buffer.get(); }
	size_t liveCount() const { return live; }
	uint64_t droppedCount() const { return dropped; }

private:
	size_t capacity;
	size_t limit;
	std::unique_ptr<gfx_api::buffer> buffer;
	std::vector<std::pair<Record, uint32_t>> staging;
	std::vector<Record> records;
	std::vector<uint32_t> endTimes;
	size_t head = 0;
	size_t tail = 0;
	size_t live = 0;
	uint64_t dropped = 0;
};

/// Several SpawnRings, split by how long records last (so short-lived ones don't wait behind others to expire)
template<typename Record>
class LifetimeRings
{
public:
	/// `lifetimes` (ms, ascending) are the longest each ring takes. One more ring takes the rest.
	LifetimeRings(size_t capacity, std::vector<uint32_t> lifetimes) : limit(capacity), lifetimes(std::move(lifetimes))
	{
		for (size_t i = 0; i <= this->lifetimes.size(); ++i)
		{
			rings.emplace_back(capacity);
		}
	}

	bool create(const std::string& name)
	{
		for (SpawnRing<Record>& ring : rings)
		{
			ring.create(name);
		}
		return std::all_of(rings.begin(), rings.end(), [](const SpawnRing<Record>& ring) { return ring.gpuBuffer() != nullptr; });
	}

	void destroy()
	{
		for (SpawnRing<Record>& ring : rings)
		{
			ring.destroy();
		}
	}

	/// The limit for all the rings together
	void setLimit(size_t newLimit) { limit = newLimit; }

	void append(const Record& record, uint32_t lifetime, uint32_t endTime)
	{
		const auto ring = std::lower_bound(lifetimes.begin(), lifetimes.end(), lifetime) - lifetimes.begin();
		rings[static_cast<size_t>(ring)].append(record, endTime);
	}

	/// If the new records don't all fit, the shorter-lived go first
	void flush(uint32_t now)
	{
		for (SpawnRing<Record>& ring : rings)
		{
			ring.expire(now);
		}
		const size_t live = liveCount();
		size_t space = (live < limit) ? limit - live : 0;
		for (SpawnRing<Record>& ring : rings)
		{
			const size_t before = ring.liveCount();
			ring.setLimit(before + space);
			ring.flush(now);
			space -= ring.liveCount() - before;
		}
	}

	void clear()
	{
		for (SpawnRing<Record>& ring : rings)
		{
			ring.clear();
		}
	}

	size_t liveCount() const
	{
		size_t count = 0;
		for (const SpawnRing<Record>& ring : rings)
		{
			count += ring.liveCount();
		}
		return count;
	}

	uint64_t droppedCount() const
	{
		uint64_t count = 0;
		for (const SpawnRing<Record>& ring : rings)
		{
			count += ring.droppedCount();
		}
		return count;
	}

	const std::vector<SpawnRing<Record>>& all() const { return rings; }

private:
	size_t limit;
	std::vector<uint32_t> lifetimes;
	std::vector<SpawnRing<Record>> rings;
};

#endif // __INCLUDED_SRC_SPAWN_RING_H__
