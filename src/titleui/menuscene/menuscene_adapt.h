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
/** @file menuscene_adapt.h
 * The Design Bay adapted to the GPU's frame time: its render resolution, then (Auto) its quality level.
 */

#pragma once

namespace menuscene
{

enum class AdaptMode
{
	Off,            ///< as set (a quality given on the command line, or a capture)
	ResolutionOnly, ///< a fixed quality: the resolution only
	Full,           ///< Auto: the resolution, then the quality level
};

AdaptMode adaptMode();
/// Each update the scene is shown (before the redraw pacing: it may change the resolution). True when the quality
/// should go a level down now (`centerStage`: the unit is the showcase's focus - a drop waits for it not to be)
bool adaptUpdate(double dt, bool centerStage);
/// Each update, after the redraw pacing: whether this frame draws the scene in full (only those frames' times count)
void adaptNoteFrame(bool drawsScene);
/// Levels the quality has gone down this session (Auto)
int adaptQualityDrops();
/// The scene's render resolution (a fraction of its targets)
float adaptFraction();
/// The scene is put away: the resolution back to full (and the timing off, if this turned it on)
void adaptRelease();

} // namespace menuscene
