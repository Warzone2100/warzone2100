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
#include <string.h>
#include <cstdlib>

#include "lib/framework/frame.h"
#include "lib/framework/fixedpoint.h"
#include "lib/framework/math_ext.h"
#include "lib/ivis_opengl/pieblitfunc.h"
// FIXME Direct iVis implementation include!
#include "lib/ivis_opengl/piematrix.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/piefunc.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/sound/audio.h"
#include "lib/sound/audio_id.h"
#include "lib/gamelib/gtime.h"
#include "advvis.h"
#include "objects.h"
#include "display3d.h"
#include "map.h"
#include "component.h"
#include "console.h"
#include "radar.h"
#include "mapdisplay.h"
#include "hci.h"
#include "geometry.h"
#include "intimage.h"
#include "loop.h"
#include "warcam.h"
#include "display.h"
#include "mission.h"
#include "campaigninfo.h"
#include "multiplay.h"
#include "intdisplay.h"
#include "texture.h"
#include "warzoneconfig.h"
#include "order.h"
#include "cameratrace.h"
#include "display3d_render_graph.h"
#include "hud/hudskin.h"
#include "hud/hudlayout.h"
#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#define HIT_NOTIFICATION	(GAME_TICKS_PER_SEC * 2)
#define RADAR_FRAME_SKIP	10

static void applyMinimapOverlay();

bool bEnemyAllyRadarColor = false;     			/**< Enemy/ally radar color. */
RADAR_DRAW_MODE	radarDrawMode = RADAR_MODE_DEFAULT;	/**< Current mini-map mode. */
bool rotateRadar = true; ///< Rotate the radar?
bool radarRotationArrow = true; ///< display arrow when radar rotation enabled?

static PIELIGHT		colRadarAlly, colRadarMe, colRadarEnemy;
static PIELIGHT		tileColours[MAX_TILES];
static iV_Image		radarBitmap;
static UDWORD		*radarOverlayBuffer = nullptr;
static Vector3i		playerpos = {0, 0, 0};

class RadarWidget : public WIDGET {
public:
	RadarWidget();

protected:
	void display(int xOffset, int yOffset) override;
	bool hitTest(int x, int y) const override;
	void clicked(W_CONTEXT *, WIDGET_KEY = WKEY_PRIMARY) override;
	void released(W_CONTEXT *, WIDGET_KEY = WKEY_PRIMARY) override;
	void highlight(W_CONTEXT *) override;
	void highlightLost() override;
	bool capturesMouseDrag(WIDGET_KEY) override;
	void mouseDragged(WIDGET_KEY, W_CONTEXT *start, W_CONTEXT *current) override;

public:
	bool hasHighlight() const { return m_hasHighlight; }
	bool isRadarDragging() const { return m_handlingDrag; }

private:
	std::array<optional<Vector2i>, 3> m_clickPosition;
	bool m_hasHighlight = false;
	bool m_handlingDrag = false;
};

static std::shared_ptr<RadarWidget> pRadarWidget;

PIELIGHT clanColours[] =
{
	// see frontend2.png for team color order.
	// [r,g,b,a]
	{{0, 255, 0, 255}},		// green  Player 0
	{{255, 192, 40, 255}},          // orange Player 1
	{{255, 255, 255, 255}},	// grey   Player 2
	{{0, 0, 0, 255}},			// black  Player 3
	{{255, 0, 0, 255}},		// red    Player 4
	{{20, 20, 255, 255}},		// blue   Player 5
	{{255, 0, 192, 255}},           // pink   Player 6
	{{0, 255, 255, 255}},		// cyan   Player 7
	{{255, 255, 0, 255}},           // yellow Player 8
	{{144, 0, 255, 255}},           // purple Player 9
	{{200, 255, 255, 255}},         // white  Player A (Should be brighter than grey, but grey is already maximum.)
	{{128, 128, 255, 255}},         // bright blue Player B
	{{128, 255, 128, 255}},         // neon green  Player C
	{{128, 0, 0, 255}},             // infrared    Player D
	{{64, 0, 128, 255}},            // ultraviolet Player E
	{{128, 128, 0, 255}},           // brown       Player F
};

static PIELIGHT flashColours[] =
{
	//right now the flash color is all bright red
	{{254, 37, 37, 200}},	// Player 0
	{{254, 37, 37, 200}},	// Player 1
	{{254, 37, 37, 200}},	// Player 2
	{{254, 37, 37, 200}},	// Player 3
	{{254, 37, 37, 200}},	// Player 4  (notice, brighter red)
	{{254, 37, 37, 200}},	// Player 5
	{{254, 37, 37, 200}},	// Player 6
	{{254, 37, 37, 200}},   // Player 7
	{{254, 37, 37, 200}},   // Player 8
	{{254, 37, 37, 200}},   // Player 9
	{{254, 37, 37, 200}},   // Player A
	{{254, 37, 37, 200}},   // Player B
	{{254, 37, 37, 200}},   // Player C
	{{254, 37, 37, 200}},   // Player D
	{{254, 37, 37, 200}},   // Player E
	{{254, 37, 37, 200}},   // Player F
};

STATIC_ASSERT(ARRAY_SIZE(clanColours) == ARRAY_SIZE(flashColours));

static inline size_t radarColourIndex(unsigned colour)
{
	return colour < ARRAY_SIZE(clanColours) ? colour : 0;
}

PIELIGHT radarClanColour(unsigned colour)
{
	return clanColours[radarColourIndex(colour)];
}

static size_t radarWidth, radarHeight, radarTexWidth, radarTexHeight;
static SDWORD radarCenterX, radarCenterY;
static uint8_t RadarZoom;
static float RadarZoomMultiplier = 1.0f;
static size_t radarBufferSize = 0;
static int frameSkip = 0;
static UDWORD lastBlink = 0;
static const UDWORD BLINK_INTERVAL = GAME_TICKS_PER_SEC / 1;
static const UDWORD BLINK_HALF_INTERVAL = BLINK_INTERVAL / 2;
static const float OVERLAY_OPACITY = 0.5f;

// taken from https://en.wikipedia.org/wiki/Alpha_compositing
PIELIGHT inline mix(PIELIGHT over, PIELIGHT base)
{
	float overAlpha = over.byte.a / 255.0f;
	float overRed = over.byte.r / 255.0f;
	float overGreen = over.byte.g / 255.0f;
	float overBlue = over.byte.b / 255.0f;

	float baseAlpha = base.byte.a / 255.0f;
	float baseRed = base.byte.r / 255.0f;
	float baseGreen = base.byte.g / 255.0f;
	float baseBlue = base.byte.b / 255.0f;

	float newAlpha = overAlpha + baseAlpha * (1 - overAlpha);
	float newRed = (overRed * overAlpha + baseRed * baseAlpha * (1 - overAlpha)) / newAlpha;
	float newGreen = (overGreen * overAlpha + baseGreen * baseAlpha * (1 - overAlpha)) / newAlpha;
	float newBlue = (overBlue * overAlpha + baseBlue * baseAlpha * (1 - overAlpha)) / newAlpha;

	UBYTE returnAlpha = static_cast<UBYTE>(clip<int>(static_cast<int>(newAlpha * 255.0f), 0, 255));
	UBYTE returnRed = static_cast<UBYTE>(clip<int>(static_cast<int>(newRed * 255.0f), 0, 255));
	UBYTE returnGreen = static_cast<UBYTE>(clip<int>(static_cast<int>(newGreen * 255.0f), 0, 255));
	UBYTE returnBlue = static_cast<UBYTE>(clip<int>(static_cast<int>(newBlue * 255.0f), 0, 255));

	return { {returnRed, returnGreen, returnBlue, returnAlpha} };
}

PIELIGHT inline PLfromUDWORD(UDWORD value)
{
	PIELIGHT retColor = { {
		static_cast<UBYTE>((value & 0x000000FF) >> 0),
		static_cast<UBYTE>((value & 0x0000FF00) >> 8),
		static_cast<UBYTE>((value & 0x00FF0000) >> 16),
		static_cast<UBYTE>((value & 0xFF000000) >> 24),
	} };
	return retColor;
}

PIELIGHT inline applyAlpha(PIELIGHT color, float alpha)
{
	PIELIGHT ret = color;
	ret.byte.a = static_cast<uint8_t>(ret.byte.a * alpha);
	return ret;
}

static void DrawRadarTiles(WorldMapState& mapState);
static void DrawRadarObjects(GameWorld& world);
static void DrawRadarExtras(const glm::mat4 &modelViewProjectionMatrix, bool frame);
static void DrawNorth(const glm::mat4 &modelViewProjectionMatrix);
static void setViewingWindow(const WorldMapState& mapState);

static void radarSize(int ZoomLevel)
{
	float zoom = static_cast<float>(ZoomLevel) * RadarZoomMultiplier / 16.0f;
	radarWidth = static_cast<size_t>(radarTexWidth * zoom);
	radarHeight = static_cast<size_t>(radarTexHeight * zoom);
	// (the Compact layout caps it)
	const size_t maxSize = hudRadarMaxSize();
	const size_t largest = std::max(radarWidth, radarHeight);
	if (maxSize > 0 && largest > maxSize)
	{
		radarWidth = radarWidth * maxSize / largest;
		radarHeight = radarHeight * maxSize / largest;
	}
	if (rotateRadar)
	{
		radarCenterX = pie_GetVideoBufferWidth() - SAFE_RIGHT - BASE_GAP * 4 - static_cast<int>(MAX(radarHeight, radarWidth)) / 2;
		radarCenterY = pie_GetVideoBufferHeight() - SAFE_BOTTOM - BASE_GAP * 4 - static_cast<int>(MAX(radarWidth, radarHeight)) / 2;
	}
	else
	{
		radarCenterX = pie_GetVideoBufferWidth() - SAFE_RIGHT - BASE_GAP * 4 - static_cast<int>(radarWidth) / 2;
		radarCenterY = pie_GetVideoBufferHeight() - SAFE_BOTTOM - BASE_GAP * 4 - static_cast<int>(radarHeight) / 2;
	}
	debug(LOG_WZ, "radar=(%u,%u) tex=(%zu,%zu) size=(%zu,%zu)", radarCenterX, radarCenterY, radarTexWidth, radarTexHeight, radarWidth, radarHeight);

	if (pRadarWidget)
	{
		auto radarDiag = static_cast<size_t>(ceil(sqrt(double((radarWidth + 1) * (radarWidth + 1)) + double((radarHeight + 1) * (radarHeight + 1)))));
		int radarX0 = radarCenterX - (radarDiag / 2);
		int radarY0 = radarCenterY - (radarDiag / 2);
		pRadarWidget->setGeometry(radarX0, radarY0, radarDiag, radarDiag);
	}
}

void radarInitVars()
{
	radarTexWidth = 0;
	radarTexHeight = 0;
	RadarZoom = war_GetRadarZoom();
	debug(LOG_WZ, "Resetting radar zoom to %u", RadarZoom);
	radarSize(RadarZoom);
	playerpos = Vector3i(-1, -1, -1);
	frameSkip = 0;
}

bool InitRadar()
{
	// Ally/enemy/me colors
	colRadarAlly = WZCOL_YELLOW;
	colRadarEnemy = WZCOL_RED;
	colRadarMe = WZCOL_WHITE;
	if (!pRadarWidget)
	{
		pRadarWidget = std::make_shared<RadarWidget>();
	}
	return true;
}

static bool radarFitsScrollLimits(const WorldMapState& mapState)
{
	return radarTexWidth == static_cast<size_t>(std::abs(mapState.scroll.maxX - mapState.scroll.minX))
	       && radarTexHeight == static_cast<size_t>(std::abs(mapState.scroll.maxY - mapState.scroll.minY));
}

bool resizeRadar(const WorldMapState& mapState)
{
	radarBitmap.clear();
	if (radarOverlayBuffer)
	{
		free(radarOverlayBuffer);
	}
	radarTexWidth = static_cast<size_t>(std::abs(mapState.scroll.maxX - mapState.scroll.minX));
	radarTexHeight = static_cast<size_t>(std::abs(mapState.scroll.maxY - mapState.scroll.minY));
	radarBufferSize = radarTexWidth * radarTexHeight * sizeof(UDWORD);
	radarBitmap.allocate(radarTexWidth, radarTexHeight, 4, true);
	radarOverlayBuffer = (uint32_t*)malloc(radarBufferSize);
	memset(radarOverlayBuffer, 0, radarBufferSize);
	frameSkip = 0;
	if (rotateRadar)
	{
		RadarZoomMultiplier = (float)std::max(RADWIDTH, RADHEIGHT) / std::max<size_t>({radarTexWidth, radarTexHeight, 1});
	}
	else
	{
		RadarZoomMultiplier = 1.0f;
	}
	debug(LOG_WZ, "Setting radar zoom to %u", RadarZoom);
	radarSize(RadarZoom);
	pie_SetRadar(-static_cast<float>(radarWidth) / 2.0f - 1, -static_cast<float>(radarHeight) / 2.0f - 1, static_cast<float>(radarWidth), static_cast<float>(radarHeight), radarTexWidth, radarTexHeight);

	return true;
}

bool ShutdownRadar()
{
	radarBitmap.clear();
	free(radarOverlayBuffer);
	radarOverlayBuffer = nullptr;
	frameSkip = 0;
	if (pRadarWidget)
	{
		psWScreen->psForm->detach(pRadarWidget);
		pRadarWidget.reset();
	}
	return true;
}

void SetRadarZoom(const WorldMapState& mapState, uint8_t ZoomLevel)
{
	if (ZoomLevel > MAX_RADARZOOM)
	{
		ZoomLevel = MAX_RADARZOOM;
	}
	if (ZoomLevel < MIN_RADARZOOM)
	{
		ZoomLevel = MIN_RADARZOOM;
	}
	debug(LOG_WZ, "Setting radar zoom to %u from %u", ZoomLevel, RadarZoom);
	RadarZoom = ZoomLevel;
	radarSize(RadarZoom);
	frameSkip = 0;
	resizeRadar(mapState);
}

uint8_t GetRadarZoom()
{
	return RadarZoom;
}

/** Calculate the radar pixel sizes. Returns pixels per tile. */
static void CalcRadarPixelSize(float *SizeH, float *SizeV)
{
	*SizeH = (float)radarHeight / std::max<size_t>(radarTexHeight, 1);
	*SizeV = (float)radarWidth / std::max<size_t>(radarTexWidth, 1);
}

/** Given a position within the radar, return a world coordinate. */
void CalcRadarPosition(const WorldMapState& mapState, int mX, int mY, int *PosX, int *PosY)
{
	int		sPosX, sPosY;
	float		pixSizeH, pixSizeV;

	Vector2f pos;
	pos.x = mX - radarCenterX;
	pos.y = mY - radarCenterY;
	if (rotateRadar)
	{
		pos = Vector2f_Rotate2f(pos, -playerPos.r.y);
	}
	pos.x += radarWidth / 2.0f;
	pos.y += radarHeight / 2.0f;

	CalcRadarPixelSize(&pixSizeH, &pixSizeV);
	sPosX = static_cast<int>(pos.x / pixSizeH);	// adjust for pixel size
	sPosY = static_cast<int>(pos.y / pixSizeV);
	sPosX += mapState.scroll.minX;		// adjust for scroll limits
	sPosY += mapState.scroll.minY;

#if REALLY_DEBUG_RADAR
	debug(LOG_ERROR, "m=(%d,%d) radar=(%d,%d) pos(%d,%d), scroll=(%u-%u,%u-%u) sPos=(%d,%d), pixSize=(%f,%f)",
	      mX, mY, radarX, radarY, posX, posY, mapState.scroll.minX, mapState.scroll.maxX, mapState.scroll.minY, mapState.scroll.maxY, sPosX, sPosY, pixSizeH, pixSizeV);
#endif

	// old safety code -- still necessary?
	sPosX = clip<int>(sPosX, mapState.scroll.minX, mapState.scroll.maxX -1);
	sPosY = clip<int>(sPosY, mapState.scroll.minY, mapState.scroll.maxY -1);

	*PosX = sPosX;
	*PosY = sPosY;
}

void drawRadar(GameWorld& world)
{
	float	pixSizeH, pixSizeV;

	if (!radarFitsScrollLimits(world.map))
	{
		debug(LOG_WZ, "Resizing the radar to the scroll limits (%d, %d) - (%d, %d)", world.map.scroll.minX, world.map.scroll.minY, world.map.scroll.maxX, world.map.scroll.maxY);
		resizeRadar(world.map);
	}

	CalcRadarPixelSize(&pixSizeH, &pixSizeV);

	ASSERT_OR_RETURN(, radarBitmap.bmp_w(), "No radar buffer allocated");
	ASSERT_OR_RETURN(, radarOverlayBuffer, "No radar buffer allocated");

	setViewingWindow(world.map);
	playerpos = playerPos.p; // cache position

	if (frameSkip <= 0)
	{
		DrawRadarTiles(world.map);
		DrawRadarObjects(world);
		applyMinimapOverlay();
		pie_DownLoadRadar(radarBitmap);
		frameSkip = RADAR_FRAME_SKIP;
		camtrace::markRadarRedraw();
	}
	frameSkip--;
	glm::mat4 radarMatrix = glm::translate(glm::vec3(radarCenterX, radarCenterY, 0));
	glm::mat4 orthoMatrix = glm::ortho(0.f, static_cast<float>(pie_GetVideoBufferWidth()), static_cast<float>(pie_GetVideoBufferHeight()), 0.f);
	if (rotateRadar)
	{
		// rotate the map
		radarMatrix *= glm::rotate(UNDEG(playerPos.r.y), glm::vec3(0.f, 0.f, 1.f));
	}
	// (The map is drawn from 0, 0 to its size in this space)
	const glm::mat4 mapSpace = orthoMatrix * radarMatrix * glm::translate(glm::vec3(-static_cast<float>(radarWidth) / 2.f - 1.f, -static_cast<float>(radarHeight) / 2.f - 1.f, 0.f));
	const bool northArrow = rotateRadar && radarRotationArrow;
	const bool skinFrame = currentHudSkin().drawRadarFrame(mapSpace, static_cast<float>(radarWidth), static_cast<float>(radarHeight), northArrow);
	if (northArrow && !skinFrame)
	{
		DrawNorth(orthoMatrix * radarMatrix);
	}

	pie_RenderRadar(orthoMatrix * radarMatrix);
	DrawRadarExtras(mapSpace, !skinFrame);
	drawRadarBlips(static_cast<int>(-static_cast<int>(radarWidth) / 2.f - 1), static_cast<int>(-static_cast<int>(radarHeight) / 2.f - 1), pixSizeH, pixSizeV, orthoMatrix * radarMatrix);
}

static void DrawNorth(const glm::mat4 &modelViewProjectionMatrix)
{
	iV_DrawImage(IntImages, RADAR_NORTH, static_cast<int>(-((radarWidth / 2.f) + iV_GetImageWidth(IntImages, RADAR_NORTH) + 1)), static_cast<int>(-(radarHeight / 2.f)), modelViewProjectionMatrix);
}

static PIELIGHT inline appliedRadarColour(RADAR_DRAW_MODE drawMode, MAPTILE *WTile)
{
	PIELIGHT WScr = WZCOL_BLACK;	// squelch warning

	// draw radar on/off feature
	if (!getRevealStatus() && !TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(WTile))
	{
		return WZCOL_TRANSPARENT_BOX;
	}

	switch (drawMode)
	{
	case RADAR_MODE_TERRAIN:
		{
			// draw radar terrain on/off feature
			PIELIGHT col = tileColours[TileNumber_tile(WTile->texture)];

			col.byte.r = static_cast<uint8_t>(sqrtf(col.byte.r * WTile->illumination));
			col.byte.b = static_cast<uint8_t>(sqrtf(col.byte.b * WTile->illumination));
			col.byte.g = static_cast<uint8_t>(sqrtf(col.byte.g * WTile->illumination));
			if (terrainType(WTile) == TER_CLIFFFACE)
			{
				col.byte.r /= 2;
				col.byte.g /= 2;
				col.byte.b /= 2;
			}
			if (!hasSensorOnTile(WTile, selectedPlayer))
			{
				col.byte.r = col.byte.r * 2 / 3;
				col.byte.g = col.byte.g * 2 / 3;
				col.byte.b = col.byte.b * 2 / 3;
			}
			if (!TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(WTile))
			{
				col.byte.r /= 2;
				col.byte.g /= 2;
				col.byte.b /= 2;
			}
			WScr = col;
		}
		break;
	case RADAR_MODE_COMBINED:
		{
			// draw radar terrain on/off feature
			PIELIGHT col = tileColours[TileNumber_tile(WTile->texture)];

			col.byte.r = static_cast<uint8_t>(sqrtf(col.byte.r * (WTile->illumination + WTile->height / ELEVATION_SCALE) / 2));
			col.byte.b = static_cast<uint8_t>(sqrtf(col.byte.b * (WTile->illumination + WTile->height / ELEVATION_SCALE) / 2));
			col.byte.g = static_cast<uint8_t>(sqrtf(col.byte.g * (WTile->illumination + WTile->height / ELEVATION_SCALE) / 2));
			if (terrainType(WTile) == TER_CLIFFFACE)
			{
				col.byte.r /= 2;
				col.byte.g /= 2;
				col.byte.b /= 2;
			}
			if (!hasSensorOnTile(WTile, selectedPlayer))
			{
				col.byte.r = col.byte.r * 2 / 3;
				col.byte.g = col.byte.g * 2 / 3;
				col.byte.b = col.byte.b * 2 / 3;
			}
			if (!TEST_TILE_VISIBLE_TO_SELECTEDPLAYER(WTile))
			{
				col.byte.r /= 2;
				col.byte.g /= 2;
				col.byte.b /= 2;
			}
			WScr = col;
		}
		break;
	case RADAR_MODE_HEIGHT_MAP:
		{
			WScr.byte.r = WScr.byte.g = WScr.byte.b = WTile->height / ELEVATION_SCALE;
		}
		break;
	case RADAR_MODE_NO_TERRAIN:
		{
			WScr = WZCOL_RADAR_BACKGROUND;
		}
		break;
	case NUM_RADAR_MODES:
		{
			assert(false);
		}
		break;
	}
	return WScr;
}

/** Draw the map tiles on the radar. */
static void DrawRadarTiles(WorldMapState& mapState)
{
	SDWORD	x, y;
	size_t radarBufferSize2 = radarBitmap.size_in_bytes();
	unsigned char* pRaderBuffer = radarBitmap.bmp_w();

	for (x = mapState.scroll.minX; x < mapState.scroll.maxX; x++)
	{
		for (y = mapState.scroll.minY; y < mapState.scroll.maxY; y++)
		{
			MAPTILE	*psTile = mapTile(mapState, x, y);
			size_t pixelStartPos = (radarTexWidth * (y - mapState.scroll.minY) + (x - mapState.scroll.minX)) * 4;

			ASSERT_OR_RETURN(, pixelStartPos + 4 <= radarBufferSize2, "Buffer overrun");
			if (y == mapState.scroll.minY || x == mapState.scroll.minX || y == mapState.scroll.maxY - 1 || x == mapState.scroll.maxX - 1)
			{
				pRaderBuffer[pixelStartPos] = WZCOL_BLACK.byte.r;
				pRaderBuffer[pixelStartPos + 1] = WZCOL_BLACK.byte.g;
				pRaderBuffer[pixelStartPos + 2] = WZCOL_BLACK.byte.b;
				pRaderBuffer[pixelStartPos + 3] = WZCOL_BLACK.byte.a;
				continue;
			}
			auto radarColor = appliedRadarColour(radarDrawMode, psTile);
			pRaderBuffer[pixelStartPos] = radarColor.byte.r;
			pRaderBuffer[pixelStartPos + 1] = radarColor.byte.g;
			pRaderBuffer[pixelStartPos + 2] = radarColor.byte.b;
			pRaderBuffer[pixelStartPos + 3] = radarColor.byte.a;
		}
	}
}

/** Draw the droids and structure positions on the radar. */
static void DrawRadarObjects(GameWorld& world)
{
	UBYTE				clan;
	PIELIGHT			playerCol;
	PIELIGHT			flashCol;
	memset(radarOverlayBuffer, 0, radarBufferSize);
	bool blinkState = (gameTime - lastBlink) / BLINK_HALF_INTERVAL;

	/* Show droids on map - go through all players */
	for (clan = 0; clan < MAX_PLAYERS; clan++)
	{
		//see if have to draw enemy/ally color
		if (bEnemyAllyRadarColor)
		{
			if (clan == selectedPlayer)
			{
				playerCol = colRadarMe;
			}
			else
			{
				playerCol = (selectedPlayer < MAX_PLAYERS && aiCheckAlliances(selectedPlayer, clan) ? colRadarAlly : colRadarEnemy);
			}
		}
		else
		{
			//original 8-color mode
			STATIC_ASSERT(MAX_PLAYERS <= ARRAY_SIZE(clanColours));
			playerCol = clanColours[radarColourIndex(getPlayerColour(clan))];
		}

		STATIC_ASSERT(MAX_PLAYERS <= ARRAY_SIZE(flashColours));
		flashCol = flashColours[radarColourIndex(getPlayerColour(clan))];

		/* Go through all droids */
		for (const DROID* psDroid : world.objects.droids[clan])
		{
			if (psDroid->pos.x < world_coord(world.map.scroll.minX) || psDroid->pos.y < world_coord(world.map.scroll.minY)
			    || psDroid->pos.x >= world_coord(world.map.scroll.maxX) || psDroid->pos.y >= world_coord(world.map.scroll.maxY))
			{
				continue;
			}
			if (psDroid->visibleForLocalDisplay()
			    || (bMultiPlayer && alliancesSharedVision(game.alliance)
					&& selectedPlayer < MAX_PLAYERS && aiCheckAlliances(selectedPlayer, psDroid->player)))
			{
				int	x = psDroid->pos.x / TILE_UNITS;
				int	y = psDroid->pos.y / TILE_UNITS;
				size_t	pos = (x - world.map.scroll.minX) + (y - world.map.scroll.minY) * radarTexWidth;

				ASSERT_OR_RETURN(, pos < radarBufferSize / sizeof(*radarOverlayBuffer), "Buffer overrun");
				if (clan == selectedPlayer && gameTime > HIT_NOTIFICATION && gameTime - psDroid->timeLastHit < HIT_NOTIFICATION)
				{
					if (psDroid->selected && !blinkState)
						radarOverlayBuffer[pos] = applyAlpha(flashCol, OVERLAY_OPACITY).rgba();
					else
						radarOverlayBuffer[pos] = flashCol.rgba();
				}
				else
				{
					if (psDroid->selected && !blinkState)
						radarOverlayBuffer[pos] = applyAlpha(playerCol, OVERLAY_OPACITY).rgba();
					else
						radarOverlayBuffer[pos] = playerCol.rgba();
				}
			}
		}
	}

	/* Do the same for structures */
	for (SDWORD x = world.map.scroll.minX; x < world.map.scroll.maxX; x++)
	{
		for (SDWORD y = world.map.scroll.minY; y < world.map.scroll.maxY; y++)
		{
			MAPTILE		*psTile = mapTile(world.map, x, y);
			STRUCTURE	*psStruct;
			size_t		pos = (x - world.map.scroll.minX) + (y - world.map.scroll.minY) * radarTexWidth;

			ASSERT_OR_RETURN(, pos < radarBufferSize / sizeof(*radarOverlayBuffer), "Buffer overrun");
			if (!TileHasStructure(psTile))
			{
				continue;
			}
			psStruct = (STRUCTURE *)psTile->psObject;
			clan = psStruct->player;

			//see if have to draw enemy/ally color
			if (bEnemyAllyRadarColor)
			{
				if (clan == selectedPlayer)
				{
					playerCol = colRadarMe;
				}
				else
				{
					playerCol = (selectedPlayer < MAX_PLAYERS && aiCheckAlliances(selectedPlayer, clan) ? colRadarAlly : colRadarEnemy);
				}
			}
			else
			{
				//original 8-color mode
				playerCol = clanColours[radarColourIndex(getPlayerColour(clan))];
			}
			flashCol = flashColours[radarColourIndex(getPlayerColour(clan))];

			if (psStruct->visibleForLocalDisplay()
			    || (bMultiPlayer && alliancesSharedVision(game.alliance)
			        && selectedPlayer < MAX_PLAYERS && aiCheckAlliances(selectedPlayer, psStruct->player)))
			{
				if (clan == selectedPlayer && gameTime > HIT_NOTIFICATION && gameTime - psStruct->timeLastHit < HIT_NOTIFICATION)
				{
					if (psStruct->player == selectedPlayer && psStruct->selected && !blinkState)
						radarOverlayBuffer[pos] = applyAlpha(flashCol, OVERLAY_OPACITY).rgba();
					else
						radarOverlayBuffer[pos] = flashCol.rgba();
				}
				else
				{
					if (psStruct->player == selectedPlayer && psStruct->selected && !blinkState)
						radarOverlayBuffer[pos] = applyAlpha(playerCol, OVERLAY_OPACITY).rgba();
					else
						radarOverlayBuffer[pos] = playerCol.rgba();
				}
			}
		}
	}
	if (gameTime - lastBlink >= BLINK_INTERVAL)
		lastBlink = gameTime;
}

static void applyMinimapOverlay()
{
	size_t radarTexCount = radarTexWidth * radarTexHeight;
	size_t radarBufferSize2 = radarBitmap.size_in_bytes();
	unsigned char* pRaderBuffer = radarBitmap.bmp_w();
	ASSERT(radarTexCount * static_cast<size_t>(radarBitmap.channels()) <= radarBufferSize2, "Buffer overrun");
	ASSERT(radarTexCount * static_cast<size_t>(radarBitmap.channels()) <= radarBufferSize, "Buffer overrun");
	for (size_t i = 0; i < radarTexCount; i++)
	{
		if (radarOverlayBuffer[i] == 0)
			continue;
		size_t pixelStartPos = (i * 4);
		PIELIGHT baseColor = pal_RGBA(pRaderBuffer[pixelStartPos], pRaderBuffer[pixelStartPos + 1], pRaderBuffer[pixelStartPos + 2], pRaderBuffer[pixelStartPos + 3]);
		PIELIGHT overColor = PLfromUDWORD(radarOverlayBuffer[i]);
		PIELIGHT mixedColor = mix(overColor, baseColor);
		pRaderBuffer[pixelStartPos] = mixedColor.byte.r;
		pRaderBuffer[pixelStartPos + 1] = mixedColor.byte.g;
		pRaderBuffer[pixelStartPos + 2] = mixedColor.byte.b;
		pRaderBuffer[pixelStartPos + 3] = mixedColor.byte.a;
	}
}

/// Where the ray from the camera through a point of the screen (in normalized device coordinates) meets the ground, in
/// world coordinates. It's met with a level plane at `groundHeight`, then a few times with one at the ground's height
/// where it last met. Above the horizon or past the far plane, it's where the ray reaches the far plane
/// The ground's height at a point, or past the map's edge, at the edge (the polygon is clipped to the map after)
static float groundHeightAt(const WorldMapState& mapState, float x, float y)
{
	const float maxX = static_cast<float>(world_coord(mapState.width) - 1);
	const float maxY = static_cast<float>(world_coord(mapState.height) - 1);
	return static_cast<float>(map_Height(mapState, static_cast<int>(glm::clamp(x, 0.f, maxX)), static_cast<int>(glm::clamp(y, 0.f, maxY))));
}

static glm::vec2 groundUnderScreenPoint(const WorldMapState& mapState, const glm::mat4 &inversePerspectiveView, float screenX, float screenY, float groundHeight)
{
	const glm::vec4 nearPoint = inversePerspectiveView * glm::vec4(screenX, screenY, 0.f, 1.f);
	const glm::vec4 farPoint = inversePerspectiveView * glm::vec4(screenX, screenY, 1.f, 1.f);
	const glm::vec3 from = glm::vec3(nearPoint) / nearPoint.w;
	const glm::vec3 to = glm::vec3(farPoint) / farPoint.w;
	glm::vec3 hit = to;
	float height = groundHeight;
	for (int i = 0; i < 3; ++i)
	{
		const float drop = to.y - from.y;
		const float t = drop < 0.f ? (height - from.y) / drop : -1.f;
		if (t < 0.f || t > 1.f)
		{
			break;
		}
		hit = from + t * (to - from);
		height = groundHeightAt(mapState, hit.x, -hit.z);
	}
	// (The 3D view's z is the map's y, negated)
	return glm::vec2(hit.x, -hit.z);
}

/// The part of a convex polygon inside a rectangle (Sutherland-Hodgman)
static std::vector<glm::vec2> clipToRect(std::vector<glm::vec2> polygon, glm::vec2 min, glm::vec2 max)
{
	for (int edge = 0; edge < 4 && !polygon.empty(); ++edge)
	{
		const int axis = edge % 2;
		const bool keepAbove = edge < 2;
		const float bound = keepAbove ? min[axis] : max[axis];
		auto inside = [&](const glm::vec2 &p) { return keepAbove ? p[axis] >= bound : p[axis] <= bound; };
		std::vector<glm::vec2> clipped;
		for (size_t i = 0; i < polygon.size(); ++i)
		{
			const glm::vec2 &a = polygon[i];
			const glm::vec2 &b = polygon[(i + 1) % polygon.size()];
			if (inside(a))
			{
				clipped.push_back(a);
			}
			if (inside(a) != inside(b))
			{
				const float t = (bound - a[axis]) / (b[axis] - a[axis]);
				clipped.push_back(a + t * (b - a));
			}
		}
		polygon = std::move(clipped);
	}
	return polygon;
}

/// The radar's viewing window: the ground the 3D view shows, from the screen's corners cast through the frame's
/// projection onto the terrain, clipped to the map. Set again only when the camera, the radar's zoom or the map's
/// scroll limits change.
static void setViewingWindow(const WorldMapState& mapState)
{
	if (!pie_IsInGame3DFrameContextReady())
	{
		return;
	}
	const glm::mat4 &perspectiveView = pie_GetInGame3DFrameContext().perspectiveViewMatrix;
	float pixSizeH, pixSizeV;
	CalcRadarPixelSize(&pixSizeH, &pixSizeV);

	PIELIGHT colour;
	switch (getCampaignNumber())
	{
	case 1:
	case 2:
		// white
		colour = pal_RGBA(UBYTE_MAX, UBYTE_MAX, UBYTE_MAX, 0x3f);
		break;
	case 3:
		// greenish
		colour = pal_RGBA(0x3f, UBYTE_MAX, 0x3f, 0x3f);
		break;
	default:
		// black
		colour = pal_RGBA(0, 0, 0, 0x3f);
		break;
	}

	static glm::mat4 lastPerspectiveView(0.f);
	static glm::vec4 lastRadar(0.f);
	static Vector2i lastScrollMin(-1, -1);
	static uint32_t lastColour = 0;
	const glm::vec4 radar(pixSizeH, pixSizeV, static_cast<float>(radarWidth), static_cast<float>(radarHeight));
	const Vector2i scrollMin(mapState.scroll.minX, mapState.scroll.minY);
	if (perspectiveView == lastPerspectiveView && radar == lastRadar && scrollMin == lastScrollMin && colour.rgba() == lastColour && pie_HasViewingWindow())
	{
		return;
	}
	lastPerspectiveView = perspectiveView;
	lastRadar = radar;
	lastScrollMin = scrollMin;
	lastColour = colour.rgba();

	const glm::mat4 inverse = glm::inverse(perspectiveView);
	// The ground under the screen's center first: the plane the corners start from
	const float centerHeight = groundHeightAt(mapState, static_cast<float>(playerPos.p.x), static_cast<float>(playerPos.p.z));
	const glm::vec2 center = groundUnderScreenPoint(mapState, inverse, 0.f, 0.f, centerHeight);
	const float groundHeight = groundHeightAt(mapState, center.x, center.y);

	// The screen's corners, in order around, as radar pixels
	std::vector<glm::vec2> polygon;
	for (const glm::vec2 &corner : {glm::vec2(-1.f, 1.f), glm::vec2(1.f, 1.f), glm::vec2(1.f, -1.f), glm::vec2(-1.f, -1.f)})
	{
		const glm::vec2 ground = groundUnderScreenPoint(mapState, inverse, corner.x, corner.y, groundHeight);
		polygon.emplace_back((ground.x / TILE_UNITS - static_cast<float>(mapState.scroll.minX)) * pixSizeH,
		                     (ground.y / TILE_UNITS - static_cast<float>(mapState.scroll.minY)) * pixSizeV);
	}
	polygon = clipToRect(std::move(polygon), glm::vec2(0.f, 0.f), glm::vec2(static_cast<float>(radarWidth), static_cast<float>(radarHeight)));

	std::vector<Vector3i> points;
	for (const glm::vec2 &p : polygon)
	{
		points.emplace_back(static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y)), 0);
	}
	pie_SetViewingWindow(points, colour);
}

static void DrawRadarExtras(const glm::mat4 &modelViewProjectionMatrix, bool frame)
{
	pie_DrawViewingWindow(modelViewProjectionMatrix);
	if (frame)
	{
		RenderWindowFrame(FRAME_RADAR, -1, -1, radarWidth + 2, radarHeight + 2, modelViewProjectionMatrix);
	}
}

/** Does a screen coordinate lie within the radar area? */
bool CoordInRadar(int x, int y)
{
	Vector2f pos;
	pos.x = x - radarCenterX;
	pos.y = y - radarCenterY;
	if (rotateRadar)
	{
		pos = Vector2f_Rotate2f(pos, -playerPos.r.y);
	}
	pos.x += radarWidth / 2.f;
	pos.y += radarHeight / 2.f;

	if (pos.x < 0 || pos.y < 0 || pos.x >= radarWidth || pos.y >= radarHeight)
	{
		return false;
	}
	return true;
}

void radarColour(UDWORD tileNumber, uint8_t r, uint8_t g, uint8_t b)
{
	ASSERT_OR_RETURN(, tileNumber < MAX_TILES, "Invalid tile number: %u", tileNumber);
	tileColours[tileNumber].byte.r = r;
	tileColours[tileNumber].byte.g = g;
	tileColours[tileNumber].byte.b = b;
	tileColours[tileNumber].byte.a = 255;
}


// MARK: - RadarWidget

std::shared_ptr<WIDGET> getRadarWidget()
{
	return pRadarWidget;
}

RadarWidget::RadarWidget()
:  WIDGET()
{ }

#define WKEY_ORDER (getRightClickOrders()?WKEY_SECONDARY:WKEY_PRIMARY)
#define WKEY_SELECT (getRightClickOrders()?WKEY_PRIMARY:WKEY_SECONDARY)

/* How far the mouse has to move to start a drag */
#define DRAG_THRESHOLD	5

bool RadarWidget::capturesMouseDrag(WIDGET_KEY wkey)
{
	return (wkey == WKEY_SELECT);
}

void RadarWidget::mouseDragged(WIDGET_KEY wkey, W_CONTEXT *psStartContext, W_CONTEXT *psContext)
{
	if (wkey != WKEY_SELECT)
	{
		return;
	}

	if (!getRotActive())
	{
		if (!m_handlingDrag)
		{
			if (ABSDIF(psStartContext->mx, psContext->mx) > DRAG_THRESHOLD ||
				ABSDIF(psStartContext->my, psContext->my) > DRAG_THRESHOLD)
			{
				// start processing as drag
				m_handlingDrag = true;
			}
		}

		if (m_handlingDrag)
		{
			W_CONTEXT screenContext = psContext->convertToScreenContext();
			int x = screenContext.mx;
			int y = screenContext.my;
			int PosX, PosY;
			CalcRadarPosition(gameWorld.map, x, y, &PosX, &PosY);
			setViewPos(PosX, PosY, true);
			if (ctrlShiftDown())
			{
				playerPos.r.y = 0;
			}
		}
	}
}

void RadarWidget::display(int xOffset, int yOffset)
{
	if (!radarVisible()) { return; }

	gfx_api::context::get().debugStringMarker("Draw 3D scene - radar");
	drawRadar(gameWorld);
}

bool RadarWidget::hitTest(int x, int y) const
{
	// NOTE: CoordInRadar expects x, y in *screen* coordinates - this is _currently_ the case as a byproduct of how the radar widget is added to the UI screen
	return WIDGET::hitTest(x, y) && CoordInRadar(x, y);
}

void RadarWidget::clicked(W_CONTEXT *context, WIDGET_KEY key)
{
	int x = context->xOffset + context->mx;
	int y = context->yOffset + context->my;

	m_clickPosition[key] = Vector2i(x, y);
}

void RadarWidget::highlight(W_CONTEXT *)
{
	m_hasHighlight = true;
}

void RadarWidget::highlightLost()
{
	m_hasHighlight = false;
	for (auto& keyClickPos : m_clickPosition)
	{
		keyClickPos.reset();
	}
}

void RadarWidget::released(W_CONTEXT *context, WIDGET_KEY key)
{
	int PosX, PosY;
	int x = context->xOffset + context->mx;
	int y = context->yOffset + context->my;

	if (key == WKEY_ORDER)
	{
		if (m_clickPosition[WKEY_ORDER].has_value())
		{
			x = m_clickPosition[WKEY_ORDER].value().x;
			y = m_clickPosition[WKEY_ORDER].value().y;

			/* If we're tracking a droid, then cancel that */
			CalcRadarPosition(gameWorld.map, x, y, &PosX, &PosY);
			if (selectedPlayer < MAX_PLAYERS)
			{
				// MARKER
				// Send all droids to that location
				orderSelectedLoc(selectedPlayer, (PosX * TILE_UNITS) + TILE_UNITS / 2,
								 (PosY * TILE_UNITS) + TILE_UNITS / 2, ClickModifiers::fromKeyboard());

			}
			CheckScrollLimits(gameWorld.map);
			audio_PlayTrack(ID_SOUND_MESSAGEEND);
		}
	}

	if (key == WKEY_SELECT && !m_handlingDrag)
	{
		if (m_clickPosition[WKEY_SELECT].has_value())
		{
			x = m_clickPosition[WKEY_SELECT].value().x;
			y = m_clickPosition[WKEY_SELECT].value().y;

			CalcRadarPosition(gameWorld.map, x, y, &PosX, &PosY);

			if (war_GetRadarJump())
			{
				/* Go instantly */
				setViewPos(PosX, PosY, true);
			}
			else
			{
				/* Pan to it */
				requestRadarTrack(PosX * TILE_UNITS, PosY * TILE_UNITS);
			}
		}
	}

	m_clickPosition[key].reset();
	m_handlingDrag = false;
}

bool isMouseOverRadar()
{
	if (!pRadarWidget) { return false; }
	return pRadarWidget->hasHighlight();
}

bool isRadarDragging()
{
	if (!pRadarWidget) { return false; }
	return pRadarWidget->isRadarDragging();
}
