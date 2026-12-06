// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/** \file
 *  Flow field build. See congestion_overlay.h.
 */

#include "congestion_overlay.h"

#include "lib/framework/frame.h"

#include "objects.h"
#include "ai.h"          // aiCheckAlliances, alliances
#include "map.h"
#include "game_world.h"
#include "droid.h"

#include "lib/framework/trig.h"
#include "corridor_map.h"
#include "corridor_gate.h"
#include "pathfinding_backend.h"
#include "perfcounters.h"

#include <algorithm>
#include <cstdio>

namespace
{

// Tiles of halo stamped around each droid, so paths keep a little clear of
// friendly traffic rather than grazing it.
const int FOOTPRINT_RADIUS = 1;

// One droid's contribution to the flow field: its body-facing unit vector at
// this length, summed per tile. A stopped droid still contributes, it faces
// where it is pushing, which is what an opposing search needs to see.
const int32_t FLOW_UNIT = 64;

// One droid's contribution to the mass channel, per stamped tile. Equal to
// FLOW_UNIT so a tile's mass and the L1 length of its summed flow compare
// directly: aligned occupants keep the flow near or above the mass, idle or
// canceled occupants leave it far below.
const int32_t MASS_UNIT = 64;

// The multiplier the fold applies to each value it visits, in visit order. The sequence depends only on
// the position in that order, never on the values, so it is built once per map size and reused. The
// overlays are built on the main thread, so the cache needs no guard.
const std::vector<uint32_t> &checksumFactors(size_t count)
{
	static std::vector<uint32_t> factors;
	if (factors.size() != count)
	{
		factors.resize(count);
		uint32_t factor = 0;
		for (size_t i = 0; i < count; ++i)
		{
			factors[i] = (factor = 3 * factor + 1);
		}
	}
	return factors;
}

// The fold over every cell of the overlay, which defines the checksum. Debug builds check foldChecksumTouched()
// against it.
[[maybe_unused]] uint32_t foldChecksum(const DynamicCostOverlay &overlay)
{
	const size_t flowCells = overlay.flowX.size();
	const size_t massCells = overlay.mass.size();
	const std::vector<uint32_t> &factors = checksumFactors(2 * flowCells + massCells);
	uint32_t checksum = 0;
	for (size_t i = 0; i < flowCells; ++i)
	{
		checksum ^= static_cast<uint16_t>(overlay.flowX[i]) * factors[2 * i];
		checksum ^= static_cast<uint16_t>(overlay.flowY[i]) * factors[2 * i + 1];
	}
	for (size_t i = 0; i < massCells; ++i)
	{
		checksum ^= overlay.mass[i] * factors[2 * flowCells + i];
	}
	return checksum;
}

// The same fold over the cells in `touched`, each listed once. It equals foldChecksum(overlay) whenever
// `touched` covers every stamped cell (an unstamped cell adds nothing to the XOR).
uint32_t foldChecksumTouched(const DynamicCostOverlay &overlay, const std::vector<uint32_t> &touched)
{
	const size_t flowCells = overlay.flowX.size();
	const size_t massCells = overlay.mass.size();
	const std::vector<uint32_t> &factors = checksumFactors(2 * flowCells + massCells);
	uint32_t checksum = 0;
	for (uint32_t i : touched)
	{
		checksum ^= static_cast<uint16_t>(overlay.flowX[i]) * factors[2 * i];
		checksum ^= static_cast<uint16_t>(overlay.flowY[i]) * factors[2 * i + 1];
		checksum ^= overlay.mass[i] * factors[2 * flowCells + i];
	}
	return checksum;
}

// The cells each overlay stamped this build, each listed once (touchedBy holds one bit per player).
// Lives across builds. reset() clears the previous build's marks from its lists, so a build that leaves early
// can't spoil the next one's checksum. Main thread only, like the overlays.
static_assert(MAX_PLAYERS <= 16, "touchedBy packs one bit per player into a uint16_t");
struct TouchedCells
{
	std::vector<uint16_t> touchedBy;                 ///< per cell, bit `player` set once that overlay lists the cell
	std::vector<uint32_t> perPlayer[MAX_PLAYERS];    ///< the cells each overlay stamped, in first-stamp order

	void reset(size_t cells)
	{
		if (touchedBy.size() != cells)
		{
			touchedBy.assign(cells, 0);
		}
		else
		{
			clearMarks();
		}
		for (auto &list : perPlayer)
		{
			list.clear();
		}
	}

	void record(int player, size_t idx)
	{
		const uint16_t bit = static_cast<uint16_t>(1u << player);
		if ((touchedBy[idx] & bit) == 0)
		{
			touchedBy[idx] |= bit;
			perPlayer[player].push_back(static_cast<uint32_t>(idx));
		}
	}

private:
	void clearMarks()
	{
		for (const auto &list : perPlayer)
		{
			for (uint32_t idx : list)
			{
				touchedBy[idx] = 0;
			}
		}
	}
};

} // anonymous namespace

std::vector<std::shared_ptr<const DynamicCostOverlay>> buildCongestionOverlays(uint32_t buildTime, bool consumeFlow, bool consumeMass)
{
	WZ_PERF_SCOPE(T_congestionOverlay);
	const int width = gameWorld.map.width;
	const int height = gameWorld.map.height;
	const size_t cells = static_cast<size_t>(width) * static_cast<size_t>(height);

	// One writable overlay per player that has droids. Players ascending, so the
	// build order is fixed.
	std::vector<std::shared_ptr<DynamicCostOverlay>> building(MAX_PLAYERS);
	for (int player = 0; player < MAX_PLAYERS; ++player)
	{
		if (gameWorld.objects.droids[player].empty())
		{
			continue;
		}
		auto overlay = std::make_shared<DynamicCostOverlay>();
		overlay->gameTime = buildTime;
		overlay->cohortPlayer = player;
		overlay->consumeFlow = consumeFlow;
		overlay->consumeMass = consumeMass;
		overlay->width = width;
		overlay->height = height;
		overlay->flowX.assign(cells, 0);
		overlay->flowY.assign(cells, 0);
		overlay->mass.assign(cells, 0);
		building[player] = std::move(overlay);
	}

	// Mass keeps off the passage interiors of corridors the gate currently
	// holds contested: metering and lane handling govern that traffic, and
	// pricing the canceled head-on core of a managed pass pushes routes onto
	// worse alternates the machinery would have threaded. An uncontested
	// interior keeps its mass, a parked crowd there is exactly the signal the
	// term exists for, and so do mouth zones and open ground. The gate
	// updates earlier in the same tick, so the contest state read here is the
	// tick's own and a loaded game reconstructs it from synced state.
	// Without the corridor features there is no manager, so mass applies
	// everywhere.
	const CorridorMap *interiorMask = pathfindingCorridorLanesEnabled() ? gameWorld.map.corridors.get() : nullptr;

	// The cells each overlay stamps, for the checksum fold.
	static TouchedCells touched;
	touched.reset(cells);

	// Stamp every droid into the overlays that treat it as own or allied. Owners
	// ascending, then each list in its stored order, so the sum is deterministic.
	for (int owner = 0; owner < MAX_PLAYERS; ++owner)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[owner])
		{
			const int cx = map_coord(psDroid->pos.x);
			const int cy = map_coord(psDroid->pos.y);
			const bool flowDroid = !psDroid->isVtol();
			const int32_t fx = flowDroid ? iSinR(psDroid->rot.direction, FLOW_UNIT) : 0;
			const int32_t fy = flowDroid ? iCosR(psDroid->rot.direction, FLOW_UNIT) : 0;

			// The droid's own overlay records its stamp and goal, for the searches that leave its group out.
			if (consumeFlow && flowDroid && building[owner])
			{
				const Vector2i goalPos = psDroid->sMove.destination;
				const uint32_t goal = goalPos != Vector2i(0, 0) && worldOnMap(gameWorld.map, goalPos.x, goalPos.y)
				                      ? static_cast<uint32_t>(map_coord(goalPos.x) + map_coord(goalPos.y) * width) + 1 : 0;
				building[owner]->ownStamps.push_back({psDroid->id, static_cast<int16_t>(cx), static_cast<int16_t>(cy),
				                                      static_cast<int16_t>(fx), static_cast<int16_t>(fy), goal});
			}

			for (int player = 0; player < MAX_PLAYERS; ++player)
			{
				const auto &overlay = building[player];
				if (!overlay)
				{
					continue;
				}
				if (player != owner && !aiCheckAlliances(player, owner))
				{
					continue;   // enemy units contribute nothing, preserving the block
				}
				for (int dy = -FOOTPRINT_RADIUS; dy <= FOOTPRINT_RADIUS; ++dy)
				{
					const int y = cy + dy;
					if (y < 0 || y >= height)
					{
						continue;
					}
					for (int dx = -FOOTPRINT_RADIUS; dx <= FOOTPRINT_RADIUS; ++dx)
					{
						const int x = cx + dx;
						if (x < 0 || x >= width)
						{
							continue;
						}
						const size_t idx = static_cast<size_t>(x) + static_cast<size_t>(y) * static_cast<size_t>(width);
						if (flowDroid)
						{
							touched.record(player, idx);
							overlay->flowX[idx] = static_cast<int16_t>(std::clamp<int32_t>(overlay->flowX[idx] + fx, INT16_MIN, INT16_MAX));
							overlay->flowY[idx] = static_cast<int16_t>(std::clamp<int32_t>(overlay->flowY[idx] + fy, INT16_MIN, INT16_MAX));
							const CorridorTileId interiorCorridor = interiorMask != nullptr ? interiorMask->interiorCorridor(x, y) : -1;
							if (interiorCorridor < 0 || !corridorContested(gameWorld, static_cast<unsigned>(player), interiorCorridor))
							{
								overlay->mass[idx] = static_cast<uint16_t>(std::min<int32_t>(overlay->mass[idx] + MASS_UNIT, UINT16_MAX));
							}
						}
					}
				}
			}
		}
	}


	std::vector<std::shared_ptr<const DynamicCostOverlay>> result(MAX_PLAYERS);
	for (int player = 0; player < MAX_PLAYERS; ++player)
	{
		if (building[player])
		{
			building[player]->checksum = foldChecksumTouched(*building[player], touched.perPlayer[player]);
#if defined(DEBUG)
			ASSERT(building[player]->checksum == foldChecksum(*building[player]),
			       "touched-cell fold disagrees with the full fold for player %d", player);
#endif
			result[player] = building[player];
		}
	}
	return result;
}

std::shared_ptr<const GroupFlowMap> buildGroupFlowMap(const DynamicCostOverlay &overlay, uint32_t key)
{
	auto built = std::make_shared<GroupFlowMap>();
	built->key = key;
	int x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
	for (const OwnFlowStamp &stamp : overlay.ownStamps)
	{
		if (stamp.goal == key)
		{
			x0 = std::min<int>(x0, stamp.cx - FOOTPRINT_RADIUS);
			y0 = std::min<int>(y0, stamp.cy - FOOTPRINT_RADIUS);
			x1 = std::max<int>(x1, stamp.cx + FOOTPRINT_RADIUS);
			y1 = std::max<int>(y1, stamp.cy + FOOTPRINT_RADIUS);
		}
	}
	if (x0 > x1)
	{
		return built;   // no droid has this goal
	}
	built->x0 = x0;
	built->y0 = y0;
	built->w = x1 - x0 + 1;
	built->h = y1 - y0 + 1;
	built->fx.assign(static_cast<size_t>(built->w) * static_cast<size_t>(built->h), 0);
	built->fy.assign(static_cast<size_t>(built->w) * static_cast<size_t>(built->h), 0);
	for (const OwnFlowStamp &stamp : overlay.ownStamps)
	{
		if (stamp.goal != key)
		{
			continue;
		}
		for (int dy = -FOOTPRINT_RADIUS; dy <= FOOTPRINT_RADIUS; ++dy)
		{
			for (int dx = -FOOTPRINT_RADIUS; dx <= FOOTPRINT_RADIUS; ++dx)
			{
				const size_t i = static_cast<size_t>(stamp.cx + dx - x0) + static_cast<size_t>(stamp.cy + dy - y0) * static_cast<size_t>(built->w);
				built->fx[i] += stamp.fx;
				built->fy[i] += stamp.fy;
			}
		}
	}
	return built;
}
