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
/**
 * @file fpath.c
 *
 * Interface to the routing functions.
 *
 */

#include <algorithm>
#include <atomic>
#include <future>
#include <thread>
#include <unordered_map>

#include "lib/framework/frame.h"
#include "lib/framework/crc.h"
#include "lib/framework/hash_combine.h"
#include "lib/netplay/sync_debug.h"

#include "lib/framework/wzapp.h"

#include "objects.h"
#include "map.h"
#include "multiplay.h"
#include "astar.h"

#include "fpath.h"
#include "pathfinding_backend.h"
#include "congestion_overlay.h"
#include "lib/framework/profiling.h"
#include "game_world.h"
#include "perfcounters.h"

// If the path finding system is shutdown or not
static std::atomic<bool> fpathQuit{false};

/* Beware: Enabling this will cause significant slow-down. */
#undef DEBUG_MAP

struct PATHRESULT
{
	UDWORD		droidID;	///< Unique droid ID.
	MOVE_CONTROL	sMove;		///< New movement values for the droid.
	FPATH_RETVAL	retval;		///< Result value from path-finding.
	Vector2i        originalDest;   ///< Used to check if the pathfinding job is to the right destination.
};


// threading stuff
using packagedPathJob = wz::packaged_task<PATHRESULT(const std::shared_ptr<FPathExecuteContext>& ctx)>;

struct FpathThreadInfo
{
public:
	FpathThreadInfo()
	{
		mutex = wzMutexCreate();
		semaphore = wzSemaphoreCreate(0);
	}

	~FpathThreadInfo()
	{
		wzMutexDestroy(mutex);
		mutex = nullptr;
		wzSemaphoreDestroy(semaphore);
		semaphore = nullptr;
	}

	FpathThreadInfo(FpathThreadInfo&&) = delete;
	FpathThreadInfo& operator=(FpathThreadInfo&&) = delete;
	FpathThreadInfo(const FpathThreadInfo&) = delete;
	FpathThreadInfo& operator=(const FpathThreadInfo&) = delete;
public:
	WZ_SEMAPHORE *semaphore;
	WZ_MUTEX *mutex;
	std::list<packagedPathJob> pathJobs;
};

static std::vector<WZ_THREAD *> fpathThreads;
static std::vector<std::unique_ptr<FpathThreadInfo>> fpathThreadsInfo;
/// A queued search, with the game time it was queued at. The collection is deferred to a later update
/// than the request, so that time is what decides when the result may be taken rather than whether the
/// worker happens to have finished. Reading readiness instead would make the arrival tick depend on the
/// wall clock.
struct PendingPath
{
	wz::future<PATHRESULT> future;
	uint32_t queuedTime = 0;
	bool queuedInDroidUpdate = false;
};

/// How many droid updates are on the stack. See FPathDroidUpdateScope.
static unsigned fpathDroidUpdateDepth = 0;

FPathDroidUpdateScope::FPathDroidUpdateScope() { ++fpathDroidUpdateDepth; }

FPathDroidUpdateScope::~FPathDroidUpdateScope()
{
	ASSERT(fpathDroidUpdateDepth > 0, "Droid update scope closed without a matching open");
	if (fpathDroidUpdateDepth > 0)
	{
		--fpathDroidUpdateDepth;
	}
}
static std::unordered_map<uint32_t, PendingPath> pathResults;

#ifdef DEBUG
static std::vector<size_t> numJobsPerThreadThisTick;
static uint32_t currentFpathTick = 0;
#endif

constexpr size_t MAX_FPATH_THREADS = 2;

static PATHRESULT fpathExecute(const std::shared_ptr<FPathExecuteContext>& ctx, PATHJOB psJob);


/** This runs in a separate thread */
static int fpathThreadFunc(void *data)
{
	FpathThreadInfo* threadInfo = static_cast<FpathThreadInfo*>(data);
	WZ_SEMAPHORE *fpathSemaphore = threadInfo->semaphore;
	WZ_MUTEX *fpathMutex = threadInfo->mutex;
	std::list<packagedPathJob>& pathJobs = threadInfo->pathJobs;

	// create an fpath astar job context
	auto ctx = makeFPathExecuteContext();

	while (true)
	{
		wzSemaphoreWait(fpathSemaphore);  // Wait until needed.
		wzMutexLock(fpathMutex);

		if (fpathQuit)
		{
			wzMutexUnlock(fpathMutex);
			break;
		}

		if (pathJobs.empty())
		{
			// should not happen - semaphore was signaled!
			ASSERT(!pathJobs.empty(), "Received a signal but no job to consume!");
			wzMutexUnlock(fpathMutex);
			continue;

		}

		WZ_PROFILE_SCOPE(fpathJob);
		// Copy the first job from the queue.
		packagedPathJob job = std::move(pathJobs.front());
		pathJobs.pop_front();

		wzMutexUnlock(fpathMutex);

		job(ctx);
	}
	return 0;
}

static size_t fpathDetermineNumberOfThreads()
{
	auto logicalCPUCount = wzGetLogicalCPUCount();
	if (logicalCPUCount <= 1)
	{
		return 1;
	}
	// subtract one for the main thread
	return std::min<size_t>(logicalCPUCount - 1, MAX_FPATH_THREADS);
}

// initialise the findpath module
static bool fpathInitialise()
{
	// The path system is up
	fpathQuit = false;

	if (fpathThreads.empty())
	{
		auto numThreads = fpathDetermineNumberOfThreads();
		debug(LOG_INFO, "Using threads: %zu", numThreads);
		fpathThreads.resize(numThreads, nullptr);
		fpathThreadsInfo.resize(numThreads);
#ifdef DEBUG
		numJobsPerThreadThisTick.resize(numThreads);
#endif
		for (size_t i = 0; i < fpathThreads.size(); ++i)
		{
			fpathThreadsInfo[i] = std::make_unique<FpathThreadInfo>();
			fpathThreads[i] = wzThreadCreate(fpathThreadFunc, fpathThreadsInfo[i].get(), "wzPath");
			wzThreadStart(fpathThreads[i]);
		}
	}

	return true;
}


static void fpathWaitForIdle()
{
	if (fpathThreads.empty())
	{
		return;
	}

	std::vector<wz::future<PATHRESULT>> fences;
	fences.reserve(fpathThreadsInfo.size());
	for (auto& threadInfo : fpathThreadsInfo)
	{
		packagedPathJob fence([](const std::shared_ptr<FPathExecuteContext>&) { return PATHRESULT(); });
		fences.push_back(fence.get_future());

		wzMutexLock(threadInfo->mutex);
		threadInfo->pathJobs.push_back(std::move(fence));
		wzMutexUnlock(threadInfo->mutex);

		wzSemaphorePost(threadInfo->semaphore);
	}
	for (auto& fence : fences)
	{
		// Only waiting for completion - the (dummy) result is intentionally discarded
		(void)fence.get();
	}
}

static void fpathShutdown()
{
	if (!fpathThreads.empty())
	{
		// Signal the path finding thread(s) to quit
		fpathQuit = true;
		for (size_t i = 0; i < fpathThreadsInfo.size(); ++i)
		{
			wzSemaphorePost(fpathThreadsInfo[i]->semaphore);  // Wake up a thread
		}
		for (size_t i = 0; i < fpathThreads.size(); ++i)
		{
			wzThreadJoin(fpathThreads[i]);
		}
		fpathThreads.clear();
		fpathThreadsInfo.clear();

#ifdef DEBUG
		numJobsPerThreadThisTick.clear();
		currentFpathTick = 0;
#endif
	}
	fpathHardTableReset();
}


/**
 *	Updates the pathfinding system.
 *	@ingroup pathfinding
 */
void fpathUpdate()
{
	// Nothing now
}

static constexpr size_t fpathPropulsionDomain(PROPULSION_TYPE propulsion)
{
	switch (propulsion)
	{
	default:                        return 0;  // Land
	case PROPULSION_TYPE_LIFT:      return 1;  // Air
	case PROPULSION_TYPE_PROPELLOR: return 2;  // Water
	case PROPULSION_TYPE_HOVER:     return 3;  // Land and water
	}
	return 0; // silence compiler warning
}

static inline size_t fpathJobDispatchThreadId(const PATHJOB& job, size_t numThreads)
{
	if (numThreads == 1) { return 0; }

	// Every job that matches a PathfindContext must be processed by the same thread, as the result of fpathAStarRoute is dependent upon jobs
	// within each matching "cohort" having access to the same PathfindContext (and PathfindContexts are not shared between threads).
	//
	// (In other words, the results may slightly differ depending on whether an existing PathfindContext is reused versus starting from scratch.)

	std::size_t h = 0;
	auto domain = fpathPropulsionDomain(job.propulsion);
	const Vector2i tileDest(map_coord(job.destX), map_coord(job.destY));

	// Note: We use part of the behavior of PathfindContext::matches() (which is called by fpathAStarRoute)
	// Specifically, we match using the same logic as fpathIsEquivalentBlocking, plus tileDest
	if (domain == fpathPropulsionDomain(PROPULSION_TYPE_LIFT))
	{
		// Air units ignore move type and player (see: fpathIsEquivalentBlocking)
		// So just use the domain + tileDest
		hash_combine(h, domain, tileDest.x, tileDest.y);
	}
	else
	{
		// All other unit types care about domain + player + moveType (see: fpathIsEquivalentBlocking)
		// So use those + tileDest
		hash_combine(h, domain, job.owner, job.moveType, tileDest.x, tileDest.y);
	}
	return h % numThreads;
}

bool fpathIsEquivalentBlocking(PROPULSION_TYPE propulsion1, int player1, FPATH_MOVETYPE moveType1,
                               PROPULSION_TYPE propulsion2, int player2, FPATH_MOVETYPE moveType2)
{
	auto domain1 = fpathPropulsionDomain(propulsion1);
	auto domain2 = fpathPropulsionDomain(propulsion2);

	if (domain1 != domain2)
	{
		return false;
	}

	if (domain1 == fpathPropulsionDomain(PROPULSION_TYPE_LIFT))
	{
		return true;  // Air units ignore move type and player.
	}

	if (moveType1 != moveType2 || player1 != player2)
	{
		return false;
	}

	return true;
}

static uint8_t prop2bits(PROPULSION_TYPE propulsion)
{
	uint8_t bits;

	switch (propulsion)
	{
	case PROPULSION_TYPE_LIFT:
		bits = AIR_BLOCKED;
		break;
	case PROPULSION_TYPE_HOVER:
		bits = FEATURE_BLOCKED;
		break;
	case PROPULSION_TYPE_PROPELLOR:
		bits = FEATURE_BLOCKED | LAND_BLOCKED;
		break;
	default:
		bits = FEATURE_BLOCKED | WATER_BLOCKED;
		break;
	}
	return bits;
}

// Check if the map tile at a location blocks a droid
bool fpathBaseBlockingTile(const WorldMapState& mapState, SDWORD x, SDWORD y, PROPULSION_TYPE propulsion, int mapIndex, FPATH_MOVETYPE moveType)
{
	/* All tiles outside of the map and on map border are blocking. */
	if (x < 1 || y < 1 || x > mapState.width - 1 || y > mapState.height - 1)
	{
		return true;
	}

	/* Check scroll limits (used in campaign to partition the map. */
	if (propulsion != PROPULSION_TYPE_LIFT && (x < mapState.scroll.minX + 1 || y < mapState.scroll.minY + 1 || x >= mapState.scroll.maxX - 1 || y >= mapState.scroll.maxY - 1))
	{
		// coords off map - auto blocking tile
		return true;
	}
	unsigned aux = auxTile(mapState, x, y, mapIndex);

	int auxMask = 0;
	switch (moveType)
	{
	case FMT_MOVE:   auxMask = AUXBITS_NONPASSABLE; break;   // do not wish to shoot our way through enemy buildings, but want to go through friendly gates (without shooting them)
	case FMT_ATTACK: auxMask = AUXBITS_OUR_BUILDING; break;  // move blocked by friendly building, assuming we do not want to shoot it up en route
	case FMT_BLOCK:  auxMask = AUXBITS_BLOCKING; break;      // Do not wish to tunnel through closed gates or buildings.
	}

	unsigned unitbits = prop2bits(propulsion);  // TODO - cache prop2bits to psDroid, and pass in instead of propulsion type
	if ((unitbits & FEATURE_BLOCKED) != 0 && (aux & auxMask) != 0)
	{
		return true;	// move blocked by building, and we cannot or do not want to shoot our way through anything
	}

	// the MAX hack below is because blockTile() range does not include player-specific versions...
	return (blockTile(mapState, x, y, MAX(0, mapIndex - MAX_PLAYERS)) & unitbits) != 0;  // finally check if move is blocked by propulsion related factors
}

void fpathBaseBlockingRow(const WorldMapState& mapState, SDWORD y, PROPULSION_TYPE propulsion, int mapIndex, FPATH_MOVETYPE moveType, uint8_t *row)
{
	// fpathBaseBlockingTile()'s tests in the same order, with the x-independent ones done once per row.
	// Keep the two in step.
	const int width = mapState.width;
	const bool scrollLimited = propulsion != PROPULSION_TYPE_LIFT;

	// Rows blocked outright: off the map or on its top border, and outside the scroll limits.
	if (y < 1 || y > mapState.height - 1
	    || (scrollLimited && (y < mapState.scroll.minY + 1 || y >= mapState.scroll.maxY - 1)))
	{
		std::fill_n(row, width, 1);
		return;
	}

	// The columns the tile test reads the maps for, [first, last). The rest is blocked.
	int first = 1;
	int last = width;
	if (scrollLimited)
	{
		first = std::max(first, mapState.scroll.minX + 1);
		last = std::min(last, mapState.scroll.maxX - 1);
	}
	first = std::min(first, width);
	last = std::clamp(last, first, width);
	std::fill_n(row, first, 1);
	std::fill_n(row + last, width - last, 1);

	int auxMask = 0;
	switch (moveType)
	{
	case FMT_MOVE:   auxMask = AUXBITS_NONPASSABLE; break;
	case FMT_ATTACK: auxMask = AUXBITS_OUR_BUILDING; break;
	case FMT_BLOCK:  auxMask = AUXBITS_BLOCKING; break;
	}
	const unsigned unitbits = prop2bits(propulsion);
	const bool buildingsBlock = (unitbits & FEATURE_BLOCKED) != 0;

	const size_t rowStart = static_cast<size_t>(y) * static_cast<size_t>(width);
	// For a player index outside its table auxTile() answers AUXBITS_ALL.
	const bool auxValid = mapIndex >= 0 && mapIndex < MAX_PLAYERS + AUX_MAX;
	ASSERT(auxValid, "invalid player: %d", mapIndex);
	if (!auxValid && buildingsBlock && (AUXBITS_ALL & auxMask) != 0)
	{
		std::fill(row + first, row + last, true);
		return;
	}
	const uint8_t *block = mapState.blockMap[MAX(0, mapIndex - MAX_PLAYERS)].get() + rowStart;
	if (!auxValid)
	{
		for (int x = first; x < last; ++x)
		{
			row[x] = (block[x] & unitbits) != 0;
		}
		return;
	}
	const uint8_t *aux = mapState.auxMap[mapIndex].get() + rowStart;
	for (int x = first; x < last; ++x)
	{
		row[x] = (buildingsBlock && (aux[x] & auxMask) != 0) || (block[x] & unitbits) != 0;
	}
}

bool fpathDroidBlockingTile(DROID *psDroid, const WorldMapState& mapState, int x, int y, FPATH_MOVETYPE moveType)
{
	return fpathBaseBlockingTile(mapState, x, y, psDroid->getPropulsionStats()->propulsionType, psDroid->player, moveType);
}

// Check if the map tile at a location blocks a droid
bool fpathBlockingTile(const WorldMapState& mapState, SDWORD x, SDWORD y, PROPULSION_TYPE propulsion)
{
	return fpathBaseBlockingTile(mapState, x, y, propulsion, 0, FMT_BLOCK);  // with FMT_BLOCK, it is irrelevant which player is passed in
}

bool fpathBlockingTileScrollIgnored(const WorldMapState& mapState, SDWORD x, SDWORD y, PROPULSION_TYPE propulsion)
{
	// The border test folds in the ring a full-map scroll window blocks, so a map whose window is
	// wide open computes exactly what fpathBlockingTile computes.
	if (x < 1 || y < 1 || x >= mapState.width - 1 || y >= mapState.height - 1)
	{
		return true;
	}
	const unsigned unitbits = prop2bits(propulsion);
	if ((unitbits & FEATURE_BLOCKED) != 0 && (auxTile(mapState, x, y, 0) & AUXBITS_BLOCKING) != 0)
	{
		return true;
	}
	return (blockTile(mapState, x, y, 0) & unitbits) != 0;
}


// Returns the closest non-blocking tile to pos, or returns pos if no non-blocking tiles are present within a 2 tile distance.
static Position findNonblockingPosition(const WorldMapState& mapState, Position pos, PROPULSION_TYPE propulsion, int player = 0, FPATH_MOVETYPE moveType = FMT_BLOCK)
{
	Vector2i centreTile = map_coord(pos.xy());
	if (!fpathBaseBlockingTile(mapState, centreTile.x, centreTile.y, propulsion, player, moveType))
	{
		return pos;  // Fast case, pos is not on a blocking tile.
	}

	Vector2i bestTile = centreTile;
	int bestDistSq = INT32_MAX;
	for (int y = -2; y <= 2; ++y)
		for (int x = -2; x <= 2; ++x)
		{
			Vector2i tile = centreTile + Vector2i(x, y);
			Vector2i diff = world_coord(tile) + Vector2i(TILE_UNITS / 2, TILE_UNITS / 2) - pos.xy();
			int distSq = dot(diff, diff);
			if (distSq < bestDistSq && !fpathBaseBlockingTile(mapState, tile.x, tile.y, propulsion, player, moveType))
			{
				bestTile = tile;
				bestDistSq = distSq;
			}
		}

	// Return point on tile closest to the original pos.
	Vector2i minCoord = world_coord(bestTile);
	Vector2i maxCoord = minCoord + Vector2i(TILE_UNITS - 1, TILE_UNITS - 1);

	return Position(std::min(std::max(pos.x, minCoord.x), maxCoord.x), std::min(std::max(pos.y, minCoord.y), maxCoord.y), pos.z);
}



/// The move type a route for this droid is planned with when moveType is asked for.
static FPATH_MOVETYPE fpathDroidMoveType(const DROID *psDroid, FPATH_MOVETYPE moveType)
{
	// override for AI to blast our way through stuff
	if (!isHumanPlayer(psDroid->player) && moveType == FMT_MOVE)
	{
		moveType = (psDroid->asWeaps[0].nStat == 0) ? FMT_MOVE : FMT_ATTACK;
	}
	return moveType;
}

PathReachableTiles fpathDroidReachableTiles(const DROID *psDroid, const WorldMapState &mapState, int radius)
{
	PathReachableTiles out;
	const PROPULSION_STATS *psPropStats = psDroid->getPropulsionStats();
	ASSERT_OR_RETURN(out, psPropStats != nullptr, "invalid propulsion stats pointer");

	// Same move type and start tile as a route request for this droid (routeInternal).
	const PROPULSION_TYPE propulsion = psPropStats->propulsionType;
	const int owner = psDroid->player;
	const FPATH_MOVETYPE moveType = fpathDroidMoveType(psDroid, FMT_MOVE);
	const Vector2i start = map_coord(findNonblockingPosition(mapState, psDroid->pos, propulsion, owner, moveType).xy());

	// Centre the circular area on the droid, not the start tile, which can be a
	// couple of tiles away.
	// The bounding rectangle contains the circle, clipped to the map. Its tiles
	// outside the circle are never flagged.
	const Vector2i centre = map_coord(psDroid->pos.xy());
	const Vector2i origin(std::max(centre.x - radius, 0), std::max(centre.y - radius, 0));
	const Vector2i end(std::min(centre.x + radius + 1, mapState.width), std::min(centre.y + radius + 1, mapState.height));

	// Only consider tiles within radius + 1/4 tiles
	const int discLimitSq = radius * radius + radius / 2;
	auto inCircle = [&](Vector2i t) {
		const Vector2i d = t - centre;
		return d.x * d.x + d.y * d.y <= discLimitSq;
	};

	if (!tileOnMap(mapState, start) || !inCircle(start))
	{
		return out;
	}

	out.origin = origin;
	out.width = end.x - origin.x;
	out.height = end.y - origin.y;
	out.flags.assign(static_cast<size_t>(out.width) * static_cast<size_t>(out.height), 0);
	auto flag = [&](Vector2i t) -> uint8_t & { return out.flags[out.index(t)]; };

	// Flood-fill using orthogonal steps.
	static const Vector2i steps[] = {Vector2i(0, 1), Vector2i(-1, 0), Vector2i(0, -1), Vector2i(1, 0)};
	std::vector<Vector2i> open(1, start);
	flag(start) = 1;
	while (!open.empty())
	{
		const Vector2i tile = open.back();
		open.pop_back();
		for (const Vector2i &step : steps)
		{
			const Vector2i next = tile + step;
			if (out.inBounds(next) && inCircle(next) && !flag(next) && !fpathBaseBlockingTile(mapState, next.x, next.y, propulsion, owner, moveType))
			{
				flag(next) = 1;
				open.push_back(next);
			}
		}
	}
	return out;
}

static void fpathSetMove(MOVE_CONTROL *psMoveCntl, SDWORD targetX, SDWORD targetY)
{
	psMoveCntl->destination = Vector2i(targetX, targetY);
	psMoveCntl->setRoute(Vector2i(targetX, targetY));
}


void fpathSetDirectRoute(DROID *psDroid, SDWORD targetX, SDWORD targetY)
{
	fpathSetMove(&psDroid->sMove, targetX, targetY);
}


void fpathRemoveDroidData(int id)
{
	pathResults.erase(id);
}

// Build an already-completed future holding `r`, so a single get() returns it immediately. Used to
// restore a serialized path result (and to put one back after force-completing it for serialization).
// Built via packaged_task (run inline) so it works for all wz::future variants.
static wz::future<PATHRESULT> fpathMakeReadyResult(const PATHRESULT &r)
{
	wz::packaged_task<PATHRESULT()> task([r]() { return r; });
	wz::future<PATHRESULT> f = task.get_future();
	task();  // fulfill immediately
	return f;
}

bool fpathTakePendingResult(uint32_t droidID, FPathPendingResult &out)
{
	auto I = pathResults.find(droidID);
	if (I == pathResults.end())
	{
		return false;
	}
	// Force the in-flight job to completion (blocks until the worker posts) and consume the future. The
	// value is already determined by the frozen end-of-tick context, so this is deterministic.
	PATHRESULT r = I->second.future.get();
	// Re-populate so a host that keeps simulating after serializing can still consume the same result.
	// The queued time is left alone, so forcing the job for serialization does not change the update on
	// which the droid collects it.
	I->second.future = fpathMakeReadyResult(r);
	out.destination = r.sMove.destination;
	out.originalDest = r.originalDest;
	out.path = r.sMove.asPath;
	out.retval = r.retval;
	out.queuedTime = I->second.queuedTime;
	out.queuedInDroidUpdate = I->second.queuedInDroidUpdate;
	return true;
}

void fpathSetPendingResult(uint32_t droidID, const FPathPendingResult &in)
{
	PATHRESULT r;
	r.droidID = droidID;
	r.sMove.destination = in.destination;
	r.sMove.asPath = in.path;
	r.originalDest = in.originalDest;
	r.retval = in.retval;
	// Only sMove.destination, sMove.asPath, originalDest and retval are read back by fpathRoute; the rest
	// of the MOVE_CONTROL is left default. Replace any existing job/result so there is exactly one.
	fpathRemoveDroidData(static_cast<int>(droidID));
	// The request's own queue time and origin are restored with it, so the droid waits exactly as long
	// as it would have without the save.
	pathResults[droidID] = PendingPath{fpathMakeReadyResult(r), in.queuedTime, in.queuedInDroidUpdate};
}

static FPATH_RETVAL fpathRoute(const WorldMapState& mapState, MOVE_CONTROL *psMove, unsigned id, int startX, int startY, int tX, int tY, PROPULSION_TYPE propulsionType,
                               DROID_TYPE droidType, FPATH_MOVETYPE moveType, int owner, bool acceptNearest, StructureBounds const &dstStructure,
                               bool collectImmediately = false)
{
	WZ_PERF_SCOPE(T_fpathRoute);
	objTrace(id, "called(*,id=%d,sx=%d,sy=%d,ex=%d,ey=%d,prop=%d,type=%d,move=%d,owner=%d)", id, startX, startY, tX, tY, (int)propulsionType, (int)droidType, (int)moveType, owner);

#ifdef DEBUG
	if (gameTime != currentFpathTick)
	{
		if (enabled_debug[LOG_MOVEMENT])
		{
			static std::string tmpDgbStr;
			tmpDgbStr = "Last tick fpath jobs per thread:";
			for (const auto& c : numJobsPerThreadThisTick)
			{
				tmpDgbStr += " " + std::to_string(c) + ",";
			}
			debug(LOG_MOVEMENT, "%s", tmpDgbStr.c_str());
		}
		currentFpathTick = gameTime;
		for (auto& c : numJobsPerThreadThisTick)
		{
			c = 0;
		}
	}
#endif

	if (!worldOnMap(mapState, startX, startY) || !worldOnMap(mapState, tX, tY))
	{
		debug(LOG_ERROR, "Droid trying to find path to/from invalid location (%d %d) -> (%d %d).", startX, startY, tX, tY);
		objTrace(id, "Invalid start/end.");
		syncDebug("fpathRoute(..., %d, %d, %d, %d, %d, %d, %d, %d, %d) = FPR_FAILED", id, startX, startY, tX, tY, propulsionType, droidType, moveType, owner);
		return FPR_FAILED;
	}

	// don't have to do anything if already there
	if (startX == tX && startY == tY)
	{
		// return failed to stop them moving anywhere
		objTrace(id, "Tried to move nowhere");
		syncDebug("fpathRoute(..., %d, %d, %d, %d, %d, %d, %d, %d, %d) = FPR_FAILED", id, startX, startY, tX, tY, propulsionType, droidType, moveType, owner);
		return FPR_FAILED;
	}

	// Check if waiting for a result
	while (psMove->Status == MOVEWAITROUTE)
	{
		objTrace(id, "Checking if we have a path yet");

		auto const I = pathResults.find(id);
		ASSERT_OR_RETURN(FPR_FAILED, I != pathResults.end(), "Missing path result promise");
		if (!collectImmediately && I->second.queuedInDroidUpdate && gameTime <= I->second.queuedTime)
		{
			// The droid's own update queued this search moments ago, so collecting it now would wait on a
			// worker that has barely started. Leave the result with the worker until the next update.
			objTrace(id, "Path requested by this update, collecting on the next one");
			return FPR_WAIT;
		}
		PATHRESULT result;
		{
			WZ_PERF_SCOPE(T_fpathRouteWait);
			if (perf::g_enabled && I->second.future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
			{
				WZ_PERF_COUNT(C_pathPollsNotReady, 1);
			}
			result = I->second.future.get();
		}
		ASSERT(result.retval != FPR_OK || result.sMove.asPath.size() > 0, "Ok result but no path in list");

		// Copy over select fields - preserve others
		psMove->destination = result.sMove.destination;
		bool correctDestination = tX == result.originalDest.x && tY == result.originalDest.y;
		psMove->Status = MOVENAVIGATE;
		psMove->setRoute(std::move(result.sMove.asPath));
		FPATH_RETVAL retval = result.retval;
		ASSERT(retval != FPR_OK || psMove->asPath.size() > 0, "Ok result but no path after copy");

		// Remove it from the result list
		pathResults.erase(id);

		objTrace(id, "Got a path to (%d, %d)! Length=%d Retval=%d", psMove->destination.x, psMove->destination.y, (int)psMove->asPath.size(), (int)retval);
		syncDebug("fpathRoute(..., %d, %d, %d, %d, %d, %d, %d, %d, %d) = %d, path[%d] = %08X->(%d, %d)", id, startX, startY, tX, tY, propulsionType, droidType, moveType, owner, retval, (int)psMove->asPath.size(), ~crcSumVector2i(0, psMove->asPath.data(), psMove->asPath.size()), psMove->destination.x, psMove->destination.y);

		if (!correctDestination)
		{
			goto queuePathfinding;  // Seems we got the result of an old pathfinding job for this droid, so need to pathfind again.
		}

		return retval;
	}
queuePathfinding:

	// We were not waiting for a result, and found no trivial path, so create new job and start waiting
	PATHJOB job;
	job.origX = startX;
	job.origY = startY;
	job.droidID = id;
	job.destX = tX;
	job.destY = tY;
	job.dstStructure = dstStructure;
	job.droidType = droidType;
	job.propulsion = propulsionType;
	job.moveType = moveType;
	job.owner = owner;
	job.acceptNearest = acceptNearest;
	job.deleted = false;
	fpathSetBlockingMap(&job);
	// Attach the active backend's soft-cost overlay for this player, built on the
	// main thread this tick, so the worker reads immutable data. Null for legacy.
	// Overlays reach a search only under the flags that consume them.
	// An overlay built solely for the flow census must stay off the jobs, since
	// even an inert attachment changes context-cache reuse and cache reuse
	// changes which of the equal-length paths comes back.
	job.overlay = (game.pathfindingBackend & (PF_FLOW_COST | PF_CROWD_MASS)) != 0
	              ? fpathActiveBackend().overlayForOwner(owner) : nullptr;
	// The search leaves the droid's own group's flow out, and the group is part of the context's key.
	if (job.overlay && job.overlay->consumeFlow)
	{
		job.groupFlow = fpathActiveBackend().groupFlowForDroid(owner, id);
		job.groupKey = job.groupFlow ? job.groupFlow->key : 0;
	}

	debug(LOG_NEVER, "starting new job for droid %d 0x%x", id, id);
	// Clear any results or jobs waiting already. It is a vital assumption that there is only one
	// job or result for each droid in the system at any time.
	fpathRemoveDroidData(id);

	packagedPathJob task([job](const std::shared_ptr<FPathExecuteContext>& ctx) { return fpathExecute(ctx, job); });
	pathResults[id] = PendingPath{task.get_future(), gameTime, fpathDroidUpdateDepth > 0};

	// Get target thread for job
	auto targetThreadId = fpathJobDispatchThreadId(job, fpathThreads.size());
	auto& threadInfo = *fpathThreadsInfo[targetThreadId];

	// Add to end of appropriate list
	wzMutexLock(threadInfo.mutex);
	bool isFirstJob = threadInfo.pathJobs.empty();
	threadInfo.pathJobs.push_back(std::move(task));
	wzMutexUnlock(threadInfo.mutex);

	WZ_PERF_COUNT(C_pathJobsQueued, 1);
	wzSemaphorePost(threadInfo.semaphore);  // Increment semaphore

#ifdef DEBUG
	numJobsPerThreadThisTick[targetThreadId]++;
#endif

	objTrace(id, "Queued up a path-finding request to (%d, %d), at least %d items earlier in queue", tX, tY, isFirstJob);
	syncDebug("fpathRoute(..., %d, %d, %d, %d, %d, %d, %d, %d, %d) = FPR_WAIT", id, startX, startY, tX, tY, propulsionType, droidType, moveType, owner);
	return FPR_WAIT;	// wait while polling result queue
}


/// The A* planner this file implements, behind the backend interface.
/// The search, the worker pool, the job queue and the context cache stay
/// in the free functions above and in astar.cpp. This class owns the
/// request-shaping that fpathDroidRoute used to do inline, so selecting
/// this backend runs
/// exactly the code that ran before there was an interface to select it through.
class LegacyAStarBackend : public IPathfindingBackend
{
public:
	bool initialise() override { return fpathInitialise(); }
	void shutdown() override { fpathShutdown(); }
	void waitForIdle() override { fpathWaitForIdle(); }
	void hardReset() override { fpathHardTableReset(); }
	void updateTick(const WorldMapState&) override { fpathUpdate(); }

	FPATH_RETVAL route(DROID *psDroid, const WorldMapState& mapState, SDWORD tX, SDWORD tY, FPATH_MOVETYPE moveType) override
	{
		return routeInternal(psDroid, mapState, tX, tY, moveType, false);
	}

protected:
	/// Shared by route() and routeSynchronous(), which is the only caller allowed to collect a result on
	/// the same update that requested it.
	FPATH_RETVAL routeInternal(DROID *psDroid, const WorldMapState& mapState, SDWORD tX, SDWORD tY, FPATH_MOVETYPE moveType,
	                           bool collectImmediately)
	{
		bool acceptNearest;
		PROPULSION_STATS *psPropStats = psDroid->getPropulsionStats();

		moveType = fpathDroidMoveType(psDroid, moveType);

		ASSERT_OR_RETURN(FPR_FAILED, psPropStats != nullptr, "invalid propulsion stats pointer");
		ASSERT_OR_RETURN(FPR_FAILED, psDroid->type == OBJ_DROID, "We got passed an object that isn't a DROID!");

		// Check whether the start and end points of the route are blocking tiles and find an alternative if they are.
		Position startPos = psDroid->pos;
		Position endPos = Position(tX, tY, 0);
		StructureBounds dstStructure = getStructureBounds(worldTile(mapState, endPos.xy())->psObject);
		const auto droidPropulsionType = psDroid->getPropulsionStats()->propulsionType;
		startPos = findNonblockingPosition(mapState, startPos, droidPropulsionType, psDroid->player, moveType);
		if (!dstStructure.valid())  // If there's a structure over the destination, ignore it, otherwise pathfind from somewhere around the obstruction.
		{
			endPos   = findNonblockingPosition(mapState, endPos, droidPropulsionType, psDroid->player, moveType);
		}
		objTrace(psDroid->id, "Want to go to (%d, %d) -> (%d, %d), going (%d, %d) -> (%d, %d)", map_coord(psDroid->pos.x), map_coord(psDroid->pos.y), map_coord(tX), map_coord(tY), map_coord(startPos.x), map_coord(startPos.y), map_coord(endPos.x), map_coord(endPos.y));
		switch (psDroid->order.type)
		{
		case DORDER_BUILD:
		case DORDER_LINEBUILD:                       // build a number of structures in a row (walls + bridges)
			dstStructure = getStructureBounds(psDroid->order.psStats, psDroid->order.pos, psDroid->order.direction);  // Just need to get close enough to build (can be diagonally), do not need to reach the destination tile.
			// fallthrough
		case DORDER_HELPBUILD:                       // help to build a structure
		case DORDER_DEMOLISH:                        // demolish a structure
		case DORDER_REPAIR:
			acceptNearest = false;
			break;
		default:
			acceptNearest = true;
			break;
		}
		return fpathRoute(mapState, &psDroid->sMove, psDroid->id, startPos.x, startPos.y, endPos.x, endPos.y, psPropStats->propulsionType,
		                  psDroid->droidType, moveType, psDroid->player, acceptNearest, dstStructure, collectImmediately);
	}

public:
	FPATH_RETVAL routeSynchronous(DROID *psDroid, const WorldMapState& mapState, SDWORD tX, SDWORD tY, FPATH_MOVETYPE moveType) override
	{
		// Force a synchronous resolve out of the async planner by driving both
		// halves of its request-then-poll protocol back to back. The first call
		// must queue rather than poll, so the droid has to be out of
		// MOVEWAITROUTE for it (a poll with no pending result asserts). The second
		// must poll, so it has to be in MOVEWAITROUTE, and it has to be told to
		// collect on the same update rather than leaving the result for the next one.
		// The poll blocks on the worker's future, so by the time it returns the
		// route is resolved and it has copied the path into sMove and set
		// MOVENAVIGATE. The caller owns what happens to the droid from there.
		psDroid->sMove.Status = MOVEINACTIVE;
		route(psDroid, mapState, tX, tY, moveType);
		psDroid->sMove.Status = MOVEWAITROUTE;
		return routeInternal(psDroid, mapState, tX, tY, moveType, true);
	}

	void removeDroidData(int droidID) override { fpathRemoveDroidData(droidID); }
};

/// Congestion-aware planner. It reuses the legacy A* and adds a per-tick flow
/// field on top, so a search can price routing against opposing traffic.
class CongestionAStarBackend final : public LegacyAStarBackend
{
public:
	void updateTick(const WorldMapState& mapState) override
	{
		LegacyAStarBackend::updateTick(mapState);
		groupCaches.clear();
		tickThread = std::this_thread::get_id();
		// Flow cost has its own flag. The directional bias flag also selects
		// this backend but shapes routes after the search instead, so it must
		// not switch soft costs on as a side effect. It does build the
		// flow field for the census logging, which stays unattached and
		// cannot reach a search.
		const bool buildField = (game.pathfindingBackend & (PF_FLOW_COST | PF_DIRECTIONAL_BIAS | PF_CROWD_MASS)) != 0;
		if (!buildField)
		{
			overlays.clear();
			return;
		}
		overlays = buildCongestionOverlays(gameTime, pathfindingFlowCostEnabled(), pathfindingCrowdMassEnabled());
		for (const auto& overlay : overlays)
		{
			if (overlay)
			{
				syncDebug("congestionOverlay(%u,%d) = %08X", overlay->gameTime, overlay->cohortPlayer, overlay->checksum);
			}
		}
	}

	void shutdown() override
	{
		LegacyAStarBackend::shutdown();
		overlays.clear();
		groupCaches.clear();
	}

	// After a load or an in-process restore the overlays were built from another world state.
	// The next updateTick rebuilds them. Until then, searches get none, as in a game loaded from disk.
	void hardReset() override
	{
		LegacyAStarBackend::hardReset();
		overlays.clear();
		groupCaches.clear();
	}

	std::shared_ptr<const DynamicCostOverlay> overlayForOwner(int owner) const override
	{
		if (owner < 0 || static_cast<size_t>(owner) >= overlays.size())
		{
			return nullptr;
		}
		return overlays[owner];
	}

	std::shared_ptr<const GroupFlowMap> groupFlowForDroid(int owner, uint32_t droidId) override
	{
		const std::shared_ptr<const DynamicCostOverlay> overlay = overlayForOwner(owner);
		if (!overlay || overlay->ownStamps.empty())
		{
			return nullptr;
		}
		// An overlay exists, so updateTick has run and recorded the game thread.
		ASSERT_OR_RETURN(nullptr, std::this_thread::get_id() == tickThread, "Group flow cache used off the game thread");
		if (groupCaches.size() < overlays.size())
		{
			groupCaches.resize(overlays.size());
		}
		GroupCache &cache = groupCaches[owner];
		if (cache.overlay != overlay)
		{
			// Holding the overlay keeps its address from being reused, so a match is always this overlay.
			cache = GroupCache();
			cache.overlay = overlay;
			for (const OwnFlowStamp &stamp : overlay->ownStamps)
			{
				cache.goalById[stamp.droidId] = stamp.goal;
			}
		}
		const auto self = cache.goalById.find(droidId);
		if (self == cache.goalById.end() || self->second == 0)
		{
			return nullptr;
		}
		auto &groupMap = cache.maps[self->second];
		if (!groupMap)
		{
			groupMap = buildGroupFlowMap(*overlay, self->second);
		}
		return groupMap;
	}

private:
	// Indexed by player, rebuilt each tick, read-only once built. The search
	// reads the owner's overlay through overlayForOwner.
	std::vector<std::shared_ptr<const DynamicCostOverlay>> overlays;

	// Per player, the group maps handed out this tick. Game thread only, and cleared whenever the overlays
	// change (workers only see the finished maps, through their jobs).
	struct GroupCache
	{
		std::shared_ptr<const DynamicCostOverlay> overlay;
		std::unordered_map<uint32_t, uint32_t> goalById;
		std::unordered_map<uint32_t, std::shared_ptr<const GroupFlowMap>> maps;
	};
	std::vector<GroupCache> groupCaches;
	std::thread::id tickThread;
};

bool pathfindingOverlayEnabled()
{
	return (game.pathfindingBackend & (PF_DIRECTIONAL_BIAS | PF_FLOW_COST | PF_CROWD_MASS)) != 0;
}

bool pathfindingCorridorLanesEnabled()
{
	return (game.pathfindingBackend & PF_CORRIDOR_LANES) != 0;
}

bool pathfindingDirectionalBiasEnabled()
{
	return (game.pathfindingBackend & PF_DIRECTIONAL_BIAS) != 0;
}

bool pathfindingFlowCostEnabled()
{
	return (game.pathfindingBackend & PF_FLOW_COST) != 0;
}

bool pathfindingCrowdMassEnabled()
{
	return (game.pathfindingBackend & PF_CROWD_MASS) != 0;
}

bool pathfindingSoftCollisionEnabled()
{
	return (game.pathfindingBackend & PF_SOFT_COLLISION) != 0;
}

bool pathfindingWideLanesEnabled()
{
	return (game.pathfindingBackend & PF_WIDE_LANES) != 0;
}

bool pathfindingBendHoldEnabled()
{
	return (game.pathfindingBackend & PF_BEND_HOLD) != 0;
}

bool pathfindingBendHandEnabled()
{
	return (game.pathfindingBackend & PF_BEND_HAND) != 0;
}

bool pathfindingHandJointEnabled()
{
	return (game.pathfindingBackend & PF_HAND_JOINT) != 0;
}

bool pathfindingWideQueueEnabled()
{
	return (game.pathfindingBackend & PF_WIDE_QUEUE) != 0;
}

bool pathfindingTurnVoteEnabled()
{
	return (game.pathfindingBackend & PF_TURN_VOTE) != 0;
}

bool pathfindingSettleTimeEnabled()
{
	return (game.pathfindingBackend & PF_SETTLE_TIME) != 0;
}

bool pathfindingBackoffEnabled()
{
	return (game.pathfindingBackend & PF_BACKOFF) != 0;
}

bool pathfindingParkedObstacleEnabled()
{
	return (game.pathfindingBackend & PF_PARKED_OBSTACLE) != 0;
}

bool pathfindingStillBumpEnabled()
{
	return (game.pathfindingBackend & PF_STILL_BUMP) != 0;
}

bool pathfindingBuildFromHereEnabled()
{
	return (game.pathfindingBackend & PF_BUILD_FROM_HERE) != 0;
}

bool pathfindingSlideClearEnabled()
{
	return (game.pathfindingBackend & PF_SLIDE_CLEAR) != 0;
}

IPathfindingBackend& fpathActiveBackend()
{
	static LegacyAStarBackend legacyBackend;
	static CongestionAStarBackend congestionBackend;

	// The active planner follows the synced game setting, which is locked before
	// the game starts and identical on every client, so this is stable for the
	// whole match. The congestion backend is used whenever an overlay feature is
	// on, the legacy backend otherwise.
	return pathfindingOverlayEnabled() ? static_cast<IPathfindingBackend&>(congestionBackend)
	                                   : static_cast<IPathfindingBackend&>(legacyBackend);
}

void fpathWorldAboutToBeReplaced()
{
	IPathfindingBackend &backend = fpathActiveBackend();
	backend.waitForIdle();
	backend.hardReset();
}

// Find a route for an DROID to a location in world coordinates
FPATH_RETVAL fpathDroidRoute(DROID *psDroid, const WorldMapState& mapState, SDWORD tX, SDWORD tY, FPATH_MOVETYPE moveType)
{
	return fpathActiveBackend().route(psDroid, mapState, tX, tY, moveType);
}

// Run only from path thread
PATHRESULT fpathExecute(const std::shared_ptr<FPathExecuteContext>& ctx, PATHJOB job)
{
	PATHRESULT result;
	result.droidID = job.droidID;
	result.retval = FPR_FAILED;
	result.originalDest = Vector2i(job.destX, job.destY);

	ASR_RETVAL retval = fpathAStarRoute(ctx, &result.sMove, &job);

	ASSERT(retval != ASR_OK || result.sMove.asPath.size() > 0, "Ok result but no path in result");
	switch (retval)
	{
	case ASR_NEAREST:
		if (job.acceptNearest)
		{
			objTrace(job.droidID, "** Nearest route -- accepted **");
			result.retval = FPR_OK;
		}
		else
		{
			objTrace(job.droidID, "** Nearest route -- rejected **");
			result.retval = FPR_FAILED;
		}
		break;
	case ASR_FAILED:
		objTrace(job.droidID, "** Failed route **");
		// Is this really a good idea? Was in original code.
		if (job.propulsion == PROPULSION_TYPE_LIFT && (job.droidType != DROID_TRANSPORTER && job.droidType != DROID_SUPERTRANSPORTER))
		{
			objTrace(job.droidID, "Doing fallback for non-transport VTOL");
			fpathSetMove(&result.sMove, job.destX, job.destY);
			result.retval = FPR_OK;
		}
		else
		{
			result.retval = FPR_FAILED;
		}
		break;
	case ASR_OK:
		objTrace(job.droidID, "Got route of length %d", (int)result.sMove.asPath.size());
		result.retval = FPR_OK;
		break;
	}
	return result;
}

/** Find the length of the job queue. Function is thread-safe. */
static size_t fpathJobQueueLength()
{
	size_t count = 0;

	for (const auto& threadInfo : fpathThreadsInfo)
	{
		wzMutexLock(threadInfo->mutex);
		count += threadInfo->pathJobs.size(); // O(N) function call for std::list. .empty() is faster, but this function isn't used except in tests.
		wzMutexUnlock(threadInfo->mutex);
	}
	return count;
}


/** Find the length of the result queue, excepting future results. Function must be called from the main thread.. */
static size_t fpathResultQueueLength()
{
	size_t count = 0;

	count = pathResults.size();  // O(N) function call for std::list. .empty() is faster, but this function isn't used except in tests.
	return count;
}


// Only used by fpathTest.
static FPATH_RETVAL fpathSimpleRoute(MOVE_CONTROL *psMove, int id, int startX, int startY, int tX, int tY)
{
	return fpathRoute(gameWorld.map, psMove, id, startX, startY, tX, tY, PROPULSION_TYPE_WHEELED, DROID_WEAPON, FMT_BLOCK, 0, true, getStructureBounds((BASE_OBJECT *)nullptr));
}

void fpathTest(int x, int y, int x2, int y2)
{
	MOVE_CONTROL sMove;
	FPATH_RETVAL r;
	int i;

	// On non-debug builds prevent warnings about defining but not using fpathJobQueueLength
	(void)fpathJobQueueLength();

	/* Check initial state */
	assert(!fpathThreads.empty());
	for (const auto& threadInfo : fpathThreadsInfo)
	{
		ASSERT(threadInfo->mutex != nullptr, "Failed to initialize mutex?");
		ASSERT(threadInfo->semaphore != nullptr, "Failed to initialize semaphore?");
	}
	assert(fpathJobQueueLength() == 0);
	assert(pathResults.empty());
	fpathRemoveDroidData(0);	// should not crash

	/* This should not leak memory */
	sMove.asPath.clear();
	for (i = 0; i < 100; i++)
	{
		fpathSetMove(&sMove, 1, 1);
	}

	/* Test one path */
	sMove.Status = MOVEINACTIVE;
	r = fpathSimpleRoute(&sMove, 1, x, y, x2, y2);
	assert(r == FPR_WAIT);
	sMove.Status = MOVEWAITROUTE;
	assert(fpathJobQueueLength() == 1 || fpathResultQueueLength() == 1);
	fpathRemoveDroidData(2);	// should not crash, nor remove our path
	assert(fpathJobQueueLength() == 1 || fpathResultQueueLength() == 1);
	while (fpathResultQueueLength() == 0)
	{
		wzYieldCurrentThread();
	}
	assert(fpathJobQueueLength() == 0);
	assert(fpathResultQueueLength() == 1);
	r = fpathSimpleRoute(&sMove, 1, x, y, x2, y2);
	assert(r == FPR_OK);
	assert(sMove.asPath.size() > 0);
	assert(sMove.asPath[sMove.asPath.size() - 1].x == x2);
	assert(sMove.asPath[sMove.asPath.size() - 1].y == y2);
	assert(fpathResultQueueLength() == 0);

	/* Let one hundred paths flower! */
	sMove.Status = MOVEINACTIVE;
	for (i = 1; i <= 100; i++)
	{
		r = fpathSimpleRoute(&sMove, i, x, y, x2, y2);
		assert(r == FPR_WAIT);
	}
	while (fpathResultQueueLength() != 100)
	{
		wzYieldCurrentThread();
	}
	assert(fpathJobQueueLength() == 0);
	for (i = 1; i <= 100; i++)
	{
		sMove.Status = MOVEWAITROUTE;
		r = fpathSimpleRoute(&sMove, i, x, y, x2, y2);
		assert(r == FPR_OK);
		assert(sMove.asPath.size() > 0 && sMove.asPath.size() > 0);
		assert(sMove.asPath[sMove.asPath.size() - 1].x == x2);
		assert(sMove.asPath[sMove.asPath.size() - 1].y == y2);
	}
	assert(fpathResultQueueLength() == 0);

	/* Kill a hundred flowers */
	sMove.Status = MOVEINACTIVE;
	for (i = 1; i <= 100; i++)
	{
		r = fpathSimpleRoute(&sMove, i, x, y, x2, y2);
		assert(r == FPR_WAIT);
	}
	for (i = 1; i <= 100; i++)
	{
		fpathRemoveDroidData(i);
	}
	//assert(pathJobs.empty()); // can now be marked .deleted as well
	assert(pathResults.empty());
	(void)r;  // Squelch unused-but-set warning.
}

bool fpathCheck(WorldMapState& mapState, Position orig, Position dest, PROPULSION_TYPE propulsion)
{
	// We have to be careful with this check because it is called on
	// load when playing campaign on droids that are on the other
	// map during missions, and those maps are usually larger.
	if (!worldOnMap(mapState, orig.xy()) || !worldOnMap(mapState, dest.xy()))
	{
		return false;
	}

	MAPTILE *origTile = worldTile(mapState, findNonblockingPosition(mapState, orig, propulsion).xy());
	MAPTILE *destTile = worldTile(mapState, findNonblockingPosition(mapState, dest, propulsion).xy());

	ASSERT_OR_RETURN(false, propulsion != PROPULSION_TYPE_NUM, "Bad propulsion type");
	ASSERT_OR_RETURN(false, origTile != nullptr && destTile != nullptr, "Bad tile parameter");

	switch (propulsion)
	{
	case PROPULSION_TYPE_PROPELLOR:
	case PROPULSION_TYPE_WHEELED:
	case PROPULSION_TYPE_TRACKED:
	case PROPULSION_TYPE_LEGGED:
	case PROPULSION_TYPE_HALF_TRACKED:
		return origTile->limitedContinent == destTile->limitedContinent;
	case PROPULSION_TYPE_HOVER:
		return origTile->hoverContinent == destTile->hoverContinent;
	case PROPULSION_TYPE_LIFT:
		return true;	// assume no map uses skyscrapers to isolate areas
	default:
		break;
	}

	ASSERT(false, "Should never get here, unknown propulsion !");
	return false;	// should never get here
}
