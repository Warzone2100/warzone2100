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
 *  Allows querying which objects are within a given radius of a given location.
 */

#ifndef __INCLUDED_SRC_MAPGRID_H__
#define __INCLUDED_SRC_MAPGRID_H__

typedef std::vector<BASE_OBJECT *> GridList;
typedef GridList::const_iterator GridIterator;

struct GameWorld;

// initialise the grid system
bool gridInitialise();

// shutdown the grid system
void gridShutDown();

// Rebuild the grid from the world's objects.
// Called once per update, at its end, right after objmemUpdate frees the objects that died earlier
// (so everything that reads the grid before the next rebuild, including a game loaded from a save written
// between updates, sees the same grid).
// Objects created after the rebuild are found from the next rebuild on.
// Objects that die after it stay in the grid, dead, until then (grid users skip dead objects).
// Resets seenThisTick[] to false.
void gridReset(GameWorld& world);

/// Note that the grid no longer matches the world outside the normal flow of an update (objects freed outside the
/// end of an update, which the grid may still point to, a world swapped in or out, or a level started).
/// The next update then rebuilds the grid at its start, before anything reads it.
void gridMarkDirty();

/// Rebuild the grid if gridMarkDirty() was called since the last gridReset(). Called at the start of an update.
void gridResetIfDirty(GameWorld& world);

/// How many live DROID_PERSON droids gridReset() put in the grid. Nothing is added to the grid between
/// one reset and the next, so a zero here means no query this update can return a person.
unsigned gridLivePersonCount();

/// Whether aiBestNearestTarget()'s grid scan for `player` around (x, y) within `radius` can find no candidate.
/// The scan's candidates are droids and structures of players not allied with `player`, and allied ones
/// (`player`'s own included) holding a target, plus features if the droid may shoot them in frustration
/// (the caller checks that). gridReset() records, per owner and per 4x4-tile cell, where it put objects and
/// where they hold a target. The records may cover more than the grid holds, never less, and are not saved.
bool gridNoTargetCandidates(unsigned player, int32_t x, int32_t y, uint32_t radius);

/// Record that `psObj` (a droid or structure) now holds a target in its first weapon slot. Called by
/// setDroidActionTarget() and setStructureTarget(). Nothing to do for an object not in the grid.
void gridNoteTargeting(const BASE_OBJECT *psObj);

/// Record that `psObj` (a droid or structure in the grid) changed owner in place, for gridNoTargetCandidates().
void gridNoteOwnerChange(const BASE_OBJECT *psObj);

/// A query's results, held in a pooled buffer for the handle's lifetime. Handles are strictly LIFO, so a
/// query made from inside a loop over another query's results has a buffer of its own and neither one
/// disturbs the other.
class GridQuery
{
public:
	~GridQuery();
	// A handle owns a pool slot, so it is neither copied nor moved - a moved-from handle would release
	// the slot twice. Guaranteed copy elision is what lets the factories return one anyway.
	GridQuery(const GridQuery &) = delete;
	GridQuery &operator=(const GridQuery &) = delete;
	GridQuery(GridQuery &&) = delete;
	GridQuery &operator=(GridQuery &&) = delete;

	// The accessors are ref-qualified, so `const GridList &r = gridStartIterate(...).results();` does not
	// compile: the buffer is released at the end of that full expression. Range-for over a factory call is
	// fine, since it names the temporary for the length of the loop.
	const GridList &results() const & { return *buffer; }
	const GridList &results() const && = delete;
	GridList::const_iterator begin() const & { return buffer->begin(); }
	GridList::const_iterator end() const & { return buffer->end(); }
	GridList::const_iterator begin() const && = delete;
	GridList::const_iterator end() const && = delete;

private:
	GridQuery(unsigned slot_, const GridList *buffer_) : slot(slot_), buffer(buffer_) {}
	unsigned slot;              // Pool slot (released in LIFO order by the destructor)
	const GridList *buffer;     // The slot's buffer - (pool buffers never move, so this stays valid)

	friend GridQuery gridStartIterate(int32_t x, int32_t y, uint32_t radius);
	friend GridQuery gridStartIterateArea(int32_t x, int32_t y, uint32_t x2, uint32_t y2);
	friend GridQuery gridStartIterateDroidsByPlayer(int32_t x, int32_t y, uint32_t radius, int player);
	friend GridQuery gridStartIterateRepairCandidates(int32_t x, int32_t y, uint32_t radius, int player);
	friend GridQuery gridStartIterateUnseen(int32_t x, int32_t y, uint32_t radius, int player);
	friend GridQuery gridStartIterateWithKeys(int32_t x, int32_t y, uint32_t radius);
	friend GridQuery gridSubQuery(const GridQuery &parent, int32_t x, int32_t y, uint32_t radius);
};

/// Find all objects within radius.
GridQuery gridStartIterate(int32_t x, int32_t y, uint32_t radius);

/// Find all objects within the rectangle.
GridQuery gridStartIterateArea(int32_t x, int32_t y, uint32_t x2, uint32_t y2);

/// Find all objects within radius where object->type == OBJ_DROID && object->player == player.
GridQuery gridStartIterateDroidsByPlayer(int32_t x, int32_t y, uint32_t radius, int player);

/// Find all objects within radius where (object->type == OBJ_DROID && !object->died)
GridQuery gridStartIterateRepairCandidates(int32_t x, int32_t y, uint32_t radius, int player);

// Used for visibility.
/// Find all objects within radius where !object->died && object->seenThisTick[player] != 255.
GridQuery gridStartIterateUnseen(int32_t x, int32_t y, uint32_t radius, int player);

/// As gridStartIterate(), with the same results in the same order, keeping each result's grid key for
/// gridSubQuery().
GridQuery gridStartIterateWithKeys(int32_t x, int32_t y, uint32_t radius);

/// The subset of `parent` that gridStartIterate(x, y, radius) would return, taken from the parent's results
/// instead of the grid. The parent must come from gridStartIterateWithKeys() and cover the smaller query
/// (same centre, radius no larger than the parent's).
///
/// A grid query selects by the position each object had at gridReset() (its stored key) falling in the square
/// of the radius, then by its live position being within the radius. Both tests are applied here, so the set
/// is the direct query's, provided no object has moved or died since the parent was taken.
/// NOTE: The order is the parent's, which isn't part of the contract. Use this only for a consumer whose result
/// doesn't depend on iteration order.
GridQuery gridSubQuery(const GridQuery &parent, int32_t x, int32_t y, uint32_t radius);

#endif // __INCLUDED_SRC_MAPGRID_H__
