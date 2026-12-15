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

// The Modern menu skin: the Modern HUD's look (its accent and panel tint), panels of frosted glass over the Design
// Bay, and chamfered (or rounded) corners

#include "menuskin.h"

#include "src/hud/hudsettings.h"
#include "src/hud/hudskin.h"
#include "src/titleui/menuscene/menuscene.h"

#include <algorithm>
#include <cmath>

namespace
{

/// The colors as designed (for the Blue accent): the HUD's followAccent() moves them to the accent in use
const PIELIGHT BASE_PANEL = {{14, 18, 25, 255}};
const PIELIGHT BASE_POPOVER = {{16, 21, 29, 255}};
const PIELIGHT BASE_BORDER = {{52, 64, 82, 255}};
const PIELIGHT BASE_DIVIDER = {{38, 47, 61, 255}};
const PIELIGHT BASE_WELL = {{7, 9, 13, 255}};
const PIELIGHT BASE_TEXT2 = {{160, 172, 190, 255}};
const PIELIGHT BASE_LABEL = {{138, 150, 168, 255}};

float panelTintAmount()
{
	switch (hudSettings().panelTint)
	{
	case HudPanelTint::Full: return 1.f;
	case HudPanelTint::Subtle: return 0.5f;
	case HudPanelTint::None: break;
	}
	return 0.f;
}

uint8_t alpha(float value)
{
	return static_cast<uint8_t>(std::lround(std::max(0.f, std::min(1.f, value)) * 255.f));
}

float fx(int v)
{
	return static_cast<float>(v);
}

/// The design rounds each corner of a cut by starting the curve `along` pixels from it on both sides. The shader rounds
/// with a circle: for a 45 degree cut that's a radius of along / tan(22.5 degrees). The curve can take at most half
/// the cut's slanted side (as the design's does), so small cuts get less
float chamferSoften(float along, float cut)
{
	constexpr float PER_ALONG = 2.4142136f; // 1 / tan(22.5 degrees)
	const float most = cut * 0.70710678f; // half the slanted side's length
	return std::max(0.f, std::min(along, most)) * PER_ALONG;
}

class ModernMenuSkin : public MenuSkin
{
public:
	MenuSkinId id() const override { return MenuSkinId::Modern; }

	UiBoxStyle shape(MenuShapeKind kind, float w, float h) const override
	{
		UiBoxStyle style;
		const float k = 0.8f * sizes.scale; // (the design's sizes are for 1080 high, where Regular is 0.8 of them)
		const float shortSide = std::max(0.f, std::min(w, h));
		switch (currentCorners)
		{
		case MenuCorners::Rounded:
		{
			style.shape = UiBoxShape::Rounded;
			float radius = 0.f;
			switch (kind)
			{
			case MenuShapeKind::Panel: radius = 14.f * k; break;
			case MenuShapeKind::Primary: radius = 14.f * k; break;
			case MenuShapeKind::Row: radius = 10.f * k; break;
			case MenuShapeKind::Button: radius = 10.f * k; break;
			case MenuShapeKind::Card: radius = 8.f * k; break;
			case MenuShapeKind::Pill: radius = shortSide / 2.f; break;
			}
			style.corners = glm::vec4(std::min(radius, shortSide / 2.f));
			style.soften = 0.f;
			break;
		}
		case MenuCorners::Chamfered:
		{
			style.shape = UiBoxShape::Chamfered;
			float cut = 0.f;
			float along = 2.5f;
			switch (kind)
			{
			case MenuShapeKind::Panel: cut = std::min(22.f * k, h / 2.2f); break;
			case MenuShapeKind::Primary: cut = std::min(16.f * k, h * 0.3f); break;
			case MenuShapeKind::Row:
			case MenuShapeKind::Button: cut = std::min(10.f * k, h * 0.22f); break;
			case MenuShapeKind::Pill: cut = h * 0.26f; break;
			case MenuShapeKind::Card: cut = std::min(7.f * k, h * 0.14f); along = 2.f; break;
			}
			cut = std::min(cut, shortSide / 2.f);
			if (kind != MenuShapeKind::Panel)
			{
				// On a small box the cut stays under a fifth of the short side, so it still reads as a box with cut
				// corners and not as an octagon
				cut = std::min({cut, shortSide * 0.18f, w / 2.2f});
			}
			style.corners = glm::vec4(cut);
			style.soften = chamferSoften(along, cut);
			break;
		}
		case MenuCorners::Hex:
		{
			style.soften = 3.5f;
			switch (kind)
			{
			case MenuShapeKind::Panel:
			{
				// Two opposite corners cut
				const float cut = std::min(34.f * k, shortSide / 2.f);
				style.shape = UiBoxShape::Chamfered;
				style.corners = glm::vec4(cut, 0.f, 0.f, cut);
				// (its other two corners are square, so it keeps the light rounding that suits both)
				break;
			}
			case MenuShapeKind::Card:
				style.shape = UiBoxShape::Chamfered;
				style.corners = glm::vec4(std::min(7.f * k, h * 0.14f));
				style.soften = chamferSoften(2.f, style.corners.x);
				break;
			case MenuShapeKind::Primary:
				style.shape = UiBoxShape::HexEnds;
				style.corners = glm::vec4(std::min(22.f * k, w / 4.f));
				break;
			case MenuShapeKind::Row:
			case MenuShapeKind::Button:
				style.shape = UiBoxShape::HexEnds;
				style.corners = glm::vec4(std::min({h * 0.32f, 18.f * k, w / 4.f}));
				break;
			case MenuShapeKind::Pill:
				style.shape = UiBoxShape::HexEnds;
				style.corners = glm::vec4(std::min(h * 0.4f, w / 4.f));
				style.soften = 2.f;
				break;
			}
			break;
		}
		}
		return style;
	}

	void drawPanel(const WzRect &rect, bool frosted) override
	{
		UiBoxStyle style = box(MenuShapeKind::Panel, rect);
		style.borderWidth = sizes.borderWidth;
		bool frost = false;
		if (frosted)
		{
			// (cut where the panel's border will be)
			frost = menuBackdrop_DrawFrostedShape(fx(rect.left()), fx(rect.top()), fx(rect.right()), fx(rect.bottom()), palette.panelSolid, 0.f, style);
		}
		// Without the frost (no bay, or a renderer without it): a more solid fill, so text stays readable
		style.fill = frost ? palette.panel : menuWithAlpha(palette.panelSolid, alpha(0.94f));
		style.fillBottom = menuWithAlpha(menuMixColors(style.fill, palette.wellSolid, 0.35f), style.fill.byte.a);
		style.border = palette.panelBorder;
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawCard(const WzRect &rect, const MenuState &state) override
	{
		UiBoxStyle style = box(MenuShapeKind::Card, rect);
		style.fill = state.hover ? menuMixColors(palette.well, palette.hover, 0.5f) : palette.well;
		style.border = state.selected ? palette.litBorder : palette.divider;
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawCard(const WzRect &rect, PIELIGHT fill, PIELIGHT border) override
	{
		UiBoxStyle style = box(MenuShapeKind::Card, rect);
		style.fill = fill;
		style.border = border;
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawRow(const WzRect &rect, const MenuState &state, bool divider) override
	{
		if (divider && !state.selected)
		{
			drawDivider(rect.left() + sizes.rowPadX, rect.right() - sizes.rowPadX, rect.bottom() - 1);
		}
		if (state.disabled)
		{
			return;
		}
		UiBoxStyle style = box(MenuShapeKind::Row, rect);
		if (state.selected)
		{
			style.fill = palette.lit;
			style.border = palette.litBorder;
			style.borderWidth = sizes.borderWidth;
		}
		else if (state.pressed)
		{
			style.fill = pal_RGBA(255, 255, 255, 20);
		}
		else if (state.hover)
		{
			style.fill = palette.hover;
		}
		else
		{
			return;
		}
		draw(rect, style);
	}

	void drawPrimary(const WzRect &rect, const MenuState &state) override
	{
		UiBoxStyle style = box(MenuShapeKind::Primary, rect);
		if (state.disabled)
		{
			style.fill = palette.well;
			style.border = palette.divider;
			style.borderWidth = sizes.borderWidth;
		}
		else
		{
			style.fill = (state.hover || state.pressed) ? palette.startHover : palette.start;
			style.fillBottom = menuMixColors(style.fill, palette.panelSolid, state.pressed ? 0.f : 0.25f);
			style.border = palette.accent;
			style.borderWidth = sizes.primaryBorderWidth;
		}
		draw(rect, style);
	}

	void drawButton(const WzRect &rect, MenuButtonKind kind, const MenuState &state) override
	{
		if (kind == MenuButtonKind::Primary)
		{
			UiBoxStyle style = box(MenuShapeKind::Button, rect);
			style.fill = state.disabled ? palette.well : ((state.hover || state.pressed) ? palette.startHover : palette.start);
			style.border = state.disabled ? palette.divider : palette.accent;
			style.borderWidth = state.disabled ? sizes.borderWidth : sizes.primaryBorderWidth;
			draw(rect, style);
			return;
		}
		UiBoxStyle style = box(MenuShapeKind::Button, rect);
		const bool lit = !state.disabled && (state.hover || state.pressed);
		switch (kind)
		{
		case MenuButtonKind::Primary:
			break;
		case MenuButtonKind::Secondary:
			style.fill = pal_RGBA(255, 255, 255, lit ? (state.pressed ? 28 : 20) : 10);
			style.border = lit ? menuMixColors(palette.panelBorder, palette.text2, 0.35f) : palette.panelBorder;
			if (state.selected)
			{
				// (on: ex. the button whose popover is open)
				style.fill = palette.lit;
				style.border = palette.litBorder;
			}
			style.borderWidth = sizes.borderWidth;
			break;
		case MenuButtonKind::Danger:
			style.fill = menuWithAlpha(palette.bad, lit ? 56 : 30);
			style.border = menuWithAlpha(palette.bad, lit ? 200 : 130);
			style.borderWidth = sizes.borderWidth;
			break;
		case MenuButtonKind::Ghost:
			if (!lit && !state.selected)
			{
				return;
			}
			style.fill = state.selected ? palette.lit : palette.hover;
			break;
		}
		if (state.disabled)
		{
			style.fill = menuWithAlpha(style.fill, style.fill.byte.a / 2);
			style.border = palette.divider;
		}
		draw(rect, style);
	}

	void drawChip(const WzRect &rect, const MenuState &state) override
	{
		UiBoxStyle style = box(MenuShapeKind::Pill, rect);
		style.fill = state.selected ? palette.lit : (state.hover ? menuMixColors(palette.well, pal_RGBA(255, 255, 255, 184), 0.06f) : palette.well);
		style.border = state.selected ? palette.litBorder : (state.hover ? palette.panelBorder : palette.divider);
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawBadge(const WzRect &rect, MenuTone tone) override
	{
		UiBoxStyle style = box(MenuShapeKind::Pill, rect);
		const PIELIGHT colour = toneColor(tone);
		style.fill = menuWithAlpha(menuMixColors(palette.panelSolid, colour, 0.22f), 235);
		style.border = menuWithAlpha(colour, 90);
		style.borderWidth = 1.f;
		draw(rect, style);
	}

	void drawTab(const WzRect &rect, const MenuState &state) override
	{
		if (state.selected)
		{
			// (a disabled one keeps its place, without the accent)
			UiBoxStyle style = box(MenuShapeKind::Button, rect);
			style.fill = state.disabled ? palette.hover : palette.lit;
			style.border = state.disabled ? palette.divider : palette.litBorder;
			style.borderWidth = sizes.borderWidth;
			draw(rect, style);
		}
		else if (state.hover && !state.disabled)
		{
			UiBoxStyle style = box(MenuShapeKind::Button, rect);
			style.fill = palette.hover;
			draw(rect, style);
		}
	}

	void drawSegmentTrack(const WzRect &rect) override
	{
		UiBoxStyle style = box(MenuShapeKind::Button, rect);
		style.fill = palette.well;
		style.border = palette.divider;
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawSegment(const WzRect &rect, const MenuState &state) override
	{
		UiBoxStyle style = box(MenuShapeKind::Button, rect);
		if (state.selected)
		{
			style.fill = state.disabled ? palette.hover : palette.lit;
			style.border = state.disabled ? palette.divider : palette.litBorder;
			style.borderWidth = sizes.borderWidth;
		}
		else if (state.hover && !state.disabled)
		{
			style.fill = palette.hover;
		}
		else
		{
			return;
		}
		draw(rect, style);
	}

	void drawToggle(const WzRect &rect, float position, const MenuState &state) override
	{
		position = std::max(0.f, std::min(1.f, position));
		UiBoxStyle track = box(MenuShapeKind::Pill, rect);
		const PIELIGHT on = menuMixColors(palette.accent, palette.panelSolid, 0.25f);
		track.fill = menuMixColors(palette.wellSolid, on, position);
		track.border = menuMixColors(state.hover ? palette.text2 : palette.panelBorder, palette.litBorder, position);
		track.borderWidth = sizes.borderWidth;
		if (state.disabled)
		{
			track.fill = menuWithAlpha(track.fill, 120);
		}
		draw(rect, track);
		const float inset = std::max(2.f, std::round(fx(rect.height()) * 0.14f));
		const float knob = fx(rect.height()) - 2.f * inset;
		const float x = fx(rect.left()) + inset + (fx(rect.width()) - 2.f * inset - knob) * position;
		const float y = fx(rect.top()) + inset;
		// (the knob is round in every corner style)
		UiBoxStyle dot;
		dot.shape = UiBoxShape::Rounded;
		dot.corners = glm::vec4(knob / 2.f);
		dot.soften = 0.f;
		dot.fill = state.disabled ? palette.label : menuMixColors(palette.label, palette.text, position);
		pie_DrawRoundedBox(x, y, x + knob, y + knob, dot);
	}

	void drawSlider(const WzRect &rect, float value, const MenuState &state, const MenuSliderMarks &marks) override
	{
		value = std::max(0.f, std::min(1.f, value));
		const float knob = fx(sizes.sliderKnob);
		const float trackH = fx(sizes.sliderTrack);
		const float x0 = fx(rect.left()) + knob / 2.f;
		const float x1 = fx(rect.right()) - knob / 2.f;
		const float cy = fx(rect.top()) + fx(rect.height()) / 2.f;
		UiBoxStyle track = shape(MenuShapeKind::Pill, x1 - x0, trackH);
		track.fill = palette.wellSolid;
		track.border = palette.divider;
		track.borderWidth = 1.f;
		pie_DrawRoundedBox(x0, cy - trackH / 2.f, x1, cy + trackH / 2.f, track);
		const float highest = std::max(0.f, std::min(1.f, marks.highestAllowed));
		const float limitX = std::round(x0 + (x1 - x0) * highest);
		// Past the highest allowed stop, the track is striped
		for (float stripe = limitX + 4.f; stripe < x1 - 2.f; stripe += 4.f)
		{
			pie_BoxFillf(stripe, cy - trackH / 2.f + 1.f, stripe + 1.f, cy + trackH / 2.f - 1.f, palette.panelBorder);
		}
		const float at = x0 + (x1 - x0) * value;
		if (at > x0 + 1.f)
		{
			UiBoxStyle filled = shape(MenuShapeKind::Pill, at - x0, trackH);
			filled.fill = state.disabled ? palette.label : palette.accent;
			pie_DrawRoundedBox(x0, cy - trackH / 2.f, at, cy + trackH / 2.f, filled);
		}
		if (marks.mark.has_value())
		{
			const float markX = std::round(x0 + (x1 - x0) * std::max(0.f, std::min(1.f, marks.mark.value())));
			pie_BoxFillf(markX, cy - knob * 0.6f, markX + 1.f, cy + knob * 0.6f, palette.text2);
		}
		if (highest < 1.f)
		{
			pie_BoxFillf(limitX - 1.f, cy - knob * 0.75f, limitX + 1.f, cy + knob * 0.75f, state.disabled ? palette.label : palette.text);
		}
		const float size = knob + ((state.hover || state.pressed) && !state.disabled ? 2.f : 0.f);
		UiBoxStyle dot = shape(MenuShapeKind::Pill, size, size);
		dot.fill = state.disabled ? palette.label : palette.text;
		dot.border = state.disabled ? palette.divider : palette.litBorder;
		dot.borderWidth = sizes.primaryBorderWidth;
		pie_DrawRoundedBox(at - size / 2.f, cy - size / 2.f, at + size / 2.f, cy + size / 2.f, dot);
	}

	int sliderKnobInset() const override
	{
		return sizes.sliderKnob / 2;
	}

	void drawField(const WzRect &rect, const MenuState &state) override
	{
		UiBoxStyle style = box(MenuShapeKind::Button, rect);
		style.fill = palette.well;
		style.border = state.lit ? palette.accent : (state.focused || state.selected ? palette.litBorder : (state.hover ? palette.panelBorder : palette.divider));
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawCaret(int x, int y0, int y1) override
	{
		pie_BoxFillf(fx(x), fx(y0), fx(x) + std::max(1.f, 1.5f * sizes.scale), fx(y1), palette.accentText);
	}

	void drawDivider(int x0, int x1, int y) override
	{
		pie_BoxFill(x0, y, x1, y + 1, palette.divider);
	}

	void drawPulseRing(const WzRect &rect, MenuShapeKind kind, float strength, float spread) override
	{
		// The focus ring's shape, in the accent, from faint to full
		const float gap = sizes.focusRingGap + sizes.focusRingWidth + std::max(0.f, spread);
		const float w = fx(rect.width()) + 2.f * gap;
		const float h = fx(rect.height()) + 2.f * gap;
		UiBoxStyle style = shape(kind, w, h);
		if (style.shape == UiBoxShape::Rounded)
		{
			style.corners += glm::vec4(gap);
		}
		style.fill = pal_RGBA(0, 0, 0, 0);
		style.border = palette.accent;
		style.border.byte.a = static_cast<UBYTE>(std::round(std::max(0.f, std::min(1.f, strength)) * 255.f));
		style.borderWidth = sizes.focusRingWidth;
		pie_DrawRoundedBox(fx(rect.left()) - gap, fx(rect.top()) - gap, fx(rect.right()) + gap, fx(rect.bottom()) + gap, style);
	}

	void drawFocusRing(const WzRect &rect, MenuShapeKind kind) override
	{
		const float gap = sizes.focusRingGap + sizes.focusRingWidth;
		const float w = fx(rect.width()) + 2.f * gap;
		const float h = fx(rect.height()) + 2.f * gap;
		UiBoxStyle style = shape(kind, w, h);
		if (style.shape == UiBoxShape::Rounded)
		{
			style.corners += glm::vec4(gap);
		}
		style.fill = pal_RGBA(0, 0, 0, 0);
		style.border = palette.focusRing;
		style.borderWidth = sizes.focusRingWidth;
		pie_DrawRoundedBox(fx(rect.left()) - gap, fx(rect.top()) - gap, fx(rect.right()) + gap, fx(rect.bottom()) + gap, style);
	}

	void drawDialogFrame(const WzRect &rect, MenuShapeKind kind, bool litBorder) override
	{
		if (kind == MenuShapeKind::Card)
		{
			// A popover: a shadow in its shape, wide and soft below it, and tight at its edge
			const float k = sizes.scale;
			const auto layer = [&](float grow, float dy, float softness, uint8_t alpha) {
				// (the shape grown by the blur, so the soft edge falls outside it)
				const int g = static_cast<int>(std::lround(grow));
				const WzRect grown(rect.x() - g, rect.y() - g + static_cast<int>(std::lround(dy)), rect.width() + 2 * g, rect.height() + 2 * g);
				UiBoxStyle shadow = box(kind, grown);
				shadow.fill = pal_RGBA(0, 0, 0, alpha);
				shadow.borderWidth = 0.f;
				shadow.edgeSoftness = softness;
				pie_DrawRoundedBox(fx(grown.left()), fx(grown.top()), fx(grown.right()), fx(grown.bottom()), shadow);
			};
			layer(14.f * k, 10.f * k, 28.f * k, 120);
			layer(3.f * k, 2.f * k, 6.f * k, 110);
		}
		UiBoxStyle style = box(kind, rect);
		style.fill = kind == MenuShapeKind::Card ? palette.popover : palette.dialog;
		// (a popover's lit border is softer than a dialog's)
		const PIELIGHT lit = kind == MenuShapeKind::Card ? menuMixColors(palette.panelSolid, palette.dialogBorder, 0.7f) : palette.dialogBorder;
		style.border = litBorder ? lit : palette.panelBorder;
		style.borderWidth = sizes.borderWidth;
		draw(rect, style);
	}

	void drawScrim(const WzRect &screen) override
	{
		pie_BoxFill(screen.left(), screen.top(), screen.right(), screen.bottom(), palette.scrim);
	}

	PIELIGHT rowTextColor(const MenuState &state) const override
	{
		if (state.disabled)
		{
			return palette.label;
		}
		return (state.hover || state.pressed || state.selected) ? palette.text : palette.textRegular;
	}

	PIELIGHT iconColor(const MenuState &state) const override
	{
		if (state.disabled)
		{
			return palette.label;
		}
		if (state.selected)
		{
			return palette.accentText;
		}
		return state.hover ? palette.text : palette.text2;
	}

	PIELIGHT buttonTextColor(MenuButtonKind kind, const MenuState &state) const override
	{
		if (state.disabled)
		{
			return palette.label;
		}
		switch (kind)
		{
		case MenuButtonKind::Primary: return palette.text;
		case MenuButtonKind::Danger: return menuMixColors(palette.bad, palette.text, 0.35f);
		case MenuButtonKind::Ghost: return state.hover || state.selected ? palette.text : palette.text2;
		case MenuButtonKind::Secondary: break;
		}
		return (state.hover || state.pressed || state.selected) ? palette.text : palette.textRegular;
	}

	PIELIGHT toneColor(MenuTone tone) const override
	{
		switch (tone)
		{
		case MenuTone::Accent: return palette.accentText;
		case MenuTone::Gold: return palette.gold;
		case MenuTone::Bad: return palette.bad;
		case MenuTone::Good: return palette.good;
		case MenuTone::Muted: break;
		}
		return palette.text2;
	}

	ScrollBarStyle scrollbarStyle() const override { return ScrollBarStyle::Overlay; }

	ScrollBarOverlayLook scrollbarOverlayLook() const override
	{
		ScrollBarOverlayLook look;
		look.restWidth = std::max(2.f, std::round(3.f * sizes.scale));
		look.wideWidth = std::round(8.f * sizes.scale);
		look.edgeInset = std::max(2.f, std::round(3.f * sizes.scale));
		look.endInset = std::round(4.f * sizes.scale);
		look.thumb = menuWithAlpha(palette.text2, 110);
		look.thumbActive = menuWithAlpha(palette.accentText, 200);
		return look;
	}

	bool fadesListEdges() const override { return true; }

protected:
	uint32_t colorKey() const override
	{
		const HudSettings &settings = hudSettings();
		return (static_cast<uint32_t>(settings.accent) << 8) | static_cast<uint32_t>(settings.panelTint);
	}

	void computeColors(MenuColors &c) override
	{
		HudSkin &hud = modernHudSkin();
		const float tint = panelTintAmount();
		auto follow = [&hud, tint](PIELIGHT colour) { return hud.followAccent(colour, tint); };
		const PIELIGHT accent = menuWithAlpha(hud.colors().accent, 255);
		c.accent = accent;
		c.panelSolid = follow(BASE_PANEL);
		c.panel = menuWithAlpha(c.panelSolid, alpha(0.8f));
		c.panelBorder = follow(BASE_BORDER);
		c.divider = follow(BASE_DIVIDER);
		c.wellSolid = menuWithAlpha(follow(BASE_WELL), alpha(0.94f));
		c.well = menuWithAlpha(c.wellSolid, alpha(0.72f));
		c.hover = pal_RGBA(255, 255, 255, alpha(0.05f));
		c.text = pal_RGBA(236, 240, 245, 255);
		c.text2 = follow(BASE_TEXT2);
		c.textRegular = menuMixColors(c.text2, c.text, 0.55f);
		c.label = follow(BASE_LABEL);
		c.good = pal_RGBA(96, 205, 128, 255);
		c.gold = pal_RGBA(242, 190, 72, 255);
		c.bad = pal_RGBA(240, 85, 91, 255);
		c.lit = menuMixColors(menuWithAlpha(c.panelSolid, alpha(0.94f)), accent, 0.16f);
		c.litBorder = menuMixColors(pal_RGBA(0, 0, 0, 255), accent, 0.85f);
		c.start = menuMixColors(menuWithAlpha(c.panelSolid, alpha(0.97f)), accent, 0.34f);
		c.startHover = menuMixColors(menuWithAlpha(c.panelSolid, alpha(0.98f)), accent, 0.44f);
		c.onAccent = pal_RGBA(255, 255, 255, 255);
		c.accentText = menuMixColors(pal_RGBA(255, 255, 255, 255), accent, 0.70f);
		c.scrim = pal_RGBA(4, 7, 10, alpha(0.6f));
		c.dialog = menuWithAlpha(c.panelSolid, alpha(0.97f));
		c.popover = menuWithAlpha(follow(BASE_POPOVER), alpha(0.98f));
		c.dialogBorder = c.litBorder;
		c.focusRing = c.accentText;
	}

private:
	UiBoxStyle box(MenuShapeKind kind, const WzRect &rect) const
	{
		return shape(kind, fx(rect.width()), fx(rect.height()));
	}

	static void draw(const WzRect &rect, const UiBoxStyle &style)
	{
		pie_DrawRoundedBox(fx(rect.left()), fx(rect.top()), fx(rect.right()), fx(rect.bottom()), style);
	}
};

}

MenuSkin &modernMenuSkin()
{
	static ModernMenuSkin skin;
	return skin;
}
