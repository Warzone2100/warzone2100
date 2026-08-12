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
/** @file menuscene_labels.h
 * Laying out part labels (an exploded view's callouts): each label beside its part, stacked so none overlap, inside
 * an area and off the panels over it. Only geometry: the caller measures and draws the text.
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)
#include "lib/framework/geometry.h"

#include <glm/glm.hpp>

#include <vector>

namespace menuscene
{

/// A label to place (UI coordinates)
struct LabelRequest
{
	glm::vec2 anchor = glm::vec2(0.f); ///< the part (where the leader line starts)
	float width = 0.f;
	float ascent = 0.f; ///< how far the box starts above the first line's baseline
	float height = 0.f;
	size_t id = 0;      ///< the caller's (which text it is)
};

/// A label, placed (UI coordinates)
struct LabelPlacement
{
	glm::vec2 anchor = glm::vec2(0.f); ///< the part
	float x = 0.f;                     ///< left edge
	float y = 0.f;                     ///< the first line's baseline
	float ascent = 0.f;                ///< the box starts this far above `y`
	float width = 0.f;
	float height = 0.f;
	bool leftSide = false;             ///< left of its part (the leader line ends at the label's right edge)
	size_t id = 0;
};

/// Places each label beside its part: on the right, or on the left when the right has no room (past the area's
/// edge, or on an occluder). Each side is stacked top to bottom so no two overlap, pulled back up if it runs past the
/// area's bottom, and kept below its top.
std::vector<LabelPlacement> layoutLabels(const std::vector<LabelRequest>& requests, const WzRect& area, const std::vector<WzRect>& occluders);

/// For labels fading out: keeps the `held` boxes where they were, and only moves their anchors to where `fresh` (a
/// new layout) has them, so the leader lines still follow the parts
void followAnchors(std::vector<LabelPlacement>& held, const std::vector<LabelPlacement>& fresh);

} // namespace menuscene
