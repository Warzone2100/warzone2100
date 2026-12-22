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

#include "menuwidgets.h"
#include "menulayout.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/gamepad_input.h"
#include "lib/widget/editbox.h"
#include "lib/widget/form.h"
#include "lib/widget/paragraph.h"
#include "lib/widget/scrollablelist.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace
{

constexpr uint32_t TOGGLE_SLIDE_MS = 140;
constexpr uint32_t STEPPER_REPEAT_DELAY_MS = 420;
constexpr uint32_t STEPPER_REPEAT_MS = 70;
constexpr uint32_t PULSE_MS = 1600;

void playClickSound()
{
	if (auto callback = WidgGetAudioCallback())
	{
		callback(WidgGetClickedAudioID());
	}
}

void playHighlightSound()
{
	if (auto callback = WidgGetAudioCallback())
	{
		callback(WidgGetHilightAudioID());
	}
}

WzRect screenRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

}

// MARK: - MenuText

void MenuText::setText(const WzString &newText)
{
	if (newText == text)
	{
		return;
	}
	text = newText;
	dirty = true;
	natural = -1;
	oddInk = -1;
}

void MenuText::setRole(MenuFont newRole)
{
	if (newRole == role)
	{
		return;
	}
	role = newRole;
	dirty = true;
	natural = -1;
	oddInk = -1;
}

WzText &MenuText::fitted(const MenuSkin &skin, int maxWidth)
{
	maxWidth = std::max(0, maxWidth);
	if (dirty || maxWidth != fittedWidth || skin.generation() != fittedGeneration || &skin != fittedSkin)
	{
		wzText.setText(text, skin.font(role), maxWidth);
		fittedWidth = maxWidth;
		fittedGeneration = skin.generation();
		fittedSkin = &skin;
		dirty = false;
	}
	return wzText;
}

int MenuText::naturalWidth(const MenuSkin &skin)
{
	if (natural < 0 || naturalGeneration != skin.generation())
	{
		natural = text.isEmpty() ? 0 : static_cast<int>(iV_GetTextWidth(text, skin.font(role)));
		naturalGeneration = skin.generation();
	}
	return natural;
}

int MenuText::centeredWidth(const MenuSkin &skin, int padding)
{
	const int width = naturalWidth(skin);
	if (width <= 0)
	{
		return width;
	}
	if (oddInk < 0 || oddInkGeneration != skin.generation())
	{
		// (drawCentered puts the drawn pixels on whole pixels, so an odd room beside them leaves them half a pixel
		// to one side)
		const int ink = static_cast<int>(std::lround(fitted(skin, 0).inkWidth()));
		oddInk = (width - ink) % 2 != 0 ? 1 : 0;
		oddInkGeneration = skin.generation();
	}
	return width + ((oddInk + padding) % 2 != 0 ? 1 : 0);
}

int MenuText::lineSize(const MenuSkin &skin)
{
	return iV_GetTextLineSize(skin.font(role));
}

void MenuText::drawLeft(const MenuSkin &skin, const WzRect &rect, PIELIGHT colour)
{
	if (text.isEmpty() || rect.width() <= 0)
	{
		return;
	}
	WzText &wz = fitted(skin, rect.width());
	const float y = wz.lineCenteredBaseline(rect);
	render(skin, wz, static_cast<float>(rect.x()), y, colour);
}

void MenuText::drawCentered(const MenuSkin &skin, const WzRect &rect, PIELIGHT colour)
{
	if (text.isEmpty() || rect.width() <= 0)
	{
		return;
	}
	WzText &wz = fitted(skin, rect.width());
	// (across, on its drawn pixels, as a glyph's side bearings differ)
	const float y = wz.lineCenteredBaseline(rect);
	render(skin, wz, wz.inkCenteredX(rect), y, colour);
}

void MenuText::drawRight(const MenuSkin &skin, const WzRect &rect, PIELIGHT colour)
{
	if (text.isEmpty() || rect.width() <= 0)
	{
		return;
	}
	WzText &wz = fitted(skin, rect.width());
	const int x = rect.right() - wz.width();
	const float y = wz.lineCenteredBaseline(rect);
	render(skin, wz, static_cast<float>(x), y, colour);
}

void MenuText::render(const MenuSkin &skin, WzText &wz, float x, float y, PIELIGHT colour) const
{
	if (const auto shadow = skin.textShadow(role))
	{
		const float offset = std::max(1.f, std::round(2.f * skin.metrics().scale));
		wz.render(x + offset, y + offset, shadow.value());
	}
	wz.render(x, y, colour);
}

// MARK: - MenuControl

void MenuControl::setDisabled(bool value)
{
	disabled = value;
	if (disabled)
	{
		pressed = false;
	}
}

bool MenuControl::focusable() const
{
	return !disabled;
}

void MenuControl::setFocused(bool value)
{
	focused = value;
	if (focused)
	{
		menuEnsureVisible(*this);
	}
}

bool MenuControl::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate && !disabled)
	{
		activate();
		return true;
	}
	return false;
}

void MenuControl::activate()
{
	if (disabled)
	{
		return;
	}
	playClickSound();
	if (onClick)
	{
		// (the handler may destroy this widget)
		auto self = shared_from_this();
		onClick(*this);
	}
}

MenuState MenuControl::menuState() const
{
	MenuState state;
	state.hover = hover && !disabled;
	state.pressed = pressed && !disabled;
	state.selected = selected;
	state.focused = focused;
	state.disabled = disabled;
	return state;
}

void MenuControl::clicked(W_CONTEXT *, WIDGET_KEY key)
{
	if (!disabled && key == WKEY_PRIMARY)
	{
		pressed = true;
	}
}

void MenuControl::released(W_CONTEXT *, WIDGET_KEY key)
{
	if (!pressed || key != WKEY_PRIMARY)
	{
		return;
	}
	pressed = false;
	activate();
}

void MenuControl::highlight(W_CONTEXT *)
{
	hover = true;
	if (!disabled && currentMenuSkin().id() == MenuSkinId::Classic)
	{
		// (as the original's buttons)
		playHighlightSound();
	}
	if (isGamepadActiveInput())
	{
		// (the gamepad's cursor moved here: show the whole control)
		menuEnsureVisible(*this);
	}
}

void MenuControl::highlightLost()
{
	hover = false;
	pressed = false;
}

void MenuControl::pressCancelled(WIDGET_KEY)
{
	pressed = false;
	hover = false;
}

void MenuControl::drawFocus(const WzRect &rect)
{
	if (focused && !disabled)
	{
		currentMenuSkin().drawFocusRing(rect, focusShape());
	}
	else if (pulsing && !disabled)
	{
		// (a 1.6 s breath, never quite out, or steady with reduced motion)
		float strength = 0.8f;
		if (!menuReduceMotion())
		{
			const float phase = static_cast<float>(wzGetTicks() % PULSE_MS) / static_cast<float>(PULSE_MS);
			strength = 0.25f + 0.75f * (0.5f - 0.5f * std::cos(phase * 6.2831853f));
		}
		currentMenuSkin().drawPulseRing(rect, focusShape(), strength);
	}
}

// MARK: - MenuButton

std::shared_ptr<MenuButton> MenuButton::make(const WzString &labelText, MenuButtonKind kind, nonstd::optional<MenuIcon> icon)
{
	auto button = std::make_shared<MenuButton>();
	button->label.setText(labelText);
	button->kind = kind;
	button->icon = icon;
	button->setGeometry(0, 0, button->idealWidth(), button->idealHeight());
	return button;
}

std::shared_ptr<MenuButton> MenuButton::makePrimary(const WzString &labelText, const WzString &subtitleText)
{
	auto button = std::make_shared<MenuButton>();
	button->label.setText(labelText);
	button->label.setRole(MenuFont::Primary);
	button->subtitle.setText(subtitleText);
	button->kind = MenuButtonKind::Primary;
	button->callToAction = true;
	button->setGeometry(0, 0, button->idealWidth(), button->idealHeight());
	return button;
}

void MenuButton::setLabel(const WzString &labelText)
{
	label.setText(labelText);
}

void MenuButton::setSubtitle(const WzString &subtitleText)
{
	subtitle.setText(subtitleText);
}

std::string MenuButton::getTip()
{
	// The whole label when it's cut
	if (tip.empty() && label.truncated())
	{
		return label.getText().toUtf8();
	}
	return tip;
}

void MenuButton::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	if (callToAction)
	{
		skin.drawPrimary(rect, state);
	}
	else
	{
		skin.drawButton(rect, kind, state);
	}
	PIELIGHT textColour = skin.buttonTextColor(kind, state);
	if (navText)
	{
		textColour = skin.navTextColor(state);
	}
	else if ((callToAction || strongText) && !state.disabled)
	{
		textColour = skin.colors().text;
	}
	const int padX = callToAction ? m.rowPadX + m.gap : m.buttonPadX;
	int x0 = rect.x() + padX;
	const int x1 = rect.right() - padX;
	const bool iconOnly = label.empty() && icon.has_value();
	if (icon.has_value() && !callToAction && !iconOnly)
	{
		// The icon and label as one, centered (a button wider than its content, ex. stretched to its pane)
		const int content = m.smallIconSize + m.gap * 3 / 4 + label.naturalWidth(skin);
		x0 = std::max(x0, rect.x() + (rect.width() - content) / 2);
	}
	if (icon.has_value())
	{
		const int size = callToAction ? m.iconSize : m.smallIconSize;
		const int iconX = iconOnly ? rect.x() + (rect.width() - size) / 2 : x0;
		skin.drawIcon(icon.value(), WzRect(iconX, rect.y() + (rect.height() - size) / 2, size, size), callToAction ? skin.colors().accentText : textColour);
		x0 += size + m.gap * 3 / 4;
	}
	if (iconOnly)
	{
		drawFocus(rect);
		return;
	}
	if (callToAction && !subtitle.empty() && skin.size() != MenuSize::Compact)
	{
		const int titleH = label.lineSize(skin);
		const int subH = subtitle.lineSize(skin);
		const int top = rect.y() + (rect.height() - titleH - subH) / 2;
		label.drawLeft(skin, WzRect(x0, top, x1 - x0, titleH), textColour);
		subtitle.drawLeft(skin, WzRect(x0, top + titleH, x1 - x0, subH), state.disabled ? skin.colors().label : skin.colors().text2);
	}
	else if (callToAction || icon.has_value())
	{
		label.drawLeft(skin, WzRect(x0, rect.y(), x1 - x0, rect.height()), textColour);
	}
	else
	{
		label.drawCentered(skin, WzRect(x0, rect.y(), x1 - x0, rect.height()), textColour);
	}
	drawFocus(rect);
}

int32_t MenuButton::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (label.empty() && icon.has_value())
	{
		return idealHeight();
	}
	const int padX = callToAction ? m.rowPadX + m.gap : m.buttonPadX;
	// (a label alone is drawn centered)
	int width = 2 * padX + ((callToAction || icon.has_value()) ? label.naturalWidth(skin) : label.centeredWidth(skin));
	if (callToAction && !subtitle.empty())
	{
		width = std::max(width, 2 * padX + subtitle.naturalWidth(skin));
	}
	if (icon.has_value())
	{
		width += (callToAction ? m.iconSize : m.smallIconSize) + m.gap * 3 / 4;
	}
	return width;
}

int32_t MenuButton::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	if (callToAction)
	{
		return std::max(m.rowHeight + m.rowHeight / 6, m.minTouchHeight + 4);
	}
	return m.buttonHeight;
}

// MARK: - MenuChip

std::shared_ptr<MenuChip> MenuChip::make(const WzString &labelText, bool toggles)
{
	auto chip = std::make_shared<MenuChip>();
	chip->label.setText(labelText);
	chip->toggles = toggles;
	chip->setGeometry(0, 0, chip->idealWidth(), chip->idealHeight());
	return chip;
}

void MenuChip::setLabel(const WzString &labelText)
{
	label.setText(labelText);
}

void MenuChip::setCount(nonstd::optional<int> count)
{
	countText.setText(count.has_value() ? WzString::number(count.value()) : WzString());
}

void MenuChip::activate()
{
	if (disabled)
	{
		return;
	}
	if (toggles)
	{
		selected = !selected;
	}
	MenuControl::activate();
}

void MenuChip::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	skin.drawChip(rect, state);
	PIELIGHT colour = state.disabled ? skin.colors().label : (state.selected ? skin.colors().text : skin.navTextColor(state));
	if (showsCheck && !state.selected && !state.hover)
	{
		colour = skin.colors().label;
	}
	int x1 = rect.right() - m.chipPadX;
	if (opensMenu)
	{
		const int size = m.chevronSize;
		skin.drawIcon(MenuIcon::ChevronDown, WzRect(x1 - size, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().text2);
		x1 -= size + m.gap / 2;
	}
	if (!countText.empty())
	{
		const int w = countText.naturalWidth(skin);
		countText.drawRight(skin, WzRect(x1 - w, rect.y(), w, rect.height()), state.selected ? skin.colors().accentText : skin.colors().text2);
		x1 -= w + m.gap / 2;
	}
	int x0 = rect.x() + m.chipPadX;
	if (showsCheck && state.selected)
	{
		const int size = checkSize();
		skin.drawIcon(MenuIcon::Check, WzRect(x0, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().accentText);
		x0 += size + m.gap / 2;
	}
	label.drawLeft(skin, WzRect(x0, rect.y(), x1 - x0, rect.height()), colour);
	drawFocus(rect);
}

int32_t MenuChip::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	int width = 2 * m.chipPadX + label.naturalWidth(skin);
	if (showsCheck && selected)
	{
		width += checkSize() + m.gap / 2;
	}
	if (!countText.empty())
	{
		width += countText.naturalWidth(skin) + m.gap / 2;
	}
	if (opensMenu)
	{
		width += m.chevronSize + m.gap / 2;
	}
	return width;
}

int32_t MenuChip::idealHeight()
{
	return currentMenuSkin().metrics().chipHeight;
}

// MARK: - MenuBadge

std::shared_ptr<MenuBadge> MenuBadge::make(const WzString &labelText, MenuTone tone)
{
	auto badge = std::make_shared<MenuBadge>();
	badge->label.setText(labelText);
	badge->tone = tone;
	badge->setGeometry(0, 0, badge->idealWidth(), badge->idealHeight());
	return badge;
}

void MenuBadge::setLabel(const WzString &labelText)
{
	label.setText(labelText);
}

WzSize MenuBadge::sizeFor(MenuText &text, const MenuSkin &skin)
{
	const MenuMetrics &m = skin.metrics();
	return WzSize(text.centeredWidth(skin) + 2 * m.badgePadX, text.lineSize(skin) + 2 * m.badgePadY);
}

void MenuBadge::draw(MenuText &text, MenuTone tone, const WzRect &rect, MenuSkin &skin)
{
	skin.drawBadge(rect, tone);
	const int padX = skin.metrics().badgePadX;
	text.drawCentered(skin, WzRect(rect.x() + padX, rect.y(), rect.width() - 2 * padX, rect.height()), skin.toneColor(tone));
}

void MenuBadge::display(int xOffset, int yOffset)
{
	draw(label, tone, screenRect(*this, xOffset, yOffset), currentMenuSkin());
}

int32_t MenuBadge::idealWidth()
{
	return sizeFor(label, currentMenuSkin()).width();
}

int32_t MenuBadge::idealHeight()
{
	return sizeFor(label, currentMenuSkin()).height();
}

// MARK: - MenuToggle

std::shared_ptr<MenuToggle> MenuToggle::make(bool on)
{
	auto toggle = std::make_shared<MenuToggle>();
	toggle->on = on;
	toggle->setGeometry(0, 0, toggle->idealWidth(), toggle->idealHeight());
	return toggle;
}

void MenuToggle::setOn(bool value, bool animate)
{
	if (value == on)
	{
		return;
	}
	on = value;
	changedAt = (animate && !menuReduceMotion()) ? wzGetTicks() : 0;
}

void MenuToggle::activate()
{
	if (disabled)
	{
		return;
	}
	setOn(!on, true);
	MenuControl::activate();
	if (onChange)
	{
		onChange(*this, on);
	}
}

bool MenuToggle::handleKey(MenuKey key)
{
	if ((key == MenuKey::Left && on) || (key == MenuKey::Right && !on))
	{
		activate();
		return true;
	}
	return MenuControl::handleKey(key);
}

float MenuToggle::position() const
{
	const float target = on ? 1.f : 0.f;
	if (changedAt == 0)
	{
		return target;
	}
	const float t = std::min(1.f, static_cast<float>(wzGetTicks() - changedAt) / static_cast<float>(TOGGLE_SLIDE_MS));
	const float eased = 1.f - (1.f - t) * (1.f - t);
	return on ? eased : 1.f - eased;
}

void MenuToggle::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	const MenuMetrics &m = skin.metrics();
	// The switch at the right of its rectangle, centered vertically
	const int w = std::min(rect.width(), skin.id() == MenuSkinId::Classic ? m.toggleHeight : m.toggleWidth);
	const int h = std::min(rect.height(), m.toggleHeight);
	const WzRect box(rect.right() - w, rect.y() + (rect.height() - h) / 2, w, h);
	skin.drawToggle(box, position(), menuState());
	drawFocus(box);
}

int32_t MenuToggle::idealWidth()
{
	return currentMenuSkin().metrics().toggleWidth;
}

int32_t MenuToggle::idealHeight()
{
	return currentMenuSkin().metrics().toggleHeight;
}

// MARK: - MenuStepper

std::shared_ptr<MenuStepper> MenuStepper::make(int value, int minimum, int maximum, int step)
{
	auto stepper = std::make_shared<MenuStepper>();
	stepper->minimum = std::min(minimum, maximum);
	stepper->maximum = std::max(minimum, maximum);
	stepper->step = std::max(1, step);
	stepper->setValue(value);
	stepper->setGeometry(0, 0, stepper->idealWidth(), stepper->idealHeight());
	return stepper;
}

void MenuStepper::setValue(int newValue, bool notify)
{
	newValue = std::max(minimum, std::min(maximum, newValue));
	const bool changed = newValue != value;
	value = newValue;
	valueText.setText(format ? format(value) : WzString::number(value));
	if (changed && notify && onChange)
	{
		onChange(*this, value);
	}
}

void MenuStepper::setFormat(const Format &newFormat)
{
	format = newFormat;
	valueText.setText(format ? format(value) : WzString::number(value));
}

void MenuStepper::setRange(int newMinimum, int newMaximum)
{
	minimum = std::min(newMinimum, newMaximum);
	maximum = std::max(newMinimum, newMaximum);
	setValue(value);
}

void MenuStepper::stepBy(int direction)
{
	const int before = value;
	setValue(value + direction * step, true);
	if (value != before)
	{
		playClickSound();
	}
}

bool MenuStepper::handleKey(MenuKey key)
{
	if (disabled)
	{
		return false;
	}
	if (key == MenuKey::Left || key == MenuKey::Right)
	{
		stepBy(key == MenuKey::Left ? -1 : 1);
		return true;
	}
	return false;
}

int MenuStepper::partAt(int localX) const
{
	const int end = height();
	if (localX < end)
	{
		return -1;
	}
	if (localX >= width() - end)
	{
		return 1;
	}
	return 0;
}

void MenuStepper::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
	pressedPart = pressed ? partAt(psContext->mx - x()) : 0;
	if (pressedPart != 0)
	{
		stepBy(pressedPart);
		repeatAt = wzGetTicks() + STEPPER_REPEAT_DELAY_MS;
	}
}

void MenuStepper::released(W_CONTEXT *, WIDGET_KEY)
{
	pressed = false;
	pressedPart = 0;
}

void MenuStepper::run(W_CONTEXT *psContext)
{
	hoverPart = hover ? partAt(psContext->mx - x()) : 0;
	// Held: keep stepping
	if (pressed && pressedPart != 0 && hoverPart == pressedPart && wzGetTicks() >= repeatAt)
	{
		stepBy(pressedPart);
		repeatAt = wzGetTicks() + STEPPER_REPEAT_MS;
	}
}

void MenuStepper::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	MenuState state = menuState();
	state.hover = false;
	skin.drawField(rect, state);
	const int end = rect.height();
	for (int part : {-1, 1})
	{
		const bool atLimit = part < 0 ? value <= minimum : value >= maximum;
		MenuState partState;
		partState.hover = hoverPart == part && !disabled && !atLimit;
		partState.pressed = pressedPart == part && pressed && !atLimit;
		partState.disabled = disabled || atLimit;
		const WzRect partRect(part < 0 ? rect.x() : rect.right() - end, rect.y(), end, end);
		skin.drawButton(WzRect(partRect.x() + 2, partRect.y() + 2, partRect.width() - 4, partRect.height() - 4), MenuButtonKind::Ghost, partState);
		const int size = m.smallIconSize;
		skin.drawIcon(part < 0 ? decreaseIcon : increaseIcon, WzRect(partRect.x() + (end - size) / 2, partRect.y() + (end - size) / 2, size, size), skin.iconColor(partState));
	}
	valueText.drawCentered(skin, WzRect(rect.x() + end, rect.y(), rect.width() - 2 * end, rect.height()), skin.rowTextColor(MenuState{false, false, false, false, disabled}));
	drawFocus(rect);
}

int32_t MenuStepper::idealWidth()
{
	return currentMenuSkin().metrics().stepperWidth;
}

int32_t MenuStepper::idealHeight()
{
	return currentMenuSkin().metrics().stepperHeight;
}

// MARK: - MenuSlider

std::shared_ptr<MenuSlider> MenuSlider::make(int value, int stops)
{
	auto slider = std::make_shared<MenuSlider>();
	slider->stops = std::max(2, stops);
	slider->value = std::max(0, std::min(slider->stops - 1, value));
	slider->setGeometry(0, 0, slider->idealWidth(), slider->idealHeight());
	return slider;
}

void MenuSlider::setValue(int newValue, bool notify)
{
	newValue = std::max(0, std::min(highestStop(), newValue));
	const bool changed = newValue != value;
	value = newValue;
	if (changed && notify && onChange)
	{
		onChange(*this, value);
	}
}

bool MenuSlider::handleKey(MenuKey key)
{
	if (disabled)
	{
		return false;
	}
	if (key == MenuKey::Left || key == MenuKey::Right)
	{
		setValue(value + (key == MenuKey::Left ? -1 : 1), true);
		return true;
	}
	return false;
}

void MenuSlider::setHighestAllowed(nonstd::optional<int> stop)
{
	highestAllowed = stop;
	setValue(value);
}

int MenuSlider::highestStop() const
{
	return highestAllowed.has_value() ? std::max(0, std::min(stops - 1, highestAllowed.value())) : stops - 1;
}

float MenuSlider::fraction(int stop) const
{
	return static_cast<float>(stop) / static_cast<float>(stops - 1);
}

int MenuSlider::stopCenterX(int stop) const
{
	const int inset = currentMenuSkin().sliderKnobInset();
	return inset + static_cast<int>(std::lround(fraction(stop) * static_cast<float>(std::max(0, width() - inset * 2))));
}

void MenuSlider::setFromX(int localX)
{
	const int inset = currentMenuSkin().sliderKnobInset();
	const float span = static_cast<float>(std::max(1, width() - inset * 2));
	const float t = std::max(0.f, std::min(1.f, static_cast<float>(localX - inset) / span));
	setValue(static_cast<int>(std::lround(t * static_cast<float>(stops - 1))), true);
}

void MenuSlider::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
	if (pressed)
	{
		setFromX(psContext->mx - x());
	}
}

void MenuSlider::released(W_CONTEXT *, WIDGET_KEY)
{
	pressed = false;
}

void MenuSlider::mouseDragged(WIDGET_KEY, W_CONTEXT *, W_CONTEXT *current)
{
	if (pressed)
	{
		setFromX(current->mx - x());
	}
}

void MenuSlider::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	MenuSliderMarks marks;
	if (mark.has_value())
	{
		marks.mark = fraction(mark.value());
	}
	marks.highestAllowed = fraction(highestStop());
	skin.drawSlider(rect, fraction(value), menuState(), marks);
	drawFocus(rect);
}

int32_t MenuSlider::idealWidth()
{
	return currentMenuSkin().metrics().sliderWidth;
}

int32_t MenuSlider::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return std::max(m.sliderKnob + 8, m.minTouchHeight - 6);
}

// MARK: - MenuSearchField

namespace
{

void displayNothing(WIDGET *, UDWORD, UDWORD)
{
}

}

std::shared_ptr<MenuSearchField> MenuSearchField::make(const WzString &placeholder)
{
	auto field = std::make_shared<MenuSearchField>();
	field->initialize(placeholder);
	return field;
}

void MenuSearchField::initialize(const WzString &placeholder)
{
	editBox = std::make_shared<W_EDITBOX>();
	editBox->pBoxDisplay = displayNothing;
	editBox->setPlaceholder(placeholder);
	placeholderText = placeholder;
	editBox->setMaxStringSize(128);
	attach(editBox);
	std::weak_ptr<MenuSearchField> weakSelf = std::static_pointer_cast<MenuSearchField>(shared_from_this());
	editBox->setOnEscapeHandler([weakSelf](W_EDITBOX &box) {
		// Esc first clears the text, then leaves the field
		if (!box.getString().isEmpty())
		{
			box.setString(WzString());
		}
		box.stopEditing();
	});
	clearButton = MenuButton::make(WzString(), MenuButtonKind::Ghost, MenuIcon::Close);
	clearButton->setTip(_("Clear"));
	clearButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->setText(WzString());
		}
	});
	attach(clearButton);
	clearButton->hide();
	setGeometry(0, 0, idealWidth(), idealHeight());
}

WzString MenuSearchField::getText() const
{
	return editBox->getString();
}

void MenuSearchField::setText(const WzString &text)
{
	editBox->setString(text);
}

void MenuSearchField::setOnSubmit(const OnSubmit &handler)
{
	std::weak_ptr<MenuSearchField> weakSelf = std::static_pointer_cast<MenuSearchField>(shared_from_this());
	editBox->setOnReturnHandler([weakSelf, handler](W_EDITBOX &box) {
		box.stopEditing();
		auto self = weakSelf.lock();
		if (self && handler)
		{
			handler(*self);
		}
	});
}

void MenuSearchField::setMaxLength(int length)
{
	editBox->setMaxStringSize(length);
}

bool MenuSearchField::editing() const
{
	return editBox->isEditing();
}

void MenuSearchField::setOnReturn(const std::function<void (MenuSearchField &)> &handler)
{
	std::weak_ptr<MenuSearchField> weakSelf = std::static_pointer_cast<MenuSearchField>(shared_from_this());
	editBox->setOnReturnHandler([weakSelf, handler](W_EDITBOX &) {
		auto self = weakSelf.lock();
		if (self && handler)
		{
			handler(*self);
		}
	});
}

void MenuSearchField::setOnPaste(const std::function<WzString (const WzString &)> &transform)
{
	editBox->setOnPasteTransformFunc(transform);
}

void MenuSearchField::setMasked(bool value)
{
	editBox->setMasked(value);
}

void MenuSearchField::activate()
{
	if (disabled)
	{
		return;
	}
	if (!editBox->isEditing())
	{
		W_CONTEXT context = W_CONTEXT::ZeroContext();
		editBox->simulateClick(&context, true);
	}
}

bool MenuSearchField::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		activate();
		return true;
	}
	return false;
}

void MenuSearchField::geometryChanged()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int iconSpace = m.fieldPadX + m.smallIconSize + m.gap / 2;
	const int clearSize = height();
	editBox->FontID = skin.font(MenuFont::Body);
	editBox->setGeometry(iconSpace - 4, 0, std::max(0, width() - iconSpace - clearSize + 4), height());
	clearButton->setGeometry(width() - clearSize, 0, clearSize, clearSize);
	skinGeneration = skin.generation();
}

void MenuSearchField::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		geometryChanged();
	}
	editBox->setTextColor(skin.colors().text);
	editBox->setPlaceholderTextColor(skin.colors().label);
	editBox->setCursorColor(skin.colors().accentText);
	const WzString text = editBox->getString();
	clearButton->show(!text.isEmpty());
	if (text != lastText)
	{
		lastText = text;
		if (onChange)
		{
			onChange(*this, text);
		}
	}
}

void MenuSearchField::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	MenuState state = menuState();
	state.focused = state.focused || editBox->isEditing();
	skin.drawField(rect, state);
	const int size = m.smallIconSize;
	skin.drawIcon(icon, WzRect(rect.x() + m.fieldPadX, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().label);
	if (!editBox->isEditing())
	{
		drawFocus(rect);
	}
}

int32_t MenuSearchField::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (!fitsPlaceholder || placeholderText.isEmpty())
	{
		return m.sliderWidth;
	}
	// The icon, the placeholder with a little room after it, and the clear button's place (as geometryChanged)
	const int iconSpace = m.fieldPadX + m.smallIconSize + m.gap / 2;
	const int textW = static_cast<int>(iV_GetTextWidth(placeholderText, skin.font(MenuFont::Body)));
	return std::max(m.sliderWidth, iconSpace + textW + m.gap / 2 + m.fieldHeight);
}

int32_t MenuSearchField::idealHeight()
{
	return currentMenuSkin().metrics().fieldHeight;
}

// MARK: - MenuChoiceBar

/* How far (pixels) a notch of the mouse wheel scrolls the tabs */
static const float TAB_WHEEL_NOTCH = 40.f;

std::shared_ptr<MenuChoiceBar> MenuChoiceBar::makeTabs(const std::vector<WzString> &labels)
{
	auto bar = std::make_shared<MenuChoiceBar>();
	bar->look = Look::Tabs;
	bar->setLabels(labels);
	bar->setGeometry(0, 0, bar->idealWidth(), bar->idealHeight());
	return bar;
}

std::shared_ptr<MenuChoiceBar> MenuChoiceBar::makeSegments(const std::vector<WzString> &labels)
{
	auto bar = std::make_shared<MenuChoiceBar>();
	bar->look = Look::Segments;
	bar->evenWidths = true;
	bar->setLabels(labels);
	bar->setGeometry(0, 0, bar->idealWidth(), bar->idealHeight());
	return bar;
}

void MenuChoiceBar::setLabels(const std::vector<WzString> &labels)
{
	// (new text alone, ex. the lobby's player counts, doesn't move the tabs)
	const bool countChanged = labels.size() != items.size();
	items.clear();
	items.reserve(labels.size());
	for (const auto &label : labels)
	{
		items.emplace_back(MenuFont::SmallBold);
		items.back().setText(label);
	}
	selectedIndex = std::min(selectedIndex, items.empty() ? 0 : items.size() - 1);
	disabledWhy.clear();
	if (countChanged)
	{
		showSelected = ShowSelected::AtOnce;
	}
}

void MenuChoiceBar::setCounts(const std::vector<WzString> &values)
{
	counts.clear();
	counts.reserve(values.size());
	for (const auto &value : values)
	{
		counts.emplace_back(MenuFont::Small);
		counts.back().setText(value);
	}
}

int MenuChoiceBar::countGap(const MenuSkin &skin) const
{
	return skin.metrics().gap / 2;
}

int MenuChoiceBar::contentWidth(MenuSkin &skin, size_t index)
{
	if (index >= counts.size() || counts[index].empty())
	{
		return items[index].centeredWidth(skin);
	}
	return items[index].naturalWidth(skin) + countGap(skin) + counts[index].naturalWidth(skin);
}

void MenuChoiceBar::setSelectedIndex(size_t index, bool notify)
{
	if (index >= items.size())
	{
		return;
	}
	const bool changed = index != selectedIndex;
	selectedIndex = index;
	if (changed && showSelected == ShowSelected::No)
	{
		showSelected = ShowSelected::Sliding;
	}
	if (changed && notify)
	{
		playClickSound();
		if (onChange)
		{
			onChange(*this, index);
		}
	}
}

void MenuChoiceBar::setItemDisabled(size_t index, bool value, const WzString &why)
{
	if (index >= items.size())
	{
		return;
	}
	disabledWhy.resize(items.size());
	disabledWhy[index] = value ? nonstd::optional<WzString>(why) : nonstd::nullopt;
}

bool MenuChoiceBar::handleKey(MenuKey key)
{
	if (disabled || items.empty())
	{
		return false;
	}
	// (Left and Right step over the dimmed choices)
	if (key == MenuKey::Left)
	{
		for (size_t i = selectedIndex; i-- > 0;)
		{
			if (!itemDisabled(i))
			{
				setSelectedIndex(i, true);
				break;
			}
		}
		return true;
	}
	if (key == MenuKey::Right)
	{
		for (size_t i = selectedIndex + 1; i < items.size(); ++i)
		{
			if (!itemDisabled(i))
			{
				setSelectedIndex(i, true);
				break;
			}
		}
		return true;
	}
	return false;
}

int MenuChoiceBar::itemGap(const MenuSkin &skin) const
{
	return look == Look::Tabs ? skin.metrics().gap / 2 : 0;
}

std::vector<int> MenuChoiceBar::tabWidths(MenuSkin &skin)
{
	const int count = static_cast<int>(items.size());
	std::vector<int> widths;
	int content = 0;
	for (size_t i = 0; i < items.size(); ++i)
	{
		widths.push_back(contentWidth(skin, i));
		content += widths.back();
	}
	const int padX = skin.metrics().tabPadX;
	const int gap = itemGap(skin);
	// (display() keeps half the padding clear of the label)
	const int leastPad = (padX + 1) / 2;
	const int room = width() - gap * (count - 1) - content;
	int pad = padX;
	if (room >= 2 * leastPad * count)
	{
		pad = std::min(room / (2 * count), padX);
	}
	else
	{
		// They scroll. Adjust the padding so the bar's end cuts a label, to show there are more
		const int seen = height() * 3 / 4; // (how much of the label must show)
		auto cutsLabel = [&](int withPad) {
			int labelX = withPad;
			for (int w : widths)
			{
				if (labelX + w > width())
				{
					return labelX + seen <= width() && labelX + w >= width() + seen / 2;
				}
				labelX += w + 2 * withPad + gap;
			}
			return false;
		};
		for (int change = 0; change <= padX - leastPad; ++change)
		{
			if (cutsLabel(padX - change) || cutsLabel(padX + change))
			{
				pad = cutsLabel(padX - change) ? padX - change : padX + change;
				break;
			}
		}
	}
	for (int &w : widths)
	{
		w += 2 * pad;
	}
	return widths;
}

int MenuChoiceBar::maxScroll()
{
	if (look != Look::Tabs || items.empty())
	{
		return 0;
	}
	MenuSkin &skin = currentMenuSkin();
	const auto widths = tabWidths(skin);
	const int total = std::accumulate(widths.begin(), widths.end(), itemGap(skin) * (static_cast<int>(items.size()) - 1));
	return std::max(0, total - width());
}

void MenuChoiceBar::runScroll()
{
	const uint32_t now = wzGetTicks();
	const float elapsed = static_cast<float>(std::min<uint32_t>(now - lastScrollRun, 100));
	lastScrollRun = now;
	const float most = static_cast<float>(maxScroll());
	if (most <= 0.f)
	{
		scroll = 0.f;
		flingVelocity = 0.f;
		slideTo.reset();
		showSelected = ShowSelected::No;
		return;
	}
	if (showSelected != ShowSelected::No && !dragging)
	{
		scroll = std::clamp(scroll, 0.f, most);
		// Clear of the fades at the edges
		const auto rects = itemRects();
		const WzRect &rect = rects[selectedIndex];
		const float fade = static_cast<float>(height());
		const float left = scroll + static_cast<float>(rect.left()) - fade;
		const float right = scroll + static_cast<float>(rect.right() - width()) + fade;
		const float to = std::clamp(std::min(std::max(scroll, right), left), 0.f, most);
		flingVelocity = 0.f;
		slideTo.reset();
		if (showSelected == ShowSelected::AtOnce || menuReduceMotion())
		{
			scroll = to;
		}
		else
		{
			slideTo = to;
		}
		showSelected = ShowSelected::No;
	}
	if (hover)
	{
		const Vector2f wheel = mouseWheelIsPrecise() ? getMouseWheelSpeedPrecise() : Vector2f(getMouseWheelSpeed());
		if (wheel.x != 0.f || wheel.y != 0.f)
		{
			slideTo.reset();
			scroll += (wheel.x - wheel.y) * TAB_WHEEL_NOTCH;
		}
	}
	if (flingVelocity != 0.f)
	{
		scroll += flingVelocity * elapsed;
		flingVelocity *= std::exp(-elapsed / 325.f);
		if (scroll <= 0.f || scroll >= most || std::abs(flingVelocity) < 0.02f)
		{
			flingVelocity = 0.f;
		}
	}
	else if (slideTo.has_value())
	{
		scroll += (slideTo.value() - scroll) * (1.f - std::exp(-elapsed / 60.f));
		if (std::abs(slideTo.value() - scroll) < 0.5f)
		{
			scroll = slideTo.value();
			slideTo.reset();
		}
	}
	scroll = std::clamp(scroll, 0.f, most);
}

void MenuChoiceBar::pressCancelled(WIDGET_KEY key)
{
	MenuControl::pressCancelled(key);
	dragging = false;
}

void MenuChoiceBar::mouseDragged(WIDGET_KEY, W_CONTEXT *start, W_CONTEXT *current)
{
	if (!dragging)
	{
		dragging = true;
		dragStartScroll = scroll;
		flingVelocity = 0.f;
		slideTo.reset();
		touchSamples.clear();
	}
	scroll = std::clamp(dragStartScroll - static_cast<float>(current->mx - start->mx), 0.f, static_cast<float>(maxScroll()));
	// The finger's last 100 ms, for the flick's speed
	const uint32_t now = wzGetTicks();
	touchSamples.push_back({now, current->mx});
	while (touchSamples.size() > 2 && now - touchSamples.front().time > 100)
	{
		touchSamples.erase(touchSamples.begin());
	}
}

std::vector<WzRect> MenuChoiceBar::itemRects()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	std::vector<WzRect> rects;
	if (items.empty())
	{
		return rects;
	}
	const int gap = itemGap(skin);
	if (look == Look::Tabs)
	{
		int x = -static_cast<int>(std::lround(scroll));
		for (int w : tabWidths(skin))
		{
			rects.emplace_back(x, 0, w, height());
			x += w + gap;
		}
		return rects;
	}
	const int inset = m.segmentInset;
	const int innerW = width() - 2 * inset;
	const int innerH = height() - 2 * inset;
	const int count = static_cast<int>(items.size());
	if (evenWidths)
	{
		const int each = (innerW - gap * (count - 1)) / count;
		for (int i = 0; i < count; ++i)
		{
			const int x0 = inset + i * (each + gap);
			const int x1 = (i == count - 1) ? width() - inset : x0 + each;
			rects.emplace_back(x0, inset, x1 - x0, innerH);
		}
		return rects;
	}
	// As wide as their labels, or shrunk in proportion if they don't fit
	const int padX = m.segmentPadX;
	std::vector<int> widths;
	int total = gap * (count - 1);
	for (size_t i = 0; i < items.size(); ++i)
	{
		widths.push_back(contentWidth(skin, i) + 2 * padX);
		total += widths.back();
	}
	const float shrink = total > innerW ? static_cast<float>(innerW - gap * (count - 1)) / static_cast<float>(std::max(1, total - gap * (count - 1))) : 1.f;
	int x = inset;
	for (int i = 0; i < count; ++i)
	{
		const int w = static_cast<int>(std::floor(static_cast<float>(widths[i]) * shrink));
		rects.emplace_back(x, inset, w, innerH);
		x += w + gap;
	}
	return rects;
}

int MenuChoiceBar::itemAt(int localX, int localY)
{
	const auto rects = itemRects();
	for (size_t i = 0; i < rects.size(); ++i)
	{
		if (rects[i].contains(localX, localY))
		{
			return static_cast<int>(i);
		}
	}
	return -1;
}

void MenuChoiceBar::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	if (flingVelocity != 0.f)
	{
		flingVelocity = 0.f; // (the press only stops the flick)
		return;
	}
	MenuControl::clicked(psContext, key);
	pressedIndex = pressed ? itemAt(psContext->mx - x(), psContext->my - y()) : -1;
}

void MenuChoiceBar::released(W_CONTEXT *psContext, WIDGET_KEY)
{
	if (dragging)
	{
		dragging = false;
		if (touchSamples.size() >= 2 && wzGetTicks() - touchSamples.back().time < 60 && touchSamples.back().time > touchSamples.front().time)
		{
			const float velocity = -static_cast<float>(touchSamples.back().x - touchSamples.front().x) / static_cast<float>(touchSamples.back().time - touchSamples.front().time);
			flingVelocity = std::abs(velocity) > 0.15f ? std::clamp(velocity, -6.f, 6.f) : 0.f;
			lastScrollRun = wzGetTicks();
		}
	}
	if (pressed && pressedIndex >= 0 && itemAt(psContext->mx - x(), psContext->my - y()) == pressedIndex && !itemDisabled(static_cast<size_t>(pressedIndex)))
	{
		showSelected = ShowSelected::Sliding; // (even if it's already selected, as it may be cut)
		setSelectedIndex(static_cast<size_t>(pressedIndex), true);
	}
	pressed = false;
	pressedIndex = -1;
}

void MenuChoiceBar::run(W_CONTEXT *psContext)
{
	runScroll();
	hoverIndex = hover ? itemAt(psContext->mx - x(), psContext->my - y()) : -1;
	// A dimmed choice's reason as the tooltip while it's under the pointer
	const bool overDimmed = hoverIndex >= 0 && itemDisabled(static_cast<size_t>(hoverIndex)) && !disabledWhy[static_cast<size_t>(hoverIndex)]->isEmpty();
	if (overDimmed)
	{
		if (!ownTip.has_value())
		{
			ownTip = getTip();
		}
		setTip(disabledWhy[static_cast<size_t>(hoverIndex)]->toUtf8());
	}
	else if (ownTip.has_value())
	{
		setTip(ownTip.value());
		ownTip.reset();
	}
}

void MenuChoiceBar::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	if (look == Look::Segments)
	{
		skin.drawSegmentTrack(rect);
	}
	if (showSelected == ShowSelected::AtOnce)
	{
		runScroll(); // (drawn before its first run)
	}
	const float most = static_cast<float>(maxScroll());
	if (most > 0.f)
	{
		// Fade the edges that have more
		UiClipFade fade;
		if (skin.fadesListEdges())
		{
			fade.left = std::min(static_cast<float>(rect.height()), scroll);
			fade.right = std::min(static_cast<float>(rect.height()), most - scroll);
		}
		pie_PushUIClip(rect, fade);
	}
	const auto rects = itemRects();
	const int padX = look == Look::Tabs ? skin.metrics().tabPadX / 2 : skin.metrics().segmentPadX / 2;
	for (size_t i = 0; i < rects.size(); ++i)
	{
		const WzRect item(rect.x() + rects[i].x(), rect.y() + rects[i].y(), rects[i].width(), rects[i].height());
		MenuState state;
		state.selected = i == selectedIndex;
		state.hover = static_cast<int>(i) == hoverIndex && !disabled && !itemDisabled(i);
		state.pressed = static_cast<int>(i) == pressedIndex && pressed && !itemDisabled(i);
		state.disabled = disabled || itemDisabled(i);
		if (look == Look::Tabs)
		{
			skin.drawTab(item, state);
		}
		else
		{
			skin.drawSegment(item, state);
		}
		PIELIGHT colour = (state.selected || state.hover) ? skin.colors().text : skin.colors().text2;
		if (state.disabled)
		{
			colour = skin.colors().label;
		}
		const WzRect inner(item.x() + padX, item.y(), item.width() - 2 * padX, item.height());
		if (i >= counts.size() || counts[i].empty())
		{
			items[i].drawCentered(skin, inner, colour);
			continue;
		}
		// The label and its count as one, centered (the label is cut first when they don't fit)
		const int countWidth = counts[i].naturalWidth(skin);
		const int labelWidth = std::min(items[i].naturalWidth(skin), std::max(0, inner.width() - countGap(skin) - countWidth));
		const int x0 = std::max(inner.x(), inner.x() + (inner.width() - labelWidth - countGap(skin) - countWidth) / 2);
		items[i].drawLeft(skin, WzRect(x0, inner.y(), labelWidth, inner.height()), colour);
		const int countX = x0 + labelWidth + countGap(skin);
		counts[i].drawLeft(skin, WzRect(countX, inner.y(), std::max(0, inner.right() - countX), inner.height()), skin.colors().label);
	}
	if (most > 0.f)
	{
		pie_PopUIClip();
	}
	drawFocus(rect);
}

int32_t MenuChoiceBar::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int padX = look == Look::Tabs ? m.tabPadX : m.segmentPadX;
	const int gap = itemGap(skin);
	int width = look == Look::Segments ? 2 * m.segmentInset : 0;
	int widest = 0;
	for (size_t i = 0; i < items.size(); ++i)
	{
		const int itemWidth = contentWidth(skin, i) + 2 * padX;
		widest = std::max(widest, itemWidth);
		width += itemWidth;
	}
	if (evenWidths)
	{
		width = widest * static_cast<int>(items.size()) + (look == Look::Segments ? 2 * m.segmentInset : 0);
	}
	return width + gap * std::max(0, static_cast<int>(items.size()) - 1);
}

int32_t MenuChoiceBar::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (look == Look::Tabs)
	{
		return m.tabHeight;
	}
	return std::max(m.chipHeight, iV_GetTextLineSize(skin.font(MenuFont::SmallBold)) + 2 * (m.segmentPadY + m.segmentInset));
}

// MARK: - MenuSectionLabel

std::shared_ptr<MenuSectionLabel> MenuSectionLabel::make(const WzString &labelText)
{
	auto label = std::make_shared<MenuSectionLabel>();
	label->label.setText(labelText);
	label->setGeometry(0, 0, label->idealWidth(), label->idealHeight());
	return label;
}

void MenuSectionLabel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = screenRect(*this, xOffset, yOffset);
	// On the bottom of its rectangle (the space above it separates the sections)
	const int lineH = label.lineSize(skin) + 4;
	label.drawLeft(skin, WzRect(rect.x() + skin.metrics().rowPadX, rect.bottom() - lineH, rect.width() - skin.metrics().rowPadX, lineH), muted ? skin.colors().label : skin.colors().accentText);
}

int32_t MenuSectionLabel::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	return label.naturalWidth(skin) + skin.metrics().rowPadX;
}

int32_t MenuSectionLabel::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	return label.lineSize(skin) + 4 + skin.metrics().sectionGap;
}

// MARK: - MenuParagraph

std::shared_ptr<MenuParagraph> MenuParagraph::make(const WzString &text, MenuFont role, bool secondary)
{
	auto paragraph = std::make_shared<MenuParagraph>();
	paragraph->text = text;
	paragraph->role = role;
	paragraph->secondary = secondary;
	return paragraph;
}

void MenuParagraph::setText(const WzString &newText)
{
	if (newText == text)
	{
		return;
	}
	text = newText;
	laidOutWidth = -1;
}

void MenuParagraph::setRunningText(bool value)
{
	if (value != runningText)
	{
		runningText = value;
		laidOutWidth = -1;
	}
}

void MenuParagraph::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	lines.clear();
	lineHeights.clear();
	const iV_fonts font = skin.font(role);
	lineHeight = iV_GetTextLineSize(font) + (runningText ? menuLineSpacing(font) : 0);
	if (width() <= 0)
	{
		return;
	}
	// (paragraphs are 0.6 of a line apart)
	const int paragraphGap = static_cast<int>(std::lround(static_cast<float>(lineHeight) * 0.6f));
	for (const auto &line : wzLayoutTextLines(text, font, static_cast<unsigned int>(width())))
	{
		WzString joined;
		for (const auto &fragment : line)
		{
			joined.append(fragment.text);
		}
		lineHeights.push_back((runningText && joined.trimmed().isEmpty()) ? paragraphGap : lineHeight);
		lines.push_back(std::make_unique<WzText>(joined, font));
	}
}

void MenuParagraph::geometryChanged()
{
	layOut();
}

void MenuParagraph::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const PIELIGHT colour = colourOverride.value_or(secondary ? skin.colors().text2 : skin.colors().text);
	int y = yOffset + this->y();
	for (size_t i = 0; i < lines.size(); ++i)
	{
		// (a spaced line puts its extra space under it)
		lines[i]->render(static_cast<float>(xOffset + x()), static_cast<float>(y - lines[i]->aboveBase()), colour);
		y += lineHeights[i];
	}
}

int32_t MenuParagraph::idealWidth()
{
	return static_cast<int32_t>(iV_GetTextWidth(text, currentMenuSkin().font(role)));
}

int32_t MenuParagraph::idealHeight()
{
	layOut();
	if (lines.empty())
	{
		return lineHeight;
	}
	int height = 0;
	for (size_t i = 0; i < lineHeights.size(); ++i)
	{
		// (the last line's extra space isn't needed under it)
		height += (i + 1 < lineHeights.size()) ? lineHeights[i] : iV_GetTextLineSize(currentMenuSkin().font(role));
	}
	return height;
}

// MARK: - MenuFlowRow

std::shared_ptr<MenuFlowRow> MenuFlowRow::make()
{
	return std::make_shared<MenuFlowRow>();
}

void MenuFlowRow::addWidget(const std::shared_ptr<WIDGET> &widget)
{
	widgets.push_back(widget);
	attach(widget);
	layOut(width(), true);
}

int MenuFlowRow::layOut(int forWidth, bool apply)
{
	const int spacing = gap >= 0 ? gap : currentMenuSkin().metrics().gap;
	int x = padX;
	int y = padY;
	int lineH = 0;
	for (const auto &widget : widgets)
	{
		if (!widget->visible())
		{
			continue;
		}
		const int w = std::min(widget->idealWidth(), std::max(1, forWidth - 2 * padX));
		const int h = widget->idealHeight();
		if (x > padX && x + w > forWidth - padX)
		{
			x = padX;
			y += lineH + spacing;
			lineH = 0;
		}
		if (apply)
		{
			widget->setGeometry(x, y, w, h);
		}
		x += w + spacing;
		lineH = std::max(lineH, h);
	}
	return y + lineH + padY;
}

void MenuFlowRow::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut(width(), true);
	}
}

void MenuFlowRow::geometryChanged()
{
	layOut(width(), true);
}

int32_t MenuFlowRow::idealWidth()
{
	const int spacing = gap >= 0 ? gap : currentMenuSkin().metrics().gap;
	int total = 2 * padX;
	for (const auto &widget : widgets)
	{
		total += widget->idealWidth() + spacing;
	}
	return std::max(0, total - spacing);
}

int32_t MenuFlowRow::idealHeight()
{
	return layOut(width() > 0 ? width() : idealWidth(), false);
}

// MARK: -

void menuEnsureVisible(WIDGET &widget)
{
	for (auto parent = widget.parent(); parent != nullptr; parent = parent->parent())
	{
		auto list = std::dynamic_pointer_cast<ScrollableListWidget>(parent);
		if (!list)
		{
			continue;
		}
		const MenuMetrics &m = currentMenuSkin().metrics();
		const WzRect listRect = list->screenGeometry();
		const WzRect rect = widget.screenGeometry();
		// Clear of the edge fades
		const int top = listRect.top() + m.fadeTop / 2;
		const int bottom = listRect.bottom() - m.fadeBottom / 2;
		const int position = static_cast<int>(list->getScrollPosition());
		if (rect.top() < top)
		{
			list->setScrollPosition(static_cast<uint32_t>(std::max(0, position - (top - rect.top()))));
		}
		else if (rect.bottom() > bottom)
		{
			list->setScrollPosition(static_cast<uint32_t>(position + std::min(rect.bottom() - bottom, rect.top() - top)));
		}
		return;
	}
}

bool menuOverlayOpen(const std::shared_ptr<W_SCREEN> &below)
{
	bool open = false;
	// (from the top down)
	widgForEachOverlayScreen([&open, &below](const std::shared_ptr<W_SCREEN> &overlay, uint16_t) {
		if (below && overlay == below)
		{
			return false;
		}
		if (!overlay || !overlay->psForm)
		{
			return true;
		}
		// Overlays whose root form is visible take the input (About, menu dialogs).
		// The notification and gamepad cursor overlays hide their root, so they only count
		// when they show a full-screen click catcher, as popovers and modal notices do.
		if (overlay->psForm->visible())
		{
			open = true;
			return false;
		}
		for (const auto &child : overlay->psForm->children())
		{
			if (child && child->visible() && std::dynamic_pointer_cast<W_FULLSCREENOVERLAY_CLICKFORM>(child))
			{
				open = true;
				return false;
			}
		}
		return true;
	});
	return open;
}
