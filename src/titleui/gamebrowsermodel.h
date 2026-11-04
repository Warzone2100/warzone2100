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


#ifndef __INCLUDED_SRC_TITLEUI_GAMEBROWSERMODEL_H__
#define __INCLUDED_SRC_TITLEUI_GAMEBROWSERMODEL_H__

/**
 * The Multiplayer screen's game list: what each lobby listing is (compatible, full, IPv6-only...), the filters and
 * the search that choose which listings show, and the words the table shows for a listing.
 */

#include "lib/framework/frame.h"
#include "lib/framework/vector.h"
#include "lib/netplay/netlobby.h"

#include "../ai.h"
#include "../multiplaydefs.h"

#include <string>
#include <vector>

#include <nonstd/optional.hpp>

constexpr size_t GAME_BROWSER_ALLIANCE_TYPES = static_cast<size_t>(ALLIANCE_TYPE_MAX) + 1;

struct GameBrowserFilters
{
	bool hideFull = false;
	bool hideLocked = false;
	bool hideEmpty = false;
	bool hideModded = false;
	bool hideIPv6Only = false;
	bool hideIncompatible = true;
	/// A bit for each AllianceType that shows
	uint8_t alliances = (1 << GAME_BROWSER_ALLIANCE_TYPES) - 1;

	bool showsAlliances(AllianceType type) const { return (alliances & (1 << static_cast<int>(type))) != 0; }
	void setShowsAlliances(AllianceType type, bool value);
	/// How many filters hide games (the hidden alliance types count as one), for the Filters button
	int activeCount() const;
	bool operator==(const GameBrowserFilters &other) const;
	bool operator!=(const GameBrowserFilters &other) const { return !(*this == other); }
};

/// The filters as they start (Hide IPv6-only games from the config)
GameBrowserFilters gameBrowserDefaultFilters();
/// The filters chosen, kept while the game runs. Setting them saves Hide IPv6-only games to the config
const GameBrowserFilters &gameBrowserFilters();
void gameBrowserSetFilters(const GameBrowserFilters &filters);

/// What the table needs to know about a listing, worked out once for each listing the lobby sends
struct GameBrowserListingInfo
{
	bool compatible = true;      ///< its netcode version is ours
	bool newerVersion = false;   ///< its netcode version is newer than ours
	bool ipv6Only = false;
	bool ipv6Disabled = false;   ///< IPv6-only, and IPv6 is off in the options
	bool full = false;           ///< no player seat free
	bool empty = false;          ///< no players (and not a matchmaking room)
	bool spectatorSeats = false; ///< a spectator seat is free
	bool matchmaking = false;    ///< a blind room that shows no players
	nonstd::optional<AllianceType> alliances;
	BLIND_MODE blindMode = BLIND_MODE::NONE;
};

GameBrowserListingInfo gameBrowserListingInfo(const netlobby::GameListing &listing);

/// Whether a listing shows with the filters and the search (lowercase, matched against the game's, the host's and
/// the map's names)
bool gameBrowserShows(const netlobby::GameListing &listing, const GameBrowserListingInfo &info, const GameBrowserFilters &filters, const WzString &searchLower);

/// "FFA", "Alliances", "Teams", "Teams (No Shared Res)"
WzString gameBrowserAlliancesLabel(nonstd::optional<AllianceType> type);
/// "Blind game", "Blind lobby", or empty
WzString gameBrowserBlindLabel(BLIND_MODE mode);
/// "No VTOL", "No tanks", "No cyborgs", for the limits the host set
std::vector<WzString> gameBrowserLimitLabels(const netlobby::GameDetails &details);
/// The listing's map as the table shows it ("Matchmaking" for a matchmaking room)
WzString gameBrowserMapLabel(const netlobby::GameListing &listing, const GameBrowserListingInfo &info);
/// "Pastor · Bananas · 6 / 8 players", for a game's card in a dialog
WzString gameBrowserCardLine(const netlobby::GameDetails &details);

#endif // __INCLUDED_SRC_TITLEUI_GAMEBROWSERMODEL_H__
