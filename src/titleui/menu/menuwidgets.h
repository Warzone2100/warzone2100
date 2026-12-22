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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUWIDGETS_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUWIDGETS_H__

/**
 * The menus' controls, drawn by the skin (menuskin.h): buttons, chips, badges, toggles, steppers, sliders, the search
 * field, tab bars and segmented controls.
 *
 * Every control's text is a MenuText: laid out once (cut to fit, with an ellipsis), again only when the text, the
 * width or the skin's fonts change. Controls size themselves from the skin's metrics (idealWidth, idealHeight).
 *
 * Keyboard and gamepad: the screen's frame (menuframe.h) moves the focus between controls (MenuControl::focusable),
 * gives the focused one the arrow keys it takes (handleKey) and activates it with Enter or Space.
 */

#include "lib/framework/frame.h"
#include "lib/widget/widget.h"

#include "menuskin.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class W_EDITBOX;

/// A text laid out once for a font role and a width (cut with an ellipsis to fit), and again only when one changes
class MenuText
{
public:
	MenuText() = default;
	explicit MenuText(MenuFont role) : role(role) {}

	void setText(const WzString &newText);
	void setRole(MenuFont newRole);
	const WzString &getText() const { return text; }
	MenuFont getRole() const { return role; }
	bool empty() const { return text.isEmpty(); }

	/// The text laid out for the skin, cut to `maxWidth` (0 or less: not cut)
	WzText &fitted(const MenuSkin &skin, int maxWidth);
	/// Its whole width in the skin's font
	int naturalWidth(const MenuSkin &skin);
	/// The width to size a box by, with `padding` around it in all, so drawCentered centers it exactly: its whole
	/// width, or one more where the room beside its drawn pixels would otherwise be odd
	int centeredWidth(const MenuSkin &skin, int padding = 0);
	int lineSize(const MenuSkin &skin);
	/// Whether the last fitted() cut it
	bool truncated() const { return wzText.fit().truncated; }

	/// Draws it left-aligned, vertically centered on its ink in the rectangle (cut to the rectangle's width)
	void drawLeft(const MenuSkin &skin, const WzRect &rect, PIELIGHT colour);
	/// Draws it centered in the rectangle (cut to its width)
	void drawCentered(const MenuSkin &skin, const WzRect &rect, PIELIGHT colour);
	/// Draws it right-aligned in the rectangle (cut to its width)
	void drawRight(const MenuSkin &skin, const WzRect &rect, PIELIGHT colour);

private:
	/// Renders it with the skin's shadow for its role, if any
	void render(const MenuSkin &skin, WzText &wz, float x, float y, PIELIGHT colour) const;

	WzString text;
	MenuFont role = MenuFont::Body;
	WzText wzText;
	int fittedWidth = -1;
	uint32_t fittedGeneration = UINT32_MAX;
	const MenuSkin *fittedSkin = nullptr;
	bool dirty = true;
	int natural = -1;
	uint32_t naturalGeneration = UINT32_MAX;
	int oddInk = -1; ///< 1 where its whole width less its drawn pixels' is odd (-1: not known yet)
	uint32_t oddInkGeneration = UINT32_MAX;
};

/// Keys a focused control may take (from the keyboard, or a gamepad's directions)
enum class MenuKey : uint8_t
{
	Left,
	Right,
	Up,
	Down,
	Activate,
};

/// A control: pointer, touch and keyboard state, and a click handler
class MenuControl : public WIDGET
{
public:
	typedef std::function<void (MenuControl &)> OnClick;

	void setOnClick(const OnClick &handler) { onClick = handler; }
	void setDisabled(bool value);
	bool isDisabled() const { return disabled; }
	void setSelected(bool value) { selected = value; }
	bool isSelected() const { return selected; }
	/// A ring pulses around it while it's enabled and has no focus, to ask for a click (ex. Ready)
	void setPulsing(bool value) { pulsing = value; }

	/// Whether the keyboard focus can be on it (enabled and shown)
	virtual bool focusable() const;
	void setFocused(bool value);
	bool isFocused() const { return focused; }
	/// A key while it has the focus: true if it took it (else the frame moves the focus)
	virtual bool handleKey(MenuKey key);
	/// As a click (Enter, Space, a gamepad's A)
	virtual void activate();
	/// What shape its focus ring takes
	virtual MenuShapeKind focusShape() const { return MenuShapeKind::Button; }

	MenuState menuState() const;

	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void highlight(W_CONTEXT *psContext) override;
	void highlightLost() override;
	void pressCancelled(WIDGET_KEY key) override;
	bool isGamepadCursorMagnetTarget() const override { return !disabled; }
	bool takesNearTouches() const override { return true; }
	std::string getTip() override { return tip; }
	void setTip(std::string string) override { tip = string; }

protected:
	/// Draws the focus ring if it has the focus, else the pulse ring if it pulses
	void drawFocus(const WzRect &rect);
	OnClick onClick;
	bool hover = false;
	bool pressed = false;
	bool disabled = false;
	bool selected = false;
	bool focused = false;
	bool pulsing = false;
	std::string tip;
};

/// A button: a label, an optional icon before it, and for the primary action an optional line under the label
class MenuButton : public MenuControl
{
public:
	static std::shared_ptr<MenuButton> make(const WzString &label, MenuButtonKind kind = MenuButtonKind::Secondary, nonstd::optional<MenuIcon> icon = nonstd::nullopt);
	/// The screen's main call to action: a larger button with the Primary face, and an optional second line
	static std::shared_ptr<MenuButton> makePrimary(const WzString &label, const WzString &subtitle = WzString());

	void setLabel(const WzString &label);
	void setSubtitle(const WzString &subtitle);
	void setIcon(nonstd::optional<MenuIcon> newIcon) { icon = newIcon; }
	void setKind(MenuButtonKind newKind) { kind = newKind; }
	/// The label in the main menu items' colors (MenuSkin::navTextColor)
	void setNavText(bool on) { navText = on; }
	/// The label in the strong text color even at rest (ex. the buttons on your own lobby row)
	void setStrongText(bool on) { strongText = on; }
	MenuButtonKind getKind() const { return kind; }
	bool isCallToAction() const { return callToAction; }

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	MenuShapeKind focusShape() const override { return callToAction ? MenuShapeKind::Primary : MenuShapeKind::Button; }
	std::string getTip() override;

private:
	MenuText label{MenuFont::BodyBold};
	MenuText subtitle{MenuFont::RowSub};
	nonstd::optional<MenuIcon> icon;
	MenuButtonKind kind = MenuButtonKind::Secondary;
	bool callToAction = false;
	bool navText = false;
	bool strongText = false;
};

/// A chip: a filter that is on or off (click toggles it), or opens a menu (with a chevron)
class MenuChip : public MenuControl
{
public:
	static std::shared_ptr<MenuChip> make(const WzString &label, bool toggles = true);
	void setLabel(const WzString &label);
	/// A number after the label (ex. how many match), or none
	void setCount(nonstd::optional<int> count);
	void setOpensMenu(bool value) { opensMenu = value; }
	/// A check before the label while it is on, and a quieter label while off (ex. a filter's choices)
	void setShowsCheck(bool value) { showsCheck = value; }
	void activate() override;

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }

private:
	int checkSize() const { return currentMenuSkin().metrics().chevronSize - 1; }

	MenuText label{MenuFont::SmallBold};
	MenuText countText{MenuFont::Small};
	bool toggles = true;
	bool opensMenu = false;
	bool showsCheck = false;
};

/// A badge: a short tag (Recommended, New, Locked, a count). Not a control
class MenuBadge : public WIDGET
{
public:
	static std::shared_ptr<MenuBadge> make(const WzString &label, MenuTone tone = MenuTone::Accent);
	void setLabel(const WzString &label);
	void setTone(MenuTone newTone) { tone = newTone; }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	/// Its size for a label, without making one (for rows that draw badges themselves)
	static WzSize sizeFor(MenuText &text, const MenuSkin &skin);
	static void draw(MenuText &text, MenuTone tone, const WzRect &rect, MenuSkin &skin);

private:
	MenuText label{MenuFont::Badge};
	MenuTone tone = MenuTone::Accent;
};

/// An on/off switch (the Classic skin draws a tick box). Its knob slides
class MenuToggle : public MenuControl
{
public:
	typedef std::function<void (MenuToggle &, bool on)> OnChange;
	static std::shared_ptr<MenuToggle> make(bool on = false);
	void setOn(bool value, bool animate = false);
	bool isOn() const { return on; }
	void setOnChange(const OnChange &handler) { onChange = handler; }
	void activate() override;
	bool handleKey(MenuKey key) override;

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }

private:
	float position() const;
	bool on = false;
	uint32_t changedAt = 0;
	OnChange onChange;
};

/// A number with minus and plus buttons at its ends (Left and Right step it when it has the focus)
class MenuStepper : public MenuControl
{
public:
	typedef std::function<void (MenuStepper &, int value)> OnChange;
	typedef std::function<WzString (int value)> Format;
	static std::shared_ptr<MenuStepper> make(int value, int minimum, int maximum, int step = 1);
	void setValue(int newValue, bool notify = false);
	int getValue() const { return value; }
	void setFormat(const Format &newFormat);
	/// Changes the limits (the value is kept inside them)
	void setRange(int newMinimum, int newMaximum);
	/// The icons at its ends (ex. ChevronLeft and ChevronRight to step through named choices)
	void setIcons(MenuIcon newDecrease, MenuIcon newIncrease) { decreaseIcon = newDecrease; increaseIcon = newIncrease; }
	void setOnChange(const OnChange &handler) { onChange = handler; }
	bool handleKey(MenuKey key) override;
	void activate() override {}

	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	/// -1 the minus end, 1 the plus end, 0 the value, for a point in its own coordinates
	int partAt(int localX) const;
	void stepBy(int direction);
	int value = 0;
	int minimum = 0;
	int maximum = 100;
	int step = 1;
	int pressedPart = 0;
	int hoverPart = 0;
	uint32_t repeatAt = 0;
	Format format;
	MenuText valueText{MenuFont::BodyBold};
	MenuIcon decreaseIcon = MenuIcon::Minus;
	MenuIcon increaseIcon = MenuIcon::Plus;
	OnChange onChange;
};

/// A slider from 0 to `stops` - 1 (dragged, clicked, or Left and Right with the focus)
class MenuSlider : public MenuControl
{
public:
	typedef std::function<void (MenuSlider &, int value)> OnChange;
	static std::shared_ptr<MenuSlider> make(int value, int stops);
	void setValue(int newValue, bool notify = false);
	int getValue() const { return value; }
	void setOnChange(const OnChange &handler) { onChange = handler; }
	/// A line across the track at a stop (ex. the default)
	void setMark(nonstd::optional<int> stop) { mark = stop; }
	/// The highest stop it may take: the track past it is drawn as unavailable (none: the last stop)
	void setHighestAllowed(nonstd::optional<int> stop);
	/// Where the knob's center is at a stop, from its left edge
	int stopCenterX(int stop) const;
	bool handleKey(MenuKey key) override;
	void activate() override {}

	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	bool capturesMouseDrag(WIDGET_KEY) override { return true; }
	WzDragAxes touchDragAxes() override { return WzDragAxes::Horizontal; }
	void mouseDragged(WIDGET_KEY key, W_CONTEXT *start, W_CONTEXT *current) override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }

private:
	void setFromX(int localX);
	int highestStop() const;
	float fraction(int stop) const;
	int value = 0;
	int stops = 2;
	nonstd::optional<int> mark;
	nonstd::optional<int> highestAllowed;
	OnChange onChange;
};

/// A search (or text) field: the skin's field, a search icon, a placeholder, and a clear button when it has text
class MenuSearchField : public MenuControl
{
public:
	typedef std::function<void (MenuSearchField &, const WzString &text)> OnChange;
	typedef std::function<void (MenuSearchField &)> OnSubmit;
	static std::shared_ptr<MenuSearchField> make(const WzString &placeholder);
	WzString getText() const;
	void setText(const WzString &text);
	void setOnChange(const OnChange &handler) { onChange = handler; }
	/// Enter while editing
	void setOnSubmit(const OnSubmit &handler);
	/// The icon before the text (the search icon by default)
	void setIcon(MenuIcon newIcon) { icon = newIcon; }
	void setMaxLength(int length);
	/// What Enter does while it's being edited
	void setOnReturn(const std::function<void (MenuSearchField &)> &handler);
	/// Changes pasted text (ex. trims it)
	void setOnPaste(const std::function<WzString (const WzString &)> &transform);
	/// Shows dots in place of the text (ex. for a password)
	void setMasked(bool value);
	/// Widens it past the skin's field width when the placeholder needs more room
	void setFitsPlaceholder(bool value) { fitsPlaceholder = value; }
	void activate() override;
	bool handleKey(MenuKey key) override;
	bool editing() const;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	void initialize(const WzString &placeholder);
	std::shared_ptr<W_EDITBOX> editBox;
	std::shared_ptr<MenuButton> clearButton;
	WzString lastText;
	OnChange onChange;
	MenuIcon icon = MenuIcon::Search;
	WzString placeholderText;
	bool fitsPlaceholder = false;
	uint32_t skinGeneration = UINT32_MAX;
};

/// A row of choices where one is on: tabs (TabBar) or a segmented control (SegmentedControl). Left and Right move
/// the choice when it has the focus. Tabs that don't fit scroll (by swipe or mouse wheel)
class MenuChoiceBar : public MenuControl
{
public:
	enum class Look : uint8_t
	{
		Tabs,
		Segments,
	};
	typedef std::function<void (MenuChoiceBar &, size_t index)> OnChange;

	static std::shared_ptr<MenuChoiceBar> makeTabs(const std::vector<WzString> &labels);
	static std::shared_ptr<MenuChoiceBar> makeSegments(const std::vector<WzString> &labels);

	void setLabels(const std::vector<WzString> &labels);
	/// A note after each label in lighter type, ex. how many items a tab holds (empty: none)
	void setCounts(const std::vector<WzString> &values);
	void setSelectedIndex(size_t index, bool notify = false);
	size_t getSelectedIndex() const { return selectedIndex; }
	size_t count() const { return items.size(); }
	/// Dims one choice so it can't be picked, with `why` as its tooltip (empty: none)
	void setItemDisabled(size_t index, bool value, const WzString &why = WzString());
	void setOnChange(const OnChange &handler) { onChange = handler; }
	/// Segments share the width evenly (else each is as wide as its label)
	void setEvenWidths(bool value) { evenWidths = value; }
	bool handleKey(MenuKey key) override;
	void activate() override {}
	/// Each choice's rectangle, in its own coordinates
	std::vector<WzRect> itemRects();

	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	WzDragAxes touchDragAxes() override { return maxScroll() > 0 ? WzDragAxes::Horizontal : WzDragAxes::None; }
	void mouseDragged(WIDGET_KEY key, W_CONTEXT *start, W_CONTEXT *current) override;
	void pressCancelled(WIDGET_KEY key) override;
	bool isTouchScrolling() const override { return dragging || flingVelocity != 0.f; }
	bool canConsumeWheelScroll() override { return maxScroll() > 0; }
	void geometryChanged() override { showSelected = ShowSelected::AtOnce; }
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	int itemAt(int localX, int localY);
	int countGap(const MenuSkin &skin) const;
	int contentWidth(MenuSkin &skin, size_t index);
	int itemGap(const MenuSkin &skin) const;
	/// Each tab's width, without the gaps
	std::vector<int> tabWidths(MenuSkin &skin);
	/// How far the tabs can scroll (0 if they fit)
	int maxScroll();
	void runScroll();
	bool itemDisabled(size_t index) const { return index < disabledWhy.size() && disabledWhy[index].has_value(); }
	Look look = Look::Tabs;
	std::vector<MenuText> items;
	std::vector<MenuText> counts;
	std::vector<nonstd::optional<WzString>> disabledWhy;
	nonstd::optional<std::string> ownTip;
	size_t selectedIndex = 0;
	int hoverIndex = -1;
	int pressedIndex = -1;
	bool evenWidths = false;
	OnChange onChange;

	// Scrolling, for tabs that don't fit
	enum class ShowSelected : uint8_t
	{
		No,
		Sliding,
		AtOnce,
	};
	struct TouchSample
	{
		uint32_t time;
		int x;
	};
	float scroll = 0.f;
	ShowSelected showSelected = ShowSelected::AtOnce;
	nonstd::optional<float> slideTo;
	bool dragging = false;
	float dragStartScroll = 0.f;
	std::vector<TouchSample> touchSamples;
	float flingVelocity = 0.f; ///< pixels per ms
	uint32_t lastScrollRun = 0;
};

/// A section's label in a list or a form (the skin's eyebrow)
class MenuSectionLabel : public WIDGET
{
public:
	static std::shared_ptr<MenuSectionLabel> make(const WzString &label);
	/// In the skin's label color (else its accent text color)
	void setMuted(bool value) { muted = value; }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	MenuText label{MenuFont::Eyebrow};
	bool muted = false;
};

/// A paragraph of text, wrapped to its width (laid out again only when the width or the skin's fonts change)
class MenuParagraph : public WIDGET
{
public:
	static std::shared_ptr<MenuParagraph> make(const WzString &text, MenuFont role = MenuFont::Body, bool secondary = true);
	void setText(const WzString &newText);
	/// Spaces it as running text: its lines menuLineSpacing() apart, and an empty line (between paragraphs) a little
	/// over half a line
	void setRunningText(bool value);
	/// Draws it in this color in place of the skin's (none: the skin's)
	void setColour(nonstd::optional<PIELIGHT> colour) { colourOverride = colour; }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	void geometryChanged() override;

private:
	void layOut();
	WzString text;
	MenuFont role = MenuFont::Body;
	bool secondary = true;
	nonstd::optional<PIELIGHT> colourOverride;
	std::vector<std::unique_ptr<WzText>> lines;
	std::vector<int> lineHeights;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
	int lineHeight = 0;
	bool runningText = false;
};

/// Widgets side by side at their ideal sizes, wrapping to more lines when they don't fit (ex. a row of chips)
class MenuFlowRow : public WIDGET
{
public:
	static std::shared_ptr<MenuFlowRow> make();
	void addWidget(const std::shared_ptr<WIDGET> &widget);
	/// Space between them (and between lines), in UI pixels, or the skin's gap if negative
	void setSpacing(int spacing) { gap = spacing; }
	void setPadding(int horizontal, int vertical) { padX = horizontal; padY = vertical; }
	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	/// Lays its widgets out again (ex. after one of them changed width)
	void relayOut() { layOut(width(), true); }

private:
	/// Lays them out for a width: the height it takes
	int layOut(int forWidth, bool apply);
	std::vector<std::shared_ptr<WIDGET>> widgets;
	int gap = -1;
	int padX = 0;
	int padY = 0;
	uint32_t skinGeneration = UINT32_MAX;
};

/// Scrolls the scrolling list (menulist.h) the widget is in, if any, until the widget shows whole
void menuEnsureVisible(WIDGET &widget);

/// Whether an overlay screen that takes input is open over the menus (a dialog, a popover, the About screen). The
/// overlays that are always there and let input through (the notifications', the gamepad cursor's: their root forms
/// are hidden) don't count. For a menu that is itself on an overlay screen, only the overlays above `below` count
bool menuOverlayOpen(const std::shared_ptr<W_SCREEN> &below = nullptr);

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUWIDGETS_H__
