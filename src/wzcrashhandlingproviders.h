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
#ifndef _WZ_CRASHHANDLING_PROVIDERS_H_
#define _WZ_CRASHHANDLING_PROVIDERS_H_

#include <string>
#include <nlohmann/json_fwd.hpp>

bool useCrashHandlingProvider(int argc, const char * const *argv, bool& out_debugCrashHandler);
/// Whether crash reports need consent, which crashHandlingProviderSetReportUploads gives or revokes
enum class CrashReportConsent
{
	/// They're always sent, as they happen
	NotRequired,
	/// They wait on this device until consent is given (CrashReportUploads::AskAfterCrash), and the SDK keeps the consent between runs
	Required,
};

bool initCrashHandlingProvider(const std::string& platformPrefDir, const std::string& defaultLogFilePath, bool debugCrashHandler, CrashReportConsent consent = CrashReportConsent::NotRequired);
bool shutdownCrashHandlingProvider();

bool crashHandlingProviderSetTag(const std::string& key, const std::string& value);
bool crashHandlingProviderSetContext(const std::string& key, const nlohmann::json& contextDictionary);

bool crashHandlingProviderCaptureException(const char* type, const char* value, const std::string& description, bool captureStackTrace, bool handled = true, const nlohmann::json *additionalData = nullptr);

bool crashHandlingProviderTestCrash();

/// When crash reports are sent, with CrashReportConsent::Required
enum class CrashReportUploads
{
	/// As they happen (consent given). Sessions run only in this mode.
	Automatic,
	/// They stay on this device until the player, asked after the crash, sends them from then on (Automatic)
	/// or discards them (consent revoked)
	AskAfterCrash,
};

/// Gives or revokes consent, which the crash-handling provider keeps for the start of the next run. Does nothing
/// with CrashReportConsent::NotRequired.
void crashHandlingProviderSetReportUploads(CrashReportUploads uploads);
CrashReportUploads crashHandlingProviderGetReportUploads();

/// The number of crash reports from the previous run that are waiting to be sent
size_t crashHandlingProviderPendingCrashReports();
/// Deletes the crash reports that are waiting
void crashHandlingProviderDiscardPendingCrashReports();

/// Deletes the install ID, which only sessions carry. No session starts again until the next launch, which
/// creates a new one.
void crashHandlingProviderForgetInstallation();

#endif //_WZ_CRASHHANDLING_PROVIDERS_H_
