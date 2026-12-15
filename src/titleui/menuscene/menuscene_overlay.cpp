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
/** @file menuscene_overlay.cpp
 * Design Bay captions and exploded-view labels, drawn in the TitleUI pass under the menu widgets
 * (so they stay crisp at any render resolution).
 */

#include "menuscene_internal.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"

#include "../menu/menulayout.h"

#include <algorithm>
#include <cmath>

namespace menuscene
{

static PIELIGHT colourWithAlpha(uint8_t r, uint8_t g, uint8_t b, float alpha)
{
	return pal_RGBA(r, g, b, static_cast<uint8_t>(std::clamp(alpha, 0.f, 1.f) * 255.f));
}

static bool overlapsOccluder(const WzRect& rect)
{
	for (const auto& occluder : scene().hints.occluders)
	{
		if (rect.intersects(occluder))
		{
			return true;
		}
	}
	return false;
}

static void drawCaption()
{
	Scene& s = scene();
	const float alpha = s.caption.value * (1.f - s.dim.value);
	if (alpha <= 0.01f || s.captionWords.empty())
	{
		return;
	}
	const WzRect rect = s.hints.sceneRect.intersectionWith(MenuLayout::current().safeArea());
	const int margin = 44;

	// Measure: "BODY · PROPULSION · WEAPON", right-aligned at the bottom of the scene rect (its part in the safe area)
	// (in the smaller font if it doesn't fit, not at all if that doesn't fit either)
	auto measure = [](std::vector<std::unique_ptr<WzText>>& words, WzText& separator) {
		int width = 0;
		for (size_t i = 0; i < words.size(); ++i)
		{
			width += words[i]->width();
			if (i + 1 < words.size())
			{
				width += separator.width();
			}
		}
		return width;
	};
	WzText& separatorLarge = s.captionSeparator;
	WzText& separatorSmall = s.captionSeparatorSmall;
	const int available = rect.width() - 2 * margin;
	bool small = false;
	int totalWidth = measure(s.captionWords, separatorLarge);
	if (totalWidth > available)
	{
		small = true;
		totalWidth = measure(s.captionWordsSmall, separatorSmall);
		if (totalWidth > available)
		{
			return;
		}
	}
	auto& captionWords = small ? s.captionWordsSmall : s.captionWords;
	WzText& separator = small ? separatorSmall : separatorLarge;
	const int lineHeight = captionWords.front()->lineSize();
	int x = rect.x() + rect.width() - margin - totalWidth;
	x = std::max(x, rect.x() + margin);
	int y = rect.y() + rect.height() - margin - lineHeight / 2;

	if (overlapsOccluder(WzRect(x, y - lineHeight, totalWidth, lineHeight + 30)))
	{
		return; // no room on this layout
	}

	// A Nexus glitch: the kicker scrambles, the words jump and turn green
	const float glitch = touchesCaptionGlitch(s.time);
	const int step = static_cast<int>(std::floor(s.time * 12.0));
	auto jitter = [&](int salt) {
		if (glitch <= 0.f)
		{
			return 0;
		}
		const uint32_t h = (static_cast<uint32_t>(step) * 2654435761u) ^ (static_cast<uint32_t>(salt) * 40503u);
		return ((h >> 7) % 5 == 0) ? static_cast<int>((h >> 11) % 15) - 7 : 0;
	};

	// Kicker and a hairline above the caption
	const PIELIGHT accent = (glitch > 0.f) ? colourWithAlpha(70, 255, 110, alpha) : colourWithAlpha(110, 205, 240, alpha);
	if (glitch > 0.f)
	{
		WzText& scrambled = s.captionKickerGlitch;
		std::string text = _("UNIT DESIGN");
		static const char symbols[] = "#%&*/\\|<>01NEXUS";
		for (size_t i = 0; i < text.size(); ++i)
		{
			const uint32_t h = (static_cast<uint32_t>(step) * 2246822519u) ^ (static_cast<uint32_t>(i) * 3266489917u);
			if (text[i] != ' ' && (h >> 9) % 3 == 0)
			{
				text[i] = symbols[(h >> 13) % (sizeof(symbols) - 1)];
			}
		}
		scrambled.setText(WzString::fromUtf8(text), font_small);
		scrambled.render(static_cast<float>(x + jitter(99)), static_cast<float>(y - lineHeight - 6), accent);
	}
	else
	{
		s.captionKicker.render(static_cast<float>(x), static_cast<float>(y - lineHeight - 6), accent);
	}
	iV_Line(x, y - lineHeight + 2, x + totalWidth, y - lineHeight + 2, colourWithAlpha(110, 205, 240, alpha * 0.35f));

	for (size_t i = 0; i < captionWords.size(); ++i)
	{
		const bool conversion = (s.highlightKind == SwapKind::Conversion)
			&& (s.captionKinds[i] == SwapKind::Propulsion || s.captionKinds[i] == SwapKind::Weapon);
		const bool highlighted = s.captionHighlight.value > 0.01f && (s.captionKinds[i] == s.highlightKind || conversion);
		const float h = highlighted ? s.captionHighlight.value : 0.f;
		const float g = (jitter(static_cast<int>(i)) != 0) ? 1.f : 0.f;
		const PIELIGHT colour = pal_RGBA(
			static_cast<uint8_t>((235 - h * 110) * (1.f - 0.7f * g)),
			static_cast<uint8_t>(238 - h * 30),
			static_cast<uint8_t>(242 * (1.f - 0.55f * g)),
			static_cast<uint8_t>(std::clamp(alpha, 0.f, 1.f) * 255.f));
		captionWords[i]->render(static_cast<float>(x + jitter(static_cast<int>(i))), static_cast<float>(y), colour);
		x += captionWords[i]->width();
		if (i + 1 < captionWords.size())
		{
			separator.render(static_cast<float>(x), static_cast<float>(y), colourWithAlpha(120, 140, 160, alpha));
			x += separator.width();
		}
	}
}

/// `mountIsTurret`: the mount is all the turret has (a VTOL bomb bay), so it carries the turret's label
static const char* kindLabel(const PartDraw& draw, bool mountIsTurret)
{
	switch (draw.kind)
	{
	case PartKind::Propulsion: return _("PROPULSION");
	case PartKind::Body: return _("BODY");
	case PartKind::Mount:
		if (!mountIsTurret)
		{
			return nullptr;
		}
		// fallthrough
	case PartKind::Turret:
		switch (draw.turretKind)
		{
		case TurretKind::Weapon: return _("WEAPON");
		case TurretKind::Sensor: return _("SENSOR");
		case TurretKind::ECM: return _("ECM");
		case TurretKind::Construct: return _("CONSTRUCTOR");
		case TurretKind::Repair: return _("REPAIR");
		case TurretKind::Brain: return _("COMMANDER");
		}
		return nullptr;
	}
	return nullptr;
}

static std::string componentName(const PartDraw& draw)
{
	const Scene& s = scene();
	switch (draw.kind)
	{
	case PartKind::Propulsion: return s.design.propulsionName;
	case PartKind::Body: return s.design.bodyName;
	case PartKind::Mount:
	case PartKind::Turret:
		if (draw.slot >= 0 && static_cast<size_t>(draw.slot) < s.design.turrets.size())
		{
			return s.design.turrets[draw.slot].name;
		}
		return std::string();
	}
	return std::string();
}

/// The labels of the parts on show, laid out beside them (the label texts are made / refreshed as needed)
static std::vector<LabelPlacement> layoutPartLabels()
{
	Scene& s = scene();
	std::vector<LabelRequest> requests;
	size_t index = 0;
	auto hasTurret = [&s](int slot) {
		return std::any_of(s.frame.draws.begin(), s.frame.draws.end(), [slot](const PartDraw& d) {
			return d.hero && !d.leaving && !d.attachment && d.kind == PartKind::Turret && d.slot == slot;
		});
	};
	// One label a part: a part being built in place is drawn twice (built below the plane, its ghost above)
	std::vector<std::pair<PartKind, int>> labelled;
	for (const PartDraw& draw : s.frame.draws)
	{
		const char* kind = kindLabel(draw, draw.kind == PartKind::Mount && !hasTurret(draw.slot));
		if (kind == nullptr || !draw.hero || draw.leaving || draw.attachment || (draw.kind == PartKind::Propulsion && draw.slot > 0))
		{
			continue;
		}
		const std::pair<PartKind, int> part(draw.kind, draw.slot);
		if (std::find(labelled.begin(), labelled.end(), part) != labelled.end())
		{
			continue;
		}
		labelled.push_back(part);
		glm::vec2 anchor;
		if (!s.camera.project(draw.anchor, anchor))
		{
			continue;
		}
		const std::string name = componentName(draw);
		const std::string key = std::string(kind) + "\n" + name;
		if (s.labelTexts.size() < (index + 1) * 2)
		{
			s.labelTexts.resize((index + 1) * 2);
			s.labelStrings.resize(index + 1);
		}
		if (!s.labelTexts[index * 2] || s.labelStrings[index] != key)
		{
			s.labelStrings[index] = key;
			s.labelTexts[index * 2] = std::make_unique<WzText>(WzString::fromUtf8(kind), font_small);
			s.labelTexts[index * 2 + 1] = std::make_unique<WzText>(WzString::fromUtf8(name), font_regular_bold);
		}
		WzText& kindText = *s.labelTexts[index * 2];
		WzText& nameText = *s.labelTexts[index * 2 + 1];

		LabelRequest request;
		request.anchor = anchor;
		request.width = static_cast<float>(std::max(kindText.width(), nameText.width()));
		request.ascent = static_cast<float>(kindText.aboveBase());
		request.height = static_cast<float>(kindText.lineSize() + 2 + nameText.lineSize());
		request.id = index;
		requests.push_back(request);
		++index;
	}
	const WzRect area = s.hints.sceneRect.intersectionWith(MenuLayout::current().safeArea());
	return layoutLabels(requests, area, s.hints.occluders);
}

static void drawLabels()
{
	Scene& s = scene();
	const float alpha = s.labels.value * (1.f - s.dim.value);
	if (alpha <= 0.01f)
	{
		s.labelLayout.clear();
		return;
	}
	// While the labels fade out (the parts collapse, or the scene settles behind a menu screen) they stay where they
	// were rather than sliding together with their parts
	const bool fadingOut = s.labels.target() < 0.5f;
	std::vector<LabelPlacement> fresh = layoutPartLabels();
	if (fadingOut && !s.labelLayout.empty())
	{
		// Keep the held boxes. The leader lines still follow their parts.
		followAnchors(s.labelLayout, fresh);
	}
	else
	{
		s.labelLayout = std::move(fresh);
	}
	for (LabelPlacement label : s.labelLayout)
	{
		if (label.id * 2 + 1 >= s.labelTexts.size() || !s.labelTexts[label.id * 2] || !s.labelTexts[label.id * 2 + 1])
		{
			continue;
		}
		WzText& kindText = *s.labelTexts[label.id * 2];
		WzText& nameText = *s.labelTexts[label.id * 2 + 1];
		const float lineEndX = label.leftSide ? label.x + label.width + 6.f : label.x - 6.f;
		const float lineEndY = label.y + 10.f;
		const PIELIGHT lineColour = colourWithAlpha(110, 205, 240, alpha * 0.7f);
		iV_Line(static_cast<int>(label.anchor.x), static_cast<int>(label.anchor.y), static_cast<int>(lineEndX), static_cast<int>(lineEndY), lineColour);
		pie_BoxFill(static_cast<int>(label.anchor.x) - 2, static_cast<int>(label.anchor.y) - 2, static_cast<int>(label.anchor.x) + 2, static_cast<int>(label.anchor.y) + 2, lineColour);
		// (`y` is the kind's text position, and the name sits one line below)
		kindText.render(label.x, label.y, colourWithAlpha(110, 205, 240, alpha));
		nameText.render(label.x, label.y + kindText.lineSize() + 2.f, colourWithAlpha(240, 242, 245, alpha));
	}
}

void overlayRender()
{
	drawLabels();
	drawCaption();
}

} // namespace menuscene
