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

// Effects benchmark: a fixed, repeating scene for measuring the effects' cost.
// On maps with water: two groups of 20 cannon tanks dueling across a lake shore.
// Elsewhere: a barrage of 200 mortar shells every 6 seconds onto 40 tanks in the open.
// The tanks are kept alive and put back. The camera zoom comes from the config (mapZoom).
//
// Run with:  warzone2100 --skirmish=effects_bench.json   (barrage) or effects_bench_lake.json

const TANKS = 20;
const BARRAGE = 200;

var center = null;
var lake = false;
var volley = 0;

function count(cx, cy, radius, type)
{
	let n = 0;
	for (let y = Math.max(0, cy - radius); y <= Math.min(mapHeight - 1, cy + radius); ++y)
	{
		for (let x = Math.max(0, cx - radius); x <= Math.min(mapWidth - 1, cx + radius); ++x)
		{
			if (terrainType(x, y) === type)
			{
				++n;
			}
		}
	}
	return n;
}

function findCenter()
{
	// A shore, if the map has one: about a third of the area around it water, and no cliffs
	let best = null;
	for (let y = 10; y < mapHeight - 10; ++y)
	{
		for (let x = 10; x < mapWidth - 10; ++x)
		{
			const water = count(x, y, 4, TER_WATER);
			const score = -Math.abs(water - 27) - 4 * count(x, y, 4, TER_CLIFFFACE);
			if (water > 9 && (best === null || score > best.score))
			{
				best = { x: x, y: y, score: score };
			}
		}
	}
	if (best !== null)
	{
		lake = true;
		return best;
	}
	for (let y = 10; y < mapHeight - 10; y += 2)
	{
		for (let x = 10; x < mapWidth - 10; x += 2)
		{
			const score = -count(x, y, 6, TER_CLIFFFACE) - count(x, y, 6, TER_WATER)
				- (Math.abs(x - mapWidth / 2) + Math.abs(y - mapHeight / 2)) / 100;
			if (best === null || score > best.score)
			{
				best = { x: x, y: y, score: score };
			}
		}
	}
	return best;
}

function landNear(x, y)
{
	for (let r = 0; r < 6; ++r)
	{
		for (let d = -r; d <= r; ++d)
		{
			for (const [tx, ty] of [[x + d, y + r], [x + d, y - r], [x + r, y + d], [x - r, y + d]])
			{
				if (tx > 0 && ty > 0 && tx < mapWidth - 1 && ty < mapHeight - 1
					&& terrainType(tx, ty) !== TER_WATER && terrainType(tx, ty) !== TER_CLIFFFACE)
				{
					return { x: tx, y: ty };
				}
			}
		}
	}
	return { x: x, y: y };
}

function topUp()
{
	hackNetOff();
	for (let player = 0; player < 2; ++player)
	{
		enumDroid(player).forEach((droid) => setHealth(droid, 100));
		for (let i = enumDroid(player).length; i < TANKS; ++i)
		{
			// In the duel the players face each other across the center, in the barrage they share the target area
			const side = lake ? (player === 0 ? -1 : 1) : (i % 2 === 0 ? -1 : 1);
			const p = landNear(center.x + side * (3 + (i % 4)), center.y - 5 + Math.floor(i / 4) * 2 + (lake ? 0 : player));
			addDroid(player, p.x, p.y, "Bench tank", "Body5REC", "tracked01", "", "", "Cannon2A-TMk1");
		}
	}
	hackNetOn();
}

function barrage()
{
	for (let i = 0; i < BARRAGE; ++i)
	{
		const a = (volley * 7919 + i * 104729) % 1000 / 1000 * 2 * Math.PI;
		const r = ((volley * 31 + i * 17) % 100) / 100 * 7;
		fireWeaponAtLoc("Mortar1Mk1", Math.round(center.x + Math.cos(a) * r), Math.round(center.y + Math.sin(a) * r), 0, true);
	}
	volley++;
}

function eventStartLevel()
{
	setRevealStatus(true);
	center = findCenter();
	centreView(center.x, center.y);
	topUp();
	setTimer("topUp", 500);
	if (!lake)
	{
		barrage();
		setTimer("barrage", 6000);
	}
}
