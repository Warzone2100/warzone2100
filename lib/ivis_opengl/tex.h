// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
#ifndef _tex_
#define _tex_

#include "lib/framework/wzstring.h"
#include "lib/framework/loading_task_fwd.h"
#include "gfx_api.h"
#include "png_util.h"

#include <functional>
#include <unordered_set>
#include <string>
#include <utility>
#include <vector>
#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

#define iV_TEX_INVALID 0
#define iV_TEXNAME_MAX 64

#define iV_TEXNAME_TCSUFFIX "_tcmask"

//*************************************************************************

gfx_api::texture& pie_Texture(size_t page);
size_t pie_NumberOfPages();
size_t pie_ReserveTexture(const char *name, const size_t& width, const size_t& height);
void pie_AssignTexture(size_t page, gfx_api::texture* texture);

//*************************************************************************

optional<size_t> iV_GetTexture(const char *filename, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1);

class ResourceLoadingController;

LoadingTask<optional<size_t>> iV_GetTextureTask(ResourceLoadingController& controller, const char *filename, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1);

/// A texture page that is about to be loaded with iV_GetTexture() or iV_GetTextureTask()
struct TexturePageRequest
{
	std::string filename;
	gfx_api::texture_type textureType;
};

/// Starts reading, decoding and compressing these texture pages on background threads, in this order
/// (ideally the order they will be loaded in), within a memory budget (see wz::BackgroundPrefetch).
/// Called again, it replaces the order of the pages not started yet, and keeps the pages already prepared.
/// Page numbers are still given in load order, as the loads still add the pages.
/// A load takes a prepared page only if it was prepared with the same parameters, settings and file.
void iV_PrefetchTexturePages(std::vector<TexturePageRequest> inLoadOrder);
/// Like iV_PrefetchTexturePages(), but adds the pages after those already waiting
void iV_PrefetchMoreTexturePages(std::vector<TexturePageRequest> pages);
/// Drops the prepared pages that no load took, and the pages not started yet
void iV_EndTexturePagePrefetch();
void iV_unloadImage(iV_Image *image);
gfx_api::pixel_format iV_getPixelFormat(const iV_Image *image);

bool replaceTexture(const WzString &oldfile, const WzString &newfile);
/// The texture pages replaceTexture() loaded another file into:
/// {the file the page was loaded from, the file it shows}, each pair once
std::vector<std::pair<std::string, std::string>> getReplacedTextures();
/// Make the pages show what they did when getReplacedTextures() gave this list:
/// replace those listed, as replaceTexture() did, and put back any other replaced page.
/// A page that isn't loaded, or a file that is missing, is logged and skipped.
void restoreReplacedTextures(const std::vector<std::pair<std::string, std::string>> &replaced);
size_t pie_AddTexPage(gfx_api::texture *pTexture, const char *filename, gfx_api::texture_type textureType);
size_t pie_AddTexPage(gfx_api::texture *pTexture, const char *filename, gfx_api::texture_type textureType, size_t page);
void pie_TexInit();

std::string pie_MakeTexPageName(const std::string& filename);
std::string pie_MakeTexPageTCMaskName(const std::string& filename);

bool debugReloadTexturesFromDisk(const std::unordered_set<size_t>& texPages);

//*************************************************************************

void pie_TexShutDown();

#endif
