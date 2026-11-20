/*
	This file is part of Warzone 2100.
	Copyright (C) 2020-2021  Warzone 2100 Project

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

#pragma once

#include <string>
#include "lib/framework/wzglobal.h"

enum class WZ_Command_Interface
{
	None,
	StdIn_Interface,
	Unix_Socket,
};

// used from clparse:
void configSetCmdInterface(WZ_Command_Interface mode, std::string value);

void cmdInterfaceThreadInit();
void cmdInterfaceThreadShutdown();

bool wz_command_interface_enabled();

void wz_command_interface_output(const char *str, ...) WZ_DECL_FORMAT(WZ_PRINTF_FORMAT, 1, 2);

void wz_command_interface_output_str(const char *str);

class Identity;
/// The old ID that ends each identity line, or "-" when \p identity doesn't continue one
std::string wz_command_interface_old_id(const Identity& identity);

void wz_command_interface_output_room_status_json(bool queued = false);
void wz_command_interface_process_queued_status_output();
