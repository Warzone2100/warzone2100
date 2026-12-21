/*
	This file is part of Warzone 2100.
	Copyright (C) 2024  Warzone 2100 Project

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
/** \file
 *  The campaign mods, tweak options and balances, and the campaign start.
 */

#include "campaign.h"
#include "../frontend.h"
#include "../multiint.h"
#include "../campaigninfo.h"
#include "../seqdisp.h"
#include "../difficulty.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include "lib/framework/file.h"
#include "lib/framework/file_ext.h"
#include "../modding.h"
#include "../version.h"

#include <atomic>
#include <condition_variable>
#include <mutex>

#define WZ2100_CORE_CLASSIC_BALANCE_MOD_FILENAME "wz2100_camclassic.wz"
#define WZ2100_CORE_PUMPKIN_BALANCE_MOD_FILENAME "wz2100_campumpkin.wz"

static std::vector<WzCampaignModInfo> cached_availableCampaignMods;

struct LoadCampaingModsRequest
{
	std::string versionedCampaignModsPath;
	std::string versionedCampaignModsPath_platformDependent;
	LoadCampaignModsCompletion completionHandler;
	const std::atomic<bool>* stop = nullptr;  ///< set at shutdown, to stop listing
};

static bool validateCampaignMod(WzCampaignModInfo& modInfo, const std::string& baseDir, const std::string& realModFilePathAndName)
{
	// Verify the name is not empty
	if (modInfo.name.empty())
	{
		debug(LOG_ERROR, "Campaign mod missing valid name field: %s", realModFilePathAndName.c_str());
		return false;
	}
	// Verify the author is not empty
	if (modInfo.author.empty())
	{
		debug(LOG_ERROR, "Campaign mod missing valid author field: %s", realModFilePathAndName.c_str());
		return false;
	}
	// Verify the license is not empty
	if (modInfo.license.empty())
	{
		debug(LOG_ERROR, "Campaign mod missing valid license field: %s", realModFilePathAndName.c_str());
		return false;
	}
	// Warn if the license isn't recognized (from the list of suggested examples)
	const std::unordered_set<std::string> RecognizedSPDXLicenseExpressions = {
		"CC-BY-4.0 OR GPL-2.0-or-later",
		"CC-BY-3.0 OR GPL-2.0-or-later",
		"GPL-2.0-or-later",
		"CC0-1.0"
	};
	if (RecognizedSPDXLicenseExpressions.count(modInfo.license) == 0)
	{
		debug(LOG_INFO, "Campaign mod has license \"%s\", consider one of the recommended options (ex. \"GPL-2.0-or-later\"): %s", modInfo.license.c_str(), realModFilePathAndName.c_str());
		// not fatal validation failure - continue
	}

	// Verify original campaign balance mods
	if (modInfo.type == WzModType::CampaignBalanceMod)
	{
		// It is expected that original campaign balance mods only modify the following directories:
		// - stats/
		// - script/
		// Anything else should be packaged as an AlternateCampaign

		bool invalidCampaignBalanceModContents = false;
		WZ_PHYSFS_enumerateFiles(baseDir.c_str(), [&](const char* file) -> bool {
			if (file == nullptr) { return true; }
			if (*file == '\0') { return true; }
			std::string realFileName_platformIndependent = baseDir + "/" + file;
			bool isDirectory = WZ_PHYSFS_isDirectory(realFileName_platformIndependent.c_str()) != 0;
			if (isDirectory)
			{
				if (strcmp(file, "stats") == 0)
				{
					return true; // allowed - continue enumeration
				}
				else if (strcmp(file, "script") == 0)
				{
					return true; // allowed - continue enumeration
				}
				else
				{
					// overriding other directories is not allowed
					invalidCampaignBalanceModContents = true;
					return false;
				}
			}
			return true; // continue enumeration
		});

		if (invalidCampaignBalanceModContents)
		{
			debug(LOG_INFO, "Campaign balance mod contains unsupported contents - treating as alternate campaign: %s", realModFilePathAndName.c_str());
			modInfo.type = WzModType::AlternateCampaign;
		}
	}

	// Verify alternate campaign has at least one campaign file listed
	if (modInfo.type == WzModType::AlternateCampaign)
	{
		if (modInfo.campaignFiles.empty())
		{
			debug(LOG_ERROR, "Alternate campaign mod must list one or more valid campaign JSON files in \"campaigns\": %s", realModFilePathAndName.c_str());
			return false;
		}
	}

	return true;
}

static int loadCampaignModsAsyncImpl(void* data)
{
	LoadCampaingModsRequest* pRequestInfo = (LoadCampaingModsRequest*)data;
	if (!pRequestInfo)
	{
		return 1;
	}

	// 1. Enumerate mods/campaign
	std::vector<WzCampaignModInfo> availableMods;
	std::string basePathFull = pRequestInfo->versionedCampaignModsPath;
	std::string basePathFull_PlatformDependent = pRequestInfo->versionedCampaignModsPath_platformDependent;
	bool stopped = false;
	auto enumSuccess = WZ_PHYSFS_enumerateFiles(basePathFull.c_str(), [&availableMods, &stopped, pRequestInfo, basePathFull, basePathFull_PlatformDependent](const char* file) -> bool {
		if (pRequestInfo->stop != nullptr && pRequestInfo->stop->load())
		{
			stopped = true;
			return false; // stop enumeration
		}
		if (file == nullptr) { return true; }
		if (*file == '\0') { return true; }
		std::string realFileName_platformIndependent = basePathFull + "/" + file;
		std::string realFileName_platformDependent = basePathFull_PlatformDependent + PHYSFS_getDirSeparator() + file;
		bool isDirectory = WZ_PHYSFS_isDirectory(realFileName_platformIndependent.c_str()) != 0;
		if (isDirectory)
		{
			return true;
		}

		if (file[0] == '.' || realFileName_platformIndependent.substr(realFileName_platformIndependent.find_last_of('.') + 1) != "wz")
		{
			return true; // skip and continue
		}

		// if it's a .wz file, mount it in a temporary path
		const char * pRealDirStr = PHYSFS_getRealDir(realFileName_platformIndependent.c_str());
		if (!pRealDirStr)
		{
			debug(LOG_ERROR, "Failed to find realdir for: %s", realFileName_platformIndependent.c_str());
			return true; // skip and continue
		}
		std::string realFilePathAndName = pRealDirStr + realFileName_platformDependent;

		if (PHYSFS_mount(realFilePathAndName.c_str(), "WZTempProcessCamMod", PHYSFS_APPEND) == 0)
		{
			debug(LOG_ERROR, "Could not mount %s, because: %s.\nPlease delete or move the file specified.", realFilePathAndName.c_str(), WZ_PHYSFS_getLastError());
			return true; // skip and continue
		}

		// Process the mod .wz file (using the mounted path in WZTempProcessCamMod)
		std::string modInfoPath = "WZTempProcessCamMod/mod-info.json";
		auto modInfo = loadCampaignModInfoFromFile(modInfoPath, "WZTempProcessCamMod");
		if (modInfo.has_value())
		{
			// Add the modFilename and modPath
			modInfo.value().modFilename = file;
			modInfo.value().modPath = std::string(pRealDirStr) + basePathFull_PlatformDependent;

			// attempt to load the mod_banner.png data, if it exists
			std::string modBannerPath = "WZTempProcessCamMod/mod-banner.png";
			if (PHYSFS_exists(modBannerPath.c_str()) != 0)
			{
				loadFileToBufferVectorT<unsigned char>(modBannerPath.c_str(), modInfo.value().modBannerPNGData, false, false);
			}
		}

		// Validate the mod info
		if (modInfo.has_value())
		{
			if (!validateCampaignMod(modInfo.value(), "WZTempProcessCamMod", realFilePathAndName))
			{
				modInfo.reset(); // not loadable
			}
		}

		if (WZ_PHYSFS_unmount(realFilePathAndName.c_str()) == 0)
		{
			debug(LOG_ERROR, "Could not unmount %s, %s", realFilePathAndName.c_str(), WZ_PHYSFS_getLastError());
		}

		if (modInfo.has_value())
		{
			availableMods.push_back(modInfo.value());
		}

		return true; // continue enumeration
	});
	if (stopped)
	{
		delete pRequestInfo;
		return 0;
	}
	if (!enumSuccess)
	{
		debug(LOG_INFO, "Failed to enumerate available campaign mods?");
	}
	pRequestInfo->completionHandler(std::move(availableMods));
	delete pRequestInfo;
	return 0;
}

/// The threads listing the campaign mods
struct CampaignModListings
{
	std::mutex turn;                 ///< held by the listing in progress (each mounts its mods at the same temporary path)
	std::mutex mutex;
	std::condition_variable idle;
	size_t running = 0;              ///< started and not finished
	std::atomic<bool> shutDown{false};
};
static CampaignModListings campaignModListings;

static int listCampaignModsThread(void *data)
{
	{
		std::lock_guard<std::mutex> turn(campaignModListings.turn);
		bool shutDown;
		{
			std::lock_guard<std::mutex> lock(campaignModListings.mutex);
			shutDown = campaignModListings.shutDown;
		}
		if (shutDown)
		{
			delete static_cast<LoadCampaingModsRequest *>(data);
		}
		else
		{
			loadCampaignModsAsyncImpl(data);
		}
	}
	{
		std::lock_guard<std::mutex> lock(campaignModListings.mutex);
		--campaignModListings.running;
	}
	campaignModListings.idle.notify_all();
	return 0;
}

void loadCampaignModsAsync(LoadCampaignModsCompletion completionHandler)
{
	{
		std::lock_guard<std::mutex> lock(campaignModListings.mutex);
		if (campaignModListings.shutDown)
		{
			return;
		}
		++campaignModListings.running;
	}

	// Build the configuration data
	auto pRequest = new LoadCampaingModsRequest();
	pRequest->versionedCampaignModsPath = versionedModsPath(MODS_CAMPAIGN);
	pRequest->versionedCampaignModsPath_platformDependent = convertToPlatformDependentPath(pRequest->versionedCampaignModsPath.c_str()).toUtf8();
	pRequest->completionHandler = completionHandler;
	pRequest->stop = &campaignModListings.shutDown;

	WZ_THREAD * pLoadModsThread = wzThreadCreate(listCampaignModsThread, pRequest);
	if (pLoadModsThread == nullptr)
	{
		debug(LOG_ERROR, "Failed to create thread for loading campaign mods");
		delete pRequest;
		std::lock_guard<std::mutex> lock(campaignModListings.mutex);
		--campaignModListings.running;
	}
	else
	{
		wzThreadDetach(pLoadModsThread);
		// the thread handles deleting pRequest
	}
}

void campaignModsShutdown()
{
	WaitLog waitLog("the campaign mod listings");
	std::unique_lock<std::mutex> lock(campaignModListings.mutex);
	campaignModListings.shutDown = true;
	campaignModListings.idle.wait(lock, []() { return campaignModListings.running == 0; });
}

std::vector<WzCampaignTweakOptionSetting> buildTweakOptionSettings(optional<WzCampaignModInfo> modInfo)
{
	std::vector<WzCampaignTweakOptionSetting> results;

	// built-in, camTweakOptions

	results.emplace_back(
		"timerPowerBonus",
		_("Timer Power Bonus"),
		_("Grant power based on the remaining level timer, so there's no need to wait out the clock."),
		true, true
	);

	results.emplace_back(
		"classicTimers",
		_("Classic Timers"),
		_("Alter / disable timers on specific levels, like the original release. (Allows power-cheating.)"),
		false, true
	);

	results.emplace_back(
		"playerUnitCap40",
		_("40 Unit Limit"),
		_("Lower the player's unit limit to 40, matching the original PS1 release."),
		false, true
	);

	results.emplace_back(
		"autosavesOnly",
		_("Autosaves-Only"),
		_("Disable the ability to manually save / quick-save, limit autosaves to the beginning of each level."),
		false, true
	);

	results.emplace_back(
		"ps1Modifiers",
		_("PS1 Modifiers"),
		_("Reduces the damage the enemy deals to a third of the current difficulty modifier."),
		false, true
	);

	results.emplace_back(
		"infiniteTime",
		_("Infinite Time"),
		_("Missions have no timer where possible (Timer Power Bonus replaced with a small power reward if enabled)."),
		false, true
	);

	results.emplace_back(
		"victoryHints",
		_("Victory Hints"),
		_("Displays a console message every few minutes showing victory related information."),
		true, true
	);

	results.emplace_back(
		"gammaEndBonus",
		_("Finale Fun"),
		_("Activate Final Gamma mission bonus content."),
		true, true
	);

	results.emplace_back(
		"gammaBonusLevel",
		_("Gamma Bonus"),
		_("Extra Gamma mission making use of a map created by the original developement team (map updated by: DARwins)."),
		false, true
	);

	results.emplace_back(
		"insanePlus",
		_("Additional Spawns (Insane difficulty)"),
		_("Enables additional enemy spawns and behavior for Insane difficulty (or higher)."),
		true, true
	);

	results.emplace_back(
		"insanePlusLowDiff",
		_("Additional Spawns (Lower difficulties than Insane)"),
		_("Enables additional enemy spawns and behavior for Hard difficulty or lower."),
		false, true
	);

	results.emplace_back(
		"fastExp",
		_("Fast EXP gain"),
		_("Increases unit experience point gain by 2x."),
		false, true
	);

	results.emplace_back(
		"noExp",
		_("No EXP gain"),
		_("No experience gained. Relive a semblence of your first playthrough again."),
		false, true
	);

	results.emplace_back(
		"towerWars",
		_("Tower Wars"),
		_("Player gets significantly stronger structures."),
		false, true
	);

	results.emplace_back(
		"heavilyDamagedPenalty",
		_("Heavily Damaged Penalty"),
		_("ROF and Speed will be reduced when units or structures are below 25% HP."),
		false, true
	);

	results.emplace_back(
		"unexploredMapOpacity",
		_("Unexplored Map Opacity"),
		_("Partially reveal the layout of the map without exploration."),
		false, true
	);

	results.emplace_back(
		"noCommander",
		_("No Commanders"),
		_("Prevent the production of Commanders to test your multitasking capabilities."),
		false, true
	);

	if (modInfo.has_value())
	{
		for (auto it = results.begin(); it != results.end(); )
		{
			const auto& modCamTweakOptions = modInfo.value().camTweakOptions;
			const auto& uniqueIdentifier = it->uniqueIdentifier;
			auto modCamIt = std::find_if(modCamTweakOptions.begin(), modCamTweakOptions.end(), [uniqueIdentifier](const WzCampaignTweakOption& opt) -> bool {
				return opt.uniqueIdentifier == uniqueIdentifier;
			});
			if (modCamIt == modCamTweakOptions.end())
			{
				// builtin option not found in mod's camTweakOptions - remove it from list
				it = results.erase(it);
			}
			else
			{
				it->defaultValue = modCamIt->enabled;
				it->currentValue = modCamIt->enabled;
				it->editable = modCamIt->userEditable;
				++it;
			}
		}

		// append any customTweakOptions
		for (const auto& customOpt : modInfo.value().customTweakOptions)
		{
			auto localizedDisplayName = WzString::fromUtf8(customOpt.displayName.getLocalizedString());
			auto localizedDescription = WzString::fromUtf8(customOpt.description.getLocalizedString());
			if (localizedDisplayName.isEmpty())
			{
				continue;
			}
			if (customOpt.type != WzCampaignTweakOption::Type::Bool)
			{
				// this doesn't currently support anything else
				continue;
			}
			results.emplace_back(
				customOpt.uniqueIdentifier,
				localizedDisplayName,
				localizedDescription,
				customOpt.enabled, customOpt.userEditable
			);
		}
	}

	return results;
}

void startCampaign(const optional<WzCampaignModInfo>& campaignMod, const optional<WzCampaignModInfo>& balanceMod, const CAMPAIGN_FILE& campaignFile, const std::vector<WzCampaignTweakOptionSetting>& tweakOptions)
{
	campaign_mods.clear();
	if (campaignMod.has_value())
	{
		// Set campaign_mods
		campaign_mods.push_back(campaignMod.value().modFilename);
		// Clear existing level list
		levShutDown();
		levInitialise();
		rebuildSearchPath(mod_campaign, true);
		pal_Init(); // Update palettes.
		// must reload campaign levels, as the campaign mod may provide its own levels
		if (!buildMapList(true))
		{
			debug(LOG_FATAL, "Failed to build map list");
			return;
		}
	}

	if (balanceMod.has_value())
	{
		// Load campaign balance mod
		campaign_mods.push_back(balanceMod.value().modFilename);
		// NOTE: Campaign balance mods shouldn't provide alternate levels, so there shouldn't be a need to reload levels
	}

	SPinit(LEVEL_TYPE::CAMPAIGN);

	sstrcpy(aLevelName, campaignFile.level.toUtf8().c_str());
	setCampaignName(campaignFile.name.toStdString());

	// show video
	if (!campaignFile.video.isEmpty())
	{
		seq_ClearSeqList();
		seq_AddSeqToList(campaignFile.video.toUtf8().c_str(), nullptr, campaignFile.captions.toUtf8().c_str(), false);
		seq_StartNextFullScreenVideo();
	}

	// set tweak options
	std::unordered_map<std::string, nlohmann::json> tweakOptionsJSONMap;
	for (const auto& o : tweakOptions)
	{
		tweakOptionsJSONMap[o.uniqueIdentifier] = nlohmann::json(o.currentValue);
	}
	setCamTweakOptions(tweakOptionsJSONMap);

	debug(LOG_WZ, "Loading campaign level -- %s", aLevelName);
	changeTitleMode(STARTGAME);
}

std::vector<DIFFICULTY_LEVEL> campaignDifficultyLevels(const optional<WzCampaignModInfo>& modInfo)
{
	std::vector<DIFFICULTY_LEVEL> availableDifficultyLevels = { DL_SUPER_EASY, DL_EASY, DL_NORMAL, DL_HARD, DL_INSANE };
	if (modInfo.has_value() && !modInfo.value().difficultyLevels.empty())
	{
		std::vector<DIFFICULTY_LEVEL> filtered;
		const auto& modInfoValueRef = modInfo.value();
		std::copy_if(availableDifficultyLevels.begin(), availableDifficultyLevels.end(), std::back_inserter(filtered), [modInfoValueRef](DIFFICULTY_LEVEL lvl){ return modInfoValueRef.difficultyLevels.count(lvl) > 0; } );
		availableDifficultyLevels = std::move(filtered);
	}
	return availableDifficultyLevels;
}

WzString campaignUniverseName(WzCampaignUniverse universe)
{
	switch (universe)
	{
		case WzCampaignUniverse::WZ2100:
			return _("Warzone 2100 Universe");
		case WzCampaignUniverse::WZ2100Extended:
			return _("WZ2100 Extended Universe");
		case WzCampaignUniverse::Unique:
			return _("Unique Universe");
	}
	return WzString();
}

std::string campaignModCompatibilityText(const WzCampaignModInfo& modInfo)
{
	switch (modInfo.getModCompatibility())
	{
		case WzModCompatibilityResult::NOT_COMPATIBLE:
		{
			std::string minVerString = "≥ ";
			minVerString += modInfo.minVersionSupported;
			return astringf(_("Requires %s"), minVerString.c_str());
		}
		case WzModCompatibilityResult::OK:
			return _("Compatible");
		case WzModCompatibilityResult::MAYBE_COMPATIBLE:
		{
			std::string verCompatRangeStr;
			if (!modInfo.maxVersionTested.empty())
			{
				verCompatRangeStr = modInfo.minVersionSupported + " - " + modInfo.maxVersionTested;
			}
			else
			{
				verCompatRangeStr = "≥ " + modInfo.minVersionSupported;
			}
			return astringf(_("Compatible %s"), verCompatRangeStr.c_str());
		}
	}
	return std::string();
}

const char* difficultyLevelToString(DIFFICULTY_LEVEL difficulty)
{
	switch (difficulty)
	{
	case DL_SUPER_EASY: return _("Super Easy");
	case DL_EASY: return _("Easy");
	case DL_NORMAL: return _("Normal");
	case DL_HARD: return _("Hard");
	case DL_INSANE: return _("Insane");
	}
	return _("Unsupported");
}

const char* getCampaignDifficultyDescriptionString(DIFFICULTY_LEVEL difficulty)
{
	switch (difficulty)
	{
	case DL_SUPER_EASY: return _("A more relaxed playthrough - easier than easy");
	case DL_EASY: return _("A slightly easier challenge than Normal");
	case DL_NORMAL: return _("A fun & challenging experience");
	case DL_HARD: return _("A challenge for players who have beaten the game");
	case DL_INSANE: return _("An unforgiving challenge for experienced players only");
	}
	return _("Unsupported");
}

std::vector<CampaignBalanceChoice> listCampaignBalanceChoices(const std::vector<WzCampaignModInfo>& availableCampaignMods)
{
	std::vector<CampaignBalanceChoice> choices;
	WzString remasteredHelp = _("The remastered campaign experience");
	remasteredHelp += ".\n";
	remasteredHelp += _("Increases the viability of weaponry and designs on a per mission basis.");
	choices.push_back({_("Remastered"), _("The remastered campaign experience"), remasteredHelp, nullopt, true});
	WzString classicHelp = _("Stats of game versions ~2.x - 3.x.");
	classicHelp += "\n";
	classicHelp += _("Unintentionally affected by game patches over the years.");
	choices.push_back({_("Classic"), _("\"Classic\" campaign balance"), classicHelp, nullopt, false});
	choices.push_back({_("Pumpkin"), _("\"Pumpkin\" campaign balance"), _("Matching game version 1.10, this is the closest representation of stats that the original developers (Pumpkin Studios) intended."), nullopt, false});
	constexpr size_t classicModIdx = 1;
	constexpr size_t pumpkinModIdx = 2;

	for (const auto& mod : availableCampaignMods)
	{
		if (mod.type != WzModType::CampaignBalanceMod)
		{
			continue;
		}
		const bool compatible = mod.getModCompatibility() != WzModCompatibilityResult::NOT_COMPATIBLE;
		if (mod.modFilename == WZ2100_CORE_CLASSIC_BALANCE_MOD_FILENAME)
		{
			// already added above in all cases - just update the modinfo
			choices[classicModIdx].modInfo = mod;
			choices[classicModIdx].available = compatible;
			continue;
		}
		if (mod.modFilename == WZ2100_CORE_PUMPKIN_BALANCE_MOD_FILENAME)
		{
			// already added above in all cases - just update the modinfo
			choices[pumpkinModIdx].modInfo = mod;
			choices[pumpkinModIdx].available = compatible;
			continue;
		}
		const WzString description = WzString::fromUtf8(mod.description.getLocalizedString());
		choices.push_back({WzString::fromUtf8(mod.name), description, description, mod, compatible});
	}
	return choices;
}

WzString campaignBalanceHelpIntro()
{
	return _("Warzone 2100 offers multiple balance options for the Original Campaign, reflecting different experiences over its long history.");
}
