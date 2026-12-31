// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025  Warzone 2100 Project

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
 *  Graphics Options form
 */

#include "optionsforms.h"
#include "../widgets/optionspickers.h"

#include "../../warzoneconfig.h"
#include "../../terrain.h"
#include "../../atmos.h"
#include "../../display.h"
#include "../../display3d.h"
#include "../../scene_effect_surfaces.h"
#include "../../effects_destruction.h"
#include "lib/ivis_opengl/piestate.h"
#include "../../texture.h"
#include "lib/framework/wzapp.h"

// MARK: -

OptionInfo::AvailabilityResult TerrainShadingQualityAvailable(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = (getTerrainShaderQuality() == TerrainShaderQuality::NORMAL_MAPPING);
	result.localizedUnavailabilityReason = _("Terrain Shading Quality only applies when using terrain appearance: Remastered (HQ)");
	return result;
}

OptionInfo::AvailabilityResult TerrainDetailAvailable(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = (getTerrainShaderQuality() != TerrainShaderQuality::CLASSIC);
	result.localizedUnavailabilityReason = _("Terrain Detail is not available when using terrain appearance: Classic");
	return result;
}

OptionInfo::AvailabilityResult ShadowsEnabled(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = getDrawShadows();
	result.localizedUnavailabilityReason = _("Shadows are not enabled.");
	return result;
}

OptionInfo::AvailabilityResult SupportsShadowMapping(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	const bool bShadowMappingSupported = pie_supportsShadowMapping().value_or(false);
	result.available = bShadowMappingSupported;
	result.localizedUnavailabilityReason = _("Shadow mapping not available on this system.");
	return result;
}

OptionInfo::AvailabilityResult PerPixelLightingAvailable(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	if (pie_PointLightPerPixelShaderUnavailable())
	{
		result.available = false;
		result.localizedUnavailabilityReason = _("Advanced lighting is not supported by this graphics driver");
		return result;
	}
	result.available = (getTerrainShaderQuality() == TerrainShaderQuality::NORMAL_MAPPING);
	result.localizedUnavailabilityReason = _("Advanced lighting is only available when using terrain appearance: Remastered (HQ)");
	return result;
}

OptionInfo::AvailabilityResult RemasteredTerrainAppearanceAvailable(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = (getTerrainShaderQuality() == TerrainShaderQuality::NORMAL_MAPPING);
	result.localizedUnavailabilityReason = _("Only available when using terrain appearance: Remastered (HQ)");
	return result;
}

OptionInfo::AvailabilityResult HdrSceneInEffect(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = gfx_api::context::get().hdrSceneInEffect();
	result.localizedUnavailabilityReason = _("Requires HDR Lighting (after a restart).");
	return result;
}

OptionInfo::AvailabilityResult HdrLightingSupported(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = gfx_api::context::get().hdrLightingSupported();
	result.localizedUnavailabilityReason = _("Not supported by your graphics driver with the current settings.");
	return result;
}

OptionInfo::AvailabilityResult PerPixelLightingEnabled(const OptionInfo& optionInfo)
{
	OptionInfo::AvailabilityResult result = PerPixelLightingAvailable(optionInfo);
	if (!result.available)
	{
		return result;
	}
	result.available = war_getPointLightPerPixelLighting();
	result.localizedUnavailabilityReason = _("Point Lights are set to Lightmap.");
	return result;
}

OptionInfo::AvailabilityResult UpscalingSharpnessAvailable(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = (war_getSceneUpscalingMode() == SCENE_UPSCALING_MODE::FSR1);
	result.localizedUnavailabilityReason = _("Sharpness applies when Upscaling is set to FSR 1.0.");
	return result;
}

enum class WeatherChoice
{
	Off,
	Classic,
	Enhanced,
};

static WeatherChoice currentWeatherChoice()
{
	if (!atmosGetWeatherEnabled())
	{
		return WeatherChoice::Off;
	}
	return (war_getWeatherStyle() == WEATHER_STYLE::ENHANCED) ? WeatherChoice::Enhanced : WeatherChoice::Classic;
}

/// Off keeps the remembered style
static void setWeatherChoice(WeatherChoice choice)
{
	atmosSetWeatherEnabled(choice != WeatherChoice::Off);
	if (choice != WeatherChoice::Off)
	{
		war_setWeatherStyle((choice == WeatherChoice::Enhanced) ? WEATHER_STYLE::ENHANCED : WEATHER_STYLE::CLASSIC);
	}
	applySceneEffectSurfaces();
}

static OptionInfo::AvailabilityResult EffectsQualityApplies(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = war_getImpactDebris() || war_getDestructionStyle() == DESTRUCTION_STYLE::REMASTERED
		|| currentWeatherChoice() == WeatherChoice::Enhanced || war_getSmokeStyle() == SMOKE_STYLE::ENHANCED;
	result.localizedUnavailabilityReason = _("Applies when Impact Debris is on, Destruction Effects is set to Remastered, or Weather or Smoke is set to Enhanced.");
	return result;
}

static OptionInfo::AvailabilityResult SmokeEnhanced(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = war_getSmokeStyle() == SMOKE_STYLE::ENHANCED;
	result.localizedUnavailabilityReason = _("Applies when Smoke is set to Enhanced.");
	return result;
}

enum class EffectsPreset
{
	Classic,
	Enhanced,
	Custom,
};

/// Classic or Enhanced when Impact Debris, Destruction Effects, the weather and smoke styles, Fog and (for Enhanced) Battle Haze
/// and Effects Quality match it, otherwise Custom. Whether there is weather at all isn't part of either.
static EffectsPreset currentEffectsPreset()
{
	const bool weatherOff = !atmosGetWeatherEnabled();
	const bool fog = pie_GetFogEnabled();
	const DESTRUCTION_STYLE destruction = war_getDestructionStyle();
	if (!war_getImpactDebris() && destruction == DESTRUCTION_STYLE::CLASSIC
		&& (weatherOff || war_getWeatherStyle() == WEATHER_STYLE::CLASSIC) && war_getSmokeStyle() == SMOKE_STYLE::CLASSIC && !fog)
	{
		return EffectsPreset::Classic;
	}
	if (war_getImpactDebris() && destruction == DESTRUCTION_STYLE::REMASTERED
		&& (weatherOff || war_getWeatherStyle() == WEATHER_STYLE::ENHANCED) && fog
		&& war_getSmokeStyle() == SMOKE_STYLE::ENHANCED && war_getBattleHaze()
		&& war_getEffectsQuality() == EFFECTS_QUALITY::HIGH)
	{
		return EffectsPreset::Enhanced;
	}
	return EffectsPreset::Custom;
}

static void setFogEnabled(bool enabled)
{
	if (!enabled)
	{
		pie_SetFogStatus(false);
	}
	pie_EnableFog(enabled);
}

static void applyEffectsPreset(EffectsPreset preset)
{
	if (preset == EffectsPreset::Custom)
	{
		return;
	}
	const bool enhanced = (preset == EffectsPreset::Enhanced);
	war_setImpactDebris(enhanced);
	war_setDestructionStyle(enhanced ? DESTRUCTION_STYLE::REMASTERED : DESTRUCTION_STYLE::CLASSIC);
	destructionStyleChanged();
	war_setWeatherStyle(enhanced ? WEATHER_STYLE::ENHANCED : WEATHER_STYLE::CLASSIC);
	war_setSmokeStyle(enhanced ? SMOKE_STYLE::ENHANCED : SMOKE_STYLE::CLASSIC);
	if (enhanced)
	{
		war_setBattleHaze(true);
		war_setEffectsQuality(EFFECTS_QUALITY::HIGH);
	}
	setFogEnabled(enhanced);
	applySceneEffectSurfaces();
}

// MARK: -

std::shared_ptr<OptionsForm> makeGraphicsOptionsForm()
{
	auto result = OptionsForm::make();

	// Terrain:
	result->addSection(OptionsSection(N_("Terrain"), ""), true);
	{
		auto optionInfo = OptionInfo("gfx.terrainAppearance", N_("Terrain Appearance"), N_("Choose the appearance of terrain."));
		auto valueChanger = OptionsDropdown<TerrainShaderQuality>::make(
			[]() {
				OptionChoices<TerrainShaderQuality> result;
				result.choices = {
					{ WzString::fromUtf8(to_display_string(TerrainShaderQuality::CLASSIC)), _("The classic terrain appearance from the initial release. Low-resolution, pixel-art textures."), TerrainShaderQuality::CLASSIC, !isSupportedTerrainShaderQualityOption(TerrainShaderQuality::CLASSIC) },
					{ WzString::fromUtf8(to_display_string(TerrainShaderQuality::MEDIUM)), _("The normal terrain appearance used as the default for more than a decade. Higher-resolution, recreated textures."), TerrainShaderQuality::MEDIUM, !isSupportedTerrainShaderQualityOption(TerrainShaderQuality::MEDIUM) },
					{ WzString::fromUtf8(to_display_string(TerrainShaderQuality::NORMAL_MAPPING)), _("The remastered, high-quality terrain appearance. High-resolution, with modern bump + specular mapping. Requires more memory and a better GPU."), TerrainShaderQuality::NORMAL_MAPPING, !isSupportedTerrainShaderQualityOption(TerrainShaderQuality::NORMAL_MAPPING) }
				};
				auto currentValue = getTerrainShaderQuality();
				result.currentIdx = (currentValue >= 0) ? static_cast<size_t>(currentValue) : 1;
				return result;
			},
			[](const auto& newValue) -> bool {
				if (!isSupportedTerrainShaderQualityOption(newValue))
				{
					return false;
				}
				if (!setTerrainShaderQuality(newValue))
				{
					debug(LOG_ERROR, "Failed to set terrain shader quality: %s", to_display_string(newValue).c_str());
					return false;
				}
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.terrainShadingQuality", N_("Terrain Shading Quality"), N_("The quality of terrain shading (normal maps, specular highlights, etc). Higher settings improve terrain details at the expense of performance and memory usage."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		optionInfo.addAvailabilityCondition(TerrainShadingQualityAvailable);
		auto valueChanger = OptionsPicker<int32_t>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<int32_t> result;
				result.choices = {
					{ _("Medium Quality"), "", 512 },
					{ _("High Quality"), "", 1024 },
				};
				result.setCurrentIdxForValue(getTerrainMappingTexturesMaxSize());
				return result;
			},
			[](const auto& newValue) -> bool {
				if (!setTerrainMappingTexturesMaxSize(newValue))
				{
					debug(LOG_ERROR, "Failed to set terrain mapping texture quality: %d", newValue);
					return false;
				}
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.terrainDetail", N_("Terrain Detail"), N_("The geometric detail of the terrain. Higher settings smooth the terrain mesh, at the expense of memory usage and map load time."));
		optionInfo.addAvailabilityCondition(TerrainDetailAvailable);
		auto valueChanger = OptionsPicker<int32_t>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<int32_t> result;
				result.choices = {
					{ _("Off"), _("The classic, low-poly terrain mesh."), 1 },
					{ _("Medium"), _("Smoothed terrain mesh."), 2 },
					{ _("High"), _("Smoothed terrain mesh, higher detail."), 3 },
					{ _("Ultra"), _("Smoothed terrain mesh, highest detail. Uses more memory."), 4 },
				};
				if (!result.setCurrentIdxForValue(getTerrainMeshSubdivision()))
				{
					result.currentIdx = 0;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				if (!setTerrainMeshSubdivision(newValue))
				{
					debug(LOG_ERROR, "Failed to set terrain detail: %d", newValue);
					return false;
				}
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Shadows:
	result->addSection(OptionsSection(N_("Shadows"), ""), true);
	{
		auto optionInfo = OptionInfo("gfx.drawShadows", N_("Draw Shadows"), N_("Whether to draw shadows."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.currentIdx = (getDrawShadows()) ? 1 : 0;
				return result;
			},
			[](const auto& newValue) -> bool {
				setDrawShadows(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.drawShadowsTerrain", N_("Terrain Shadows"), N_("Whether terrain casts shadows."));
		optionInfo.addAvailabilityCondition(ShadowsEnabled);
		optionInfo.addAvailabilityCondition(SupportsShadowMapping);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getDrawTerrainShadows());
				return result;
			},
			[](const auto& newValue) -> bool {
				setDrawTerrainShadows(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("gfx.shadowDetail", N_("Shadow Detail"), N_("The level of detail of shadows close to the camera. Higher settings draw sharper shadows, at the expense of performance and memory usage."));
		optionInfo.addAvailabilityCondition(ShadowsEnabled);
		optionInfo.addAvailabilityCondition(SupportsShadowMapping);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ _("Normal"), "", 1 },
					{ _("High"), "", 3 },
				};
				uint32_t currValue = pie_getShadowCascades();
				if (!result.setCurrentIdxForValue(currValue))
				{
					result.choices.push_back({WzString::format("(Custom: %" PRIu32 ")", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newCascades) -> bool {
				if (!pie_supportsShadowMapping().value_or(false))
				{
					return false;
				}
				if (!pie_setShadowCascades(newCascades))
				{
					debug(LOG_ERROR, "Failed to set shadow cascades: %" PRIu32, newCascades);
					return false;
				}
				war_setShadowCascades(newCascades);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.shadowResolution", N_("Shadow Resolution"), N_("The internal resolution used to render shadow maps. Higher values improve shadow appearance at the expense of performance and memory usage."));
		optionInfo.addAvailabilityCondition(ShadowsEnabled);
		optionInfo.addAvailabilityCondition(SupportsShadowMapping);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ WzString::fromUtf8(_("Normal")) + " (2048)", "", 2048 },
					{ WzString::fromUtf8(_("High")) + " (4096)", "", 4096 },
				};
				uint32_t currValue = pie_getShadowMapResolution();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(Custom: %" PRIu32 ")", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newResolution) -> bool {
				if (!pie_supportsShadowMapping().value_or(false))
				{
					return false;
				}
				if (!pie_setShadowMapResolution(newResolution))
				{
					debug(LOG_ERROR, "Failed to set map resolution: %" PRIu32, newResolution);
					return false;
				}
				war_setShadowMapResolution(newResolution);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.shadowFiltering", N_("Shadow Filtering"), N_("How much filtering / smoothing is applied to shadow appearance. Higher settings smooth shadows more at the expense of performance."));
		optionInfo.addAvailabilityCondition(ShadowsEnabled);
		optionInfo.addAvailabilityCondition(SupportsShadowMapping);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ _("Low"), "", 3 },
					{ _("High"), "", 5 },
					{ _("Ultra"), "", 7 },
				};
				uint32_t currValue = gfx_api::context::get().getShadowConstants().shadowFilterSize;
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(Custom: %" PRIu32 ")", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newFilterSize) -> bool {
				if (!pie_supportsShadowMapping().value_or(false))
				{
					return false;
				}
				auto shadowConstants = gfx_api::context::get().getShadowConstants();
				shadowConstants.shadowFilterSize = newFilterSize;
				if (!gfx_api::context::get().setShadowConstants(shadowConstants))
				{
					debug(LOG_ERROR, "Failed to set shadow filter size: %" PRIu32, newFilterSize);
					return false;
				}
				war_setShadowFilterSize(newFilterSize);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.contactShadows", N_("Contact Shadows"),
			N_("Screen-space contact shadows. Adds small-scale shadow detail next to shadow mapping. May impact performance."));
		optionInfo.addAvailabilityCondition(SupportsShadowMapping);
		auto valueChanger = OptionsDropdown<CONTACT_SHADOWS_MODE>::make(
			[]() {
				OptionChoices<CONTACT_SHADOWS_MODE> result;
				result.choices = {
					{ _("Off"), "", CONTACT_SHADOWS_MODE::OFF },
					{ _("Low"), "", CONTACT_SHADOWS_MODE::LOW },
					{ _("Normal"), "", CONTACT_SHADOWS_MODE::NORMAL },
					{ _("High"), _("Warning: This preset can significantly reduce frame rate!"), CONTACT_SHADOWS_MODE::HIGH },
				};
				result.setCurrentIdxForValue(war_getContactShadowsMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setContactShadowsMode(newValue);
				applySceneEffectSurfaces();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Lighting:
	result->addSection(OptionsSection(N_("Lighting"), ""), true);
	{
		auto optionInfo = OptionInfo("gfx.pointLights", N_("Point Lights"), N_("How point lights are rendered in the game."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		optionInfo.addAvailabilityCondition(PerPixelLightingAvailable);
		auto valueChanger = OptionsPicker<bool>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Lightmap"), _("Use a classic lightmap to calculate point lights impacting objects and tiles. (Classic & Normal default. Fastest performance.)"), false },
					{ _("Per-Pixel (HQ)"), _("Use advanced per-pixel point-lighting to improve visuals. (May impact performance. Requires a more powerful GPU.)"), true, (getTerrainShaderQuality() != TerrainShaderQuality::NORMAL_MAPPING) },
				};
				result.setCurrentIdxForValue(war_getPointLightPerPixelLighting());
				return result;
			},
			[](const auto& newValue) -> bool {
				if (getTerrainShaderQuality() != TerrainShaderQuality::NORMAL_MAPPING)
				{
					// point light per pixel lighting is only supported in normal_mapping mode
					if (newValue)
					{
						return false;
					}
				}
				auto shadowConstants = gfx_api::context::get().getShadowConstants();
				shadowConstants.isPointLightPerPixelEnabled = newValue;
				if (!gfx_api::context::get().setShadowConstants(shadowConstants))
				{
					debug(LOG_ERROR, "Failed to set per pixel point lighting value: %d", (int)newValue);
					return false;
				}
				war_setPointLightPerPixelLighting(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.muzzleFlashLights", N_("Muzzle Flash Lights"), N_("Whether firing weapons light up their surroundings. Rapid fire makes these flicker, which some may prefer to turn off."));
		optionInfo.addAvailabilityCondition(PerPixelLightingEnabled);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_getMuzzleFlashLighting());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setMuzzleFlashLighting(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("gfx.projectileLights", N_("Projectile Lights"), N_("Whether burning and glowing projectiles light what they pass. (May impact performance. Requires a more powerful GPU.)"));
		optionInfo.addAvailabilityCondition(PerPixelLightingEnabled);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_getProjectileLighting());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setProjectileLighting(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("gfx.hdrLighting", N_("HDR Lighting"), N_("Lights blend more naturally, and bright highlights fade smoothly instead of clipping to white. No HDR display needed."));
		optionInfo.addAvailabilityCondition(HdrLightingSupported);
		optionInfo.setRequiresRestart(true);
		auto valueChanger = OptionsPicker<HDR_LIGHTING_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<HDR_LIGHTING_MODE> result;
				// Show what Auto currently resolves to (it follows the Point Lights setting)
				WzString autoName = WzString(_("Auto")) + " (" + (war_getHdrLighting() ? _("On") : _("Off")) + ")";
				result.choices = {
					{ (war_getHdrLightingMode() == HDR_LIGHTING_MODE::AUTO) ? autoName : WzString(_("Auto")), _("On while Point Lights is set to Per-Pixel (HQ)."), HDR_LIGHTING_MODE::AUTO },
					{ _("On"), "", HDR_LIGHTING_MODE::ON },
					{ _("Off"), "", HDR_LIGHTING_MODE::OFF },
				};
				result.setCurrentIdxForValue(war_getHdrLightingMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setHdrLightingMode(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	{
		auto optionInfo = OptionInfo("gfx.bloom", N_("Bloom"), N_("Bright lights and highlights glow softly into their surroundings."));
		optionInfo.addAvailabilityCondition(HdrSceneInEffect);
		auto valueChanger = OptionsPicker<BLOOM_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<BLOOM_MODE> result;
				result.choices = {
					{ _("Off"), "", BLOOM_MODE::OFF },
					{ _("Low"), "", BLOOM_MODE::LOW },
					{ _("Medium"), "", BLOOM_MODE::MEDIUM },
					{ _("High"), "", BLOOM_MODE::HIGH },
				};
				result.setCurrentIdxForValue(war_getBloomMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setBloomMode(newValue);
				applySceneEffectSurfaces();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Effects:
	result->addSection(OptionsSection(N_("Effects"), ""), true);
	{
		auto optionInfo = OptionInfo("gfx.effectsPreset", N_("Effects Preset"), N_("Sets Effects Quality, Impact Debris, Destruction Effects, Smoke, Battle Haze, Weather and Fog together. Weather that is off stays off."));
		optionInfo.setIsPreset(true);
		auto valueChanger = OptionsDropdown<EffectsPreset>::make(
			[]() {
				OptionChoices<EffectsPreset> result;
				result.choices = {
					{ _("Classic"), _("The original effects, with the new ones off."), EffectsPreset::Classic },
					{ _("Enhanced"), _("Turns on the new effects and Fog, at High quality."), EffectsPreset::Enhanced },
				};
				if (!result.setCurrentIdxForValue(currentEffectsPreset()))
				{
					result.choices.push_back({ _("Custom"), "", EffectsPreset::Custom });
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				applyEffectsPreset(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.effectsQuality", N_("Effects Quality"), N_("How much debris, smoke, rain and snow to draw. Higher settings may impact performance."));
		optionInfo.addAvailabilityCondition(EffectsQualityApplies);
		auto valueChanger = OptionsDropdown<EFFECTS_QUALITY>::make(
			[]() {
				OptionChoices<EFFECTS_QUALITY> result;
				result.choices = {
					{ _("Low"), "", EFFECTS_QUALITY::LOW },
					{ _("Medium"), "", EFFECTS_QUALITY::MEDIUM },
					{ _("High"), "", EFFECTS_QUALITY::HIGH },
				};
				result.setCurrentIdxForValue(war_getEffectsQuality());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setEffectsQuality(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.impactDebris", N_("Impact Debris"), N_("Hits throw chips of rock, metal, concrete, etc."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_getImpactDebris());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setImpactDebris(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.destructionStyle", N_("Destruction Effects"), N_("How destroyed units and structures break apart. Remastered throws their parts along the hit that destroyed them."));
		auto valueChanger = OptionsDropdown<DESTRUCTION_STYLE>::make(
			[]() {
				OptionChoices<DESTRUCTION_STYLE> result;
				result.choices = {
					{ _("Classic"), "", DESTRUCTION_STYLE::CLASSIC },
					{ _("Remastered"), "", DESTRUCTION_STYLE::REMASTERED },
				};
				result.setCurrentIdxForValue(war_getDestructionStyle());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setDestructionStyle(newValue);
				destructionStyleChanged();
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.smokeStyle", N_("Smoke"), N_("Enhanced draws soft smoke, rocket trails and dust that explosions and other lights shine on. May impact performance."));
		auto valueChanger = OptionsDropdown<SMOKE_STYLE>::make(
			[]() {
				OptionChoices<SMOKE_STYLE> result;
				result.choices = {
					{ _("Classic"), "", SMOKE_STYLE::CLASSIC },
					{ _("Enhanced"), "", SMOKE_STYLE::ENHANCED },
				};
				result.setCurrentIdxForValue(war_getSmokeStyle());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setSmokeStyle(newValue);
				applySceneEffectSurfaces();
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.battleHaze", N_("Battle Haze"), N_("Explosions and fires leave haze along the ground, which clears after a while."));
		optionInfo.addAvailabilityCondition(SmokeEnhanced);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_getBattleHaze());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setBattleHaze(newValue);
				applySceneEffectSurfaces();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.fog", N_("Fog"), N_("Enables an atmospheric fog effect that increases over distance."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(pie_GetFogEnabled());
				return result;
			},
			[](const auto& newValue) -> bool {
				setFogEnabled(newValue);
				applySceneEffectSurfaces();
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.ssao", N_("SSAO"), N_("Screen-space ambient occlusion. Darkens creases and contact areas for stronger depth cues. May impact performance."));
		auto valueChanger = OptionsPicker<SSAO_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<SSAO_MODE> result;
				result.choices = {
					{ _("Off"), "", SSAO_MODE::OFF },
					{ _("Low"), "", SSAO_MODE::LOW },
					{ _("Normal"), "", SSAO_MODE::NORMAL },
					{ _("High"), "", SSAO_MODE::HIGH },
					{ _("Ultra"), "", SSAO_MODE::ULTRA },
				};
				result.setCurrentIdxForValue(war_getSsaoMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setSsaoMode(newValue);
				applySceneEffectSurfaces();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.ssr", N_("SSR"), N_("Screen-space reflections (water). May impact performance."));
		optionInfo.addAvailabilityCondition(RemasteredTerrainAppearanceAvailable);
		auto valueChanger = OptionsPicker<SSR_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<SSR_MODE> result;
				result.choices = {
					{ _("Off"), "", SSR_MODE::OFF },
					{ _("Low"), "", SSR_MODE::LOW },
					{ _("Normal"), "", SSR_MODE::NORMAL },
					{ _("High"), "", SSR_MODE::HIGH },
					{ _("Ultra"), "", SSR_MODE::ULTRA },
				};
				result.setCurrentIdxForValue(war_getSsrMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setSsrMode(newValue);
				applySceneEffectSurfaces();
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.screenShake", N_("Screen Shake"), N_("The screen shakes for certain large explosions and large structure destructions."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getShakeStatus());
				return result;
			},
			[](const auto& newValue) -> bool {
				setShakeStatus(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.weather", N_("Weather"), N_("Show weather effects, like rain and snow, on maps that use them. Enhanced draws them on the GPU."));
		auto valueChanger = OptionsDropdown<WeatherChoice>::make(
			[]() {
				OptionChoices<WeatherChoice> result;
				result.choices = {
					{ _("Off"), "", WeatherChoice::Off },
					{ _("Classic"), "", WeatherChoice::Classic },
					{ _("Enhanced"), "", WeatherChoice::Enhanced },
				};
				result.setCurrentIdxForValue(currentWeatherChoice());
				return result;
			},
			[](const auto& newValue) -> bool {
				setWeatherChoice(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Textures:
	result->addSection(OptionsSection(N_("Textures"), ""), true);
	{
		auto optionInfo = OptionInfo("gfx.textureSizeLimit", N_("Texture Size Limit"), N_("Textures larger than the configured limit will be downsampled. Unless running on a system with limited available memory, this should usually be set to the maximum value."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ "512", "", 512 },
					{ "1024", "", 1024 },
					{ "2048", "", 2048 },
//					{ "4096", "", 4096 },
				};
				uint32_t currValue = static_cast<uint32_t>(getTextureSize());
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(Custom: %" PRIu32 ")", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newTexSize) -> bool {
				setTextureSize(newTexSize);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		// TRANSLATORS: "LOD" = "Level of Detail" - this setting is used to describe how level of detail (in textures) is preserved as distance increases (examples: "Default", "High", etc)
		std::string lodDistanceString = N_("LOD Distance");
		auto optionInfo = OptionInfo("gfx.lodDistance", lodDistanceString.c_str(), N_("How level of detail (in textures) is preserved as distance increases."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		optionInfo.setRequiresRestart(true);
		auto valueChanger = OptionsPicker<int>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<int> result;
				result.choices = {
					{ _("Default"), _("The system default (no supplied bias, may result in less sharp visuals)."), 0 }, // the *system* default (no supplied bias)
					{ _("High"), _("Use LOD Distance bias to increase visual sharpness."), WZ_LODDISTANCEPERCENTAGE_HIGH },
				};
				int currValue = war_getLODDistanceBiasPercentage();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(Custom: %" PRIu32 ")", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setLODDistanceBiasPercentage(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Advanced:
	result->addSection(OptionsSection(N_("Advanced"), ""), true);
	{
		auto optionInfo = OptionInfo("gfx.backend", N_("Graphics Backend"), N_("The graphics backend used by the game for rendering."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		optionInfo.setRequiresRestart(true);
		auto valueChanger = OptionsDropdown<video_backend>::make(
			[]() {
				const std::vector<video_backend> availableBackends = wzAvailableGfxBackends();
				OptionChoices<video_backend> result;
				for (const auto& backend : availableBackends)
				{
					WzString description;
					switch (backend)
					{
					case video_backend::vulkan:
						description = _("Modern graphics API, supporting all features and effects. If your system supports it, this should usually be your first choice.");
						break;
					case video_backend::opengl:
						description = _("An older graphics API that may work better on older graphics hardware or systems that don't support Vulkan. Supports most features and effects.");
						break;
					default:
						break;
					}
					result.choices.push_back({ WzString::fromUtf8(to_display_string(backend)), description, backend });
				}
				auto currValue = war_getGfxBackend();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// somehow the current graphics backend isn't in the available list... add it
					result.choices.push_back({ WzString::fromUtf8(to_display_string(currValue)), "", currValue });
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setGfxBackend(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.renderResolution", N_("Render Resolution"), N_("The percentage of the display resolution used to render the 3D world, which is then upscaled to your display. Lower values improve performance at the cost of sharpness. The interface is always rendered at full resolution."));
		auto valueChanger = OptionsPicker<uint32_t>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<uint32_t> result;
				result.choices = {
					{ _("Native"), _("Render the 3D world at the full display resolution."), 100 },
					{ WzString::fromUtf8("75%"), "", 75 },
					{ WzString::fromUtf8("67%"), "", 67 },
					{ WzString::fromUtf8("59%"), "", 59 },
					{ WzString::fromUtf8("50%"), "", 50 },
					{ WzString::fromUtf8("33%"), "", 33 },
					{ _("Dynamic"), _("Automatically adjusts render resolution to keep GPU frame times within the display's budget. Requires GPU timing support."), 0 },
				};
				uint32_t currValue = war_getRenderResolutionPercent();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(Custom: %" PRIu32 "%%)", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				// dynamic resolution keeps the scene targets at native size,
				// the controller drives the per frame fraction from there
				const uint32_t scalePercent = (newValue == 0) ? 100 : newValue;
				if (!gfx_api::context::get().setSceneRenderScale(scalePercent))
				{
					debug(LOG_ERROR, "Failed to set render resolution: %" PRIu32 "%%", scalePercent);
					return false;
				}
				war_setRenderResolutionPercent(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.upscaling", N_("Upscaling"), N_("How the 3D world is upscaled to your display when Render Resolution is below Native. FSR 1.0 (AMD FidelityFX Super Resolution) preserves edges and detail better than bilinear filtering."));
		auto valueChanger = OptionsPicker<SCENE_UPSCALING_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<SCENE_UPSCALING_MODE> result;
				result.choices = {
					{ _("Bilinear"), _("Simple bilinear filtering."), SCENE_UPSCALING_MODE::BILINEAR },
					{ WzString::fromUtf8("FSR 1.0"), _("AMD FidelityFX Super Resolution 1.0, an edge adaptive upscaler with sharpening. Works best combined with antialiasing."), SCENE_UPSCALING_MODE::FSR1 },
				};
				result.setCurrentIdxForValue(war_getSceneUpscalingMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				auto gfxMode = (newValue == SCENE_UPSCALING_MODE::FSR1)
					? gfx_api::context::scene_upscaling_mode::fsr1
					: gfx_api::context::scene_upscaling_mode::bilinear;
				if (!gfx_api::context::get().setSceneUpscalingMode(gfxMode))
				{
					debug(LOG_ERROR, "Failed to set upscaling mode");
					return false;
				}
				war_setSceneUpscalingMode(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("gfx.upscalingSharpness", N_("Upscaling Sharpness"), N_("How much sharpening FSR 1.0 applies to the upscaled image."));
		optionInfo.addAvailabilityCondition(UpscalingSharpnessAvailable);
		auto valueChanger = OptionsPicker<int>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<int> result;
				result.choices = {
					{ _("Maximum"), "", 0 },
					{ _("High"), "", 25 },
					{ _("Medium"), "", 50 },
					{ _("Low"), "", 100 },
				};
				int currValue = war_getUpscalingSharpness();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(Custom: %d)", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setUpscalingSharpness(newValue);
				display3d_setUpscalingSharpness(war_getUpscalingSharpness() / 100.f);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("gfx.antialiasing", N_("Antialiasing"), N_("MSAA (Multisample Anti-Aliasing). Smooths jagged edges at the cost of performance."));
		optionInfo.addAvailabilityCondition(IsNotInGame);
		optionInfo.setRequiresRestart(true);
		auto valueChanger = OptionsPicker<int>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				const auto maxAA = pie_GetMaxAntialiasing();
				OptionChoices<int> result;
				result.choices = {
					{ _("Off"), "", 0 }
				};
				for (int value = 2; value <= maxAA; value *= 2)
				{
					result.choices.push_back({ WzString::number(value) + "x", "", value });
				}
				auto currValue = war_getAntialiasing();
				if (!result.setCurrentIdxForValue(currValue))
				{
					result.choices.push_back({ WzString::number(currValue) + "x", "", currValue });
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				war_setAntialiasing(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.smaa", N_("SMAA"), N_("Post-process antialiasing over the 3D world. Works alongside Antialiasing and improves FSR 1.0 upscaling quality."));
		auto valueChanger = OptionsPicker<SMAA_MODE>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<SMAA_MODE> result;
				result.choices = {
					{ _("Off"), "", SMAA_MODE::OFF },
					{ _("Low"), "", SMAA_MODE::LOW },
					{ _("Medium"), "", SMAA_MODE::MEDIUM },
					{ _("High"), "", SMAA_MODE::HIGH },
					{ _("Ultra"), "", SMAA_MODE::ULTRA },
				};
				result.setCurrentIdxForValue(war_getSmaaMode());
				return result;
			},
			[](const auto& newValue) -> bool {
				if (!display3d_setSmaaMode(newValue))
				{
					debug(LOG_ERROR, "Failed to set SMAA mode");
					return false;
				}
				war_setSmaaMode(newValue);
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gfx.vsync", N_("Vertical Sync"), N_("Vertical Sync (V-Sync) synchronizes the game's frame rate with your monitor's refresh rate to eliminate screen tearing, and avoid wasted GPU cycles."));
		auto valueChanger = OptionsPicker<gfx_api::context::swap_interval_mode>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<gfx_api::context::swap_interval_mode> result;
				result.choices = {
					{ _("Off"), "", gfx_api::context::swap_interval_mode::immediate },
					{ _("On"), "", gfx_api::context::swap_interval_mode::vsync },
					{ _("Adaptive"), "", gfx_api::context::swap_interval_mode::adaptive_vsync }
				};
				result.setCurrentIdxForValue(to_swap_mode(war_GetVsync()));
				return result;
			},
			[](const auto& newValue) -> bool {
				auto canChange = gfx_api::context::get().setSwapInterval(newValue, []() {
					wzPostChangedSwapInterval();
				});
				if (!canChange)
				{
					debug(LOG_INFO, "Vsync mode not supported by system: %d", to_int(newValue));
					return false;
				}
				war_SetVsync(to_int(newValue));
				return true;
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	return result;
}
