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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYWIDGETS_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYWIDGETS_H__

/**
 * The lobby's player and spectator rows, and the small pieces they draw: team badges, color flags, stars. Each row
 * draws itself from a LobbySlotView, and lays out its buttons again only when the view or the skin changes.
 *
 * The Modern skin draws team letters, flag icons in the player's color and vector stars. The Classic skin draws the
 * original frontend's team badges, color flags, rank stars and medals, and its tick boxes.
 */

#include "lobbymodel.h"

#include "src/titleui/menu/menuwidgets.h"

#include <functional>
#include <memory>

// MARK: - Drawing

/// The widget's rectangle on the screen, for display()
WzRect lobbyScreenRect(const WIDGET &widget, int xOffset, int yOffset);
/// A length at the Regular size, scaled for the skin's size
int lobbyScaled(const MenuSkin &skin, int value);

/// A team's badge (a letter in a box, or Classic's team sprite)
void lobbyDrawTeamBadge(MenuSkin &skin, MenuText &letter, const WzRect &rect, int team, bool lit);
/// A flag in the player's color, with the faction's mark in Classic
void lobbyDrawFlag(MenuSkin &skin, const WzRect &rect, int colour, FactionID faction);
/// The Modern skin's flag in `colour`: a cloth on a steel pole, as large as fits in the rectangle
void lobbyDrawColourFlag(const WzRect &rect, PIELIGHT colour);
/// The player's stars and medal, or the sprout of a new player
void lobbyDrawStars(MenuSkin &skin, const WzRect &rect, const LobbySlotView &row);
/// An empty box in an open or closed slot, where the flag would be (none in Classic)
void lobbyDrawEmptyBox(MenuSkin &skin, const WzRect &rect);
/// How long until `until` (realTime), short: "4m", "45s"
WzString lobbyShortDuration(uint32_t until);

// MARK: - Rows

/// What a row's buttons do (the screen sets these)
struct LobbyRowActions
{
	std::function<void (uint32_t slot)> numberClicked;               ///< start or end moving a player
	std::function<void (uint32_t slot, WIDGET &anchor)> openMenu;    ///< the ⋯ menu
	std::function<void ()> toggleReady;
	std::function<void (WIDGET &anchor)> openStatusMenu;             ///< your Ready menu (status, Back in N)
	std::function<void (uint32_t slot, WIDGET &anchor)> openSeatMenu; ///< open, closed, an AI
	std::function<void (uint32_t slot, WIDGET &anchor)> openDifficultyMenu;
	std::function<void (uint32_t slot)> moveHere;                    ///< move the player being moved to this slot
	std::function<void (uint32_t slot)> askToPlay;                   ///< ask a spectator to play (or ask the host, for yourself)
	std::function<void (uint32_t slot)> closeSeat;
	std::function<void (uint32_t slot, WIDGET &anchor)> openCard;    ///< the player card (a click on the mark or name)
	std::function<void (uint32_t slot, WIDGET &anchor)> openTeamPicker;   ///< a click on the team badge
	std::function<void (uint32_t slot, WIDGET &anchor)> openColourPicker; ///< a click on the color flag
};

/// How the screen is showing rows now
struct LobbyRowContext
{
	nonstd::optional<uint32_t> moving;         ///< the slot being moved (the swap mode): other rows offer "Move here"
	bool movingTarget = false;          ///< this row is a place the moving player may go
	bool compact = false;
	bool startFromFooter = false;       ///< a skirmish or challenge: the footer's Start stands in for your Ready
};

class LobbyRow : public WIDGET
{
public:
	static std::shared_ptr<LobbyRow> make(const LobbyRowActions &actions);

	/// Shows the slot (cheap when nothing changed)
	void update(const LobbySlotView &row, const LobbyRowContext &context);
	const LobbySlotView &slotView() const { return view; }

	/// Its height for the skin's size (player rows and spectator rows differ)
	static int heightFor(bool spectator);

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;
	std::string getTip() override;

	/// The row's parts, for tests: name, rectangle (screen coordinates)
	std::vector<std::pair<std::string, WzRect>> parts() const;

private:
	void initialize(const LobbyRowActions &actions);
	void layOut();
	/// The left edge of the mark column, and of the name column after it
	int markLeft() const;
	int textLeft() const;
	int markSize() const;
	/// How far right of the mark column the name (or its second line) reaches
	int nameReach() const;
	/// The stars and the medal's column after the name (empty when none show), left of textRight at most
	WzRect starsRect(int textRight) const;
	/// The left edge of the buttons at the right, the width of the state left of them, and the name's room up to
	/// those and the stars
	int controlsLeft() const;
	int stateWidth() const;
	int nameRight() const;

	LobbyRowActions actions;
	LobbySlotView view;
	LobbyRowContext context;
	bool hasView = false;

	std::shared_ptr<MenuControl> numberButton;
	std::shared_ptr<MenuButton> readyButton;
	std::shared_ptr<MenuButton> statusButton;  ///< the chevron beside your Ready
	std::shared_ptr<MenuChip> pickButton;      ///< difficulty, or the seat's kind
	std::shared_ptr<MenuButton> moveButton;    ///< Move here, Ask to play, Cancel
	std::shared_ptr<MenuButton> moreButton;    ///< ⋯
	std::shared_ptr<MenuButton> closeButton;   ///< closes an empty spectator seat
	std::shared_ptr<MenuControl> cardButton;   ///< the mark, the name and the rank: the player card (a bot's seat menu)
	std::shared_ptr<MenuControl> teamButton;   ///< the team badge: the team picker
	std::shared_ptr<MenuControl> flagButton;   ///< the color flag: the color picker

	MenuText numberText{MenuFont::SmallBold};
	MenuText teamText{MenuFont::SmallBold};
	MenuText nameText{MenuFont::RowValue};
	MenuText nameTextSmall{MenuFont::BodyBold}; ///< a name too long for nameText, one size down
	bool nameShrunk = false;                    ///< the last drawn name was nameTextSmall
	MenuText detailText{MenuFont::RowSub};
	MenuText badgeText{MenuFont::Badge};
	MenuText chatTagText{MenuFont::Badge};
	MenuText stateText{MenuFont::SmallBold};   ///< Ready, BRB, Away, a difficulty for others
	MenuTone badgeTone = MenuTone::Accent;
	PIELIGHT stateColour;
	nonstd::optional<MenuIcon> stateIcon;
	uint32_t skinGeneration = UINT32_MAX;
	uint32_t presenceShownAt = 0;
};

// MARK: - Text field

class W_EDITBOX;

/// A text field in the skin's look: an icon before the text, a placeholder, and Enter to commit. A locked field shows
/// its text (or a reason, as the placeholder) and takes no input
class LobbyTextField : public MenuControl
{
public:
	typedef std::function<void (LobbyTextField &, const WzString &text)> OnCommit;
	static std::shared_ptr<LobbyTextField> make(const WzString &placeholder, nonstd::optional<MenuIcon> icon, int maxLength);
	WzString getText() const;
	/// Sets the text, unless someone is typing in it
	void setText(const WzString &text);
	void setPlaceholder(const WzString &placeholder);
	WzString placeholder() const { return placeholderText.getText(); }
	void setIcon(nonstd::optional<MenuIcon> newIcon) { icon = newIcon; }
	void setLocked(bool value);
	bool isLocked() const { return locked; }
	/// Enter (and, if `onLeave`, leaving the field)
	void setOnCommit(const OnCommit &handler, bool onLeave = false);
	/// Whether it keeps the text after Enter (else it clears it, as a chat box does)
	void setClearsOnCommit(bool value) { clearsOnCommit = value; }
	/// Tab while typing (ex. to open Quick Chat)
	void setOnTab(const std::function<void ()> &handler);
	/// Called when Esc ends its editing (an Esc that only clears its text doesn't)
	void setOnEscape(const std::function<void ()> &handler) { onEscape = handler; }
	/// Asks to be filled in, until its text changes: its border in the accent, and the rings drawAttentionRings() draws
	void setCallsForAttention(bool value);
	bool callsForAttention() const { return asksForAttention; }
	/// Two rings ripple out from it once, then a ring breathes around it. Its owner draws them over the screen, as a
	/// list would cut them
	void drawAttentionRings(const WzRect &rect);
	bool editing() const;
	void startEditing();
	void activate() override;
	bool handleKey(MenuKey key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	void initialize(const WzString &placeholder, int maxLength);
	std::shared_ptr<W_EDITBOX> editBox;
	nonstd::optional<MenuIcon> icon;
	OnCommit onCommit;
	std::function<void ()> onEscape;
	MenuText placeholderText{MenuFont::Body};
	bool locked = false;
	bool clearsOnCommit = false;
	uint32_t skinGeneration = UINT32_MAX;
	bool asksForAttention = false;
	WzString attentionText;                   ///< the text when it started asking (a change ends it)
	nonstd::optional<uint32_t> attentionStart; ///< when it was first drawn asking
};

/// A text field over several lines (ex. a note): the text wraps at the field's width, Enter types a new line, and
/// Ctrl+Enter commits. It's \p lines high, and scrolls to keep the cursor in view
class LobbyTextArea : public MenuControl
{
public:
	typedef std::function<void (LobbyTextArea &, const WzString &text)> OnCommit;
	static std::shared_ptr<LobbyTextArea> make(const WzString &placeholder, int maxLength, int lines);
	WzString getText() const;
	/// Sets the text, unless someone is typing in it
	void setText(const WzString &text);
	/// Ctrl+Enter
	void setOnCommit(const OnCommit &handler) { onCommit = handler; }
	/// Called when Esc ends its editing
	void setOnEscape(const std::function<void ()> &handler) { onEscape = handler; }
	bool editing() const;
	void startEditing();
	void activate() override;
	bool handleKey(MenuKey key) override;
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	struct Line
	{
		int start = 0;   ///< in characters
		int length = 0;  ///< not counting the space or new line it broke at
	};
	void initialize(const WzString &placeholder, int maxLength, int lines);
	/// Wraps the text at \p width (again only when the text, width or skin changed)
	void layOut(int width);
	size_t lineOf(int position) const;
	int xOf(const Line &line, int position) const;
	int positionAt(const Line &line, int x) const;
	void moveVertically(int direction);
	int padX() const;
	int padY() const;
	int lineHeight() const;

	std::shared_ptr<W_EDITBOX> editBox;
	OnCommit onCommit;
	std::function<void ()> onEscape;
	MenuText placeholderText{MenuFont::Body};
	std::vector<Line> lines;
	std::vector<std::unique_ptr<MenuText>> lineTexts;
	WzString laidOutText;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
	int visibleLines = 3;
	int firstLine = 0;
};

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYWIDGETS_H__
