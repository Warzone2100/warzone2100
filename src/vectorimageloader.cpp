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
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/


#include "vectorimageloader.h"

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/ivis_opengl/vectorimage.h"

#include "init.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{

std::unordered_set<std::string> refused;

/// The name a trusted image is kept under (so the same file is never both)
std::string trustedName(const std::string &path)
{
	return path + "#trusted";
}

/// The tinted copies kept: each trusted image's current color (RGB)
std::unordered_map<std::string, uint32_t> tints;

/// The file's bytes, if it is in the game's own data and not larger than `maxBytes`
bool readGameFile(const std::string &path, bool optional, size_t maxBytes, std::vector<char> &data)
{
	if (!PHYSFS_exists(path.c_str()))
	{
		if (!optional)
		{
			debug(LOG_ERROR, "Vector image %s: missing", path.c_str());
		}
		return false;
	}
	if (!isGameDataFile(path.c_str()))
	{
		debug(LOG_ERROR, "Vector image %s: not in the game's own data (overridden by a mod or a map)", path.c_str());
		return false;
	}
	PHYSFS_file *file = PHYSFS_openRead(path.c_str());
	if (file == nullptr)
	{
		return false;
	}
	bool read = false;
	const PHYSFS_sint64 length = PHYSFS_fileLength(file);
	if (length > 0 && static_cast<uint64_t>(length) <= maxBytes)
	{
		data.resize(static_cast<size_t>(length));
		read = WZ_PHYSFS_readBytes(file, data.data(), static_cast<PHYSFS_uint32>(length)) == length;
	}
	else
	{
		debug(LOG_ERROR, "Vector image %s: empty, or larger than %zu bytes", path.c_str(), maxBytes);
	}
	PHYSFS_close(file);
	return read;
}

/// The SVG with its root's color attribute set to `hex` (added if it has none)
std::string withRootColor(const std::vector<char> &data, const std::string &hex)
{
	std::string svg(data.begin(), data.end());
	const size_t root = svg.find("<svg");
	if (root == std::string::npos)
	{
		return svg;
	}
	const size_t rootEnd = svg.find('>', root);
	const size_t attribute = svg.find(" color=\"", root);
	if (attribute != std::string::npos && attribute < rootEnd)
	{
		const size_t valueStart = attribute + 8;
		const size_t valueEnd = svg.find('"', valueStart);
		if (valueEnd != std::string::npos)
		{
			svg.replace(valueStart, valueEnd - valueStart, hex);
			return svg;
		}
	}
	svg.insert(root + 4, " color=\"" + hex + "\"");
	return svg;
}

bool readGameVectorImage(const std::string &path, bool optional, VectorImageTrust trust = VectorImageTrust::Icon)
{
	const size_t maxBytes = trust == VectorImageTrust::Trusted ? VECTOR_IMAGE_TRUSTED_MAX_BYTES : VECTOR_IMAGE_MAX_BYTES;
	std::vector<char> data;
	if (!readGameFile(path, optional, maxBytes, data))
	{
		return false;
	}
	return iV_AddVectorImage(trust == VectorImageTrust::Trusted ? trustedName(path) : path, data.data(), data.size(), trust);
}

}

bool loadGameVectorImage(const std::string &path, bool optional)
{
	if (iV_HasVectorImage(path))
	{
		return true;
	}
	if (refused.count(path) != 0)
	{
		return false;
	}
	if (!readGameVectorImage(path, optional))
	{
		refused.insert(path);
		return false;
	}
	return true;
}

bool drawGameVectorImage(const std::string &path, float x, float y, float width, float height, PIELIGHT colour, float haloWidth, bool optional)
{
	return loadGameVectorImage(path, optional) && iV_DrawVectorImage(path, x, y, width, height, colour, haloWidth);
}

bool drawGameVectorImageTransformed(const std::string &path, const glm::mat4 &modelViewProjection, float x, float y, float width, float height, PIELIGHT colour, float haloWidth)
{
	return loadGameVectorImage(path) && iV_DrawVectorImageTransformed(path, modelViewProjection, x, y, width, height, colour, haloWidth);
}

bool loadTrustedGameVectorImage(const std::string &path)
{
	const std::string name = trustedName(path);
	if (iV_HasVectorImage(name))
	{
		return true;
	}
	if (refused.count(name) != 0)
	{
		return false;
	}
	if (!readGameVectorImage(path, false, VectorImageTrust::Trusted))
	{
		refused.insert(name);
		return false;
	}
	return true;
}

bool drawTrustedGameVectorImage(const std::string &path, float x, float y, float width, float height, PIELIGHT colour)
{
	return loadTrustedGameVectorImage(path) && iV_DrawVectorImage(trustedName(path), x, y, width, height, colour);
}

float trustedGameVectorImageAspect(const std::string &path)
{
	if (!loadTrustedGameVectorImage(path))
	{
		return 1.f;
	}
	return iV_VectorImageAspect(trustedName(path)).value_or(1.f);
}

float gameVectorImageAspect(const std::string &path, bool optional)
{
	if (!loadGameVectorImage(path, optional))
	{
		return 1.f;
	}
	return iV_VectorImageAspect(path).value_or(1.f);
}

bool drawTintedTrustedGameVectorImage(const std::string &path, PIELIGHT currentColour, float x, float y, float width, float height, PIELIGHT colour)
{
	const std::string name = trustedName(path) + "#tinted";
	if (refused.count(name) != 0)
	{
		return false;
	}
	const uint32_t rgb = (static_cast<uint32_t>(currentColour.byte.r) << 16) | (static_cast<uint32_t>(currentColour.byte.g) << 8) | currentColour.byte.b;
	auto it = tints.find(path);
	if (it == tints.end() || it->second != rgb || !iV_HasVectorImage(name))
	{
		// (once, and again when the color changes: it replaces the copy, and the copy's rasterizations)
		std::vector<char> data;
		if (!readGameFile(path, false, VECTOR_IMAGE_TRUSTED_MAX_BYTES, data))
		{
			refused.insert(name);
			return false;
		}
		const std::string svg = withRootColor(data, astringf("#%06x", rgb));
		if (!iV_AddVectorImage(name, svg.data(), svg.size(), VectorImageTrust::Trusted))
		{
			refused.insert(name);
			return false;
		}
		tints[path] = rgb;
	}
	return iV_DrawVectorImage(name, x, y, width, height, colour);
}
