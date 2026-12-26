/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2024  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/

#include "pielighting.h"
#include <algorithm>

PIELIGHT& LightMap::operator()(int32_t x, int32_t y)
{
	// Clamp x and y values to actual ones
	// Give one tile worth of leeway before asserting, for units/transporters coming in from off-map.
	ASSERT(x >= -1, "mapTile: x value is too small (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	ASSERT(y >= -1, "mapTile: y value is too small (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	x = std::max(x, 0);
	y = std::max(y, 0);
	ASSERT(x < mapWidth + 1, "mapTile: x value is too big (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	ASSERT(y < mapHeight + 1, "mapTile: y value is too big (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	x = std::min(x, mapWidth - 1);
	y = std::min(y, mapHeight - 1);

	return data[x + (y * mapWidth)];
}

const PIELIGHT& LightMap::operator()(int32_t x, int32_t y) const
{
	// Clamp x and y values to actual ones
	// Give one tile worth of leeway before asserting, for units/transporters coming in from off-map.
	ASSERT(x >= -1, "mapTile: x value is too small (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	ASSERT(y >= -1, "mapTile: y value is too small (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	x = std::max(x, 0);
	y = std::max(y, 0);
	ASSERT(x < mapWidth + 1, "mapTile: x value is too big (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	ASSERT(y < mapHeight + 1, "mapTile: y value is too big (%d,%d) in %dx%d", x, y, mapWidth, mapHeight);
	x = std::min(x, mapWidth - 1);
	y = std::min(y, mapHeight - 1);

	return data[x + (y * mapWidth)];
}

void LightMap::reset(size_t width, size_t height)
{
	mapWidth = static_cast<int32_t>(width);
	mapHeight = static_cast<int32_t>(height);
	data = std::make_unique<PIELIGHT[]>(width * height);
}


LightingData& getCurrentLightingData()
{
	static LightingData scene;
	return scene;
}

LightMap& getCurrentLightmapData()
{
	static LightMap lightmap;
	return lightmap;
}

static ILightingManager* lightingManager = nullptr;

void setLightingManager(ILightingManager* manager)
{
	lightingManager = manager;
}

ILightingManager& getCurrentLightingManager()
{
	return *lightingManager;
}

