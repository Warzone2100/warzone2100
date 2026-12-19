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
 *  The pictures and details of the lobby games' maps, for the Multiplayer screen.
 *  A built-in or installed map is read on a map browser worker. Any other map is found by its hash in the online
 *  maps database's index, with its preview from the database's disk cache or the network.
 *  Nothing reads a map on the main thread.
 */

#ifndef __INCLUDED_SRC_TITLEUI_HUBMAPPREVIEWS_H__
#define __INCLUDED_SRC_TITLEUI_HUBMAPPREVIEWS_H__

#include "lib/framework/wzstring.h"
#include <string>
#include "lib/framework/geometry.h"

#include "../mapbrowsermodel.h"

/// Where a lobby game's map is for this player
enum class HubMapSource
{
	Unknown,  ///< not found yet, or nowhere
	BuiltIn,  ///< one of the game's maps
	Installed, ///< in the player's maps, with the same hash
	Online,   ///< only in the online maps database
};

/// What is known of a lobby game's map
struct HubMapInfo
{
	bool done = false;    ///< the lookup ended (with a picture or without)
	HubMapSource source = HubMapSource::Unknown;
	/// Its details (once entry.detailsKnown)
	MapBrowserEntry entry;
};

/// Starts looking up a map's picture and details, once per map (later calls do nothing)
void hubRequestMapPreview(const WzString &name, const std::string &hash);
/// What is known of a map so far, or nullptr before its request
const HubMapInfo *hubMapInfo(const WzString &name, const std::string &hash);
/// How a map's picture goes in a rect of other proportions
enum class HubPreviewFit
{
	Cover, ///< fills the rect: the middle of the picture, in the rect's proportions
	Fit,   ///< the whole picture, as large as fits, centered in the rect
};
/// Whether the map's picture is ready to draw
bool hubHasMapPreview(const WzString &name, const std::string &hash);
/// Draws the map's picture in rect. False if it has none (yet)
bool hubDrawMapPreview(const WzString &name, const std::string &hash, const WzRect &rect, HubPreviewFit fit = HubPreviewFit::Cover);
/// Stops the lookups that are out (ex. the Multiplayer screen closed). What was found stays
void hubCancelMapPreviews();

#endif // __INCLUDED_SRC_TITLEUI_HUBMAPPREVIEWS_H__
