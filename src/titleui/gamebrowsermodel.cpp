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


#include "gamebrowsermodel.h"

#include "lib/netplay/netplay.h"

#include "../warzoneconfig.h"

#include <algorithm>

static GameBrowserFilters currentFilters;
static bool filtersLoaded = false;

void GameBrowserFilters::setShowsAlliances(AllianceType type, bool value)
{
	const uint8_t bit = static_cast<uint8_t>(1 << static_cast<int>(type));
	alliances = value ? static_cast<uint8_t>(alliances | bit) : static_cast<uint8_t>(alliances & ~bit);
}

int GameBrowserFilters::activeCount() const
{
	int count = 0;
	for (bool hides : {hideFull, hideLocked, hideEmpty, hideModded, hideIPv6Only, hideIncompatible})
	{
		count += hides ? 1 : 0;
	}
	const uint8_t all = (1 << GAME_BROWSER_ALLIANCE_TYPES) - 1;
	if ((alliances & all) != all)
	{
		++count;
	}
	return count;
}

bool GameBrowserFilters::operator==(const GameBrowserFilters &other) const
{
	return hideFull == other.hideFull && hideLocked == other.hideLocked && hideEmpty == other.hideEmpty
		&& hideModded == other.hideModded && hideIPv6Only == other.hideIPv6Only
		&& hideIncompatible == other.hideIncompatible && alliances == other.alliances;
}

GameBrowserFilters gameBrowserDefaultFilters()
{
	GameBrowserFilters filters;
	filters.hideIPv6Only = war_getLobbyFilterIPv6Only();
	return filters;
}

const GameBrowserFilters &gameBrowserFilters()
{
	if (!filtersLoaded)
	{
		// (the config is read after the statics are made)
		currentFilters = gameBrowserDefaultFilters();
		filtersLoaded = true;
	}
	return currentFilters;
}

void gameBrowserSetFilters(const GameBrowserFilters &filters)
{
	if (filters.hideIPv6Only != gameBrowserFilters().hideIPv6Only)
	{
		war_setLobbyFilterIPv6Only(filters.hideIPv6Only);
	}
	currentFilters = filters;
}

static bool isIPv6OnlyListing(const std::vector<netlobby::ConnectionType> &connectionTypes)
{
	return !std::any_of(connectionTypes.begin(), connectionTypes.end(), [](const netlobby::ConnectionType &type) {
		return type.ipVersion.value_or(netlobby::IPVersion::IPv4) == netlobby::IPVersion::IPv4;
	});
}

GameBrowserListingInfo gameBrowserListingInfo(const netlobby::GameListing &listing)
{
	const netlobby::GameDetails &details = listing.details;
	GameBrowserListingInfo info;
	info.compatible = NETisCorrectVersion(details.netcodeVer.major, details.netcodeVer.minor);
	info.newerVersion = NETisGreaterVersion(details.netcodeVer.major, details.netcodeVer.minor);
	info.ipv6Only = isIPv6OnlyListing(listing.availableConnectionTypes);
	info.ipv6Disabled = info.ipv6Only && war_getLobbyDisableIPv6();
	if (details.blindMode <= static_cast<uint8_t>(BLIND_MODE_MAX))
	{
		info.blindMode = static_cast<BLIND_MODE>(details.blindMode);
	}
	info.matchmaking = isBlindSimpleLobby(info.blindMode);
	info.full = details.players.max > 0 && details.players.availableSlots() == 0;
	info.empty = details.players.current == 0 && !info.matchmaking;
	info.spectatorSeats = details.spectators.availableSlots() > 0;
	if (details.alliancesMode <= static_cast<uint8_t>(ALLIANCE_TYPE_MAX))
	{
		info.alliances = static_cast<AllianceType>(details.alliancesMode);
	}
	return info;
}

bool gameBrowserShows(const netlobby::GameListing &listing, const GameBrowserListingInfo &info, const GameBrowserFilters &filters, const WzString &searchLower)
{
	const netlobby::GameDetails &details = listing.details;
	if ((filters.hideIncompatible && !info.compatible)
		|| (filters.hideFull && info.full)
		|| (filters.hideLocked && details.isPrivate)
		|| (filters.hideEmpty && info.empty)
		|| (filters.hideModded && !details.mods.empty())
		|| (filters.hideIPv6Only && info.ipv6Only)
		|| (info.alliances.has_value() && !filters.showsAlliances(info.alliances.value())))
	{
		return false;
	}
	if (searchLower.isEmpty())
	{
		return true;
	}
	return details.name.toLower().contains(searchLower) || details.host.name.toLower().contains(searchLower)
		|| details.map.name.toLower().contains(searchLower);
}

WzString gameBrowserAlliancesLabel(nonstd::optional<AllianceType> type)
{
	if (!type.has_value())
	{
		return WzString();
	}
	switch (type.value())
	{
	case AllianceType::NO_ALLIANCES:
		// TRANSLATORS: "Free-for-all" acronym / abbreviation
		return WzString::fromUtf8(_("FFA"));
	case AllianceType::ALLIANCES:
		return WzString::fromUtf8(_("Alliances"));
	case AllianceType::ALLIANCES_TEAMS:
		return WzString::fromUtf8(_("Teams"));
	case AllianceType::ALLIANCES_UNSHARED:
		return WzString::fromUtf8(_("Teams (No Shared Res)"));
	}
	return WzString();
}

WzString gameBrowserBlindLabel(BLIND_MODE mode)
{
	switch (mode)
	{
	case BLIND_MODE::BLIND_LOBBY:
		return WzString::fromUtf8(_("Blind lobby"));
	case BLIND_MODE::BLIND_GAME:
	case BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY:
		return WzString::fromUtf8(_("Blind game"));
	case BLIND_MODE::NONE:
	case BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY:
		break;
	}
	return WzString();
}

std::vector<WzString> gameBrowserLimitLabels(const netlobby::GameDetails &details)
{
	std::vector<WzString> labels;
	if (details.limits & static_cast<uint8_t>(netlobby::StructureLimits::NO_VTOLS))
	{
		labels.push_back(WzString::fromUtf8(_("No VTOL")));
	}
	if (details.limits & static_cast<uint8_t>(netlobby::StructureLimits::NO_TANKS))
	{
		labels.push_back(WzString::fromUtf8(_("No tanks")));
	}
	if (details.limits & static_cast<uint8_t>(netlobby::StructureLimits::NO_BORGS))
	{
		labels.push_back(WzString::fromUtf8(_("No cyborgs")));
	}
	return labels;
}

WzString gameBrowserMapLabel(const netlobby::GameListing &listing, const GameBrowserListingInfo &info)
{
	return info.matchmaking ? WzString::fromUtf8(_("Matchmaking")) : listing.details.map.name;
}

WzString gameBrowserCardLine(const netlobby::GameDetails &details)
{
	const WzString separator = WzString::fromUtf8(" · ");
	WzString line = details.host.name;
	if (!details.map.name.isEmpty())
	{
		line += separator + details.map.name;
	}
	// TRANSLATORS: the players in a game and its seats, ex. "6 / 8 players"
	line += separator + WzString::fromUtf8(astringf(_("%u / %u players"), details.players.current, details.players.max));
	return line;
}
