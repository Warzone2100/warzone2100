/*
	This file is part of Warzone 2100.
	Copyright (C) 2020  Warzone 2100 Project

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

#include <nlohmann/json.hpp> // Must come before WZ includes
using json = nlohmann::json;

#include "version.h"
#include "updatemanager.h"
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <chrono>

#include "lib/framework/wzglobal.h" // required for config.h
#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/waitlog.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/wzstring.h"
#include "urlhelpers.h"
#include "urlrequest.h"
#include "notifications.h"
#include <EmbeddedJSONSignature.h>
#include "3rdparty/propertymatcher.h"
#include "wzpropertyproviders.h"

#include <sodium.h>
#include <re2/re2.h>

#include <atomic>
#include <condition_variable>
#include <mutex>

#if defined(__GNUC__) && !defined(__INTEL_COMPILER) && !defined(__clang__) && ((4 < __GNUC__) || ((4 == __GNUC__) && (7 <= __GNUC_MINOR__)))
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wmaybe-uninitialized" // Ignore on GCC 4.7+
#endif
#if defined(__GNUC__) && !defined(__INTEL_COMPILER) && !defined(__clang__) && (12 <= __GNUC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wstringop-overflow" // Ignore on GCC 12+`
#endif
#define ONLY_C_LOCALE 1
#include <date/date.h>
#if defined(__GNUC__) && !defined(__INTEL_COMPILER) && !defined(__clang__) && (12 <= __GNUC__)
# pragma GCC diagnostic pop
#endif
#if defined(__GNUC__) && !defined(__INTEL_COMPILER) && !defined(__clang__) && ((4 < __GNUC__) || ((4 == __GNUC__) && (7 <= __GNUC_MINOR__)))
# pragma GCC diagnostic pop
#endif

enum class ProcessResult {
	INVALID_JSON,
	NO_MATCHING_CHANNEL,
	MATCHED_CHANNEL_NO_UPDATE,
	UPDATE_FOUND
};

typedef std::function<ProcessResult (const json& updateData, bool validSignature, bool validExpiry)> ProcessJSONDataFileFunc;

struct CachePaths {
	const char* cache_data_path;
	const char* cache_info_path;
};

static std::string configureLinkURL(const std::string& url, BuildPropertyProvider& propProvider);
static bool isValidExpiry(const json& updateData);
typedef std::function<void ()> ProcessDataCompletionHandler;
static void initProcessData(const std::vector<std::string> &updateDataUrls, const char* signatureContext, ProcessJSONDataFileFunc processDataFunc, CachePaths outputPaths, ProcessDataCompletionHandler completionHandler);
static void fetchLatestData(const std::vector<std::string> &updateDataUrls, const char* signatureContext, ProcessJSONDataFileFunc processDataFunc, CachePaths outputPaths, ProcessDataCompletionHandler completionHandler);

class WzUpdateManager {
public:
	static void initUpdateCheck();
private:
	static ProcessResult processUpdateJSONFile(const json& updateData, bool validSignature, bool validExpiry);
};

class WzCompatCheckManager {
public:
	static void initCompatCheck();
private:
	static ProcessResult processCompatCheckJSONFile(const json& updateData, bool validSignature, bool validExpiry);
};

// EmbeddedJSONSignature v2 (composite ML-DSA-65 + Ed25519) public keys
const std::vector<std::string> WZ_UPDATES_VERIFY_KEYS = {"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"};
#define WZ_UPDATES_SIGNATURE_CONTEXT "wz2100-updates"
#define WZ_COMPAT_SIGNATURE_CONTEXT "wz2100-compat"
const std::string WZ_DEFAULT_UPDATE_LINK = "https://warzone2100.github.io/update-data/redirect/updatelink.html";
const std::string WZ_DEFAULT_COMPATINFO_LINK = "https://warzone2100.github.io/update-data/redirect/compatinfolink.html";
#define WZ_UPDATES_CACHE_DIR "cache"
#define WZ_CACHE_INFO_JSON_WZVERSION_KEY "wz_version"
#define WZ_UPDATES_JSON_MAX_SIZE (1 << 25)

static const char updatesCacheDataPath[] = WZ_UPDATES_CACHE_DIR "/wz2100_updates.json";
static const char cacheInfoPath[] = WZ_UPDATES_CACHE_DIR "/cache_info.json";
static const char compatDataPath[] = WZ_UPDATES_CACHE_DIR "/wz2100_compat.json";
static const char compatCacheInfoPath[] = WZ_UPDATES_CACHE_DIR "/cache_info_compat.json";
static CachePaths updatesCachePaths = CachePaths{updatesCacheDataPath, cacheInfoPath};
static CachePaths compatCachePaths = CachePaths{compatDataPath, compatCacheInfoPath};

static std::atomic<int> newVersionAvailable; // -1 if false, 1 if true, 0 if no result (yet, or matching)

static std::mutex compatCheckResultsMutex;
static optional<CompatCheckResults> compatCheckResults = nullopt;
static std::vector<CompatCheckResultsHandlerFunc> registeredCompatCheckResultsHandlers;

// May be called from any thread
void setCompatCheckResults(CompatCheckResults results, bool onlyIfUnset = false)
{
	std::vector<CompatCheckResultsHandlerFunc> handlersToConsume;

	// lock scope
	{
		std::lock_guard<std::mutex> guard(compatCheckResultsMutex);
		if (compatCheckResults.has_value())
		{
			if (onlyIfUnset)
			{
				// expected possibility - just silently return
				return;
			}
			else
			{
				// not expected possibility - log a warning and proceed
				wzAsyncExecOnMainThread([]{ debug(LOG_WARNING, "Overwriting already-set results"); });
			}
		}
		compatCheckResults = results;
		handlersToConsume = std::move(registeredCompatCheckResultsHandlers);
	}

	for (auto& handler : handlersToConsume)
	{
		if (!handler) { continue; }
		handler(results);
	}
}

template<class Duration>
date::sys_time<Duration> parse_ISO_8601(const std::string& timeStr)
{
	std::istringstream inputStream(timeStr);
	date::sys_time<Duration> timepoint;
	inputStream >> date::parse("%FT%TZ", timepoint);
	if (inputStream.fail())
	{
		inputStream.clear();
		inputStream.str(timeStr);
		inputStream >> date::parse("%FT%T%Ez", timepoint);
		if (inputStream.fail())
		{
			throw std::runtime_error("Failed to parse time string");
		}
	}
	return timepoint;
}

// Replaces specific build property keys with their values in a URL string
// Build property keys are surrounded by "{{}}" - i.e. "{{PLATFORM}}" is replaced with the value of the PLATFORM build property
// May be called from a background thread
static std::string configureLinkURL(const std::string& url, BuildPropertyProvider& propProvider)
{
	const std::unordered_set<std::string> permittedBuildPropertySubstitutions = { "PLATFORM", "VERSION_STRING", "GIT_BRANCH" };

	std::vector<std::string> tokens;
	re2::StringPiece input(url);
	std::string tmpToken;

	RE2 re("({{[^\\s{}]+}})");
	while (RE2::FindAndConsume(&input, re, &tmpToken))
	{
		tokens.push_back(tmpToken);
	}

	std::string resultUrl = url;
	for (const auto& token : tokens)
	{
		std::string::size_type pos = resultUrl.find(token, 0);
		if (pos != std::string::npos)
		{
			std::string propValue;
			std::string buildProperty = token.substr(2, token.length() - 4);
			if (permittedBuildPropertySubstitutions.count(buildProperty) > 0)
			{
				propProvider.getPropertyValue(buildProperty, propValue);
			}
			else
			{
				propValue = "prop_not_supported";
			}
			if (!propValue.empty())
			{
				propValue = urlEncode(propValue.c_str());
			}
			resultUrl.replace(pos, token.length(), propValue);
		}
	}

	return resultUrl;
}

// May be called from a background thread
static bool isValidExpiry(const json& updateData)
{
	if (!updateData.is_object())
	{
		wzAsyncExecOnMainThread([]{ debug(LOG_WARNING, "Update data is not an object"); });
		return false;
	}
	if (!updateData.contains("validThru")) { return false; }
	const auto& validThru = updateData["validThru"];
	if (!validThru.is_string()) { return false; }
	std::string validThruStr = validThru.get<std::string>();
	try {
		const auto validThruTimePoint = parse_ISO_8601<std::chrono::system_clock::duration>(validThruStr);
		if (validThruTimePoint >= std::chrono::system_clock::now())
		{
			return true;
		}
		return false;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

static void applyBaseNotificationInfo(WZ_Notification& notification, const json& notificationInfo, size_t maxMinShown = 10)
{
	if (!notificationInfo.is_object())
	{
		return;
	}

	try
	{
		json notificationBase;
		json notificationId;
		json minTimesShown;
		if (notificationInfo.contains("base"))
		{
			notificationBase = notificationInfo["base"];
		}
		if (notificationInfo.contains("id"))
		{
			notificationId = notificationInfo["id"];
		}
		if (notificationInfo.contains("minShown"))
		{
			minTimesShown = notificationInfo["minShown"];
		}

		if (notificationBase.is_string() && notificationId.is_string())
		{
			const std::string notificationIdentifierPrefix = notificationBase.get<std::string>() + "::";
			const std::string notificationIdentifier = notificationIdentifierPrefix + notificationId.get<std::string>();
			removeNotificationPreferencesIf([&notificationIdentifierPrefix, &notificationIdentifier](const std::string &uniqueNotificationIdentifier) -> bool {
				bool hasPrefix = (strncmp(uniqueNotificationIdentifier.c_str(), notificationIdentifierPrefix.c_str(), notificationIdentifierPrefix.size()) == 0);
				return hasPrefix && (notificationIdentifier != uniqueNotificationIdentifier);
			});
			uint8_t minTimesShownValue = 3;
			if (minTimesShown.is_number_integer())
			{
				auto intValue = minTimesShown.get<json::number_integer_t>();
				if (intValue >= 0)
				{
					minTimesShownValue = static_cast<uint8_t>(std::min<json::number_integer_t>(intValue, maxMinShown));
				}
			}
			notification.displayOptions = WZ_Notification_Display_Options::makeIgnorable(notificationIdentifier, minTimesShownValue);
		}
	}
	catch (const std::exception&)
	{
		// Parsing notificationInfo failed
		// no-op - just ignore
	}

	try
	{
		if (notificationInfo.contains("modal"))
		{
			notification.isModal = notificationInfo["modal"].get<bool>();
		}
	}
	catch (const std::exception&)
	{
		// Parsing notificationInfo "modal" failed
		// no-op - just ignore
	}
}

inline void from_json(const nlohmann::json& j, TerrainShaderQuality& p) {
	uint32_t val = j.get<uint32_t>();
	if (val > static_cast<uint32_t>(TerrainShaderQuality_MAX))
	{
		throw nlohmann::json::type_error::create(302, "type must be an valid integer, but is " + std::to_string(val), &j);
	}
	p = static_cast<TerrainShaderQuality>(val);
}

inline void from_json(const nlohmann::json& j, CompatCheckIssue::ConfigFlags& p) {
	if (j.contains("terrain"))
	{
		p.supportedTerrain = j["terrain"].get<std::unordered_set<TerrainShaderQuality>>();
	}
	if (j.contains("multilobby"))
	{
		p.multilobby = j["multilobby"].get<bool>();
	}
	if (j.contains("mapdb"))
	{
		p.mapdb = j["mapdb"].get<bool>();
	}
}

static CompatCheckResults createCompatCheckResults(const std::string& compatNoticeIdStr, const std::string& infoLink, const json& compatNotice, const json& notificationInfo, bool validSignature)
{
	CompatCheckIssue issue;
	issue.identifier = compatNoticeIdStr;
	issue.infoLink = infoLink;

	if (notificationInfo.is_object())
	{
		try
		{
			if (notificationInfo.contains("severity"))
			{
				auto severityStr = notificationInfo["severity"].get<std::string>();
				if (severityStr == "warning")
				{
					issue.severity = CompatCheckIssue::Severity::Warning;
				}
				else if (severityStr == "critical")
				{
					issue.severity = CompatCheckIssue::Severity::Critical;
				}
			}
		}
		catch (const std::exception&)
		{
			// Parsing notificationInfo "severity" failed
			// no-op - just ignore
		}

		try
		{
			if (notificationInfo.contains("unsupported"))
			{
				issue.unsupported = notificationInfo["unsupported"].get<bool>();
			}
		}
		catch (const std::exception&)
		{
			// Parsing notificationInfo "unsupported" failed
			// no-op - just ignore
		}
	}

	// Only apply config changes from data with a valid signature
	if (validSignature && compatNotice.contains("config"))
	{
		auto& compatConfig = compatNotice["config"];
		if (compatConfig.is_object())
		{
			try
			{
				issue.configFlags = compatConfig.get<CompatCheckIssue::ConfigFlags>();
			}
			catch (const std::exception&)
			{
				// Parsing "config" failed
				// no-op - just ignore
			}
		}
	}

	return CompatCheckResults(true, issue);
}

// May be called from a background thread
ProcessResult WzUpdateManager::processUpdateJSONFile(const json& updateData, bool validSignature, bool validExpiry)
{
	if (!updateData.is_object())
	{
		wzAsyncExecOnMainThread([]{ debug(LOG_WARNING, "Update data is not an object"); });
		return ProcessResult::INVALID_JSON;
	}
	const auto channelsIt = updateData.find("channels");
	if (channelsIt == updateData.end() || !channelsIt->is_array())
	{
		wzAsyncExecOnMainThread([]{ debug(LOG_WARNING, "Channels should be an array"); });
		return ProcessResult::INVALID_JSON;
	}
	const auto& channels = *channelsIt;
	auto buildPropProvider = std::make_shared<BuildPropertyProvider>();
	CombinedPropertyProvider propProvider({buildPropProvider, std::make_shared<EnvironmentPropertyProvider>()});
	for (const auto& channel : channels)
	{
		try
		{
			if (!channel.is_object()) continue;
			const auto& channelName = channel.at("channel");
			if (!channelName.is_string()) continue;
			std::string channelNameStr = channelName.get<std::string>();
			const auto& channelConditional = channel.at("channelConditional");
			if (!channelConditional.is_string()) continue;
			if (!PropertyMatcher::evaluateConditionString(channelConditional.get<std::string>(), propProvider))
			{
				// non-matching channel conditional
				continue;
			}
			const auto& releases = channel.at("releases");
			if (!releases.is_array()) continue;
			for (const auto& release : releases)
			{
				try
				{
					const auto& buildPropertyMatch = release.at("buildPropertyMatch");
					if (!buildPropertyMatch.is_string()) continue;
					if (!PropertyMatcher::evaluateConditionString(buildPropertyMatch.get<std::string>(), propProvider))
					{
						// non-matching release buildPropertyMatch
						continue;
					}
					// it matches!
					// verify the release has the required properties
					const auto& releaseVersion = release.at("version");
					if (!releaseVersion.is_string())
					{
						// release version is not a string
						continue;
					}
					std::string releaseVersionStr = releaseVersion.get<std::string>();
					json notificationInfo;
					bool importantUpdate = false;
					if (release.contains("notification"))
					{
						notificationInfo = release["notification"];
					}
					if (notificationInfo.is_object())
					{
						if (notificationInfo.contains("important"))
						{
							const auto& importantVal = notificationInfo["important"];
							if (importantVal.is_boolean())
							{
								importantUpdate = notificationInfo["important"].get<bool>();
							}
						}
					}
					else
					{
						// TODO: Handle lack of notification info?
					}
					std::string updateLink;
					if (release.contains("updateLink"))
					{
						const auto& updateLinkJson = release["updateLink"];
						if (updateLinkJson.is_string())
						{
							updateLink = updateLinkJson.get<std::string>();
						}
					}
					bool hasValidURLPrefix = urlHasAcceptableProtocol(updateLink.c_str());
					if (!validSignature || !validExpiry || updateLink.empty() || !hasValidURLPrefix)
					{
						// use default update link
						updateLink = WZ_DEFAULT_UPDATE_LINK;
					}
					updateLink = configureLinkURL(updateLink, (*buildPropProvider.get()));
					// submit notification (on main thread)
					wzAsyncExecOnMainThread([validSignature, channelNameStr, releaseVersionStr, notificationInfo, updateLink, importantUpdate]{
						debug(LOG_INFO, "Found an available update (%s) in channel (%s)", releaseVersionStr.c_str(), channelNameStr.c_str());
						WZ_Notification notification;
						notification.duration = 0;
						notification.contentTitle = _("Update Available");
						if (validSignature)
						{
							notification.contentText = astringf(_("A new build of Warzone 2100 (%s) is available!"), releaseVersionStr.c_str());
							if (importantUpdate)
							{
								notification.contentText += "\n\n";
								notification.contentText += _("This new version includes important bug fixes and updates, and it is recommended that you update now.");
							}
						}
						else
						{
							notification.contentText = _("A new build of Warzone 2100 is available!");
						}
						notification.action = WZ_Notification_Action(_("Get Update Now"), [updateLink](const WZ_Notification&){
							// Open the updateLink url
							wzAsyncExecOnMainThread([updateLink]{
								if (!openURLInBrowser(updateLink.c_str()))
								{
									debug(LOG_ERROR, "Failed to open url in browser: \"%s\"", updateLink.c_str());
								}
							});
						});
						notification.largeIcon = WZ_Notification_Image("images/warzone2100.png");
						if (notificationInfo.is_object())
						{
							applyBaseNotificationInfo(notification, notificationInfo, 10);
						}
						addNotification(notification, WZ_Notification_Trigger::Immediate());
					});
					newVersionAvailable.store(1);
					return ProcessResult::UPDATE_FOUND;
				}
				catch (const std::exception&)
				{
					// Parsing release failed - skip to next
					continue;
				}
			}
			newVersionAvailable.store(-1);
			return ProcessResult::MATCHED_CHANNEL_NO_UPDATE;
		}
		catch (const std::exception&)
		{
			// Parsing channel failed - skip to next
			continue;
		}
	}
	return ProcessResult::NO_MATCHING_CHANNEL;
}

// May be called from a background thread
void WzUpdateManager::initUpdateCheck()
{
	std::vector<std::string> updateDataUrls = {"https://data.wz2100.net/v2/wz2100.json", "https://warzone2100.github.io/update-data/v2/wz2100.json"};
#if defined(__EMSCRIPTEN__)
	// Bypass browser cache (if needed) by appending a query string parameter
	std::string queryStringParam = std::to_string(std::chrono::duration_cast<std::chrono::minutes>(std::chrono::system_clock::now().time_since_epoch()).count());
	updateDataUrls.insert(updateDataUrls.begin() + 1, "https://data.wz2100.net/v2/wz2100.json?v=" + queryStringParam);
#endif
	initProcessData(updateDataUrls, WZ_UPDATES_SIGNATURE_CONTEXT, WzUpdateManager::processUpdateJSONFile, updatesCachePaths, nullptr);
}

// May be called from a background thread
ProcessResult WzCompatCheckManager::processCompatCheckJSONFile(const json& updateData, bool validSignature, bool validExpiry)
{
	if (!updateData.is_object())
	{
		wzAsyncExecOnMainThread([]{ debug(LOG_WARNING, "Update data is not an object"); });
		return ProcessResult::INVALID_JSON;
	}
	const auto channelsIt = updateData.find("channels");
	if (channelsIt == updateData.end() || !channelsIt->is_array())
	{
		wzAsyncExecOnMainThread([]{ debug(LOG_WARNING, "Channels should be an array"); });
		return ProcessResult::INVALID_JSON;
	}
	const auto& channels = *channelsIt;
	auto buildPropProvider = std::make_shared<BuildPropertyProvider>();
	CombinedPropertyProvider propProvider({buildPropProvider, std::make_shared<EnvironmentPropertyProvider>()});
	for (const auto& channel : channels)
	{
		try
		{
			if (!channel.is_object()) continue;
			const auto& channelName = channel.at("channel");
			if (!channelName.is_string()) continue;
			std::string channelNameStr = channelName.get<std::string>();
			const auto& channelConditional = channel.at("channelConditional");
			if (!channelConditional.is_string()) continue;
			if (!PropertyMatcher::evaluateConditionString(channelConditional.get<std::string>(), propProvider))
			{
				// non-matching channel conditional
				continue;
			}
			const auto& compatNotices = channel.at("compatNotices");
			if (!compatNotices.is_array()) continue;
			for (const auto& compatNotice : compatNotices)
			{
				try
				{
					const auto& propertyMatch = compatNotice.at("propertyMatch");
					if (!propertyMatch.is_string()) continue;
					if (!PropertyMatcher::evaluateConditionString(propertyMatch.get<std::string>(), propProvider))
					{
						// non-matching compatNotice propertyMatch
						continue;
					}
					// it matches - current system matches a compatibility notice
					// verify the compatNotice has the required properties
					const auto& compatNoticeId = compatNotice.at("id");
					if (!compatNoticeId.is_string())
					{
						// compatNoticeId is not a string
						continue;
					}
					std::string compatNoticeIdStr = compatNoticeId.get<std::string>();
					json notificationInfo;
					if (compatNotice.contains("notification"))
					{
						notificationInfo = compatNotice["notification"];
					}
					if (!notificationInfo.is_object())
					{
						// TODO: Handle lack of notification info?
					}
					std::string infoLink;
					if (compatNotice.contains("infoLink"))
					{
						const auto& updateLinkJson = compatNotice["infoLink"];
						if (updateLinkJson.is_string())
						{
							infoLink = updateLinkJson.get<std::string>();
						}
					}
					bool hasValidURLPrefix = urlHasAcceptableProtocol(infoLink.c_str());
					if (!validSignature || !validExpiry || infoLink.empty() || !hasValidURLPrefix)
					{
						// use default compat info link
						infoLink = WZ_DEFAULT_COMPATINFO_LINK;
					}
					infoLink = configureLinkURL(infoLink, (*buildPropProvider.get()));
					// submit notification (on main thread)
					wzAsyncExecOnMainThread([validSignature, channelNameStr, compatNoticeIdStr, notificationInfo, infoLink]{
						debug(LOG_WZ, "Found a matching compatibility notice (%s) in channel (%s)", compatNoticeIdStr.c_str(), channelNameStr.c_str());
						WZ_Notification notification;
						notification.duration = 0;
						notification.contentTitle = _("Compatibility Warning");
						notification.contentText = _("An issue has been detected that may affect Warzone 2100's operation / performance.");
						notification.contentText += "\n\n";
						notification.contentText += _("Please click the button below for more information on how to fix it.");
						if (validSignature)
						{
							notification.contentText += "\n\n";
							notification.contentText += astringf(_("(Notice ID: %s)"), compatNoticeIdStr.c_str());
						}
						notification.action = WZ_Notification_Action(_("More Information"), [infoLink](const WZ_Notification&){
							// Open the infoLink url
							wzAsyncExecOnMainThread([infoLink]{
								if (!openURLInBrowser(infoLink.c_str()))
								{
									debug(LOG_ERROR, "Failed to open url in browser: \"%s\"", infoLink.c_str());
								}
							});
						});
						notification.largeIcon = WZ_Notification_Image("images/notifications/exclamation_triangle.png");
						if (notificationInfo.is_object())
						{
							applyBaseNotificationInfo(notification, notificationInfo, 10);
						}
						addNotification(notification, WZ_Notification_Trigger::Immediate());
					});

					setCompatCheckResults(createCompatCheckResults(compatNoticeIdStr, infoLink, compatNotice, notificationInfo, validSignature));
					return ProcessResult::UPDATE_FOUND;
				}
				catch (const std::exception&)
				{
					// Parsing compatNotice failed - skip to next
					continue;
				}
			}

			setCompatCheckResults(CompatCheckResults(true));
			return ProcessResult::MATCHED_CHANNEL_NO_UPDATE;
		}
		catch (const std::exception&)
		{
			// Parsing channel failed - skip to next
			continue;
		}
	}

	setCompatCheckResults(CompatCheckResults(true));
	return ProcessResult::NO_MATCHING_CHANNEL;
}

// May be called from a background thread
void WzCompatCheckManager::initCompatCheck()
{
	std::vector<std::string> updateDataUrls = {"https://data.wz2100.net/v2/wz2100_compat.json", "https://warzone2100.github.io/update-data/v2/wz2100_compat.json"};
#if defined(__EMSCRIPTEN__)
	// Bypass browser cache (if needed) by appending a query string parameter
	std::string queryStringParam = std::to_string(std::chrono::duration_cast<std::chrono::minutes>(std::chrono::system_clock::now().time_since_epoch()).count());
	updateDataUrls.insert(updateDataUrls.begin() + 1, "https://data.wz2100.net/v2/wz2100_compat.json?v=" + queryStringParam);
#endif
	initProcessData(updateDataUrls, WZ_COMPAT_SIGNATURE_CONTEXT, WzCompatCheckManager::processCompatCheckJSONFile, compatCachePaths, []() {
		// set an unsuccessful result (if no prior result set)
		setCompatCheckResults(CompatCheckResults(false), true);
	});
}

template<typename T>
static json loadDataJsonObject(T&& updateJsonStr)
{
	json updateData;
	try {
		updateData = json::parse(std::forward<T>(updateJsonStr));
	}
	catch (const std::exception &e) {
		std::string errorStr = e.what();
		std::ostringstream errMsg;
		errMsg << "JSON document parsing failed: " << errorStr.c_str();
		throw std::runtime_error(errMsg.str());
	}
	catch (...) {
		throw std::runtime_error("Unexpected exception parsing JSON");
	}
	if (updateData.is_null())
	{
		throw std::runtime_error("JSON document is null");
	}
	if (!updateData.is_object())
	{
		throw std::runtime_error("JSON document is not an object");
	}
	return updateData;
}

static bool cacheInfoIsUsable(CachePaths& paths)
{
	if (!paths.cache_info_path)
	{
		return true;
	}

	// Check if cache was written by the same version of WZ - if not, ignore it
	if (PHYSFS_exists(paths.cache_info_path))
	{
		try {
			// Open the file + read the data
			PHYSFS_file *fileHandle = PHYSFS_openRead(paths.cache_info_path);
			if (fileHandle == nullptr)
			{
				// Unable to open file
				throw std::runtime_error("Failed opening file");
			}
			PHYSFS_sint64 filesize = PHYSFS_fileLength(fileHandle);
			if (filesize <= 0)
			{
				// Invalid file size
				PHYSFS_close(fileHandle);
				throw std::runtime_error("Invalid filesize");
			}
			std::vector<char> fileData(static_cast<size_t>(filesize + 1), '\0');
			if (WZ_PHYSFS_readBytes(fileHandle, fileData.data(), static_cast<PHYSFS_uint32>(filesize)) != filesize)
			{
				// Read failed
				PHYSFS_close(fileHandle);
				throw std::runtime_error("Read failed");
			}
			PHYSFS_close(fileHandle);

			// Parse the json
			json updateData = loadDataJsonObject(fileData.data());

			// Retrieve the version of WZ used to write the cache
			const auto& wz_version = updateData.at(WZ_CACHE_INFO_JSON_WZVERSION_KEY);
			if (!wz_version.is_string())
			{
				return false;
			}
			if (wz_version.get<std::string>() != version_getBuildIdentifierReleaseString())
			{
				return false;
			}

			// passed all checks
			return true;
		}
		catch (const std::exception &e) {
			std::string errorStr = e.what();
			wzAsyncExecOnMainThread([errorStr]{
				debug(LOG_WZ, "Cache info file: %s", errorStr.c_str());
			});
		}
	}
	return false;
}

// May be called from a background thread
static void initProcessData(const std::vector<std::string> &updateDataUrls, const char* signatureContext, ProcessJSONDataFileFunc processDataFunc, CachePaths outputPaths, ProcessDataCompletionHandler completionHandler)
{
	bool handledWithCachedData = false;

	if (PHYSFS_exists(outputPaths.cache_data_path) && cacheInfoIsUsable(outputPaths))
	{
		try {
			// Open the file + read the data
			PHYSFS_file *fileHandle = PHYSFS_openRead(outputPaths.cache_data_path);
			if (fileHandle == nullptr)
			{
				// Unable to open file
				throw std::runtime_error("Failed opening file");
			}
			PHYSFS_sint64 filesize = PHYSFS_fileLength(fileHandle);
			if (filesize < 0 || filesize > WZ_UPDATES_JSON_MAX_SIZE)
			{
				// Invalid file size
				PHYSFS_close(fileHandle);
				throw std::runtime_error("Invalid filesize");
			}
			std::vector<char> fileData(static_cast<size_t>(filesize + 1), '\0');
			if (WZ_PHYSFS_readBytes(fileHandle, fileData.data(), static_cast<PHYSFS_uint32>(filesize)) != filesize)
			{
				// Read failed
				PHYSFS_close(fileHandle);
				throw std::runtime_error("Read failed");
			}
			PHYSFS_close(fileHandle);

			// Extract the digital signature, and verify it
			const auto verifyResult = EmbeddedJSONSignature::verifySignedJsonV2(fileData.data(), fileData.size() - 1, WZ_UPDATES_VERIFY_KEYS, signatureContext);
			bool validSignature = verifyResult.valid();

			if (!validSignature)
			{
				throw std::runtime_error("Invalid file");
			}

			// Parse the remaining json (minus the digital signature)
			json updateData = loadDataJsonObject(verifyResult.verifiedPayload());

			// Determine if the JSON is still valid
			bool validExpiry = isValidExpiry(updateData);
			if (!validExpiry)
			{
				// updateData is outdated
				throw std::runtime_error("Outdated");
			}

			// Process the updates JSON, notify if new version is available
			if (!processDataFunc)
			{
				throw std::runtime_error("Missing processDataFunc");
			}
			const auto processResult = processDataFunc(updateData, validSignature, validExpiry);
			if (processResult == ProcessResult::INVALID_JSON)
			{
				throw std::runtime_error("Invalid JSON");
			}

			// handled with cached data
			handledWithCachedData = true;
		}
		catch (const std::exception &e) {
			std::string errorStr = e.what();
			wzAsyncExecOnMainThread([errorStr]{
				debug(LOG_WZ, "Cached updates file: %s", errorStr.c_str());
			});
			// continue on to fetch a fresh copy
			handledWithCachedData = false;
		}

		if (handledWithCachedData)
		{
			if (completionHandler)
			{
				completionHandler();
			}
			return;
		}
	}

	// Fall-back to URL request for the latest data
	fetchLatestData(updateDataUrls, signatureContext, processDataFunc, outputPaths, completionHandler);
}

// May be called from a background thread
static void fetchLatestData(const std::vector<std::string> &updateDataUrls, const char* signatureContext, ProcessJSONDataFileFunc processDataFunc, CachePaths outputPaths, ProcessDataCompletionHandler completionHandler)
{
	if (updateDataUrls.empty())
	{
		// No urls to check
		wzAsyncExecOnMainThread([]{
			debug(LOG_WARNING, "No more URLs to fetch - failed update check");
		});
		if (completionHandler)
		{
			completionHandler();
		}
		return;
	}

	URLDataRequest* pRequest = new URLDataRequest();
	pRequest->url = updateDataUrls.front();
	std::vector<std::string> additionalUrls(updateDataUrls.begin() + 1, updateDataUrls.end());
	pRequest->onResponse = [additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler](const std::string& url, const HTTPResponseDetails& responseDetails, const std::shared_ptr<MemoryStruct>& data) -> URLRequestHandlingBehavior {

		std::string urlCopy = url;
		long httpStatusCode = responseDetails.httpStatusCode();
		if (httpStatusCode != 200)
		{
			wzAsyncExecOnMainThread([httpStatusCode]{
				debug(LOG_WARNING, "Update check returned HTTP status code: %ld", httpStatusCode);
			});
			fetchLatestData(additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler);
			return URLRequestHandlingBehavior::Done();
		}

		// Extract the digital signature, and verify it
		std::string updateJsonStr;
		bool validSignature = false;
		try {
			const auto verifyResult = EmbeddedJSONSignature::verifySignedJsonV2(data->memory, data->size, WZ_UPDATES_VERIFY_KEYS, signatureContext);
			if (verifyResult.status() == EmbeddedJSONSignature::VerifyStatus::Malformed)
			{
				throw std::runtime_error("Missing signature");
			}
			validSignature = verifyResult.valid();
			// NOTE: Data with an invalid signature is still processed (with validSignature = false)
			updateJsonStr = verifyResult.unverifiedPayload();
		}
		catch (const std::exception& e) {
			std::string errorStr = e.what();
			wzAsyncExecOnMainThread([urlCopy, errorStr]{
				debug(LOG_INFO, "Failed to verify signature: %s; %s", errorStr.c_str(), urlCopy.c_str());
			});
			fetchLatestData(additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler);
			return URLRequestHandlingBehavior::Done();
		}

		// Parse the remaining json (minus the digital signature)
		json updateData;
		try {
			updateData = loadDataJsonObject(updateJsonStr);
		}
		catch (const std::exception &e) {
			std::string errorStr = e.what();
			wzAsyncExecOnMainThread([urlCopy, errorStr]{
				debug(LOG_INFO, "Failed to parse JSON: %s; %s", errorStr.c_str(), urlCopy.c_str());
			});
			fetchLatestData(additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler);
			return URLRequestHandlingBehavior::Done();
		}

		// Determine if the JSON is still valid (note: requires accurate system clock)
		bool validExpiry = isValidExpiry(updateData);

		if ((!validSignature || !validExpiry) && !additionalUrls.empty())
		{
			// signature is invalid, or data is expired, and there are further urls to try to fetch
			// instead of proceeding, try the next url
			fetchLatestData(additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler);
			return URLRequestHandlingBehavior::Done();
		}

		// Otherwise,
		// Do not immediately fail if the validThru date doesn't check out - pass this status to processUpdateJSONFile
		// so it can decide how to trust the parts of the data

		// Process the updates JSON, notify if new version is available
		if (!processDataFunc)
		{
			wzAsyncExecOnMainThread([]{
				debug(LOG_ERROR, "Missing processDataFunc");
			});
			if (completionHandler)
			{
				completionHandler();
			}
			return URLRequestHandlingBehavior::Done();
		}
		const auto processResult = processDataFunc(updateData, validSignature, validExpiry);
		if (completionHandler)
		{
			completionHandler();
		}

		if (validSignature && (processResult != ProcessResult::INVALID_JSON) && isValidExpiry(updateData))
		{
			// Cache the data JSON on disk
			if (!WZ_PHYSFS_isDirectory(WZ_UPDATES_CACHE_DIR))
			{
				// Cache dir should have already been created?
				return URLRequestHandlingBehavior::Done();
			}
			if (outputPaths.cache_data_path)
			{
				PHYSFS_uint32 size = data->size;
				PHYSFS_file *fileHandle = PHYSFS_openWrite(outputPaths.cache_data_path);
				if (fileHandle)
				{
					if (WZ_PHYSFS_writeBytes(fileHandle, data->memory, size) != size)
					{
						// Failed to write data to file
						std::string pathStr = outputPaths.cache_data_path;
						wzAsyncExecOnMainThread([pathStr]{
							debug(LOG_ERROR, "Failed to write cache file: %s", pathStr.c_str());
						});
					}
					PHYSFS_close(fileHandle);
				}
			}
			if (outputPaths.cache_info_path)
			{
				// Also write out the cache info file (which contains the version of WZ used to write the cache)
				json cacheInfoObj = json::object();
				cacheInfoObj[WZ_CACHE_INFO_JSON_WZVERSION_KEY] = version_getBuildIdentifierReleaseString();
				std::string cacheInfoData = cacheInfoObj.dump(2, ' ', true, json::error_handler_t::replace);
				PHYSFS_uint32 size = static_cast<PHYSFS_uint32>(cacheInfoData.size());
				PHYSFS_file *fileHandle = PHYSFS_openWrite(outputPaths.cache_info_path);
				if (fileHandle)
				{
					if (WZ_PHYSFS_writeBytes(fileHandle, cacheInfoData.data(), size) != size)
					{
						// Failed to write data to file
						std::string pathStr = outputPaths.cache_info_path;
						wzAsyncExecOnMainThread([pathStr]{
							debug(LOG_ERROR, "Failed to write cache info file: %s", pathStr.c_str());
						});
					}
					PHYSFS_close(fileHandle);
				}
			}
		}
		return URLRequestHandlingBehavior::Done();
	};
	pRequest->onFailure = [additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler](const std::string& url, URLRequestFailureType type, std::shared_ptr<HTTPResponseDetails> transferDetails) {
		bool tryNextUrl = false;
		switch (type)
		{
			case URLRequestFailureType::INITIALIZE_REQUEST_ERROR:
			case URLRequestFailureType::OPERATION_TIMEOUT:
			case URLRequestFailureType::COULDNT_CONNECT:
				wzAsyncExecOnMainThread([type]{
					debug(LOG_WARNING, "Request failed for update check: %s", to_string(type));
				});
				tryNextUrl = true;
				break;
			case URLRequestFailureType::TRANSFER_FAILED:
				if (!transferDetails)
				{
					wzAsyncExecOnMainThread([]{
						debug(LOG_WARNING, "Update check request failed - but no transfer failure details provided!");
					});
				}
				else
				{
					std::string resultStr = transferDetails->getInternalResultDescription();
					long httpStatusCode = transferDetails->httpStatusCode();
					wzAsyncExecOnMainThread([resultStr, httpStatusCode]{
						debug(LOG_WARNING, "Update check request failed with error \"%s\", and HTTP response code: %ld", resultStr.c_str(), httpStatusCode);
					});
				}
				tryNextUrl = true;
				break;
			case URLRequestFailureType::CANCELLED:
				wzAsyncExecOnMainThread([]{
					debug(LOG_INFO, "Update check was cancelled");
				});
				break;
			case URLRequestFailureType::CANCELLED_BY_SHUTDOWN:
				wzAsyncExecOnMainThread([]{
					debug(LOG_WARNING, "Update check was cancelled by application shutdown");
				});
				break;
		}
		if (tryNextUrl)
		{
			fetchLatestData(additionalUrls, signatureContext, processDataFunc, outputPaths, completionHandler);
		}
	};
	pRequest->maxDownloadSizeLimit = WZ_UPDATES_JSON_MAX_SIZE; // 32 MB (the response should never be this big)
	wzAsyncExecOnMainThread([pRequest]{
		urlRequestData(*pRequest);
		delete pRequest;
	});
}

static std::mutex startupThreadsMutex;
static std::condition_variable startupThreadsDone;
static size_t startupThreadsRunning = 0;

static void startupThreadFinished()
{
	const std::lock_guard<std::mutex> lock(startupThreadsMutex);
	--startupThreadsRunning;
	startupThreadsDone.notify_all();
}

static void launchStartupThread(int (*threadFunc)(void *), const char *name)
{
	{
		const std::lock_guard<std::mutex> lock(startupThreadsMutex);
		++startupThreadsRunning;
	}
	WZ_THREAD *thread = wzThreadCreate(threadFunc, nullptr, name);
	if (thread == nullptr)
	{
		debug(LOG_ERROR, "Failed to create thread: %s", name);
		startupThreadFinished();
		return;
	}
	wzThreadStart(thread);
	wzThreadDetach(thread);
}

/** This runs in a separate thread */
static int updateManagerThreadFunc(void *)
{
	WzUpdateManager::initUpdateCheck();
	startupThreadFinished();
	return 0;
}

/** This runs in a separate thread */
static int compatManagerThreadFunc(void *)
{
	WzCompatCheckManager::initCompatCheck();
	startupThreadFinished();
	return 0;
}

void WzInfoManager::initialize()
{
	// Create the cache dir if it doesn't exist
	if (!WZ_PHYSFS_isDirectory(WZ_UPDATES_CACHE_DIR))
	{
		if (PHYSFS_mkdir(WZ_UPDATES_CACHE_DIR) == 0)
		{
			// PHYSFS_mkdir failed?
			debug(LOG_ERROR, "Failed to create cache folder");
		}
	}

	launchStartupThread(updateManagerThreadFunc, "updateManager");
	launchStartupThread(compatManagerThreadFunc, "compatManager");
}

void WzInfoManager::shutdown()
{
	// They use PhysFS, so they must finish before PHYSFS_deinit()
	WaitLog waitLog("the update check threads");
	std::unique_lock<std::mutex> lock(startupThreadsMutex);
	startupThreadsDone.wait(lock, []() { return startupThreadsRunning == 0; });
}

// Get the compat check results
// NOTE: resultClosure may be called on any thread at any time - use wzAsyncExecOnMainThread inside your closure if you need to perform tasks on the main thread
void asyncGetCompatCheckResults(CompatCheckResultsHandlerFunc resultClosure)
{
	CompatCheckResults resultsCopy = CompatCheckResults(false);

	{
		std::lock_guard<std::mutex> guard(compatCheckResultsMutex);
		// check if already have results
		if (!compatCheckResults.has_value())
		{
			// do not (yet) have results - add closure to the registry
			registeredCompatCheckResultsHandlers.push_back(resultClosure);
			return;
		}

		// already have results - copy them
		resultsCopy = compatCheckResults.value();
	}

	resultClosure(resultsCopy);
}

optional<bool> getVersionCheckNewVersionAvailable()
{
	auto val = newVersionAvailable.load();
	if (val == 0)
	{
		// no result (yet, or matching)
		return nullopt;
	}
	return val == 1;
}
