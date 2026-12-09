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

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "wzcrashhandlingproviders.h"

#include "lib/framework/wzglobal.h" // required for config.h
#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/wzstring.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/string_ext.h"

#include "version.h"
#include "urlhelpers.h"
#include "activity.h"
#include "modding.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <string_view>
#include <thread>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

/* Crash-handling providers */

#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
# define WZ_CRASHHANDLING_PROVIDER
#endif

#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
# include <sentry.h>
# include <wz-sentry-config.h>
# if !defined(WZ_CRASHPAD_EXECUTABLE_NAME)
#  error Missing WZ_CRASHPAD_EXECUTABLE_NAME
# endif
static bool enabledSentryProvider = false;
# define WZ_SENTRY_MAX_BREADCRUMBS 60
// Envelopes (ex. crash reports) kept in the database's cache, which drops the oldest first
# define WZ_SENTRY_MAX_CACHED_ITEMS 10
static std::string crashDbParentDir; // where .crash-db is
static bool consentRequired = false;
static size_t crashesLastRun = 0;
static size_t pendingCrashReports = 0;
static bool sessionRunning = false;
static bool sessionsHeldUntilRestart = false;
#endif

static CrashReportUploads reportUploads = CrashReportUploads::Automatic;

const size_t tagKeyMaxLength = 32;
const size_t tagValueMaxLength = 200;

#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY_PROJECT_DSN)
namespace project_dsn {

static constexpr char scr_key = 0x4E;

template <std::size_t N>
constexpr std::array<char, N> scr_transform(const std::array<char, N>& input)
{
	std::array<char, N> out{};
	for (std::size_t i = 0; i < N; ++i) out[i] = input[i] ^ scr_key;
	return out;
}

static constexpr std::array<char, 76> encoded = {
	0x26, 0x3a, 0x3a, 0x3e, 0x3d, 0x74, 0x61, 0x61, 0x2d, 0x78, 0x7c, 0x2b, 0x7d, 0x28, 0x2b, 0x76,
	0x2c, 0x2d, 0x76, 0x7e, 0x7a, 0x7c, 0x7f, 0x78, 0x7d, 0x2f, 0x2d, 0x2d, 0x77, 0x28, 0x7a, 0x77,
	0x7c, 0x2c, 0x77, 0x7a, 0x77, 0x7e, 0x28, 0x7d, 0x0e, 0x21, 0x7d, 0x78, 0x76, 0x78, 0x77, 0x78,
	0x60, 0x27, 0x20, 0x29, 0x2b, 0x3d, 0x3a, 0x60, 0x3b, 0x3d, 0x60, 0x3d, 0x2b, 0x20, 0x3a, 0x3c,
	0x37, 0x60, 0x27, 0x21, 0x61, 0x7b, 0x7f, 0x79, 0x7a, 0x76, 0x7c, 0x7e
};

static constexpr auto decoded = scr_transform(encoded);

} // namespace project_dsn

// NOTE:
// To try to limit basic scraper bots just grabbing a plaintext DSN from the source, the project's DSN is encoded with a simple constexpr transform function.
#endif

static std::string_view sentryDsn()
{
#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY_PROJECT_DSN)
	return { project_dsn::decoded.data(), project_dsn::decoded.size() };
#else
	return {};
#endif
}

static bool initCrashHandlingProvider_Sentry(const std::string& platformPrefDir_Input, const std::string& defaultLogFilePath, bool debugCrashHandler, CrashReportConsent consent)
{
	ASSERT_OR_RETURN(false, !platformPrefDir_Input.empty(), "platformPrefDir must not be empty");
	ASSERT_OR_RETURN(false, !defaultLogFilePath.empty(), "defaultLogFilePath must not be empty");
	const std::string_view dsn = sentryDsn();
	if (dsn.empty())
	{
		debug(LOG_INFO, "Insufficient configuration to enable - skipping");
		return false;
	}
	sentry_options_t *options = sentry_options_new();
	if (!options)
	{
		return false;
	}
	auto releaseString = version_getBuildIdentifierReleaseString();
	auto environmentString = version_getBuildIdentifierReleaseEnvironment();
	sentry_options_set_dsn_n(options, dsn.data(), dsn.size());
	sentry_options_set_release(options, releaseString.c_str());
	sentry_options_set_environment(options, environmentString.c_str());
#ifdef DEBUG
	if (debugCrashHandler)
	{
		sentry_options_set_debug(options, 1);
	}
#endif

	// for the temp path, always use a subdirectory of the default platform pref dir
	// Make sure that we have a directory separator at the end of the string
	std::string platformPrefDir = platformPrefDir_Input;
	if (!strEndsWith(platformPrefDir, PHYSFS_getDirSeparator()))
	{
		platformPrefDir += PHYSFS_getDirSeparator();
	}
	crashDbParentDir = platformPrefDir;
	std::string crashDbPath = platformPrefDir + ".crash-db";
#if defined(WZ_OS_WIN)
	// On Windows: Convert UTF-8 path to UTF-16 and call sentry_options_set_database_pathw
	std::vector<wchar_t> wUtf16Path;
	if (!win_utf8ToUtf16(crashDbPath.c_str(), wUtf16Path))
	{
		debug(LOG_FATAL, "Unable to convert path string to UTF16 - fatal error");
		abort();
	}
	sentry_options_set_database_pathw(options, wUtf16Path.data());
#else
	sentry_options_set_database_path(options, crashDbPath.c_str());
#endif

	// Set the path to the crashpad handler
	std::string appBaseDir = PHYSFS_getBaseDir();
	if (!strEndsWith(appBaseDir, PHYSFS_getDirSeparator()))
	{
		appBaseDir += PHYSFS_getDirSeparator();
	}
	std::string crashpadHandlerPath = appBaseDir + WZ_CRASHPAD_EXECUTABLE_NAME;
	debug(LOG_WZ, "crashpadHandlerPath: \"%s\"", crashpadHandlerPath.c_str());
#if defined(WZ_OS_WIN)
	// On Windows: Convert UTF-8 path to UTF-16 and call sentry_options_set_handler_pathw
	if (!win_utf8ToUtf16(crashpadHandlerPath.c_str(), wUtf16Path))
	{
		debug(LOG_FATAL, "Unable to convert path string (2) to UTF16 - fatal error");
		abort();
	}
	sentry_options_set_handler_pathw(options, wUtf16Path.data());
#else
	sentry_options_set_handler_path(options, crashpadHandlerPath.c_str());
#endif

	std::string logFileFullPath = platformPrefDir + defaultLogFilePath;
#if defined(WZ_OS_WIN)
	// On Windows: Convert UTF-8 path to UTF-16 and call sentry_options_add_attachmentw
	if (!win_utf8ToUtf16(logFileFullPath.c_str(), wUtf16Path))
	{
		debug(LOG_FATAL, "Unable to convert path string (3) to UTF16 - fatal error");
		abort();
	}
	sentry_options_add_attachmentw(options, wUtf16Path.data());
#else
	sentry_options_add_attachment(options, logFileFullPath.c_str());
#endif

	// limit max breadcrumbs to WZ_SENTRY_MAX_BREADCRUMBS (if default exceeds it)
	size_t maxBreadcrumbs = sentry_options_get_max_breadcrumbs(options);
	if (maxBreadcrumbs > WZ_SENTRY_MAX_BREADCRUMBS)
	{
		sentry_options_set_max_breadcrumbs(options, WZ_SENTRY_MAX_BREADCRUMBS);
	}
	consentRequired = (consent == CrashReportConsent::Required);
	if (consentRequired)
	{
		// Crash reports wait in the database until consent is given (AskAfterCrash). The SDK keeps the consent
		// between runs, and sends what waited once it's given.
		sentry_options_set_require_user_consent(options, 1);
		sentry_options_set_cache_keep(options, SENTRY_CACHE_KEEP_OFFLINE);
		sentry_options_set_http_retry(options, 1);
		sentry_options_set_cache_max_items(options, WZ_SENTRY_MAX_CACHED_ITEMS);
		sentry_options_set_on_crashed_last_run(options, [](const sentry_envelope_t *, void *) { ++crashesLastRun; }, nullptr);
		// Sessions run only while crash reports are sent automatically, so they don't wait in the cache with them
		sentry_options_set_auto_session_tracking(options, 0);
	}

	int result = sentry_init(options);
	if (result != 0)
	{
		return false;
	}

	if (!consentRequired)
	{
		// sentry_init started the session
		sessionRunning = true;
	}
	// The consent the SDK kept is the mode until the caller sets one. Without any, crash reports wait.
	else if (sentry_user_consent_get() == SENTRY_USER_CONSENT_GIVEN)
	{
		reportUploads = CrashReportUploads::Automatic;
		sentry_start_session();
		sessionRunning = true;
	}
	else
	{
		reportUploads = CrashReportUploads::AskAfterCrash;
		// Some backends (ex. breakpad) put a crash captured without consent straight in the cache, where
		// only the previous run having crashed shows it
		pendingCrashReports = std::max<size_t>(crashesLastRun, (sentry_get_crashed_last_run() == 1) ? 1 : 0);
		if (pendingCrashReports > 0)
		{
			debug(LOG_INFO, "Crash reports from the previous run waiting to be sent: %zu", pendingCrashReports);
		}
	}

	return true;
}

static bool shutdownCrashHandlingProvider_Sentry()
{
	// Also ends the session
	sentry_close();
	sessionRunning = false;
	return true;
}

static bool crashHandlingProviderSetTag_Sentry(const std::string& key, const std::string& value)
{
	sentry_set_tag(key.c_str(), value.c_str());
	return true;
}

sentry_value_t mapJsonToSentryValue(const nlohmann::json& instance); // forward-declaration

static sentry_value_t mapJsonObjectToSentryValue(const nlohmann::json &obj)
{
	if (!obj.is_object())
	{
		return sentry_value_new_null();
	}
	sentry_value_t value = sentry_value_new_object();
	for (auto it = obj.begin(); it != obj.end(); ++it)
	{
		sentry_value_t prop_val = mapJsonToSentryValue(it.value());
		sentry_value_set_by_key(value, it.key().c_str(), prop_val);
	}
	return value;
}

static sentry_value_t mapJsonArrayToSentryValue(const nlohmann::json &array)
{
	if (!array.is_array())
	{
		return sentry_value_new_null();
	}
	sentry_value_t value = sentry_value_new_list();
	for (int i = 0; i < array.size(); i++)
	{
		sentry_value_append(value, mapJsonToSentryValue(array.at(i)));
	}
	return value;
}

sentry_value_t mapJsonToSentryValue(const nlohmann::json& instance)
{
	switch (instance.type())
	{
		case nlohmann::json::value_t::null:
			return sentry_value_new_null();
		case nlohmann::json::value_t::boolean:
			return sentry_value_new_bool(instance.get<bool>());
		case nlohmann::json::value_t::number_integer:
		case nlohmann::json::value_t::number_unsigned:
			return sentry_value_new_int32(instance.get<int32_t>());
		case nlohmann::json::value_t::number_float:
			return sentry_value_new_double(instance.get<double>());
		case nlohmann::json::value_t::string:
		{
			auto strValue = instance.get<std::string>();
			return sentry_value_new_string(strValue.c_str());
		}
		case nlohmann::json::value_t::array:
			return mapJsonArrayToSentryValue(instance);
		case nlohmann::json::value_t::object:
			return mapJsonObjectToSentryValue(instance);
		case nlohmann::json::value_t::binary:
			debug(LOG_ERROR, "Unexpected binary value type");
			return sentry_value_new_null();
		case nlohmann::json::value_t::discarded:
			return sentry_value_new_null();
	}
	return sentry_value_new_null(); // should never be reached
}

static bool crashHandlingProviderSetContext_Sentry(const std::string& key, const nlohmann::json& contextDictionary)
{
	ASSERT_OR_RETURN(false, contextDictionary.is_object(), "contextDictionary must be an object");
	sentry_value_t value = mapJsonObjectToSentryValue(contextDictionary);
	if (sentry_value_get_type(value) != SENTRY_VALUE_TYPE_OBJECT)
	{
		return false;
	}
	sentry_set_context(key.c_str(), value);
	return true;
}

class SentryCrashHandlerActivitySink : public ActivitySink {
private:
	std::string lastGameState = "/";
private:
	void gameStateChange(const std::string& newGameState, nlohmann::json additionalData = nlohmann::json::object())
	{
		sentry_value_t crumb = sentry_value_new_breadcrumb("navigation", NULL);
		sentry_value_set_by_key(crumb, "category", sentry_value_new_string("navigation"));
		sentry_value_t data;
		if (additionalData.is_object())
		{
			data = mapJsonObjectToSentryValue(additionalData);
		}
		else
		{
			data = sentry_value_new_object();
		}
		sentry_value_set_by_key(data, "from", sentry_value_new_string(lastGameState.c_str()));
		sentry_value_set_by_key(data, "to", sentry_value_new_string(newGameState.c_str()));
		sentry_value_set_by_key(crumb, "data", data);
		sentry_add_breadcrumb(crumb);
		lastGameState = newGameState;
	}
	void gameStateToMenus()
	{
		gameStateChange("/menus");
	}
public:
	SentryCrashHandlerActivitySink()
	{
		gameStateToMenus();
	}

	// navigating main menus
	virtual void navigatedToMenu(const std::string& menuName) override
	{
		gameStateChange(std::string("/menus/") + menuName + "/");
	}

	// campaign games
	virtual void startedCampaignMission(const std::string& campaign, const std::string& levelName) override
	{
		gameStateChange(std::string("/campaign/") + campaign + "/" + levelName);
	}
	virtual void endedCampaignMission(const std::string& campaign, const std::string& levelName, GameEndReason result, END_GAME_STATS_DATA stats, bool cheatsUsed) override
	{
		if (result == GameEndReason::QUIT)
		{
			gameStateToMenus();
			return;
		}
	}

	// challenges
	virtual void startedChallenge(const std::string& challengeName) override
	{
		nlohmann::json additionalData = nlohmann::json::object();
		additionalData["name"] = challengeName;
		gameStateChange("/challenge", additionalData);
	}

	virtual void endedChallenge(const std::string& challengeName, GameEndReason result, const END_GAME_STATS_DATA& stats, bool cheatsUsed) override
	{
		gameStateToMenus();
	}

	virtual void startedSkirmishGame(const SkirmishGameInfo& info) override
	{
		std::string stateStr = "/skirmish";

		nlohmann::json additionalData = nlohmann::json::object();
		additionalData["map"] = info.game.map;
		additionalData["bots"] = info.numAIBotPlayers;
		additionalData["currentPlayerIdx"] = info.currentPlayerIdx;
		additionalData["isReplay"] = info.isReplay;
		std::string teamDescription = ActivitySink::getTeamDescription(info);
		if (!teamDescription.empty())
		{
			additionalData["teams"] = teamDescription;
		}

		gameStateChange(stateStr, additionalData);
	}

	virtual void endedSkirmishGame(const SkirmishGameInfo& info, GameEndReason result, const END_GAME_STATS_DATA& stats) override
	{
		gameStateToMenus();
	}

	// multiplayer
	virtual void hostingMultiplayerGame(const MultiplayerGameInfo& info) override
	{
		gameStateChange("/multiplayerlobby/host");
	}
	virtual void joinedMultiplayerGame(const MultiplayerGameInfo& info) override
	{
		gameStateChange("/multiplayerlobby/join");
	}
	virtual void updateMultiplayerGameInfo(const MultiplayerGameInfo& info) override
	{
		// currently, no-op
	}
	virtual void leftMultiplayerGameLobby(bool wasHost, LOBBY_ERROR_TYPES type) override
	{
		gameStateToMenus();
	}
	virtual void startedMultiplayerGame(const MultiplayerGameInfo& info) override
	{
		nlohmann::json additionalData = nlohmann::json::object();
		additionalData["isHost"] = info.isHost;
		additionalData["map"] = info.game.map;
		additionalData["bots"] = info.numAIBotPlayers;
		additionalData["settings"] = "T" + std::to_string(info.game.techLevel) + "P" + std::to_string(info.game.power) + "B" + std::to_string(info.game.base);
		additionalData["players"] = info.maxPlayers - info.numAvailableSlots;
		additionalData["maxplayers"] = info.maxPlayers;
		additionalData["currentPlayerIdx"] = info.currentPlayerIdx;
		if (info.currentPlayerIdx < info.players.size())
		{
			additionalData["isSpectator"] = info.players[info.currentPlayerIdx].isSpectator;
		}
		additionalData["isReplay"] = info.isReplay;
		gameStateChange("/multiplayer", additionalData);
	}
	virtual void endedMultiplayerGame(const MultiplayerGameInfo& info, GameEndReason result, const END_GAME_STATS_DATA& stats) override
	{
		gameStateToMenus();
	}

	// loaded mods changed
	virtual void loadedModsChanged(const std::vector<Sha256>& loadedModHashes) override
	{
		auto loadedModList = getLoadedMods();
		if (loadedModList.empty())
		{
			crashHandlingProviderSetTag_Sentry("wz.loaded_mods", "false");
			sentry_remove_context("wz.mods");
			return;
		}
		crashHandlingProviderSetTag_Sentry("wz.loaded_mods", "true");
		nlohmann::json modsInfo = nlohmann::json::object();
		for (size_t idx = 0; idx < loadedModList.size(); idx++)
		{
			nlohmann::json mod = nlohmann::json::object();
			mod["name"] = loadedModList[idx].name;
			if (idx < loadedModHashes.size())
			{
				mod["hash"] = loadedModHashes[idx].toString();
			}
			else
			{
				mod["hash"] = "<no hash available?>";
			}
			modsInfo["mod: " + std::to_string(idx)] = std::move(mod);
		}
		crashHandlingProviderSetContext_Sentry("wz.mods", modsInfo);
	}

	// game exit
	virtual void gameExiting() override
	{
		gameStateChange("/shutdown");
	}
};

#endif // defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)

bool initCrashHandlingProvider(const std::string& platformPrefDir, const std::string& defaultLogFilePath, bool debugCrashHandler, CrashReportConsent consent)
{
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false;
#elif defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	// Sentry crash-handling provider
	ASSERT_OR_RETURN(true, !enabledSentryProvider, "Called more than once");
	enabledSentryProvider = initCrashHandlingProvider_Sentry(platformPrefDir, defaultLogFilePath, debugCrashHandler, consent);
	if (enabledSentryProvider)
	{
		ActivityManager::instance().addActivitySink(std::make_shared<SentryCrashHandlerActivitySink>());
	}
	return enabledSentryProvider;
#else
	#error No available init for crash handling provider
	return false;
#endif
}

bool shutdownCrashHandlingProvider()
{
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false;
#elif defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	// Sentry crash-handling provider
	ASSERT_OR_RETURN(true, enabledSentryProvider, "Already shut-down");
	bool result = shutdownCrashHandlingProvider_Sentry();
	enabledSentryProvider = !result;
	return result;
#else
	// No available shutdown for crash handling provider
	return false;
#endif
}

bool crashHandlingProviderSetTag(const std::string& key, const std::string& value)
{
	ASSERT_OR_RETURN(false, key.size() <= tagKeyMaxLength, "Maximum key length exceeded");
	ASSERT_OR_RETURN(false, value.size() <= tagValueMaxLength, "Maximum value length exceeded");
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false;
#elif defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	// Sentry crash-handling provider
	if (!enabledSentryProvider) { return false; }
	return crashHandlingProviderSetTag_Sentry(key, value);
#else
	// No available setTag for crash handling provider
	return false;
#endif
}

bool crashHandlingProviderSetContext(const std::string& key, const nlohmann::json& contextDictionary)
{
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false;
#elif defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	// Sentry crash-handling provider
	if (!enabledSentryProvider) { return false; }
	return crashHandlingProviderSetContext_Sentry(key, contextDictionary);
#else
	// No available setTag for crash handling provider
	return false;
#endif
}

bool crashHandlingProviderCaptureException(const char* type, const char* value, const std::string& description, bool captureStackTrace, bool handled, const nlohmann::json *additionalData)
{
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false;
#elif defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	// Sentry crash-handling provider
	if (!enabledSentryProvider) { return false; }

	sentry_value_t event = sentry_value_new_event();
	sentry_value_t exc = sentry_value_new_exception(type, value);
	if (captureStackTrace)
	{
		sentry_value_set_stacktrace(exc, NULL, 0);
	}
	sentry_value_t mechanism = sentry_value_new_object();
	sentry_value_set_by_key(mechanism, "type", sentry_value_new_string("generic"));
	if (!description.empty())
	{
		sentry_value_set_by_key(mechanism, "description", sentry_value_new_string_n(description.c_str(), description.size()));
	}
	sentry_value_set_by_key(mechanism, "handled", sentry_value_new_bool(handled));
	if (additionalData != nullptr)
	{
		sentry_value_t additionalDataVal = mapJsonObjectToSentryValue(*additionalData);
		if (sentry_value_get_type(additionalDataVal) == SENTRY_VALUE_TYPE_OBJECT)
		{
			sentry_value_set_by_key(mechanism, "data", additionalDataVal);
		}
		else
		{
			sentry_value_decref(additionalDataVal);
		}
	}
	sentry_value_set_by_key(exc, "mechanism", mechanism);

	sentry_event_add_exception(event, exc);
	auto event_id = sentry_capture_event(event);
	return !sentry_uuid_is_nil(&event_id);
#else
	// Not available for crash handling provider
	return false;
#endif
}

bool useCrashHandlingProvider(int argc, const char * const *argv, bool& out_debugCrashHandler)
{
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false; // use native crash-handling exception handler
#else
	// if compiled with a crash-handling provider, search for "--wz-crash-rpt"
	bool useProvider = true;
	if (argv)
	{
		for (int i = 0; i < argc; ++i)
		{
			if (argv[i] && !strcasecmp(argv[i], "--wz-crash-rpt"))
			{
				useProvider = false;
			}
#if defined(DEBUG)
			else if (argv[i] && !strcasecmp(argv[i], "--wz-debug-crash-handler"))
			{
				out_debugCrashHandler = true;
			}
#endif
		}
	}
	return useProvider;
#endif
}

bool crashHandlingProviderTestCrash()
{
#if !defined(WZ_CRASHHANDLING_PROVIDER)
	return false; // caller should handle its own way
#elif defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	// Sentry crash-handling provider
	if (!enabledSentryProvider) { return false; }
	// test reporting exceptions
	crashHandlingProviderCaptureException(__FUNCTION__, "testexception", "Test crash initiated", false, true);
	std::this_thread::sleep_for(std::chrono::seconds(5)); // (hopefully enough time for the exception to be sent in the background...)
	// trigger an actual crash
# if defined(WZ_OS_WIN)
	RaiseException(0xE000DEAD, EXCEPTION_NONCONTINUABLE, 0, 0);
	return false;
# else
#  if defined(WZ_CC_GNU) && !defined(WZ_CC_INTEL) && !defined(WZ_CC_CLANG) && (7 <= __GNUC__)
#   pragma GCC diagnostic push
#   pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
	static void *invalid_mem = (void *)1;
	memset((char *)invalid_mem, 1, 100);
#  if defined(WZ_CC_GNU) && !defined(WZ_CC_INTEL) && !defined(WZ_CC_CLANG) && (7 <= __GNUC__)
#   pragma GCC diagnostic pop
#  endif
	return false;
# endif
#else
	// No available method for this crash handling provider?
	return false;
#endif
}

#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
// The crash database, as a path in PhysFS's write directory (if it's there).
static optional<std::string> crashDbInWriteDir()
{
	const char *writeDir = PHYSFS_getWriteDir();
	if (writeDir == nullptr)
	{
		return nullopt;
	}
	std::string dir = writeDir;
	if (!strEndsWith(dir, PHYSFS_getDirSeparator()))
	{
		dir += PHYSFS_getDirSeparator();
	}
	if (dir != crashDbParentDir)
	{
		debug(LOG_INFO, "The crash database isn't in the configuration directory, so it can't be cleared");
		return nullopt;
	}
	return std::string(".crash-db");
}

// Deletes the files in a directory of PhysFS's write directory (not its subdirectories)
static void deleteFilesIn(const std::string& dir)
{
	WZ_PHYSFS_enumerateFiles(dir.c_str(), [&dir](const char *file) -> bool {
		const std::string path = dir + "/" + file;
		PHYSFS_Stat stat;
		if (PHYSFS_stat(path.c_str(), &stat) != 0 && stat.filetype == PHYSFS_FILETYPE_REGULAR)
		{
			PHYSFS_delete(path.c_str());
		}
		return true;
	});
}
#endif

void crashHandlingProviderSetReportUploads(CrashReportUploads uploads)
{
#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	if (!enabledSentryProvider || !consentRequired)
	{
		return;
	}
	reportUploads = uploads;
	switch (uploads)
	{
		case CrashReportUploads::Automatic:
			// Consent also sends the crash reports that were waiting
			pendingCrashReports = 0;
			sentry_user_consent_give();
			if (!sessionRunning && !sessionsHeldUntilRestart)
			{
				sentry_start_session();
				sessionRunning = true;
			}
			break;
		case CrashReportUploads::AskAfterCrash:
			if (sessionRunning)
			{
				// Sent while consent is still given
				sentry_end_session();
				sessionRunning = false;
			}
			sentry_user_consent_revoke();
			break;
	}
#else
	(void)uploads;
#endif
}

CrashReportUploads crashHandlingProviderGetReportUploads()
{
	return reportUploads;
}

size_t crashHandlingProviderPendingCrashReports()
{
#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	return enabledSentryProvider ? pendingCrashReports : 0;
#else
	return 0;
#endif
}

void crashHandlingProviderDiscardPendingCrashReports()
{
#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	if (!enabledSentryProvider || pendingCrashReports == 0)
	{
		return;
	}
	pendingCrashReports = 0;
	if (reportUploads == CrashReportUploads::Automatic)
	{
		return;
	}
	// Where the SDK keeps envelopes without consent. Crashpad keeps its own database, which isn't cleared.
	if (const auto crashDb = crashDbInWriteDir())
	{
		deleteFilesIn(crashDb.value() + "/cache");
	}
#endif
}

void crashHandlingProviderForgetInstallation()
{
#if defined(WZ_CRASHHANDLING_PROVIDER_SENTRY)
	if (!enabledSentryProvider)
	{
		return;
	}
	if (sessionRunning)
	{
		sentry_end_session();
		sessionRunning = false;
	}
	// The SDK keeps the ID it read at init, so a session started before the next launch would still carry it
	sessionsHeldUntilRestart = true;
	if (const auto crashDb = crashDbInWriteDir())
	{
		PHYSFS_delete((crashDb.value() + "/installation_id").c_str());
	}
#endif
}
