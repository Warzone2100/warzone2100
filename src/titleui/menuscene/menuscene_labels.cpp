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
/** @file menuscene_labels.cpp
 * Part label layout (see menuscene_labels.h).
 */

#include "menuscene_labels.h"

#include <algorithm>

namespace menuscene
{

static bool overlapsAny(const std::vector<WzRect>& occluders, float x, float y, float w, float h)
{
	const WzRect rect(static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), static_cast<int>(h));
	for (const auto& occluder : occluders)
	{
		if (rect.intersects(occluder))
		{
			return true;
		}
	}
	return false;
}

std::vector<LabelPlacement> layoutLabels(const std::vector<LabelRequest>& requests, const WzRect& area, const std::vector<WzRect>& occluders)
{
	std::vector<LabelPlacement> labels;
	labels.reserve(requests.size());
	for (const LabelRequest& request : requests)
	{
		LabelPlacement label;
		label.anchor = request.anchor;
		label.width = request.width;
		label.ascent = request.ascent;
		label.height = request.height;
		label.id = request.id;
		const float lead = std::max(80.f, area.width() * 0.22f);
		label.y = request.anchor.y - 18.f;
		label.x = request.anchor.x + lead;
		const bool rightFits = label.x + label.width <= area.x() + area.width() - 16
			&& !overlapsAny(occluders, label.x, label.y - label.ascent, label.width, label.height);
		if (!rightFits)
		{
			label.x = request.anchor.x - lead - label.width;
			label.leftSide = true;
		}
		labels.push_back(label);
	}

	// Stack each side top to bottom: a label starts below the one above it
	const float gap = 6.f;
	const float top = static_cast<float>(area.y()) + 8.f;
	const float bottom = static_cast<float>(area.y() + area.height()) - 8.f;
	for (bool left : {false, true})
	{
		std::vector<LabelPlacement*> side;
		for (auto& label : labels)
		{
			if (label.leftSide == left)
			{
				side.push_back(&label);
			}
		}
		std::sort(side.begin(), side.end(), [](const LabelPlacement* a, const LabelPlacement* b) {
			return (a->y != b->y) ? (a->y < b->y) : (a->anchor.x < b->anchor.x);
		});
		// (positions are text baselines, and boxes start `ascent` above them)
		float nextFree = top;
		for (auto* label : side)
		{
			label->y = std::max(label->y, nextFree + label->ascent);
			nextFree = label->y - label->ascent + label->height + gap;
		}
		// Pushed past the bottom: pull the stack back up from the bottom (never above the top)
		float allowedBottom = bottom;
		for (auto it = side.rbegin(); it != side.rend(); ++it)
		{
			LabelPlacement* label = *it;
			const float boxTop = label->y - label->ascent;
			if (boxTop + label->height > allowedBottom)
			{
				label->y = allowedBottom - label->height + label->ascent;
			}
			allowedBottom = label->y - label->ascent - gap;
		}
		for (auto* label : side)
		{
			label->y = std::max(label->y, top + label->ascent);
		}
	}
	return labels;
}

void followAnchors(std::vector<LabelPlacement>& held, const std::vector<LabelPlacement>& fresh)
{
	for (LabelPlacement& label : held)
	{
		for (const LabelPlacement& now : fresh)
		{
			if (now.id == label.id)
			{
				label.anchor = now.anchor;
				break;
			}
		}
	}
}

} // namespace menuscene
