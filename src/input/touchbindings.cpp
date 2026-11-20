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

#include "touchbindings.h"
#include "manager.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/touch_input.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/pieclip.h"
#include "../ai.h"
#include "../display.h"
#include "../display3d.h"
#include "../objmem.h"
#include "../ordersource.h"
#include "../worldpoint.h"

#include <cmath>

// The world touch modes, in priority order, and the one that took the drag in progress
static std::vector<WorldTouchMode *> worldTouchModes;
static WorldTouchMode *dragOwner = nullptr;

static WorldTouchMode *activeMode()
{
	for (WorldTouchMode *mode : worldTouchModes)
	{
		if (mode->active())
		{
			return mode;
		}
	}
	return nullptr;
}

static bool panning = false;
static float panLastX = 0.f;
static float panLastY = 0.f;
static bool boxing = false;
static bool inspecting = false;

// A pan's release velocity, in logical pixels per second, decaying while the camera glides on
static constexpr float FLING_TIME_CONSTANT = 0.3f;   // seconds
static constexpr float FLING_MIN_SPEED = 30.f;
static constexpr float FLING_MAX_SPEED = 5000.f;
static float flingVelocityX = 0.f;
static float flingVelocityY = 0.f;

static void stopFling()
{
	flingVelocityX = flingVelocityY = 0.f;
}

static void startFling(float vx, float vy)
{
	const float speed = std::hypot(vx, vy);
	if (speed < FLING_MIN_SPEED)
	{
		stopFling();
		return;
	}
	const float clamp = std::min(1.f, FLING_MAX_SPEED / speed);
	flingVelocityX = vx * clamp;
	flingVelocityY = vy * clamp;
}

// The exact distance an exponentially decaying velocity covers in dt
static void updateFling()
{
	if (flingVelocityX == 0.f && flingVelocityY == 0.f)
	{
		return;
	}
	if ((inputTouchFingersDown(TouchRoute::World) > 0))
	{
		stopFling();
		return;
	}
	const float dt = static_cast<float>(frameTimeDeltaSeconds());
	const float decay = std::exp(-dt / FLING_TIME_CONSTANT);
	const float distance = FLING_TIME_CONSTANT * (1.f - decay);
	const float cx = static_cast<float>(pie_GetVideoBufferWidth()) / 2.f;
	const float cy = static_cast<float>(pie_GetVideoBufferHeight()) / 2.f;
	cameraDragGround(cx, cy, cx + flingVelocityX * distance, cy + flingVelocityY * distance);
	flingVelocityX *= decay;
	flingVelocityY *= decay;
	if (std::hypot(flingVelocityX, flingVelocityY) < FLING_MIN_SPEED)
	{
		stopFling();
	}
}

static void stopInspecting()
{
	if (inspecting)
	{
		worldSetInspectHeld(nullptr);
	}
	inspecting = false;
}

static void endGestures()
{
	if (dragOwner != nullptr)
	{
		dragOwner->cancelled();
		dragOwner = nullptr;
	}
	stopInspecting();
	stopFling();
	if (boxing)
	{
		worldSelectionBoxCancel();
	}
	boxing = false;
	panning = false;
}

// How far from a tap an object may be and still be what the tap meant, in logical pixels
static constexpr int TOUCH_TARGET_RADIUS = 20;

static WorldPoint pointAt(const TouchGesture &gesture)
{
	return WorldPoint::at(Vector2i(static_cast<int>(gesture.x), static_cast<int>(gesture.y)));
}

// The object the last tap acted on, if any. The second tap of a double-tap acts on the same one (or on none) unless
// it lands exactly on another, since the first tap may have changed what a near miss picks.
struct TapTarget
{
	OBJECT_TYPE type;
	uint32_t id;
	uint32_t player;
};
static nonstd::optional<TapTarget> lastTapTarget;
// Whether a mode took the last tap. The second tap of a double-tap goes to the same mode, or nowhere.
static bool lastTapTakenByMode = false;

static BASE_OBJECT *tapTarget(const TouchGesture &tap, const WorldPoint &at)
{
	BASE_OBJECT *target = nullptr;
	if (tap.count == 2)
	{
		target = objectAt(at);
		if (target == nullptr && lastTapTarget.has_value())
		{
			target = getBaseObjFromData(lastTapTarget->id, lastTapTarget->player, lastTapTarget->type);
			target = (target != nullptr && !isDead(target)) ? target : nullptr;
		}
	}
	else
	{
		target = worldTouchTargetAt(at, TOUCH_TARGET_RADIUS);
	}
	lastTapTarget.reset();
	if (target != nullptr)
	{
		lastTapTarget = TapTarget{target->type, target->id, target->player};
	}
	return target;
}

// Taps always have the "left-click orders" meaning, whatever the mouse's setting. Touch has no modifier keys.
static void runTap(const TouchGesture &tap)
{
	if (WorldTouchMode *mode = activeMode())
	{
		if (mode->tap(tap))
		{
			lastTapTakenByMode = true;
			return;
		}
	}
	const bool afterModeTap = lastTapTakenByMode;
	lastTapTakenByMode = false;
	if (tap.count == 2 && afterModeTap)
	{
		return;
	}
	const WorldPoint at = pointAt(tap);
	OrderSourceScope orderScope(pointerOrderSource(at, true));
	BASE_OBJECT *target = tapTarget(tap, at);
	// (as with the mouse, the second tap acts as a tap before its double action)
	worldPrimaryAction(at, target, ClickModifiers(), false);
	if (tap.count == 2)
	{
		worldDoubleAction(target);
	}
}

// On one of the player's own objects, a long-press does what a secondary click does with "left-click orders". On an
// enemy, it shows the health bar while the finger stays down.
static void runLongPress(const TouchGesture &gesture)
{
	if (WorldTouchMode *mode = activeMode())
	{
		if (mode->longPress(gesture))
		{
			return;
		}
	}
	const WorldPoint at = pointAt(gesture);
	BASE_OBJECT *target = objectAt(at);
	if (target == nullptr || target->type == OBJ_FEATURE || selectedPlayer >= MAX_PLAYERS)
	{
		return;
	}
	if (target->player == selectedPlayer)
	{
		OrderSourceScope orderScope(pointerOrderSource(at, true));
		worldSecondaryAction(at, target, ClickModifiers(), false);
	}
	else if (!aiCheckAlliances(selectedPlayer, target->player))
	{
		worldSetInspectHeld(target);
		inspecting = true;
	}
}

static void panTo(float x, float y)
{
	cameraDragGround(panLastX, panLastY, x, y);
	panLastX = x;
	panLastY = y;
}

static void boxTo(const TouchGesture &gesture)
{
	worldSelectionBoxDrag(static_cast<int>(gesture.startX), static_cast<int>(gesture.startY),
		static_cast<int>(gesture.x), static_cast<int>(gesture.y));
}

void touchProcessWorldBindings()
{
	const std::vector<TouchGesture> gestures = inputTakeTouchGestures();
	if (!inputCanDriveGame())
	{
		endGestures();
		return;
	}

	updateFling();
	if (WorldTouchMode *mode = activeMode())
	{
		mode->update();
	}

	for (const TouchGesture &gesture : gestures)
	{
		switch (gesture.kind)
		{
			case TouchGestureKind::Tap:
				runTap(gesture);
				break;
			case TouchGestureKind::DragBegin:
				if (dragOwner != nullptr || panning || boxing)
				{
					// (the end of the last drag was lost, ex. during a pause)
					endGestures();
				}
				stopFling();
				if (WorldTouchMode *mode = activeMode())
				{
					if (mode->drag(gesture))
					{
						dragOwner = mode;
						break;
					}
				}
				if (gesture.mode == TouchDragMode::Pan)
				{
					// The ground under the finger follows it from where it touched down
					panning = true;
					panLastX = gesture.startX;
					panLastY = gesture.startY;
					panTo(gesture.x, gesture.y);
				}
				else
				{
					boxing = true;
					boxTo(gesture);
				}
				break;
			case TouchGestureKind::DragMove:
				if (dragOwner != nullptr)
				{
					dragOwner->drag(gesture);
				}
				else if (panning)
				{
					panTo(gesture.x, gesture.y);
				}
				else if (boxing)
				{
					boxTo(gesture);
				}
				break;
			case TouchGestureKind::DragEnd:
				if (dragOwner != nullptr)
				{
					dragOwner->drag(gesture);
					dragOwner = nullptr;
				}
				else if (panning)
				{
					panTo(gesture.x, gesture.y);
					panning = false;
					startFling(gesture.velocityX, gesture.velocityY);
				}
				else if (boxing)
				{
					// (the box is set again first, since the HUD may have ended it meanwhile, ex. by opening a panel)
					boxTo(gesture);
					worldSelectionBoxEnd(static_cast<int>(gesture.x), static_cast<int>(gesture.y), ClickModifiers());
					boxing = false;
				}
				break;
			case TouchGestureKind::LongPress:
				runLongPress(gesture);
				break;
			case TouchGestureKind::LongPressEnd:
				stopInspecting();
				break;
			case TouchGestureKind::TwoFingerTap:
			{
				if (WorldTouchMode *mode = activeMode())
				{
					if (mode->twoFingerTap(gesture))
					{
						break;
					}
				}
				OrderSourceScope orderScope(pointerOrderSource(pointAt(gesture), true));
				worldDeselect();
				break;
			}
			case TouchGestureKind::Cancelled:
				endGestures();
				break;
			default:
				break;
		}
	}

	if (inputTouchFingersDown(TouchRoute::World) == 0 && (dragOwner != nullptr || panning || boxing || inspecting))
	{
		// (no finger is left to end it, ex. its lift came during a pause)
		endGestures();
	}
}

void touchBindingsGameStarted()
{
	endGestures();
	lastTapTarget.reset();
	lastTapTakenByMode = false;
}
