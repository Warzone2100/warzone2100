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

// Impact debris preview for destruction: a ring of the local player's tanks, walls, defenses and buildings,
// and trees, boulders and wrecks, near the camera. They are destroyed one at a time and put back,
// with artillery landing on the ground between them.
// The camera zoom comes from the config (mapZoom).
//
// Run with:  warzone2100 --skirmish=chips_destruction.json   (or _arizona / _urban)

const STRUCTURES = ["A0HardcreteMk1Wall", "WallTower01", "A0ResearchFacility", "PillBox1"];
const FEATURES = ["Tree1", "TreeSnow1", "Boulder1", "OilDrum", "BlueCar", "WreckedTankerV"];
const ARTILLERY = ["Mortar1Mk1", "Howitzer105Mk1"];

var center = null;
var slots = [];
var next = 0;
var shot = 0;

function slotPosition(index, count)
{
	const angle = index * 2 * Math.PI / count;
	return { x: Math.round(center.x + Math.cos(angle) * 5), y: Math.round(center.y + Math.sin(angle) * 4) };
}

function fill(slot)
{
	hackNetOff();
	const p = slot.position;
	if (slot.kind === "droid")
	{
		slot.object = addDroid(0, p.x, p.y, "Chips target", "Body5REC", "tracked01", "", "", "Cannon2A-TMk1");
	}
	else if (slot.kind === "structure")
	{
		slot.object = addStructure(slot.name, 0, p.x * 128 + 64, p.y * 128 + 64);
	}
	else
	{
		slot.object = addFeature(slot.name, p.x, p.y);
	}
	hackNetOn();
}

function destroyNext()
{
	const slot = slots[next % slots.length];
	next++;
	if (slot.object && getObject(slot.object.type, slot.object.player, slot.object.id))
	{
		removeObject(slot.object, true);
	}
	slot.object = null;
	queue("refill", 3000);
}

function refill()
{
	slots.forEach((slot) => {
		if (slot.object === null)
		{
			fill(slot);
		}
	});
}

function shellGround()
{
	const x = center.x + (shot % 3) - 1;
	const y = center.y + ((shot * 2) % 3) - 1;
	fireWeaponAtLoc(ARTILLERY[shot % ARTILLERY.length], x, y, 0, true);
	shot++;
}

function findCenter()
{
	const half = 8;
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
	centreView(center.x, center.y);
	const kinds = [];
	kinds.push({ kind: "droid" }, { kind: "droid" });
	STRUCTURES.forEach((name) => kinds.push({ kind: "structure", name: name }));
	FEATURES.forEach((name) => kinds.push({ kind: "feature", name: name }));
	kinds.forEach((k, i) => {
		slots.push({ kind: k.kind, name: k.name, position: slotPosition(i, kinds.length), object: null });
	});
	refill();
	setTimer("destroyNext", 1200);
	setTimer("shellGround", 900);
}
