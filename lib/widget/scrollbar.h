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
 * Definitions for scroll bar functions.
 */

#ifndef __INCLUDED_LIB_WIDGET_SCROLLBAR_H__
#define __INCLUDED_LIB_WIDGET_SCROLLBAR_H__

#include "widget.h"
#include "slider.h"
#include "lib/ivis_opengl/piepalette.h"

/// How a scroll bar looks and takes room
enum class ScrollBarStyle : uint8_t
{
	Classic, ///< always shown while there is more to scroll, beside the content (it takes width from it)
	Overlay, ///< a thin thumb over the content's edge (it takes no width), shown while scrolling, while the pointer is
	         ///< over the list and for a moment after (it widens as the pointer comes near)
};

/// The overlay thumb's look (ScrollBarStyle::Overlay), in pixels
struct ScrollBarOverlayLook
{
	float restWidth = 3.f;    ///< the thumb's width at rest
	float wideWidth = 8.f;    ///< its width with the pointer near (or while dragged)
	float edgeInset = 3.f;    ///< from the right edge of the bar's area
	float endInset = 4.f;     ///< from its top and bottom
	PIELIGHT thumb = WZCOL_WHITE;      ///< (its alpha is the most it shows with)
	PIELIGHT thumbActive = WZCOL_WHITE; ///< near the pointer or dragged
	uint32_t lingerMs = 1000; ///< how long it stays after the last activity
	uint32_t fadeMs = 220;    ///< how long it takes to fade in or out, or to widen
	float restOpacity = 0.f;  ///< how much it shows at rest (0-1): 0 hides it until there's activity
};

class ScrollBarWidget : public WIDGET
{
protected:
	ScrollBarWidget(): WIDGET() {}
	virtual void initialize();

public:
	static std::shared_ptr<ScrollBarWidget> make()
	{
		class make_shared_enabler: public ScrollBarWidget {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->initialize();
		return widget;
	}

	uint32_t position() const;
	uint32_t maxPosition() const;
	void setPosition(uint32_t newPosition);
	void setScrollableSize(uint32_t value);
	void setViewSize(uint32_t value);
	// Optional floor for the slider handle, in pixels (default 0 = purely
	// proportional). Useful for very tall content, where the proportional
	// handle shrinks to a sliver.
	void setMinimumSliderSize(uint32_t value);
	void setStickToBottom(bool value);
	void incrementPosition(int32_t amount);
	void enable();
	void disable();
	bool isEnabled() const;
	/// Draws the slider (its track and handle) instead of the default look
	void setSliderDisplay(WIDGET_DISPLAY display);

	void setStyle(ScrollBarStyle newStyle);
	ScrollBarStyle style() const { return barStyle; }
	void setOverlayLook(const ScrollBarOverlayLook &look);
	const ScrollBarOverlayLook &overlayLook() const { return overlay; }
	/// Overlay: something happened (a scroll, the pointer over the list): show the thumb for a while
	void noteActivity();
	/// Overlay: shows the thumb fully for a while, then fades it to its rest opacity
	void flash() { noteActivity(); }
	bool isDragging() const;
	/// Overlay: the pointer is over the list now (the thumb stays while it is)
	void setPointerOverList(bool over);
	/// Overlay: how much the thumb shows (0-1) and how far it has widened (0-1), now
	float overlayOpacity() const;
	float overlayExpansion() const;
	/// The handle's top and height in the bar, in pixels
	int sliderTop() const;
	int sliderHeight() const;
	void run(W_CONTEXT *psContext) override;

protected:
	void geometryChanged() override;

private:
	std::shared_ptr<W_SLIDER> slider;
	ScrollBarStyle barStyle = ScrollBarStyle::Classic;
	ScrollBarOverlayLook overlay;
	bool pointerOverList = false;
	uint32_t lastActivity = 0;
	uint32_t lastPosition = 0;
	float opacity = 0.f;
	float expansion = 0.f;
	uint32_t lastAnimationTime = 0;
	uint32_t scrollableSize = 1;
	uint32_t viewSize = 1;
	uint32_t minimumSliderSize = 0;
	bool stickToBottom = false;

	void updateSlider();
};

#endif // __INCLUDED_LIB_WIDGET_SCROLLBAR_H__
