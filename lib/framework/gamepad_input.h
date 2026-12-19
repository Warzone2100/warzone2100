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
/** @file
 *  Gamepad input state access functions.
 */

#ifndef __INCLUDED_LIB_FRAMEWORK_GAMEPAD_INPUT_H__
#define __INCLUDED_LIB_FRAMEWORK_GAMEPAD_INPUT_H__

#include <vector>

enum GAMEPAD_INPUT
{
	// physical buttons, following the SDL gamepad layout
	GPAD_BTN_SOUTH,           // A on an Xbox-style pad
	GPAD_BTN_EAST,            // B
	GPAD_BTN_WEST,            // X
	GPAD_BTN_NORTH,           // Y
	GPAD_BTN_BACK,
	GPAD_BTN_GUIDE,
	GPAD_BTN_START,
	GPAD_BTN_LEFT_STICK,
	GPAD_BTN_RIGHT_STICK,
	GPAD_BTN_LEFT_SHOULDER,
	GPAD_BTN_RIGHT_SHOULDER,
	GPAD_BTN_DPAD_UP,
	GPAD_BTN_DPAD_DOWN,
	GPAD_BTN_DPAD_LEFT,
	GPAD_BTN_DPAD_RIGHT,

	// synthesized from a trigger crossing its press threshold
	GPAD_BTN_LEFT_TRIGGER,
	GPAD_BTN_RIGHT_TRIGGER,

	// synthesized from stick deflection crossing its press threshold
	GPAD_BTN_LSTICK_UP,
	GPAD_BTN_LSTICK_DOWN,
	GPAD_BTN_LSTICK_LEFT,
	GPAD_BTN_LSTICK_RIGHT,
	GPAD_BTN_RSTICK_UP,
	GPAD_BTN_RSTICK_DOWN,
	GPAD_BTN_RSTICK_LEFT,
	GPAD_BTN_RSTICK_RIGHT,

	GPAD_BTN_MAX
};

enum GAMEPAD_AXIS
{
	GPAD_AXIS_LEFT_X,
	GPAD_AXIS_LEFT_Y,
	GPAD_AXIS_RIGHT_X,
	GPAD_AXIS_RIGHT_Y,
	GPAD_AXIS_LEFT_TRIGGER,
	GPAD_AXIS_RIGHT_TRIGGER,

	GPAD_AXIS_MAX
};

// State queries. All return inert values (false or 0) when gamepad support is
// disabled or no controller is connected.
bool gamepadIsConnected();

// Whether the gamepad is the most recent input source (vs the mouse/keyboard)
bool isGamepadActiveInput();

// Whether the right stick is currently scrolling the widget under the cursor
bool gamepadRightStickConsumedByUI();

// While capture mode is on, no new click or key synthesis starts from gamepad
// buttons, so a binding-capture UI can read raw presses. In-flight synthetic
// input still releases normally
void gamepadSetCaptureMode(bool enabled);
bool gamepadInCaptureMode();

// While text entry mode is on (an on-screen keyboard is up), only the
// south button still synthesizes a click - to press the key under the
// cursor - and the other buttons are left for typing shortcuts. In-flight
// synthetic input still releases normally
void gamepadSetTextEntryMode(bool enabled);
bool gamepadInTextEntryMode();

// Sets this frame's cursor attraction target in logical screen coordinates.
// The target expires after the next cursor update, so callers refresh it
// every frame it should apply
void gamepadSetCursorMagnetTarget(int screenX, int screenY, int screenRadius);

// A quick flick of the cursor stick requests a hop to whatever lies in the
// flicked direction. Returns the normalized direction and the cursor position
// where the gesture began, once per flick - an unconsumed flick expires after
// a frame
bool gamepadConsumePendingCursorFlick(float& outDirX, float& outDirY, int& outStartX, int& outStartY);

// While a movement gesture may still become a flick, reports its direction
// and starting cursor position so the prospective hop target can be anchored
bool gamepadGetActiveCursorFlick(float& outDirX, float& outDirY, int& outStartX, int& outStartY);

// Sets this frame's prospective hop target - the cursor parks on it when the
// gesture reaches it, so an actual flick lands with no jump. Expires after
// the next cursor update, like the magnet target
void gamepadSetCursorFlickAnchor(int screenX, int screenY);

// Glides the cursor to the given logical screen position - any new stick
// input cancels the glide
void gamepadCursorHopTo(int screenX, int screenY);

// Moves the cursor to the given logical screen position at once
void gamepadCursorJumpTo(int screenX, int screenY);

// Whether the connected controller reports rumble support
bool gamepadHasRumble();

enum class GamepadPowerState
{
	Unknown,
	OnBattery,
	Wired,     ///< no battery: powered by its cable
	Charging,
	Charged
};

struct GamepadPowerInfo
{
	GamepadPowerState state = GamepadPowerState::Unknown;
	int percent = -1; ///< the battery's charge, 0 to 100 (-1: not known)
};

// The connected controller's power, as far as it reports it
GamepadPowerInfo gamepadPowerInfo();

// Rumbles the connected controller, strengths 0..1 per motor. A no-op when
// rumble is disabled, unsupported, or the gamepad is not the active input
// source
void gamepadRumble(float lowFrequencyStrength, float highFrequencyStrength, unsigned int durationMs);

bool gamepadButtonDown(GAMEPAD_INPUT button);      // held this frame
bool gamepadButtonPressed(GAMEPAD_INPUT button);   // went down this frame
bool gamepadButtonReleased(GAMEPAD_INPUT button);  // went up this frame

// Raw device state, unaffected by overlays swallowing the logical input state
bool gamepadButtonPhysicallyDown(GAMEPAD_INPUT button);

// Whether a synthetic mouse button press from a gamepad button is still held.
// More reliable than mouseDown for drag detection, since a double-click press
// ages out of the mouse state while the button remains held
bool gamepadSyntheticClickHeld();

// Deadzone-adjusted axis value. Sticks are -1..1 and triggers are 0..1
float gamepadAxis(GAMEPAD_AXIS axis);

// Display name for a button. Face buttons use the connected controller's
// labels, everything else falls back to generic Xbox-style names
const char* gamepadButtonName(GAMEPAD_INPUT button);

// Name of the connected controller, or an empty string with none present
const char* gamepadDeviceName();

// Stable GUID string identifying the connected controller model, or an empty
// string with none present
const char* gamepadDeviceGUID();

// Renders a glyph image for a button on the connected controller into tightly
// packed RGBA pixels. Stick-direction buttons render the whole stick and the
// triggers render their trigger art. Returns false when no glyph is available
bool gamepadGetButtonGlyph(GAMEPAD_INPUT button, unsigned int size, std::vector<unsigned char>& outRGBA, unsigned int& outWidth, unsigned int& outHeight);

#endif // __INCLUDED_LIB_FRAMEWORK_GAMEPAD_INPUT_H__
