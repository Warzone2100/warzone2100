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

#include "lobbyscreen.h"
#include "lobbycards.h"
#include "lobbychat.h"
#include "lobbymenus.h"
#include "lobbyplayercard.h"
#include "lobbywidgets.h"

#include "lib/framework/gamepad_input.h"
#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/netplay/netplay.h"
#include "lib/widget/editbox.h"

#include "src/main.h"
#include "src/multiint.h"
#include "src/multilobbyactions.h"
#include "src/multiplay.h"
#include "src/multistat.h"
#include "src/titleui/menu/menuframe.h"
#include "src/titleui/menu/menukeyhints.h"
#include "src/titleui/menu/menulist.h"
#include "src/titleui/widgets/optionsbrowserparts.h"
#include "src/warzoneconfig.h"

#include <algorithm>

static const uint32_t LOBBY_READ_INTERVAL = 250; ///< ms between reads of the room

// MARK: - Header badges

/// The header's badges at the right: "Not listed yet", the blind mode
class LobbyHeaderBadges : public WIDGET
{
public:
	void setItems(const std::vector<std::pair<WzString, MenuTone>> &newItems)
	{
		bool same = newItems.size() == items.size();
		for (size_t i = 0; same && i < items.size(); ++i)
		{
			same = items[i].first.getText() == newItems[i].first && items[i].second == newItems[i].second;
		}
		if (same)
		{
			return;
		}
		items.clear();
		for (const auto &item : newItems)
		{
			items.emplace_back(std::piecewise_construct, std::forward_as_tuple(MenuFont::Badge), std::forward_as_tuple(item.second));
			items.back().first.setText(item.first);
		}
	}

	int32_t idealWidth() override
	{
		const MenuSkin &skin = currentMenuSkin();
		int w = 0;
		for (auto &item : items)
		{
			w += MenuBadge::sizeFor(item.first, skin).width() + skin.metrics().gap / 2;
		}
		return std::max(0, w - skin.metrics().gap / 2);
	}

	int32_t idealHeight() override
	{
		const MenuSkin &skin = currentMenuSkin();
		int h = 0;
		for (auto &item : items)
		{
			h = std::max(h, MenuBadge::sizeFor(item.first, skin).height());
		}
		return h;
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		int x = rect.right();
		for (auto it = items.rbegin(); it != items.rend(); ++it)
		{
			const WzSize size = MenuBadge::sizeFor(it->first, skin);
			x -= size.width();
			if (x < rect.x())
			{
				break;
			}
			MenuBadge::draw(it->first, it->second, WzRect(x, rect.y() + (rect.height() - size.height()) / 2, size.width(), size.height()), skin);
			x -= skin.metrics().gap / 2;
		}
	}

private:
	std::vector<std::pair<MenuText, MenuTone>> items;
};

// MARK: - Room header

/// A chip with an icon, and a label after it if it has one (a ghost draws no chip until it's hovered)
class LobbyIconChip : public MenuControl
{
public:
	static std::shared_ptr<LobbyIconChip> make(MenuIcon icon, const WzString &label, bool ghost)
	{
		auto chip = std::make_shared<LobbyIconChip>();
		chip->icon = icon;
		chip->label.setText(label);
		chip->ghost = ghost;
		return chip;
	}
	void set(MenuIcon newIcon, const WzString &newLabel)
	{
		icon = newIcon;
		if (label.getText() != newLabel)
		{
			label.setText(newLabel);
		}
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		const MenuState state = menuState();
		if (!ghost || state.hover || state.pressed)
		{
			skin.drawChip(rect, state);
		}
		const PIELIGHT colour = state.disabled ? skin.colors().label : (state.hover ? skin.colors().text : skin.colors().text2);
		const int size = m.smallIconSize;
		const int x = label.empty() ? rect.x() + (rect.width() - size) / 2 : rect.x() + m.chipPadX;
		skin.drawIcon(icon, WzRect(x, rect.y() + (rect.height() - size) / 2, size, size), colour);
		if (!label.empty())
		{
			const int lx = x + size + m.gap / 2;
			label.drawLeft(skin, WzRect(lx, rect.y(), std::max(0, rect.right() - m.chipPadX - lx), rect.height()), state.disabled ? colour : skin.colors().text);
		}
		drawFocus(rect);
	}
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		if (label.empty())
		{
			return idealHeight();
		}
		return 2 * m.chipPadX + m.smallIconSize + m.gap / 2 + label.naturalWidth(skin);
	}
	int32_t idealHeight() override { return currentMenuSkin().metrics().chipHeight; }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }

private:
	MenuIcon icon = MenuIcon::Edit;
	MenuText label{MenuFont::SmallBold};
	bool ghost = false;
};

/// An icon and a line of text (ex. whether the game is listed), or the icon alone with the text as its tip
class LobbyStatusLine : public MenuControl
{
public:
	static std::shared_ptr<LobbyStatusLine> make()
	{
		return std::make_shared<LobbyStatusLine>();
	}
	/// `tone`: the icon's color, and the text's unless `plainText`
	void set(MenuIcon newIcon, const WzString &newText, PIELIGHT newTone, bool newPlainText)
	{
		icon = newIcon;
		tone = newTone;
		plainText = newPlainText;
		if (text.getText() != newText)
		{
			text.setText(newText);
		}
		setTip(iconOnly ? newText.toUtf8() : std::string());
	}
	void setIconOnly(bool value)
	{
		iconOnly = value;
		setTip(iconOnly ? text.getText().toUtf8() : std::string());
	}
	void setFont(MenuFont font) { text.setRole(font); }
	bool focusable() const override { return false; }
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		const int size = m.smallIconSize;
		skin.drawIcon(icon, WzRect(rect.x(), rect.y() + (rect.height() - size) / 2, size, size), tone);
		if (!iconOnly)
		{
			const int x = rect.x() + size + m.gap / 2;
			text.drawLeft(skin, WzRect(x, rect.y(), std::max(0, rect.right() - x), rect.height()), plainText ? skin.colors().text2 : tone);
		}
	}
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		return iconOnly ? m.smallIconSize : m.smallIconSize + m.gap / 2 + text.naturalWidth(skin);
	}
	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return std::max(skin.metrics().smallIconSize, text.lineSize(skin));
	}

private:
	MenuIcon icon = MenuIcon::Info;
	MenuText text{MenuFont::Small};
	PIELIGHT tone = WZCOL_WHITE;
	bool plainText = false;
	bool iconOnly = false;
};

/// A text field and a button after it (ex. a popover's OK)
class LobbyFieldRow : public WIDGET
{
public:
	static std::shared_ptr<LobbyFieldRow> make(const std::shared_ptr<LobbyTextField> &field, const std::shared_ptr<MenuButton> &button)
	{
		auto row = std::make_shared<LobbyFieldRow>();
		row->field = field;
		row->button = button;
		row->attach(field);
		row->attach(button);
		return row;
	}
	int32_t idealWidth() override { return field->idealWidth() + currentMenuSkin().metrics().gap + button->idealWidth(); }
	int32_t idealHeight() override { return std::max(field->idealHeight(), button->idealHeight()); }
	void geometryChanged() override
	{
		const int gap = currentMenuSkin().metrics().gap;
		const int bw = button->idealWidth();
		const int bh = std::min(button->idealHeight(), height());
		const int fh = std::min(field->idealHeight(), height());
		button->setGeometry(width() - bw, (height() - bh) / 2, bw, bh);
		field->setGeometry(0, (height() - fh) / 2, std::max(0, width() - bw - gap), fh);
	}

private:
	std::shared_ptr<LobbyTextField> field;
	std::shared_ptr<MenuButton> button;
};

/// The header's right side in a network game: the blind mode, then for the host whether the game is listed in the
/// lobby, the join password and the lobby options, or for a player who joined, who hosts
class LobbyRoomHeader : public WIDGET
{
public:
	std::shared_ptr<LobbyHeaderBadges> badges;
	std::shared_ptr<LobbyStatusLine> status;
	std::shared_ptr<LobbyIconChip> password;
	std::shared_ptr<LobbyIconChip> gear;

	void update(const LobbyView &view)
	{
		const MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const bool hosting = view.mode == LobbyMode::Host;
		if (hosting)
		{
			switch (view.listing)
			{
			case LOBBY_LISTING::LISTED:
				status->set(MenuIcon::Globe, WzString::fromUtf8(_("Listed in the lobby")), c.good, true);
				break;
			case LOBBY_LISTING::NOT_LISTED:
				status->set(MenuIcon::CloudOff, WzString::fromUtf8(_("Not listed: join by address or LAN")), c.gold, false);
				break;
			case LOBBY_LISTING::PENDING:
			case LOBBY_LISTING::NONE:
				status->set(MenuIcon::Clock, WzString::fromUtf8(_("Listing in the lobby…")), c.label, true);
				break;
			}
			password->set(view.passwordSet ? MenuIcon::Lock : MenuIcon::LockOpen, WzString::fromUtf8(view.passwordSet ? _("Password required") : _("Open room")));
			password->setTip(view.canEditPassword ? _("The join password") : _("Only the host can set the join password"));
			password->setDisabled(!view.canEditPassword);
		}
		else
		{
			status->set(MenuIcon::User, WzString::fromUtf8(astringf(_("Host: %s"), view.hostName.toUtf8().c_str())), c.text2, true);
		}
		status->setIconOnly(hosting && skin.size() == MenuSize::Compact);
		password->show(hosting);
		gear->show(hosting && view.canChangeHostOptions);
	}
	int32_t idealWidth() override
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		int w = status->idealWidth();
		for (const auto &part : std::initializer_list<std::shared_ptr<WIDGET>>{password, gear, badges})
		{
			if (part->visible() && part->idealWidth() > 0)
			{
				w += part->idealWidth() + (part == gear ? m.gap / 2 : m.gap);
			}
		}
		return w;
	}
	int32_t idealHeight() override { return currentMenuSkin().metrics().chipHeight; }
	void geometryChanged() override
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		const int h = height();
		int x = width();
		auto place = [&](const std::shared_ptr<WIDGET> &part, int gapAfter) {
			if (!part->visible())
			{
				return;
			}
			const int w = std::min(part->idealWidth(), std::max(0, x));
			const int ph = std::min(part->idealHeight(), h);
			x -= w;
			part->setGeometry(x, (h - ph) / 2, w, ph);
			x -= gapAfter;
		};
		place(gear, m.gap / 2);
		place(password, m.gap);
		place(status, m.gap);
		const int bw = badges->idealWidth();
		badges->setGeometry(std::max(0, x - bw), 0, std::min(bw, std::max(0, x)), h);
	}
};

// MARK: - Waiting room

/// A blind lobby's simple waiting room: the host, your row, and how many players are ready
class LobbyWaitingRoom : public WIDGET
{
public:
	static std::shared_ptr<LobbyWaitingRoom> make(const LobbyRowActions &actions)
	{
		auto room = std::make_shared<LobbyWaitingRoom>();
		room->hostRow = LobbyRow::make(LobbyRowActions());
		room->attach(room->hostRow);
		room->yourRow = LobbyRow::make(actions);
		room->attach(room->yourRow);
		room->note = MenuParagraph::make(WzString(), MenuFont::Small, true);
		room->attach(room->note);
		room->title.setText(_("Waiting room"));
		room->hostLabel.setText(_("Host"));
		room->youLabel.setText(_("You"));
		room->statusLabel.setText(_("Status"));
		room->readyLabel.setText(_("Players ready and waiting for the match"));
		return room;
	}

	void update(const LobbyView &view)
	{
		badge.setText(lobbyBlindModeName(view.blindMode));
		note->setText(view.spectatorHost
			? WzString::fromUtf8(_("Player names stay hidden from other players until the game starts, and you only see the host and yourself here. The host is a spectator and can see who everyone is."))
			: WzString::fromUtf8(_("Player names stay hidden from other players until the game starts, and you only see the host and yourself here.")));
		const LobbySlotView *host = nullptr;
		for (const auto *list : {&view.players, &view.spectators})
		{
			for (const LobbySlotView &row : *list)
			{
				if (row.host)
				{
					host = &row;
				}
			}
		}
		hostRow->show(host != nullptr && !(host->you));
		if (host != nullptr)
		{
			hostRow->update(*host, LobbyRowContext());
		}
		const LobbySlotView *you = view.yourSlot();
		yourRow->show(you != nullptr);
		if (you != nullptr)
		{
			yourRow->update(*you, LobbyRowContext());
		}
		status.setText(view.waitingStatus);
		readyCount = view.roomReadyPlayers;
		totalCount = view.roomReadyPlayers + view.roomNotReadyPlayers;
		count.setText(WzString::number(readyCount));
		countNote.setText(WzString::fromUtf8(astringf(_("%d ready, %d not ready (you included)"), view.roomReadyPlayers, view.roomNotReadyPlayers)));
		layOut();
	}

	void geometryChanged() override
	{
		layOut();
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		skin.drawCard(rect, MenuState());
		const int pad = m.rowPadX;
		const int titleH = title.lineSize(skin);
		const int iconSize = m.iconSize;
		skin.drawIcon(MenuIcon::EyeOff, WzRect(rect.x() + pad, rect.y() + pad + (titleH - iconSize) / 2, iconSize, iconSize), c.accent);
		const int titleX = rect.x() + pad + iconSize + m.gap / 2;
		const int titleW = std::min(title.naturalWidth(skin), std::max(0, rect.right() - pad - titleX));
		title.drawLeft(skin, WzRect(titleX, rect.y() + pad, titleW, titleH), c.text);
		const WzSize badgeSize = MenuBadge::sizeFor(badge, skin);
		if (titleX + titleW + m.gap / 2 + badgeSize.width() < rect.right() - pad)
		{
			MenuBadge::draw(badge, MenuTone::Muted, WzRect(titleX + titleW + m.gap / 2, rect.y() + pad + (titleH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
		}
		const int x = rect.x() + pad;
		const int w = rect.width() - pad * 2;
		const int labelH = hostLabel.lineSize(skin);
		if (hostRow->visible())
		{
			hostLabel.drawLeft(skin, WzRect(x, rect.y() + hostRow->y() - labelH - m.gap / 3, w, labelH), c.label);
		}
		if (yourRow->visible())
		{
			const int y = rect.y() + yourRow->y() - labelH - m.gap / 3;
			const int labelW = youLabel.naturalWidth(skin);
			youLabel.drawLeft(skin, WzRect(x, y, labelW, labelH), c.label);
		}
		int y = rect.y() + statusY;
		statusLabel.drawLeft(skin, WzRect(x, y, w, labelH), c.label);
		y += labelH + m.gap / 3;
		const int statusH = status.lineSize(skin);
		const int dot = m.smallIconSize / 2;
		skin.drawIcon(MenuIcon::Clock, WzRect(x, y + (statusH - m.smallIconSize) / 2, m.smallIconSize, m.smallIconSize), c.accent);
		status.drawLeft(skin, WzRect(x + m.smallIconSize + m.gap / 2, y, w - m.smallIconSize - m.gap / 2, statusH), c.text);
		y += statusH + m.gap;
		readyLabel.drawLeft(skin, WzRect(x, y, w, labelH), c.label);
		y += labelH + m.gap / 3;
		const int countH = count.lineSize(skin);
		const int countW = count.naturalWidth(skin);
		count.drawLeft(skin, WzRect(x, y, countW, countH), c.good);
		int bx = x + countW + m.gap;
		const int box = std::max(dot * 2, lobbyScaled(skin, 12));
		for (int i = 0; i < totalCount && bx + box < rect.right() - pad; ++i)
		{
			UiBoxStyle boxStyle = skin.shape(MenuShapeKind::Button, static_cast<float>(box), static_cast<float>(box));
			boxStyle.fill = (i < readyCount) ? c.good : pal_RGBA(0, 0, 0, 0);
			boxStyle.border = (i < readyCount) ? c.good : c.text2;
			boxStyle.borderWidth = m.borderWidth;
			const int by = y + (countH - box) / 2;
			pie_DrawRoundedBox(static_cast<float>(bx), static_cast<float>(by), static_cast<float>(bx + box), static_cast<float>(by + box), boxStyle);
			bx += box + m.gap / 3;
		}
		countNote.drawLeft(skin, WzRect(bx + m.gap / 2, y, std::max(0, rect.right() - pad - bx - m.gap / 2), countH), c.text2);
	}

	std::shared_ptr<LobbyRow> hostRow;
	std::shared_ptr<LobbyRow> yourRow;

private:
	void layOut()
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int pad = m.rowPadX;
		const int w = std::max(0, width() - pad * 2);
		int y = pad + title.lineSize(skin) + m.gap;
		note->setGeometry(pad, y, w, 0);
		note->setGeometry(pad, y, w, note->idealHeight());
		y += note->height() + m.gap;
		const int labelH = hostLabel.lineSize(skin) + m.gap / 3;
		if (hostRow->visible())
		{
			y += labelH;
			hostRow->setGeometry(pad, y, w, hostRow->idealHeight());
			y += hostRow->height() + m.gap;
		}
		if (yourRow->visible())
		{
			y += labelH;
			yourRow->setGeometry(pad, y, w, yourRow->idealHeight());
			y += yourRow->height() + m.gap;
		}
		statusY = y;
	}

	MenuText title{MenuFont::RowValue};
	MenuText badge{MenuFont::Badge};
	MenuText hostLabel{MenuFont::Eyebrow};
	MenuText youLabel{MenuFont::Eyebrow};
	MenuText statusLabel{MenuFont::Eyebrow};
	MenuText status{MenuFont::BodyBold};
	MenuText readyLabel{MenuFont::Eyebrow};
	MenuText count{MenuFont::Title};
	MenuText countNote{MenuFont::Small};
	std::shared_ptr<MenuParagraph> note;
	int readyCount = 0;
	int totalCount = 0;
	int statusY = 0;
};

// MARK: - The screen

std::shared_ptr<LobbyScreen> LobbyScreen::make(const LobbyScreenActions &actions)
{
	auto screen = std::make_shared<LobbyScreen>();
	screen->initialize(actions);
	return screen;
}

LobbyScreen::~LobbyScreen()
{
	lobbyCloseMenu();
}

std::weak_ptr<LobbyScreen> LobbyScreen::weakSelf()
{
	return std::static_pointer_cast<LobbyScreen>(shared_from_this());
}

void LobbyScreen::initialize(const LobbyScreenActions &newActions)
{
	actions = newActions;
	auto weak = weakSelf();

	heldFrame = MenuScreenFrame::make(WzString(), MenuPanelWidth::Full);
	heldFrame->setMaxPanelWidth(1400);
	heldFrame->setMaxPanelHeight(860);
	screenFrame = heldFrame;
	// (the cards above it set the bar apart, as on the Multiplayer screen)
	heldFrame->setActionBarDivider(false);
	heldFrame->setOnBack([weak]() {
		widgScheduleTask([weak]() {
			auto self = weak.lock();
			if (self && self->actions.leave)
			{
				self->actions.leave();
			}
		});
	});
	headerBadges = std::make_shared<LobbyHeaderBadges>();
	heldFrame->setHeaderAccessory(headerBadges);
	roomHeader = std::make_shared<LobbyRoomHeader>();
	roomHeader->badges = std::make_shared<LobbyHeaderBadges>();
	roomHeader->attach(roomHeader->badges);
	roomHeader->status = LobbyStatusLine::make();
	roomHeader->attach(roomHeader->status);
	roomHeader->password = LobbyIconChip::make(MenuIcon::Lock, WzString(), false);
	roomHeader->password->setOnClick([weak](MenuControl &chip) {
		if (auto self = weak.lock())
		{
			self->openPasswordMenu(chip);
		}
	});
	roomHeader->attach(roomHeader->password);
	roomHeader->gear = LobbyIconChip::make(MenuIcon::Settings, WzString(), false);
	roomHeader->gear->setTip(_("Lobby options: who may join, locks and timeouts"));
	roomHeader->gear->setOnClick([weak](MenuControl &) {
		auto self = weak.lock();
		if (self && self->actions.openHostOptions)
		{
			widgScheduleTask(self->actions.openHostOptions);
		}
	});
	roomHeader->attach(roomHeader->gear);
	titleEdit = LobbyIconChip::make(MenuIcon::Edit, WzString(), true);
	titleEdit->setTip(_("Rename the game"));
	titleEdit->setOnClick([weak](MenuControl &chip) {
		if (auto self = weak.lock())
		{
			self->openGameNameMenu(chip);
		}
	});

	tabs = MenuChoiceBar::makeTabs({WzString()});
	tabs->setOnChange([weak](MenuChoiceBar &, size_t index) {
		auto self = weak.lock();
		if (self && index < self->tabPanes.size())
		{
			self->showPane(self->tabPanes[index]);
		}
	});
	attach(tabs);

	watchButton = MenuButton::make(_("Watch instead"), MenuButtonKind::Secondary, MenuIcon::Eye);
	watchButton->setOnClick([](MenuControl &) {
		multiLobbyMoveToSpectators(selectedPlayer);
	});
	attach(watchButton);
	askButton = MenuButton::make(_("Ask to play"), MenuButtonKind::Secondary, MenuIcon::Swap);
	askButton->setOnClick([](MenuControl &) {
		multiLobbyMoveToPlayers(selectedPlayer);
	});
	attach(askButton);
	addSeatButton = MenuButton::make(_("Add seat"), MenuButtonKind::Secondary, MenuIcon::Plus);
	addSeatButton->setOnClick([](MenuControl &) {
		lobbyOpenSpectatorSeat();
	});
	attach(addSeatButton);

	playerList = MenuFadeScrollList::make();
	attach(playerList);
	spectatorList = MenuFadeScrollList::make();
	attach(spectatorList);

	LobbyRowActions rowActions;
	rowActions.numberClicked = [weak](uint32_t slot) {
		if (auto self = weak.lock())
		{
			self->numberClicked(slot);
		}
	};
	rowActions.moveHere = [weak](uint32_t slot) {
		if (auto self = weak.lock())
		{
			self->moveHere(slot);
		}
	};
	rowActions.toggleReady = [weak]() {
		if (auto self = weak.lock())
		{
			self->toggleReady();
		}
	};
	rowActions.openStatusMenu = [weak](WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openStatusMenu(anchor);
		}
	};
	rowActions.openMenu = [weak](uint32_t slot, WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openPlayerMenu(slot, anchor);
		}
	};
	rowActions.openCard = [weak](uint32_t slot, WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openPlayerCard(slot, anchor);
		}
	};
	rowActions.openTeamPicker = [weak](uint32_t slot, WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openTeamPicker(slot, anchor);
		}
	};
	rowActions.openColourPicker = [weak](uint32_t slot, WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openColourPicker(slot, anchor);
		}
	};
	rowActions.openSeatMenu = [weak](uint32_t slot, WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openSeatMenu(slot, anchor);
		}
	};
	rowActions.openDifficultyMenu = [weak](uint32_t slot, WIDGET &anchor) {
		if (auto self = weak.lock())
		{
			self->openDifficultyMenu(slot, anchor);
		}
	};
	rowActions.askToPlay = [](uint32_t slot) {
		multiLobbyMoveToPlayers(slot);
	};
	rowActions.closeSeat = [](uint32_t slot) {
		lobbyCloseSpectatorSeat(slot);
	};
	// (kept for the rows made later)
	rowActionsStore = rowActions;

	waitingRoom = LobbyWaitingRoom::make(rowActions);
	attach(waitingRoom);

	LobbyCardActions cardActions;
	cardActions.changeMap = [weak]() {
		auto self = weak.lock();
		if (self && self->actions.changeMap)
		{
			self->actions.changeMap();
		}
	};
	cardActions.openLimits = [weak]() {
		auto self = weak.lock();
		if (self && self->actions.openLimits)
		{
			self->actions.openLimits();
		}
	};
	cardActions.setHostRole = [weak](bool spectator) {
		auto self = weak.lock();
		if (self && self->actions.setHostRole)
		{
			self->actions.setHostRole(spectator);
			self->refresh();
		}
	};
	cardActions.setBlindMode = [weak](BLIND_MODE mode) {
		auto self = weak.lock();
		if (self && self->actions.setBlindMode)
		{
			self->actions.setBlindMode(mode);
			self->refresh();
		}
	};
	mapCard = LobbyMapCard::make(cardActions);
	attach(mapCard);
	setupCard = LobbyRulesCard::make(LobbyRulesCard::Part::Setup, cardActions);
	attach(setupCard);
	optionsCard = LobbyRulesCard::make(LobbyRulesCard::Part::Options, cardActions);
	attach(optionsCard);
	rulesCard = LobbyRulesCard::make(LobbyRulesCard::Part::Both, cardActions);
	attach(rulesCard);
	chatBox = LobbyChat::make();
	chatBox->onReady = [weak]() {
		if (auto self = weak.lock())
		{
			self->primaryAction();
		}
	};
	attach(chatBox);

	primaryButton = MenuButton::make(_("Ready"), MenuButtonKind::Primary, MenuIcon::Check);
	primaryButton->setOnClick([weak](MenuControl &) {
		if (auto self = weak.lock())
		{
			self->primaryAction();
		}
	});
	leaveButton = MenuButton::make(_("Leave"), MenuButtonKind::Secondary, MenuIcon::Back);
	leaveButton->setOnClick([weak](MenuControl &) {
		widgScheduleTask([weak]() {
			auto self = weak.lock();
			if (self && self->actions.leave)
			{
				self->actions.leave();
			}
		});
	});
	noteLine = MenuTextLine::make(WzString());

	heldFrame->setContent(shared_from_this());
	readRoom();
}

std::shared_ptr<MenuScreenFrame> LobbyScreen::takeFrame()
{
	auto frame = heldFrame;
	heldFrame.reset();
	return frame ? frame : frameRef();
}

// MARK: - Reading the room

void LobbyScreen::refresh()
{
	dirty = true;
}

bool LobbyScreen::compact() const
{
	return currentMenuSkin().size() == MenuSize::Compact;
}

LobbyScreen::Shape LobbyScreen::shape() const
{
	// The columns while they fit, then the players beside the rest, then in the Compact size a tab for each where
	// the two don't fit either
	const MenuSkin &skin = currentMenuSkin();
	const int W = width();
	const int H = height();
	if (!compact())
	{
		return W >= lobbyScaled(skin, 1000) ? Shape::Columns : Shape::Stacked;
	}
	if (W >= lobbyScaled(skin, 900) && H >= lobbyScaled(skin, 540))
	{
		return Shape::Stacked;
	}
	return Shape::Tabs;
}

bool LobbyScreen::chatShown() const
{
	return current.mode == LobbyMode::Host || current.mode == LobbyMode::Client || current.mode == LobbyMode::Setup;
}

void LobbyScreen::readRoom()
{
	const bool wasSetup = hasView && current.mode == LobbyMode::Setup;
	current = lobbyCurrentView(actions.spectatorHost ? actions.spectatorHost() : false);
	hasView = true;
	if (wasSetup && current.mode == LobbyMode::Host)
	{
		shownPane = Pane::Players; // (hosting has started)
	}
	dirty = false;
	lastRead = realTime;
	syncOpenPicks();

	// When you move between the players and the spectators, show the list you're now in
	const bool youWatch = std::any_of(current.spectators.begin(), current.spectators.end(), [](const LobbySlotView &row) { return row.you; });
	if (youWereWatching.has_value() && youWereWatching.value() != youWatch && (shownPane == Pane::Players || shownPane == Pane::Spectators))
	{
		shownPane = youWatch ? Pane::Spectators : Pane::Players;
	}
	youWereWatching = youWatch;

	// A move ends when its player can't move any more
	if (moving.has_value())
	{
		const LobbySlotView *row = current.find(moving.value());
		if (row == nullptr || !row->canMoveSlot || row->moveTargets.empty())
		{
			moving.reset();
		}
	}
	if (swappingSpectator.has_value())
	{
		const LobbySlotView *row = current.find(swappingSpectator.value());
		if (row == nullptr || !row->spectator || row->kind != LobbySlotKind::Human)
		{
			swappingSpectator.reset();
		}
	}
	apply();
}

void LobbyScreen::applyRows(const std::shared_ptr<MenuFadeScrollList> &list, std::vector<std::shared_ptr<LobbyRow>> &rows, const std::vector<LobbySlotView> &slots)
{
	if (rows.size() != slots.size())
	{
		list->clear();
		rows.clear();
		for (size_t i = 0; i < slots.size(); ++i)
		{
			auto row = LobbyRow::make(rowActionsStore);
			rows.push_back(row);
		}
		for (size_t i = 0; i < slots.size(); ++i)
		{
			rows[i]->update(slots[i], LobbyRowContext());
			list->addItem(rows[i]);
		}
	}
	const LobbySlotView *mover = moving.has_value() ? current.find(moving.value()) : nullptr;
	const bool swapping = swappingSpectator.has_value() && lobbyTestView() == nullptr;
	const LobbyRules::State state = swapping ? currentLobbyRulesState() : LobbyRules::State();
	for (size_t i = 0; i < slots.size(); ++i)
	{
		const LobbySlotView &slot = slots[i];
		LobbyRowContext context;
		context.compact = compact();
		context.startFromFooter = current.mode == LobbyMode::Skirmish || current.mode == LobbyMode::Challenge;
		if (swapping)
		{
			context.moving = swappingSpectator;
			context.movingTarget = !slot.spectator && static_cast<bool>(LobbyRules::canSwapSpectatorIntoSlot(state, swappingSpectator.value(), slot.slot));
		}
		else if (mover != nullptr)
		{
			context.moving = moving;
			context.movingTarget = std::find(mover->moveTargets.begin(), mover->moveTargets.end(), slot.slot) != mover->moveTargets.end();
		}
		rows[i]->update(slot, context);
	}
}

void LobbyScreen::applyShape()
{
	appliedShape = shape();

	// Tabs
	std::vector<Pane> panes;
	std::vector<WzString> labels;
	const bool online = current.mode == LobbyMode::Host || current.mode == LobbyMode::Client;
	const bool narrow = appliedShape == Shape::Tabs;
	const bool shortLabels = compact();
	if (!current.waitingRoom && (online || narrow))
	{
		panes.push_back(Pane::Players);
		labels.push_back(shortLabels ? WzString::fromUtf8(astringf("%s %d", _("Players"), current.playersTaken))
			: WzString::fromUtf8(astringf("%s  %d / %d", _("Players"), current.playersTaken, current.playerSlots)));
		if (online)
		{
			panes.push_back(Pane::Spectators);
			labels.push_back(shortLabels ? WzString::fromUtf8(astringf("%s %d", _("Spectators"), current.spectatorsTaken))
				: WzString::fromUtf8(astringf("%s  %d / %d", _("Spectators"), current.spectatorsTaken, current.spectatorSeats)));
		}
	}
	if (narrow)
	{
		if (current.waitingRoom)
		{
			panes.push_back(Pane::Players);
			labels.push_back(WzString::fromUtf8(_("Waiting room")));
		}
		panes.push_back(Pane::MapAndRules);
		labels.push_back(WzString::fromUtf8(_("Map and rules")));
		if (chatShown())
		{
			panes.push_back(Pane::Chat);
			labels.push_back(WzString::fromUtf8(_("Chat")));
		}
	}
	// The first time there are tabs, your own game (a skirmish, or hosting) starts on the map and rules
	if (narrow && !chosePaneFirst)
	{
		chosePaneFirst = true;
		const bool ownGame = current.mode == LobbyMode::Skirmish || current.mode == LobbyMode::Setup || current.mode == LobbyMode::Host;
		if (ownGame && std::find(panes.begin(), panes.end(), Pane::MapAndRules) != panes.end())
		{
			shownPane = Pane::MapAndRules;
		}
	}
	if (std::find(panes.begin(), panes.end(), shownPane) == panes.end())
	{
		shownPane = Pane::Players;
	}
	if (panes != tabPanes)
	{
		tabPanes = panes;
		tabs->setLabels(labels.empty() ? std::vector<WzString>{WzString()} : labels);
	}
	else
	{
		tabs->setLabels(labels.empty() ? std::vector<WzString>{WzString()} : labels);
	}
	const auto it = std::find(tabPanes.begin(), tabPanes.end(), shownPane);
	if (it != tabPanes.end())
	{
		tabs->setSelectedIndex(static_cast<size_t>(it - tabPanes.begin()));
	}

	// The rules: in two cards in columns or before hosting (the setup in the players' place), else in one
	const bool setupFirst = current.mode == LobbyMode::Setup && current.players.empty();
	if (appliedShape == Shape::Tabs || (appliedShape == Shape::Stacked && !setupFirst))
	{
		rulesCard->update(current);
	}
	else
	{
		if (LobbyRulesCard::shows(LobbyRulesCard::Part::Setup, current))
		{
			setupCard->update(current);
		}
		optionsCard->update(current);
	}
}

void LobbyScreen::apply()
{
	applyShape();

	// Rows, map and chat
	applyRows(playerList, playerRows, current.players);
	applyRows(spectatorList, spectatorRows, current.spectators);
	if (current.waitingRoom)
	{
		waitingRoom->update(current);
	}
	mapCard->update(current);
	chatBox->update(current);

	// The buttons beside the tabs, and the hint
	WzString hint;
	if (moving.has_value() || swappingSpectator.has_value())
	{
		const LobbySlotView *row = current.find(moving.has_value() ? moving.value() : swappingSpectator.value());
		hint = WzString::fromUtf8(astringf(_("Pick where %s goes, or Cancel"), row ? row->name.toUtf8().c_str() : ""));
	}
	else if (shownPane == Pane::Players && !current.showsWatchInstead
		&& std::any_of(current.players.begin(), current.players.end(), [](const LobbySlotView &row) { return row.canMoveSlot && !row.moveTargets.empty() && !row.you; }))
	{
		hint = WzString::fromUtf8(_("Click a number to swap start positions"));
	}
	hintText.setText(hint);
	if (current.mode == LobbyMode::Setup && current.players.empty())
	{
		sectionText.setText(WzString::fromUtf8(_("Host setup")));
	}
	else
	{
		sectionText.setText(WzString::fromUtf8(astringf("%s  %d / %d", _("Players"), current.playersTaken, current.playerSlots)));
	}
	emptyText.setText(WzString::fromUtf8(_("Players can join once you start hosting.")));

	applyHeader();
	applyActions();
	if (shapeKey() != laidOutFor)
	{
		layOut();
	}
}

void LobbyScreen::applyHeader()
{
	WzString crumb;
	WzString title;
	std::vector<std::pair<WzString, MenuTone>> badges;
	switch (current.mode)
	{
	case LobbyMode::Skirmish:
		crumb = WzString::fromUtf8(_("Play"));
		title = WzString::fromUtf8(_("Skirmish"));
		break;
	case LobbyMode::Challenge:
		crumb = WzString::fromUtf8(_("Play"));
		title = WzString::fromUtf8(_("Challenge"));
		break;
	case LobbyMode::Setup:
		crumb = WzString::fromUtf8(astringf("%s · %s", _("Multiplayer"), _("Not open to others yet")));
		title = WzString::fromUtf8(_("Host game"));
		badges.emplace_back(WzString::fromUtf8(_("Not listed yet")), MenuTone::Muted);
		break;
	case LobbyMode::Host:
		crumb = WzString::fromUtf8(astringf("%s · %s", _("Multiplayer"), _("You are hosting")));
		title = current.gameName;
		break;
	case LobbyMode::Client:
		// (the header's right side says who hosts, but not in a waiting room)
		crumb = current.waitingRoom ? WzString::fromUtf8(astringf(_("Multiplayer lobby · Hosted by %s"), current.hostName.toUtf8().c_str())) : WzString::fromUtf8(_("Multiplayer lobby"));
		title = current.gameName;
		break;
	}
	if (current.blindMode != BLIND_MODE::NONE)
	{
		badges.emplace_back(lobbyBlindModeName(current.blindMode), MenuTone::Accent);
	}
	// (a network game's header has the room's state at the right: listing, password and lobby options, or the host)
	const bool room = (current.mode == LobbyMode::Host || current.mode == LobbyMode::Client) && !current.waitingRoom;
	if (room != roomHeaderShown)
	{
		if (auto frame = frameRef())
		{
			roomHeaderShown = room;
			frame->setHeaderAccessory(room ? std::static_pointer_cast<WIDGET>(roomHeader) : std::static_pointer_cast<WIDGET>(headerBadges));
		}
	}
	const bool rename = current.mode == LobbyMode::Host && current.canEditGameName;
	if (rename != titleEditShown)
	{
		if (auto frame = frameRef())
		{
			titleEditShown = rename;
			frame->setTitleAccessory(rename ? titleEdit : nullptr);
		}
	}
	if (room)
	{
		const int before = roomHeader->idealWidth();
		roomHeader->badges->setItems(badges);
		roomHeader->update(current);
		if (roomHeader->idealWidth() != before || title != shownTitle)
		{
			if (auto frame = frameRef())
			{
				frame->geometryChanged(); // (the frame places the right side and the rename button)
			}
		}
		badges.clear();
	}
	if (title != shownTitle || crumb != shownCrumb)
	{
		shownTitle = title;
		shownCrumb = crumb;
		if (auto frame = frameRef())
		{
			frame->setTitle(title);
			frame->setBreadcrumb({crumb});
		}
	}
	const int badgesWidth = headerBadges->idealWidth();
	headerBadges->setItems(badges);
	if (headerBadges->idealWidth() != badgesWidth)
	{
		if (auto frame = frameRef())
		{
			frame->geometryChanged(); // (the frame gives the badges their width)
		}
	}
}

namespace
{

/// Why players can't check Ready yet (empty when they can)
WzString readyBlockedNote(const LobbyView &view)
{
	if (view.canCheckReady)
	{
		return WzString();
	}
	if (view.oneTeam)
	{
		return WzString::fromUtf8(_("Put the players on more than one team"));
	}
	if (view.readyWaitsForSlots)
	{
		return WzString::fromUtf8(_("Ready opens once every slot is filled"));
	}
	if (view.tooFew)
	{
		return WzString::fromUtf8(_("Needs at least two players"));
	}
	return WzString::fromUtf8(_("Ready opens once the game can start"));
}

} // namespace

void LobbyScreen::applyActions()
{
	WzString label;
	nonstd::optional<MenuIcon> icon;
	MenuButtonKind kind = MenuButtonKind::Primary;
	bool enabled = true;
	bool shown = true;
	bool pulsing = false;
	WzString note;
	WzString enterHint;
	WzString escHint = WzString::fromUtf8(_("Back"));
	bool leave = false;

	switch (current.mode)
	{
	case LobbyMode::Setup:
		label = WzString::fromUtf8(_("Start hosting"));
		icon = MenuIcon::Server;
		enabled = current.canStartHosting;
		note = WzString::fromUtf8(_("Opens the game to others and lists it in the lobby"));
		enterHint = label;
		break;
	case LobbyMode::Skirmish:
	case LobbyMode::Challenge:
		label = WzString::fromUtf8(_("Start"));
		icon = MenuIcon::Play;
		enabled = current.canToggleReady && !current.youReady && !current.tooFew && !current.oneTeam;
		if (current.tooFew)
		{
			note = WzString::fromUtf8(_("Add an AI to play against"));
		}
		else if (current.oneTeam)
		{
			note = WzString::fromUtf8(_("Put the players on more than one team"));
		}
		enterHint = label;
		break;
	case LobbyMode::Host:
		escHint = WzString::fromUtf8(_("Close lobby"));
		note = WzString::fromUtf8(_("Starts when everyone is ready"));
		if (!current.youReady && current.canToggleReady)
		{
			label = WzString::fromUtf8(_("Ready"));
			icon = MenuIcon::Check;
			enabled = current.canCheckReady;
			pulsing = current.readyNeeded;
			if (enabled)
			{
				enterHint = label;
			}
			else
			{
				note = readyBlockedNote(current);
			}
		}
		else
		{
			icon = MenuIcon::Clock;
			enabled = false;
			if (current.waitingFor > 0)
			{
				label = WzString::fromUtf8(astringf(ngettext("Waiting for %d player", "Waiting for %d players", current.waitingFor), current.waitingFor));
			}
			else
			{
				label = WzString::fromUtf8(_("Waiting for players"));
			}
			if (current.tooFew)
			{
				note = WzString::fromUtf8(_("Needs at least two players"));
			}
			else if (current.oneTeam)
			{
				note = WzString::fromUtf8(_("Put the players on more than one team"));
			}
			if (current.youReady && current.canToggleReady)
			{
				enterHint = WzString::fromUtf8(_("Not ready"));
			}
		}
		break;
	case LobbyMode::Client:
		escHint = WzString::fromUtf8(_("Leave"));
		leave = true;
		if (!current.canToggleReady)
		{
			shown = false;
		}
		else if (current.youReady)
		{
			label = WzString::fromUtf8(_("Not ready"));
			icon = MenuIcon::Close;
			kind = MenuButtonKind::Secondary;
			enterHint = label;
		}
		else
		{
			label = WzString::fromUtf8(_("Ready"));
			icon = MenuIcon::Check;
			enabled = current.canCheckReady;
			pulsing = current.readyNeeded;
			if (enabled)
			{
				enterHint = label;
			}
			else
			{
				note = readyBlockedNote(current);
			}
		}
		break;
	}
	if (current.starting)
	{
		label = WzString::fromUtf8(_("Starting"));
		icon = MenuIcon::Play;
		enabled = false;
		pulsing = false;
		enterHint = WzString();
	}

	std::vector<std::pair<WzString, WzString>> hints;
	hints.emplace_back(WzString::fromUtf8(_("Esc")), escHint);
	// (with a chat to type in, M types too, Enter types and Ctrl+Enter is Ready)
	const bool chatOpen = chatShown() && chatBox->canType();
	if (current.canChangeMap && !chatOpen)
	{
		hints.emplace_back(WzString::fromUtf8("M"), WzString::fromUtf8(_("Change map")));
	}
	if (!enterHint.isEmpty())
	{
		hints.emplace_back(WzString::fromUtf8(chatOpen ? _("Ctrl+Enter") : _("Enter")), enterHint);
	}

	std::string key = label.toUtf8() + "|" + note.toUtf8() + "|" + (shown ? "s" : "") + (enabled ? "e" : "") + (pulsing ? "p" : "") + (leave ? "l" : "") + std::to_string(static_cast<int>(kind));
	for (const auto &hint : hints)
	{
		key += "|" + hint.first.toUtf8() + hint.second.toUtf8();
	}
	if (key == actionsFor)
	{
		return;
	}
	actionsFor = key;
	primaryButton->setLabel(label);
	primaryButton->setIcon(icon);
	primaryButton->setKind(kind);
	primaryButton->setDisabled(!enabled);
	primaryButton->setPulsing(pulsing);
	noteLine->setText(note);
	auto frame = frameRef();
	if (!frame)
	{
		return;
	}
	frame->clearActions();
	frame->addAction(MenuKeyHints::make(hints), true);
	if (shown)
	{
		frame->addAction(primaryButton);
	}
	if (leave)
	{
		frame->addAction(leaveButton);
	}
	if (!note.isEmpty())
	{
		frame->addAction(noteLine);
	}
}

// MARK: - Layout

std::string LobbyScreen::shapeKey() const
{
	std::string key = astringf("%d,%d,%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", width(), height(), currentMenuSkin().generation(),
		static_cast<int>(current.mode), current.waitingRoom ? 1 : 0, static_cast<int>(war_getLobbyChatLayout()), static_cast<int>(shownPane),
		static_cast<int>(tabPanes.size()), current.showsWatchInstead ? 1 : 0, current.showsAskToPlay ? 1 : 0, current.canOpenSpectatorSeat ? 1 : 0,
		LobbyRulesCard::shows(LobbyRulesCard::Part::Setup, current) ? const_cast<LobbyRulesCard &>(*setupCard).idealHeight() : 0,
		hintText.empty() ? 0 : 1, current.players.empty() ? 0 : 1, static_cast<int>(current.blindMode));
	return key;
}

void LobbyScreen::geometryChanged()
{
	layOut();
}

void LobbyScreen::showPane(Pane newPane)
{
	shownPane = newPane;
	const auto it = std::find(tabPanes.begin(), tabPanes.end(), shownPane);
	if (it != tabPanes.end())
	{
		tabs->setSelectedIndex(static_cast<size_t>(it - tabPanes.begin()));
	}
	dirty = true;
	layOut();
}

void LobbyScreen::layOut()
{
	if (hasView && shape() != appliedShape)
	{
		applyShape();
	}
	laidOutFor = shapeKey();
	if (width() <= 1 || height() <= 1)
	{
		return;
	}
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int W = width();
	const int H = height();
	const int gap = lobbyScaled(skin, 18);
	const Shape currentShape = appliedShape;
	const bool narrow = currentShape == Shape::Tabs;
	const bool besideChat = currentShape == Shape::Columns && war_getLobbyChatLayout() == LOBBY_CHAT_LAYOUT::BESIDE_PLAYERS;
	for (const auto &widget : std::initializer_list<std::shared_ptr<WIDGET>>{tabs, watchButton, askButton, addSeatButton, playerList, spectatorList, waitingRoom, mapCard, setupCard, optionsCard, rulesCard, chatBox})
	{
		widget->hide();
	}
	hintRect = WzRect();
	sectionRect = WzRect();
	emptyRect = WzRect();

	const int tabH = m.tabHeight;
	const bool hasTabs = tabPanes.size() > 1;

	// The button beside the tabs
	std::shared_ptr<MenuButton> accessory;
	if (!current.waitingRoom)
	{
		if (shownPane == Pane::Players && current.showsWatchInstead)
		{
			accessory = watchButton;
		}
		else if (shownPane == Pane::Spectators && current.showsAskToPlay)
		{
			accessory = askButton;
		}
		else if (shownPane == Pane::Spectators && current.canOpenSpectatorSeat)
		{
			accessory = addSeatButton;
		}
	}

	// (the tab row is at least the touch height when it has a button. Before hosting it has only the title, just
	// over the setup's card)
	const bool beforeHosting = current.mode == LobbyMode::Setup && current.players.empty();
	const int titleH = sectionText.lineSize(skin);
	const int tabRowH = accessory ? std::max(tabH, m.minTouchHeight) : ((beforeHosting && !hasTabs) ? titleH : tabH);
	const int tabRowGap = (beforeHosting && !hasTabs) ? lobbyScaled(skin, 6) : gap / 2;

	// The shown tab's pane (when it's wide and short, ex. on a phone, the map goes beside the rules)
	const int paneTop = (hasTabs ? tabRowH : 0) + gap / 2;
	const WzRect pane(0, paneTop, W, std::max(0, H - paneTop));
	const bool mapBesideRules = narrow && pane.width() >= 2 * pane.height();
	const bool thumbnail = (currentShape != Shape::Columns || besideChat) && chatShown() && !mapBesideRules;
	mapCard->setForm(thumbnail ? LobbyMapCard::Form::Thumbnail : LobbyMapCard::Form::Large);

	auto placeTabRow = [&](int x, int w) {
		int tabsW = 0;
		if (hasTabs)
		{
			// (leave room for the button beside them, as they can scroll)
			tabsW = std::min(tabs->idealWidth(), accessory ? std::max(w / 2, w - accessory->idealWidth() - m.gap - 1) : w);
			tabs->setGeometry(x, (tabRowH - tabH) / 2, tabsW, tabH);
			tabs->show();
		}
		else if (!narrow && !current.waitingRoom)
		{
			sectionRect = WzRect(x + m.rowPadX / 2, 0, w / 2, std::min(tabH, tabRowH));
			tabsW = w / 2;
		}
		const int right = x + w;
		if (accessory)
		{
			const int bw = accessory->idealWidth();
			const int bh = std::min(tabRowH, std::max(m.minTouchHeight, m.chipHeight + lobbyScaled(skin, 4)));
			if (right - bw > x + tabsW + m.gap)
			{
				accessory->setGeometry(right - bw, (tabRowH - bh) / 2, bw, bh);
				accessory->show();
			}
		}
		else if (!hintText.empty())
		{
			const int hintW = std::max(0, right - (x + tabsW + m.gap));
			hintRect = WzRect(right - hintW, 0, hintW, tabH);
		}
	};

	const bool mapUnderSetup = beforeHosting && currentShape == Shape::Stacked;
	auto placeRows = [&](const WzRect &area) {
		if (current.waitingRoom)
		{
			waitingRoom->setGeometry(area.x(), area.y(), area.width(), area.height());
			waitingRoom->show();
			return;
		}
		if (current.mode == LobbyMode::Setup && current.players.empty())
		{
			// Before hosting, the host's setup takes the players' place, and the note fills the room under it
			// (on its own tab in the Compact size, the setup is with the rules)
			if (narrow)
			{
				emptyRect = area;
				return;
			}
			const int setupH = std::min(setupCard->idealHeight(), area.height());
			setupCard->setGeometry(area.x(), area.y(), area.width(), setupH);
			setupCard->show();
			int restY = area.y() + setupH + gap;
			// (in one column, the map is under the setup, leaving the rules the room beside it)
			if (mapUnderSetup)
			{
				const int mapH = std::min(mapCard->idealHeight(), std::max(0, area.bottom() - restY));
				mapCard->setGeometry(area.x(), restY, area.width(), mapH);
				mapCard->show();
				restY += mapH + gap;
			}
			emptyRect = WzRect(area.x(), restY, area.width(), std::max(0, area.bottom() - restY));
			return;
		}
		const auto &list = (shownPane == Pane::Spectators) ? spectatorList : playerList;
		list->setGeometry(area.x(), area.y(), area.width(), area.height());
		list->show();
	};

	if (narrow)
	{
		placeTabRow(0, W);
		switch (shownPane)
		{
		case Pane::Players:
		case Pane::Spectators:
			placeRows(pane);
			break;
		case Pane::MapAndRules:
		{
			if (mapBesideRules)
			{
				const int mapW = std::min(pane.width() * 2 / 5, pane.height() * 4 / 3);
				mapCard->setGeometry(pane.x(), pane.y(), mapW, pane.height());
				mapCard->show();
				rulesCard->setGeometry(pane.x() + mapW + gap, pane.y(), std::max(0, pane.width() - mapW - gap), pane.height());
				rulesCard->show();
				break;
			}
			const int mapH = std::min(mapCard->idealHeight(), pane.height() / 2);
			mapCard->setGeometry(pane.x(), pane.y(), pane.width(), mapH);
			mapCard->show();
			rulesCard->setGeometry(pane.x(), pane.y() + mapH + gap / 2, pane.width(), std::max(0, pane.height() - mapH - gap / 2));
			rulesCard->show();
			break;
		}
		case Pane::Chat:
			chatBox->setGeometry(pane.x(), pane.y(), pane.width(), pane.height());
			chatBox->show();
			break;
		}
		return;
	}

	// The players' column
	const int leftW = currentShape == Shape::Stacked ? std::max(lobbyScaled(skin, 360), W / 2) : std::max(lobbyScaled(skin, 360), W * 43 / 100);
	if (current.waitingRoom)
	{
		placeRows(WzRect(0, 0, leftW, H));
	}
	else
	{
		placeTabRow(0, leftW);
		const int top = tabRowH + tabRowGap;
		placeRows(WzRect(0, top, leftW, std::max(0, H - top)));
	}

	// The map, the rules and the chat
	const int rx = leftW + gap;
	const int rw = std::max(0, W - rx);
	if (currentShape == Shape::Stacked)
	{
		// One column: the map (its picture kept small, or its thumbnail beside the chat), the rules, the chat
		int y = 0;
		int bottom = H;
		if (chatShown())
		{
			// (a short screen keeps less chat, for the map and the rules)
			const int chatMin = (H >= lobbyScaled(skin, 480)) ? lobbyScaled(skin, 200) : lobbyScaled(skin, 130);
			int chatH = std::max(chatMin, H * 2 / 5);
			if (mapUnderSetup)
			{
				// (the chat opens when hosting starts: the rules get their whole height first, down to two lines of chat)
				chatH = std::max(chatBox->closedMinHeight(), std::min(chatH, H - optionsCard->idealHeight() - gap));
			}
			chatBox->setGeometry(rx, H - chatH, rw, chatH);
			chatBox->show();
			bottom = H - chatH - gap;
		}
		if (!mapUnderSetup)
		{
			const int mapCap = std::min(rw * 3 / 4, bottom * 2 / 5);
			const int mapH = std::min(mapCard->idealHeight(), mapCap);
			mapCard->setGeometry(rx, y, rw, mapH);
			mapCard->show();
			y += mapH + gap;
		}
		// (before hosting, the setup is in the players' column)
		const auto &rules = beforeHosting ? optionsCard : rulesCard;
		rules->setGeometry(rx, y, rw, std::max(0, bottom - y));
		rules->show();
		return;
	}
	const bool setup = LobbyRulesCard::shows(LobbyRulesCard::Part::Setup, current) && !(current.mode == LobbyMode::Setup && current.players.empty());
	auto placeRules = [&](int x, int y, int w, int h) {
		if (setup)
		{
			const int setupH = std::min(setupCard->idealHeight(), h / 2);
			setupCard->setGeometry(x, y, w, setupH);
			setupCard->show();
			y += setupH + gap;
			h -= setupH + gap;
		}
		optionsCard->setGeometry(x, y, w, std::max(0, h));
		optionsCard->show();
	};
	if (!chatShown())
	{
		const int mapW = (rw - gap) / 2;
		mapCard->setGeometry(rx, 0, mapW, H);
		mapCard->show();
		placeRules(rx + mapW + gap, 0, rw - mapW - gap, H);
	}
	else if (war_getLobbyChatLayout() == LOBBY_CHAT_LAYOUT::BESIDE_PLAYERS)
	{
		const int chatW = (rw - gap) / 2;
		chatBox->setGeometry(rx, 0, chatW, H);
		chatBox->show();
		const int colX = rx + chatW + gap;
		const int colW = rw - chatW - gap;
		const int mapH = mapCard->idealHeight();
		mapCard->setGeometry(colX, 0, colW, mapH);
		mapCard->show();
		placeRules(colX, mapH + gap, colW, H - mapH - gap);
	}
	else
	{
		const int topH = H * 57 / 100;
		const int mapW = (rw - gap) / 2;
		mapCard->setGeometry(rx, 0, mapW, topH);
		mapCard->show();
		placeRules(rx + mapW + gap, 0, rw - mapW - gap, topH);
		chatBox->setGeometry(rx, topH + gap, rw, std::max(0, H - topH - gap));
		chatBox->show();
	}
}

void LobbyScreen::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	if (sectionRect.width() > 0)
	{
		sectionText.drawLeft(skin, WzRect(x0 + sectionRect.x(), y0 + sectionRect.y(), sectionRect.width(), sectionRect.height()), c.label);
	}
	if (hintRect.width() > 0)
	{
		hintText.drawRight(skin, WzRect(x0 + hintRect.x(), y0 + hintRect.y(), hintRect.width(), hintRect.height()), c.text2);
	}
	if (emptyRect.width() > 0 && emptyRect.height() >= lobbyScaled(skin, 60))
	{
		skin.drawCard(WzRect(x0 + emptyRect.x(), y0 + emptyRect.y(), emptyRect.width(), emptyRect.height()), MenuState());
		const int h = emptyText.lineSize(skin);
		emptyText.drawCentered(skin, WzRect(x0 + emptyRect.x(), y0 + emptyRect.y() + emptyRect.height() / 2 - h, emptyRect.width(), h), c.text2);
	}
}

// MARK: - Input

void LobbyScreen::run(W_CONTEXT *)
{
	if (dirty || realTime - lastRead >= LOBBY_READ_INTERVAL)
	{
		// (after the screen's run: reading changes the frame's actions, which the frame is running now)
		if (!readScheduled)
		{
			readScheduled = true;
			auto weak = weakSelf();
			widgScheduleTask([weak]() {
				if (auto self = weak.lock())
				{
					self->readScheduled = false;
					self->readRoom();
				}
			});
		}
	}
	else if (shapeKey() != laidOutFor)
	{
		layOut();
	}

	if (W_EDITBOX::currentEditBox() != nullptr || menuOverlayOpen(screenPointer.lock()) || lobbyOpenMenu() || (frameRef() && frameRef()->focusedControl()))
	{
		return;
	}
	// Enter types in the chat where there is one, and Ctrl+Enter (or the gamepad's Enter) is Ready
	const bool chatOpen = chatShown() && chatBox->visible() && chatBox->canType();
	const bool enter = keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER);
	const bool ready = enter && (!chatOpen || keyDown(KEY_LCTRL) || keyDown(KEY_RCTRL) || gamepadButtonPressed(GPAD_BTN_WEST));
	if (keyPressed(KEY_M) && current.canChangeMap && actions.changeMap)
	{
		inputLoseFocus();
		widgScheduleTask(actions.changeMap);
	}
	else if (ready)
	{
		inputLoseFocus();
		auto weak = weakSelf();
		widgScheduleTask([weak]() {
			if (auto self = weak.lock())
			{
				self->primaryAction();
			}
		});
	}
	else if (enter)
	{
		inputLoseFocus();
		chatBox->startTyping();
	}
	else if (chatOpen && !chatBox->typingDismissed() && wzSeemsLikeNonTouchPlatform() && !menuKeyHintsShowGamepad()
		&& !mouseDown(MOUSE_LMB) && !isMouseOverScreenOverlayChild(mouseX(), mouseY()))
	{
		// As the original lobby did: the chat takes the focus while nothing else has it, where there's a keyboard
		// (no virtual keyboard comes up for touch or a gamepad), until Esc ends its typing
		chatBox->startTyping();
	}
}

void LobbyScreen::primaryAction()
{
	if (current.starting)
	{
		return;
	}
	switch (current.mode)
	{
	case LobbyMode::Setup:
		if (current.canStartHosting && actions.startHosting)
		{
			actions.startHosting();
		}
		break;
	case LobbyMode::Skirmish:
	case LobbyMode::Challenge:
		if (!NetPlay.isHost && actions.startHosting && !actions.startHosting())
		{
			break;
		}
		if (!NetPlay.players[selectedPlayer].ready)
		{
			multiLobbyToggleReady(selectedPlayer);
		}
		break;
	case LobbyMode::Host:
	case LobbyMode::Client:
		if (current.youReady || current.canCheckReady) // (Enter, as the disabled button)
		{
			toggleReady();
		}
		break;
	}
	refresh();
}

void LobbyScreen::toggleReady()
{
	multiLobbyToggleReady(selectedPlayer);
	refresh();
}

void LobbyScreen::openPasswordMenu(WIDGET &anchor)
{
	const bool locked = current.passwordSet;
	auto menu = LobbyMenu::make(380);
	menu->addHeader(WzString::fromUtf8(_("Join Password")));
	auto state = LobbyStatusLine::make();
	state->setFont(MenuFont::Body);
	state->set(locked ? MenuIcon::Lock : MenuIcon::LockOpen, WzString::fromUtf8(locked ? _("Password required to join") : _("Open room (anyone can join)")), locked ? currentMenuSkin().colors().gold : currentMenuSkin().colors().good, true);
	menu->addSpace(0.5f);
	menu->addWidget(state);
	menu->addSpace();
	std::weak_ptr<LobbyMenu> weakMenu = menu;
	auto set = [weakMenu](const WzString &text) {
		lobbySetPassword(text.toUtf8().c_str());
		if (auto strongMenu = weakMenu.lock())
		{
			strongMenu->close();
		}
	};
	auto field = LobbyTextField::make(_("Type a password"), MenuIcon::Lock, static_cast<int>(sizeof(NetPlay.gamePassword)) - 1);
	if (locked)
	{
		field->setText(WzString::fromUtf8(NetPlay.gamePassword));
	}
	field->setOnCommit([set](LobbyTextField &, const WzString &text) {
		set(text);
	});
	auto ok = MenuButton::make(_("OK"), MenuButtonKind::Primary);
	std::weak_ptr<LobbyTextField> weakField = field;
	ok->setOnClick([set, weakField](MenuControl &) {
		if (auto strongField = weakField.lock())
		{
			set(strongField->getText());
		}
	});
	menu->addWidget(LobbyFieldRow::make(field, ok));
	menu->addSpace(0.5f);
	if (locked)
	{
		menu->addAction(MenuIcon::LockOpen, WzString::fromUtf8(_("Remove the password")), WzString::fromUtf8(_("Anyone can join")), []() {
			lobbySetPassword("");
		});
	}
	menu->open(anchor);
}

void LobbyScreen::openGameNameMenu(WIDGET &anchor)
{
	auto menu = LobbyMenu::make(420);
	menu->addHeader(WzString::fromUtf8(_("Game name")));
	std::weak_ptr<LobbyMenu> weakMenu = menu;
	auto set = [weakMenu](const WzString &text) {
		lobbySetGameName(text.toUtf8().c_str()); // (refuses an empty or unchanged name)
		if (auto strongMenu = weakMenu.lock())
		{
			strongMenu->close();
		}
	};
	auto field = LobbyTextField::make(_("Game name"), nonstd::nullopt, static_cast<int>(sizeof(game.name)) - 1);
	field->setText(current.gameName);
	field->setOnCommit([set](LobbyTextField &, const WzString &text) {
		set(text);
	});
	auto ok = MenuButton::make(_("OK"), MenuButtonKind::Primary);
	std::weak_ptr<LobbyTextField> weakField = field;
	ok->setOnClick([set, weakField](MenuControl &) {
		if (auto strongField = weakField.lock())
		{
			set(strongField->getText());
		}
	});
	menu->addSpace(0.5f);
	menu->addWidget(LobbyFieldRow::make(field, ok));
	menu->addSpace(0.5f);
	menu->open(anchor, false);
	// (after the popover's own task, which puts the menu on the screen, where the field can take the focus)
	widgScheduleTask([weakField]() {
		if (auto strongField = weakField.lock())
		{
			strongField->startEditing();
		}
	});
}

void LobbyScreen::openYourStatusMenu()
{
	for (const auto *rows : {&playerRows, &spectatorRows})
	{
		for (const auto &row : *rows)
		{
			if (row->slotView().you)
			{
				openStatusMenu(*row);
				return;
			}
		}
	}
}

void LobbyScreen::openStatusMenu(WIDGET &anchor)
{
	const LobbySlotView *you = current.yourSlot();
	if (you == nullptr || !you->canSetPresence)
	{
		return;
	}
	auto weak = weakSelf();
	auto set = [weak](LOBBY_PRESENCE status, uint32_t seconds) {
		return [weak, status, seconds]() {
			multiLobbySetPresence(status, seconds);
			if (auto self = weak.lock())
			{
				self->refresh();
			}
		};
	};
	auto menu = LobbyMenu::make(300);
	menu->addHeader(WzString::fromUtf8(_("Your status")), WzString(), MenuTone::Accent, WzString::fromUtf8(_("Others see it on your row")));
	menu->addPick(WzString::fromUtf8(_("Here")), WzString(), you->presence == LobbyPresence::None, set(LOBBY_PRESENCE::HERE, 0), MenuIcon::User);
	menu->addPick(WzString::fromUtf8(_("Be right back")), WzString(), you->presence == LobbyPresence::BeRightBack && you->presenceUntil == 0, set(LOBBY_PRESENCE::BE_RIGHT_BACK, 0), MenuIcon::Clock);
	menu->addPick(WzString::fromUtf8(_("Away")), WzString(), you->presence == LobbyPresence::Away, set(LOBBY_PRESENCE::AWAY, 0), MenuIcon::Moon);
	menu->addSection(WzString::fromUtf8(_("Back in")));
	for (uint32_t minutes : {2u, 5u, 10u, 15u})
	{
		const WzString label = WzString::fromUtf8(astringf(ngettext("%u minute", "%u minutes", minutes), minutes));
		menu->addPick(label, WzString(), false, set(LOBBY_PRESENCE::BE_RIGHT_BACK, minutes * 60));
	}
	menu->addParagraph(WzString::fromUtf8(_("Checking Ready sets you back to Here.")));
	menu->open(anchor);
}

void LobbyScreen::numberClicked(uint32_t slot)
{
	if ((moving.has_value() && moving.value() == slot) || (swappingSpectator.has_value() && swappingSpectator.value() == slot))
	{
		endMove();
		return;
	}
	const LobbySlotView *row = current.find(slot);
	if (row == nullptr || !row->canMoveSlot || row->moveTargets.empty())
	{
		return;
	}
	swappingSpectator.reset();
	moving = slot;
	showPane(Pane::Players);
	apply();
}

void LobbyScreen::moveHere(uint32_t target)
{
	if (swappingSpectator.has_value())
	{
		multiLobbySwapSpectatorIntoSlot(swappingSpectator.value(), target);
	}
	else if (moving.has_value())
	{
		lobbyRequestSlotMove(moving.value(), target);
	}
	else
	{
		lobbyRequestSlotMove(selectedPlayer, target);
	}
	endMove();
}

void LobbyScreen::endMove()
{
	moving.reset();
	swappingSpectator.reset();
	refresh();
}

void LobbyScreen::openSlotMenu(uint32_t slot)
{
	for (const auto *rows : {&playerRows, &spectatorRows})
	{
		for (const auto &row : *rows)
		{
			if (row->slotView().slot != slot)
			{
				continue;
			}
			const LobbySlotView &view = row->slotView();
			if (view.kind == LobbySlotKind::Human || view.kind == LobbySlotKind::SpectatorSeat)
			{
				openPlayerMenu(slot, *row);
			}
			else
			{
				openSeatMenu(slot, *row);
			}
			return;
		}
	}
}

void LobbyScreen::openSlotDifficultyMenu(uint32_t slot)
{
	for (const auto &row : playerRows)
	{
		if (row->slotView().slot == slot)
		{
			openDifficultyMenu(slot, *row);
			return;
		}
	}
}

void LobbyScreen::startSpectatorSwap(uint32_t spectator)
{
	moving.reset();
	swappingSpectator = spectator;
	showPane(Pane::Players);
	refresh();
}

void LobbyScreen::openAdvancedHosting()
{
	if (!setupCard->openAdvancedHosting())
	{
		rulesCard->openAdvancedHosting();
	}
}

// MARK: - Menus

void LobbyScreen::openSlotCard(uint32_t slot)
{
	for (const auto *rows : {&playerRows, &spectatorRows})
	{
		for (const auto &row : *rows)
		{
			if (row->slotView().slot == slot)
			{
				openPlayerCard(slot, *row);
				return;
			}
		}
	}
}

void LobbyScreen::openPlayerCard(uint32_t slot, WIDGET &anchor)
{
	if (const LobbySlotView *found = current.find(slot))
	{
		lobbyOpenPlayerCard(*found, anchor);
	}
}

/// A color picker for \p slot, with the colors the rules allow
static std::shared_ptr<LobbyColourPicker> colourPicker(uint32_t slot, int selected, const std::function<void (bool)> &picked)
{
	const LobbyRules::State state = currentLobbyRulesState();
	std::vector<bool> available;
	for (uint32_t colour = 0; colour < MAX_PLAYERS_IN_GUI; ++colour)
	{
		available.push_back(static_cast<bool>(lobbyColourRule(state, slot, colour)));
	}
	return LobbyColourPicker::make(selected, available, [slot, picked](int colour) {
		picked(multiLobbyChooseColour(slot, static_cast<uint32_t>(colour)));
	});
}

/// Dims the team that would put every player on one side
static void dimBlockedTeam(MenuChoiceBar &bar, uint32_t slot, int current)
{
	const LobbyRules::State state = currentLobbyRulesState();
	for (size_t team = 0; team < bar.count(); ++team)
	{
		const bool blocked = static_cast<int>(team) != current && LobbyRules::canChooseTeam(state, slot, static_cast<uint32_t>(team)).reason == LobbyRules::Reason::OneTeam;
		bar.setItemDisabled(team, blocked, WzString::fromUtf8(_("Not everyone can be on one team")));
	}
}

std::function<void (bool)> LobbyScreen::pickedCallback()
{
	auto weak = weakSelf();
	return [weak](bool sent) {
		if (auto self = weak.lock())
		{
			// (a pick the rules refused here shows the row's value again at once)
			self->openPicks.pickedAt = sent ? std::max<uint32_t>(1, realTime) : 0;
			self->refresh();
		}
	};
}

void LobbyScreen::openPlayerMenu(uint32_t slot, WIDGET &anchor)
{
	const LobbySlotView *found = current.find(slot);
	if (found == nullptr)
	{
		return;
	}
	const LobbySlotView row = *found;
	auto weak = weakSelf();
	auto refreshLater = [weak]() {
		if (auto self = weak.lock())
		{
			self->refresh();
		}
	};
	auto picked = pickedCallback();
	OpenPicks picks;
	picks.slot = slot;
	std::weak_ptr<WIDGET> weakAnchor = anchor.shared_from_this();

	auto menu = LobbyMenu::make(400);
	WzString badge;
	MenuTone tone = MenuTone::Accent;
	if (row.host)
	{
		badge = WzString::fromUtf8(row.spectator ? _("Spectator host") : _("Host"));
	}
	else if (row.admin)
	{
		badge = WzString::fromUtf8(_("Admin"));
		tone = MenuTone::Gold;
	}
	else if (row.spectator)
	{
		badge = WzString::fromUtf8(_("Spectator"));
		tone = MenuTone::Muted;
	}
	const WzString right = row.spectator ? WzString() : WzString::fromUtf8(astringf(_("Slot %u"), row.number));
	menu->addHeader(row.name, badge, tone, row.detail, right);

	if (row.canChangeTeam && current.teamsShown && current.teamCount > 1)
	{
		std::vector<WzString> teams;
		for (int team = 0; team < current.teamCount; ++team)
		{
			teams.push_back(lobbyTeamName(team));
		}
		auto teamBar = menu->addChoices(WzString::fromUtf8(_("Team")), WzString(), teams, static_cast<size_t>(std::max(0, row.team)), [slot, picked](size_t team) {
			picked(multiLobbyChooseTeam(slot, static_cast<uint32_t>(team)));
		});
		dimBlockedTeam(*teamBar, slot, row.team);
		picks.team = teamBar;
	}
	if (row.canChangeColour)
	{
		auto picker = colourPicker(slot, row.colour, picked);
		picks.colour = picker;
		menu->addRow(WzString::fromUtf8(_("Color")), WzString(), picker);
	}
	if (row.canChangeFaction)
	{
		std::vector<WzString> factions;
		for (int faction = 0; faction < NUM_FACTIONS; ++faction)
		{
			factions.push_back(lobbyFactionName(static_cast<FactionID>(faction)));
		}
		picks.faction = menu->addChoices(WzString::fromUtf8(_("Faction")), WzString::fromUtf8(_("cosmetic")), factions, static_cast<size_t>(row.faction), [slot, picked](size_t faction) {
			picked(multiLobbyChooseFaction(slot, static_cast<FactionID>(faction)));
		});
	}
	if (row.kind == LobbySlotKind::AI && row.canChangeAI)
	{
		menu->addAction(MenuIcon::Cpu, WzString::fromUtf8(_("Change AI")), lobbyAIName(row.ai), [weak, slot, weakAnchor]() {
			auto self = weak.lock();
			auto strongAnchor = weakAnchor.lock();
			if (self && strongAnchor)
			{
				self->openSeatMenu(slot, *strongAnchor);
			}
		});
		if (LobbyRules::canCopyAIToOthers(currentLobbyRulesState(), slot))
		{
			menu->addAction(MenuIcon::Copy, WzString::fromUtf8(_("Copy to the other AIs")), WzString(), [slot, refreshLater]() {
				lobbyCopyAIToOthers(slot);
				refreshLater();
			});
		}
	}
	if (row.canSetFreeChat)
	{
		menu->addToggle(WzString::fromUtf8(_("Can type")), WzString::fromUtf8(_("for everyone")), !row.quickChatOnly, [slot, refreshLater](bool on) {
			lobbySetFreeChat(slot, on);
			refreshLater();
		});
	}
	if (row.canMute)
	{
		menu->addToggle(WzString::fromUtf8(_("Mute")), WzString::fromUtf8(_("just for you")), row.mutedForYou, [slot, refreshLater](bool on) {
			setPlayerMuted(slot, on);
			refreshLater();
		});
	}

	const bool moves = (row.canMoveSlot && !row.moveTargets.empty()) || row.canMoveToSpectators || row.canMoveToPlayers || row.canCopyPlayerId || row.canKick;
	if (moves)
	{
		menu->addDivider();
	}
	if (row.canMoveSlot && !row.moveTargets.empty())
	{
		menu->addAction(MenuIcon::Swap, WzString::fromUtf8(_("Move to another slot")), WzString(), [weak, slot]() {
			if (auto self = weak.lock())
			{
				self->numberClicked(slot);
			}
		});
	}
	if (row.canMoveToSpectators)
	{
		menu->addAction(MenuIcon::Eye, WzString::fromUtf8(row.you ? _("Watch instead") : _("Move to spectators")), row.you ? WzString::fromUtf8(_("move to a spectator seat")) : WzString(), [slot, refreshLater]() {
			multiLobbyMoveToSpectators(slot);
			refreshLater();
		});
	}
	if (row.canMoveToPlayers)
	{
		menu->addAction(MenuIcon::Swap, WzString::fromUtf8(_("Ask to play")), row.you ? WzString::fromUtf8(_("asks the host")) : WzString::fromUtf8(_("asks them first")), [slot, refreshLater]() {
			multiLobbyMoveToPlayers(slot);
			refreshLater();
		});
	}
	if (row.canCopyPlayerId)
	{
		menu->addAction(MenuIcon::Copy, WzString::fromUtf8(_("Copy player ID")), WzString(), [slot]() {
			const auto &identity = getOutputPlayerIdentity(slot);
			if (!identity.empty())
			{
				const std::string b64Identity = identity.idText();
				wzSetClipboardText(b64Identity.c_str());
			}
		});
	}
	if (row.canKick)
	{
		menu->addAction(MenuIcon::UserX, WzString::fromUtf8(_("Kick")), WzString(), [slot, refreshLater]() {
			multiLobbyKickPlayer(slot, false);
			refreshLater();
		}, true);
		menu->addAction(MenuIcon::Ban, WzString::fromUtf8(_("Ban")), WzString(), [slot, refreshLater]() {
			multiLobbyKickPlayer(slot, true);
			refreshLater();
		}, true);
	}
	openPicks = picks;
	menu->open(anchor);
}

void LobbyScreen::openTeamPicker(uint32_t slot, WIDGET &anchor)
{
	const LobbySlotView *found = current.find(slot);
	if (found == nullptr || !found->canChangeTeam || current.teamCount < 2)
	{
		return;
	}
	std::vector<WzString> teams;
	for (int team = 0; team < current.teamCount; ++team)
	{
		teams.push_back(lobbyTeamName(team));
	}
	auto picked = pickedCallback();
	auto menu = LobbyMenu::make(260);
	OpenPicks picks;
	picks.slot = slot;
	auto teamBar = menu->addChoices(WzString::fromUtf8(_("Team")), WzString(), teams, static_cast<size_t>(std::max(0, found->team)), [slot, picked](size_t team) {
		picked(multiLobbyChooseTeam(slot, static_cast<uint32_t>(team)));
	});
	dimBlockedTeam(*teamBar, slot, found->team);
	picks.team = teamBar;
	openPicks = picks;
	menu->open(anchor, false);
}

void LobbyScreen::openColourPicker(uint32_t slot, WIDGET &anchor)
{
	const LobbySlotView *found = current.find(slot);
	if (found == nullptr || !found->canChangeColour)
	{
		return;
	}
	auto picked = pickedCallback();
	auto menu = LobbyMenu::make(340);
	OpenPicks picks;
	picks.slot = slot;
	auto picker = colourPicker(slot, found->colour, picked);
	picks.colour = picker;
	menu->addRow(WzString::fromUtf8(_("Color")), WzString(), picker);
	openPicks = picks;
	menu->open(anchor, false);
}

void LobbyScreen::syncOpenPicks()
{
	// (a pick waits up to two seconds for the host's answer, so it doesn't flick back before the room changes)
	constexpr uint32_t ANSWER_MS = 2000;
	if (openPicks.pickedAt != 0 && realTime - openPicks.pickedAt < ANSWER_MS)
	{
		return;
	}
	openPicks.pickedAt = 0;
	const LobbySlotView *row = current.find(openPicks.slot);
	if (row == nullptr)
	{
		return;
	}
	if (auto team = openPicks.team.lock())
	{
		team->setSelectedIndex(static_cast<size_t>(std::max(0, row->team)));
		dimBlockedTeam(*team, openPicks.slot, row->team);
	}
	if (auto colour = openPicks.colour.lock())
	{
		colour->setSelected(row->colour);
	}
	if (auto faction = openPicks.faction.lock())
	{
		faction->setSelectedIndex(static_cast<size_t>(row->faction));
	}
}

void LobbyScreen::openSeatMenu(uint32_t slot, WIDGET &anchor)
{
	const LobbySlotView *found = current.find(slot);
	if (found == nullptr)
	{
		return;
	}
	const LobbySlotView row = *found;
	auto weak = weakSelf();
	auto refreshLater = [weak]() {
		if (auto self = weak.lock())
		{
			self->refresh();
		}
	};
	const LobbyRules::AISlotChoices choices = LobbyRules::aiSlotChoices(currentLobbyRulesState(), slot);
	auto menu = LobbyMenu::make(340);
	menu->addHeader(WzString::fromUtf8(astringf(_("Slot %u"), row.number)), WzString(), MenuTone::Accent);
	if (row.youCanMoveHere)
	{
		menu->addAction(MenuIcon::Swap, WzString::fromUtf8(_("Move here")), WzString(), [weak, slot]() {
			if (auto self = weak.lock())
			{
				self->moveHere(slot);
			}
		});
		menu->addDivider();
	}
	if (choices.open)
	{
		menu->addPick(WzString::fromUtf8(_("Open")), WzString::fromUtf8(_("Players may join")), row.kind == LobbySlotKind::Open && !row.spectator, [slot, refreshLater]() {
			multiLobbySetSlotEmpty(slot, LobbyEmptySlot::Open);
			refreshLater();
		});
	}
	if (choices.closed)
	{
		menu->addPick(WzString::fromUtf8(_("Closed")), WzString::fromUtf8(_("Leave this slot unused")), row.kind == LobbySlotKind::Closed, [slot, refreshLater]() {
			multiLobbySetSlotEmpty(slot, LobbyEmptySlot::Closed);
			refreshLater();
		});
	}
	if (choices.spectator)
	{
		menu->addPick(WzString::fromUtf8(_("Spectators")), WzString::fromUtf8(_("Spectators may join")), row.kind == LobbySlotKind::Open && row.spectator, [slot, refreshLater]() {
			multiLobbySetSlotEmpty(slot, LobbyEmptySlot::OpenToSpectators);
			refreshLater();
		});
	}
	if (choices.ais)
	{
		menu->addSection(WzString::fromUtf8(_("AIs")));
		const auto &ais = getAIData();
		for (size_t i = 0; i < ais.size(); ++i)
		{
			const int8_t ai = static_cast<int8_t>(i);
			menu->addPick(WzString::fromUtf8(ais[i].name), WzString(), row.kind == LobbySlotKind::AI && row.ai == ai, [slot, ai, refreshLater]() {
				multiLobbySetSlotAI(slot, ai);
				refreshLater();
			}, MenuIcon::Cpu, ais[i].tip);
		}
	}
	menu->open(anchor);
}

void LobbyScreen::openDifficultyMenu(uint32_t slot, WIDGET &anchor)
{
	const LobbySlotView *found = current.find(slot);
	if (found == nullptr)
	{
		return;
	}
	const LobbySlotView row = *found;
	auto weak = weakSelf();
	auto refreshLater = [weak]() {
		if (auto self = weak.lock())
		{
			self->refresh();
		}
	};
	std::weak_ptr<WIDGET> weakAnchor = anchor.shared_from_this();
	auto menu = LobbyMenu::make(320);
	menu->addHeader(WzString::fromUtf8(_("Difficulty")), WzString(), MenuTone::Accent, lobbyAIName(row.ai));
	const AIDifficulty levels[] = {AIDifficulty::EASY, AIDifficulty::MEDIUM, AIDifficulty::HARD, AIDifficulty::INSANE};
	const char *hints[] = {N_("Starts disadvantaged"), N_("Plays nice"), N_("No holds barred"), N_("Starts with advantages")};
	const auto &ais = getAIData();
	for (size_t i = 0; i < 4; ++i)
	{
		const AIDifficulty level = levels[i];
		std::string tip;
		const size_t tipIndex = static_cast<size_t>(level);
		if (row.ai >= 0 && static_cast<size_t>(row.ai) < ais.size() && tipIndex < 5)
		{
			tip = ais[static_cast<size_t>(row.ai)].difficultyTips[tipIndex];
		}
		menu->addPick(lobbyDifficultyName(level), WzString::fromUtf8(gettext(hints[i])), row.difficulty == level, [slot, level, refreshLater]() {
			lobbySetDifficulty(slot, level);
			refreshLater();
		}, nonstd::nullopt, tip);
	}
	if (row.canChangeAI)
	{
		menu->addDivider();
		menu->addAction(MenuIcon::Cpu, WzString::fromUtf8(_("Change AI")), lobbyAIName(row.ai), [weak, slot, weakAnchor]() {
			auto self = weak.lock();
			auto strongAnchor = weakAnchor.lock();
			if (self && strongAnchor)
			{
				self->openSeatMenu(slot, *strongAnchor);
			}
		});
		if (LobbyRules::canCopyAIToOthers(currentLobbyRulesState(), slot))
		{
			menu->addAction(MenuIcon::Copy, WzString::fromUtf8(_("Copy to the other AIs")), WzString(), [slot, refreshLater]() {
				lobbyCopyAIToOthers(slot);
				refreshLater();
			});
		}
	}
	menu->open(anchor);
}

// MARK: - For tests

std::vector<std::pair<std::string, WzRect>> LobbyScreen::parts() const
{
	std::vector<std::pair<std::string, WzRect>> result;
	auto add = [&result](const std::string &name, const std::shared_ptr<WIDGET> &widget) {
		if (widget && widget->parent() && widget->visible() && widget->width() > 0)
		{
			result.emplace_back(name, WzRect(widget->screenPosX(), widget->screenPosY(), widget->width(), widget->height()));
		}
	};
	add("tabs", tabs);
	add("watchInstead", watchButton);
	add("askToPlay", askButton);
	add("addSeat", addSeatButton);
	add("waitingRoom", waitingRoom);
	add("map", mapCard);
	add("setup", setupCard);
	add("options", optionsCard);
	add("rules", rulesCard);
	add("chat", chatBox);
	add("primary", primaryButton);
	add("leave", leaveButton);
	const auto &rows = (shownPane == Pane::Spectators) ? spectatorRows : playerRows;
	const auto &list = (shownPane == Pane::Spectators) ? spectatorList : playerList;
	if (list->visible())
	{
		add("rows", list);
		for (size_t i = 0; i < rows.size(); ++i)
		{
			const std::string prefix = astringf("row%zu", i);
			add(prefix, rows[i]);
			for (const auto &part : rows[i]->parts())
			{
				result.emplace_back(prefix + "." + part.first, part.second);
			}
		}
	}
	if (waitingRoom->visible())
	{
		add("waitingRoom.you", waitingRoom->yourRow);
		add("waitingRoom.host", waitingRoom->hostRow);
	}
	if (mapCard->visible())
	{
		for (const auto &part : mapCard->parts())
		{
			result.emplace_back("map." + part.first, part.second);
		}
	}
	if (chatBox->visible())
	{
		for (const auto &part : chatBox->parts())
		{
			result.emplace_back("chat." + part.first, part.second);
		}
	}
	return result;
}
