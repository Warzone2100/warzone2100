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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYSCREEN_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYSCREEN_H__

/**
 * The lobby screen, for a skirmish, a challenge, the host's setup and a network game alike: the players and
 * spectators, the map, the rules and the chat in a full-width panel, and the Ready button that starts the game once
 * everyone is ready.
 *
 * The chat goes under the map and the rules, or beside the players (the "Lobby chat" setting). The Compact size shows
 * one of Players, Spectators, Map and rules, and Chat at a time. A player in a blind lobby's simple waiting room sees
 * only the host and themselves.
 *
 * The screen reads the room through the lobby model a few times a second, and lays itself out again only when what it
 * shows changes shape. Every change goes through the lobby's actions, which check the lobby rules.
 */

#include "lobbymodel.h"
#include "lobbywidgets.h"

#include "src/titleui/menu/menuwidgets.h"

#include <functional>
#include <memory>
#include <vector>

class MenuScreenFrame;
class MenuFadeScrollList;
class LobbyRow;
class LobbyMapCard;
class LobbyRulesCard;
class LobbyChat;
class LobbyWaitingRoom;
class LobbyHeaderBadges;
class LobbyRoomHeader;
class LobbyIconChip;
class MenuTextLine;
class LobbyColourPicker;

/// What the screen asks of the lobby's controller
struct LobbyScreenActions
{
	std::function<void ()> leave;
	std::function<bool ()> startHosting;
	std::function<void ()> changeMap;
	std::function<void ()> openLimits;
	std::function<void ()> openHostOptions;
	std::function<bool ()> spectatorHost;
	std::function<void (bool spectator)> setHostRole;
	std::function<void (BLIND_MODE mode)> setBlindMode;
};

class LobbyScreen : public WIDGET
{
public:
	enum class Pane : uint8_t
	{
		Players,
		Spectators,
		MapAndRules, ///< the Compact size's tabs
		Chat,
	};

	static std::shared_ptr<LobbyScreen> make(const LobbyScreenActions &actions);
	~LobbyScreen() override;

	/// Hands over the screen's frame (the lobby is its content), to attach to the title screen. The screen keeps only
	/// a weak reference, as the frame holds the screen
	std::shared_ptr<MenuScreenFrame> takeFrame();
	const std::shared_ptr<LobbyChat> &chat() const { return chatBox; }
	const LobbyView &view() const { return current; }

	/// Reads the room again at the next run (else it does a few times a second)
	void refresh();
	/// Reads the room now (not while the screen's frame runs, as reading changes the frame's actions)
	void readRoom();
	/// The host's swap of a spectator who asked to play while no player slot is open: player rows offer Swap here
	void startSpectatorSwap(uint32_t spectator);
	nonstd::optional<uint32_t> spectatorSwap() const { return swappingSpectator; }
	void endMove();
	/// Starts moving the slot's player, as a click on its number does
	void startMove(uint32_t slot) { numberClicked(slot); }
	/// The host's Advanced hosting popover, before hosting starts
	void openAdvancedHosting();
	/// Opens the slot's menu (its player's, or the seat's), as its row's button does
	void openSlotMenu(uint32_t slot);
	/// Opens the difficulty menu of the slot's AI, as its row's difficulty button does
	void openSlotDifficultyMenu(uint32_t slot);
	/// Opens the player card of the slot's player (as a click on their mark or name)
	void openSlotCard(uint32_t slot);
	/// Opens your status menu, as the button beside your Ready does
	void openYourStatusMenu();
	void showPane(Pane pane);
	Pane pane() const { return shownPane; }

	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;
	void display(int xOffset, int yOffset) override;

	/// Each visible part's name and rectangle on the screen, for tests
	std::vector<std::pair<std::string, WzRect>> parts() const;

private:
	void initialize(const LobbyScreenActions &actions);
	void apply();
	/// The tabs and the rules cards, which differ between shapes
	void applyShape();
	void applyRows(const std::shared_ptr<MenuFadeScrollList> &list, std::vector<std::shared_ptr<LobbyRow>> &rows, const std::vector<LobbySlotView> &slots);
	void applyHeader();
	void applyActions();
	void layOut();
	void primaryAction();
	void numberClicked(uint32_t slot);
	void moveHere(uint32_t target);
	void openPlayerMenu(uint32_t slot, WIDGET &anchor);
	void openTeamPicker(uint32_t slot, WIDGET &anchor);
	void openColourPicker(uint32_t slot, WIDGET &anchor);
	/// Sets an open popover's team, color and faction back to the room's, once the host had time to answer a pick
	void syncOpenPicks();
	/// For a pick in a popover of openPicks: notes that it waits for the host, and refreshes the screen
	std::function<void (bool)> pickedCallback();
	void openPlayerCard(uint32_t slot, WIDGET &anchor);
	void openSeatMenu(uint32_t slot, WIDGET &anchor);
	void openDifficultyMenu(uint32_t slot, WIDGET &anchor);
	/// Your Ready (Ready also ends Be right back or Away)
	void toggleReady();
	/// Your status: Here, Be right back, Away, Back in N minutes
	void openStatusMenu(WIDGET &anchor);
	void openPasswordMenu(WIDGET &anchor);
	void openGameNameMenu(WIDGET &anchor);
	bool compact() const;
	/// How the screen is split: the players beside the map, the rules and the chat (Columns), the players beside the
	/// map over the rules and the chat (Stacked, when the columns don't fit), or a tab for each (Tabs, when neither does)
	enum class Shape { Columns, Stacked, Tabs };
	Shape shape() const;
	bool chatShown() const;
	std::weak_ptr<LobbyScreen> weakSelf();
	std::string shapeKey() const;

	LobbyScreenActions actions;
	LobbyView current;
	bool hasView = false;
	bool dirty = true;
	bool readScheduled = false;
	uint32_t lastRead = 0;
	/// The controls of the open popover that picks a slot's team, color or faction
	struct OpenPicks
	{
		uint32_t slot = 0;
		std::weak_ptr<MenuChoiceBar> team;
		std::weak_ptr<LobbyColourPicker> colour;
		std::weak_ptr<MenuChoiceBar> faction;
		uint32_t pickedAt = 0; ///< when one was picked (0: none waiting for the host)
	};
	OpenPicks openPicks;
	std::string laidOutFor;
	Shape appliedShape = Shape::Columns; ///< the shape the tabs and cards were last filled for
	Pane shownPane = Pane::Players;
	bool chosePaneFirst = false; ///< whether the first pane to show in tabs was chosen
	nonstd::optional<uint32_t> moving;           ///< the slot being moved (its number was clicked)
	nonstd::optional<uint32_t> swappingSpectator;
	nonstd::optional<bool> youWereWatching;      ///< whether you were in the spectators list at the last read

	std::shared_ptr<MenuScreenFrame> frameRef() const { return screenFrame.lock(); }

	std::weak_ptr<MenuScreenFrame> screenFrame;
	std::shared_ptr<MenuScreenFrame> heldFrame; ///< until takeFrame()
	std::shared_ptr<LobbyHeaderBadges> headerBadges;
	std::shared_ptr<LobbyRoomHeader> roomHeader;   ///< a network game's header at the right (in place of the badges)
	std::shared_ptr<LobbyIconChip> titleEdit;      ///< renames the game, after its name in the title (the host's)
	bool roomHeaderShown = false;
	bool titleEditShown = false;
	std::shared_ptr<MenuChoiceBar> tabs;
	std::vector<Pane> tabPanes;
	std::shared_ptr<MenuButton> watchButton;
	std::shared_ptr<MenuButton> askButton;
	std::shared_ptr<MenuButton> addSeatButton;
	std::shared_ptr<MenuFadeScrollList> playerList;
	std::shared_ptr<MenuFadeScrollList> spectatorList;
	std::vector<std::shared_ptr<LobbyRow>> playerRows;
	std::vector<std::shared_ptr<LobbyRow>> spectatorRows;
	std::shared_ptr<LobbyWaitingRoom> waitingRoom;
	std::shared_ptr<LobbyMapCard> mapCard;
	std::shared_ptr<LobbyRulesCard> setupCard;
	std::shared_ptr<LobbyRulesCard> optionsCard;
	std::shared_ptr<LobbyRulesCard> rulesCard; ///< setup and options together, when the screen isn't in columns
	std::shared_ptr<LobbyChat> chatBox;

	std::shared_ptr<MenuButton> primaryButton;
	std::shared_ptr<MenuButton> leaveButton;
	std::shared_ptr<MenuTextLine> noteLine;
	std::string actionsFor;
	LobbyRowActions rowActionsStore;
	WzString shownTitle;
	WzString shownCrumb;
	MenuText hintText{MenuFont::Small};
	MenuText sectionText{MenuFont::Eyebrow};
	MenuText emptyText{MenuFont::Body};
	WzRect hintRect;
	WzRect sectionRect;
	WzRect emptyRect;
};

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYSCREEN_H__
