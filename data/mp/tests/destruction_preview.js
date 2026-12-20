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

// Destruction Effects preview: a grid of the local player's tanks and structures, kept nearly destroyed,
// with enemy tanks to the east that destroy them along their shots, and artillery landing beside them.
// Each one is put back a few seconds after it is destroyed. Set Destruction Effects to Remastered to see the new effects.
// The camera zoom comes from the config (mapZoom).
//
// Run with:  warzone2100 --skirmish=destruction_preview.json

const TARGETS = [
	{ kind: "droid", body: "Body5REC", propulsion: "tracked01", weapon: "Cannon2A-TMk1" },
	{ kind: "droid", body: "Body1REC", propulsion: "wheeled01", weapon: "MG2Mk1" },
	{ kind: "droid", body: "Body11ABT", propulsion: "HalfTrack", weapon: "Rocket-LtA-T" },
	{ kind: "structure", name: "A0ResearchFacility" },
	{ kind: "structure", name: "PillBox1" },
	{ kind: "structure", name: "WallTower01" },
	{ kind: "droid", body: "Body8MBT", propulsion: "hover01", weapon: "Cannon4AUTOMk1" },
	{ kind: "structure", name: "A0CommandCentre" },
	{ kind: "structure", name: "A0HardcreteMk1Wall" },
];
const SHOOTERS = ["Cannon375mmMk1", "MG3Mk1", "Rocket-LtA-T", "Cannon375mmMk1"];
const ARTILLERY = "Howitzer105Mk1";

var center = null;
var slots = [];
var shooters = [];
var shot = 0;

function fill(slot)
{
	hackNetOff();
	const p = slot.position;
	const t = slot.target;
	if (t.kind === "droid")
	{
		slot.object = addDroid(0, p.x, p.y, "Preview target", t.body, t.propulsion, "", "", t.weapon);
	}
	else
	{
		slot.object = addStructure(t.name, 0, p.x * 128 + 64, p.y * 128 + 64);
	}
	hackNetOn();
	if (slot.object)
	{
		setHealth(slot.object, 2);
	}
}

function refill()
{
	slots.forEach((slot) => {
		if (slot.object === null || getObject(slot.object.type, slot.object.player, slot.object.id) === null)
		{
			if (slot.goneAt === 0)
			{
				slot.goneAt = gameTime;
			}
			else if (gameTime - slot.goneAt > 3000)
			{
				slot.goneAt = 0;
				fill(slot);
			}
		}
	});
	// The targets shoot back
	shooters.forEach((s) => {
		if (getObject(s.type, s.player, s.id) !== null)
		{
			setHealth(s, 100);
		}
	});
}

function shellBeside()
{
	// Beside it on one side or another, so the splash throws the debris different ways
	const SIDES = [{ x: -1, y: 1 }, { x: 1, y: 1 }, { x: 0, y: -1 }];
	const slot = slots[(shot * 5) % slots.length];
	const side = SIDES[shot % SIDES.length];
	shot++;
	fireWeaponAtLoc(ARTILLERY, slot.position.x + side.x, slot.position.y + side.y, 1, true);
}

function findCenter()
{
	const half = 9;
	let best = null;
	for (let cy = half + 1; cy < mapHeight - half - 1; cy += 2)
	{
		for (let cx = half + 1; cx < mapWidth - half - 1; cx += 2)
		{
			let bad = 0;
			for (let y = cy - half; y <= cy + half; ++y)
			{
				for (let x = cx - half; x <= cx + half; ++x)
				{
					if (terrainType(x, y) === TER_CLIFFFACE || terrainType(x, y) === TER_WATER || getObject(x, y) !== null)
					{
						++bad;
					}
				}
			}
			const fromCenter = Math.abs(cx - mapWidth / 2) + Math.abs(cy - mapHeight / 2);
			if (best === null || bad < best.bad || (bad === best.bad && fromCenter < best.fromCenter))
			{
				best = { x: cx, y: cy, bad: bad, fromCenter: fromCenter };
			}
		}
	}
	return { x: best.x, y: best.y };
}

function eventStartLevel()
{
	setRevealStatus(true);
	center = findCenter();
	centreView(center.x + 2, center.y);
	TARGETS.forEach((target, i) => {
		const position = { x: center.x - 3 + (i % 3) * 3, y: center.y - 3 + Math.floor(i / 3) * 3 };
		slots.push({ target: target, position: position, object: null, goneAt: 0 });
	});
	slots.forEach(fill);
	hackNetOff();
	SHOOTERS.forEach((weapon, i) => {
		const s = addDroid(1, center.x + 7, center.y - 3 + i * 2, "Preview shooter", "Body9REC", "tracked01", "", "", weapon);
		if (s)
		{
			shooters.push(s);
		}
	});
	hackNetOn();
	setTimer("refill", 500);
	setTimer("shellBeside", 2300);
}
