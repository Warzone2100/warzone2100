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

/** @file
 *  Files in the PhysFS write directory, by native (UTF-8) path, for what PhysFS can't do (ex. moving a file,
 *  or handing a path to another library), with the same limits: nothing outside the write directory.
 */

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

namespace wzdownloads {

// Whether `path` is a relative path that stays in the directory it's relative to, with '/' separators.
// Each part is letters, digits, '-', '_' and '.', and doesn't start with '.' (so no "." or ".." parts).
bool isSafeRelativePath(const std::string& path);

// The PhysFS write directory, as it was when current() was called.
// Every path is relative to it, and refused (as if the file were missing) if it isn't safe (isSafeRelativePath()),
// or a part of it that exists is a symbolic link (or, on Windows, another reparse point), as PhysFS refuses links.
// The write directory itself may be a link.
// NOTE: A link created after the check is followed.
class NativeWriteDir
{
public:
	// nullopt if there's no write directory
	static optional<NativeWriteDir> current();

	// The native path of `path`, ex. for a library that writes a file itself
	optional<std::string> nativePath(const std::string& path) const;

	// fopen(). With "x" in `mode`, it fails if the file exists (C11), or `path` is a link.
	FILE* openFile(const std::string& path, const char* mode) const;
	optional<uint64_t> fileSize(const std::string& path) const; // nullopt if it isn't a file
	bool fileExists(const std::string& path) const;
	bool removeFile(const std::string& path) const; // true if it's gone (or wasn't there)
	bool makeDir(const std::string& path) const;    // true if the directory exists afterwards (needs the parent)
	optional<uint64_t> freeSpace() const;           // bytes available to this user on the write directory's volume

	// Moves a file, also across file systems (copying it, then removing the source).
	// Never replaces `to`: the check and the move are one step where the system and the file system support it.
	bool moveFile(const std::string& from, const std::string& to) const;

	// Reads a whole (small) file
	optional<std::string> readFile(const std::string& path) const;
	// Writes a whole (small) file: to a new path + ".tmp", then renamed over path
	bool writeFileReplacing(const std::string& path, const std::string& contents) const;

private:
	explicit NativeWriteDir(const std::string& root);

	std::string root;  ///< native, ending with a separator
};

} // namespace wzdownloads
