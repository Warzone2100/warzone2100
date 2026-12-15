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

#include "lobbywidgets.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/widget/editbox.h"

#include "src/frend.h"
#include "src/identitymarks.h"
#include "src/init.h"
#include "src/intimage.h"
#include "src/titleui/menu/menulayout.h"
#include "src/titleui/profile/profilewidgets.h"
#include "src/vectorimageloader.h"

#include <algorithm>
#include <cmath>

WzRect lobbyScreenRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

int lobbyScaled(const MenuSkin &skin, int value)
{
	return static_cast<int>(static_cast<float>(value) * skin.metrics().scale + 0.5f);
}

static int scaled(const MenuSkin &skin, int value)
{
	return lobbyScaled(skin, value);
}

// MARK: - Drawing

void lobbyDrawTeamBadge(MenuSkin &skin, MenuText &letter, const WzRect &rect, int team, bool lit)
{
	if (team < 0)
	{
		return;
	}
	if (skin.id() == MenuSkinId::Classic)
	{
		// (at the image's own size, as the flag beside it: the shield is small within it)
		const float scale = skin.metrics().scale;
		const Vector2f drawn(static_cast<float>(iV_GetImageWidth(FrontImages, IMAGE_TEAM0)) * scale, static_cast<float>(iV_GetImageHeight(FrontImages, IMAGE_TEAM0)) * scale);
		iV_DrawImageFileAnisotropic(FrontImages, IMAGE_TEAM0 + team, rect.x() + static_cast<int>((static_cast<float>(rect.width()) - drawn.x) / 2), rect.y() + static_cast<int>((static_cast<float>(rect.height()) - drawn.y) / 2), drawn);
		return;
	}
	const MenuColors &c = skin.colors();
	UiBoxStyle box = skin.shape(MenuShapeKind::Button, static_cast<float>(rect.width()), static_cast<float>(rect.height()));
	box.fill = lit ? c.well : menuWithAlpha(c.well, 140);
	box.border = lit ? c.text2 : c.divider;
	box.borderWidth = skin.metrics().borderWidth;
	pie_DrawRoundedBox(static_cast<float>(rect.x()), static_cast<float>(rect.y()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), box);
	letter.setText(lobbyTeamName(team));
	letter.drawCentered(skin, rect, c.text);
}

void lobbyDrawFlag(MenuSkin &skin, const WzRect &rect, int colour, FactionID faction)
{
	if (colour < 0)
	{
		return;
	}
	const PIELIGHT tint = pal_GetTeamColour(colour);
	if (skin.id() == MenuSkinId::Classic)
	{
		// (at the image's own size, scaled with the interface)
		const float scale = skin.metrics().scale;
		const Vector2f size(static_cast<float>(iV_GetImageWidth(FrontImages, IMAGE_PLAYERN)) * scale, static_cast<float>(iV_GetImageHeight(FrontImages, IMAGE_PLAYERN)) * scale);
		const int x = rect.x() + static_cast<int>((static_cast<float>(rect.width()) - size.x) / 2);
		const int y = rect.y() + static_cast<int>((static_cast<float>(rect.height()) - size.y) / 2);
		iV_DrawImageFileAnisotropic(FrontImages, IMAGE_PLAYERN, x, y, size);
		iV_DrawImageFileAnisotropicTint(FrontImages, IMAGE_PLAYERN_TC, x, y, size, tint);
		if (faction != FACTION_NORMAL)
		{
			iV_DrawImageFileAnisotropic(FrontImages, IMAGE_FACTION_NORMAL + static_cast<int>(faction), x - static_cast<int>(3 * scale), y - static_cast<int>(6 * scale), Vector2f(11, 9) * scale);
		}
		return;
	}
	lobbyDrawColourFlag(rect, tint);
}

void lobbyDrawColourFlag(const WzRect &rect, PIELIGHT colour)
{
	// The images' shape: a little taller than wide
	constexpr float ASPECT = 17.f / 22.f;
	float height = static_cast<float>(rect.height());
	float width = height * ASPECT;
	if (width > static_cast<float>(rect.width()))
	{
		width = static_cast<float>(rect.width());
		height = width / ASPECT;
	}
	if (width < 1.f || height < 1.f)
	{
		return;
	}
	const float x = std::floor(static_cast<float>(rect.x()) + (static_cast<float>(rect.width()) - width) / 2.f);
	const float y = std::floor(static_cast<float>(rect.y()) + (static_cast<float>(rect.height()) - height) / 2.f);
	// The cloth in the color, then the pole, shading and edge over it in their own colors
	drawGameVectorImage("images/menu/player-flag.svg", x, y, width, height, colour);
	drawTrustedGameVectorImage("images/menu/player-flag-shade.svg", x, y, width, height, menuWithAlpha(WZCOL_WHITE, colour.byte.a));
}

static PIELIGHT rankColour(uint8_t rank)
{
	switch (rank)
	{
	case 1: return pal_RGBA(0xf5, 0xc5, 0x42, 255); // gold
	case 2: return pal_RGBA(0xc8, 0xd0, 0xda, 255); // silver
	default: return pal_RGBA(0xd0, 0x8a, 0x4e, 255); // bronze
	}
}

void lobbyDrawStars(MenuSkin &skin, const WzRect &rect, const LobbySlotView &row)
{
	if (!row.showsStars)
	{
		return;
	}
	if (skin.id() == MenuSkinId::Classic)
	{
		const int x = rect.x() + (rect.width() - 22) / 2;
		const int y = rect.y() + (rect.height() - 34) / 2;
		if (row.rookie)
		{
			iV_DrawImage(FrontImages, IMAGE_MEDAL_DUMMY, x + 4, y + 10);
			return;
		}
		constexpr int starImgs[4] = {0, IMAGE_MULTIRANK1, IMAGE_MULTIRANK2, IMAGE_MULTIRANK3};
		for (size_t i = 0; i < row.stars.size(); ++i)
		{
			if (row.stars[i] >= 1 && row.stars[i] <= 3)
			{
				iV_DrawImage(FrontImages, starImgs[row.stars[i]], x + 4, y + static_cast<int>(i) * 10);
			}
		}
		constexpr int medalImgs[4] = {0, IMAGE_MEDAL_GOLD, IMAGE_MEDAL_SILVER, IMAGE_MEDAL_BRONZE};
		if (row.medal >= 1 && row.medal <= 3)
		{
			iV_DrawImage(FrontImages, medalImgs[row.medal], x + 16, y + 8);
		}
		return;
	}
	if (row.rookie)
	{
		const int size = std::min(rect.width(), skin.metrics().iconSize);
		skin.drawIcon(MenuIcon::Sprout, WzRect(rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().good);
		return;
	}
	// three stars stacked (kills, games, wins), a dot where one isn't earned, and the medal beside them
	const int star = std::max(6, rect.height() / 4);
	const int column = row.medal ? rect.x() + (rect.width() - star * 2) / 2 : rect.x() + (rect.width() - star) / 2;
	const int top = rect.y() + (rect.height() - star * 3) / 2;
	for (size_t i = 0; i < row.stars.size(); ++i)
	{
		const WzRect r(column, top + static_cast<int>(i) * star, star, star);
		if (row.stars[i] >= 1 && row.stars[i] <= 3)
		{
			skin.drawIcon(MenuIcon::StarFilled, r, rankColour(row.stars[i]));
		}
		else
		{
			const float d = std::max(1.5f, static_cast<float>(star) / 6.f);
			const float cx = static_cast<float>(r.x()) + static_cast<float>(star) / 2.f;
			const float cy = static_cast<float>(r.y()) + static_cast<float>(star) / 2.f;
			pie_DrawRoundedBox(cx - d, cy - d, cx + d, cy + d, menuWithAlpha(skin.colors().label, 140), d);
		}
	}
	if (row.medal >= 1 && row.medal <= 3)
	{
		// (larger than a star, beside the three)
		const int size = star * 8 / 5;
		profileDrawRankMedal(skin, WzRect(column + star - star / 5, rect.y() + (rect.height() - size) / 2, size, size), row.medal);
	}
}

void lobbyDrawEmptyBox(MenuSkin &skin, const WzRect &rect)
{
	const int size = std::min(rect.width(), rect.height());
	const WzRect box(rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, size);
	if (skin.id() == MenuSkinId::Classic)
	{
		return; // (its checkbox image read as a box to tick)
	}
	UiBoxStyle style = skin.shape(MenuShapeKind::Button, static_cast<float>(size), static_cast<float>(size));
	style.fill = pal_RGBA(0, 0, 0, 0);
	style.border = skin.colors().divider;
	style.borderWidth = skin.metrics().borderWidth;
	pie_DrawRoundedBox(static_cast<float>(box.x()), static_cast<float>(box.y()), static_cast<float>(box.right()), static_cast<float>(box.bottom()), style);
}

WzString lobbyShortDuration(uint32_t until)
{
	const int32_t left = static_cast<int32_t>(until - realTime);
	if (left <= 0)
	{
		return WzString();
	}
	const int seconds = (left + 999) / 1000;
	if (seconds >= 60)
	{
		// TRANSLATORS: minutes, short (as in "Back 4m")
		return WzString::fromUtf8(astringf(_("%dm"), (seconds + 59) / 60));
	}
	// TRANSLATORS: seconds, short (as in "Back 45s")
	return WzString::fromUtf8(astringf(_("%ds"), seconds));
}

// MARK: - The number button

/// A row's number: moves the player (or ends the move) when it may
class LobbyNumberButton : public MenuControl
{
public:
	MenuText text{MenuFont::SmallBold};
	bool lit = false;

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		MenuState state = menuState();
		state.selected = lit;
		if (!disabled && (state.hover || state.pressed || lit))
		{
			skin.drawButton(rect, MenuButtonKind::Ghost, state);
		}
		text.drawCentered(skin, rect, disabled ? skin.colors().text2 : (lit ? skin.colors().accentText : skin.colors().text));
		drawFocus(rect);
	}
};

/// The mark, the name and the rank (the player card), a team badge or a color flag: drawn by the row, with the
/// hover (under them) and the focus ring
class LobbyCardButton : public MenuControl
{
public:
	void display(int xOffset, int yOffset) override
	{
		drawFocus(lobbyScreenRect(*this, xOffset, yOffset));
	}
	MenuShapeKind focusShape() const override { return MenuShapeKind::Button; }
	/// Its hover as a button's, for the row to draw under the mark and the name
	MenuState hoverState() const
	{
		MenuState state;
		state.hover = !disabled && hover;
		state.pressed = !disabled && pressed;
		return state;
	}
};

// MARK: - LobbyRow

std::shared_ptr<LobbyRow> LobbyRow::make(const LobbyRowActions &actions)
{
	auto row = std::make_shared<LobbyRow>();
	row->initialize(actions);
	return row;
}

int LobbyRow::heightFor(bool spectator)
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (skin.size() == MenuSize::Compact)
	{
		return m.rowHeightOneLine;
	}
	return spectator ? m.rowHeightOneLine + scaled(skin, 4) : m.rowHeight - scaled(skin, 4);
}

void LobbyRow::initialize(const LobbyRowActions &newActions)
{
	actions = newActions;
	std::weak_ptr<LobbyRow> weakSelf = std::static_pointer_cast<LobbyRow>(shared_from_this());
	auto slotOf = [weakSelf]() -> nonstd::optional<uint32_t> {
		auto self = weakSelf.lock();
		if (!self || !self->hasView)
		{
			return nonstd::nullopt;
		}
		return self->view.slot;
	};

	auto number = std::make_shared<LobbyNumberButton>();
	numberButton = number;
	attach(numberButton);
	numberButton->setOnClick([weakSelf, slotOf](MenuControl &) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (self && slot.has_value() && self->actions.numberClicked)
		{
			self->actions.numberClicked(slot.value());
		}
	});

	readyButton = MenuButton::make(WzString::fromUtf8(_("Ready")), MenuButtonKind::Secondary, MenuIcon::Check);
	attach(readyButton);
	readyButton->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->actions.toggleReady)
		{
			self->actions.toggleReady();
		}
	});

	statusButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::ChevronDown);
	statusButton->setTip(_("Your status"));
	attach(statusButton);
	statusButton->setOnClick([weakSelf](MenuControl &button) {
		auto self = weakSelf.lock();
		if (self && self->actions.openStatusMenu)
		{
			self->actions.openStatusMenu(button);
		}
	});

	pickButton = MenuChip::make(WzString(), false);
	pickButton->setOpensMenu(true);
	attach(pickButton);
	pickButton->setOnClick([weakSelf, slotOf](MenuControl &button) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (!self || !slot.has_value())
		{
			return;
		}
		if (self->view.kind == LobbySlotKind::AI && self->view.canChangeDifficulty && self->actions.openDifficultyMenu)
		{
			self->actions.openDifficultyMenu(slot.value(), button);
		}
		else if (self->actions.openSeatMenu)
		{
			self->actions.openSeatMenu(slot.value(), button);
		}
	});

	moveButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Swap);
	attach(moveButton);
	moveButton->setOnClick([weakSelf, slotOf](MenuControl &) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (!self || !slot.has_value())
		{
			return;
		}
		if (self->context.moving.has_value() && self->context.moving.value() == slot.value())
		{
			if (self->actions.numberClicked)
			{
				self->actions.numberClicked(slot.value()); // ends the move
			}
		}
		else if (self->view.spectator && self->view.kind == LobbySlotKind::Human)
		{
			if (self->actions.askToPlay)
			{
				self->actions.askToPlay(slot.value());
			}
		}
		else if (self->actions.moveHere)
		{
			self->actions.moveHere(slot.value());
		}
	});

	cardButton = std::make_shared<LobbyCardButton>();
	attach(cardButton);
	cardButton->setOnClick([weakSelf, slotOf](MenuControl &button) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (!self || !slot.has_value())
		{
			return;
		}
		if (self->view.kind == LobbySlotKind::AI)
		{
			if (self->actions.openSeatMenu)
			{
				self->actions.openSeatMenu(slot.value(), button);
			}
		}
		else if (self->actions.openCard)
		{
			self->actions.openCard(slot.value(), button);
		}
	});

	teamButton = std::make_shared<LobbyCardButton>();
	teamButton->setTip(_("Team"));
	attach(teamButton);
	teamButton->setOnClick([weakSelf, slotOf](MenuControl &button) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (self && slot.has_value() && self->actions.openTeamPicker)
		{
			self->actions.openTeamPicker(slot.value(), button);
		}
	});

	flagButton = std::make_shared<LobbyCardButton>();
	flagButton->setTip(_("Color"));
	attach(flagButton);
	flagButton->setOnClick([weakSelf, slotOf](MenuControl &button) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (self && slot.has_value() && self->actions.openColourPicker)
		{
			self->actions.openColourPicker(slot.value(), button);
		}
	});

	moreButton = MenuButton::make(WzString(), MenuButtonKind::Ghost, MenuIcon::More);
	moreButton->setTip(_("More"));
	attach(moreButton);
	moreButton->setOnClick([weakSelf, slotOf](MenuControl &button) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (self && slot.has_value() && self->actions.openMenu)
		{
			self->actions.openMenu(slot.value(), button);
		}
	});

	closeButton = MenuButton::make(WzString(), MenuButtonKind::Ghost, MenuIcon::Close);
	closeButton->setTip(_("Close this seat"));
	attach(closeButton);
	closeButton->setOnClick([weakSelf, slotOf](MenuControl &) {
		auto self = weakSelf.lock();
		auto slot = slotOf();
		if (self && slot.has_value() && self->actions.closeSeat)
		{
			self->actions.closeSeat(slot.value());
		}
	});

	for (const auto &child : {readyButton, statusButton, moveButton, moreButton, closeButton})
	{
		child->hide();
	}
	pickButton->hide();
}

/// The ⋯ menu has something to offer for the row
static bool rowHasMenu(const LobbySlotView &row)
{
	if (row.kind == LobbySlotKind::Human)
	{
		return !row.you || row.canChangeTeam || row.canChangeColour || row.canChangeFaction || row.canMoveToSpectators
			|| row.canMoveToPlayers || !row.moveTargets.empty();
	}
	if (row.kind == LobbySlotKind::AI)
	{
		return row.canChangeTeam || row.canChangeColour || row.canChangeFaction || row.canChangeAI || !row.moveTargets.empty();
	}
	return false;
}

void LobbyRow::update(const LobbySlotView &newView, const LobbyRowContext &newContext)
{
	const bool presenceTicks = newView.presenceUntil != 0 && realTime - presenceShownAt >= 1000;
	if (hasView && newView == view && newContext.moving == context.moving && newContext.movingTarget == context.movingTarget
		&& newContext.compact == context.compact && newContext.startFromFooter == context.startFromFooter && !presenceTicks && skinGeneration == currentMenuSkin().generation())
	{
		return;
	}
	view = newView;
	context = newContext;
	hasView = true;
	presenceShownAt = realTime;

	auto number = std::static_pointer_cast<LobbyNumberButton>(numberButton);
	number->text.setText(view.spectator ? WzString() : WzString::number(view.number));
	const bool movingThis = context.moving.has_value() && context.moving.value() == view.slot;
	number->lit = movingThis;
	number->setDisabled(!(view.canMoveSlot && !view.moveTargets.empty()) && !movingThis);
	if (view.canMoveSlot && !view.moveTargets.empty())
	{
		number->setTip(movingThis ? _("Cancel the move") : _("Move to another start position"));
	}
	else
	{
		number->setTip("");
	}

	// Your alias for them in place of their name, and their name on the second line
	const WzString &shownName = view.alias.isEmpty() ? view.name : view.alias;
	nameText.setText(shownName);
	nameTextSmall.setText(view.kind == LobbySlotKind::Human ? shownName : WzString());
	if (view.host)
	{
		badgeText.setText(WzString::fromUtf8(view.spectator ? _("Spectator host") : _("Host")));
		badgeTone = MenuTone::Accent;
	}
	else if (view.admin)
	{
		badgeText.setText(WzString::fromUtf8(_("Admin")));
		badgeTone = MenuTone::Gold;
	}
	else
	{
		badgeText.setText(WzString());
	}
	chatTagText.setText(view.quickChatOnly ? WzString::fromUtf8(_("Quick Chat only")) : WzString());

	WzString detail = view.detail;
	if (!view.codename.isEmpty())
	{
		detail = WzString::fromUtf8(astringf(_("Others see you as %s"), view.codename.toUtf8().c_str()));
	}
	else if (!view.alias.isEmpty() && view.alias != view.name)
	{
		detail = WzString::fromUtf8(detail.isEmpty()
			? astringf(_("as %s"), view.name.toUtf8().c_str())
			: astringf(_("as %s · %s"), view.name.toUtf8().c_str(), detail.toUtf8().c_str()));
	}
	detailText.setText(context.compact ? WzString() : detail);

	// The state at the right, for rows without a button there
	const bool yourReady = view.you && view.kind == LobbySlotKind::Human && view.canToggleReady && !view.spectator
		&& !context.startFromFooter;
	MenuSkin &skin = currentMenuSkin();
	stateText.setText(WzString());
	stateIcon = nonstd::nullopt;
	stateColour = skin.colors().text2;
	if (view.kind == LobbySlotKind::Human && view.presence != LobbyPresence::None)
	{
		const WzString left = (view.presenceUntil != 0) ? lobbyShortDuration(view.presenceUntil) : WzString();
		if (view.presence == LobbyPresence::Away)
		{
			stateIcon = MenuIcon::Moon;
			// TRANSLATORS: %s is a short time, ex. "4m" or "45s"
			stateText.setText(left.isEmpty() ? WzString::fromUtf8(_("Away")) : WzString::fromUtf8(astringf(_("Back in %s"), left.toUtf8().c_str())));
		}
		else
		{
			stateIcon = MenuIcon::Clock;
			// TRANSLATORS: %s is a short time, ex. "4m" or "45s"
			stateText.setText(left.isEmpty() ? WzString::fromUtf8(_("BRB")) : WzString::fromUtf8(astringf(_("Back in %s"), left.toUtf8().c_str())));
		}
		stateColour = skin.colors().gold;
	}
	else if (view.kind == LobbySlotKind::Human && view.ready && view.showsReady && !(yourReady && !context.moving.has_value()))
	{
		stateIcon = MenuIcon::Check;
		stateText.setText(context.compact ? WzString() : WzString::fromUtf8(_("Ready")));
		stateColour = skin.colors().good;
	}
	else if (view.kind == LobbySlotKind::Human && view.lagging)
	{
		stateIcon = MenuIcon::Warning;
		stateText.setText(context.compact ? WzString() : WzString::fromUtf8(_("No reply")));
		stateColour = skin.colors().bad;
	}
	else if (view.kind == LobbySlotKind::AI)
	{
		stateText.setText(lobbyDifficultyName(view.difficulty));
		stateColour = skin.colors().text2;
	}

	// Buttons (bright on your own row, like your name)
	for (const auto &button : {readyButton, statusButton, moveButton})
	{
		button->setStrongText(view.you);
	}
	readyButton->show(yourReady && !context.moving.has_value());
	if (yourReady)
	{
		readyButton->setSelected(view.ready);
		readyButton->setIcon(view.ready ? nonstd::optional<MenuIcon>(MenuIcon::Check) : nonstd::nullopt);
		readyButton->setLabel(WzString::fromUtf8(_("Ready")));
		// Ready waits while players can't check it (ex. alone, or all on one team), but taking it back never waits
		const bool waits = !view.readyCheckable && !view.ready;
		readyButton->setDisabled(waits);
		readyButton->setPulsing(view.readyNeeded);
		if (waits)
		{
			readyButton->setTip(_("Ready opens once the game can start"));
		}
		else
		{
			readyButton->setTip(view.ready ? _("Click to take back Ready") : _("Click when you're ready to play"));
		}
	}
	// Your status (Be right back, Away), beside your Ready
	statusButton->show(view.canSetPresence && !context.moving.has_value());
	statusButton->setSelected(view.presence != LobbyPresence::None);

	// The host picks who plays in an empty slot from its menu, which also offers the move
	const bool seatPicker = (view.kind == LobbySlotKind::Open || view.kind == LobbySlotKind::Closed) && view.canChangeAI;
	bool showMove = false;
	if (movingThis)
	{
		moveButton->setLabel(WzString::fromUtf8(_("Cancel")));
		moveButton->setIcon(MenuIcon::Close);
		showMove = true;
	}
	else if (context.moving.has_value() && context.movingTarget)
	{
		moveButton->setLabel(WzString::fromUtf8((view.kind == LobbySlotKind::Open) ? _("Move here") : _("Swap here")));
		moveButton->setIcon(MenuIcon::Swap);
		showMove = true;
	}
	else if (!context.moving.has_value() && view.youCanMoveHere && !seatPicker)
	{
		moveButton->setLabel(WzString::fromUtf8(_("Move here")));
		moveButton->setIcon(MenuIcon::Swap);
		showMove = true;
	}
	else if (!context.moving.has_value() && view.spectator && view.kind == LobbySlotKind::Human && !view.you && view.canMoveToPlayers)
	{
		moveButton->setLabel(WzString::fromUtf8(_("Ask to play")));
		moveButton->setIcon(MenuIcon::Swap);
		showMove = true;
	}
	moveButton->show(showMove);

	bool showPick = false;
	if (!showMove && !context.moving.has_value())
	{
		if (view.kind == LobbySlotKind::AI && view.canChangeDifficulty)
		{
			pickButton->setLabel(lobbyDifficultyName(view.difficulty));
			pickButton->setTip(_("Difficulty"));
			showPick = true;
		}
		else if (seatPicker)
		{
			pickButton->setLabel(view.kind == LobbySlotKind::Closed ? WzString::fromUtf8(_("Closed")) : (view.spectator ? WzString::fromUtf8(_("Spectators")) : WzString::fromUtf8(_("Open"))));
			pickButton->setTip(_("Open the slot, close it, or add an AI"));
			showPick = true;
		}
	}
	pickButton->show(showPick);
	if (showPick && view.kind == LobbySlotKind::AI)
	{
		stateText.setText(WzString());
	}

	moreButton->show(rowHasMenu(view) && !context.moving.has_value());
	closeButton->show(view.kind == LobbySlotKind::SpectatorSeat && view.canCloseSeat && !context.moving.has_value());

	layOut();
}

int LobbyRow::markLeft() const
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const bool compact = skin.size() == MenuSize::Compact;
	const int pad = m.rowPadX * 3 / 4;
	// (past the line, with room for the mark's notches)
	if (view.spectator)
	{
		return pad + scaled(skin, 24) + m.gap + m.gap / 2;
	}
	const int number = scaled(skin, compact ? 20 : 24);
	const int team = scaled(skin, 24);
	const int flag = scaled(skin, 24);
	return pad + number + m.gap / 2 + team + m.gap / 2 + flag + m.gap + m.gap / 2;
}

WzRect LobbyRow::starsRect(int textRight) const
{
	if (!view.showsStars || view.kind == LobbySlotKind::AI)
	{
		return WzRect();
	}
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const bool compact = skin.size() == MenuSize::Compact;
	// A column after the name, at the same place in every row: left of the room the controls at the right
	// usually take (a row whose controls take more puts it left of them)
	const int pad = m.rowPadX * 3 / 4;
	const int controls = std::min(m.chipHeight, height() - 4) + m.gap / 2 + scaled(skin, compact ? 84 : 112) + m.gap / 2;
	const int w = scaled(skin, compact ? 16 : 24);
	const int right = std::min(textRight, width() - pad - controls);
	if (right - w - m.gap - textLeft() < scaled(skin, 40))
	{
		return WzRect(); // (the name comes first: the player card still has them)
	}
	return WzRect(right - w, 3, w, height() - 6);
}

int LobbyRow::controlsLeft() const
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX * 3 / 4;
	int left = width() - pad;
	for (const auto &button : std::initializer_list<std::shared_ptr<WIDGET>>{readyButton, statusButton, moveButton, pickButton, moreButton, closeButton})
	{
		if (button->visible())
		{
			left = std::min(left, button->x() - m.gap / 2);
		}
	}
	if (!view.spectator && !moreButton->visible())
	{
		left = std::min(left, width() - pad - std::min(m.chipHeight, height() - 4) - m.gap / 2);
	}
	return left;
}

int LobbyRow::stateWidth() const
{
	if (stateText.empty() && !stateIcon.has_value())
	{
		return 0;
	}
	MenuSkin &skin = currentMenuSkin();
	const int textW = stateText.empty() ? 0 : const_cast<MenuText &>(stateText).naturalWidth(skin);
	const int iconW = stateIcon.has_value() ? skin.metrics().smallIconSize : 0;
	return textW + iconW + ((textW > 0 && iconW > 0) ? skin.metrics().gap / 2 : 0);
}

int LobbyRow::nameRight() const
{
	const int gap = currentMenuSkin().metrics().gap;
	int right = controlsLeft();
	const int state = stateWidth();
	if (state > 0)
	{
		right -= state + gap;
	}
	const WzRect stars = starsRect(right);
	return stars.width() > 0 ? stars.x() - gap : right;
}

int LobbyRow::markSize() const
{
	const MenuSkin &skin = currentMenuSkin();
	// (larger than its column: the notches around it reach into the gaps)
	return std::min(height() - 4, scaled(skin, 38));
}

int LobbyRow::textLeft() const
{
	const MenuSkin &skin = currentMenuSkin();
	return markLeft() + scaled(skin, 32) + skin.metrics().gap * 2 / 3;
}

void LobbyRow::layOut()
{
	if (!hasView)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	const int h = height();
	const int pad = m.rowPadX * 3 / 4;
	const bool compact = skin.size() == MenuSize::Compact;

	const int numberW = scaled(skin, compact ? 20 : 24);
	numberButton->setGeometry(pad, (h - m.chipHeight) / 2, numberW, m.chipHeight);
	numberButton->show(!view.spectator);

	const int controlH = std::min(m.chipHeight, h - 4);
	int right = width() - pad;
	if (moreButton->visible())
	{
		moreButton->setGeometry(right - controlH, (h - controlH) / 2, controlH, controlH);
		right -= controlH + m.gap / 2;
	}
	else if (!view.spectator)
	{
		right -= controlH + m.gap / 2; // keep the column, so the buttons line up
	}
	if (closeButton->visible())
	{
		closeButton->setGeometry(right - controlH, (h - controlH) / 2, controlH, controlH);
		right -= controlH + m.gap / 2;
	}
	if (statusButton->visible())
	{
		statusButton->setGeometry(right - controlH, (h - controlH) / 2, controlH, controlH);
		right -= controlH + m.gap / 3;
	}
	for (const auto &button : std::initializer_list<std::shared_ptr<WIDGET>>{readyButton, moveButton, pickButton})
	{
		if (button->visible())
		{
			const int w = std::min(button->idealWidth(), std::max(controlH, width() / 3));
			button->setGeometry(right - w, (h - controlH) / 2, w, controlH);
			right -= w + m.gap / 2;
		}
	}
	// (nearly the row's height, so a hover holds the whole mark)
	const int buttonH = std::max(0, h - 2 * std::max(2, scaled(skin, 2)));
	// the mark, the name and the rank after it, up to the buttons (a bot's chip and name, for its seat menu)
	const bool idle = !context.moving.has_value();
	const bool playerCard = view.kind == LobbySlotKind::Human && view.showsMark && actions.openCard;
	const bool botSeat = view.kind == LobbySlotKind::AI && view.canChangeAI && actions.openSeatMenu;
	const bool card = idle && (playerCard || botSeat);
	cardButton->show(card);
	if (card)
	{
		cardButton->setTip(botSeat ? _("Change AI") : _("Player card"));
		const int left = markLeft() - m.gap / 2;
		int cardRight = std::min(nameRight() + m.gap / 2, left + nameReach());
		int textRight = controlsLeft();
		if (stateWidth() > 0)
		{
			textRight -= stateWidth() + m.gap;
		}
		const WzRect stars = starsRect(textRight);
		if (stars.width() > 0)
		{
			cardRight = stars.right() + m.gap / 2;
		}
		cardButton->setGeometry(left, (h - buttonH) / 2, std::max(0, cardRight - left), buttonH);
	}
	// the team badge and the color flag, where you may change them
	const int teamX = pad + numberW + m.gap / 2;
	const int boxW = scaled(skin, 24);
	const int margin = m.gap / 4; // (around the badge or flag, inside the gap between them)
	const bool team = idle && !view.spectator && view.canChangeTeam && view.team >= 0 && actions.openTeamPicker;
	teamButton->show(team);
	if (team)
	{
		teamButton->setGeometry(teamX - margin, (h - buttonH) / 2, boxW + 2 * margin, buttonH);
	}
	const bool flag = idle && !view.spectator && view.canChangeColour && view.colour >= 0 && actions.openColourPicker;
	flagButton->show(flag);
	if (flag)
	{
		flagButton->setGeometry(teamX + boxW + m.gap / 2 - margin, (h - buttonH) / 2, boxW + 2 * margin, buttonH);
	}
}

int LobbyRow::nameReach() const
{
	MenuSkin &skin = currentMenuSkin();
	const int name = const_cast<MenuText &>(nameText).naturalWidth(skin);
	const int detail = detailText.empty() ? 0 : const_cast<MenuText &>(detailText).naturalWidth(skin);
	return textLeft() - markLeft() + std::max(name, detail) + skin.metrics().gap;
}

void LobbyRow::geometryChanged()
{
	layOut();
}

void LobbyRow::run(W_CONTEXT *)
{
	if (hasView && skinGeneration != currentMenuSkin().generation())
	{
		update(view, context);
		layOut();
	}
}

int32_t LobbyRow::idealHeight()
{
	return heightFor(view.spectator);
}

std::string LobbyRow::getTip()
{
	if (!hasView)
	{
		return std::string();
	}
	if (view.kind == LobbySlotKind::AI)
	{
		return lobbyAIName(view.ai).toUtf8();
	}
	if (view.kind == LobbySlotKind::Human && (nameShrunk ? nameTextSmall.truncated() : nameText.truncated()))
	{
		return view.name.toUtf8();
	}
	return std::string();
}

void LobbyRow::display(int xOffset, int yOffset)
{
	if (!hasView)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	const bool compact = skin.size() == MenuSize::Compact;
	const bool movingThis = context.moving.has_value() && context.moving.value() == view.slot;

	MenuState state;
	state.selected = view.you || movingThis;
	state.hover = context.moving.has_value() && context.movingTarget;
	skin.drawCard(rect, state);
	for (const auto &button : {cardButton, teamButton, flagButton})
	{
		// The player info, a team badge or a flag under the pointer: a hovered button's look, under them
		const MenuState buttonState = static_cast<const LobbyCardButton &>(*button).hoverState();
		if (button->visible() && (buttonState.hover || buttonState.pressed))
		{
			skin.drawButton(WzRect(rect.x() + button->x(), rect.y() + button->y(), button->width(), button->height()), MenuButtonKind::Secondary, buttonState);
		}
	}

	const int pad = m.rowPadX * 3 / 4;
	const int midY = rect.y() + rect.height() / 2;
	const bool empty = view.kind == LobbySlotKind::Open || view.kind == LobbySlotKind::Closed || view.kind == LobbySlotKind::SpectatorSeat;
	int x = rect.x() + pad;
	const int iconBox = std::min(rect.height() - 8, scaled(skin, 24));

	if (view.spectator)
	{
		const int eye = m.smallIconSize;
		skin.drawIcon(MenuIcon::Eye, WzRect(x + (scaled(skin, 24) - eye) / 2, midY - eye / 2, eye, eye), c.text2);
		x += scaled(skin, 24) + m.gap / 2;
		pie_BoxFill(x, midY - iconBox / 2, x + 1, midY + iconBox / 2, c.divider);
	}
	else
	{
		x += scaled(skin, compact ? 20 : 24) + m.gap / 2;
		const WzRect teamRect(x, midY - iconBox / 2, scaled(skin, 24), iconBox);
		if (view.team >= 0)
		{
			lobbyDrawTeamBadge(skin, teamText, WzRect(teamRect.x() + (teamRect.width() - iconBox * 4 / 5) / 2, midY - iconBox * 2 / 5, iconBox * 4 / 5, iconBox * 4 / 5), view.team, view.you);
		}
		x += scaled(skin, 24) + m.gap / 2;
		if (view.colour >= 0)
		{
			lobbyDrawFlag(skin, WzRect(x, midY - iconBox / 2, scaled(skin, 24), iconBox), view.colour, view.faction);
		}
		else if (empty && view.kind != LobbySlotKind::SpectatorSeat)
		{
			lobbyDrawEmptyBox(skin, WzRect(x, midY - iconBox * 3 / 8, scaled(skin, 24), iconBox * 3 / 4));
		}
		x += scaled(skin, 24) + m.gap / 2;
		pie_BoxFill(x, midY - iconBox / 2, x + 1, midY + iconBox / 2, c.divider);
	}
	x = rect.x() + markLeft();

	// The mark (an AI's chip in its place), before the name
	const int markW = scaled(skin, 32);
	const int mark = markSize();
	if (view.kind == LobbySlotKind::AI)
	{
		const int size = m.smallIconSize;
		skin.drawIcon(MenuIcon::Cpu, WzRect(x + (markW - size) / 2, midY - size / 2, size, size), c.text2);
	}
	else if (view.kind == LobbySlotKind::Human && view.showsMark)
	{
		drawIdentityMark(view.markId.empty() ? nullptr : &view.markId, x + (markW - mark) / 2, midY - mark / 2, mark, false);
	}
	x += markW + m.gap * 2 / 3;

	// The right edge of the text: the leftmost button, or the state at the right, or the stars before them
	int textRight = rect.x() + controlsLeft();
	if (!stateText.empty() || stateIcon.has_value())
	{
		const int textW = stateText.empty() ? 0 : stateText.naturalWidth(skin);
		const int iconW = stateIcon.has_value() ? m.smallIconSize : 0;
		const int w = stateWidth();
		const int x0 = textRight - w;
		if (stateIcon.has_value())
		{
			skin.drawIcon(stateIcon.value(), WzRect(x0, midY - iconW / 2, iconW, iconW), stateColour);
		}
		if (textW > 0)
		{
			stateText.drawLeft(skin, WzRect(x0 + w - textW, rect.y(), textW, rect.height()), stateColour);
		}
		textRight = x0 - m.gap;
	}
	const WzRect stars = starsRect(textRight - rect.x());
	if (stars.width() > 0)
	{
		lobbyDrawStars(skin, WzRect(rect.x() + stars.x(), rect.y() + stars.y(), stars.width(), stars.height()), view);
		textRight = rect.x() + stars.x() - m.gap;
	}

	// Name, tags and the second line
	const bool twoLines = !detailText.empty();
	const int nameH = nameText.lineSize(skin);
	const int detailH = twoLines ? detailText.lineSize(skin) : 0;
	const int top = rect.y() + (rect.height() - nameH - detailH) / 2;
	const PIELIGHT nameColour = empty ? c.text2 : (view.lagging ? c.label : (state.selected ? c.text : c.textRegular));
	int tagsW = 0;
	MenuSkin &skinRef = skin;
	const WzSize badgeSize = badgeText.empty() ? WzSize(0, 0) : MenuBadge::sizeFor(badgeText, skinRef);
	const WzSize chatSize = chatTagText.empty() ? WzSize(0, 0) : MenuBadge::sizeFor(chatTagText, skinRef);
	if (badgeSize.width() > 0)
	{
		tagsW += badgeSize.width() + m.gap / 2;
	}
	if (view.mutedForYou)
	{
		tagsW += m.smallIconSize + m.gap / 2;
	}
	// Your alias's tag, before it
	const int detailX = x;
	if (!view.alias.isEmpty())
	{
		const int size = m.smallIconSize;
		skin.drawIcon(MenuIcon::Tag, WzRect(x, top + (nameH - size) / 2, size, size), c.gold);
		x += size + m.gap / 3;
	}
	const int available = std::max(0, textRight - x);
	// The Quick Chat tag gives way to the name (the row's menu says it too)
	const bool chatTag = chatSize.width() > 0 && !compact && nameText.naturalWidth(skin) + tagsW + chatSize.width() + m.gap / 2 <= available;
	if (chatTag)
	{
		tagsW += chatSize.width() + m.gap / 2;
	}
	// A name that doesn't fit is drawn one size smaller. If neither size fits beside the tags, the tags give way to
	// the name when that shows it whole, and otherwise the name is cut
	const int nameNatural = nameText.naturalWidth(skin);
	const int smallNatural = nameTextSmall.empty() ? nameNatural : nameTextSmall.naturalWidth(skin);
	int nameRoom = available - tagsW;
	if (std::min(nameNatural, smallNatural) > nameRoom)
	{
		nameRoom = (smallNatural <= available) ? available : std::max(available / 3, available - tagsW);
	}
	nameShrunk = nameNatural > nameRoom && !nameTextSmall.empty();
	MenuText &name = nameShrunk ? nameTextSmall : nameText;
	const int nameW = std::min(name.naturalWidth(skin), nameRoom);
	name.drawLeft(skin, WzRect(x, top + (nameH - name.lineSize(skin)) / 2, nameW, name.lineSize(skin)), nameColour);
	int tagX = x + nameW + m.gap / 2;
	if (cardButton->visible() && stars.width() <= 0)
	{
		// (clear of the mark and name's hover, when it ends at the name)
		tagX = std::max(tagX, rect.x() + cardButton->x() + cardButton->width() + m.gap / 3);
	}
	const int tagLimit = x + available;
	if (badgeSize.width() > 0 && tagX + badgeSize.width() <= tagLimit)
	{
		MenuBadge::draw(badgeText, badgeTone, WzRect(tagX, top + (nameH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
		tagX += badgeSize.width() + m.gap / 2;
	}
	if (chatTag && tagX + chatSize.width() <= tagLimit)
	{
		MenuBadge::draw(chatTagText, MenuTone::Gold, WzRect(tagX, top + (nameH - chatSize.height()) / 2, chatSize.width(), chatSize.height()), skin);
		tagX += chatSize.width() + m.gap / 2;
	}
	if (view.mutedForYou && tagX + m.smallIconSize <= tagLimit)
	{
		skin.drawIcon(MenuIcon::ChatOff, WzRect(tagX, top + (nameH - m.smallIconSize) / 2, m.smallIconSize, m.smallIconSize), c.label);
	}
	if (twoLines)
	{
		detailText.drawLeft(skin, WzRect(detailX, top + nameH, std::max(0, textRight - detailX), detailH), view.download != 100 ? c.gold : c.text2);
	}
}

std::vector<std::pair<std::string, WzRect>> LobbyRow::parts() const
{
	std::vector<std::pair<std::string, WzRect>> result;
	const std::pair<const char *, std::shared_ptr<WIDGET>> buttons[] = {
		{"number", numberButton}, {"ready", readyButton}, {"status", statusButton}, {"pick", pickButton},
		{"move", moveButton}, {"more", moreButton}, {"close", closeButton}, {"card", cardButton},
		{"team", teamButton}, {"flag", flagButton},
	};
	for (const auto &b : buttons)
	{
		if (b.second->visible())
		{
			result.emplace_back(b.first, b.second->screenGeometry());
		}
	}
	return result;
}

// MARK: - LobbyTextField

static void displayNoBox(WIDGET *, UDWORD, UDWORD)
{
}

// A field that calls for attention
constexpr uint32_t ATTENTION_PING_DELAY_MS = 300;
constexpr uint32_t ATTENTION_PING_GAP_MS = 300;
constexpr uint32_t ATTENTION_PING_MS = 900;
constexpr int ATTENTION_PING_SPREAD = 12; ///< how far out a ring ripples (in the design's pixels)
constexpr uint32_t ATTENTION_BREATH_MS = 2400;
constexpr float ATTENTION_STEADY = 0.6f;  ///< the ring's strength with reduced motion

std::shared_ptr<LobbyTextField> LobbyTextField::make(const WzString &placeholder, nonstd::optional<MenuIcon> icon, int maxLength)
{
	auto field = std::make_shared<LobbyTextField>();
	field->icon = icon;
	field->initialize(placeholder, maxLength);
	return field;
}

void LobbyTextField::initialize(const WzString &placeholder, int maxLength)
{
	editBox = std::make_shared<W_EDITBOX>();
	editBox->pBoxDisplay = displayNoBox;
	placeholderText.setText(placeholder);
	editBox->setMaxStringSize(maxLength);
	attach(editBox);
	std::weak_ptr<LobbyTextField> weakSelf = std::static_pointer_cast<LobbyTextField>(shared_from_this());
	// Swallow the Enter or Esc that ends editing, as the screen runs after its fields and would act on it too
	// (ex. Esc would leave the lobby)
	editBox->setOnReturnHandler([weakSelf](W_EDITBOX &box) {
		inputLoseFocus();
		auto self = weakSelf.lock();
		if (!self || self->locked)
		{
			return;
		}
		const WzString text = box.getString();
		if (self->clearsOnCommit)
		{
			box.setString(WzString());
		}
		if (self->onCommit)
		{
			self->onCommit(*self, text);
		}
	});
	editBox->setOnEscapeHandler([weakSelf](W_EDITBOX &box) {
		inputLoseFocus();
		box.stopEditing();
		auto self = weakSelf.lock();
		if (self && self->onEscape)
		{
			self->onEscape();
		}
	});
	setGeometry(0, 0, idealWidth(), idealHeight());
}

void LobbyTextField::setOnTab(const std::function<void ()> &handler)
{
	editBox->setOnTabHandler([handler](W_EDITBOX &) -> bool {
		if (handler)
		{
			widgScheduleTask(handler);
		}
		return handler != nullptr;
	});
}

WzString LobbyTextField::getText() const
{
	return editBox->getString();
}

void LobbyTextField::setText(const WzString &text)
{
	if (!editBox->isEditing() && editBox->getString() != text)
	{
		editBox->setString(text);
	}
}

void LobbyTextField::setPlaceholder(const WzString &placeholder)
{
	placeholderText.setText(placeholder);
}

void LobbyTextField::setLocked(bool value)
{
	if (locked == value)
	{
		return;
	}
	locked = value;
	if (locked && editBox->isEditing())
	{
		editBox->stopEditing();
	}
	editBox->setState(locked ? WEDBS_DISABLE : 0);
}

void LobbyTextField::setOnCommit(const OnCommit &handler, bool onLeave)
{
	onCommit = handler;
	if (onLeave)
	{
		std::weak_ptr<LobbyTextField> weakSelf = std::static_pointer_cast<LobbyTextField>(shared_from_this());
		editBox->setOnEditingStoppedHandler([weakSelf](W_EDITBOX &box) {
			auto self = weakSelf.lock();
			if (self && !self->locked && self->onCommit)
			{
				self->onCommit(*self, box.getString());
			}
		});
	}
}

void LobbyTextField::setCallsForAttention(bool value)
{
	asksForAttention = value;
	attentionText = editBox->getString();
	attentionStart = nonstd::nullopt;
}

bool LobbyTextField::editing() const
{
	return editBox->isEditing();
}

void LobbyTextField::startEditing()
{
	if (disabled || locked || editBox->isEditing())
	{
		return;
	}
	W_CONTEXT context = W_CONTEXT::ZeroContext();
	context.mx = editBox->screenPosX() + editBox->width();
	context.my = editBox->screenPosY();
	editBox->simulateClick(&context, true);
}

void LobbyTextField::activate()
{
	startEditing();
}

bool LobbyTextField::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		activate();
		return true;
	}
	return false;
}

void LobbyTextField::geometryChanged()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int iconSpace = icon.has_value() ? m.fieldPadX + m.smallIconSize + m.gap / 2 : m.fieldPadX;
	editBox->FontID = skin.font(MenuFont::Body);
	editBox->setGeometry(iconSpace - 4, 0, std::max(0, width() - iconSpace - m.fieldPadX + 8), height());
	skinGeneration = skin.generation();
}

void LobbyTextField::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		geometryChanged();
	}
	editBox->setTextColor(locked ? skin.colors().text2 : skin.colors().text);
	editBox->setCursorColor(skin.colors().accentText);
	if (asksForAttention && editBox->getString() != attentionText)
	{
		asksForAttention = false;
	}
}

void LobbyTextField::drawAttentionRings(const WzRect &rect)
{
	MenuSkin &skin = currentMenuSkin();
	if (menuReduceMotion())
	{
		skin.drawPulseRing(rect, focusShape(), ATTENTION_STEADY);
		return;
	}
	const uint32_t now = wzGetTicks();
	if (!attentionStart.has_value())
	{
		attentionStart = now;
	}
	const uint32_t t = now - attentionStart.value();
	// two rings ripple out once (after the screen has settled), then a slow breath
	for (uint32_t start : {ATTENTION_PING_DELAY_MS, ATTENTION_PING_DELAY_MS + ATTENTION_PING_GAP_MS})
	{
		if (t >= start && t < start + ATTENTION_PING_MS)
		{
			const float p = static_cast<float>(t - start) / static_cast<float>(ATTENTION_PING_MS);
			const float out = 1.f - (1.f - p) * (1.f - p) * (1.f - p);
			skin.drawPulseRing(rect, focusShape(), 0.95f * (1.f - p), out * static_cast<float>(scaled(skin, ATTENTION_PING_SPREAD)));
		}
	}
	const uint32_t breathStart = ATTENTION_PING_DELAY_MS + ATTENTION_PING_GAP_MS + ATTENTION_PING_MS;
	if (t >= breathStart)
	{
		const float phase = static_cast<float>((t - breathStart) % ATTENTION_BREATH_MS) / static_cast<float>(ATTENTION_BREATH_MS);
		skin.drawPulseRing(rect, focusShape(), 0.12f + 0.48f * (0.5f - 0.5f * std::cos(phase * 6.2831853f)));
	}
}

void LobbyTextField::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	MenuState state = menuState();
	state.focused = state.focused || editBox->isEditing();
	state.disabled = state.disabled || locked;
	state.lit = asksForAttention && !state.disabled;
	skin.drawField(rect, state);
	if (icon.has_value())
	{
		const int size = m.smallIconSize;
		skin.drawIcon(icon.value(), WzRect(rect.x() + m.fieldPadX, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().label);
	}
	if (editBox->getString().isEmpty() && !placeholderText.empty())
	{
		// (drawn here, as the edit box doesn't cut a placeholder to its width)
		const int inset = 4;
		placeholderText.drawLeft(skin, WzRect(rect.x() + editBox->x() + inset, rect.y(), std::max(0, editBox->width() - inset * 2), rect.height()), skin.colors().label);
	}
	if (!editBox->isEditing())
	{
		drawFocus(rect);
	}
}

int32_t LobbyTextField::idealWidth()
{
	return currentMenuSkin().metrics().sliderWidth;
}

int32_t LobbyTextField::idealHeight()
{
	return currentMenuSkin().metrics().fieldHeight;
}

// MARK: - Text area

std::shared_ptr<LobbyTextArea> LobbyTextArea::make(const WzString &placeholder, int maxLength, int lines)
{
	auto area = std::make_shared<LobbyTextArea>();
	area->initialize(placeholder, maxLength, lines);
	return area;
}

void LobbyTextArea::initialize(const WzString &placeholder, int maxLength, int lineCount)
{
	visibleLines = std::max(1, lineCount);
	placeholderText.setText(placeholder);
	// (the edit box takes the keys, and this draws its text over several lines)
	editBox = std::make_shared<W_EDITBOX>();
	editBox->pBoxDisplay = displayNoBox;
	editBox->setMaxStringSize(maxLength);
	editBox->setMultiline(true);
	editBox->setTextColor(pal_RGBA(0, 0, 0, 0));
	editBox->setCursorColor(pal_RGBA(0, 0, 0, 0));
	editBox->setTransparentToMouse(true);
	attach(editBox);
	std::weak_ptr<LobbyTextArea> weakSelf = std::static_pointer_cast<LobbyTextArea>(shared_from_this());
	editBox->setOnReturnHandler([weakSelf](W_EDITBOX &box) {
		inputLoseFocus();
		auto self = weakSelf.lock();
		if (self && self->onCommit)
		{
			self->onCommit(*self, box.getString());
		}
	});
	editBox->setOnEscapeHandler([weakSelf](W_EDITBOX &box) {
		inputLoseFocus();
		box.stopEditing();
		auto self = weakSelf.lock();
		if (self && self->onEscape)
		{
			self->onEscape();
		}
	});
	editBox->setOnVerticalMoveHandler([weakSelf](W_EDITBOX &, int direction) {
		if (auto self = weakSelf.lock())
		{
			self->moveVertically(direction);
		}
	});
	setGeometry(0, 0, idealWidth(), idealHeight());
}

WzString LobbyTextArea::getText() const
{
	return editBox->getString();
}

void LobbyTextArea::setText(const WzString &text)
{
	if (!editBox->isEditing() && editBox->getString() != text)
	{
		editBox->setString(text);
	}
}

bool LobbyTextArea::editing() const
{
	return editBox->isEditing();
}

void LobbyTextArea::startEditing()
{
	if (disabled || editBox->isEditing())
	{
		return;
	}
	W_CONTEXT context = W_CONTEXT::ZeroContext();
	context.mx = editBox->screenPosX() + editBox->width();
	context.my = editBox->screenPosY();
	editBox->simulateClick(&context, true);
	editBox->insPos = editBox->getString().length();
}

void LobbyTextArea::activate()
{
	startEditing();
}

bool LobbyTextArea::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		activate();
		return true;
	}
	return false;
}

void LobbyTextArea::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
	if (disabled)
	{
		return;
	}
	startEditing();
	// The cursor where the click was
	layOut(width());
	if (lines.empty())
	{
		return;
	}
	const int localY = psContext->my - screenPosY() - padY();
	const int row = std::max(0, std::min(static_cast<int>(lines.size()) - 1, firstLine + localY / std::max(1, lineHeight())));
	editBox->insPos = positionAt(lines[row], psContext->mx - screenPosX() - padX());
}

int LobbyTextArea::padX() const
{
	return currentMenuSkin().metrics().fieldPadX;
}

int LobbyTextArea::padY() const
{
	return std::max(4, currentMenuSkin().metrics().fieldPadX * 2 / 3);
}

int LobbyTextArea::lineHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	return iV_GetTextLineSize(skin.font(MenuFont::Body)) + 2;
}

void LobbyTextArea::layOut(int width)
{
	MenuSkin &skin = currentMenuSkin();
	const WzString text = editBox->getString();
	const int available = std::max(1, width - 2 * padX());
	if (text == laidOutText && available == laidOutWidth && skin.generation() == laidOutGeneration)
	{
		return;
	}
	laidOutText = text;
	laidOutWidth = available;
	laidOutGeneration = skin.generation();
	const iV_fonts font = skin.font(MenuFont::Body);
	lines.clear();
	const int length = text.length();
	int start = 0;
	while (start <= length)
	{
		// The longest run that fits, broken after a space where there is one
		int end = start;
		int lastSpace = -1;
		while (end < length && text.at(end) != WzUniCodepoint::fromUTF32('\n'))
		{
			if (iV_GetTextWidth(text.substr(start, end - start + 1), font) > static_cast<unsigned>(available))
			{
				break;
			}
			if (text.at(end) == WzUniCodepoint::fromUTF32(' '))
			{
				lastSpace = end;
			}
			++end;
		}
		Line line;
		line.start = start;
		if (end < length && text.at(end) == WzUniCodepoint::fromUTF32('\n'))
		{
			line.length = end - start;
			start = end + 1;
		}
		else if (end >= length)
		{
			line.length = length - start;
			start = length + 1;
		}
		else if (lastSpace >= start)
		{
			line.length = lastSpace - start;
			start = lastSpace + 1;
		}
		else
		{
			line.length = std::max(1, end - start);
			start += line.length;
		}
		lines.push_back(line);
	}
	lineTexts.clear();
	for (const auto &line : lines)
	{
		auto lineText = std::make_unique<MenuText>(MenuFont::Body);
		lineText->setText(text.substr(line.start, line.length));
		lineTexts.push_back(std::move(lineText));
	}
}

size_t LobbyTextArea::lineOf(int position) const
{
	for (size_t i = lines.size(); i-- > 0;)
	{
		if (position >= lines[i].start)
		{
			return i;
		}
	}
	return 0;
}

int LobbyTextArea::xOf(const Line &line, int position) const
{
	const int count = std::max(0, std::min(line.length, position - line.start));
	return static_cast<int>(iV_GetTextWidth(laidOutText.substr(line.start, count), currentMenuSkin().font(MenuFont::Body)));
}

int LobbyTextArea::positionAt(const Line &line, int x) const
{
	int best = line.start;
	int bestDistance = INT32_MAX;
	for (int i = 0; i <= line.length; ++i)
	{
		const int distance = std::abs(xOf(line, line.start + i) - x);
		if (distance < bestDistance)
		{
			bestDistance = distance;
			best = line.start + i;
		}
	}
	return best;
}

void LobbyTextArea::moveVertically(int direction)
{
	layOut(width());
	if (lines.empty())
	{
		return;
	}
	const size_t row = lineOf(editBox->insPos);
	const int target = static_cast<int>(row) + direction;
	if (target < 0)
	{
		editBox->insPos = 0;
		return;
	}
	if (target >= static_cast<int>(lines.size()))
	{
		editBox->insPos = editBox->getString().length();
		return;
	}
	editBox->insPos = positionAt(lines[target], xOf(lines[row], editBox->insPos));
}

void LobbyTextArea::geometryChanged()
{
	editBox->setGeometry(0, 0, width(), height());
}

void LobbyTextArea::run(W_CONTEXT *)
{
	editBox->FontID = currentMenuSkin().font(MenuFont::Body);
}

void LobbyTextArea::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	MenuState state = menuState();
	const bool typing = editBox->isEditing();
	state.focused = state.focused || typing;
	skin.drawField(rect, state);
	layOut(rect.width());
	const int lineH = lineHeight();
	const int x = rect.x() + padX();
	const int top = rect.y() + padY();
	if (laidOutText.isEmpty())
	{
		if (!placeholderText.empty())
		{
			placeholderText.drawLeft(skin, WzRect(x, top, std::max(0, rect.width() - 2 * padX()), lineH), c.label);
		}
	}
	// Keep the cursor's line in view
	const int caret = std::max(0, std::min(editBox->insPos, laidOutText.length()));
	const int caretLine = static_cast<int>(lineOf(caret));
	if (typing)
	{
		firstLine = std::max(0, std::min(firstLine, caretLine));
		firstLine = std::max(firstLine, caretLine - visibleLines + 1);
	}
	firstLine = std::max(0, std::min(firstLine, std::max(0, static_cast<int>(lines.size()) - visibleLines)));
	for (int i = 0; i < visibleLines && firstLine + i < static_cast<int>(lineTexts.size()); ++i)
	{
		lineTexts[firstLine + i]->drawLeft(skin, WzRect(x, top + i * lineH, std::max(0, rect.width() - 2 * padX()), lineH), c.text);
	}
	if (typing && caretLine >= firstLine && caretLine < firstLine + visibleLines && (wzGetTicks() - editBox->blinkOffset) % 1000 < 600)
	{
		const int cx = x + xOf(lines[caretLine], caret);
		const int cy = top + (caretLine - firstLine) * lineH;
		skin.drawCaret(cx, cy + 2, cy + lineH - 2);
	}
	if (!typing)
	{
		drawFocus(rect);
	}
}

int32_t LobbyTextArea::idealWidth()
{
	return currentMenuSkin().metrics().sliderWidth;
}

int32_t LobbyTextArea::idealHeight()
{
	return 2 * padY() + visibleLines * lineHeight();
}
