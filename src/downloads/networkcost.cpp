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
 *  Network cost (see networkcost.h)
 */

#include "networkcost.h"

#include "lib/framework/frame.h"

#if defined(WZ_OS_WIN)

#include <windows.h>
#if !defined(LOAD_LIBRARY_SEARCH_SYSTEM32)
#  define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

// GetNetworkConnectivityHint() is in iphlpapi.dll from Windows 10 version 2004
// (declared here, as older SDKs and MinGW headers lack it)
enum WzNlConnectivityCostHint
{
	WzNlConnectivityCostHintUnknown = 0,
	WzNlConnectivityCostHintUnrestricted = 1,
	WzNlConnectivityCostHintFixed = 2,
	WzNlConnectivityCostHintVariable = 3
};

struct WzNlNetworkConnectivityHint
{
	int connectivityLevel;
	int connectivityCost;
	BOOLEAN approachingDataLimit;
	BOOLEAN overDataLimit;
	BOOLEAN roaming;
};

typedef LONG (WINAPI *GetNetworkConnectivityHintFunc)(WzNlNetworkConnectivityHint* connectivityHint);

static GetNetworkConnectivityHintFunc getNetworkConnectivityHintFunc()
{
	static GetNetworkConnectivityHintFunc func = []() -> GetNetworkConnectivityHintFunc {
		HMODULE hIphlpapi = LoadLibraryExW(L"iphlpapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!hIphlpapi)
		{
			return nullptr;
		}
		return reinterpret_cast<GetNetworkConnectivityHintFunc>(reinterpret_cast<void*>(GetProcAddress(hIphlpapi, "GetNetworkConnectivityHint")));
	}();
	return func;
}

WzNetworkCost wzCurrentNetworkCost()
{
	GetNetworkConnectivityHintFunc getHint = getNetworkConnectivityHintFunc();
	if (!getHint)
	{
		return WzNetworkCost::Unknown;
	}
	WzNlNetworkConnectivityHint hint = {};
	if (getHint(&hint) != 0)
	{
		return WzNetworkCost::Unknown;
	}
	if (hint.roaming || hint.overDataLimit || hint.approachingDataLimit)
	{
		return WzNetworkCost::Metered;
	}
	switch (hint.connectivityCost)
	{
		case WzNlConnectivityCostHintUnrestricted:
			return WzNetworkCost::Unmetered;
		case WzNlConnectivityCostHintFixed:
		case WzNlConnectivityCostHintVariable:
			return WzNetworkCost::Metered;
		default:
			return WzNetworkCost::Unknown;
	}
}

#else

// NOTE: Other platforms could ask ex. NWPathMonitor (macOS, iOS), ConnectivityManager (Android)
// or NetworkManager (Linux)
WzNetworkCost wzCurrentNetworkCost()
{
	return WzNetworkCost::Unknown;
}

#endif

const char* to_string(WzNetworkCost cost)
{
	switch (cost)
	{
		case WzNetworkCost::Unknown: return "unknown";
		case WzNetworkCost::Unmetered: return "unmetered";
		case WzNetworkCost::Metered: return "metered";
	}
	return "?";
}
