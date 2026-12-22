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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUFRAME_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUFRAME_H__

/**
 * A menu screen's frame: its panel (where MenuLayout puts it for the panel width, sliding when the width changes),
 * the header (Back, the breadcrumb, the title, and something at the right such as a search field), the content, and
 * the action bar at the bottom (the screen's buttons, the main one at the right).
 *
 * Esc (and Back) goes back: first out of a ListDetail's details, then to the previous screen (onBack). The arrow
 * keys, Tab and a gamepad's directions move the focus between the screen's controls, and Enter or Space activates the
 * focused one. A screen may send the focus somewhere of its own with Left, Right or Esc first (setFocusRouter). Each
 * frame the panel's place is told to the Design Bay (MenuLayout::publishHints).
 */

#include "menulayout.h"
#include "menuwidgets.h"

class MenuListDetail;

/// Where a screen's header puts its text: the small line over the title (if any) and the title, as one block. The
/// header is as tall as that block or a button, whichever is taller, and the block, Back and anything at the right
/// are centered on it
struct MenuHeaderLines
{
	int height = 0;      ///< the header's height
	int crumbTop = 0;    ///< from the header's top
	int crumbHeight = 0; ///< 0 without the small line
	int titleTop = 0;    ///< from the header's top
	int titleHeight = 0;

	static MenuHeaderLines make(const MenuSkin &skin, bool withCrumb);
};

/// The keys a screen may send the focus somewhere of its own with (MenuScreenFrame::setFocusRouter)
enum class MenuFocusKey : uint8_t
{
	Left,  ///< not taken by the focused control
	Right, ///< not taken by the focused control
	Esc,
};

/// A row of widgets for the header, after the title (ex. a toolbar, or tabs)
/// Use it as the frame's header accessory, with setHeaderAccessoryInset(0)
class MenuHeaderBar : public WIDGET
{
public:
	MenuHeaderBar() { setPassesNearTouches(true); }

	std::vector<std::shared_ptr<WIDGET>> left;  ///< from the left edge, narrower if they don't fit
	std::vector<std::shared_ptr<WIDGET>> right; ///< from the right edge
	std::shared_ptr<WIDGET> ifRoom;             ///< between them, hidden if it doesn't fit

	/// (call this after a widget's ideal width changes)
	void layOut();
	int32_t idealHeight() override;
	void geometryChanged() override { layOut(); }
};

class MenuScreenFrame : public WIDGET
{
public:
	typedef std::function<void ()> OnBack;
	/// The control a key sends the focus to from `focused`, or none for the frame's own handling (Esc: going back)
	typedef std::function<std::shared_ptr<MenuControl> (const std::shared_ptr<MenuControl> &focused, MenuFocusKey key)> FocusRouter;

	static std::shared_ptr<MenuScreenFrame> make(const WzString &title, MenuPanelWidth panelWidth = MenuPanelWidth::Column);

	void setTitle(const WzString &title);
	/// The screens above this one (ex. Multiplayer / Host): shown small over the title
	void setBreadcrumb(const std::vector<WzString> &crumbs);
	void setPanelWidth(MenuPanelWidth width);
	MenuPanelWidth panelWidth() const { return widthChoice; }
	/// The most the panel may be wide, in UI pixels at the Regular size (scaled with the skin), or 0 for no limit. A
	/// panel cut to it is centered (but keeps its left edge where Wide screens go at the left, unless it's a dialog)
	void setMaxPanelWidth(int width) { maxPanelWidth = width; }
	/// The most the panel may be tall, in UI pixels at the Regular size (scaled with the skin), or 0 for no limit. A
	/// panel cut to it is centered on the screen's height
	void setMaxPanelHeight(int height) { maxPanelHeight = height; }
	/// The width a centered Wide panel grows to where the screen has room, in UI pixels at the Regular size (scaled with
	/// the skin), or 0 for Wide's own width. Wide at the left keeps its own width
	void setPreferredPanelWidth(int width) { preferredPanelWidth = width; }
	/// What Back and Esc do (no Back button without it)
	void setOnBack(const OnBack &handler);
	/// The content, under the header and over the action bar
	void setContent(const std::shared_ptr<WIDGET> &content);
	const std::shared_ptr<WIDGET> &content() const { return contentWidget; }
	/// Something at the right of the header (a search field, chips)
	void setHeaderAccessory(const std::shared_ptr<WIDGET> &widget);
	/// Something just after the title (ex. a button to rename what the title names), centered on its line
	void setTitleAccessory(const std::shared_ptr<WIDGET> &widget);
	/// Lets the accessory take the header's width from this far right of the content's left edge (or from after the
	/// title, if that's further) to its right edge, instead of its ideal width. Negative: its ideal width
	void setHeaderAccessoryInset(int inset) { headerAccessoryInset = inset; }
	/// A button in the action bar: at the right (the main one first) or at the left
	void addAction(const std::shared_ptr<WIDGET> &widget, bool atLeft = false);
	void clearActions();
	/// A widget that fills the room between the action bar's buttons (ex. a message)
	void setActionBarFill(const std::shared_ptr<WIDGET> &widget);
	/// (call this after the action bar fill's ideal height changes)
	void updateLayout() { layOut(); }
	/// Whether a divider shows over the action bar in Modern (on by default)
	void setActionBarDivider(bool value) { actionBarDivider = value; }
	/// Where Left, Right and Esc send the focus, before the frame's own handling (ex. between a page list and its page)
	void setFocusRouter(const FocusRouter &router) { focusRouter = router; }
	/// The ListDetail whose details Back leaves first, if any
	void setListDetail(const std::shared_ptr<MenuListDetail> &listDetail);
	/// Whether the frame tells the Design Bay where its panel is (on by default)
	void setPublishesHints(bool value) { publishesHints = value; }

	/// The panel's rectangle this frame (sliding), and the content's (in screen coordinates)
	WzRect panelRect() const { return currentPanel; }
	WzRect contentRect() const;

	/// Goes back (as Esc)
	void goBack();
	/// Moves the focus (as the arrow keys): +1 the next control, -1 the previous
	void moveFocus(int direction);
	std::shared_ptr<MenuControl> focusedControl() const { return focus.lock(); }
	void setFocusedControl(const std::shared_ptr<MenuControl> &control);

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	void screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight) override;

private:
	void initialize(const WzString &title, MenuPanelWidth width);
	void layOut();
	void handleKeys();
	WzRect targetPanelRect() const;
	std::vector<std::shared_ptr<MenuControl>> focusableControls();
	MenuHeaderLines headerLines() const;
	int actionBarHeight() const;

	MenuText title{MenuFont::Title};
	MenuText breadcrumb{MenuFont::Eyebrow};
	MenuPanelWidth widthChoice = MenuPanelWidth::Column;
	int maxPanelWidth = 0;
	int maxPanelHeight = 0;
	int preferredPanelWidth = 0;
	MenuPanelSlide slide;
	WzRect currentPanel;
	std::shared_ptr<MenuButton> backButton;
	std::shared_ptr<WIDGET> headerAccessory;
	std::shared_ptr<WIDGET> titleAccessory;
	int headerAccessoryInset = -1;
	std::shared_ptr<WIDGET> contentWidget;
	std::vector<std::shared_ptr<WIDGET>> rightActions;
	std::vector<std::shared_ptr<WIDGET>> leftActions;
	std::shared_ptr<WIDGET> actionBarFill;
	std::weak_ptr<MenuListDetail> listDetail;
	std::weak_ptr<MenuControl> focus;
	OnBack onBack;
	FocusRouter focusRouter;
	uint32_t skinGeneration = UINT32_MAX;
	bool publishesHints = true;
	bool actionBarDivider = true;
};

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUFRAME_H__
