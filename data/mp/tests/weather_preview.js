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

// Weather preview: rain, or snow on maps with snow on the ground, over a few of the local player's tanks.
// It falls for 15 seconds, then clears for 15, so starting and stopping can be seen.
// The camera zoom comes from the config (mapZoom).
//
// Run with:  warzone2100 --skirmish=weather_preview.json   (rain) or weather_preview_snow.json

const TERRAIN_SLUSH = 11; // TYPE_OF_TERRAIN value the script API has no name for

var falling = WEATHER_CLEAR;
var clear = true;

function findCenter()
{
	const half = 6;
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

function snowyMap()
{
	let slush = 0;
	for (let y = 0; y < mapHeight; ++y)
	{
		for (let x = 0; x < mapWidth; ++x)
		{
			if (terrainType(x, y) === TERRAIN_SLUSH)
			{
				++slush;
			}
		}
	}
	return slush > mapWidth * mapHeight / 50;
}

function eventStartLevel()
{
	setRevealStatus(true);
	const center = findCenter();
	centreView(center.x, center.y);
	hackNetOff();
	for (let i = 0; i < 4; ++i)
	{
		const x = center.x - 2 + (i % 2) * 4;
		const y = center.y - 1 + Math.floor(i / 2) * 3;
		addDroid(0, x, y, "Weather watcher", "Body5REC", "tracked01", "", "", "Cannon2A-TMk1");
	}
	hackNetOn();
	falling = snowyMap() ? WEATHER_SNOW : WEATHER_RAIN;
	toggle();
	setTimer("toggle", 15000);
}

function toggle()
{
	clear = !clear;
	setWeather(clear ? WEATHER_CLEAR : falling);
}
