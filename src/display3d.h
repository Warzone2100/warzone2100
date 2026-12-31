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

#ifndef __INCLUDED_SRC_DISPLAY3D_H__
#define __INCLUDED_SRC_DISPLAY3D_H__

#include <string>
#include <vector>
#include <nonstd/optional.hpp>

#include "display.h"
#include "display3ddef.h"	// This should be the only place including this file
#include "lib/ivis_opengl/pietypes.h"
#include "lib/ivis_opengl/piedef.h"
#include "objectdef.h"
#include "message.h"
#include <glm/mat4x4.hpp>
#include <wzmaplib/map.h>

#define HEIGHT_TRACK_INCREMENTS (50)

/// Lower than any surface: off the map it is at 0, and a shore's water can be a bit lower
constexpr int GROUND_MIN_HEIGHT = TILE_MIN_HEIGHT - TILE_UNITS;
/// Higher than anything that is drawn on the highest ground, or flies over it
constexpr int OBJECT_MAX_HEIGHT = TILE_MAX_HEIGHT + 4 * TILE_UNITS;

struct SightLine;
struct TileRange;
struct WorldMapState;

/*!
 * Special tile types
 */
enum TILE_ID
{
	RIVERBED_TILE = 5, //! Underwater ground
	WATER_TILE = 17, //! Water surface
	RUBBLE_TILE = 54, //! You can drive over these
	BLOCKING_RUBBLE_TILE = 67 //! You cannot drive over these
};

enum ENERGY_BAR
{
	BAR_SELECTED,
	BAR_DROIDS,
	BAR_DROIDS_AND_STRUCTURES,
	BAR_LAST
};

struct iView
{
	Vector3i p = Vector3i(0, 0, 0);
	Vector3i r = Vector3i(0, 0, 0);
};

extern bool showFPS;
extern bool showUNITCOUNT;
extern bool showSAMPLES;
extern bool showORDERS;

/// Shows an enemy's health bar, as holding the order button over it does, until called with null
void worldSetInspectHeld(const BASE_OBJECT *target);

extern int BlueprintTrackAnimationSpeed;

float getViewDistance();
bool getIsCloseDistance();
void setViewDistance(float dist);
extern bool	radarOnScreen;
extern bool	radarPermitted;
bool radarVisible();

extern bool rangeOnScreen; // Added to get sensor/gun range on screen.  -Q 5-10-05
void setRangeOnScreen(bool enabled);
void setViewPos(UDWORD x, UDWORD y, bool Pan);
Vector2i    getPlayerPos();
void setPlayerPos(const WorldMapState& mapState, SDWORD x, SDWORD y);
void disp3d_setView(iView *newView);
void disp3d_oldView(); // for save games <= 10
void disp3d_getView(iView *newView);
void screenCoordToWorld(const Vector2i, Vector2i&, SDWORD&, SDWORD&);
/// The line of sight through a screen position in the last drawn frame. None before the first.
nonstd::optional<SightLine> getLineOfSight(Vector2i screenCoord);
/// The graphics time that the last drawn frame shows
UDWORD getLastDrawnTime();
/// Picks the ground under the pointer again (each drawn frame picks it once)
void locateMouseNow();
void draw3DScene();
void renderStructure(STRUCTURE *psStructure, const glm::mat4 &viewMatrix, const glm::mat4 &perspectiveViewMatrix);
void renderFeature(FEATURE *psFeature, const glm::mat4 &viewMatrix, const glm::mat4 &perspectiveViewMatrix);
void renderProximityMsg(PROXIMITY_DISPLAY	*psProxDisp, const glm::mat4 &viewMatrix, const glm::mat4 &perspectiveViewMatrix);
void renderProjectile(PROJECTILE *psCurr, const glm::mat4 &viewMatrix, const glm::mat4 &perspectiveViewMatrix);
/// Whether a projectile is in flight and visible to the player
bool projectileIsShowing(const PROJECTILE *psObj);
void renderDeliveryPoint(FLAG_POSITION *psPosition, bool blueprint, const glm::mat4 &viewMatrix, const glm::mat4 &perspectiveViewMatrix);

void calcScreenCoords(DROID *psDroid, const glm::mat4 &perspectiveViewMatrix);
ENERGY_BAR toggleEnergyBars();

bool doWeDrawProximitys();
void setProximityDraw(bool val);

bool	clipXY(SDWORD x, SDWORD y);
bool clipXYNear(SDWORD x, SDWORD y, int margin);
inline bool clipShapeOnScreen(const iIMDShape *pIMD, const glm::mat4 &perspectiveViewModelMatrix, int overdrawScreenPoints = 10);
bool clipDroidOnScreen(DROID *psDroid, const glm::mat4 &perspectiveViewModelMatrix, int overdrawScreenPoints = 25);
bool clipStructureOnScreen(STRUCTURE *psStructure);

bool init3DView();
void shutdown3DView();
void shutdown3DView_FullReset();
extern iView playerPos;
extern bool selectAttempt;

extern SDWORD scrollSpeed;
void assignSensorTarget(BASE_OBJECT *psObj);
/// How the order target marker looks: the targeting reticle locking on for an attack, or brackets closing in on
/// the object for any other order
enum class OrderTargetMarker
{
	Attack,
	Work,
};
/// Briefly marks an object the selection was ordered onto
void assignOrderTarget(BASE_OBJECT *psObj, OrderTargetMarker marker);
/// Shows the destination marker at a screen position
void assignDestTarget(Vector2i screen);
UDWORD getWaterTileNum();
void setUnderwaterTile(UDWORD num);
UDWORD getRubbleTileNum();
void setRubbleTile(UDWORD num);

STRUCTURE *getTileBlueprintStructure(int mapX, int mapY);  ///< Gets the blueprint at those coordinates, if any. Previous return value becomes invalid.
STRUCTURE_STATS const *getTileBlueprintStats(int mapX, int mapY);  ///< Gets the structure stats of the blueprint at those coordinates, if any.
bool anyBlueprintTooClose(STRUCTURE_STATS const *stats, Vector2i pos, uint16_t dir);  ///< Checks if any blueprint is too close to the given structure.
void clearBlueprints();

void display3dScreenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight);

extern SDWORD mouseTileX, mouseTileY;
extern Vector2i mousePos;
/// Whether terrain is drawn under the pointer. Without it (ex. the sky), mousePos and mouseTileX/Y keep the last
/// position that had terrain.
extern bool mouseOverTerrain;

extern bool showGateways;
extern bool showPath;
extern bool showCorridors;

/// The tiles that can be in view of the camera, with some space for what stands on them or flies over them.
/// Updated in each frame, before anything is drawn.
const TileRange &getTilesInView();
/// The furthest that the tiles in view can be from the camera's position, in each direction
int getViewRange();

/*returns the graphic ID for a droid rank*/
UDWORD  getDroidRankGraphic(const DROID *psDroid);
UDWORD  getDroidRankGraphicFromLevel(unsigned int level);

void setSkyBox(const char *page, float mywind, float myscale);
const std::string &getCurrentSkyboxPage();
float getCurrentSkyboxWindSpeed();
float getCurrentSkyboxScale();
float getCurrentSkyboxWindAngle();

#define	BASE_MUZZLE_FLASH_DURATION	(GAME_TICKS_PER_SEC/10)
#define	EFFECT_MUZZLE_ADDITIVE		128

extern UWORD barMode;

extern bool CauseCrash;

extern bool tuiTargetOrigin;

/// One of a turret's models where it is drawn
struct TurretModel
{
	const iIMDShape *shape;
	glm::mat4 matrix; ///< Model to drawn coordinates
};
/// The mount and the weapon, sensor or ECM on a connector of one of a structure's model levels.
/// They are placed as renderStructure() draws them at `time` (without recoil). `matrix` places the level.
std::vector<TurretModel> structureTurretModels(const STRUCTURE *psStructure, const iIMDShape *level, const glm::mat4 &matrix, int slot, unsigned time);

/// Where a model level's animation has moved it to at `time`. None if the animation hides the level.
nonstd::optional<glm::mat4> getAnimatedLevelMatrix(const iIMDShape *strImd, UDWORD timeAnimationStarted, UDWORD time);
/// Draws using the animation systems. Usually want to use in a while loop to get all model levels.
bool drawShape(const iIMDShape *strImd, UDWORD timeAnimationStarted, int colour, PIELIGHT buildingBrightness, int pieFlag, int pieFlagData, const glm::mat4& modelMatrix, const glm::mat4& viewMatrix, float stretchDepth = 0.f);

/// Camera height the height follower aims for at the given world position.
int calculateCameraHeightAt(WorldMapState& mapState, int worldX, int worldZ);

// RCAS sharpness for FSR1 upscaling, in stops (0 is sharpest, 2 is the least sharp)
void display3d_setUpscalingSharpness(float stops);
float display3d_getUpscalingSharpness();
void display3d_setSmaaParameters(float threshold, float maxSearchSteps, float maxSearchStepsDiag, float cornerRounding);
enum class SMAA_MODE : uint8_t;
// Applies an SMAA quality preset and enables or disables the pass chain
bool display3d_setSmaaMode(SMAA_MODE mode);

#endif // __INCLUDED_SRC_DISPLAY3D_H__
