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
 *  The marks drawn for players' IDs (lib/insignia), derived on worker threads, saved in knownplayers2.db and drawn
 *  as trusted vector images. Nothing is derived or drawn when headless.
 */

#ifndef __INCLUDED_SRC_IDENTITYMARKS_H__
#define __INCLUDED_SRC_IDENTITYMARKS_H__

#include "lib/framework/identity.h"
#include "lib/insignia/insignia.h"

#include <string>

#include <nonstd/optional.hpp>

/// The vector image to draw for the ID's mark, once it's derived. Until then it asks for it and returns nothing.
/// \p urgent puts it ahead of marks that aren't on screen. Without \p keep the derived mark isn't saved in
/// knownplayers2.db (ex. the looks a profile screen offers), until identityMarkKeep().
nonstd::optional<std::string> identityMarkImage(IdentityId const &id, bool urgent = true, bool keep = true);
/// The ID's fingerprint ("JVLW BBYM DJXQ"), which comes from its mark. Asks for it like identityMarkImage.
nonstd::optional<std::string> identityMarkFingerprint(IdentityId const &id, bool keep = true);
/// The mark's features, once derived.
nonstd::optional<insignia::Features> identityMarkFeatures(IdentityId const &id);

/// Draws the ID's mark, or a dashed placeholder while it's derived. A null ID draws the placeholder, for players
/// whose identity isn't verified.
void drawIdentityMark(IdentityId const *id, int x, int y, int size, bool keep = true);
/// Saves a mark asked for without \p keep, once the player chose it.
void identityMarkKeep(IdentityId const &id);

/// Stops the workers. Marks not finished are derived again next time.
void identityMarksShutdown();

#endif // __INCLUDED_SRC_IDENTITYMARKS_H__
