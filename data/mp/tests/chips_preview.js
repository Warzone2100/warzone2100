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

// Impact debris preview: two small tank groups trading cannon, rocket and machine-gun fire at close range,
// with mortar and howitzer shells landing on the open ground between them. Kept alive and topped up.
// The camera zoom comes from the config (mapZoom).
//
// Run with:  warzone2100 --skirmish=chips_preview.json   (or chips_preview_arizona.json)

const COLUMNS = 3;
const ROWS = 5;
const GAP = 3;
const WEAPONS = ["Cannon2A-TMk1", "Cannon375mmMk1", "Rocket-LtA-T", "MG3Mk1", "Cannon4AUTOMk1"];
const ARTILLERY = ["Mortar1Mk1", "Howitzer105Mk1", "Mortar2Mk1", "Howitzer150Mk1"];

var center = null;
var shot = 0;

function spawnGroups()
{
	hackNetOff();
	for (let player = 0; player < 2; ++player)
	{
		const have = enumDroid(player).length;
		for (let i = have; i < COLUMNS * ROWS; ++i)
		{
			const column = Math.floor(i / ROWS);
			const x = center.x + (player === 0 ? -(GAP + column) : (GAP + column));
			const y = center.y - Math.floor(ROWS / 2) + (i % ROWS);
			const weapon = WEAPONS[(i + column) % WEAPONS.length];
			addDroid(player, x, y, "Chips " + weapon, "Body5REC", "tracked01", "", "", weapon);
		}
	}
	hackNetOn();
}

function keepFighting()
{
	for (let player = 0; player < 2; ++player)
	{
		enumDroid(player).forEach((droid) => setHealth(droid, 100));
	}
	spawnGroups();
}

function shellGround()
{
	// The open strip between the two groups
	const x = center.x + (shot % 3) - 1;
	const y = center.y + ((shot * 2) % 5) - 2;
	fireWeaponAtLoc(ARTILLERY[shot % ARTILLERY.length], x, y, 0, true);
	shot++;
}

function findCenter()
{
	const halfWidth = GAP + COLUMNS + 1;
	const halfHeight = Math.floor(ROWS / 2) + 6;
	let best = null;
	for (let cy = halfHeight + 1; cy < mapHeight - halfHeight - 1; cy += 2)
	{
		for (let cx = halfWidth + 1; cx < mapWidth - halfWidth - 1; cx += 2)
		{
			let bad = 0;
			for (let y = cy - halfHeight; y <= cy + halfHeight; ++y)
			{
				for (let x = cx - halfWidth; x <= cx + halfWidth; ++x)
				{
					if (terrainType(x, y) === TER_CLIFFFACE || terrainType(x, y) === TER_WATER)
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
	center = findCenter();
	centreView(center.x, center.y);
	spawnGroups();
	setTimer("keepFighting", 250);
	setTimer("shellGround", 450);
}
