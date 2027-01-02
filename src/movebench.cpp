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
/** \file
 *  Deterministic movement benchmark runner. See movebench.h.
 */

#include "movebench.h"

#include "lib/framework/frame.h"
#include "lib/framework/crc.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/netplay/sync_debug.h"

#include "perfcounters.h"

#include "action.h"
#include "droid.h"
#include "game_world.h"
#include "map.h"
#include "mapgrid.h"
#include "move.h"
#include "order.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <nonstd/optional.hpp>
using nonstd::optional;
#include <vector>

#include <nlohmann/json.hpp>

MovementMetrics *g_moveMetrics = nullptr;

namespace
{

/// A scenario is a tests/ config plus the fixed budget and seed it runs under.
struct BenchScenario
{
	const char *name;
	const char *testConfig;   ///< file under tests/, launched as if by --skirmish
	uint32_t    tickBudget;   ///< hard cap, in game state updates
	uint32_t    seed;         ///< fixed seed for the synchronised RNG
	/// Whether to stop as soon as everything ordered has arrived. Scenarios that
	/// re-order their units mid-run must set this false, since they would
	/// otherwise end at the first moment a leg happens to be complete.
	bool        endOnCompletion = true;
};

/// Tracks one droid from the tick it was first seen under a move order.
struct TrackedDroid
{
	uint32_t id = 0;
	Vector2i goal = Vector2i(0, 0);
	Vector2i lastPos = Vector2i(0, 0);
	uint32_t startTick = 0;
	uint32_t startDistTiles = 0;   ///< straight-line distance to the goal when this leg began, in tiles
	uint32_t arrivalTick = 0;
	uint32_t lastFarTick = 0;      ///< last tick this droid sat outside NEAR_RADIUS of its goal
	bool     everNear = false;     ///< whether it has ever come inside NEAR_RADIUS of its goal
	uint32_t waitRouteTicks = 0;   ///< ticks spent waiting for a route it never got
	uint32_t stallTicks = 0;       ///< far-from-goal ticks spent effectively stationary
	uint32_t activeTicks = 0;      ///< far-from-goal ticks observed
	uint32_t travelWorld = 0;      ///< world units driven while far from the goal, this leg
	bool     arrived = false;
};

const BenchScenario scenarios[] =
{
	// Tracked units through a sloped cliff corridor.
	{ "counterflow_tracked", "movebench_counterflow_tracked.json", 5000, 0x5EEDBEEF },
	// Same map and block, one direction only. Control for the above.
	{ "oneway_tracked",      "movebench_oneway_tracked.json",      1200, 0x5EEDBEEF },
	// Same conflict on the person movement model, at higher density.
	{ "counterflow_cyborg",  "movebench_counterflow_cyborg.json",  5000, 0x5EEDBEEF },
	// Congestion. One destination for everyone, and a column past parked allies.
	{ "blob",                "movebench_blob.json",                3000, 0x5EEDBEEF },
	{ "parking",             "movebench_parking.json",              900, 0x5EEDBEEF },
	// The parking column past a field carrying stale move targets, and on lighter or lower-skid propulsion.
	{ "parking_stale",       "movebench_parking_stale.json",        900, 0x5EEDBEEF },
	{ "parking_light",       "movebench_parking_light.json",        900, 0x5EEDBEEF },
	{ "parking_light_stale", "movebench_parking_light_stale.json",  900, 0x5EEDBEEF },
	{ "parking_hover",       "movebench_parking_hover.json",        900, 0x5EEDBEEF },
	{ "parking_hover_stale", "movebench_parking_hover_stale.json",  900, 0x5EEDBEEF },
	// A second truck joining the first's build, on open ground and walled in to a single build tile.
	{ "helpbuild_hover",     "movebench_helpbuild_hover.json",      900, 0x5EEDBEEF },
	{ "helpbuild_tracked",   "movebench_helpbuild_tracked.json",    900, 0x5EEDBEEF },
	{ "helpbuild_hover_slot",   "movebench_helpbuild_hover_slot.json",   900, 0x5EEDBEEF },
	{ "helpbuild_tracked_slot", "movebench_helpbuild_tracked_slot.json", 900, 0x5EEDBEEF },
	// The same conflict at other gap widths. Tracked units do not start
	// resolving it until 4 tiles, so w3 sits just below the threshold and w4
	// has room to move in both directions.
	{ "counterflow_w1",      "movebench_counterflow_w1.json",      5000, 0x5EEDBEEF },
	// Real-map acceptance pair. Opposing tank and cyborg flows with mid-transit
	// re-orders, through Sk-Mountain's chained winding passes and Sk-Rush's
	// centre corridor with its mid-corridor departure turn. Between them they
	// cover chains, pockets, pinch threading, S-bends and lane handedness, and
	// they test complementary halves: what fixes one has repeatedly broken the
	// other, so neither alone is evidence.
	{ "mountain_chain",      "movebench_mountain_chain.json",      4000, 0x5EEDBEEF, false },
	// As mountain_chain with the cyborg destination on the near side of the
	// tank intake, crossing the exit stream against the entering queue.
	{ "mountain_chain_cross", "movebench_mountain_chain_cross.json", 4000, 0x5EEDBEEF, false },
	{ "rush_turn",           "movebench_rush_turn.json",           4000, 0x5EEDBEEF, false },
	// Mass corner head-on: two full clusters swap across Sk-Rush's north-west,
	// both flows cutting the same open corner from opposite directions at a
	// scale where the corner scrum dominates the whole run.
	{ "rush_corner",         "movebench_rush_corner.json",         4000, 0x5EEDBEEF, false },
	// The same head-on with the corridors stripped: the Sk-Rush corner mass
	// alone on open ground, so the corner scrum is isolated from every piece
	// of corridor machinery.
	{ "open_corner",         "movebench_open_corner.json",         4000, 0x5EEDBEEF, false },
	// A clone-wars army shuffled back and forth behind a line of spaced wall
	// segments on flat ground, every goal behind the line. Reports on stderr
	// how many units strayed out through the gaps in front of it.
	{ "wallline",            "movebench_wallline.json",            2500, 0x5EEDBEEF, false },
	{ "counterflow_w3",      "movebench_counterflow_w3.json",      5000, 0x5EEDBEEF },
	{ "counterflow_w4",      "movebench_counterflow_w4.json",      5000, 0x5EEDBEEF },
	{ "shift0",             "movebench_shift0.json",             1200, 0x5EEDBEEF },
	{ "shift1",             "movebench_shift1.json",             1200, 0x5EEDBEEF },
	{ "shift2",             "movebench_shift2.json",             1200, 0x5EEDBEEF },
	// Two equal routes through the wall, so congestion has somewhere to go.
	{ "tworoute",            "movebench_tworoute.json",            5000, 0x5EEDBEEF },
	{ "counterflow_w6",      "movebench_counterflow_w6.json",      1200, 0x5EEDBEEF },
	{ "counterflow_w8",      "movebench_counterflow_w8.json",      1200, 0x5EEDBEEF },
	// Opposing flows meeting the pass on different diagonals.
	{ "crossing",            "movebench_crossing.json",            5000, 0x5EEDBEEF },
	{ "separating",          "movebench_separating.json",          5000, 0x5EEDBEEF },
	// Same-direction cluster rounding a corner, uniform and mixed speed.
	{ "corner",              "movebench_corner.json",              3000, 0x5EEDBEEF },
	{ "corner_mixed",        "movebench_corner_mixed.json",        3000, 0x5EEDBEEF },
	// Guards against over-yielding and against eroding enemy blocking.
	{ "openfield",           "movebench_openfield.json",            900, 0x5EEDBEEF },
	// Re-orders its units repeatedly, so it must run its whole budget.
	{ "strafe",              "movebench_strafe.json",              1200, 0x5EEDBEEF, false },
	{ "enemyblock",          "movebench_enemyblock.json",           900, 0x5EEDBEEF },
	{ "enemyblock_press",    "movebench_enemyblock_press.json",      900, 0x5EEDBEEF },
	// Guards the coordination scope: the counterflow conflict across enemy lines,
	// where neither side may lane up with or wait for the other.
	{ "counterflow_hostile", "movebench_counterflow_hostile.json",  5000, 0x5EEDBEEF },
	// Performance scenarios, read through the per-tick counters rather than the
	// scorecard - units die and re-order, so they always run their whole budget.
	// The scenarios above fire no shot and never crowd units into one collision
	// radius, so these cover visibility, targeting, line of fire, projectiles,
	// rearm pads and the neighbor queries.
	// Their challenge files give the hostile player "ai": "none". The skirmish AIs
	// call Math.random() rather than the synchronized random(), so an AI with armed
	// units to command makes the run differ tick by tick between two runs of the
	// same binary.
	{ "perf_cyborg_blob",    "movebench_perf_cyborg_blob.json",     3000, 0x5EEDBEEF, false },
	{ "perf_battle",         "movebench_perf_battle.json",          1000, 0x5EEDBEEF, false },
	{ "perf_walled_assault", "movebench_perf_walled_assault.json",  3000, 0x5EEDBEEF, false },
	{ "perf_artillery",      "movebench_perf_artillery.json",       2000, 0x5EEDBEEF, false },
	{ "perf_vtol_rearm",     "movebench_perf_vtol_rearm.json",      3000, 0x5EEDBEEF, false },
	{ "perf_scout_patrol",   "movebench_perf_scout_patrol.json",    1500, 0x5EEDBEEF, false },
	{ "perf_repair_search",  "movebench_perf_repair_search.json",   2000, 0x5EEDBEEF, false },
	{ "perf_repair_facility","movebench_perf_repair_facility.json", 2000, 0x5EEDBEEF, false },
	{ "perf_atmosphere",     "movebench_perf_atmosphere.json",      2000, 0x5EEDBEEF, false },
	// Not a benchmark: deaths of every shape the GameState save / load tests need (tests/gamestate).
	{ "gamestate_deaths",    "movebench_gamestate_deaths.json",     2000, 0x5EEDBEEF, false },
	// Not a benchmark: script groups and labels the GameState save / load tests need (tests/gamestate).
	{ "gamestate_scripts",   "movebench_gamestate_scripts.json",    1500, 0x5EEDBEEF, false },
	// Not a benchmark: script state an in-process restore has to roll back (prints rewindscript: lines).
	{ "gamestate_rewind",    "movebench_gamestate_rewind.json",      600, 0x5EEDBEEF, false },
	// Not a benchmark: grid readers and objects that died earlier in the same tick (prints deadgrid: lines).
	{ "dead_grid",           "movebench_dead_grid.json",             200, 0x5EEDBEEF, false },
	// Not a benchmark: structures that change sides, or only give a reward (prints rewardvision: lines).
	{ "reward_vision",       "movebench_reward_vision.json",         400, 0x5EEDBEEF, false },
	// Not a benchmark: structures left half demolished (prints demolishvision: lines).
	{ "demolish_vision",     "movebench_demolish_vision.json",       700, 0x5EEDBEEF, false },
};

optional<uint32_t> seedOverride;
uint32_t arrangementIndex = 0;
uint32_t watchSpeedPercent = 100;
bool watching = false;

const BenchScenario *activeScenario = nullptr;
const BenchScenario *restoredScenario = nullptr;   ///< the scenario a loaded save was, if any
MovementMetrics      metrics;
std::string          activeTestConfig;

uint32_t tickCount = 0;
std::map<uint32_t, TrackedDroid> tracked;   ///< keyed by droid id, ordered for determinism
std::vector<uint32_t> arrivalTicks;         ///< every arrival, including repeat legs
std::vector<uint32_t> arrivalDistTiles;     ///< leg distance for each arrival, parallel to arrivalTicks
std::vector<uint32_t> tickPeakDensity;      ///< per tick, the size of the largest cluster of tracked droids
bool     runFinished = false;

/// Sampled over every live droid, ordered or not.
uint64_t pauseTicks = 0;           ///< droid-ticks spent in MOVEPAUSE
uint64_t strandedPauseTicks = 0;   ///< droid-ticks in MOVEPAUSE with no bump clock, which nothing releases
uint64_t overlapPairTicks = 0;     ///< pair-ticks with two hulls closer than OVERLAP_FRACTION of their combined radius
uint32_t worstOverlapPct = 0;      ///< deepest penetration seen, as a percentage of the combined radius
std::map<uint32_t, uint32_t> builderFirstBuildTick; ///< construct droids under a build order -> tick they first reached DACTION_BUILD, 0 until then
uint64_t moveToBuildTicks = 0;     ///< droid-ticks builders spent in DACTION_MOVETOBUILD

/// Two hulls closer than this share of their combined collision radius count as overlapping.
/// The slide and soft-pass paths allow some contact by design, so this sits below touching.
const int32_t OVERLAP_FRACTION_PCT = 80;

/// Two tracked droids within this of each other count as packed together. At a
/// tile and a half it catches touching neighbours without counting a whole open
/// field, so a tight blob reads high and two clean lanes read low.
const int32_t DENSITY_RADIUS = 3 * TILE_UNITS / 2;

/// A droid counts as arrived once it is within this of its ordered destination.
/// Units settle next to a goal tile rather than on it when it is taken, so this
/// allows a tile and a half - the same slack the movement code itself uses when
/// deciding a droid is near enough to its destination.
const int32_t ARRIVE_TOLERANCE = 3 * TILE_UNITS / 2;

/// A droid counts as near its destination within this. Where ARRIVE_TOLERANCE
/// asks whether a unit parked on its goal, this asks whether it joined the
/// crowd massed around it: a packed cluster the size of the mass scenarios'
/// blocks fills a disc of about this radius, so a unit inside it reads to the
/// eye as having gotten there even when the goal tile itself is taken.
const int32_t NEAR_RADIUS = MOVEBENCH_NEAR_RADIUS;

/// Below this per-update displacement a droid reads as waiting rather than
/// driving. The slowest cohorts cruise near seven world units per update, at
/// the open-field floor of just under two seconds per tile, so the cut sits
/// far beneath that: only a unit whose motion is zeroed, or all but zeroed,
/// falls under it.
const int32_t STALL_STEP = TILE_UNITS / 64;

const BenchScenario *findScenario(const std::string &name)
{
	for (const auto &s : scenarios)
	{
		if (name == s.name)
		{
			return &s;
		}
	}
	return nullptr;
}

void sampleMovementState()
{
	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[player])
		{
			if (psDroid->died)
			{
				continue;
			}
			if (psDroid->sMove.Status == MOVEPAUSE)
			{
				++pauseTicks;
				if (psDroid->sMove.bumpTime == 0)
				{
					++strandedPauseTicks;
				}
			}
			if (psDroid->isConstructionDroid()
			    && (psDroid->order.type == DORDER_BUILD || psDroid->order.type == DORDER_HELPBUILD
			        || psDroid->order.type == DORDER_LINEBUILD))
			{
				uint32_t &first = builderFirstBuildTick[psDroid->id];
				if (psDroid->action == DACTION_MOVETOBUILD)
				{
					++moveToBuildTicks;
				}
				else if (psDroid->action == DACTION_BUILD && first == 0)
				{
					first = tickCount;
				}
			}
			if (psDroid->isFlying() || psDroid->isTransporter())
			{
				continue;
			}
			const int32_t selfR = moveObjRadius(psDroid);
			for (BASE_OBJECT *psObj : gridStartIterate(psDroid->pos.x, psDroid->pos.y, 2 * TILE_UNITS))
			{
				const DROID *psOther = castDroid(psObj);
				// Each pair once, by id order.
				if (psOther == nullptr || psOther->died || psOther->id <= psDroid->id
				    || psOther->isFlying() || psOther->isTransporter())
				{
					continue;
				}
				const int32_t combined = selfR + moveObjRadius(psOther);
				const int32_t dist = iHypot(psOther->pos.xy() - psDroid->pos.xy());
				if (dist * 100 < combined * OVERLAP_FRACTION_PCT)
				{
					++overlapPairTicks;
					worstOverlapPct = std::max<uint32_t>(worstOverlapPct, 100 - dist * 100 / combined);
				}
			}
		}
	}
}

/// Picks up any droid that has been given a move order, and notes when it arrives.
void sampleDroids()
{
	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[player])
		{
			auto it = tracked.find(psDroid->id);
			if (it == tracked.end())
			{
				if (psDroid->order.type != DORDER_MOVE)
				{
					continue;
				}
				TrackedDroid t;
				t.id = psDroid->id;
				t.goal = psDroid->order.pos;
				t.lastPos = psDroid->pos.xy();
				t.startTick = tickCount;
				t.startDistTiles = static_cast<uint32_t>(iHypot(psDroid->order.pos - psDroid->pos.xy()) / TILE_UNITS);
				tracked[psDroid->id] = t;
				continue;
			}

			TrackedDroid &t = it->second;
			if (psDroid->sMove.Status == MOVEWAITROUTE)
			{
				++t.waitRouteTicks;
			}
			const Vector2i step = psDroid->pos.xy() - t.lastPos;
			t.lastPos = psDroid->pos.xy();

			// A fresh move order to somewhere else starts a new leg, so the
			// droid is timed again from here. Scenarios that strafe back and
			// forth get a per-leg time this way rather than only a first-leg one.
			if (psDroid->order.type == DORDER_MOVE && psDroid->order.pos != t.goal)
			{
				t.goal = psDroid->order.pos;
				t.startTick = tickCount;
				t.startDistTiles = static_cast<uint32_t>(iHypot(psDroid->order.pos - psDroid->pos.xy()) / TILE_UNITS);
				t.travelWorld = 0;
				t.arrived = false;
			}

			// The stall clock only runs while the droid is still far from its
			// goal: a unit held at its spawn or wedged in a scrum is waiting,
			// a unit parked in the crowd around its destination is done. Tying
			// it to the strict arrival tolerance instead would book a settled
			// unit's parked time as stalling whenever its goal tile is taken.
			const Vector2i delta = psDroid->pos.xy() - t.goal;
			if (dot(delta, delta) <= NEAR_RADIUS * NEAR_RADIUS)
			{
				t.everNear = true;
			}
			if (dot(delta, delta) > NEAR_RADIUS * NEAR_RADIUS)
			{
				t.lastFarTick = tickCount;
				++t.activeTicks;
				if (dot(step, step) < STALL_STEP * STALL_STEP)
				{
					++t.stallTicks;
				}
				else
				{
					t.travelWorld += static_cast<uint32_t>(iHypot(step));
				}
			}
			if (t.arrived)
			{
				continue;
			}
			// Verify by position rather than by movement state: arrival and the
			// blocked give-up both funnel through MOVETURN into MOVEINACTIVE, so
			// the movement state alone cannot tell them apart.
			if (dot(delta, delta) <= ARRIVE_TOLERANCE * ARRIVE_TOLERANCE)
			{
				t.arrived = true;
				t.arrivalTick = tickCount - t.startTick;
				arrivalTicks.push_back(t.arrivalTick);
				arrivalDistTiles.push_back(t.startDistTiles);
			}
		}
	}
}

// Records how tightly the tracked droids are packed this tick, as the size of
// the largest cluster within DENSITY_RADIUS of any one of them. A slow untangle
// keeps this high for a long time, so the sustained value tells apart a scenario
// that clears quickly from one that jams into a blob and only slowly resolves.
void sampleDensity()
{
	uint32_t peak = 0;
	for (const auto &a : tracked)
	{
		uint32_t neighbours = 0;
		for (const auto &b : tracked)
		{
			if (a.first == b.first)
			{
				continue;
			}
			const Vector2i d = a.second.lastPos - b.second.lastPos;
			if (dot(d, d) <= DENSITY_RADIUS * DENSITY_RADIUS)
			{
				++neighbours;
			}
		}
		peak = std::max(peak, neighbours);
	}
	tickPeakDensity.push_back(peak);
}

/// CRC of every live droid's final position, taken in id order.
uint32_t finalPositionsCrc()
{
	std::vector<const DROID *> droids;
	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[player])
		{
			droids.push_back(psDroid);
		}
	}
	std::sort(droids.begin(), droids.end(), [](const DROID *a, const DROID *b) {
		return a->id < b->id;
	});

	uint32_t crc = 0;
	for (const DROID *psDroid : droids)
	{
		const Vector2i p = psDroid->pos.xy();
		crc = crcSumVector2i(crc, &p, 1);
	}
	return crc;
}

/// Mean distance from the tracked units' centroid, in tiles. Says whether a
/// block stayed coherent or got smeared.
uint32_t formationSpreadTiles()
{
	if (tracked.empty())
	{
		return 0;
	}
	int64_t sumX = 0;
	int64_t sumY = 0;
	for (const auto &entry : tracked)
	{
		sumX += entry.second.lastPos.x;
		sumY += entry.second.lastPos.y;
	}
	const Vector2i centroid(static_cast<int32_t>(sumX / static_cast<int64_t>(tracked.size())),
	                        static_cast<int32_t>(sumY / static_cast<int64_t>(tracked.size())));

	int64_t sumDist = 0;
	for (const auto &entry : tracked)
	{
		sumDist += iHypot(entry.second.lastPos - centroid);
	}
	return static_cast<uint32_t>(sumDist / static_cast<int64_t>(tracked.size()) / TILE_UNITS);
}

uint32_t percentile(std::vector<uint32_t> &sorted, unsigned pct)
{
	if (sorted.empty())
	{
		return 0;
	}
	const size_t idx = std::min(sorted.size() - 1, (sorted.size() * pct) / 100);
	return sorted[idx];
}

void writeScorecard(bool completed)
{
	std::vector<uint32_t> arrivals = arrivalTicks;
	std::vector<uint32_t> remaining;   // how far the stragglers still are, in tiles
	uint32_t arrivedNow = 0;
	for (const auto &entry : tracked)
	{
		if (entry.second.arrived)
		{
			++arrivedNow;
		}
		else
		{
			const Vector2i delta = entry.second.lastPos - entry.second.goal;
			remaining.push_back(static_cast<uint32_t>(iHypot(delta) / TILE_UNITS));
		}
	}
	std::sort(arrivals.begin(), arrivals.end());
	std::sort(remaining.begin(), remaining.end());

	nlohmann::json card = nlohmann::json::object();
	card["scenario"] = activeScenario->name;
	card["seed"] = movementBenchSeed();
	card["arrangement"] = arrangementIndex;
	card["ticks"] = tickCount;
	card["tickBudget"] = activeScenario->tickBudget;
	card["completed"] = completed;
	card["timedOut"] = !completed;
	card["unitsOrdered"] = static_cast<uint32_t>(tracked.size());
	card["unitsArrived"] = arrivedNow;
	card["formationSpreadTiles"] = formationSpreadTiles();
	card["arrival_p50"] = percentile(arrivals, 50);
	card["arrival_p95"] = percentile(arrivals, 95);
	// The same arrivals in seconds at normal play speed, since a game update is
	// a tenth of a second. This is the number that reads as how long a player
	// waits, where the update count on its own hides a multi-minute crawl inside
	// a budget measured in thousands of updates.
	card["arrival_p50_s"] = percentile(arrivals, 50) / static_cast<double>(GAME_UPDATES_PER_SEC);
	card["arrival_p95_s"] = percentile(arrivals, 95) / static_cast<double>(GAME_UPDATES_PER_SEC);
	// Arrival normalized by the straight-line distance of each leg, in seconds
	// per tile, so scenarios of different lengths compare on one scale. Free
	// travel sits near the open-field value and contention shows up as a multiple
	// of it, which the raw arrival time cannot separate from a longer route.
	std::vector<uint32_t> perTileCs;   // centiseconds of arrival per tile of leg distance
	for (size_t i = 0; i < arrivalTicks.size(); ++i)
	{
		if (arrivalDistTiles[i] > 0)
		{
			perTileCs.push_back(arrivalTicks[i] * 10 / arrivalDistTiles[i]);
		}
	}
	std::sort(perTileCs.begin(), perTileCs.end());
	card["secPerTile_p50"] = percentile(perTileCs, 50) / 100.0;
	card["secPerTile_p95"] = percentile(perTileCs, 95) / 100.0;
	std::vector<uint32_t> density = tickPeakDensity;
	std::sort(density.begin(), density.end());
	card["peakDensity"] = density.empty() ? 0 : density.back();
	card["density_p95"] = percentile(density, 95);
	// Distance still to go for whatever did not arrive, in tiles. Separates
	// "jammed at the pass" from "never left the start".
	card["stuckRemainingTiles_p50"] = percentile(remaining, 50);
	card["stuckRemainingTiles_p95"] = percentile(remaining, 95);
	// When the run settled to the eye. Each droid's value is the last time it
	// sat outside NEAR_RADIUS of its goal, so a unit shoved back out re-arms
	// its clock and transient pass-throughs do not count. The percentile over
	// units is the moment that share of the force was massed around its
	// destination for good, which tracks the visual impression of "mostly
	// there" where the strict arrival tolerance above does not.
	std::vector<uint32_t> settle;
	std::vector<uint32_t> stallShare;
	uint32_t nearNow = 0;
	uint32_t neverNear = 0;
	uint32_t routeStarved = 0;
	for (const auto &entry : tracked)
	{
		if (!entry.second.everNear)
		{
			++neverNear;
		}
		if (entry.second.waitRouteTicks * 2 > tickCount)
		{
			++routeStarved;
		}
		settle.push_back(entry.second.lastFarTick);
		if (entry.second.activeTicks > 0)
		{
			stallShare.push_back(entry.second.stallTicks * 100 / entry.second.activeTicks);
		}
		const Vector2i delta = entry.second.lastPos - entry.second.goal;
		if (dot(delta, delta) <= NEAR_RADIUS * NEAR_RADIUS)
		{
			++nearNow;
		}
	}
	std::sort(settle.begin(), settle.end());
	std::sort(stallShare.begin(), stallShare.end());
	card["unitsNear"] = nearNow;
	// Units that never came within NEAR_RADIUS of their goal at any point in
	// the run. `unitsNear` reads the final tick only, so this says whether a
	// short count is drift out of the ring or a unit that never made it.
	card["unitsNeverNear"] = neverNear;
	// Units that spent more than half the run in MOVEWAITROUTE, asking for a
	// route and not getting one: such a unit says nothing about the movement
	// under test. Physical blockage does not count here - a droid boxed in by
	// traffic still gets its route, it just cannot drive it.
	card["unitsRouteStarved"] = routeStarved;
	// The longest any ordered unit waited, with never getting there counted as
	// the whole run rather than left out: the arrival percentiles are taken
	// over the units that reached tolerance, so a unit wedged for good would
	// otherwise read as a shorter tail. A unit that stopped inside NEAR_RADIUS
	// is not abandoned, only parked in the crowd around a taken goal tile.
	const uint32_t worstArrival = (nearNow < tracked.size() || arrivals.empty())
	                              ? tickCount : arrivals.back();
	card["worstArrival_s"] = worstArrival / static_cast<double>(GAME_UPDATES_PER_SEC);
	card["settle_p50_s"] = percentile(settle, 50) / static_cast<double>(GAME_UPDATES_PER_SEC);
	card["settle_p95_s"] = percentile(settle, 95) / static_cast<double>(GAME_UPDATES_PER_SEC);
	// Share of each droid's far-from-goal time spent effectively stationary.
	// Hard stops count collisions, this counts waiting: a force can post few
	// hard stops and still spend most of its journey standing in a queue, and
	// the difference between steady flow along a chosen route and a blob that
	// only slowly drains is exactly this number. Time on a longer route counts
	// as moving, so a detour scores by its travel, not by its distance.
	card["stallSharePct_p50"] = percentile(stallShare, 50);
	card["stallSharePct_p95"] = percentile(stallShare, 95);
	// Distance driven against the crow flies, per droid, as a percentage of
	// the far phase of its current leg. Near-geodesic travel reads around 100
	// however long it took, a route that swings around the far side of the map
	// reads by how much farther it drove, and aimless wandering inflates it the
	// same way. With stall share this splits coordination from avoidance: a
	// managed queue is high stall with detour near the map's route floor, a
	// divergent reroute is low stall and high detour, churning wander is high
	// on both, and settle time separates a queue that drains from a jam that
	// never does, since a wedged unit barely drives at all. unitsDetoured
	// counts droids half again over the straight line, so a whole group taking
	// the long way reads as roughly that group's size. Legs too short to judge
	// are excluded.
	std::vector<uint32_t> detour;
	uint32_t detoured = 0;
	const uint32_t nearTiles = NEAR_RADIUS / TILE_UNITS;
	for (const auto &entry : tracked)
	{
		if (entry.second.startDistTiles < 2 * nearTiles)
		{
			continue;
		}
		const uint32_t farTiles = entry.second.startDistTiles - nearTiles;
		const uint32_t pct = entry.second.travelWorld * 100 / (farTiles * TILE_UNITS);
		detour.push_back(pct);
		if (pct >= 150)
		{
			++detoured;
		}
	}
	std::sort(detour.begin(), detour.end());
	card["detourPct_p50"] = percentile(detour, 50);
	card["detourPct_p95"] = percentile(detour, 95);
	card["unitsDetoured"] = detoured;
	card["bumps"] = metrics.bumps;
	card["bumpsRepeat"] = metrics.bumpsRepeat;
	card["hardStops"] = metrics.hardStops;
	// Hard stops split by where they happened: the total moves whenever packing
	// at a shared goal changes, and `hardStopsTransit` is the journey.
	card["hardStopsTransit"] = metrics.hardStopsTransit;
	card["hardStopsNear"] = metrics.hardStopsNear;
	// Concentration of the hard stops. A healthy congestion profile spreads
	// them across the crowd, one wedged unit grinding against its neighbors
	// concentrates them. hardStops flat while the share collapses means fewer
	// stuck units, not less congestion, and a rising share fingers a grinder.
	uint32_t topStops = 0;
	for (const auto &kv : metrics.hardStopsByDroid)
	{
		topStops = std::max<uint32_t>(topStops, kv.second);
	}
	card["hardStopDroids"] = metrics.hardStopsByDroid.size();
	card["hardStopsTop"] = topStops;
	card["hardStopsTopSharePct"] = metrics.hardStops > 0 ? static_cast<uint64_t>(topStops) * 100 / metrics.hardStops : 0;
	card["giveUps"] = metrics.giveUps;
	card["giveUpsApplied"] = metrics.giveUpsApplied;
	card["repaths"] = metrics.repaths;
	card["shuffles"] = metrics.shuffles;
	card["shufflesNowhere"] = metrics.shufflesNowhere;
	card["stillBumps"] = metrics.stillBumps;
	card["pauseTicks"] = pauseTicks;
	card["strandedPauseTicks"] = strandedPauseTicks;
	card["overlapPairTicks"] = overlapPairTicks;
	card["worstOverlapPct"] = worstOverlapPct;
	// Tracked droids that ended the run still carrying their move order without having arrived.
	uint32_t stillOrdered = 0;
	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[player])
		{
			const auto it = tracked.find(psDroid->id);
			if (it != tracked.end() && !it->second.arrived && psDroid->order.type == DORDER_MOVE)
			{
				++stillOrdered;
			}
		}
	}
	card["unitsStillOrdered"] = stillOrdered;
	// Builders: how many were under a build order, how many got to build, and when the last of them
	// started (one that never started counts as the whole run).
	uint32_t buildersStarted = 0;
	uint32_t lastBuildStart = 0;
	for (const auto &kv : builderFirstBuildTick)
	{
		if (kv.second != 0)
		{
			++buildersStarted;
			lastBuildStart = std::max(lastBuildStart, kv.second);
		}
		else
		{
			lastBuildStart = tickCount;
		}
	}
	card["buildersOrdered"] = static_cast<uint32_t>(builderFirstBuildTick.size());
	card["buildersStarted"] = buildersStarted;
	card["buildStartLast_s"] = lastBuildStart / static_cast<double>(GAME_UPDATES_PER_SEC);
	card["moveToBuildTicks"] = moveToBuildTicks;
	card["finalPositionsCrc"] = finalPositionsCrc();

	const std::string dumped = card.dump(4);

	// stdout is what CI reads. The file is for diffing against a baseline.
	fprintf(stdout, "%s\n", dumped.c_str());
	fflush(stdout);

	const std::string outPath = std::string("movebench_") + activeScenario->name + ".json";
	PHYSFS_file *fileHandle = PHYSFS_openWrite(outPath.c_str());
	if (fileHandle == nullptr)
	{
		debug(LOG_ERROR, "Failed to open %s for writing: %s", outPath.c_str(), WZ_PHYSFS_getLastError());
		return;
	}
	WZ_PHYSFS_writeBytes(fileHandle, dumped.c_str(), static_cast<PHYSFS_uint32>(dumped.size()));
	PHYSFS_close(fileHandle);
	debug(LOG_INFO, "movebench: wrote scorecard to %s", outPath.c_str());
}

} // anonymous namespace

void movementBenchSetWatching()
{
	watching = true;
}

bool movementBenchSelectScenario(const std::string &name)
{
	const BenchScenario *scenario = findScenario(name);
	if (scenario == nullptr)
	{
		return false;
	}
	activeScenario = scenario;
	activeTestConfig = scenario->testConfig;
	g_moveMetrics = &metrics;
	// WZ_MOVEBENCH_TRACE=<droid id> turns on the object trace for one droid.
	if (const char *traceEnv = getenv("WZ_MOVEBENCH_TRACE"))
	{
		objTraceEnable(static_cast<UDWORD>(atoi(traceEnv)));
	}
	// Watched and headless runs of a scenario must be the same simulation, so
	// the order-queue latency negotiation goes wall-clock-free for the bench.
	gameTimeSetDeterministicLatency(true);
	return true;
}

bool movementBenchActive()
{
	return activeScenario != nullptr;
}

bool movementBenchGame()
{
	return activeScenario != nullptr || restoredScenario != nullptr;
}

std::string movementBenchGameScenario()
{
	const BenchScenario *scenario = activeScenario != nullptr ? activeScenario : restoredScenario;
	return scenario != nullptr ? scenario->name : std::string();
}

void movementBenchSetRestored(const std::string &name, uint32_t arrangement)
{
	restoredScenario = name.empty() ? nullptr : findScenario(name);
	if (restoredScenario != nullptr)
	{
		arrangementIndex = arrangement;
	}
}

bool movementBenchWatching()
{
	return watching;
}

const std::string &movementBenchTestConfig()
{
	return activeTestConfig;
}

uint32_t movementBenchSeed()
{
	ASSERT_OR_RETURN(0, activeScenario != nullptr, "No active movement bench scenario");
	return seedOverride.value_or(activeScenario->seed);
}

void movementBenchSetSeed(uint32_t seed)
{
	seedOverride = seed;
}

void movementBenchSetWatchSpeed(uint32_t percent)
{
	watchSpeedPercent = percent;
}

uint32_t movementBenchWatchSpeed()
{
	return watchSpeedPercent;
}

void movementBenchSetArrangement(uint32_t index)
{
	arrangementIndex = index;
}

uint32_t movementBenchArrangement()
{
	return arrangementIndex;
}

void movementBenchUpdate()
{
	if (activeScenario == nullptr || runFinished)
	{
		return;
	}

	++tickCount;
	if (tickCount == 1 && traceID != static_cast<UDWORD>(-1))
	{
		for (unsigned player = 0; player < MAX_PLAYERS; ++player)
		{
			for (const DROID *psDroid : gameWorld.objects.droids[player])
			{
				debug(LOG_INFO, "movebench: droid id %u player %u type %d at (%d,%d)", psDroid->id, player, (int)psDroid->droidType, map_coord(psDroid->pos.x), map_coord(psDroid->pos.y));
			}
		}
	}
	if (traceID != static_cast<UDWORD>(-1) && tickCount % 20 == 0)
	{
		for (unsigned player = 0; player < MAX_PLAYERS; ++player)
		{
			for (const DROID *psDroid : gameWorld.objects.droids[player])
			{
				if (psDroid->id == traceID)
				{
					debug(LOG_INFO, "movebench: tick %u droid %u at (%d,%d) status %d action %d order %d speed %d bumpTime %u target (%d,%d) pathIndex %d/%zu",
					      tickCount, psDroid->id, psDroid->pos.x, psDroid->pos.y, (int)psDroid->sMove.Status, (int)psDroid->action, (int)psDroid->order.type,
					      psDroid->sMove.speed, psDroid->sMove.bumpTime, psDroid->sMove.target.x, psDroid->sMove.target.y, psDroid->sMove.pathIndex, psDroid->sMove.asPath.size());
				}
			}
		}
	}
	sampleDroids();
	sampleMovementState();
	sampleDensity();

	// Finish early once everything ordered has arrived, so easy scenarios stay
	// quick, but always stop at the budget so a jammed one still terminates.
	// A scenario that orders builds instead of moves is complete once every builder has started building.
	const bool movesDone = !tracked.empty()
	                       && std::all_of(tracked.begin(), tracked.end(),
	                                      [](const std::pair<const uint32_t, TrackedDroid> &e) {
	                                          return e.second.arrived;
	                                      });
	const bool buildsDone = tracked.empty() && !builderFirstBuildTick.empty()
	                        && std::all_of(builderFirstBuildTick.begin(), builderFirstBuildTick.end(),
	                                       [](const std::pair<const uint32_t, uint32_t> &e) {
	                                           return e.second != 0;
	                                       });
	const bool completed = activeScenario->endOnCompletion && (movesDone || buildsDone);
	if (!completed && tickCount < activeScenario->tickBudget)
	{
		return;
	}

	runFinished = true;
	writeScorecard(completed);
	// wzQuit takes a few more ticks to land, and how many depends on wall clock. Stop writing here so
	// two runs of the same scenario produce the same number of lines. A watched run keeps its counters
	// open, since the point of watching is to go on measuring past the budget.
	setSyncCrcTraceFile("");
	if (!watching)
	{
		perf::close();
		wzQuit(0);
	}
	// When watching, the scorecard is written at the budget and the game is
	// left running so the scenario can be followed past it.
}
