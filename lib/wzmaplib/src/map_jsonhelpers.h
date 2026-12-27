// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2021-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

#pragma once

#include <string>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>

#include <nlohmann/json.hpp>
#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

namespace WzMap {

class IOProvider;
class LoggingProtocol;

optional<nlohmann::json> loadJsonObjectFromFile(const std::string& filename, WzMap::IOProvider& mapIO, WzMap::LoggingProtocol* pCustomLogger = nullptr);
bool saveOrderedJsonObjectToFile(const nlohmann::ordered_json& jsonObj, const std::string& filename, IOProvider& mapIO, LoggingProtocol* pCustomLogger = nullptr);

// Convert a JSON number to integral type T, truncating a float toward zero.
// Returns nullopt if the value is not a number, is a float that is not finite, or is outside the range of T.
template <typename T>
optional<T> jsonGetIntegral(const nlohmann::json& j)
{
	static_assert(std::is_integral<T>::value && sizeof(T) <= sizeof(int64_t), "T must be an integral type of at most 64 bits");
	if (!j.is_number())
	{
		return nullopt;
	}
	if (j.is_number_unsigned())
	{
		const uint64_t value = j.get<uint64_t>();
		if (value > static_cast<uint64_t>(std::numeric_limits<T>::max()))
		{
			return nullopt;
		}
		return static_cast<T>(value);
	}
	int64_t value = 0;
	if (!j.is_number_float())
	{
		value = j.get<int64_t>();
	}
	else
	{
		const double d = j.get<double>();
		// [-2^63, 2^63) is exactly the range of doubles whose truncation fits in int64_t
		if (!std::isfinite(d) || d < -9223372036854775808.0 || d >= 9223372036854775808.0)
		{
			return nullopt;
		}
		value = static_cast<int64_t>(d);
	}
	if (value < static_cast<int64_t>(std::numeric_limits<T>::min())
		|| (value > 0 && static_cast<uint64_t>(value) > static_cast<uint64_t>(std::numeric_limits<T>::max())))
	{
		return nullopt;
	}
	return static_cast<T>(value);
}

// Like jsonGetIntegral, but throws like get<T>() instead of returning nullopt.
// For use inside existing try/catch blocks.
template <typename T>
T jsonGetIntegralOrThrow(const nlohmann::json& j)
{
	if (!j.is_number())
	{
		return j.get<T>();
	}
	auto result = jsonGetIntegral<T>(j);
	if (!result.has_value())
	{
		throw std::out_of_range("JSON number is out of range");
	}
	return result.value();
}

} // namespace WzMap
