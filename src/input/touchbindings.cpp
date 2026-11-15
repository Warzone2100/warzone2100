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
#include "../ai.h"
#include "../display.h"
#include "../display3d.h"
#include "../objmem.h"
#include "../ordersource.h"
#include "../worldpoint.h"

static bool panning = false;
static float panLastX = 0.f;
static float panLastY = 0.f;
static bool boxing = false;
static bool inspecting = false;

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
	stopInspecting();
	if (boxing)
	{
		worldSelectionBoxCancel();
	}
	boxing = false;
	panning = false;
}

static WorldPoint pointAt(const TouchGesture &gesture)
{
	return WorldPoint::at(Vector2i(static_cast<int>(gesture.x), static_cast<int>(gesture.y)));
}

// Taps always have the "left-click orders" meaning, whatever the mouse's setting. Touch has no modifier keys.
static void runTap(const TouchGesture &tap)
{
	const WorldPoint at = pointAt(tap);
	OrderSourceScope orderScope(pointerOrderSource(at));
	BASE_OBJECT *target = objectAt(at);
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
	const WorldPoint at = pointAt(gesture);
	BASE_OBJECT *target = objectAt(at);
	if (target == nullptr || target->type == OBJ_FEATURE || selectedPlayer >= MAX_PLAYERS)
	{
		return;
	}
	if (target->player == selectedPlayer)
	{
		OrderSourceScope orderScope(pointerOrderSource(at));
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
	cameraPanByScreenDelta(x - panLastX, y - panLastY);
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

	for (const TouchGesture &gesture : gestures)
	{
		switch (gesture.kind)
		{
			case TouchGestureKind::Tap:
				runTap(gesture);
				break;
			case TouchGestureKind::DragBegin:
				if (panning || boxing)
				{
					// (the end of the last drag was lost, ex. during a pause)
					endGestures();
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
				if (panning)
				{
					panTo(gesture.x, gesture.y);
				}
				else if (boxing)
				{
					boxTo(gesture);
				}
				break;
			case TouchGestureKind::DragEnd:
				if (panning)
				{
					panTo(gesture.x, gesture.y);
					panning = false;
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
				OrderSourceScope orderScope(pointerOrderSource(pointAt(gesture)));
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

	if (inputTouchFingersDown(TouchRoute::World) == 0 && (panning || boxing || inspecting))
	{
		// (no finger is left to end it, ex. its lift came during a pause)
		endGestures();
	}
}

void touchBindingsGameStarted()
{
	endGestures();
}
