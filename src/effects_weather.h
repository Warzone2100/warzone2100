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
/** @file effects_weather.h
 * Rain and snow drawn on the GPU in place of atmos.cpp's particles, when Weather is set to Enhanced.
 *
 * A fixed set of drops lives in a box around the view. Each drop's place comes from its index,
 * and it falls by its speed class's offset, which wraps around the box.
 * The CPU advances four offsets per frame.
 *
 * The box and the eye come from the caller once per frame, and the view's matrices and viewport when it is drawn.
 */

#ifndef __INCLUDED_SRC_EFFECTS_WEATHER_H__
#define __INCLUDED_SRC_EFFECTS_WEATHER_H__

#include "lib/framework/vector.h" // sets the GLM configuration before any GLM header
#include <glm/fwd.hpp>

/// True when weather is on and set to Enhanced
bool weatherEnhanced();

/// True while rain or snow is drawn, including while it starts and stops
bool weatherActive();

/// What all of a frame's views share
struct WeatherFrameInputs
{
	glm::vec2 boxCenter;   ///< map x and y (world units) of the area the drops cover
	glm::vec2 boxSize;     ///< its size along map x and y (world units)
	float countArea;       ///< the area that gets the data's count of drops (world units squared)
	glm::vec3 eyePosition; ///< drawn coordinates (x, height, -map y): drops fade in with distance from here
};

/// Once per frame: takes the frame's inputs and advances the drops (they stop while the game is paused)
void weatherBeginFrame(const WeatherFrameInputs& inputs);

/// Draws the drops into the current pass, for a view with these matrices and viewport size (pixels)
void weatherRecordView(const glm::mat4& projectionMatrix, const glm::mat4& viewMatrix, const glm::uvec2& viewportSize);

/// Re-reads the weather section of the particle data folder
void weatherReloadData();

/// Clears the drops and re-reads the particle data folder (level load, mission swaps, save load).
/// Weather already set on the first frame afterwards starts at full strength.
void weatherReset();

/// Releases GPU resources (program shutdown)
void weatherShutdown();

#endif // __INCLUDED_SRC_EFFECTS_WEATHER_H__
