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

#include "sdl_touch.h"
#include "sdl_backend_private.h"
#include "sdl_gamepad.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/touch_input.h"
#include "lib/framework/touchgestures.h"
#include "lib/ivis_opengl/screen.h"

#include <algorithm>
#include <cinttypes>
#include <tuple>
#include <vector>

// The fingers on one side (the UI or the 3D view), recognized apart from the other side's
struct TouchLane
{
	TouchGestureRecognizer recognizer;
	optional<TouchTransformUpdate> pendingTransform;
	bool transformActive = false;
};
static TouchLane lanes[2];

static TouchLane &laneOf(TouchRoute route)
{
	return lanes[(route == TouchRoute::World) ? 1 : 0];
}

// A finger that is down, with the id the recognizers know it by
struct TrackedFinger
{
	SDL_TouchID touchID;
	SDL_FingerID fingerID;
	uint64_t id;
	TouchRoute route;
};
static std::vector<TrackedFinger> fingers;
static uint64_t nextFingerId = 1;

// The world side's gestures since its last take, and whether a reset cancelled what they were doing
static std::vector<TouchGesture> worldGestures;
static bool worldCancelPending = false;

const TouchGestureTunables &inputTouchGestureTunables()
{
	return lanes[0].recognizer.tunables();
}

void inputSetTouchGestureTunables(const TouchGestureTunables &tunables)
{
	for (TouchLane &lane : lanes)
	{
		lane.recognizer.setTunables(tunables);
	}
}

#if defined(WZ_SDL_PINCH_EVENTS_SUPPORTED)
static bool anyTouchFingerDown()
{
	return !lanes[0].recognizer.idle() || !lanes[1].recognizer.idle();
}
#endif

std::vector<TouchGesture> inputTakeTouchGestures()
{
	std::vector<TouchGesture> result;
	if (worldCancelPending)
	{
		TouchGesture cancelled;
		cancelled.kind = TouchGestureKind::Cancelled;
		result.push_back(cancelled);
		worldCancelPending = false;
	}
	result.insert(result.end(), worldGestures.begin(), worldGestures.end());
	worldGestures.clear();
	return result;
}

static std::function<TouchRoute (int x, int y)> routeQuery;

void inputSetTouchRouteQuery(std::function<TouchRoute (int x, int y)> query)
{
	routeQuery = std::move(query);
}

size_t inputTouchFingersDown(TouchRoute route)
{
	return static_cast<size_t>(std::count_if(fingers.begin(), fingers.end(), [route](const TrackedFinger &f) { return f.route == route; }));
}

static TouchRoute routeAt(int x, int y)
{
	return (routeQuery) ? routeQuery(x, y) : TouchRoute::Ui;
}

static optional<uint64_t> pointerFinger;
static bool pointerPressed = false;

static uint64_t eventTimeMs(Uint64 timestampNs)
{
	return static_cast<uint64_t>(timestampNs / SDL_NS_PER_MS);
}

// Only direct touch devices (touchscreens) are recognized. Pens keep SDL's pen-to-mouse events, and mouse-made touch
// events and indirect devices (some trackpads) are ignored.
static bool isTouchscreen(SDL_TouchID touchID)
{
	if (touchID == WZ_SIMULATED_TOUCH_ID)
	{
		return true;
	}
	if (touchID == SDL_PEN_TOUCHID || touchID == SDL_MOUSE_TOUCHID)
	{
		return false;
	}
	return SDL_GetTouchDeviceType(touchID) == SDL_TOUCH_DEVICE_DIRECT;
}

/* Multi-finger gesture handling */

static bool nativePinchActive = false;
static TouchRoute nativePinchRoute = TouchRoute::World;

static void addToPendingTransform(TouchLane &lane, const TouchTransform &t, bool fromTouchscreen)
{
	TouchTransformUpdate update = lane.pendingTransform.value_or(TouchTransformUpdate());
	update.fromTouchscreen = fromTouchscreen;
	update.transform.scale *= t.scale;
	update.transform.translateX += t.translateX;
	update.transform.translateY += t.translateY;
	update.transform.rotate += t.rotate;
	update.transform.focalX = t.focalX;
	update.transform.focalY = t.focalY;
	lane.pendingTransform = update;
}

static Vector2i logicalPos(float x, float y)
{
	return Vector2i(static_cast<int>(x), static_cast<int>(y));
}

static void cancelPointerPress()
{
	if (pointerPressed)
	{
		inputCancelMouseButton(MOUSE_LMB);
		pointerPressed = false;
	}
}

// The first finger on the UI moves the pointer and holds the primary button, as a mouse would. Other fingers leave
// the pointer alone, and a cancel releases the button without a click.
static void updatePointer(const TouchEvent &event)
{
	switch (event.kind)
	{
		case TouchEventKind::Down:
		{
			if (!laneOf(TouchRoute::Ui).recognizer.idle())
			{
				return;
			}
			pointerFinger = event.fingerId;
			const Vector2i pos = logicalPos(event.x, event.y);
			inputSetMousePos(pos.x, pos.y);
			pointerPressed = true;
			inputSetMouseButton(MOUSE_LMB, true, pos);
			return;
		}
		case TouchEventKind::Move:
			if (pointerFinger == event.fingerId && pointerPressed)
			{
				const Vector2i pos = logicalPos(event.x, event.y);
				inputSetMousePos(pos.x, pos.y);
			}
			return;
		case TouchEventKind::Up:
			if (pointerPressed && pointerFinger == event.fingerId)
			{
				inputSetMouseButton(MOUSE_LMB, false, logicalPos(event.x, event.y));
				pointerPressed = false;
			}
			if (pointerFinger == event.fingerId)
			{
				pointerFinger.reset();
			}
			return;
		case TouchEventKind::Cancel:
			cancelPointerPress();
			if (pointerFinger == event.fingerId)
			{
				pointerFinger.reset();
			}
			return;
	}
}


void resetTouchGestureState()
{
	cancelPointerPress();
	pointerFinger.reset();
	fingers.clear();
	worldCancelPending = worldCancelPending || !laneOf(TouchRoute::World).recognizer.idle();
	const uint64_t now = eventTimeMs(SDL_GetTicksNS());
	for (TouchLane &lane : lanes)
	{
		lane.recognizer.cancelAll(now);
		lane.pendingTransform.reset();
		lane.transformActive = false;
	}
	for (TouchLane &lane : lanes)
	{
		std::ignore = lane.recognizer.takeGestures();
	}
	worldGestures.clear();
	nativePinchActive = false;
}

void inputHandleTouchFingerEvent(const SDL_TouchFingerEvent &touchFingerEvent)
{
	if (!isTouchscreen(touchFingerEvent.touchID))
	{
		return;
	}
	TouchEvent event;
	event.x = touchFingerEvent.x * static_cast<float>(screenWidth);
	event.y = touchFingerEvent.y * static_cast<float>(screenHeight);
	event.timeMs = eventTimeMs(touchFingerEvent.timestamp);
	switch (touchFingerEvent.type)
	{
		case SDL_EVENT_FINGER_DOWN:
			inputNoteTouchPointerInput();
			std::ignore = wzGamepadNotifyNonGamepadInput();
			event.kind = TouchEventKind::Down;
			break;
		case SDL_EVENT_FINGER_MOTION:
			event.kind = TouchEventKind::Move;
			break;
		case SDL_EVENT_FINGER_UP:
			event.kind = TouchEventKind::Up;
			break;
		case SDL_EVENT_FINGER_CANCELED:
			event.kind = TouchEventKind::Cancel;
			break;
		default:
			return;
	}
	debug(LOG_NEVER, "Finger event %u: %" PRIu64 " at (%f, %f)", static_cast<unsigned>(touchFingerEvent.type),
		static_cast<uint64_t>(touchFingerEvent.fingerID), event.x, event.y);

	auto finger = std::find_if(fingers.begin(), fingers.end(), [&touchFingerEvent](const TrackedFinger &f) {
		return f.touchID == touchFingerEvent.touchID && f.fingerID == touchFingerEvent.fingerID;
	});
	if (event.kind == TouchEventKind::Down)
	{
		if (finger != fingers.end())
		{
			// (a second down for a finger that is down: the first one's lift was lost)
			TouchEvent lost = event;
			lost.kind = TouchEventKind::Cancel;
			lost.fingerId = finger->id;
			if (finger->route == TouchRoute::Ui)
			{
				updatePointer(lost);
			}
			laneOf(finger->route).recognizer.handleEvent(lost);
			fingers.erase(finger);
		}
		const TouchRoute route = routeAt(static_cast<int>(event.x), static_cast<int>(event.y));
		finger = fingers.insert(fingers.end(), TrackedFinger{touchFingerEvent.touchID, touchFingerEvent.fingerID, nextFingerId++, route});
	}
	else if (finger == fingers.end())
	{
		// (a finger that was down before a reset)
		return;
	}
	event.fingerId = finger->id;
	const TouchRoute route = finger->route;
	if (event.kind == TouchEventKind::Up || event.kind == TouchEventKind::Cancel)
	{
		fingers.erase(finger);
	}
	if (route == TouchRoute::Ui)
	{
		updatePointer(event);
	}
	laneOf(route).recognizer.handleEvent(event);
}

void inputTouchEndFrame(Uint64 polledAtNs)
{
	const uint64_t now = eventTimeMs(polledAtNs);
	for (TouchLane &lane : lanes)
	{
		lane.recognizer.endFrame(now);
		TouchTransform transform;
		if (lane.recognizer.takeTransform(transform))
		{
			addToPendingTransform(lane, transform, true);
		}
		const bool wasActive = lane.transformActive;
		lane.transformActive = lane.recognizer.transforming();
		if (lane.transformActive && !lane.pendingTransform.has_value())
		{
			lane.pendingTransform = TouchTransformUpdate();
		}
		if (lane.transformActive && !wasActive)
		{
			lane.pendingTransform->began = true;
		}
	}
	// The UI side's gestures aren't used, since its first finger drives the pointer. The world side's are kept for
	// one frame.
	worldGestures = laneOf(TouchRoute::World).recognizer.takeGestures();
	std::ignore = laneOf(TouchRoute::Ui).recognizer.takeGestures();
}

optional<TouchTransformUpdate> consumeTouchTransform(TouchRoute route)
{
	TouchLane &lane = laneOf(route);
	auto result = lane.pendingTransform;
	const bool pinching = nativePinchActive && nativePinchRoute == route;
	if (lane.transformActive || pinching)
	{
		TouchTransformUpdate idle;
		idle.fromTouchscreen = lane.transformActive;
		idle.transform.focalX = (result) ? result->transform.focalX : 0.f;
		idle.transform.focalY = (result) ? result->transform.focalY : 0.f;
		lane.pendingTransform = idle;
	}
	else
	{
		lane.pendingTransform.reset();
	}
	return result;
}

#if defined(WZ_SDL_PINCH_EVENTS_SUPPORTED)
/*!
 * Handle native pinch events, which come from trackpads. They're ignored while a touchscreen finger is down, since
 * the recognizers handle touchscreen pinches. A pinch goes to the side under the pointer.
 */
void inputHandlePinchEvent(SDL_PinchFingerEvent *pinchEvent)
{
	switch (pinchEvent->type)
	{
		case SDL_EVENT_PINCH_BEGIN:
			if (anyTouchFingerDown())
			{
				break;
			}
			debug(LOG_INPUT, "Pinch event: begin");
			nativePinchActive = true;
			nativePinchRoute = routeAt(mouseX(), mouseY());
			addToPendingTransform(laneOf(nativePinchRoute), TouchTransform(), false);
			laneOf(nativePinchRoute).pendingTransform->began = true;
			break;
		case SDL_EVENT_PINCH_UPDATE:
			if (nativePinchActive && !anyTouchFingerDown())
			{
				debug(LOG_INPUT, "Pinch event: update (scale: %f)", pinchEvent->scale);
				TouchTransform pinch;
				pinch.scale = pinchEvent->scale;
				addToPendingTransform(laneOf(nativePinchRoute), pinch, false);
			}
			break;
		case SDL_EVENT_PINCH_END:
			if (nativePinchActive)
			{
				debug(LOG_INPUT, "Pinch event: end");
				nativePinchActive = false;
			}
			break;
		default:
			break;
	}
}
#endif
