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
#include "lib/framework/touchgestures.h"
#include "lib/ivis_opengl/screen.h"

#include <cinttypes>
#include <tuple>

static TouchGestureRecognizer recognizer;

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

enum class PinchActiveState
{
	Inactive,
	Active_SDLPinchEvent,
	Active_SDLFingerEvents
};

// Pinch gesture input status
static optional<float> pinchScaleCumulative = nullopt;
static PinchActiveState pinchActive = PinchActiveState::Inactive;

// Pan gesture input status
static optional<PanGestureDeltaScreenPts> panScreenPointsCumulative = nullopt;
static bool panActive = false;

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

// The first finger of a touch moves the pointer and holds the primary button, as a mouse would. Other fingers leave
// it alone, and a cancel releases the button without a click.
static void updatePointer(const TouchEvent &event)
{
	switch (event.kind)
	{
		case TouchEventKind::Down:
		{
			if (!recognizer.idle())
			{
				return;
			}
			std::ignore = wzGamepadNotifyNonGamepadInput();
			pointerFinger = event.fingerId;
			pointerPressed = true;
			const Vector2i pos = logicalPos(event.x, event.y);
			inputSetMousePos(pos.x, pos.y);
			inputSetMouseButton(MOUSE_LMB, true, pos);
			return;
		}
		case TouchEventKind::Move:
			if (pointerPressed && pointerFinger == event.fingerId)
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
	recognizer.cancelAll(eventTimeMs(SDL_GetTicksNS()));
	std::ignore = recognizer.takeGestures();
	pinchScaleCumulative.reset();
	pinchActive = PinchActiveState::Inactive;
	panScreenPointsCumulative.reset();
	panActive = false;
}

void inputHandleTouchFingerEvent(const SDL_TouchFingerEvent &touchFingerEvent)
{
	if (!isTouchscreen(touchFingerEvent.touchID))
	{
		return;
	}
	TouchEvent event;
	event.fingerId = static_cast<uint64_t>(touchFingerEvent.fingerID);
	event.x = touchFingerEvent.x * static_cast<float>(screenWidth);
	event.y = touchFingerEvent.y * static_cast<float>(screenHeight);
	event.timeMs = eventTimeMs(touchFingerEvent.timestamp);
	switch (touchFingerEvent.type)
	{
		case SDL_EVENT_FINGER_DOWN:
			inputNoteTouchPointerInput();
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
	debug(LOG_NEVER, "Finger event %u: %" PRIu64 " at (%f, %f)", static_cast<unsigned>(touchFingerEvent.type), event.fingerId,
		event.x, event.y);
	updatePointer(event);
	recognizer.handleEvent(event);
}

void inputTouchEndFrame(Uint64 polledAtNs)
{
	recognizer.endFrame(eventTimeMs(polledAtNs));
	std::ignore = recognizer.takeGestures();

	TouchTransform transform;
	if (recognizer.takeTransform(transform))
	{
		if (pinchActive != PinchActiveState::Active_SDLPinchEvent)
		{
			pinchScaleCumulative = pinchScaleCumulative.value_or(1.0f) * transform.scale;
		}
		auto updatedPanDelta = panScreenPointsCumulative.value_or(PanGestureDeltaScreenPts{0.f, 0.f});
		updatedPanDelta.deltaX += transform.translateX;
		updatedPanDelta.deltaY += transform.translateY;
		panScreenPointsCumulative = updatedPanDelta;
	}
	if (recognizer.transforming())
	{
		if (pinchActive != PinchActiveState::Active_SDLPinchEvent)
		{
			pinchActive = PinchActiveState::Active_SDLFingerEvents;
		}
		panActive = true;
	}
	else
	{
		if (pinchActive == PinchActiveState::Active_SDLFingerEvents)
		{
			pinchActive = PinchActiveState::Inactive;
		}
		panActive = false;
	}
}

// Returns a float if pinch gesture is in progress
optional<float> consumePinchGestureScaleUpdate()
{
	auto result = pinchScaleCumulative;
	if (pinchActive != PinchActiveState::Inactive)
	{
		pinchScaleCumulative = 1.0f;
	}
	else
	{
		pinchScaleCumulative.reset();
	}
	return result;
}

optional<PanGestureDeltaScreenPts> consumePanGestureDeltaUpdate()
{
	auto result = panScreenPointsCumulative;
	if (panActive)
	{
		panScreenPointsCumulative = PanGestureDeltaScreenPts{0.f,0.f};
	}
	else
	{
		panScreenPointsCumulative.reset();
	}
	return result;
}

#if defined(WZ_SDL_PINCH_EVENTS_SUPPORTED)
/*!
 * Handle pinch events. They're used only while no touchscreen finger is down: the recognizer owns touchscreen
 * pinches, so native pinch events come from trackpads.
 */
void inputHandlePinchEvent(SDL_PinchFingerEvent *pinchEvent)
{
	switch (pinchEvent->type)
	{
		case SDL_EVENT_PINCH_BEGIN:
			if (!recognizer.idle())
			{
				break;
			}
			debug(LOG_INPUT, "Pinch event: begin");
			pinchActive = PinchActiveState::Active_SDLPinchEvent;
			pinchScaleCumulative = pinchScaleCumulative.value_or(1.0f);
			break;
		case SDL_EVENT_PINCH_UPDATE:
			if (pinchActive == PinchActiveState::Active_SDLPinchEvent && recognizer.idle())
			{
				debug(LOG_INPUT, "Pinch event: update (scale: %f)", pinchEvent->scale);
				pinchScaleCumulative = pinchScaleCumulative.value_or(1.0f) * pinchEvent->scale;
			}
			break;
		case SDL_EVENT_PINCH_END:
			if (pinchActive == PinchActiveState::Active_SDLPinchEvent)
			{
				debug(LOG_INPUT, "Pinch event: end");
				pinchActive = PinchActiveState::Inactive;
			}
			break;
		default:
			break;
	}
}
#endif
