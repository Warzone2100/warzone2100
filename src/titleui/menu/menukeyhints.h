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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUKEYHINTS_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUKEYHINTS_H__

/**
 * Keycaps (a key's name in a small key-shaped box) and the key hints of a screen's action bar ("Esc Back  Enter
 * Start"). Every screen's hints use MenuKeyHints, or menuDrawKeyHint where they share a line with other text, so
 * they look the same everywhere: the key in a keycap, in the second text color, then what it does.
 */

#include "menuwidgets.h"

#include "lib/framework/gamepad_input.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gfx_api
{
	struct texture;
}

int menuKeycapWidth(const MenuSkin& skin, MenuText& label);
int menuKeycapHeight(const MenuSkin& skin);
/// Draws a keycap, centered vertically in `rect` and as wide as it (at most).
/// dim: the label in the labels' color. inWell: on a field's sunken fill, so raised in the panel's color
void menuDrawKeycap(MenuSkin& skin, MenuText& label, const WzRect& rect, bool dim = false, bool inWell = false);

/// One key hint's width: its keycap (`key`, in MenuFont::SmallBold), a small gap, and what it does (`action`)
int menuKeyHintWidth(const MenuSkin& skin, MenuText& key, MenuText& action);
/// The space between two key hints
int menuKeyHintSpacing(const MenuSkin& skin);
/// Draws one key hint at the left of `rect`, centered vertically. The key is a less bright white than the screen's
/// text, so the hints stay quiet
void menuDrawKeyHint(MenuSkin& skin, MenuText& key, MenuText& action, const WzRect& rect);

/// Whether key hints show the gamepad's buttons: a controller is connected and was the last input used
bool menuKeyHintsShowGamepad();

/// The connected controller's button glyphs as textures, made on first use and again when the controller or the
/// size changes
class MenuGamepadGlyphs
{
public:
	MenuGamepadGlyphs();
	~MenuGamepadGlyphs();
	/// nullptr where the controller has no glyph for the button
	gfx_api::texture* glyph(GAMEPAD_INPUT button, unsigned int size);

private:
	std::map<GAMEPAD_INPUT, std::unique_ptr<gfx_api::texture>> textures;
	std::string deviceGUID;
	unsigned int pixelSize = 0;
};

/// Key hints as the gamepad's buttons, for the ones a gamepad does in the menus: Start for Esc, the west button for
/// Enter, and the south button, which clicks what the cursor is on
class MenuGamepadHints
{
public:
	MenuGamepadHints();
	~MenuGamepadHints();
	/// From the keyboard's hints (key, action)
	void set(const std::vector<std::pair<WzString, WzString>>& keyHints);
	int width(const MenuSkin& skin);
	/// Draws the hints from the left of `rect`, leaving out the ones that don't fit
	void draw(MenuSkin& skin, const WzRect& rect);

private:
	struct Hint
	{
		GAMEPAD_INPUT button = GPAD_BTN_SOUTH;
		MenuText name{MenuFont::SmallBold}; ///< (drawn as a keycap where the controller has no glyph)
		MenuText action{MenuFont::Small};
	};
	int hintWidth(const MenuSkin& skin, Hint& hint);
	std::vector<std::unique_ptr<Hint>> hints;
	MenuGamepadGlyphs glyphs;
};

/// Key hints for an action bar: pairs of a keycap and what it does (ex. Esc Back). Hints that don't fit are left out.
/// While a gamepad is in use, they show its buttons instead (see MenuGamepadHints)
class MenuKeyHints : public WIDGET
{
public:
	static std::shared_ptr<MenuKeyHints> make(const std::vector<std::pair<WzString, WzString>>& hints = {});
	void addHint(const WzString& key, const WzString& action);
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	struct Hint
	{
		MenuText key{MenuFont::SmallBold};
		MenuText action{MenuFont::Small};
	};
	std::vector<std::unique_ptr<Hint>> hints;
	std::vector<std::pair<WzString, WzString>> keyHints;
	MenuGamepadHints gamepadHints;
};

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUKEYHINTS_H__
