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
/** @file menuscene_json.h
 * Small helpers for reading the Design Bay's data files (lenient: a missing or mistyped value is the default).
 * Include it first (nlohmann/json must come before the WZ includes).
 */

#pragma once

#include <nlohmann/json.hpp>

#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace menuscene
{

struct DesignSpec;

inline bool loadJsonFile(const char* path, nlohmann::json& out, bool quietIfMissing = false)
{
	std::vector<char> buffer;
	if (!PHYSFS_exists(path) || !loadFileToBufferVector(path, buffer, false, false) || buffer.empty())
	{
		if (!quietIfMissing)
		{
			debug(LOG_WARNING, "Design Bay: could not read %s", path);
		}
		return false;
	}
	out = nlohmann::json::parse(buffer.begin(), buffer.end(), nullptr, false);
	if (out.is_discarded() || !out.is_object())
	{
		debug(LOG_WARNING, "Design Bay: could not parse %s", path);
		return false;
	}
	return true;
}

inline std::string jsonString(const nlohmann::json& obj, const char* key)
{
	auto it = obj.find(key);
	if (it == obj.end() || !it->is_string())
	{
		return std::string();
	}
	return it->get<std::string>();
}

inline int jsonInt(const nlohmann::json& obj, const char* key, int defaultValue)
{
	auto it = obj.find(key);
	if (it == obj.end() || !it->is_number())
	{
		return defaultValue;
	}
	return it->get<int>();
}

inline float jsonFloat(const nlohmann::json& obj, const char* key, float defaultValue)
{
	auto it = obj.find(key);
	if (it == obj.end() || !it->is_number())
	{
		return defaultValue;
	}
	return it->get<float>();
}

inline bool jsonBool(const nlohmann::json& obj, const char* key, bool defaultValue)
{
	auto it = obj.find(key);
	if (it == obj.end() || !it->is_boolean())
	{
		return defaultValue;
	}
	return it->get<bool>();
}

/// A color or vector: [x, y, z], or one number for all three
inline glm::vec3 jsonVec3(const nlohmann::json& obj, const char* key, const glm::vec3& defaultValue)
{
	auto it = obj.find(key);
	if (it == obj.end())
	{
		return defaultValue;
	}
	if (it->is_number())
	{
		return glm::vec3(it->get<float>());
	}
	if (it->is_array() && it->size() == 3 && (*it)[0].is_number() && (*it)[1].is_number() && (*it)[2].is_number())
	{
		return glm::vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
	}
	return defaultValue;
}

/// A [lo, hi] pair (or one number for both)
inline glm::vec2 jsonRange(const nlohmann::json& obj, const char* key, const glm::vec2& defaultValue)
{
	auto it = obj.find(key);
	if (it == obj.end())
	{
		return defaultValue;
	}
	if (it->is_number())
	{
		return glm::vec2(it->get<float>());
	}
	if (it->is_array() && it->size() == 2 && (*it)[0].is_number() && (*it)[1].is_number())
	{
		return glm::vec2((*it)[0].get<float>(), (*it)[1].get<float>());
	}
	return defaultValue;
}

/// A design: { "body": ..., "propulsion": ..., "weapons": [...], "team": n } (menuscene_catalog.cpp)
DesignSpec parseDesign(const nlohmann::json& obj);

} // namespace menuscene
