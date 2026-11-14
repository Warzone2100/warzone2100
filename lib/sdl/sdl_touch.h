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

/** \file
 *  Touch input from SDL finger and pinch events.
 */

#pragma once

#include <SDL3/SDL.h>

#if SDL_VERSION_ATLEAST(3, 3, 4)
# define WZ_SDL_PINCH_EVENTS_SUPPORTED
#endif

// The touch device ID of the finger events wzSimulateTouch() makes
constexpr SDL_TouchID WZ_SIMULATED_TOUCH_ID = static_cast<SDL_TouchID>(0x575A54);

void inputHandleTouchFingerEvent(const SDL_TouchFingerEvent &touchFingerEvent);
// Fires the gesture timers due by polledAtNs and collects the frame's gestures. Called once per frame, after the
// frame's events, with SDL_GetTicksNS() from just before they were polled. A finger event stamped during the poll
// is only read with the next frame's events, and a timer mustn't fire ahead of it.
void inputTouchEndFrame(Uint64 polledAtNs);
#if defined(WZ_SDL_PINCH_EVENTS_SUPPORTED)
void inputHandlePinchEvent(SDL_PinchFingerEvent *pinchEvent);
#endif
// Ends every touch and gesture in progress. If fingers were down on the 3D view, the world side gets a Cancelled
// gesture.
void resetTouchGestureState();
