/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
/*
 * mapgrid.cpp
 *
 * Functions for storing objects in a quad-tree like object over the map.
 * The objects are stored in the quad-tree.
 *
 */
#include "lib/framework/types.h"
#include "objects.h"
#include "map.h"

#include "mapgrid.h"
#include "pointtree.h"
#include "ai.h"
#include "game_world.h"
#include "perfcounters.h"

#include <algorithm>
#include <cstdlib>
#include <memory>


static PointTree *gridPointTree = nullptr;  // A quad-tree-like object.
static unsigned gridPersonCount = 0;
static bool gridDirty = false;
static PointTree::Filter *gridFiltersUnseen;
static PointTree::Filter *gridFiltersDroidsByPlayer;
static PointTree::Filter *gridFiltersDroidsRepairCandidates;

/// Per-owner bitmaps over 4x4-tile cells, for gridNoTargetCandidates(). Bit (cx, cy) of present[Q] is set if a
/// droid or structure of Q was put in the grid in that cell, and of targeting[Q] if one of them held a target in
/// its first weapon slot at the reset or has taken one since.
struct GridTargetCells
{
	static const int CELL_SHIFT = TILE_SHIFT + 2;  // 4x4 tiles
	int32_t worldWidth = 0, worldHeight = 0;       // map size in world units (0 when there is no map, which never skips)
	unsigned cellsX = 0, cellsY = 0;
	size_t wordsPerRow = 0;
	uint32_t ownersPresent = 0, ownersTargeting = 0;  // owners with any bit set in present / targeting
	std::vector<uint64_t> present[MAX_PLAYERS];
	std::vector<uint64_t> targeting[MAX_PLAYERS];

	void reset(int32_t mapWidth, int32_t mapHeight)
	{
		worldWidth = std::max(mapWidth, 0) << TILE_SHIFT;
		worldHeight = std::max(mapHeight, 0) << TILE_SHIFT;
		cellsX = (worldWidth + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT;
		cellsY = (worldHeight + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT;
		wordsPerRow = (cellsX + 63) / 64;
		for (unsigned q = 0; q < MAX_PLAYERS; ++q)
		{
			present[q].assign(wordsPerRow * cellsY, 0);
			targeting[q].assign(wordsPerRow * cellsY, 0);
		}
		ownersPresent = ownersTargeting = 0;
	}
	// The cell of a world coordinate, clamped to the map. Clamping is monotone, so a position inside a query's
	// square lands in a cell inside the clamped square's cells.
	unsigned cellX(int64_t x) const { return (unsigned)(std::min<int64_t>(std::max<int64_t>(x, 0), worldWidth - 1) >> CELL_SHIFT); }
	unsigned cellY(int64_t y) const { return (unsigned)(std::min<int64_t>(std::max<int64_t>(y, 0), worldHeight - 1) >> CELL_SHIFT); }
	static uint32_t packCell(unsigned cx, unsigned cy) { return cy << 16 | cx; }
	void mark(bool targetingMap, unsigned owner, uint32_t cell)
	{
		const unsigned cx = cell & 0xFFFF, cy = cell >> 16;
		if (owner >= MAX_PLAYERS || cx >= cellsX || cy >= cellsY)
		{
			return;  // not in the grid (UINT32_MAX), or a cell of a different map
		}
		std::vector<uint64_t> &bits = targetingMap ? targeting[owner] : present[owner];
		bits[cy * wordsPerRow + cx / 64] |= uint64_t(1) << (cx % 64);
		(targetingMap ? ownersTargeting : ownersPresent) |= 1u << owner;
	}
};
static GridTargetCells gridTargetCells;
static_assert(MAX_PLAYERS <= 32, "GridTargetCells owner masks are 32 bits");

static bool objectHasTarget(const BASE_OBJECT *psObj)
{
	return psObj->type == OBJ_DROID ? ((const DROID *)psObj)->psActionTarget[0] != nullptr
	       : psObj->type == OBJ_STRUCTURE ? ((const STRUCTURE *)psObj)->psTarget[0] != nullptr
	       : false;
}

/// Put a droid or structure that gridReset() just inserted at its position into gridTargetCells.
static void gridTargetCellsAdd(BASE_OBJECT *psObj)
{
	GridTargetCells &cells = gridTargetCells;
	if (cells.cellsX == 0 || cells.cellsY == 0)
	{
		psObj->gridCell = UINT32_MAX;
		return;
	}
	psObj->gridCell = GridTargetCells::packCell(cells.cellX(psObj->pos.x), cells.cellY(psObj->pos.y));
	cells.mark(false, psObj->player, psObj->gridCell);
	if (objectHasTarget(psObj))
	{
		cells.mark(true, psObj->player, psObj->gridCell);
	}
}

/// One result buffer per live GridQuery, indexed by nesting depth.
/// The pool grows on-demand. Each buffer is its own allocation, so growing the pool never moves a buffer that a live GridQuery points at.
struct GridQueryBuffer
{
	GridList objects;
	// Set by gridStartIterateWithKeys() and gridSubQuery(): each result's grid key, in step with `objects`, and
	// the query answered. x, y and radius mean nothing unless hasKeys.
	std::vector<uint64_t> keys;
	bool hasKeys = false;
	int32_t x = 0, y = 0;
	uint32_t radius = 0;
};
static std::vector<std::unique_ptr<GridQueryBuffer>> gridQueryBuffers;
static unsigned gridQueryDepth = 0;

/// Buffers allocated at init by gridInitialise(). Normal play nests only a few deep, so the pool is not expected to grow past this.
static const unsigned GRID_QUERY_BUFFERS_PREALLOCATED = 8;

/// Nesting past the preallocated buffers is logged, and nesting to this depth ASSERTs (to help track down perf or logic issues - normal depth should be substantially less).
static const unsigned GRID_QUERY_DEPTH_SUSPICIOUS = 16;

// initialise the grid system
bool gridInitialise()
{
	ASSERT(gridPointTree == nullptr, "gridInitialise already called, without calling gridShutDown.");
	gridPointTree = new PointTree;
	gridFiltersUnseen = new PointTree::Filter[MAX_PLAYERS];
	gridFiltersDroidsByPlayer = new PointTree::Filter[MAX_PLAYERS];
	gridFiltersDroidsRepairCandidates = new PointTree::Filter[MAX_PLAYERS];

	ASSERT(gridQueryDepth == 0, "gridInitialise called with %u grid queries still live", gridQueryDepth);
	gridQueryBuffers.clear();
	gridQueryBuffers.reserve(GRID_QUERY_BUFFERS_PREALLOCATED);
	for (unsigned i = 0; i < GRID_QUERY_BUFFERS_PREALLOCATED; ++i)
	{
		gridQueryBuffers.push_back(std::make_unique<GridQueryBuffer>());
	}

	return true;  // Yay, nothing failed!
}

// reset the grid system
void gridReset(GameWorld& world)
{
	gridPointTree->clear();
	gridPersonCount = 0;
	gridTargetCells.reset(world.map.width, world.map.height);

	// Put all existing objects into the point tree.
	for (unsigned player = 0; player < MAX_PLAYERS; player++)
	{
		for (DROID* psObj : world.objects.droids[player])
		{
			if (!psObj->died)
			{
				gridPointTree->insert(psObj, psObj->pos.x, psObj->pos.y);
				gridTargetCellsAdd(psObj);
				gridPersonCount += psObj->droidType == DROID_PERSON;
				for (unsigned char& viewer : psObj->seenThisTick)
				{
					viewer = 0;
				}
			}
		}
		for (BASE_OBJECT* psObj : world.objects.structures[player])
		{
			if (!psObj->died)
			{
				gridPointTree->insert(psObj, psObj->pos.x, psObj->pos.y);
				gridTargetCellsAdd(psObj);
				for (unsigned char& viewer : psObj->seenThisTick)
				{
					viewer = 0;
				}
			}
		}
	}
	for (BASE_OBJECT* psObj : world.objects.features[0])
	{
		if (!psObj->died)
		{
			gridPointTree->insert(psObj, psObj->pos.x, psObj->pos.y);
			for (unsigned char& viewer : psObj->seenThisTick)
			{
				viewer = 0;
			}
		}
	}

	gridPointTree->sort();

	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		gridFiltersUnseen[player].reset(*gridPointTree);
		gridFiltersDroidsByPlayer[player].reset(*gridPointTree);
		gridFiltersDroidsRepairCandidates[player].reset(*gridPointTree);
	}

	gridDirty = false;
}

void gridMarkDirty()
{
	gridDirty = true;
}

void gridResetIfDirty(GameWorld& world)
{
	if (gridDirty)
	{
		gridReset(world);
	}
}

bool gridNoTargetCandidates(unsigned player, int32_t x, int32_t y, uint32_t radius)
{
	const GridTargetCells &cells = gridTargetCells;
	if (cells.cellsX == 0 || cells.cellsY == 0 || player >= MAX_PLAYERS)
	{
		return false;
	}
	// The cells of the query's square, in which the grid looks for objects' reset positions (as PointTree::query)
	const unsigned cx0 = cells.cellX((int64_t)x - radius), cx1 = cells.cellX((int64_t)x + radius);
	const unsigned cy0 = cells.cellY((int64_t)y - radius), cy1 = cells.cellY((int64_t)y + radius);
	const unsigned w0 = cx0 / 64, w1 = cx1 / 64;
	const uint64_t firstMask = ~uint64_t(0) << (cx0 % 64);
	const uint64_t lastMask = ~uint64_t(0) >> (63 - cx1 % 64);
	for (unsigned q = 0; q < MAX_PLAYERS; ++q)
	{
		// The scan's test, applied to each object's live owner: allied objects offer only the target they hold
		const bool allied = aiCheckAlliances(q, player);
		if (((allied ? cells.ownersTargeting : cells.ownersPresent) >> q & 1) == 0)
		{
			continue;
		}
		const uint64_t *bits = (allied ? cells.targeting[q] : cells.present[q]).data();
		for (unsigned cy = cy0; cy <= cy1; ++cy)
		{
			const uint64_t *row = bits + cy * cells.wordsPerRow;
			for (unsigned w = w0; w <= w1; ++w)
			{
				uint64_t mask = ~uint64_t(0);
				if (w == w0)
				{
					mask &= firstMask;
				}
				if (w == w1)
				{
					mask &= lastMask;
				}
				if (row[w] & mask)
				{
					return false;
				}
			}
		}
	}
	return true;
}

void gridNoteTargeting(const BASE_OBJECT *psObj)
{
	gridTargetCells.mark(true, psObj->player, psObj->gridCell);
}

void gridNoteOwnerChange(const BASE_OBJECT *psObj)
{
	// Under its new owner the object is a candidate wherever an object of that owner would be
	gridTargetCells.mark(false, psObj->player, psObj->gridCell);
	gridTargetCells.mark(true, psObj->player, psObj->gridCell);
}

unsigned gridLivePersonCount()
{
	return gridPersonCount;
}

// shutdown the grid system
void gridShutDown()
{
	delete gridPointTree;
	gridPointTree = nullptr;
	delete[] gridFiltersUnseen;
	gridFiltersUnseen = nullptr;
	delete[] gridFiltersDroidsByPlayer;
	gridFiltersDroidsByPlayer = nullptr;
	delete[] gridFiltersDroidsRepairCandidates;
	gridFiltersDroidsRepairCandidates = nullptr;

	ASSERT(gridQueryDepth == 0, "gridShutDown called with %u grid queries still live", gridQueryDepth);
	gridQueryBuffers.clear();
}

static bool isInRadius(int32_t x, int32_t y, uint32_t radius)
{
	// cast to int64 to avoid integer overflow
	return ((int64_t)x * (int64_t)x + (int64_t)y * (int64_t)y) <= ((int64_t)radius * (int64_t)radius);
}

/// Claims the next result buffer, adding one to the pool if every existing buffer is in use.
/// It stays claimed until the GridQuery built from the returned slot is destroyed.
/// The buffer keeps the capacity its last use grew it to.
static GridQueryBuffer &gridClaimBuffer(unsigned &slot)
{
	slot = gridQueryDepth;
	if (slot == gridQueryBuffers.size())
	{
		if (slot < GRID_QUERY_DEPTH_SUSPICIOUS)
		{
			debug(LOG_INFO, "Grid queries nested %u deep, growing the buffer pool beyond its preallocated %u", slot + 1, GRID_QUERY_BUFFERS_PREALLOCATED);
		}
		ASSERT(slot != GRID_QUERY_DEPTH_SUSPICIOUS, "Grid queries nested %u deep - check the code!", slot + 1);
		gridQueryBuffers.push_back(std::make_unique<GridQueryBuffer>());
	}
	GridQueryBuffer &buffer = *gridQueryBuffers[slot];
	buffer.hasKeys = false;  // the keyed factories set this after filling the buffer
	return buffer;
}

GridQuery::~GridQuery()
{
	ASSERT(gridQueryDepth == slot + 1, "GridQuery released out of order, expected slot %u but this is %u", gridQueryDepth - 1, slot);
	gridQueryDepth = slot;
}

// initialise the grid system to start iterating through units that
// could affect a location (x,y in world coords)
template<class Condition>
static const GridList *gridStartIterateFiltered(unsigned &slot, int32_t x, int32_t y, uint32_t radius, PointTree::Filter *filter, Condition const &condition)
{
	WZ_PERF_SCOPE(T_gridQuery);
	WZ_PERF_COUNT(C_gridQueries, 1);
	PointTree::ResultVector &found = (filter == nullptr)
	                                 ? gridPointTree->query(x, y, radius)
	                                 : gridPointTree->query(*filter, x, y, radius);

	// The results are compacted in place first and copied out second - tested faster than filtering
	// straight into the result buffer, due to compiler handling of possible aliasing.
	PointTree::ResultVector::iterator w = found.begin(), i;
	for (i = w; i != found.end(); ++i)
	{
		BASE_OBJECT *obj = static_cast<BASE_OBJECT *>(*i);
		if (!condition.test(obj))  // Check if we should skip this object.
		{
			filter->erase(gridPointTree->lastFilteredQueryIndices[i - found.begin()]);  // Stop the object from appearing in future searches.
		}
		else if (isInRadius(obj->pos.x - x, obj->pos.y - y, radius))  // Check that search result is less than radius (since they can be up to a factor of sqrt(2) more).
		{
			*w = *i;
			++w;
		}
	}
	found.erase(w, i);  // Erase all points that were a bit too far.

	GridList &gridList = gridClaimBuffer(slot).objects;
	gridList.resize(found.size());
	for (unsigned n = 0; n < gridList.size(); ++n)
	{
		gridList[n] = (BASE_OBJECT *)found[n];
	}
	WZ_PERF_COUNT(C_gridResultsReturned, gridList.size());
	++gridQueryDepth;
	return &gridList;
}

/// gridStartIterate(x, y, radius) that also keeps each result's grid key (see gridStartIterateWithKeys).
static const GridList *gridStartIterateKeyed(unsigned &slot, int32_t x, int32_t y, uint32_t radius)
{
	WZ_PERF_SCOPE(T_gridQuery);
	WZ_PERF_COUNT(C_gridQueries, 1);
	PointTree::ResultVector &found = gridPointTree->queryWithKeys(x, y, radius);
	PointTree::KeyVector &foundKeys = gridPointTree->lastQueryKeys;

	// Same compaction as gridStartIterateFiltered() with ConditionTrue, keeping the keys in step.
	unsigned w = 0;
	for (unsigned i = 0; i < found.size(); ++i)
	{
		BASE_OBJECT *obj = static_cast<BASE_OBJECT *>(found[i]);
		if (isInRadius(obj->pos.x - x, obj->pos.y - y, radius))
		{
			found[w] = found[i];
			foundKeys[w] = foundKeys[i];
			++w;
		}
	}

	GridQueryBuffer &buffer = gridClaimBuffer(slot);
	buffer.objects.resize(w);
	buffer.keys.resize(w);
	for (unsigned n = 0; n < w; ++n)
	{
		buffer.objects[n] = (BASE_OBJECT *)found[n];
		buffer.keys[n] = foundKeys[n];
	}
	buffer.hasKeys = true;
	buffer.x = x;
	buffer.y = y;
	buffer.radius = radius;
	WZ_PERF_COUNT(C_gridResultsReturned, w);
	++gridQueryDepth;
	return &buffer.objects;
}

template<class Condition>
static const GridList *gridStartIterateFilteredArea(unsigned &slot, int32_t x, int32_t y, int32_t x2, int32_t y2, Condition const &condition)
{
	WZ_PERF_SCOPE(T_gridQuery);
	WZ_PERF_COUNT(C_gridQueries, 1);
	PointTree::ResultVector &found = gridPointTree->query(x, y, x2, y2);

	GridList &gridList = gridClaimBuffer(slot).objects;
	gridList.resize(found.size());
	for (unsigned n = 0; n < gridList.size(); ++n)
	{
		gridList[n] = (BASE_OBJECT *)found[n];
	}
	WZ_PERF_COUNT(C_gridResultsReturned, gridList.size());
	++gridQueryDepth;
	return &gridList;
}

struct ConditionTrue
{
	bool test(BASE_OBJECT *) const
	{
		return true;
	}
};

GridQuery gridStartIterate(int32_t x, int32_t y, uint32_t radius)
{
	unsigned slot;
	const GridList *results = gridStartIterateFiltered(slot, x, y, radius, nullptr, ConditionTrue());
	return GridQuery(slot, results);
}

GridQuery gridStartIterateArea(int32_t x, int32_t y, uint32_t x2, uint32_t y2)
{
	unsigned slot;
	const GridList *results = gridStartIterateFilteredArea(slot, x, y, x2, y2, ConditionTrue());
	return GridQuery(slot, results);
}

struct ConditionDroidsByPlayer
{
	ConditionDroidsByPlayer(int32_t player_) : player(player_) {}
	bool test(BASE_OBJECT *obj) const
	{
		return obj->type == OBJ_DROID && obj->player == player;
	}
	int player;
};

GridQuery gridStartIterateDroidsByPlayer(int32_t x, int32_t y, uint32_t radius, int player)
{
	unsigned slot;
	const GridList *results = gridStartIterateFiltered(slot, x, y, radius, &gridFiltersDroidsByPlayer[player], ConditionDroidsByPlayer(player));
	return GridQuery(slot, results);
}

struct ConditionDroidCandidateForRepair
{
	ConditionDroidCandidateForRepair(int32_t player_) : player(player_) {}
	bool test(BASE_OBJECT *obj) const
	{
		if (obj->type != OBJ_DROID) return false;
		const DROID *psDroid = (const DROID*) obj;
		const bool isOwnOrAlly = psDroid->player == player || aiCheckAlliances(psDroid->player, player);
		const bool isVTOL = psDroid->getPropulsionStats()->propulsionType == PROPULSION_TYPE_LIFT;
		// either it's a ground unit, or it's a VTOL on ground
		const bool isOnGround = (!isVTOL) || (isVTOL && (psDroid->sMove.Status == MOVEINACTIVE && psDroid->sMove.iVertSpeed == 0));
		// Note: no check for droidIsDamaged(psDroid) this is intentional
		return !psDroid->died && isOwnOrAlly && isOnGround;
	}
	int player;
};

GridQuery gridStartIterateRepairCandidates(int32_t x, int32_t y, uint32_t radius, int player)
{
	unsigned slot;
	const GridList *results = gridStartIterateFiltered(slot, x, y, radius, &gridFiltersDroidsRepairCandidates[player], ConditionDroidCandidateForRepair(player));
	return GridQuery(slot, results);
}

struct ConditionUnseen
{
	ConditionUnseen(int32_t player_) : player(player_) {}
	bool test(BASE_OBJECT *obj) const
	{
		// Skip dead objects (the grid keeps them until its next rebuild), so visibility never marks one seen
		// or fires eventObjectSeen for it.
		return obj->seenThisTick[player] < UINT8_MAX && !obj->died;
	}
	int player;
};

GridQuery gridStartIterateUnseen(int32_t x, int32_t y, uint32_t radius, int player)
{
	unsigned slot;
	const GridList *results = gridStartIterateFiltered(slot, x, y, radius, &gridFiltersUnseen[player], ConditionUnseen(player));
	return GridQuery(slot, results);
}

GridQuery gridStartIterateWithKeys(int32_t x, int32_t y, uint32_t radius)
{
	unsigned slot;
	const GridList *results = gridStartIterateKeyed(slot, x, y, radius);
	return GridQuery(slot, results);
}

GridQuery gridSubQuery(const GridQuery &parent, int32_t x, int32_t y, uint32_t radius)
{
	const GridQueryBuffer &from = *gridQueryBuffers[parent.slot];
	// A parent without keys can't be filtered by key. Answer from the grid instead.
	ASSERT_OR_RETURN(gridStartIterate(x, y, radius), from.hasKeys, "gridSubQuery from a query that did not keep its keys");
	// A direct query selects by key square, then by live circle, so both of the sub-query's must lie inside
	// the parent's (with the same center, both reduce to radius <= parent radius).
	const int64_t dx = (int64_t)x - from.x, dy = (int64_t)y - from.y;
	ASSERT(std::abs(dx) + radius <= from.radius && std::abs(dy) + radius <= from.radius
	       && (dx * dx + dy * dy) <= (int64_t)(from.radius - radius) * (from.radius - radius),
	       "gridSubQuery (%d,%d r%u) not covered by its parent (%d,%d r%u)", x, y, radius, from.x, from.y, from.radius);

	const int32_t minXo = x - radius, maxXo = x + radius, minYo = y - radius, maxYo = y + radius;

	unsigned slot;
	GridQueryBuffer &to = gridClaimBuffer(slot);
	to.objects.clear();
	to.keys.clear();
	for (size_t i = 0; i < from.objects.size(); ++i)
	{
		BASE_OBJECT *obj = from.objects[i];
		if (PointTree::keyInSquare(from.keys[i], minXo, minYo, maxXo, maxYo) && isInRadius(obj->pos.x - x, obj->pos.y - y, radius))
		{
			to.objects.push_back(obj);
			to.keys.push_back(from.keys[i]);
		}
	}
	to.hasKeys = true;
	to.x = x;
	to.y = y;
	to.radius = radius;
	++gridQueryDepth;

#if defined(DEBUG)
	{
		// Must equal the direct query as a set (the order is not part of the contract).
		GridQuery direct = gridStartIterate(x, y, radius);
		GridList a = to.objects, b = direct.results();
		std::sort(a.begin(), a.end());
		std::sort(b.begin(), b.end());
		ASSERT(a == b, "gridSubQuery (%d,%d r%u) of (%d,%d r%u) returned %zu objects, direct query %zu", x, y, radius, from.x, from.y, from.radius, a.size(), b.size());
	}
#endif

	return GridQuery(slot, &to.objects);
}
