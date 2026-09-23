/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2010  Warzone 2100 Project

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
#ifndef _NETREPLAY_H
#define _NETREPLAY_H

#include "lib/framework/frame.h"

#include "netplay.h"

#include <nlohmann/json_fwd.hpp>


std::string NETreplaySaveStart(std::string const& subdir, ReplayOptionsHandler const &optionsHandler, int maxReplaysSaved, bool appendPlayerToFilename = false);
bool NETreplaySaveStop(ReplayOptionsHandler const &optionsHandler);
/// The replay file the game is saving (or saved last), in the write directory (empty when none)
std::string const &NETreplaySaveFilename();
void NETreplaySaveNetMessage(NetMessage const *message, uint8_t player);

bool NETreplayLoadStart(std::string const &filename, ReplayOptionsHandler& optionsHandler, uint32_t& output_replayFormatVer);
bool NETreplayLoadNetMessage(std::unique_ptr<NetMessage> &message, uint8_t &player);
bool NETreplayLoadStop();
/// Right after NETreplayLoadNetMessage() has read the REPLAY_ENDED message: read the end-of-game info that follows it
/// (written by NETreplaySaveStop). False if it is missing or can't be read.
bool NETreplayLoadEndInfo(uint32_t &gameTimeElapsed);

/// Reads only the JSON settings preamble of a replay file (no embedded map data or net messages, and
/// independent of any replay being loaded).
bool NETreplayLoadSettingsPreamble(std::string const &filename, nlohmann::json &output);

#endif // _NETREPLAY_H
