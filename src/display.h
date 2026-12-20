// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project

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
/** @file display.h
 *
 *  Definitions for the display system structures and routines
 *​‌⁣‌‌⁣‌‌⁣‌⁣‌‌⁣⁣‌⁣‌⁣‌⁣‌‌‌‌‌⁣‌‌⁣⁣⁣⁣‌⁣‌⁣‌‌⁣‌‌⁣‌⁣‌⁣‌‌‌⁣‌‌‌‌‌⁣‌⁣‌‌⁣⁣⁣‌‌⁣‌⁣‌⁣‌‌‌‌⁣⁣⁣‌⁣‌‌‌⁣‌‌‌‌‌‌⁣‌⁣‌‌⁣‌‌⁣⁣‌‌⁣‌⁣‌⁣⁣‌‌⁣⁣‌‌⁣⁣⁣‌⁣‌⁣‌⁣⁣⁣‌‌⁣⁣‌⁣⁣‌‌⁣‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌‌‌‌⁣‌⁣⁣‌⁣⁣⁣‌‌⁣⁣⁣⁣‌‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌‌‌‌‌⁣⁣⁣‌‌⁣‌‌⁣⁣‌‌⁣‌⁣‌⁣⁣⁣‌⁣⁣‌‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣⁣‌⁣‌⁣‌⁣⁣⁣‌‌⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣⁣‌‌⁣‌‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌‌⁣⁣‌⁣⁣⁣‌⁣‌⁣‌⁣⁣‌‌‌⁣‌‌⁣⁣⁣‌‌⁣⁣‌⁣⁣‌‌⁣‌⁣‌⁣⁣⁣‌‌‌⁣‌⁣⁣⁣‌⁣‌⁣‌⁣⁣‌‌⁣‌⁣‌⁣⁣‌⁣⁣⁣‌‌⁣⁣⁣‌⁣‌‌‌‌⁣‌‌‌‌‌‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌⁣⁣⁣‌‌⁣⁣⁣‌‌⁣⁣‌⁣⁣⁣‌⁣‌‌‌⁣⁣⁣‌‌⁣‌‌⁣⁣⁣‌⁣‌⁣‌⁣⁣‌‌‌⁣⁣‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣‌⁣⁣⁣‌‌⁣⁣⁣‌‌⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣⁣⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌‌‌‌‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣⁣‌‌⁣‌‌⁣⁣⁣‌⁣‌‌‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣‌‌‌‌⁣⁣‌‌⁣‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌‌‌⁣⁣‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣‌‌⁣‌‌‌⁣⁣‌‌⁣‌⁣‌⁣⁣‌‌‌⁣‌‌⁣⁣‌‌‌‌⁣‌⁣⁣⁣‌‌⁣⁣‌⁣⁣‌‌⁣‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣⁣⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌‌‌‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌⁣⁣⁣‌‌⁣⁣‌‌⁣‌⁣‌⁣⁣⁣‌⁣⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌‌‌‌‌⁣⁣‌⁣⁣‌‌‌⁣⁣‌‌‌‌⁣‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌‌⁣⁣‌‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣⁣‌‌⁣‌‌⁣⁣‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌‌‌‌⁣‌‌‌‌‌‌⁣⁣‌‌⁣‌‌‌⁣⁣⁣‌⁣‌⁣‌⁣⁣‌‌⁣‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣⁣⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣⁣‌‌⁣⁣‌‌‌‌⁣‌⁣⁣⁣‌‌⁣‌‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣⁣‌⁣‌⁣‌⁣⁣⁣‌‌⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌‌⁣⁣‌‌⁣⁣‌‌‌‌⁣‌⁣⁣‌‌‌⁣⁣‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣⁣‌‌⁣‌‌⁣⁣⁣‌‌⁣⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣⁣⁣‌⁣⁣‌⁣‌‌‌‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌‌‌⁣⁣‌⁣⁣‌⁣‌‌‌‌‌⁣‌‌‌‌‌‌⁣⁣‌‌‌‌⁣‌⁣⁣⁣‌‌⁣‌‌⁣⁣‌‌⁣‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣⁣‌⁣‌⁣‌⁣⁣‌⁣⁣⁣‌‌⁣⁣⁣‌‌⁣‌‌⁣⁣‌‌⁣‌⁣‌⁣⁣⁣‌‌⁣⁣‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣‌⁣⁣‌‌‌⁣⁣⁣‌⁣⁣‌‌⁣⁣‌‌‌‌⁣‌⁣⁣‌‌‌⁣‌‌⁣⁣‌⁣⁣‌‌‌⁣⁣‌‌⁣‌⁣‌‌⁣‌‌‌‌‌‌⁣⁣‌‌‌‌⁣‌⁣⁣⁣‌⁣‌⁣‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣⁣⁣⁣‌⁣⁣‌⁣⁣‌⁣‌⁣⁣‌‌‌‌⁣‌⁣⁣⁣‌⁣‌‌‌⁣⁣‌⁣‌‌⁣‌⁣⁣‌‌‌⁣⁣‌⁣⁣‌‌‌‌⁣‌⁣⁣‌⁣⁣‌‌‌⁣⁣‌⁣⁣‌‌‌⁣⁣⁣⁣‌‌⁣‌‌⁣‌⁣⁣⁣‌‍
 */

#ifndef __INCLUDED_SRC_DISPLAY_H__
#define __INCLUDED_SRC_DISPLAY_H__

#include "basedef.h"
#include "structure.h"
#include "input/manager.h"
#include "input/keyconfig.h"
#include "clickmodifiers.h"
#include <glm/fwd.hpp>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

class OrderSource;
class WorldPoint;

/* Initialise the display system */
bool dispInitialise();

/* Initialize fade-in transition */
bool transitionInit();

extern InputManager gInputManager;
extern KeyFunctionConfiguration gKeyFuncConfig;

void ProcessRadarInput();

void processInput();
void processGestureInput();
void processGamepadCameraInput();
/*don't want to do any of these whilst in the Intelligence Screen*/
void processMouseClickInput();

/* Clicks in the 3D view. The modifiers are the keys held (ClickModifiers::fromKeyboard() for the mouse). With
 * rightClickOrders, the primary and secondary clicks swap meanings, as with the "right-click orders" option. The
 * caller picks the target (ex. objectAt(at)) and sets the order source. */
/// The primary click (the left button): selects, or orders the selection
void worldPrimaryAction(const WorldPoint &at, BASE_OBJECT *target, const ClickModifiers &modifiers, bool rightClickOrders);
/// The secondary click (the right button)
void worldSecondaryAction(const WorldPoint &at, BASE_OBJECT *target, const ClickModifiers &modifiers, bool rightClickOrders);
/// The primary double-click
void worldDoubleAction(BASE_OBJECT *target);
/// Clears the selection, as a secondary click on empty ground does
void worldDeselect();

/// Mints an order source for a click in the 3D view. The record carries the point, in screen space and as the
/// ground under it (-1 without terrain there), and whether the click came from a touchscreen.
OrderSource pointerOrderSource(const WorldPoint &at, bool viaTouch);

/// Moves the camera so the ground under one screen point moves to another (both from the last drawn frame)
void cameraDragGround(float fromX, float fromY, float toX, float toY);
/// Moves the camera to a world position (x, z) within the scroll limits, and returns where it ended up
Vector2i cameraMoveTo(Vector2i world);

/* The selection box, in screen coordinates */
void worldSelectionBoxDrag(int x1, int y1, int x2, int y2);
/// Selects what the box covers, replacing the selection unless the modifiers add to it
void worldSelectionBoxEnd(int x, int y, const ClickModifiers &modifiers);
/// Removes the box without selecting anything
void worldSelectionBoxCancel();

void resetScroll();

bool DrawnInLastFrame(SDWORD Frame);

// Clear all selections
void clearSelection();
// deal with selecting a droid
void dealWithDroidSelect(DROID *psDroid, bool bDragBox, const ClickModifiers &modifiers);

void	setInvertMouseStatus(bool val);
bool	getInvertMouseStatus();

void	setRightClickOrders(bool val);
bool	getRightClickOrders();

optional<MOUSE_KEY_CODE> getRotateMouseKey();
bool setRotateMouseKey(optional<MOUSE_KEY_CODE> key);

optional<MOUSE_KEY_CODE> getPanMouseKey();
bool setPanMouseKey(optional<MOUSE_KEY_CODE> key);

bool	getPinchToZoomTouchGesture();
void	setPinchToZoomTouchGesture(bool enabled);

bool	getPanTouchGesture();
void	setPanTouchGesture(bool enabled);

bool	getTwistToRotateTouchGesture();
void	setTwistToRotateTouchGesture(bool enabled);

void	setDrawShadows(bool val);
bool	getDrawShadows();

void	setDrawTerrainShadows(bool val);
bool	getDrawTerrainShadows();

bool	getCameraAccel();
void	setCameraAccel(bool val);

void	setEdgeScrollOutsideWindowBounds(bool val);
bool	getEdgeScrollOutsideWindowBounds();

/* Do the 3D display */
void displayWorld();

namespace gfx_api
{
class RenderPassContext;
}

void display_recordGameStartFade(const gfx_api::RenderPassContext& passCtx);

// Illumination value for standard light level "as the artist drew it" ... not darker, not lighter

enum DragState
{
	DRAG_INACTIVE,
	DRAG_DRAGGING,
	DRAG_RELEASED,
	DRAG_PLACING
};

struct DragBox3D
{
	int x1;
	int y1;
	int x2;
	int y2;
	DragState status;
	float pulse = 0;
	ClickModifiers modifiers;   ///< (once released) what the selection is done with
};

struct WallDrag
{
	Vector2i pos;
	Vector2i pos2;
	DragState status;
};

extern DragBox3D dragBox3D;
extern WallDrag wallDrag;

enum MOUSE_POINTER
{
	MP_ATTACH = 99,
	MP_ATTACK,
	MP_BRIDGE,
	MP_BUILD,
	MP_EMBARK,
	MP_FIX,
	MP_GUARD,
	MP_JAM,
	MP_MOVE,
	MP_PICKUP,
	MP_REPAIR,
	MP_SELECT,
	MP_LOCKON,
	MP_MENSELECT,
	MP_BOMB
};

enum SELECTION_TYPE
{
	SC_DROID_CONSTRUCT,
	SC_DROID_DIRECT,
	SC_DROID_INDIRECT,
	SC_DROID_CLOSE,
	SC_DROID_SENSOR,
	SC_DROID_ECM,
	SC_DROID_BRIDGE,
	SC_DROID_RECOVERY,
	SC_DROID_COMMAND,
	SC_DROID_BOMBER,
	SC_DROID_TRANSPORTER,
	SC_DROID_SUPERTRANSPORTER,
	SC_DROID_DEMOLISH,
	SC_DROID_REPAIR,
	SC_INVALID,

};

enum MOUSE_TARGET
{
	MT_TERRAIN,
	MT_RESOURCE,
	MT_BLOCKING,
	MT_RIVER,
	MT_TRENCH,
	MT_OWNSTRDAM,
	MT_OWNSTROK,
	MT_OWNSTRINCOMP,
	MT_REPAIR,
	MT_REPAIRDAM,
	MT_ENEMYSTR,
	MT_TRANDROID,
	MT_OWNDROID,
	MT_OWNDROIDDAM,
	MT_ENEMYDROID,
	MT_COMMAND,
	MT_ARTIFACT,
	MT_DAMFEATURE,
	MT_SENSOR,
	MT_UNUSED,
	MT_CONSTRUCT,
	MT_SENSORSTRUCT,
	MT_SENSORSTRUCTDAM,

	MT_NOTARGET		//leave as last one
};

extern bool		gameStats;
extern bool		godMode;
extern bool		lockCameraScrollWhileRotating;

extern bool getShakeStatus();
extern void setShakeStatus(bool val);
extern void shakeStart(unsigned int length);
extern void shakeStop();

// reset the input state
void resetInput();

struct WorldMapState;

bool CheckInScrollLimits(const WorldMapState& mapState, const int &xPos, const int &yPos);
bool CheckInScrollLimitsCamera(const WorldMapState& mapState, SDWORD *xPos, SDWORD *zPos);
bool CheckScrollLimits(const WorldMapState& mapState);

BASE_OBJECT	*mouseTarget();
/// The object at a point: a unit drawn there, or else the structure or feature on its tile
BASE_OBJECT *objectAt(const WorldPoint &at);
/// The object a touch at a point means: the one at the point, or else the nearest within radius logical pixels of
/// the player's own objects (with nothing selected) or of the enemies (with armed units selected). Null for the
/// ground and for a delivery point.
BASE_OBJECT *worldTouchTargetAt(const WorldPoint &at, int radius);
/// The player's delivery point drawn at a screen point
FLAG_POSITION *deliveryPointAt(Vector2i screen);

void cancelDeliveryRepos();
void startDeliveryPosition(FLAG_POSITION *psFlag);
/// Puts the delivery point being repositioned at a ground position rather than at the pointer (none: the pointer)
void setDeliveryReposAnchor(nonstd::optional<Vector2i> ground);
bool deliveryReposValid();
/// Whether a delivery point is being repositioned
bool deliveryReposInProgress();
/// Puts the delivery point being repositioned where it is now
void finishDeliveryPosition();
void processDeliveryRepos();
void renderDeliveryRepos(const glm::mat4 &viewMatrix, const glm::mat4 &perspectiveViewMatrix);
bool deliveryReposFinished(FLAG_POSITION *psFlag = nullptr);

bool	getRotActive();

#define MAX_PLAYER_X_ANGLE	(-1)
#define MIN_PLAYER_X_ANGLE	(-88) // -90 breaks some things on Vulkan...

#define MAXDISTANCE_REPLAY	(7000)
#define MAXDISTANCE	(5000)
#define MINDISTANCE	(0)
#define MINDISTANCE_CONFIG (1600)
#define MAP_ZOOM_CONFIG_STEP (200)
#define STARTDISTANCE	(2600)
#define OLD_START_HEIGHT (1500) // only used in savegames <= 10

#define CAMERA_PIVOT_HEIGHT (500)

#define INITIAL_STARTING_PITCH (-40)
#define OLD_INITIAL_ROTATION (-45) // only used in savegames <= 10

#define	HIDDEN_FRONTEND_WIDTH	(640)
#define	HIDDEN_FRONTEND_HEIGHT	(480)

//access function for bSensorAssigned variable
void setSensorAssigned();

void AddDerrickBurningMessage();

// check whether the queue order keys are pressed
bool ctrlShiftDown();

#define	DEFAULT_VIEW_DISTANCE_ANIMATION_SPEED (5000)

void animateToViewDistance(float target, float speed = DEFAULT_VIEW_DISTANCE_ANIMATION_SPEED);
void incrementViewDistance(float amount);
void displayRenderLoop();
bool clipXYZ(int x, int y, int z, const glm::mat4 &perspectiveViewMatrix);
bool clipXYZNormalized(const Vector3i &normalizedPosition, const glm::mat4 &perspectiveViewMatrix);

#endif // __INCLUDED_SRC_DISPLAY_H__
