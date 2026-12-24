/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2011  Warzone 2100 Project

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

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include "lib/gamelib/gtime.h"

#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wcast-align"
#elif defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wcast-align"
#endif

#include <3rdparty/readerwriterqueue/readerwriterqueue.h>

#if defined(__clang__)
#  pragma clang diagnostic pop
#elif defined(__GNUC__)
#  pragma GCC diagnostic pop
#endif

#include <ctime>
#include <memory>

#include "netreplay.h"
#include "netplay.h"

static PHYSFS_file *replaySaveHandle = nullptr;
static std::string replaySaveFilename;
static PHYSFS_file *replayLoadHandle = nullptr;

static const uint32_t magicReplayNumber = 0x575A7270;  // "WZrp"
static const uint32_t currentReplayFormatVer = 4;
static const uint32_t minReplayFormatVerSupported = 4;
static const size_t DefaultReplayBufferSize = 32768;
static const size_t MaxReplayBufferSize = 2 * 1024 * 1024;
static const uint32_t MaxReplaySettingsJSONSize = 16 * 1024 * 1024;

typedef std::vector<uint8_t> SerializedNetMessagesBuffer;
static moodycamel::BlockingReaderWriterQueue<SerializedNetMessagesBuffer> serializedBufferWriteQueue(256);
static nlohmann::json queuedSaveSettings;
static SerializedNetMessagesBuffer latestWriteBuffer;
static size_t minBufferSizeToQueue = DefaultReplayBufferSize;
static WZ_THREAD *saveThread = nullptr;

// This function is run in its own thread! Do not call any non-threadsafe functions!
static int replaySaveThreadFunc(void *data)
{
	PHYSFS_file *pSaveHandle = (PHYSFS_file *)data;
	if (pSaveHandle == nullptr)
	{
		return 1;
	}
	SerializedNetMessagesBuffer item;
	while (true)
	{
		serializedBufferWriteQueue.wait_dequeue(item);
		if (item.empty())
		{
			// end chunk - we're done
			break;
		}
		WZ_PHYSFS_writeBytes(pSaveHandle, item.data(), item.size());
	}
	return 0;
}

static bool NETreplaySaveWritePreamble(const nlohmann::json& settings, ReplayOptionsHandler const &optionsHandler)
{
	if (!replaySaveHandle)
	{
		return false;
	}

	auto data = settings.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
	ASSERT(data.size() <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "Settings JSON is too large: %zu", data.size());
	PHYSFS_writeUBE32(replaySaveHandle, static_cast<uint32_t>(data.size()));
	WZ_PHYSFS_writeBytes(replaySaveHandle, data.data(), data.size());

	// Save extra map data (if present)
	ReplayOptionsHandler::EmbeddedMapData embeddedMapData;
	if (!optionsHandler.saveMap(embeddedMapData))
	{
		// Failed to save map data - just empty it out for now
		embeddedMapData.mapBinaryData.clear();
	}
	PHYSFS_writeUBE32(replaySaveHandle, embeddedMapData.dataVersion);
#if SIZE_MAX > UINT32_MAX
	ASSERT_OR_RETURN(false, embeddedMapData.mapBinaryData.size() <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "Embedded map data is way too big");
#endif
	PHYSFS_writeUBE32(replaySaveHandle, static_cast<uint32_t>(embeddedMapData.mapBinaryData.size()));
	if (!embeddedMapData.mapBinaryData.empty())
	{
		WZ_PHYSFS_writeBytes(replaySaveHandle, embeddedMapData.mapBinaryData.data(), static_cast<uint32_t>(embeddedMapData.mapBinaryData.size()));
	}

	return true;
}

std::string NETreplaySaveStart(std::string const& subdir, ReplayOptionsHandler const &optionsHandler, int maxReplaysSaved, bool appendPlayerToFilename)
{
	replaySaveFilename.clear();
	if (NETisReplay())
	{
		// Have already loaded and will be running a replay - don't bother saving another
		debug(LOG_WZ, "Replay loaded - skip recording of new replay");
		return "";
	}

	ASSERT_OR_RETURN("", !subdir.empty(), "Must provide a valid subdir");

	if (maxReplaysSaved > 0)
	{
		// clean up old replay files
		std::string replayFullDir = "replay/" + subdir;
		WZ_PHYSFS_cleanupOldFilesInFolder(replayFullDir.c_str(), ".wzrp", maxReplaysSaved - 1, [](const char *fileName){
			if (PHYSFS_delete(fileName) == 0)
			{
				debug(LOG_ERROR, "Failed to delete old replay file: %s", fileName);
				return false;
			}
			return true;
		});
	}

	time_t aclock;
	time(&aclock);                     // Get time in seconds
	tm *newtime = localtime(&aclock);  // Convert time to struct

	std::string filename;
	if (appendPlayerToFilename)
	{
		filename = astringf("replay/%s/%04d%02d%02d_%02d%02d%02d_%s_p%u.wzrp", subdir.c_str(), newtime->tm_year + 1900, newtime->tm_mon + 1, newtime->tm_mday, newtime->tm_hour, newtime->tm_min, newtime->tm_sec, subdir.c_str(), selectedPlayer);
	}
	else
	{
		filename = astringf("replay/%s/%04d%02d%02d_%02d%02d%02d_%s.wzrp", subdir.c_str(), newtime->tm_year + 1900, newtime->tm_mon + 1, newtime->tm_mday, newtime->tm_hour, newtime->tm_min, newtime->tm_sec, subdir.c_str());
	}
	replaySaveHandle = PHYSFS_openWrite(filename.c_str());  // open the file
	if (replaySaveHandle == nullptr)
	{
		debug(LOG_ERROR, "Could not create replay file %s: %s", filename.c_str(), WZ_PHYSFS_getLastError());
		return "";
	}

	replaySaveFilename = filename;
	WZ_PHYSFS_SETBUFFER(replaySaveHandle, 1024 * 32)//;

	PHYSFS_writeSBE32(replaySaveHandle, magicReplayNumber);

	// Save map name or map data and game settings and list of players in game and stuff.
	nlohmann::json settings = nlohmann::json::object();

	// Save "replay file format version"
	settings["replayFormatVer"] = currentReplayFormatVer;

	// Save Netcode version
	settings["major"] = NETGetMajorVersion();
	settings["minor"] = NETGetMinorVersion();

	// Save desired info from optionsHandler
	nlohmann::json gameOptions = nlohmann::json::object();
	optionsHandler.saveOptions(gameOptions);
	settings["gameOptions"] = gameOptions;

	// determine best buffer size
	size_t desiredBufferSize = optionsHandler.desiredBufferSize();
	if (desiredBufferSize == 0)
	{
		// use default
		minBufferSizeToQueue = DefaultReplayBufferSize;
	}
	else if (desiredBufferSize >= MaxReplayBufferSize)
	{
		minBufferSizeToQueue = MaxReplayBufferSize;
	}
	else
	{
		minBufferSizeToQueue = desiredBufferSize;
	}

	debug(LOG_INFO, "Started writing replay file \"%s\".", filename.c_str());

	// Create a background thread and hand off all responsibility for writing to the file handle to it
	ASSERT(saveThread == nullptr, "Failed to release prior thread");
	latestWriteBuffer.reserve(minBufferSizeToQueue);
	if (desiredBufferSize != std::numeric_limits<size_t>::max())
	{
		// Write the preamble immediately (settings, etc)
		NETreplaySaveWritePreamble(settings, optionsHandler);

		// use a background thread
		saveThread = wzThreadCreate(replaySaveThreadFunc, replaySaveHandle, "replaySaveThread");
		wzThreadStart(saveThread);
	}
	else
	{
		// Do not immediately write settings out - instead, queue them for later writing
		queuedSaveSettings = std::move(settings);

		// don't use a background thread
		saveThread = nullptr;
	}

	return filename;
}

std::string const &NETreplaySaveFilename()
{
	return replaySaveFilename;
}

bool NETreplaySaveStop(ReplayOptionsHandler const &optionsHandler)
{
	if (!replaySaveHandle)
	{
		return false;
	}

	// v2: Append the "REPLAY_ENDED" message (from hostPlayer)
	auto replayEndedMessage = NetMessageBuilder(REPLAY_ENDED, 0).build();
	latestWriteBuffer.push_back(NetPlay.hostPlayer);
	replayEndedMessage.rawDataAppendToVector(latestWriteBuffer);

	// Queue the last chunk for writing
	if (!latestWriteBuffer.empty())
	{
		serializedBufferWriteQueue.enqueue(std::move(latestWriteBuffer));
	}

	// Then push one empty chunk to signify "we're done!"
	latestWriteBuffer.resize(0);
	serializedBufferWriteQueue.enqueue(std::move(latestWriteBuffer));

	// Wait for writing thread to finish
	if (saveThread)
	{
		WaitLog waitLog("the replay writer");
		wzThreadJoin(saveThread);
		saveThread = nullptr;
	}
	else
	{
		// update the queued settings (ex. the names revealed at the end of a blind game)
		optionsHandler.optionsUpdatePlayerInfo(queuedSaveSettings.at("gameOptions"));

		// write the preamble
		NETreplaySaveWritePreamble(queuedSaveSettings, optionsHandler);

		// do the writing now on the main thread
		replaySaveThreadFunc(replaySaveHandle);
	}

	// v2: Write the "end of game info" chunk
	// (this is JSON that is preceded *and* followed by its size - so it should be possible to seek to the end of the file, read the last uint32_t, and then back up and grab the JSON without processing the whole file)
	nlohmann::json endOfGameInfo = nlohmann::json::object();
	endOfGameInfo["gameTimeElapsed"] = gameTime;
	// FUTURE TODO: Could save things like the game results / winners + losers

	auto data = endOfGameInfo.dump();
	ASSERT(data.size() <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "End-of-game JSON is too large: %zu", data.size());
	const uint32_t endOfGameInfoSize = static_cast<uint32_t>(data.size());
	PHYSFS_writeUBE32(replaySaveHandle, endOfGameInfoSize);
	WZ_PHYSFS_writeBytes(replaySaveHandle, data.data(), data.size());
	PHYSFS_writeUBE32(replaySaveHandle, endOfGameInfoSize); // should also end with the json size for easy reading from end of file

	const bool closed = PHYSFS_close(replaySaveHandle) != 0;
	replaySaveHandle = nullptr;
	if (!closed)
	{
		debug(LOG_ERROR, "Could not close replay file: %s", WZ_PHYSFS_getLastError());
		return false;
	}

	return true;
}

void NETreplaySaveNetMessage(NetMessage const *message, uint8_t player)
{
	if (!replaySaveHandle)
	{
		return;
	}

	if (message->type() > GAME_MIN_TYPE && message->type() < GAME_MAX_TYPE)
	{
		latestWriteBuffer.push_back(player);
		message->rawDataAppendToVector(latestWriteBuffer);

		if (latestWriteBuffer.size() >= minBufferSizeToQueue)
		{
			serializedBufferWriteQueue.enqueue(std::move(latestWriteBuffer));
			latestWriteBuffer = std::vector<uint8_t>();
			latestWriteBuffer.reserve(minBufferSizeToQueue);
		}
	}
}

bool NETreplayLoadSettingsPreamble(std::string const &filename, nlohmann::json &output)
{
	PHYSFS_file *handle = PHYSFS_openRead(filename.c_str());
	if (handle == nullptr)
	{
		debug(LOG_WZ, "Could not open replay file %s: %s", filename.c_str(), WZ_PHYSFS_getLastError());
		return false;
	}

	bool result = false;
	do
	{
		int32_t replayNumber = 0;
		if (!PHYSFS_readSBE32(handle, &replayNumber) || (uint32_t)replayNumber != magicReplayNumber)
		{
			break;
		}
		uint32_t dataSize = 0;
		if (!PHYSFS_readUBE32(handle, &dataSize) || dataSize > MaxReplaySettingsJSONSize)
		{
			break;
		}
		std::string data;
		data.resize(dataSize);
		if (WZ_PHYSFS_readBytes(handle, &data[0], data.size()) != data.size())
		{
			break;
		}
		try
		{
			output = nlohmann::json::parse(data);
			result = output.is_object();
		}
		catch (const std::exception &e)
		{
			debug(LOG_WZ, "Could not parse the settings of replay %s: %s", filename.c_str(), e.what());
		}
	} while (false);

	PHYSFS_close(handle);
	return result;
}

bool NETreplayLoadStart(std::string const &filename, ReplayOptionsHandler& optionsHandler, uint32_t& output_replayFormatVer)
{
	auto onFail = [&](char const *reason) {
		debug(LOG_ERROR, "Could not load replay file %s: %s", filename.c_str(), reason);
		if (replayLoadHandle != nullptr)
		{
			PHYSFS_close(replayLoadHandle);
			replayLoadHandle = nullptr;
		}
		return false;
	};

	replayLoadHandle = PHYSFS_openRead(filename.c_str());
	if (replayLoadHandle == nullptr)
	{
		return onFail(WZ_PHYSFS_getLastError());
	}

	int32_t replayNumber = 0;
	if (!PHYSFS_readSBE32(replayLoadHandle, &replayNumber))
	{
		return onFail("truncated header (magic number)");
	}
	if ((uint32_t)replayNumber != magicReplayNumber)
	{
		return onFail("bad header");
	}

	uint32_t dataSize = 0;
	if (!PHYSFS_readUBE32(replayLoadHandle, &dataSize))
	{
		return onFail("truncated header (data size)");
	}
	if (dataSize > MaxReplaySettingsJSONSize)
	{
		return onFail("header data size exceeds maximum supported size");
	}
	std::string data;
	data.resize(dataSize);
	size_t dataRead = WZ_PHYSFS_readBytes(replayLoadHandle, &data[0], data.size());
	if (dataRead != data.size())
	{
		return onFail("truncated header");
	}

	// Restore map name or map data and game settings and list of players in game and stuff.
	try
	{
		nlohmann::json settings = nlohmann::json::parse(data);

		uint32_t replayFormatVer = settings.at("replayFormatVer").get<uint32_t>();
		output_replayFormatVer = replayFormatVer;
		if (replayFormatVer > currentReplayFormatVer)
		{
			std::string mismatchVersionDescription = _("The replay file format is newer than this version of Warzone 2100 can support.");
			mismatchVersionDescription += "\n\n";
			mismatchVersionDescription += astringf(_("Replay Format Version: %u"), static_cast<unsigned>(replayFormatVer));
			wzDisplayDialog(Dialog_Error, _("Replay File Format Unsupported"), mismatchVersionDescription.c_str());

			std::string failLogStr = "Replay file format is newer than this version of Warzone 2100 can support: " + std::to_string(replayFormatVer);
			return onFail(failLogStr.c_str());
		}

		if (replayFormatVer < minReplayFormatVerSupported)
		{
			std::string mismatchVersionDescription = _("The replay file format is older than this version of Warzone 2100 can support.");
			mismatchVersionDescription += "\n\n";
			mismatchVersionDescription += astringf(_("Replay Format Version: %u"), static_cast<unsigned>(replayFormatVer));
			wzDisplayDialog(Dialog_Error, _("Replay File Format Unsupported"), mismatchVersionDescription.c_str());

			std::string failLogStr = "Replay file format is older than this version of Warzone 2100 can support: " + std::to_string(replayFormatVer);
			return onFail(failLogStr.c_str());
		}

		uint32_t replay_netcodeMajor = settings.at("major").get<uint32_t>();
		uint32_t replay_netcodeMinor = settings.at("minor").get<uint32_t>();
		if (!NETisCorrectVersion(replay_netcodeMajor, replay_netcodeMinor))
		{
			debug(LOG_INFO, "NetCode Version mismatch: (replay file: 0x%" PRIx32 ", 0x%" PRIx32 ") - (current: 0x%" PRIx32 ", 0x%" PRIx32 ")", replay_netcodeMajor, replay_netcodeMinor, NETGetMajorVersion(), NETGetMinorVersion());
			// do not immediately fail out - restoreOptions handles displaying a nicer warning popup
		}

		ReplayOptionsHandler::EmbeddedMapData embeddedMapData;
		if (replayFormatVer >= 2)
		{
			if (!PHYSFS_readUBE32(replayLoadHandle, &embeddedMapData.dataVersion))
			{
				return onFail("truncated embedded map data version");
			}
			uint32_t binaryDataSize = 0;
			if (!PHYSFS_readUBE32(replayLoadHandle, &binaryDataSize))
			{
				return onFail("truncated embedded map data size");
			}
			if (binaryDataSize > 0)
			{
				if (binaryDataSize <= optionsHandler.maximumEmbeddedMapBufferSize())
				{
					embeddedMapData.mapBinaryData.resize(binaryDataSize);
					PHYSFS_sint64 binaryDataRead = WZ_PHYSFS_readBytes(replayLoadHandle, embeddedMapData.mapBinaryData.data(), embeddedMapData.mapBinaryData.size());
					if (binaryDataRead != binaryDataSize)
					{
						return onFail("truncated embedded map data");
					}
				}
				else
				{
					// don't even bother trying to load this - it's too big
					// just attempt to skip to where it claims the map data ends
					PHYSFS_sint64 filePos = PHYSFS_tell(replayLoadHandle);
					if (filePos < 0)
					{
						return onFail("error getting current file position");
					}
					PHYSFS_uint64 afterMapDataPos = filePos + binaryDataSize;
					if (PHYSFS_seek(replayLoadHandle, afterMapDataPos) == 0)
					{
						return onFail("failed to seek after map data");
					}
				}
			}
		}

		// Load game options using optionsHandler
		if (!optionsHandler.restoreOptions(settings.at("gameOptions"), std::move(embeddedMapData), replay_netcodeMajor, replay_netcodeMinor))
		{
			return onFail("invalid options");
		}
	}
	catch (const std::exception& e)
	{
		// Failed to parse or find a key in the json
		std::string parseError = std::string("Error parsing info JSON (\"") + e.what() + "\")";
		return onFail(parseError.c_str());
	}

	debug(LOG_INFO, "Started reading replay file \"%s\".", filename.c_str());
	return true;
}

bool NETreplayLoadNetMessage(std::unique_ptr<NetMessage> &message, uint8_t &player)
{
	if (!replayLoadHandle)
	{
		return false;
	}

	if (WZ_PHYSFS_readBytes(replayLoadHandle, &player, 1) != 1)
	{
		return false;
	}

	uint8_t type = 0;
	if (WZ_PHYSFS_readBytes(replayLoadHandle, &type, 1) != 1)
	{
		return false;
	}

	uint8_t b[2];
	if (WZ_PHYSFS_readBytes(replayLoadHandle, &b, 2) != 2)
	{
		return false;
	}
	uint16_t len = 0;
	// Load payload length from uint16_t (network byte order) starting at the second byte of the data buffer.
	wz_ntohs_load_unaligned(len, b);

	std::vector<uint8_t> replayData(len);
	size_t messageRead = WZ_PHYSFS_readBytes(replayLoadHandle, replayData.data(), len);

	if (messageRead != len)
	{
		return false;
	}

	NetMessageBuilder msgBuilder(type, len);
	msgBuilder.append(replayData.data(), len);

	message = std::make_unique<NetMessage>(msgBuilder.build());

	return (message->type() > GAME_MIN_TYPE && message->type() < GAME_MAX_TYPE) || message->type() == REPLAY_ENDED;
}

bool NETreplayLoadEndInfo(uint32_t &gameTimeElapsed)
{
	if (!replayLoadHandle)
	{
		return false;
	}
	// The JSON, preceded and followed by its size (see NETreplaySaveStop)
	uint32_t size = 0;
	if (!PHYSFS_readUBE32(replayLoadHandle, &size) || size > MaxReplaySettingsJSONSize)
	{
		return false;
	}
	std::string data(size, '\0');
	if (size > 0 && WZ_PHYSFS_readBytes(replayLoadHandle, &data[0], size) != static_cast<PHYSFS_sint64>(size))
	{
		return false;
	}
	uint32_t sizeAfter = 0;
	if (!PHYSFS_readUBE32(replayLoadHandle, &sizeAfter) || sizeAfter != size)
	{
		return false;
	}
	try
	{
		const nlohmann::json endOfGameInfo = nlohmann::json::parse(data);
		gameTimeElapsed = endOfGameInfo.at("gameTimeElapsed").get<uint32_t>();
	}
	catch (const std::exception &e)
	{
		debug(LOG_WARNING, "Can't read the replay's end-of-game info: %s", e.what());
		return false;
	}
	return true;
}

bool NETreplayLoadStop()
{
	if (!replayLoadHandle)
	{
		return false;
	}

	const bool closed = PHYSFS_close(replayLoadHandle) != 0;
	replayLoadHandle = nullptr;
	if (!closed)
	{
		debug(LOG_ERROR, "Could not close replay file: %s", WZ_PHYSFS_getLastError());
		return false;
	}

	return true;
}
