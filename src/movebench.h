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
 *  Deterministic movement benchmark: metrics sink and headless scenario runner.
 *
 *  Measures movement quality as numbers so changes to the movement micro-AI can
 *  be scored against a baseline instead of judged by eye. Runs a scripted
 *  scenario headless for a fixed number of game ticks, then writes a JSON
 *  scorecard and quits.
 *
 *  Everything sampled here is deterministic sim state, and the scenario ends at
 *  a fixed tick, so two runs of the same scenario produce an identical
 *  finalPositionsCrc. A mismatch means something broke sync.
 */

#pragma once

#include "lib/framework/frame.h"

#include <cstdint>
#include <map>
#include <string>

/**
 * Counters sampled from the movement micro-AI while a bench scenario runs.
 *
 * The instance is only allocated in bench mode, so normal play pays one
 * predictable-not-taken branch per hook site.
 */
/// Six tiles, the radius `unitsNear` uses to answer whether a unit reached its
/// destination. Shared so the hard-stop split reads the same boundary.
constexpr int32_t MOVEBENCH_NEAR_RADIUS = 6 * 128;

struct MovementMetrics
{
	uint64_t bumps = 0;         ///< moveCalcDroidSlide registered a fresh bump
	uint64_t bumpsRepeat = 0;   ///< contact while already bumped (lastBump refresh)
	uint64_t hardStops = 0;     ///< second contact in one scan zeroed the move vector
	uint64_t hardStopsTransit = 0; ///< of those, the droid was outside NEAR_RADIUS of its destination
	uint64_t hardStopsNear = 0;    ///< of those, it was already within NEAR_RADIUS of its destination
	uint64_t giveUps = 0;       ///< moveBlocked gave up on the move entirely
	uint64_t giveUpsApplied = 0; ///< of those, the give-up actually changed the droid's move status
	uint64_t repaths = 0;       ///< moveBlocked rerouted to the same destination
	uint64_t shuffles = 0;      ///< moveShuffleDroid put a parked droid into MOVESHUFFLE
	uint64_t shufflesNowhere = 0; ///< moveShuffleDroid found nowhere for the parked droid to go
	uint64_t stillBumps = 0;    ///< a droid standing still with no bump clock was given one
	std::map<uint32_t, uint32_t> hardStopsByDroid; ///< per-droid hard stops, feeds the concentration fields
};

/// Non-null only while a bench scenario is running.
extern MovementMetrics *g_moveMetrics;

/// Marks this run as one to watch rather than benchmark.
void movementBenchSetWatching();

/// Selects the scenario to run. Returns false if the name is not a known scenario.
bool movementBenchSelectScenario(const std::string &name);

/// True if a scenario was selected for this run.
bool movementBenchActive();

/// True if this game is a bench scenario, run here or restored from a save. Its scripts get the bench script
/// functions. A restored scenario is not a bench run: no scorecard, no tick budget.
bool movementBenchGame();

/// The scenario this game is, run here or restored from a save, or empty.
std::string movementBenchGameScenario();

/// Records the scenario and arrangement of a save being loaded (none, for an empty or unknown name).
/// Called when a save's setup is read, before its scripts load.
void movementBenchSetRestored(const std::string &name, uint32_t arrangement);

/// The tests/ config file the active scenario launches. Empty if inactive.
const std::string &movementBenchTestConfig();

/// Fixed seed for the synchronised RNG, so a run is reproducible.
uint32_t movementBenchSeed();

/// True when the scenario is being watched rather than benchmarked. The run
/// keeps its window, runs at normal speed, and does not quit at the budget.
bool movementBenchWatching();

/// The speed of a watched run, in percent of normal speed.
/// (Slow motion keeps a scene equally busy on machines with long frame times.)
void movementBenchSetWatchSpeed(uint32_t percent);
uint32_t movementBenchWatchSpeed();

/// Selects which arrangement of a scenario to run. Scenarios read this through
/// benchArrangement() to place their spawn blocks, so the small space of
/// arrangements can be enumerated instead of sampled through an RNG that
/// scatters unevenly and collides.
void movementBenchSetArrangement(uint32_t index);

/// The arrangement selected for this run. Zero means the nominal layout.
uint32_t movementBenchArrangement();

/// Overrides the scenario's fixed seed, to gauge how sensitive a result is.
void movementBenchSetSeed(uint32_t seed);

/// Samples sim state and ends the run once complete. Called once per game state update.
void movementBenchUpdate();
