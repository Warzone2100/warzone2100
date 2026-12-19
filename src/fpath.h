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
 *  Interface to the routing functions
 */

#ifndef __INCLUDED_SRC_FPATH_H__
#define __INCLUDED_SRC_FPATH_H__

#include "droiddef.h"

#include <memory>
#include <vector>

struct WorldMapState;

/** Return values for routing
 *
 *  @ingroup pathfinding
 *  @{
 */

enum FPATH_MOVETYPE
{
	FMT_MOVE,		///< Move around all obstacles
	FMT_ATTACK,		///< Assume that we will destroy enemy obstacles
	FMT_BLOCK,              ///< Don't go through obstacles, not even gates.
};

struct PathBlockingMap;
struct DynamicCostOverlay;
struct GroupFlowMap;

struct PATHJOB
{
	PROPULSION_TYPE	propulsion;
	DROID_TYPE	droidType;
	int		destX, destY;
	int		origX, origY;
	StructureBounds dstStructure;
	UDWORD		droidID;
	FPATH_MOVETYPE	moveType;
	int		owner;		///< Player owner
	std::shared_ptr<const PathBlockingMap> blockingMap;   ///< Map of blocking tiles.
	std::shared_ptr<const DynamicCostOverlay> overlay;    ///< Soft occupancy cost, null for the legacy backend.
	std::shared_ptr<const GroupFlowMap> groupFlow;        ///< The droid's group's flow, left out of the price.
	uint32_t        groupKey = 0;   ///< groupFlow's key, or 0.
	bool		acceptNearest;
	bool            deleted;        ///< Droid was deleted, so throw away result when complete. Must still process this PATHJOB, since processing order can affect resulting paths (but can't affect the path length).
};

enum FPATH_RETVAL
{
	FPR_OK,         ///< found a route
	FPR_FAILED,     ///< failed to find a route
	FPR_WAIT,       ///< route is being calculated by the path-finding thread
};

/** A completed pathfinding result captured for GameState serialization. A droid restored in MOVEWAITROUTE
 *  consumes this directly on its first resumed tick (fpathRoute), reproducing the exact host path without
 *  re-running the order-/context-sensitive pathfinder. */
struct FPathPendingResult
{
	Vector2i destination = Vector2i(0, 0);   ///< result.sMove.destination (path's actual destination)
	Vector2i originalDest = Vector2i(0, 0);  ///< result.originalDest (the requested destination)
	std::vector<Vector2i> path;              ///< result.sMove.asPath (computed waypoints)
	FPATH_RETVAL retval = FPR_FAILED;        ///< result.retval
	uint32_t queuedTime = 0;                 ///< game time the request was queued at
	bool queuedInDroidUpdate = false;        ///< whether a droid's own update queued it
};

/** Serialize side: if droid `droidID` has an in-flight path result, force it to completion and return it
 *  in `out`, re-populating the stored result so a host that keeps simulating can still consume it.
 *  Returns false if there is no pending result. Blocks the caller until the worker finishes that job. */
bool fpathTakePendingResult(uint32_t droidID, FPathPendingResult &out);

/** Restore side: pre-populate droid `droidID`'s path result so its first resumed MOVEWAITROUTE tick
 *  consumes it directly (no re-derivation). Replaces any existing result/job for that droid. */
void fpathSetPendingResult(uint32_t droidID, const FPathPendingResult &result);

void fpathUpdate();

/** Find a route for a droid to a location.
 */
FPATH_RETVAL fpathDroidRoute(DROID *psDroid, const WorldMapState& mapState, SDWORD targetX, SDWORD targetY, FPATH_MOVETYPE moveType);

/// Returns true iff the parameters have equivalent behaviour in fpathBaseBlockingTile.
bool fpathIsEquivalentBlocking(PROPULSION_TYPE propulsion1, int player1, FPATH_MOVETYPE moveType1,
                               PROPULSION_TYPE propulsion2, int player2, FPATH_MOVETYPE moveType2);

/** Function pointer to the currently in-use blocking tile check function.
 *
 *  This function will check if the map tile at the given location should be considered to block droids
 *  with the currently selected propulsion type. This is not identical to whether it will actually block,
 *  which can depend on hostilities and open/closed attributes.
 *
 * fpathBlockingTile -- when it is irrelevant who owns what buildings, they all block unless propulsion is right
 * fpathDroidBlockingTile -- when you may want to factor the above into account
 * fpathBaseBlockingTile -- set all parameters; the others are convenience functions for this one
 *
 *  @return true if the given tile is blocking for this droid
 */
bool fpathBlockingTile(const WorldMapState& mapState, SDWORD x, SDWORD y, PROPULSION_TYPE propulsion);

/// Like fpathBlockingTile, but ignoring the scroll limits: they partition a map temporarily
/// (campaign widens them mid-game and a save restores whatever window was active), so anything
/// derived once per map must not read them. Sees the whole map, with the outermost ring blocked
/// exactly as a full-map scroll window blocks it.
bool fpathBlockingTileScrollIgnored(const WorldMapState& mapState, SDWORD x, SDWORD y, PROPULSION_TYPE propulsion);
bool fpathDroidBlockingTile(DROID *psDroid, const WorldMapState& mapState, int x, int y, FPATH_MOVETYPE moveType);
bool fpathBaseBlockingTile(const WorldMapState& mapState, SDWORD x, SDWORD y, PROPULSION_TYPE propulsion, int player, FPATH_MOVETYPE moveType);

/// Writes fpathBaseBlockingTile(mapState, x, y, propulsion, player, moveType) for every x of row y into
/// row[0 .. width), as 0 or 1.
void fpathBaseBlockingRow(const WorldMapState& mapState, SDWORD y, PROPULSION_TYPE propulsion, int player, FPATH_MOVETYPE moveType, uint8_t *row);

static inline bool fpathBlockingTile(const WorldMapState& mapState, Vector2i tile, PROPULSION_TYPE propulsion)
{
	return fpathBlockingTile(mapState, tile.x, tile.y, propulsion);
}

/** Set a direct path to position.
 *
 *  Plan a path from @c psDroid's current position to given position without
 *  taking obstructions into consideration.
 *
 *  Used for instance by VTOLs. Function is thread-safe.
 */
void fpathSetDirectRoute(DROID *psDroid, SDWORD targetX, SDWORD targetY);

/** Clean up path jobs and results for a droid. Function is thread-safe. */
void fpathRemoveDroidData(int id);

/// Marks a droid's own update. A path asked for inside one is collected by a later update rather than by
/// the update that asked. A request made outside one, ex. from a network or script order handled before
/// the droid loop, is collected on the update that asks.
///
/// NOTE: droidUpdate returns early when an order handler moves the droid to another list, so the mark has
/// to be scoped rather than assigned and cleared, and counted rather than set, in case one update ever
/// nests inside another.
class FPathDroidUpdateScope
{
public:
	FPathDroidUpdateScope();
	~FPathDroidUpdateScope();
	FPathDroidUpdateScope(const FPathDroidUpdateScope &) = delete;
	FPathDroidUpdateScope &operator=(const FPathDroidUpdateScope &) = delete;
	FPathDroidUpdateScope(FPathDroidUpdateScope &&) = delete;
	FPathDroidUpdateScope &operator=(FPathDroidUpdateScope &&) = delete;
};

/// The tiles that a droid can drive to, as found by fpathDroidReachableTiles.
struct PathReachableTiles
{
	Vector2i origin = Vector2i(0, 0);  ///< Top left tile of the bounding rectangle.
	int width = 0;
	int height = 0;
	std::vector<uint8_t> flags;        ///< One 0/1 per tile of the rectangle, row by row.

	/// Is the tile within the bounding rectangle?
	bool inBounds(Vector2i tile) const
	{
		return tile.x >= origin.x && tile.y >= origin.y && tile.x < origin.x + width && tile.y < origin.y + height;
	}
	/// Convert a map tile coordinate to an index into the flags vector.
	size_t index(Vector2i tile) const
	{
		return static_cast<size_t>((tile.x - origin.x) + (tile.y - origin.y) * width);
	}
	bool reachable(Vector2i tile) const
	{
		return inBounds(tile) && flags[index(tile)] != 0;
	}
};

/** Returns the tiles that are reachable without leaving a circle, centred on
 *  the droid's tile. Tiles only reachable by exiting the circle are excluded.
 *
 *  Unlike fpathCheck, structures and features count as obstacles.
 *
 *  It reads the map as it is now, whereas a route reads the blocking map taken
 *  for its tick, so the two can differ for a structure that changed since that
 *  map was taken.
 */
PathReachableTiles fpathDroidReachableTiles(const DROID *psDroid, const WorldMapState &mapState, int radius);

/** Quick O(1) test of whether it is theoretically possible to go from origin to destination
 *  using the given propulsion type. orig and dest are in world coordinates. */
bool fpathCheck(WorldMapState& mapState, Position orig, Position dest, PROPULSION_TYPE propulsion);

/** Unit testing. */
void fpathTest(int x, int y, int x2, int y2);

/** @} */

#endif // __INCLUDED_SRC_FPATH_H__
