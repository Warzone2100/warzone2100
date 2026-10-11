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
 * Definitions for scrollable list functions.
 */

#ifndef __INCLUDED_LIB_WIDGET_SCROLLABLELIST_H__
#define __INCLUDED_LIB_WIDGET_SCROLLABLELIST_H__

#include "widget.h"
#include "scrollbar.h"
#include "cliprect.h"
#include "lib/ivis_opengl/pietypes.h"

class ScrollableListWidget : public WIDGET
{
protected:
	ScrollableListWidget(): WIDGET() {}
	virtual void initialize();

public:
	static std::shared_ptr<ScrollableListWidget> make()
	{
		class make_shared_enabler: public ScrollableListWidget {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->initialize();
		return widget;
	}

	void run(W_CONTEXT *psContext) override;
	// Touch: a drag scrolls the list (and a flick keeps it going), a press stops it
	WzDragAxes touchDragAxes() override;
	bool interceptsTouchPress() override;
	bool isTouchScrolling() const override;
	void mouseDragged(WIDGET_KEY key, W_CONTEXT *start, W_CONTEXT *current) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	size_t addItem(const std::shared_ptr<WIDGET> &widget);
	size_t numItems() const;
	std::shared_ptr<WIDGET> getItemAtIdx(size_t itemNum) const;
	const std::vector<std::shared_ptr<WIDGET>>& getItems() const;
	void clear();
	std::shared_ptr<WIDGET> findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed) override;
	bool canConsumeWheelScroll() override;
	void enableScroll();
	void disableScroll();
	void setStickToBottom(bool value);
	void setPadding(Padding const &rect);
	const Padding& getPadding() const;
	void setDrawRowLines(bool bEnabled);
	void setSnapOffset(bool value);
	void setBackgroundColor(PIELIGHT const &color);
	/// Draws the background (at the list's screen rectangle) instead of the background and border colors
	void setBackgroundDisplay(const std::function<void (const WzRect &screenRect)> &display);
	void setBorderColor(PIELIGHT const &color);
	void setItemSpacing(uint32_t value);
	uint32_t getItemSpacing() const { return itemSpacing; }
	uint32_t calculateListViewHeight() const;
	uint32_t calculateListViewWidth() const;
	void display(int xOffset, int yOffset) override;
	void displayRecursive(WidgetGraphicsContext const& context) override;
	int getScrollbarWidth() const;
	void setScrollbarWidth(int newWidth);
	/// Draws the scrollbar's slider instead of the default look (ScrollBarWidget::setSliderDisplay)
	void setScrollbarDisplay(WIDGET_DISPLAY display);
	// Optional floor (in pixels) for the scrollbar's slider handle - see
	// ScrollBarWidget::setMinimumSliderSize. Useful for very long lists.
	void setScrollbarMinimumSliderSize(uint32_t value);
	void setExpandWhenScrollbarInvisible(bool expandWidth);
	/// The scroll bar's style (ScrollBarStyle). Overlay: it takes no width from the items, and draws over their right edge
	/// in an area scrollbarWidth wide (where the pointer widens it)
	void setScrollbarStyle(ScrollBarStyle newStyle);
	ScrollBarStyle getScrollbarStyle() const;
	void setScrollbarOverlayLook(const ScrollBarOverlayLook &look);
	/// Items cut by the list's edges draw cut there instead of not at all, fading out over these lengths (in pixels) at
	/// the top and bottom while there is more to scroll that way (the fade grows in over the first pixels scrolled).
	/// Turns off snapping to items (setSnapOffset)
	void setEdgeFades(float top, float bottom);
	/// With edge fades, fade only the items the edges cut, by no more than they're cut
	void setEdgeFadesOnCutItems(bool value);
	/// Come to rest on item edges: a wheel notch scrolls one item,
	/// and after a drag, a touch scroll or setScrollPosition() the list settles on the nearest one
	void setSettleOnItems(bool value);
	void setAnimateScrolling(bool value);
	/// Scrolls to `position` (animated, unless setAnimateScrolling is off)
	void scrollToPosition(uint32_t position);
	/// The scroll position it's at, or scrolling to
	uint32_t targetScrollPosition() const;
	/// Flashes the overlay scroll bar (ScrollBarWidget::flash)
	void flashScrollbar();
	/// Whether the content is taller than the list
	bool isScrollable();
	uint32_t getScrollPosition() const;
	void setScrollPosition(uint32_t newPosition);
	void scrollToItem(size_t itemNum);
	void scrollEnsureItemVisible(size_t itemNum);
	bool isItemVisible(size_t itemNum);
	int32_t getCurrentYPosOfItem(size_t itemNum);
	virtual int32_t idealWidth() override;
	virtual int32_t idealHeight() override;
	void setListTransparentToMouse(bool hasMouseTransparency);
	void setLayoutDirty();
	std::shared_ptr<WIDGET> getItemAtYPos(int32_t yPos);
	optional<size_t> getItemIdxAtYPos(int32_t yPos);

protected:
	void geometryChanged() override;
	/// Ends a touch scroll on the release: whether there was one (then the release isn't a click)
	bool endTouchScroll();

private:
	struct TouchSample
	{
		uint32_t time;
		int y;
	};
	// Touch scrolling: following the finger, then flinging (px per ms), then settling on an item's edge (snapOffset)
	bool touchDragging = false;
	bool touchPressTaken = false;
	uint32_t touchDragStartPosition = 0;
	std::vector<TouchSample> touchSamples;
	float touchPosition = 0.f;
	float flingVelocity = 0.f;
	uint32_t flingLastTime = 0;
	bool settling = false;
	float preciseWheelRemainder = 0.f;
	uint32_t lastPreciseWheelTime = 0;
	bool settleOnItems = false;
	bool animateScrolling = true;
	bool edgeFadesOnCutItems = false;
	uint32_t lastSettledPosition = 0;
	uint32_t settleFrom = 0;
	uint32_t settleTo = 0;
	uint32_t settleStart = 0;

	bool touchScrollMoving() const;
	void runTouchScroll();
	void settleTouchScroll();
	uint32_t nearestSnapPosition(uint32_t position);
	/// The next item edge past `position`, down (direction > 0) or up
	uint32_t nextSnapPosition(uint32_t position, int direction);
	void startSettle(uint32_t to);
	void settleIfIdle();
	/// How much of the item across `y` (in the list's content) lies above it, and below it (0, 0 between items)
	std::pair<uint32_t, uint32_t> itemCutAt(uint32_t y) const;

	std::shared_ptr<ScrollBarWidget> scrollBar;
	std::shared_ptr<ClipRectWidget> listView;
	uint32_t scrollableHeight = 0;
	bool snapOffset = true;
	bool layoutDirty = false;
	Padding padding = {0, 0, 0, 0};
	PIELIGHT backgroundColor;
	PIELIGHT borderColor;
	std::function<void (const WzRect &)> backgroundDisplay;
	uint32_t itemSpacing = 0;
	int scrollbarWidth = 0;
	bool expandWidthWhenScrollbarInvisible = true;
	bool drawRowLines = false;
	bool edgeFades = false;
	float edgeFadeTop = 0.f;
	float edgeFadeBottom = 0.f;
	void updateEdgeFades();
	PIELIGHT rowLinesColor;
	size_t topVisibleItemIdx = 0;
	std::vector<PIERECT_DrawRequest> lineDraws;

	uint32_t snappedOffset();
	void updateLayout();
	void resizeChildren(uint32_t width);
	uint32_t getScrollPositionForItem(size_t itemNum);
};

class ClickableScrollableList : public ScrollableListWidget
{
public:
	static std::shared_ptr<ClickableScrollableList> make();
	typedef std::function<void (ClickableScrollableList& list)> ClickableScrollableList_OnClick_Func;
	void setOnClickHandler(const ClickableScrollableList_OnClick_Func& _onClickFunc);
	typedef std::function<void (ClickableScrollableList& list, bool isHighlighted)> ClickableScrollableList_OnHighlight_Func;
	void setOnHighlightHandler(const ClickableScrollableList_OnHighlight_Func& _onHighlightFunc);
protected:
	void clicked(W_CONTEXT *, WIDGET_KEY) override;
	void released(W_CONTEXT *, WIDGET_KEY) override;
	void highlight(W_CONTEXT *) override;
	void highlightLost() override;
	bool isGamepadCursorMagnetTarget() const override { return true; }
private:
	ClickableScrollableList_OnClick_Func onClickFunc;
	ClickableScrollableList_OnHighlight_Func onHighlightFunc;
	bool mouseDownOnList = false;
};

#endif // __INCLUDED_LIB_WIDGET_SCROLLABLELIST_H__
