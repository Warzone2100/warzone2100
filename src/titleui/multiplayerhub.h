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


#ifndef __INCLUDED_SRC_TITLEUI_MULTIPLAYERHUB_H__
#define __INCLUDED_SRC_TITLEUI_MULTIPLAYERHUB_H__

/**
 * The Multiplayer screen: the lobby server's games in a table (players and spectators, the game and its host, the
 * map, alliances, limits and mods, with Join and Spectate on each row), a search, the filters popover, Join by
 * address, Host game, the lobby's notices, and the player's name and stars.
 *
 * Joining shows its steps, the password prompt and any failure in the menus' dialogs (joindialogs.h). After a lobby
 * joined from here closes under the player (kicked, the host quit), this screen shows why when it opens again.
 *
 * Keys: Esc goes back, Enter joins the chosen game, F5 refreshes the list, H hosts a game.
 */

#include "titleui.h"
#include "lib/framework/geometry.h"
#include "lib/netplay/netlobby.h"

#include <memory>
#include <string>
#include <vector>

struct W_SCREEN;
class MultiplayerHubForm;

/// One part of the Multiplayer screen, for tests: what it is, where (screen coordinates), and its text
struct MultiplayerHubPart
{
	std::string name;  ///< ex. "panel", "toolbar:host", "row:<game id>", "notices"
	WzRect rect;
	bool shown = true;
	bool lit = false;  ///< the chosen row
	int minHeight = 0; ///< the least height it may have (touch targets), 0 if none
	std::string text;
};

/// Why the player left a lobby they had joined
enum class LobbyLeftReason : uint8_t
{
	Kicked,
	HostQuit,
};

class WzMultiplayerHubTitleUI : public WzTitleUI
{
public:
	/// Back returns to `parent` when it is the main menu
	explicit WzMultiplayerHubTitleUI(const std::shared_ptr<WzTitleUI> &parent = nullptr);
	void start() override;
	TITLECODE run() override;
	void render() override;
	void screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;

	/// Says why the player left a lobby joined from here, in a dialog when this screen next starts
	void noteLeftLobby(LobbyLeftReason reason, const WzString &message);

	// For tests
	const std::shared_ptr<MultiplayerHubForm> &getForm() const { return form; }
	std::vector<MultiplayerHubPart> describe() const;
	/// Shows these games and notices in place of the lobby server's (no more fetches)
	void showListings(const netlobby::ListResponse &response);
	void setSearch(const WzString &text);
	/// Opens or closes the filters popover, or the Join by address popover
	void showFilters(bool show);
	void showJoinByAddress(bool show);
	/// Chooses the row at this place in the list (or none), as a click would (no focus ring)
	void chooseRow(int index);

private:
	std::shared_ptr<W_SCREEN> screen;
	std::shared_ptr<MultiplayerHubForm> form;
	std::shared_ptr<WzTitleUI> mainMenu;
	bool hasPendingNotice = false;
	LobbyLeftReason pendingReason = LobbyLeftReason::HostQuit;
	WzString pendingMessage;
};

/// The screen to show after the player leaves a joined lobby with a message: the Multiplayer screen when they
/// joined from it (it shows the message in a dialog), else a message box before `parent`
std::shared_ptr<WzTitleUI> makeLobbyLeftTitleUI(const std::shared_ptr<WzTitleUI> &parent, LobbyLeftReason reason, const WzString &title, const WzString &message);

#endif // __INCLUDED_SRC_TITLEUI_MULTIPLAYERHUB_H__
