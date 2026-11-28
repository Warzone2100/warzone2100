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
/** \file
 *  The Multiplayer screen's hover popovers: a game's host, its limits and mods, and its map
 */

#ifndef __INCLUDED_SRC_TITLEUI_HUBGAMEPOPOVERS_H__
#define __INCLUDED_SRC_TITLEUI_HUBGAMEPOPOVERS_H__

#include "lib/framework/wzstring.h"
#include "lib/netplay/netlobby.h"
#include "lib/widget/widget.h"

#include <memory>

/// A game's limits, then its mods: each one's name, whether it's here already, and its hash
std::shared_ptr<WIDGET> hubMakeLimitsModsCard(const netlobby::GameDetails &details, const std::vector<WzString> &limits);
/// A game's map: its picture, its players and `mode` (the alliances and blind mode), its details, and whether the
/// player has it
std::shared_ptr<WIDGET> hubMakeMapCard(const netlobby::GameDetails &details, const WzString &mode);

/// A game's host: their mark, name, fingerprint and ID
std::shared_ptr<WIDGET> hubMakeHostCard(const netlobby::GameDetails &details);

#endif // __INCLUDED_SRC_TITLEUI_HUBGAMEPOPOVERS_H__
