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


#ifndef __INCLUDED_SRC_TITLEUI_JOINDIALOGS_H__
#define __INCLUDED_SRC_TITLEUI_JOINDIALOGS_H__

/**
 * The menus' join dialogs, in the skin's dialog frame over a scrim: a join attempt's steps (with Cancel), the
 * password prompt, and why the join failed (the game is full, the versions differ, the host didn't answer in time,
 * the host refused the player), each with the game's card.
 * After a lobby closes under the player, the same dialog says why (kicked, the host quit).
 *
 * MenuJoinPresenter shows a join attempt (joiningscreen.h runs it). showJoinNotice() shows a dialog on its own.
 */

#include "../screens/joiningscreen.h"
#include "menu/menuwidgets.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class JoinDialogPanel;

/// The game a dialog is about, for its card and its retries
struct JoinDialogGame
{
	WzString name;
	WzString line;               ///< "host · map · n / m players"
	WzString hostVersion;        ///< the host's version, if known
	bool spectatorSeats = false; ///< a spectator seat was free
	bool viaLobby = true;        ///< joined through the lobby server (else by address)
	WzString mapName;            ///< its map, for the map's picture (empty: none)
	std::string mapHash;
};

/// Starts the join again: as a spectator, or as before
typedef std::function<void (bool asSpectator)> JoinRetry;

class MenuJoinPresenter : public JoinAttemptPresenter
{
public:
	/// Without a `retry` the dialog offers no "Try again"
	MenuJoinPresenter(const JoinDialogGame &game, bool asSpectator, const JoinRetry &retry);

	void attach(WIDGET &root) override;
	void joinRedirected(const WzString &hostName) override;
	PIELIGHT backdropColor() const override;
	void relayout() override;
	void joinStepReached(JoinStep step, const WzString &status) override;
	void joinNeedsPassword(bool rejected, const std::function<void (const WzString &password)> &submit) override;
	void joinNeedsLobbyErrorResolve(const std::shared_ptr<WIDGET> &resolveWidget) override;
	void joinFailed(const JoinFailure &failure) override;

	/// The dialog (for tests), while the attempt's overlay is open
	std::shared_ptr<JoinDialogPanel> panel() const { return dialog.lock(); }

private:
	JoinDialogGame game;
	bool asSpectator = false;
	JoinRetry retry;
	std::weak_ptr<JoinDialogPanel> dialog; ///< owned by the overlay's root
};

/// What a notice dialog says
enum class JoinNoticeKind : uint8_t
{
	Kicked,       ///< the host kicked us from its lobby (`message`: the host's reason)
	HostQuit,     ///< the host's lobby closed
	WrongVersion, ///< the game is for another version (before any join attempt)
};

/// Shows a notice dialog over the menus, on its own overlay screen (Close or Esc closes it). Returns the screen
std::shared_ptr<W_SCREEN> showJoinNotice(const JoinDialogGame &game, JoinNoticeKind kind, const WzString &message = WzString());

/// One part of a join dialog, for tests: what it is and where (screen coordinates)
struct JoinDialogPart
{
	std::string name; ///< ex. "dialog", "dialog:title", "dialog:button:Cancel"
	WzRect rect;
	std::string text;
	int minHeight = 0;
};

/// The parts of the join dialog open now, if any
std::vector<JoinDialogPart> describeJoinDialog();

/// Puts a dialog in each state without a join, for tests: "connecting", "password", "password-wrong", "full",
/// "version", "timeout", "refused", "kicked", "hostquit" (and "" closes it). Returns false for an unknown state
bool showJoinDialogForTest(const JoinDialogGame &game, const std::string &state);

#endif // __INCLUDED_SRC_TITLEUI_JOINDIALOGS_H__
