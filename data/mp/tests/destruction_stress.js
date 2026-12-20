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

// Destruction Effects stress test: a grid of 110 cells, each with a structure and a tank, all nearly destroyed.
// Every WAVE_PERIOD the whole grid is destroyed within WAVE_LENGTH, a third of it by artillery (whose splash takes
// neighbors too) and the rest directly, then put back. Compare Destruction Effects Classic and Remastered.
// The camera zoom comes from the config (mapZoom): at 5000 most of the grid is on screen.
//
// Run with:  warzone2100 --skirmish=destruction_stress.json

const STRUCTURES = [
	"A0LightFactory", "A0ResearchFacility", "A0PowerGenerator", "A0CyborgFactory", "PillBox1",
	"GuardTower1", "WallTower01", "A0HardcreteMk1Wall", "Emplacement-MortarPit01", "A0RepairCentre3",
];
const TANKS = [
	{ body: "Body5REC", propulsion: "tracked01", weapon: "Cannon2A-TMk1" },
	{ body: "Body1REC", propulsion: "wheeled01", weapon: "MG2Mk1" },
	{ body: "Body11ABT", propulsion: "HalfTrack", weapon: "Rocket-LtA-T" },
	{ body: "Body8MBT", propulsion: "hover01", weapon: "Cannon4AUTOMk1" },
	{ body: "Body4ABT", propulsion: "tracked01", weapon: "MG3Mk1" },
];
const COLUMNS = 11;
const ROWS = 10;
const CELL = 4;              // tiles: room for a 3x3 structure, with its tank at the corner
const WAVE_PERIOD = 24000;   // ms
const WAVE_START = 8000;     // ms into each period
const WAVE_LENGTH = 4000;    // ms
const STEP = 100;            // ms between volleys
const ARTILLERY = "Howitzer105Mk1";

var origin = null;
var cells = [];
var queue = [];
var waveStarted = -1;

function alive(object)
{
	return object !== null && getObject(object.type, object.player, object.id) !== null;
}

function fill()
{
	hackNetOff();
	cells.forEach((cell, i) => {
		if (!alive(cell.structure))
		{
			cell.structure = addStructure(STRUCTURES[i % STRUCTURES.length], 0, cell.x * 128 + 64, cell.y * 128 + 64);
			if (cell.structure)
			{
				setHealth(cell.structure, 2);
			}
		}
		if (!alive(cell.tank))
		{
			const t = TANKS[(i * 3) % TANKS.length];
			cell.tank = addDroid(0, cell.x + 2, cell.y + 2, "Stress target", t.body, t.propulsion, "", "", t.weapon);
			if (cell.tank)
			{
				setHealth(cell.tank, 2);
			}
		}
	});
	hackNetOn();
}

function startWave()
{
	// Everything, in a shuffled order that repeats from wave to wave
	queue = [];
	cells.forEach((cell) => {
		queue.push(cell.structure);
		queue.push(cell.tank);
	});
	let seed = 12345;
	for (let i = queue.length - 1; i > 0; --i)
	{
		seed = (seed * 1103515245 + 12345) % 2147483648;
		const j = seed % (i + 1);
		const swap = queue[i];
		queue[i] = queue[j];
		queue[j] = swap;
	}
	waveStarted = gameTime;
}

function volley()
{
	if (waveStarted < 0)
	{
		return;
	}
	const steps = WAVE_LENGTH / STEP;
	const elapsed = Math.floor((gameTime - waveStarted) / STEP) + 1;
	const total = cells.length * 2;
	const left = Math.max(0, total - Math.ceil(total * elapsed / steps));
	while (queue.length > left)
	{
		const object = queue.pop();
		if (!alive(object))
		{
			continue;
		}
		if (queue.length % 3 === 0)
		{
			fireWeaponAtLoc(ARTILLERY, Math.floor(object.x), Math.floor(object.y), 1, true);
		}
		else
		{
			removeObject(object, true);
		}
	}
	if (gameTime - waveStarted > WAVE_LENGTH + STEP)
	{
		// Whatever the shells missed
		cells.forEach((cell) => {
			[cell.structure, cell.tank].forEach((object) => {
				if (alive(object))
				{
					removeObject(object, true);
				}
			});
		});
		queue = [];
		waveStarted = -1;
	}
}

function cycle()
{
	const phase = gameTime % WAVE_PERIOD;
	if (phase < STEP * 5 && waveStarted < 0)
	{
		fill();
	}
	else if (phase >= WAVE_START && phase < WAVE_START + STEP * 5 && waveStarted < 0 && queue.length === 0)
	{
		startWave();
	}
}

function findOrigin()
{
	const width = COLUMNS * CELL;
	const height = ROWS * CELL;
	let best = null;
	for (let oy = 2; oy + height < mapHeight - 2; oy += 4)
	{
		for (let ox = 2; ox + width < mapWidth - 2; ox += 4)
		{
			let bad = 0;
			for (let y = oy; y < oy + height; ++y)
			{
				for (let x = ox; x < ox + width; ++x)
				{
					if (terrainType(x, y) === TER_CLIFFFACE || terrainType(x, y) === TER_WATER || getObject(x, y) !== null)
					{
						++bad;
					}
				}
			}
			if (best === null || bad < best.bad)
			{
				best = { x: ox, y: oy, bad: bad };
			}
		}
	}
	return best;
}

function eventStartLevel()
{
	setRevealStatus(true);
	STRUCTURES.forEach((name) => setStructureLimits(name, COLUMNS * ROWS, 0));
	origin = findOrigin();
	for (let row = 0; row < ROWS; ++row)
	{
		for (let column = 0; column < COLUMNS; ++column)
		{
			cells.push({ x: origin.x + 1 + column * CELL, y: origin.y + 1 + row * CELL, structure: null, tank: null });
		}
	}
	centreView(origin.x + Math.floor(COLUMNS * CELL / 2), origin.y + Math.floor(ROWS * CELL / 2));
	fill();
	setTimer("cycle", STEP);
	setTimer("volley", STEP);
}
