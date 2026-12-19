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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYPLAYERCARD_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYPLAYERCARD_H__

/**
 * The player card: what a click on a player's mark or name in the lobby shows. Their mark, name, fingerprint and
 * player ID (with a check when this client verified it, and a copy button), a warning when this client first saw
 * their old ID carried on by another ID, what this computer saw of them (times met, games with and against you,
 * other names), and then, marked as not checked, the games, wins and losses their own game reports, with their ranks.
 */

#include "lobbymodel.h"

#include <functional>
#include <memory>

class LobbyTextArea;
class WIDGET;

/// Opens the card for the row under \p anchor (closing any lobby menu open). \p editing: with the fields for your
/// alias and note open (ex. for tests)
void lobbyOpenPlayerCard(const LobbySlotView &row, WIDGET &anchor, bool editing = false);

// The card's parts, for the Known players screen
/// The mark, the name (or your alias, then their name), the fingerprint and the ID
std::shared_ptr<WIDGET> lobbyMakePlayerCardHeader(const LobbySlotView &row);
/// A section's start, in the card's look: a divider (unless not \p divider) and the label (if any)
std::shared_ptr<WIDGET> lobbyMakePlayerCardSection(const WzString &label, bool divider = true);
/// The count of \p field's characters at the right, and \p left at the left (ex. "Noted 30 Nov 2026")
std::shared_ptr<WIDGET> lobbyMakePlayerCardCount(const std::shared_ptr<LobbyTextArea> &field, int limit, const WzString &left);
/// "You and <name>": what this computer saw of \p id with you (\p me), each part passed to \p add
void lobbyAddPlayerCardHistory(const std::function<void (const std::shared_ptr<WIDGET> &)> &add, const IdentityId &id, const IdentityId &me, const WzString &name, const WzString &alias);

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYPLAYERCARD_H__
