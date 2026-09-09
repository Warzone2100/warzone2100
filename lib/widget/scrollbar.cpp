/*
	This file is part of Warzone 2100.
	Copyright (C) 2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/**
 * @file
 * Functions for scroll bar.
 */

#include <algorithm>
#include <memory>
#include "scrollbar.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/gamelib/gtime.h"
#include "src/intimage.h"

static void displayScrollBar(WIDGET *widget, UDWORD xOffset, UDWORD yOffset)
{
	auto slider = (W_SLIDER *)widget;

	int x0 = slider->x() + xOffset;
	int y0 = slider->y() + yOffset;

	RenderWindowFrame(FRAME_NORMAL, x0, y0, slider->width(), slider->height());
	// pie_UniTransBoxFill(x0, y0, x0 + slider->width(), y0 + slider->height(), WZCOL_DBLUE);

	auto sliderY = slider->numStops > 0 ? static_cast<int>(static_cast<int64_t>(slider->height() - slider->barSize) * slider->pos / slider->numStops) : 0;
	int sliderDrawY0 = y0 + sliderY+2;
	int sliderDrawY1 = y0 + sliderY + std::max<int>(slider->barSize,5)-2;
	if (sliderDrawY1 - sliderDrawY0 <= 2)
	{
		--sliderDrawY0;
		++sliderDrawY1;
	}
	pie_UniTransBoxFill(x0+2, sliderDrawY0, x0 + slider->width()-2, sliderDrawY1, slider->isEnabled() ? WZCOL_LBLUE : WZCOL_FORM_DISABLE);
}

/// The overlay thumb: a pill at the bar's right edge, as wide as the pointer's nearness makes it
static void displayOverlayScrollBar(WIDGET *widget, UDWORD xOffset, UDWORD yOffset)
{
	auto slider = static_cast<W_SLIDER *>(widget);
	auto bar = std::dynamic_pointer_cast<ScrollBarWidget>(slider->parent());
	if (!bar)
	{
		return;
	}
	const float opacity = bar->overlayOpacity();
	if (opacity <= 0.f || slider->numStops == 0)
	{
		return;
	}
	const ScrollBarOverlayLook &look = bar->overlayLook();
	const float expansion = bar->overlayExpansion();
	const float width = look.restWidth + (look.wideWidth - look.restWidth) * expansion;
	const float x1 = static_cast<float>(slider->x() + static_cast<int>(xOffset) + slider->width()) - look.edgeInset;
	const float x0 = x1 - width;
	const float trackTop = static_cast<float>(slider->y() + static_cast<int>(yOffset)) + look.endInset;
	const float trackHeight = std::max(static_cast<float>(slider->height()) - 2.f * look.endInset, 1.f);
	const float scale = trackHeight / std::max(static_cast<float>(slider->height()), 1.f);
	const float y0 = trackTop + static_cast<float>(bar->sliderTop()) * scale;
	const float y1 = y0 + std::max(static_cast<float>(bar->sliderHeight()) * scale, 2.f * look.wideWidth);
	PIELIGHT colour = look.thumb;
	colour.byte.r = static_cast<uint8_t>(look.thumb.byte.r + (look.thumbActive.byte.r - look.thumb.byte.r) * expansion);
	colour.byte.g = static_cast<uint8_t>(look.thumb.byte.g + (look.thumbActive.byte.g - look.thumb.byte.g) * expansion);
	colour.byte.b = static_cast<uint8_t>(look.thumb.byte.b + (look.thumbActive.byte.b - look.thumb.byte.b) * expansion);
	const float alpha = look.thumb.byte.a + (look.thumbActive.byte.a - look.thumb.byte.a) * expansion;
	colour.byte.a = static_cast<uint8_t>(std::clamp(alpha * opacity, 0.f, 255.f));
	pie_DrawRoundedBox(x0, y0, x1, std::min(y1, trackTop + trackHeight), colour, width / 2.f);
}

void ScrollBarWidget::initialize()
{
	W_SLDINIT sliderInit;
	attach(slider = std::make_shared<W_SLIDER>(&sliderInit));
	slider->numStops = 0;
	slider->barSize = 0;
	slider->orientation = WSLD_TOP;
	slider->displayFunction = displayScrollBar;
	slider->setIsGamepadCursorMagnetTarget(false);
}

void ScrollBarWidget::geometryChanged()
{
	slider->setGeometry(0, 0, width(), height());
}

void ScrollBarWidget::setSliderDisplay(WIDGET_DISPLAY display)
{
	slider->displayFunction = display;
}

void ScrollBarWidget::setStyle(ScrollBarStyle newStyle)
{
	if (newStyle == barStyle)
	{
		return;
	}
	barStyle = newStyle;
	slider->displayFunction = (barStyle == ScrollBarStyle::Overlay) ? displayOverlayScrollBar : displayScrollBar;
	opacity = 0.f;
	expansion = 0.f;
}

void ScrollBarWidget::setOverlayLook(const ScrollBarOverlayLook &look)
{
	overlay = look;
}

void ScrollBarWidget::noteActivity()
{
	lastActivity = realTime;
	if (lastActivity == 0)
	{
		lastActivity = 1;
	}
}

void ScrollBarWidget::setPointerOverList(bool over)
{
	if (over != pointerOverList)
	{
		pointerOverList = over;
		noteActivity();
	}
}

float ScrollBarWidget::overlayOpacity() const
{
	return opacity;
}

float ScrollBarWidget::overlayExpansion() const
{
	return expansion;
}

int ScrollBarWidget::sliderTop() const
{
	return slider->numStops > 0 ? static_cast<int>(static_cast<int64_t>(slider->height() - slider->barSize) * slider->pos / slider->numStops) : 0;
}

int ScrollBarWidget::sliderHeight() const
{
	return slider->barSize;
}

void ScrollBarWidget::run(W_CONTEXT *)
{
	if (barStyle != ScrollBarStyle::Overlay)
	{
		return;
	}
	if (slider->pos != lastPosition)
	{
		lastPosition = slider->pos;
		noteActivity();
	}
	const bool active = slider->isHighlighted() || slider->isDragging();
	if (active)
	{
		noteActivity();
	}
	const bool shown = pointerOverList || active || (lastActivity != 0 && realTime - lastActivity < overlay.lingerMs);
	const uint32_t elapsed = (lastAnimationTime == 0) ? 0 : realTime - lastAnimationTime;
	lastAnimationTime = realTime;
	const float step = overlay.fadeMs > 0 ? static_cast<float>(elapsed) / static_cast<float>(overlay.fadeMs) : 1.f;
	auto approach = [step](float value, float target) {
		return (value < target) ? std::min(value + step, target) : std::max(value - step, target);
	};
	opacity = approach(opacity, shown ? 1.f : std::clamp(overlay.restOpacity, 0.f, 1.f));
	expansion = approach(expansion, active ? 1.f : 0.f);
}

bool ScrollBarWidget::isDragging() const
{
	return slider->isDragging();
}

uint32_t ScrollBarWidget::position() const
{
	return slider->pos;
}

uint32_t ScrollBarWidget::maxPosition() const
{
	return slider->numStops;
}

void ScrollBarWidget::setPosition(uint32_t newPosition)
{
	slider->pos = std::min(newPosition, slider->numStops);
}

void ScrollBarWidget::incrementPosition(int32_t amount)
{
	if (isEnabled()) {
		// signed 64-bit intermediate: a negative amount must not wrap the unsigned pos
		int64_t pos = static_cast<int64_t>(slider->pos) + amount;
		slider->pos = static_cast<uint32_t>(std::max<int64_t>(0, std::min<int64_t>(pos, slider->numStops)));
	}
}

void ScrollBarWidget::setScrollableSize(uint32_t value)
{
	auto moveToBottom = stickToBottom && slider->pos == slider->numStops;
	scrollableSize = value;
	updateSlider();
	if (moveToBottom) {
		slider->pos = slider->numStops;
	}
}

void ScrollBarWidget::setViewSize(uint32_t value)
{
	auto moveToBottom = stickToBottom && slider->pos == slider->numStops;
	viewSize = value;
	updateSlider();
	if (moveToBottom) {
		slider->pos = slider->numStops;
	}
}

void ScrollBarWidget::setMinimumSliderSize(uint32_t value)
{
	minimumSliderSize = value;
	updateSlider();
}

void ScrollBarWidget::setStickToBottom(bool value)
{
	stickToBottom = value;
}

void ScrollBarWidget::updateSlider()
{
	uint32_t trackSize = static_cast<uint32_t>(std::max(height(), 0));
	uint32_t barSize = scrollableSize > 0 ? viewSize * trackSize / scrollableSize : 0;
	barSize = std::min(trackSize, std::max<uint32_t>(barSize, std::min<uint32_t>(minimumSliderSize, trackSize)));
	slider->barSize = static_cast<UWORD>(std::min<uint32_t>(barSize, UINT16_MAX));
	// unsigned now: MAX(0, a - b) would wrap instead of clamping
	slider->numStops = (scrollableSize > viewSize) ? (scrollableSize - viewSize) : 0;
	slider->pos = std::min(slider->pos, slider->numStops);
}

void ScrollBarWidget::enable()
{
	slider->enable();
}

void ScrollBarWidget::disable()
{
	slider->disable();
}

bool ScrollBarWidget::isEnabled() const
{
	return slider->isEnabled();
}
