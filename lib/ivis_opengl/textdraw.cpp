/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
#include "lib/framework/file.h"
#include <stdlib.h>
#include <string.h>
#include "lib/framework/string_ext.h"
#include "lib/framework/geometry.h"
#include "lib/ivis_opengl/pietypes.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/textdraw.h"
#include "lib/ivis_opengl/bitimage.h"
#include "src/multiplay.h"
#include <algorithm>
#include <numeric>
#include <array>
#include <physfs.h>
#include "lib/framework/physfs_ext.h"
#include <LaunchInfo.h>

#define ASCII_SPACE			(32)
#define ASCII_NEWLINE			('@')
#define ASCII_COLOURMODE		('#')

// Contains the font color in the following order: red, green, blue, alpha
static float font_colour[4] = {1.f, 1.f, 1.f, 1.f};

#include "hb.h"
#include "hb-ft.h"
#include "ft2build.h"
#if defined(FT_MULTIPLE_MASTERS_H)
#include FT_MULTIPLE_MASTERS_H
#endif
#include FT_GLYPH_H
#if defined(FT_LCD_FILTER_H)
#include FT_LCD_FILTER_H
#endif
#include <unordered_map>
#include <memory>
#include <limits>
#include <climits>

#if defined(HB_VERSION_ATLEAST) && HB_VERSION_ATLEAST(1,0,5)
//	#define WZ_FT_LOAD_FLAGS (FT_LOAD_DEFAULT | FT_LOAD_TARGET_LCD) // Needs further testing on low-DPI displays
	#define WZ_FT_LOAD_FLAGS (FT_LOAD_NO_HINTING | FT_LOAD_TARGET_LCD)
#else
	// Without `hb_ft_font_set_load_flags` (which requires Harfbuzz 1.0.5+),
	// must default FreeType to the same flags that Harfbuzz internally uses
	// (by default hb loads fonts without hinting)
	#define WZ_FT_LOAD_FLAGS FT_LOAD_NO_HINTING
#endif
#define WZ_FT_RENDER_MODE FT_RENDER_MODE_LCD

#if defined(WZ_FRIBIDI_ENABLED)
# include "fribidi.h"
# define USE_NEW_FRIBIDI_API (FRIBIDI_MAJOR_VERSION >= 1)
#endif // defined(WZ_FRIBIDI_ENABLED)

#include <LRUCache11/LRUCache11.hpp>

float _horizScaleFactor = 1.0f;
float _vertScaleFactor = 1.0f;

// Changes whenever a font's faces are recreated (cached WzText renders of that font are then stale)
static uint32_t fontGeneration[font_count] = {};
static uint32_t lastFontGeneration = 0;

/***************************************************************************
 *
 *	Internal classes
 *
 ***************************************************************************/

namespace HBFeature
{
	const hb_tag_t KernTag = HB_TAG('k', 'e', 'r', 'n'); // kerning operations
	const hb_tag_t LigaTag = HB_TAG('l', 'i', 'g', 'a'); // standard ligature substitution
	const hb_tag_t CligTag = HB_TAG('c', 'l', 'i', 'g'); // contextual ligature substitution

	static hb_feature_t LigatureOn = { LigaTag, 1, 0, std::numeric_limits<unsigned int>::max() };
	static hb_feature_t KerningOn = { KernTag, 1, 0, std::numeric_limits<unsigned int>::max() };
	static hb_feature_t CligOn = { CligTag, 1, 0, std::numeric_limits<unsigned int>::max() };
}

struct RasterizedGlyph
{
	std::unique_ptr<unsigned char[]> buffer;
	uint32_t pitch;
	uint32_t width;
	uint32_t height;
	int32_t bearing_x;
	int32_t bearing_y;
};

struct GlyphMetrics
{
	uint32_t width;
	uint32_t height;
	int32_t bearing_x;
	int32_t bearing_y;
};

static bool bLoadedTextSystem = false;
static std::unordered_map<std::string, std::shared_ptr<std::vector<char>>> m_loadedFontDataCache;

static std::shared_ptr<std::vector<char>> loadFontData(const std::string &fileName)
{
	auto it = m_loadedFontDataCache.find(fileName);
	if (it == m_loadedFontDataCache.end())
	{
		auto loadedFontDataPtr = std::make_shared<std::vector<char>>();
		debug(LOG_WZ, "Loading font data: %s", fileName.c_str());
		if (!loadFileToBufferVector(fileName.c_str(), *loadedFontDataPtr, true, false))
		{
			debug(LOG_WZ, "Failed to load font file: %s", fileName.c_str());
			return nullptr;
		}
		auto result = m_loadedFontDataCache.insert({fileName, loadedFontDataPtr});
		it = result.first;
	}
	return it->second;
}

static void clearFontDataCache()
{
	m_loadedFontDataCache.clear();
}

static const char* FallbackGetFTErrorStr(FT_Error error_code)
{
	#undef FTERRORS_H_
	#undef __FTERRORS_H__ // for older FreeType headers
#if defined(FT_CONFIG_OPTION_USE_MODULE_ERRORS)
	#define FT_ERROR_START_LIST     switch ( FT_ERROR_BASE(error_code) ) {
#else
	#define FT_ERROR_START_LIST     switch ( error_code ) {
#endif
	#define FT_ERRORDEF( e, v, s )    case v: return s;
	#define FT_ERROR_END_LIST       default: return nullptr; }
	#include FT_ERRORS_H
	return nullptr; // silence warnings
}

static const char* WZGetFTErrorStr(FT_Error error)
{
#if (FREETYPE_MAJOR > 2 || (FREETYPE_MAJOR == 2 && (FREETYPE_MINOR > 10 || (FREETYPE_MINOR == 10 && FREETYPE_PATCH >= 1) ))) // FreeType 2.10.1+ needed for FT_Error_String
	const char* pFtErrorStr = FT_Error_String(error); // FT_Error_String only returns a value if FreeType is compiled with the appropriate option(s)
	if (pFtErrorStr != nullptr)
	{
		return pFtErrorStr;
	}
#endif
	const char* pFTErrorStrFallback = FallbackGetFTErrorStr(error);
	return pFTErrorStrFallback;
}

struct FTFace
{
	FTFace(FT_Library &lib, const std::string &fileName, int32_t charSize, uint32_t horizDPI, uint32_t vertDPI, optional<uint16_t> fontWeight = nullopt)
	{
		pFileData = loadFontData(fileName);
		if (!pFileData)
		{
			throw std::runtime_error(astringf("Failed to load font file: %s", fileName.c_str()));
		}
#if SIZE_MAX > LONG_MAX
		if (pFileData->size() > static_cast<size_t>(std::numeric_limits<FT_Long>::max()))
		{
			throw std::runtime_error(astringf("Font file size (%zu) is too big: %s", pFileData->size(), fileName.c_str()));
		}
#endif
		FT_Error error = FT_New_Memory_Face(lib, (const FT_Byte*)pFileData->data(), static_cast<FT_Long>(pFileData->size()), 0, &m_face);
		if (error == FT_Err_Unknown_File_Format)
		{
			throw std::runtime_error(astringf("Unknown font file format for %s", fileName.c_str()));
		}
		else if (error != FT_Err_Ok)
		{
			const char* pFtErrorStr = WZGetFTErrorStr(error);
			if (pFtErrorStr != nullptr)
			{
				throw std::runtime_error(astringf("Failed to load font file %s, with error: %s", fileName.c_str(), pFtErrorStr));
			}
			throw std::runtime_error(astringf("Failed to load font file %s, with error: %d", fileName.c_str(), static_cast<int>(error)));
		}
		error = FT_Set_Char_Size(m_face, 0, charSize, horizDPI, vertDPI);
		if (error != FT_Err_Ok)
		{
			throw std::runtime_error("Could not set character size");
		}
#if defined(FT_HAS_MULTIPLE_MASTERS) && (FREETYPE_MAJOR > 2 || (FREETYPE_MAJOR == 2 && (FREETYPE_MINOR >= 7))) // FreeType 2.7+ needed for FT_Get_Var_Design_Coordinates
		if (fontWeight.has_value() && FT_HAS_MULTIPLE_MASTERS(m_face))
		{
			FT_MM_Var *amaster;
			error = FT_Get_MM_Var(m_face, &amaster);
			if (error == FT_Err_Ok)
			{
				// find the "weight"-tagged axis
				optional<FT_UInt> weight_axis_idx;
				auto widthTag = FT_MAKE_TAG('w','g','h','t');
				for (FT_UInt i = 0; i < amaster->num_axis; ++i)
				{
					if (amaster->axis[i].tag == widthTag && !weight_axis_idx.has_value())
					{
						weight_axis_idx = i;
					}
				}
				if (weight_axis_idx.has_value())
				{
					std::vector<FT_Fixed> variations(amaster->num_axis, 0);
					error = FT_Get_Var_Design_Coordinates(m_face, amaster->num_axis, variations.data());
					if (error == FT_Err_Ok)
					{
						// set the desired font weight
						variations[weight_axis_idx.value()] = static_cast<FT_Fixed>(fontWeight.value()) << 16;
						error = FT_Set_Var_Design_Coordinates(m_face, amaster->num_axis, variations.data());
						if (error != FT_Err_Ok)
						{
							debug(LOG_WZ, "Failed to set the font weight axis (%d): %s", (int)error, fileName.c_str());
						}
					}
					else
					{
						debug(LOG_WZ, "FT_Get_Var_Design_Coordinates failed (%d): %s", (int)error, fileName.c_str());
					}
				}
				else
				{
					debug(LOG_WZ, "Font has multiple masters, but unable to find 'weight' axis: %s", fileName.c_str());
				}

#if (FREETYPE_MAJOR > 2 || (FREETYPE_MAJOR == 2 && (FREETYPE_MINOR >= 9)))
				FT_Done_MM_Var(lib, amaster);
#else
				// FreeType < 2.9 lacks FT_Done_MM_Var - docs say to call `free` on the data structure
				free(amaster);
#endif
				amaster = nullptr;
			}
			else
			{
				debug(LOG_WZ, "Font claims to have multiple masters, but FT_Get_MM_Var failed (%d): %s", (int)error, fileName.c_str());
			}
		}
#else
		if (fontWeight.has_value())
		{
			debug(LOG_WARNING, "FreeType does not appear to have multiple masters support - using font weight axis modifications will fail. Try upgrading FreeType");
		}
#endif
		m_font = hb_ft_font_create(m_face, nullptr);
#if defined(HB_VERSION_ATLEAST) && HB_VERSION_ATLEAST(1,0,5)
		hb_ft_font_set_load_flags(m_font, WZ_FT_LOAD_FLAGS);
#endif
	}

	~FTFace()
	{
		hb_font_destroy(m_font);
		FT_Done_Face(m_face);
	}

	uint32_t getGlyphWidth(uint32_t codePoint)
	{
		FT_Error error = FT_Load_Glyph(m_face,
			codePoint, // the glyph_index in the font file
			WZ_FT_LOAD_FLAGS
		);
		ASSERT(error == FT_Err_Ok, "Unable to load glyph for %u", codePoint);
		return m_face->glyph->metrics.width;
	}

	FT_Glyph getGlyph(uint32_t codePoint)
	{
		FT_Error error = FT_Load_Glyph(m_face,
			codePoint, // the glyph_index in the font file
			WZ_FT_LOAD_FLAGS
		);
		ASSERT_OR_RETURN(nullptr, error == FT_Err_Ok, "Unable to load glyph %u", codePoint);

		FT_Glyph result;
		error = FT_Get_Glyph(m_face->glyph, &result);
		ASSERT_OR_RETURN(nullptr, error == FT_Err_Ok, "Unable to get glyph %u from slot", codePoint);

		return result;
	}

	operator FT_Face()
	{
		return m_face;
	}

	FT_Face &face() { return m_face; }

	hb_font_t *m_font;
	int32_t letterSpacing = 0; // added after each glyph that advances, except the last (in 26.6 fixed-point pixels)
	std::shared_ptr<std::vector<char>> pFileData;

private:
	FT_Face m_face;
};

static FTFace &getFTFace(iV_fonts FontID, hb_script_t script); // forward-declare

struct FTlib
{
	FTlib()
	{
		FT_Init_FreeType(&lib);
#if defined(FT_LCD_FILTER_H)
		FT_Error error = FT_Library_SetLcdFilter(lib, FT_LCD_FILTER_DEFAULT);
		if (error == 0)
		{
			debug(LOG_WZ, "Enabled FT_LCD_FILTER_DEFAULT");
		}
		else
		{
			const char* pFtErrorStr = WZGetFTErrorStr(error);
			debug(LOG_WZ, "Could not enable FT_LCD_FILTER_DEFAULT: %s", (pFtErrorStr) ? pFtErrorStr : "unknown");
		}
#endif
	}

	~FTlib()
	{
		FT_Done_FreeType(lib);
	}

	FT_Library lib;
};

struct FTGlyphCacheKey
{
	FTFace* face;
	uint32_t codepoint;

	FTGlyphCacheKey(FTFace& face, uint32_t codepoint)
	: face(&face), codepoint(codepoint)
	{ }

	bool operator==(const FTGlyphCacheKey& other) const
	{
		return face == other.face && codepoint == other.codepoint;
	}
};

namespace std {

	template <>
	struct hash<FTGlyphCacheKey>
	{
		std::size_t operator()(const FTGlyphCacheKey& k) const
		{
			return std::hash<FTFace*>()(k.face)
				 ^ (std::hash<int>()(k.codepoint) << 1);
		}
	};

}

struct FTCache
{
	FTCache()
	: m_glyphCache(256, 16)
	{ }

	RasterizedGlyph get(FTFace& face, uint32_t codePoint, Vector2i subpixeloffset64)
	{
		FT_Glyph glyph = getGlyph(face, codePoint);
		ASSERT_OR_RETURN({}, glyph != nullptr, "Failed to get glyph: %" PRIu32, codePoint);

		FT_Vector delta;
		delta.x = subpixeloffset64.x;
		delta.y = subpixeloffset64.y;

		FT_Error error = FT_Glyph_To_Bitmap(&glyph, WZ_FT_RENDER_MODE, &delta, 0);
		ASSERT_OR_RETURN({}, error == FT_Err_Ok, "Failed to render glyph: %" PRIu32, codePoint);
		// After this point, glyph is actually a new FT_BitmapGlyph (which must be released when done)

		FT_BitmapGlyph glyph_bitmap = (FT_BitmapGlyph)glyph;
		FT_Bitmap ftBitmap = glyph_bitmap->bitmap;

		RasterizedGlyph g;
		g.buffer.reset(new unsigned char[ftBitmap.pitch * ftBitmap.rows]);
		if (ftBitmap.buffer != nullptr)
		{
			memcpy(g.buffer.get(), ftBitmap.buffer, ftBitmap.pitch * ftBitmap.rows);
		}
		else
		{
			ASSERT(ftBitmap.pitch == 0 || ftBitmap.rows == 0, "Glyph buffer missing (%d and %d)", ftBitmap.pitch, ftBitmap.rows);
		}
		g.width = ftBitmap.width / 3;
		g.height = ftBitmap.rows;
		g.bearing_x = glyph_bitmap->left;
		g.bearing_y = glyph_bitmap->top;
		g.pitch = ftBitmap.pitch;

		FT_Done_Glyph(glyph);
		return g;
	}

	GlyphMetrics getGlyphMetrics(FTFace& face, uint32_t codePoint, Vector2i subpixeloffset64)
	{
		FT_Glyph glyph = getGlyph(face, codePoint);
		ASSERT_OR_RETURN({}, glyph != nullptr, "Failed to get glyph: %" PRIu32, codePoint);

		FT_Vector delta;
		delta.x = subpixeloffset64.x;
		delta.y = subpixeloffset64.y;

		// FUTURE FIXME: Surely there is a better way of getting the metrics we need? ....
		FT_Error error = FT_Glyph_To_Bitmap(&glyph, WZ_FT_RENDER_MODE, &delta, 0);
		ASSERT_OR_RETURN({}, error == FT_Err_Ok, "Failed to render glyph: %" PRIu32, codePoint);
		// After this point, glyph is actually a new FT_BitmapGlyph (which must be released when done)

		FT_BitmapGlyph glyph_bitmap = (FT_BitmapGlyph)glyph;
		FT_Bitmap ftBitmap = glyph_bitmap->bitmap;

		GlyphMetrics result {
			ftBitmap.width / 3,
			ftBitmap.rows,
			glyph_bitmap->left, glyph_bitmap->top
		};

		FT_Done_Glyph(glyph);

		return result;
	}

public:
	void clear()
	{
		m_glyphCache.clear();
	}

private:
	// The glyph is owned by the cache - if transforms are needed, the caller should use FT_Glyph_Copy to make a copy and modify the copy!
	FT_Glyph getGlyph(FTFace& face, uint32_t codepoint)
	{
		FT_Glyph glyph = nullptr;
		WZOwnedFTGlyph *pCachedGlyph = m_glyphCache.tryGetPt(FTGlyphCacheKey(face, codepoint));
		if (pCachedGlyph)
		{
			glyph = pCachedGlyph->glyph;
		}
		if (!glyph)
		{
			// not cached - load fresh
			glyph = face.getGlyph(codepoint);
			if (glyph)
			{
				// cache it
				m_glyphCache.insert(FTGlyphCacheKey(face, codepoint), WZOwnedFTGlyph(glyph));
			}
		}
		return glyph;
	}

private:
	struct WZOwnedFTGlyph
	{
		WZOwnedFTGlyph(FT_Glyph glyph)
		: glyph(glyph)
		{ }
		~WZOwnedFTGlyph() { if (glyph) { FT_Done_Glyph(glyph); } }

		// Prevent copies
		WZOwnedFTGlyph(const WZOwnedFTGlyph&) = delete;
		void operator=(const WZOwnedFTGlyph&) = delete;

		// Allow move semantics
		WZOwnedFTGlyph& operator=(WZOwnedFTGlyph&& other)
		{
			if (this != &other)
			{
				glyph = other.glyph;

				// Reset other
				other.glyph = nullptr;
			}
			return *this;
		}

		WZOwnedFTGlyph(WZOwnedFTGlyph&& other)
		{
			*this = std::move(other);
		}

	public:
		FT_Glyph glyph;
	};

	lru11::Cache<FTGlyphCacheKey, WZOwnedFTGlyph> m_glyphCache;
};

static FTCache* glyphCache = nullptr;

struct TextRun
{
	int startOffset;
	int endOffset;
	hb_script_t script;
	hb_direction_t direction;
	hb_language_t language;
	FTFace* fontFace;

	unsigned int glyphCount;
	// Point into the shaper's shared HarfBuzz buffer, and so are only valid until the next run is
	// shaped. Not owned here.
	hb_glyph_info_t* glyphInfos = nullptr;
	hb_glyph_position_t* glyphPositions = nullptr;
	const uint32_t* codePoints = nullptr;

public:

	TextRun(const uint32_t* codePoints, int startOffset, int endOffset, hb_script_t script, hb_direction_t direction, hb_language_t language, FTFace& face)
	: startOffset(startOffset), endOffset(endOffset), script(script), direction(direction), language(language), fontFace(&face), codePoints(codePoints)
	{ }

public:
	// Prevent copies
	TextRun(const TextRun&) = delete;
	void operator=(const TextRun&) = delete;

	// Allow move semantics
	TextRun& operator=(TextRun&& other)
	{
		if (this != &other)
		{
			// Get the other data
			startOffset = other.startOffset;
			endOffset = other.endOffset;
			script = other.script;
			direction = other.direction;
			language = other.language;
			fontFace = other.fontFace;

			glyphCount = other.glyphCount;
			glyphInfos = other.glyphInfos;
			glyphPositions = other.glyphPositions;
			codePoints = other.codePoints;

			// Reset other's pointer types
			other.glyphInfos = nullptr;
			other.glyphPositions = nullptr;
		}
		return *this;
	}

	TextRun(TextRun&& other)
	{
		*this = std::move(other);
	}
};

struct TextLayoutMetrics
{
	TextLayoutMetrics(uint32_t _width, uint32_t _height) : width(_width), height(_height) { }
	TextLayoutMetrics() : width(0), height(0) { }
	uint32_t width;
	uint32_t height;
};

struct RenderedText
{
	RenderedText(std::unique_ptr<iV_Image> &&_bitmap, int32_t _offset_x, int32_t _offset_y)
	: bitmap(std::move(_bitmap)), offset_x(_offset_x), offset_y(_offset_y)
	{ }

	RenderedText() : bitmap(nullptr), offset_x(0), offset_y(0)
	{ }

	std::unique_ptr<iV_Image> bitmap;
	int32_t offset_x;
	int32_t offset_y;
};

struct DrawTextResult
{
	DrawTextResult(RenderedText &&_text, TextLayoutMetrics _layoutMetrics) : text(std::move(_text)), layoutMetrics(_layoutMetrics)
	{ }

	DrawTextResult()
	{ }

	RenderedText text;
	TextLayoutMetrics layoutMetrics;
};

// Note:
// Technically glyph antialiasing is dependent of text rotation.
// Rotated text needs to set transform inside freetype2.
// However there is few rotated text in wz2100 and it's likely to make
// only minimal visual difference.
struct TextShaper
{
	struct HarfbuzzPosition
	{
		hb_codepoint_t codepoint;
		uint32_t cluster;
		Vector2i penPosition;
		FTFace& face;

		HarfbuzzPosition(hb_codepoint_t c, uint32_t cl, Vector2i &&p, FTFace& f) : codepoint(c), cluster(cl), penPosition(p), face(f) {}
		int32_t advance = 0;   ///< how far the pen moves for it
	};

	struct ShapingResult
	{
		std::vector<HarfbuzzPosition> glyphes;
		int32_t x_advance = 0;
		int32_t y_advance = 0;
	};

	// One buffer reused for every run of every shape. HarfBuzz recommends this over creating and
	// destroying a buffer per run. Shaping a run resets it, so a run's glyph arrays must be consumed
	// before the next run is shaped.
	hb_buffer_t* m_hbBuffer = nullptr;

	TextShaper()
	{
		m_hbBuffer = hb_buffer_create();
	}

	~TextShaper()
	{
		if (m_hbBuffer)
		{
			hb_buffer_destroy(m_hbBuffer);
			m_hbBuffer = nullptr;
		}
	}

	// Returns the maximum text run length (in WzString characters) that fits within a max width (supplied *IN PIXELS*)
	uint32_t getTextMaxLenForWidth(const WzString& text, iV_fonts fontID, uint32_t maxWidthInPixels, bool rightToLeft)
	{
		std::vector<uint32_t> codePoints = text.toUtf32();
		auto shapingResult = shapeText(codePoints, fontID);

		if (shapingResult.glyphes.empty())
		{
			return 0;
		}

		int32_t min_x = std::numeric_limits<int32_t>::max();
		int32_t max_x = std::numeric_limits<int32_t>::min();
		int32_t min_y = std::numeric_limits<int32_t>::max();
		int32_t max_y = std::numeric_limits<int32_t>::min();

		size_t glyphIdx = (!rightToLeft) ? 0 : shapingResult.glyphes.size();
		size_t glyphIdxEnd = (!rightToLeft) ? shapingResult.glyphes.size() : 0;
		while (glyphIdx != glyphIdxEnd)
		{
			if (rightToLeft) { --glyphIdx; }

			auto& g = shapingResult.glyphes[glyphIdx];
			GlyphMetrics glyph = glyphCache->getGlyphMetrics(g.face, g.codepoint, g.penPosition % 64);
			int32_t x0 = g.penPosition.x / 64 + glyph.bearing_x;
			int32_t y0 = g.penPosition.y / 64 - glyph.bearing_y;

			min_x = std::min(x0, min_x);
			max_x = std::max(static_cast<int32_t>(x0 + glyph.width), max_x);
			min_y = std::min(y0, min_y);
			max_y = std::max(static_cast<int32_t>(y0 + glyph.height), max_y);

			uint32_t texture_width = max_x - min_x + 1;
			if (texture_width > maxWidthInPixels)
			{
				break;
			}

			if (!rightToLeft) { ++glyphIdx; }
		}

		if (glyphIdx < shapingResult.glyphes.size())
		{
			if (glyphIdx == 0)
			{
				if (!rightToLeft)
				{
					uint32_t texture_width = max_x - min_x + 1;
					if (texture_width > maxWidthInPixels) // first glyph doesn't even fit
					{
						return 0;
					}
				}
				else
				{
					// whole thing fits
					return text.length();
				}
			}

			// must truncate to fit
			// we have a cluster index which does not fit, which is an index into the codepoints
			auto truncatedCluster = shapingResult.glyphes[glyphIdx].cluster;
			return truncatedCluster;
		}

		return text.length();
	}

	// Returns the text width and height *IN PIXELS*
	TextLayoutMetrics getTextMetrics(const WzString& text, iV_fonts fontID)
	{
		const ShapingResult& shapingResult = shapeText(text, fontID);

		if (shapingResult.glyphes.empty())
		{
			return TextLayoutMetrics(shapingResult.x_advance / 64, shapingResult.y_advance / 64);
		}

		int32_t min_x;
		int32_t max_x;
		int32_t min_y;
		int32_t max_y;

		std::tie(min_x, max_x, min_y, max_y) = std::accumulate(shapingResult.glyphes.begin(), shapingResult.glyphes.end(), std::make_tuple(1000, -1000, 1000, -1000),
			[] (const std::tuple<int32_t, int32_t, int32_t, int32_t> &bounds, const HarfbuzzPosition &g) {
			GlyphMetrics glyph = glyphCache->getGlyphMetrics(g.face, g.codepoint, g.penPosition % 64);
			int32_t x0 = g.penPosition.x / 64 + glyph.bearing_x;
			int32_t y0 = g.penPosition.y / 64 - glyph.bearing_y;
			return std::make_tuple(
				std::min(x0, std::get<0>(bounds)),
				std::max(static_cast<int32_t>(x0 + glyph.width), std::get<1>(bounds)),
				std::min(y0, std::get<2>(bounds)),
				std::max(static_cast<int32_t>(y0 + glyph.height), std::get<3>(bounds))
				);
			});

		const uint32_t texture_width = max_x - min_x + 1;
		const uint32_t texture_height = max_y - min_y + 1;
		const uint32_t x_advance = (shapingResult.x_advance / 64);
		const uint32_t y_advance = (shapingResult.y_advance / 64);

		// return the maximum of the x_advance / y_advance (converted from harfbuzz units) and the texture dimensions
		return TextLayoutMetrics(std::max(texture_width, x_advance), std::max(texture_height, y_advance));
	}

#if defined(WZ_FRIBIDI_ENABLED)
	FriBidiParType getBaseDirection()
	{
		std::string language = getLanguage();

		if (language == "ar_SA")
		{
			return HB_DIRECTION_RTL;
		}
		else
		{
			return HB_DIRECTION_LTR;
		}
	}
#endif

	// Draws the text and returns the text buffer, width and height, etc *IN PIXELS*
	DrawTextResult drawText(const WzString& text, iV_fonts fontID)
	{
		return drawShapedText(shapeText(text, fontID), text);
	}

	// Draws what was shaped (`text` names it in errors)
	DrawTextResult drawShapedText(const ShapingResult &shapingResult, const WzString& text)
	{
		if (shapingResult.glyphes.empty())
		{
			return DrawTextResult(RenderedText(), TextLayoutMetrics(shapingResult.x_advance / 64, shapingResult.y_advance / 64));
		}

		int32_t min_x = 1000;
		int32_t max_x = -1000;
		int32_t min_y = 1000;
		int32_t max_y = -1000;

		// build glyphes
		struct glyphRaster
		{
			std::unique_ptr<unsigned char[]> buffer;
			Vector2i pixelPosition;
			Vector2i size;
			uint32_t pitch;

			glyphRaster(std::unique_ptr<unsigned char[]> &&b, Vector2i &&p, Vector2i &&s, uint32_t _pitch)
				: buffer(std::move(b)), pixelPosition(p), size(s), pitch(_pitch) {}
		};

		std::vector<glyphRaster> glyphs;
		std::transform(shapingResult.glyphes.begin(), shapingResult.glyphes.end(), std::back_inserter(glyphs),
			[&] (const HarfbuzzPosition &g) {
			RasterizedGlyph glyph = glyphCache->get(g.face, g.codepoint, g.penPosition % 64);
			int32_t x0 = g.penPosition.x / 64 + glyph.bearing_x;
			int32_t y0 = g.penPosition.y / 64 - glyph.bearing_y;
			min_x = std::min(x0, min_x);
			max_x = std::max(static_cast<int32_t>(x0 + glyph.width), max_x);
			min_y = std::min(y0, min_y);
			max_y = std::max(static_cast<int32_t>(y0 + glyph.height), max_y);
			return glyphRaster(std::move(glyph.buffer), Vector2i(x0, y0), Vector2i(glyph.width, glyph.height), glyph.pitch);
			});

		const uint32_t texture_width = max_x - min_x + 1;
		const uint32_t texture_height = max_y - min_y + 1;
		const uint32_t x_advance = (shapingResult.x_advance / 64);
		const uint32_t y_advance = (shapingResult.y_advance / 64);

		if (texture_width == 0 || texture_height == 0)
		{
			return DrawTextResult(RenderedText(), TextLayoutMetrics(x_advance, y_advance));
		}

		std::unique_ptr<iV_Image> stringBitmap(new iV_Image());
		stringBitmap->allocate(texture_width, texture_height, 4, true);
		unsigned char* stringTexture = stringBitmap->bmp_w();
		const size_t stringTextureSize = stringBitmap->data_size();

		// TODO: Someone should document this piece.
		size_t glyphNum = 0;
		std::for_each(glyphs.begin(), glyphs.end(),
			[&](const glyphRaster &g)
			{
				const auto glyphBufferSize = g.pitch * g.size.y;
				for (int i = 0; i < g.size.y; ++i)
				{
					uint32_t i0 = g.pixelPosition.y - min_y;
					for (int j = 0; j < g.size.x; ++j)
					{
						uint32_t j0 = g.pixelPosition.x - min_x;
						const auto srcBufferPos = i * g.pitch + 3 * j;
						ASSERT(srcBufferPos + 2 < glyphBufferSize, "Invalid source (%" PRIu32" / %" PRIu32") reading glyph %zu for string \"%s\"; (%d, %d, %d, %d, %" PRIu32 ", %d, %d, %d, %" PRIu32 ", %" PRIu32 ")", srcBufferPos, glyphBufferSize, glyphNum, text.toUtf8().c_str(), i, g.size.y, g.pixelPosition.y, min_y, i0, j, g.pixelPosition.x, min_x, j0, g.pitch);
						uint8_t const *src = &g.buffer[srcBufferPos];
						const auto stringTexturePos = 4 * ((i0 + i) * texture_width + j + j0);
						ASSERT(stringTexturePos + 3 < stringTextureSize, "Invalid destination (%" PRIu32" / %zu) writing glyph %zu for string \"%s\"; (%d, %d, %d, %d, %" PRIu32 ", %d, %d, %d, %" PRIu32 ", %" PRIu32 ")", stringTexturePos, stringTextureSize, glyphNum, text.toUtf8().c_str(), i, g.size.y, g.pixelPosition.y, min_y, i0, j, g.pixelPosition.x, min_x, j0, texture_width);
						uint8_t *dst = &stringTexture[stringTexturePos];
						dst[0] = std::min(dst[0] + src[0], 255);
						dst[1] = std::min(dst[1] + src[1], 255);
						dst[2] = std::min(dst[2] + src[2], 255);
						dst[3] = std::min(dst[3] + ((src[0] * 77 + src[1] * 150 + src[2] * 29) >> 8), 255);
					}
				}
				++glyphNum;
			});

		return DrawTextResult(
				RenderedText(std::move(stringBitmap), min_x, min_y),
				TextLayoutMetrics(std::max(texture_width, x_advance), std::max(texture_height, y_advance))
		);
	}

	struct TextFit
	{
		bool truncated = false;
		size_t shownLength = 0;
		int32_t naturalWidth = 0;   // (in pixels)
		bool keptWhole = false;     // (no wider than an ellipsis, so it isn't cut at any width)
		// Widths (in pixels) from fromWidth up to, not including, belowWidth cut it in the same place
		int32_t fromWidth = 0;
		int32_t belowWidth = std::numeric_limits<int32_t>::max();
	};

	// Shapes `codePoints` to fit `maxWidth` (in pixels, 0 or less for no limit): all of them,
	// or the longest start (in reading order, ending on a cluster) that fits with an ellipsis after it.
	// `codePoints` becomes what's shaped.
	ShapingResult shapeToFit(std::vector<uint32_t> &codePoints, iV_fonts fontID, int32_t maxWidth, TextFit &fit)
	{
		const uint32_t ELLIPSIS = 0x2026;
		fit = TextFit();
		ShapingResult whole = shapeText(codePoints, fontID);
		fit.shownLength = codePoints.size();
		fit.naturalWidth = whole.x_advance / 64;
		// (widths compare in whole pixels, as a text's width is measured)
		if (maxWidth <= 0 || whole.x_advance / 64 <= maxWidth)
		{
			return whole;
		}
		const int64_t ellipsisAdvance = shapeText(std::vector<uint32_t>{ELLIPSIS}, fontID).x_advance;
		// A text no wider than an ellipsis stays whole (cutting it wouldn't make it narrower)
		if (ellipsisAdvance / 64 >= whole.x_advance / 64)
		{
			fit.keptWhole = true;
			return whole;
		}
		fit.truncated = true;

		// Each cluster's advance, in reading order (a width doesn't depend on the glyphs' visual order)
		const size_t length = codePoints.size();
		std::vector<int64_t> advances(length, 0);
		std::vector<bool> starts(length + 1, false);
		for (const HarfbuzzPosition &g : whole.glyphes)
		{
			if (g.cluster < length)
			{
				advances[g.cluster] += g.advance;
				starts[g.cluster] = true;
			}
		}
		starts[length] = true;

		size_t cut = 0;
		int64_t width = 0;
		int64_t nextWidth = 0;   // (the width with the cluster after the cut)
		for (size_t i = 0; i < length; ++i)
		{
			if (starts[i])
			{
				if ((width + ellipsisAdvance) / 64 > maxWidth)
				{
					nextWidth = width;
					break;
				}
				cut = i;
			}
			width += advances[i];
		}
		// (the whole text, without an ellipsis, can fit before the next cluster does with one)
		fit.belowWidth = static_cast<int32_t>(std::min<int64_t>(nextWidth + ellipsisAdvance, whole.x_advance) / 64);

		const auto isSpace = [](uint32_t c) { return c == ' ' || c == '\t' || c == 0xA0 || c == 0x3000; };
		const std::vector<uint32_t> text = codePoints;
		for (;;)
		{
			size_t end = cut;
			while (end > 0 && isSpace(text[end - 1]))
			{
				--end;
			}
			codePoints.assign(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(end));
			codePoints.push_back(ELLIPSIS);
			ShapingResult shown = shapeText(codePoints, fontID);
			// (the join with the ellipsis can widen it, ex. a letter's final form)
			if (cut == 0 || shown.x_advance / 64 <= maxWidth)
			{
				fit.shownLength = end;
				return shown;
			}
			do
			{
				--cut;
			} while (cut > 0 && !starts[cut]);
		}
	}

	// Draws the text to fit `maxWidth` (in pixels, 0 or less for no limit), as shapeToFit() shapes it
	DrawTextResult drawTextToFit(const WzString& text, iV_fonts fontID, int32_t maxWidth, TextFit &fit)
	{
		const std::vector<uint32_t> codePoints = text.toUtf32();
		int32_t limit = maxWidth;
		for (int attempt = 0; ; ++attempt)
		{
			std::vector<uint32_t> shown = codePoints;
			const ShapingResult shaped = shapeToFit(shown, fontID, limit, fit);
			DrawTextResult result = drawShapedText(shaped, text);
			const int32_t drawn = static_cast<int32_t>(result.layoutMetrics.width);
			if (maxWidth <= 0 || drawn <= maxWidth || fit.keptWhole || attempt == 2 || limit <= 1)
			{
				fit.fromWidth = fit.keptWhole ? 0 : drawn;
				if (fit.truncated)
				{
					fit.belowWidth += maxWidth - limit;
				}
				return result;
			}
			// Its drawn pixels reach past its advance (ex. an overhanging last letter): fit it narrower by that much
			const int32_t overhang = std::max(1, drawn - shaped.x_advance / 64);
			limit = std::max(1, std::min(limit - 1, maxWidth - overhang));
		}
	}

	struct SplitTextRunsResult
	{
		std::vector<TextRun> textRuns;
#if defined(WZ_FRIBIDI_ENABLED)
		FriBidiParType baseDirection = FRIBIDI_PAR_LTR;
#endif
	};

	SplitTextRunsResult splitTextRuns(const std::vector<uint32_t>& codePoints, iV_fonts fontID)
	{
		if (codePoints.empty())
		{
			return {};
		}
		int codePoints_size = static_cast<int>(codePoints.size());
#if SIZE_MAX > INT32_MAX
		if (codePoints.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
		{
			ASSERT(codePoints.size() <= static_cast<size_t>(std::numeric_limits<int>::max()), "text codePoints.size (%zu) exceeds int_max!", codePoints.size());
			codePoints_size = std::numeric_limits<int>::max(); // truncate
		}
#endif

		std::vector<hb_script_t> scripts(codePoints_size);

#if defined(WZ_FRIBIDI_ENABLED)
		// Step 1: Initialize fribidi variables.

		FriBidiParType baseDirection = getBaseDirection();
		FriBidiStrIndex size = static_cast<FriBidiStrIndex>(codePoints_size);
		std::vector<FriBidiCharType> types(size, static_cast<FriBidiCharType>(0));
		std::vector<FriBidiLevel> levels(size, static_cast<FriBidiLevel>(0));
# if USE_NEW_FRIBIDI_API
		std::vector<FriBidiBracketType> bracketedTypes(size, static_cast<FriBidiBracketType>(0));
# endif // USE_NEW_FRIBIDI_API

#else // !defined(WZ_FRIBIDI_ENABLED)

		std::vector<bool> levels(codePoints_size, 0);

#endif // defined(WZ_FRIBIDI_ENABLED)



#if defined(WZ_FRIBIDI_ENABLED)
		// Step 2: Run fribidi.

		/* Get the bidi type of each character in the string.*/
		fribidi_get_bidi_types(codePoints.data(), size, types.data());

# if USE_NEW_FRIBIDI_API
		fribidi_get_bracket_types(codePoints.data(), size, types.data(), bracketedTypes.data());

		FriBidiLevel maxLevel = fribidi_get_par_embedding_levels_ex(types.data(), bracketedTypes.data(), size, &baseDirection, levels.data());
		ASSERT(maxLevel != 0, "Error in fribidi_get_par_embedding_levels_ex!");
# else
		FriBidiLevel maxLevel = fribidi_get_par_embedding_levels(types.data(), size, &baseDirection, levels.data());
		ASSERT(maxLevel != 0, "Error in fribidi_get_par_embedding_levels_ex!");
# endif // USE_NEW_FRIBIDI_API

#endif // defined(WZ_FRIBIDI_ENABLED)

		/* Fill the array of scripts with scripts of each character */
		hb_unicode_funcs_t* funcs = hb_unicode_funcs_get_default();
		for (int i = 0; i < codePoints_size; ++i)
			scripts[i] = hb_unicode_script(funcs, codePoints[i]);


		// Step 3: Resolve common or inherited scripts.

		hb_script_t lastScriptValue = HB_SCRIPT_UNKNOWN;
		int lastScriptIndex = -1;
		int lastSetIndex = -1;

		for (int i = 0; i < codePoints_size; ++i)
		{
			if (scripts[i] == HB_SCRIPT_COMMON || scripts[i] == HB_SCRIPT_INHERITED)
			{
				if (lastScriptIndex != -1)
				{
					scripts[i] = lastScriptValue;
					lastSetIndex = i;
				}
			}
			else
			{
				for (int j = lastSetIndex + 1; j < i; ++j)
				{
					scripts[j] = scripts[i];
				}
				lastScriptValue = scripts[i];
				lastScriptIndex = i;
				lastSetIndex = i;
			}
		}


		// Step 4: Create the different runs

		SplitTextRunsResult result;

		hb_language_t language = hb_language_get_default(); // Future TODO: We could probably be smarter about this, but this replicates the behavior of hb_buffer_guess_segment_properties()

		std::vector<TextRun>& textRuns = result.textRuns;
		hb_script_t lastScript = scripts[0];
		auto lastLevel = levels[0];
		int lastRunStart = 0; // where the last run started

		/* i == size means that we've reached the end of the string,
		   and that the last run should be created.*/
		for (int i = 0; i <= codePoints_size; ++i)
		{
			/* If the script or level is of the current point is the same as the previous one,
			   then this means that the we have not reached the end of the current run.
			   If there's change, create a new run.*/
			if (i == codePoints_size || (scripts[i] != lastScript) || (levels[i] != lastLevel))
			{
				int startOffset = lastRunStart;
				int endOffset = i;
				hb_script_t script = lastScript;

#if defined(WZ_FRIBIDI_ENABLED)
				/* "lastLevel & 1" yields either 1 or 0, depending on the least significant bit of lastLevel.*/
				hb_direction_t direction = lastLevel & 1 ? HB_DIRECTION_RTL : HB_DIRECTION_LTR;
#else // !defined(WZ_FRIBIDI_ENABLED)
				hb_direction_t direction = hb_script_get_horizontal_direction(script);
#endif // defined(WZ_FRIBIDI_ENABLED)

				FTFace& face = getFTFace(fontID, script);

				textRuns.emplace_back(codePoints.data(), startOffset, endOffset, script, direction, language, face);

				if (i < codePoints_size)
				{
					lastScript = scripts[i];
					lastLevel = levels[i];
					lastRunStart = i;
				}
				else
				{
					break;
				}
			}
		}

#if defined(WZ_FRIBIDI_ENABLED)
		result.baseDirection = baseDirection;
#endif
		return result;
	}

	SplitTextRunsResult splitTextRuns(const WzString& text, iV_fonts fontID)
	{
		/* Fribidi assumes that the text is encoded in UTF-32, so we have to
		 convert from UTF-8 to UTF-32, assuming that the string is indeed in UTF-8.*/
		std::vector<uint32_t> codePoints = text.toUtf32();

		return splitTextRuns(codePoints, fontID);
	}

	ShapingResult shapeText(const std::vector<uint32_t>& codePoints, iV_fonts fontID)
	{
		if (codePoints.empty())
		{
			return ShapingResult();
		}

		auto textRunResult = splitTextRuns(codePoints, fontID);
		auto& textRuns = textRunResult.textRuns;
#if defined(WZ_FRIBIDI_ENABLED)
		FriBidiParType baseDirection = textRunResult.baseDirection;
#endif

		// Step 6: Shape each run using harfbuzz.

		ShapingResult shapingResult;

		int32_t x = 0;
		int32_t y = 0;
		int32_t trailingSpacing = 0;

		// Shaping a run resets the shared HarfBuzz buffer its glyph arrays point into, so each run is
		// shaped and consumed in the same step rather than shaping them all up front. Runs shape
		// independently of one another, so this produces the same glyphs either way.
		auto processTextRunGlyphs = [&](TextRun& run) {
			shapeHarfbuzz(run, *run.fontFace);

			for (unsigned int glyphIndex = 0; glyphIndex < run.glyphCount; ++glyphIndex)
			{
				hb_glyph_position_t& current_glyphPos = run.glyphPositions[glyphIndex];

				uint32_t clusterIdx = (run.glyphInfos[glyphIndex].cluster + run.startOffset);
				shapingResult.glyphes.emplace_back(run.glyphInfos[glyphIndex].codepoint, clusterIdx, Vector2i(x + current_glyphPos.x_offset, y + current_glyphPos.y_offset), *run.fontFace);
				shapingResult.glyphes.back().advance = run.glyphPositions[glyphIndex].x_advance;

				x += run.glyphPositions[glyphIndex].x_advance;
				y += run.glyphPositions[glyphIndex].y_advance;
				if (run.glyphPositions[glyphIndex].x_advance != 0)
				{
					x += run.fontFace->letterSpacing;
					shapingResult.glyphes.back().advance += run.fontFace->letterSpacing;
					trailingSpacing = run.fontFace->letterSpacing;
				}
			}
		};

#if defined(WZ_FRIBIDI_ENABLED)
		// The direction of the loop must change depending on the base direction
		if (!(FRIBIDI_IS_RTL(baseDirection)))
		{
#endif // defined(WZ_FRIBIDI_ENABLED)
			std::for_each(textRuns.begin(), textRuns.end(), processTextRunGlyphs);
#if defined(WZ_FRIBIDI_ENABLED)
		}
		else
		{
			std::for_each(textRuns.rbegin(), textRuns.rend(), processTextRunGlyphs);
		}
#endif // defined(WZ_FRIBIDI_ENABLED)

		shapingResult.x_advance += x - trailingSpacing;
		shapingResult.y_advance += y;

		// Step 7: Finalize.

		return shapingResult;
	}

	ShapingResult shapeText(const WzString& text, iV_fonts fontID)
	{
		/* Fribidi assumes that the text is encoded in UTF-32, so we have to
		 convert from UTF-8 to UTF-32, assuming that the string is indeed in UTF-8.*/
		std::vector<uint32_t> codePoints = text.toUtf32();

		return shapeText(codePoints, fontID);
	}

	// Shapes one run into the shared buffer. The run's glyph arrays point into that buffer, so the run
	// must be consumed before another one is shaped.
	inline void shapeHarfbuzz(TextRun& run, FTFace& face)
	{
		hb_buffer_reset(m_hbBuffer);
		hb_buffer_set_direction(m_hbBuffer, run.direction);
		hb_buffer_set_script(m_hbBuffer, run.script);
		hb_buffer_set_language(m_hbBuffer, run.language);
		hb_buffer_add_utf32(m_hbBuffer, run.codePoints + run.startOffset,
                            run.endOffset - run.startOffset, 0,
                            run.endOffset - run.startOffset);
		hb_buffer_set_flags(m_hbBuffer, (hb_buffer_flags_t)(HB_BUFFER_FLAG_BOT | HB_BUFFER_FLAG_EOT));
		static const std::array<hb_feature_t, 3> features = { {HBFeature::KerningOn, HBFeature::LigatureOn, HBFeature::CligOn} };

		hb_shape(face.m_font, m_hbBuffer, features.data(), static_cast<unsigned int>(features.size()));

		run.glyphInfos = hb_buffer_get_glyph_infos(m_hbBuffer, &run.glyphCount);
		run.glyphPositions = hb_buffer_get_glyph_positions(m_hbBuffer, &run.glyphCount);
	}
};

/***************************************************************************/
/*
 *	Main source
 */
/***************************************************************************/

void iV_font(const char *fontName, const char *fontFace, const char *fontFaceBold)
{
}

FTlib &getGlobalFTlib()
{
	// Never destroyed, as the static font slots would outlive it
	static FTlib* const globalFT = new FTlib();
	return *globalFT;
}

TextShaper &getShaper()
{
	static TextShaper shaper;
	return shaper;
}

inline float iV_GetHorizScaleFactor()
{
	return _horizScaleFactor;
}

inline float iV_GetVertScaleFactor()
{
	return _vertScaleFactor;
}

// The base DPI used internally.
// Do not change this, or various layout in the game interface & menus will break.
#define DEFAULT_DPI 72.0f

static hb_unicode_funcs_t* m_unicode_funcs_hb = nullptr;

struct WZFontCollection
{
public:
	std::unique_ptr<FTFace> regular;
	std::unique_ptr<FTFace> regularBold;
	std::unique_ptr<FTFace> bold;
	std::unique_ptr<FTFace> medium;
	std::unique_ptr<FTFace> mediumBold;
	std::unique_ptr<FTFace> small;
	std::unique_ptr<FTFace> smallBold;
};
static WZFontCollection* baseFonts = nullptr;
static WZFontCollection* cjkFonts = nullptr;
static bool failedToLoadCJKFonts = false;

// Video and display text fonts: faces are created on demand at the bound size (a char size of 0 is unbound)
struct SizedFontSlot
{
	int32_t charSize = 0; // 26.6 points
	float letterSpacing = 0.f; // ems
	iV_MenuFontFace face = iV_MenuFontFace::CondensedBold; // (menu fonts)
	std::unique_ptr<FTFace> base;
	std::unique_ptr<FTFace> cjk;
};
static SizedFontSlot videoFontSlots[font_video_4 - font_video_1 + 1];
static SizedFontSlot displayFontSlots[font_display_6 - font_display_1 + 1];
static SizedFontSlot menuFontSlots[font_menu_11 - font_menu_1 + 1];
static bool failedToLoadDisplayFont = false;
static bool failedToLoadMonoFont = false;

static optional<size_t> videoFontSlotIndex(iV_fonts fontID)
{
	if (fontID < font_video_1 || fontID > font_video_4)
	{
		return nullopt;
	}
	return static_cast<size_t>(fontID - font_video_1);
}

static optional<size_t> displayFontSlotIndex(iV_fonts fontID)
{
	if (fontID < font_display_1 || fontID > font_display_6)
	{
		return nullopt;
	}
	return static_cast<size_t>(fontID - font_display_1);
}

static optional<size_t> menuFontSlotIndex(iV_fonts fontID)
{
	if (fontID < font_menu_1 || fontID > font_menu_11)
	{
		return nullopt;
	}
	return static_cast<size_t>(fontID - font_menu_1);
}

struct iVFontsHash
{
    std::size_t operator()(iV_fonts FontID) const
    {
        return static_cast<std::size_t>(FontID);
    }
};
typedef std::unordered_map<iV_fonts, WzText, iVFontsHash> FontToEllipsisMapType;
static FontToEllipsisMapType fontToEllipsisMap;

#define CJK_FONT_PATH "fonts/NotoSansCJK-VF.otf.ttc"

static bool inline initializeCJKFontsIfNeeded()
{
	if (cjkFonts) { return true; }
	if (failedToLoadCJKFonts) { return false; }
	cjkFonts = new WZFontCollection();
	uint32_t horizDPI = static_cast<uint32_t>(DEFAULT_DPI * _horizScaleFactor);
	uint32_t vertDPI = static_cast<uint32_t>(DEFAULT_DPI * _vertScaleFactor);
	try {
		cjkFonts->regular = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 12 * 64, horizDPI, vertDPI, 400);
		cjkFonts->regularBold = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 12 * 64, horizDPI, vertDPI, 700);
		cjkFonts->bold = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 21 * 64, horizDPI, vertDPI, 400);
		cjkFonts->medium = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 16 * 64, horizDPI, vertDPI, 400);
		cjkFonts->mediumBold = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 16 * 64, horizDPI, vertDPI, 700);
		cjkFonts->small = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 9 * 64, horizDPI, vertDPI, 400);
		cjkFonts->smallBold = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, 9 * 64, horizDPI, vertDPI, 700);
	}
	catch (const std::exception &e) {
#if !defined(__EMSCRIPTEN__)
		debug(LOG_ERROR, "Failed to load font:\n%s", e.what());
#endif
		delete cjkFonts;
		cjkFonts = nullptr;
		failedToLoadCJKFonts = true;
		return false;
	}

	return true;
}

static bool usesCJKFont(hb_script_t script)
{
	switch (script)
	{
		case HB_SCRIPT_HAN:
		case HB_SCRIPT_BOPOMOFO:
		case HB_SCRIPT_HANGUL:
		case HB_SCRIPT_HIRAGANA:
		case HB_SCRIPT_KATAKANA:
			return true;
		default:
			return false;
	}
}

static FTFace *getVideoFontFace(size_t index, hb_script_t script)
{
	SizedFontSlot &slot = videoFontSlots[index];
	ASSERT_OR_RETURN(nullptr, slot.charSize > 0, "Video font %zu is not bound", index + 1);
	uint32_t horizDPI = static_cast<uint32_t>(DEFAULT_DPI * _horizScaleFactor);
	uint32_t vertDPI = static_cast<uint32_t>(DEFAULT_DPI * _vertScaleFactor);
	try {
		if (usesCJKFont(script) && initializeCJKFontsIfNeeded())
		{
			if (!slot.cjk)
			{
				slot.cjk = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, slot.charSize, horizDPI, vertDPI, 400);
			}
			return slot.cjk.get();
		}
		if (!slot.base)
		{
			slot.base = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans.ttf", slot.charSize, horizDPI, vertDPI);
		}
	}
	catch (const std::exception &e) {
		debug(LOG_ERROR, "Failed to load video font:\n%s", e.what());
		return nullptr;
	}
	return slot.base.get();
}

static FTFace *getDisplayFontFace(size_t index, hb_script_t script)
{
	SizedFontSlot &slot = displayFontSlots[index];
	ASSERT_OR_RETURN(nullptr, slot.charSize > 0, "Display font %zu is not bound", index + 1);
	uint32_t horizDPI = static_cast<uint32_t>(DEFAULT_DPI * _horizScaleFactor);
	uint32_t vertDPI = static_cast<uint32_t>(DEFAULT_DPI * _vertScaleFactor);
	try {
		if (usesCJKFont(script) && initializeCJKFontsIfNeeded())
		{
			if (!slot.cjk)
			{
				slot.cjk = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, slot.charSize, horizDPI, vertDPI, 700);
			}
			return slot.cjk.get();
		}
		if (!slot.base)
		{
			if (!failedToLoadDisplayFont)
			{
				try {
					slot.base = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSansCondensed-Bold.ttf", slot.charSize, horizDPI, vertDPI);
				}
				catch (const std::exception &e) {
					debug(LOG_WARNING, "Failed to load the display font, using DejaVu Sans Bold:\n%s", e.what());
					failedToLoadDisplayFont = true;
				}
			}
			if (!slot.base)
			{
				slot.base = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans-Bold.ttf", slot.charSize, horizDPI, vertDPI);
			}
			slot.base->letterSpacing = static_cast<int32_t>(std::lround(slot.letterSpacing * static_cast<float>(slot.charSize) * horizDPI / DEFAULT_DPI));
		}
	}
	catch (const std::exception &e) {
		debug(LOG_ERROR, "Failed to load display font:\n%s", e.what());
		return nullptr;
	}
	return slot.base.get();
}

static FTFace *getMenuFontFace(size_t index, hb_script_t script)
{
	SizedFontSlot &slot = menuFontSlots[index];
	ASSERT_OR_RETURN(nullptr, slot.charSize > 0, "Menu font %zu is not bound", index + 1);
	uint32_t horizDPI = static_cast<uint32_t>(DEFAULT_DPI * _horizScaleFactor);
	uint32_t vertDPI = static_cast<uint32_t>(DEFAULT_DPI * _vertScaleFactor);
	const bool bold = slot.face == iV_MenuFontFace::Bold || slot.face == iV_MenuFontFace::CondensedBold;
	try {
		if (usesCJKFont(script) && initializeCJKFontsIfNeeded())
		{
			if (!slot.cjk)
			{
				slot.cjk = std::make_unique<FTFace>(getGlobalFTlib().lib, CJK_FONT_PATH, slot.charSize, horizDPI, vertDPI, bold ? 700 : 400);
			}
			return slot.cjk.get();
		}
		if (!slot.base)
		{
			if (slot.face == iV_MenuFontFace::CondensedBold && !failedToLoadDisplayFont)
			{
				try {
					slot.base = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSansCondensed-Bold.ttf", slot.charSize, horizDPI, vertDPI);
				}
				catch (const std::exception &e) {
					debug(LOG_WARNING, "Failed to load the display font, using DejaVu Sans Bold:\n%s", e.what());
					failedToLoadDisplayFont = true;
				}
			}
			if (slot.face == iV_MenuFontFace::Mono && !failedToLoadMonoFont)
			{
				try {
					slot.base = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSansMono.ttf", slot.charSize, horizDPI, vertDPI);
				}
				catch (const std::exception &e) {
					debug(LOG_WARNING, "Failed to load the monospaced font, using DejaVu Sans:\n%s", e.what());
					failedToLoadMonoFont = true;
				}
			}
			if (!slot.base)
			{
				slot.base = std::make_unique<FTFace>(getGlobalFTlib().lib, bold ? "fonts/DejaVuSans-Bold.ttf" : "fonts/DejaVuSans.ttf", slot.charSize, horizDPI, vertDPI);
			}
			slot.base->letterSpacing = static_cast<int32_t>(std::lround(slot.letterSpacing * static_cast<float>(slot.charSize) * horizDPI / DEFAULT_DPI));
		}
	}
	catch (const std::exception &e) {
		debug(LOG_ERROR, "Failed to load menu font:\n%s", e.what());
		return nullptr;
	}
	return slot.base.get();
}

static FTFace &getFTFace(iV_fonts FontID, hb_script_t script)
{
	if (auto index = menuFontSlotIndex(FontID))
	{
		if (FTFace *face = getMenuFontFace(index.value(), script))
		{
			return *face;
		}
		const iV_MenuFontFace face = menuFontSlots[index.value()].face;
		FontID = (face == iV_MenuFontFace::Regular || face == iV_MenuFontFace::Mono) ? font_regular : font_regular_bold;
	}
	if (auto index = videoFontSlotIndex(FontID))
	{
		if (FTFace *face = getVideoFontFace(index.value(), script))
		{
			return *face;
		}
		FontID = font_regular;
	}
	if (auto index = displayFontSlotIndex(FontID))
	{
		if (FTFace *face = getDisplayFontFace(index.value(), script))
		{
			return *face;
		}
		FontID = font_regular_bold;
	}
	if (usesCJKFont(script) && initializeCJKFontsIfNeeded())
	{
		switch (FontID)
		{
		default:
		case font_regular:
			return *(cjkFonts->regular);
		case font_regular_bold:
			return *(cjkFonts->regularBold);
		case font_large:
			return *(cjkFonts->bold);
		case font_medium:
			return *(cjkFonts->medium);
		case font_medium_bold:
			return *(cjkFonts->mediumBold);
		case font_small:
			return *(cjkFonts->small);
		case font_bar:
			return *(cjkFonts->smallBold);
		}
	}
	switch (FontID)
	{
	default:
	case font_regular:
		return *(baseFonts->regular);
	case font_regular_bold:
		return *(baseFonts->regularBold);
	case font_large:
		return *(baseFonts->bold);
	case font_medium:
		return *(baseFonts->medium);
	case font_medium_bold:
		return *(baseFonts->mediumBold);
	case font_small:
		return *(baseFonts->small);
	case font_bar:
		return *(baseFonts->smallBold);
	}
}

static gfx_api::texture* textureID = nullptr;

void iV_TextInit(unsigned int horizScalePercentage, unsigned int vertScalePercentage)
{
	if (horizScalePercentage > 100 && horizScalePercentage < 200)
	{
		horizScalePercentage *= 2;
	}
	if (vertScalePercentage > 100 && vertScalePercentage < 200)
	{
		vertScalePercentage *= 2;
	}
	float horizScaleFactor = horizScalePercentage / 100.f;
	float vertScaleFactor = vertScalePercentage / 100.f;
	assert(horizScaleFactor >= 1.0f);
	assert(vertScaleFactor >= 1.0f);

	// Use the scaling factors to multiply the default DPI (72) to determine the desired internal font rendering DPI.
	_horizScaleFactor = horizScaleFactor;
	_vertScaleFactor = vertScaleFactor;
	uint32_t horizDPI = static_cast<uint32_t>(DEFAULT_DPI * horizScaleFactor);
	uint32_t vertDPI = static_cast<uint32_t>(DEFAULT_DPI * vertScaleFactor);
	debug(LOG_WZ, "Text-Rendering Scaling Factor: %f x %f; Internal Font DPI: %" PRIu32 " x %" PRIu32 "", _horizScaleFactor, _vertScaleFactor, horizDPI, vertDPI);

	if (glyphCache == nullptr)
	{
		glyphCache = new FTCache();
	}

	if (baseFonts == nullptr)
	{
		baseFonts = new WZFontCollection();
	}

	try {
		baseFonts->regular = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans.ttf", 12 * 64, horizDPI, vertDPI);
		baseFonts->regularBold = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans-Bold.ttf", 12 * 64, horizDPI, vertDPI);
		baseFonts->bold = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans-Bold.ttf", 21 * 64, horizDPI, vertDPI);
		baseFonts->medium = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans.ttf", 16 * 64, horizDPI, vertDPI);
		baseFonts->mediumBold = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans-Bold.ttf", 16 * 64, horizDPI, vertDPI);
		baseFonts->small = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans.ttf", 9 * 64, horizDPI, vertDPI);
		baseFonts->smallBold = std::make_unique<FTFace>(getGlobalFTlib().lib, "fonts/DejaVuSans-Bold.ttf", 9 * 64, horizDPI, vertDPI);
	}
	catch (const std::exception &e) {
		// Log lots of details:
		debugOutputSearchPaths();
		debug(LOG_INFO, "Virtual filesystem:");
		WZ_PHYSFS_enumerateFiles("", [&](const char *file) -> bool {
			if (!file) { return true; }
			debug(LOG_INFO, " - %s", file);
			return true; // continue enumeration
		});
		debug(LOG_INFO, "Path to executable: %s", LaunchInfo::getCurrentProcessDetails().imageFileName.fullPath().c_str());
		debugOutputSearchPathMountErrors();
		// then...
		debug(LOG_FATAL, "Failed to load base font:\n%s\n", e.what());
		abort();
	}

	// Do a sanity-check here to make sure the CJK font exists
	// (since it's only loaded on-demand, and thus might fail with a fatal error later if missing)
	if (PHYSFS_exists(CJK_FONT_PATH) == 0)
	{
#if !defined(__EMSCRIPTEN__)
		debug(LOG_FATAL, "Missing data file: %s", CJK_FONT_PATH);
#endif
	}

	m_unicode_funcs_hb = hb_unicode_funcs_get_default();

	// hb_language_get_default: "To avoid problems, call this function once before multiple threads can call it."
	hb_language_get_default();

	for (auto &generation : fontGeneration)
	{
		generation = ++lastFontGeneration;
	}

	bLoadedTextSystem = true;
}

void iV_TextShutdown()
{
	glyphCache->clear();
	delete glyphCache;
	glyphCache = nullptr;
	delete baseFonts;
	baseFonts = nullptr;
	delete cjkFonts;
	cjkFonts = nullptr;
	for (auto &slot : videoFontSlots)
	{
		// the bound size stays: the faces are recreated on demand at the new DPI
		slot.base.reset();
		slot.cjk.reset();
	}
	for (auto &slot : displayFontSlots)
	{
		slot.base.reset();
		slot.cjk.reset();
	}
	for (auto &slot : menuFontSlots)
	{
		slot.base.reset();
		slot.cjk.reset();
	}
	delete textureID;
	textureID = nullptr;
	fontToEllipsisMap.clear();
	clearFontDataCache();
	bLoadedTextSystem = false;
}

void iV_TextUpdateScaleFactor(unsigned int horizScalePercentage, unsigned int vertScalePercentage)
{
	if (!bLoadedTextSystem)
	{
		return;
	}
	iV_TextShutdown();
	iV_TextInit(horizScalePercentage, vertScalePercentage);
}

// The glyph cache is keyed by face pointer, so it is cleared whenever sized font faces are freed
static void releaseSizedFontFaces(SizedFontSlot &slot)
{
	if (!slot.base && !slot.cjk)
	{
		return;
	}
	slot.base.reset();
	slot.cjk.reset();
	if (glyphCache)
	{
		glyphCache->clear();
	}
}

bool iV_BindVideoFont(iV_fonts fontID, float pointSize)
{
	auto index = videoFontSlotIndex(fontID);
	ASSERT_OR_RETURN(false, index.has_value(), "Not a video font: %d", static_cast<int>(fontID));
	ASSERT_OR_RETURN(false, pointSize > 0.f, "Invalid video font size: %f", pointSize);
	int32_t charSize = std::max<int32_t>(1, static_cast<int32_t>(std::lround(pointSize * 64.f)));
	SizedFontSlot &slot = videoFontSlots[index.value()];
	if (slot.charSize == charSize)
	{
		return true;
	}
	releaseSizedFontFaces(slot);
	slot.charSize = charSize;
	fontGeneration[fontID] = ++lastFontGeneration;
	return true;
}

void iV_UnbindVideoFonts()
{
	for (size_t i = 0; i < ARRAY_SIZE(videoFontSlots); ++i)
	{
		SizedFontSlot &slot = videoFontSlots[i];
		if (slot.charSize == 0)
		{
			continue;
		}
		releaseSizedFontFaces(slot);
		slot.charSize = 0;
		fontGeneration[font_video_1 + i] = ++lastFontGeneration;
	}
}

bool iV_BindDisplayFont(iV_fonts fontID, float pointSize, float letterSpacing)
{
	auto index = displayFontSlotIndex(fontID);
	ASSERT_OR_RETURN(false, index.has_value(), "Not a display font: %d", static_cast<int>(fontID));
	ASSERT_OR_RETURN(false, pointSize > 0.f, "Invalid display font size: %f", pointSize);
	int32_t charSize = std::max<int32_t>(1, static_cast<int32_t>(std::lround(pointSize * 64.f)));
	SizedFontSlot &slot = displayFontSlots[index.value()];
	if (slot.charSize == charSize && slot.letterSpacing == letterSpacing)
	{
		return true;
	}
	releaseSizedFontFaces(slot);
	slot.charSize = charSize;
	slot.letterSpacing = letterSpacing;
	fontGeneration[fontID] = ++lastFontGeneration;
	return true;
}

bool iV_BindMenuFont(iV_fonts fontID, float pointSize, iV_MenuFontFace face, float letterSpacing)
{
	auto index = menuFontSlotIndex(fontID);
	ASSERT_OR_RETURN(false, index.has_value(), "Not a menu font: %d", static_cast<int>(fontID));
	ASSERT_OR_RETURN(false, pointSize > 0.f, "Invalid menu font size: %f", pointSize);
	int32_t charSize = std::max<int32_t>(1, static_cast<int32_t>(std::lround(pointSize * 64.f)));
	SizedFontSlot &slot = menuFontSlots[index.value()];
	if (slot.charSize == charSize && slot.letterSpacing == letterSpacing && slot.face == face)
	{
		return true;
	}
	releaseSizedFontFaces(slot);
	slot.charSize = charSize;
	slot.letterSpacing = letterSpacing;
	slot.face = face;
	fontGeneration[fontID] = ++lastFontGeneration;
	return true;
}

static WzText& iV_Internal_GetEllipsis(iV_fonts fontID)
{
	auto it = fontToEllipsisMap.find(fontID);
	if (it == fontToEllipsisMap.end())
	{
		// We must create + cache an ellipsis for this fontID
		it = fontToEllipsisMap.insert(FontToEllipsisMapType::value_type(fontID, WzText("\u2026", fontID))).first;
	}
	return it->second;
}

int iV_GetEllipsisWidth(iV_fonts fontID)
{
	return iV_Internal_GetEllipsis(fontID).width();
}

void iV_DrawEllipsis(iV_fonts fontID, Vector2f position, PIELIGHT colour, float rotation /*= 0.0f*/)
{
	iV_Internal_GetEllipsis(fontID).render(position, colour, rotation);
}

static int32_t widthPointsToPixels(int widthInPoints)
{
	return (widthInPoints > 0) ? std::max<int32_t>(1, static_cast<int32_t>(floorf(static_cast<float>(widthInPoints) * _horizScaleFactor))) : 0;
}

WzString iV_TruncateTextToWidth(const WzString &text, iV_fonts fontID, int maxWidth)
{
	if (maxWidth <= 0)
	{
		return text;
	}
	std::vector<uint32_t> codePoints = text.toUtf32();
	TextShaper::TextFit fit;
	getShaper().shapeToFit(codePoints, fontID, widthPointsToPixels(maxWidth), fit);
	return fit.truncated ? WzString::fromUtf32(codePoints) : text;
}

unsigned int width_pixelsToPoints(unsigned int widthInPixels)
{
	return static_cast<int>(ceil((float)widthInPixels / _horizScaleFactor));
}
unsigned int height_pixelsToPoints(unsigned int heightInPixels)
{
	return static_cast<int>(ceil((float)heightInPixels / _vertScaleFactor));
}

// Returns the text width *in points*
unsigned int iV_GetTextWidth(const WzString& string, iV_fonts fontID)
{
	TextLayoutMetrics metrics = getShaper().getTextMetrics(string, fontID);
	return width_pixelsToPoints(metrics.width);
}

static float maxUint32Float = std::nextafterf(static_cast<float>(std::numeric_limits<uint32_t>::max()), 0.0f);

// Note: Is intended to be used *only* with text runs produced by iV_SplitTextParagraphIntoRuns() - rightToLeft must be properly supplied
size_t iV_GetMaxTextRunLenForWidth(const WzString& textRun, iV_fonts fontID, uint32_t maxWidthInPoints, bool rightToLeft)
{
	float scaledWidthInPixels = floorf((float)maxWidthInPoints * _horizScaleFactor);
	uint32_t maxWidthInPixels = (scaledWidthInPixels <= maxUint32Float) ? static_cast<uint32_t>(scaledWidthInPixels) : std::numeric_limits<uint32_t>::max();
	return getShaper().getTextMaxLenForWidth(textRun, fontID, maxWidthInPixels, rightToLeft);
}

// Returns the counted text width *in points*
unsigned int iV_GetCountedTextWidth(const char *string, size_t string_length, iV_fonts fontID)
{
	return iV_GetTextWidth(string, fontID);
}

// Returns the text height *in points*
unsigned int iV_GetTextHeight(const char* string, iV_fonts fontID)
{
	TextLayoutMetrics metrics = getShaper().getTextMetrics(string, fontID);
	return height_pixelsToPoints(metrics.height);
}

std::vector<WzTextRun> iV_SplitTextParagraphIntoRuns(const WzString& string, iV_fonts fontID)
{
	auto internalResult = getShaper().splitTextRuns(string, fontID);
	std::vector<WzTextRun> result;

	auto processTextRun = [&](const TextRun& run) {
		result.push_back({static_cast<size_t>(run.startOffset), static_cast<size_t>(run.endOffset), run.direction == HB_DIRECTION_RTL});
	};

#if defined(WZ_FRIBIDI_ENABLED)
	// The direction of the loop must change depending on the base direction
	if (!(FRIBIDI_IS_RTL(internalResult.baseDirection)))
	{
#endif // defined(WZ_FRIBIDI_ENABLED)
		std::for_each(internalResult.textRuns.cbegin(), internalResult.textRuns.cend(), processTextRun);
#if defined(WZ_FRIBIDI_ENABLED)
	}
	else
	{
		std::for_each(internalResult.textRuns.crbegin(), internalResult.textRuns.crend(), processTextRun);
	}
#endif // defined(WZ_FRIBIDI_ENABLED)

	return result;
}

// Returns the character width *in points*
unsigned int iV_GetCharWidth(uint32_t charCode, iV_fonts fontID)
{
	return width_pixelsToPoints(getFTFace(fontID, hb_unicode_script(m_unicode_funcs_hb, charCode)).getGlyphWidth(charCode) >> 6);
}

bool iV_CanDrawCharacter(uint32_t charCode, iV_fonts fontID)
{
	FT_Face face = getFTFace(fontID, hb_unicode_script(m_unicode_funcs_hb, charCode));
	return FT_Get_Char_Index(face, charCode) != 0;
}

int metricsHeight_PixelsToPoints(int heightMetric)
{
	float ptMetric = (float)heightMetric / _vertScaleFactor;
	return (ptMetric < 0) ? static_cast<int>(floor(ptMetric)) : static_cast<int>(ceil(ptMetric));
}

int iV_GetTextLineSize(iV_fonts fontID)
{
	FT_Face face = getFTFace(fontID, HB_SCRIPT_COMMON); // TODO: Better handling of script-specific font faces?
	return metricsHeight_PixelsToPoints((face->size->metrics.ascender - face->size->metrics.descender) >> 6);
}

int iV_GetTextAboveBase(iV_fonts fontID)
{
	FT_Face face = getFTFace(fontID, HB_SCRIPT_COMMON); // TODO: Better handling of script-specific font faces?
	return metricsHeight_PixelsToPoints(-(face->size->metrics.ascender >> 6));
}

int iV_GetTextBelowBase(iV_fonts fontID)
{
	FT_Face face = getFTFace(fontID, HB_SCRIPT_COMMON); // TODO: Better handling of script-specific font faces?
	return metricsHeight_PixelsToPoints(face->size->metrics.descender >> 6);
}

void iV_SetTextColour(PIELIGHT colour)
{
	font_colour[0] = colour.byte.r / 255.0f;
	font_colour[1] = colour.byte.g / 255.0f;
	font_colour[2] = colour.byte.b / 255.0f;
	font_colour[3] = colour.byte.a / 255.0f;
}

optional<iV_fonts> iV_FontModifyBold(iV_fonts fontID, bool bold)
{
	if (bold)
	{
		switch (fontID)
		{
			// bold fonts
			case font_large: // is actually bold
			case font_medium_bold:
			case font_regular_bold:
			case font_bar:	// small_bold
				return fontID; // already bolded

			// regular fonts
			case font_medium:
				return font_medium_bold;
			case font_scaled: // treated the same as font_regular
			case font_regular:
				return font_regular_bold;
			case font_small:
				return font_bar;

			case font_display_1: // display fonts are bold
			case font_display_2:
			case font_display_3:
			case font_display_4:
			case font_display_5:
			case font_display_6:
				return fontID;

			case font_video_1:
			case font_video_2:
			case font_video_3:
			case font_video_4:
			case font_count:
				return nullopt;

			case font_menu_1:
			case font_menu_2:
			case font_menu_3:
			case font_menu_4:
			case font_menu_5:
			case font_menu_6:
			case font_menu_7:
			case font_menu_8:
			case font_menu_9:
			case font_menu_10:
			case font_menu_11:
				// (their face is their caller's)
				return (menuFontSlots[fontID - font_menu_1].face == iV_MenuFontFace::Bold || menuFontSlots[fontID - font_menu_1].face == iV_MenuFontFace::CondensedBold) ? optional<iV_fonts>(fontID) : nullopt;
		}
	}
	else
	{
		switch (fontID)
		{
			// bold fonts
			case font_large: // is actually bold
				return nullopt; // no non-bold option for this size
			case font_medium_bold:
				return font_medium;
			case font_regular_bold:
				return font_regular;
			case font_bar:	// small_bold
				return font_small;

			// regular fonts
			case font_medium:
			case font_scaled: // treated the same as font_regular
			case font_regular:
			case font_small:
			case font_video_1:
			case font_video_2:
			case font_video_3:
			case font_video_4:
				return fontID; // already non-bolded

			case font_display_1: // no non-bold display fonts
			case font_display_2:
			case font_display_3:
			case font_display_4:
			case font_display_5:
			case font_display_6:
			case font_count:
				return nullopt;

			case font_menu_1:
			case font_menu_2:
			case font_menu_3:
			case font_menu_4:
			case font_menu_5:
			case font_menu_6:
			case font_menu_7:
			case font_menu_8:
			case font_menu_9:
			case font_menu_10:
			case font_menu_11:
				return (menuFontSlots[fontID - font_menu_1].face == iV_MenuFontFace::Regular || menuFontSlots[fontID - font_menu_1].face == iV_MenuFontFace::Mono) ? optional<iV_fonts>(fontID) : nullopt;
		}
	}

	return nullopt; // silence compiler warning
}

optional<iV_fonts> iV_ShrinkFont(iV_fonts fontID)
{
	switch (fontID)
	{
		// bold fonts
		case font_large: // is actually bold
			return font_medium_bold;
		case font_medium_bold:
			return font_regular_bold;
		case font_regular_bold:
			return font_bar; // small_bold
		case font_bar:	// small_bold
			return nullopt;

		// regular fonts
		case font_medium:
			return font_regular;
		case font_scaled: // treated the same as font_regular
		case font_regular:
			return font_small;
		case font_small:
			return nullopt;

		// video and display fonts are sized by their caller
		case font_video_1:
		case font_video_2:
		case font_video_3:
		case font_video_4:
		case font_display_1:
		case font_display_2:
		case font_display_3:
		case font_display_4:
		case font_display_5:
		case font_display_6:
		case font_menu_1:
		case font_menu_2:
		case font_menu_3:
		case font_menu_4:
		case font_menu_5:
		case font_menu_6:
		case font_menu_7:
		case font_menu_8:
		case font_menu_9:
		case font_menu_10:
		case font_menu_11:
		case font_count:
			return nullopt;
	}

	return nullopt; // silence compiler warning
}

static bool breaksLine(char const c)
{
	return c == ASCII_NEWLINE || c == '\n';
}

static bool breaksWord(char const c)
{
	return c == ASCII_SPACE || breaksLine(c);
}

inline size_t utf8SequenceLength(const char* pChar)
{
	uint8_t first = *pChar;

	if (first < 0x80)
		return 1;
	else if ((first >> 5) == 0x6)
		return 2;
	else if ((first >> 4) == 0xe)
		return 3;
	else if ((first >> 3) == 0x1e)
		return 4;

	return 0;
}

std::vector<TextLine> iV_FormatText(const WzString& String, UDWORD MaxWidth, UDWORD Justify, iV_fonts fontID, bool ignoreNewlines /*= false*/)
{
	std::vector<TextLine> lineDrawResults;

	std::string FString;
	std::string FWord;
	const int x = 0;
	const int y = 0;
	size_t i;
	int jx = x;		// Default to left justify.
	int jy = y;
	UDWORD WWidth;
	int TWidth;
	const char *curChar = String.toUtf8().c_str();
	const char *charEnd = curChar + strlen(curChar);
	size_t sequenceLen = 1;

	while (*curChar != 0)
	{
		bool GotSpace = false;
		bool NewLine = false;

		// Reset text draw buffer
		FString.clear();

		WWidth = 0;

		size_t indexWithinLine = 0;

		// Parse through the string, adding words until width is achieved.
		while (*curChar != 0 && (WWidth == 0 || WWidth < MaxWidth) && !NewLine)
		{
			const char *startOfWord = curChar;
			const unsigned int FStringWidth = iV_GetTextWidth(FString.c_str(), fontID);

			// Get the next word.
			i = 0;
			FWord.clear();
			for (
				;
				*curChar && ((indexWithinLine == 0 && !breaksLine(*curChar)) || !breaksWord(*curChar));
				i += sequenceLen, curChar += sequenceLen, indexWithinLine += sequenceLen
			)
			{
				sequenceLen = utf8SequenceLength(curChar);
				if (sequenceLen == 0)
				{
					ASSERT(false, "curr_sequence_length is 0?? for string: %s", String.toUtf8().c_str());
					sequenceLen = 1;
				}
				if (curChar + sequenceLen > charEnd)
				{
					sequenceLen = (charEnd - curChar);
				}

				if (*curChar == ASCII_COLOURMODE) // If it's a colour mode toggle char then just add it to the word.
				{
					FWord.push_back(*curChar);

					// this character won't be drawn so don't deal with its width
					continue;
				}

				// Get the full (possibly multi-byte) sequence for this codepoint
				for (size_t seqIdx = 0; seqIdx < sequenceLen; ++seqIdx)
				{
					FWord.push_back(*(curChar + seqIdx));
				}

				// Update this line's pixel width.
				//WWidth = FStringWidth + iV_GetCountedTextWidth(FWord.c_str(), i + 1, fontID);  // This triggers tonnes of valgrind warnings, if the string contains unicode. Adding lots of trailing garbage didn't help... Using iV_GetTextWidth with a null-terminated string, instead.
				WWidth = FStringWidth + iV_GetTextWidth(FWord.c_str(), fontID);

				// If this word doesn't fit on the current line then break out
				if (indexWithinLine != 0 && WWidth > MaxWidth)
				{
					FWord.resize(FWord.size() - sequenceLen);
					break;
				}
			}

			// Don't forget the space.
			if (*curChar == ASCII_SPACE)
			{
				FWord.push_back(' ');
				++i;
				++curChar;
				GotSpace = true;
				auto spaceWidth = iV_GetCharWidth(' ', fontID);
				if (WWidth + spaceWidth <= MaxWidth)
				{
					WWidth += spaceWidth;
				}
			}
			// Check for new line character.
			else if (breaksLine(*curChar))
			{
				if (!ignoreNewlines)
				{
					NewLine = true;
				}
				++curChar;
			}

			// If we've passed a space on this line and the word goes past the
			// maximum width and this isn't caused by the appended space then
			// rewind to the start of this word and finish this line.
			if (GotSpace
			    && i != 0
			    && WWidth > MaxWidth
			    && FWord[i - 1] != ' ')
			{
				// Skip back to the beginning of this
				// word and draw it on the next line
				curChar = startOfWord;
				break;
			}

			// And add it to the output string.
			FString.append(FWord);
		}


		// Remove trailing spaces, useful when doing center alignment.
		while (!FString.empty() && FString[FString.size() - 1] == ' ')
		{
			FString.erase(FString.size() - 1);  // std::string has no pop_back().
		}

		TWidth = iV_GetTextWidth(FString.c_str(), fontID);

		// Do justify.
		switch (Justify)
		{
		case FTEXT_CENTRE:
			jx = x + (MaxWidth - TWidth) / 2;
			break;

		case FTEXT_RIGHTJUSTIFY:
			jx = x + MaxWidth - TWidth;
			break;

		case FTEXT_LEFTJUSTIFY:
			jx = x;
			break;
		}

		// Store the line of text and its position in the bounding rect
		lineDrawResults.push_back({FString, Vector2i(TWidth, iV_GetTextLineSize(fontID)), Vector2i(jx, jy)});

		// and move down a line.
		jy += iV_GetTextLineSize(fontID);
	}

	return lineDrawResults;
}

// Needs modification
void iV_DrawTextRotated(const char* string, float XPos, float YPos, float rotation, iV_fonts fontID)
{
	ASSERT_OR_RETURN(, string, "Couldn't render string!");

	if (rotation != 0.f)
	{
		rotation = 180.f - rotation;
	}

	PIELIGHT color;
	color.byte.r = static_cast<UBYTE>(font_colour[0] * 255.f);
	color.byte.g = static_cast<UBYTE>(font_colour[1] * 255.f);
	color.byte.b = static_cast<UBYTE>(font_colour[2] * 255.f);
	color.byte.a = static_cast<UBYTE>(font_colour[3] * 255.f);

	DrawTextResult drawResult = getShaper().drawText(string, fontID);

	if (drawResult.text.bitmap && drawResult.text.bitmap->width() > 0 && drawResult.text.bitmap->height() > 0)
	{
		if (textureID)
			delete textureID;
		textureID = gfx_api::context::get().createTextureForCompatibleImageUploads(1, *(drawResult.text.bitmap.get()), std::string("text::") + string);
		textureID->upload(0u, *(drawResult.text.bitmap.get()));
		iV_DrawImageText(*textureID, Vector2f(XPos, YPos), Vector2f((float)drawResult.text.offset_x / _horizScaleFactor, (float)drawResult.text.offset_y / _vertScaleFactor), Vector2f((float)drawResult.text.bitmap->width() / _horizScaleFactor, (float)drawResult.text.bitmap->height() / _vertScaleFactor), rotation, color);
	}
}

int WzText::width()
{
	updateCacheIfNecessary();
	return width_pixelsToPoints(layoutMetrics.x);
}
int WzText::height()
{
	updateCacheIfNecessary();
	return height_pixelsToPoints(layoutMetrics.y);
}
int WzText::aboveBase()
{
	updateCacheIfNecessary();
	return mPtsAboveBase;
}
int WzText::belowBase()
{
	updateCacheIfNecessary();
	return mPtsBelowBase;
}
int WzText::lineSize()
{
	updateCacheIfNecessary();
	return mPtsLineSize;
}

float WzText::inkTop()
{
	updateCacheIfNecessary();
	return (mRenderingVertScaleFactor > 0.f) ? static_cast<float>(inkOffsets.y) / mRenderingVertScaleFactor : 0.f;
}
float WzText::inkHeight()
{
	updateCacheIfNecessary();
	return (mRenderingVertScaleFactor > 0.f) ? static_cast<float>(inkDimensions.y) / mRenderingVertScaleFactor : 0.f;
}
float WzText::inkWidth()
{
	updateCacheIfNecessary();
	return (mRenderingHorizScaleFactor > 0.f) ? static_cast<float>(inkDimensions.x) / mRenderingHorizScaleFactor : 0.f;
}
float WzText::inkCenteredX(const WzRect &rect)
{
	updateCacheIfNecessary();
	const float centerX = static_cast<float>(rect.x()) + static_cast<float>(rect.width()) / 2.f;
	if (texture == nullptr || mRenderingHorizScaleFactor <= 0.f)
	{
		return centerX - static_cast<float>(width()) / 2.f;
	}
	const float inkX = std::round(centerX * mRenderingHorizScaleFactor - static_cast<float>(inkDimensions.x) / 2.f);
	return (inkX - static_cast<float>(inkOffsets.x)) / mRenderingHorizScaleFactor;
}

float WzText::lineCenteredBaseline(const WzRect &rect)
{
	updateCacheIfNecessary();
	if (mRenderingVertScaleFactor <= 0.f)
	{
		return static_cast<float>(rect.y() + (rect.height() - lineSize()) / 2 - aboveBase());
	}
	// In the display's pixels, from the font's metrics as they are (in points, each is rounded up)
	const float centerY = (static_cast<float>(rect.y()) + static_cast<float>(rect.height()) / 2.f) * mRenderingVertScaleFactor;
	const float baseline = std::round(centerY + static_cast<float>(mPixelsAscender + mPixelsDescender) / 2.f);
	return baseline / mRenderingVertScaleFactor;
}

void WzText::renderCenteredOnInk(const WzRect &rect, PIELIGHT colour, WzText *aboveBaseline)
{
	updateCacheIfNecessary();
	if (texture == nullptr || mRenderingHorizScaleFactor <= 0.f || mRenderingVertScaleFactor <= 0.f)
	{
		return;
	}
	// In the display's pixels, where the ink's corner (and so the texture's) must land on a whole pixel.
	// The offsets are from the pen position, on the baseline
	const float centerX = (static_cast<float>(rect.x()) + static_cast<float>(rect.width()) / 2.f) * mRenderingHorizScaleFactor;
	const float centerY = (static_cast<float>(rect.y()) + static_cast<float>(rect.height()) / 2.f) * mRenderingVertScaleFactor;
	const float inkX = std::round(centerX - static_cast<float>(inkDimensions.x) / 2.f);
	float penY = std::round(centerY - static_cast<float>(inkDimensions.y) / 2.f) - static_cast<float>(inkOffsets.y);
	if (aboveBaseline != nullptr)
	{
		aboveBaseline->updateCacheIfNecessary();
		const float height = -static_cast<float>(aboveBaseline->inkOffsets.y);
		penY = std::round(centerY - height / 2.f) + height;
	}
	render((inkX - static_cast<float>(inkOffsets.x)) / mRenderingHorizScaleFactor, penY / mRenderingVertScaleFactor, colour);
}

static uint32_t getFontGeneration(iV_fonts fontID)
{
	ASSERT_OR_RETURN(0, fontID < font_count, "Invalid font: %d", static_cast<int>(fontID));
	return fontGeneration[fontID];
}

void WzText::setText(const WzString &text, iV_fonts fontID/*, bool delayRender*/)
{
	setText(text, fontID, 0);
}

void WzText::setText(const WzString &text, iV_fonts fontID, int maxWidth)
{
	maxWidth = std::max(maxWidth, 0);
	if (mText == text && fontID == mFontID)
	{
		// (cached, if the width cuts it in the same place)
		const int32_t pixels = (maxWidth > 0) ? widthPointsToPixels(maxWidth) : std::numeric_limits<int32_t>::max();
		if (maxWidth == mMaxWidth || (mFontGeneration == getFontGeneration(fontID) && pixels >= mFitFromPixels && (!mFit.truncated || pixels < mFitBelowPixels)))
		{
			mMaxWidth = maxWidth;
			return;
		}
	}
	mMaxWidth = maxWidth;
	drawAndCacheText(text, fontID);
}

void WzText::drawAndCacheText(const WzString& string, iV_fonts fontID)
{
	mFontID = fontID;
	mText = string;
	mFontGeneration = getFontGeneration(fontID);
	mRenderingHorizScaleFactor = iV_GetHorizScaleFactor();
	mRenderingVertScaleFactor = iV_GetVertScaleFactor();

	FTFace &face = getFTFace(fontID, HB_SCRIPT_COMMON);
	FT_Face &type = face.face();

	// TODO: Better handling here of multiple font faces?
	mPtsAboveBase = metricsHeight_PixelsToPoints(-(type->size->metrics.ascender >> 6));
	mPtsLineSize = metricsHeight_PixelsToPoints((type->size->metrics.ascender - type->size->metrics.descender) >> 6);
	mPtsBelowBase = metricsHeight_PixelsToPoints(type->size->metrics.descender >> 6);
	mPixelsAscender = static_cast<int>(type->size->metrics.ascender >> 6);
	mPixelsDescender = static_cast<int>(type->size->metrics.descender >> 6);

	TextShaper::TextFit fit;
	DrawTextResult drawResult = getShaper().drawTextToFit(string, fontID, widthPointsToPixels(mMaxWidth), fit);
	mFit.truncated = fit.truncated;
	mFit.shownLength = fit.shownLength;
	mFit.naturalWidth = static_cast<int>(width_pixelsToPoints(fit.truncated ? static_cast<uint32_t>(fit.naturalWidth) : drawResult.layoutMetrics.width));
	mFitFromPixels = fit.fromWidth;
	mFitBelowPixels = fit.belowWidth;
	dimensions = (drawResult.text.bitmap) ? Vector2i(drawResult.text.bitmap->width(), drawResult.text.bitmap->height()) : Vector2i(0,0);
	offsets = Vector2i(drawResult.text.offset_x, drawResult.text.offset_y);
	layoutMetrics = Vector2i(drawResult.layoutMetrics.width, drawResult.layoutMetrics.height);
	inkOffsets = offsets;
	inkDimensions = dimensions;
	if (dimensions.x > 0 && dimensions.y > 0)
	{
		const iV_Image &bitmap = *drawResult.text.bitmap;
		const unsigned channels = bitmap.channels();
		const unsigned char *pixels = bitmap.bmp();
		int x0 = dimensions.x, y0 = dimensions.y, x1 = -1, y1 = -1;
		for (int y = 0; y < dimensions.y; ++y)
		{
			for (int x = 0; x < dimensions.x; ++x)
			{
				const unsigned char *pixel = pixels + (static_cast<size_t>(y) * dimensions.x + x) * channels;
				if (std::any_of(pixel, pixel + channels, [](unsigned char value) { return value != 0; }))
				{
					x0 = std::min(x0, x); x1 = std::max(x1, x);
					y0 = std::min(y0, y); y1 = std::max(y1, y);
				}
			}
		}
		if (x1 >= 0)
		{
			inkOffsets = offsets + Vector2i(x0, y0);
			inkDimensions = Vector2i(x1 - x0 + 1, y1 - y0 + 1);
		}
	}

	if (texture)
	{
		delete texture;
		texture = nullptr;
	}

	if (dimensions.x > 0 && dimensions.y > 0)
	{
		texture = gfx_api::context::get().createTextureForCompatibleImageUploads(1, *(drawResult.text.bitmap.get()), std::string("text::") + string.toUtf8());
		texture->upload(0u, *(drawResult.text.bitmap.get()));
	}
}

void WzText::redrawAndCacheText()
{
	drawAndCacheText(mText, mFontID);
}

WzText::WzText(const WzString &string, iV_fonts fontID)
{
	setText(string, fontID);
}

WzText::~WzText()
{
	if (texture)
		delete texture;
}

WzText& WzText::operator=(WzText&& other)
{
	if (this != &other)
	{
		// Free the existing texture, if any.
		if (texture)
		{
			delete texture;
		}

		// Get the other data
		texture = other.texture;
		mFontID = other.mFontID;
		mText = std::move(other.mText);
		mPtsAboveBase = other.mPtsAboveBase;
		mPtsBelowBase = other.mPtsBelowBase;
		mPtsLineSize = other.mPtsLineSize;
		mPixelsAscender = other.mPixelsAscender;
		mPixelsDescender = other.mPixelsDescender;
		offsets = other.offsets;
		dimensions = other.dimensions;
		inkOffsets = other.inkOffsets;
		inkDimensions = other.inkDimensions;
		mFontGeneration = other.mFontGeneration;
		mRenderingHorizScaleFactor = other.mRenderingHorizScaleFactor;
		mRenderingVertScaleFactor = other.mRenderingVertScaleFactor;
		layoutMetrics = other.layoutMetrics;
		mMaxWidth = other.mMaxWidth;
		mFit = other.mFit;
		mFitFromPixels = other.mFitFromPixels;
		mFitBelowPixels = other.mFitBelowPixels;

		// Reset other's texture
		other.texture = nullptr;
	}
	return *this;
}

WzText::WzText(WzText&& other)
{
	*this = std::move(other);
}

inline void WzText::updateCacheIfNecessary()
{
	if (mText.isEmpty())
	{
		return; // string is empty (or hasn't yet been set), thus changes have no effect
	}
	if (mFontGeneration != getFontGeneration(mFontID))
	{
		// The font's faces were recreated (ex. the text rendering scale factor changed), so the rendered (cached) text must be re-rendered.
		redrawAndCacheText();
	}
}

void WzText::renderClipped(Vector2f position, PIELIGHT colour, WzRect screenClippingRect, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	updateCacheIfNecessary();

	if (texture == nullptr)
	{
		// A texture will not always be created. (For example, if the rendered text is empty.)
		// No need to render if there's nothing to render.
		return;
	}

	Vector2f visualOrigin(position.x, position.y + mPtsAboveBase);
	int logicalDisplayWidth = static_cast<int>(dimensions.x / mRenderingHorizScaleFactor);
	int logicalDisplayHeight = static_cast<int>(dimensions.y / mRenderingVertScaleFactor);
	if (maxWidth > 0)
	{
		logicalDisplayWidth = std::min<int>(logicalDisplayWidth, maxWidth);
	}
	WzRect screenDrawRect(static_cast<int>(visualOrigin.x), static_cast<int>(visualOrigin.y), logicalDisplayWidth, logicalDisplayHeight); // screen coordinates
	WzRect clippingRect = screenDrawRect.intersectionWith(screenClippingRect.setWidth(screenClippingRect.width() - 1).setHeight(screenClippingRect.height() - 1));
	if (clippingRect.width() <= 0 || clippingRect.height() <= 0)
	{
		return;
	}
	clippingRect.translateBy(static_cast<int>(-visualOrigin.x), static_cast<int>(-visualOrigin.y)); // translate to 0,0 origin

	WzClippingRectF clippingRectInPixels(
		clippingRect.left() * mRenderingHorizScaleFactor,
		clippingRect.top() * mRenderingVertScaleFactor,
		clippingRect.width() * mRenderingHorizScaleFactor,
		clippingRect.height() * mRenderingVertScaleFactor
	);

	Vector2f logicalDrawSize(
		std::min(logicalDisplayWidth, clippingRect.width()),
		std::min(logicalDisplayHeight, clippingRect.height())
	);

	iV_DrawImageTextClipped(*texture, dimensions, position + Vector2f(clippingRect.x(), clippingRect.y()), Vector2f(offsets.x / mRenderingHorizScaleFactor, offsets.y / mRenderingVertScaleFactor), logicalDrawSize, 0.f, colour, clippingRectInPixels);
}

void WzText::render(Vector2f position, PIELIGHT colour, float rotation, int maxWidth, int maxHeight)
{
	updateCacheIfNecessary();

	if (texture == nullptr)
	{
		// A texture will not always be created. (For example, if the rendered text is empty.)
		// No need to render if there's nothing to render.
		return;
	}

	if (rotation != 0.f)
	{
		rotation = 180.f - rotation;
	}

	if (maxWidth <= 0 && maxHeight <= 0)
	{
		iV_DrawImageText(*texture, position, Vector2f(offsets.x / mRenderingHorizScaleFactor, offsets.y / mRenderingVertScaleFactor), Vector2f(dimensions.x / mRenderingHorizScaleFactor, dimensions.y / mRenderingVertScaleFactor), rotation, colour);
	}
	else
	{
		WzClippingRectF clippingRectInPixels(
			0.f, 0.f,
			(maxWidth > 0) ? ((float)maxWidth * mRenderingHorizScaleFactor) : dimensions.x,
			(maxHeight > 0) ? ((float)maxHeight * mRenderingVertScaleFactor) : dimensions.y
		);
		iV_DrawImageTextClipped(*texture, dimensions, position, Vector2f(offsets.x / mRenderingHorizScaleFactor, offsets.y / mRenderingVertScaleFactor), Vector2f((maxWidth > 0) ? maxWidth : dimensions.x / mRenderingHorizScaleFactor, (maxHeight > 0) ? maxHeight : dimensions.y / mRenderingVertScaleFactor), rotation, colour, clippingRectInPixels);
	}
}

void WzText::renderOutlined(int x, int y, PIELIGHT colour, PIELIGHT outlineColour)
{
	updateCacheIfNecessary();

	if (texture == nullptr)
	{
		return;
	}
	const Vector2f scale(mRenderingHorizScaleFactor, mRenderingVertScaleFactor);
	iV_DrawImageTextOutlined(*texture, Vector2f(x, y) + Vector2f(offsets) / scale, Vector2f(dimensions) / scale, colour, outlineColour);
}
