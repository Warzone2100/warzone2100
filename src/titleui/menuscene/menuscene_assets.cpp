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
/** @file menuscene_assets.cpp
 * On-demand model loading and assembly math for the Design Bay (see menuscene_assets.h).
 */

#include "menuscene_assets.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/imd.h"
#include "lib/ivis_opengl/ivisdef.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <algorithm>

namespace menuscene
{

void AssetCache::request(const std::string& model)
{
	if (model.empty())
	{
		return;
	}
	validate();
	auto& entry = m_entries[model];
	if (entry.state == State::Missing)
	{
		entry.state = State::Pending;
		m_queue.push_back(model);
	}
}

void AssetCache::request(const ResolvedDesign& design)
{
	for (const auto& model : design.allModels())
	{
		request(model);
	}
}

AssetCache::State AssetCache::state(const std::string& model) const
{
	auto it = m_entries.find(model);
	return (it == m_entries.end()) ? State::Missing : it->second.state;
}

bool AssetCache::ready(const ResolvedDesign& design) const
{
	if (m_generation != modelCacheGeneration())
	{
		return false;
	}
	for (const auto& model : design.allModels())
	{
		const State s = state(model);
		if (s != State::Ready && s != State::Failed)
		{
			return false;
		}
	}
	// Every model is either loaded or known to be broken. A design needs at least its body.
	return state(design.bodyModel) == State::Ready;
}

const iIMDShape* AssetCache::get(const std::string& model) const
{
	if (m_generation != modelCacheGeneration())
	{
		return nullptr;
	}
	auto it = m_entries.find(model);
	if (it == m_entries.end() || it->second.state != State::Ready || it->second.base == nullptr)
	{
		return nullptr;
	}
	return it->second.base->displayModel();
}

void AssetCache::validate()
{
	if (m_generation != modelCacheGeneration())
	{
		// The frontend released its models: everything must be loaded again
		m_entries.clear();
		m_queue.clear();
		m_generation = modelCacheGeneration();
	}
}

void AssetCache::clear()
{
	m_entries.clear();
	m_queue.clear();
	m_generation = modelCacheGeneration();
}

void AssetCache::update(uint32_t budgetMs)
{
	validate();
	const uint32_t start = wzGetTicks();
	bool first = true;
	while (!m_queue.empty())
	{
		if (!first && (wzGetTicks() - start) >= budgetMs)
		{
			break;
		}
		first = false;
		const std::string model = m_queue.front();
		m_queue.pop_front();
		auto& entry = m_entries[model];
		iIMDBaseShape* base = modelGet(WzString::fromUtf8(model));
		if (base == nullptr || base->displayModel() == nullptr)
		{
			debug(LOG_WARNING, "Design Bay: could not load model %s", model.c_str());
			entry.state = State::Failed;
			entry.base = nullptr;
			continue;
		}
		// Load the texture pages now, rather than lazily in the middle of drawing
		for (const iIMDShape* level = base->displayModel(); level != nullptr; level = level->next.get())
		{
			level->getTextures();
		}
		entry.base = base;
		entry.state = State::Ready;
	}
}

UnitParts unitParts(const ResolvedDesign& design, const AssetCache& assets)
{
	UnitParts parts;
	parts.body = assets.get(design.bodyModel);
	parts.propulsionLeft = assets.get(design.propulsionModelLeft);
	parts.propulsionRight = design.propulsionModelRight.empty() ? nullptr : assets.get(design.propulsionModelRight);
	parts.exhaust = design.exhaustModel.empty() ? nullptr : assets.get(design.exhaustModel);
	parts.flying = design.flying;
	for (const auto& turret : design.turrets)
	{
		UnitParts::Turret t;
		t.mount = turret.mountModel.empty() ? nullptr : assets.get(turret.mountModel);
		t.turret = turret.weaponModel.empty() ? nullptr : assets.get(turret.weaponModel);
		t.kind = turret.kind;
		parts.turrets.push_back(t);
	}
	return parts;
}

} // namespace menuscene
