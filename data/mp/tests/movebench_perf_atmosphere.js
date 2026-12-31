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

// A rocket battle in the snow with VTOLs, for measuring and viewing smoke, weather and air effects.
//
// Replaces losses, so that render timings stay comparable for as long as it runs.
//
//   --movementbenchwatch=perf_atmosphere [--passtimings=<file>]
//
// --movementarrangement sets the weather: 0 snow, 1 rain, 2 clear. 3 to 5 are the same with a closer camera.

const WEST = 0;
const EAST = 1;

const KINDS = ["mra", "lancer", "homing", "mortar", "mra", "medium"];
const N_SIDE = 36;
const N_VTOL = 6;
const COLS = 4;
const APART = 8;            // tiles between the front lines
const REPLACE_MS = 2000;

const ATMOSPHERE_ROSTER = {
	mra:    { name: "Bench MRA Halftrack", body: "Body5REC", prop: "HalfTrack", weap: "Rocket-MRL" },
	lancer: { name: "Bench Lancer Hover",  body: "Body5REC", prop: "hover01",   weap: "Rocket-LtA-T" },
};
for (var kind in ATMOSPHERE_ROSTER)
{
	ROSTER[kind] = ATMOSPHERE_ROSTER[kind];
}

// Flat, open and mostly covered in snow
const centerX = 77;
const centerY = 165;

// The nearest tile to (x, y) that isn't blocked for ground units
function openTileNear(x, y)
{
	for (var r = 0; r < 12; r++)
	{
		for (var dy = -r; dy <= r; dy++)
		{
			for (var dx = -r; dx <= r; dx++)
			{
				if (Math.max(Math.abs(dx), Math.abs(dy)) === r && !benchTileBlocked("tracked01", x + dx, y + dy))
				{
					return { x: x + dx, y: y + dy };
				}
			}
		}
	}
	return { x: x, y: y };
}

function addUnit(player, slot)
{
	var k = ROSTER[KINDS[slot % KINDS.length]];
	var side = (player === WEST) ? -1 : 1;
	var tile = openTileNear(centerX + side * (Math.floor(APART / 2) + (slot % COLS)), centerY - Math.floor(N_SIDE / COLS / 2) + Math.floor(slot / COLS));
	var droid = addDroid(player, tile.x, tile.y, k.name, k.body, k.prop, "", "", k.weap);
	if (droid)
	{
		orderDroidLoc(droid, DORDER_SCOUT, centerX - side, tile.y);
	}
}

function addVtol(player, slot)
{
	var k = ROSTER.vtol;
	var side = (player === WEST) ? -1 : 1;
	var droid = addDroid(player, centerX + side * (APART / 2 + 4), centerY - 4 + slot * 2, k.name, k.body, k.prop, "", "", k.weap);
	if (droid)
	{
		orderDroidLoc(droid, DORDER_PATROL, centerX - side * (APART / 2 + 2), centerY + 4 - slot * 2);
	}
}

function replaceLosses()
{
	hackNetOff();
	for (var player = WEST; player <= EAST; player++)
	{
		var droids = enumDroid(player);
		var vtols = droids.filter(isVTOL).length;
		var ground = droids.length - vtols;
		for (var i = ground; i < N_SIDE; i++)
		{
			addUnit(player, i + Math.floor(gameTime / REPLACE_MS));
		}
		for (var j = vtols; j < N_VTOL; j++)
		{
			addVtol(player, j);
		}
	}
	hackNetOn();
}

function eventStartLevel()
{
	for (var player = WEST; player <= EAST; player++)
	{
		for (var i = 0; i < KINDS.length; i++)
		{
			benchEnable(player, KINDS[i]);
		}
		benchEnable(player, "vtol");
	}
	setWeather([WEATHER_SNOW, WEATHER_RAIN, WEATHER_CLEAR][benchArrangement() % 3]);
	replaceLosses();
	setTimer("replaceLosses", REPLACE_MS);
	if (benchArrangement() >= 3)
	{
		centreView(centerX - 2, centerY + 1);
		cameraZoom(900, 20000);
	}
	else
	{
		centreView(centerX, centerY + 3);
		cameraZoom(1900, 20000);
	}
	debug("movebench: perf_atmosphere, " + (N_SIDE * 2) + " units and " + (N_VTOL * 2) + " VTOLs around " + centerX + ", " + centerY);
}
