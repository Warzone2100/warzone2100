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
 *  Touch input as the platform backend reports it to the game.
 */

#pragma once

#include "lib/framework/touchgestures.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include <nonstd/optional.hpp>

const TouchGestureTunables &inputTouchGestureTunables();
void inputSetTouchGestureTunables(const TouchGestureTunables &tunables);

/** Each finger on a touchscreen goes, from where it lands, to the UI or to the 3D view, and stays there until
 * it lifts. The fingers on each side make their own gestures and transforms. */
enum class TouchRoute : uint8_t
{
	Ui,
	World,
};
/** Sets the query that sends a finger, by the logical point where it lands, to the UI or to the 3D view.
 * Without one, every finger goes to the UI. A trackpad pinch is routed at the pointer. */
void inputSetTouchRouteQuery(std::function<TouchRoute (int x, int y)> query);
/** How many fingers are down on a side. */
size_t inputTouchFingersDown(TouchRoute route);

struct TouchTransformUpdate
{
	TouchTransform transform;
	bool fromTouchscreen = true;   ///< false for a trackpad pinch, which carries only a scale
	bool began = false;            ///< the first update of a transform
};
/** The two-finger transform (or trackpad pinch) on a side since the last call, while one is in progress and in the
 * frame it ends. Coordinates are logical pixels. */
nonstd::optional<TouchTransformUpdate> consumeTouchTransform(TouchRoute route);
/** The gestures of the fingers on the 3D view, recognized since the last call. */
std::vector<TouchGesture> inputTakeTouchGestures();
