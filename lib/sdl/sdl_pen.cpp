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

#include "sdl_pen.h"
#include "sdl_backend_private.h"
#include "sdl_gamepad.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"

#include <algorithm>
#include <cmath>
#include <limits>

// A pen acts as the mouse:
// - The tip is the left button, or the right button while the first barrel button is held.
// - A click of the first barrel button while hovering is a right-click.
// - The second barrel button is the middle button.
// - The eraser presses no button (see inputPenEraserPressed).
// While one pen holds a button, other pens are ignored.

static SDL_PenID holdingPen = 0;				// the pen that last moved the pointer
static MOUSE_KEY_CODE tipButton = MOUSE_END;	// held by the tip
static bool middleDown = false;
static bool barrelClickPending = false;			// the first barrel button went down while hovering
static PenTipPress tipPress;					// while tipButton is MOUSE_LMB
static uint64_t tipDownAt = 0;					// SDL_GetTicks()

static bool penHoldsButtons()
{
	return tipButton != MOUSE_END || middleDown;
}

static bool otherPenHoldsButtons(SDL_PenID pen)
{
	return penHoldsButtons() && pen != holdingPen;
}

static void notePenInput(SDL_PenID pen)
{
	inputNotePenPointerInput();
	wzGamepadNotifyNonGamepadInput();
	if (!penHoldsButtons())
	{
		holdingPen = pen;
	}
}

// Ends the held presses without a release
static void cancelButtons()
{
	if (tipButton != MOUSE_END)
	{
		inputCancelMouseButton(tipButton);
		tipButton = MOUSE_END;
	}
	if (middleDown)
	{
		inputCancelMouseButton(MOUSE_MMB);
		middleDown = false;
	}
	barrelClickPending = false;
}

optional<PenTipPress> inputPenTipPress()
{
	if (tipButton != MOUSE_LMB)
	{
		return nullopt;
	}
	PenTipPress press = tipPress;
	press.heldMs = static_cast<uint32_t>(std::min<uint64_t>(SDL_GetTicks() - tipDownAt, std::numeric_limits<uint32_t>::max()));
	return press;
}

void inputPenCancelTipPress()
{
	if (tipButton == MOUSE_LMB)
	{
		inputCancelMouseButton(MOUSE_LMB);
		tipButton = MOUSE_END;
	}
}

void inputInitialisePen()
{
	if (!SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "0"))
	{
		debug(LOG_WARNING, "Failed to set hint: SDL_HINT_PEN_MOUSE_EVENTS");
	}
}

void inputHandlePenEvent(const SDL_Event &event)
{
	switch (event.type)
	{
		case SDL_EVENT_PEN_PROXIMITY_OUT:
			if (event.pproximity.which == holdingPen)
			{
				cancelButtons();
			}
			break;
		case SDL_EVENT_PEN_MOTION:
			if (otherPenHoldsButtons(event.pmotion.which))
			{
				break;
			}
			notePenInput(event.pmotion.which);
			{
				const Vector2i pos = inputLogicalPosFromWindow(event.pmotion.x, event.pmotion.y);
				inputSetMousePos(pos.x, pos.y);
				if (tipButton == MOUSE_LMB)
				{
					const float distance = std::hypot(static_cast<float>(pos.x - tipPress.pos.x), static_cast<float>(pos.y - tipPress.pos.y));
					tipPress.travel = std::max(tipPress.travel, distance);
				}
			}
			break;
		case SDL_EVENT_PEN_DOWN:
		{
			if (otherPenHoldsButtons(event.ptouch.which))
			{
				break;
			}
			notePenInput(event.ptouch.which);
			const Vector2i pos = inputLogicalPosFromWindow(event.ptouch.x, event.ptouch.y);
			if (event.ptouch.eraser)
			{
				inputSetMousePos(pos.x, pos.y);
				inputNotePenEraserTouch();
				break;
			}
			if (tipButton == MOUSE_END)
			{
				tipButton = (event.ptouch.pen_state & SDL_PEN_INPUT_BUTTON_1) ? MOUSE_RMB : MOUSE_LMB;
				barrelClickPending = false;
				tipPress = PenTipPress();
				tipPress.pos = pos;
				tipDownAt = SDL_GetTicks();
				inputSetMouseButton(tipButton, true, pos);
			}
			break;
		}
		case SDL_EVENT_PEN_UP:
			if (event.ptouch.which == holdingPen && !event.ptouch.eraser && tipButton != MOUSE_END)
			{
				inputSetMouseButton(tipButton, false, inputLogicalPosFromWindow(event.ptouch.x, event.ptouch.y));
				tipButton = MOUSE_END;
			}
			break;
		case SDL_EVENT_PEN_BUTTON_DOWN:
		{
			if (otherPenHoldsButtons(event.pbutton.which))
			{
				break;
			}
			notePenInput(event.pbutton.which);
			if (event.pbutton.button == 1)
			{
				// A press the tip started keeps its button
				barrelClickPending = (tipButton == MOUSE_END);
			}
			else if (event.pbutton.button == 2 && !middleDown)
			{
				middleDown = true;
				inputSetMouseButton(MOUSE_MMB, true, inputLogicalPosFromWindow(event.pbutton.x, event.pbutton.y));
			}
			break;
		}
		case SDL_EVENT_PEN_BUTTON_UP:
		{
			if (event.pbutton.which != holdingPen)
			{
				break;
			}
			const Vector2i pos = inputLogicalPosFromWindow(event.pbutton.x, event.pbutton.y);
			if (event.pbutton.button == 1 && barrelClickPending)
			{
				barrelClickPending = false;
				inputSetMouseButton(MOUSE_RMB, true, pos);
				inputSetMouseButton(MOUSE_RMB, false, pos);
			}
			else if (event.pbutton.button == 2 && middleDown)
			{
				middleDown = false;
				inputSetMouseButton(MOUSE_MMB, false, pos);
			}
			break;
		}
		default:
			break;
	}
}
