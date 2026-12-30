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
/** @file
 *  A* based path finding
 *  See http://en.wikipedia.org/wiki/A*_search_algorithm for more information.
 *  How this works:
 *  * First time (in a given tick)  that some droid  wants to pathfind  to a particular
 *    destination,  the A*  algorithm from source to  destination is used.  The desired
 *    destination,  and the nearest  reachable point  to the  destination is saved in a
 *    Context.
 *  * Second time (in a given tick)  that some droid wants to  pathfind to a particular
 *    destination,  the appropriate  Context is found,  and the A* algorithm is used to
 *    find a path from the nearest reachable point to the destination  (which was saved
 *    earlier), to the source.
 *  * Subsequent times  (in a given tick) that some droid wants to pathfind to a parti-
 *    cular destination,  the path is looked up in appropriate Context.  If the path is
 *    not already known,  the A* weights are adjusted, and the previous A*  pathfinding
 *    is continued until the new source is reached.  If the new source is  not reached,
 *    the droid is  on a  different island than the previous droid,  and pathfinding is
 *    restarted from the first step.
 *  Each path worker caches pathfinding maps from A* in a LRU list, within kPathContextBudget.
 *  The PathNode heap contains the priority-heap-sorted nodes which are to be explored. The
 *  path back is stored in pages of PathExploredTile entries (see PathSearchBuffers).
 */

#ifndef WZ_TESTING
#include "lib/framework/frame.h"
#include "lib/gamelib/gtime.h"
#include "lib/framework/hash_combine.h"

#include "astar.h"
#include "map.h"
#endif

#include <list>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <memory>
#include <iterator>
#include <cstddef>
#include <type_traits>

#include "lib/netplay/sync_debug.h"
#include "game_world.h"
#include "congestion_overlay.h"
#include "pathfinding_backend.h"
#include "corridor_map.h"
#include "perfcounters.h"

#if WZ_PATHFINDING_INSTRUMENTATION
uint64_t *g_pathNodesExpanded = nullptr;
#endif

/// A coordinate.
struct PathCoord
{
	PathCoord(): x(0), y(0) {}
	PathCoord(int16_t x_, int16_t y_) : x(x_), y(y_) {}
	bool operator ==(PathCoord const &z) const
	{
		return x == z.x && y == z.y;
	}
	bool operator !=(PathCoord const &z) const
	{
		return !(*this == z);
	}

	int16_t x, y;
};

/** The structure to store a node of the route in node table
 *
 *  @ingroup pathfinding
 */
struct PathNode
{
	bool operator <(PathNode const &z) const
	{
		// Sort descending est, fallback to ascending dist, fallback to sorting by position.
		if (est  != z.est)
		{
			return est  > z.est;
		}
		if (dist != z.dist)
		{
			return dist < z.dist;
		}
		if (p.x  != z.p.x)
		{
			return p.x  < z.p.x;
		}
		return p.y  < z.p.y;
	}

	PathCoord p;                    // Map coords.
	unsigned  dist, est;            // Distance so far and estimate to end.
};
struct PathExploredTile
{
	int8_t   dx, dy;                // Offset from previous point in the route.
	bool     visited;
	unsigned dist;                  // Shortest known distance to tile.
};
// An entry is only meaningful once the current search has written it (see PathSearchBuffers).
static_assert(std::is_trivially_copyable<PathExploredTile>::value, "PathExploredTile is plain data");

/// Pages of explored tiles for one worker's searches. A page never moves while the pool exists, and is reused once
/// handed back. Pages that a stretch of quieter ticks didn't need are freed (see endTick()).
class PathPagePool
{
public:
	static constexpr int kPageShift = 3;
	static constexpr int kPageSize = 1 << kPageShift;

	struct Page
	{
		uint64_t written;               ///< Bit per tile, set once the current search writes the tile.
		PathExploredTile tiles[kPageSize * kPageSize];
	};

	PathPagePool() = default;
	PathPagePool(const PathPagePool &) = delete;
	PathPagePool &operator=(const PathPagePool &) = delete;

	/// A page with no tile written.
	Page *take()
	{
		if (freePages.empty())
		{
			chunks.emplace_back(new Page[kPagesPerChunk]);
			for (size_t i = kPagesPerChunk; i > 0; --i)
			{
				freePages.push_back(&chunks.back()[i - 1]);
			}
		}
		Page *page = freePages.back();
		freePages.pop_back();
		page->written = 0;
		tickPeak = std::max(tickPeak, ++pagesInUse);
		return page;
	}

	void give(Page *page)
	{
		freePages.push_back(page);
		--pagesInUse;
	}

	/// Ends a tick. Every page must have been handed back.
	/// Once no tick has used half the pages held for kTrimDelay of game time, frees those that the quieter ticks didn't need.
	void endTick(uint32_t newGameTime)
	{
		ASSERT(pagesInUse == 0, "%zu path pages still in use", pagesInUse);
		if (tickPeak * 2 >= chunks.size() * kPagesPerChunk)
		{
			quiet = false;
		}
		else if (!quiet)
		{
			quiet = true;
			quietSince = newGameTime;
			quietPeak = tickPeak;
		}
		else
		{
			quietPeak = std::max(quietPeak, tickPeak);
			if (newGameTime - quietSince >= kTrimDelay)
			{
				keepPages(quietPeak);
				quiet = false;
			}
		}
		tickPeak = 0;
	}

	/// Counts open-list memory of the searches using the pool.
	void addOpenListBytes(size_t bytes)
	{
		openListBytes += bytes;
	}
	void removeOpenListBytes(size_t bytes)
	{
		openListBytes -= bytes;
	}

	/// Memory of the pages taken and not yet handed back, and of the open lists of the searches using the pool.
	size_t bytesInUse() const
	{
		return pagesInUse * sizeof(Page) + openListBytes;
	}

private:
	static constexpr size_t kPagesPerChunk = 256;
	static constexpr uint32_t kTrimDelay = 10 * GAME_TICKS_PER_SEC;

	/// Frees the chunks not needed for `pages` pages. Every page must have been handed back.
	void keepPages(size_t pages)
	{
		const size_t keepChunks = (pages + kPagesPerChunk - 1) / kPagesPerChunk;
		if (keepChunks >= chunks.size())
		{
			return;
		}
		chunks.resize(keepChunks);
		freePages.clear();
		for (const std::unique_ptr<Page[]> &chunk : chunks)
		{
			for (size_t i = kPagesPerChunk; i > 0; --i)
			{
				freePages.push_back(&chunk[i - 1]);
			}
		}
	}

	std::vector<std::unique_ptr<Page[]>> chunks;
	std::vector<Page *> freePages;
	size_t pagesInUse = 0;
	size_t openListBytes = 0;
	size_t tickPeak = 0;                ///< Most pages in use at once since the last endTick().
	bool quiet = false;                 ///< Whether the ticks since quietSince all used under half the pages held.
	uint32_t quietSince = 0;
	size_t quietPeak = 0;               ///< Most pages in use at once since quietSince.
};

/// The explored tiles and open list of one search, kept per worker thread across ticks. Tiles are stored in pages
/// of kPageSize x kPageSize, taken from the worker's PathPagePool as the search first reaches each page and handed
/// back when the next search begins or the buffers are dropped. Tiles are reachable only through explored() and
/// explore(), which check the page's written bits, so an entry left by an earlier search is never read.
class PathSearchBuffers
{
public:
	std::vector<PathNode> nodes;        ///< Edge of the explored region. Cleared by beginSearch().

	PathSearchBuffers() = default;
	PathSearchBuffers(const PathSearchBuffers &) = delete;
	PathSearchBuffers &operator=(const PathSearchBuffers &) = delete;
	PathSearchBuffers(PathSearchBuffers &&other) noexcept
	{
		*this = std::move(other);
	}
	PathSearchBuffers &operator=(PathSearchBuffers &&other) noexcept
	{
		if (this != &other)
		{
			releasePages();
			nodes = std::move(other.nodes);
			pageOf = std::move(other.pageOf);
			usedBlocks = std::move(other.usedBlocks);
			pool = other.pool;
			blocksWide = other.blocksWide;
			other.pool = nullptr;
			other.nodes.clear();
			other.pageOf.clear();
			other.usedBlocks.clear();
		}
		return *this;
	}
	~PathSearchBuffers()
	{
		releasePages();
	}

	/// Starts a search over a `width` x `height` map with no tile explored and an empty open list.
	void beginSearch(PathPagePool &searchPool, int width, int height)
	{
		nodes.clear();
		releasePages();
		pool = &searchPool;
		pool->addOpenListBytes(nodes.capacity() * sizeof(PathNode));
		blocksWide = (width + kPageSize - 1) >> kPageShift;
		pageOf.resize(static_cast<size_t>(blocksWide) * static_cast<size_t>((height + kPageSize - 1) >> kPageShift), nullptr);
	}

	/// Hands the current search's pages back to the pool, and stops counting its open list there.
	void releasePages()
	{
		if (pool == nullptr)
		{
			return;
		}
		for (uint32_t block : usedBlocks)
		{
			pool->give(pageOf[block]);
			pageOf[block] = nullptr;
		}
		usedBlocks.clear();
		pool->removeOpenListBytes(nodes.capacity() * sizeof(PathNode));
		pool = nullptr;
	}

	/// Adds `node` to the open list.
	WZ_DECL_ALWAYS_INLINE void pushNode(const PathNode &node)
	{
		const size_t capacity = nodes.capacity();
		nodes.push_back(node);
		std::push_heap(nodes.begin(), nodes.end());
		if (nodes.capacity() != capacity)
		{
			pool->addOpenListBytes((nodes.capacity() - capacity) * sizeof(PathNode));
		}
	}

	/// The entry of tile (x, y) if the current search wrote it, else null.
	PathExploredTile *explored(int x, int y)
	{
		Page *page = pageOf[blockOf(x, y)];
		if (page == nullptr)
		{
			return nullptr;
		}
		const unsigned bit = bitOf(x, y);
		return (page->written >> bit) & 1 ? &page->tiles[bit] : nullptr;
	}

	/// The entry of tile (x, y), marked as the current search's, for it to write.
	PathExploredTile &explore(int x, int y)
	{
		const size_t block = blockOf(x, y);
		Page *&page = pageOf[block];
		if (page == nullptr)
		{
			page = pool->take();
			usedBlocks.push_back(static_cast<uint32_t>(block));
		}
		const unsigned bit = bitOf(x, y);
		page->written |= uint64_t(1) << bit;
		return page->tiles[bit];
	}

private:
	using Page = PathPagePool::Page;
	static constexpr int kPageShift = PathPagePool::kPageShift;
	static constexpr int kPageSize = PathPagePool::kPageSize;

	size_t blockOf(int x, int y) const
	{
		return static_cast<size_t>(x >> kPageShift) + static_cast<size_t>(y >> kPageShift) * static_cast<size_t>(blocksWide);
	}
	static unsigned bitOf(int x, int y)
	{
		return static_cast<unsigned>(((y & (kPageSize - 1)) << kPageShift) | (x & (kPageSize - 1)));
	}

	std::vector<Page *> pageOf;         ///< Page of each kPageSize x kPageSize block of the map, or null.
	std::vector<uint32_t> usedBlocks;   ///< Blocks the current search has a page for.
	PathPagePool *pool = nullptr;
	int blocksWide = 0;
};

struct PathBlockingType
{
	uint32_t gameTime;

	PROPULSION_TYPE propulsion;
	int owner;
	FPATH_MOVETYPE moveType;
};
/// Whether a route for this owner and move type uses the owner's danger map
static bool fpathUsesDangerMap(int owner, FPATH_MOVETYPE moveType)
{
	return !isHumanPlayer(owner) && moveType == FMT_MOVE;
}

/// Pathfinding blocking map
struct PathBlockingMap
{
	bool operator ==(PathBlockingType const &z) const
	{
		if (type.gameTime != z.gameTime ||
		    !fpathIsEquivalentBlocking(type.propulsion, type.owner, type.moveType,
		                               z.propulsion,    z.owner,    z.moveType))
		{
			return false;
		}
		// The danger map kept with the blocking tiles is the owner's own
		const bool danger = fpathUsesDangerMap(type.owner, type.moveType);
		return danger == fpathUsesDangerMap(z.owner, z.moveType) && (!danger || type.owner == z.owner);
	}

	PathBlockingType type;
	int32_t width = 0;	///< width of the map it was built from
	int32_t height = 0;	///< height of the map it was built from
	/// One byte per tile, each holding 0 or 1, which the checksum below relies on.
	std::vector<uint8_t> map;
	std::vector<uint8_t> dangerMap;	// using threatBits
};

struct PathNonblockingArea
{
	PathNonblockingArea() {}
	PathNonblockingArea(StructureBounds const &st) : x1(st.map.x), x2(st.map.x + st.size.x), y1(st.map.y), y2(st.map.y + st.size.y) {}
	bool operator ==(PathNonblockingArea const &z) const
	{
		return x1 == z.x1 && x2 == z.x2 && y1 == z.y1 && y2 == z.y2;
	}
	bool operator !=(PathNonblockingArea const &z) const
	{
		return !(*this == z);
	}
	bool isNonblocking(int x, int y) const
	{
		return x >= x1 && x < x2 && y >= y1 && y < y2;
	}

	int16_t x1 = 0;
	int16_t x2 = 0;
	int16_t y1 = 0;
	int16_t y2 = 0;
};

// Data structures used for pathfinding, can contain cached results.
struct PathfindContext
{
	PathfindContext() : myGameTime(0), reusable(false), blockingMap(nullptr) {}
	bool isBlocked(int x, int y) const
	{
		if (dstIgnore.isNonblocking(x, y))
		{
			return false;  // The path is actually blocked here by a structure, but ignore it since it's where we want to go (or where we came from).
		}
		// Not sure whether the out-of-bounds check is needed, can only happen if pathfinding is started on a blocking tile (or off the map).
		return x < 0 || y < 0 || x >= gameWorld.map.width || y >= gameWorld.map.height || blockingMap->map[x + y * gameWorld.map.width];
	}
	bool isDangerous(int x, int y) const
	{
		return !blockingMap->dangerMap.empty() && blockingMap->dangerMap[x + y * gameWorld.map.width];
	}
	bool matches(const std::shared_ptr<const PathBlockingMap> &blockingMap_, const std::shared_ptr<const DynamicCostOverlay> &overlay_, uint32_t groupKey_, PathCoord tileS_, PathNonblockingArea dstIgnore_) const
	{
		// Must check myGameTime == blockingMap_->type.gameTime, otherwise blockingMap could be a deleted pointer which coincidentally compares equal to the valid pointer blockingMap_.
		// The overlay pointer is part of the key too, so a context built for one cohort's traffic is never reused for another's.
		// So is the group, whose flow the search leaves out.
		return reusable && myGameTime == blockingMap_->type.gameTime && blockingMap == blockingMap_ && overlay == overlay_ && groupKey == groupKey_ && tileS == tileS_ && dstIgnore == dstIgnore_;
	}
	void assign(PathPagePool &pool, const std::shared_ptr<const PathBlockingMap> &blockingMap_, const std::shared_ptr<const DynamicCostOverlay> &overlay_, const std::shared_ptr<const GroupFlowMap> &groupFlow_, uint32_t groupKey_, PathCoord tileS_, PathNonblockingArea dstIgnore_)
	{
		blockingMap = blockingMap_;
		overlay = overlay_;
		groupFlow = groupFlow_;
		groupKey = groupKey_;
		tileS = tileS_;
		dstIgnore = dstIgnore_;
		myGameTime = blockingMap->type.gameTime;
		reusable = false;
		buffers.beginSearch(pool, gameWorld.map.width, gameWorld.map.height);
	}

	PathCoord       tileS;                // Start tile for pathfinding. (May be either source or target tile.)
	uint32_t        myGameTime;
	bool            reusable;             // Whether later jobs to tileS may continue the search.

	PathCoord       nearestCoord;         // Nearest reachable tile to destination.

	PathSearchBuffers buffers;          ///< Explored map (paths leading back to tileS) and open list.
	std::shared_ptr<const PathBlockingMap> blockingMap; ///< Map of blocking tiles for the type of object which needs a path.
	std::shared_ptr<const DynamicCostOverlay> overlay;  ///< Flow soft cost consumed by fpathNewNode, null for the legacy backend.
	std::shared_ptr<const GroupFlowMap> groupFlow;      ///< The searching droid's group's flow, or null.
	uint32_t        groupKey = 0;       ///< groupFlow's key, or 0.
	PathNonblockingArea dstIgnore;      ///< Area of structure at destination which should be considered nonblocking.
};

/// Lists of blocking maps from current tick.
static std::vector<std::shared_ptr<PathBlockingMap>> fpathBlockingMaps;
/// Game time for all blocking maps in fpathBlockingMaps.
static uint32_t fpathCurrentGameTime;

/// A blocking map built in an earlier tick, with a copy of everything its build read (the map size, the scroll
/// limits, the owner's aux map layer and the block map layer). Main thread only (as fpathSetBlockingMap()).
struct PathBlockingMapSource
{
	PROPULSION_TYPE propulsion;
	int owner;
	FPATH_MOVETYPE moveType;
	bool withDanger;
	int32_t width, height;
	WorldScrollLimits scroll;
	std::vector<uint8_t> aux;    ///< auxMap[owner] the map was built from
	std::vector<uint8_t> block;  ///< blockMap[blockSlot] the map was built from
	std::vector<uint8_t> map;
	std::vector<uint8_t> dangerMap;
	uint32_t checksumMap, checksumDangerMap;
};
/// Least recently used first.
static std::vector<std::unique_ptr<PathBlockingMapSource>> fpathBlockingMapSources;
static const size_t MAX_BLOCKING_MAP_SOURCES = 32;

// Convert a direction into an offset
// dir 0 => x = 0, y = -1
static const Vector2i aDirOffset[] =
{
	Vector2i(0, 1),
	Vector2i(-1, 1),
	Vector2i(-1, 0),
	Vector2i(-1, -1),
	Vector2i(0, -1),
	Vector2i(1, -1),
	Vector2i(1, 0),
	Vector2i(1, 1),
};

void fpathHardTableReset()
{
	fpathBlockingMaps.clear();
	fpathBlockingMapSources.clear();
}

/** Get the nearest entry in the open list
 */
/// Takes the current best node, and removes from the node heap.
static inline PathNode fpathTakeNode(std::vector<PathNode> &nodes)
{
	// find the node with the lowest distance
	// if equal totals, give preference to node closer to target
	PathNode ret = nodes.front();

	// remove the node from the list
	std::pop_heap(nodes.begin(), nodes.end());  // Move the best node from the front of nodes to the back of nodes, preserving the heap properties, setting the front to the next best node.
	nodes.pop_back();                           // Pop the best node (which we will be returning).

	return ret;
}

/** Estimate the distance to the target point
 */
static inline unsigned WZ_DECL_PURE fpathEstimate(PathCoord s, PathCoord f)
{
	// Cost of moving horizontal/vertical = 70*2, cost of moving diagonal = 99*2, 99/70 = 1.41428571... ≈ √2 = 1.41421356...
	unsigned xDelta = abs(s.x - f.x), yDelta = abs(s.y - f.y);
	return std::min(xDelta, yDelta) * (198 - 140) + std::max(xDelta, yDelta) * 140;
}
static inline unsigned WZ_DECL_PURE fpathGoodEstimate(PathCoord s, PathCoord f)
{
	// Cost of moving horizontal/vertical = 70*2, cost of moving diagonal = 99*2, 99/70 = 1.41428571... ≈ √2 = 1.41421356...
	return iHypot((s.x - f.x) * 140, (s.y - f.y) * 140);
}

/** Generate a new node
 */
// Flow-cost scale: with facing vectors summed at 64 per body and edge deltas
// at 64 per axis, one opposing body met head-on prices about one tile step.
constexpr int32_t FLOW_COST_SHIFT = 5;
constexpr int32_t FLOW_COST_CAP = 1120;   // at most eight steps of cost from one tile's flow
constexpr int32_t FLOW_DEST_EXEMPT = 840; // no flow pricing within ~6 tiles of the search's own goal
constexpr int32_t MASS_COST_CAP = 1120;   // parity with the flow cap, at most eight steps from one tile's crowd
constexpr int32_t MASS_START_EXEMPT = 420; // no mass pricing within ~3 tiles of the search's start

/// fpathNewNode()'s report of a tile off the map, kept out of line so fpathNewNode() stays small enough to inline.
static WZ_DECL_NOINLINE void fpathNewNodeOffMap(PathCoord pos)
{
	ASSERT(false, "X (%d) or Y (%d) coordinate for path finding node is out of range!", pos.x, pos.y);
}

WZ_DECL_ALWAYS_INLINE static inline void fpathNewNode(PathfindContext &context, PathCoord dest, PathCoord pos, unsigned prevDist, PathCoord prevPos)
{
	if (!((unsigned)pos.x < (unsigned)gameWorld.map.width && (unsigned)pos.y < (unsigned)gameWorld.map.height))
	{
		fpathNewNodeOffMap(pos);
		return;
	}

	// Drop an explored tile before pricing it. Everything below until the node is added only computes into locals.
	const PathExploredTile *const expl = context.buffers.explored(pos.x, pos.y);
	if (expl != nullptr && expl->visited)
	{
		return;  // Already visited this tile. Do nothing.
	}

	// Create the node.
	PathNode node;
	unsigned costFactor = context.isDangerous(pos.x, pos.y) ? 5 : 1;
	Vector2i delta = Vector2i(pos.x - prevPos.x, pos.y - prevPos.y) * 64;
	bool isDiagonal = delta.x && delta.y;
	// Soft cost for arriving at this tile, added on top of the step. Flow
	// prices arriving AGAINST the facing of the units holding the tile, so it
	// depends on the arrival direction, and any tile carrying flow must also
	// skip the interpolation below, whose arithmetic assumes
	// direction-independent step costs.
	unsigned overlayCost = 0;
	bool tileHasFlow = false;
	if (context.overlay)
	{
		const size_t tileIdx = static_cast<size_t>(pos.x) + static_cast<size_t>(pos.y) * gameWorld.map.width;
		if (!context.overlay->flowX.empty())
		{
			const int32_t fx = context.overlay->flowX[tileIdx];
			const int32_t fy = context.overlay->flowY[tileIdx];
			if (context.overlay->consumeFlow)
			{
				// The searching droid's own group is not opposing traffic, so its flow comes out first.
				int32_t ox = fx;
				int32_t oy = fy;
				int32_t gx = 0;
				int32_t gy = 0;
				if (context.groupFlow && context.groupFlow->lookup(pos.x, pos.y, gx, gy))
				{
					ox -= gx;
					oy -= gy;
				}
				tileHasFlow = ox != 0 || oy != 0;
				const int32_t dot = delta.x * ox + delta.y * oy;
				// No flow pricing close to this search's own destination: a goal
				// crowd faces outward, and charging arrivals for their own crowd
				// sends them circling it instead of parking. Note the cached
				// context can run the search reversed, in which case this exempts
				// the origin side instead - measured better than exempting both.
				if (dot < 0 && fpathGoodEstimate(pos, dest) > FLOW_DEST_EXEMPT)
				{
					overlayCost += std::min<int32_t>(FLOW_COST_CAP, -dot >> FLOW_COST_SHIFT);
				}
			}
			if (context.overlay->consumeMass && !context.overlay->mass.empty())
			{
				// Mass prices only tiles whose occupants are not moving
				// coherently. An aligned column's summed facing keeps its L1
				// length near or above the tile's mass, a parked or canceled
				// crowd's falls far below, so single bodies and columns stay
				// free and only real crowds pay. The cost is the same from
				// every arrival direction, so context sharing stays exact.
				// Not destination-exempted: symmetric cost spreads approaches
				// around a goal crowd, the circling risk is specific to
				// directional cost.
				// A droid standing inside a parked crowd must plan out through
				// its neighbors: with those tiles priced, every escape route
				// detours around bodies it could shove past, the first
				// waypoints never clear, and the blocked watchdog cycles it
				// against its own crowd for the rest of the run. The radius
				// keys on the context's start tile, so shared contexts stay
				// valid, and a reversed context exempts the goal side instead,
				// which measured harmless: the crowd tiles beyond the radius
				// still price every approach.
				const int32_t m = context.overlay->mass[tileIdx];
				if (m > 0 && (abs(fx) + abs(fy)) * 2 < m
				    && fpathGoodEstimate(pos, context.tileS) > MASS_START_EXEMPT)
				{
					overlayCost += std::min<int32_t>(MASS_COST_CAP, m);
				}
			}
		}
	}
	node.p = pos;
	node.dist = prevDist + fpathEstimate(prevPos, pos) * costFactor + overlayCost;
	// node.est is worked out below, once node.dist is final.

	if (expl != nullptr)
	{
		Vector2i deltaA = delta;
		Vector2i deltaB = Vector2i(expl->dx, expl->dy);
		Vector2i deltaDelta = deltaA - deltaB;  // Vector pointing from current considered source tile leading to pos, to the previously considered source tile leading to pos.
		// Skip the interpolation when this tile carries overlay cost. It smooths a
		// path by backing the step cost out of the distance, which the extra
		// overlay term would throw off. The overlay cost is the same from either
		// source tile, so both visits skip together and the search stays exact.
		if (overlayCost == 0 && !tileHasFlow && abs(deltaDelta.x) + abs(deltaDelta.y) == 64)
		{
			// prevPos is tile A or B, and pos is tile P. We were previously called with prevPos being tile B or A, and pos tile P.
			// We want to find the distance to tile P, taking into account that the actual shortest path involves coming from somewhere between tile A and tile B.
			// +---+---+
			// |   | P |
			// +---+---+
			// | A | B |
			// +---+---+
			unsigned distA = node.dist - (isDiagonal ? 198 : 140) * costFactor; // If isDiagonal, node is A and expl is B.
			unsigned distB = expl->dist - (isDiagonal ? 140 : 198) * costFactor;
			if (!isDiagonal)
			{
				std::swap(distA, distB);
				std::swap(deltaA, deltaB);
			}
			int gradientX = int(distB - distA) / costFactor;
			if (gradientX > 0 && gradientX <= 98)  // 98 = floor(140/√2), so gradientX <= 98 is needed so that gradientX < gradientY.
			{
				// The distance gradient is now known to be somewhere between the direction from A to P and the direction from B to P.
				static const uint8_t gradYLookup[99] = {140, 140, 140, 140, 140, 140, 140, 140, 140, 140, 140, 140, 139, 139, 139, 139, 139, 139, 139, 139, 139, 138, 138, 138, 138, 138, 138, 137, 137, 137, 137, 137, 136, 136, 136, 136, 135, 135, 135, 134, 134, 134, 134, 133, 133, 133, 132, 132, 132, 131, 131, 130, 130, 130, 129, 129, 128, 128, 127, 127, 126, 126, 126, 125, 125, 124, 123, 123, 122, 122, 121, 121, 120, 119, 119, 118, 118, 117, 116, 116, 115, 114, 113, 113, 112, 111, 110, 110, 109, 108, 107, 106, 106, 105, 104, 103, 102, 101, 100};
				int gradientY = gradYLookup[gradientX];  // = sqrt(140² -  gradientX²), rounded to nearest integer
				unsigned distP = gradientY * costFactor + distB;
				node.dist = distP;
				delta = (deltaA * gradientX + deltaB * (gradientY - gradientX)) / gradientY;
			}
		}
		if (expl->dist <= node.dist)
		{
			return;  // A different path to this tile is shorter.
		}
	}

	node.est = node.dist + fpathGoodEstimate(pos, dest);

	// Remember where we have been, and remember the way back.
	context.buffers.explore(pos.x, pos.y) = PathExploredTile{static_cast<int8_t>(delta.x), static_cast<int8_t>(delta.y), false, node.dist};

	// Add the node to the node heap.
	context.buffers.pushNode(node);
}

/// Recalculates estimates to new tileF tile.
static void fpathAStarReestimate(PathfindContext &context, PathCoord tileF)
{
	for (auto &node : context.buffers.nodes)
	{
		node.est = node.dist + fpathGoodEstimate(node.p, tileF);
	}

	// Changing the estimates breaks the heap ordering. Fix the heap ordering.
	std::make_heap(context.buffers.nodes.begin(), context.buffers.nodes.end());
}

/// Returns nearest explored tile to tileF.
static PathCoord fpathAStarExplore(PathfindContext &context, PathCoord tileF)
{
	PathCoord       nearestCoord(0, 0);
	unsigned        nearestDist = 0xFFFFFFFF;

	// search for a route
	bool foundIt = false;
	while (!context.buffers.nodes.empty() && !foundIt)
	{
		PathNode node = fpathTakeNode(context.buffers.nodes);
		// A node on the open list was written by this search, so its entry is never null (the null arm is defensive).
		PathExploredTile *tile = context.buffers.explored(node.p.x, node.p.y);
		if (tile == nullptr || tile->visited)
		{
			continue;  // Already been here.
		}
		tile->visited = true;

#if WZ_PATHFINDING_INSTRUMENTATION
		if (g_pathNodesExpanded)
		{
			++*g_pathNodesExpanded;
		}
#endif

		// note the nearest node to the target so far
		if (node.est - node.dist < nearestDist)
		{
			nearestCoord = node.p;
			nearestDist = node.est - node.dist;
		}

		if (node.p == tileF)
		{
			// reached the target
			nearestCoord = node.p;
			foundIt = true;  // Break out of loop, but not before inserting neighbour nodes, since the neighbours may be important if the context gets reused.
		}

		// loop through possible moves in 8 directions to find a valid move
		for (unsigned dir = 0; dir < ARRAY_SIZE(aDirOffset); ++dir)
		{
			// Try a new location
			int x = node.p.x + aDirOffset[dir].x;
			int y = node.p.y + aDirOffset[dir].y;

			/*
			   5  6  7
			     \|/
			   4 -I- 0
			     /|\
			   3  2  1
			   odd:orthogonal-adjacent tiles even:non-orthogonal-adjacent tiles
			*/
			if (dir % 2 != 0 && !context.dstIgnore.isNonblocking(node.p.x, node.p.y) && !context.dstIgnore.isNonblocking(x, y))
			{
				int x2, y2;

				// We cannot cut corners
				x2 = node.p.x + aDirOffset[(dir + 1) % 8].x;
				y2 = node.p.y + aDirOffset[(dir + 1) % 8].y;
				if (context.isBlocked(x2, y2))
				{
					continue;
				}
				x2 = node.p.x + aDirOffset[(dir + 7) % 8].x;
				y2 = node.p.y + aDirOffset[(dir + 7) % 8].y;
				if (context.isBlocked(x2, y2))
				{
					continue;
				}
			}

			// See if the node is a blocking tile
			if (context.isBlocked(x, y))
			{
				// tile is blocked, skip it
				continue;
			}

			// Now insert the point into the appropriate list, if not already visited.
			fpathNewNode(context, tileF, PathCoord(x, y), node.dist, node.p);
		}
	}

	return nearestCoord;
}

static void fpathInitContext(PathPagePool &pool, PathfindContext &context, const PATHJOB &job, PathCoord tileS, PathCoord tileRealS, PathCoord tileF, PathNonblockingArea dstIgnore)
{
	context.assign(pool, job.blockingMap, job.overlay, job.groupFlow, job.groupKey, tileS, dstIgnore);

	// Add the start point to the open list
	fpathNewNode(context, tileF, tileRealS, 0, tileRealS);
	ASSERT(!context.buffers.nodes.empty(), "fpathNewNode failed to add node.");
}

class PathfindContextList
{
public:
	struct Iterator
	{
		using iterator_category = std::random_access_iterator_tag;
		using difference_type = std::ptrdiff_t;
		using value_type = PathfindContext;
		using pointer = value_type*;
		using reference = value_type&;

		Iterator(PathfindContextList& list, size_t idx) : m_list(&list), m_idx(idx)
		{}

		reference operator*() const { return m_list->contexts[m_list->orderedIndexes[m_idx]]; }
		pointer operator->() const { return &m_list->contexts[m_list->orderedIndexes[m_idx]]; }

		Iterator& operator++() { ++m_idx; return *this; }
		Iterator operator++(int) { Iterator tmp = *this; ++(*this); return tmp; }

		Iterator& operator--() { --m_idx; return *this; }
		Iterator operator--(int) { Iterator tmp = *this; --(*this); return tmp; }

		Iterator operator+(difference_type n) const { return Iterator(*m_list, m_idx + n); }
		Iterator operator-(difference_type n) const { return Iterator(*m_list, m_idx - n); }
		difference_type operator-(const Iterator& other) const { return m_idx - other.m_idx; }
		Iterator& operator+=(difference_type n) { m_idx += n; return *this; }
		Iterator& operator-=(difference_type n) { m_idx -= n; return *this; }

		reference operator[](difference_type n) const { return m_list->contexts[m_list->orderedIndexes[m_idx + n]]; }

		bool operator== (const Iterator& other) const { return m_idx == other.m_idx; }
		bool operator!= (const Iterator& other) const { return m_idx != other.m_idx; }
		bool operator< (const Iterator& other) const { return m_idx < other.m_idx; }
		bool operator> (const Iterator& other) const { return m_idx > other.m_idx; }
		bool operator<= (const Iterator& other) const { return m_idx <= other.m_idx; }
		bool operator>= (const Iterator& other) const { return m_idx >= other.m_idx; }

	private:
		friend class PathfindContextList;

		PathfindContextList *m_list;
		size_t m_idx;
	};

public:
	PathfindContextList() = default;
	PathfindContextList(const PathfindContextList &) = delete;
	PathfindContextList &operator=(const PathfindContextList &) = delete;

	/// Adds a fresh context at the back, with search buffers kept from a dropped context when any are.
	Iterator emplace();

	void moveToFront(Iterator it); // invalidates any iterators

	/// Drops one context, keeping its search buffers for reuse if there is room. Invalidates any iterators.
	void remove(Iterator it);

	Iterator begin() { return Iterator(*this, 0); }
	Iterator end() { return Iterator(*this, orderedIndexes.size()); }

	/// Drops every context, keeping up to MAX_SPARE_BUFFERS of their search buffers for the next emplace(), and ends the pool's tick.
	void retire(uint32_t newGameTime);

	bool empty() const { return orderedIndexes.empty(); }
	PathfindContext& front() { return contexts[orderedIndexes.front()]; }
	PathfindContext& back() { return contexts[orderedIndexes.back()]; }

	size_t size() const { return orderedIndexes.size(); }

	PathPagePool &pool() { return pagePool; }

	/// Memory held by the contexts' searches.
	size_t bytesInUse() const;

private:
	/// Search buffers kept from dropped contexts. More contexts than this in one tick allocate their own.
	static constexpr size_t MAX_SPARE_BUFFERS = 16;

	/// Hands back the pages of the context in `slot`, and keeps its search buffers if there is room.
	void recycle(size_t slot);

	PathPagePool pagePool;              ///< Declared before the contexts, so it outlives the buffers holding its pages.
	std::vector<PathfindContext> contexts;
	std::vector<size_t> orderedIndexes; ///< Entries of contexts in use, most recently used first.
	std::vector<size_t> freeSlots;      ///< Entries of contexts not in use.
	std::vector<PathSearchBuffers> spareBuffers;
};

PathfindContextList::Iterator PathfindContextList::emplace()
{
	size_t slot;
	if (!freeSlots.empty())
	{
		slot = freeSlots.back();
		freeSlots.pop_back();
	}
	else
	{
		slot = contexts.size();
		contexts.emplace_back();
	}
	if (!spareBuffers.empty())
	{
		contexts[slot].buffers = std::move(spareBuffers.back());
		spareBuffers.pop_back();
	}
	orderedIndexes.push_back(slot);
	return Iterator(*this, orderedIndexes.size() - 1);
}

void PathfindContextList::moveToFront(Iterator it)
{
	auto oIt = orderedIndexes.begin() + it.m_idx;
	std::rotate(orderedIndexes.begin(), oIt, oIt + 1);
}

void PathfindContextList::remove(Iterator it)
{
	const size_t slot = orderedIndexes[it.m_idx];
	orderedIndexes.erase(orderedIndexes.begin() + it.m_idx);
	recycle(slot);
	freeSlots.push_back(slot);
}

void PathfindContextList::recycle(size_t slot)
{
	PathfindContext &ctx = contexts[slot];
	ctx.buffers.releasePages();
	if (spareBuffers.size() < MAX_SPARE_BUFFERS)
	{
		spareBuffers.push_back(std::move(ctx.buffers));
	}
	ctx = PathfindContext();
}

void PathfindContextList::retire(uint32_t newGameTime)
{
	for (size_t slot : orderedIndexes)
	{
		recycle(slot);
	}
	contexts.clear();
	orderedIndexes.clear();
	freeSlots.clear();
	pagePool.endTick(newGameTime);
}

size_t PathfindContextList::bytesInUse() const
{
	// Every context in use has a page table for the whole map, besides its pages.
	const size_t blocksWide = (gameWorld.map.width + PathPagePool::kPageSize - 1) >> PathPagePool::kPageShift;
	const size_t blocksHigh = (gameWorld.map.height + PathPagePool::kPageSize - 1) >> PathPagePool::kPageShift;
	return pagePool.bytesInUse() + orderedIndexes.size() * blocksWide * blocksHigh * sizeof(PathPagePool::Page *);
}

/// The fields PathfindContext::matches() compares, besides the game time. Jobs with equal keys share contexts.
struct PathContextKey
{
	const PathBlockingMap *blockingMap;
	const DynamicCostOverlay *overlay;
	uint32_t groupKey;
	PathCoord tile;
	PathNonblockingArea dstIgnore;

	bool operator==(const PathContextKey &z) const
	{
		return blockingMap == z.blockingMap && overlay == z.overlay && groupKey == z.groupKey && tile == z.tile && dstIgnore == z.dstIgnore;
	}
};

struct PathContextKeyHash
{
	size_t operator()(const PathContextKey &k) const
	{
		size_t h = 0;
		hash_combine(h, k.blockingMap, k.overlay, k.groupKey, k.tile.x, k.tile.y, k.dstIgnore.x1, k.dstIgnore.y1, k.dstIgnore.x2, k.dstIgnore.y2);
		return h;
	}
};

/// The key of the contexts `job` searches, as fpathAStarSearch() derives it.
static PathContextKey fpathContextKey(const PATHJOB &job)
{
	return {job.blockingMap.get(), job.overlay.get(), job.groupKey, PathCoord(map_coord(job.destX), map_coord(job.destY)), PathNonblockingArea(job.dstStructure)};
}

static PathContextKey fpathContextKey(const PathfindContext &context)
{
	return {context.blockingMap.get(), context.overlay.get(), context.groupKey, context.tileS, context.dstIgnore};
}

class FPathExecuteContextImpl : public FPathExecuteContext
{
public:
	virtual ~FPathExecuteContextImpl();

	void resetForNewGameTimeIfNeeded(const PATHJOB& job);
public:
	/// Last recently used list of contexts.
	PathfindContextList fpathContexts;
	/// Used to avoid extra allocations in fpathAStarRoute
	std::vector<Vector2i> pathBuffer;

	/// This tick's jobs by key, in the order they ran.
	std::unordered_map<PathContextKey, std::vector<PATHJOB>, PathContextKeyHash> jobsByKey;
	/// Keys that lost their contexts to kPathContextBudget this tick.
	std::unordered_set<PathContextKey, PathContextKeyHash> droppedKeys;
	uint32_t jobsByKeyGameTime = 0;
};

/// Memory a worker's contexts may hold before the least recently used are dropped.
static constexpr size_t kPathContextBudget = size_t(64) << 20;

FPathExecuteContext::~FPathExecuteContext()
{ }

FPathExecuteContextImpl::~FPathExecuteContextImpl()
{ }

void FPathExecuteContextImpl::resetForNewGameTimeIfNeeded(const PATHJOB& job)
{
	if (!fpathContexts.empty() && job.blockingMap->type.gameTime != fpathContexts.front().myGameTime)
	{
		fpathContexts.retire(job.blockingMap->type.gameTime);
	}
	if (job.blockingMap->type.gameTime != jobsByKeyGameTime)
	{
		jobsByKey.clear();
		droppedKeys.clear();
		jobsByKeyGameTime = job.blockingMap->type.gameTime;
	}
}

std::shared_ptr<FPathExecuteContext> makeFPathExecuteContext()
{
	return std::make_shared<FPathExecuteContextImpl>();
}

// ---- route shaping ----
// Accepted routes are shaped on the path worker threads after the search: the
// spine stands off walls, then each direction offsets to its own right so
// opposing flows sharing a line ride parallel lanes with no crossing points.
// A pure function of the path, the job's blocking snapshot and the load-time
// corridor map, so it is deterministic, identical on every client and stable
// under replanning.

constexpr int32_t WALL_CLEAR = 448;                 // target clearance between the spine and blocking ground
constexpr int32_t KEEP_RIGHT_HALF = 192;            // lateral shift to each route's right, half the opposing separation
constexpr int32_t SUBLANE_STEP = 64;                // id-hashed sub-lane spread around the lane line, so a
                                                    // direction's column marches several files wide, not one
constexpr int32_t KEEP_RIGHT_RAMP = 384;            // the shift ramps in over this much arc from the route start
constexpr int32_t KEEP_RIGHT_DEST_RAMP = 1024;      // and back out over this much before the destination, converging
                                                    // approaches rotate their offsets so crowds must gather unshifted

static bool bendBlockedTile(const PATHJOB *psJob, int tx, int ty)
{
	if (tx < 0 || ty < 0 || tx >= gameWorld.map.width || ty >= gameWorld.map.height)
	{
		return true;
	}
	return psJob->blockingMap->map[tx + ty * gameWorld.map.width];
}

/// The largest outward offset up to want, in 32wu steps, whose landing tile
/// and the tile half a step beyond are both clear, so a shaped point never
/// lands against a wall face. Zero when even the smallest step is blocked.
static int32_t bendAllowedOffset(const PATHJOB *psJob, Vector2i p, Vector2i outwardStep, int32_t want)
{
	for (int32_t o = want; o > 0; o -= 32)
	{
		Vector2i q(p.x + outwardStep.x * o / TILE_UNITS, p.y + outwardStep.y * o / TILE_UNITS);
		Vector2i qm = map_coord(q);
		Vector2i qb = map_coord(Vector2i(q.x + outwardStep.x / 2, q.y + outwardStep.y / 2));
		if (!bendBlockedTile(psJob, qm.x, qm.y) && !bendBlockedTile(psJob, qb.x, qb.y))
		{
			return o;
		}
	}
	return 0;
}

// How far the lane pass looks for room beside the route, and the widest shift
// it will ask for. A fixed lane-width nudge does nothing in a wide channel, so
// the shift follows the room instead.
constexpr int32_t LANE_PROBE_FAR = 8 * TILE_UNITS;
constexpr int32_t KEEP_RIGHT_MAX = 640;

constexpr int32_t WALL_PROBE_STEP = 64;
constexpr int32_t WALL_KEEP = 320;                  // lane offsets stop this far from a wall face

/// Room beside a point on one side, a tile at a time out to LANE_PROBE_FAR.
/// Coarser and longer-reaching than wallDistance, which only needs to resolve
/// the near wall the clearance floor is measured against.
static int32_t laneRoom(const PATHJOB *psJob, Vector2i p, Vector2i stepT)
{
	for (int32_t d = TILE_UNITS; d <= LANE_PROBE_FAR; d += TILE_UNITS)
	{
		Vector2i t = map_coord(Vector2i(p.x + stepT.x * d / TILE_UNITS, p.y + stepT.y * d / TILE_UNITS));
		if (bendBlockedTile(psJob, t.x, t.y))
		{
			return d - TILE_UNITS;
		}
	}
	return LANE_PROBE_FAR;
}

/// Distance from a point to the first blocking tile along a one-tile
/// perpendicular step, probed coarsely, capped just past WALL_CLEAR.
static int32_t wallDistance(const PATHJOB *psJob, Vector2i p, Vector2i stepT)
{
	for (int32_t d = WALL_PROBE_STEP; d <= WALL_CLEAR; d += WALL_PROBE_STEP)
	{
		Vector2i t = map_coord(Vector2i(p.x + stepT.x * d / TILE_UNITS, p.y + stepT.y * d / TILE_UNITS));
		if (bendBlockedTile(psJob, t.x, t.y))
		{
			return d;
		}
	}
	return WALL_CLEAR + WALL_PROBE_STEP;
}

/// Stands the whole route off walls: wherever the path runs beside blocking
/// ground with open ground on the other side, the spine moves away from the
/// wall toward a target clearance, and where walls flank both sides it edges
/// toward the middle. String-pulled routes hug walls along every leg of a
/// corner, not only at the bend, so a bend-scoped standoff leaves the legs
/// scraping - this pass replaces it. It keeps off claimed corridor ground,
/// ramps at the endpoints, probes clearance and limits slope like the lane
/// pass that runs after it, so both directions offset from one
/// wall-respecting spine.
static void fpathWallClearance(const PATHJOB *psJob, MOVE_CONTROL *psMove)
{
	std::vector<Vector2i> &path = psMove->asPath;
	const size_t n = path.size();
	if (n < 4)
	{
		return;
	}
	const CorridorMap *cmap = gameWorld.map.corridors.get();

	static thread_local std::vector<int32_t> arcFwd;
	arcFwd.assign(n, 0);
	for (size_t k = 1; k < n; ++k)
	{
		arcFwd[k] = arcFwd[k - 1] + iHypot(path[k] - path[k - 1]);
	}
	const int32_t total = arcFwd[n - 1];
	if (total < KEEP_RIGHT_RAMP + KEEP_RIGHT_DEST_RAMP)
	{
		return;
	}

	static thread_local std::vector<int32_t> want;
	static thread_local std::vector<Vector2i> awayStep;
	want.assign(n, 0);
	awayStep.assign(n, Vector2i(0, 0));

	for (size_t k = 1; k + 1 < n; ++k)
	{
		Vector2i d = path[k + 1] - path[k - 1];
		int32_t len = iHypot(d);
		if (len == 0)
		{
			continue;
		}
		Vector2i t = map_coord(path[k]);
		if (cmap != nullptr && cmap->claimed(t.x, t.y))
		{
			continue;
		}
		Vector2i right(-d.y * TILE_UNITS / len, d.x * TILE_UNITS / len);
		if (right.x == 0 && right.y == 0)
		{
			continue;
		}
		Vector2i left(-right.x, -right.y);
		const int32_t dR = wallDistance(psJob, path[k], right);
		const int32_t dL = wallDistance(psJob, path[k], left);
		if (dR > WALL_CLEAR && dL > WALL_CLEAR)
		{
			continue;   // open ground both sides
		}
		int32_t desired;
		Vector2i away;
		if (dR <= WALL_CLEAR && dL <= WALL_CLEAR)
		{
			// walls both sides: edge toward the middle
			desired = (std::max(dR, dL) - std::min(dR, dL)) / 2;
			away = dR < dL ? left : right;
		}
		else
		{
			const int32_t nearDist = std::min(dR, dL);
			desired = WALL_CLEAR - nearDist;
			away = dR < dL ? left : right;
		}
		if (desired <= 0)
		{
			continue;
		}
		desired = std::min(desired, desired * arcFwd[k] / KEEP_RIGHT_RAMP);
		desired = std::min(desired, desired * (total - arcFwd[k]) / KEEP_RIGHT_DEST_RAMP);
		if (desired <= 0)
		{
			continue;
		}
		awayStep[k] = away;
		want[k] = bendAllowedOffset(psJob, path[k], away, desired);
	}

	// Slope limit at 1/2 against zero boundaries, steeper than the lane pass
	// so the clearance can develop over the few tiles a leg gives it.
	for (size_t k = 1; k + 1 < n; ++k)
	{
		int32_t seg = arcFwd[k] - arcFwd[k - 1];
		want[k] = std::min(want[k], want[k - 1] + seg / 2);
	}
	for (size_t k = n - 1; k-- > 1; )
	{
		int32_t seg = arcFwd[k + 1] - arcFwd[k];
		want[k] = std::min(want[k], want[k + 1] + seg / 2);
	}

	for (size_t k = 1; k + 1 < n; ++k)
	{
		if (want[k] > 0)
		{
			path[k].x += awayStep[k].x * want[k] / TILE_UNITS;
			path[k].y += awayStep[k].y * want[k] / TILE_UNITS;
		}
	}

}


/// Shifts the whole route to its own right on unclaimed ground, so two
/// opposing flows sharing a line ride parallel offset lines instead of
/// meeting head on, along legs and corners alike, with no crossing points
/// anywhere. Runs after the corner standoff, so both directions offset from
/// one shared spine. The shift ramps in from zero at both route ends, drops
/// to zero on ground the corridor layer claims, is clearance probed per
/// point and slope limited so a clamp never leaves a lateral step.
static void fpathKeepRightOffset(const PATHJOB *psJob, MOVE_CONTROL *psMove)
{
	std::vector<Vector2i> &path = psMove->asPath;
	const size_t n = path.size();
	if (n < 4)
	{
		return;
	}
	// Three sub-lanes per direction, chosen by droid id, so the offset is
	// stable across this droid's reroutes but the column spreads.
	// Mixed before the modulus: synchronised ids are generated with a stride,
	// and a raw modulus collapses every droid into one sub-lane whenever the
	// stride shares a factor with the lane count.
	const int32_t subLane = (static_cast<int32_t>(((psJob->droidID * 2654435761u) >> 16) % 3u) - 1) * SUBLANE_STEP;
	const int32_t laneHalf = KEEP_RIGHT_HALF + subLane;
	const CorridorMap *cmap = gameWorld.map.corridors.get();

	static thread_local std::vector<int32_t> arcFwd;
	arcFwd.assign(n, 0);
	for (size_t k = 1; k < n; ++k)
	{
		arcFwd[k] = arcFwd[k - 1] + iHypot(path[k] - path[k - 1]);
	}
	const int32_t total = arcFwd[n - 1];
	if (total < KEEP_RIGHT_RAMP + KEEP_RIGHT_DEST_RAMP)
	{
		return;  // too short to ramp in and back out
	}

	static thread_local std::vector<int32_t> want;
	static thread_local std::vector<Vector2i> rightStep;
	want.assign(n, 0);
	rightStep.assign(n, Vector2i(0, 0));

	for (size_t k = 1; k + 1 < n; ++k)
	{
		Vector2i d = path[k + 1] - path[k - 1];
		int32_t len = iHypot(d);
		if (len == 0)
		{
			continue;
		}
		Vector2i t = map_coord(path[k]);
		if (cmap != nullptr && cmap->claimed(t.x, t.y))
		{
			continue;
		}
		Vector2i right(-d.y * TILE_UNITS / len, d.x * TILE_UNITS / len);
		if (right.x == 0 && right.y == 0)
		{
			continue;
		}
		// Half the room to this side, so the two directions settle on the
		// quarter points of whatever width the ground offers and each keeps a
		// full half to itself, instead of both riding the middle.
		int32_t target = laneHalf;
		if (pathfindingWideLanesEnabled())
		{
			const int32_t half = laneRoom(psJob, path[k], right) / 2;
			target = std::clamp(half, KEEP_RIGHT_HALF, KEEP_RIGHT_MAX) + subLane;
		}
		int32_t w = target;
		w = std::min(w, target * arcFwd[k] / KEEP_RIGHT_RAMP);
		w = std::min(w, target * (total - arcFwd[k]) / KEEP_RIGHT_DEST_RAMP);
		// The lane offset never presses a route within the keep floor of a
		// wall. The spine's clearance, the lane shift and the follower's
		// chord cutting all spend from one budget, and without a floor the
		// wall-side lane spends it to zero and drives the face.
		const int32_t room = wallDistance(psJob, path[k], right);
		if (room <= WALL_CLEAR)
		{
			w = std::min(w, room - WALL_KEEP);
		}
		if (w <= 0)
		{
			continue;
		}
		rightStep[k] = right;
		want[k] = bendAllowedOffset(psJob, path[k], right, w);
	}

	// A gentler slope than the bend limiter: the offset builds over ~4 tiles,
	// so routes drift into their lane and drift back out approaching claimed
	// ground or a clearance pocket, instead of stepping at the boundary.
	for (size_t k = 1; k + 1 < n; ++k)
	{
		int32_t seg = arcFwd[k] - arcFwd[k - 1];
		want[k] = std::min(want[k], want[k - 1] + seg / 4);
	}
	for (size_t k = n - 1; k-- > 1; )
	{
		int32_t seg = arcFwd[k + 1] - arcFwd[k];
		want[k] = std::min(want[k], want[k + 1] + seg / 4);
	}

	for (size_t k = 1; k + 1 < n; ++k)
	{
		if (want[k] > 0)
		{
			path[k].x += rightStep[k].x * want[k] / TILE_UNITS;
			path[k].y += rightStep[k].y * want[k] / TILE_UNITS;
		}
	}
}
// ---- end route bend shaping ----


static ASR_RETVAL fpathAStarSearch(FPathExecuteContextImpl *ctxImpl, MOVE_CONTROL *psMove, const PATHJOB *psJob)
{
	ASR_RETVAL      retval = ASR_OK;

	bool            mustReverse = true;

	auto& fpathContexts = ctxImpl->fpathContexts;
	const PathCoord tileOrig(map_coord(psJob->origX), map_coord(psJob->origY));
	const PathCoord tileDest(map_coord(psJob->destX), map_coord(psJob->destY));
	const PathNonblockingArea dstIgnore(psJob->dstStructure);

	PathCoord endCoord;  // Either nearest coord (mustReverse = true) or orig (mustReverse = false).

	auto contextIterator = fpathContexts.begin();
	for (; contextIterator != fpathContexts.end(); ++contextIterator)
	{
		if (!contextIterator->matches(psJob->blockingMap, psJob->overlay, psJob->groupKey, tileDest, dstIgnore))
		{
			// This context is not for the same droid type and same destination.
			continue;
		}

		// We have tried going to tileDest before.

		const PathExploredTile *origin = contextIterator->buffers.explored(tileOrig.x, tileOrig.y);
		if (origin != nullptr && origin->visited)
		{
			// Already know the path from orig to dest.
			endCoord = tileOrig;
		}
		else
		{
			// Need to find the path from orig to dest, continue previous exploration.
			fpathAStarReestimate(*contextIterator, tileOrig);
			endCoord = fpathAStarExplore(*contextIterator, tileOrig);
		}

		if (endCoord != tileOrig)
		{
			// orig turned out to be on a different island than what this context was used for, so can't use this context data after all.
			continue;
		}

		mustReverse = false;  // We have the path from the nearest reachable tile to dest, to orig.
		break;  // Found the path! Don't search more contexts.
	}

	if (contextIterator == fpathContexts.end())
	{
		// We did not find an appropriate context. Make one.
		WZ_PERF_COUNT(C_pathContextsAllocated, 1);
		contextIterator = fpathContexts.emplace();

		// Init a new context.
		// We will be searching from orig to dest, since we don't know where the nearest reachable tile to dest is.
		fpathInitContext(fpathContexts.pool(), *contextIterator, *psJob, tileOrig, tileOrig, tileDest, dstIgnore);
		endCoord = fpathAStarExplore(*contextIterator, tileDest);
		contextIterator->nearestCoord = endCoord;
	}

	PathfindContext &context = *contextIterator;

	// return the nearest route if no actual route was found
	if (context.nearestCoord != tileDest)
	{
		retval = ASR_NEAREST;
	}

	// Get route, in reverse order.
	std::vector<Vector2i>& path = ctxImpl->pathBuffer;
	path.clear();

	Vector2i newP(0, 0);
	for (Vector2i p(world_coord(endCoord.x) + TILE_UNITS / 2, world_coord(endCoord.y) + TILE_UNITS / 2); true; p = newP)
	{
		ASSERT_OR_RETURN(ASR_FAILED, worldOnMap(gameWorld.map, p.x, p.y), "Assigned XY coordinates (%d, %d) not on map!", (int)p.x, (int)p.y);
		ASSERT_OR_RETURN(ASR_FAILED, path.size() < (static_cast<size_t>(gameWorld.map.width) * static_cast<size_t>(gameWorld.map.height)), "Pathfinding got in a loop.");

		path.push_back(p);

		const PathExploredTile *tile = context.buffers.explored(map_coord(p.x), map_coord(p.y));
		// The interpolated walk can step into a tile this search never wrote. Read it as a zero step (which the rest
		// of this loop still adjusts away from blocking tiles), whatever an earlier search left in the entry.
		const Vector2i step = tile != nullptr ? Vector2i(tile->dx, tile->dy) : Vector2i(0, 0);
		newP = p - step * (TILE_UNITS / 64);
		Vector2i mapP = map_coord(newP);
		int xSide = newP.x - world_coord(mapP.x) > TILE_UNITS / 2 ? 1 : -1; // 1 if newP is on right-hand side of the tile, or -1 if newP is on the left-hand side of the tile.
		int ySide = newP.y - world_coord(mapP.y) > TILE_UNITS / 2 ? 1 : -1; // 1 if newP is on bottom side of the tile, or -1 if newP is on the top side of the tile.
		if (context.isBlocked(mapP.x + xSide, mapP.y))
		{
			newP.x = world_coord(mapP.x) + TILE_UNITS / 2; // Point too close to a blocking tile on left or right side, so move the point to the middle.
		}
		if (context.isBlocked(mapP.x, mapP.y + ySide))
		{
			newP.y = world_coord(mapP.y) + TILE_UNITS / 2; // Point too close to a blocking tile on rop or bottom side, so move the point to the middle.
		}
		if (map_coord(p) == Vector2i(context.tileS.x, context.tileS.y) || p == newP)
		{
			break;  // We stopped moving, because we reached the destination or the closest reachable tile to context.tileS. Give up now.
		}
	}
	if (retval == ASR_OK)
	{
		// Found exact path, so use exact coordinates for last point, no reason to lose precision
		Vector2i v(psJob->destX, psJob->destY);
		if (mustReverse)
		{
			path.front() = v;
		}
		else
		{
			path.back() = v;
		}
	}

	// Allocate memory
	psMove->asPath.resize(path.size());

	// get the route in the correct order
	// If as I suspect this is to reverse the list, then it's my suspicion that
	// we could route from destination to source as opposed to source to
	// destination. We could then save the reversal. to risky to try now...Alex M
	//
	// The idea is impractical, because you can't guarentee that the target is
	// reachable. As I see it, this is the reason why psNearest got introduced.
	// -- Dennis L.
	//
	// If many droids are heading towards the same destination, then destination
	// to source would be faster if reusing the information in nodeArray. --Cyp
	if (mustReverse)
	{
		// Copy the list, in reverse.
		std::copy(path.rbegin(), path.rend(), psMove->asPath.data());

		if (!context.isBlocked(tileOrig.x, tileOrig.y))  // If blocked, searching from tileDest to tileOrig wouldn't find the tileOrig tile.
		{
			// Next time, search starting from nearest reachable tile to the destination.
			fpathInitContext(fpathContexts.pool(), context, *psJob, tileDest, context.nearestCoord, tileOrig, dstIgnore);
			context.reusable = true;
		}
	}
	else
	{
		// Copy the list.
		std::copy(path.begin(), path.end(), psMove->asPath.data());
	}

	// Move context to beginning of last recently used list.
	if (contextIterator != fpathContexts.begin())  // Not sure whether or not the splice is a safe noop, if equal.
	{
		fpathContexts.moveToFront(contextIterator);
	}

	psMove->destination = psMove->asPath[path.size() - 1];

	return retval;
}

ASR_RETVAL fpathAStarRoute(const std::shared_ptr<FPathExecuteContext>& ctx, MOVE_CONTROL *psMove, PATHJOB *psJob)
{
	WZ_PERF_SCOPE(T_fpathAStarRoute);

	// The job's blocking map and overlay are indexed with the live map's size
	const int32_t liveWidth = gameWorld.map.width;
	const int32_t liveHeight = gameWorld.map.height;
	if (psJob->blockingMap->width != liveWidth || psJob->blockingMap->height != liveHeight
	    || (psJob->overlay != nullptr && (psJob->overlay->width != liveWidth || psJob->overlay->height != liveHeight)))
	{
		ASSERT(false, "Path job for droid %u was queued for a %dx%d map, but the map is now %dx%d",
		       psJob->droidID, (int)psJob->blockingMap->width, (int)psJob->blockingMap->height, (int)liveWidth, (int)liveHeight);
		return ASR_FAILED;
	}

	auto ctxImpl = std::static_pointer_cast<FPathExecuteContextImpl>(ctx);
	ctxImpl->resetForNewGameTimeIfNeeded(*psJob);
	auto &fpathContexts = ctxImpl->fpathContexts;

	const PathContextKey key = fpathContextKey(*psJob);
	std::vector<PATHJOB> &keyJobs = ctxImpl->jobsByKey[key];
	if (ctxImpl->droppedKeys.erase(key) != 0)
	{
		// Rebuild the key's contexts by running its jobs so far this tick again.
		// NOTE: This is exact only while a job reads and changes no context of another key.
		for (size_t i = fpathContexts.size(); i > 0; --i)
		{
			if (fpathContextKey(fpathContexts.begin()[i - 1]) == key)
			{
				fpathContexts.remove(fpathContexts.begin() + (i - 1));
			}
		}
		MOVE_CONTROL discarded;
		for (const PATHJOB &earlier : keyJobs)
		{
			fpathAStarSearch(ctxImpl.get(), &discarded, &earlier);
		}
	}
	keyJobs.push_back(*psJob);

	const ASR_RETVAL retval = fpathAStarSearch(ctxImpl.get(), psMove, psJob);

	// While over budget, drop the least recently used context together with the rest of its key.
	// Keep the one this job used however large.
	while (fpathContexts.size() > 1 && fpathContexts.bytesInUse() > kPathContextBudget)
	{
		const PathContextKey dropped = fpathContextKey(fpathContexts.back());
		if (!fpathContexts.back().reusable)
		{
			fpathContexts.remove(fpathContexts.end() - 1);  // No later job continues it, so there's nothing to rebuild.
			continue;
		}
		ctxImpl->droppedKeys.insert(dropped);
		for (size_t i = fpathContexts.size(); i > 1; --i)
		{
			if (fpathContexts.begin()[i - 1].reusable && fpathContextKey(fpathContexts.begin()[i - 1]) == dropped)
			{
				fpathContexts.remove(fpathContexts.begin() + (i - 1));
			}
		}
	}

	if (retval == ASR_OK || (retval == ASR_NEAREST && psJob->acceptNearest))
	{
		if (pathfindingDirectionalBiasEnabled() && psJob->propulsion != PROPULSION_TYPE_LIFT)
		{
			fpathWallClearance(psJob, psMove);
			fpathKeepRightOffset(psJob, psMove);
		}
	}

	return retval;
}

/// Builds the blocking map (and, if withDanger, the danger map) of `type` from gameWorld.map, with their checksums.
static void fpathBuildBlockingMap(const PathBlockingType &type, bool withDanger, std::vector<uint8_t> &map, std::vector<uint8_t> &dangerMap,
                                  uint32_t &checksumMap, uint32_t &checksumDangerMap)
{
	WZ_PERF_COUNT(C_blockingMapsBuilt, 1);
	const int width = gameWorld.map.width;
	const int height = gameWorld.map.height;
	map.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
	// The checksum visits the tiles in row-major order with one running factor, over both maps.
	uint32_t factor = 0;
	checksumMap = 0;
	checksumDangerMap = 0;
	for (int y = 0; y < height; ++y)
	{
		uint8_t *row = map.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
		fpathBaseBlockingRow(gameWorld.map, y, type.propulsion, type.owner, type.moveType, row);
		for (int x = 0; x < width; ++x)
		{
			factor = 3 * factor + 1;
			checksumMap ^= row[x] * factor;
		}
	}
	dangerMap.clear();
	if (withDanger)
	{
		dangerMap.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
		// auxTile(x, y, owner) row by row. For an owner outside its table auxTile() answers AUXBITS_ALL,
		// threat bit included.
		const bool ownerValid = type.owner >= 0 && type.owner < MAX_PLAYERS + AUX_MAX;
		ASSERT(ownerValid, "invalid player: %d", type.owner);
		for (int y = 0; y < height; ++y)
		{
			uint8_t *row = dangerMap.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
			if (!ownerValid)
			{
				std::fill_n(row, width, 1);
			}
			else
			{
				const uint8_t *aux = gameWorld.map.auxMap[type.owner].get() + static_cast<size_t>(y) * static_cast<size_t>(width);
				for (int x = 0; x < width; ++x)
				{
					row[x] = (aux[x] & AUXBITS_THREAT) != 0;
				}
			}
			for (int x = 0; x < width; ++x)
			{
				factor = 3 * factor + 1;
				checksumDangerMap ^= row[x] * factor;
			}
		}
	}
#if defined(DEBUG)
	// The row fill must answer as the per-tile test does.
	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			const size_t idx = static_cast<size_t>(x) + static_cast<size_t>(y) * static_cast<size_t>(width);
			ASSERT(map[idx] == static_cast<uint8_t>(fpathBaseBlockingTile(gameWorld.map, x, y, type.propulsion, type.owner, type.moveType)),
			       "blocking row disagrees with the tile test at (%d,%d) for propulsion %d owner %d moveType %d", x, y, (int)type.propulsion, type.owner, (int)type.moveType);
			ASSERT(dangerMap.empty() || dangerMap[idx] == static_cast<uint8_t>((auxTile(gameWorld.map, x, y, type.owner) & AUXBITS_THREAT) != 0),
			       "danger row disagrees with auxTile at (%d,%d) for owner %d", x, y, type.owner);
		}
	}
#endif
}

void fpathSetBlockingMap(PATHJOB *psJob)
{
	WZ_PERF_SCOPE(T_fpathSetBlockingMap);
	if (fpathCurrentGameTime != gameTime)
	{
		// New tick, remove maps which are no longer needed.
		fpathCurrentGameTime = gameTime;
		fpathBlockingMaps.clear();
	}

	// Figure out which map we are looking for.
	PathBlockingType type;
	type.gameTime = gameTime;
	type.propulsion = psJob->propulsion;
	type.owner = psJob->owner;
	type.moveType = psJob->moveType;

	// Find the map.
	auto i = std::find_if(fpathBlockingMaps.begin(), fpathBlockingMaps.end(), [&](std::shared_ptr<PathBlockingMap> const &ptr) {
		return *ptr == type;
	});
	if (i == fpathBlockingMaps.end())
	{
		// Didn't find the map, so i does not point to a map.
		auto blockMap = std::make_shared<PathBlockingMap>();
		fpathBlockingMaps.push_back(blockMap);

		// blockMap now points to an empty map with no data. Fill the map.
		blockMap->type = type;
		blockMap->width = gameWorld.map.width;
		blockMap->height = gameWorld.map.height;
		std::vector<uint8_t> &map = blockMap->map;
		uint32_t checksumMap = 0, checksumDangerMap = 0;

		const size_t cells = static_cast<size_t>(gameWorld.map.width) * static_cast<size_t>(gameWorld.map.height);
		const bool withDanger = fpathUsesDangerMap(type.owner, type.moveType);
		const int auxLayer = type.owner;
		const int blockSlot = MAX(0, type.owner - MAX_PLAYERS);  // as fpathBaseBlockingTile() reads it
		const bool canCache = auxLayer >= 0 && auxLayer < MAX_PLAYERS + AUX_MAX && gameWorld.map.auxMap[auxLayer] && gameWorld.map.blockMap[blockSlot];
		const uint8_t *auxNow = canCache ? gameWorld.map.auxMap[auxLayer].get() : nullptr;
		const uint8_t *blockNow = canCache ? gameWorld.map.blockMap[blockSlot].get() : nullptr;
		const WorldScrollLimits &scrollNow = gameWorld.map.scroll;

		// A map of an earlier tick, for the same type, built from the same map data?
		auto source = fpathBlockingMapSources.end();
		if (canCache)
		{
			source = std::find_if(fpathBlockingMapSources.begin(), fpathBlockingMapSources.end(), [&](const std::unique_ptr<PathBlockingMapSource> &src) {
				return src->propulsion == type.propulsion && src->owner == type.owner && src->moveType == type.moveType && src->withDanger == withDanger
				       && src->width == gameWorld.map.width && src->height == gameWorld.map.height
				       && src->scroll.minX == scrollNow.minX && src->scroll.minY == scrollNow.minY && src->scroll.maxX == scrollNow.maxX && src->scroll.maxY == scrollNow.maxY
				       && src->aux.size() == cells && src->block.size() == cells
				       && memcmp(src->aux.data(), auxNow, cells) == 0 && memcmp(src->block.data(), blockNow, cells) == 0;
			});
		}
		if (source != fpathBlockingMapSources.end())
		{
			map = (*source)->map;
			blockMap->dangerMap = (*source)->dangerMap;
			checksumMap = (*source)->checksumMap;
			checksumDangerMap = (*source)->checksumDangerMap;
			std::rotate(source, source + 1, fpathBlockingMapSources.end());  // now the most recently used
		}
		else
		{
			fpathBuildBlockingMap(type, withDanger, map, blockMap->dangerMap, checksumMap, checksumDangerMap);
			if (canCache)
			{
				// Remember it, replacing the least recently used source when there are too many.
				std::unique_ptr<PathBlockingMapSource> src;
				if (fpathBlockingMapSources.size() >= MAX_BLOCKING_MAP_SOURCES)
				{
					src = std::move(fpathBlockingMapSources.front());
					fpathBlockingMapSources.erase(fpathBlockingMapSources.begin());
				}
				else
				{
					src = std::make_unique<PathBlockingMapSource>();
				}
				src->propulsion = type.propulsion;
				src->owner = type.owner;
				src->moveType = type.moveType;
				src->withDanger = withDanger;
				src->width = gameWorld.map.width;
				src->height = gameWorld.map.height;
				src->scroll = scrollNow;
				src->aux.assign(auxNow, auxNow + cells);
				src->block.assign(blockNow, blockNow + cells);
				src->map = map;
				src->dangerMap = blockMap->dangerMap;
				src->checksumMap = checksumMap;
				src->checksumDangerMap = checksumDangerMap;
				fpathBlockingMapSources.push_back(std::move(src));
			}
		}
		syncDebug("blockingMap(%d,%d,%d,%d) = %08X %08X", gameTime, psJob->propulsion, psJob->owner, psJob->moveType, checksumMap, checksumDangerMap);

		psJob->blockingMap = blockMap;
	}
	else
	{
		syncDebug("blockingMap(%d,%d,%d,%d) = cached", gameTime, psJob->propulsion, psJob->owner, psJob->moveType);

		psJob->blockingMap = *i;
	}
}
