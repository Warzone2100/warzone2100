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

// Hot metal flakes: a few of the local player's tanks near the camera, destroyed one at a time and put back,
// so their glowing flakes can be seen up close. The camera zoom comes from the config (mapZoom).
//
// Run with:  warzone2100 --skirmish=chips_hot.json   (or chips_hot_rockies.json, darker)

const OFFSETS = [[-2, -1], [2, -1], [-2, 2], [2, 2]];

var center = null;
var slots = [];
var next = 0;

function fill(slot)
{
	hackNetOff();
	slot.object = addDroid(0, slot.x, slot.y, "Chips target", "Body5REC", "tracked01", "", "", "Cannon2A-TMk1");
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
	queue("refill", 1500);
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

function findCenter()
{
	const half = 5;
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
	OFFSETS.forEach((o) => slots.push({ x: center.x + o[0], y: center.y + o[1], object: null }));
	refill();
	setTimer("destroyNext", 500);
}
