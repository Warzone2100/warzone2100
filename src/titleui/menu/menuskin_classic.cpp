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

// The Classic menu skin: the original frontend's look. A navy see-through panel, lavender text that turns white under
// the pointer, blue boxes for cards, square corners, tick boxes for switches and the original slider, no frost

#include "menuskin.h"

#include "lib/ivis_opengl/pieblitfunc.h"
#include "../../frend.h"
#include "../../init.h"

#include <algorithm>
#include <cmath>

namespace
{

// The original's colors (data/base/palette.txt)
const PIELIGHT MENU_BACKGROUND = {{0x00, 0x01, 0x61, 255}}; ///< WZCOL_MENU_BACKGROUND: its boxes and buttons
const PIELIGHT MENU_BORDER = {{0x00, 0x15, 0xf0, 255}};     ///< WZCOL_MENU_BORDER: its boxes' borders
const PIELIGHT MENU_HIGHLIGHT = {{0x27, 0x31, 0xb9, 255}};  ///< WZCOL_MENU_SCORE_BUILT: the Options screen's highlight
const PIELIGHT TEXT_BRIGHT = {{0xff, 0xff, 0xff, 255}};     ///< WZCOL_TEXT_BRIGHT
const PIELIGHT TEXT_MEDIUM = {{0xa0, 0xa0, 0xff, 255}};     ///< WZCOL_TEXT_MEDIUM
const PIELIGHT TEXT_DARK = {{0x60, 0x60, 0xff, 255}};       ///< WZCOL_TEXT_DARK: what's unavailable
const PIELIGHT FORM_TEXT = {{0xbf, 0xbf, 0xbf, 255}};       ///< WZCOL_FORM_TEXT: text at rest (ex. the lobby's AI rows)
const PIELIGHT TEXT_SHADOW = {{0x55, 0x55, 0x55, 255}};     ///< WZCOL_GREY: the titles' drop shadow
const PIELIGHT SLIDER_TRACK = {{0x2b, 0x2b, 0x2b, 255}};    ///< as image_slider_big
const PIELIGHT SLIDER_KNOB = {{0xcc, 0xe6, 0xff, 255}};     ///< as image_slider_bigbut
const PIELIGHT CLEAR = {{0, 0, 0, 0}};

float fx(int v)
{
	return static_cast<float>(v);
}

class ClassicMenuSkin : public MenuSkin
{
public:
	MenuSkinId id() const override { return MenuSkinId::Classic; }

	UiBoxStyle shape(MenuShapeKind, float, float) const override
	{
		UiBoxStyle style;
		style.shape = UiBoxShape::Rounded;
		style.corners = glm::vec4(0.f);
		style.soften = 0.f;
		return style;
	}

	void drawPanel(const WzRect &rect, bool) override
	{
		frame(rect, palette.panel, palette.panelBorder, 1.f);
	}

	void drawCard(const WzRect &rect, const MenuState &state) override
	{
		// The original's blue box
		frame(rect, menuWithAlpha(MENU_BACKGROUND, state.hover ? 255 : 230), (state.selected || state.hover) ? TEXT_BRIGHT : MENU_BORDER, 1.f);
	}

	void drawCard(const WzRect &rect, PIELIGHT fill, PIELIGHT border) override
	{
		frame(rect, fill, border, 1.f);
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
		if (state.selected)
		{
			frame(rect, palette.lit, CLEAR, 0.f);
		}
		else if (state.hover || state.pressed)
		{
			frame(rect, palette.hover, CLEAR, 0.f);
		}
	}

	void drawPrimary(const WzRect &rect, const MenuState &state) override
	{
		// A bright blue tile, bordered in WZCOL_MENU_BORDER (white under the pointer)
		if (state.disabled)
		{
			frame(rect, menuWithAlpha(MENU_BACKGROUND, 128), TEXT_DARK, 2.f);
			return;
		}
		const bool lit = state.hover || state.pressed;
		frame(rect, lit ? pal_RGBA(0, 0x10, 0xb8, 255) : pal_RGBA(0, 0x0a, 0x9c, 255), lit ? TEXT_BRIGHT : MENU_BORDER, 2.f);
	}

	void drawButton(const WzRect &rect, MenuButtonKind kind, const MenuState &state) override
	{
		const bool lit = !state.disabled && (state.hover || state.pressed);
		switch (kind)
		{
		case MenuButtonKind::Primary:
			drawPrimary(rect, state);
			return;
		case MenuButtonKind::Secondary:
			// The original's Start Hosting button, with a faint border at rest
			frame(rect, state.disabled ? menuWithAlpha(MENU_BACKGROUND, 128) : MENU_BACKGROUND, state.disabled ? TEXT_DARK : ((lit || state.selected) ? TEXT_BRIGHT : menuWithAlpha(TEXT_MEDIUM, 100)), 1.f);
			return;
		case MenuButtonKind::Danger:
			frame(rect, lit ? pal_RGBA(120, 8, 8, 235) : pal_RGBA(80, 1, 1, 220), state.disabled ? palette.divider : pal_RGBA(0xff, 0x60, 0x60, lit ? 255 : 140), 1.f);
			return;
		case MenuButtonKind::Ghost:
			if (lit || state.selected)
			{
				frame(rect, state.selected ? palette.lit : palette.hover, CLEAR, 0.f);
			}
			return;
		}
	}

	void drawChip(const WzRect &rect, const MenuState &state) override
	{
		frame(rect, state.selected ? palette.lit : palette.well, state.selected ? palette.litBorder : (state.hover ? palette.text2 : palette.divider), 1.f);
	}

	void drawBadge(const WzRect &rect, MenuTone tone) override
	{
		const PIELIGHT colour = toneColor(tone);
		frame(rect, menuWithAlpha(menuMixColors(palette.panelSolid, colour, 0.25f), 235), menuWithAlpha(colour, 140), 1.f);
	}

	void drawTab(const WzRect &rect, const MenuState &state) override
	{
		if (state.selected)
		{
			// (a disabled one keeps its place, without the lit border)
			frame(rect, state.disabled ? palette.hover : palette.lit, CLEAR, 0.f);
		}
		else if (state.hover && !state.disabled)
		{
			frame(rect, palette.hover, CLEAR, 0.f);
		}
	}

	void drawSegmentTrack(const WzRect &rect) override
	{
		frame(rect, palette.well, palette.divider, 1.f);
	}

	void drawSegment(const WzRect &rect, const MenuState &state) override
	{
		drawTab(rect, state);
	}

	void drawToggle(const WzRect &rect, float position, const MenuState &state) override
	{
		// A tick box, square, at the left of the rectangle
		const int side = rect.height();
		const WzRect tick(rect.left(), rect.top(), side, side);
		if (FrontImages != nullptr)
		{
			// The original's tick box sprites (their box is 17 pixels square, at 9, 7 in a 35 by 24 image)
			const float s = static_cast<float>(side) / 17.f;
			const bool on = position >= 0.5f;
			const UWORD id = (state.hover && !state.disabled) ? (on ? IMAGE_CHECK_ON_HI : IMAGE_CHECK_OFF_HI) : (on ? IMAGE_CHECK_ON : IMAGE_CHECK_OFF);
			iV_DrawImageFileAnisotropic(FrontImages, id, static_cast<int>(std::lround(tick.left() - 9.f * s)), static_cast<int>(std::lround(tick.top() - 7.f * s)), Vector2f(35.f * s, 24.f * s), defaultProjectionMatrix(), state.disabled ? 110 : 255);
			return;
		}
		frame(tick, palette.wellSolid, state.disabled ? TEXT_DARK : (state.hover ? TEXT_BRIGHT : TEXT_MEDIUM), 1.f);
		if (position >= 0.5f)
		{
			const int inset = std::max(2, side / 6);
			drawIcon(MenuIcon::Check, WzRect(tick.left() + inset, tick.top() + inset, side - 2 * inset, side - 2 * inset), state.disabled ? TEXT_DARK : palette.text);
		}
	}

	void drawSlider(const WzRect &rect, float value, const MenuState &state, const MenuSliderMarks &marks) override
	{
		// A sunken track and a block handle, in the original's slider colors
		value = std::max(0.f, std::min(1.f, value));
		const float handleW = static_cast<float>(sliderKnobInset() * 2);
		const float handleH = std::round(fx(sizes.sliderKnob) * 1.3f);
		const float x0 = fx(rect.left()) + handleW / 2.f;
		const float x1 = fx(rect.right()) - handleW / 2.f;
		const float cy = std::round(fx(rect.top()) + fx(rect.height()) / 2.f);
		const float x0Track = x0 - handleW / 2.f;
		const float x1Track = x1 + handleW / 2.f;
		pie_BoxFillf(x0Track, cy - 4.f, x1Track, cy + 4.f, pal_RGBA(0x0a, 0x0a, 0x0a, 255));
		pie_BoxFillf(x0Track + 1.f, cy - 3.f, x1Track - 1.f, cy + 3.f, SLIDER_TRACK);
		const float highest = std::max(0.f, std::min(1.f, marks.highestAllowed));
		const float limitX = std::round(x0 + (x1 - x0) * highest);
		// Past the highest allowed stop, the track is striped
		for (float stripe = limitX + 4.f; stripe < x1Track - 2.f; stripe += 4.f)
		{
			pie_BoxFillf(stripe, cy - 3.f, stripe + 2.f, cy + 3.f, pal_RGBA(0x0a, 0x0a, 0x0a, 255));
		}
		if (marks.mark.has_value())
		{
			const float markX = std::round(x0 + (x1 - x0) * std::max(0.f, std::min(1.f, marks.mark.value())));
			pie_BoxFillf(markX, cy - handleH / 2.f, markX + 1.f, cy + handleH / 2.f, TEXT_MEDIUM);
		}
		if (highest < 1.f)
		{
			pie_BoxFillf(limitX - 1.f, cy - handleH / 2.f - 2.f, limitX + 1.f, cy + handleH / 2.f + 2.f, state.disabled ? TEXT_DARK : palette.gold);
		}
		const float at = std::round(x0 + (x1 - x0) * value);
		const PIELIGHT handle = state.disabled ? TEXT_DARK : ((state.hover || state.pressed) ? TEXT_BRIGHT : SLIDER_KNOB);
		pie_BoxFillf(at - handleW / 2.f, cy - handleH / 2.f, at + handleW / 2.f, cy + handleH / 2.f, handle);
	}

	int sliderKnobInset() const override
	{
		return static_cast<int>(std::max(6.f, std::round(fx(sizes.sliderKnob) * 0.6f))) / 2;
	}

	void drawField(const WzRect &rect, const MenuState &state) override
	{
		frame(rect, palette.wellSolid, state.lit ? palette.accent : (state.focused || state.selected ? palette.litBorder : (state.hover ? palette.text2 : palette.divider)), 1.f);
	}

	void drawCaret(int x, int y0, int y1) override
	{
		pie_BoxFill(x, y0, x + 1, y1, palette.text);
	}

	void drawDivider(int x0, int x1, int y) override
	{
		pie_BoxFill(x0, y, x1, y + 1, palette.divider);
	}

	void drawPulseRing(const WzRect &rect, MenuShapeKind, float strength, float spread) override
	{
		// As the old lobby's Ready box pulsed: its blue, from faint to full
		const int gap = 2 + static_cast<int>(std::lround(std::max(0.f, spread)));
		PIELIGHT colour = pal_RGBA(3, 15, 252, 255);
		colour.byte.a = static_cast<UBYTE>(std::round(std::max(0.f, std::min(1.f, strength)) * 255.f));
		frame(WzRect(rect.left() - gap, rect.top() - gap, rect.width() + 2 * gap, rect.height() + 2 * gap), CLEAR, colour, 2.f);
	}

	void drawFocusRing(const WzRect &rect, MenuShapeKind) override
	{
		const int gap = 2;
		frame(WzRect(rect.left() - gap, rect.top() - gap, rect.width() + 2 * gap, rect.height() + 2 * gap), CLEAR, palette.focusRing, 1.f);
	}

	void drawDialogFrame(const WzRect &rect, MenuShapeKind kind, bool) override
	{
		if (kind == MenuShapeKind::Card)
		{
			// A popover: the original frontend's square drop shadow
			const PIELIGHT shadow = pal_RGBA(0, 0, 0, 40);
			pie_UniTransBoxFill(rect.left() - 4, rect.top(), rect.right() + 4, rect.bottom() + 4, shadow);
			pie_UniTransBoxFill(rect.left() - 2, rect.top(), rect.right() + 2, rect.bottom() + 2, shadow);
		}
		frame(rect, palette.dialog, palette.dialogBorder, 1.f);
	}

	void drawScrim(const WzRect &screen) override
	{
		pie_BoxFill(screen.left(), screen.top(), screen.right(), screen.bottom(), palette.scrim);
	}

	PIELIGHT rowTextColor(const MenuState &state) const override
	{
		if (state.disabled)
		{
			return TEXT_DARK;
		}
		return (state.hover || state.pressed || state.selected) ? TEXT_BRIGHT : FORM_TEXT;
	}

	PIELIGHT iconColor(const MenuState &state) const override
	{
		return navTextColor(state);
	}

	PIELIGHT navTextColor(const MenuState &state) const override
	{
		// As the original's menu options
		if (state.disabled)
		{
			return TEXT_DARK;
		}
		return (state.hover || state.pressed || state.selected) ? TEXT_BRIGHT : TEXT_MEDIUM;
	}

	PIELIGHT buttonTextColor(MenuButtonKind kind, const MenuState &state) const override
	{
		if (state.disabled)
		{
			return TEXT_DARK;
		}
		if (kind == MenuButtonKind::Primary || state.hover || state.pressed || state.selected)
		{
			return TEXT_BRIGHT;
		}
		return kind == MenuButtonKind::Ghost ? TEXT_MEDIUM : FORM_TEXT;
	}

	PIELIGHT toneColor(MenuTone tone) const override
	{
		switch (tone)
		{
		case MenuTone::Accent: return palette.text2;
		case MenuTone::Gold: return palette.gold;
		case MenuTone::Bad: return palette.bad;
		case MenuTone::Good: return palette.good;
		case MenuTone::Muted: break;
		}
		return palette.label;
	}

	ScrollBarStyle scrollbarStyle() const override { return ScrollBarStyle::Classic; }
	ScrollBarOverlayLook scrollbarOverlayLook() const override { return ScrollBarOverlayLook(); }
	bool fadesListEdges() const override { return false; }

	nonstd::optional<PIELIGHT> textShadow(MenuFont role) const override
	{
		return role == MenuFont::Title ? nonstd::optional<PIELIGHT>(TEXT_SHADOW) : nonstd::nullopt;
	}

protected:
	uint32_t colorKey() const override { return 0; }

	void bindFonts(MenuSize size) override
	{
		MenuSkin::bindFonts(size);
		// The original's font_large face (DejaVu Sans Bold) for the display roles, in place of the condensed one
		const float scale = menuSizeScale(size);
		const bool compact = size == MenuSize::Compact;
		iV_BindMenuFont(font(MenuFont::Title), compact ? 13.f : 20.f * scale, iV_MenuFontFace::Bold);
		iV_BindMenuFont(font(MenuFont::Eyebrow), compact ? 8.5f : 10.f * scale, iV_MenuFontFace::Bold, 0.04f);
		iV_BindMenuFont(font(MenuFont::Primary), compact ? 12.f : 16.f * scale, iV_MenuFontFace::Bold);
	}

	void computeColors(MenuColors &c) override
	{
		c.accent = pal_RGBA(0x6f, 0x7d, 0xff, 255);
		c.panel = pal_RGBA(16, 16, 128, 204);
		c.panelSolid = pal_RGBA(0x0b, 0x0b, 0x5a, 255);
		c.panelBorder = pal_RGBA(0, 0, 0, 255);
		c.divider = pal_RGBA(100, 100, 160, 115);
		c.well = pal_RGBA(0, 0, 30, 140);
		c.wellSolid = pal_RGBA(0, 0, 0x1e, 255);
		c.hover = menuWithAlpha(MENU_HIGHLIGHT, 170);
		c.text = TEXT_BRIGHT;
		c.textRegular = FORM_TEXT;
		c.text2 = pal_RGBA(0xa0, 0xa0, 0xff, 255);
		c.label = pal_RGBA(0x88, 0x88, 0xee, 255);
		c.good = pal_RGBA(96, 205, 128, 255);
		c.gold = pal_RGBA(255, 255, 0, 255);
		c.bad = pal_RGBA(255, 80, 80, 255);
		c.lit = MENU_HIGHLIGHT;
		c.litBorder = MENU_BORDER;
		c.start = MENU_BACKGROUND;
		c.startHover = pal_RGBA(0x0a, 0x0a, 0x80, 255);
		c.onAccent = c.text;
		c.accentText = c.text2;
		c.scrim = pal_RGBA(0, 0, 0, 128);
		c.dialog = pal_RGBA(8, 8, 70, 247);
		c.popover = c.dialog;
		c.dialogBorder = pal_RGBA(255, 255, 255, 176);
		c.focusRing = c.text;
	}

private:
	static void frame(const WzRect &rect, PIELIGHT fill, PIELIGHT border, float borderWidth)
	{
		UiBoxStyle style;
		style.fill = fill;
		style.border = border;
		style.borderWidth = borderWidth;
		style.soften = 0.f;
		style.edgeSoftness = 0.5f;
		pie_DrawRoundedBox(fx(rect.left()), fx(rect.top()), fx(rect.right()), fx(rect.bottom()), style);
	}
};

}

MenuSkin &classicMenuSkin()
{
	static ClassicMenuSkin skin;
	return skin;
}
