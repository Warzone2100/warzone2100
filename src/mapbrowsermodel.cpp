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
 *  Map browser data model (see mapbrowsermodel.h).
 */

#include "mapbrowsermodel.h"

#include "lib/framework/frame.h"

#include "stringrelevance.h"

#include <algorithm>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

// MARK: - Filtering

MapSizeFilter mapSizeBucket(uint32_t mapWidth, uint32_t mapHeight)
{
	uint32_t majorDimension = std::max(mapWidth, mapHeight);
	if (majorDimension <= 64) { return MapSizeFilter::Tiny; }
	if (majorDimension <= 128) { return MapSizeFilter::Small; }
	if (majorDimension <= 192) { return MapSizeFilter::Medium; }
	return MapSizeFilter::Large; // maps are at most 255×255
}

MapOilFilter mapOilBucket(uint32_t oilWellsTotal, int players)
{
	float perPlayer = (players > 0) ? static_cast<float>(oilWellsTotal) / static_cast<float>(players) : static_cast<float>(oilWellsTotal);
	if (perPlayer < 13.f) { return MapOilFilter::Low; }
	if (perPlayer < 35.f) { return MapOilFilter::Medium; }
	return MapOilFilter::High;
}

size_t MapBrowserFilterState::activeAdvancedCount() const
{
	size_t count = 0;
	count += (size != MapSizeFilter::Any) ? 1 : 0;
	count += (oil != MapOilFilter::Any) ? 1 : 0;
	count += (scavengers != MapScavengersFilter::Any) ? 1 : 0;
	count += (balance != MapBalanceFilter::Any) ? 1 : 0;
	count += (mapType != MapTypeFilter::Any) ? 1 : 0;
	count += (tileset != MapTilesetFilter::Any) ? 1 : 0;
	return count;
}

std::string mapBrowserFoldForSearch(const WzString& str)
{
	return str.normalized(WzString::NormalizationForm_KD).toLower().toUtf8();
}

static bool tilesetMatches(MAP_TILESET tileset, MapTilesetFilter filter)
{
	switch (filter)
	{
	case MapTilesetFilter::Any: return true;
	case MapTilesetFilter::Arizona: return tileset == MAP_TILESET::ARIZONA;
	case MapTilesetFilter::Urban: return tileset == MAP_TILESET::URBAN;
	case MapTilesetFilter::Rockies: return tileset == MAP_TILESET::ROCKIES;
	}
	return true;
}

// Evaluates the filters that need the analysis (nullopt while the entry's analysis is pending)
static optional<bool> matchesAnalysisFilters(const MapBrowserEntry& entry, const MapBrowserFilterState& filter)
{
	// The map type is known upfront for both sources
	if (filter.mapType != MapTypeFilter::Any)
	{
		if ((filter.mapType == MapTypeFilter::ScriptGenerated) != entry.isScriptGenerated)
		{
			return false;
		}
	}

	bool needsStats = (filter.size != MapSizeFilter::Any)
		|| (filter.oil != MapOilFilter::Any)
		|| (filter.scavengers != MapScavengersFilter::Any)
		|| (filter.balance != MapBalanceFilter::Any);
	if (!needsStats)
	{
		return true;
	}
	if (!entry.detailsKnown)
	{
		return nullopt;
	}
	if (!entry.detailsLoaded)
	{
		return false; // (a map that failed to parse never has stats)
	}
	if (filter.size != MapSizeFilter::Any && mapSizeBucket(entry.mapWidth, entry.mapHeight) != filter.size)
	{
		return false;
	}
	if (filter.oil != MapOilFilter::Any && mapOilBucket(entry.oilWellsTotal, entry.players) != filter.oil)
	{
		return false;
	}
	if (filter.scavengers != MapScavengersFilter::Any
		&& (filter.scavengers == MapScavengersFilter::With) != entry.hasScavengers)
	{
		return false;
	}
	if (filter.balance != MapBalanceFilter::Any
		&& (filter.balance == MapBalanceFilter::Balanced) != entry.balancedStart)
	{
		return false;
	}
	return true;
}

MapBrowserFilterResult filterMapBrowserEntries(const std::vector<MapBrowserEntry>& entries, const MapBrowserFilterState& filter)
{
	MapBrowserFilterResult result;
	std::string foldedSearch = mapBrowserFoldForSearch(filter.searchText);
	for (size_t i = 0; i < entries.size(); ++i)
	{
		const auto& entry = entries[i];
		// The filters that are always known first
		if (filter.starredOnly && !entry.starred)
		{
			continue;
		}
		if (filter.players != 0 && entry.players != filter.players)
		{
			continue;
		}
		if (!tilesetMatches(entry.tileset, filter.tileset))
		{
			continue;
		}
		if (!foldedSearch.empty())
		{
			if (entry.foldedName.find(foldedSearch) == std::string::npos
				&& (entry.foldedAuthor.empty() || entry.foldedAuthor.find(foldedSearch) == std::string::npos))
			{
				continue;
			}
		}
		// Then those that need the analysis (which may be pending)
		optional<bool> analysisMatch = matchesAnalysisFilters(entry, filter);
		if (!analysisMatch.has_value())
		{
			result.pendingAnalysisIndices.push_back(i);
			continue;
		}
		if (!analysisMatch.value())
		{
			continue;
		}
		result.visibleIndices.push_back(i);
	}
	if (!foldedSearch.empty())
	{
		// Each match is scored once, before the sort
		std::string searchUtf8 = filter.searchText.toUtf8();
		std::vector<std::pair<int, size_t>> scored;
		scored.reserve(result.visibleIndices.size());
		for (size_t entryIdx : result.visibleIndices)
		{
			scored.emplace_back(stringRelevance(entries[entryIdx].displayName.toUtf8(), searchUtf8), entryIdx);
		}
		std::stable_sort(scored.begin(), scored.end(), [](const std::pair<int, size_t>& a, const std::pair<int, size_t>& b) {
			return a.first > b.first;
		});
		for (size_t i = 0; i < scored.size(); ++i)
		{
			result.visibleIndices[i] = scored[i].second;
		}
	}
	else
	{
		// Starred maps first, each group keeping the alphabetical input order
		std::stable_partition(result.visibleIndices.begin(), result.visibleIndices.end(),
			[&entries](size_t entryIdx) { return entries[entryIdx].starred; });
	}
	return result;
}
