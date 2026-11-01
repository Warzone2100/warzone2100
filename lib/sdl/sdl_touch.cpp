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

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/ivis_opengl/screen.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <vector>

/* Touch / finger handling */

// Struct to store cached state of each active finger
struct TrackedFinger
{
	SDL_FingerID id;
	float currentX;
	float currentY;
	float previousX;
	float previousY;
};
static std::vector<TrackedFinger> touchPoints;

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

void resetTouchGestureState()
{
	touchPoints.clear();
	pinchScaleCumulative.reset();
	pinchActive = PinchActiveState::Inactive;
	panScreenPointsCumulative.reset();
	panActive = false;
}

// Helper to compute Euclidean distance between two arbitrary points
static float calculateEuclideanDistance(float x1, float y1, float x2, float y2)
{
	return std::sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1));
}

void inputHandleTouchFingerEvent(const SDL_TouchFingerEvent &touchFingerEvent)
{
	switch (touchFingerEvent.type)
	{
		case SDL_EVENT_FINGER_DOWN:
			inputNoteTouchPointerInput();
			// Register new finger contact. Store incoming position as both current and previous.
			debug(LOG_NEVER, "Finger down: %" PRIu64, touchFingerEvent.fingerID);
			touchPoints.push_back({
				touchFingerEvent.fingerID,
				touchFingerEvent.x, touchFingerEvent.y,
				touchFingerEvent.x, touchFingerEvent.y
			});
			break;
		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED:
		{
			// Evict finger contact on lift
			debug(LOG_NEVER, "Finger up: %" PRIu64, touchFingerEvent.fingerID);

			// 1. Reorder elements and get the logical end
			auto remove_it = std::remove_if(touchPoints.begin(), touchPoints.end(), [&](const TrackedFinger& f) { return f.id == touchFingerEvent.fingerID; });

			// 2. Check if the iterator reached the end
			bool items_erased = (remove_it != touchPoints.end());

			// 3. Physically erase the elements
			if (items_erased)
			{
				touchPoints.erase(remove_it, touchPoints.end());

				if (pinchActive == PinchActiveState::Active_SDLFingerEvents)
				{
					pinchActive = PinchActiveState::Inactive;
				}
				panActive = false;
			}
			break;
		}

		case SDL_EVENT_FINGER_MOTION:
			// Update specific finger positioning tracking matching this hardware interaction id
			for (auto& f : touchPoints)
			{
				if (f.id == touchFingerEvent.fingerID)
				{
					f.previousX = f.currentX;
					f.previousY = f.currentY;
					f.currentX = touchFingerEvent.x;
					f.currentY = touchFingerEvent.y;
					break;
				}
			}

			// If exactly two fingers are actively tracing the display screen, calculate two-finger gestures
			if (touchPoints.size() == 2)
			{
				debug(LOG_NEVER, "FingerEvent: Moving %zu fingers", touchPoints.size());

				const auto& f1 = touchPoints[0];
				const auto& f2 = touchPoints[1];

				if (pinchActive == PinchActiveState::Inactive || pinchActive == PinchActiveState::Active_SDLFingerEvents)
				{
					// CALCULATE PINCH (SCALE DELTA)
					float previousDistance = calculateEuclideanDistance(f1.previousX, f1.previousY, f2.previousX, f2.previousY);
					float currentDistance  = calculateEuclideanDistance(f1.currentX, f1.currentY, f2.currentX, f2.currentY);

					// Prevent division-by-zero crashes if fingers overlap precisely
					if (previousDistance > 0.0001f && currentDistance > 0.0001f)
					{
						float scaleFactor = currentDistance / previousDistance;
						debug(LOG_INPUT, "FingerEvent Pinch Scale: %f", scaleFactor);

						pinchScaleCumulative = pinchScaleCumulative.value_or(1.0f) * scaleFactor;
						pinchActive = PinchActiveState::Active_SDLFingerEvents;
					}
				}

				// CALCULATE PAN (CENTROID TRANSLATION DELTA)
				// Find the average center midpoint of the old step vs the current step
				float previousCenterY = (f1.previousY + f2.previousY) * 0.5f;
				float previousCenterX = (f1.previousX + f2.previousX) * 0.5f;

				float currentCenterX  = (f1.currentX + f2.currentX) * 0.5f;
				float currentCenterY  = (f1.currentY + f2.currentY) * 0.5f;

				float deltaX = currentCenterX - previousCenterX;
				float deltaY = currentCenterY - previousCenterY;

				float deltaXScreenPoints = (deltaX * screenWidth);
				float deltaYScreenPoints = (deltaY * screenHeight);

				debug(LOG_NEVER, "FingerEvent Pan: (deltaXScreenPts: %f, deltaYScreenPts: %f)", deltaXScreenPoints, deltaYScreenPoints);

				auto updatedPanDelta = panScreenPointsCumulative.value_or(PanGestureDeltaScreenPts{0.f, 0.f});
				updatedPanDelta.deltaX += deltaXScreenPoints;
				updatedPanDelta.deltaY += deltaYScreenPoints;
				panScreenPointsCumulative = updatedPanDelta;
				panActive = true;
			}
			break;

		default:
			break;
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
 * Handle pinch events
 */
void inputHandlePinchEvent(SDL_PinchFingerEvent *pinchEvent)
{
	switch (pinchEvent->type)
	{
		case SDL_EVENT_PINCH_BEGIN:
			debug(LOG_INPUT, "Pinch event: begin");
			pinchActive = PinchActiveState::Active_SDLPinchEvent; // native pinch events always take precedence over calculated finger pinch events
			pinchScaleCumulative = pinchScaleCumulative.value_or(1.0f);
			break;
		case SDL_EVENT_PINCH_UPDATE:
			if (pinchActive == PinchActiveState::Active_SDLPinchEvent)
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
