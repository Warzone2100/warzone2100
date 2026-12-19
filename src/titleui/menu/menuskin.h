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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUSKIN_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUSKIN_H__

/**
 * The menus' skin: the colors, sizes, fonts and shapes the title screens draw with, and the draw calls for their
 * building blocks (panels, rows, buttons, chips, badges, tabs, segments, toggles, sliders, fields, the focus ring).
 * Two skins draw the same widgets: Modern (the Modern HUD's look, its accent and panel tint) and Classic (the
 * original frontend's look).
 *
 * Sizes come in sets (MenuSize), which MenuLayout picks from the screen size.
 */

#include "lib/framework/frame.h"
#include "lib/framework/geometry.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/textdraw.h"
#include "lib/widget/scrollbar.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include <nonstd/optional.hpp>

enum class MenuSkinId : uint8_t
{
	Modern = 0,
	Classic = 1,
};

/// The Modern skin's corners (Classic's are square)
enum class MenuCorners : uint8_t
{
	Chamfered = 0, ///< 45 degree cuts, softened (the default)
	Rounded = 1,   ///< as the in-game Modern HUD
	Hex = 2,       ///< pointed row and pill ends, two opposite panel corners cut (for comparison: not an option yet)
};
constexpr size_t MENU_CORNERS_COUNT = static_cast<size_t>(MenuCorners::Hex) + 1;

/// The size set the menus draw at (MenuLayout picks it from the screen size)
enum class MenuSize : uint8_t
{
	Compact = 0, ///< under 60% of 1280 x 720, or below 480 high (down to 640 x 360)
	Regular = 1, ///< 83% of 1280 x 720 and larger: the layouts' design sizes at 12/13
	Large = 2,   ///< the design sizes at 1.25 times (not chosen for any screen now)
	Small = 3,   ///< a little smaller: the design sizes at 0.85 times
};

/// How large a size draws the layouts' design sizes (Compact has its own sizes, about 0.625 times)
inline float menuSizeScale(MenuSize size)
{
	switch (size)
	{
	case MenuSize::Compact: return 0.625f;
	case MenuSize::Regular: return 12.f / 13.f;
	case MenuSize::Large: return 1.25f;
	case MenuSize::Small: return 0.85f;
	}
	return 1.f;
}

struct MenuSkinSettings
{
	MenuSkinId skin = MenuSkinId::Modern;
	MenuCorners corners = MenuCorners::Chamfered;
	/// For testing: Wide panels at the left over the Design Bay, the bay framed to their right
	/// (instead of centered, the bay dimmed behind). See MenuLayout::panelRect
	bool wideAtLeft = false;
	/// For testing: the panel nearly opaque behind the Options list, out to the panel's right edge
	bool listBackdrop = false;

	bool operator==(const MenuSkinSettings &other) const { return skin == other.skin && corners == other.corners && wideAtLeft == other.wideAtLeft && listBackdrop == other.listBackdrop; }
	bool operator!=(const MenuSkinSettings &other) const { return !(*this == other); }
};

/// What a shape is for: each takes its own corner size
enum class MenuShapeKind : uint8_t
{
	Panel,    ///< a screen's panel, a dialog
	Card,     ///< a small info card, a detail pane, a well
	Row,      ///< a list row
	Button,   ///< buttons, tabs, fields, steppers, chips' larger cousins
	Primary,  ///< the main call to action
	Pill,     ///< chips, badges, segments, toggles
};

enum class MenuFont : uint8_t
{
	Title,        ///< a screen's title (display face)
	Eyebrow,      ///< section labels and the line over a title: small caps-style labels (display face, spaced)
	Primary,      ///< the main call to action's title (display face)
	RowValue,     ///< a row's main line
	RowSub,       ///< a row's second line
	Body,         ///< running text, field text
	BodyBold,     ///< emphasis in running text, button labels
	Small,        ///< notes, values at the right of rows
	SmallBold,    ///< tabs, chips, segments
	Badge,        ///< badges and tags
	Mono,         ///< fingerprints and player IDs (DejaVu Sans Mono)
};
constexpr size_t MENU_FONT_COUNT = static_cast<size_t>(MenuFont::Mono) + 1;

/// The state a control is drawn in (each skin decides how each looks)
struct MenuState
{
	bool hover = false;    ///< the pointer is over it
	bool pressed = false;  ///< it is held down
	bool selected = false; ///< it is the chosen one (a row highlighted, a tab or segment that is on)
	bool focused = false;  ///< keyboard or gamepad focus is on it (it gets the focus ring)
	bool disabled = false;
	bool lit = false;      ///< it asks for attention (ex. a new profile's name field): its border in the accent
};

enum class MenuButtonKind : uint8_t
{
	Secondary, ///< the usual button
	Primary,   ///< the screen's main action (Start, Load, Join)
	Danger,    ///< deletes, quits, kicks
	Ghost,     ///< no frame until hovered (icon buttons in headers)
};

enum class MenuTone : uint8_t
{
	Accent,
	Gold,
	Bad,
	Good,
	Muted,
};

struct MenuColors
{
	PIELIGHT accent;
	PIELIGHT panel;        ///< panel fill (see-through over the frost)
	PIELIGHT panelSolid;   ///< the panel's color, opaque
	PIELIGHT panelBorder;
	PIELIGHT divider;
	PIELIGHT well;         ///< sunken fills: fields, segment tracks, chips
	PIELIGHT wellSolid;
	PIELIGHT hover;        ///< a row or tab under the pointer
	PIELIGHT text;         ///< what's lit, hovered or active, titles
	PIELIGHT textRegular;  ///< text at rest (ex. labels, names, button text)
	PIELIGHT text2;        ///< second lines, values
	PIELIGHT label;        ///< labels, hints
	PIELIGHT good;
	PIELIGHT gold;
	PIELIGHT bad;
	PIELIGHT lit;          ///< the selected row's fill
	PIELIGHT litBorder;
	PIELIGHT start;        ///< the primary action's fill
	PIELIGHT startHover;
	PIELIGHT onAccent;     ///< text on an accent fill
	PIELIGHT accentText;   ///< text in the accent's color that reads on the panel (eyebrows, the primary's label)
	PIELIGHT scrim;        ///< over the screen behind a dialog
	PIELIGHT dialog;       ///< a dialog's or popover's fill (nearly opaque)
	PIELIGHT popover;      ///< the fill of a dialog frame in a card's shape (ex. a popover), a touch lighter
	PIELIGHT dialogBorder;
	PIELIGHT focusRing;
};

/// The lines drawn across a slider's track, as fractions of it from 0 to 1
struct MenuSliderMarks
{
	nonstd::optional<float> mark;  ///< a line at a stop (ex. the default)
	float highestAllowed = 1.f;    ///< the highest allowed stop (the track past it is unavailable)
};

/// Sizes, in UI pixels, for the current MenuSize
struct MenuMetrics
{
	float scale = 1.f;      ///< the design sizes' scale (menuSizeScale())
	int screenMargin = 20;  ///< around panels
	int panelPadX = 18;
	int panelPadTop = 20;
	int panelPadBottom = 16;
	int gap = 10;           ///< between controls in a bar
	int sectionGap = 14;    ///< above a section label
	int rowHeight = 52;     ///< a row with a second line
	int rowHeightOneLine = 40;
	int rowPadX = 12;
	int rowGap = 12;        ///< between a row's icon, text and value
	int iconSize = 20;
	int smallIconSize = 16;
	int chevronSize = 13;
	int buttonHeight = 38;
	int buttonPadX = 13;
	int tabHeight = 31;
	int tabPadX = 13;
	int chipHeight = 28;
	int chipPadX = 10;
	int fieldHeight = 34;
	int fieldPadX = 11;
	int segmentPadX = 10;
	int segmentPadY = 5;
	int segmentInset = 2;
	int toggleWidth = 40;
	int toggleHeight = 22;
	int stepperWidth = 168;
	int stepperHeight = 30;
	int sliderWidth = 220;
	int sliderTrack = 6;
	int sliderKnob = 14;
	int badgePadX = 8;
	int badgePadY = 2;
	int headerGap = 14;     ///< under a screen's header
	int barGap = 14;        ///< above a screen's action bar
	int minTouchHeight = 30; ///< the least a row or button may be (the geometry checks)
	int fadeTop = 30;       ///< a scrolling list's edge fades
	int fadeBottom = 40;
	int scrollbarHitWidth = 14; ///< the overlay scroll bar's area (where the pointer widens it)
	float borderWidth = 1.f;
	float primaryBorderWidth = 1.5f;
	float focusRingWidth = 1.5f;
	float focusRingGap = 2.f;
};

/// Menu icons: one-color vector icons (data/base/images/menu/icons), tinted when drawn
enum class MenuIcon : uint8_t
{
	Back,
	ChevronRight,
	ChevronDown,
	ChevronUp,
	ChevronLeft,
	Close,
	Check,
	Plus,
	Minus,
	Search,
	Filter,
	Star,
	Play,
	Campaign,
	Skirmish,
	Multiplayer,
	Challenges,
	Load,
	Save,
	Replay,
	Tutorial,
	Options,
	Quit,
	Info,
	Warning,
	Lock,
	Trash,
	Users,
	Globe,
	Map,
	Grid,
	List,
	Heart,
	Download,
	Refresh,
	Link,
	More,
	Intro,
	Chat,
	ExternalLink,
	Edit,
	Folder,
	Eye,
	Flag,
	Shuffle,
	StarFilled,
	CloudOff,
	Layout,
	Volume,
	Keyboard,
	Gamepad,
	Desktop,
	Settings,
	CircleCheck,
	Ban,
	HelpCircle,
	Tag,
	Stars,
	Bolt,
	EyeOff,
	Server,
	Speakerphone,
	Puzzle,
	Medal,
	Seedling,
	Clock,
	Moon,
	Swap,
	Shield,
	UserX,
	Cpu,
	ChatOff,
	Copy,
	Sprout,
	User,
	LockOpen,
	Pin,
	Upload,
	File,
	UserFilled,
	ShieldCheck,
	Pause,
	SkipForward,
	Music,
	Equalizer,
	Count
};

class MenuSkin
{
public:
	virtual ~MenuSkin() = default;

	virtual MenuSkinId id() const = 0;
	const MenuColors &colors() const { return palette; }
	const MenuMetrics &metrics() const { return sizes; }
	MenuSize size() const { return currentSize; }
	MenuCorners corners() const { return currentCorners; }
	/// The font for a role at the current size
	iV_fonts font(MenuFont role) const;

	/// The shape (corners, softening) a kind of box takes at this size, for a box w x h
	virtual UiBoxStyle shape(MenuShapeKind kind, float w, float h) const = 0;

	// Building blocks. Each draws into the rectangle (UI pixels) given
	/// A screen's panel: the bay's frost under it (if it shows) and the panel's fill and border
	virtual void drawPanel(const WzRect &rect, bool frosted = true) = 0;
	/// A small card or sunken well (a list's detail pane, an info card)
	virtual void drawCard(const WzRect &rect, const MenuState &state) = 0;
	/// A card in the colors given (ex. a notice tinted with the accent, a key cap)
	virtual void drawCard(const WzRect &rect, PIELIGHT fill, PIELIGHT border) = 0;
	/// A list row's background (nothing at rest), with the divider under it if asked
	virtual void drawRow(const WzRect &rect, const MenuState &state, bool divider) = 0;
	/// The main call to action
	virtual void drawPrimary(const WzRect &rect, const MenuState &state) = 0;
	virtual void drawButton(const WzRect &rect, MenuButtonKind kind, const MenuState &state) = 0;
	/// A filter chip (a choice that is on or off, or opens a menu)
	virtual void drawChip(const WzRect &rect, const MenuState &state) = 0;
	virtual void drawBadge(const WzRect &rect, MenuTone tone) = 0;
	virtual void drawTab(const WzRect &rect, const MenuState &state) = 0;
	/// A segmented control's track, and one of its segments
	virtual void drawSegmentTrack(const WzRect &rect) = 0;
	virtual void drawSegment(const WzRect &rect, const MenuState &state) = 0;
	/// An on/off switch, `position` 0 (off) to 1 (on) as it moves
	virtual void drawToggle(const WzRect &rect, float position, const MenuState &state) = 0;
	/// A slider's track and knob, `value` 0 to 1, with its marks
	virtual void drawSlider(const WzRect &rect, float value, const MenuState &state, const MenuSliderMarks &marks) = 0;
	/// How far in from each end of a slider the knob's center stops
	virtual int sliderKnobInset() const = 0;
	/// A text field's (or a stepper's) box
	virtual void drawField(const WzRect &rect, const MenuState &state) = 0;
	/// The text cursor in a field
	virtual void drawCaret(int x, int y0, int y1) = 0;
	/// Around a control that asks to be clicked (ex. Ready, once players should check it), at a strength from 0 to 1
	/// that pulses, and `spread` pixels further out (a ring rippling out from it)
	virtual void drawPulseRing(const WzRect &rect, MenuShapeKind kind, float strength, float spread = 0.f) = 0;
	/// A thin line between list rows or sections
	virtual void drawDivider(int x0, int x1, int y) = 0;
	/// Around a control with keyboard or gamepad focus
	virtual void drawFocusRing(const WzRect &rect, MenuShapeKind kind) = 0;
	/// A dialog's or popover's frame, in a shape (ex. a card's for a popover), with a lit border or the panels' plain
	/// one, and the scrim over the screen behind a dialog
	virtual void drawDialogFrame(const WzRect &rect, MenuShapeKind kind = MenuShapeKind::Panel, bool litBorder = true) = 0;
	virtual void drawScrim(const WzRect &screen) = 0;
	/// The icon, square, centered in the rectangle (false if it can't be drawn)
	bool drawIcon(MenuIcon icon, const WzRect &rect, PIELIGHT colour) const;

	/// Text colors for a control's label in a state
	virtual PIELIGHT rowTextColor(const MenuState &state) const = 0;
	virtual PIELIGHT iconColor(const MenuState &state) const = 0;
	virtual PIELIGHT buttonTextColor(MenuButtonKind kind, const MenuState &state) const = 0;
	/// The main menu's rows and buttons
	virtual PIELIGHT navTextColor(const MenuState &state) const { return rowTextColor(state); }
	virtual PIELIGHT toneColor(MenuTone tone) const = 0;

	/// How scrolling lists show their scroll bar, and the overlay thumb's look
	virtual ScrollBarStyle scrollbarStyle() const = 0;
	virtual ScrollBarOverlayLook scrollbarOverlayLook() const = 0;
	/// Whether scrolling lists fade at their ends (else they cut)
	virtual bool fadesListEdges() const = 0;
	/// The color of the drop shadow under text in a font role (none: no shadow)
	virtual nonstd::optional<PIELIGHT> textShadow(MenuFont) const { return nonstd::nullopt; }

	/// Brings the colors, sizes, fonts and corners up to date (the HUD's accent and tint, the size, the corners). Cheap
	/// when nothing changed. Returns whether anything did
	bool update(MenuSize size, MenuCorners corners);
	/// Changes whenever update() changed something (for widgets that cache what they draw)
	uint32_t generation() const { return currentGeneration; }

protected:
	virtual void computeColors(MenuColors &colors) = 0;
	virtual void computeMetrics(MenuSize size, MenuMetrics &metrics);
	virtual void bindFonts(MenuSize size);
	/// A value to compare, for update(): whatever the colors depend on (ex. the HUD's accent and tint)
	virtual uint32_t colorKey() const = 0;

	MenuColors palette = {};
	MenuMetrics sizes;
	MenuSize currentSize = MenuSize::Regular;
	MenuCorners currentCorners = MenuCorners::Chamfered;
	uint32_t currentGeneration = 0;
	bool initialized = false;
	uint32_t lastColorKey = UINT32_MAX;
};

const MenuSkinSettings &menuSkinSettings();
void menuSetSkinSettings(const MenuSkinSettings &settings);
/// Config file I/O (src/configuration.cpp)
void menuLoadSkinSettings(const std::function<nonstd::optional<int> (const std::string &key)> &getInteger);
void menuSaveSkinSettings(const std::function<void (const std::string &key, int value)> &setInteger);

/// The skin the settings choose (over a game, the one matching the HUD's skin), up to date for the menu layout's size
/// (MenuLayout::current())
MenuSkin &currentMenuSkin();
MenuSkin &modernMenuSkin();
MenuSkin &classicMenuSkin();

/// Colors, mixed in OKLab (as CSS color-mix(in oklab, ...)): `amount` of `to` into `from`, alpha mixed linearly
PIELIGHT menuMixColors(PIELIGHT from, PIELIGHT to, float amount);
PIELIGHT menuWithAlpha(PIELIGHT colour, uint8_t alpha);
/// The space to add between wrapped lines of running text in a font, so they're about 1.45 times its size apart
int menuLineSpacing(iV_fonts font);

/// A short caption for a menu icon's file, for tests
const char *menuIconName(MenuIcon icon);

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUSKIN_H__
