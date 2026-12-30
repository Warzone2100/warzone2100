// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/**
 * @file map.c
 *
 * Utility functions for the map data structure.
 *
 */
#include <time.h>
#include <algorithm>

#include "lib/framework/frame.h"
#include "lib/framework/endian_hack.h"
#include "lib/framework/file.h"
#include "lib/framework/math_ext.h"
#include "lib/framework/physfs_ext.h"
#include "lib/ivis_opengl/tex.h"
#include "lib/netplay/sync_debug.h"
#include <wzmaplib/map.h>

#include "map.h"
#include "corridor_map.h"
#include "terrain.h"
#include "hci.h"
#include "projectile.h"
#include "display3d.h"
#include "game.h"
#include "game_world.h"
#include "texture.h"
#include "advvis.h"
#include "random.h"
#include "research.h"
#include "mission.h"
#include "gateway.h"
#include "wrappers.h"
#include "mapgrid.h"
#include "qtscript.h"
#include "astar.h"
#include "fpath.h"
#include "pathfinding_backend.h"
#include "levels.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/load_result.h"
#include "lib/ivis_opengl/pielighting.h"

#define GAME_TICKS_FOR_DANGER (GAME_TICKS_PER_SEC * 2)

static WZ_THREAD *dangerThread = nullptr;
static WZ_SEMAPHORE *dangerSemaphore = nullptr;
static WZ_SEMAPHORE *dangerDoneSemaphore = nullptr;
struct floodtile
{
	uint8_t x;
	uint8_t y;
};
static struct floodtile *floodbucket = nullptr;
static int bucketcounter;
static UDWORD lastDangerUpdate = 0;
static int lastDangerPlayer = -1;
// Set by the GameState restore pass (mapRestoreDangerMaps) to tell the next mapInit() that the
// danger-map content + schedule were already restored from a snapshot, so it must NOT recompute them
// fresh (which would overwrite the staggered round-robin state with an all-fresh tick-T recompute and
// reset the schedule). Consumed (and cleared) by mapInit(). (See gamestate_serialize.cpp.)
static bool dangerRestoredFromSnapshot = false;

// GameState (de)serialization accessors for the danger-map recompute schedule. mapUpdate() runs the
// SKIRMISH AI threat-map round-robin gated on these file-statics; restoring them lets a loaded game
// recompute the same player's danger map at the same tick as the original (else the schedule is
// phase-shifted - a "Do danger maps." sync divergence on the first post-load tick).
UDWORD getLastDangerUpdate() { return lastDangerUpdate; }
void setLastDangerUpdate(UDWORD value) { lastDangerUpdate = value; }
int getLastDangerPlayer() { return lastDangerPlayer; }
void setLastDangerPlayer(int value) { lastDangerPlayer = value; }

// Cleanly stop and tear down the danger worker thread (if running). Wakes it from its wait, lets it
// observe lastDangerPlayer == -1 to exit its loop, joins it, and destroys the semaphores. Shared by
// mapShutdown() and the GameState restore path.
static void stopDangerThread()
{
	if (dangerThread)
	{
		wzSemaphoreWait(dangerDoneSemaphore);
		lastDangerPlayer = -1;
		wzSemaphorePost(dangerSemaphore);
		wzThreadJoin(dangerThread);
		wzSemaphoreDestroy(dangerSemaphore);
		wzSemaphoreDestroy(dangerDoneSemaphore);
		dangerThread = nullptr;
		dangerSemaphore = nullptr;
		dangerDoneSemaphore = nullptr;
	}
}

// GameState reconstruct: stop the danger thread before the world is torn down and the aux/block maps
// are reallocated (readMapTerrain). Only the in-process round-trip / in-place resume has a live thread
// here; the disk cold-load runs before mapInit ever started one, so this is then a no-op. Eliminates a
// realloc-vs-flood race on auxMap[MAX_PLAYERS+AUX_DANGERMAP] / blockMap[AUX_DANGERMAP]. NB this sets
// lastDangerPlayer = -1; the snapshot's value is reapplied afterwards by the determinism-core restore.
void mapStopDangerThreadForReconstruct()
{
	stopDangerThread();
}

// GameState reconstruct: note that the danger-map content was restored from the snapshot, so the next
// mapInit() must preserve it (and the restored schedule) rather than recompute fresh. See mapInit().
void mapNoteDangerRestoredFromSnapshot()
{
	dangerRestoredFromSnapshot = true;
}

// GameState serialize: temporarily park the danger worker so the in-flight working buffer
// (auxMap[MAX_PLAYERS+AUX_DANGERMAP], which dangerThreadFunc writes) can be read without a data race.
// Borrows the worker's "done" token: after this returns the worker has finished its current flood and is
// blocked on dangerSemaphore, so it will not touch the buffer until mapDangerSerializeEnd() / the next
// mapUpdate. Returns true if it parked a live worker (pair with End); false if none was running (no-op).
bool mapDangerSerializeBegin()
{
	if (!dangerThread)
	{
		return false;
	}
	wzSemaphoreWait(dangerDoneSemaphore);
	return true;
}

// GameState serialize: give the worker's "done" token back, restoring the mapUpdate semaphore accounting
// (the worker stays blocked on dangerSemaphore; it was never woken). Pairs with mapDangerSerializeBegin().
void mapDangerSerializeEnd(bool parked)
{
	if (parked)
	{
		wzSemaphorePost(dangerDoneSemaphore);
	}
}

//For saves to determine if loading the terrain type override should occur
bool builtInMap;
bool useTerrainOverrides;

/* Structure definitions for loading and saving map data */
struct MAP_SAVEHEADER  // : public GAME_SAVEHEADER
{
	char		aFileType[4];
	UDWORD		version;
	UDWORD		width;
	UDWORD		height;
};

struct MAP_SAVETILE
{
	UWORD		texture;
	UBYTE		height;
};

struct GATEWAY_SAVEHEADER
{
	UDWORD		version;
	UDWORD		numGateways;
};

struct GATEWAY_SAVE
{
	UBYTE	x0, y0, x1, y1;
};

/* Sanity check definitions for the save struct file sizes */
#define SAVE_HEADER_SIZE	16
#define SAVE_TILE_SIZE		3

// Maximum expected return value from get height
#define	MAX_HEIGHT			(256 * ELEVATION_SCALE)

#define WATER_MIN_DEPTH 500
#define WATER_MAX_DEPTH (WATER_MIN_DEPTH + 400)

static bool SetGroundForTile(const char *filename, const char *nametype);
static int getTextureType(const char *textureType);
static int getGroundTypeIndex(const char *textureType);
static bool hasDecals(WorldMapState& mapState, int i, int j);
static bool SetDecals(const char *filename, const char *decal_type);
static bool init_tileNames(MAP_TILESET type);

/// The different ground types
static std::vector<GROUND_TYPE> groundTypes;
MAP_TILESET currentMapTileset = MAP_TILESET::ARIZONA;
static int numTile_names;
static std::unique_ptr<char[]> Tile_names = nullptr;

static std::unique_ptr<int[]> map; // 3D array pointer that holds the texturetype
static int numTile_types = 0;

static std::unique_ptr<bool[]> mapDecals;           // array that tells us what tile is a decal
#define MAX_TERRAIN_TILES 0x0200  // max that we support (for now), see TILE_NUMMASK

/* Look up table that returns the terrain type of a given tile texture */
UBYTE terrainTypes[MAX_TILE_TEXTURES];

#if 0
void syncLogDumpAuxMaps(const WorldMapState& mapState)
{
	for (int auxIdx = 0; auxIdx < MAX_PLAYERS + AUX_MAX; auxIdx++)
	{
		syncDebug("psAuxMap[%d]:", auxIdx);
		for (int y = 0; y < mapState.height; ++y)
		{
			std::string rowDetails;
			for (int x = 0; x < mapState.width; ++x)
			{
				auto val = auxTile(mapState, x, y, auxIdx);
				rowDetails += std::to_string(val) + ",";
			}
			syncDebug("psAuxMap[%d] row[%d]: %s", auxIdx, y, rowDetails.c_str());
		}
	}

	for (int idx = 0; idx < AUX_MAX; idx++)
	{
		syncDebug("psBlockMap[%d]:", idx);
		for (int y = 0; y < mapState.height; ++y)
		{
			std::string rowDetails;
			for (int x = 0; x < mapState.width; ++x)
			{
				auto val = blockTile(mapState, x, y, idx);
				rowDetails += std::to_string(val) + ",";
			}
			syncDebug("psBlockMap[%d] row[%d]: %s", idx, y, rowDetails.c_str());
		}
	}
}
#endif

const GROUND_TYPE& getGroundType(size_t idx)
{
	return groundTypes[idx];
}

size_t getNumGroundTypes()
{
	return groundTypes.size();
}

// The start of the next line in a tileset file, or its end if there is none
static char *tilesetNextLine(char *pFileData)
{
	char *pNext = strchr(pFileData, '\n');
	return pNext != nullptr ? pNext + 1 : pFileData + strlen(pFileData);
}

static bool init_tileNames(MAP_TILESET type)
{
	char	*pFileData = nullptr;
	char	name[MAX_STR_LENGTH] = {'\0'};
	int		numlines = 0, i = 0, cnt = 0;
	uint32_t	fileSize = 0;

	pFileData = fileLoadBuffer;

	switch (type)
	{
	case MAP_TILESET::ARIZONA:
		{
			if (!loadFileToBuffer("tileset/arizona_enum.txt", pFileData, FILE_LOAD_BUFFER_SIZE, &fileSize))
			{
				debug(LOG_ERROR, "tileset/arizona_enum.txt not found");
				return false;
			}

			sscanf(pFileData, "%255[^,'\r\n],%d%n", name, &numlines, &cnt);
			pFileData += cnt;

			if (strcmp("arizona_enum", name))
			{
				debug(LOG_ERROR, "%s found, but was expecting arizona_enum", name);
				return false;
			}
			break;
		}
	case MAP_TILESET::URBAN:
		{
			if (!loadFileToBuffer("tileset/urban_enum.txt", pFileData, FILE_LOAD_BUFFER_SIZE, &fileSize))
			{
				debug(LOG_ERROR, "tileset/urban_enum.txt not found");
				return false;
			}

			sscanf(pFileData, "%255[^,'\r\n],%d%n", name, &numlines, &cnt);
			pFileData += cnt;

			if (strcmp("urban_enum", name))
			{
				debug(LOG_ERROR, "%s found, but was expecting urban_enum", name);
				return false;
			}
			break;
		}
	case MAP_TILESET::ROCKIES:
		{
			if (!loadFileToBuffer("tileset/rockie_enum.txt", pFileData, FILE_LOAD_BUFFER_SIZE, &fileSize))
			{
				debug(LOG_ERROR, "tileset/rockie_enum.txt not found");
				return false;
			}

			sscanf(pFileData, "%255[^,'\r\n],%d%n", name, &numlines, &cnt);
			pFileData += cnt;

			if (strcmp("rockie_enum", name))
			{
				debug(LOG_ERROR, "%s found, but was expecting rockie_enum", name);
				return false;
			}
			break;
		}
	}

	debug(LOG_TERRAIN, "name: %s, with %d entries", name, numlines);
	if (numlines <= 0 || numlines > MAX_TERRAIN_TILES)
	{
		debug(LOG_ERROR, "%s has an invalid number of entries (%d)", name, numlines);
		return false;
	}

	numTile_names = numlines;
	//increment the pointer to the start of the next record
	pFileData = tilesetNextLine(pFileData);
	Tile_names = std::make_unique<char[]>(numlines * MAX_STR_LENGTH);

	for (i = 0; i < numlines; i++)
	{
		cnt = 0;
		sscanf(pFileData, "%255[^,'\r\n]%n", &Tile_names[i * MAX_STR_LENGTH], &cnt);
		pFileData += cnt;
		//increment the pointer to the start of the next record
		pFileData = tilesetNextLine(pFileData);
	}
	return true;
}

const char *tilesetDirectory(MAP_TILESET tileset)
{
	switch (tileset)
	{
	case MAP_TILESET::URBAN: return "texpages/tertilesc2hw";
	case MAP_TILESET::ROCKIES: return "texpages/tertilesc3hw";
	case MAP_TILESET::ARIZONA: break;
	}
	return "texpages/tertilesc1hw";
}

MAP_TILESET mapTilesetDirToTileset(const char *dir)
{
	// For Arizona
	if (strcmp(dir, "texpages/tertilesc1hw") == 0)
	{
		return MAP_TILESET::ARIZONA;
	}
	// for Urban
	else if (strcmp(dir, "texpages/tertilesc2hw") == 0)
	{
		return MAP_TILESET::URBAN;
	}
	// for Rockie
	else if (strcmp(dir, "texpages/tertilesc3hw") == 0)
	{
		return MAP_TILESET::ROCKIES;
	}
	else
	{
		debug(LOG_ERROR, "unsupported tileset: %s", dir);
		debug(LOG_POPUP, "This is a UNSUPPORTED map with a custom tileset.\nDefaulting to tertilesc1hw -- map may look strange!");
	}
	return MAP_TILESET::ARIZONA; // fallback
}

static std::string appendToFileName(const std::string &origFilename, const char *appendStr)
{
	std::string newFilename = origFilename;
	std::string fileExtension = "";
	// right-most "." index
	size_t extensionSeparatorPos = origFilename.rfind('.');
	if (extensionSeparatorPos != std::string::npos)
	{
		// separate the file extension
		fileExtension = origFilename.substr(extensionSeparatorPos);
		newFilename = origFilename.substr(0, extensionSeparatorPos);
	}
	newFilename += appendStr;
	newFilename += fileExtension;
	return newFilename;
}

static std::string getTextureVariant(const std::string &origTextureFilename, const char *variantStr)
{
	std::string variantFileName = appendToFileName(origTextureFilename, variantStr);
	std::string variantPath = std::string("texpages/") + variantFileName;
	auto variantImageLoadPath = gfx_api::imageLoadFilenameFromInputFilename(WzString::fromUtf8(variantPath));
	if (PHYSFS_exists(variantImageLoadPath))
	{
		return variantFileName;
	}
	return "";
}

static bool mapLoadTertiles(bool preview, MAP_TILESET tileSet, const char* tertilesFile)
{
	char	*pFileData = fileLoadBuffer;
	char	tilename[MAX_STR_LENGTH] = {'\0'};
	char	textureName[MAX_STR_LENGTH] = {'\0'};
	char	textureType[MAX_STR_LENGTH] = {'\0'};
	double	textureSize = 0.f;
	int		numlines = 0;
	int		cnt = 0, i = 0;
	uint32_t	fileSize = 0;
	// load the override terrain types
	if (!preview && useTerrainOverrides && !loadTerrainTypeMapOverride(tileSet))
	{
		debug(LOG_POPUP, "Failed to load terrain type override");
	}
	if (!init_tileNames(tileSet))
	{
		return false;
	}
	if (!loadFileToBuffer(tertilesFile, pFileData, FILE_LOAD_BUFFER_SIZE, &fileSize))
	{
		debug(LOG_ERROR, "%s not found", tertilesFile);
		return false;
	}

	sscanf(pFileData, "%255[^,'\r\n],%d%n", tilename, &numlines, &cnt);
	pFileData += cnt;

	if (!strstr(tertilesFile, tilename))
	{
		debug(LOG_ERROR, "%s found, but was expecting %s", tilename, tertilesFile);
		return false;
	}

	debug(LOG_TERRAIN, "tilename: %s, with %d entries", tilename, numlines);
	if (numlines <= 0 || numlines > MAX_GROUND_TYPES)
	{
		debug(LOG_ERROR, "%s has an invalid number of ground types (%d)", tertilesFile, numlines);
		return false;
	}
	//increment the pointer to the start of the next record
	pFileData = tilesetNextLine(pFileData);
	groundTypes.resize(numlines);

	for (i = 0; i < numlines; i++)
	{
		cnt = 0;
		sscanf(pFileData, "%255[^,'\r\n],%255[^,'\r\n],%lf%n", textureType, textureName, &textureSize, &cnt);
		pFileData += cnt;
		//increment the pointer to the start of the next record
		pFileData = tilesetNextLine(pFileData);

		int textureTypeIdx = getTextureType(textureType);
		if (textureTypeIdx < 0 || textureTypeIdx >= numlines)
		{
			debug(LOG_ERROR, "%s: ground type %s is not one of the first %d types", tertilesFile, textureType, numlines);
			return false;
		}
		groundTypes[textureTypeIdx].textureName = textureName;
		groundTypes[textureTypeIdx].textureSize = static_cast<float>(textureSize);
		groundTypes[textureTypeIdx].normalMapTextureName = getTextureVariant(textureName, "_nm");
		groundTypes[textureTypeIdx].specularMapTextureName = getTextureVariant(textureName, "_sm");
		groundTypes[textureTypeIdx].heightMapTextureName = getTextureVariant(textureName, "_hm");
		groundTypes[textureTypeIdx].highQualityTextures = !groundTypes[textureTypeIdx].normalMapTextureName.empty() || !groundTypes[textureTypeIdx].specularMapTextureName.empty() || !groundTypes[textureTypeIdx].heightMapTextureName.empty();
	}
	return true;
}

static bool SetDecals(MAP_TILESET tileset)
{
	if (tileset == MAP_TILESET::ARIZONA)
	{
fallback:
		return SetDecals("tileset/arizonadecals.txt", "arizona_decals");
	}
	// for Urban
	else if (tileset == MAP_TILESET::URBAN)
	{
		return SetDecals("tileset/urbandecals.txt", "urban_decals");
	}
	// for Rockie
	else if (tileset == MAP_TILESET::ROCKIES)
	{
		return SetDecals("tileset/rockiedecals.txt", "rockie_decals");
	}
	// When a map uses something other than the above, we fallback to Arizona
	else
	{
		debug(LOG_ERROR, "unsupported tileset: %s", tilesetDirectory(currentMapTileset));
		// HACK: / FIXME: For now, we just pretend this is a tertilesc1hw map.
		goto fallback;
	}
}

// This is the main loading routine to get all the map's parameters set.
// Once it figures out what tileset we need, we then parse the files for that tileset.
// Currently, we only support 3 tilesets.  Arizona, Urban, and Rockie
static bool mapLoadGroundTypes(bool preview)
{
	debug(LOG_TERRAIN, "tileset: %s", tilesetDirectory(currentMapTileset));
	// For Arizona
	if (currentMapTileset == MAP_TILESET::ARIZONA)
	{
fallback:
		if (!mapLoadTertiles(preview, MAP_TILESET::ARIZONA, "tileset/tertilesc1hwGtype.txt")
			|| !SetGroundForTile("tileset/arizonaground.txt", "arizona_ground"))
		{
			return false;
		}
	}
	// for Urban
	else if (currentMapTileset == MAP_TILESET::URBAN)
	{
		if (!mapLoadTertiles(preview, MAP_TILESET::URBAN, "tileset/tertilesc2hwGtype.txt")
			|| !SetGroundForTile("tileset/urbanground.txt", "urban_ground"))
		{
			return false;
		}
	}
	// for Rockie
	else if (currentMapTileset == MAP_TILESET::ROCKIES)
	{
		if (!mapLoadTertiles(preview, MAP_TILESET::ROCKIES, "tileset/tertilesc3hwGtype.txt")
			|| !SetGroundForTile("tileset/rockieground.txt", "rockie_ground"))
		{
			return false;
		}
	}
	// When a map uses something other than the above, we fallback to Arizona
	else
	{
		debug(LOG_ERROR, "unsupported tileset: %s", tilesetDirectory(currentMapTileset));
		debug(LOG_POPUP, "This is a UNSUPPORTED map with a custom tileset.\nDefaulting to tertilesc1hw -- map may look strange!");
		// HACK: / FIXME: For now, we just pretend this is a tertilesc1hw map.
		goto fallback;
	}

	return SetDecals(currentMapTileset);
}

// Parse the file to set up the ground type
static bool SetGroundForTile(const char *filename, const char *nametype)
{
	char	*pFileData = nullptr;
	char	tilename[MAX_STR_LENGTH] = {'\0'};
	char	val1[MAX_STR_LENGTH] = {'\0'}, val2[MAX_STR_LENGTH] = {'\0'}, val3[MAX_STR_LENGTH] = {'\0'}, val4[MAX_STR_LENGTH] = {'\0'};
	int		numlines = 0;
	int		cnt = 0, i = 0;
	uint32_t	fileSize = 0;

	pFileData = fileLoadBuffer;
	if (!loadFileToBuffer(filename, pFileData, FILE_LOAD_BUFFER_SIZE, &fileSize))
	{
		debug(LOG_ERROR, "%s not found", filename);
		return false;
	}

	sscanf(pFileData, "%255[^,'\r\n],%d%n", tilename, &numlines, &cnt);
	pFileData += cnt;

	if (strcmp(tilename, nametype))
	{
		debug(LOG_ERROR, "%s found, but was expecting %s", tilename, nametype);
		return false;
	}

	debug(LOG_TERRAIN, "tilename: %s, with %d entries", tilename, numlines);
	if (numlines <= 0 || numlines > MAX_TERRAIN_TILES)
	{
		debug(LOG_ERROR, "%s has an invalid number of tiles (%d)", filename, numlines);
		return false;
	}
	//increment the pointer to the start of the next record
	pFileData = tilesetNextLine(pFileData);

	numTile_types = numlines;
	map = std::unique_ptr<int[]> (new int[numlines * 2 * 2]());

	for (i = 0; i < numlines; i++)
	{
		cnt = 0;
		sscanf(pFileData, "%255[^,'\r\n],%255[^,'\r\n],%255[^,'\r\n],%255[^,'\r\n]%n", val1, val2, val3, val4, &cnt);
		pFileData += cnt;
		//increment the pointer to the start of the next record
		pFileData = tilesetNextLine(pFileData);

		// inline int iA(int i, int j, int k){ return i*N2*N3 + j*N3 + k; }
		// in case it isn't obvious, this is a 3D array, and using pointer math to access each element.
		// so map[10][0][1] would be map[10*2*2 + 0 + 1] == map[41]
		// map[10][1][0] == map[10*2*2 + 2 + 0] == map[42]
		const int ground[4] = {getGroundTypeIndex(val4), getGroundTypeIndex(val2), getGroundTypeIndex(val3), getGroundTypeIndex(val1)};
		for (int k = 0; k < 4; ++k)
		{
			if (ground[k] < 0)
			{
				return false;
			}
			map[i * 2 * 2 + k] = ground[k];
		}
	}
	return true;
}

// The ground type index for a texture type, which must be one of the loaded ground types
static int getGroundTypeIndex(const char *textureType)
{
	const int index = getTextureType(textureType);
	if (index < 0 || index >= static_cast<int>(groundTypes.size()))
	{
		debug(LOG_ERROR, "Texture type %s has no ground type", textureType);
		return -1;
	}
	return index;
}

// getTextureType() -- just returns the value for that texture type.
static int getTextureType(const char *textureType)
{
	int i = 0;
	for (i = 0; i < numTile_names; i++)
	{
		if (!strcmp(textureType, &Tile_names[i * MAX_STR_LENGTH]))
		{
			return i;
		}
	}
	debug(LOG_ERROR, "unknown type [%s] found", textureType);
	return -1;
}

// groundFromMapTile() just a simple lookup table, using pointers to access the 3D map array
//	(quasi) pointer math is: map[num elements][2][2]
//	so map[10][0][1] would be map[10*2*2 + 0*2 + 1] == map[41]
static int groundFromMapTile(int tile, int j, int k)
{
	auto tileNumber = TileNumber_tile(tile);
	if (tileNumber >= numTile_types)
	{
		debug(LOG_INFO, "Invalid ground tile number: %d", (int)tileNumber);
		return 0;
	}
	return map[TileNumber_tile(tile) * 2 * 2 + j * 2 + k];
}

static void rotFlip(int tile, int *i, int *j)
{
	int texture = TileNumber_texture(tile);
	int rot;
	int tmpMap[2][2], invmap[4][2];

	if (texture & TILE_XFLIP)
	{
		*i = 1 - *i;
	}
	if (texture & TILE_YFLIP)
	{
		*j = 1 - *j;
	}

	tmpMap[0][0] = 0; invmap[0][0] = 0; invmap[0][1] = 0;
	tmpMap[1][0] = 1; invmap[1][0] = 1; invmap[1][1] = 0;
	tmpMap[1][1] = 2; invmap[2][0] = 1; invmap[2][1] = 1;
	tmpMap[0][1] = 3; invmap[3][0] = 0; invmap[3][1] = 1;
	rot = tmpMap[*i][*j];
	rot -= (texture & TILE_ROTMASK) >> TILE_ROTSHIFT;
	while (rot < 0)
	{
		rot += 4;
	}
	*i = invmap[rot][0];
	*j = invmap[rot][1];
}

/// Tries to figure out what ground type a grid point is from the surrounding tiles
static int determineGroundType(WorldMapState& mapState, int x, int y)
{
	int ground[2][2];
	int votes[2][2];
	int weight[2][2];
	int i, j, tile;
	int a, b, best;
	MAPTILE *psTile;

	if (x < 0 || y < 0 || x >= mapState.width || y >= mapState.height)
	{
		return 0; // just return the first ground type
	}

	// check what tiles surround this grid point
	for (i = 0; i < 2; i++)
	{
		for (j = 0; j < 2; j++)
		{
			if (x + i - 1 < 0 || y + j - 1 < 0 || x + i - 1 >= mapState.width || y + j - 1 >= mapState.height)
			{
				psTile = nullptr;
				tile = 0;
			}
			else
			{
				psTile = mapTile(mapState, x + i - 1, y + j - 1);
				tile = psTile->texture;
			}
			a = i;
			b = j;
			rotFlip(tile, &a, &b);
			ground[i][j] = groundFromMapTile(tile, a, b);

			votes[i][j] = 0;
			// votes are weighted, some tiles have more weight than others
			weight[i][j] = 10;

			if (psTile)
			{
				// cliff tiles have higher priority, to be clearly visible
				if (terrainType(psTile) == TER_CLIFFFACE)
				{
					weight[i][j] = 100;
				}
				// water bottom has lower priority, to stay inside water
				if (terrainType(psTile) == TER_WATER)
				{
					weight[i][j] = 1;
				}
			}
		}
	}

	// now vote, because some maps have seams
	for (i = 0; i < 2; i++)
	{
		for (j = 0; j < 2; j++)
		{
			for (a = 0; a < 2; a++)
			{
				for (b = 0; b < 2; b++)
				{
					if (ground[i][j] == ground[a][b])
					{
						votes[i][j] += weight[a][b];
					}
				}
			}
		}
	}
	// and determine the winner
	best = -1;
	a = 0;
	b = 0;
	for (i = 0; i < 2; i++)
	{
		for (j = 0; j < 2; j++)
		{
			if (votes[i][j] > best || (votes[i][j] == best && ground[i][j] < ground[a][b]))
			{
				best = votes[i][j];
				a = i;
				b = j;
			}
		}
	}
	return ground[a][b];
}


// SetDecals()
// reads in the decal array for the requested tileset.
static bool SetDecals(const char *filename, const char *decal_type)
{
	char decalname[MAX_STR_LENGTH] = {'\0'}, *pFileData;
	int numlines = 0, cnt = 0, i, tiledecal;
	uint32_t fileSize;

	pFileData = fileLoadBuffer;

	if (!loadFileToBuffer(filename, pFileData, FILE_LOAD_BUFFER_SIZE, &fileSize))
	{
		debug(LOG_ERROR, "%s not found", filename);
		return false;
	}

	sscanf(pFileData, "%255[^,'\r\n],%d%n", decalname, &numlines, &cnt);
	pFileData += cnt;

	if (strcmp(decalname, decal_type))
	{
		debug(LOG_ERROR, "%s found, but was expecting %s", decalname, decal_type);
		return false;
	}

	debug(LOG_TERRAIN, "reading: %s, with %d entries", filename, numlines);
	if (numlines < 0 || numlines > MAX_TERRAIN_TILES)
	{
		debug(LOG_ERROR, "%s has an invalid number of decals (%d)", filename, numlines);
		return false;
	}
	//increment the pointer to the start of the next record
	pFileData = tilesetNextLine(pFileData);
	// value initialization sets everything to false.
	mapDecals = std::make_unique<bool[]>(MAX_TERRAIN_TILES);

	for (i = 0; i < numlines; i++)
	{
		tiledecal = -1;
		cnt = 0;
		sscanf(pFileData, "%d%n", &tiledecal, &cnt);
		pFileData += cnt;
		//increment the pointer to the start of the next record
		pFileData = tilesetNextLine(pFileData);
		if ((unsigned)tiledecal >= MAX_TERRAIN_TILES)
		{
			debug(LOG_ERROR, "Tile index is out of range!  Was %d, our max is %d", tiledecal, MAX_TERRAIN_TILES - 1);
			continue;
		}
		mapDecals[tiledecal] = true;
	}
	return true;
}
// hasDecals()
// Checks to see if the requested tile has a decal on it or not.
static bool hasDecals(WorldMapState& mapState, int i, int j)
{
	int index = 0;
	index = TileNumber_tile(mapTile(mapState, i, j)->texture);
	if (index >= MAX_TERRAIN_TILES)
	{
		debug(LOG_FATAL, "Tile index is out of range!  Was %d, our max is %d", index, MAX_TERRAIN_TILES - 1);
		abort();
	}
	return mapDecals[index];
}
// mapSetGroundTypes()
// Sets the ground type to be a decal or not
static bool mapSetGroundTypes(WorldMapState& mapState)
{
	for (int j = 0; j < mapState.height; j++)
	{
		for (int i = 0; i < mapState.width; i++)
		{
			MAPTILE *psTile = mapTile(mapState, i, j);

			psTile->ground = determineGroundType(mapState, i, j);

			if (hasDecals(mapState, i, j))
			{
				SET_TILE_DECAL(psTile);
			}
			else
			{
				CLEAR_TILE_DECAL(psTile);
			}
		}
	}
	return true;
}

bool mapReloadGroundTypes()
{
	if (!texTilesetTexturesLoaded())
	{
		return false;
	}
	if (!mapLoadGroundTypes(false))
	{
		return false;
	}
	if (!mapSetGroundTypes(gameWorld.map))
	{
		return false;
	}
	if (mission.gameWorld.map.tiles && !mapSetGroundTypes(mission.gameWorld.map))
	{
		return false;
	}
	return true;
}

static void generateRiverbed(WorldMapState& mapState)
{
	MersenneTwister mt(12345);  // 12345 = random seed.
	int maxIdx = 1;
	ASSERT_OR_RETURN(, mapState.width > 0 && mapState.height > 0, "Invalid map width or height (%d x %d)", mapState.width, mapState.height);
	std::vector<int> idx(static_cast<size_t>(mapState.width) * static_cast<size_t>(mapState.height), 0);
	int x, y, l = 0;

	for (y = 0; y < mapState.height; y++)
	{
		for (x = 0; x < mapState.width; x++)
		{
			// initially set the seabed index to 0 for ground and 100 for water
			int val = 100 * isWaterVertex(mapState, x, y);
			idx[x + (y * mapState.width)] = val;
			if (val > 0)
			{
				l++;
			}
		}
	}
	debug(LOG_TERRAIN, "Generating riverbed for %d water tiles.", l);
	if (l == 0) // no water on map
	{
		return;
	}
	l = 0;
	do
	{
		maxIdx = 1;
		for (y = 1; y < mapState.height - 2; y++)
		{
			for (x = 1; x < mapState.width - 2; x++)
			{
				int rowOffset = (y * mapState.width);
				auto& idxVal = idx[x + rowOffset];
				if (idxVal > 0)
				{
					idxVal = (idx[(x - 1) + rowOffset] + idx[x + ((y - 1) * mapState.width)] + idx[x + ((y + 1) * mapState.width)] + idx[(x + 1) + rowOffset]) / 4;
					if (idxVal > maxIdx)
					{
						maxIdx = idxVal;
					}
				}
			}
		}
		++l;
		debug(LOG_TERRAIN, "%d%% completed after %d iterations", 10 * (100 - maxIdx), l);
	}
	while (maxIdx > 90 && l < 20);

	for (y = 0; y < mapState.height; y++)
	{
		for (x = 0; x < mapState.width; x++)
		{
			auto& idxVal = idx[x + (y * mapState.width)];
			if (idxVal > maxIdx)
			{
				idxVal = maxIdx;
			}
			if (idxVal < 1)
			{
				idxVal = 1;
			}
			if (isWaterVertex(mapState, x, y))
			{
				l = (WATER_MAX_DEPTH + 1 - WATER_MIN_DEPTH) * (maxIdx - idxVal - mt.u32() % (maxIdx / 6 + 1));
				mapTile(mapState, x, y)->height -= WATER_MIN_DEPTH - (l / maxIdx);
			}
		}
	}

}

static bool afterMapLoad(WorldMapState& mapState);

class WzMapBinaryPhysFSStream : public WzMap::BinaryIOStream
{
public:
	WzMapBinaryPhysFSStream(const std::string& filename, WzMap::BinaryIOStream::OpenMode mode)
	{
		switch (mode)
		{
			case WzMap::BinaryIOStream::OpenMode::READ:
				pFile = PHYSFS_openRead(filename.c_str());
				break;
			case WzMap::BinaryIOStream::OpenMode::WRITE:
				pFile = PHYSFS_openWrite(filename.c_str());
				break;
		}
		if (pFile)
		{
			WZ_PHYSFS_SETBUFFER(pFile, 4096)//;
		}
	}
	virtual ~WzMapBinaryPhysFSStream()
	{
		close();
	};

	bool openedFile() const { return pFile != nullptr; }

	virtual optional<size_t> readBytes(void *buffer, size_t len) override
	{
		if (!pFile) { return nullopt; }
		PHYSFS_sint64 result = WZ_PHYSFS_readBytes(pFile, buffer, static_cast<uint32_t>(len));
		if (result < 0)
		{
			// failed
			return nullopt;
		}
		return static_cast<size_t>(result);
	}

	virtual optional<size_t> writeBytes(const void *buffer, size_t len) override
	{
		if (!pFile) { return nullopt; }
		PHYSFS_sint64 result = WZ_PHYSFS_writeBytes(pFile, buffer, static_cast<uint32_t>(len));
		if (result < 0)
		{
			// failed
			return nullopt;
		}
		return static_cast<size_t>(result);
	}

	virtual bool close() override
	{
		if (pFile == nullptr)
		{
			return false;
		}

		PHYSFS_close(pFile);
		pFile = nullptr;
		return true;
	}

	virtual bool endOfStream() override
	{
		if (!pFile) { return false; }
		return PHYSFS_eof(pFile);
	}
private:
	PHYSFS_File *pFile = nullptr;
};

std::unique_ptr<WzMap::BinaryIOStream> WzMapPhysFSIO::openBinaryStream(const std::string& filename, WzMap::BinaryIOStream::OpenMode mode)
{
	WzMapBinaryPhysFSStream* pStream = new WzMapBinaryPhysFSStream((m_basePath.empty()) ? filename : pathJoin(m_basePath, filename), mode);
	if (!pStream->openedFile())
	{
		delete pStream;
		return nullptr;
	}
	return std::unique_ptr<WzMap::BinaryIOStream>(pStream);
}

WzMap::IOProvider::LoadFullFileResult WzMapPhysFSIO::loadFullFile(const std::string& filename, std::vector<char>& fileData, uint32_t maxFileSize /*= 0*/, bool appendNullCharacter /*= false*/)
{
	std::string filenameFull = (m_basePath.empty()) ? filename : pathJoin(m_basePath, filename);
	if (!PHYSFS_exists(filenameFull.c_str()))
	{
		return WzMap::IOProvider::LoadFullFileResult::FAILURE_OPEN;
	}
	if (!loadFileToBufferVector(filenameFull.c_str(), fileData, true, appendNullCharacter))
	{
		return WzMap::IOProvider::LoadFullFileResult::FAILURE_OPEN;
	}
	return WzMap::IOProvider::LoadFullFileResult::SUCCESS;
}

bool WzMapPhysFSIO::writeFullFile(const std::string& filename, const char *ppFileData, uint32_t fileSize)
{
	std::string filenameFull = (m_basePath.empty()) ? filename : pathJoin(m_basePath, filename);
	return saveFile(filenameFull.c_str(), ppFileData, fileSize);
}

bool WzMapPhysFSIO::makeDirectory(const std::string& directoryPath)
{
	std::string directoryPathFull = (m_basePath.empty()) ? directoryPath : pathJoin(m_basePath, directoryPath);
	return PHYSFS_mkdir(directoryPath.c_str()) != 0;
}

const char* WzMapPhysFSIO::pathSeparator() const
{
	return "/"; // the platform-independent PhysFS path separator
}

bool WzMapPhysFSIO::fileExists(const std::string& filename)
{
	std::string filenameFull = (m_basePath.empty()) ? filename : pathJoin(m_basePath, filename);
	PHYSFS_Stat metaData;
	if (PHYSFS_stat(filenameFull.c_str(), &metaData) == 0)
	{
		// PHYSFS_stat failed
		return false;
	}
	return (metaData.filetype == PHYSFS_FILETYPE_REGULAR);
}

bool WzMapPhysFSIO::folderExists(const std::string& dirPath)
{
	std::string dirPathFull = (m_basePath.empty()) ? dirPath : pathJoin(m_basePath, dirPath);
	return WZ_PHYSFS_isDirectory(dirPathFull.c_str());
}

bool WzMapPhysFSIO::enumerateFiles(const std::string& basePath, const std::function<bool (const char* file)>& enumFunc)
{
	std::string basePathFull = (m_basePath.empty()) ? basePath : pathJoin(m_basePath, basePath);
	return WZ_PHYSFS_enumerateFiles(basePathFull.c_str(), [basePathFull, enumFunc](const char* file) -> bool {
		if (file == nullptr) { return true; }
		if (*file == '\0') { return true; }
		std::string fullPath = basePathFull + "/" + file;
		if (WZ_PHYSFS_isDirectory(fullPath.c_str()))
		{
			return true; // skip and continue
		}
		return enumFunc(file);
	});
}

bool WzMapPhysFSIO::enumerateFolders(const std::string& basePath, const std::function<bool (const char* file)>& enumFunc)
{
	std::string basePathFull = (m_basePath.empty()) ? basePath : pathJoin(m_basePath, basePath);
	return WZ_PHYSFS_enumerateFolders(basePathFull.c_str(), enumFunc);
}

WzMapDebugLogger::~WzMapDebugLogger()
{ }

void WzMapDebugLogger::printLog(WzMap::LoggingProtocol::LogLevel level, const char *function, int line, const char *str)
{
	code_part logPart = LOG_INFO;
	switch (level)
	{
		case WzMap::LoggingProtocol::LogLevel::Info_Verbose:
			logPart = LOG_NEVER;
			break;
		case WzMap::LoggingProtocol::LogLevel::Info:
			logPart = LOG_MAP;
			break;
		case WzMap::LoggingProtocol::LogLevel::Warning:
			logPart = LOG_WARNING;
			break;
		case WzMap::LoggingProtocol::LogLevel::Error:
			logPart = LOG_ERROR;
			break;
	}
	if (enabled_debug[logPart])
	{
		_debug(line, logPart, function, "%s", str);
	}
}

namespace
{

static LoadResult<> mapLoadFail(WorldMapState& mapState)
{
	gwShutDown(mapState);
	mapState = {};

	shutdownTerrain();

	return load_fail();
}

} // namespace

/* Initialise the map structure */
LoadingTask<> mapLoad(ResourceLoadingController& controller, char const *filename, WorldMapState& mapState)
{
	co_await setLoadingDomain(_("Map"));

	gwShutDown(mapState);
	mapState = {};

	WzMapPhysFSIO mapIO;
	WzMapDebugLogger debugLoggerInstance;

	std::shared_ptr<WzMap::MapData> loadedMap = loadMapData(filename, mapIO, &debugLoggerInstance);
	if (!loadedMap)
	{
		// loadMapData call handles logging errors
		co_return load_fail();
	}
	co_return co_await mapLoadFromWzMapData(controller, loadedMap, mapState);
}

// -----------------------------------------------------------------------------------------
// load up a terrain tile type map file
bool loadTerrainTypeMap(const std::shared_ptr<WzMap::TerrainTypeData>& ttypeData)
{
	ASSERT_OR_RETURN(false, ttypeData != nullptr, "No terrain type data");

	// reset the terrain table
	memset(terrainTypes, 0, sizeof(terrainTypes));

	size_t quantity = ttypeData->terrainTypes.size();
	if (quantity >= MAX_TILE_TEXTURES)
	{
		// Workaround for fugly map editor bug, since we can't fix the map editor
		quantity = MAX_TILE_TEXTURES - 1;
	}
	for (size_t i = 0; i < quantity; i++)
	{
		auto& type = ttypeData->terrainTypes[i];
		if (type >= TER_MAX)
		{
			debug(LOG_ERROR, "loadTerrainTypeMap: terrain type out of range");
			return false;
		}

		terrainTypes[i] = static_cast<UBYTE>(type);
	}

	return true;
}

///* Initialise the map structure */
LoadingTask<> mapLoadFromWzMapData(ResourceLoadingController& controller, std::shared_ptr<WzMap::MapData> loadedMap, WorldMapState& mapState)
{
	uint32_t		width, height;
	const bool		preview = false;

	width = loadedMap->width;
	height = loadedMap->height;

	/* See if this is the first time a map has been loaded */
	ASSERT(mapState.tiles == nullptr, "Map has not been cleared before calling mapLoad()!");

	/* Allocate the memory for the map */
	mapState.tiles = std::make_unique<MAPTILE[]>(static_cast<size_t>(width) * height);
	ASSERT(mapState.tiles != nullptr, "Out of memory");

	mapState.width = width;
	mapState.height = height;
	mapState.burningTiles.clear();
	mapState.burningTilesValid = false;

	// load the ground types
	if (!mapLoadGroundTypes(preview))
	{
		co_return mapLoadFail(mapState);
	}

	co_await controller.yieldFrame();

	if (!preview)
	{
		if (!(co_await loadTerrainTextures(controller, currentMapTileset)))
		{
			co_return mapLoadFail(mapState);
		}
	}

	co_await controller.yieldFrame();

	//load in the map data itself

	/* Load in the map data */
	for (int i = 0; i < mapState.width * mapState.height; ++i)
	{
		ASSERT(loadedMap->mMapTiles[i].height <= TILE_MAX_HEIGHT, "Tile height (%" PRIu16 ") exceeds TILE_MAX_HEIGHT (%zu)", loadedMap->mMapTiles[i].height, static_cast<size_t>(TILE_MAX_HEIGHT));
		if (TileNumber_tile(loadedMap->mMapTiles[i].texture) >= MAX_TILE_TEXTURES)
		{
			debug(LOG_ERROR, "Tile %d has texture number %u, which exceeds the maximum (%d)", i, (unsigned)TileNumber_tile(loadedMap->mMapTiles[i].texture), MAX_TILE_TEXTURES - 1);
			co_return mapLoadFail(mapState);
		}
		mapState.tiles[i].texture = loadedMap->mMapTiles[i].texture;
		mapState.tiles[i].height = loadedMap->mMapTiles[i].height;

		// Visibility stuff
		memset(mapState.tiles[i].watchers, 0, sizeof(mapState.tiles[i].watchers));
		memset(mapState.tiles[i].sensors, 0, sizeof(mapState.tiles[i].sensors));
		memset(mapState.tiles[i].jammers, 0, sizeof(mapState.tiles[i].jammers));
		mapState.tiles[i].sensorBits = 0;
		mapState.tiles[i].jammerBits = 0;
		mapState.tiles[i].tileExploredBits = 0;
	}

	if (preview)
	{
		// no need to do anything else for the map preview
		getCurrentLightmapData().reset(width, height);
		co_return load_ok();
	}

	co_await controller.yieldFrame();

	size_t gwIdx = 0;
	for (const auto gateway : loadedMap->mGateways)
	{
		if (!gwNewGateway(mapState, gateway.x1, gateway.y1, gateway.x2, gateway.y2))
		{
			debug(LOG_ERROR, "Unable to add gateway %zu - dropping it", gwIdx);
		}
		gwIdx++;
	}

	co_await controller.yieldFrame();

	if (!afterMapLoad(mapState))
	{
		co_return mapLoadFail(mapState);
	}

	getCurrentLightmapData().reset(width, height);
	co_return load_ok();
}

static bool afterMapLoad(WorldMapState& mapState)
{
	if (!mapSetGroundTypes(mapState))
	{
		return false;
	}

	for (int y = 0; y < mapState.height; ++y)
	{
		for (int x = 0; x < mapState.width; ++x)
		{
			// FIXME: magic number
			mapTile(mapState, x, y)->waterLevel = mapTile(mapState, x, y)->height - world_coord(1) / 3;
		}
	}
	generateRiverbed(mapState);

	/* set up the scroll mins and maxs - set values to valid ones for any new map */
	mapState.scroll.minX = mapState.scroll.minY = 0;
	mapState.scroll.maxX = mapState.width;
	mapState.scroll.maxY = mapState.height;

	/* Allocate aux maps */
	ASSERT(mapState.width >= 0 && mapState.height >= 0, "Invalid mapWidth or mapHeight (%d x %d)", mapState.width, mapState.height);
	const size_t mapSize = static_cast<size_t>(mapState.width) * static_cast<size_t>(mapState.height);
	mapState.blockMap[AUX_MAP] = std::make_unique<uint8_t[]>(mapSize);
	mapState.blockMap[AUX_ASTARMAP] =  std::make_unique<uint8_t[]>(mapSize);
	mapState.blockMap[AUX_DANGERMAP] = std::make_unique<uint8_t[]>(mapSize);
	for (int x = 0; x < MAX_PLAYERS + AUX_MAX; ++x)
	{
		mapState.auxMap[x] = std::make_unique<uint8_t[]> (mapSize);
	}

	// Set our blocking bits
	for (int y = 0; y < mapState.height; ++y)
	{
		for (int x = 0; x < mapState.width; ++x)
		{
			MAPTILE *psTile = mapTile(mapState, x, y);

			auxClearBlocking(mapState, x, y, AUXBITS_ALL);
			auxClearAll(mapState, x, y, AUXBITS_ALL);

			/* All tiles outside of the map and on map border are blocking. */
			if (x < 1 || y < 1 || x >= mapState.width - 1 || y >= mapState.height - 1)
			{
				auxSetBlocking(mapState, x, y, AUXBITS_ALL);	// block everything
			}
			if (terrainType(psTile) == TER_WATER)
			{
				auxSetBlocking(mapState, x, y, WATER_BLOCKED);
			}
			else
			{
				auxSetBlocking(mapState, x, y, LAND_BLOCKED);
			}
			if (terrainType(psTile) == TER_CLIFFFACE)
			{
				auxSetBlocking(mapState, x, y, FEATURE_BLOCKED);
			}
		}
	}

	/* Set continents. This should ideally be done in advance by the map editor. */
	mapFloodFillContinents(mapState);

	// Detect corridors from the terrain, before any structures are placed, so the
	// geometry is the map's own. Read by the dump and the debug overlay.
	mapState.corridors = corridorMapBuild(mapState);

	return true;
}

void mapClampScrollLimits(WorldMapState& mapState)
{
	if (mapState.tiles == nullptr)
	{
		return;
	}
	mapState.scroll.minX = std::clamp<int>(mapState.scroll.minX, 0, mapState.width);
	mapState.scroll.maxX = std::clamp<int>(mapState.scroll.maxX, 0, mapState.width);
	mapState.scroll.minY = std::clamp<int>(mapState.scroll.minY, 0, mapState.height);
	mapState.scroll.maxY = std::clamp<int>(mapState.scroll.maxY, 0, mapState.height);
}

bool mapReinitGameStateAfterTerrainRestore(WorldMapState& mapState)
{
	ASSERT_OR_RETURN(false, mapState.tiles != nullptr, "No tiles allocated");
	// Must be strictly positive: a degenerate (zero-area) map has nothing to reinitialize, and the
	// aux/blocking allocations below would otherwise be zero-sized (-Werror=alloc-zero under GCC 15).
	ASSERT_OR_RETURN(false, mapState.width > 0 && mapState.height > 0, "Invalid map size (%d x %d)", mapState.width, mapState.height);

	// Mirrors the game-authoritative half of afterMapLoad() (aux maps + blocking bits + continents + corridors).
	// Static terrain (texture/height/water) is supplied by the snapshot, so the texture->ground and
	// riverbed/display steps are intentionally omitted here.
	const size_t mapSize = static_cast<size_t>(mapState.width) * static_cast<size_t>(mapState.height);
	mapState.blockMap[AUX_MAP] = std::make_unique<uint8_t[]>(mapSize);
	mapState.blockMap[AUX_ASTARMAP] = std::make_unique<uint8_t[]>(mapSize);
	mapState.blockMap[AUX_DANGERMAP] = std::make_unique<uint8_t[]>(mapSize);
	for (int x = 0; x < MAX_PLAYERS + AUX_MAX; ++x)
	{
		mapState.auxMap[x] = std::make_unique<uint8_t[]>(mapSize);
	}

	for (int y = 0; y < mapState.height; ++y)
	{
		for (int x = 0; x < mapState.width; ++x)
		{
			MAPTILE *psTile = mapTile(mapState, x, y);

			auxClearBlocking(mapState, x, y, AUXBITS_ALL);
			auxClearAll(mapState, x, y, AUXBITS_ALL);

			if (x < 1 || y < 1 || x >= mapState.width - 1 || y >= mapState.height - 1)
			{
				auxSetBlocking(mapState, x, y, AUXBITS_ALL);
			}
			if (terrainType(psTile) == TER_WATER)
			{
				auxSetBlocking(mapState, x, y, WATER_BLOCKED);
			}
			else
			{
				auxSetBlocking(mapState, x, y, LAND_BLOCKED);
			}
			if (terrainType(psTile) == TER_CLIFFFACE)
			{
				auxSetBlocking(mapState, x, y, FEATURE_BLOCKED);
			}
		}
	}

	mapFloodFillContinents(mapState);

	// The snapshot's terrain replaced whatever the base map load detected corridors from, which can be a
	// different terrain entirely when the installed map is random, edited, or newer than the save.
	// Objects are restored after this returns, so the geometry is still the map's own.
	mapState.corridors = corridorMapBuild(mapState);

	return true;
}

LoadingTask<> mapSnapshotDisplayInit(ResourceLoadingController& controller, WorldMapState& mapState)
{
	ASSERT(mapState.tiles != nullptr, "No tiles allocated");
	if (mapState.tiles == nullptr)
	{
		co_return load_fail();
	}

	if (!mapLoadGroundTypes(false))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	if (!(co_await loadTerrainTextures(controller, currentMapTileset)))
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();

	if (!mapSetGroundTypes(mapState))
	{
		co_return load_fail();
	}

	getCurrentLightmapData().reset(mapState.width, mapState.height);
	co_return load_ok();
}

/* Save the map data */
bool mapSaveToWzMapData(WzMap::MapData& output, const WorldMapState& mapState)
{
	output.width = mapState.width;
	output.height = mapState.height;

	// Write out the map tile data
	uint32_t numMapTiles = output.width * output.height;
	output.mMapTiles.clear();
	output.mMapTiles.reserve(numMapTiles);
	uint32_t numClampedTiles = 0;
	for (uint32_t i = 0; i < numMapTiles; i++)
	{
		WzMap::MapData::MapTile mapDataTile = {};
		mapDataTile.texture = mapState.tiles[i].texture;
		int32_t height;
		if (terrainType(&mapState.tiles[i]) == TER_WATER)
		{
			height = (mapState.tiles[i].waterLevel + world_coord(1) / 3); // this magic number stuff should match afterMapLoad()'s handling of water tiles (??)
		}
		else
		{
			height = mapState.tiles[i].height;
		}
		// The map format can't store a height outside this range
		if (height < TILE_MIN_HEIGHT || height > TILE_MAX_HEIGHT)
		{
			if (numClampedTiles == 0)
			{
				debug(LOG_ERROR, "Clamping tile (%" PRIu32 ", %" PRIu32 ") height %" PRIi32,
				      i % output.width, i / output.width, height);
			}
			++numClampedTiles;
			height = std::clamp<int32_t>(height, TILE_MIN_HEIGHT, TILE_MAX_HEIGHT);
		}
		mapDataTile.height = static_cast<uint16_t>(height);
		output.mMapTiles.push_back(std::move(mapDataTile));
	}
	if (numClampedTiles > 1)
	{
		debug(LOG_ERROR, "Clamped %" PRIu32 " tile heights", numClampedTiles);
	}

	// Write out the gateway data
	output.mGateways.clear();
	output.mGateways.reserve(mapState.gateways.size());
	for (auto psCurrGate : mapState.gateways)
	{
		WzMap::MapData::Gateway gw = {};
		gw.x1 = psCurrGate->x1;
		gw.y1 = psCurrGate->y1;
		gw.x2 = psCurrGate->x2;
		gw.y2 = psCurrGate->y2;
		ASSERT(gw.x1 == gw.x2 || gw.y1 == gw.y2, "Invalid gateway coordinates (%d, %d, %d, %d)",
			   gw.x1, gw.y1, gw.x2, gw.y2);
		ASSERT(gw.x1 < mapState.width && gw.y1 < mapState.height && gw.x2 < mapState.width && gw.y2 < mapState.height,
			   "Bad gateway dimensions for savegame");
		output.mGateways.push_back(std::move(gw));
	}

	return true;
}

/* Shutdown the map module */
bool mapShutdown()
{
	stopDangerThread();
	fpathWorldAboutToBeReplaced();

	mapDecals = nullptr;
	free(floodbucket);
	gwShutDown(gameWorld.map);
	gameWorld.map = {};
	gameWorld.corridorFlow = {};

	map = nullptr;
	floodbucket = nullptr;
	groundTypes.clear();
	mapDecals = nullptr;
	numTile_names = 0;
	Tile_names = nullptr;
	texClearTilesetTexturesLoaded();
	return true;
}

/**
 * Intersect a tile with a line and report the points of intersection
 * line is gives as point plus 2d directional vector
 * returned are two coordinates at the edge
 * true if the intersection also crosses the tile split line
 * (which has to be taken into account)
 **/
bool map_Intersect(int *Cx, int *Cy, int *Vx, int *Vy, int *Sx, int *Sy)
{
	int	 x, y, ox, oy, Dx, Dy, tileX, tileY;
	int	 ily, iry, itx, ibx;

	// dereference pointers
	x = *Cx;
	y = *Cy;
	Dx = *Vx;
	Dy = *Vy;

	/* Turn into tile coordinates */
	tileX = map_coord(x);
	tileY = map_coord(y);

	/* Inter tile comp */
	ox = map_round(x);
	oy = map_round(y);

	/* allow backwards tracing */
	if (ox == 0 && Dx < 0)
	{
		tileX--;
		ox = TILE_UNITS;
	}
	if (oy == 0 && Dy < 0)
	{
		tileY--;
		oy = TILE_UNITS;
	}

	*Cx = -4 * TILE_UNITS; // to trigger assertion
	*Cy = -4 * TILE_UNITS;
	*Vx = -4 * TILE_UNITS;
	*Vy = -4 * TILE_UNITS;

	// calculate intersection point on the left and right (if any)
	ily = y - 4 * TILE_UNITS; // make sure initial value is way outside of tile
	iry = y - 4 * TILE_UNITS;
	if (Dx != 0)
	{
		ily = y - ox * Dy / Dx;
		iry = y + (TILE_UNITS - ox) * Dy / Dx;
	}
	// calculate intersection point on top and bottom (if any)
	itx = x - 4 * TILE_UNITS; // make sure initial value is way outside of tile
	ibx = x - 4 * TILE_UNITS;
	if (Dy != 0)
	{
		itx = x - oy * Dx / Dy;
		ibx = x + (TILE_UNITS - oy) * Dx / Dy;
	}

	// line comes from the left?
	if (Dx >= 0)
	{
		if (map_coord(ily) == tileY || map_coord(ily - 1) == tileY)
		{
			*Cx = world_coord(tileX);
			*Cy = ily;
		}
		if (map_coord(iry) == tileY || map_coord(iry - 1) == tileY)
		{
			*Vx = world_coord(tileX + 1);
			*Vy = iry;
		}
	}
	else
	{
		if (map_coord(ily) == tileY || map_coord(ily - 1) == tileY)
		{
			*Vx = world_coord(tileX);
			*Vy = ily;
		}
		if (map_coord(iry) == tileY || map_coord(iry - 1) == tileY)
		{
			*Cx = world_coord(tileX + 1);
			*Cy = iry;
		}
	}
	// line comes from the top?
	if (Dy >= 0)
	{
		if (map_coord(itx) == tileX || map_coord(itx - 1) == tileX)
		{
			*Cx = itx;
			*Cy = world_coord(tileY);
		}
		if (map_coord(ibx) == tileX || map_coord(ibx - 1) == tileX)
		{
			*Vx = ibx;
			*Vy = world_coord(tileY + 1);
		}
	}
	else
	{
		if (map_coord(itx) == tileX || map_coord(itx - 1) == tileX)
		{
			*Vx = itx;
			*Vy = world_coord(tileY);
		}
		if (map_coord(ibx) == tileX || map_coord(ibx - 1) == tileX)
		{
			*Cx = ibx;
			*Cy = world_coord(tileY + 1);
		}
	}
	// assertions, no intersections outside of tile
	ASSERT(*Cx >= world_coord(tileX) && *Cx <= world_coord(tileX + 1), "map_Intersect(): tile Bounds %i %i, %i %i -> %i,%i,%i,%i", x, y, Dx, Dy, *Cx, *Cy, *Vx, *Vy);
	ASSERT(*Cy >= world_coord(tileY) && *Cy <= world_coord(tileY + 1), "map_Intersect(): tile Bounds %i %i, %i %i -> %i,%i,%i,%i", x, y, Dx, Dy, *Cx, *Cy, *Vx, *Vy);
	ASSERT(*Vx >= world_coord(tileX) && *Vx <= world_coord(tileX + 1), "map_Intersect(): tile Bounds %i %i, %i %i -> %i,%i,%i,%i", x, y, Dx, Dy, *Cx, *Cy, *Vx, *Vy);
	ASSERT(*Vy >= world_coord(tileY) && *Vy <= world_coord(tileY + 1), "map_Intersect(): tile Bounds %i %i, %i %i -> %i,%i,%i,%i", x, y, Dx, Dy, *Cx, *Cy, *Vx, *Vy);
	ASSERT(tileX >= 0 && tileY >= 0 && tileX < gameWorld.map.width && tileY < gameWorld.map.height, "map_Intersect(): map Bounds %i %i, %i %i -> %i,%i,%i,%i", x, y, Dx, Dy, *Cx, *Cy, *Vx, *Vy);

	//calculate midway line intersection points
	if (((map_coord(itx) == tileX) == (map_coord(ily) == tileY)) && ((map_coord(ibx) == tileX) == (map_coord(iry) == tileY)))
	{
		// line crosses diagonal only
		if (Dx - Dy == 0)
		{
			return false;
		}
		*Sx = world_coord(tileX) + (Dx * oy - Dy * ox) / (Dx - Dy);
		*Sy = world_coord(tileY) + (Dx * oy - Dy * ox) / (Dx - Dy);
		if (map_coord(*Sx) != tileX || map_coord(*Sy) != tileY)
		{
			return false;
		}
		return true;
	}
	else if (((map_coord(ibx) == tileX) == (map_coord(ily) == tileY)) && ((map_coord(itx) == tileX) == (map_coord(iry) == tileY)))
	{
		//line crosses anti-diagonal only
		if (Dx + Dy == 0)
		{
			return false;
		}
		*Sx = world_coord(tileX) + (Dx * (TILE_UNITS - oy) + Dy * ox) / (Dx + Dy);
		*Sy = world_coord(tileY) + (Dy * (TILE_UNITS - ox) + Dx * oy) / (Dx + Dy);
		if (map_coord(*Sx) != tileX || map_coord(*Sy) != tileY)
		{
			return false;
		}
		return true;
	}
	else
	{
		//line crosses both tile diagonals
		//TODO: trunk divides tiles into 4 parts instead of 2 in 2.3.
		//We would need to check and return both intersections here now,
		//but that would require an additional return parameter!
		//Instead we check only one of them and know it might be wrong!
		if (Dx + Dy != 0)
		{
			// check anti-diagonal
			*Sx = world_coord(tileX) + (Dx * (TILE_UNITS - oy) + Dy * ox) / (Dx + Dy);
			*Sy = world_coord(tileY) + (Dy * (TILE_UNITS - ox) + Dx * oy) / (Dx + Dy);
			if (map_coord(*Sx) == tileX && map_coord(*Sy) == tileY)
			{
				return true;
			}
		}
		if (Dx - Dy != 0)
		{
			// check diagonal
			*Sx = world_coord(tileX) + (Dx * oy - Dy * ox) / (Dx - Dy);
			*Sy = world_coord(tileY) + (Dx * oy - Dy * ox) / (Dx - Dy);
			if (map_coord(*Sx) == tileX && map_coord(*Sy) == tileY)
			{
				return true;
			}
		}
	}

	return false;
}

// Rotate vector clockwise by quadrant*90° around (TILE_UNITS/2, TILE_UNITS/2). (Considering x to be to the right, and y down.)
static Vector3i rotateWorldQuadrant(Vector3i v, int quadrant)
{
	switch (quadrant & 3)
	{
	default:  // Can't get here.
	case 0: return v;                                                 break;  // 0°.
	case 1: return Vector3i(TILE_UNITS - v.y,              v.x, v.z); break;  // 90° clockwise.
	case 2: return Vector3i(TILE_UNITS - v.x, TILE_UNITS - v.y, v.z); break;  // 180°.
	case 3: return Vector3i(v.y, TILE_UNITS - v.x, v.z); break;               // 90° anticlockwise.
	}
}

// Returns (0, 0) rotated clockwise quadrant*90° around (½, ½). (Considering x to be to the right, and y down.)
static Vector2i quadrantCorner(int quadrant)
{
	int dx[4] = {0, 1, 1, 0};
	int dy[4] = {0, 0, 1, 1};
	return Vector2i(dx[quadrant & 3], dy[quadrant & 3]);
}

// Returns (0, -1) rotated clockwise quadrant*90° around (0, 0). (Considering x to be to the right, and y down.)
static Vector2i quadrantDelta(int quadrant)
{
	int dx[4] = {0,  1, 0, -1};
	int dy[4] = { -1, 0, 1,  0};
	return Vector2i(dx[quadrant & 3], dy[quadrant & 3]);
}


static inline bool fracTest(int numerA, int denomA, int numerB, int denomB)
{
	return denomA > 0 && numerA >= 0 && (denomB <= 0 || numerB < 0 || (int64_t)numerA * denomB < (int64_t)numerB * denomA);
}

unsigned map_LineIntersect(Vector3i src, Vector3i dst, unsigned tMax)
{
	// Transform src and dst to a coordinate system such that the tile quadrant containing src has
	// corners at (0, 0), (TILE_UNITS, 0), (TILE_UNITS/2, TILE_UNITS/2).
	Vector2i tile = map_coord(src.xy());
	src -= Vector3i(world_coord(tile), 0);
	dst -= Vector3i(world_coord(tile), 0);
	//            +0+
	// quadrant = 3×1
	//            +2+
	int quadrant = ((src.x < src.y) * 3) ^ (TILE_UNITS - src.x < src.y);
	src = rotateWorldQuadrant(src, -quadrant);
	dst = rotateWorldQuadrant(dst, -quadrant);
	while (true)
	{
		int height[4];
		for (int q = 0; q < 4; ++q)
		{
			Vector2i corner = tile + quadrantCorner(quadrant + q);
			height[q] = map_TileHeightSurface(gameWorld.map, corner.x, corner.y);
		}
		Vector3i dif = dst - src;
		//     We are considering the volume of a quadrant (the volume above a quarter of a map tile, which is
		// a degenerate tetrahedron with a point at infinity). We have a line segment, and want to know where
		// it exits the quadrant volume.
		//     There are 5 possible cases. Cases 0-2, our line can exit one of the three sides of the quadrant
		// volume (and pass into a neighbouring quadrant volume), or case 3, can exit through the bottom of the
		// quadrant volume (which means intersecting the terrain), or case 4, the line segment can end (which
		// means reaching the destination with no intersection.
		//     Note that the height of the centre of the tile is the average of the corners, such that a tile
		// consists of 4 flat triangles (which are not (in general) parallel to each other).
		// +--0--+
		//  \ 3 /
		//   2 1
		//    +
		// Denominators are positive iff we are going in the direction of the line. First line crossed has the smallest fraction.
		// numer/denom gives the intersection times for the 5 cases.
		int numer[5], denom[5];
		numer[0] = -(-src.y);
		denom[0] =   -dif.y;
		numer[1] = TILE_UNITS - (src.x + src.y);
		denom[1] =               dif.x + dif.y;
		numer[2] = -(-src.x + src.y);
		denom[2] =   -dif.x + dif.y;
		Vector3i normal(2 * (height[1] - height[0]), height[2] + height[3] - height[0] - height[1], -2 * TILE_UNITS); // Normal pointing down, and not normalised.
		numer[3] = height[0] * normal.z - dot(src, normal);
		denom[3] =                      dot(dif, normal);
		numer[4] = 1;
		denom[4] = 1;
		int firstIntersection = 0;
		for (int test = 0; test < 5; ++test)
		{
			if (!fracTest(numer[firstIntersection], denom[firstIntersection], numer[test], denom[test]))
			{
				firstIntersection = test;
			}
		}
		switch (firstIntersection)
		{
		case 0:  // Cross top line first (the tile boundary).
			tile += quadrantDelta(quadrant);
			quadrant += 2;
			src = rotateWorldQuadrant(src, -2) + Vector3i(0, -TILE_UNITS, 0);
			dst = rotateWorldQuadrant(dst, -2) + Vector3i(0, -TILE_UNITS, 0);

			if (tile.x < 0 || tile.x >= gameWorld.map.width || tile.y < 0 || tile.y >= gameWorld.map.height)
			{
				// Intersect edge of map.
				return (int64_t)tMax * numer[firstIntersection] / denom[firstIntersection];
			}
			break;
		case 1:  // Cross bottom-right line first.
			// Change to the new quadrant, and transform appropriately.
			++quadrant;
			src = rotateWorldQuadrant(src, -1);
			dst = rotateWorldQuadrant(dst, -1);
			break;
		case 2:  // Cross bottom-left line first.
			// Change to the new quadrant, and transform appropriately.
			--quadrant;
			src = rotateWorldQuadrant(src, 1);
			dst = rotateWorldQuadrant(dst, 1);
			break;
		case 3:  // Intersect terrain!
			return (int64_t)tMax * numer[firstIntersection] / denom[firstIntersection];
		case 4:  // Line segment ends.
			return UINT32_MAX;
		}
	}
}

// Noinline and cold, on the declaration in map.h.
MAPTILE *mapTileOutOfRange(WorldMapState& mapState, int32_t x, int32_t y)
{
	// Clamp x and y values to actual ones
	// Give one tile worth of leeway before asserting, for units/transporters coming in from off-map.
	ASSERT(x >= -1, "mapTile: x value is too small (%d,%d) in %dx%d", x, y, mapState.width, mapState.height);
	ASSERT(y >= -1, "mapTile: y value is too small (%d,%d) in %dx%d", x, y, mapState.width, mapState.height);
	x = MAX(x, 0);
	y = MAX(y, 0);
	ASSERT(x < mapState.width + 1, "mapTile: x value is too big (%d,%d) in %dx%d", x, y, mapState.width, mapState.height);
	ASSERT(y < mapState.height + 1, "mapTile: y value is too big (%d,%d) in %dx%d", x, y, mapState.width, mapState.height);
	x = MIN(x, mapState.width - 1);
	y = MIN(y, mapState.height - 1);

	return &mapState.tiles[x + (y * mapState.width)];
}

/// Out-of-range half of map_Height(): asserts (with one tile of leeway, for units/transporters coming in
/// from off-map) and clamps the world coordinates onto the map.
static WZ_DECL_NOINLINE WZ_DECL_COLD void map_HeightClampOffMap(const WorldMapState& mapState, int &x, int &y)
{
	ASSERT(x >= -TILE_UNITS, "map_Height: x value is too small (%d,%d) in %dx%d", map_coord(x), map_coord(y), mapState.width, mapState.height);
	ASSERT(y >= -TILE_UNITS, "map_Height: y value is too small (%d,%d) in %dx%d", map_coord(x), map_coord(y), mapState.width, mapState.height);
	x = MAX(x, 0);
	y = MAX(y, 0);
	ASSERT(x < world_coord(mapState.width) + TILE_UNITS, "map_Height: x value is too big (%d,%d) in %dx%d", map_coord(x), map_coord(y), mapState.width, mapState.height);
	ASSERT(y < world_coord(mapState.height) + TILE_UNITS, "map_Height: y value is too big (%d,%d) in %dx%d", map_coord(x), map_coord(y), mapState.width, mapState.height);
	x = MIN(x, world_coord(mapState.width) - 1);
	y = MIN(y, world_coord(mapState.height) - 1);
}

/// The max height of the terrain and water at the specified world coordinates
extern int32_t map_Height(const WorldMapState& mapState, int x, int y)
{
	int tileX, tileY;
	int i, j;
	int32_t height[2][2], center;
	int32_t onTileX, onTileY;
	int32_t left, right, middle;
	int32_t onBottom, result;
	int towardsCenter, towardsRight;

	// Off-map coordinates are clamped onto the map (the unsigned compares cover both the negative and the too-big case)
	if (static_cast<uint32_t>(x) >= static_cast<uint32_t>(world_coord(mapState.width))
	    || static_cast<uint32_t>(y) >= static_cast<uint32_t>(world_coord(mapState.height)))
	{
		map_HeightClampOffMap(mapState, x, y);
	}

	// on which tile are these coords?
	tileX = map_coord(x);
	tileY = map_coord(y);

	// where on the tile? (scale to (0,1))
	onTileX = x - world_coord(tileX);
	onTileY = y - world_coord(tileY);

	// get the height for the corners and center
	center = 0;
	for (i = 0; i < 2; i++)
	{
		for (j = 0; j < 2; j++)
		{
			height[i][j] = map_TileHeightSurface(mapState, tileX + i, tileY + j);
			center += height[i][j];
		}
	}
	center /= 4;

	// we have:
	//   x ->
	// y 0,0--D--1,0
	// | |  \    / |
	// V A  centre C
	//   | /     \ |
	//   0,1--B--1,1

	// get heights for left and right corners and the distances
	if (onTileY > onTileX)
	{
		if (onTileY < TILE_UNITS - onTileX)
		{
			// A
			right = height[0][0];
			left  = height[0][1];
			towardsCenter = onTileX;
			towardsRight  = TILE_UNITS - onTileY;
		}
		else
		{
			// B
			right = height[0][1];
			left  = height[1][1];
			towardsCenter = TILE_UNITS - onTileY;
			towardsRight  = TILE_UNITS - onTileX;
		}
	}
	else
	{
		if (onTileX > TILE_UNITS - onTileY)
		{
			// C
			right = height[1][1];
			left  = height[1][0];
			towardsCenter = TILE_UNITS - onTileX;
			towardsRight  = onTileY;
		}
		else
		{
			// D
			right = height[1][0];
			left  = height[0][0];
			towardsCenter = onTileY;
			towardsRight  = onTileX;
		}
	}
	ASSERT(towardsCenter <= TILE_UNITS / 2, "towardsCenter is too high");

	// now we have:
	//    left   m    right
	//         center

	middle = (left + right) / 2;
	onBottom = left * (TILE_UNITS - towardsRight) + right * towardsRight;
	result = onBottom + (center - middle) * towardsCenter * 2;

	return (result + TILE_UNITS / 2) / TILE_UNITS;
}

/* returns true if object is above ground */
bool mapObjIsAboveGround(const SIMPLE_OBJECT *psObj)
{
	// min is used to make sure we don't go over array bounds!
	// TODO Using the corner of the map instead doesn't make sense. Fix this...
	const int mapsize = gameWorld.map.width * gameWorld.map.height - 1;
	const int tileX = map_coord(psObj->pos.x);
	const int tileY = map_coord(psObj->pos.y);
	const int tileYOffset1 = (tileY * gameWorld.map.width);
	const int tileYOffset2 = ((tileY + 1) * gameWorld.map.width);
	const int h1 = gameWorld.map.tiles[MIN(mapsize, tileYOffset1 + tileX)    ].height;
	const int h2 = gameWorld.map.tiles[MIN(mapsize, tileYOffset1 + tileX + 1)].height;
	const int h3 = gameWorld.map.tiles[MIN(mapsize, tileYOffset2 + tileX)    ].height;
	const int h4 = gameWorld.map.tiles[MIN(mapsize, tileYOffset2 + tileX + 1)].height;

	/* trivial test above */
	if (psObj->pos.z > h1 && psObj->pos.z > h2 && psObj->pos.z > h3 && psObj->pos.z > h4)
	{
		return true;
	}

	/* trivial test below */
	if (psObj->pos.z <= h1 && psObj->pos.z <= h2 && psObj->pos.z <= h3 && psObj->pos.z <= h4)
	{
		return false;
	}

	/* exhaustive test */
	return psObj->pos.z > map_Height(gameWorld.map, psObj->pos.x, psObj->pos.y);
}

/* returns the max and min height of a tile by looking at the four corners
   in tile coords */
void getTileMaxMin(const WorldMapState& mapState, int x, int y, int *pMax, int *pMin)
{
	*pMin = INT32_MAX;
	*pMax = INT32_MIN;

	for (int j = 0; j < 2; ++j)
		for (int i = 0; i < 2; ++i)
		{
			int height = map_TileHeight(mapState, x + i, y + j);
			*pMin = std::min(*pMin, height);
			*pMax = std::max(*pMax, height);
		}
}


// -----------------------------------------------------------------------------------
/* This will save out the visibility data */
bool writeVisibilityData(const char *fileName, const WorldMapState& mapState)
{
	unsigned int i;
	VIS_SAVEHEADER fileHeader;

	PHYSFS_file *fileHandle = openSaveFile(fileName);
	if (!fileHandle)
	{
		return false;
	}

	WZ_PHYSFS_SETBUFFER(fileHandle, 4096)//;

	fileHeader.aFileType[0] = 'v';
	fileHeader.aFileType[1] = 'i';
	fileHeader.aFileType[2] = 's';
	fileHeader.aFileType[3] = 'd';

	fileHeader.version = CURRENT_VERSION_NUM;

	// Write out the current file header
	if (WZ_PHYSFS_writeBytes(fileHandle, fileHeader.aFileType, sizeof(fileHeader.aFileType)) != sizeof(fileHeader.aFileType)
	    || !PHYSFS_writeUBE32(fileHandle, fileHeader.version))
	{
		debug(LOG_ERROR, "writeVisibilityData: could not write header to %s; PHYSFS error: %s", fileName, WZ_PHYSFS_getLastError());
		PHYSFS_close(fileHandle);
		return false;
	}

	int planes = (game.maxPlayers + 7) / 8;

	for (unsigned plane = 0; plane < planes; ++plane)
	{
		for (i = 0; i < mapState.width * mapState.height; ++i)
		{
			if (!PHYSFS_writeUBE8(fileHandle, mapState.tiles[i].tileExploredBits >> (plane * 8)))
			{
				debug(LOG_ERROR, "writeVisibilityData: could not write to %s; PHYSFS error: %s", fileName, WZ_PHYSFS_getLastError());
				PHYSFS_close(fileHandle);
				return false;
			}
		}
	}

	// Everything is just fine!
	PHYSFS_close(fileHandle);
	return true;
}

// -----------------------------------------------------------------------------------
/* This will read in the visibility data */
bool readVisibilityData(const char *fileName, WorldMapState& mapState)
{
	VIS_SAVEHEADER fileHeader;
	unsigned int expectedFileSize, fileSize;
	unsigned int i;

	PHYSFS_file *fileHandle = openLoadFile(fileName, false);
	if (!fileHandle)
	{
		// Failure to open the file is no failure to read it
		return true;
	}

	// Read the header from the file
	if (WZ_PHYSFS_readBytes(fileHandle, fileHeader.aFileType, sizeof(fileHeader.aFileType)) != sizeof(fileHeader.aFileType)
	    || !PHYSFS_readUBE32(fileHandle, &fileHeader.version))
	{
		debug(LOG_ERROR, "readVisibilityData: error while reading header from file: %s", WZ_PHYSFS_getLastError());
		PHYSFS_close(fileHandle);
		return false;
	}

	// Check the header to see if we've been given a file of the right type
	if (fileHeader.aFileType[0] != 'v'
	    || fileHeader.aFileType[1] != 'i'
	    || fileHeader.aFileType[2] != 's'
	    || fileHeader.aFileType[3] != 'd')
	{
		debug(LOG_ERROR, "readVisibilityData: Weird file type found? Has header letters - '%c' '%c' '%c' '%c' (should be 'v' 'i' 's' 'd')",
		      fileHeader.aFileType[0],
		      fileHeader.aFileType[1],
		      fileHeader.aFileType[2],
		      fileHeader.aFileType[3]);

		PHYSFS_close(fileHandle);
		return false;
	}

	int planes = (game.maxPlayers + 7) / 8;

	// Validate the filesize
	expectedFileSize = sizeof(fileHeader.aFileType) + sizeof(fileHeader.version) + mapState.width * mapState.height * planes;
	fileSize = PHYSFS_fileLength(fileHandle);
	if (fileSize != expectedFileSize)
	{
		PHYSFS_close(fileHandle);
		ASSERT(!"readVisibilityData: unexpected filesize", "readVisibilityData: unexpected filesize; should be %u, but is %u", expectedFileSize, fileSize);

		return false;
	}

	// For every tile...
	for (i = 0; i < mapState.width * mapState.height; i++)
	{
		mapState.tiles[i].tileExploredBits = 0;
	}
	for (unsigned plane = 0; plane < planes; ++plane)
	{
		for (i = 0; i < mapState.width * mapState.height; i++)
		{
			/* Get the visibility data */
			uint8_t val = 0;
			if (!PHYSFS_readUBE8(fileHandle, &val))
			{
				debug(LOG_ERROR, "readVisibilityData: could not read from %s; PHYSFS error: %s", fileName, WZ_PHYSFS_getLastError());
				PHYSFS_close(fileHandle);
				return false;
			}
			mapState.tiles[i].tileExploredBits |= val << (plane * 8);
		}
	}

	// Close the file
	PHYSFS_close(fileHandle);

	/* Hopefully everything's just fine by now */
	return true;
}

// Convert a direction into an offset.
// dir 0 => x = 0, y = -1
#define NUM_DIR		8
static const Vector2i aDirOffset[] =
{
	Vector2i(0, 1),
	Vector2i(-1, 1),
	Vector2i(-1, 0),
	Vector2i(-1, -1),
	Vector2i(0, -1),
	Vector2i(1, -1),
	Vector2i(1, 0),
	Vector2i(1, 1),
};

// Flood fill a "continent".
static void mapFloodFill(WorldMapState& mapState, int x, int y, int continent, uint8_t blockedBits, uint16_t MAPTILE::*varContinent)
{
	std::vector<Vector2i> open;
	open.push_back(Vector2i(x, y));
	mapTile(mapState, x, y)->*varContinent = continent;  // Set continent value

	while (!open.empty())
	{
		// Pop the first open node off the list for this iteration
		Vector2i pos = open.back();
		open.pop_back();

		// Add accessible neighbouring tiles to the open list
		for (int i = 0; i < NUM_DIR; ++i)
		{
			// rely on the fact that all border tiles are inaccessible to avoid checking explicitly
			Vector2i npos = pos + aDirOffset[i];

			if (npos.x < 1 || npos.y < 1 || npos.x > mapState.width - 2 || npos.y > mapState.height - 2)
			{
				continue;
			}
			MAPTILE *psTile = mapTile(mapState, npos);

			if (!(blockTile(mapState, npos.x, npos.y, AUX_MAP) & blockedBits) && psTile->*varContinent == 0)
			{
				open.push_back(npos);               // add to open list
				psTile->*varContinent = continent;  // Set continent value
			}
		}
	}
}

void mapFloodFillContinents(WorldMapState& mapState)
{
	int x, y, limitedContinents = 0, hoverContinents = 0;

	/* Clear continents */
	for (y = 0; y < mapState.height; y++)
	{
		for (x = 0; x < mapState.width; x++)
		{
			MAPTILE *psTile = mapTile(mapState, x, y);

			psTile->limitedContinent = 0;
			psTile->hoverContinent = 0;
		}
	}

	/* Iterate over the whole map, looking for unset continents */
	for (y = 1; y < mapState.height - 2; y++)
	{
		for (x = 1; x < mapState.width - 2; x++)
		{
			MAPTILE *psTile = mapTile(mapState, x, y);

			if (psTile->limitedContinent == 0 && !fpathBlockingTileScrollIgnored(mapState, x, y, PROPULSION_TYPE_WHEELED))
			{
				mapFloodFill(mapState, x, y, 1 + limitedContinents++, WATER_BLOCKED | FEATURE_BLOCKED, &MAPTILE::limitedContinent);
			}
			else if (psTile->limitedContinent == 0 && !fpathBlockingTileScrollIgnored(mapState, x, y, PROPULSION_TYPE_PROPELLOR))
			{
				mapFloodFill(mapState, x, y, 1 + limitedContinents++, LAND_BLOCKED | FEATURE_BLOCKED, &MAPTILE::limitedContinent);
			}

			if (psTile->hoverContinent == 0 && !fpathBlockingTileScrollIgnored(mapState, x, y, PROPULSION_TYPE_HOVER))
			{
				mapFloodFill(mapState, x, y, 1 + hoverContinents++, FEATURE_BLOCKED, &MAPTILE::hoverContinent);
			}
		}
	}
	debug(LOG_MAP, "Found %d limited and %d hover continents", limitedContinents, hoverContinents);
}

void tileSetFire(WorldMapState& mapState, int32_t x, int32_t y, uint32_t duration)
{
	// A projectile can hit just off the map
	const int posX = clip<int>(map_coord(x), 0, mapState.width - 1);
	const int posY = clip<int>(map_coord(y), 0, mapState.height - 1);
	MAPTILE *const tile = mapTile(mapState, posX, posY);

	uint16_t currentTime =  gameTime             / GAME_TICKS_PER_UPDATE;
	uint16_t fireEndTime = (gameTime + duration) / GAME_TICKS_PER_UPDATE;
	if (currentTime == fireEndTime)
	{
		return;  // Fire already ended.
	}
	if ((tile->tileInfoBits & BITS_ON_FIRE) != 0 && (uint16_t)(fireEndTime - currentTime) < (uint16_t)(tile->fireEndTime - currentTime))
	{
		return;  // Tile already on fire, and that fire lasts longer.
	}

	// Burn, tile, burn!
	if (mapState.burningTilesValid && (tile->tileInfoBits & BITS_ON_FIRE) == 0)
	{
		mapState.burningTiles.push_back(static_cast<uint32_t>(posX + posY * mapState.width));
	}
	tile->tileInfoBits |= BITS_ON_FIRE;
	tile->fireEndTime = fireEndTime;

	syncDebug("Fire tile{%d, %d} dur%u end%d", posX, posY, duration, fireEndTime);
}

/** Check if tile contained within the given world coordinates is burning. */
bool fireOnLocation(WorldMapState& mapState, unsigned int x, unsigned int y)
{
	const int posX = map_coord(x);
	const int posY = map_coord(y);
	const MAPTILE *psTile = mapTile(mapState, posX, posY);

	ASSERT(psTile, "Checking fire on tile outside the map (%d, %d)", posX, posY);
	return psTile != nullptr && TileIsBurning(psTile);
}

// This function runs in a separate thread!
static int dangerFloodFill(WorldMapState& mapState, int player)
{
	int i;
	Vector2i pos = getPlayerStartPosition(player);
	Vector2i npos(0, 0);
	uint8_t aux, block;
	int x, y;
	bool start = true;	// hack to disregard the blocking status of any building exactly on the starting position

	// Set our danger bits
	for (y = 0; y < mapState.height; y++)
	{
		for (x = 0; x < mapState.width; x++)
		{
			auxSet(mapState, x, y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_DANGER);
			auxClear(mapState, x, y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_TEMPORARY);
		}
	}

	pos.x = map_coord(pos.x);
	pos.y = map_coord(pos.y);
	bucketcounter = 0;

	if (!tileOnMap(mapState, pos.x, pos.y))
	{
		return 0;
	}

	bool tileTaken = false;
	do
	{
		// Add accessible neighbouring tiles to the open list
		for (i = 0; i < NUM_DIR; i++)
		{
			npos.x = pos.x + aDirOffset[i].x;
			npos.y = pos.y + aDirOffset[i].y;
			if (!tileOnMap(mapState, npos.x, npos.y))
			{
				continue;
			}
			aux = auxTile(mapState, npos.x, npos.y, MAX_PLAYERS + AUX_DANGERMAP);
			block = blockTile(mapState, pos.x, pos.y, AUX_DANGERMAP);
			if (!(aux & AUXBITS_TEMPORARY) && !(aux & AUXBITS_THREAT) && (aux & AUXBITS_DANGER))
			{
				// Note that we do not consider water to be a blocker here. This may or may not be a feature...
				if (!(block & FEATURE_BLOCKED) && (!(aux & AUXBITS_NONPASSABLE) || start))
				{
					floodbucket[bucketcounter].x = npos.x;
					floodbucket[bucketcounter].y = npos.y;
					bucketcounter++;
					if (start && !(aux & AUXBITS_NONPASSABLE))
					{
						start = false;
					}
				}
				else
				{
					auxClear(mapState, npos.x, npos.y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_DANGER);
				}
				auxSet(mapState, npos.x, npos.y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_TEMPORARY); // make sure we do not process it more than once
			}
		}

		// Clear danger
		auxClear(mapState, pos.x, pos.y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_DANGER);

		// Pop the last open node off the bucket list for the next iteration
		tileTaken = bucketcounter > 0;
		if (tileTaken)
		{
			bucketcounter--;
			pos.x = floodbucket[bucketcounter].x;
			pos.y = floodbucket[bucketcounter].y;
		}
	}
	while (tileTaken);
	return 0;
}

// This function runs in a separate thread!
static int dangerThreadFunc(WZ_DECL_UNUSED void *data)
{
	while (lastDangerPlayer != -1)
	{
		dangerFloodFill(gameWorld.map, lastDangerPlayer);	// Do the actual work
		wzSemaphorePost(dangerDoneSemaphore);   // Signal that we are done
		wzSemaphoreWait(dangerSemaphore);	// Go to sleep until needed.
	}
	return 0;
}

static inline void threatUpdateTarget(int player, BASE_OBJECT *psObj, bool ground, bool air)
{
	if (psObj->visible[player] || psObj->born == 2)
	{
		for (TILEPOS pos : psObj->watchedTiles)
		{
			if (ground)
			{
				auxSet(gameWorld.map, pos.x, pos.y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_THREAT);	// set ground threat for this tile
			}
			if (air)
			{
				auxSet(gameWorld.map, pos.x, pos.y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_AATHREAT);	// set air threat for this tile
			}
		}
	}
}

static void threatUpdate(GameWorld& world, int player)
{
	int i, weapon, x, y;

	// Step 1: Clear our threat bits
	for (y = 0; y < world.map.height; y++)
	{
		for (x = 0; x < world.map.width; x++)
		{
			auxClear(world.map, x, y, MAX_PLAYERS + AUX_DANGERMAP, AUXBITS_THREAT | AUXBITS_AATHREAT);
		}
	}

	// Step 2: Set threat bits
	for (i = 0; i < MAX_PLAYERS; i++)
	{
		if (aiCheckAlliances(player, i))
		{
			// No need to iterate friendly objects
			continue;
		}

		for (DROID* psDroid : world.objects.droids[i])
		{
			UBYTE mode = 0;

			if (psDroid->droidType == DROID_CONSTRUCT || psDroid->droidType == DROID_CYBORG_CONSTRUCT
			    || psDroid->droidType == DROID_REPAIR || psDroid->droidType == DROID_CYBORG_REPAIR)
			{
				continue;	// hack that really should not be needed, but is -- trucks can SHOOT_ON_GROUND...!
			}
			for (weapon = 0; weapon < psDroid->numWeaps; weapon++)
			{
				mode |= psDroid->getWeaponStats(weapon)->surfaceToAir;
			}
			if (psDroid->droidType == DROID_SENSOR)	// special treatment for sensor turrets, no multiweapon support
			{
				mode |= SHOOT_ON_GROUND;		// assume it only shoots at ground targets for now
			}
			if (mode > 0)
			{
				threatUpdateTarget(player, (BASE_OBJECT *)psDroid, mode & SHOOT_ON_GROUND, mode & SHOOT_IN_AIR);
			}
		}

		for (STRUCTURE* psStruct : world.objects.structures[i])
		{
			UBYTE mode = 0;

			for (weapon = 0; weapon < psStruct->numWeaps; weapon++)
			{
				mode |= psStruct->getWeaponStats(weapon)->surfaceToAir;
			}
			if (psStruct->pStructureType->pSensor && psStruct->pStructureType->pSensor->location == LOC_TURRET)	// special treatment for sensor turrets
			{
				mode |= SHOOT_ON_GROUND;		// assume it only shoots at ground targets for now
			}
			if (mode > 0)
			{
				threatUpdateTarget(player, (BASE_OBJECT *)psStruct, mode & SHOOT_ON_GROUND, mode & SHOOT_IN_AIR);
			}
		}
	}
}

void mapInit(GameWorld& world)
{
	int player;

	free(floodbucket);
	floodbucket = (struct floodtile *)malloc(world.map.width * world.map.height * sizeof(*floodbucket));

	// When restoring from a GameState snapshot the danger-map content + schedule were already applied
	// (mapRestoreDangerMaps, run during the world reconstruction that precedes this call on the cold-load
	// path). Preserve them: skip the all-fresh per-player recompute and the schedule reset, but still
	// (re)start the worker thread. On start the thread re-floods lastDangerPlayer from the restored
	// working THREAT bits + blockMap[AUX_DANGERMAP], reproducing the in-flight DANGER deterministically.
	const bool fromSnapshot = dangerRestoredFromSnapshot;
	dangerRestoredFromSnapshot = false; // consume

	if (!fromSnapshot)
	{
		lastDangerUpdate = 0;
		lastDangerPlayer = -1;
	}

	// Start danger thread (not used for campaign for now - mission map swaps too icky)
	ASSERT(dangerSemaphore == nullptr && dangerThread == nullptr, "Map data not cleaned up before starting!");
	if (game.type == LEVEL_TYPE::SKIRMISH)
	{
		if (!fromSnapshot || lastDangerPlayer < 0)
		{
			for (player = 0; player < MAX_PLAYERS; player++)
			{
				auxMapStore(world.map, player, AUX_DANGERMAP);
				threatUpdate(world, player);
				dangerFloodFill(world.map, player);
				auxMapRestore(world.map, player, AUX_DANGERMAP, AUXBITS_DANGER | AUXBITS_THREAT | AUXBITS_AATHREAT);
			}
			lastDangerPlayer = 0;
			// The danger thread's first flood is for lastDangerPlayer, on the working copy
			auxMapStore(world.map, lastDangerPlayer, AUX_DANGERMAP);
			threatUpdate(world, lastDangerPlayer);
		}
		dangerSemaphore = wzSemaphoreCreate(0);
		dangerDoneSemaphore = wzSemaphoreCreate(0);
		dangerThread = wzThreadCreate(dangerThreadFunc, nullptr, "wzDanger");
		wzThreadStart(dangerThread);
	}
}

void mapUpdate(GameWorld& world)
{
	const uint16_t currentTime = gameTime / GAME_TICKS_PER_UPDATE;
	WorldMapState &mapState = world.map;
	std::vector<uint32_t> &burning = mapState.burningTiles;

	if (!mapState.burningTilesValid)
	{
		// Full scan, which also (re)builds the list of burning tiles.
		burning.clear();
		for (int posY = 0; posY < mapState.height; ++posY)
			for (int posX = 0; posX < mapState.width; ++posX)
			{
				MAPTILE *const tile = mapTile(mapState, posX, posY);

				if ((tile->tileInfoBits & BITS_ON_FIRE) != 0)
				{
					if (tile->fireEndTime == currentTime)
					{
						// Extinguish, tile, extinguish!
						tile->tileInfoBits &= ~BITS_ON_FIRE;

						syncDebug("Extinguished tile{%d, %d}", posX, posY);
					}
					else
					{
						burning.push_back(static_cast<uint32_t>(posX + posY * mapState.width));
					}
				}
			}
		mapState.burningTilesValid = true;
	}
	else if (!burning.empty())
	{
		// Visit the burning tiles in the full scan's row-major order (the extinguish order shows in the sync log),
		// and drop the tiles that no longer burn.
		std::sort(burning.begin(), burning.end());
		burning.erase(std::unique(burning.begin(), burning.end()), burning.end());
		const uint32_t numTiles = static_cast<uint32_t>(mapState.width) * static_cast<uint32_t>(mapState.height);
		size_t kept = 0;
		for (size_t i = 0; i < burning.size(); ++i)
		{
			const uint32_t index = burning[i];
			if (index >= numTiles)
			{
				continue;
			}
			MAPTILE *const tile = &mapState.tiles[index];
			if ((tile->tileInfoBits & BITS_ON_FIRE) == 0)
			{
				continue;
			}
			if (tile->fireEndTime == currentTime)
			{
				// Extinguish, tile, extinguish!
				tile->tileInfoBits &= ~BITS_ON_FIRE;

				syncDebug("Extinguished tile{%d, %d}", (int)(index % (uint32_t)mapState.width), (int)(index / (uint32_t)mapState.width));
				continue;
			}
			burning[kept++] = index;
		}
		burning.resize(kept);
	}

	if (gameTime > lastDangerUpdate + GAME_TICKS_FOR_DANGER && game.type == LEVEL_TYPE::SKIRMISH)
	{
		syncDebug("Do danger maps.");
		lastDangerUpdate = gameTime;

		// Lock if previous job not done yet
		wzSemaphoreWait(dangerDoneSemaphore);

		auxMapRestore(world.map, lastDangerPlayer, AUX_DANGERMAP, AUXBITS_THREAT | AUXBITS_AATHREAT | AUXBITS_DANGER);
		lastDangerPlayer = (lastDangerPlayer + 1) % game.maxPlayers;
		auxMapStore(world.map, lastDangerPlayer, AUX_DANGERMAP);
		threatUpdate(world, lastDangerPlayer);
		wzSemaphorePost(dangerSemaphore);
	}
}
