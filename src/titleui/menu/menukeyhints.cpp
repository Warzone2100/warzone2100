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

#include "menukeyhints.h"

#include "lib/framework/i18n.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/pieblitfunc.h"

#include <algorithm>
#include <cstring>

// MARK: - Keycaps

int menuKeycapWidth(const MenuSkin& skin, MenuText& label)
{
	const MenuMetrics& m = skin.metrics();
	return std::max(menuKeycapHeight(skin), label.centeredWidth(skin) + 2 * m.badgePadX);
}

int menuKeycapHeight(const MenuSkin& skin)
{
	const MenuMetrics& m = skin.metrics();
	return iV_GetTextLineSize(skin.font(MenuFont::SmallBold)) + 2 * m.badgePadY + 2;
}

static void drawKeycap(MenuSkin& skin, MenuText& label, const WzRect& rect, PIELIGHT textColour, bool inWell)
{
	const MenuColors& colors = skin.colors();
	const int h = menuKeycapHeight(skin);
	const int w = std::min(rect.width(), menuKeycapWidth(skin, label));
	const WzRect cap(rect.x(), rect.y() + (rect.height() - h) / 2, w, h);
	UiBoxStyle style = skin.shape(MenuShapeKind::Button, static_cast<float>(cap.width()), static_cast<float>(cap.height()));
	style.fill = inWell ? colors.panelSolid : colors.wellSolid;
	style.fillBottom.reset();
	style.border = colors.panelBorder;
	style.borderWidth = 1.f;
	pie_DrawRoundedBox(static_cast<float>(cap.left()), static_cast<float>(cap.top()), static_cast<float>(cap.right()), static_cast<float>(cap.bottom()), style);
	const int padX = skin.metrics().badgePadX / 2;
	label.drawCentered(skin, WzRect(cap.x() + padX, cap.y(), cap.width() - 2 * padX, cap.height()), textColour);
}

void menuDrawKeycap(MenuSkin& skin, MenuText& label, const WzRect& rect, bool dim, bool inWell)
{
	drawKeycap(skin, label, rect, dim ? skin.colors().label : skin.colors().text, inWell);
}

// MARK: - Key hints

int menuKeyHintWidth(const MenuSkin& skin, MenuText& key, MenuText& action)
{
	return menuKeycapWidth(skin, key) + skin.metrics().gap / 2 + action.naturalWidth(skin);
}

int menuKeyHintSpacing(const MenuSkin& skin)
{
	const MenuMetrics& m = skin.metrics();
	return m.gap + m.gap / 2;
}

void menuDrawKeyHint(MenuSkin& skin, MenuText& key, MenuText& action, const WzRect& rect)
{
	const MenuColors& colors = skin.colors();
	const int capW = menuKeycapWidth(skin, key);
	// (the hint keys are in the second text color, a less bright white than the keycaps of Controls)
	drawKeycap(skin, key, WzRect(rect.x(), rect.y(), capW, rect.height()), colors.text2, false);
	const int x = rect.x() + capW + skin.metrics().gap / 2;
	action.drawLeft(skin, WzRect(x, rect.y(), std::max(0, rect.right() - x), rect.height()), colors.label);
}

// MARK: - Gamepad hints

bool menuKeyHintsShowGamepad()
{
	return gamepadIsConnected() && isGamepadActiveInput();
}

MenuGamepadGlyphs::MenuGamepadGlyphs() = default;
MenuGamepadGlyphs::~MenuGamepadGlyphs() = default;

gfx_api::texture* MenuGamepadGlyphs::glyph(GAMEPAD_INPUT button, unsigned int size)
{
	const char* guid = gamepadDeviceGUID();
	if (deviceGUID != guid || pixelSize != size)
	{
		textures.clear();
		deviceGUID = guid;
		pixelSize = size;
	}
	auto it = textures.find(button);
	if (it == textures.end())
	{
		// (a button without a glyph is kept as nullptr, so it isn't asked for again)
		std::unique_ptr<gfx_api::texture> texture;
		std::vector<unsigned char> rgba;
		unsigned int width = 0;
		unsigned int height = 0;
		iV_Image image;
		if (gamepadGetButtonGlyph(button, size, rgba, width, height) && image.allocate(width, height, 4, false))
		{
			memcpy(image.bmp_w(), rgba.data(), rgba.size());
			texture.reset(gfx_api::context::get().loadTextureFromUncompressedImage(std::move(image), gfx_api::texture_type::user_interface, "menugamepadglyph"));
		}
		it = textures.emplace(button, std::move(texture)).first;
	}
	return it->second.get();
}

MenuGamepadHints::MenuGamepadHints() = default;
MenuGamepadHints::~MenuGamepadHints() = default;

static bool isKey(const WzString& key, const char* name)
{
	return key == WzString::fromUtf8(name) || key == WzString::fromUtf8(gettext(name));
}

void MenuGamepadHints::set(const std::vector<std::pair<WzString, WzString>>& keyHints)
{
	hints.clear();
	auto add = [this](GAMEPAD_INPUT button, const WzString& action) {
		auto hint = std::make_unique<Hint>();
		hint->button = button;
		hint->name.setText(WzString::fromUtf8(gamepadButtonName(button)));
		hint->action.setText(action);
		hints.push_back(std::move(hint));
	};
	for (const auto& keyHint : keyHints)
	{
		if (isKey(keyHint.first, "Esc"))
		{
			add(GPAD_BTN_START, keyHint.second);
		}
	}
	const WzString select = WzString::fromUtf8(_("Select"));
	add(GPAD_BTN_SOUTH, select);
	for (const auto& keyHint : keyHints)
	{
		if ((isKey(keyHint.first, "Enter") || isKey(keyHint.first, "Ctrl+Enter")) && keyHint.second != select)
		{
			add(GPAD_BTN_WEST, keyHint.second);
		}
	}
}

int MenuGamepadHints::hintWidth(const MenuSkin& skin, Hint& hint)
{
	const int glyphW = std::max(menuKeycapHeight(skin), menuKeycapWidth(skin, hint.name));
	return glyphW + skin.metrics().gap / 2 + hint.action.naturalWidth(skin);
}

int MenuGamepadHints::width(const MenuSkin& skin)
{
	int w = 0;
	for (auto& hint : hints)
	{
		w += hintWidth(skin, *hint) + menuKeyHintSpacing(skin);
	}
	return std::max(0, w - menuKeyHintSpacing(skin));
}

void MenuGamepadHints::draw(MenuSkin& skin, const WzRect& rect)
{
	const MenuColors& colors = skin.colors();
	const int size = menuKeycapHeight(skin) + 2;
	int x = rect.x();
	for (auto& hint : hints)
	{
		gfx_api::texture* texture = glyphs.glyph(hint->button, static_cast<unsigned int>(size * 2));
		const int glyphW = texture ? size : menuKeycapWidth(skin, hint->name);
		const int w = glyphW + skin.metrics().gap / 2 + hint->action.naturalWidth(skin);
		if (x + w > rect.right())
		{
			break;
		}
		if (texture)
		{
			iV_DrawImageAnisotropic(*texture, Vector2i(x, rect.y() + (rect.height() - size) / 2), Vector2f(0.f, 0.f), Vector2f(static_cast<float>(size), static_cast<float>(size)), 0.f, WZCOL_WHITE);
		}
		else
		{
			menuDrawKeycap(skin, hint->name, WzRect(x, rect.y(), glyphW, rect.height()), true);
		}
		const int textX = x + glyphW + skin.metrics().gap / 2;
		hint->action.drawLeft(skin, WzRect(textX, rect.y(), std::max(0, rect.right() - textX), rect.height()), colors.label);
		x += w + menuKeyHintSpacing(skin);
	}
}

// MARK: - Key hints for an action bar

std::shared_ptr<MenuKeyHints> MenuKeyHints::make(const std::vector<std::pair<WzString, WzString>>& hints)
{
	auto widget = std::make_shared<MenuKeyHints>();
	for (const auto& hint : hints)
	{
		widget->addHint(hint.first, hint.second);
	}
	return widget;
}

void MenuKeyHints::addHint(const WzString& key, const WzString& action)
{
	auto hint = std::make_unique<Hint>();
	hint->key.setText(key);
	hint->action.setText(action);
	hints.push_back(std::move(hint));
	keyHints.emplace_back(key, action);
	gamepadHints.set(keyHints);
}

void MenuKeyHints::display(int xOffset, int yOffset)
{
	MenuSkin& skin = currentMenuSkin();
	if (menuKeyHintsShowGamepad())
	{
		gamepadHints.draw(skin, WzRect(xOffset + x(), yOffset + y(), width(), height()));
		return;
	}
	int x0 = xOffset + x();
	const int right = x0 + width();
	for (auto& hint : hints)
	{
		const int w = menuKeyHintWidth(skin, hint->key, hint->action);
		if (x0 + w > right)
		{
			break;
		}
		menuDrawKeyHint(skin, hint->key, hint->action, WzRect(x0, yOffset + y(), w, height()));
		x0 += w + menuKeyHintSpacing(skin);
	}
}

int32_t MenuKeyHints::idealWidth()
{
	MenuSkin& skin = currentMenuSkin();
	int w = 0;
	for (auto& hint : hints)
	{
		w += menuKeyHintWidth(skin, hint->key, hint->action) + menuKeyHintSpacing(skin);
	}
	// (as wide as the wider of the two, so the action bar keeps its layout when the input changes)
	return std::max({0, w - menuKeyHintSpacing(skin), gamepadHints.width(skin)});
}

int32_t MenuKeyHints::idealHeight()
{
	return menuKeycapHeight(currentMenuSkin());
}
