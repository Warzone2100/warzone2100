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

#include "lib/framework/frame.h"
#include "lib/framework/background_tasks.h"
#include "lib/framework/loading_task.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/resource_loading_controller.h"

#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/tex.h"
#include "lib/ivis_opengl/gfx_api_texture_prepare.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/png_util.h"

#include "screen.h"

#include <algorithm>
#include <unordered_map>

#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wcast-align"
#endif
#if defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wcast-qual"
#endif

#include "3rdparty/stb_image_resize.h"

#if defined(__GNUC__)
#  pragma GCC diagnostic pop
#endif
#if defined(__clang__)
#  pragma clang diagnostic pop
#endif

//*************************************************************************

struct iTexPage
{
	std::string filename;
	// The file the page was first loaded from: replaceTexture() loads another file into the page, under its name
	std::string originalFilename;
	gfx_api::texture* id = nullptr;
	gfx_api::texture_type textureType = gfx_api::texture_type::user_interface;

	iTexPage() = default;

	iTexPage(iTexPage&& input)
	{
		std::swap(filename, input.filename);
		std::swap(originalFilename, input.originalFilename);
		id = input.id;
		input.id = nullptr;
		std::swap(textureType, input.textureType);
	}

	~iTexPage()
	{
		if (id)
			delete id;
	}

	iTexPage (const iTexPage &) = delete;
	iTexPage & operator = (const iTexPage &) = delete;
};

std::vector<iTexPage> _TEX_PAGE;
std::unordered_map<std::string, size_t> _NAME_TO_TEX_PAGE_MAP;

//*************************************************************************

gfx_api::texture& pie_Texture(size_t page)
{
	return *(_TEX_PAGE[page].id);
}

size_t pie_NumberOfPages()
{
	return _TEX_PAGE.size();
}

// Add a new texture page to the list
size_t pie_ReserveTexture(const char *filename, const size_t& width, const size_t& height)
{
	iTexPage tex;
	tex.filename = filename;
	tex.originalFilename = filename;
	_TEX_PAGE.push_back(std::move(tex));
	size_t page = _TEX_PAGE.size() - 1;
	_NAME_TO_TEX_PAGE_MAP[filename] = page;
	return page;
}

void pie_AssignTexture(size_t page, gfx_api::texture* texture)
{
	if (page >= _TEX_PAGE.size())
	{
		debug(LOG_ERROR, "Invalid page (%zu), number of texpages=%zu", page, _TEX_PAGE.size());
		delete texture;
		return;
	}
	if (_TEX_PAGE[page].id)
		delete _TEX_PAGE[page].id;
	_TEX_PAGE[page].id = texture;
}

static size_t pie_AddTexPage_Impl(gfx_api::texture *pTexture, const char *filename, gfx_api::texture_type textureType, size_t page)
{
	ASSERT(pTexture && filename, "Bad input parameter");

	_NAME_TO_TEX_PAGE_MAP[filename] = page;
	debug(LOG_TEXTURE, "%s page=%zu", filename, page);

	if (_TEX_PAGE[page].id)
		delete _TEX_PAGE[page].id;
	_TEX_PAGE[page].id = pTexture;
	_TEX_PAGE[page].textureType = textureType;

	/* Send back the texpage number so we can store it in the IMD */
	return page;
}

size_t pie_AddTexPage(gfx_api::texture *pTexture, const char *filename, gfx_api::texture_type textureType)
{
	ASSERT_OR_RETURN(0, pTexture && filename, "Bad input parameter");
	ASSERT(_NAME_TO_TEX_PAGE_MAP.count(filename) == 0, "tex page %s already exists", filename);
	iTexPage tex;
	size_t page = _TEX_PAGE.size();
	tex.filename = filename;
	tex.originalFilename = filename;
	_TEX_PAGE.push_back(std::move(tex));

	return pie_AddTexPage_Impl(pTexture, filename, textureType, page);
}

size_t pie_AddTexPage(gfx_api::texture *pTexture, const char *filename, gfx_api::texture_type textureType, size_t page)
{
	ASSERT_OR_RETURN(0, pTexture && filename, "Bad input parameter");

	// replace
	_NAME_TO_TEX_PAGE_MAP.erase(_TEX_PAGE[page].filename);
	_TEX_PAGE[page].filename = filename;

	return pie_AddTexPage_Impl(pTexture, filename, textureType, page);
}

/*!
 * Turns page filename into a pagename + tc mask if possible
 * \param[in,out] filename Filename to pagify
 */
std::string pie_MakeTexPageTCMaskName(const std::string& filename)
{
	std::string result = filename;
	if (filename.rfind("page-", 0) == 0)
	{
		// filename starts with "page-"
		size_t i;
		for (i = 5; i < filename.size() - 1 && isdigit(static_cast<unsigned char>(filename[i])); i++) {}
		result = filename.substr(0, i);
		result += iV_TEXNAME_TCSUFFIX;
	}
	return result;
}

// Prepares a texture page file: from the current graphics_overrides (if enabled), else from the regular path. Any thread.
static gfx_api::PreparedTexture prepareTexturePageHandleGraphicsOverrides(const gfx_api::TextureLoadEnvironment& env, const std::string& filename, gfx_api::texture_type textureType, int maxWidth, int maxHeight)
{
	// First, try to load from the current graphics_overrides (if enabled)
	std::string loadPath = WZ_CURRENT_GRAPHICS_OVERRIDES_PREFIX "/texpages/";
	loadPath += filename;
	gfx_api::PreparedTexture prepared = gfx_api::prepareTextureFromFile(env, loadPath, textureType, maxWidth, maxHeight, true);
	if (!prepared.valid())
	{
		// Try to load it from the regular path
		loadPath = "texpages/";
		loadPath += filename;
		prepared = gfx_api::prepareTextureFromFile(env, loadPath, textureType, maxWidth, maxHeight);
	}
	return prepared;
}

gfx_api::texture* loadTextureHandleGraphicsOverrides(const char *filename, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1)
{
	return gfx_api::createTextureFromPrepared(prepareTexturePageHandleGraphicsOverrides(gfx_api::TextureLoadEnvironment::capture(), filename, textureType, maxWidth, maxHeight));
}

namespace
{

// The file a texture page loads from: the image file (.png or .ktx2) and the search path entry it comes from
struct TexturePageSource
{
	std::string imageFile;
	std::string realDir;
	bool operator==(const TexturePageSource& other) const = default;
};

static optional<TexturePageSource> imageSource(const std::string& loadPath)
{
	const WzString imageFile = gfx_api::imageLoadFilenameFromInputFilename(WzString::fromUtf8(loadPath));
	if (!PHYSFS_exists(imageFile.toUtf8().c_str()))
	{
		return nullopt;
	}
	return TexturePageSource{imageFile.toUtf8(), WZ_PHYSFS_getRealDir_String(imageFile.toUtf8().c_str())};
}

// The file loadTextureHandleGraphicsOverrides() would read now, as far as the search path tells. Any thread.
static optional<TexturePageSource> currentTexturePageSource(const std::string& filename)
{
	if (auto source = imageSource(WZ_CURRENT_GRAPHICS_OVERRIDES_PREFIX "/texpages/" + filename))
	{
		return source;
	}
	return imageSource("texpages/" + filename);
}

struct PreparedTexturePage
{
	gfx_api::PreparedTexture texture;
	optional<TexturePageSource> source; // as it was before the file was read
};

// The active texture page prefetch (main thread only)
class TexturePagePrefetchState
{
public:
	explicit TexturePagePrefetchState(gfx_api::TextureLoadEnvironment env)
	: m_env(std::make_shared<const gfx_api::TextureLoadEnvironment>(std::move(env)))
	, m_jobs([](const PreparedTexturePage& prepared) { return preparedTextureBytes(prepared.texture); })
	{ }

	const gfx_api::TextureLoadEnvironment& environment() const { return *m_env; }
	uint64_t generation() const { return m_generation; }

	// Replaces the order of the pages not started yet
	void update(std::vector<TexturePageRequest> requests)
	{
		m_jobs.setPending(jobsFor(std::move(requests)));
	}

	// Adds pages after those waiting
	void add(std::vector<TexturePageRequest> requests)
	{
		m_jobs.addPending(jobsFor(std::move(requests)));
	}

	// True if this page load may take a prefetched page
	bool has(const std::string& filename, gfx_api::texture_type textureType, int maxWidth, int maxHeight) const
	{
		auto it = m_textureTypes.find(filename);
		return maxWidth == -1 && maxHeight == -1 && it != m_textureTypes.end() && it->second == textureType && m_jobs.contains(filename);
	}

private:
	using Jobs = wz::BackgroundPrefetch<std::string, PreparedTexturePage>;

	std::vector<std::pair<std::string, Jobs::Job>> jobsFor(std::vector<TexturePageRequest> requests)
	{
		std::vector<std::pair<std::string, Jobs::Job>> jobs;
		jobs.reserve(requests.size());
		for (auto& request : requests)
		{
			// Only the first load of a page that isn't loaded yet reads the file
			if (_NAME_TO_TEX_PAGE_MAP.count(request.filename) != 0)
			{
				continue;
			}
			m_textureTypes.emplace(request.filename, request.textureType); // a page already listed keeps its type
			if (m_textureTypes.at(request.filename) != request.textureType)
			{
				continue;
			}
			jobs.emplace_back(request.filename, [env = m_env, filename = request.filename, textureType = request.textureType]() {
				PreparedTexturePage prepared;
				prepared.source = currentTexturePageSource(filename);
				prepared.texture = prepareTexturePageHandleGraphicsOverrides(*env, filename, textureType, -1, -1);
				return prepared;
			});
		}
		return jobs;
	}

public:
	// The task preparing the page (started now if it wasn't). Only if has().
	std::shared_ptr<wz::BackgroundTask> task(const std::string& filename)
	{
		return m_jobs.task(filename);
	}

	// Takes the prepared page (waiting for it if needed) if it is what loading the page now would give. Only if has().
	optional<gfx_api::PreparedTexture> takeIfCurrent(const std::string& filename)
	{
		PreparedTexturePage prepared = m_jobs.take(filename);
		if (gfx_api::TextureLoadEnvironment::capture() != *m_env)
		{
			debug(LOG_TEXTURE, "Not using prefetched %s: the texture settings changed", filename.c_str());
			return nullopt;
		}
		if (prepared.source != currentTexturePageSource(filename))
		{
			debug(LOG_TEXTURE, "Not using prefetched %s: the file it was read from is no longer the one to load", filename.c_str());
			return nullopt;
		}
		return std::move(prepared.texture);
	}

private:
	static size_t preparedTextureBytes(const gfx_api::PreparedTexture& prepared)
	{
		size_t bytes = 0;
		for (const auto& level : prepared.levels)
		{
			bytes += level->data_size();
		}
		return bytes;
	}

	std::shared_ptr<const gfx_api::TextureLoadEnvironment> m_env;
	Jobs m_jobs;
	std::unordered_map<std::string, gfx_api::texture_type> m_textureTypes;
	uint64_t m_generation = ++lastGeneration;

	static uint64_t lastGeneration;
};

uint64_t TexturePagePrefetchState::lastGeneration = 0;

std::unique_ptr<TexturePagePrefetchState> activeTexturePagePrefetch;

optional<size_t> addLoadedTexturePage(gfx_api::texture *pTexture, const char *filename, gfx_api::texture_type textureType)
{
	if (!pTexture)
	{
		debug(LOG_ERROR, "Failed to load %s", filename);
		return nullopt;
	}

	size_t page = pie_AddTexPage(pTexture, filename, textureType);
	return optional<size_t>(page);
}

/** Retrieve the texture number for a given texture resource.
 *
 *  @note We keep textures in a separate data structure _TEX_PAGE apart from the
 *        normal resource system.
 *
 *  @param filename The filename of the texture page to search for.
 *  @param compression If we need to load it, should we use texture compression?
 *  @param maxWidth If we need to load it, should we limit the texture width? (Resizes and preserves the texture image's aspect ratio)
 *  @param maxHeight If we need to load it, should we limit the texture height? (Resizes and preserves the texture image's aspect ratio)
 *
 *  @return a non-negative index number for the texture, negative if no texture
 *          with the given filename could be found
 */
optional<size_t> loadTexturePageSync(const char *filename, gfx_api::texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	ASSERT(filename != nullptr, "filename must not be null");

	/* Have we already loaded this one then? */
	const auto it = _NAME_TO_TEX_PAGE_MAP.find(filename);
	if (it != _NAME_TO_TEX_PAGE_MAP.end())
	{
		return it->second;
	}

	if (activeTexturePagePrefetch)
	{
		if (activeTexturePagePrefetch->has(filename, textureType, maxWidth, maxHeight))
		{
			if (auto prepared = activeTexturePagePrefetch->takeIfCurrent(filename))
			{
				return addLoadedTexturePage(gfx_api::createTextureFromPrepared(std::move(prepared.value())), filename, textureType);
			}
		}
	}

	return addLoadedTexturePage(loadTextureHandleGraphicsOverrides(filename, textureType, maxWidth, maxHeight), filename, textureType);
}

} // namespace

optional<size_t> iV_GetTexture(const char *filename, gfx_api::texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	return loadTexturePageSync(filename, textureType, maxWidth, maxHeight);
}

LoadingTask<optional<size_t>> iV_GetTextureTask(
	ResourceLoadingController& controller,
	const char *filename,
	gfx_api::texture_type textureType,
	int maxWidth /*= -1*/,
	int maxHeight /*= -1*/)
{
	ASSERT(filename != nullptr, "filename must not be null");

	const auto it = _NAME_TO_TEX_PAGE_MAP.find(filename);
	if (it != _NAME_TO_TEX_PAGE_MAP.end())
	{
		co_return load_ok(optional<size_t>(it->second));
	}

	if (activeTexturePagePrefetch)
	{
		if (activeTexturePagePrefetch->has(filename, textureType, maxWidth, maxHeight))
		{
			const uint64_t generation = activeTexturePagePrefetch->generation();
			co_await controller.waitFor(activeTexturePagePrefetch->task(filename));
			// Check that nothing ended the prefetch, or took this page, while the coroutine waited
			if (activeTexturePagePrefetch && activeTexturePagePrefetch->generation() == generation && activeTexturePagePrefetch->has(filename, textureType, maxWidth, maxHeight))
			{
				if (auto prepared = activeTexturePagePrefetch->takeIfCurrent(filename))
				{
					optional<size_t> page = addLoadedTexturePage(gfx_api::createTextureFromPrepared(std::move(prepared.value())), filename, textureType);
					if (!page.has_value())
					{
						co_return load_fail();
					}
					co_await controller.yieldFrame();
					co_return load_ok(page);
				}
			}
		}
	}

	optional<size_t> page = loadTexturePageSync(filename, textureType, maxWidth, maxHeight);
	if (!page.has_value())
	{
		co_return load_fail();
	}

	co_await controller.yieldFrame();
	co_return load_ok(page);
}

bool replaceTexture(const WzString &oldfile, const WzString &newfile)
{
	// Load new one to replace it
	std::string tmpname = oldfile.toUtf8();
	// Have we already loaded this one?
	const auto it = _NAME_TO_TEX_PAGE_MAP.find(tmpname);
	if (it != _NAME_TO_TEX_PAGE_MAP.end())
	{
		gfx_api::context::get().debugStringMarker("Replacing texture");
		size_t page = it->second;
		gfx_api::texture_type existingTextureType = _TEX_PAGE[page].textureType;
		debug(LOG_TEXTURE, "Replacing texture %s with %s from index %zu (tex id %u)", it->first.c_str(), newfile.toUtf8().c_str(), page, _TEX_PAGE[page].id->id());
		gfx_api::texture *pTexture = loadTextureHandleGraphicsOverrides(newfile.toUtf8().c_str(), existingTextureType);
		if (pTexture)
		{
			tmpname = newfile.toUtf8();
			pie_AddTexPage(pTexture, tmpname.c_str(), existingTextureType, page);
			return true;
		}
	}
	debug(LOG_TEXTURE, "Nothing to replace - old (not found): %s, new (not used): %s", oldfile.toUtf8().c_str(), newfile.toUtf8().c_str());
	return false;
}

std::vector<std::pair<std::string, std::string>> getReplacedTextures()
{
	// Each replacement once: a later level whose models need the page under its original name loads it again
	// (the name went with the replaced page), and the scripts replace that one too.
	// A game loaded from a save only has the pages its level needs, so one page per replacement shows the same.
	std::vector<std::pair<std::string, std::string>> replaced;
	for (const iTexPage &tex : _TEX_PAGE)
	{
		if (!tex.originalFilename.empty() && tex.filename != tex.originalFilename)
		{
			std::pair<std::string, std::string> r(tex.originalFilename, tex.filename);
			if (std::find(replaced.begin(), replaced.end(), r) == replaced.end())
			{
				replaced.push_back(std::move(r));
			}
		}
	}
	return replaced;
}

void restoreReplacedTextures(const std::vector<std::pair<std::string, std::string>> &replaced)
{
	// Put back the replaced pages whose original isn't in the list (an in-process restore to before a replacement)
	for (size_t page = 0; page < _TEX_PAGE.size(); ++page)
	{
		const iTexPage &tex = _TEX_PAGE[page];
		if (tex.originalFilename.empty() || tex.filename == tex.originalFilename)
		{
			continue;
		}
		const bool listed = std::any_of(replaced.begin(), replaced.end(), [&tex](const std::pair<std::string, std::string> &r) {
			return r.first == tex.originalFilename;
		});
		if (!listed)
		{
			const std::string current = tex.filename;
			const std::string original = tex.originalFilename;
			if (!replaceTexture(WzString::fromUtf8(current), WzString::fromUtf8(original)))
			{
				debug(LOG_WARNING, "Could not put back texture %s (now %s)", original.c_str(), current.c_str());
			}
		}
	}
	for (const auto &r : replaced)
	{
		const std::string &original = r.first;
		const std::string &current = r.second;
		auto it = std::find_if(_TEX_PAGE.begin(), _TEX_PAGE.end(), [&original](const iTexPage &tex) {
			return tex.originalFilename == original;
		});
		if (it != _TEX_PAGE.end() && it->filename == current)
		{
			continue; // already
		}
		if (it == _TEX_PAGE.end())
		{
			// Not loaded (ex. a game without the GUI, which loads no model textures): nothing shows it
			debug(LOG_TEXTURE, "Texture %s isn't loaded: not replacing it with %s", original.c_str(), current.c_str());
			continue;
		}
		if (!replaceTexture(WzString::fromUtf8(it->filename), WzString::fromUtf8(current)))
		{
			debug(LOG_WARNING, "Could not replace texture %s with %s again (is the file missing?)", original.c_str(), current.c_str());
		}
	}
}

bool debugReloadTexturesFromDisk(const std::unordered_set<size_t>& texPages)
{
	std::string filename;
	for (auto page : texPages)
	{
		gfx_api::texture_type existingTextureType = _TEX_PAGE[page].textureType;
		filename = _TEX_PAGE[page].filename;
		debug(LOG_TEXTURE, "Reloading texture %s from index %zu", filename.c_str(), page);
		gfx_api::texture *pTexture = loadTextureHandleGraphicsOverrides(filename.c_str(), existingTextureType);
		if (!pTexture)
		{
			debug(LOG_INFO, "Failed to reload texture: %s", filename.c_str());
			continue;
		}
		pie_AddTexPage(pTexture, filename.c_str(), existingTextureType, page);
	}
	return true;
}

// The prefetch to add pages to: the active one, unless the texture settings changed since it started
static TexturePagePrefetchState& currentTexturePagePrefetch()
{
	auto env = gfx_api::TextureLoadEnvironment::capture();
	if (activeTexturePagePrefetch && activeTexturePagePrefetch->environment() != env)
	{
		debug(LOG_TEXTURE, "The texture settings changed: restarting the texture page prefetch");
		activeTexturePagePrefetch.reset();
	}
	if (!activeTexturePagePrefetch)
	{
		activeTexturePagePrefetch = std::make_unique<TexturePagePrefetchState>(std::move(env));
	}
	return *activeTexturePagePrefetch;
}

void iV_PrefetchTexturePages(std::vector<TexturePageRequest> inLoadOrder)
{
	currentTexturePagePrefetch().update(std::move(inLoadOrder));
}

void iV_PrefetchMoreTexturePages(std::vector<TexturePageRequest> pages)
{
	if (pages.empty())
	{
		return;
	}
	currentTexturePagePrefetch().add(std::move(pages));
}

void iV_EndTexturePagePrefetch()
{
	// Unfinished jobs finish in the background, and their results are dropped
	activeTexturePagePrefetch.reset();
}

void pie_TexShutDown()
{
	activeTexturePagePrefetch.reset();
	// TODO, lazy deletions for faster loading of next level
	debug(LOG_TEXTURE, "Cleaning out %u textures", static_cast<unsigned>(_TEX_PAGE.size()));
	_TEX_PAGE.clear();
	_NAME_TO_TEX_PAGE_MAP.clear();
}

void pie_TexInit()
{
	debug(LOG_TEXTURE, "pie_TexInit successful");
}

void iV_unloadImage(iV_Image *image)
{
	if (image)
	{
		image->clear();
	}
	else
	{
		debug(LOG_ERROR, "Tried to free invalid image!");
	}
}

gfx_api::pixel_format iV_getPixelFormat(const iV_Image *image)
{
	switch (image->channels())
	{
	case 1:
		return gfx_api::pixel_format::FORMAT_R8_UNORM;
	case 2:
		return gfx_api::pixel_format::FORMAT_RG8_UNORM;
	case 3:
		return gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8;
	case 4:
		return gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	default:
		debug(LOG_FATAL, "iV_getPixelFormat: Unsupported image channels: %u", image->channels());
		return gfx_api::pixel_format::invalid;
	}
}
