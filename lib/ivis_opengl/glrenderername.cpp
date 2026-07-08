// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version published by
	the Warzone 2100 Project, set out in COPYING.SECTION7 in the
	top-level directory of the source distribution. This notice must be
	kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/
/** \file
 *  Display-friendly GPU names from raw GL_RENDERER strings
 */

#include "glrenderername.h"

#include <algorithm>

std::string getCleanGLRenderer(const char* rawRenderer)
{
	if (!rawRenderer) return "Unknown GPU";

	auto reduce_spaces = [](std::string& str) {
		auto new_end = std::unique(str.begin(), str.end(), [](char lhs, char rhs) {
			return lhs == ' ' && rhs == ' ';
		});
		str.erase(new_end, str.end());
	};

	auto trim_spaces = [](std::string& str) {
		const std::string whitespace = " \t\n\r\f\v";

		// Trim trailing spaces first
		size_t end = str.find_last_not_of(whitespace);
		if (end != std::string::npos)
		{
			str.erase(end + 1);
		}
		else
		{
			str.clear(); // String is entirely whitespace
			return;
		}

		// Trim leading spaces
		size_t start = str.find_first_not_of(whitespace);
		if (start != std::string::npos)
		{
			str.erase(0, start);
		}
	};

	std::string renderer(rawRenderer);

	// 1. Handle libANGLE strings (Windows, Linux, Mac, etc)
	// Examples:
	// - "ANGLE (NVIDIA, NVIDIA GeForce RTX 3080 Direct3D11 vs_5_0 ps_5_0, D3D11)"
	// - "ANGLE (Apple, ANGLE Metal Renderer: Apple M4, Unspecified Version)"
	// - "ANGLE (AMD, ANGLE Vulkan: AMD Radeon RX 6700 XT, Vulkan 1.3)"
	if (renderer.find("ANGLE (") == 0)
	{
		size_t startParen = renderer.find("(");
		size_t endParen = renderer.find_last_of(")");

		if (startParen != std::string::npos && endParen != std::string::npos)
		{
			std::string inner = renderer.substr(startParen + 1, endParen - startParen - 1);

			// Format is: "Vendor, [Hardware Description Layer Stuff], API Details"
			size_t firstComma = inner.find(",");
			if (firstComma != std::string::npos)
			{
				std::string hardwarePart = inner.substr(firstComma + 1);

				// If it contains a second comma, drop the backend API string after it
				size_t secondComma = hardwarePart.find(",");
				if (secondComma != std::string::npos)
				{
					hardwarePart = hardwarePart.substr(0, secondComma);
				}

				// Strip the " ANGLE Metal Renderer: " prefix if present in Apple strings
				size_t metalLabelPos = hardwarePart.find("ANGLE Metal Renderer: ");
				if (metalLabelPos != std::string::npos)
				{
					hardwarePart = hardwarePart.substr(metalLabelPos + 22); // length of "ANGLE Metal Renderer: "
				}

				// Strip the " ANGLE Vulkan: " prefix if present in Vulkan strings
				size_t vulkanLabelPos = hardwarePart.find("ANGLE Vulkan: ");
				if (vulkanLabelPos != std::string::npos)
				{
					hardwarePart = hardwarePart.substr(vulkanLabelPos + 14); // length of "ANGLE Vulkan: "
				}

				// keep "ANGLE" context
				renderer = "ANGLE: " + hardwarePart;
			}
		}
	}

	// 2. Truncate at common API backends to eliminate trailing boilerplate
	const std::string apisToTruncate[] = {
		"Direct3D12", "Direct3D11", "Direct3D9", "Direct3D",
		"Vulkan", "OpenGL", "OpenGLES"
	};
	for (const auto& api : apisToTruncate)
	{
		size_t pos = renderer.find(api);
		if (pos != std::string::npos && pos > 0)
		{
			renderer = renderer.substr(0, pos);
		}
	}

	// 3. Explicitly handle virtual machine drivers
	if (renderer.find("SVGA3D") == 0)
	{
		return "VMware Virtual SVGA 3D";
	}
	if (renderer.find("VirtualBox") != std::string::npos)
	{
		return "VirtualBox Graphics Adapter";
	}
	if (renderer.find("Microsoft Basic Render Driver") != std::string::npos)
	{
		return "Microsoft Basic Render Driver";
	}

	// 4. Remove clutter tokens
	std::string targetsToRemove[] = {
		"Mesa ", "Direct3D11 ", "Direct3D9 ", "OpenGL Engine", "(TM)", "(R)",
		" Corporation", " series", "; build:RELEASE", "; LLVM;"
	};

	for (const auto& target : targetsToRemove)
	{
		size_t pos;
		while ((pos = renderer.find(target)) != std::string::npos)
		{
			renderer.erase(pos, target.length());
		}
	}

	// 5. Clean up trailing Mesa/Linux driver parentheses
	// Example: "Intel UHD Graphics 620 (KBL GT2)" -> "Intel UHD Graphics 620"
	size_t parenPos = renderer.find(" (");
	if (parenPos != std::string::npos)
	{
		renderer = renderer.substr(0, parenPos);
	}

	// 6. Strip any trailing semicolons or generic driver details
	size_t semiPos = renderer.find(";");
	if (semiPos != std::string::npos)
	{
		renderer = renderer.substr(0, semiPos);
	}

	// 7. Reduce extra spaces to a single space
	reduce_spaces(renderer);

	// 8. Trim whitespace
	trim_spaces(renderer);

	return renderer.empty() ? rawRenderer : renderer;
}
