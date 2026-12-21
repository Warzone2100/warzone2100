// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/** @file waitlog.h
 * Logs a wait for work on another thread, and how long it took.
 */

#ifndef __INCLUDED_LIB_FRAMEWORK_WAITLOG_H__
#define __INCLUDED_LIB_FRAMEWORK_WAITLOG_H__

#include "debug.h"

#include <chrono>
#include <cstdint>

/// Logs the start of a wait for \p what and, at the end of its scope, how long it took
/// (at LOG_INFO once it's SLOW_MS or more)
class WaitLog
{
public:
	static constexpr int64_t SLOW_MS = 250;

	explicit WaitLog(const char *what)
	: what(what)
	, start(std::chrono::steady_clock::now())
	{
		debug(LOG_MAIN, "Waiting for %s", what);
	}

	~WaitLog()
	{
		const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
		debug((ms >= SLOW_MS) ? LOG_INFO : LOG_MAIN, "Waited %lld ms for %s", static_cast<long long>(ms), what);
	}

	WaitLog(const WaitLog&) = delete;
	WaitLog& operator=(const WaitLog&) = delete;

private:
	const char *what;
	std::chrono::steady_clock::time_point start;
};

#endif // __INCLUDED_LIB_FRAMEWORK_WAITLOG_H__
