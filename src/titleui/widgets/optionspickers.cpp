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

#include "optionspickers.h"

#include "lib/ivis_opengl/pieblitfunc.h"

#include <algorithm>
#include <cmath>

namespace
{

void playPickerClick()
{
	if (auto callback = WidgGetAudioCallback())
	{
		callback(WidgGetClickedAudioID());
	}
}

int scaled(int regularPixels)
{
	return static_cast<int>(std::lround(static_cast<float>(regularPixels) * currentMenuSkin().metrics().scale));
}

/// A swatch's diameter, and the room around it for the selection ring
int swatchSize() { return scaled(18); }
int swatchRingPad() { return std::max(2, scaled(3)); }

}

OptionsPickerWidget::OptionsPickerWidget(Style style_)
	: style(style_)
{ }

void OptionsPickerWidget::initialize()
{
	auto weakSelf = std::weak_ptr<OptionsPickerWidget>(std::static_pointer_cast<OptionsPickerWidget>(shared_from_this()));
	switch (style)
	{
	case Style::Segments:
		bar = MenuChoiceBar::makeSegments({});
		bar->setEvenWidths(false);
		bar->setOnChange([weakSelf](MenuChoiceBar&, size_t index) {
			if (auto self = weakSelf.lock())
			{
				self->select(index);
			}
		});
		attach(bar);
		break;
	case Style::Stepper:
		stepper = MenuStepper::make(0, 0, 0);
		stepper->setIcons(MenuIcon::ChevronLeft, MenuIcon::ChevronRight);
		stepper->setOnChange([weakSelf](MenuStepper&, int value) {
			if (auto self = weakSelf.lock())
			{
				self->select(static_cast<size_t>(std::max(0, value)));
			}
		});
		attach(stepper);
		break;
	case Style::Toggle:
		toggle = MenuToggle::make(false);
		toggle->setOnChange([weakSelf](MenuToggle&, bool on) {
			if (auto self = weakSelf.lock())
			{
				self->select(on ? self->onIdx : self->offIdx);
			}
		});
		attach(toggle);
		break;
	case Style::Swatches:
		break;
	case Style::Strip:
		tileWidth = 26;
		tileHeight = 26;
		break;
	case Style::Tiles:
		tileWidth = 96;
		tileHeight = 60;
		break;
	}
}

void OptionsPickerWidget::setTileSize(int width_, int height_)
{
	tileWidth = width_;
	tileHeight = height_;
}

void OptionsPickerWidget::setChoices(std::vector<Choice> newChoices, size_t newCurrentIdx)
{
	choices = std::move(newChoices);
	currentIdx = std::min(newCurrentIdx, choices.empty() ? 0 : choices.size() - 1);
	if (bar)
	{
		std::vector<WzString> labels;
		for (const auto& choice : choices)
		{
			labels.push_back(choice.displayName);
		}
		bar->setLabels(labels);
	}
	if (stepper)
	{
		stepper->setRange(0, std::max(0, static_cast<int>(choices.size()) - 1));
		auto weakSelf = std::weak_ptr<OptionsPickerWidget>(std::static_pointer_cast<OptionsPickerWidget>(shared_from_this()));
		stepper->setFormat([weakSelf](int value) -> WzString {
			auto self = weakSelf.lock();
			if (!self || value < 0 || static_cast<size_t>(value) >= self->choices.size())
			{
				return WzString();
			}
			return self->choices[static_cast<size_t>(value)].displayName;
		});
	}
	tileLabels.clear();
	for (const auto& choice : choices)
	{
		tileLabels.emplace_back(MenuFont::SmallBold);
		tileLabels.back().setText(choice.displayName);
	}
	syncControls();
}

void OptionsPickerWidget::syncControls()
{
	if (bar)
	{
		bar->setSelectedIndex(currentIdx, false);
		bar->setDisabled(!available);
	}
	if (stepper)
	{
		stepper->setValue(static_cast<int>(currentIdx), false);
		stepper->setDisabled(!available);
	}
	if (toggle)
	{
		toggle->setOn(currentIdx == onIdx, false);
		toggle->setDisabled(!available);
	}
	valueText.setText(currentIdx < choices.size() ? choices[currentIdx].displayName : WzString());
}

bool OptionsPickerWidget::select(size_t index)
{
	if (index >= choices.size() || index == currentIdx || !available || choices[index].disabled)
	{
		syncControls();
		return false;
	}
	// (a handler may replace this widget)
	auto self = shared_from_this();
	if (!trySelect(index))
	{
		choices[index].disabled = true;
		syncControls();
		return false;
	}
	currentIdx = index;
	syncControls();
	for (const auto& handler : onChangeHandlers)
	{
		handler(*this);
	}
	return true;
}

optional<size_t> OptionsPickerWidget::neighbor(size_t from, int direction, bool wrap) const
{
	const int count = static_cast<int>(choices.size());
	int idx = static_cast<int>(from);
	for (int step = 0; step < count; ++step)
	{
		idx += direction;
		if (idx < 0 || idx >= count)
		{
			if (!wrap)
			{
				return nullopt;
			}
			idx = (idx + count) % count;
		}
		if (!choices[static_cast<size_t>(idx)].disabled)
		{
			return static_cast<size_t>(idx);
		}
	}
	return nullopt;
}

bool OptionsPickerWidget::handleMenuKey(MenuKey key)
{
	if (!available || choices.empty())
	{
		return false;
	}
	if (style == Style::Toggle)
	{
		if (key == MenuKey::Activate || (key == MenuKey::Left && currentIdx == onIdx) || (key == MenuKey::Right && currentIdx != onIdx))
		{
			toggle->activate();
		}
		return key == MenuKey::Activate || key == MenuKey::Left || key == MenuKey::Right;
	}
	optional<size_t> target;
	switch (key)
	{
	case MenuKey::Left: target = neighbor(currentIdx, -1, false); break;
	case MenuKey::Right: target = neighbor(currentIdx, 1, false); break;
	case MenuKey::Activate: target = neighbor(currentIdx, 1, true); break;
	default: return false;
	}
	if (target.has_value() && select(target.value()))
	{
		playPickerClick();
	}
	return true;
}

void OptionsPickerWidget::informAvailable(bool isAvailable)
{
	available = isAvailable;
	syncControls();
}

void OptionsPickerWidget::addOnChangeHandler(std::function<void(WIDGET&)> handler)
{
	onChangeHandlers.push_back(handler);
}

optional<OptionChoiceHelpDescription> OptionsPickerWidget::getHelpDescriptionForCurrentValue()
{
	if (currentIdx >= choices.size())
	{
		return nullopt;
	}
	return OptionChoiceHelpDescription{choices[currentIdx].displayName, choices[currentIdx].helpDescription};
}

optional<std::vector<OptionChoiceHelpDescription>> OptionsPickerWidget::getHelpDescriptions()
{
	std::vector<OptionChoiceHelpDescription> result;
	for (const auto& choice : choices)
	{
		if (!choice.helpDescription.isEmpty())
		{
			result.push_back({choice.displayName, choice.helpDescription});
		}
	}
	return result;
}

WzString OptionsPickerWidget::searchableText()
{
	return (currentIdx < choices.size()) ? choices[currentIdx].displayName : WzString();
}

int OptionsPickerWidget::stripWidth()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	return 2 * m.segmentInset + static_cast<int>(choices.size()) * scaled(tileWidth);
}

std::vector<WzRect> OptionsPickerWidget::choiceRects()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	std::vector<WzRect> rects;
	const int count = static_cast<int>(choices.size());
	switch (style)
	{
	case Style::Swatches:
	{
		const int size = swatchSize();
		const int pad = swatchRingPad();
		const int gap = std::max(2, m.gap / 2 - 1);
		const int y0 = (height() - size) / 2;
		for (int i = 0; i < count; ++i)
		{
			rects.emplace_back(pad + i * (size + gap + 2 * pad), y0, size, size);
		}
		break;
	}
	case Style::Strip:
	{
		const int cellW = scaled(tileWidth);
		const int cellH = std::min(scaled(tileHeight), height() - 2 * m.segmentInset);
		const int y0 = (height() - cellH) / 2;
		for (int i = 0; i < count; ++i)
		{
			rects.emplace_back(m.segmentInset + i * cellW, y0, cellW, cellH);
		}
		break;
	}
	case Style::Tiles:
	{
		const int w = scaled(tileWidth);
		const int h = std::min(scaled(tileHeight), height());
		const int gap = m.gap / 2;
		const int y0 = (height() - h) / 2;
		for (int i = 0; i < count; ++i)
		{
			rects.emplace_back(i * (w + gap), y0, w, h);
		}
		break;
	}
	default:
		break;
	}
	return rects;
}

int OptionsPickerWidget::choiceAt(int localX, int localY)
{
	const auto rects = choiceRects();
	const int slack = style == Style::Swatches ? swatchRingPad() : 0;
	for (size_t i = 0; i < rects.size(); ++i)
	{
		const WzRect& r = rects[i];
		if (localX >= r.left() - slack && localX < r.right() + slack && localY >= r.top() - slack && localY < r.bottom() + slack)
		{
			return static_cast<int>(i);
		}
	}
	return -1;
}

int32_t OptionsPickerWidget::idealWidth()
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	const int count = static_cast<int>(choices.size());
	switch (style)
	{
	case Style::Segments: return bar->idealWidth();
	case Style::Stepper:
	{
		// As wide as the longest name needs
		int widest = 0;
		for (auto& label : tileLabels)
		{
			MenuText text(MenuFont::BodyBold);
			text.setText(label.getText());
			widest = std::max(widest, text.naturalWidth(skin));
		}
		return std::max(stepper->idealWidth(), widest + 2 * m.stepperHeight + 2 * m.fieldPadX);
	}
	case Style::Toggle: return toggle->idealWidth();
	case Style::Swatches:
	{
		const int size = swatchSize();
		const int pad = swatchRingPad();
		const int gap = std::max(2, m.gap / 2 - 1);
		return count * (size + 2 * pad) + std::max(0, count - 1) * gap;
	}
	case Style::Strip:
	{
		int widest = 0;
		for (const auto& choice : choices)
		{
			MenuText text(MenuFont::BodyBold);
			text.setText(choice.displayName);
			widest = std::max(widest, text.naturalWidth(skin));
		}
		return stripWidth() + m.gap + widest;
	}
	case Style::Tiles: return count * scaled(tileWidth) + std::max(0, count - 1) * (m.gap / 2);
	}
	return 0;
}

int32_t OptionsPickerWidget::idealHeight()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	switch (style)
	{
	case Style::Segments: return bar->idealHeight();
	case Style::Stepper: return stepper->idealHeight();
	case Style::Toggle: return toggle->idealHeight();
	case Style::Swatches: return swatchSize() + 2 * swatchRingPad();
	case Style::Strip: return std::max(m.stepperHeight, scaled(tileHeight) + 2 * m.segmentInset);
	case Style::Tiles: return scaled(tileHeight);
	}
	return 0;
}

void OptionsPickerWidget::geometryChanged()
{
	std::shared_ptr<MenuControl> control;
	if (bar) { control = bar; }
	if (stepper) { control = stepper; }
	if (toggle) { control = toggle; }
	if (!control)
	{
		return;
	}
	const int h = std::min(height(), control->idealHeight());
	const int w = toggle ? std::min(width(), control->idealWidth()) : width();
	control->setGeometry(width() - w, (height() - h) / 2, w, h);
}

void OptionsPickerWidget::run(W_CONTEXT *psContext)
{
	if (drawnStyle())
	{
		hoverIdx = hover ? choiceAt(psContext->mx - x(), psContext->my - y()) : -1;
	}
}

void OptionsPickerWidget::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	if (!drawnStyle() || !available || key != WKEY_PRIMARY)
	{
		return;
	}
	pressed = true;
	pressedIdx = choiceAt(psContext->mx - x(), psContext->my - y());
}

void OptionsPickerWidget::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
	if (!drawnStyle() || !pressed || key != WKEY_PRIMARY)
	{
		return;
	}
	const int idx = choiceAt(psContext->mx - x(), psContext->my - y());
	if (idx >= 0 && idx == pressedIdx && select(static_cast<size_t>(idx)))
	{
		playPickerClick();
	}
	pressed = false;
	pressedIdx = -1;
}

void OptionsPickerWidget::highlight(W_CONTEXT *)
{
	hover = true;
}

void OptionsPickerWidget::highlightLost()
{
	hover = false;
	pressed = false;
	hoverIdx = -1;
	pressedIdx = -1;
}

std::string OptionsPickerWidget::getTip()
{
	// Swatches and small images don't show their names
	if ((style == Style::Swatches || style == Style::Strip) && hoverIdx >= 0 && static_cast<size_t>(hoverIdx) < choices.size())
	{
		return choices[static_cast<size_t>(hoverIdx)].displayName.toUtf8();
	}
	if (style == Style::Tiles && hoverIdx >= 0 && static_cast<size_t>(hoverIdx) < tileLabels.size() && tileLabels[static_cast<size_t>(hoverIdx)].truncated())
	{
		return choices[static_cast<size_t>(hoverIdx)].displayName.toUtf8();
	}
	return std::string();
}

void OptionsPickerWidget::display(int xOffset, int yOffset)
{
	if (!drawnStyle())
	{
		return;
	}
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	const MenuColors& colors = skin.colors();
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	const auto rects = choiceRects();

	if (style == Style::Strip && !rects.empty())
	{
		const WzRect& first = rects.front();
		skin.drawSegmentTrack(WzRect(x0, y0 + first.y() - m.segmentInset, stripWidth(), first.height() + 2 * m.segmentInset));
	}

	for (size_t i = 0; i < rects.size(); ++i)
	{
		const WzRect r(x0 + rects[i].x(), y0 + rects[i].y(), rects[i].width(), rects[i].height());
		MenuState state;
		state.selected = i == currentIdx;
		state.hover = static_cast<int>(i) == hoverIdx && available && !choices[i].disabled;
		state.pressed = state.hover && pressed && static_cast<int>(i) == pressedIdx;
		state.disabled = !available || choices[i].disabled;
		switch (style)
		{
		case Style::Swatches:
		{
			PIELIGHT fill = swatchColor ? swatchColor(i) : colors.text2;
			if (state.disabled && !state.selected)
			{
				fill = menuWithAlpha(fill, 90);
			}
			if (state.selected || state.hover)
			{
				const float pad = static_cast<float>(swatchRingPad());
				const float outer = static_cast<float>(r.width()) + 2.f * pad;
				UiBoxStyle ring = skin.shape(MenuShapeKind::Pill, outer, outer);
				ring.fill = pal_RGBA(0, 0, 0, 0);
				ring.fillBottom.reset();
				ring.border = state.selected ? colors.text : colors.label;
				ring.borderWidth = std::max(1.5f, 1.5f * m.scale);
				pie_DrawRoundedBox(static_cast<float>(r.left()) - pad, static_cast<float>(r.top()) - pad, static_cast<float>(r.right()) + pad, static_cast<float>(r.bottom()) + pad, ring);
			}
			UiBoxStyle dot = skin.shape(MenuShapeKind::Pill, static_cast<float>(r.width()), static_cast<float>(r.height()));
			dot.fill = fill;
			dot.fillBottom.reset();
			dot.border = pal_RGBA(0, 0, 0, 90);
			dot.borderWidth = 1.f;
			pie_DrawRoundedBox(static_cast<float>(r.left()), static_cast<float>(r.top()), static_cast<float>(r.right()), static_cast<float>(r.bottom()), dot);
			break;
		}
		case Style::Strip:
		{
			skin.drawSegment(r, state);
			if (drawChoice)
			{
				const int inset = std::max(2, r.height() / 6);
				drawChoice(WzRect(r.x() + inset, r.y() + inset, r.width() - 2 * inset, r.height() - 2 * inset), i, state);
			}
			break;
		}
		case Style::Tiles:
		{
			skin.drawCard(r, state);
			const int labelH = iV_GetTextLineSize(skin.font(MenuFont::SmallBold)) + m.segmentPadY;
			const int inset = std::max(3, scaled(4));
			if (drawChoice)
			{
				drawChoice(WzRect(r.x() + inset, r.y() + inset, r.width() - 2 * inset, r.height() - 2 * inset - labelH), i, state);
			}
			PIELIGHT textColor = state.selected ? colors.text : (state.hover ? colors.text : colors.text2);
			if (state.disabled)
			{
				textColor = colors.label;
			}
			tileLabels[i].drawCentered(skin, WzRect(r.x() + inset, r.bottom() - inset - labelH, r.width() - 2 * inset, labelH), textColor);
			break;
		}
		default:
			break;
		}
	}

	if (style == Style::Strip)
	{
		const int textX = x0 + stripWidth() + m.gap;
		valueText.drawLeft(skin, WzRect(textX, y0, x0 + width() - textX, height()), available ? colors.text2 : colors.label);
	}
}

// MARK: - Skin sketches

void optionsDrawSkinSketch(const WzRect& rect, OptionsSkinSketch sketch, PIELIGHT accent)
{
	const bool classic = sketch == OptionsSkinSketch::HudClassic || sketch == OptionsSkinSketch::MenuClassic;
	const PIELIGHT background = classic ? pal_RGBA(8, 12, 72, 255) : pal_RGBA(16, 21, 30, 255);
	const PIELIGHT panel = classic ? pal_RGBA(28, 36, 150, 255) : pal_RGBA(30, 38, 52, 255);
	const PIELIGHT item = classic ? pal_RGBA(52, 64, 196, 255) : pal_RGBA(44, 54, 72, 255);
	const PIELIGHT lit = classic ? pal_RGBA(232, 196, 64, 255) : accent;
	const bool classicMenu = sketch == OptionsSkinSketch::MenuClassic;
	const float x0 = static_cast<float>(rect.left());
	const float y0 = static_cast<float>(rect.top());
	const float w = static_cast<float>(rect.width());
	const float h = static_cast<float>(rect.height());
	auto box = [classic](float bx0, float by0, float bx1, float by1, PIELIGHT fill, PIELIGHT border, float radius) {
		UiBoxStyle style;
		style.corners = glm::vec4(classic ? 0.f : radius);
		style.fill = fill;
		style.border = border;
		style.borderWidth = border.byte.a > 0 ? 1.f : 0.f;
		pie_DrawRoundedBox(bx0, by0, bx1, by1, style);
	};
	box(x0, y0, x0 + w, y0 + h, background, pal_RGBA(0, 0, 0, 0), 3.f);
	const float pad = std::max(3.f, std::round(w * 0.06f));
	if (sketch == OptionsSkinSketch::HudClassic || sketch == OptionsSkinSketch::HudModern)
	{
		// A title strip over a panel of 2 x 3 buttons, one of them chosen
		const float barH = std::max(2.f, std::round(h * 0.07f));
		box(x0 + pad, y0 + pad, x0 + w - pad, y0 + pad + barH, classic ? item : lit, pal_RGBA(0, 0, 0, 0), barH / 2.f);
		const float gx0 = x0 + pad;
		const float gy0 = y0 + pad + barH + pad * 0.7f;
		const float gw = w - 2.f * pad;
		const float gh = y0 + h - pad - gy0;
		box(gx0, gy0, gx0 + gw, gy0 + gh, panel, pal_RGBA(0, 0, 0, 0), 2.f);
		const float gap = std::max(2.f, std::round(gw * 0.04f));
		const float cw = (gw - 4.f * gap) / 3.f;
		const float ch = (gh - 3.f * gap) / 2.f;
		for (int r = 0; r < 2; ++r)
		{
			for (int c = 0; c < 3; ++c)
			{
				const float cx = gx0 + gap + static_cast<float>(c) * (cw + gap);
				const float cy = gy0 + gap + static_cast<float>(r) * (ch + gap);
				const bool chosen = r == 0 && c == 0;
				box(cx, cy, cx + cw, cy + ch, item, chosen ? lit : pal_RGBA(0, 0, 0, 0), 2.f);
			}
		}
		return;
	}
	// A panel with a title line and three rows, the second one lit
	const float px0 = x0 + pad;
	const float py0 = y0 + pad;
	const float pw = w - 2.f * pad;
	const float ph = h - 2.f * pad;
	box(px0, py0, px0 + pw, py0 + ph, panel, classic ? pal_RGBA(90, 110, 230, 255) : pal_RGBA(70, 82, 104, 255), 3.f);
	const float inner = std::max(2.f, std::round(pw * 0.07f));
	const float titleH = std::max(2.f, std::round(ph * 0.1f));
	box(px0 + inner, py0 + inner, px0 + pw * 0.45f, py0 + inner + titleH, (classic && !classicMenu) ? lit : pal_RGBA(220, 226, 236, 255), pal_RGBA(0, 0, 0, 0), titleH / 2.f);
	const float rowsTop = py0 + inner + titleH + inner;
	const float rowH = (py0 + ph - inner - rowsTop) / 3.f;
	for (int i = 0; i < 3; ++i)
	{
		const float ry = rowsTop + static_cast<float>(i) * rowH;
		const bool chosen = i == 1;
		if (chosen && classicMenu)
		{
			// (the Classic menus' highlight band, the text on it white)
			box(px0 + inner / 2.f, ry + 1.f, px0 + pw - inner / 2.f, ry + rowH - 1.f, pal_RGBA(0x27, 0x31, 0xb9, 255), pal_RGBA(0, 0, 0, 0), 0.f);
		}
		else if (chosen)
		{
			box(px0 + inner / 2.f, ry + 1.f, px0 + pw - inner / 2.f, ry + rowH - 1.f, classic ? pal_RGBA(0, 0, 0, 0) : menuWithAlpha(accent, 60), classic ? pal_RGBA(0, 0, 0, 0) : accent, 2.f);
		}
		PIELIGHT text = chosen && classic ? lit : (classic ? pal_RGBA(200, 210, 255, 255) : pal_RGBA(170, 180, 196, 255));
		if (classicMenu)
		{
			text = chosen ? pal_RGBA(255, 255, 255, 255) : pal_RGBA(0xa0, 0xa0, 0xff, 255);
		}
		const float lineH = std::max(2.f, std::round(rowH * 0.28f));
		box(px0 + inner, ry + (rowH - lineH) / 2.f, px0 + pw * (0.55f + 0.1f * static_cast<float>(i % 2)), ry + (rowH + lineH) / 2.f, text, pal_RGBA(0, 0, 0, 0), lineH / 2.f);
	}
}
