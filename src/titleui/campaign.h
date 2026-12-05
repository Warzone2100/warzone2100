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

#ifndef __INCLUDED_SRC_TITLEUI_CAMPAIGN_H__
#define __INCLUDED_SRC_TITLEUI_CAMPAIGN_H__

#include "titleui.h"
#include "../modinfo.h"

#include <functional>
#include <string>
#include <vector>

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

const char* difficultyLevelToString(DIFFICULTY_LEVEL difficulty);
const char* getCampaignDifficultyDescriptionString(DIFFICULTY_LEVEL difficulty);

/// A campaign's tweak option (built in, or one of a campaign mod's own), with its default and current value
class WzCampaignTweakOptionSetting
{
public:
	WzCampaignTweakOptionSetting(const std::string& uniqueIdentifier, const WzString& displayName, const WzString& description, bool defaultValue, bool editable)
	: uniqueIdentifier(uniqueIdentifier)
	, displayName(displayName)
	, description(description)
	, defaultValue(defaultValue)
	, currentValue(defaultValue)
	, editable(editable)
	{ }
public:
	std::string uniqueIdentifier;
	WzString displayName;
	WzString description;
	bool defaultValue = false;
	bool currentValue = false;
	bool editable = true;
};

/// The tweak options of the original campaign (no mod), of a campaign mod, or of the original campaign with a balance mod
std::vector<WzCampaignTweakOptionSetting> buildTweakOptionSettings(optional<WzCampaignModInfo> modInfo);

/// The difficulty levels a campaign offers (all of them for the original campaign)
std::vector<DIFFICULTY_LEVEL> campaignDifficultyLevels(const optional<WzCampaignModInfo>& modInfo);

/// One of the original campaign's balances: Remastered, Classic and Pumpkin, then any other balance mods
struct CampaignBalanceChoice
{
	WzString displayName;
	WzString description;     ///< one line
	WzString helpDescription; ///< the longer text for the balance help
	optional<WzCampaignModInfo> modInfo; ///< none for Remastered (and for Classic and Pumpkin until their mods are found)
	bool available = true;    ///< false for a balance mod that isn't installed or isn't compatible
};
std::vector<CampaignBalanceChoice> listCampaignBalanceChoices(const std::vector<WzCampaignModInfo>& availableCampaignMods);
/// What the balance help says before the choices
WzString campaignBalanceHelpIntro();

WzString campaignUniverseName(WzCampaignUniverse universe);
/// Whether a campaign mod runs on this version, ex. "Compatible 4.4.2 - 4.5.0" or "Requires ≥ 4.6.0"
std::string campaignModCompatibilityText(const WzCampaignModInfo& modInfo);

/// Lists the mods in mods/campaign (alternate campaigns and balance mods) on a thread. The completion runs on that
/// thread
typedef std::function<void (std::vector<WzCampaignModInfo> availableCampaignMods)> LoadCampaignModsCompletion;
void loadCampaignModsAsync(LoadCampaignModsCompletion completionHandler);
/// Waits for the mods being listed, and lists no more (before the file system shuts down)
void campaignModsShutdown();

/// Starts a campaign (the original, or a campaign mod) at a campaign file's level, with a balance mod for the original
/// campaign if one is given, and the tweak options' current values
void startCampaign(const optional<WzCampaignModInfo>& campaignMod, const optional<WzCampaignModInfo>& balanceMod, const CAMPAIGN_FILE& campaignFile, const std::vector<WzCampaignTweakOptionSetting>& tweakOptions);

#endif // __INCLUDED_SRC_TITLEUI_CAMPAIGN_H__
