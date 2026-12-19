/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
/** \file
 *  Multiplayer Options Title UI. Used for skirmish, challenge and online skirmish options UIs.
 */

#ifndef __INCLUDED_SRC_TITLEUI_MULTIPLAYER_H__
#define __INCLUDED_SRC_TITLEUI_MULTIPLAYER_H__

#include "../wrappers.h"
#include "titleui.h"

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

class LobbyScreen;
class MenuScreenFrame;
struct LEVEL_DATASET; // forward-declare

class WzMultiplayerOptionsTitleUI : public WzTitleUI
{
public:
	WzMultiplayerOptionsTitleUI(std::shared_ptr<WzTitleUI> parent);
	virtual ~WzMultiplayerOptionsTitleUI();
	virtual void start() override;
	virtual TITLECODE run() override;
	virtual void render() override;

	enum class MultiMessagesResult
	{
		Continue,
		StoppedJoining
	};
	MultiMessagesResult frontendMultiMessages(bool running);

	/// Has the lobby screen pick a player's slot for the spectator to swap into (the host's answer to their request)
	void openPlayerSlotSwapChooser(uint32_t playerIndex);
	optional<uint32_t> playerSlotSwapChooserOpenForPlayer() const;

	void openMapChooser();

	// Applies mapData as the game's map: host-side validation, game.* settings,
	// preview reload, player-settings reload, slot fixups for smaller maps, lobby
	// options rebuild, and (host + comms) option broadcast.
	// Returns false if a host-side validation check rejected the change.
	bool applySelectedMap(LEVEL_DATASET *mapData);

	void screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;

	/// Has the lobby screen read the room again
	void updatePlayers();
	void updateGameOptions();

	std::shared_ptr<WzTitleUI> getParentTitleUI();

	bool getOption_SpectatorHost();
	void setOption_SpectatorHost(bool value);

	/**
	 * Starts hosting. Used as an action for "Host Game" button. Another place where this is used is for
	 * activating the host immediately when entering the multiplayer menu with a challenge active.
	 */
	bool startHost();

	/// Leaves the lobby (as Esc): closes the game or leaves it, and goes back to the screen before
	void leave();

	/// The lobby screen (when up)
	const std::shared_ptr<LobbyScreen> &getLobbyScreen() const { return lobbyScreen; }

private:
	void handleKickRedirect(uint8_t kickerPlayerIdx, const std::string& redirectString);

	/// Puts up the lobby screen, and points the room's messages at its chat
	void makeLobbyScreen(bool bReenter);
	void dropLobbyScreen();

	std::shared_ptr<WzTitleUI> parent;
	std::shared_ptr<LobbyScreen> lobbyScreen;
	std::shared_ptr<MenuScreenFrame> lobbyFrame;
	bool performedFirstStart = false;
};

#endif
