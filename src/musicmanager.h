// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2020-2025  Warzone 2100 Project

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

#ifndef __INCLUDED_SRC_MUSICMANAGER_H__
#define __INCLUDED_SRC_MUSICMANAGER_H__

#include "lib/framework/geometry.h"

#include <memory>
#include <string>
#include <vector>

class WIDGET;

/// The Music Manager's content: the albums and their tracks with a checkbox in each game mode's column, under the
/// columns' heads, and the player bar. Over a game (`ingame`) only the game's mode's column can change, and it draws
/// the panel itself in the Classic HUD's window
std::shared_ptr<WIDGET> makeMusicManagerForm(bool ingame);

/// A part of the Music Manager, for tests
struct MusicManagerPart
{
	std::string kind;          ///< header, album, track, list or player
	std::string text;          ///< an album's or a track's title
	std::shared_ptr<WIDGET> widget;
	std::vector<WzRect> cells; ///< the mode columns' heads or checkboxes, on the screen
};
std::vector<MusicManagerPart> musicManagerDescribe(const std::shared_ptr<WIDGET> &form);
/// For tests: folds or unfolds an album, by its place in the list
void musicManagerSetAlbumOpen(const std::shared_ptr<WIDGET> &form, size_t album, bool open);

#endif // __INCLUDED_SRC_MUSICMANAGER_H__
