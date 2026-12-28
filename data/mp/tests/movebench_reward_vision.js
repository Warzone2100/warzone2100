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

// A research facility that loses to electronic warfare, and a factory given away while it gets a module.
//
// The facility only gives a topic to the attacker, and stays with its owner.
// It's the only object that can see the attackers for a laser, which shoots further than it can see.
// Prints "rewardvision: <case>: ok" or "BUG":
// - rewarded: the attacker has the topic, and the facility has the same owner
// - seen: the laser hit an attacker
// The factory is for the tile coverage check (--gamestate-check-coverage).
//
// Not a benchmark.

const ME = 0;
const ENEMY = 1;

const LAB = { x: 17, y: 10, struct: "A0ResearchFacility" };
const LASER = { x: 7, y: 10, struct: "Emplacement-HeavyLaser" };
const GIVEN = { x: 45, y: 10, struct: "A0LightFactory", module: "A0FacMod1" };
const ATTACKERS = { x: 19, y: 14, count: 4 };
const TOPIC = "R-Wpn-MG1Mk1";

const RESEARCH_MS = 1000;
const MODULE_MS = 2000;
const GIVE_MS = 5000;
const ATTACK_MS = 7000;  // after the facility finished the topic
const LASER_MS = 16000;  // after the reward
const SEEN_MS = 30000;  // after the matrix's save and rewind

var lab = null;
var factory = null;
var truck = null;
var attackers = [];

function report(name, ok, detail)
{
	debug("rewardvision: " + name + ": " + (ok ? "ok" : "BUG") + " (" + detail + ")");
}

function startResearch()
{
	pursueResearch(getObject(STRUCTURE, ME, lab), TOPIC);
}

function buildModule()
{
	orderDroidBuild(getObject(DROID, ENEMY, truck), DORDER_BUILD, GIVEN.module, GIVEN.x, GIVEN.y);
}

// The truck leaves, so that it doesn't finish the module
function giveFactory()
{
	orderDroidLoc(getObject(DROID, ENEMY, truck), DORDER_MOVE, 56, 5);
	donateObject(getObject(STRUCTURE, ENEMY, factory), ME);
}

function attackLab()
{
	for (var i = 0; i < ATTACKERS.count; ++i)
	{
		var d = addDroid(ENEMY, ATTACKERS.x + i, ATTACKERS.y, "Bench Spy", "Body5REC", "tracked01", "", "", "SpyTurret01");
		orderDroidObj(d, DORDER_ATTACK, getObject(STRUCTURE, ME, lab));
		attackers.push(d.id);
	}
}

function placeLaser()
{
	var hasTopic = getResearch(TOPIC, ENEMY).done;
	var hasLab = getObject(STRUCTURE, ME, lab) !== null;
	report("rewarded", hasTopic && hasLab,
	       "the attacker " + (hasTopic ? "has" : "doesn't have") + " the topic, the facility " + (hasLab ? "stayed" : "is gone"));
	addStructure(LASER.struct, ME, LASER.x * 128, LASER.y * 128);
}

function checkSeen()
{
	var hit = attackers.filter(function (id) {
		var d = getObject(DROID, ENEMY, id);
		return d === null || d.health < 100;
	}).length;
	report("seen", hit > 0, "the laser hit " + hit + " of " + attackers.length + " attackers");
}

function eventStartLevel()
{
	hackNetOff();
	benchEnable(ENEMY, "truck");
	["Body5REC", "tracked01", "SpyTurret01"].forEach(function (c) { makeComponentAvailable(c, ENEMY); });
	enableStructure(LAB.struct, ME);
	enableStructure(LASER.struct, ME);
	enableStructure(GIVEN.struct, ENEMY);
	enableStructure(GIVEN.module, ENEMY);
	enableResearch(TOPIC, ME);
	setPower(1000, ME);
	setPower(1000, ENEMY);
	lab = addStructure(LAB.struct, ME, LAB.x * 128, LAB.y * 128).id;
	factory = addStructure(GIVEN.struct, ENEMY, GIVEN.x * 128, GIVEN.y * 128).id;
	truck = benchSpawnFixed(ENEMY, "truck", GIVEN.x - 2, GIVEN.y - 2, 1, +1, 1, 1)[0].id;
	hackNetOn();

	queue("startResearch", RESEARCH_MS);
	queue("buildModule", MODULE_MS);
	queue("giveFactory", GIVE_MS);
	queue("attackLab", ATTACK_MS);
	queue("placeLaser", LASER_MS);
	queue("checkSeen", SEEN_MS);
	debug("movebench: reward_vision");
}
