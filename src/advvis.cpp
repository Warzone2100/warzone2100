/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
 * @file advvis.c
 *
 * Makes smooth transitions for terrain visibility.
 */

#include "lib/framework/frame.h"

#include "advvis.h"
#include "lib/framework/profiling.h"
#include "map.h"
#include "game_world.h"

#include <algorithm>
#include <vector>

// ------------------------------------------------------------------------------------
#define FADE_IN_TIME	(GAME_TICKS_PER_SEC/10)
#define	START_DIVIDE	(8)
#define MIN_ILLUM       (45.0f)

/// Whether unexplored tiles should be shown as just darker fog. Left here as a future option
/// for scripts, since campaign may still want total darkness on unexplored tiles.
static bool bRevealActive = true;

// For display only (*NOT* for use in game state calculations)
inline float getTileIllumination(const MAPTILE *psTile)
{
	return psTile->ambientOcclusion; // sunlight is handled by shaders so only AO needed for lightmap
}

// ------------------------------------------------------------------------------------
/// The inputs of the tiles' target brightness, apart from the tiles (which should only change with a game update)
struct TileLevelInputs
{
	const MAPTILE *tiles = nullptr;
	int len = 0;
	UDWORD time = 0;
	unsigned player = 0;
	bool seesAll = false;
	PlayerMask alliance = 0;
	PlayerMask uplinks = 0;

	bool operator==(const TileLevelInputs &other) const
	{
		return tiles == other.tiles && len == other.len && time == other.time && player == other.player
		       && seesAll == other.seesAll && alliance == other.alliance && uplinks == other.uplinks;
	}
};

/// Returns whether the tile is still fading
static inline bool updateTileLevel(MAPTILE *psTile, const TileLevelInputs &inputs, PlayerMask playermask, float increment)
{
	float maxLevel = getTileIllumination(psTile);

	if (psTile->level > MIN_ILLUM || psTile->tileExploredBits & playermask)	// seen
	{
		// If we are not omniscient, and we are not seeing the tile, and none of our allies see the tile...
		if (!inputs.seesAll && !(inputs.alliance & (inputs.uplinks | psTile->sensorBits)))
		{
			maxLevel /= 2;
		}
		if (psTile->level > maxLevel)
		{
			psTile->level = MAX(psTile->level - increment, maxLevel);
		}
		else if (psTile->level < maxLevel)
		{
			psTile->level = MIN(psTile->level + increment, maxLevel);
		}
		return psTile->level != maxLevel;
	}
	return false;
}

void	avUpdateTiles(WorldMapState& mapState)
{
	WZ_PROFILE_SCOPE(avUpdateTiles);
	static TileLevelInputs lastInputs;
	static std::vector<uint32_t> fadingTiles;

	const float increment = graphicsTimeAdjustedIncrement(FADE_IN_TIME);	// call once per frame
	const PlayerMask playermask = 1 << selectedPlayer;

	TileLevelInputs inputs;
	inputs.tiles = mapState.tiles.get();
	inputs.len = mapState.height * mapState.width;
	inputs.time = gameTime;
	inputs.player = selectedPlayer;
	inputs.seesAll = godMode;
	inputs.alliance = (selectedPlayer < MAX_PLAYER_SLOTS) ? alliancebits[selectedPlayer] : 0;
	inputs.uplinks = satuplinkbits;

	if (inputs == lastInputs)
	{
		fadingTiles.erase(std::remove_if(fadingTiles.begin(), fadingTiles.end(), [&](uint32_t tile) {
			return !updateTileLevel(&mapState.tiles[tile], inputs, playermask, increment);
		}), fadingTiles.end());
		return;
	}
	lastInputs = inputs;

	/* Go through the tiles */
	fadingTiles.clear();
	for (int i = 0; i < inputs.len; i++)
	{
		if (updateTileLevel(&mapState.tiles[i], inputs, playermask, increment))
		{
			fadingTiles.push_back(static_cast<uint32_t>(i));
		}
	}
}

// ------------------------------------------------------------------------------------
UDWORD	avGetObjLightLevel(BASE_OBJECT const *psObj, UDWORD origLevel)
{
	float div = (float)psObj->visibleForLocalDisplay() / 255.f;
	unsigned int lowest = origLevel / START_DIVIDE;
	unsigned int newLevel = static_cast<unsigned int>(div * origLevel);

	if (newLevel < lowest)
	{
		newLevel = lowest;
	}

	return newLevel;
}

// ------------------------------------------------------------------------------------
bool	getRevealStatus()
{
	return bRevealActive;
}

// ------------------------------------------------------------------------------------
void	setRevealStatus(bool val)
{
	debug(LOG_FOG, "avSetRevealStatus: Setting reveal to %s", val ? "ON" : "OFF");
	bRevealActive = val;
}

// ------------------------------------------------------------------------------------
void	preProcessVisibility(WorldMapState& mapState)
{
	for (int i = 0; i < mapState.width; i++)
	{
		for (int j = 0; j < mapState.height; j++)
		{
			MAPTILE *psTile = mapTile(mapState, i, j);
			psTile->level = bRevealActive ? MIN(MIN_ILLUM, getTileIllumination(psTile) / 4.0f) : 0;

			if (TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(psTile))
			{
				psTile->level = getTileIllumination(psTile);
			}
		}
	}
}
// ------------------------------------------------------------------------------------
