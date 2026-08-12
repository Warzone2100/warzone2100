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
/** @file menuscene_assets.h
 * On-demand model loading for the Design Bay, and a design's models as UnitParts (see menuscene_unit.h).
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)
#include "menuscene_catalog.h"
#include "menuscene_unit.h"

#include <glm/glm.hpp>

#include <deque>
#include <string>
#include <unordered_map>

struct iIMDShape;
struct iIMDBaseShape;

namespace menuscene
{

/// Loads the component models a design needs, a few per frame, and keeps them until the frontend data goes away.
class AssetCache
{
public:
	enum class State : uint8_t { Missing, Pending, Ready, Failed };

	/// Queue a model for loading (no-op if already known)
	void request(const std::string& model);
	void request(const ResolvedDesign& design);
	State state(const std::string& model) const;
	bool ready(const ResolvedDesign& design) const;

	/// The display model (first level), or nullptr while not ready
	const iIMDShape* get(const std::string& model) const;

	/// Loads queued models within a time budget (always at least one)
	void update(uint32_t budgetMs);

	/// Forget everything (models are owned by the model cache, which the frontend clears)
	void clear();
	/// Drops all pointers if the model cache was cleared since they were loaded
	void validate();

	size_t pendingCount() const { return m_queue.size(); }

private:
	struct Entry
	{
		State state = State::Missing;
		const iIMDBaseShape* base = nullptr;
	};
	std::unordered_map<std::string, Entry> m_entries;
	std::deque<std::string> m_queue;
	size_t m_generation = 0;
};

/// A design's models (those that are loaded)
UnitParts unitParts(const ResolvedDesign& design, const AssetCache& assets);

} // namespace menuscene
