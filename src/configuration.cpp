/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project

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
/**
 * @file configuration.cpp
 * Saves your favourite options.
 *
 */

#include "lib/framework/wzconfig.h"
#include "lib/framework/input.h"
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/netplay/connection_provider_registry.h"
#include "lib/netplay/netplay.h"
#include "lib/sound/mixer.h"
#include "lib/sound/sounddefs.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/piestate.h" // for fog
#include "lib/widget/virtualkeyboard.h"

#include "ai.h"
#include "component.h"
#include "configuration.h"
#include "difficulty.h"
#include "ingameop.h"
#include "multiint.h"
#include "profiles.h"
#include "multiplay.h"
#include "multistat.h"
#include "radar.h"
#include "seqdisp.h"
#include "texture.h"
#include "warzoneconfig.h"
#include "titleui/titleui.h"
#include "activity.h"
#include "nethelpers.h"
#include "lib/framework/wzapp.h"
#include "display3d.h" // for building animation speed
#include "atmos.h"
#include "display.h"
#include "keybind.h" // for MAP_ZOOM_RATE_STEP
#include "loadsave.h" // for autosaveEnabled
#include "terrain.h"
#include "lib/netplay/netlobby.h"
#include "hci/groups.h"
#include "hud/hudsettings.h"
#include "titleui/mainmenu.h"
#include "titleui/menu/menuskin.h"

#include <type_traits>

#include "3rdparty/INIReaderWriter.h"
#include "3rdparty/gsl_finally.h"

#include <fmt/format.h>

// ////////////////////////////////////////////////////////////////////////////

#define GAMESERVERPORT		2100
#define BASECONFVERSION		1
#define CURRCONFVERSION		4

static const char *fileName = "config";

// The tech level of the last game that this player set up (not stored in the config)
static uint32_t ownTechLevel = 1;

// ////////////////////////////////////////////////////////////////////////////

// PhysFS helpers

static inline std::string WZ_PHYSFS_getRealPath(const char *filename)
{
	std::string fullPath = WZ_PHYSFS_getRealDir_String(filename);
	if (fullPath.empty()) { return fullPath; }
	fullPath += PHYSFS_getDirSeparator();
	fullPath += filename;
	return fullPath;
}

static inline optional<uint64_t> WZ_PHYSFS_getFileSize(const char *filename)
{
	PHYSFS_Stat metaData = {};
	if (PHYSFS_stat(filename, &metaData) == 0)
	{
		return nullopt; // failed to get file info
	}
	if (metaData.filesize < 0)
	{
		// unknown filesize
		return nullopt;
	}
	return static_cast<uint64_t>(metaData.filesize);
}

// ////////////////////////////////////////////////////////////////////////////

static optional<int> iniSectionGetInteger(const INIReaderWriter::IniSection& iniSection, const std::string& key, optional<int> defaultValue = nullopt)
{
	if (!iniSection.HasValue(key))
	{
		return defaultValue;
	}
	try {
		auto valueStr = iniSection.Get(key, "");
		int valueInt = std::stoi(valueStr);
		return valueInt;
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Failed to convert value for key: \"%s\" to integer; error: %s", key.c_str(), e.what());
		return defaultValue;
	}
}

static void iniSectionSetInteger(INIReaderWriter::IniSection& iniSection, const std::string& key, int value)
{
	iniSection.SetString(key, std::to_string(value));
}

static optional<float> iniSectionGetFloat(const INIReaderWriter::IniSection& iniSection, const std::string& key, optional<float> defaultValue = nullopt)
{
	if (!iniSection.HasValue(key))
	{
		return defaultValue;
	}
	try {
		auto valueStr = iniSection.Get(key, "");
		float valueFloat = std::stof(valueStr);
		return valueFloat;
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Failed to convert value for key: \"%s\" to float; error: %s", key.c_str(), e.what());
		return defaultValue;
	}
}

static void iniSectionSetFloat(INIReaderWriter::IniSection& iniSection, const std::string& key, float value)
{
	iniSection.SetString(key, fmt::format("{:g}", value));
}

static optional<bool> iniSectionGetBool(const INIReaderWriter::IniSection& iniSection, const std::string& key, optional<bool> defaultValue = nullopt)
{
	if (!iniSection.HasValue(key))
	{
		return defaultValue;
	}
	auto valueStr = WzString::fromUtf8(iniSection.Get(key, "")).toLower();
	// first check if it's equal to "true" or "false" (case-insensitive)
	if (valueStr == "true")
	{
		return true;
	}
	else if (valueStr == "false")
	{
		return false;
	}
	else
	{
		// check for 1 or 0
		if (auto valueInt = iniSectionGetInteger(iniSection, key))
		{
			if (valueInt.value() == 1)
			{
				return true;
			}
			else if (valueInt.value() == 0)
			{
				return false;
			}
		}
	}
	return defaultValue;
}

static void iniSectionSetBool(INIReaderWriter::IniSection& iniSection, const std::string& key, bool value)
{
	iniSection.SetString(key, (value) ? "true" : "false");
}

static optional<std::string> iniSectionGetString(const INIReaderWriter::IniSection& iniSection, const std::string& key, optional<std::string> defaultValue = nullopt)
{
	if (!iniSection.HasValue(key))
	{
		return defaultValue;
	}
	std::string result = iniSection.Get(key, "");
	// To support prior INI files written by QSettings, strip surrounding "" if present
	if (!result.empty() && result.front() == '"' && result.back() == '"')
	{
		if (result.size() <= 2)
		{
			return std::string();
		}
		result = result.substr(1, result.size() - 2);
	}
	return result;
}

bool saveIniFile(const char* outputPath, const INIReaderWriter& ini)
{
	// write out ini file changes
	std::string iniOutput = ini.dump();
	if (!saveFile(outputPath, iniOutput.c_str(), iniOutput.size()))
	{
		debug(LOG_ERROR, "Ini write failed");
		return false;
	}
	return true;
}

constexpr uint64_t MAX_CONFIG_FILE_SIZE = 1024 * 1024 * 2; // 2 MB seems like enough...

static INIReaderWriter loadConfigIniFile(const char* inputFile)
{
	uint64_t fileStatSize = WZ_PHYSFS_getFileSize(inputFile).value_or(0);
	if (fileStatSize > MAX_CONFIG_FILE_SIZE)
	{
		debug(LOG_ERROR, "Could not read existing configuration file \"%s\"; filesize (%" PRIu64 ") exceeds max", inputFile, fileStatSize);
		return INIReaderWriter();
	}

	std::vector<char> fileContentsBuffer;

	{
		// load in the existing ini file
		PHYSFS_File* file = PHYSFS_openRead(inputFile);
		if (!file)
		{
			debug(LOG_WZ, "Could not read existing configuration file \"%s\"", inputFile);
			return INIReaderWriter();
		}

		auto close_filehandle_finally = gsl::finally([&file, inputFile] {
			if (!PHYSFS_close(file))
			{
				debug(LOG_ERROR, "Error closing %s: %s", inputFile, WZ_PHYSFS_getLastError());
				// but continue on...
			}
			file = nullptr;
		});

		debug(LOG_WZ, "Reading configuration from: %s", WZ_PHYSFS_getRealPath(inputFile).c_str());

		// get file size from the open file handle
		PHYSFS_sint64 filesize = PHYSFS_fileLength(file);
		if (filesize <= 0)
		{
			// File size could not be determined. Is a directory?
			debug(LOG_INFO, "Could not read existing configuration file \"%s\"; filesize returned (%" PRIi64 ")", inputFile, static_cast<int64_t>(filesize));
			return INIReaderWriter();
		}
		if (static_cast<uint64_t>(filesize) > MAX_CONFIG_FILE_SIZE)
		{
			debug(LOG_ERROR, "Could not read existing configuration file \"%s\"; filesize (%" PRIu64 ") exceeds max", inputFile, static_cast<uint64_t>(filesize));
			return INIReaderWriter();
		}
		ASSERT_OR_RETURN(INIReaderWriter(), filesize < static_cast<PHYSFS_sint64>(std::numeric_limits<PHYSFS_sint32>::max()), "\"%s\" filesize >= std::numeric_limits<PHYSFS_sint32>::max()", inputFile);
		ASSERT_OR_RETURN(INIReaderWriter(), static_cast<PHYSFS_uint64>(filesize) < static_cast<PHYSFS_uint64>(std::numeric_limits<size_t>::max()), "\"%s\" filesize >= std::numeric_limits<size_t>::max()", inputFile);

		fileContentsBuffer.resize(static_cast<size_t>(filesize + 1));

		/* Load the file data */
		PHYSFS_sint64 length_read = WZ_PHYSFS_readBytes(file, fileContentsBuffer.data(), static_cast<PHYSFS_uint32>(filesize));
		if (length_read != filesize)
		{
			fileContentsBuffer.clear();

			debug(LOG_ERROR, "Reading %s short: %s", inputFile, WZ_PHYSFS_getLastError());
			return INIReaderWriter();
		}
	}

	if (fileContentsBuffer.empty())
	{
		debug(LOG_INFO, "Nothing read from configuration file \"%s\"?", inputFile);
		return INIReaderWriter();
	}

	// append null
	fileContentsBuffer[fileContentsBuffer.size() - 1] = 0;

	// load IniReaderWriter from the buffer
	auto result = INIReaderWriter(fileContentsBuffer.data(), fileContentsBuffer.size() - 1);
	if (result.ParseError() != 0)
	{
		debug(LOG_ERROR, "Could not read existing configuration file \"%s\"; error parsing line: %d", inputFile, result.ParseError());
		return INIReaderWriter();
	}
	return result;
}


// ////////////////////////////////////////////////////////////////////////////
bool loadConfig()
{
	auto ini = loadConfigIniFile(fileName);
	bool createdConfigFile = !ini.LoadedFromData();

	auto& iniGeneral = ini.GetSection("General");

	auto iniGetInteger = [&iniGeneral](const std::string& key, optional<int> defaultValue) -> optional<int> {
		return iniSectionGetInteger(iniGeneral, key, defaultValue);
	};

	auto iniGetFloat = [&iniGeneral](const std::string& key, optional<float> defaultValue) -> optional<float> {
		return iniSectionGetFloat(iniGeneral, key, defaultValue);
	};

	auto iniGetIntegerOpt = [&iniGeneral](const std::string& key) -> optional<int> {
		return iniSectionGetInteger(iniGeneral, key);
	};

	auto iniGetBool = [&iniGeneral](const std::string& key, optional<bool> defaultValue) -> optional<bool> {
		return iniSectionGetBool(iniGeneral, key, defaultValue);
	};

	auto iniGetBoolOpt = [&iniGeneral](const std::string& key) -> optional<bool> {
		return iniSectionGetBool(iniGeneral, key);
	};

	auto iniGetString = [&iniGeneral](const std::string& key, optional<std::string> defaultValue) -> optional<std::string> {
		return iniSectionGetString(iniGeneral, key, defaultValue);
	};

	auto iniGetMouseKeyCode = [&iniGeneral](const std::string& key, optional<MOUSE_KEY_CODE> defaultValue) -> optional<MOUSE_KEY_CODE> {
		auto intVal = iniSectionGetInteger(iniGeneral, key);
		if (!intVal.has_value())
		{
			return defaultValue;
		}
		if (intVal.value() == 0)
		{
			return nullopt; // 0 represents "disabled"
		}
		if (intVal.value() >= MOUSE_LMB && intVal.value() <= MOUSE_X2) // deliberately exclude mouse MOUSE_WUP + MOUSE_WDN
		{
			return static_cast<MOUSE_KEY_CODE>(intVal.value());
		}
		else
		{
			debug(LOG_WARNING, "Unsupported / invalid MOUSE_KEY_CODE value: %d", intVal.value());
			return defaultValue;
		}
	};

	auto iniGetPlayerLeaveMode = [&iniGeneral](const std::string& key, PLAYER_LEAVE_MODE defaultValue) -> optional<PLAYER_LEAVE_MODE> {
		auto intVal = iniSectionGetInteger(iniGeneral, key);
		if (!intVal.has_value())
		{
			return defaultValue;
		}
		if (intVal.value() >= 0 && intVal.value() <= static_cast<int>(PLAYER_LEAVE_MODE_MAX))
		{
			return static_cast<PLAYER_LEAVE_MODE>(intVal.value());
		}
		else
		{
			debug(LOG_WARNING, "Unsupported / invalid PLAYER_LEAVE_MODE value: %d; defaulting to: %d", intVal.value(), static_cast<int>(defaultValue));
			return defaultValue;
		}
	};

	ActivityManager::instance().beginLoadingSettings();

	auto configVersion = iniGetInteger("configVersion", BASECONFVERSION).value();

	if (auto value = iniGetIntegerOpt("voicevol"))
	{
		sound_SetUIVolume(static_cast<float>(value.value()) / 100.0f);
	}
	if (auto value = iniGetIntegerOpt("fxvol"))
	{
		sound_SetEffectsVolume(static_cast<float>(value.value()) / 100.0f);
	}
	if (auto value = iniGetIntegerOpt("cdvol"))
	{
		sound_SetMusicVolume(static_cast<float>(value.value()) / 100.0f);
	}
	if (auto value = iniGetBoolOpt("music_enabled"))
	{
		war_SetMusicEnabled(value.value());
	}
	if (auto value = iniGetIntegerOpt("hrtf"))
	{
		int hrtfmode_int = value.value();
		if (hrtfmode_int >= static_cast<int>(MIN_VALID_HRTFMode) && hrtfmode_int <= static_cast<int>(MAX_VALID_HRTFMode))
		{
			war_SetHRTFMode(static_cast<HRTFMode>(hrtfmode_int));
		}
	}
	if (auto value = iniGetIntegerOpt("mapZoom"))
	{
		int v = value.value();
		war_SetMapZoom((v % MAP_ZOOM_CONFIG_STEP != 0) ? STARTDISTANCE : v);
	}
	if (auto value = iniGetIntegerOpt("mapZoomRate"))
	{
		int v = value.value();
		war_SetMapZoomRate((v % MAP_ZOOM_RATE_STEP != 0) ? MAP_ZOOM_RATE_DEFAULT : v);
	}
	if (auto value = iniGetIntegerOpt("radarZoom"))
	{
		int v = value.value();
		war_SetRadarZoom((v % RADARZOOM_STEP != 0) ? DEFAULT_RADARZOOM : v);
	}
	if (iniGeneral.has("language"))
	{
		setLanguage(iniGetString("language", "").value().c_str());
	}
	if (auto value = iniGetBoolOpt("nomousewarp"))
	{
		setMouseWarp(value.value());
	}
	wz_texture_compression = iniGetBool("textureCompression", true).value();
	showFPS = iniGetBool("showFPS", false).value();
	showUNITCOUNT = iniGetBool("showUNITCOUNT", false).value();
	rangeOnScreen = iniGetBool("showUnitRangeRings", false).value();
	if (auto value = iniGetIntegerOpt("cameraSpeed"))
	{
		int v = value.value();
		war_SetCameraSpeed((v % CAMERASPEED_STEP != 0) ? CAMERASPEED_DEFAULT : v);
	}
	setShakeStatus(iniGetBool("shake", false).value());
	atmosSetWeatherEnabled(iniGetBool("weather", true).value());
	war_setGroupsMenuEnabled(iniGetBool("groupmenu", true).value());
	setGroupButtonEnabled(war_getGroupsMenuEnabled());
	hudLoadSettings([&iniGetIntegerOpt](const std::string &key) { return iniGetIntegerOpt(key); });
	menuLoadSkinSettings([&iniGetIntegerOpt](const std::string &key) { return iniGetIntegerOpt(key); });
	mainMenuLoadSettings([&iniGetIntegerOpt](const std::string &key) { return iniGetIntegerOpt(key); });
	barMode = static_cast<UWORD>(std::max<int>(BAR_SELECTED, std::min<int>(iniGetInteger("healthBarMode", BAR_SELECTED).value(), BAR_LAST - 1)));
	war_setOptionsButtonVisibility(iniGetInteger("optionsButtonVisibility", war_getOptionsButtonVisibility()).value());
	setCameraAccel(iniGetBool("cameraAccel", true).value());
	setDrawShadows(iniGetBool("shadows", true).value());
	war_setSoundEnabled(iniGetBool("sound", true).value());
	setInvertMouseStatus(iniGetBool("mouseflip", true).value());
	setRightClickOrders(iniGetBool("RightClickOrders", false).value());
	setPanMouseKey(iniGetMouseKeyCode("mouseKeyPan", getPanMouseKey()));
	if (!createdConfigFile && configVersion < 3)
	{
		// Upgrade old MiddleClickRotate value
		auto oldMiddleClickRotateValue = iniGetBool("MiddleClickRotate", false).value();
		if (!setRotateMouseKey((oldMiddleClickRotateValue) ? MOUSE_MMB : MOUSE_RMB) && !oldMiddleClickRotateValue)
		{
			// if unable to set (because of conflict, presumably with RightClickOrders), default to MMB
			setRotateMouseKey(MOUSE_MMB);
		}
	}
	else
	{
		setRotateMouseKey(iniGetMouseKeyCode("mouseKeyRotate", getRotateMouseKey()));
	}
	setPinchToZoomTouchGesture(iniGetBool("pinchToZoom", getPinchToZoomTouchGesture()).value());
	setPanTouchGesture(iniGetBool("touchPan", getPanTouchGesture()).value());
	setTwistToRotateTouchGesture(iniGetBool("touchTwistToRotate", getTwistToRotateTouchGesture()).value());
	setEdgeScrollOutsideWindowBounds(iniGetBool("edgeScrollOutsideWindow", getEdgeScrollOutsideWindowBounds()).value());
	if (auto value = iniGetIntegerOpt("cursorScale"))
	{
		war_setCursorScale(value.value());
	}
	if (auto value = iniGetBoolOpt("radarJump"))
	{
		war_SetRadarJump(value.value());
	}
	if (auto value = iniGetIntegerOpt("lodDistanceBias"))
	{
		war_setLODDistanceBiasPercentage(value.value());
	}
	rotateRadar = iniGetBool("rotateRadar", true).value();
	radarRotationArrow = iniGetBool("radarRotationArrow", true).value();
	hostQuitConfirmation = iniGetBool("hostQuitConfirmation", true).value();
	war_SetPauseOnFocusLoss(iniGetBool("PauseOnFocusLoss", false).value());
	NETsetLobbyserverAddress(iniGetString("lobbyserver", std::string(netlobby::GetDefaultLobbyAddress())).value());
	war_setLastIpServerConnect(iniGetString("server_name", "").value());
//	iV_font(ini.value("fontname", "DejaVu Sans").toString().toUtf8().constData(),
//	        ini.value("fontface", "Book").toString().toUtf8().constData(),
//	        ini.value("fontfacebold", "Bold").toString().toUtf8().constData());
	if(!netGameserverPortOverride)  // do not load the config port setting if there's a command-line override
	{
		int gameserverPort = iniGetInteger("gameserver_port", GAMESERVERPORT).value();
		if (gameserverPort <= 0 || gameserverPort > 65535)
		{
			debug(LOG_WARNING, "Ignoring invalid gameserver_port: %d", gameserverPort);
			gameserverPort = GAMESERVERPORT;
		}
		NETsetGameserverPort(gameserverPort);
	}
	NETsetJoinPreferenceIPv6(iniGetBool("prefer_ipv6", true).value());
	NETsetDefaultMPHostFreeChatPreference(iniGetBool("hostingChatDefault", NETgetDefaultMPHostFreeChatPreference()).value());
	NETsetEnableTCPNoDelay(iniGetBool("tcp_nodelay", NETgetEnableTCPNoDelay()).value());
	{
		auto lobbyHostJoinOpts = NETgetLobbyHostJoinOptions();
		if (auto value = iniGetIntegerOpt("lobbyHostJoinOpts_botProt"))
		{
			lobbyHostJoinOpts.botProt = static_cast<netlobby::HostJoinOptionValue>(std::clamp<int>(value.value(), static_cast<int>(netlobby::HostJoinOptionValue::BlockAll), static_cast<int>(netlobby::HostJoinOptionValue::Allow)));
		}
		if (auto value = iniGetIntegerOpt("lobbyHostJoinOpts_proxyIPs"))
		{
			lobbyHostJoinOpts.proxyIPs = static_cast<netlobby::HostJoinOptionValue>(std::clamp<int>(value.value(), static_cast<int>(netlobby::HostJoinOptionValue::BlockAll), static_cast<int>(netlobby::HostJoinOptionValue::Allow)));
		}
		if (auto value = iniGetIntegerOpt("lobbyHostJoinOpts_hostingIPs"))
		{
			lobbyHostJoinOpts.hostingIPs = static_cast<netlobby::HostJoinOptionValue>(std::clamp<int>(value.value(), static_cast<int>(netlobby::HostJoinOptionValue::BlockAll), static_cast<int>(netlobby::HostJoinOptionValue::Allow)));
		}
		NETsetLobbyHostJoinOptions(lobbyHostJoinOpts);
	}
	setPublicIPv4LookupService(iniGetString("publicIPv4LookupService_Url", WZ_DEFAULT_PUBLIC_IPv4_LOOKUP_SERVICE_URL).value(), iniGetString("publicIPv4LookupService_JSONKey", WZ_DEFAULT_PUBLIC_IPv4_LOOKUP_SERVICE_JSONKEY).value());
	setPublicIPv6LookupService(iniGetString("publicIPv6LookupService_Url", WZ_DEFAULT_PUBLIC_IPv6_LOOKUP_SERVICE_URL).value(), iniGetString("publicIPv6LookupService_JSONKey", WZ_DEFAULT_PUBLIC_IPv6_LOOKUP_SERVICE_JSONKEY).value());
	war_SetFMVmode((FMV_MODE)iniGetInteger("FMVmode", war_GetFMVmode()).value());
	war_setScanlineMode((SCANLINE_MODE)iniGetInteger("scanlines", SCANLINES_OFF).value());
	war_setFMVGamma(iniSectionGetFloat(iniGeneral, "fmvGamma", war_getFMVGamma()).value());
	if (iniGeneral.has("videodecoder"))
	{
		WzString videoDecoderStr = WzString::fromUtf8(iniGetString("videodecoder", "auto").value().c_str());
		if (!war_setVideoDecoderBackend(videoDecoderStr))
		{
			debug(LOG_WARNING, "Unsupported / invalid videodecoder value: %s; defaulting to: auto", videoDecoderStr.toUtf8().c_str());
		}
	}
	seq_SetSubtitles(iniGetBool("subtitles", true).value());
	setDifficultyLevel((DIFFICULTY_LEVEL)iniGetInteger("difficulty", DL_NORMAL).value());
	if (!createdConfigFile && configVersion < 2)
	{
		int level = (int)getDifficultyLevel() + 1;
		if (level > static_cast<int>(AIDifficulty::INSANE))
		{
			level = static_cast<int>(AIDifficulty::INSANE);
		}
		else if (level < static_cast<int>(AIDifficulty::SUPEREASY))
		{
			level = static_cast<int>(AIDifficulty::SUPEREASY);
		}
		setDifficultyLevel(static_cast<DIFFICULTY_LEVEL>(level));
	}
	war_SetSPcolor(iniGetInteger("colour", 0).value());	// default is green (0)
	war_setMPcolour(iniGetInteger("colourMP", -1).value());  // default is random (-1)
	sstrcpy(game.name, iniGetString("gameName", _("My Game")).value().c_str());
	sstrcpy(sPlayer, iniGetString("playerName", _("Player")).value().c_str());
	profilesSetConfiguredId(iniGetString("profile", "").value());

	// Set a default map to prevent hosting games without a map.
	sstrcpy(game.map, DEFAULTSKIRMISHMAP);
	game.hash.setZero();
	game.maxPlayers = DEFAULTSKIRMISHMAPMAXPLAYERS;

	game.techLevel = 1;

	game.power = iniGetInteger("powerLevel", LEV_MED).value();
	game.base = iniGetInteger("base", CAMP_BASE).value();
	game.alliance = iniGetInteger("alliance", NO_ALLIANCES).value();
	game.scavengers = iniGetInteger("newScavengers", SCAVENGERS).value();
	war_setMPInactivityMinutes(iniGetInteger("inactivityMinutesMP", war_getMPInactivityMinutes()).value());
	game.inactivityMinutes = war_getMPInactivityMinutes();
	war_setMPGameTimeLimitMinutes(iniGetInteger("gameTimeLimitMinutesMP", war_getMPGameTimeLimitMinutes()).value());
	game.gameTimeLimitMinutes = war_getMPGameTimeLimitMinutes();
	war_setMPPlayerLeaveMode(iniGetPlayerLeaveMode("playerLeaveModeMP", war_getMPPlayerLeaveMode()).value());
	game.playerLeaveMode = war_getMPPlayerLeaveMode();
	war_setMPPlayerReconnectWaitSeconds(iniGetInteger("playerReconnectWaitSecondsMP", war_getMPPlayerReconnectWaitSeconds()).value());
	game.playerReconnectWaitSeconds = war_getMPPlayerReconnectWaitSeconds();
	{
		int unitLimitSettingMP = iniGetInteger("unitLimitSettingMP", war_getMPUnitLimitSetting()).value();
		if (unitLimitSettingMP < UNIT_LIMIT_MIN || unitLimitSettingMP > UNIT_LIMIT_MAX)
		{
			debug(LOG_WARNING, "Unsupported / invalid unitLimitSettingMP value: %d; clamping to [%u, %u]", unitLimitSettingMP, (unsigned)UNIT_LIMIT_MIN, (unsigned)UNIT_LIMIT_MAX);
		}
		war_setMPUnitLimitSetting(static_cast<uint32_t>(std::max(unitLimitSettingMP, 0)));
		setDesiredUnitLimitSetting(war_getMPUnitLimitSetting());
	}
	{
		int chatModeMP = iniGetInteger("chatModeMP", static_cast<int>(war_getMPChatMode())).value();
		if (chatModeMP < static_cast<int>(MP_CHAT_MODE::ON) || chatModeMP > static_cast<int>(MP_CHAT_MODE::QUICK_CHAT_ONLY))
		{
			debug(LOG_WARNING, "Unsupported / invalid chatModeMP value: %d; defaulting to: %d", chatModeMP, static_cast<int>(MP_CHAT_MODE::ON));
			chatModeMP = static_cast<int>(MP_CHAT_MODE::ON);
		}
		war_setMPChatMode(static_cast<MP_CHAT_MODE>(chatModeMP));
	}
	war_setLobbyChatLayout(static_cast<LOBBY_CHAT_LAYOUT>(iniGetInteger("lobbyChatLayout", static_cast<int>(war_getLobbyChatLayout())).value()));
	bEnemyAllyRadarColor = iniGetBool("radarObjectMode", false).value();
	radarDrawMode = (RADAR_DRAW_MODE)iniGetInteger("radarTerrainMode", RADAR_MODE_DEFAULT).value();
	radarDrawMode = (RADAR_DRAW_MODE)MIN(NUM_RADAR_MODES - 1, radarDrawMode); // restrict to allowed values
	if (auto value = iniGetIntegerOpt("textureSize"))
	{
		setTextureSize(value.value());
	}
	// First try the new setting called "portMapping", otherwise try the legacy "UPnP" option.
	NetPlay.isPortMappingEnabled = iniGetBool("portMapping", iniGetBool("UPnP", true).value()).value();
	if (auto value = iniGetIntegerOpt("antialiasing"))
	{
		war_setAntialiasing(value.value());
	}
	if (auto value = iniGetIntegerOpt("fullscreen"))
	{
		int fullscreenmode_int = value.value();
		// Handle porting from old fullscreen values
		if (fullscreenmode_int != static_cast<int>(WINDOW_MODE::windowed))
		{
			fullscreenmode_int = static_cast<int>(WINDOW_MODE::fullscreen);
		}
		if (fullscreenmode_int >= static_cast<int>(MIN_VALID_WINDOW_MODE) && fullscreenmode_int <= static_cast<int>(MAX_VALID_WINDOW_MODE))
		{
			war_setWindowMode(static_cast<WINDOW_MODE>(fullscreenmode_int));
		}
	}
	if (!createdConfigFile && configVersion < 3)
	{
		// Upgrade old bool value to TrapCursorMode
		// - map true -> Enabled and upgrade false -> Automatic
		auto oldBoolValue = iniGetBool("trapCursor", false).value();
		war_SetTrapCursor((oldBoolValue) ? TrapCursorMode::Enabled : TrapCursorMode::Automatic);
	}
	else
	{
		auto intTrapCursorValue = iniGetInteger("trapCursor", static_cast<int>(TrapCursorMode::Automatic)).value();
		if (intTrapCursorValue < static_cast<int>(TrapCursorMode::Disabled) || intTrapCursorValue > static_cast<int>(TrapCursorMode::Automatic))
		{
			intTrapCursorValue = static_cast<int>(TrapCursorMode::Automatic);
		}
		war_SetTrapCursor(static_cast<TrapCursorMode>(intTrapCursorValue));
	}
	auto intGamepadModeValue = iniGetInteger("gamepadMode", static_cast<int>(GamepadMode::Automatic)).value();
	if (intGamepadModeValue < static_cast<int>(GamepadMode::Disabled) || intGamepadModeValue > static_cast<int>(GamepadMode::Automatic))
	{
		intGamepadModeValue = static_cast<int>(GamepadMode::Automatic);
	}
	war_SetGamepadMode(static_cast<GamepadMode>(intGamepadModeValue));
	war_SetGamepadCursorSpeed(iniGetInteger("gamepadCursorSpeed", GAMEPAD_CURSOR_SPEED_DEFAULT).value());
	war_SetGamepadStickDeadzone(iniGetInteger("gamepadStickDeadzone", GAMEPAD_DEADZONE_DEFAULT).value());
	war_SetGamepadTriggerThreshold(iniGetInteger("gamepadTriggerThreshold", GAMEPAD_TRIGGER_THRESHOLD_DEFAULT).value());
	war_SetGamepadCursorMagnetism(iniGetInteger("gamepadCursorMagnetism", GAMEPAD_MAGNETISM_DEFAULT).value());
	war_SetGamepadInvertRightStick(iniGetBool("gamepadInvertRightStick", false).value());
	war_SetGamepadSwapSticks(iniGetBool("gamepadSwapSticks", false).value());
	war_SetGamepadRumble(iniGetBool("gamepadRumble", true).value());
	war_SetGamepadShowLayoutOnConnect(iniGetBool("gamepadShowLayoutOnConnect", true).value());
	war_SetGamepadLayoutSeenDevices(iniGetString("gamepadLayoutSeenDevices", "").value());
	auto intOnScreenKeyboardModeValue = iniGetInteger("onScreenKeyboardMode", static_cast<int>(VirtualKeyboardMode::Automatic)).value();
	if (intOnScreenKeyboardModeValue < static_cast<int>(VirtualKeyboardMode::Automatic) || intOnScreenKeyboardModeValue > static_cast<int>(VirtualKeyboardMode::Disabled))
	{
		intOnScreenKeyboardModeValue = static_cast<int>(VirtualKeyboardMode::Automatic);
	}
	virtualKeyboardSetMode(static_cast<VirtualKeyboardMode>(intOnScreenKeyboardModeValue));
	virtualKeyboardSetLayoutPreference(iniGetString("onScreenKeyboardLayout", VIRTUAL_KEYBOARD_LAYOUT_AUTO).value());
	war_SetColouredCursor(iniGetBool("coloredCursor", true).value());
	// this should be enabled on all systems by default
	war_SetVsync(iniGetInteger("vsync", 1).value());
	// the default (and minimum) display scale is 100 (%)
	int displayScale = iniGetInteger("displayScale", war_GetDisplayScale()).value();
	if (displayScale < 100)
	{
		displayScale = 100;
	}
	if (displayScale > 500) // Maximum supported display scale of 500%. (Further testing needed for anything greater.)
	{
		displayScale = 500;
	}
	war_SetDisplayScale(static_cast<unsigned int>(displayScale));
	war_setAutoAdjustDisplayScale(iniGetBool("autoAdjustDisplayScale", true).value());
	// 640x480 is minimum that we will support, but default to something more sensible
	int width = iniGetInteger("width", war_GetWidth()).value();
	int height = iniGetInteger("height", war_GetHeight()).value();
	int screen = iniGetInteger("screen", 0).value();
	if (width < 640 || height < 480)	// sanity check
	{
		width = 640;
		height = 480;
	}
	pie_SetVideoBufferWidth(width);
	pie_SetVideoBufferHeight(height);
	war_SetWidth(width);
	war_SetHeight(height);
	war_SetScreen(screen);

	int fullscreenWidth = iniGetInteger("fullscreenWidth", war_GetFullscreenModeWidth()).value();
	int fullscreenHeight = iniGetInteger("fullscreenHeight", war_GetFullscreenModeHeight()).value();
	float fullscreenPixelDensity = iniGetFloat("fullscreenPixelDensity", war_GetFullscreenModePixelDensity()).value();
	float fullscreenRefreshRate = iniGetFloat("fullscreenRefreshRate", war_GetFullscreenModeRefreshRate()).value();
	int fullscreenScreen = iniGetInteger("fullscreenScreen", 0).value();
	bool ignoreOldFullscreenValues = (!createdConfigFile && configVersion <= 3);
	if (ignoreOldFullscreenValues || (fullscreenWidth != 0 && fullscreenWidth < 640) || (fullscreenHeight != 0 && fullscreenHeight < 480))	// sanity check
	{
		// set to special value (0x0) that reverts to the default for this display
		fullscreenWidth = 0;
		fullscreenHeight = 0;
		fullscreenRefreshRate = 0.f;
	}
	war_SetFullscreenModeWidth(fullscreenWidth);
	war_SetFullscreenModeHeight(fullscreenHeight);
	war_SetFullscreenModeScreen(fullscreenScreen);
	war_SetFullscreenModePixelDensity(fullscreenPixelDensity);
	war_SetFullscreenModeRefreshRate(fullscreenRefreshRate);

	if (auto value = iniGetIntegerOpt("bpp"))
	{
		war_SetVideoBufferDepth(value.value());
	}

	video_backend gfxBackend;
	if (iniGeneral.has("gfxbackend"))
	{
		std::string gfxbackendStr = iniGetString("gfxbackend", "").value();
		if (!video_backend_from_str(gfxbackendStr.c_str(), gfxBackend))
		{
			gfxBackend = wzGetDefaultGfxBackendForCurrentSystem();
			debug(LOG_WARNING, "Unsupported / invalid gfxbackend value: %s; defaulting to: %s", gfxbackendStr.c_str(), to_string(gfxBackend).c_str());
		}
	}
	else
	{
		gfxBackend = wzGetDefaultGfxBackendForCurrentSystem();
	}
	war_setGfxBackend(gfxBackend);
	if (auto value = iniGetIntegerOpt("minimizeOnFocusLoss"))
	{
		war_setMinimizeOnFocusLoss(value.value());
	}
	if (auto value = iniGetIntegerOpt("altEnterToggleMode"))
	{
		war_setToggleFullscreenMode(value.value());
	}
	auto js_backend = war_getJSBackend();
	if (iniGeneral.has("jsbackend"))
	{
		std::string jsbackendStr = iniGetString("jsbackend", "").value();
		if (!js_backend_from_str(jsbackendStr.c_str(), js_backend))
		{
			js_backend = (JS_BACKEND)0; // use the first available option, whatever it is
			debug(LOG_WARNING, "Unsupported / invalid jsbackend value: %s; defaulting to: %s", jsbackendStr.c_str(), to_string(js_backend).c_str());
		}
	}
	BlueprintTrackAnimationSpeed = iniGetInteger("BlueprintTrackAnimationSpeed", 20).value();
	lockCameraScrollWhileRotating = iniGetBool("lockCameraScrollWhileRotating", false).value();
	autosaveEnabled = iniGetBool("autosaveEnabled", true).value();
	bool fogEnabled = iniGetBool("fog", false).value();
	if (fogEnabled)
	{
		pie_EnableFog(true);
	}
	else
	{
		pie_SetFogStatus(false);
		pie_EnableFog(false);
	}
	war_setAutoLagKickSeconds(iniGetInteger("hostAutoLagKickSeconds", war_getAutoLagKickSeconds()).value());
	war_setAutoLagKickAggressiveness(iniGetInteger("hostAutoLagKickAggressiveness", war_getAutoLagKickAggressiveness()).value());
	war_setAutoDesyncKickSeconds(iniGetInteger("hostAutoDesyncKickSeconds", war_getAutoDesyncKickSeconds()).value());
	war_setAutoNotReadyKickSeconds(iniGetInteger("hostAutoNotReadyKickSeconds", war_getAutoNotReadyKickSeconds()).value());
	war_setDisableReplayRecording(iniGetBool("disableReplayRecord", war_getDisableReplayRecording()).value());
	war_setDevForceOldSavegameLoad(iniGetBool("devForceOldSavegameLoad", war_getDevForceOldSavegameLoad()).value());
	war_setMaxReplaysSaved(iniGetInteger("maxReplaysSaved", war_getMaxReplaysSaved()).value());
	war_setOldLogsLimit(iniGetInteger("oldLogsLimit", war_getOldLogsLimit()).value());
	int openSpecSlotsIntValue = iniGetInteger("openSpectatorSlotsMP", war_getMPopenSpectatorSlots()).value();
	war_setMPopenSpectatorSlots(static_cast<uint16_t>(std::max<int>(0, std::min<int>(openSpecSlotsIntValue, MAX_SPECTATOR_SLOTS))));
	war_setFogEnd(iniGetInteger("fogEnd", 8000).value());
	war_setFogStart(iniGetInteger("fogStart", 4000).value());
	if (auto value = iniGetIntegerOpt("terrainMode"))
	{
		auto intValue = value.value();
		if (intValue >= 0 && intValue <= TerrainShaderQuality_MAX)
		{
			setTerrainShaderQuality(static_cast<TerrainShaderQuality>(intValue));
		}
		else
		{
			debug(LOG_WARNING, "Unsupported / invalid terrainMode value: %d; using default", intValue);
		}
	}
	if (auto value = iniGetIntegerOpt("terrainShadingQuality"))
	{
		auto intValue = value.value();
		if (!setTerrainMappingTexturesMaxSize(intValue))
		{
			debug(LOG_WARNING, "Unsupported / invalid terrainShadingQuality value: %d; using default", intValue);
		}
	}
	if (auto value = iniGetIntegerOpt("terrainMeshDetail"))
	{
		auto intValue = value.value();
		if (intValue < 1 || intValue > MAX_TERRAIN_MESH_SUBDIVISION || !setTerrainMeshSubdivision(intValue))
		{
			debug(LOG_WARNING, "Unsupported / invalid terrainMeshDetail value: %d; using default", intValue);
		}
	}
	{
		// mesh-strategy override (not in the options UI)
		auto strValue = iniGetString("terrainTessellation", "auto").value();
		if (strValue == "auto")
		{
			setTerrainTessellationPreference(TerrainTessellationPreference::Auto);
		}
		else if (strValue == "cpu")
		{
			setTerrainTessellationPreference(TerrainTessellationPreference::ForceCPU);
		}
		else if (strValue == "hw")
		{
			setTerrainTessellationPreference(TerrainTessellationPreference::ForceHardware);
		}
		else
		{
			debug(LOG_WARNING, "Unsupported / invalid terrainTessellation value: \"%s\"; using \"auto\"", strValue.c_str());
		}
	}
	setDrawTerrainShadows(iniGetBool("terrainShadows", true).value());
	war_setShadowFilterSize(iniGetInteger("shadowFilterSize", (int)war_getShadowFilterSize()).value());
	if (auto value = iniGetIntegerOpt("shadowCascades"))
	{
		war_setShadowCascades(value.value());
	}
	if (auto value = iniGetIntegerOpt("shadowMapResolution"))
	{
		war_setShadowMapResolution(value.value());
	}
	if (auto value = iniGetIntegerOpt("renderResolution"))
	{
		war_setRenderResolutionPercent(value.value());
	}
	{
		std::string upscalingValue = iniGetString("upscaling", "bilinear").value();
		if (upscalingValue == "fsr1")
		{
			war_setSceneUpscalingMode(SCENE_UPSCALING_MODE::FSR1);
		}
		else
		{
			if (upscalingValue != "bilinear")
			{
				debug(LOG_WARNING, "Unsupported / invalid upscaling value: \"%s\"; using \"bilinear\"", upscalingValue.c_str());
			}
			war_setSceneUpscalingMode(SCENE_UPSCALING_MODE::BILINEAR);
		}
	}
	war_setUpscalingSharpness(iniGetInteger("upscalingSharpness", war_getUpscalingSharpness()).value());
	{
		std::string smaaValue = iniGetString("smaa", "off").value();
		if (smaaValue == "low")
		{
			war_setSmaaMode(SMAA_MODE::LOW);
		}
		else if (smaaValue == "medium")
		{
			war_setSmaaMode(SMAA_MODE::MEDIUM);
		}
		else if (smaaValue == "high")
		{
			war_setSmaaMode(SMAA_MODE::HIGH);
		}
		else if (smaaValue == "ultra")
		{
			war_setSmaaMode(SMAA_MODE::ULTRA);
		}
		else
		{
			if (smaaValue != "off")
			{
				debug(LOG_WARNING, "Unsupported / invalid smaa value: \"%s\"; using \"off\"", smaaValue.c_str());
			}
			war_setSmaaMode(SMAA_MODE::OFF);
		}
	}

	{
		auto value = iniGetBoolOpt("pointLightsPerpixel");
		war_setPointLightPerPixelLighting(value.value_or(false));
	}
	{
		auto value = iniGetBoolOpt("muzzleFlashLights");
		war_setMuzzleFlashLighting(value.value_or(true));
	}
	{
		std::string menuBackgroundValue = iniGetString("menuBackground", "designbay").value();
		if (menuBackgroundValue == "classic")
		{
			war_setMenuBackgroundMode(MENU_BACKGROUND_MODE::CLASSIC);
		}
		else if (menuBackgroundValue == "minimal")
		{
			war_setMenuBackgroundMode(MENU_BACKGROUND_MODE::DESIGN_BAY_MINIMAL_MOTION);
		}
		else
		{
			war_setMenuBackgroundMode(MENU_BACKGROUND_MODE::DESIGN_BAY);
		}
	}
	{
		std::string menuSceneQualityValue = iniGetString("menuSceneQuality", "auto").value();
		if (menuSceneQualityValue == "low")
		{
			war_setMenuSceneQuality(MENU_SCENE_QUALITY::LOW);
		}
		else if (menuSceneQualityValue == "medium")
		{
			war_setMenuSceneQuality(MENU_SCENE_QUALITY::MEDIUM);
		}
		else if (menuSceneQualityValue == "high")
		{
			war_setMenuSceneQuality(MENU_SCENE_QUALITY::HIGH);
		}
		else
		{
			war_setMenuSceneQuality(MENU_SCENE_QUALITY::AUTO);
		}
	}
	war_setMenuSceneSurprises(iniGetBool("menuSceneSurprises", true).value());
	war_setMenuSceneOccasion(iniGetString("menuSceneOccasion", "").value());
	war_setMenuSceneTimings(iniGetBool("menuSceneTimings", false).value());
	{
		std::string bloomValue = iniGetString("bloom", "low").value();
		if (bloomValue == "off")
		{
			war_setBloomMode(BLOOM_MODE::OFF);
		}
		else if (bloomValue == "medium")
		{
			war_setBloomMode(BLOOM_MODE::MEDIUM);
		}
		else if (bloomValue == "high")
		{
			war_setBloomMode(BLOOM_MODE::HIGH);
		}
		else
		{
			war_setBloomMode(BLOOM_MODE::LOW);
		}
	}
	{
		std::string hdrLightingValue = iniGetString("hdrLighting", "auto").value();
		if (hdrLightingValue == "on")
		{
			war_setHdrLightingMode(HDR_LIGHTING_MODE::ON);
		}
		else if (hdrLightingValue == "off")
		{
			war_setHdrLightingMode(HDR_LIGHTING_MODE::OFF);
		}
		else
		{
			war_setHdrLightingMode(HDR_LIGHTING_MODE::AUTO);
		}
	}
	{
		auto value = iniGetBoolOpt("projectileLights");
		war_setProjectileLighting(value.value_or(true));
	}
	{
		std::string ssaoValue = iniGetString("ssao", "off").value();
		if (ssaoValue == "low")
		{
			war_setSsaoMode(SSAO_MODE::LOW);
		}
		else if (ssaoValue == "normal")
		{
			war_setSsaoMode(SSAO_MODE::NORMAL);
		}
		else if (ssaoValue == "high")
		{
			war_setSsaoMode(SSAO_MODE::HIGH);
		}
		else if (ssaoValue == "ultra")
		{
			war_setSsaoMode(SSAO_MODE::ULTRA);
		}
		else
		{
			if (ssaoValue != "off")
			{
				debug(LOG_WARNING, "Unsupported / invalid ssao value: \"%s\"; using \"off\"", ssaoValue.c_str());
			}
			war_setSsaoMode(SSAO_MODE::OFF);
		}
	}
	{
		std::string ssrValue = iniGetString("ssr", "off").value();
		if (ssrValue == "low")
		{
			war_setSsrMode(SSR_MODE::LOW);
		}
		else if (ssrValue == "normal")
		{
			war_setSsrMode(SSR_MODE::NORMAL);
		}
		else if (ssrValue == "high")
		{
			war_setSsrMode(SSR_MODE::HIGH);
		}
		else if (ssrValue == "ultra")
		{
			war_setSsrMode(SSR_MODE::ULTRA);
		}
		else
		{
			if (ssrValue != "off")
			{
				debug(LOG_WARNING, "Unsupported / invalid ssr value: \"%s\"; using \"off\"", ssrValue.c_str());
			}
			war_setSsrMode(SSR_MODE::OFF);
		}
	}
	{
		std::string contactShadowsValue = iniGetString("contactShadows", "off").value();
		if (contactShadowsValue == "low")
		{
			war_setContactShadowsMode(CONTACT_SHADOWS_MODE::LOW);
		}
		else if (contactShadowsValue == "normal")
		{
			war_setContactShadowsMode(CONTACT_SHADOWS_MODE::NORMAL);
		}
		else if (contactShadowsValue == "high")
		{
			war_setContactShadowsMode(CONTACT_SHADOWS_MODE::HIGH);
		}
		else
		{
			if (contactShadowsValue != "off")
			{
				debug(LOG_WARNING, "Unsupported / invalid contactShadows value: \"%s\"; using \"off\"", contactShadowsValue.c_str());
			}
			war_setContactShadowsMode(CONTACT_SHADOWS_MODE::OFF);
		}
	}
	war_setImpactDebris(iniGetBool("impactDebris", false).value());
	{
		std::string destructionStyleValue = iniGetString("destructionStyle", "classic").value();
		if (destructionStyleValue == "remastered")
		{
			war_setDestructionStyle(DESTRUCTION_STYLE::REMASTERED);
		}
		else
		{
			if (destructionStyleValue != "classic")
			{
				debug(LOG_WARNING, "Unsupported / invalid destructionStyle value: \"%s\"; using \"classic\"", destructionStyleValue.c_str());
			}
			war_setDestructionStyle(DESTRUCTION_STYLE::CLASSIC);
		}
	}
	{
		std::string weatherStyleValue = iniGetString("weatherStyle", "classic").value();
		if (weatherStyleValue == "enhanced")
		{
			war_setWeatherStyle(WEATHER_STYLE::ENHANCED);
		}
		else
		{
			if (weatherStyleValue != "classic")
			{
				debug(LOG_WARNING, "Unsupported / invalid weatherStyle value: \"%s\"; using \"classic\"", weatherStyleValue.c_str());
			}
			war_setWeatherStyle(WEATHER_STYLE::CLASSIC);
		}
	}

	{
		std::string qualityValue = iniGetString("effectsQuality", "high").value();
		if (qualityValue == "low")
		{
			war_setEffectsQuality(EFFECTS_QUALITY::LOW);
		}
		else if (qualityValue == "medium")
		{
			war_setEffectsQuality(EFFECTS_QUALITY::MEDIUM);
		}
		else
		{
			if (qualityValue != "high")
			{
				debug(LOG_WARNING, "Unsupported / invalid effectsQuality value: \"%s\"; using \"high\"", qualityValue.c_str());
			}
			war_setEffectsQuality(EFFECTS_QUALITY::HIGH);
		}
	}
	{
		std::string smokeStyleValue = iniGetString("smokeStyle", "classic").value();
		if (smokeStyleValue == "enhanced")
		{
			war_setSmokeStyle(SMOKE_STYLE::ENHANCED);
		}
		else
		{
			if (smokeStyleValue != "classic")
			{
				debug(LOG_WARNING, "Unsupported / invalid smokeStyle value: \"%s\"; using \"classic\"", smokeStyleValue.c_str());
			}
			war_setSmokeStyle(SMOKE_STYLE::CLASSIC);
		}
	}
	war_setBattleHaze(iniGetBool("battleHaze", true).value());

	std::string defAI = iniGetString("defaultSkirmishAI", DEFAULT_SKIRMISH_AI_SCRIPT_NAME).value();
	setDefaultSkirmishAI(defAI);

	war_setPlayAudioCue_GroupReporting(iniGetBool("audioCueGroupReporting", war_getPlayAudioCue_GroupReporting()).value());

	auto hostConnProvider = war_getHostConnectionProvider();
	if (iniGeneral.has("hostConnectionProvider"))
	{
		std::string netBackend = iniGetString("hostConnectionProvider", "tcp").value();
		if (!net_backend_from_str(netBackend.c_str(), hostConnProvider))
		{
			hostConnProvider = ConnectionProviderType::TCP_DIRECT; // fall back to using TCP_DIRECT
			const auto defConnProviderStr = to_string(hostConnProvider);
			debug(LOG_WARNING, "Unsupported / invalid network backend: %s; defaulting to: %s",
				netBackend.c_str(), defConnProviderStr.c_str());
		}
		war_setHostConnectionProvider(hostConnProvider);
	}

	war_setLobbyDisableIPv6(iniGetBool("lobbyDisableIPv6", war_getLobbyDisableIPv6()).value());
	war_setLobbyFilterIPv6Only(iniGetBool("lobbyFilterIPv6Only", war_getLobbyFilterIPv6Only()).value());

	ActivityManager::instance().endLoadingSettings();
	return true;
}

// ////////////////////////////////////////////////////////////////////////////
bool saveConfig()
{
	auto ini = loadConfigIniFile(fileName);

	std::string fullConfigFilePath;
	if (PHYSFS_getWriteDir())
	{
		fullConfigFilePath += PHYSFS_getWriteDir();
		fullConfigFilePath += "/";
	}
	fullConfigFilePath += fileName;
	debug(LOG_WZ, "Writing configuration to: \"%s\"", fullConfigFilePath.c_str());

	auto& iniGeneral = ini.GetSection("General");

	auto iniSetInteger = [&iniGeneral](const std::string& key, int value) {
		iniSectionSetInteger(iniGeneral, key, value);
	};
	auto iniSetFloat = [&iniGeneral](const std::string& key, float value) {
		iniSectionSetFloat(iniGeneral, key, value);
	};
	auto iniSetBool = [&iniGeneral](const std::string& key, bool value) {
		iniSectionSetBool(iniGeneral, key, value);
	};
	auto iniSetString = [&iniGeneral](const std::string& key, const std::string& value) {
		iniGeneral.SetString(key, value);
	};
	auto iniSetFromCString = [&iniGeneral](const std::string& key, const char* value, size_t maxLength) {
		std::string strVal;
		if (value)
		{
			size_t len = strnlen(value, maxLength);
			ASSERT(len < maxLength, "Input c-string value (for key: %s) appears to be missing null-terminator?", key.c_str());
			strVal.assign(value, len);
		}
		iniGeneral.SetString(key, strVal);
	};
	auto iniSetMouseKeyOpt = [&iniGeneral](const std::string& key, optional<MOUSE_KEY_CODE> code) {
		if (!code.has_value())
		{
			iniSectionSetInteger(iniGeneral, key, 0);
			return;
		}
		iniSectionSetInteger(iniGeneral, key, static_cast<int>(code.value()));
	};

	// //////////////////////////
	// voicevol, fxvol and cdvol
	iniSetInteger("voicevol", (int)(sound_GetUIVolume() * 100.0));
	iniSetInteger("fxvol", (int)(sound_GetEffectsVolume() * 100.0));
	iniSetInteger("cdvol", (int)(sound_GetMusicVolume() * 100.0));
	iniSetBool("music_enabled", war_GetMusicEnabled());
	iniSetInteger("hrtf", static_cast<typename std::underlying_type<HRTFMode>::type>(war_GetHRTFMode()));
	iniSetInteger("mapZoom", war_GetMapZoom());
	iniSetInteger("mapZoomRate", war_GetMapZoomRate());
	iniSetInteger("radarZoom", war_GetRadarZoom());
	iniSetInteger("width", war_GetWidth());
	iniSetInteger("height", war_GetHeight());
	iniSetInteger("screen", war_GetScreen());
	iniSetInteger("fullscreenWidth", war_GetFullscreenModeWidth());
	iniSetInteger("fullscreenHeight", war_GetFullscreenModeHeight());
	iniSetInteger("fullscreenScreen", war_GetFullscreenModeScreen());
	iniSetFloat("fullscreenPixelDensity", war_GetFullscreenModePixelDensity());
	iniSetFloat("fullscreenRefreshRate", war_GetFullscreenModeRefreshRate());
	iniSetInteger("bpp", war_GetVideoBufferDepth());
	iniSetInteger("fullscreen", static_cast<typename std::underlying_type<WINDOW_MODE>::type>(war_getWindowMode()));
	iniSetString("language", getLanguage());
	iniSetInteger("difficulty", getDifficultyLevel());		// level
	iniSetInteger("cameraSpeed", war_GetCameraSpeed());	// camera speed
	iniSetBool("radarJump", war_GetRadarJump());		// radar jump
	iniSetInteger("lodDistanceBias", war_getLODDistanceBiasPercentage());
	iniSetBool("cameraAccel", getCameraAccel());		// camera acceleration
	iniSetInteger("shake", (int)getShakeStatus());		// screenshake
	iniSetBool("weather", atmosGetWeatherEnabled());
	iniSetInteger("groupmenu", (int)war_getGroupsMenuEnabled());		// groups menu
	iniSetInteger("healthBarMode", static_cast<int>(barMode));
	hudSaveSettings([&iniSetInteger](const std::string &key, int value) { iniSetInteger(key, value); });
	menuSaveSkinSettings([&iniSetInteger](const std::string &key, int value) { iniSetInteger(key, value); });
	mainMenuSaveSettings([&iniSetInteger](const std::string &key, int value) { iniSetInteger(key, value); });
	iniSetInteger("optionsButtonVisibility", (int)war_getOptionsButtonVisibility());
	iniSetInteger("mouseflip", (int)(getInvertMouseStatus()));	// flipmouse
	iniSetInteger("nomousewarp", (int)getMouseWarp());		// mouse warp
	iniSetInteger("coloredCursor", (int)war_GetColouredCursor());
	iniSetInteger("RightClickOrders", (int)(getRightClickOrders()));
	iniSetMouseKeyOpt("mouseKeyPan", getPanMouseKey());
	iniSetMouseKeyOpt("mouseKeyRotate", getRotateMouseKey());
	iniSetInteger("pinchToZoom", (int)(getPinchToZoomTouchGesture()));
	iniSetInteger("touchPan", (int)(getPanTouchGesture()));
	iniSetInteger("touchTwistToRotate", (int)(getTwistToRotateTouchGesture()));
	iniSetInteger("edgeScrollOutsideWindow", (int)(getEdgeScrollOutsideWindowBounds()));
	iniSetInteger("cursorScale", (int)war_getCursorScale());
	iniSetInteger("textureCompression", (wz_texture_compression) ? 1 : 0);
	iniSetInteger("showFPS", (int)showFPS);
	iniSetInteger("showUNITCOUNT", (int)showUNITCOUNT);
	iniSetInteger("showUnitRangeRings", (int)rangeOnScreen);
	iniSetInteger("shadows", (int)(getDrawShadows()));	// shadows
	iniSetInteger("sound", (int)war_getSoundEnabled());
	iniSetInteger("FMVmode", (int)(war_GetFMVmode()));		// sequences
	iniSetInteger("scanlines", (int)war_getScanlineMode());
	iniSetFloat("fmvGamma", war_getFMVGamma());
	iniSetString("videodecoder", war_getVideoDecoderBackend().toUtf8());
	iniSetInteger("subtitles", (int)(seq_GetSubtitles()));		// subtitles
	iniSetInteger("radarObjectMode", (int)bEnemyAllyRadarColor);   // enemy/allies radar view
	iniSetInteger("radarTerrainMode", (int)radarDrawMode);
	iniSetInteger("trapCursor", (int)war_GetTrapCursor());
	iniSetInteger("gamepadMode", (int)war_GetGamepadMode());
	iniSetInteger("gamepadCursorSpeed", war_GetGamepadCursorSpeed());
	iniSetInteger("gamepadStickDeadzone", war_GetGamepadStickDeadzone());
	iniSetInteger("gamepadTriggerThreshold", war_GetGamepadTriggerThreshold());
	iniSetInteger("gamepadCursorMagnetism", war_GetGamepadCursorMagnetism());
	iniSetBool("gamepadInvertRightStick", war_GetGamepadInvertRightStick());
	iniSetBool("gamepadSwapSticks", war_GetGamepadSwapSticks());
	iniSetBool("gamepadRumble", war_GetGamepadRumble());
	iniSetBool("gamepadShowLayoutOnConnect", war_GetGamepadShowLayoutOnConnect());
	iniSetString("gamepadLayoutSeenDevices", war_GetGamepadLayoutSeenDevices());
	iniSetInteger("onScreenKeyboardMode", static_cast<int>(virtualKeyboardGetMode()));
	iniSetString("onScreenKeyboardLayout", virtualKeyboardGetLayoutPreference());
	iniSetInteger("vsync", war_GetVsync());
	iniSetInteger("displayScale", war_GetDisplayScale());
	iniSetBool("autoAdjustDisplayScale", war_getAutoAdjustDisplayScale());
	iniSetInteger("textureSize", getTextureSize());
	iniSetInteger("antialiasing", war_getAntialiasing());
	iniSetInteger("portMapping", (int)NetPlay.isPortMappingEnabled);
	iniSetBool("rotateRadar", rotateRadar);
	iniSetBool("radarRotationArrow", radarRotationArrow);
	iniSetBool("hostQuitConfirmation", hostQuitConfirmation);
	iniSetBool("PauseOnFocusLoss", war_GetPauseOnFocusLoss());
	iniSetString("lobbyserver", NETgetLobbyserverAddress());
	iniSetString("server_name", war_getLastIpServerConnect());
	if (!netGameserverPortOverride) // do not save the config port setting if there's a command-line override
	{
		iniSetInteger("gameserver_port", (int)NETgetGameserverPort());
	}
	iniSetBool("prefer_ipv6", NETgetJoinPreferenceIPv6());
	iniSetInteger("hostingChatDefault", (NETgetDefaultMPHostFreeChatPreference()) ? 1 : 0);
	iniSetInteger("tcp_nodelay", (NETgetEnableTCPNoDelay()) ? 1 : 0);

	iniSetString("publicIPv4LookupService_Url", getPublicIPv4LookupServiceUrl());
	iniSetString("publicIPv4LookupService_JSONKey", getPublicIPv4LookupServiceJSONKey());
	iniSetString("publicIPv6LookupService_Url", getPublicIPv6LookupServiceUrl());
	iniSetString("publicIPv6LookupService_JSONKey", getPublicIPv6LookupServiceJSONKey());
	if (!bMultiPlayer)
	{
		iniSetInteger("colour", (int)war_GetSPcolor());			// favourite colour.
	}
	else
	{
		if (NetPlay.isHost && ingame.localJoiningInProgress)
		{
			if (bMultiPlayer && NetPlay.bComms)
			{
				iniSetFromCString("gameName", game.name, 128);			//  last hosted game
				war_setMPInactivityMinutes(game.inactivityMinutes);
				war_setMPGameTimeLimitMinutes(game.gameTimeLimitMinutes);
				war_setMPPlayerLeaveMode(game.playerLeaveMode);
				war_setMPPlayerReconnectWaitSeconds(game.playerReconnectWaitSeconds);

				// remember number of spectator slots in MP games
				auto currentSpectatorSlotInfo = SpectatorInfo::currentNetPlayState();
				war_setMPopenSpectatorSlots(currentSpectatorSlotInfo.totalSpectatorSlots);
			}
			iniSetFromCString("mapName", game.map, 128);				//  map name
			iniSetString("mapHash", game.hash.toString());          //  map hash
			iniSetInteger("maxPlayers", (int)game.maxPlayers);		// maxPlayers
			iniSetInteger("powerLevel", game.power);				// power
			iniSetInteger("base", game.base);				// size of base
			iniSetInteger("alliance", (int)game.alliance);		// allow alliances
			iniSetInteger("newScavengers", game.scavengers);
			ownTechLevel = game.techLevel;
		}
		iniSetFromCString("playerName", (char *)sPlayer, 128);		// player name
	}
	iniSetString("profile", profilesConfiguredId());
	iniSetInteger("colourMP", war_getMPcolour());
	iniSetInteger("inactivityMinutesMP", war_getMPInactivityMinutes());
	iniSetInteger("gameTimeLimitMinutesMP", war_getMPGameTimeLimitMinutes());
	iniSetInteger("playerLeaveModeMP", (int)war_getMPPlayerLeaveMode());
	iniSetInteger("playerReconnectWaitSecondsMP", (int)war_getMPPlayerReconnectWaitSeconds());
	iniSetInteger("unitLimitSettingMP", (int)war_getMPUnitLimitSetting());
	iniSetInteger("openSpectatorSlotsMP", war_getMPopenSpectatorSlots());
	iniSetInteger("chatModeMP", static_cast<int>(war_getMPChatMode()));
	iniSetInteger("lobbyChatLayout", static_cast<int>(war_getLobbyChatLayout()));
	iniSetString("gfxbackend", to_string(war_getGfxBackend()));
	iniSetInteger("minimizeOnFocusLoss", war_getMinimizeOnFocusLoss());
	iniSetInteger("altEnterToggleMode", war_getToggleFullscreenMode());
	iniSetString("jsbackend", to_string(war_getJSBackend()));
	iniSetInteger("BlueprintTrackAnimationSpeed", BlueprintTrackAnimationSpeed);
	iniSetBool("lockCameraScrollWhileRotating", lockCameraScrollWhileRotating);
	iniSetBool("autosaveEnabled", autosaveEnabled);
	iniSetBool("fog", pie_GetFogEnabled());
	iniSetInteger("hostAutoLagKickSeconds", war_getAutoLagKickSeconds());
	iniSetInteger("hostAutoDesyncKickSeconds", war_getAutoDesyncKickSeconds());
	iniSetInteger("hostAutoNotReadyKickSeconds", war_getAutoNotReadyKickSeconds());
	iniSetBool("disableReplayRecord", war_getDisableReplayRecording());
	iniSetBool("devForceOldSavegameLoad", war_getDevForceOldSavegameLoad());
	iniSetInteger("maxReplaysSaved", war_getMaxReplaysSaved());
	iniSetInteger("oldLogsLimit", war_getOldLogsLimit());
	iniSetInteger("fogEnd", war_getFogEnd());
	iniSetInteger("fogStart", war_getFogStart());
	iniSetInteger("terrainMode", getTerrainShaderQuality());
	iniSetInteger("terrainShadingQuality", getTerrainMappingTexturesMaxSize());
	if (getTerrainMeshSubdivision() > 0) // 0 = default not yet picked, so don't persist it
	{
		iniSetInteger("terrainMeshDetail", getTerrainMeshSubdivision());
	}
	switch (getTerrainTessellationPreference())
	{
		case TerrainTessellationPreference::Auto: iniSetString("terrainTessellation", "auto"); break;
		case TerrainTessellationPreference::ForceCPU: iniSetString("terrainTessellation", "cpu"); break;
		case TerrainTessellationPreference::ForceHardware: iniSetString("terrainTessellation", "hw"); break;
	}
	iniSetInteger("terrainShadows", (int)(getDrawTerrainShadows()));
	iniSetInteger("shadowFilterSize", (int)war_getShadowFilterSize());
	iniSetInteger("shadowCascades", (int)war_getShadowCascades());
	iniSetInteger("shadowMapResolution", (int)war_getShadowMapResolution());
	iniSetInteger("renderResolution", (int)war_getRenderResolutionPercent());
	iniSetString("upscaling", (war_getSceneUpscalingMode() == SCENE_UPSCALING_MODE::FSR1) ? "fsr1" : "bilinear");
	iniSetInteger("upscalingSharpness", war_getUpscalingSharpness());
	switch (war_getSmaaMode())
	{
		case SMAA_MODE::OFF: iniSetString("smaa", "off"); break;
		case SMAA_MODE::LOW: iniSetString("smaa", "low"); break;
		case SMAA_MODE::MEDIUM: iniSetString("smaa", "medium"); break;
		case SMAA_MODE::HIGH: iniSetString("smaa", "high"); break;
		case SMAA_MODE::ULTRA: iniSetString("smaa", "ultra"); break;
	}
	iniSetBool("pointLightsPerpixel", war_getPointLightPerPixelLighting());
	iniSetBool("muzzleFlashLights", war_getMuzzleFlashLighting());
	iniSetBool("projectileLights", war_getProjectileLighting());
	switch (war_getHdrLightingMode())
	{
		case HDR_LIGHTING_MODE::OFF: iniSetString("hdrLighting", "off"); break;
		case HDR_LIGHTING_MODE::ON: iniSetString("hdrLighting", "on"); break;
		case HDR_LIGHTING_MODE::AUTO: iniSetString("hdrLighting", "auto"); break;
	}
	switch (war_getMenuBackgroundMode())
	{
		case MENU_BACKGROUND_MODE::CLASSIC: iniSetString("menuBackground", "classic"); break;
		case MENU_BACKGROUND_MODE::DESIGN_BAY: iniSetString("menuBackground", "designbay"); break;
		case MENU_BACKGROUND_MODE::DESIGN_BAY_MINIMAL_MOTION: iniSetString("menuBackground", "minimal"); break;
	}
	switch (war_getMenuSceneQuality())
	{
		case MENU_SCENE_QUALITY::AUTO:
		case MENU_SCENE_QUALITY::LIVE: /* (not a saved level) */ iniSetString("menuSceneQuality", "auto"); break;
		case MENU_SCENE_QUALITY::LOW: iniSetString("menuSceneQuality", "low"); break;
		case MENU_SCENE_QUALITY::MEDIUM: iniSetString("menuSceneQuality", "medium"); break;
		case MENU_SCENE_QUALITY::HIGH: iniSetString("menuSceneQuality", "high"); break;
	}
	iniSetBool("menuSceneSurprises", war_getMenuSceneSurprises());
	iniSetString("menuSceneOccasion", war_getMenuSceneOccasion());
	iniSetBool("menuSceneTimings", war_getMenuSceneTimings());
	switch (war_getBloomMode())
	{
		case BLOOM_MODE::OFF: iniSetString("bloom", "off"); break;
		case BLOOM_MODE::LOW: iniSetString("bloom", "low"); break;
		case BLOOM_MODE::MEDIUM: iniSetString("bloom", "medium"); break;
		case BLOOM_MODE::HIGH: iniSetString("bloom", "high"); break;
	}
	switch (war_getSsaoMode())
	{
		case SSAO_MODE::OFF: iniSetString("ssao", "off"); break;
		case SSAO_MODE::LOW: iniSetString("ssao", "low"); break;
		case SSAO_MODE::NORMAL: iniSetString("ssao", "normal"); break;
		case SSAO_MODE::HIGH: iniSetString("ssao", "high"); break;
		case SSAO_MODE::ULTRA: iniSetString("ssao", "ultra"); break;
	}
	switch (war_getSsrMode())
	{
		case SSR_MODE::OFF: iniSetString("ssr", "off"); break;
		case SSR_MODE::LOW: iniSetString("ssr", "low"); break;
		case SSR_MODE::NORMAL: iniSetString("ssr", "normal"); break;
		case SSR_MODE::HIGH: iniSetString("ssr", "high"); break;
		case SSR_MODE::ULTRA: iniSetString("ssr", "ultra"); break;
	}
	switch (war_getContactShadowsMode())
	{
		case CONTACT_SHADOWS_MODE::OFF: iniSetString("contactShadows", "off"); break;
		case CONTACT_SHADOWS_MODE::LOW: iniSetString("contactShadows", "low"); break;
		case CONTACT_SHADOWS_MODE::NORMAL: iniSetString("contactShadows", "normal"); break;
		case CONTACT_SHADOWS_MODE::HIGH: iniSetString("contactShadows", "high"); break;
	}
	iniSetBool("impactDebris", war_getImpactDebris());
	iniSetString("destructionStyle", war_getDestructionStyle() == DESTRUCTION_STYLE::REMASTERED ? "remastered" : "classic");
	iniSetString("weatherStyle", war_getWeatherStyle() == WEATHER_STYLE::ENHANCED ? "enhanced" : "classic");
	switch (war_getEffectsQuality())
	{
		case EFFECTS_QUALITY::LOW: iniSetString("effectsQuality", "low"); break;
		case EFFECTS_QUALITY::MEDIUM: iniSetString("effectsQuality", "medium"); break;
		case EFFECTS_QUALITY::HIGH: iniSetString("effectsQuality", "high"); break;
	}
	iniSetString("smokeStyle", war_getSmokeStyle() == SMOKE_STYLE::ENHANCED ? "enhanced" : "classic");
	iniSetBool("battleHaze", war_getBattleHaze());
	iniSetString("defaultSkirmishAI", getDefaultSkirmishAI());
	iniSetBool("audioCueGroupReporting", war_getPlayAudioCue_GroupReporting());

	iniSetBool("lobbyDisableIPv6", war_getLobbyDisableIPv6());
	iniSetBool("lobbyFilterIPv6Only", war_getLobbyFilterIPv6Only());

	iniSetInteger("configVersion", CURRCONFVERSION);

	// write out ini file changes
	bool result = saveIniFile(fileName, ini);
	return result;
}

bool saveGfxConfig()
{
	auto ini = loadConfigIniFile(fileName);

	std::string fullConfigFilePath;
	if (PHYSFS_getWriteDir())
	{
		fullConfigFilePath += PHYSFS_getWriteDir();
		fullConfigFilePath += "/";
	}
	fullConfigFilePath += fileName;
	debug(LOG_WZ, "Writing gfx configuration to: \"%s\"", fullConfigFilePath.c_str());

	auto& iniGeneral = ini.GetSection("General");

	auto iniSetString = [&iniGeneral](const std::string& key, const std::string& value) {
		iniGeneral.SetString(key, value);
	};

	// only change specific gfx entries
	iniSetString("gfxbackend", to_string(war_getGfxBackend()));
	iniSectionSetInteger(iniGeneral, "antialiasing", war_getAntialiasing());

	// write out ini file changes
	bool result = saveIniFile(fileName, ini);
	return result;
}

// Saves and loads the relevant part of the config files for MP games
// Ensures that others' games don't change our own configuration settings
bool reloadMPConfig()
{
	auto ini = loadConfigIniFile(fileName);
	if (!ini.LoadedFromData())
	{
		debug(LOG_INFO, "Could not read existing configuration file \"%s\"", fileName);
	}

	auto& iniGeneral = ini.GetSection("General");

	debug(LOG_WZ, "Reloading mp config");

	auto iniSetFromCString = [&iniGeneral](const std::string& key, const char* value, size_t maxLength) {
		std::string strVal;
		if (value)
		{
			size_t len = strnlen(value, maxLength);
			ASSERT(len < maxLength, "Input c-string value (for key: %s) appears to be missing null-terminator?", key.c_str());
			strVal.assign(value, len);
		}
		iniGeneral.SetString(key, strVal);
	};

	// If we're in-game, we already have our own configuration set, so no need to reload it.
	if (NetPlay.isHost && !ingame.localJoiningInProgress)
	{
		if (bMultiPlayer && !NetPlay.bComms)
		{
			// one-player skirmish mode sets game name to "One Player Skirmish", so
			// reset the name
			if (iniGeneral.has("gameName"))
			{
				sstrcpy(game.name, iniSectionGetString(iniGeneral, "gameName", "").value().c_str());
			}
		}
		return true;
	}

	// If we're host and not in-game, we can safely save our settings and return.
	if (NetPlay.isHost && ingame.localJoiningInProgress)
	{
		if (bMultiPlayer && NetPlay.bComms)
		{
			iniSetFromCString("gameName", game.name, 128);			//  last hosted game
		}
		else
		{
			// One-player skirmish mode sets game name to "One Player Skirmish", so
			// reset the name
			if (iniGeneral.has("gameName"))
			{
				sstrcpy(game.name, iniSectionGetString(iniGeneral, "gameName", "").value().c_str());
			}
		}

		// Set a default map to prevent hosting games without a map.
		sstrcpy(game.map, DEFAULTSKIRMISHMAP);
		game.hash.setZero();
		game.maxPlayers = DEFAULTSKIRMISHMAPMAXPLAYERS;

		iniSectionSetInteger(iniGeneral, "powerLevel", game.power);				// power
		iniSectionSetInteger(iniGeneral, "base", game.base);				// size of base
		iniSectionSetInteger(iniGeneral, "alliance", game.alliance);		// allow alliances
		iniSectionSetInteger(iniGeneral, "newScavengers", game.scavengers);
		ownTechLevel = game.techLevel;

		// write out ini file changes
		bool result = saveIniFile(fileName, ini);
		return result;
	}

	// We're not host, so let's get rid of the host's game settings and restore our own.

	// game name
	if (iniGeneral.has("gameName"))
	{
		sstrcpy(game.name, iniSectionGetString(iniGeneral, "gameName", "").value().c_str());
	}

	// Set a default map to prevent hosting games without a map.
	sstrcpy(game.map, DEFAULTSKIRMISHMAP);
	game.hash.setZero();
	game.maxPlayers = DEFAULTSKIRMISHMAPMAXPLAYERS;

	game.power = iniSectionGetInteger(iniGeneral, "powerLevel", LEV_MED).value();
	game.base = iniSectionGetInteger(iniGeneral, "base", CAMP_BASE).value();
	game.alliance = iniSectionGetInteger(iniGeneral, "alliance", NO_ALLIANCES).value();
	game.scavengers = iniSectionGetInteger(iniGeneral, "newScavengers", SCAVENGERS).value();
	game.techLevel = ownTechLevel;
	game.inactivityMinutes = war_getMPInactivityMinutes();
	game.gameTimeLimitMinutes = war_getMPGameTimeLimitMinutes();
	game.playerLeaveMode = war_getMPPlayerLeaveMode();
	game.playerReconnectWaitSeconds = war_getMPPlayerReconnectWaitSeconds();
	setDesiredUnitLimitSetting(war_getMPUnitLimitSetting());
	game.blindMode = BLIND_MODE::NONE;

	// restore group menus enabled setting (as tutorial may override it)
	setGroupButtonEnabled(war_getGroupsMenuEnabled());

	return true;
}
