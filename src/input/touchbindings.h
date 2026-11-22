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

#ifndef __INCLUDED_SRC_INPUT_TOUCHBINDINGS_H__
#define __INCLUDED_SRC_INPUT_TOUCHBINDINGS_H__

struct TouchGesture;

// A mode that changes what touches in the 3D view mean while it's active (ex. placing a building). The handlers
// return whether they took the gesture. Gestures a mode doesn't take get the default bindings.
class WorldTouchMode
{
public:
	virtual ~WorldTouchMode() = default;
	virtual bool active() const = 0;
	// Called once per frame while active
	virtual void update() { }
	// Called once per frame while not active
	virtual void idle() { }
	virtual bool tap(const TouchGesture &) { return false; }
	virtual bool longPress(const TouchGesture &) { return false; }
	virtual bool twoFingerTap(const TouchGesture &) { return false; }
	// A drag the mode takes at its DragBegin gets the rest of the drag, and the Cancelled that may end it
	virtual bool drag(const TouchGesture &) { return false; }
	virtual void cancelled() { }
};

// Acts on the gestures of the fingers on the 3D view. Called once per frame from the game input processing.
void touchProcessWorldBindings();
// Ends whatever touches in the 3D view were doing, for a new game
void touchBindingsGameStarted();
void touchBindingsShutdown();

#endif // __INCLUDED_SRC_INPUT_TOUCHBINDINGS_H__
