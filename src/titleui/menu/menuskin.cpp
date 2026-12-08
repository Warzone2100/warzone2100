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

#include "menuskin.h"
#include "menulayout.h"

#include "src/vectorimageloader.h"
#include "src/main.h"
#include "src/hud/hudskin.h"

#include <algorithm>
#include <cmath>

namespace
{

MenuSkinSettings currentSettings;

float clamp01(float value)
{
	return std::max(0.f, std::min(1.f, value));
}

// OKLab (https://bottosson.github.io/posts/oklab/), to mix colors as CSS color-mix(in oklab, ...) does
struct Oklab
{
	float l = 0.f;
	float a = 0.f;
	float b = 0.f;
};

float toLinear(uint8_t value)
{
	const float v = static_cast<float>(value) / 255.f;
	return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

uint8_t fromLinear(float v)
{
	v = clamp01(v);
	const float encoded = v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
	return static_cast<uint8_t>(std::lround(encoded * 255.f));
}

Oklab toOklab(PIELIGHT colour)
{
	const float r = toLinear(colour.byte.r);
	const float g = toLinear(colour.byte.g);
	const float b = toLinear(colour.byte.b);
	const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
	const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
	const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
	return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
	        1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
	        0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

PIELIGHT fromOklab(const Oklab &lab, uint8_t alpha)
{
	const float l = std::pow(lab.l + 0.3963377774f * lab.a + 0.2158037573f * lab.b, 3.f);
	const float m = std::pow(lab.l - 0.1055613458f * lab.a - 0.0638541728f * lab.b, 3.f);
	const float s = std::pow(lab.l - 0.0894841775f * lab.a - 1.2914855480f * lab.b, 3.f);
	return pal_RGBA(fromLinear(4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s),
	                fromLinear(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s),
	                fromLinear(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s), alpha);
}

const char *const ICON_NAMES[] = {
	"back", "chevron-right", "chevron-down", "chevron-up", "chevron-left", "close", "check", "plus", "minus", "search",
	"filter", "star", "play", "campaign", "skirmish", "multiplayer", "challenges", "load", "save", "replay",
	"tutorial", "options", "quit", "info", "warning", "lock", "trash", "users", "globe", "map", "grid", "list", "heart",
	"download", "refresh", "link", "more", "intro", "chat", "external-link", "edit", "folder", "eye", "flag", "shuffle",
	"star-filled", "cloud-off", "layout", "volume", "keyboard", "gamepad", "desktop", "settings", "circle-check", "ban",
	"help-circle", "tag", "stars", "bolt", "eye-off", "server", "speakerphone", "puzzle", "medal", "seedling", "clock",
	"moon", "swap", "shield", "user-x", "cpu", "chat-off", "copy", "sprout", "user", "lock-open", "pin", "upload", "file",
	"user-filled",
	"shield-check",
	"pause", "skip-forward", "music", "equalizer",
};
static_assert(sizeof(ICON_NAMES) / sizeof(ICON_NAMES[0]) == static_cast<size_t>(MenuIcon::Count), "One file name for each icon");

const std::string &iconPath(MenuIcon icon)
{
	static std::array<std::string, static_cast<size_t>(MenuIcon::Count)> paths;
	std::string &path = paths[static_cast<size_t>(icon)];
	if (path.empty())
	{
		path = std::string("images/menu/icons/") + ICON_NAMES[static_cast<size_t>(icon)] + ".svg";
	}
	return path;
}

struct FontSpec
{
	float points;
	iV_MenuFontFace face;
	float letterSpacing;
};

/// Each role's font at Regular (Large is 1.25 times as large) and at Compact
struct FontRole
{
	FontSpec regular;
	float compactPoints;
};

const FontRole FONT_ROLES[MENU_FONT_COUNT] = {
	{{22.f, iV_MenuFontFace::CondensedBold, 0.01f}, 14.f},  // Title
	{{10.5f, iV_MenuFontFace::CondensedBold, 0.14f}, 8.5f}, // Eyebrow
	{{17.f, iV_MenuFontFace::CondensedBold, 0.02f}, 12.5f}, // Primary
	{{15.f, iV_MenuFontFace::Bold, 0.f}, 11.5f},            // RowValue
	{{11.5f, iV_MenuFontFace::Regular, 0.f}, 9.f},          // RowSub
	{{13.f, iV_MenuFontFace::Regular, 0.f}, 10.5f},         // Body
	{{13.f, iV_MenuFontFace::Bold, 0.f}, 10.5f},            // BodyBold
	{{11.5f, iV_MenuFontFace::Regular, 0.f}, 9.f},          // Small
	{{12.f, iV_MenuFontFace::Bold, 0.f}, 9.5f},             // SmallBold
	{{10.5f, iV_MenuFontFace::Bold, 0.04f}, 8.5f},          // Badge
	{{12.f, iV_MenuFontFace::Mono, 0.f}, 9.5f},             // Mono
};

const iV_fonts FONT_SLOTS[MENU_FONT_COUNT] = {
	font_menu_1, font_menu_2, font_menu_3, font_menu_4, font_menu_5, font_menu_6, font_menu_7, font_menu_8, font_menu_9, font_menu_10,
	font_menu_11,
};

/// The skins share the font slots: bound again when the size or the skin changes
nonstd::optional<MenuSize> boundFontSize;
const MenuSkin *boundFontSkin = nullptr;

int scaled(int value, float scale)
{
	return static_cast<int>(std::lround(static_cast<float>(value) * scale));
}

}

PIELIGHT menuMixColors(PIELIGHT from, PIELIGHT to, float amount)
{
	amount = clamp01(amount);
	const Oklab a = toOklab(from);
	const Oklab b = toOklab(to);
	const Oklab mixed = {a.l + (b.l - a.l) * amount, a.a + (b.a - a.a) * amount, a.b + (b.b - a.b) * amount};
	const uint8_t alpha = static_cast<uint8_t>(std::lround(from.byte.a + (to.byte.a - from.byte.a) * amount));
	return fromOklab(mixed, alpha);
}

PIELIGHT menuWithAlpha(PIELIGHT colour, uint8_t alpha)
{
	colour.byte.a = alpha;
	return colour;
}

int menuLineSpacing(iV_fonts font)
{
	// (a line is about 1.2 times the font's size, and the menus' lines are 1.4 to 1.5)
	return std::max(1, static_cast<int>(std::lround(static_cast<float>(iV_GetTextLineSize(font)) * 0.2f)));
}

const char *menuIconName(MenuIcon icon)
{
	return icon < MenuIcon::Count ? ICON_NAMES[static_cast<size_t>(icon)] : "?";
}

iV_fonts MenuSkin::font(MenuFont role) const
{
	return FONT_SLOTS[std::min(static_cast<size_t>(role), MENU_FONT_COUNT - 1)];
}

bool MenuSkin::drawIcon(MenuIcon icon, const WzRect &rect, PIELIGHT colour) const
{
	if (icon >= MenuIcon::Count || rect.width() <= 0 || rect.height() <= 0)
	{
		return false;
	}
	const float side = static_cast<float>(std::min(rect.width(), rect.height()));
	const float x = static_cast<float>(rect.x()) + (static_cast<float>(rect.width()) - side) / 2.f;
	const float y = static_cast<float>(rect.y()) + (static_cast<float>(rect.height()) - side) / 2.f;
	return drawGameVectorImage(iconPath(icon), std::floor(x), std::floor(y), side, side, colour);
}

bool MenuSkin::update(MenuSize size, MenuCorners corners)
{
	const uint32_t key = colorKey();
	bool changed = false;
	if (!initialized || key != lastColorKey)
	{
		computeColors(palette);
		lastColorKey = key;
		changed = true;
	}
	if (!initialized || size != currentSize)
	{
		currentSize = size;
		computeMetrics(size, sizes);
		changed = true;
	}
	if (!initialized || corners != currentCorners)
	{
		currentCorners = corners;
		changed = true;
	}
	if (boundFontSize != size || boundFontSkin != this)
	{
		bindFonts(size);
		boundFontSize = size;
		boundFontSkin = this;
		changed = true;
	}
	initialized = true;
	if (changed)
	{
		++currentGeneration;
	}
	return changed;
}

void MenuSkin::computeMetrics(MenuSize size, MenuMetrics &metrics)
{
	metrics = MenuMetrics();
	switch (size)
	{
	case MenuSize::Regular:
	case MenuSize::Large:
	case MenuSize::Small:
	{
		const bool large = size == MenuSize::Large;
		const float k = menuSizeScale(size);
		const MenuMetrics r;
		metrics.scale = k;
		metrics.screenMargin = large ? 26 : scaled(r.screenMargin, k);
		metrics.panelPadX = large ? 22 : scaled(r.panelPadX, k);
		metrics.panelPadTop = large ? 24 : scaled(r.panelPadTop, k);
		metrics.panelPadBottom = large ? 18 : scaled(r.panelPadBottom, k);
		metrics.gap = scaled(r.gap, k);
		metrics.sectionGap = scaled(r.sectionGap, k);
		metrics.rowHeight = scaled(r.rowHeight, k);
		metrics.rowHeightOneLine = scaled(r.rowHeightOneLine, k);
		metrics.rowPadX = scaled(r.rowPadX, k);
		metrics.rowGap = scaled(r.rowGap, k);
		metrics.iconSize = scaled(r.iconSize, k);
		metrics.smallIconSize = scaled(r.smallIconSize, k);
		metrics.chevronSize = scaled(r.chevronSize, k);
		metrics.buttonHeight = scaled(r.buttonHeight, k);
		metrics.buttonPadX = scaled(r.buttonPadX, k);
		metrics.tabHeight = scaled(r.tabHeight, k);
		metrics.tabPadX = scaled(r.tabPadX, k);
		metrics.chipHeight = scaled(r.chipHeight, k);
		metrics.chipPadX = scaled(r.chipPadX, k);
		metrics.fieldHeight = scaled(r.fieldHeight, k);
		metrics.fieldPadX = scaled(r.fieldPadX, k);
		metrics.segmentPadX = scaled(r.segmentPadX, k);
		metrics.segmentPadY = scaled(r.segmentPadY, k);
		metrics.toggleWidth = scaled(r.toggleWidth, k);
		metrics.toggleHeight = scaled(r.toggleHeight, k);
		metrics.stepperWidth = scaled(r.stepperWidth, k);
		metrics.stepperHeight = scaled(r.stepperHeight, k);
		metrics.sliderWidth = scaled(r.sliderWidth, k);
		metrics.sliderTrack = scaled(r.sliderTrack, k);
		metrics.sliderKnob = scaled(r.sliderKnob, k);
		metrics.badgePadX = scaled(r.badgePadX, k);
		metrics.badgePadY = scaled(r.badgePadY, k);
		metrics.headerGap = scaled(r.headerGap, k);
		metrics.barGap = scaled(r.barGap, k);
		metrics.fadeTop = scaled(r.fadeTop, k);
		metrics.fadeBottom = scaled(r.fadeBottom, k);
		metrics.scrollbarHitWidth = scaled(r.scrollbarHitWidth, k);
		if (large)
		{
			metrics.primaryBorderWidth = 2.f;
			metrics.focusRingWidth = 2.f;
			metrics.focusRingGap = 2.5f;
		}
		break;
	}
	case MenuSize::Compact:
		metrics.scale = 0.625f;
		metrics.screenMargin = 10;
		metrics.panelPadX = 12;
		metrics.panelPadTop = 10;
		metrics.panelPadBottom = 10;
		metrics.gap = 8;
		metrics.sectionGap = 8;
		metrics.rowHeight = 34;
		metrics.rowHeightOneLine = 30;
		metrics.rowPadX = 9;
		metrics.rowGap = 8;
		metrics.iconSize = 16;
		metrics.smallIconSize = 13;
		metrics.chevronSize = 10;
		metrics.buttonHeight = 30;
		metrics.buttonPadX = 10;
		metrics.tabHeight = 23;
		metrics.tabPadX = 9;
		metrics.chipHeight = 22;
		metrics.chipPadX = 8;
		metrics.fieldHeight = 26;
		metrics.fieldPadX = 8;
		metrics.segmentPadX = 7;
		metrics.segmentPadY = 3;
		metrics.toggleWidth = 32;
		metrics.toggleHeight = 18;
		metrics.stepperWidth = 120;
		metrics.stepperHeight = 26;
		metrics.sliderWidth = 150;
		metrics.sliderTrack = 4;
		metrics.sliderKnob = 12;
		metrics.badgePadX = 6;
		metrics.badgePadY = 1;
		metrics.headerGap = 8;
		metrics.barGap = 8;
		metrics.fadeTop = 18;
		metrics.fadeBottom = 24;
		metrics.scrollbarHitWidth = 12;
		break;
	}
}

void MenuSkin::bindFonts(MenuSize size)
{
	for (size_t i = 0; i < MENU_FONT_COUNT; ++i)
	{
		const FontRole &role = FONT_ROLES[i];
		float points = role.regular.points;
		switch (size)
		{
		case MenuSize::Regular:
		case MenuSize::Large:
		case MenuSize::Small: points *= menuSizeScale(size); break;
		case MenuSize::Compact: points = role.compactPoints; break;
		}
		iV_BindMenuFont(FONT_SLOTS[i], points, role.regular.face, role.regular.letterSpacing);
	}
}

const MenuSkinSettings &menuSkinSettings()
{
	return currentSettings;
}

void menuSetSkinSettings(const MenuSkinSettings &settings)
{
	currentSettings = settings;
}

void menuLoadSkinSettings(const std::function<nonstd::optional<int> (const std::string &key)> &getInteger)
{
	MenuSkinSettings settings;
	if (auto value = getInteger("menuSkin"))
	{
		settings.skin = value.value() == 1 ? MenuSkinId::Classic : MenuSkinId::Modern;
	}
	if (auto value = getInteger("menuCorners"))
	{
		// (Hex is for comparison only, not an option)
		settings.corners = value.value() == 1 ? MenuCorners::Rounded : MenuCorners::Chamfered;
	}
	if (auto value = getInteger("menuWideAtLeft"))
	{
		settings.wideAtLeft = value.value() != 0;
	}
	if (auto value = getInteger("menuListBackdrop"))
	{
		settings.listBackdrop = value.value() != 0;
	}
	currentSettings = settings;
}

void menuSaveSkinSettings(const std::function<void (const std::string &key, int value)> &setInteger)
{
	setInteger("menuSkin", static_cast<int>(currentSettings.skin));
	setInteger("menuCorners", currentSettings.corners == MenuCorners::Rounded ? 1 : 0);
	setInteger("menuWideAtLeft", currentSettings.wideAtLeft ? 1 : 0);
	setInteger("menuListBackdrop", currentSettings.listBackdrop ? 1 : 0);
}

MenuSkin &currentMenuSkin()
{
	MenuSkinId id = currentSettings.skin;
	// Over a game, the menus take the skin that matches the HUD's
	if (GetGameMode() == GS_NORMAL)
	{
		id = currentHudSkin().id() == HudSkinId::Classic ? MenuSkinId::Classic : MenuSkinId::Modern;
	}
	MenuSkin &skin = id == MenuSkinId::Classic ? classicMenuSkin() : modernMenuSkin();
	skin.update(menuLayoutSize(), currentSettings.corners);
	return skin;
}
