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

#ifndef __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYPREVIEWS_H__
#define __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYPREVIEWS_H__

/**
 * What the library screens show about a save or a replay beyond its listing: its details (from a save's
 * gamestate-info.json sidecar, else its save-info.json, and from a replay's settings) and its preview image (the
 * screenshot a save made from the menus names in its sidecar, else its map's thumbnail).
 *
 * The players of a replay this client recorded of a multiplayer game are filled in from the game log in
 * knownplayers2.db, found by the replay file's SHA-256.
 *
 * Everything is read on a worker thread, only for the items a screen asks about (the rows in or near view, and the
 * selected one). Details are small and kept. Preview textures live in a small LRU cache,
 * and a row that scrolls back into view asks again.
 */

#include "lib/framework/frame.h"
#include "lib/framework/crc.h"
#include "lib/framework/geometry.h"
#include "lib/framework/identity.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gfx_api { struct texture; }

enum class LibraryItemKind : uint8_t
{
	Save,
	Replay,
};

/// A save or replay to read about: `path` is the save's folder or the replay's file (PhysFS paths), and the key
struct LibraryItemRef
{
	LibraryItemKind kind = LibraryItemKind::Save;
	std::string path;
};

struct LibraryPlayer
{
	std::string name;
	int slot = 0;
	int team = 0;
	int colour = 0;
	bool ai = false;
	bool you = false;
	// From the game log, for a replay this client recorded
	IdentityId identity;      ///< empty when the log has none (ex. an AI, or a player whose identity wasn't checked)
	optional<bool> won;       ///< none when the result isn't known
};

struct LibraryItemDetails
{
	bool read = false;          ///< the worker has been through it (whether or not it found anything)
	bool hasMetadata = false;   ///< it found the sidecar (saves) or the settings (replays)
	std::string levelName;      ///< the level (saves) or map (replays)
	Sha256 mapHash;             ///< replays: the map's hash (zero if unknown)
	uint32_t gameTime = 0;      ///< saves: game time played, in milliseconds
	std::string version;        ///< the build that wrote it
	std::string campaign;        ///< saves: the add-on campaign's name (empty if none)
	std::string campaignVersion; ///< saves: its version, when the save names it
	std::string campaignAuthor;
	std::vector<std::string> balanceMods; ///< saves: the campaign balance mods' names
	std::vector<std::string> mods;        ///< the other mods (file names)
	std::vector<LibraryPlayer> players; ///< replays: the players, in slot order (no spectators)
	Sha256 replayHash;          ///< multiplayer replays: the file's SHA-256 (zero if not read)
	bool logged = false;        ///< replays: the players were filled in from the game log
	std::string previewFile;    ///< saves: the screenshot's file name, in the save's folder (empty if none)
	WzRect scrollArea;          ///< saves: the tiles the player could scroll over, which the map shows (empty: all)
};

/// The preview image for an item, to draw
struct LibraryPreviewImage
{
	gfx_api::texture *texture = nullptr;
	int width = 0;
	int height = 0;
	bool isMap = false; ///< a map's thumbnail (drawn whole, square), not a screenshot
};

class LibraryPreviews
{
public:
	/// `onChanged` runs on the main thread when an item's details or preview arrive (with its path)
	typedef std::function<void (const std::string &path)> OnChanged;
	static std::shared_ptr<LibraryPreviews> make(const OnChanged &onChanged);
	~LibraryPreviews();

	/// The item's details (read = false until they arrive). `ask`: queue the read if it isn't read or queued
	const LibraryItemDetails &details(const LibraryItemRef &item, bool ask = true);
	/// The item's preview, if loaded (texture null if not). `ask`: queue the load if it isn't cached or queued
	LibraryPreviewImage preview(const LibraryItemRef &item, bool ask = true);
	/// Forget an item (after it was deleted)
	void forget(const std::string &path);

	/// The number of preview textures it keeps at most
	static constexpr size_t MAX_TEXTURES = 32;
	size_t textureCount() const;

	struct Impl;

private:
	LibraryPreviews() = default;
	std::shared_ptr<Impl> impl;
};

#endif // __INCLUDED_SRC_TITLEUI_LIBRARY_LIBRARYPREVIEWS_H__
