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

#ifndef __INCLUDED_SRC_TITLEUI_PROFILE_KNOWNPLAYERSDIALOG_H__
#define __INCLUDED_SRC_TITLEUI_PROFILE_KNOWNPLAYERSDIALOG_H__

/**
 * Known players: everyone this computer has verified, as a screen of its own over the current one (Your profile, or
 * the lobby, which it mustn't leave). A list at the left, with a search, filters and a sort, and the chosen player at the
 * right: your alias and note for them, Mute, what your game saw of them, and Forget.
 */

#include "lib/framework/geometry.h"
#include "lib/framework/identity.h"
#include "lib/framework/wzstring.h"

#include <nonstd/optional.hpp>

#include <string>
#include <vector>

/// Opens it, with \p select chosen (if it's listed, else the first player), and \p crumbs over its title (the screens
/// it was opened from)
void knownPlayersOpen(const IdentityId &select, const std::vector<WzString> &crumbs);
void knownPlayersClose();
/// Where it is, while it's open (for tests)
nonstd::optional<WzRect> knownPlayersRect();
/// Types \p text in its search (for tests)
void knownPlayersSearchForTest(const std::string &text);
/// The players it lists (for tests)
std::vector<IdentityId> knownPlayersListedForTest();

#endif // __INCLUDED_SRC_TITLEUI_PROFILE_KNOWNPLAYERSDIALOG_H__
