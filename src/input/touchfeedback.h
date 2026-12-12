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

#ifndef __INCLUDED_SRC_INPUT_TOUCHFEEDBACK_H__
#define __INCLUDED_SRC_INPUT_TOUCHFEEDBACK_H__

#include <cstdint>

// A ring under a finger resting on the 3D view: it shows once the selection box is armed and fills until the
// long-press, at the given delays since the touch began. It goes once no finger is left on the 3D view, and isn't
// drawn while the game is paused.
void touchFeedbackArmed(float x, float y, uint32_t armDelayMs, uint32_t longPressDelayMs);
// The same ring under a held pen tip, at the given times since it touched down. It goes with the tip's press.
void touchFeedbackPenArmed(float x, float y, uint32_t heldMs, uint32_t longPressDelayMs);
// The resting touch or pen moved on (a drag, a tap, a long-press or a cancel)
void touchFeedbackEnded();

void touchFeedbackShutdown();

#endif // __INCLUDED_SRC_INPUT_TOUCHFEEDBACK_H__
