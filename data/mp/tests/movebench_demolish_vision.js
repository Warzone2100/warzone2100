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

include("tests/movebench_common.js");

// A jammer and a sensor tower left half demolished.
//
// The jammer hides a droid from an enemy tank that can only detect it by radar.
// Prints "demolishvision: <case>: ok" or "BUG":
// - jammed: the tank doesn't attack while the jammer is built
// - unjammed: the tank attacks while the jammer is half demolished
// - rejammed: the tank loses its target when the jammer is finished again
// The sensor tower is for the tile coverage check (--gamestate-check-coverage).
//
// Not a benchmark.

const ME = 0;
const ENEMY = 1;

const JAMMER = { x: 20, y: 12, struct: "ECM1PylonMk1" };
const SENSOR = { x: 44, y: 12, struct: "Sys-SensoTower02" };
const HIDDEN = { x: 20, y: 14 };
const TANK = { x: 20, y: 19 };

const DEMOLISH_MS = 5000;
const LEAVE_MS = 9000;
const UNJAMMED_MS = 14000;
const REBUILD_MS = 22000;  // after the matrix's save and rewind
const REJAMMED_AFTER_MS = 1000;  // before the tank moves close enough to see the droid

const ACTION_ATTACK = 6;  // DACTION_ATTACK

var jammer = null;
var sensor = null;
var jammerTruck = null;
var sensorTruck = null;
var tank = null;

function report(name, ok, detail)
{
	debug("demolishvision: " + name + ": " + (ok ? "ok" : "BUG") + " (" + detail + ")");
}

function checkTank(name, wantStatus, wantAttack)
{
	var s = getObject(STRUCTURE, ME, jammer);
	var t = getObject(DROID, ENEMY, tank);
	if (s === null || t === null)
	{
		report(name, false, "the " + (s === null ? "jammer" : "tank") + " is gone");
		return;
	}
	report(name, s.status === wantStatus && (t.action === ACTION_ATTACK) === wantAttack,
	       "the jammer is " + (s.status === BUILT ? "built" : "unfinished") + ", the tank's action is " + t.action);
}

function demolish()
{
	checkTank("jammed", BUILT, false);
	orderDroidObj(getObject(DROID, ME, jammerTruck), DORDER_DEMOLISH, getObject(STRUCTURE, ME, jammer));
	orderDroidObj(getObject(DROID, ME, sensorTruck), DORDER_DEMOLISH, getObject(STRUCTURE, ME, sensor));
}

// Too far for the idle trucks to go back and finish the structures
function leave()
{
	orderDroidLoc(getObject(DROID, ME, jammerTruck), DORDER_MOVE, 5, 5);
	orderDroidLoc(getObject(DROID, ME, sensorTruck), DORDER_MOVE, 56, 5);
}

function checkUnjammed()
{
	checkTank("unjammed", BEING_BUILT, true);
}

function rebuild()
{
	orderDroidObj(getObject(DROID, ME, jammerTruck), DORDER_HELPBUILD, getObject(STRUCTURE, ME, jammer));
}

function eventStructureBuilt(structure, droid)
{
	if (structure.id === jammer)
	{
		queue("checkRejammed", REJAMMED_AFTER_MS);
	}
}

function checkRejammed()
{
	checkTank("rejammed", BUILT, false);
}

function eventStartLevel()
{
	hackNetOff();
	benchEnable(ME, "truck");
	benchEnable(ME, "repair");
	benchEnable(ENEMY, "cannon");
	enableStructure(JAMMER.struct, ME);
	enableStructure(SENSOR.struct, ME);
	jammer = addStructure(JAMMER.struct, ME, JAMMER.x * 128, JAMMER.y * 128).id;
	sensor = addStructure(SENSOR.struct, ME, SENSOR.x * 128, SENSOR.y * 128).id;
	jammerTruck = benchSpawnFixed(ME, "truck", JAMMER.x - 1, JAMMER.y - 1, 1, +1, 1, 1)[0].id;
	sensorTruck = benchSpawnFixed(ME, "truck", SENSOR.x - 1, SENSOR.y - 1, 1, +1, 1, 1)[0].id;
	benchSpawnFixed(ME, "repair", HIDDEN.x, HIDDEN.y, 1, +1, 1, 1);
	tank = benchSpawnFixed(ENEMY, "cannon", TANK.x, TANK.y, 1, +1, 1, 1)[0].id;
	hackNetOn();

	queue("demolish", DEMOLISH_MS);
	queue("leave", LEAVE_MS);
	queue("checkUnjammed", UNJAMMED_MS);
	queue("rebuild", REBUILD_MS);
	debug("movebench: demolish_vision");
}
