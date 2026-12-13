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
 * Definitions for clip rect functions.
 *
 * This widget will render only the childrens that are visible, and whose rectangle is contained in the clip rect's rectangle.
 * With setDrawPartialChildren, it renders the ones that only reach into it too, cut at its edges (and faded at them, with
 * setEdgeFade) by a UI clip (pie_PushUIClip).
 */

#ifndef __INCLUDED_LIB_WIDGET_CLIPRECT_H__
#define __INCLUDED_LIB_WIDGET_CLIPRECT_H__

#include "widget.h"
#include "lib/ivis_opengl/pieblitfunc.h"

class ClipRectWidget : public WIDGET
{
public:
	ClipRectWidget() : WIDGET() {}

	void runRecursive(W_CONTEXT *psContext) override;
	std::shared_ptr<WIDGET> findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed) override;
	void displayRecursive(WidgetGraphicsContext const &context) override;
	bool setTopOffset(uint32_t value);
	bool setLeftOffset(uint32_t value);
	uint32_t getTopOffset();
	bool isChildVisible(const std::shared_ptr<WIDGET>& child);
	int parentRelativeXOffset(int coord) const override;
	int parentRelativeYOffset(int coord) const override;
	/// Children cut by its edges draw too, cut there (by a UI clip) instead of not at all
	void setDrawPartialChildren(bool value);
	bool drawsPartialChildren() const { return drawPartialChildren; }
	/// With partial children: how far in from each edge they fade out, in pixels
	void setEdgeFade(const UiClipFade &fade);
	const UiClipFade &edgeFade() const { return fade; }

private:
	glm::ivec2 offset = {0, 0};
	bool drawPartialChildren = false;
	UiClipFade fade;
};

#endif // __INCLUDED_LIB_WIDGET_CLIPRECT_H__
