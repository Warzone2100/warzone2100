/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2024  Warzone 2100 Project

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
/** @file
 *  Warzone Global configuration functions.
 */

#ifndef __INCLUDED_SRC_WARZONECONFIG_H__
#define __INCLUDED_SRC_WARZONECONFIG_H__

#include "lib/framework/frame.h"
#include "lib/framework/wzstring.h"
#include "lib/sequence/sequence.h"
#include "lib/sound/sounddefs.h"
#include "multiplaydefs.h"
#include <string>
#include <stdint.h>

#define	CAMERASPEED_MAX		(5000)
#define	CAMERASPEED_MIN		(100)
#define	CAMERASPEED_DEFAULT	(2500)
#define	CAMERASPEED_STEP	(100)

#define GAMEPAD_CURSOR_SPEED_MIN          (200)
#define GAMEPAD_CURSOR_SPEED_MAX          (2000)
#define GAMEPAD_CURSOR_SPEED_DEFAULT      (1000)
#define GAMEPAD_CURSOR_SPEED_STEP         (100)
#define GAMEPAD_DEADZONE_MIN              (5)
#define GAMEPAD_DEADZONE_MAX              (40)
#define GAMEPAD_DEADZONE_DEFAULT          (15)
#define GAMEPAD_TRIGGER_THRESHOLD_MIN     (20)
#define GAMEPAD_TRIGGER_THRESHOLD_MAX     (90)
#define GAMEPAD_TRIGGER_THRESHOLD_DEFAULT (50)
#define GAMEPAD_MAGNETISM_MAX             (100)
#define GAMEPAD_MAGNETISM_DEFAULT         (50)

#define MIN_MPINACTIVITY_MINUTES 4
#define MIN_MPGAMETIMELIMIT_MINUTES 30

#define WZ_LODDISTANCEPERCENTAGE_HIGH -50

/***************************************************************************/
/*
 *	Global Definitions
 */
/***************************************************************************/
enum FMV_MODE
{
	FMV_FULLSCREEN,
	FMV_1X,
	FMV_2X,
	FMV_MAX
};

enum class JS_BACKEND
{
	quickjs,
	num_backends // Must be last!
};

bool js_backend_from_str(const char *str, JS_BACKEND &output_backend);
std::string to_string(JS_BACKEND backend);

enum class TrapCursorMode : uint8_t
{
	Disabled = 0,
	Enabled,
	Automatic
};

enum class GamepadMode : uint8_t
{
	Disabled = 0,   // gamepad support fully off - the SDL gamepad subsystem is never initialized
	Enabled,        // gamepad support always active
	Automatic       // gamepad support active while a controller is connected (default)
};

/***************************************************************************/
/*
 *	Global ProtoTypes
 */
/***************************************************************************/
void war_SetDefaultStates();
void war_SetFMVmode(FMV_MODE mode);
FMV_MODE war_GetFMVmode();
void war_SetAllowSubtitles(bool);
bool war_GetAllowSubtitles();
void war_setWindowMode(WINDOW_MODE);
WINDOW_MODE war_getWindowMode();
void war_setAntialiasing(int);
int war_getAntialiasing();
void war_SetTrapCursor(TrapCursorMode v);
TrapCursorMode war_GetTrapCursor();
void war_SetGamepadMode(GamepadMode v);
GamepadMode war_GetGamepadMode();
void war_SetGamepadCursorSpeed(int speed);
int war_GetGamepadCursorSpeed();
void war_SetGamepadStickDeadzone(int percent);
int war_GetGamepadStickDeadzone();
void war_SetGamepadTriggerThreshold(int percent);
int war_GetGamepadTriggerThreshold();
void war_SetGamepadCursorMagnetism(int percent);
int war_GetGamepadCursorMagnetism();
void war_SetGamepadInvertRightStick(bool inverted);
bool war_GetGamepadInvertRightStick();
void war_SetGamepadSwapSticks(bool swapped);
bool war_GetGamepadSwapSticks();
void war_SetGamepadRumble(bool enabled);
bool war_GetGamepadRumble();
void war_SetGamepadShowLayoutOnConnect(bool enabled);
bool war_GetGamepadShowLayoutOnConnect();
void war_SetGamepadLayoutSeenDevices(const std::string& deviceGUIDs);
const std::string& war_GetGamepadLayoutSeenDevices();
bool war_GetColouredCursor();
void war_SetColouredCursor(bool enabled);
void war_SetVsync(int value);
int war_GetVsync();
void war_SetDisplayScale(unsigned int scale);
unsigned int war_GetDisplayScale();
// non-fullscreen window sizes / screen
void war_SetWidth(UDWORD width);
UDWORD war_GetWidth();
void war_SetScreen(int screen);
int war_GetScreen();
void war_SetHeight(UDWORD height);
UDWORD war_GetHeight();
// fullscreen display mode + screen
void war_SetFullscreenModeWidth(UDWORD width);
UDWORD war_GetFullscreenModeWidth();
void war_SetFullscreenModeScreen(int screen);
int war_GetFullscreenModeScreen();
void war_SetFullscreenModeHeight(UDWORD height);
UDWORD war_GetFullscreenModeHeight();
float war_GetFullscreenModePixelDensity();
void war_SetFullscreenModePixelDensity(float pixelDensity);
float war_GetFullscreenModeRefreshRate();
void war_SetFullscreenModeRefreshRate(float refreshRate);
void war_setToggleFullscreenMode(int mode);
int war_getToggleFullscreenMode();
void war_SetVideoBufferDepth(UDWORD videoBufferDepth);
UDWORD war_GetVideoBufferDepth();
void war_SetPauseOnFocusLoss(bool enabled);
bool war_GetPauseOnFocusLoss();
bool war_GetMusicEnabled();
void war_SetMusicEnabled(bool enabled);
HRTFMode war_GetHRTFMode();
void war_SetHRTFMode(HRTFMode mode);
int war_GetMapZoom();
void war_SetMapZoom(int mapZoom);
int war_GetMapZoomRate();
void war_SetMapZoomRate(int mapZoomRate);
int war_GetRadarZoom();
void war_SetRadarZoom(int radarZoom);
bool war_GetRadarJump();
void war_SetRadarJump(bool radarJump);
int war_GetCameraSpeed();
void war_SetCameraSpeed(int cameraSpeed);
int8_t war_GetSPcolor();
void war_SetSPcolor(int color);
void war_setMPcolour(int colour);
int war_getMPcolour();
void war_setScanlineMode(SCANLINE_MODE mode);
SCANLINE_MODE war_getScanlineMode();
void war_setFMVGamma(float gamma);
float war_getFMVGamma();
video_backend war_getGfxBackend();
void war_setGfxBackend(video_backend backend);
WzString war_getVideoDecoderBackend();
bool war_setVideoDecoderBackend(const WzString& backend);
JS_BACKEND war_getJSBackend();
void war_setJSBackend(JS_BACKEND backend);
bool war_getAutoAdjustDisplayScale();
void war_setAutoAdjustDisplayScale(bool autoAdjustDisplayScale);
int war_getAutoLagKickSeconds();
void war_setAutoLagKickSeconds(int seconds);
int war_getAutoLagKickAggressiveness();
void war_setAutoLagKickAggressiveness(int aggressiveness);
int war_getAutoDesyncKickSeconds();
void war_setAutoDesyncKickSeconds(int seconds);
int war_getAutoNotReadyKickSeconds();
void war_setAutoNotReadyKickSeconds(int seconds);
bool war_getDisableReplayRecording();
void war_setDisableReplayRecording(bool disable);
// Dev-only: force preferring the legacy folder savegame over the new GameState blob when a save has both.
bool war_getDevForceOldSavegameLoad();
void war_setDevForceOldSavegameLoad(bool force);
int war_getMaxReplaysSaved();
void war_setMaxReplaysSaved(int maxReplaysSaved);
int war_getOldLogsLimit();
void war_setOldLogsLimit(int oldLogsLimit);
uint32_t war_getMPInactivityMinutes();
void war_setMPInactivityMinutes(uint32_t minutes);
uint32_t war_getMPGameTimeLimitMinutes();
void war_setMPGameTimeLimitMinutes(uint32_t minutes);
uint16_t war_getMPopenSpectatorSlots();
void war_setMPopenSpectatorSlots(uint16_t spectatorSlots);
PLAYER_LEAVE_MODE war_getMPPlayerLeaveMode();
void war_setMPPlayerLeaveMode(PLAYER_LEAVE_MODE);
uint16_t war_getMPPlayerReconnectWaitSeconds();
void war_setMPPlayerReconnectWaitSeconds(uint16_t seconds);
uint16_t war_getMPUnitLimitSetting();
void war_setMPUnitLimitSetting(uint32_t unitLimit);

enum class MP_CHAT_MODE : uint8_t
{
	ON = 0,
	QUICK_CHAT_ONLY = 1
};
MP_CHAT_MODE war_getMPChatMode();
void war_setMPChatMode(MP_CHAT_MODE mode);

/// Where the lobby screen puts its chat
enum class LOBBY_CHAT_LAYOUT : uint8_t
{
	UNDER_MAP_AND_RULES = 0,
	BESIDE_PLAYERS = 1
};
LOBBY_CHAT_LAYOUT war_getLobbyChatLayout();
void war_setLobbyChatLayout(LOBBY_CHAT_LAYOUT layout);

void war_setLastIpServerConnect(const std::string& serverName);
const std::string& war_getLastIpServerConnect();

int war_getFogEnd();
int war_getFogStart();
void war_setFogEnd(int end);
void war_setFogStart(int start);
int war_getLODDistanceBiasPercentage();
void war_setLODDistanceBiasPercentage(int bias);
int war_getMinimizeOnFocusLoss();
void war_setMinimizeOnFocusLoss(int val);
void war_setCursorScale(unsigned int scale);
unsigned int war_getCursorScale();

uint32_t war_getShadowFilterSize();
void war_setShadowFilterSize(uint32_t filterSize);
uint32_t war_getShadowCascades();
void war_setShadowCascades(uint32_t cascades);
uint32_t war_getShadowMapResolution();
void war_setShadowMapResolution(uint32_t resolution);

uint32_t war_getRenderResolutionPercent();
void war_setRenderResolutionPercent(uint32_t percent);

enum class SCENE_UPSCALING_MODE
{
	BILINEAR,
	FSR1,
};
SCENE_UPSCALING_MODE war_getSceneUpscalingMode();
void war_setSceneUpscalingMode(SCENE_UPSCALING_MODE mode);
// RCAS sharpness in hundredths of stops (0 is sharpest, 200 is the least sharp)
int war_getUpscalingSharpness();
void war_setUpscalingSharpness(int hundredthsOfStops);

enum class SMAA_MODE : uint8_t
{
	OFF,
	LOW,
	MEDIUM,
	HIGH,
	ULTRA,
};
SMAA_MODE war_getSmaaMode();
void war_setSmaaMode(SMAA_MODE mode);

bool war_getPointLightPerPixelLighting();
void war_setPointLightPerPixelLighting(bool perPixelEnabled);

bool war_getMuzzleFlashLighting();
void war_setMuzzleFlashLighting(bool muzzleFlashesEnabled);

bool war_getProjectileLighting();
void war_setProjectileLighting(bool projectilesEnabled);

enum class HDR_LIGHTING_MODE : uint8_t
{
	OFF,
	ON,
	AUTO,
};
HDR_LIGHTING_MODE war_getHdrLightingMode();
void war_setHdrLightingMode(HDR_LIGHTING_MODE mode);
/// Whether HDR lighting is asked for: On, or Auto with per-pixel point lights and normal mapped terrain
bool war_getHdrLighting();

/// Bloom strength (takes effect only while the scene is HDR)
enum class BLOOM_MODE : uint8_t
{
	OFF,
	LOW,
	MEDIUM,
	HIGH,
};
BLOOM_MODE war_getBloomMode();
void war_setBloomMode(BLOOM_MODE mode);

/// The main menu backdrop (the Menu Background option)
enum class MENU_BACKGROUND_MODE : uint8_t
{
	CLASSIC,                   ///< random still images (the classic backdrops)
	DESIGN_BAY,                ///< the animated 3D Design Bay
	DESIGN_BAY_MINIMAL_MOTION, ///< the Design Bay without camera motion, explode or fly-ins
};
MENU_BACKGROUND_MODE war_getMenuBackgroundMode();
void war_setMenuBackgroundMode(MENU_BACKGROUND_MODE mode);
/// How much the Design Bay spends on its look (the Menu Background Quality option)
enum class MENU_SCENE_QUALITY : uint8_t
{
	AUTO,   ///< High on desktop builds, Medium on the web build - a level lower when the GPU can't keep up
	LOW,    ///< the studio lighting only (no shadow atlas, reflections, volumetrics or depth of field)
	MEDIUM, ///< + soft shadows, sky occlusion, floor reflection, volumetric light (smaller maps, fewer steps)
	HIGH,   ///< + depth of field, full-size maps and more steps
	LIVE,   ///< the design screen's cap in live games: Medium with half the sky directions and no volumetric light
};
MENU_SCENE_QUALITY war_getMenuSceneQuality();
void war_setMenuSceneQuality(MENU_SCENE_QUALITY quality);
/// Debug: draw the Design Bay straight into the swapchain (no render-graph passes, no frosted glass)
bool war_getMenuSceneForceDirect();
void war_setMenuSceneForceDirect(bool forceDirect);
/// Debug: the Design Bay shows how long each render pass takes on the GPU (not in the options)
bool war_getMenuSceneTimings();
void war_setMenuSceneTimings(bool enabled);
/// The Design Bay marks holidays and other occasions, and has rare surprises (the Seasonal Surprises option)
bool war_getMenuSceneSurprises();
void war_setMenuSceneSurprises(bool enabled);
/// The Design Bay always shows this occasion (an `occasions` id from menuscene/occasions.json), whatever the date,
/// or "" = by the date (the Occasion option, shown when Alt is held as Options opens)
const std::string& war_getMenuSceneOccasion();
void war_setMenuSceneOccasion(const std::string& occasion);

enum class SSAO_MODE : uint8_t
{
	OFF,
	LOW,
	NORMAL,
	HIGH,
	ULTRA,
};
SSAO_MODE war_getSsaoMode();
void war_setSsaoMode(SSAO_MODE mode);
/// True when SSAO is not Off.
bool war_getSSAO();

enum class SSR_MODE : uint8_t
{
	OFF,
	LOW,
	NORMAL,
	HIGH,
	ULTRA,
};
SSR_MODE war_getSsrMode();
void war_setSsrMode(SSR_MODE mode);

enum class CONTACT_SHADOWS_MODE : uint8_t
{
	OFF,
	LOW,
	NORMAL,
	HIGH,
};
CONTACT_SHADOWS_MODE war_getContactShadowsMode();
void war_setContactShadowsMode(CONTACT_SHADOWS_MODE mode);

/// Whether hits throw debris chips
bool war_getImpactDebris();
void war_setImpactDebris(bool enabled);

/// How destroyed units, structures and features break apart
enum class DESTRUCTION_STYLE : uint8_t
{
	CLASSIC,     // generic bouncing debris (effects.cpp's gravitons)
	REMASTERED,  // thrown along the killing hit (effects_destruction.cpp)
};
DESTRUCTION_STYLE war_getDestructionStyle();
void war_setDestructionStyle(DESTRUCTION_STYLE style);

/// How rain and snow are drawn, when weather is on
enum class WEATHER_STYLE : uint8_t
{
	CLASSIC,   // atmos.cpp's particles
	ENHANCED,  // drawn on the GPU (effects_weather.cpp)
};
WEATHER_STYLE war_getWeatherStyle();
void war_setWeatherStyle(WEATHER_STYLE style);

/// How smoke is drawn
enum class SMOKE_STYLE : uint8_t
{
	CLASSIC,   // sprites
	ENHANCED,  // soft volumes, trails and dust (atmosphere_pass.cpp)
};
SMOKE_STYLE war_getSmokeStyle();
void war_setSmokeStyle(SMOKE_STYLE style);

/// Whether battles leave haze along the ground (with Enhanced smoke)
bool war_getBattleHaze();
void war_setBattleHaze(bool enabled);

/// How much debris and Enhanced weather draw: chip counts and limits, hops, hot flakes, weather density
enum class EFFECTS_QUALITY : uint8_t
{
	LOW,
	MEDIUM,
	HIGH,
};
EFFECTS_QUALITY war_getEffectsQuality();
void war_setEffectsQuality(EFFECTS_QUALITY quality);

bool war_getGroupsMenuEnabled();
void war_setGroupsMenuEnabled(bool enabled);
uint8_t war_getOptionsButtonVisibility();
void war_setOptionsButtonVisibility(uint8_t val);

void war_runtimeOnlySetAllowVulkanImplicitLayers(bool allowed); // not persisted to config
bool war_getAllowVulkanImplicitLayers();

bool war_getPlayAudioCue_GroupReporting();
void war_setPlayAudioCue_GroupReporting(bool val);

enum class ConnectionProviderType : uint8_t;

void war_setHostConnectionProvider(ConnectionProviderType pt);
ConnectionProviderType war_getHostConnectionProvider();

bool war_getLobbyDisableIPv6();
void war_setLobbyDisableIPv6(bool enabled);
bool war_getLobbyFilterIPv6Only();
void war_setLobbyFilterIPv6Only(bool enabled);

bool net_backend_from_str(const char* str, ConnectionProviderType& pt);
std::string to_string(ConnectionProviderType pt);

/**
 * Enable or disable sound initialization
 *
 * \param	soundEnabled	enable sound (or not)
 */
void war_setSoundEnabled(bool soundEnabled);

/**
 * Whether we should initialize sound or not
 *
 * \return	Enable sound (or not)
 */
bool war_getSoundEnabled();

#endif // __INCLUDED_SRC_WARZONECONFIG_H__
