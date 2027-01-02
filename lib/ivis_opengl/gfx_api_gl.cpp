/*
	This file is part of Warzone 2100.
	Copyright (C) 2017-2026  Warzone 2100 Project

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
#include "lib/framework/wzapp.h"
#include "screen.h"
#include "gfx_api_gl.h"
#include "glrenderername.h"
#include "light_grid.h"
#include "shader_catalog.h"
#include "render_graph/pass_resolve.h"
#include "render_graph/scene_post_effects.h"
#include "lib/exceptionhandler/dumpinfo.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzpaths.h"
#include "lib/framework/stringsearch.h"
#include "piemode.h"

#include <vector>
#include <string>
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <unordered_set>
#include <unordered_map>
// On Fedora 40, GCC 14 produces false-positive warnings for -Walloc-zero
// when compiling <regex> with optimizations. Silence these warnings.
#if !defined(__clang__) && !defined(__INTEL_COMPILER) && defined(__GNUC__) && __GNUC__ >= 14 && defined(__OPTIMIZE__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Walloc-zero"
#endif
# include <regex>
#if !defined(__clang__) && !defined(__INTEL_COMPILER) && defined(__GNUC__) && __GNUC__ >= 14 && defined(__OPTIMIZE__)
# pragma GCC diagnostic pop
#endif
#include <limits>
#include <typeindex>
#include <sstream>
#include <fmt/format.h>
#include <fmt/xchar.h>

#include <glm/gtc/type_ptr.hpp>

#if defined(WZ_CC_MSVC) && defined(DEBUG)
#include <debugapi.h>
#endif

#if GL_KHR_debug && !defined(__EMSCRIPTEN__)
# define WZ_GL_KHR_DEBUG_SUPPORTED
#endif
#if !defined(__EMSCRIPTEN__)
# define WZ_GL_TIMER_QUERY_SUPPORTED
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten/html5_webgl.h>
# if defined(WZ_STATIC_GL_BINDINGS)
#  include <GLES2/gl2ext.h>
# endif

// forward-declarations
static std::unordered_set<std::string> enabledWebGLExtensions;
static bool initWebGLExtensions();

static int GLAD_GL_ES_VERSION_3_0 = 0;
static int GLAD_GL_EXT_texture_filter_anisotropic = 0;

#ifndef GL_COMPRESSED_RGB8_ETC2
# define GL_COMPRESSED_RGB8_ETC2 0x9274
#endif
#ifndef GL_COMPRESSED_RGBA8_ETC2_EAC
# define GL_COMPRESSED_RGBA8_ETC2_EAC 0x9278
#endif
#ifndef GL_COMPRESSED_R11_EAC
# define GL_COMPRESSED_R11_EAC 0x9270
#endif
#ifndef GL_COMPRESSED_RG11_EAC
# define GL_COMPRESSED_RG11_EAC 0x9272
#endif

#ifndef GL_COMPRESSED_RGBA_ASTC_4x4_KHR
# define GL_COMPRESSED_RGBA_ASTC_4x4_KHR 0x93B0
#endif

#ifndef GL_COMPRESSED_SRGB8_ETC2
# define GL_COMPRESSED_SRGB8_ETC2 0x9275
#endif
#ifndef GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC
# define GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC 0x9279
#endif
#ifndef GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR
# define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR 0x93D0
#endif

#ifndef GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
# define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT 0x8C4C
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT
# define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT
# define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif

#ifndef GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS
# define GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS 0x8DA8
#endif

#endif

struct OPENGL_DATA
{
	char vendor[256] = {};
	char renderer[256] = {};
	char version[256] = {};
	char GLSLversion[256] = {};
};
OPENGL_DATA opengl;

#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
static GLuint perfpos[PERF_COUNT] = {};
static bool perfStarted = false;
#endif

#if defined(WZ_DEBUG_GFX_API_LEAKS)
// Never destroyed, as static variables may own textures
static std::unordered_set<const gl_texture*>& debugLiveTextures = *new std::unordered_set<const gl_texture*>();
#endif

static bool glContextAlive = false;

#if !defined(WZ_STATIC_GL_BINDINGS)
PFNGLDRAWARRAYSINSTANCEDPROC wz_dyn_glDrawArraysInstanced = nullptr;
PFNGLDRAWELEMENTSINSTANCEDPROC wz_dyn_glDrawElementsInstanced = nullptr;
PFNGLVERTEXATTRIBDIVISORPROC wz_dyn_glVertexAttribDivisor = nullptr;
#else
#define wz_dyn_glDrawArraysInstanced glDrawArraysInstanced
#define wz_dyn_glDrawElementsInstanced glDrawElementsInstanced
#define wz_dyn_glVertexAttribDivisor glVertexAttribDivisor
#endif

static const GLubyte* wzSafeGlGetString(GLenum name);

static GLenum to_gl_internalformat(const gfx_api::pixel_format& format, bool gles)
{
	switch (format)
	{
		// UNCOMPRESSED FORMATS
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
			return GL_RGBA8;
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
			return GL_RGBA8; // must store as RGBA8
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
			return GL_RGB8;
		case gfx_api::pixel_format::FORMAT_RG8_UNORM:
#if !defined(__EMSCRIPTEN__)
			if (gles && GLAD_GL_EXT_texture_rg)
			{
				// the internal format is GL_RG_EXT
				return GL_RG_EXT;
			}
			else
#endif
			{
				// for Desktop OpenGL (or WebGL 2.0), use GL_RG8 for the internal format
				return GL_RG8;
			}
		case gfx_api::pixel_format::FORMAT_R8_UNORM:
#if !defined(__EMSCRIPTEN__)
			if ((!gles && GLAD_GL_VERSION_3_0) || (gles && GLAD_GL_ES_VERSION_3_0))
			{
				// OpenGL 3.0+ or OpenGL ES 3.0+
				return GL_R8;
			}
			else
			{
				// older version fallback
				// use GL_LUMINANCE because:
				// (a) it's available and
				// (b) it ensures the single channel value ends up in "red" so the shaders don't have to care
				return GL_LUMINANCE;
			}
#else
			// WebGL 2.0
			return GL_R8;
#endif
		case gfx_api::pixel_format::FORMAT_R16_UNORM:
			// desktop OpenGL only (not supported on OpenGL ES)
#if !defined(__EMSCRIPTEN__)
			return (!gles) ? GL_R16 : GL_INVALID_ENUM;
#else
			return GL_INVALID_ENUM;
#endif
		case gfx_api::pixel_format::FORMAT_RG16_UNORM:
			// desktop OpenGL only (not supported on OpenGL ES)
#if !defined(__EMSCRIPTEN__)
			return (!gles) ? GL_RG16 : GL_INVALID_ENUM;
#else
			return GL_INVALID_ENUM;
#endif
		// Render target color formats
		// (Nothing uploads pixels in these, but the surface allocator needs the mappings)
		case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
			return GL_RGB10_A2;
		case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT:
			return GL_RGBA16F;
		case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
			return GL_R11F_G11F_B10F;
		// COMPRESSED FORMAT
		case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM:
			return GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM:
			return GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM:
			return GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
		case gfx_api::pixel_format::FORMAT_R_BC4_UNORM:
#if defined(__EMSCRIPTEN__) && defined(GL_EXT_texture_compression_rgtc)
			return GL_COMPRESSED_RED_RGTC1_EXT;
#else
			return GL_COMPRESSED_RED_RGTC1;
#endif
		case gfx_api::pixel_format::FORMAT_RG_BC5_UNORM:
#if defined(__EMSCRIPTEN__) && defined(GL_EXT_texture_compression_rgtc)
			return GL_COMPRESSED_RED_GREEN_RGTC2_EXT;
#else
			return GL_COMPRESSED_RG_RGTC2;
#endif
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM:
			return GL_COMPRESSED_RGBA_BPTC_UNORM_EXT; // same value as GL_COMPRESSED_RGBA_BPTC_UNORM_ARB
		case gfx_api::pixel_format::FORMAT_RGB8_ETC1:
			return GL_ETC1_RGB8_OES;
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2:
			return GL_COMPRESSED_RGB8_ETC2;
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC:
			return GL_COMPRESSED_RGBA8_ETC2_EAC;
		case gfx_api::pixel_format::FORMAT_R11_EAC:
			return GL_COMPRESSED_R11_EAC;
		case gfx_api::pixel_format::FORMAT_RG11_EAC:
			return GL_COMPRESSED_RG11_EAC;
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM:
			return GL_COMPRESSED_RGBA_ASTC_4x4_KHR;
		// sRGB formats
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
			return GL_SRGB8_ALPHA8;
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
			return GL_SRGB8;
		case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB:
			return GL_COMPRESSED_SRGB_S3TC_DXT1_EXT;
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB:
			return GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT;
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB:
			return GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT;
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB:
			return GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_EXT; // same value as GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_ARB
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB:
			return GL_COMPRESSED_SRGB8_ETC2;
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB:
			return GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC;
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB:
			return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR;
		default:
			debug(LOG_FATAL, "Unrecognised pixel format");
	}
	return GL_INVALID_ENUM;
}

static GLenum to_gl_format(const gfx_api::pixel_format& format, bool gles)
{
	switch (format)
	{
		// UNCOMPRESSED FORMATS
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
			return GL_RGBA;
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
#if defined(__EMSCRIPTEN__)
			return GL_INVALID_ENUM;
#else
			return GL_BGRA;
#endif
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
			return GL_RGB;
		case gfx_api::pixel_format::FORMAT_RG8_UNORM:
#if !defined(__EMSCRIPTEN__)
			if (gles && GLAD_GL_EXT_texture_rg)
			{
				// the internal format is GL_RG_EXT
				return GL_RG_EXT;
			}
			else
#endif
			{
				// for Desktop OpenGL or WebGL 2.0, use GL_RG for the format
				return GL_RG;
			}
		case gfx_api::pixel_format::FORMAT_R8_UNORM:
#if !defined(__EMSCRIPTEN__)
			if ((!gles && GLAD_GL_VERSION_3_0) || (gles && GLAD_GL_ES_VERSION_3_0))
			{
				// OpenGL 3.0+ or OpenGL ES 3.0+
				return GL_RED;
			}
			else
			{
				// older version fallback
				// use GL_LUMINANCE because:
				// (a) it's available and
				// (b) it ensures the single channel value ends up in "red" so the shaders don't have to care
				return GL_LUMINANCE;
			}
#else
			// WebGL 2.0
			return GL_RED;
#endif
		case gfx_api::pixel_format::FORMAT_R16_UNORM:
			return (!gles) ? GL_RED : GL_INVALID_ENUM;
		case gfx_api::pixel_format::FORMAT_RG16_UNORM:
			return (!gles) ? GL_RG : GL_INVALID_ENUM;
		// Packed and float color, where the base format does not follow the internal format
		case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
		case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT:
			return GL_RGBA;
		case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
			return GL_RGB;
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
			return GL_RGBA;
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
			return GL_RGB;
		// COMPRESSED FORMAT
		default:
			return to_gl_internalformat(format, gles);
	}
	return GL_INVALID_ENUM;
}

static GLenum to_gl_pixel_data_type(const gfx_api::pixel_format& format)
{
	switch (format)
	{
		case gfx_api::pixel_format::FORMAT_R16_UNORM:
		case gfx_api::pixel_format::FORMAT_RG16_UNORM:
			return GL_UNSIGNED_SHORT;
		case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
			return GL_UNSIGNED_INT_2_10_10_10_REV;
		case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT:
			return GL_HALF_FLOAT;
		case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
			return GL_UNSIGNED_INT_10F_11F_11F_REV;
		default:
			return GL_UNSIGNED_BYTE;
	}
}

static GLenum to_gl(const gfx_api::context::buffer_storage_hint& hint)
{
	switch (hint)
	{
		case gfx_api::context::buffer_storage_hint::static_draw:
			return GL_STATIC_DRAW;
		case gfx_api::context::buffer_storage_hint::dynamic_draw:
			return GL_DYNAMIC_DRAW;
		case gfx_api::context::buffer_storage_hint::stream_draw:
			return GL_STREAM_DRAW;
		default:
			debug(LOG_FATAL, "Unsupported buffer hint");
	}
	return GL_INVALID_ENUM;
}

static GLenum to_gl(const gfx_api::buffer::usage& usage)
{
	switch (usage)
	{
		case gfx_api::buffer::usage::index_buffer:
			return GL_ELEMENT_ARRAY_BUFFER;
		case gfx_api::buffer::usage::vertex_buffer:
			return GL_ARRAY_BUFFER;
		case gfx_api::buffer::usage::storage_buffer:
#if !defined(WZ_STATIC_GL_BINDINGS)
			return GL_SHADER_STORAGE_BUFFER;
#else
			// the static GLES bindings lack GL_SHADER_STORAGE_BUFFER
			debug(LOG_FATAL, "Storage buffers are unavailable with static GLES bindings");
			break;
#endif
		default:
			debug(LOG_FATAL, "Unrecognised buffer usage");
	}
	return GL_INVALID_ENUM;
}

static GLenum to_gl(const gfx_api::primitive_type& primitive)
{
	switch (primitive)
	{
		case gfx_api::primitive_type::lines:
			return GL_LINES;
		case gfx_api::primitive_type::line_strip:
			return GL_LINE_STRIP;
		case gfx_api::primitive_type::triangles:
			return GL_TRIANGLES;
		case gfx_api::primitive_type::triangle_strip:
			return GL_TRIANGLE_STRIP;
		case gfx_api::primitive_type::patch_list_4:
#if !defined(WZ_STATIC_GL_BINDINGS)
			return GL_PATCHES;
#else
			// the static GLES bindings lack GL_PATCHES
			debug(LOG_FATAL, "Tessellation patches are unavailable with static GLES bindings");
			break;
#endif
		default:
			debug(LOG_FATAL, "Unrecognised primitive type");
	}
	return GL_INVALID_ENUM;
}

static GLenum to_gl(const gfx_api::index_type& index)
{
	switch (index)
	{
		case gfx_api::index_type::u16:
			return GL_UNSIGNED_SHORT;
		case gfx_api::index_type::u32:
			return GL_UNSIGNED_INT;
		default:
			debug(LOG_FATAL, "Unrecognised index type");
	}
	return GL_INVALID_ENUM;
}

static GLenum to_gl(const gfx_api::context::context_value property)
{
	switch (property)
	{
		case gfx_api::context::context_value::MAX_TEXTURE_SIZE:
			return GL_MAX_TEXTURE_SIZE;
		case gfx_api::context::context_value::MAX_SAMPLES:
			return GL_MAX_SAMPLES;
		case gfx_api::context::context_value::MAX_ARRAY_TEXTURE_LAYERS:
			return GL_MAX_ARRAY_TEXTURE_LAYERS;
		case gfx_api::context::context_value::MAX_VERTEX_ATTRIBS:
			return GL_MAX_VERTEX_ATTRIBS;
		default:
			debug(LOG_FATAL, "Unrecognised property type");
	}
	return GL_INVALID_ENUM;
}

// MARK: GL error handling helpers

// NOTE: Not to be used in critical code paths, but more for initialization
static bool _wzGLCheckErrors(int line, const char *function)
{
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (glGetError == nullptr)
	{
		// function not available? can't check...
		return true;
	}
#endif
	GLenum err = glGetError();
	if (err == GL_NO_ERROR)
	{
		return true;
	}

	// otherwise
	bool encounteredCriticalError = false;
	do
	{
		code_part part = LOG_ERROR;
		const char* errAsStr = "??";
		switch (err)
		{
			case GL_INVALID_ENUM:
				errAsStr = "GL_INVALID_ENUM";
				part = LOG_INFO;
				break;
			case GL_INVALID_VALUE:
				errAsStr = "GL_INVALID_VALUE";
				part = LOG_INFO;
				break;
			case GL_INVALID_OPERATION:
				errAsStr = "GL_INVALID_OPERATION";
				part = LOG_INFO;
				break;
			case GL_INVALID_FRAMEBUFFER_OPERATION:
				errAsStr = "GL_INVALID_FRAMEBUFFER_OPERATION";
				break;
			case GL_OUT_OF_MEMORY:
				errAsStr = "GL_OUT_OF_MEMORY";
				part = LOG_FATAL;
				// Once GL_OUT_OF_MEMORY is set, the state of the OpenGL context is *undefined*
				encounteredCriticalError = true;
				break;
#ifdef GL_STACK_UNDERFLOW
			case GL_STACK_UNDERFLOW:
				errAsStr = "GL_STACK_UNDERFLOW";
				encounteredCriticalError = true;
				break;
#endif
#ifdef GL_STACK_OVERFLOW
			case GL_STACK_OVERFLOW:
				errAsStr = "GL_STACK_OVERFLOW";
				encounteredCriticalError = true;
				break;
#endif
		}

		if (enabled_debug[part])
		{
			_debug(line, part, function, "Encountered OpenGL Error: %s", errAsStr);
		}
	} while ((err = glGetError()) != GL_NO_ERROR);

	return !encounteredCriticalError;
}

static void _wzGLClearErrors()
{
	// clear OpenGL error queue
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (glGetError != nullptr)
#endif
	{
		while(glGetError() != GL_NO_ERROR) { } // clear the OpenGL error queue
	}
}

// NOTE: Not to be used in critical code paths, but more for initialization
#define wzGLCheckErrors() _wzGLCheckErrors(__LINE__, __FUNCTION__);
#define wzGLClearErrors() _wzGLClearErrors()

// NOTE: Not to be used in critical code paths, but more for initialization
#define ASSERT_GL_NOERRORS_OR_RETURN(retval) \
	do { bool _wzeval = wzGLCheckErrors(); if (!_wzeval) { return retval; } } while (0)

// MARK: gl_gpurendered_texture

gl_gpurendered_texture::gl_gpurendered_texture()
{
	glGenTextures(1, &_id);
}

gl_gpurendered_texture::~gl_gpurendered_texture()
{
	if (!glContextAlive) { return; }
	glDeleteTextures(1, &_id);
}

void gl_gpurendered_texture::bind()
{
	glBindTexture((_isArray) ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, _id);
}

GLenum gl_gpurendered_texture::target() const
{
	return (_isArray) ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
}

unsigned gl_gpurendered_texture::id() const
{
	return _id;
}

size_t gl_gpurendered_texture::backend_internal_value() const
{
	// not currently used in GL backend
	return 0;
}

void gl_gpurendered_texture::unbind()
{
	glBindTexture((_isArray) ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, 0);
}

// MARK: gl_gpurendered_renderbuffer

gl_gpurendered_renderbuffer::~gl_gpurendered_renderbuffer()
{
	if (_id != 0 && glContextAlive)
	{
		glDeleteRenderbuffers(1, &_id);
		_id = 0;
	}
}

void gl_gpurendered_renderbuffer::bind()
{
	glBindRenderbuffer(GL_RENDERBUFFER, _id);
}

size_t gl_gpurendered_renderbuffer::backend_internal_value() const
{
	return 0;
}

// MARK: gl_pipeline_surface_proxy

gl_pipeline_surface_proxy::gl_pipeline_surface_proxy(GLPipelineSurfaceKind surfaceKind)
	: kind(surfaceKind)
{
}

gl_pipeline_surface_proxy::~gl_pipeline_surface_proxy() = default;

void gl_pipeline_surface_proxy::bind() { }

size_t gl_pipeline_surface_proxy::backend_internal_value() const
{
	return static_cast<size_t>(kind);
}

// MARK: gl_texture

gl_texture::gl_texture()
{
	glGenTextures(1, &_id);
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugLiveTextures.insert(this);
#endif
}

gl_texture::~gl_texture()
{
	if (!glContextAlive) { return; }
	glDeleteTextures(1, &_id);
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugLiveTextures.erase(this);
#endif
}

void gl_texture::bind()
{
	glBindTexture(GL_TEXTURE_2D, _id);
}

size_t gl_texture::backend_internal_value() const
{
	// not currently used in GL backend
	return 0;
}

void gl_texture::unbind()
{
	glBindTexture(GL_TEXTURE_2D, 0);
}

bool gl_texture::upload_internal(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);

	ASSERT(mip_level <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "mip_level (%zu) exceeds GLint max", mip_level);
	ASSERT(offset_x <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "offset_x (%zu) exceeds GLint max", offset_x);
	ASSERT(offset_y <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "offset_y (%zu) exceeds GLint max", offset_y);
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	ASSERT(image.data_size() <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "data_size (%zu) exceeds GLsizei max", image.data_size());
	bind();
	ASSERT(gfx_api::format_memory_size(image.pixel_format(), width, height) == image.data_size(), "data_size (%zu) does not match expected format_memory_size(%s, %zu, %zu)=%zu", image.data_size(), gfx_api::format_to_str(image.pixel_format()), width, height, gfx_api::format_memory_size(image.pixel_format(), width, height));
	if (is_uncompressed_format(image.pixel_format()))
	{
		glTexSubImage2D(GL_TEXTURE_2D, static_cast<GLint>(mip_level), static_cast<GLint>(offset_x), static_cast<GLint>(offset_y), static_cast<GLsizei>(width), static_cast<GLsizei>(height), to_gl_format(image.pixel_format(), gles), to_gl_pixel_data_type(image.pixel_format()), image.data());
	}
	else
	{
		ASSERT_OR_RETURN(false, offset_x == 0 && offset_y == 0, "Trying to upload compressed sub texture");
		GLenum glFormat = to_gl_internalformat(image.pixel_format(), gles);
		glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(mip_level), glFormat, static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0, static_cast<GLsizei>(image.data_size()), image.data());
	}
	unbind();
	return true;
}

bool gl_texture::upload(const size_t& mip_level, const iV_BaseImage& image)
{
	return upload_internal(mip_level, 0, 0, image);
}

bool gl_texture::upload_sub(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image)
{
	return upload_internal(mip_level, offset_x, offset_y, image);
}

unsigned gl_texture::id()
{
	return _id;
}

gfx_api::texture2dDimensions gl_texture::get_dimensions() const
{
	return {tex_width, tex_height};
}

// MARK: texture_array_mip_level_buffer

struct texture_array_mip_level_buffer
{
public:
	struct MipLevel
	{
		std::vector<uint8_t> buffer;
		size_t width = 0;
		size_t height = 0;
		size_t memorySizePerLayer = 0;
	};
private:
	size_t mip_levels;
	size_t layer_count;
	size_t width;
	size_t height;
	gfx_api::pixel_format internal_format;
	std::unordered_map<size_t, MipLevel> mipLevelDataBuffer;

private:
	MipLevel& getMipLevel(size_t mip_level)
	{
		auto it = mipLevelDataBuffer.find(mip_level);
		if (it != mipLevelDataBuffer.end())
		{
			return it->second;
		}
		MipLevel& level = mipLevelDataBuffer[mip_level];
		level.width = std::max<size_t>(1, width >> mip_level);
		level.height = std::max<size_t>(1, height >> mip_level);
		level.memorySizePerLayer = gfx_api::format_memory_size(internal_format, level.width, level.height);
		size_t mipLevelBufferSize = mipLevelDataBuffer[mip_level].memorySizePerLayer * layer_count;
		level.buffer.resize(mipLevelBufferSize);
		return level;
	}

public:
	texture_array_mip_level_buffer(const size_t& _mipmap_count, const size_t& _layer_count, const size_t& _width, const size_t& _height, const gfx_api::pixel_format& _internal_format)
	: mip_levels(_mipmap_count)
	, layer_count(_layer_count)
	, width(_width)
	, height(_height)
	, internal_format(_internal_format)
	{ }
public:

	bool copy_data_to_buffer(size_t mip_level, size_t layer, const void* data, size_t data_size)
	{
		ASSERT_OR_RETURN(false, mip_level < mip_levels, "Invalid mip_level (%zu)", mip_level);
		ASSERT_OR_RETURN(false, layer < layer_count, "Invalid layer (%zu)", layer);
		MipLevel& level = getMipLevel(mip_level);
		ASSERT_OR_RETURN(false, data_size == level.memorySizePerLayer, "Invalid data_size (%zu, expecting: %zu)", data_size, level.memorySizePerLayer);
		size_t startingBufferOffset = level.memorySizePerLayer * layer;
		memcpy(&(level.buffer[startingBufferOffset]), data, data_size);
		return true;
	}

	const MipLevel* get_mip_level(size_t mip_level) const
	{
		auto it = mipLevelDataBuffer.find(mip_level);
		if (it == mipLevelDataBuffer.end())
		{
			return nullptr;
		}
		return &(it->second);
	}

	const uint8_t* get_read_pointer(size_t mip_level) const
	{
		auto it = mipLevelDataBuffer.find(mip_level);
		if (it == mipLevelDataBuffer.end())
		{
			return nullptr;
		}
		return it->second.buffer.data();
	}

	size_t get_buffer_size(size_t mip_level, size_t layer) const
	{
		auto it = mipLevelDataBuffer.find(mip_level);
		if (it == mipLevelDataBuffer.end())
		{
			return 0;
		}
		return it->second.memorySizePerLayer;
	}

	void clear()
	{
		mipLevelDataBuffer.clear();
	}
};

// MARK: gl_texture_array

gl_texture_array::gl_texture_array()
{
	glGenTextures(1, &_id);
}

gl_texture_array::~gl_texture_array()
{
	if (glContextAlive)
	{
		glDeleteTextures(1, &_id);
	}
	delete pInternalBuffer;
}

void gl_texture_array::bind()
{
	glBindTexture(GL_TEXTURE_2D_ARRAY, _id);
}

void gl_texture_array::unbind()
{
	glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

size_t gl_texture_array::backend_internal_value() const
{
	// not currently used in GL backend
	return 0;
}

bool gl_texture_array::upload_internal(const size_t& layer, const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	ASSERT_OR_RETURN(false, mip_level < mip_count, "mip_level (%zu) >= mip_count (%zu)", mip_level, mip_count);
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);

	ASSERT(layer <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "layer (%zu) exceeds GLint max", layer);
	ASSERT(mip_level <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "mip_level (%zu) exceeds GLint max", mip_level);
	ASSERT(offset_x <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "offset_x (%zu) exceeds GLint max", offset_x);
	ASSERT(offset_y <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "offset_y (%zu) exceeds GLint max", offset_y);
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	ASSERT(image.data_size() <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "data_size (%zu) exceeds GLsizei max", image.data_size());
	bind();
	ASSERT(gfx_api::format_memory_size(image.pixel_format(), width, height) == image.data_size(), "data_size (%zu) does not match expected format_memory_size(%s, %zu, %zu)=%zu", image.data_size(), gfx_api::format_to_str(image.pixel_format()), width, height, gfx_api::format_memory_size(image.pixel_format(), width, height));

	// Copy to an internal buffer for upload on flush
	ASSERT_OR_RETURN(false, offset_x == 0 && offset_y == 0, "Trying to upload compressed sub texture");
	pInternalBuffer->copy_data_to_buffer(mip_level, layer, image.data(), image.data_size());

	unbind();
	return true;
}

bool gl_texture_array::upload_layer(const size_t& layer, const size_t& mip_level, const iV_BaseImage& image)
{
	return upload_internal(layer, mip_level, 0, 0, image);
}

unsigned gl_texture_array::id()
{
	return _id;
}

void gl_texture_array::flush()
{
	if (pInternalBuffer)
	{
		// If compressed texture, upload each mip level with glCompressedTexImage3D from the client-side buffer
		bind();
		for (size_t i = 0; i < mip_count; ++i)
		{
			const texture_array_mip_level_buffer::MipLevel* pLevel = pInternalBuffer->get_mip_level(i);
			if (!pLevel)
			{
				continue;
			}

			if (is_uncompressed_format(internal_format))
			{
				glTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(i), to_gl_internalformat(internal_format, gles), static_cast<GLsizei>(pLevel->width), static_cast<GLsizei>(pLevel->height), static_cast<GLsizei>(layer_count), 0, to_gl_format(internal_format, gles), GL_UNSIGNED_BYTE,  pLevel->buffer.data());
			}
			else
			{
				glCompressedTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(i), to_gl_internalformat(internal_format, gles), static_cast<GLsizei>(pLevel->width), static_cast<GLsizei>(pLevel->height), static_cast<GLsizei>(layer_count), 0, static_cast<GLsizei>(pLevel->buffer.size()), pLevel->buffer.data());
			}
		}
		unbind();
		pInternalBuffer->clear();
	}
}

// MARK: gl_buffer

gl_buffer::gl_buffer(const gfx_api::buffer::usage& usage, const gfx_api::context::buffer_storage_hint& hint)
: usage(usage)
, hint(hint)
{
	glGenBuffers(1, &buffer);
}

gl_buffer::~gl_buffer()
{
	if (!glContextAlive) { return; }
	glDeleteBuffers(1, &buffer);
}

void gl_buffer::bind()
{
	glBindBuffer(to_gl(usage), buffer);
}

void gl_buffer::unbind()
{
	glBindBuffer(to_gl(usage), 0);
}

void gl_buffer::upload(const size_t & size, const void * data)
{
	size_t current_FrameNum = gfx_api::context::get().current_FrameNum();
#if defined(DEBUG)
	ASSERT(lastUploaded_FrameNum != current_FrameNum, "Attempt to upload to buffer more than once per frame");
#endif
	lastUploaded_FrameNum = current_FrameNum;

	ASSERT(size > 0, "Attempt to upload buffer of size 0");
	glBindBuffer(to_gl(usage), buffer);
	glBufferData(to_gl(usage), size, data, to_gl(hint));
	buffer_size = size;
	glBindBuffer(to_gl(usage), 0);
}

void gl_buffer::update(const size_t & start, const size_t & size, const void * data, const update_flag flag)
{
	size_t current_FrameNum = gfx_api::context::get().current_FrameNum();
#if defined(DEBUG)
	ASSERT(flag == update_flag::non_overlapping_updates_promise || (lastUploaded_FrameNum != current_FrameNum), "Attempt to upload to buffer more than once per frame");
#endif
	lastUploaded_FrameNum = current_FrameNum;

	ASSERT(start < buffer_size, "Starting offset (%zu) is past end of buffer (length: %zu)", start, buffer_size);
	ASSERT(start + size <= buffer_size, "Attempt to write past end of buffer");
	if (size == 0)
	{
		debug(LOG_WARNING, "Attempt to update buffer with 0 bytes of new data");
		return;
	}
	glBindBuffer(to_gl(usage), buffer);
	glBufferSubData(to_gl(usage), start, size, data);
	glBindBuffer(to_gl(usage), 0);
}

size_t gl_buffer::current_buffer_size()
{
	return buffer_size;
}

// MARK: gl_pipeline_state_object

enum SHADER_VERSION_ES
{
	VERSION_ES_100,
	VERSION_ES_300,
	VERSION_ES_310
};

// Terrain (including tess baked maps + contact shadow) claims units 0 to 13, so the light
// data samplers sit above that and still inside the required 16 minimum.
constexpr GLint lightDataTextureUnit = 14;
constexpr GLint lightIndexTextureUnit = 15;
// 16 per stage is the minimum every target guarantees
static_assert(lightDataTextureUnit < 16 && lightIndexTextureUnit < 16,
	"Light data samplers must stay inside the 16 texture image units the spec minimum guarantees");
static_assert(lightDataTextureUnit != lightIndexTextureUnit, "Light data samplers need distinct units");

// Storage buffer bindings are a namespace of their own, so these do not compete with the
// texture units above or with any uniform block binding.
// Bound from here rather than declared in the shader.
constexpr GLuint lightDataStorageBinding = 0;
constexpr GLuint lightIndexStorageBinding = 1;
// Compute storage buffers share these binding points and start after the light blocks, on every context
// (including GLES, where the light blocks are never bound). Storage images use image units, a separate table,
// and take their slot as the unit. Desktop 4.3 guarantees only 8 of each (GLES 3.1: 4), so Vulkan's binding
// numbers (16+, 32+) can't be reused.
constexpr GLuint computeStorageBufferBindingBase = lightIndexStorageBinding + 1;
static GLuint glComputeStorageBufferBinding(size_t slot)
{
	return computeStorageBufferBindingBase + static_cast<GLuint>(slot);
}
static const std::vector<std::pair<const char*, GLuint>> lightStorageBlocks = {
	{"lightData", lightDataStorageBinding}, {"lightIndexData", lightIndexStorageBinding}
};
static const std::vector<std::tuple<std::string, GLint>> lightDataSamplers = {
	{"lightDataBuffer", lightDataTextureUnit}, {"lightIndexBuffer", lightIndexTextureUnit}
};
static const std::vector<std::tuple<std::string, GLint>> lightTextureSamplers = {
	{"lightDataTexture", lightDataTextureUnit}, {"lightIndexTexture", lightIndexTextureUnit}
};
// The shaders have the same width in wzLightGridData()
constexpr GLsizei lightIndexTextureWidth = 256;

static std::string gl_stage_path(const gfx_api::shader_program_desc& desc, gfx_api::shader_stage_kind kind)
{
	const gfx_api::shader_stage_file* stage = gfx_api::find_stage(desc, kind);
	if (stage == nullptr || stage->basename == nullptr)
	{
		return {};
	}
	return gfx_api::gl_shader_path(stage->basename);
}

static SHADER_VERSION_ES to_gl_es_version(gfx_api::shader_es_version version)
{
	switch (version)
	{
	case gfx_api::shader_es_version::es_100:
		return VERSION_ES_100;
	case gfx_api::shader_es_version::es_300:
		return VERSION_ES_300;
	case gfx_api::shader_es_version::es_310:
		return VERSION_ES_310;
	}
	return VERSION_ES_300;
}

enum SHADER_VERSION
{
	VERSION_120,
	VERSION_130,
	VERSION_140,
	VERSION_150_CORE,
	VERSION_330_CORE,
	VERSION_400_CORE,
	VERSION_410_CORE,
	VERSION_FIXED_IN_FILE,
	VERSION_AUTODETECT_FROM_LEVEL_LOAD
};

const char * shaderVersionString(SHADER_VERSION version)
{
	switch(version)
	{
		case VERSION_120:
			return "#version 120\n";
		case VERSION_130:
			return "#version 130\n";
		case VERSION_140:
			return "#version 140\n";
		case VERSION_150_CORE:
			return "#version 150 core\n";
		case VERSION_330_CORE:
			return "#version 330 core\n";
		case VERSION_400_CORE:
			return "#version 400 core\n";
		case VERSION_410_CORE:
			return "#version 410 core\n";
		case VERSION_AUTODETECT_FROM_LEVEL_LOAD:
			return "";
		case VERSION_FIXED_IN_FILE:
			return "";
			// Deliberately omit "default:" case to trigger a compiler warning if the SHADER_VERSION enum is expanded but the new cases aren't handled here
	}
	return ""; // Should not not reach here - silence a GCC warning
}

const char * shaderVersionString(SHADER_VERSION_ES version)
{
	switch(version)
	{
		case VERSION_ES_100:
			return "#version 100\n";
		case VERSION_ES_300:
			return "#version 300 es\n";
		case VERSION_ES_310:
			return "#version 310 es\n";
			// Deliberately omit "default:" case to trigger a compiler warning if the SHADER_VERSION_ES enum is expanded but the new cases aren't handled here
	}
	return ""; // Should not reach here - silence a GCC warning
}

GLint wz_GetGLIntegerv(GLenum pname, GLint defaultValue = 0)
{
	GLint retVal = defaultValue;
#if !defined(WZ_STATIC_GL_BINDINGS)
	ASSERT_OR_RETURN(retVal, glGetIntegerv != nullptr, "glGetIntegerv is null");
	if (glGetError != nullptr)
#endif
	{
		while(glGetError() != GL_NO_ERROR) { } // clear the OpenGL error queue
	}
	glGetIntegerv(pname, &retVal);
	GLenum err = GL_NO_ERROR;
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (glGetError != nullptr)
#endif
	{
		err = glGetError();
	}
	if (err != GL_NO_ERROR)
	{
		retVal = defaultValue;
	}
	return retVal;
}

SHADER_VERSION getMinimumShaderVersionForCurrentGLContext()
{
	// Determine the shader version directive we should use by examining the current OpenGL context
	GLint gl_majorversion = wz_GetGLIntegerv(GL_MAJOR_VERSION, 0);
	GLint gl_minorversion = wz_GetGLIntegerv(GL_MINOR_VERSION, 0);

	SHADER_VERSION version = VERSION_120; // for OpenGL < 3.2, we default to VERSION_120 shaders
	if ((gl_majorversion > 3) || ((gl_majorversion == 3) && (gl_minorversion >= 2)))
	{
		// OpenGL 3.2+
		// Since WZ only supports Core contexts with OpenGL 3.2+, we cannot use the version_120 directive
		// (which only works in compatibility contexts). Instead, use GLSL version "150 core".
		version = VERSION_150_CORE;
	}
	return version;
}

SHADER_VERSION getMaximumShaderVersionForCurrentGLContext(SHADER_VERSION minSupportedShaderVersion = VERSION_120, SHADER_VERSION maxSupportedShaderVersion = VERSION_410_CORE)
{
	ASSERT(minSupportedShaderVersion <= maxSupportedShaderVersion, "minSupportedShaderVersion > maxSupportedShaderVersion");

	// Instead of querying the GL_SHADING_LANGUAGE_VERSION string and trying to parse it,
	// which is rife with difficulties because drivers can report very different strings (and formats),
	// use the known (and explicit) mapping table between OpenGL version and supported GLSL version.

	GLint gl_majorversion = wz_GetGLIntegerv(GL_MAJOR_VERSION, 0);
	GLint gl_minorversion = wz_GetGLIntegerv(GL_MINOR_VERSION, 0);

	// For OpenGL < 3.2, default to VERSION_120 shaders
	SHADER_VERSION version = VERSION_120;
	if(gl_majorversion == 3)
	{
		switch(gl_minorversion)
		{
			case 0: // 3.0 => 1.30
				version = VERSION_130;
				break;
			case 1: // 3.1 => 1.40
				version = VERSION_140;
				break;
			case 2: // 3.2 => 1.50
				version = VERSION_150_CORE;
				break;
			case 3: // 3.3 => 3.30
				version = VERSION_330_CORE;
				break;
			default:
				// Return the 3.3 value
				version = VERSION_330_CORE;
				break;
		}
	}
	else if (gl_majorversion == 4)
	{
		switch(gl_minorversion)
		{
			case 0: // 4.0 => 4.00
				version = VERSION_400_CORE;
				break;
			case 1: // 4.1 => 4.10
				version = VERSION_410_CORE;
				break;
			default:
				// Return the 4.1 value
				// NOTE: Nothing above OpenGL 4.1 is supported on macOS
				version = VERSION_410_CORE;
				break;
		}
	}
	else if (gl_majorversion > 4)
	{
		// Return the OpenGL 4.1 value (for now)
		version = VERSION_410_CORE;
	}

	version = std::max(version, minSupportedShaderVersion);
	version = std::min(version, maxSupportedShaderVersion);

	return version;
}

SHADER_VERSION_ES getMaximumShaderVersionForCurrentGLESContext(SHADER_VERSION_ES minSupportedShaderVersion = VERSION_ES_100, SHADER_VERSION_ES maxSupportedShaderVersion = VERSION_ES_300)
{
	ASSERT(minSupportedShaderVersion <= maxSupportedShaderVersion, "minSupportedShaderVersion > maxSupportedShaderVersion");

	// Instead of querying the GL_SHADING_LANGUAGE_VERSION string and trying to parse it,
	// which is rife with difficulties because drivers can report very different strings (and formats),
	// use the known (and explicit) mapping table between OpenGL version and supported GLSL version.

	GLint gl_majorversion = wz_GetGLIntegerv(GL_MAJOR_VERSION, 0);
	GLint gl_minorversion = wz_GetGLIntegerv(GL_MINOR_VERSION, 0);

	// For OpenGL ES < 3.0, default to VERSION_ES_100 shaders
	SHADER_VERSION_ES version = VERSION_ES_100;
	if (gl_majorversion == 3)
	{
		version = (gl_minorversion >= 1) ? VERSION_ES_310 : VERSION_ES_300;
	}
	else if (gl_majorversion > 3)
	{
		version = VERSION_ES_310;
	}

	version = std::max(version, minSupportedShaderVersion);
	version = std::min(version, maxSupportedShaderVersion);

	return version;
}

gl_pipeline_state_object::gl_pipeline_state_object(gl_context& ctx, const gfx_api::pipeline_create_info& createInfo, const gfx_api::lighting_constants& shadowConstants) :
desc(createInfo.state_desc), vertex_buffer_desc(createInfo.attribute_descriptions)
{
	std::string vertexShaderHeader;
	std::string tessShaderHeader;
	std::string fragmentShaderHeader;

	const gfx_api::shader_program_desc& programInfo = gfx_api::shader_catalog(createInfo.shader_mode);
	const bool hasTessStages = gfx_api::shader_has_tessellation(programInfo);
	ASSERT(!hasTessStages || ctx.supportsTessellationShaders(), "Tessellation pipeline requested without tessellation support: %s", programInfo.friendly_name);

	if (!ctx.gles)
	{
		// Determine the shader version directive we should use by examining the current OpenGL context
		// (The built-in shaders support (and have been tested with) VERSION_140, VERSION_150_CORE, VERSION_330_CORE)
		const char *shaderVersionStr = shaderVersionString(getMaximumShaderVersionForCurrentGLContext(VERSION_140, VERSION_330_CORE));

		vertexShaderHeader = shaderVersionStr;
		fragmentShaderHeader = shaderVersionStr;

		if (hasTessStages)
		{
#if !defined(WZ_STATIC_GL_BINDINGS)
			if (GLAD_GL_VERSION_4_0)
#else
			if (false)
#endif
			{
				// Tessellation stages are core with GLSL >= 4.00, and all stages of the program must match versions
				const char *tessVersionStr = shaderVersionString(getMaximumShaderVersionForCurrentGLContext(VERSION_400_CORE, VERSION_410_CORE));
				vertexShaderHeader = tessVersionStr;
				tessShaderHeader = tessVersionStr;
				fragmentShaderHeader = tessVersionStr;
			}
			else
			{
				// GL < 4.0 with GL_ARB_tessellation_shader: keep the context's GLSL version,
				// and enable the extension in the tessellation stages
				tessShaderHeader = shaderVersionStr;
				tessShaderHeader += "#extension GL_ARB_tessellation_shader : require\n";
			}
		}

		// Storage buffers are core only from GLSL 430, and the readonly qualifier the shader puts on them only from GLSL 420,
		// so both extensions have to be requested.
		// The directives must follow the version directive and precede everything else, which is why they go in the header
		// instead of the shader (and they go after the block above because it rebuilds the header).
		if (ctx.lightDataTransport() == gfx_api::data_buffer_transport::storage_buffer)
		{
			for (std::string* header : {&vertexShaderHeader, &fragmentShaderHeader})
			{
				*header += "#extension GL_ARB_shader_storage_buffer_object : require\n";
				*header += "#extension GL_ARB_shader_image_load_store : require\n";
			}
		}
	}
	else
	{
		// Determine the shader version directive we should use by examining the current OpenGL ES context
		// (The built-in shaders support (and have been tested with) VERSION_ES_100 and VERSION_ES_300,
		// individual programs can opt in to higher versions via shader_program_desc::max_es)
		const char *shaderVersionStr = shaderVersionString(getMaximumShaderVersionForCurrentGLESContext(VERSION_ES_300, to_gl_es_version(programInfo.max_es)));

		vertexShaderHeader = shaderVersionStr;
		fragmentShaderHeader = shaderVersionStr;
		// OpenGL ES Shading Language - 4. Variables and Types - pp. 35-36
		// https://www.khronos.org/registry/gles/specs/2.0/GLSL_ES_Specification_1.0.17.pdf?#page=41
		//
		// > The fragment language has no default precision qualifier for floating point types.
		// > Hence for float, floating point vector and matrix variable declarations, either the
		// > declaration must include a precision qualifier or the default float precision must
		// > have been previously declared.
#if defined(__EMSCRIPTEN__)
		vertexShaderHeader += "precision highp float;\n";
		fragmentShaderHeader += "precision highp float;precision highp int;\n";
#else
		fragmentShaderHeader += "#if GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\nprecision highp int;\n#else\nprecision mediump float;\n#endif\n";
#endif
		fragmentShaderHeader += "#if __VERSION__ >= 300 || defined(GL_EXT_texture_array)\nprecision lowp sampler2DArray;\n#endif\n";
		fragmentShaderHeader += "#if __VERSION__ >= 300\nprecision lowp sampler2DShadow;\nprecision lowp sampler2DArrayShadow;\n#endif\n";
	}

	for (const auto& texture : createInfo.texture_desc)
	{
		ASSERT(texture.glsl_name != nullptr && texture.glsl_name[0] != '\0',
			"%s texture unit %zu is missing a GLSL sampler name", programInfo.friendly_name, texture.id);
		ASSERT(texture.id != static_cast<size_t>(lightDataTextureUnit) && texture.id != static_cast<size_t>(lightIndexTextureUnit),
			"%s binds %s to texture unit %zu, which the light data samplers reserve",
			programInfo.friendly_name, texture.glsl_name, texture.id);
	}

	// Recipe samplers first; light data samplers only exist in a program built for the buffer texture or texture transport.
	std::vector<std::tuple<std::string, GLint>> samplersToBind;
	samplersToBind.reserve(createInfo.texture_desc.size() + lightDataSamplers.size());
	for (const auto& texture : createInfo.texture_desc)
	{
		samplersToBind.emplace_back(texture.glsl_name, static_cast<GLint>(texture.id));
	}
	if (ctx.lightDataTransport() == gfx_api::data_buffer_transport::texel_buffer)
	{
		samplersToBind.insert(samplersToBind.end(), lightDataSamplers.begin(), lightDataSamplers.end());
	}
	else if (ctx.lightDataTransport() == gfx_api::data_buffer_transport::texture)
	{
		samplersToBind.insert(samplersToBind.end(), lightTextureSamplers.begin(), lightTextureSamplers.end());
	}

	build_program(ctx,
				  programInfo.friendly_name,
				  vertexShaderHeader.c_str(),
				  gl_stage_path(programInfo, gfx_api::shader_stage_kind::vertex),
				  tessShaderHeader.c_str(),
				  gl_stage_path(programInfo, gfx_api::shader_stage_kind::tess_control),
				  gl_stage_path(programInfo, gfx_api::shader_stage_kind::tess_eval),
				  fragmentShaderHeader.c_str(),
				  gl_stage_path(programInfo, gfx_api::shader_stage_kind::fragment),
				  samplersToBind,
				  shadowConstants);

	// Constants travel as std140 uniform blocks: slot order matches the pipeline's
	// constant buffer order, so no per type binding table is involved.
	ASSERT(createInfo.uniform_block_names.size() == createInfo.uniform_blocks.size(),
		"%s declares %zu uniform blocks but the pipeline supplies %zu constant buffers",
		programInfo.friendly_name, createInfo.uniform_block_names.size(), createInfo.uniform_blocks.size());
	if (!setupUniformBlocks(ctx, createInfo.uniform_block_names, programInfo.friendly_name))
	{
		broken = true;
	}
	uniformBlockTypes = createInfo.uniform_blocks;
	for (size_t slot = 0; slot < createInfo.uniform_block_names.size(); ++slot)
	{
		uniform_bind_functions.push_back([this, slot](const void* buffer, size_t size) {
			this->uploadUniformBlock(slot, buffer, size);
		});
	}
}

void gl_pipeline_state_object::set_constants(const void* buffer, const size_t& size)
{
	uniform_bind_functions[0](buffer, size);
}

void gl_pipeline_state_object::set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks)
{
	for (size_t i = 0, e = uniform_blocks.size(); i < e && (first + i) < uniform_bind_functions.size(); ++i)
	{
		const auto& uniform_bind_function = uniform_bind_functions[first + i];
		auto* buffer = std::get<0>(uniform_blocks[i]);
		if (buffer == nullptr)
		{
			continue;
		}
		uniform_bind_function(buffer, std::get<1>(uniform_blocks[i]));
	}
}


void gl_pipeline_state_object::bind()
{
	glUseProgram(program);

	// Restore this pipeline's own ranges, in case another pipeline has bound something
	// else to the same binding indices since this pipeline last did.
	for (size_t slot = 0; slot < uniformBlockRanges.size(); ++slot)
	{
		const auto& range = uniformBlockRanges[slot];
		if (range.first.valid() && owningContext != nullptr)
		{
			owningContext->bindUniformRange(static_cast<GLuint>(slot), range.first.buffer, range.first.offset, range.second);
		}
	}

	switch (desc.blend_state)
	{
		case REND_OPAQUE:
			glDisable(GL_BLEND);
			break;

		case REND_ALPHA:
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			break;

		case REND_ADDITIVE:
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE);
			break;

		case REND_MULTIPLICATIVE:
			glEnable(GL_BLEND);
			glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
			break;

		case REND_PREMULTIPLIED:
			glEnable(GL_BLEND);
			glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			break;

		case REND_ACCUMULATE:
			glEnable(GL_BLEND);
			glBlendFunc(GL_ONE, GL_ONE);
			break;

		case REND_TEXT:
			glEnable(GL_BLEND);
			glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA /* Should be GL_ONE_MINUS_SRC1_COLOR, if supported. Also, gl_FragData[1] then needs to be set in text.frag. */);
			break;
	}

	switch (desc.depth_mode)
	{
		case DEPTH_CMP_LEQ_WRT_OFF:
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			glDepthMask(GL_FALSE);
			break;
		case DEPTH_CMP_LEQ_WRT_ON:
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			glDepthMask(GL_TRUE);
			break;
		case DEPTH_CMP_ALWAYS_WRT_ON:
			// (Disabling GL_DEPTH_TEST would also disable depth writes)
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_ALWAYS);
			glDepthMask(GL_TRUE);
			break;

		case DEPTH_CMP_ALWAYS_WRT_OFF:
			glDisable(GL_DEPTH_TEST);
			glDepthMask(GL_FALSE);
			break;
	}

	glColorMask(
		(desc.output_mask & 0x01) ? GL_TRUE : GL_FALSE,
		(desc.output_mask & 0x02) ? GL_TRUE : GL_FALSE,
		(desc.output_mask & 0x04) ? GL_TRUE : GL_FALSE,
		(desc.output_mask & 0x08) ? GL_TRUE : GL_FALSE);

	if (desc.offset)
		glEnable(GL_POLYGON_OFFSET_FILL);
	else
		glDisable(GL_POLYGON_OFFSET_FILL);

	switch (desc.stencil)
	{
		case gfx_api::stencil_mode::stencil_shadow_quad:
			glEnable(GL_STENCIL_TEST);
			glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
			glStencilMask(~0);
			glStencilFunc(GL_LESS, 0, ~0);
			break;
		case gfx_api::stencil_mode::stencil_shadow_silhouette:
			glEnable(GL_STENCIL_TEST);
			glStencilMask(~0);
			glStencilOpSeparate(GL_BACK, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
			glStencilOpSeparate(GL_FRONT, GL_KEEP, GL_KEEP, GL_DECR_WRAP);
			glStencilFunc(GL_ALWAYS, 0, ~0);

			break;
		case gfx_api::stencil_mode::stencil_disabled:
			glDisable(GL_STENCIL_TEST);
			//glDisable(GL_STENCIL_TEST_TWO_SIDE_EXT);
			break;
	}

	switch (desc.cull)
	{
		case gfx_api::cull_mode::back:
			glEnable(GL_CULL_FACE);
			glCullFace(GL_FRONT);
			break;
		case gfx_api::cull_mode::shadow_mapping:
		case gfx_api::cull_mode::front:
			glEnable(GL_CULL_FACE);
			glCullFace(GL_BACK);
			break;
		case gfx_api::cull_mode::none:
			glDisable(GL_CULL_FACE);
			break;
	}
}

// Read shader into text buffer
std::string gl_pipeline_state_object::readShaderBuf(const std::string& name, std::vector<std::string> ancestorIncludePaths)
{
	PHYSFS_file	*fp;
	int	filesize;
	char *buffer;

	fp = PHYSFS_openRead(name.c_str());
	if (fp == nullptr)
	{
		debug(LOG_FATAL, "Failed to read required shader file: %s\nPlease remove any mods and/or reinstall Warzone 2100.", name.c_str());
		return "";
	}
	debug(LOG_3D, "Reading...[directory: %s] %s", PHYSFS_getRealDir(name.c_str()), name.c_str());
	filesize = PHYSFS_fileLength(fp);
	buffer = (char *)malloc(filesize + 1);
	if (buffer)
	{
		WZ_PHYSFS_readBytes(fp, buffer, filesize);
		buffer[filesize] = '\0';
	}
	PHYSFS_close(fp);

	std::string strResult;
	if (buffer)
	{
		strResult = buffer;
		free(buffer);
	}

	std::vector<std::string> ancestorIncludesPlusMe = ancestorIncludePaths;
	ancestorIncludesPlusMe.push_back(name);
	patchShaderHandleIncludes(strResult, ancestorIncludesPlusMe);

	return strResult;
}

static bool regex_replace_func(std::string& input, const std::regex& re, const std::function<std::string (const std::smatch& match)>& replaceFunc, std::regex_constants::match_flag_type flags = std::regex_constants::match_default)
{
	std::string result;
	auto m = std::sregex_iterator(input.begin(), input.end(), re, flags);
	auto end = std::sregex_iterator();
	auto last_m = m;
	size_t num_replacements = 0;

	auto out = std::back_inserter(result);

	for (; m != end; ++m)
	{
		out = std::copy(m->prefix().first, m->prefix().second, out);
		out = m->format(out, replaceFunc(*m), flags);
		last_m = m;
		++num_replacements;
	}

	if (num_replacements == 0)
	{
		return false;
	}

	out = std::copy(last_m->suffix().first, last_m->suffix().second, out);

	input = std::move(result);

	return true;
}

void gl_pipeline_state_object::patchShaderHandleIncludes(std::string& shaderStr, std::vector<std::string> ancestorIncludePaths)
{
	ASSERT_OR_RETURN(, !ancestorIncludePaths.empty(), "No ancestors?");

	const auto re = std::regex("\\s*#include\\s+(\\\".*\\\")\\s*", std::regex_constants::ECMAScript);

	// compute parent path basedir
	auto parentPathInfo = WzPathInfo::fromPlatformIndependentPath(ancestorIncludePaths.back());

	regex_replace_func(shaderStr, re, [&parentPathInfo, &ancestorIncludePaths](const std::smatch& match) -> std::string {
		std::string relativeIncludePath = match.str(1);

		// remove any surrounding " "
		relativeIncludePath.erase(relativeIncludePath.begin(), std::find_if(relativeIncludePath.begin(), relativeIncludePath.end(), [](char ch) {
			return ch != '"';
		}));
		relativeIncludePath.erase(std::find_if(relativeIncludePath.rbegin(), relativeIncludePath.rend(), [](char ch) {
			return ch != '"';
		}).base(), relativeIncludePath.end());

		std::string fullIncludePath = parentPathInfo.path() + "/" + relativeIncludePath;

		if (ancestorIncludePaths.size() > 5)
		{
			debug(LOG_ERROR, "Nested includes depth > 5 - not loading: %s", fullIncludePath.c_str());
			return "\n";
		}

		return "\n" + readShaderBuf(fullIncludePath, ancestorIncludePaths) + "\n";
	});
}

// Retrieve shader compilation errors
void gl_pipeline_state_object::printShaderInfoLog(code_part part, GLuint shader)
{
	GLint infologLen = 0;

	glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &infologLen);
	if (infologLen > 0)
	{
		GLint charsWritten = 0;
		GLchar *infoLog = (GLchar *)malloc(infologLen);

		glGetShaderInfoLog(shader, infologLen, &charsWritten, infoLog);

		// Display log in VS output log
#if defined(WZ_CC_MSVC) && defined(DEBUG)
		OutputDebugStringA(infoLog);
#endif

		debug(part, "Shader info log: %s", infoLog);
		free(infoLog);
	}
}

// Retrieve shader linkage errors
void gl_pipeline_state_object::printProgramInfoLog(code_part part, GLuint program)
{
	GLint infologLen = 0;

	glGetProgramiv(program, GL_INFO_LOG_LENGTH, &infologLen);
	if (infologLen > 0)
	{
		GLint charsWritten = 0;
		GLchar *infoLog = (GLchar *)malloc(infologLen);

		glGetProgramInfoLog(program, infologLen, &charsWritten, infoLog);
		debug(part, "Program info log: %s", infoLog);
		free(infoLog);
	}
}

// Blocks start at a size that covers a typical frame's constants
// (the chaining path exists to ensure correctness)
static constexpr GLsizeiptr WZ_UNIFORM_BLOCK_MIN_SIZE = 256 * 1024;

// Whether to write constants through a mapped range instead of glBufferSubData (if available).
// How much this matters depends entirely on the driver: writing a range of a buffer that draws
// recorded earlier in the frame are still reading leaves the driver free to stall.
// Mapping is therefore the default wherever it exists, which excludes WebGL 2.
static constexpr bool WZ_UNIFORM_BLOCK_USE_MAPPING = true;

#if !defined(WZ_STATIC_GL_BINDINGS)
// Unified glBufferStorage entry point:
// ARB_buffer_storage (desktop GL) and EXT_buffer_storage (OpenGL ES 3.1+) share the same signature,
// and the *_EXT map-flag values alias the core ones.
static PFNGLBUFFERSTORAGEPROC wz_glBufferStorageUnified = nullptr;

// Storage and map flags for the persistently mapped uniform ring:
// - write-only streaming
// - coherent, so writes issued before a draw are visible to it without explicit flushes
static constexpr GLbitfield WZ_UNIFORM_BLOCK_PERSISTENT_FLAGS =
	GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
#endif

static const char* uniformBlockWriteMethodName(gl_context::UniformBlockWriteMethod method)
{
	switch (method)
	{
		case gl_context::UniformBlockWriteMethod::BufferSubData: return "glBufferSubData";
		case gl_context::UniformBlockWriteMethod::MapRange: return "mapped ranges";
		case gl_context::UniformBlockWriteMethod::PersistentMap: return "persistently-mapped storage";
	}
	return "unknown";
}

void gl_context::bindUniformRange(GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size)
{
	if (index >= boundUniformRanges.size())
	{
		boundUniformRanges.resize(index + 1);
	}
	auto& current = boundUniformRanges[index];
	if (current.buffer == buffer && current.offset == offset && current.size == size)
	{
		return;
	}
	if (buffer == 0)
	{
		// glBindBufferRange rejects a zero buffer with a zero size, so unbind through glBindBufferBase
		glBindBufferBase(GL_UNIFORM_BUFFER, index, 0);
	}
	else
	{
		glBindBufferRange(GL_UNIFORM_BUFFER, index, buffer, offset, size);
	}
	current = BoundUniformRange{buffer, offset, size};
}

void gl_uniform_block_allocator::init(GLint offsetAlignment, GLsizeiptr minimumBlockSize_, bool persistentMapped_)
{
	alignment = std::max<GLint>(offsetAlignment, 1);
	minimumBlockSize = minimumBlockSize_;
	minimumFirstBlockSize = minimumBlockSize_;
	persistentMappedMode = persistentMapped_;
}

void gl_uniform_block_allocator::allocateNewBlock(GLsizeiptr minimumSize)
{
	// Each new block covers everything allocated so far, so an overrun settles quickly
	GLsizeiptr newBlockSize = std::max({minimumSize, blocks.empty() ? minimumFirstBlockSize : GLsizeiptr(0), minimumBlockSize, totalCapacity});

	Block newBlock;
	newBlock.size = newBlockSize;
	glGenBuffers(1, &newBlock.buffer);
	glBindBuffer(GL_UNIFORM_BUFFER, newBlock.buffer);
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (persistentMappedMode && wz_glBufferStorageUnified != nullptr)
	{
		// Immutable storage, mapped once for the block's whole lifetime
		wz_glBufferStorageUnified(GL_UNIFORM_BUFFER, newBlockSize, nullptr, WZ_UNIFORM_BLOCK_PERSISTENT_FLAGS);
		newBlock.mapped = glMapBufferRange(GL_UNIFORM_BUFFER, 0, newBlockSize, WZ_UNIFORM_BLOCK_PERSISTENT_FLAGS);
		// NOTE: A failed glBufferStorage leaves the buffer with no data store, so glMapBufferRange returning nullptr
		// covers both failure modes.
		if (newBlock.mapped == nullptr)
		{
			// Storage or mapping failed - recreate this block as ordinary mutable storage.
			// uploadUniformBlock falls back per-allocation, so a partial failure degrades
			// gracefully instead of losing uniforms.
			debug(LOG_ERROR, "Persistent uniform block storage failed for a %ld byte block, falling back to mutable storage for it", static_cast<long>(newBlockSize));
			wzGLClearErrors();
			glDeleteBuffers(1, &newBlock.buffer);
			glGenBuffers(1, &newBlock.buffer);
			glBindBuffer(GL_UNIFORM_BUFFER, newBlock.buffer);
			glBufferData(GL_UNIFORM_BUFFER, newBlockSize, nullptr, GL_STREAM_DRAW);
		}
	}
	else
#endif
	{
		glBufferData(GL_UNIFORM_BUFFER, newBlockSize, nullptr, GL_STREAM_DRAW);
	}
	glBindBuffer(GL_UNIFORM_BUFFER, 0);

	totalCapacity += newBlockSize;
	blocks.push_back(newBlock);
	currentWritePosInLastBlock = 0;
}

gl_uniform_block_allocator::Allocation gl_uniform_block_allocator::alloc(GLsizeiptr amount)
{
	if (!blocks.empty())
	{
		const GLsizeiptr lastBlockSize = blocks.back().size;
		const GLsizeiptr newWritePos = ((currentWritePosInLastBlock + alignment - 1) / alignment) * alignment;
		if (newWritePos + amount <= lastBlockSize)
		{
			currentWritePosInLastBlock = newWritePos + amount;
			void* writePtr = (blocks.back().mapped != nullptr) ? static_cast<char*>(blocks.back().mapped) + newWritePos : nullptr;
			return Allocation{blocks.back().buffer, static_cast<GLintptr>(newWritePos), writePtr};
		}
	}

	// appending leaves earlier blocks untouched, so ranges already bound stay valid
	allocateNewBlock(amount);
	if (blocks.empty() || blocks.back().buffer == 0)
	{
		return Allocation{};
	}
	currentWritePosInLastBlock = amount;
	return Allocation{blocks.back().buffer, 0, blocks.back().mapped};
}

void gl_uniform_block_allocator::freeAllBlocks()
{
	for (auto& block : blocks)
	{
		if (block.buffer)
		{
#if !defined(WZ_STATIC_GL_BINDINGS)
			if (block.mapped != nullptr && glUnmapBuffer != nullptr)
			{
				// (glDeleteBuffers would implicitly unmap, but be explicit)
				glBindBuffer(GL_UNIFORM_BUFFER, block.buffer);
				glUnmapBuffer(GL_UNIFORM_BUFFER);
				glBindBuffer(GL_UNIFORM_BUFFER, 0);
			}
#endif
			glDeleteBuffers(1, &block.buffer);
		}
	}
	blocks.clear();
}

void gl_uniform_block_allocator::recycle()
{
	GLsizeiptr totalAllocated = 0;
	for (const auto& block : blocks) { totalAllocated += block.size; }
	GLsizeiptr totalUsed = blocks.empty() ? 0 : totalAllocated - (blocks.back().size - currentWritePosInLastBlock);

	const GLsizeiptr previousFirstBlockSize = minimumFirstBlockSize;
	if (blocks.size() > 1)
	{
		// The frame needed more than one block, so ask for the whole allocation as one next time
		minimumFirstBlockSize = totalAllocated;
	}
	else if (totalUsed < (minimumFirstBlockSize / 4))
	{
		minimumFirstBlockSize = minimumFirstBlockSize / 2;
	}
	minimumFirstBlockSize = std::max(minimumFirstBlockSize, minimumBlockSize);

	if (previousFirstBlockSize != minimumFirstBlockSize)
	{
		// Drop current so the next allocation is one correctly sized block
		freeAllBlocks();
		totalCapacity = 0;
	}

	currentWritePosInLastBlock = 0;
	if (blocks.empty())
	{
		// Create the correctly-sized block now, at the frame boundary, rather than
		// leaving it to the first alloc() of the frame.
		//
		// Buffer creation (and, in persistent mode, storage allocation + mapping) is
		// heavy driver-level work that should ideally not run mid-draw-submission.
		//
		// After this, alloc() only creates a block mid-frame on genuine overflow.
		allocateNewBlock(minimumFirstBlockSize);
	}
	totalCapacity = blocks.empty() ? 0 : blocks.back().size;
}

void gl_uniform_block_allocator::destroy()
{
	freeAllBlocks();
	currentWritePosInLastBlock = 0;
	totalCapacity = 0;
}

bool gl_pipeline_state_object::setupUniformBlocks(gl_context& ctx, const std::vector<const char*>& blockNames, const std::string& programName)
{
	owningContext = &ctx;
	uniformBlockSizes.resize(blockNames.size(), 0);
	uniformBlockRanges.resize(blockNames.size(), {gl_uniform_block_allocator::Allocation{}, 0});

	bool success = true;
	for (size_t slot = 0; slot < blockNames.size(); ++slot)
	{
		const char* blockName = blockNames[slot] != nullptr ? blockNames[slot] : "";
		const GLuint blockIndex = glGetUniformBlockIndex(program, blockName);
		if (blockIndex == GL_INVALID_INDEX)
		{
			// the linker drops a block no stage reads, so leave the slot empty
			debug(LOG_3D, "%s: uniform block \"%s\" is unused, skipping", programName.c_str(), blockName);
			continue;
		}

		GLint blockSize = 0;
		glGetActiveUniformBlockiv(program, blockIndex, GL_UNIFORM_BLOCK_DATA_SIZE, &blockSize);
		if (blockSize > ctx.maxUniformBlockSize)
		{
			debug(LOG_ERROR, "%s: uniform block \"%s\" needs %d bytes, more than the %d the driver allows",
				programName.c_str(), blockName, blockSize, ctx.maxUniformBlockSize);
			success = false;
			continue;
		}

		uniformBlockSizes[slot] = blockSize;
		glUniformBlockBinding(program, blockIndex, static_cast<GLuint>(slot));
	}

	return success;
}

void gl_pipeline_state_object::uploadUniformBlock(size_t slot, const void* buffer, size_t size)
{
	ASSERT_OR_RETURN(, slot < uniformBlockSizes.size(), "Uniform block slot %zu is out of range (have %zu)", slot, uniformBlockSizes.size());
	ASSERT_OR_RETURN(, owningContext != nullptr, "No owning context");
	if (uniformBlockSizes[slot] == 0)
	{
		return; // the linked program does not read this block
	}

	// std140 rounds a block up to a multiple of 16, so it can exceed the struct that fills
	// it, and a bound range has to cover all of it. (The tail padding is never read.)
	const GLsizeiptr dataSize = static_cast<GLsizeiptr>(size);
	const GLsizeiptr rangeSize = std::max<GLsizeiptr>(dataSize, uniformBlockSizes[slot]);

	auto allocation = owningContext->activeUniformBlockAllocator().alloc(rangeSize);
	ASSERT_OR_RETURN(, allocation.valid(), "Failed to allocate %ld bytes of uniform block storage", static_cast<long>(rangeSize));

	owningContext->writeUniformRange(allocation, buffer, dataSize);
	owningContext->bindUniformRange(static_cast<GLuint>(slot), allocation.buffer, allocation.offset, rangeSize);
	uniformBlockRanges[slot] = {allocation, rangeSize};
}

void gl_pipeline_state_object::set_frame_uniform(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type, uint32_t currentGeneration)
{
	ASSERT_OR_RETURN(, slot < uniformBlockSizes.size(), "Uniform block slot %zu is out of range (have %zu)", slot, uniformBlockSizes.size());
	ASSERT_OR_RETURN(, owningContext != nullptr, "No owning context");
	if (uniformBlockSizes[slot] == 0)
	{
		return; // the linked program does not read this block
	}
	ASSERT(slot >= uniformBlockTypes.size() || uniformBlockTypes[slot] == type,
		"Uniform block slot %zu holds %s, not %s", slot, uniformBlockTypes[slot].name(), type.name());

	// A reference from an earlier frame points at storage the rotation has since handed back out,
	// and a range shorter than the block would read past what was written.
	const bool usable = allocation.valid()
		&& allocation.generation == currentGeneration
		&& static_cast<GLsizeiptr>(allocation.size) >= uniformBlockSizes[slot];
	if (!usable)
	{
		// Unbind rather than leave the last range in place
		ASSERT(false, "Uniform block slot %zu was given a frame uniform from generation %" PRIu32 " (current is %" PRIu32 "), covering %" PRIu32 " of %d bytes",
			slot, allocation.generation, currentGeneration, allocation.size, uniformBlockSizes[slot]);
		owningContext->bindUniformRange(static_cast<GLuint>(slot), 0, 0, 0);
		uniformBlockRanges[slot] = {gl_uniform_block_allocator::Allocation{}, 0};
		return;
	}

	const gl_uniform_block_allocator::Allocation range{static_cast<GLuint>(allocation.handle), static_cast<GLintptr>(allocation.offset), nullptr};
	const GLsizeiptr rangeSize = static_cast<GLsizeiptr>(allocation.size);
	owningContext->bindUniformRange(static_cast<GLuint>(slot), range.buffer, range.offset, rangeSize);
	// Recorded like any other range so bind() restores it, since the binding index is context state
	// that another pipeline may have taken over in the meantime.
	uniformBlockRanges[slot] = {range, rangeSize};
}

void gl_context::writeUniformRange(const gl_uniform_block_allocator::Allocation& allocation, const void* data, GLsizeiptr size)
{
	if (allocation.mappedWrite != nullptr)
	{
		// Persistently-mapped coherent storage:
		// - a single forward memcpy, no bind, no map/unmap, no glBufferSubData
		//
		// Coherent mapping guarantees the write is visible to any command issued after this point.
		// The allocator rotation (plus its fences) guarantees the GPU has finished reading this range.
		// Keep this strictly write-only: the mapping may be write-combined memory, where CPU reads can
		// be pathologically slow.
		memcpy(allocation.mappedWrite, data, static_cast<size_t>(size));
		return;
	}

	glBindBuffer(GL_UNIFORM_BUFFER, allocation.buffer);
	bool written = false;
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (hasBufferMapping)
	{
		// bump allocation and the per frame rotation together handle what the
		// unsynchronized bit makes the caller responsible for
		void* mapped = glMapBufferRange(GL_UNIFORM_BUFFER, allocation.offset, size,
			GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT);
		if (mapped != nullptr)
		{
			memcpy(mapped, data, static_cast<size_t>(size));
			if (glUnmapBuffer(GL_UNIFORM_BUFFER) == GL_TRUE)
			{
				written = true;
			}
			else
			{
				// the whole store is lost, not just this range, so rewrite what we can
				debug(LOG_ERROR, "glUnmapBuffer reported lost uniform buffer contents");
			}
		}
	}
#endif
	if (!written)
	{
		glBufferSubData(GL_UNIFORM_BUFFER, allocation.offset, size, data);
	}
	glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

void gl_pipeline_state_object::getLocs(const std::vector<std::tuple<std::string, GLint>> &samplersToBind)
{
	glUseProgram(program);

	for (const auto& uniformSampler : samplersToBind)
	{
		GLint loc = glGetUniformLocation(program, std::get<0>(uniformSampler).c_str());
		if (loc != -1)
		{
			glUniform1i(loc, std::get<1>(uniformSampler));
		}
		else
		{
			debug(LOG_3D, "Missing expected sampler uniform: %s", std::get<0>(uniformSampler).c_str());
		}
	}
}

static bool regex_replace_wrapper(std::string& input, const std::regex& re, const std::string& replace, std::regex_constants::match_flag_type flags = std::regex_constants::match_default)
{
	std::string result;
	auto m = std::sregex_iterator(input.begin(), input.end(), re, flags);
	auto end = std::sregex_iterator();
	auto last_m = m;
	size_t num_replacements = 0;

	auto out = std::back_inserter(result);

	for (; m != end; ++m)
	{
		out = std::copy(m->prefix().first, m->prefix().second, out);
		out = m->format(out, replace, flags);
		last_m = m;
		++num_replacements;
	}

	if (num_replacements == 0)
	{
		return false;
	}

	out = std::copy(last_m->suffix().first, last_m->suffix().second, out);

	input = std::move(result);

	return true;
}

static void patchFragmentShaderTextureGather(std::string& fragmentShaderStr, bool hasTextureGatherSupport)
{
	// Look for:
	// #define WZ_FSR_EASU_GATHER 0
	const auto re = std::regex("#define WZ_FSR_EASU_GATHER .*", std::regex_constants::ECMAScript);
	fragmentShaderStr = std::regex_replace(fragmentShaderStr, re, astringf("#define WZ_FSR_EASU_GATHER %d", hasTextureGatherSupport ? 1 : 0));
}

static bool patchShaderPointLightsDefines(std::string& shaderStr, const gfx_api::lighting_constants& lightingConstants, gfx_api::data_buffer_transport lightTransport)
{
	const auto defines = {
		std::make_pair("WZ_POINT_LIGHT_ENABLED", static_cast<size_t>(lightingConstants.pointLightMode())),
		std::make_pair("WZ_LIGHT_TRANSPORT", static_cast<size_t>(lightTransport)),
	};

	const auto& replacer = [&shaderStr](const std::string& define, const auto& value) -> bool {
		const auto re_1 = std::regex(fmt::format("#define {} .*", define), std::regex_constants::ECMAScript);
		return regex_replace_wrapper(shaderStr, re_1, fmt::format("#define {} {}", define, value));
	};
	bool foundAndReplaced_PointLightsDefine = false;
	for (const auto& p : defines)
	{
		foundAndReplaced_PointLightsDefine = replacer(p.first, p.second) || foundAndReplaced_PointLightsDefine;
	}
	return foundAndReplaced_PointLightsDefine;
}

static bool patchFragmentShaderShadowConstants(std::string& fragmentShaderStr, const gfx_api::lighting_constants& shadowConstants)
{
	// #define WZ_SHADOW_MODE <number>
	const auto re_1 = std::regex("#define WZ_SHADOW_MODE .*", std::regex_constants::ECMAScript);
	bool foundAndReplaced_shadowMode = regex_replace_wrapper(fragmentShaderStr, re_1, astringf("#define WZ_SHADOW_MODE %u", shadowConstants.shadowMode));

	// #define WZ_SHADOW_FILTER_SIZE <number>
	const auto re_2 = std::regex("#define WZ_SHADOW_FILTER_SIZE .*", std::regex_constants::ECMAScript);
	bool foundAndReplaced_shadowFilterSize = regex_replace_wrapper(fragmentShaderStr, re_2, astringf("#define WZ_SHADOW_FILTER_SIZE %u", shadowConstants.shadowFilterSize));

	// #define WZ_SHADOW_CASCADES_COUNT <number>
	const auto re_3 = std::regex("#define WZ_SHADOW_CASCADES_COUNT .*", std::regex_constants::ECMAScript);
	bool foundAndReplaced_shadowCascadesCount = regex_replace_wrapper(fragmentShaderStr, re_3, astringf("#define WZ_SHADOW_CASCADES_COUNT %u", shadowConstants.shadowCascadesCount));

	const auto re_4 = std::regex("#define WZ_CONTACT_SHADOWS .*", std::regex_constants::ECMAScript);
	bool foundAndReplaced_contactShadows = regex_replace_wrapper(fragmentShaderStr, re_4,
		astringf("#define WZ_CONTACT_SHADOWS %u", shadowConstants.contactShadowsEnabled ? 1u : 0u));

	return foundAndReplaced_shadowMode || foundAndReplaced_shadowFilterSize || foundAndReplaced_shadowCascadesCount
		|| foundAndReplaced_contactShadows;
}

static void bindUsedVertexAttribLocations(GLuint program, const std::unordered_set<std::size_t>& expectedVertexAttribLoc)
{
	auto bindIfUsed = [&](GLuint index, const GLchar *name) {
		if (expectedVertexAttribLoc.count(index) > 0)
		{
			glBindAttribLocation(program, index, name);
		}
	};
	bindIfUsed(gfx_api::position, "vertex");
	bindIfUsed(gfx_api::texcoord, "vertexTexCoord");
	bindIfUsed(gfx_api::color, "vertexColor");
	bindIfUsed(gfx_api::normal, "vertexNormal");
	bindIfUsed(gfx_api::tangent, "vertexTangent");
	// instanced mesh / instanced rects
	bindIfUsed(gfx_api::instance_modelMatrix, "instanceModelMatrix"); // uses 4 slots
	static_assert(gfx_api::instance_modelMatrix + 4 == gfx_api::instance_packedValues, "");
	bindIfUsed(gfx_api::instance_packedValues, "instancePackedValues");
	bindIfUsed(gfx_api::instance_Colour, "instanceColour");
	bindIfUsed(gfx_api::instance_TeamColour, "instanceTeamColour");
	// terrain renderer (terrain_tileNo shares location 5 with instance_modelMatrix)
	bindIfUsed(gfx_api::terrain_tileNo, "tileNo");
	bindIfUsed(gfx_api::terrain_grounds, "grounds");
	bindIfUsed(gfx_api::terrain_groundWeights, "groundWeights");
	// debris chips (share location 0 and 5-8)
	bindIfUsed(gfx_api::chip_corner, "chipCorner");
	bindIfUsed(gfx_api::chip_a0, "chipA0");
	bindIfUsed(gfx_api::chip_a1, "chipA1");
	bindIfUsed(gfx_api::chip_a2, "chipA2");
	bindIfUsed(gfx_api::chip_a3, "chipA3");
	// destroyed structures' pieces (share location 5)
	bindIfUsed(gfx_api::piece_instance, "pieceInstance");
}

void gl_pipeline_state_object::build_program(gl_context& ctx,
											 const std::string& programName,
											 const char * vertex_header, const std::string& vertexPath,
											 const char * tess_header, const std::string& tessControlPath, const std::string& tessEvalPath,
											 const char * fragment_header, const std::string& fragmentPath,
											 const std::vector<std::tuple<std::string, GLint>> &samplersToBind,
											 const gfx_api::lighting_constants& lightingConstants)
{
	GLint status;
	bool success = true; // Assume overall success

	std::unordered_set<std::size_t> expectedVertexAttribLoc;
	for (const auto& buffDesc : vertex_buffer_desc)
	{
		for (const auto& attrib : buffDesc.attributes)
		{
			expectedVertexAttribLoc.insert(attrib.id);
		}
	}

	program = glCreateProgram();
	ASSERT_OR_RETURN(, program, "Could not create shader program!");
	bindUsedVertexAttribLocations(program, expectedVertexAttribLoc);

	std::string vertexShaderContents;

	if (!vertexPath.empty())
	{
		success = false; // Assume failure before reading shader file

		vertexShaderContents = readShaderBuf(vertexPath);
		if (!vertexShaderContents.empty())
		{
			hasSpecializationConstants_PointLights |= patchShaderPointLightsDefines(vertexShaderContents, lightingConstants, ctx.lightDataTransport());

			GLuint shader = glCreateShader(GL_VERTEX_SHADER);
			vertexShader = shader;

			const char* ShaderStrings[2] = { vertex_header, vertexShaderContents.c_str() };

			glShaderSource(shader, 2, ShaderStrings, nullptr);
			glCompileShader(shader);

			// Check for compilation errors
			glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
			if (!status)
			{
				debug(LOG_ERROR, "Vertex shader compilation has failed [%s]", vertexPath.c_str());
				printShaderInfoLog(LOG_ERROR, shader);
			}
			else
			{
				printShaderInfoLog(LOG_3D, shader);
				glAttachShader(program, shader);
				success = true;
			}
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
			ctx.wzGLObjectLabel(GL_SHADER, shader, -1, vertexPath.c_str());
#endif
		}
	}

	// optional tessellation stages
#if !defined(WZ_STATIC_GL_BINDINGS)
	auto compileSimpleStage = [&](GLenum stageType, const char* stage_header, const std::string& stagePath, const char* stageTypeName, GLuint& outShader) -> bool {
		std::string stageContents = readShaderBuf(stagePath);
		if (stageContents.empty())
		{
			debug(LOG_ERROR, "Failed to read %s shader [%s]", stageTypeName, stagePath.c_str());
			return false;
		}
		hasSpecializationConstants_PointLights |= patchShaderPointLightsDefines(stageContents, lightingConstants, ctx.lightDataTransport());

		GLuint shader = glCreateShader(stageType);
		outShader = shader;

		const char* ShaderStrings[2] = { stage_header, stageContents.c_str() };

		glShaderSource(shader, 2, ShaderStrings, nullptr);
		glCompileShader(shader);

		// Check for compilation errors
		GLint stageStatus = GL_FALSE;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &stageStatus);
		if (!stageStatus)
		{
			debug(LOG_ERROR, "%s shader compilation has failed [%s]", stageTypeName, stagePath.c_str());
			printShaderInfoLog(LOG_ERROR, shader);
			return false;
		}
		printShaderInfoLog(LOG_3D, shader);
		glAttachShader(program, shader);
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
		ctx.wzGLObjectLabel(GL_SHADER, shader, -1, stagePath.c_str());
#endif
		return true;
	};

	if (success && !tessControlPath.empty())
	{
		success = compileSimpleStage(GL_TESS_CONTROL_SHADER, tess_header, tessControlPath, "Tessellation control", tessControlShader);
	}
	if (success && !tessEvalPath.empty())
	{
		success = compileSimpleStage(GL_TESS_EVALUATION_SHADER, tess_header, tessEvalPath, "Tessellation evaluation", tessEvalShader);
	}
#else
	// the static GLES bindings lack the tessellation stage enums
	ASSERT(tessControlPath.empty() && tessEvalPath.empty(), "Tessellation shaders are unavailable with static GLES bindings");
#endif

	if (success && !fragmentPath.empty())
	{
		success = false; // Assume failure before reading shader file

		std::string fragmentShaderStr = readShaderBuf(fragmentPath);
		if (!fragmentShaderStr.empty())
		{
			GLuint shader = glCreateShader(GL_FRAGMENT_SHADER);
			fragmentShader = shader;

			patchFragmentShaderTextureGather(fragmentShaderStr, ctx.hasTextureGatherSupport);
			hasSpecializationConstant_ShadowConstants = patchFragmentShaderShadowConstants(fragmentShaderStr, lightingConstants);
			hasSpecializationConstants_PointLights |= patchShaderPointLightsDefines(fragmentShaderStr, lightingConstants, ctx.lightDataTransport());

			const char* ShaderStrings[2] = { fragment_header, fragmentShaderStr.c_str() };

			glShaderSource(shader, 2, ShaderStrings, nullptr);
			glCompileShader(shader);

			// Check for compilation errors
			glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
			if (!status)
			{
				debug(LOG_ERROR, "Fragment shader compilation has failed [%s]", fragmentPath.c_str());
				printShaderInfoLog(LOG_ERROR, shader);
			}
			else
			{
				printShaderInfoLog(LOG_3D, shader);
				glAttachShader(program, shader);
				success = true;
			}
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
			ctx.wzGLObjectLabel(GL_SHADER, shader, -1, fragmentPath.c_str());
#endif
		}
	}

	if (success)
	{
		glLinkProgram(program);

		// Check for linkage errors
		glGetProgramiv(program, GL_LINK_STATUS, &status);
		if (!status)
		{
			debug(LOG_ERROR, "Shader program linkage has failed [%s, %s]", vertexPath.c_str(), fragmentPath.c_str());
			printProgramInfoLog(LOG_ERROR, program);
			success = false;
		}
		else
		{
			printProgramInfoLog(LOG_3D, program);
		}
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
		ctx.wzGLObjectLabel(GL_PROGRAM, program, -1, programName.c_str());
#endif
	}
#if !defined(WZ_STATIC_GL_BINDINGS)
	// A storage block gets no binding without this.
	// Declaring one in the shader instead would need GLSL 420 (above what we ask for).
	if (ctx.lightDataTransport() == gfx_api::data_buffer_transport::storage_buffer)
	{
		for (const auto& storageBlock : lightStorageBlocks)
		{
			const GLuint blockIndex = glGetProgramResourceIndex(program, GL_SHADER_STORAGE_BLOCK, storageBlock.first);
			if (blockIndex != GL_INVALID_INDEX)
			{
				glShaderStorageBlockBinding(program, blockIndex, storageBlock.second);
			}
			else
			{
				debug(LOG_3D, "%s does not declare storage block: %s", programName.c_str(), storageBlock.first);
			}
		}
	}
#endif

	getLocs(samplersToBind);
	broken |= !success;
}

// MARK: -

//template<typename T>
//void set_constants_for_component(gl_pipeline_state_object *obj, const T& cbuf)
//{
//	setUniforms(obj->locations[0], cbuf.colour);
//	setUniforms(obj->locations[1], cbuf.teamcolour);
//	setUniforms(obj->locations[2], cbuf.shaderStretch);
//	setUniforms(obj->locations[3], cbuf.tcmask);
//	setUniforms(obj->locations[4], cbuf.fogEnabled);
//	setUniforms(obj->locations[5], cbuf.normalMap);
//	setUniforms(obj->locations[6], cbuf.specularMap);
//	setUniforms(obj->locations[7], cbuf.ecmState);
//	setUniforms(obj->locations[8], cbuf.alphaTest);
//	setUniforms(obj->locations[9], cbuf.timeState);
//	setUniforms(obj->locations[10], cbuf.ModelViewMatrix);
//	setUniforms(obj->locations[11], cbuf.ModelViewProjectionMatrix);
//	setUniforms(obj->locations[12], cbuf.NormalMatrix);
//	setUniforms(obj->locations[13], cbuf.sunPos);
//	setUniforms(obj->locations[14], cbuf.sceneColor);
//	setUniforms(obj->locations[15], cbuf.ambient);
//	setUniforms(obj->locations[16], cbuf.diffuse);
//	setUniforms(obj->locations[17], cbuf.specular);
//	setUniforms(obj->locations[18], cbuf.fogEnd);
//	setUniforms(obj->locations[19], cbuf.fogBegin);
//	setUniforms(obj->locations[20], cbuf.fogColour);
//}

gl_pipeline_state_object::~gl_pipeline_state_object()
{
	if (this->vertexShader) glDeleteShader(this->vertexShader);
	if (this->tessControlShader) glDeleteShader(this->tessControlShader);
	if (this->tessEvalShader) glDeleteShader(this->tessEvalShader);
	if (this->fragmentShader) glDeleteShader(this->fragmentShader);
	glDeleteProgram(this->program);
}

GLint get_size(const gfx_api::vertex_attribute_type& type)
{
	switch (type)
	{
		case gfx_api::vertex_attribute_type::int1:
			return 1;
		case gfx_api::vertex_attribute_type::float2:
			return 2;
		case gfx_api::vertex_attribute_type::float3:
			return 3;
		case gfx_api::vertex_attribute_type::float4:
		case gfx_api::vertex_attribute_type::u8x4_uint:
		case gfx_api::vertex_attribute_type::u8x4_norm:
			return 4;
	}
	debug(LOG_FATAL, "get_size(%d) failed", (int)type);
	return 0; // silence warning
}

GLenum get_type(const gfx_api::vertex_attribute_type& type)
{
	switch (type)
	{
		case gfx_api::vertex_attribute_type::float2:
		case gfx_api::vertex_attribute_type::float3:
		case gfx_api::vertex_attribute_type::float4:
			return GL_FLOAT;
		case gfx_api::vertex_attribute_type::u8x4_uint:
		case gfx_api::vertex_attribute_type::u8x4_norm:
			return GL_UNSIGNED_BYTE;
		case gfx_api::vertex_attribute_type::int1:
			return GL_INT;
	}
	debug(LOG_FATAL, "get_type(%d) failed", (int)type);
	return GL_INVALID_ENUM; // silence warning
}

GLboolean get_normalisation(const gfx_api::vertex_attribute_type& type)
{
	switch (type)
	{
		case gfx_api::vertex_attribute_type::float2:
		case gfx_api::vertex_attribute_type::float3:
		case gfx_api::vertex_attribute_type::float4:
		case gfx_api::vertex_attribute_type::int1:
		case gfx_api::vertex_attribute_type::u8x4_uint:
			return GL_FALSE;
		case gfx_api::vertex_attribute_type::u8x4_norm:
			return true;
	}
	debug(LOG_FATAL, "get_normalisation(%d) failed", (int)type);
	return GL_FALSE; // silence warning
}

// MARK: gl_context

gl_context::~gl_context()
{
	// nothing - all cleanup should occur in gl_context::shutdown()
}

gfx_api::texture* gl_context::create_texture(const size_t& mipmap_count, const size_t & width, const size_t & height, const gfx_api::pixel_format & internal_format, const std::string& filename)
{
	ASSERT(mipmap_count > 0, "mipmap_count must be > 0");
	ASSERT(mipmap_count <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "mipmap_count (%zu) exceeds GLint max", mipmap_count);
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	auto* new_texture = new gl_texture();
	new_texture->gles = gles;
	new_texture->mip_count = mipmap_count;
	new_texture->internal_format = internal_format;
	new_texture->tex_width = width;
	new_texture->tex_height = height;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	new_texture->debugName = filename;
#endif
	new_texture->bind();
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(mipmap_count - 1));
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (!filename.empty())
	{
		wzGLObjectLabel(GL_TEXTURE, new_texture->id(), -1, filename.c_str());
	}
#endif
	for (GLint i = 0, e = static_cast<GLint>(mipmap_count); i < e; ++i)
	{
		if (is_uncompressed_format(internal_format))
		{
			// Allocate an empty buffer of the full size
			// (As uncompressed textures support the upload_sub() function that permits sub texture uploads)
			glTexImage2D(GL_TEXTURE_2D, i, to_gl_internalformat(internal_format, gles), static_cast<GLsizei>(width >> i), static_cast<GLsizei>(height >> i), 0, to_gl_format(internal_format, gles), GL_UNSIGNED_BYTE, nullptr);
		}
		else
		{
			// Can't use glCompressedTexImage2D with a null buffer (it's not permitted by the standard, and will crash depending on the driver)
			// For now, we don't allocate a buffer and instead: only the upload() function that uploads full images is supported
		}
	}
	return new_texture;
}

gfx_api::texture_array* gl_context::create_texture_array(const size_t& mipmap_count, const size_t& layer_count, const size_t& width, const size_t& height, const gfx_api::pixel_format& internal_format, const std::string& filename)
{
	ASSERT(mipmap_count > 0, "mipmap_count must be > 0");
	ASSERT(mipmap_count <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "mipmap_count (%zu) exceeds GLint max", mipmap_count);
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	auto* new_texture = new gl_texture_array();
	new_texture->gles = gles;
	new_texture->mip_count = mipmap_count;
	new_texture->layer_count = layer_count;
	new_texture->internal_format = internal_format;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	new_texture->debugName = filename;
#endif
	new_texture->bind();
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(mipmap_count - 1));
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (!filename.empty())
	{
		wzGLObjectLabel(GL_TEXTURE, new_texture->id(), -1, filename.c_str());
	}
#endif
	// Allocate a client-side buffer
	new_texture->pInternalBuffer = new texture_array_mip_level_buffer(mipmap_count, layer_count, width, height, internal_format);
	new_texture->unbind();
	return new_texture;
}

gl_gpurendered_texture* gl_context::create_depthmap_texture(const size_t& layer_count, const size_t& width, const size_t& height, const std::string& filename)
{
	GLenum depthInternalFormat = GL_DEPTH_COMPONENT32F;
	return create_gpurendered_texture_array(depthInternalFormat, GL_DEPTH_COMPONENT, GL_FLOAT, width, height, layer_count, filename);
}

gl_gpurendered_texture* gl_context::create_gpurendered_texture(GLenum internalFormat, GLenum format, GLenum type, const size_t& width, const size_t& height, const std::string& filename)
{
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	auto* new_texture = new gl_gpurendered_texture();
	new_texture->gles = gles;
	new_texture->_isArray = false;
	new_texture->_isDepthFormat = (format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL);
	new_texture->tex_width = static_cast<uint32_t>(width);
	new_texture->tex_height = static_cast<uint32_t>(height);
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	new_texture->debugName = filename;
#endif
	new_texture->bind();
	glTexParameteri(new_texture->target(), GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(new_texture->target(), GL_TEXTURE_MAX_LEVEL, 0);
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (!filename.empty())
	{
		wzGLObjectLabel(GL_TEXTURE, new_texture->id(), -1, filename.c_str());
	}
#endif

	glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0, format, type, nullptr);

	new_texture->unbind();
	return new_texture;
}

gl_gpurendered_texture* gl_context::create_gpurendered_texture_array(GLenum internalFormat, GLenum format, GLenum type, const size_t& width, const size_t& height, const size_t& layer_count, const std::string& filename)
{
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	auto* new_texture = new gl_gpurendered_texture();
	new_texture->gles = gles;
	new_texture->_isArray = true;
	new_texture->_isDepthFormat = (format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL);
	new_texture->tex_width = static_cast<uint32_t>(width);
	new_texture->tex_height = static_cast<uint32_t>(height);
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	new_texture->debugName = filename;
#endif
	new_texture->bind();
	glTexParameteri(new_texture->target(), GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(new_texture->target(), GL_TEXTURE_MAX_LEVEL, 0);
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (!filename.empty())
	{
		wzGLObjectLabel(GL_TEXTURE, new_texture->id(), -1, filename.c_str());
	}
#endif

	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, internalFormat, static_cast<GLsizei>(width), static_cast<GLsizei>(height), static_cast<GLsizei>(layer_count), 0, format, type, nullptr);

	new_texture->unbind();
	return new_texture;
}

gl_gpurendered_texture* gl_context::create_framebuffer_color_texture(GLenum internalFormat, GLenum format, GLenum type, const size_t& width, const size_t& height, const std::string& filename)
{
	return create_gpurendered_texture(internalFormat, format, type, width, height, filename);
}

std::unique_ptr<gl_gpurendered_renderbuffer> gl_context::create_framebuffer_renderbuffer(GLenum internalFormat, GLsizei samples,
	uint32_t width, uint32_t height, const std::string& filename)
{
	auto surface = std::make_unique<gl_gpurendered_renderbuffer>();
	surface->_samples = samples;
	surface->_width = width;
	surface->_height = height;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	surface->debugName = filename;
#endif
	glGenRenderbuffers(1, &surface->_id);
	glBindRenderbuffer(GL_RENDERBUFFER, surface->_id);
	if (samples > 0)
	{
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, internalFormat,
			static_cast<GLsizei>(width), static_cast<GLsizei>(height));
	}
	else
	{
		glRenderbufferStorage(GL_RENDERBUFFER, internalFormat,
			static_cast<GLsizei>(width), static_cast<GLsizei>(height));
	}
	glBindRenderbuffer(GL_RENDERBUFFER, 0);
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (!filename.empty())
	{
		wzGLObjectLabel(GL_RENDERBUFFER, surface->_id, -1, filename.c_str());
	}
#endif
	return surface;
}

gfx_api::buffer * gl_context::create_buffer_object(const gfx_api::buffer::usage &usage, const buffer_storage_hint& hint /*= buffer_storage_hint::static_draw*/, const std::string& debugName /*= ""*/)
{
	return new gl_buffer(usage, hint);
}

gfx_api::pipeline_state_object* gl_context::build_pipeline(gfx_api::pipeline_state_object *existing_pso, const gfx_api::pipeline_create_info& createInfo)
{
	optional<size_t> psoID;
	if (existing_pso)
	{
		gl_pipeline_id* existingPSOId = static_cast<gl_pipeline_id*>(existing_pso);
		psoID = existingPSOId->psoID;
	}

	if (!psoID.has_value())
	{
		reportPipelineBuiltOnFirstUse(createInfo, nullopt);
	}
	auto pipeline = new gl_pipeline_state_object(*this, createInfo, shadowConstants);
	if (!psoID.has_value())
	{
		createdPipelines.emplace_back(createInfo);
		psoID = createdPipelines.size() - 1;
		createdPipelines[psoID.value()].pso = pipeline;
	}
	else
	{
		auto& builtPipelineRegistry = createdPipelines[psoID.value()];
		if (builtPipelineRegistry.pso != nullptr)
		{
			delete builtPipelineRegistry.pso;
		}
		builtPipelineRegistry.pso = pipeline;
	}

	return new gl_pipeline_id(psoID.value(), pipeline->broken); // always return a new indirect reference
}

#if !defined(WZ_STATIC_GL_BINDINGS)
static GLuint glTextureName(gfx_api::abstract_texture* texture)
{
	if (auto* image = dynamic_cast<gl_texture*>(texture))
	{
		return image->id();
	}
	if (auto* image = dynamic_cast<gl_texture_array*>(texture))
	{
		return image->id();
	}
	if (auto* image = dynamic_cast<gl_gpurendered_texture*>(texture))
	{
		return image->id();
	}
	return 0;
}

#endif

struct gl_compute_pipeline_handle final : public gfx_api::compute_pipeline_state_object
{
	gl_context* ctx = nullptr;
	size_t index = 0;

	gl_compute_pipeline_handle(gl_context& context, size_t registryIndex, bool isBroken)
		: ctx(&context), index(registryIndex)
	{
		broken = isBroken;
	}

	gl_compute_pipeline_state_object* current() const
	{
		return ctx->createdComputePipelines[index].pso;
	}

	void bind_sampled_textures(const std::vector<gfx_api::texture_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures) override
	{
		if (auto* program = current())
		{
			program->bind_sampled_textures(descs, textures);
		}
	}
	void bind_storage_images(const std::vector<gfx_api::storage_image_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures) override
	{
		if (auto* program = current())
		{
			program->bind_storage_images(descs, textures);
		}
	}
	void bind_storage_buffers(const std::vector<gfx_api::storage_buffer_input>& descs, const std::vector<gfx_api::buffer*>& buffers) override
	{
		if (auto* program = current())
		{
			program->bind_storage_buffers(descs, buffers);
		}
	}
};

gl_compute_pipeline_state_object::gl_compute_pipeline_state_object(gl_context& ctx, const gfx_api::compute_pipeline_create_info& createInfo, const gfx_api::lighting_constants& lightingConstants)
	: sampled(createInfo.sampled)
	, storage_images(createInfo.storage_images)
	, storage_buffers(createInfo.storage_buffers)
	, owningContext(&ctx)
{
	const gfx_api::shader_program_desc& shaderInfo = gfx_api::shader_catalog(createInfo.shader_mode);
	if (!ctx.supportsComputeShaders())
	{
		broken = true;
		debug(LOG_ERROR, "Compute shaders are unavailable; \"%s\" was not compiled", shaderInfo.friendly_name);
		return;
	}

#if !defined(WZ_STATIC_GL_BINDINGS)
	const std::string sourcePath = gl_stage_path(shaderInfo, gfx_api::shader_stage_kind::compute);
	std::string source = gl_pipeline_state_object::readShaderBuf(sourcePath);
	if (source.empty())
	{
		broken = true;
		debug(LOG_ERROR, "Failed to read compute shader [%s]", sourcePath.c_str());
		return;
	}
	if (source.find("#version") != std::string::npos)
	{
		broken = true;
		ASSERT(false, "Compute shader [%s] must not contain #version", sourcePath.c_str());
		debug(LOG_ERROR, "Compute shader [%s] must not contain #version", sourcePath.c_str());
		return;
	}
	patchShaderPointLightsDefines(source, lightingConstants, ctx.lightDataTransport());

	const char* header = ctx.gles ? "#version 310 es\n" : "#version 430\n";
	program = glCreateProgram();
	computeShader = glCreateShader(GL_COMPUTE_SHADER);
	const char* strings[2] = { header, source.c_str() };
	glShaderSource(computeShader, 2, strings, nullptr);
	glCompileShader(computeShader);
	GLint status = GL_FALSE;
	glGetShaderiv(computeShader, GL_COMPILE_STATUS, &status);
	if (!status)
	{
		broken = true;
		debug(LOG_ERROR, "Compute shader compilation has failed [%s]", sourcePath.c_str());
		gl_pipeline_state_object::printShaderInfoLog(LOG_ERROR, computeShader);
		return;
	}
	glAttachShader(program, computeShader);
	glLinkProgram(program);
	glGetProgramiv(program, GL_LINK_STATUS, &status);
	if (!status)
	{
		broken = true;
		debug(LOG_ERROR, "Compute program link has failed [%s]", shaderInfo.friendly_name);
		gl_pipeline_state_object::printProgramInfoLog(LOG_ERROR, program);
		return;
	}

	GLint workGroup[3] = {};
	glGetProgramiv(program, GL_COMPUTE_WORK_GROUP_SIZE, workGroup);
	const gfx_api::shader_local_size& local = shaderInfo.local_size;
	if (workGroup[0] <= 0 || workGroup[1] <= 0 || workGroup[2] <= 0
		|| workGroup[0] != static_cast<GLint>(local.x)
		|| workGroup[1] != static_cast<GLint>(local.y)
		|| workGroup[2] != static_cast<GLint>(local.z))
	{
		broken = true;
		debug(LOG_ERROR, "Compute program \"%s\" workgroup (%d, %d, %d) does not match the catalog (%u, %u, %u)",
			shaderInfo.friendly_name, workGroup[0], workGroup[1], workGroup[2], local.x, local.y, local.z);
		return;
	}

	GLint previousProgram = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
	glUseProgram(program);
	for (const auto& texture : sampled)
	{
		if (texture.glsl_name == nullptr)
		{
			continue;
		}
		const GLint location = glGetUniformLocation(program, texture.glsl_name);
		if (location >= 0)
		{
			glUniform1i(location, static_cast<GLint>(texture.id));
		}
	}
	// The shader declares these bindings with layout(binding = N), so they're checked here, not set.
	// (GLES 3.1 can't set them: it has no glShaderStorageBlockBinding, and glUniform* on an image uniform
	// is GL_INVALID_OPERATION.)
	bool bindingMismatch = false;
	for (const auto& image : storage_images)
	{
		if (image.glsl_name == nullptr)
		{
			continue;
		}
		const GLint location = glGetUniformLocation(program, image.glsl_name);
		if (location < 0)
		{
			continue;
		}
		const GLint unit = static_cast<GLint>(image.slot);
		GLint declared = -1;
		glGetUniformiv(program, location, &declared);
		if (declared != unit)
		{
			debug(LOG_ERROR, "Compute shader [%s]: image \"%s\" must be declared with layout(binding = %d), not %d",
				sourcePath.c_str(), image.glsl_name, unit, declared);
			bindingMismatch = true;
		}
	}
	for (const auto& storageBuffer : storage_buffers)
	{
		if (storageBuffer.glsl_name == nullptr)
		{
			continue;
		}
		const GLuint blockIndex = glGetProgramResourceIndex(program, GL_SHADER_STORAGE_BLOCK, storageBuffer.glsl_name);
		if (blockIndex == GL_INVALID_INDEX)
		{
			continue;
		}
		const GLuint binding = glComputeStorageBufferBinding(storageBuffer.slot);
		const GLenum bindingProp = GL_BUFFER_BINDING;
		GLint declared = -1;
		glGetProgramResourceiv(program, GL_SHADER_STORAGE_BLOCK, blockIndex, 1, &bindingProp, 1, nullptr, &declared);
		if (declared != static_cast<GLint>(binding))
		{
			debug(LOG_ERROR, "Compute shader [%s]: storage block \"%s\" must be declared with layout(std430, binding = %u), not %d",
				sourcePath.c_str(), storageBuffer.glsl_name, binding, declared);
			bindingMismatch = true;
		}
	}
	glUseProgram(static_cast<GLuint>(previousProgram));
	if (bindingMismatch)
	{
		broken = true;
		return;
	}

	uniformBlockSizes.resize(createInfo.uniform_block_names.size(), 0);
	uniformBlockRanges.resize(createInfo.uniform_block_names.size(), {gl_uniform_block_allocator::Allocation{}, 0});
	uniform_bind_functions.resize(createInfo.uniform_block_names.size());
	uniformBlockTypes = createInfo.uniform_blocks;
	for (size_t slot = 0; slot < createInfo.uniform_block_names.size(); ++slot)
	{
		const char* blockName = createInfo.uniform_block_names[slot] != nullptr ? createInfo.uniform_block_names[slot] : "";
		const GLuint blockIndex = glGetUniformBlockIndex(program, blockName);
		if (blockIndex == GL_INVALID_INDEX)
		{
			continue;
		}
		GLint blockSize = 0;
		glGetActiveUniformBlockiv(program, blockIndex, GL_UNIFORM_BLOCK_DATA_SIZE, &blockSize);
		if (blockSize > ctx.maxUniformBlockSize)
		{
			broken = true;
			debug(LOG_ERROR, "%s: uniform block \"%s\" needs %d bytes, more than the %d the driver allows",
				shaderInfo.friendly_name, blockName, blockSize, ctx.maxUniformBlockSize);
			return;
		}
		uniformBlockSizes[slot] = blockSize;
		glUniformBlockBinding(program, blockIndex, static_cast<GLuint>(slot));
		uniform_bind_functions[slot] = [this, slot](const void* buffer, size_t size) {
			ASSERT_OR_RETURN(, slot < uniformBlockSizes.size(), "Uniform block slot %zu is out of range", slot);
			if (uniformBlockSizes[slot] == 0 || owningContext == nullptr)
			{
				return;
			}
			const GLsizeiptr dataSize = static_cast<GLsizeiptr>(size);
			const GLsizeiptr rangeSize = std::max<GLsizeiptr>(dataSize, uniformBlockSizes[slot]);
			auto allocation = owningContext->activeUniformBlockAllocator().alloc(rangeSize);
			ASSERT_OR_RETURN(, allocation.valid(), "Failed to allocate uniform block storage");
			owningContext->writeUniformRange(allocation, buffer, dataSize);
			owningContext->bindUniformRange(static_cast<GLuint>(slot), allocation.buffer, allocation.offset, rangeSize);
			uniformBlockRanges[slot] = {allocation, rangeSize};
		};
	}
#else
	(void)lightingConstants;
	broken = true;
	debug(LOG_ERROR, "Compute shaders are unavailable with static GL bindings");
#endif
}

gl_compute_pipeline_state_object::~gl_compute_pipeline_state_object()
{
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (computeShader)
	{
		glDeleteShader(computeShader);
	}
	if (program)
	{
		glDeleteProgram(program);
	}
#endif
}

void gl_compute_pipeline_state_object::bind()
{
	glUseProgram(program);
	for (size_t slot = 0; slot < uniformBlockRanges.size(); ++slot)
	{
		const auto& range = uniformBlockRanges[slot];
		if (range.first.valid() && owningContext != nullptr)
		{
			owningContext->bindUniformRange(static_cast<GLuint>(slot), range.first.buffer, range.first.offset, range.second);
		}
	}
}

void gl_compute_pipeline_state_object::set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks)
{
	for (size_t i = 0, e = uniform_blocks.size(); i < e && (first + i) < uniform_bind_functions.size(); ++i)
	{
		auto* buffer = std::get<0>(uniform_blocks[i]);
		if (buffer == nullptr || !uniform_bind_functions[first + i])
		{
			continue;
		}
		uniform_bind_functions[first + i](buffer, std::get<1>(uniform_blocks[i]));
	}
}

void gl_compute_pipeline_state_object::set_frame_uniform(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type, uint32_t currentGeneration)
{
	ASSERT_OR_RETURN(, slot < uniformBlockSizes.size(), "Uniform block slot %zu is out of range", slot);
	ASSERT_OR_RETURN(, owningContext != nullptr, "No owning context");
	if (uniformBlockSizes[slot] == 0)
	{
		return;
	}
	ASSERT(slot >= uniformBlockTypes.size() || uniformBlockTypes[slot] == type,
		"Uniform block slot %zu holds %s, not %s", slot, uniformBlockTypes[slot].name(), type.name());
	const bool usable = allocation.valid()
		&& allocation.generation == currentGeneration
		&& static_cast<GLsizeiptr>(allocation.size) >= uniformBlockSizes[slot];
	if (!usable)
	{
		owningContext->bindUniformRange(static_cast<GLuint>(slot), 0, 0, 0);
		uniformBlockRanges[slot] = {gl_uniform_block_allocator::Allocation{}, 0};
		return;
	}
	const gl_uniform_block_allocator::Allocation range{static_cast<GLuint>(allocation.handle), static_cast<GLintptr>(allocation.offset), nullptr};
	const GLsizeiptr rangeSize = static_cast<GLsizeiptr>(allocation.size);
	owningContext->bindUniformRange(static_cast<GLuint>(slot), range.buffer, range.offset, rangeSize);
	uniformBlockRanges[slot] = {range, rangeSize};
}

void gl_compute_pipeline_state_object::bind_sampled_textures(const std::vector<gfx_api::texture_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, !broken && program, "compute pipeline is broken");
	ASSERT(textures.size() == descs.size(), "Sampled texture count mismatch");
	for (size_t i = 0; i < textures.size(); ++i)
	{
		const auto& desc = descs[i];
		glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + desc.id));
		if (textures[i] != nullptr)
		{
			textures[i]->bind();
			if (owningContext != nullptr)
			{
				owningContext->applySamplerState(textures[i]->isArray() ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, desc);
			}
		}
	}
	glActiveTexture(GL_TEXTURE0);
}

void gl_compute_pipeline_state_object::bind_storage_images(const std::vector<gfx_api::storage_image_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, !broken && program, "compute pipeline is broken");
	ASSERT(textures.size() == descs.size(), "Storage image count mismatch");
#if !defined(WZ_STATIC_GL_BINDINGS)
	GLint maxUnits = 0;
	glGetIntegerv(GL_MAX_IMAGE_UNITS, &maxUnits);
	for (size_t i = 0; i < textures.size(); ++i)
	{
		const GLuint unit = static_cast<GLuint>(descs[i].slot);
		ASSERT(static_cast<GLint>(unit) < maxUnits, "Compute image unit %u is above GL_MAX_IMAGE_UNITS (%d)", unit, maxUnits);
		GLenum internalFormat = GL_RGBA8;
		const bool gles = owningContext != nullptr && owningContext->gles;
		if (auto* image = dynamic_cast<gl_texture*>(textures[i]))
		{
			internalFormat = to_gl_internalformat(image->internal_format, gles);
		}
		else if (auto* imageArray = dynamic_cast<gl_texture_array*>(textures[i]))
		{
			internalFormat = to_gl_internalformat(imageArray->internal_format, gles);
		}
		glBindImageTexture(unit, glTextureName(textures[i]), 0, GL_FALSE, 0, GL_READ_WRITE, internalFormat);
	}
#else
	(void)descs;
	(void)textures;
#endif
}

void gl_compute_pipeline_state_object::bind_storage_buffers(const std::vector<gfx_api::storage_buffer_input>& descs, const std::vector<gfx_api::buffer*>& buffers)
{
	ASSERT_OR_RETURN(, !broken && program, "compute pipeline is broken");
	ASSERT(buffers.size() == descs.size(), "Storage buffer count mismatch");
#if !defined(WZ_STATIC_GL_BINDINGS)
	GLint maxBindings = 0;
	glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &maxBindings);
	for (size_t i = 0; i < buffers.size(); ++i)
	{
		const GLuint binding = glComputeStorageBufferBinding(descs[i].slot);
		ASSERT(static_cast<GLint>(binding) < maxBindings, "Compute storage buffer binding %u is above GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS (%d)", binding, maxBindings);
		ASSERT(buffers[i] != nullptr, "compute storage buffer is null");
		auto* buffer = static_cast<gl_buffer*>(buffers[i]);
		ASSERT(buffer->usage == gfx_api::buffer::usage::storage_buffer, "compute storage buffer has the wrong usage");
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buffer->buffer);
	}
#else
	(void)descs;
	(void)buffers;
#endif
}

gfx_api::pipeline_state_object* gl_context::build_compute_pipeline(gfx_api::pipeline_state_object* existing, const gfx_api::compute_pipeline_create_info& info)
{
	if (!computeShadersSupported)
	{
		const gfx_api::shader_program_desc& shaderInfo = gfx_api::shader_catalog(info.shader_mode);
		GLint major = wz_GetGLIntegerv(GL_MAJOR_VERSION, 0);
		GLint minor = wz_GetGLIntegerv(GL_MINOR_VERSION, 0);
		debug(LOG_ERROR, "Compute shaders require desktop GL 4.3 or GLES 3.1 (context is %d.%d); \"%s\" is broken",
			major, minor, shaderInfo.friendly_name);
		auto* unsupported = new gfx_api::compute_pipeline_state_object();
		unsupported->broken = true;
		return unsupported;
	}

	auto* created = new gl_compute_pipeline_state_object(*this, info, shadowConstants);
	if (auto* previous = dynamic_cast<gl_compute_pipeline_handle*>(existing))
	{
		auto& entry = createdComputePipelines[previous->index];
		const bool entryWorks = entry.pso != nullptr && !entry.pso->broken && entry.pso->program;
		if (created->broken && entryWorks)
		{
			// Every handle to this entry would resolve to the failed program, so keep the working one and
			// return a broken object that names no entry.
			delete created;
			auto* failed = new gfx_api::compute_pipeline_state_object();
			failed->broken = true;
			return failed;
		}
		retireComputeProgram(entry.pso);
		entry.createInfo = std::make_shared<gfx_api::compute_pipeline_create_info>(info);
		entry.pso = created;
		return new gl_compute_pipeline_handle(*this, previous->index, created->broken);
	}
	createdComputePipelines.push_back(ComputePipelineRegistry{ std::make_shared<gfx_api::compute_pipeline_create_info>(info), created });
	return new gl_compute_pipeline_handle(*this, createdComputePipelines.size() - 1, created->broken);
}

void gl_context::bind_compute_pipeline(gfx_api::pipeline_state_object* pso)
{
	ASSERT(isComputePassActive(), "bind_compute_pipeline outside a compute pass");
	// Cleared first, so a failed bind can't leave the previous program to be dispatched.
	currentComputeProgram = nullptr;
	auto* handle = dynamic_cast<gl_compute_pipeline_handle*>(pso);
	ASSERT_OR_RETURN(, handle != nullptr, "compute pipeline is not ready");
	auto* program = handle->current();
	ASSERT_OR_RETURN(, program != nullptr && !program->broken && program->program, "compute pipeline is broken");
	currentComputeProgram = program;
	// glUseProgram below does not go through bind_pipeline, which is what
	// updates current_program. Leave the graphics cache empty so the next
	// graphics bind cannot skip glUseProgram.
	current_program = nullptr;
	program->bind();
}

void gl_context::retireComputeProgram(gl_compute_pipeline_state_object* program)
{
	if (program == currentComputeProgram)
	{
		currentComputeProgram = nullptr;
	}
	delete program;
}

void gl_context::dispatch_compute(uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ)
{
	ASSERT(isComputePassActive(), "dispatch_compute outside a compute pass");
	ASSERT_OR_RETURN(, currentComputeProgram != nullptr, "currentComputeProgram == NULL");
	ASSERT(groupsX >= 1 && groupsY >= 1 && groupsZ >= 1, "compute dispatch axis is 0");
#if !defined(WZ_STATIC_GL_BINDINGS)
	glDispatchCompute(groupsX, groupsY, groupsZ);
	if (!currentComputeProgram->storage_images.empty())
	{
		imageStoresAwaitFetchBarrier = true;
	}
#endif
}

bool gl_context::supportsComputeShaders() const
{
	return computeShadersSupported;
}

gfx_api::texture* gl_context::create_storage_texture(size_t width, size_t height, gfx_api::pixel_format format, const std::string& debugName)
{
	if (width == 0 || height == 0)
	{
		return nullptr;
	}
	if (!textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d, format, gfx_api::pixel_format_usage::storage_image))
	{
		debug(LOG_ERROR, "Format is not supported as a storage image: %s", debugName.c_str());
		return nullptr;
	}
#if defined(WZ_STATIC_GL_BINDINGS)
	debug(LOG_ERROR, "Immutable storage textures are unavailable with static GL bindings");
	return nullptr;
#else
	if (glTexStorage2D == nullptr)
	{
		debug(LOG_ERROR, "glTexStorage2D is unavailable");
		return nullptr;
	}
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "width (%zu) exceeds GLsizei max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "height (%zu) exceeds GLsizei max", height);
	auto* new_texture = new gl_texture();
	new_texture->gles = gles;
	new_texture->mip_count = 1;
	new_texture->internal_format = format;
	new_texture->tex_width = width;
	new_texture->tex_height = height;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	new_texture->debugName = debugName;
#endif
	new_texture->bind();
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (!debugName.empty())
	{
		wzGLObjectLabel(GL_TEXTURE, new_texture->id(), -1, debugName.c_str());
	}
#endif
	glTexStorage2D(GL_TEXTURE_2D, 1, to_gl_internalformat(format, gles), static_cast<GLsizei>(width), static_cast<GLsizei>(height));
	new_texture->unbind();
	return new_texture;
#endif
}

void gl_context::bind_pipeline(gfx_api::pipeline_state_object* pso, bool notextures)
{
	ASSERT(!isComputePassActive(), "graphics pipeline bind inside a compute pass");
	gl_pipeline_id* newPSOId = static_cast<gl_pipeline_id*>(pso);
	// lookup pipeline
	auto& pipelineInfo = createdPipelines[newPSOId->psoID];
	gl_pipeline_state_object* new_program = pipelineInfo.pso;
	if (current_program != new_program)
	{
		current_program = new_program;
		current_program->bind();
		if (notextures)
		{
			glBindTexture(GL_TEXTURE_2D, 0);
			glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
		}
	}
}

inline void gl_context::enableVertexAttribArray(GLuint index)
{
	glEnableVertexAttribArray(index);
	ASSERT(enabledVertexAttribIndexes.capacity() >= static_cast<size_t>(index), "Insufficient room in enabledVertexAttribIndexes for: %u", (unsigned int) index);
	enabledVertexAttribIndexes[static_cast<size_t>(index)] = true;
}

inline void gl_context::disableVertexAttribArray(GLuint index)
{
	glDisableVertexAttribArray(index);
	ASSERT(enabledVertexAttribIndexes.size() >= static_cast<size_t>(index), "Insufficient room in enabledVertexAttribIndexes for: %u", (unsigned int) index);
	enabledVertexAttribIndexes[static_cast<size_t>(index)] = false;
}

void gl_context::bind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	for (size_t i = 0, e = vertex_buffers_offset.size(); i < e && (first + i) < current_program->vertex_buffer_desc.size(); ++i)
	{
		const auto& buffer_desc = current_program->vertex_buffer_desc[first + i];
		auto* buffer = static_cast<gl_buffer*>(std::get<0>(vertex_buffers_offset[i]));
		if (buffer == nullptr)
		{
			continue;
		}
		ASSERT(buffer->usage == gfx_api::buffer::usage::vertex_buffer, "bind_vertex_buffers called with non-vertex-buffer");
		buffer->bind();
		for (const auto& attribute : buffer_desc.attributes)
		{
			enableVertexAttribArray(static_cast<GLuint>(attribute.id));

			if (get_type(attribute.type) == GL_INT || attribute.type == gfx_api::vertex_attribute_type::u8x4_uint)
			{
				#if !defined(WZ_STATIC_GL_BINDINGS)
					// glVertexAttribIPointer only supported in: OpenGL 3.0+, OpenGL ES 3.0+
					ASSERT(glVertexAttribIPointer != nullptr, "Missing glVertexAttribIPointer?");
				#endif
				glVertexAttribIPointer(static_cast<GLuint>(attribute.id), get_size(attribute.type), get_type(attribute.type), static_cast<GLsizei>(buffer_desc.stride), reinterpret_cast<void*>(attribute.offset + std::get<1>(vertex_buffers_offset[i])));
			}
			else
			{
				glVertexAttribPointer(static_cast<GLuint>(attribute.id), get_size(attribute.type), get_type(attribute.type), get_normalisation(attribute.type), static_cast<GLsizei>(buffer_desc.stride), reinterpret_cast<void*>(attribute.offset + std::get<1>(vertex_buffers_offset[i])));
			}

			if (buffer_desc.rate == gfx_api::vertex_attribute_input_rate::instance)
			{
				if (hasInstancedRenderingSupport)
				{
					wz_dyn_glVertexAttribDivisor(static_cast<GLuint>(attribute.id), 1);
				}
				else
				{
					debug(LOG_ERROR, "Instanced rendering is unsupported, but instanced rendering attribute used");
				}
			}
		}
	}
}

void gl_context::unbind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	for (size_t i = 0, e = vertex_buffers_offset.size(); i < e && (first + i) < current_program->vertex_buffer_desc.size(); ++i)
	{
		const auto& buffer_desc = current_program->vertex_buffer_desc[first + i];
		for (const auto& attribute : buffer_desc.attributes)
		{
			if (buffer_desc.rate == gfx_api::vertex_attribute_input_rate::instance)
			{
				if (hasInstancedRenderingSupport)
				{
					wz_dyn_glVertexAttribDivisor(static_cast<GLuint>(attribute.id), 0); // reset
				}
			}
			disableVertexAttribArray(static_cast<GLuint>(attribute.id));
		}
	}
	glBindBuffer(to_gl(gfx_api::buffer::usage::vertex_buffer), 0);
}

void gl_context::disable_all_vertex_buffers()
{
	for (GLuint index = 0; index < static_cast<GLuint>(enabledVertexAttribIndexes.size()); ++index)
	{
		if(enabledVertexAttribIndexes[index])
		{
			if (hasInstancedRenderingSupport)
			{
				wz_dyn_glVertexAttribDivisor(index, 0); // reset
			}
			disableVertexAttribArray(index);
		}
	}
	glBindBuffer(to_gl(gfx_api::buffer::usage::vertex_buffer), 0);
}

void gl_context::bind_streamed_vertex_buffers(const void* data, const std::size_t size)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	ASSERT(size > 0, "bind_streamed_vertex_buffers called with size 0");
	glBindBuffer(GL_ARRAY_BUFFER, scratchbuffer);
	if (scratchbuffer_size > 0)
	{
		glBufferData(GL_ARRAY_BUFFER, scratchbuffer_size, nullptr, GL_STREAM_DRAW); // orphan previous buffer
	}
	glBufferData(GL_ARRAY_BUFFER, size, data, GL_STREAM_DRAW);
	scratchbuffer_size = size;
	const auto& buffer_desc = current_program->vertex_buffer_desc[0];
	for (const auto& attribute : buffer_desc.attributes)
	{
		enableVertexAttribArray(static_cast<GLuint>(attribute.id));
		glVertexAttribPointer(static_cast<GLuint>(attribute.id), get_size(attribute.type), get_type(attribute.type), get_normalisation(attribute.type), static_cast<GLsizei>(buffer_desc.stride), nullptr);
	}
}

void gl_context::bind_index_buffer(gfx_api::buffer& _buffer, const gfx_api::index_type&)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	auto& buffer = static_cast<gl_buffer&>(_buffer);
	ASSERT(buffer.usage == gfx_api::buffer::usage::index_buffer, "Passed gfx_api::buffer is not an index buffer");
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.buffer);
}

void gl_context::unbind_index_buffer(gfx_api::buffer&)
{
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

static float transparentBlackFloats[] = {0.0, 0.0, 0.0, 0.0};
static float opaqueBlackFloats[] = {0.0, 0.0, 0.0, 1.0};
static float opaqueWhiteFloats[] = {1.0, 1.0, 1.0, 1.0};
static float* to_gl(gfx_api::border_color border)
{
	switch (border)
	{
		case gfx_api::border_color::none:
		case gfx_api::border_color::transparent_black:
			return transparentBlackFloats;
		case gfx_api::border_color::opaque_black:
			return opaqueBlackFloats;
		case gfx_api::border_color::opaque_white:
			return opaqueWhiteFloats;
	}
	debug(LOG_FATAL, "Unsupported border_color");
	return transparentBlackFloats;
}

void gl_context::applySamplerState(GLenum target, const gfx_api::texture_input& desc)
{
	switch (desc.sampler)
	{
		case gfx_api::sampler_type::nearest_clamped:
		case gfx_api::sampler_type::nearest_depth:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			break;
		case gfx_api::sampler_type::nearest_border:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
#if !defined(__EMSCRIPTEN__)
			if (hasBorderClampSupport)
			{
				glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
				glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
				glTexParameterfv(target, GL_TEXTURE_BORDER_COLOR, to_gl(desc.border));
				break;
			}
#else
			// POSSIBLE FIXME: Emulate GL_CLAMP_TO_BORDER for WebGL?
#endif
			break;
		case gfx_api::sampler_type::bilinear:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			break;
		case gfx_api::sampler_type::bilinear_repeat:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_REPEAT);
			glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_REPEAT);
			break;
		case gfx_api::sampler_type::bilinear_border:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
#if !defined(__EMSCRIPTEN__)
			if (hasBorderClampSupport)
			{
				glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
				glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
				glTexParameterfv(target, GL_TEXTURE_BORDER_COLOR, to_gl(desc.border));
				break;
			}
#else
			// POSSIBLE FIXME: Emulate GL_CLAMP_TO_BORDER for WebGL?
#endif
			break;
		case gfx_api::sampler_type::bilinear_mip_clamped:
			// Integer textureLod levels only: no blending between mips, which keeps each cascade on its own mip.
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			break;
		case gfx_api::sampler_type::anisotropic_repeat:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_REPEAT);
			glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_REPEAT);
			if (GLAD_GL_EXT_texture_filter_anisotropic)
			{
				glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY_EXT, MIN(4.0f, maxTextureAnisotropy));
			}
			break;
		case gfx_api::sampler_type::anisotropic:
			glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			if (GLAD_GL_EXT_texture_filter_anisotropic)
			{
				glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY_EXT, MIN(4.0f, maxTextureAnisotropy));
			}
			break;
	}
}

void gl_context::bind_textures(const std::vector<gfx_api::texture_input>& texture_descriptions, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	ASSERT(textures.size() <= texture_descriptions.size(), "Received more textures than expected");
	for (size_t i = 0; i < texture_descriptions.size() && i < textures.size(); ++i)
	{
		const auto& desc = texture_descriptions[i];
		gfx_api::abstract_texture *pTextureToBind = textures[i];
		glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + desc.id));
		if (pTextureToBind == nullptr)
		{
			switch (desc.target)
			{
				case gfx_api::pixel_format_target::texture_2d:
					pTextureToBind = pDefaultTexture;
					break;
				case gfx_api::pixel_format_target::texture_2d_array:
					pTextureToBind = pDefaultArrayTexture;
					break;
				case gfx_api::pixel_format_target::depth_map:
					pTextureToBind = pDefaultDepthTexture;
					break;
			}
		}
		ASSERT(pTextureToBind && (pTextureToBind->isArray() == (desc.target == gfx_api::pixel_format_target::texture_2d_array || desc.target == gfx_api::pixel_format_target::depth_map)), "Found a mismatch!");
		const auto type = pTextureToBind->isArray() ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
		const auto unusedtype = pTextureToBind->isArray() ? GL_TEXTURE_2D : GL_TEXTURE_2D_ARRAY;
		glBindTexture(unusedtype, 0);
		pTextureToBind->bind();
		if (textures[i] == nullptr)
		{
			// we're using a default texture, so skip changing filters
			continue;
		}
		applySamplerState(type, desc);
	}
	glActiveTexture(GL_TEXTURE0);
}

void gl_context::set_constants(const void* buffer, const size_t& size)
{
	if (isComputePassActive())
	{
		ASSERT_OR_RETURN(, currentComputeProgram != nullptr, "currentComputeProgram == NULL");
		currentComputeProgram->set_uniforms(0, { std::make_tuple(buffer, size) });
		return;
	}
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	current_program->set_constants(buffer, size);
}

void gl_context::set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks)
{
	if (isComputePassActive())
	{
		ASSERT_OR_RETURN(, currentComputeProgram != nullptr, "currentComputeProgram == NULL");
		currentComputeProgram->set_uniforms(first, uniform_blocks);
		return;
	}
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	current_program->set_uniforms(first, uniform_blocks);
}

gfx_api::frame_uniform_allocation gl_context::upload_frame_uniform_raw(const void* data, size_t size)
{
	// The consumers are not known here, so reserve the std140 size of the block (rounded up to a multiple of 16)
	// since a bound range must cover it all
	const GLsizeiptr rangeSize = static_cast<GLsizeiptr>((size + 15) & ~static_cast<size_t>(15));
	auto allocation = activeUniformBlockAllocator().alloc(rangeSize);
	ASSERT_OR_RETURN({}, allocation.valid(), "Failed to allocate %ld bytes of uniform block storage", static_cast<long>(rangeSize));

	writeUniformRange(allocation, data, static_cast<GLsizeiptr>(size));

	gfx_api::frame_uniform_allocation result;
	result.handle = allocation.buffer;
	result.offset = static_cast<uint32_t>(allocation.offset);
	result.size = static_cast<uint32_t>(rangeSize);
	result.generation = frameUniformGeneration();
	return result;
}

void gl_context::set_frame_uniform_at(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type)
{
	if (isComputePassActive())
	{
		ASSERT_OR_RETURN(, currentComputeProgram != nullptr, "currentComputeProgram == NULL");
		currentComputeProgram->set_frame_uniform(slot, allocation, type, frameUniformGeneration());
		return;
	}
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	current_program->set_frame_uniform(slot, allocation, type, frameUniformGeneration());
}

bool gl_context::ensurePatchVertices4()
{
	ASSERT_OR_RETURN(false, hasTessellationSupport, "Tessellation is unavailable");
#if !defined(WZ_STATIC_GL_BINDINGS)
	// GL_PATCH_VERTICES is context state (and nothing else sets it) - set once
	if (!patchVertices4Set)
	{
		glPatchParameteri(GL_PATCH_VERTICES, 4);
		patchVertices4Set = true;
	}
	return true;
#else
	return false;
#endif
}

void gl_context::draw(const size_t& offset, const size_t &count, const gfx_api::primitive_type &primitive)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	ASSERT(offset <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "offset (%zu) exceeds GLint max", offset);
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "count (%zu) exceeds GLsizei max", count);
	if (primitive == gfx_api::primitive_type::patch_list_4)
	{
		ASSERT_OR_RETURN(, ensurePatchVertices4(), "Tessellation is unavailable");
	}
	glDrawArrays(to_gl(primitive), static_cast<GLint>(offset), static_cast<GLsizei>(count));
}

void gl_context::draw_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, std::size_t instance_count)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	ASSERT_OR_RETURN(, hasInstancedRenderingSupport, "Instanced rendering is unavailable");
	ASSERT(offset <= static_cast<size_t>(std::numeric_limits<GLint>::max()), "offset (%zu) exceeds GLint max", offset);
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "count (%zu) exceeds GLsizei max", count);
	ASSERT(instance_count <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "instance_count (%zu) exceeds GLsizei max", count);
	wz_dyn_glDrawArraysInstanced(to_gl(primitive), static_cast<GLint>(offset), static_cast<GLsizei>(count), static_cast<GLsizei>(instance_count));
}

void gl_context::draw_elements(const size_t& offset, const size_t &count, const gfx_api::primitive_type &primitive, const gfx_api::index_type& index)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "count (%zu) exceeds GLsizei max", count);
	if (primitive == gfx_api::primitive_type::patch_list_4)
	{
		ASSERT_OR_RETURN(, ensurePatchVertices4(), "Tessellation is unavailable");
	}
	glDrawElements(to_gl(primitive), static_cast<GLsizei>(count), to_gl(index), reinterpret_cast<void*>(offset));
}

void gl_context::draw_elements_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, const gfx_api::index_type& index, std::size_t instance_count)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	ASSERT_OR_RETURN(, hasInstancedRenderingSupport, "Instanced rendering is unavailable");
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "count (%zu) exceeds GLsizei max", count);
	ASSERT(instance_count <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()), "instance_count (%zu) exceeds GLsizei max", count);
	wz_dyn_glDrawElementsInstanced(to_gl(primitive), static_cast<GLsizei>(count), to_gl(index), reinterpret_cast<void*>(offset),  static_cast<GLsizei>(instance_count));
}

void gl_context::set_polygon_offset(const float& factor, const float& units)
{
	glPolygonOffset(factor, units);
}

void gl_context::set_ui_scissor(const optional<glm::vec4>& normalizedRect)
{
	if (!normalizedRect.has_value())
	{
		glDisable(GL_SCISSOR_TEST);
		return;
	}
	// The viewport the pass draws to (GL's window coordinates start at the bottom left)
	GLint viewport[4] = {0, 0, 0, 0};
	glGetIntegerv(GL_VIEWPORT, viewport);
	const glm::vec4 &rect = normalizedRect.value();
	const float width = static_cast<float>(viewport[2]);
	const float height = static_cast<float>(viewport[3]);
	const GLint x0 = viewport[0] + static_cast<GLint>(std::floor(rect.x * width));
	const GLint x1 = viewport[0] + static_cast<GLint>(std::ceil(rect.z * width));
	const GLint y0 = viewport[1] + static_cast<GLint>(std::floor((1.f - rect.w) * height));
	const GLint y1 = viewport[1] + static_cast<GLint>(std::ceil((1.f - rect.y) * height));
	glEnable(GL_SCISSOR_TEST);
	glScissor(x0, y0, std::max(x1 - x0, 0), std::max(y1 - y0, 0));
}

void gl_context::set_depth_range(const float& min, const float& max)
{
#if !defined(__EMSCRIPTEN__)
	if (!gles)
	{
		glDepthRange(min, max);
	}
	else
#endif
	{
		glDepthRangef(min, max);
	}
}

int32_t gl_context::get_context_value(const context_value property)
{
	GLint value = 0;
	switch (property)
	{
		case gfx_api::context::context_value::MAX_SAMPLES:
			return maxMultiSampleBufferFormatSamples;
		case gfx_api::context::context_value::MAX_TESS_GEN_LEVEL:
#if !defined(WZ_STATIC_GL_BINDINGS)
			if (hasTessellationSupport)
			{
				glGetIntegerv(GL_MAX_TESS_GEN_LEVEL, &value);
			}
#endif
			return value;
		case gfx_api::context::context_value::MAX_VERTEX_OUTPUT_COMPONENTS:
			// special-handling for MAX_VERTEX_OUTPUT_COMPONENTS
#if !defined(__EMSCRIPTEN__)
			if (!gles)
			{
				if (GLAD_GL_VERSION_3_2)
				{
					glGetIntegerv(GL_MAX_VERTEX_OUTPUT_COMPONENTS, &value);
				}
				else
				{
					// for earlier OpenGL, just default to MAX_VARYING_FLOATS
					glGetIntegerv(GL_MAX_VARYING_FLOATS, &value);
				}
			}
			else
			{
				if (GLAD_GL_ES_VERSION_3_0)
				{
					glGetIntegerv(GL_MAX_VERTEX_OUTPUT_COMPONENTS, &value);
				}
				else
				{
					// for OpenGL ES 2.0, use GL_MAX_VARYING_VECTORS * 4 ...
					glGetIntegerv(GL_MAX_VARYING_VECTORS, &value);
					value *= 4;
				}
			}
#else
			// For WebGL 2
			glGetIntegerv(GL_MAX_VERTEX_OUTPUT_COMPONENTS, &value);
#endif
			break;
		default:
			glGetIntegerv(to_gl(property), &value);
			break;
	}

	return value;
}

#if !defined(__EMSCRIPTEN__)

uint64_t gl_context::get_estimated_vram_mb(bool dedicatedOnly)
{
	if (GLAD_GL_NVX_gpu_memory_info)
	{
		// If GL_NVX_gpu_memory_info is available, get the total dedicated graphics memory
		GLint total_graphics_mem_kb = 0;
		glGetIntegerv(GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX, &total_graphics_mem_kb);
		debug(LOG_3D, "GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX: %d", total_graphics_mem_kb);

		if (total_graphics_mem_kb > 0)
		{
			return static_cast<uint64_t>(total_graphics_mem_kb / 1024);
		}
	}
	else if (GLAD_GL_ATI_meminfo && !dedicatedOnly)
	{
		// For GL_ATI_meminfo, get the current free texture memory (stats_kb[0])
		GLint stats_kb[4] = {0, 0, 0, 0};
		glGetIntegerv(GL_TEXTURE_FREE_MEMORY_ATI, stats_kb);
		if (stats_kb[0] > 0)
		{
			debug(LOG_3D, "GL_TEXTURE_FREE_MEMORY_ATI [0: total pool avail]: %d", stats_kb[0]);
			debug(LOG_3D, "GL_TEXTURE_FREE_MEMORY_ATI [1: largest pool avail]: %d", stats_kb[1]);

			uint64_t currentFreeTextureMemory_mb = static_cast<uint64_t>(stats_kb[0] / 1024);
			return currentFreeTextureMemory_mb;
		}
	}

#if defined (__APPLE__)
	WzString openGL_vendor = (const char*)wzSafeGlGetString(GL_VENDOR);
	WzString openGL_renderer = (const char*)wzSafeGlGetString(GL_RENDERER);
	if (openGL_vendor == "Apple" && openGL_renderer.startsWith("Apple"))
	{
		// For Apple GPUs, use system ("unified") RAM value
		auto systemRAMinMiB = wzGetCurrentSystemRAM();
		return systemRAMinMiB;
	}
#endif

	return 0;
}

#else

uint64_t gl_context::get_estimated_vram_mb(bool dedicatedOnly)
{
	return 0;
}

#endif

// MARK: gl_context - debug

void gl_context::debugStringMarker(const char *str)
{
#if defined(GL_GREMEDY_string_marker)
	if (GLAD_GL_GREMEDY_string_marker)
	{
		glStringMarkerGREMEDY(0, str);
	}
#else
	// not supported
#endif
}

void gl_context::debugSceneBegin(const char *descr)
{
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (khr_debug)
	{
		wzGLPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, descr);
	}
#else
	// not supported
#endif
}

void gl_context::debugSceneEnd(const char *descr)
{
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (khr_debug)
	{
		wzGLPopDebugGroup();
	}
#else
	// not supported
#endif
}

bool gl_context::debugPerfAvailable()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	return GLAD_GL_ARB_timer_query;
#else
	return false;
#endif
}

bool gl_context::debugPerfStart(size_t sample)
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	if (GLAD_GL_ARB_timer_query)
	{
		char text[80];
		ssprintf(text, "Starting performance sample %02zu", sample);
		debugStringMarker(text);
		perfStarted = true;
		return true;
	}
	return false;
#else
	return false;
#endif
}

void gl_context::debugPerfStop()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	perfStarted = false;
#endif
}

void gl_context::debugPerfBegin(PERF_POINT pp, const char *descr)
{
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (khr_debug)
	{
		wzGLPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, pp, -1, descr);
	}
#endif
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	if (!perfStarted)
	{
		return;
	}
	glBeginQuery(GL_TIME_ELAPSED, perfpos[pp]);
#endif
}

void gl_context::debugPerfEnd(PERF_POINT pp)
{
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (khr_debug)
	{
		wzGLPopDebugGroup();
	}
#endif
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	if (!perfStarted)
	{
		return;
	}
	glEndQuery(GL_TIME_ELAPSED);
#endif
}

uint64_t gl_context::debugGetPerfValue(PERF_POINT pp)
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	GLuint64 count;
	glGetQueryObjectui64v(perfpos[pp], GL_QUERY_RESULT, &count);
	return count;
#else
	return 0;
#endif
}

static std::vector<std::string> splitStringIntoVector(const char* pStr, char delimeter)
{
	const char *pStrBegin = pStr;
	const char *pStrEnd = pStrBegin + strlen(pStr);
	std::vector<std::string> result;
	for (const char *i = pStrBegin; i < pStrEnd;)
	{
		const char *j = std::find(i, pStrEnd, delimeter);
		result.push_back(std::string(i, j));
		i = j + 1;
	}
	return result;
}

static std::vector<std::string> wzGLGetStringi_GL_EXTENSIONS_Impl()
{
	std::vector<std::string> extensions;

#if !defined(WZ_STATIC_GL_BINDINGS)
	if (!glGetIntegerv || !glGetStringi)
	{
		return extensions;
	}
#endif

	GLint ext_count = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &ext_count);
	if (ext_count < 0)
	{
		ext_count = 0;
	}
	for (GLint i = 0; i < ext_count; i++)
	{
		const char *pGLStr = (const char*) glGetStringi(GL_EXTENSIONS, i);
		if (pGLStr != nullptr)
		{
			extensions.push_back(std::string(pGLStr));
		}
	}

	return extensions;
}

#if !defined(__EMSCRIPTEN__)

// Returns a space-separated list of OpenGL extensions
static std::vector<std::string> getGLExtensions()
{
	std::vector<std::string> extensions;
	if (GLAD_GL_VERSION_3_0)
	{
		// OpenGL 3.0+
		return wzGLGetStringi_GL_EXTENSIONS_Impl();
	}
	else
	{
		// OpenGL < 3.0
		ASSERT_OR_RETURN(extensions, glGetString != nullptr, "glGetString is null");
		const char *pExtensionsStr = (const char *) glGetString(GL_EXTENSIONS);
		if (pExtensionsStr != nullptr)
		{
			extensions = splitStringIntoVector(pExtensionsStr, ' ');
		}
	}
	return extensions;
}

#else

// Return a list of *enabled* WebGL extensions
static std::vector<std::string> getGLExtensions()
{
	// Note: Only works after initWebGLExtensions() has been called
	return std::vector<std::string>(enabledWebGLExtensions.begin(), enabledWebGLExtensions.end());
}

#endif // !defined(__EMSCRIPTEN__)

std::map<std::string, std::string> gl_context::getBackendGameInfo()
{
	std::map<std::string, std::string> backendGameInfo;
	backendGameInfo["openGL_vendor"] = opengl.vendor;
	backendGameInfo["openGL_renderer"] = opengl.renderer;
	backendGameInfo["openGL_version"] = opengl.version;
	backendGameInfo["openGL_GLSL_version"] = opengl.GLSLversion;
#if !defined(__EMSCRIPTEN__)
	backendGameInfo["GL_EXTENSIONS"] = fmt::format("{}",fmt::join(getGLExtensions()," "));
#else
	backendGameInfo["GL_EXTENSIONS"] = fmt::format("{}",fmt::join(enabledWebGLExtensions," "));
#endif
	return backendGameInfo;
}

const std::string& gl_context::getFormattedRendererInfoString() const
{
	return formattedRendererInfoString;
}

std::string gl_context::getOpenGLVersionString() const
{
	std::string openGLVersionStr;
	GLint gl_majorversion = wz_GetGLIntegerv(GL_MAJOR_VERSION, 0);
	GLint gl_minorversion = wz_GetGLIntegerv(GL_MINOR_VERSION, 0);
	if (gl_majorversion > 0)
	{
		openGLVersionStr = std::to_string(gl_majorversion) + "." + std::to_string(gl_minorversion);
	}
	else
	{
		// Failed to retrieve OpenGL version from GL_MAJOR_VERSION / GL_MINOR_VERSION
		// Likely < OpenGL 3.0
		// Extract version from GL_VERSION

		int major = 0, minor = 0;

		const char* version = nullptr;
		const char* prefixes[] = {
			"OpenGL ES-CM ",
			"OpenGL ES-CL ",
			"OpenGL ES ",
			NULL
		};

		version = (const char*) glGetString(GL_VERSION);
		if (version)
		{
			for (size_t i = 0;  prefixes[i];  i++) {
				const size_t length = strlen(prefixes[i]);
				if (strncmp(version, prefixes[i], length) == 0) {
					version += length;
					break;
				}
			}

			#ifdef _MSC_VER
				sscanf_s(version, "%d.%d", &major, &minor);
			#else
				sscanf(version, "%d.%d", &major, &minor);
			#endif

			openGLVersionStr = std::to_string(major) + "." + std::to_string(minor);
		}
		else
		{
			openGLVersionStr = "<unknown version>";
		}
	}
	if (gles)
	{
		openGLVersionStr = "ES " + openGLVersionStr;
	}
	return openGLVersionStr;
}

std::string gl_context::calculateFormattedRendererInfoString() const
{
	std::string formattedStr = std::string("OpenGL ") + getOpenGLVersionString();
	const char * pRendererStr = (const char*) glGetString(GL_RENDERER);
	if (pRendererStr)
	{
		formattedStr += std::string(" (") + pRendererStr + ")";
	}

	return formattedStr;
}

gfx_api::BackendInfoForDisplay gl_context::getBackendInfoForDisplay()
{
	gfx_api::BackendInfoForDisplay info;
	info.backend = "OpenGL";
	info.version = getOpenGLVersionString();
	info.renderer = getCleanGLRenderer((const char*)glGetString(GL_RENDERER));
	info.estimatedVRAMinMiB = get_estimated_vram_mb(false);
	return info;
}

static const unsigned int channelsPerPixel = 3;

namespace
{

class GLCapturedFrame final : public CapturedFrame
{
public:
	explicit GLCapturedFrame(std::unique_ptr<iV_Image> image)
	: image(std::move(image))
	{ }

	std::unique_ptr<iV_Image> toImage() override { return std::move(image); }

private:
	std::unique_ptr<iV_Image> image;
};

} // anonymous namespace

bool gl_context::getScreenshot(std::function<void (std::unique_ptr<CapturedFrame>)> callback)
{
	ASSERT_OR_RETURN(false, callback.operator bool(), "Must provide a valid callback");

	// IMPORTANT: Must get the size of the viewport directly from the viewport, to account for
	//            high-DPI / display scaling factors (or only a sub-rect of the full viewport
	//            will be captured, as the logical screenWidth/Height may differ from the
	//            underlying viewport pixel dimensions).
	GLint m_viewport[4] = {0,0,0,0};
	glGetIntegerv(GL_VIEWPORT, m_viewport);

	if (m_viewport[2] == 0 || m_viewport[3] == 0)
	{
		// Failed to get useful / non-0 viewport size
		debug(LOG_3D, "GL_VIEWPORT either failed or returned an invalid size");
		return false;
	}

	auto image = std::make_unique<iV_Image>();
	auto width = m_viewport[2];
	auto height = m_viewport[3];
	bool allocateResult = image->allocate(width, height, (gles) ? 4 : channelsPerPixel); // RGB (or RGBA)
	ASSERT_OR_RETURN(false, allocateResult, "Failed to allocate buffer");

	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, image->width(), image->height(), (gles) ? GL_RGBA : GL_RGB, GL_UNSIGNED_BYTE, image->bmp_w());
	if (gles)
	{
		ASSERT_OR_RETURN(false, image->convert_channels({0, 1, 2}), "Failed to convert the screenshot to RGB");
	}

	callback(std::make_unique<GLCapturedFrame>(std::move(image)));

	return true;
}

// MARK: khr_callback

#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)

static const PreprocessedASCIISearchString OOM_GL_ERROR_SEARCH_STRING = PreprocessedASCIISearchString("GL_OUT_OF_MEMORY");
static std::atomic<bool> khrCallbackOomDetected(false);

static const char *cbsource(GLenum source)
{
	switch (source)
	{
		case GL_DEBUG_SOURCE_API: return "API";
		case GL_DEBUG_SOURCE_WINDOW_SYSTEM: return "WM";
		case GL_DEBUG_SOURCE_SHADER_COMPILER: return "SC";
		case GL_DEBUG_SOURCE_THIRD_PARTY: return "3P";
		case GL_DEBUG_SOURCE_APPLICATION: return "WZ";
		default: case GL_DEBUG_SOURCE_OTHER: return "OTHER";
	}
}

static const char *cbtype(GLenum type)
{
	switch (type)
	{
		case GL_DEBUG_TYPE_ERROR: return "Error";
		case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: return "Deprecated";
		case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR: return "Undefined";
		case GL_DEBUG_TYPE_PORTABILITY: return "Portability";
		case GL_DEBUG_TYPE_PERFORMANCE: return "Performance";
		case GL_DEBUG_TYPE_MARKER: return "Marker";
		default: case GL_DEBUG_TYPE_OTHER: return "Other";
	}
}

static const char *cbseverity(GLenum severity)
{
	switch (severity)
	{
		case GL_DEBUG_SEVERITY_HIGH: return "High";
		case GL_DEBUG_SEVERITY_MEDIUM: return "Medium";
		case GL_DEBUG_SEVERITY_LOW: return "Low";
		case GL_DEBUG_SEVERITY_NOTIFICATION: return "Notification";
		default: return "Other";
	}
}

static void GLAPIENTRY khr_callback(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *message, const void *userParam)
{
	(void)userParam; // we pass in NULL here
	(void)length; // length of message, buggy on some drivers, don't use
	(void)id; // message id
	code_part log_level = LOG_INFO;
	if (type == GL_DEBUG_TYPE_ERROR)
	{
		if (severity == GL_DEBUG_SEVERITY_HIGH)
		{
			log_level = LOG_ERROR;

			// detect OUT_OF_MEMORY errors, set flag
			if (message != nullptr && containsSubstringPreprocessed(message, std::min<size_t>(length, strnlen(message, length)), OOM_GL_ERROR_SEARCH_STRING))
			{
				khrCallbackOomDetected.store(true);
			}
		}
	}
	debugLogFromGfxCallback(log_level, "GL::%s(%s:%s) : %s", cbsource(source), cbtype(type), cbseverity(severity), (message != nullptr) ? message : "");
}

#endif // defined(WZ_GL_KHR_DEBUG_SUPPORTED)

uint32_t gl_context::getSuggestedDefaultDepthBufferResolution() const
{
#if defined(GL_NVX_gpu_memory_info)
	// Use a (very simple) heuristic, that may or may not be useful - but basically try to find graphics cards that have lots of memory...
	if (GLAD_GL_NVX_gpu_memory_info)
	{
		// If GL_NVX_gpu_memory_info is available, get the total dedicated graphics memory
		GLint total_graphics_mem_kb = 0;
		glGetIntegerv(GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX, &total_graphics_mem_kb);
		debug(LOG_3D, "GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX: %d", total_graphics_mem_kb);

		if ((total_graphics_mem_kb / 1024) >= 8192) // If >= 8 GiB graphics memory
		{
			return 4096;
		}
		else
		{
			return 2048;
		}
	}
#endif
//	else if (GLAD_GL_ATI_meminfo)
//	{
//		// For GL_ATI_meminfo, we could get the current free texture memory (w/ GL_TEXTURE_FREE_MEMORY_ATI, checking stats_kb[0])
//		// However we don't really have any way of differentiating between dedicated VRAM and shared system memory (ex. with integrated graphics)
//		// So instead, just ignore this
//	}

	// don't currently have a good way of checking video memory on this system
	// check some specific GL_RENDERER values...
#if defined(WZ_OS_WIN)
	WzString openGL_renderer = (const char*)wzSafeGlGetString(GL_RENDERER);
	if (openGL_renderer.startsWith("Intel(R) HD Graphics"))
	{
		// always default to 2048 on Intel HD Graphics...
		return 2048;
	}
#elif defined (__APPLE__)
	WzString openGL_vendor = (const char*)wzSafeGlGetString(GL_VENDOR);
	WzString openGL_renderer = (const char*)wzSafeGlGetString(GL_RENDERER);
	if (openGL_vendor == "Apple" && openGL_renderer.startsWith("Apple"))
	{
		// For Apple GPUs, check system RAM
		auto systemRAMinMiB = wzGetCurrentSystemRAM();
		if (systemRAMinMiB >= 16384) // If >= 16 GB of system (unified) RAM
		{
			return 4096;
		}
		else
		{
			return 2048;
		}
	}
#endif

	// In all other cases, default to 2048 for better performance by default
	return 2048;
}

bool gl_context::_initialize(const gfx_api::backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode mode, optional<float> /*mipLodBias*/, uint32_t _depthMapResolution)
{
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	khrCallbackOomDetected.store(false);
#endif

	// obtain backend_OpenGL_Impl from impl
	backend_impl = impl.createOpenGLBackendImpl();
	if (!backend_impl)
	{
		debug(LOG_ERROR, "Failed to get OpenGL backend implementation");
		return false;
	}

	if (!backend_impl->createGLContext())
	{
		debug(LOG_ERROR, "Failed to create OpenGL context");
		return false;
	}

	glContextAlive = true;
	if (!initGLContext())
	{
		glContextAlive = false;
		backend_impl->destroyGLContext();
		return false;
	}

	multisamples = (antialiasing > 0) ? static_cast<uint32_t>(antialiasing) : 0;

	initPixelFormatsSupport();
	initUniformBufferLimits();
	benchmarkUniformBlockWriteMethods();
	initLightDataTransport();
	hasInstancedRenderingSupport = initInstancedFunctions();
	debug(LOG_INFO, "  * Instanced rendering support %s detected", hasInstancedRenderingSupport ? "was" : "was NOT");
	hasBorderClampSupport = initCheckBorderClampSupport();
	hasTessellationSupport = initTessellationSupport();
	debug(LOG_INFO, "  * Tessellation shader support %s detected", hasTessellationSupport ? "was" : "was NOT");
	hasTextureGatherSupport = initTextureGatherSupport();
	debug(LOG_INFO, "  * Texture gather support %s detected", hasTextureGatherSupport ? "was" : "was NOT");
	hasGpuTimestampSupport = initGpuTimestampSupport();
	debug(LOG_INFO, "  * GPU timestamp query support %s detected", hasGpuTimestampSupport ? "was" : "was NOT");
	hasTenBitSceneColorSupport = initSceneColorFormatSupport(gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32);
	debug(LOG_INFO, "  * 10 bit scene color support %s detected", hasTenBitSceneColorSupport ? "was" : "was NOT");
	const GLsizei requestedMsaaSamples = static_cast<GLsizei>(clampedMultiSampleCount());
	if (hasTenBitSceneColorSupport && requestedMsaaSamples > 1)
	{
		hasTenBitMsaaSupport = initSceneColorMsaaSupport(gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32, requestedMsaaSamples);
		debug(LOG_INFO, "  * 10 bit scene color at %dx MSAA %s supported", requestedMsaaSamples,
			hasTenBitMsaaSupport ? "is" : "is NOT");
	}
	initFloatSceneColorSupport(requestedMsaaSamples);

	int width, height = 0;
	backend_impl->getDrawableSize(&width, &height);
	debug(LOG_WZ, "Drawable Size: %d x %d", width, height);
	width = std::max<int>(width, 0);
	height = std::max<int>(height, 0);

	wzGLClearErrors();

	glViewport(0, 0, width, height);
	wzGLCheckErrors();
	viewportWidth = static_cast<uint32_t>(width);
	viewportHeight = static_cast<uint32_t>(height);
	glCullFace(GL_FRONT);
	//	glEnable(GL_CULL_FACE);
	wzGLCheckErrors();

	sceneFramebufferWidth = scaledSceneDimension(viewportWidth);
	sceneFramebufferHeight = scaledSceneDimension(viewportHeight);

	// initialize default (0) textures
	if (!createDefaultTextures())
	{
		// Failed initializing one or more default textures
		shutdown();
		wzResetGfxSettingsOnFailure(); // reset certain settings (like MSAA) that could be contributing to OUT_OF_MEMORY (or other) errors
		return false;
	}

	if (!setSwapIntervalInternal(mode))
	{
		// default to vsync on
		debug(LOG_3D, "Failed to set swap interval: %d; defaulting to vsync on", to_int(mode));
		setSwapIntervalInternal(gfx_api::context::swap_interval_mode::vsync);
	}

	depthBufferResolution = _depthMapResolution;
	if (depthBufferResolution == 0)
	{
		depthBufferResolution = getSuggestedDefaultDepthBufferResolution();
	}

	if (!syncPipelineSurfaces())
	{
		// Treat failure to sync pipeline surfaces as a fatal error
		shutdown();
		wzResetGfxSettingsOnFailure(); // reset certain settings (like MSAA) that could be contributing to OUT_OF_MEMORY (or other) errors
		return false;
	}

	glBindFramebuffer(GL_FRAMEBUFFER, 0);

#if !defined(__EMSCRIPTEN__)
	if (!gles && GLAD_GL_VERSION_3_0)
	{
		glDisable(GL_FRAMEBUFFER_SRGB);
		wzGLCheckErrors();
	}
#endif

	return true;
}

bool gl_context::createDefaultTextures()
{
	wzGLClearErrors(); // clear OpenGL error states

	// initialize default (0) textures
	const size_t defaultTexture_width = 2;
	const size_t defaultTexture_height = 2;
	pDefaultTexture = dynamic_cast<gl_texture*>(create_texture(1, defaultTexture_width, defaultTexture_height, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "<default_texture>"));
	ASSERT_GL_NOERRORS_OR_RETURN(false);
	pDefaultArrayTexture = dynamic_cast<gl_texture_array*>(create_texture_array(1, 1, defaultTexture_width, defaultTexture_height, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "<default_array_texture>"));
	ASSERT_GL_NOERRORS_OR_RETURN(false);
	pDefaultDepthTexture = create_depthmap_texture(WZ_MAX_SHADOW_CASCADES, 2, 2, "<default_depth_map>");
	ASSERT_GL_NOERRORS_OR_RETURN(false);
	if (!pDefaultDepthTexture)
	{
		debug(LOG_INFO, "Failed to create default depth texture??");
	}

	iV_Image defaultTexture;
	defaultTexture.allocate(defaultTexture_width, defaultTexture_height, 4, true);
	if (!pDefaultTexture->upload(0, defaultTexture))
	{
		debug(LOG_ERROR, "Failed to upload default texture??");
	}
	ASSERT_GL_NOERRORS_OR_RETURN(false);
	if (!pDefaultArrayTexture->upload_layer(0, 0, defaultTexture))
	{
		debug(LOG_ERROR, "Failed to upload default array texture??");
	}
	ASSERT_GL_NOERRORS_OR_RETURN(false);
	pDefaultArrayTexture->flush();
	ASSERT_GL_NOERRORS_OR_RETURN(false);

	return true;
}

static const GLubyte* wzSafeGlGetString(GLenum name)
{
	static const GLubyte emptyString[1] = {0};
#if !defined(WZ_STATIC_GL_BINDINGS)
	ASSERT_OR_RETURN(emptyString, glGetString != nullptr, "glGetString is null");
#endif
	auto result = glGetString(name);
	if (result == nullptr)
	{
		return emptyString;
	}
	return result;
}

bool gl_context::isBlocklistedGraphicsDriver() const
{
	WzString openGL_renderer = (const char*)wzSafeGlGetString(GL_RENDERER);
	WzString openGL_version = (const char*)wzSafeGlGetString(GL_VERSION);

	debug(LOG_3D, "Checking: Renderer: \"%s\", Version: \"%s\"", openGL_renderer.toUtf8().c_str(), openGL_version.toUtf8().c_str());

#if defined(WZ_OS_WIN)
	// Renderer: Intel(R) HD Graphics 4000
	if (openGL_renderer == "Intel(R) HD Graphics 4000")
	{
		// Version: 3.1.0 - Build 10.18.10.3304
		// Version: <opengl version> - Build 10.18.10.3304
		// This is a problematic old driver on Windows that just crashes after init.
		if (openGL_version.endsWith("Build 10.18.10.3304"))
		{
			return true;
		}

		// Version: 3.1.0 - Build 9.17.10.2843
		// Version: <opengl version> - Build 9.17.10.2843
		// This is a problematic old driver (seen on Windows 8) that likes to crash during gameplay or sometimes at init.
		if (openGL_version.endsWith("Build 9.17.10.2843"))
		{
			return true;
		}
	}

	// Renderer: Intel(R) HD Graphics
	if (openGL_renderer == "Intel(R) HD Graphics")
	{
		// Version: 3.1.0 - Build 10.18.10.3277
		// Version: <opengl version> - Build 10.18.10.3277
		// This is a problematic old driver on Windows that likes to crash during gameplay (and throw various errors about the shaders).
		if (openGL_version.endsWith("Build 10.18.10.3277"))
		{
			return true;
		}
	}

	// Renderer: Intel(R) Graphics Media Accelerator 3600 Series
	if (openGL_renderer == "Intel(R) Graphics Media Accelerator 3600 Series")
	{
		// Does not work with WZ. (No indications that there is a driver version that does not crash.)
		return true;
	}

	// Renderer: softpipe
	// (From the OpenGLOn12 / "OpenGL Compatibility Pack")
	if (openGL_renderer == "softpipe")
	{
		WzString openGL_vendor = (const char*)wzSafeGlGetString(GL_VENDOR);
		if (openGL_vendor == "Mesa")
		{
			// Does not work performantly, can cause crashes (as of "Mesa 24.2.0-devel (git-57f4f8520a)")
			// Since libANGLE is very likely to work better, reject this (for now)
			return true;
		}
	}
#endif

	return false;
}

#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)

bool gl_context::enableDebugMessageCallbacks()
{
	if (!useKHRSuffixedDebugFuncs())
	{
		if (glDebugMessageCallback && glDebugMessageControl)
		{
			glDebugMessageCallback(khr_callback, nullptr);
			wzGLCheckErrors();
			glEnable(GL_DEBUG_OUTPUT);
			wzGLCheckErrors();
			// Do not want to output notifications. Some drivers spam them too much.
			glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, nullptr, GL_FALSE);
			wzGLCheckErrors();
			debug(LOG_3D, "Enabling KHR_debug message callback");
			return true;
		}
		else
		{
			debug(LOG_3D, "Failed to enable KHR_debug message callback");
		}
	}
	else
	{
		if (glDebugMessageCallbackKHR && glDebugMessageControlKHR)
		{
			glDebugMessageCallbackKHR(khr_callback, nullptr);
			wzGLCheckErrors();
			glEnable(GL_DEBUG_OUTPUT_KHR);
			wzGLCheckErrors();
			// Do not want to output notifications. Some drivers spam them too much.
			glDebugMessageControlKHR(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION_KHR, 0, nullptr, GL_FALSE);
			wzGLCheckErrors();
			debug(LOG_3D, "Enabling KHR_debug message callback");
			return true;
		}
		else
		{
			debug(LOG_3D, "Failed to enable KHR_debug message callback");
		}
	}

	return false;
}

void gl_context::wzGLObjectLabel(GLenum identifier, GLuint name, GLsizei length, const GLchar *label)
{
	if (!(GLAD_GL_VERSION_4_3 || GLAD_GL_ES_VERSION_3_2 || GLAD_GL_KHR_debug))
	{
		return;
	}

	if (!useKHRSuffixedDebugFuncs())
	{
		if (glObjectLabel)
		{
			glObjectLabel(identifier, name, length, label);
		}
	}
	else
	{
		if (glObjectLabelKHR)
		{
			glObjectLabelKHR(identifier, name, length, label);
		}
	}
}

void gl_context::wzGLPushDebugGroup(GLenum source, GLuint id, GLsizei length, const GLchar *message)
{
	if (!(GLAD_GL_VERSION_4_3 || GLAD_GL_ES_VERSION_3_2 || GLAD_GL_KHR_debug))
	{
		return;
	}

	if (!useKHRSuffixedDebugFuncs())
	{
		if (glPushDebugGroup)
		{
			glPushDebugGroup(source, id, length, message);
		}
	}
	else
	{
		if (glPushDebugGroupKHR)
		{
			glPushDebugGroupKHR(source, id, length, message);
		}
	}
}

void gl_context::wzGLPopDebugGroup()
{
	if (!(GLAD_GL_VERSION_4_3 || GLAD_GL_ES_VERSION_3_2 || GLAD_GL_KHR_debug))
	{
		return;
	}

	if (!useKHRSuffixedDebugFuncs())
	{
		if (glPopDebugGroup)
		{
			glPopDebugGroup();
		}
	}
	else
	{
		if (glPopDebugGroupKHR)
		{
			glPopDebugGroupKHR();
		}
	}
}

bool gl_context::useKHRSuffixedDebugFuncs()
{
	if (!gles)
	{
		// Desktop OpenGL does *not* use KHR-suffixed entrypoints
		return false;
	}

	// OpenGL ES:
	//
	// OpenGL ES 3.2 makes this "core" (without the suffix)
	if (GLAD_GL_ES_VERSION_3_2)
	{
		return false;
	}
	// When KHR_debug is implemented in an OpenGL ES context, all entry points defined must have a "KHR" suffix.
	// Reference: https://registry.khronos.org/OpenGL/extensions/KHR/KHR_debug.txt
	if (GLAD_GL_KHR_debug)
	{
		return true;
	}
	return false;
}

#else

bool gl_context::enableDebugMessageCallbacks()
{
	return false;
}

void gl_context::wzGLObjectLabel(GLenum identifier, GLuint name, GLsizei length, const GLchar *label)
{
	// no-op
}

void gl_context::wzGLPushDebugGroup(GLenum source, GLuint id, GLsizei length, const GLchar *message)
{
	// no-op
}

void gl_context::wzGLPopDebugGroup()
{
	// no-op
}

bool gl_context::useKHRSuffixedDebugFuncs()
{
	return false;
}

#endif



bool gl_context::initGLContext()
{
	frameNum = 1;
	gles = backend_impl->isOpenGLES();

#if !defined(WZ_STATIC_GL_BINDINGS)
	GLADloadproc func_GLGetProcAddress = backend_impl->getGLGetProcAddress();
	if (!func_GLGetProcAddress)
	{
		debug(LOG_FATAL, "backend_impl->getGLGetProcAddress() returned NULL");
		return false;
	}
	if (!gles)
	{
		if (!gladLoadGLLoader(func_GLGetProcAddress))
		{
			debug(LOG_FATAL, "gladLoadGLLoader failed");
			return false;
		}
	}
	else
	{
		if (!gladLoadGLES2Loader(func_GLGetProcAddress))
		{
			debug(LOG_FATAL, "gladLoadGLLoader failed");
			return false;
		}
	}
#endif

	/* Dump general information about OpenGL implementation to the console and the dump file */
	ssprintf(opengl.vendor, "OpenGL Vendor: %s", wzSafeGlGetString(GL_VENDOR));
	addDumpInfo(opengl.vendor);
	debug(LOG_INFO, "%s", opengl.vendor);
	ssprintf(opengl.renderer, "OpenGL Renderer: %s", wzSafeGlGetString(GL_RENDERER));
	addDumpInfo(opengl.renderer);
	debug(LOG_INFO, "%s", opengl.renderer);
	ssprintf(opengl.version, "OpenGL Version: %s", wzSafeGlGetString(GL_VERSION));
	addDumpInfo(opengl.version);
	debug(LOG_INFO, "%s", opengl.version);

	const GLint glMajor = wz_GetGLIntegerv(GL_MAJOR_VERSION, 0);
	const GLint glMinor = wz_GetGLIntegerv(GL_MINOR_VERSION, 0);
	if (!gles)
	{
		computeShadersSupported = glMajor > 4 || (glMajor == 4 && glMinor >= 3);
	}
	else
	{
		computeShadersSupported = glMajor > 3 || (glMajor == 3 && glMinor >= 1);
	}
#if defined(WZ_STATIC_GL_BINDINGS)
	computeShadersSupported = false;
#else
	// Glad loads these from desktop core 4.2/4.3 and from GLES 3.0/3.1.
	// A context that advertises the version but did not resolve an entry point cannot dispatch.
	if (computeShadersSupported && (glDispatchCompute == nullptr || glBindImageTexture == nullptr || glTexStorage2D == nullptr
		|| glMemoryBarrier == nullptr || glGetProgramResourceIndex == nullptr || glGetProgramResourceiv == nullptr))
	{
		computeShadersSupported = false;
	}
#endif
	debug(LOG_INFO, "  * Compute shader support %s detected", computeShadersSupported ? "was" : "was NOT");

	formattedRendererInfoString = calculateFormattedRendererInfoString();

	if (isBlocklistedGraphicsDriver())
	{
		debug(LOG_INFO, "Warzone's OpenGL backend is not supported on this system. (%s, %s)", opengl.renderer, opengl.version);
		debug(LOG_INFO, "Please update your graphics drivers or try a different backend.");
		return false;
	}

#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	khr_debug = (GLAD_GL_VERSION_4_3 || GLAD_GL_ES_VERSION_3_2 || GLAD_GL_KHR_debug);
#else
	khr_debug = false;
#endif

#if !defined(__EMSCRIPTEN__)

	/* Dump extended information about OpenGL implementation to the console */

	std::vector<std::string> glExtensions = getGLExtensions();
	std::string line;
	for (unsigned n = 0; n < glExtensions.size(); ++n)
	{
		std::string word = " ";
		word += glExtensions[n];
		if (n + 1 != glExtensions.size())
		{
			word += ',';
		}
		if (line.size() + word.size() > 160)
		{
			debug(LOG_3D, "OpenGL Extensions:%s", line.c_str());
			line.clear();
		}
		line += word;
	}
	debug(LOG_3D, "OpenGL Extensions:%s", line.c_str());
	if (!gles)
	{
		debug(LOG_3D, "Notable OpenGL features:");
		debug(LOG_3D, "  * OpenGL 3.0 %s supported!", GLAD_GL_VERSION_3_0 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 3.1 %s supported!", GLAD_GL_VERSION_3_1 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 3.2 %s supported!", GLAD_GL_VERSION_3_2 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 3.3 %s supported!", GLAD_GL_VERSION_3_3 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 4.0 %s supported!", GLAD_GL_VERSION_4_0 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 4.1 %s supported!", GLAD_GL_VERSION_4_1 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 4.2 %s supported!", GLAD_GL_VERSION_4_2 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL 4.3 %s supported!", GLAD_GL_VERSION_4_3 ? "is" : "is NOT");

		debug(LOG_3D, "  * Stencil wrap %s supported.", GLAD_GL_EXT_stencil_wrap ? "is" : "is NOT");
		debug(LOG_3D, "  * Rectangular texture %s supported.", GLAD_GL_ARB_texture_rectangle ? "is" : "is NOT");
		debug(LOG_3D, "  * FrameBuffer Object (FBO) %s supported.", GLAD_GL_EXT_framebuffer_object ? "is" : "is NOT");
		debug(LOG_3D, "  * ARB Vertex Buffer Object (VBO) %s supported.", GLAD_GL_ARB_vertex_buffer_object ? "is" : "is NOT");
		debug(LOG_3D, "  * NPOT %s supported.", GLAD_GL_ARB_texture_non_power_of_two ? "is" : "is NOT");
		debug(LOG_3D, "  * texture cube_map %s supported.", GLAD_GL_ARB_texture_cube_map ? "is" : "is NOT");
	#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
		debug(LOG_3D, "  * GL_ARB_timer_query %s supported!", GLAD_GL_ARB_timer_query ? "is" : "is NOT");
	#endif
	}
	else
	{
		debug(LOG_3D, "  * OpenGL ES 2.0 %s supported!", GLAD_GL_ES_VERSION_2_0 ? "is" : "is NOT");
		debug(LOG_3D, "  * OpenGL ES 3.0 %s supported!", GLAD_GL_ES_VERSION_3_0 ? "is" : "is NOT");
	}
	debug(LOG_3D, "  * Anisotropic filtering %s supported.", GLAD_GL_EXT_texture_filter_anisotropic ? "is" : "is NOT");
#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	debug(LOG_3D, "  * KHR_DEBUG support %s detected", khr_debug ? "was" : "was NOT");
#endif
	debug(LOG_3D, "  * glGenerateMipmap support %s detected", glGenerateMipmap ? "was" : "was NOT");

	if ((!gles && !GLAD_GL_VERSION_3_1) || (gles && !GLAD_GL_ES_VERSION_3_0))
	{
		debug(LOG_POPUP, "OpenGL 3.1+ / OpenGL ES 3.0+ not supported! Please upgrade your drivers or try a different graphics backend.");
		return false;
	}

#else

	// Emscripten-specific

	const char* version = (const char*)wzSafeGlGetString(GL_VERSION);
	bool WZ_WEB_GL_VERSION_2_0 = false;
	if (strncmp(version, "OpenGL ES 2.0", 13) == 0)
	{
		// WebGL 1 - not supported
		debug(LOG_POPUP, "WebGL 2.0 not supported. Please upgrade your browser / drivers.");
		return false;
	}
	else if (strncmp(version, "OpenGL ES 3.0", 13) == 0)
	{
		// WebGL 2
		WZ_WEB_GL_VERSION_2_0 = true;
		GLAD_GL_ES_VERSION_3_0 = 1;
	}
	else
	{
		debug(LOG_POPUP, "Unsupported WebGL version string: %s", version);
		return false;
	}

	debug(LOG_3D, "  * WebGL 2.0 %s supported!", WZ_WEB_GL_VERSION_2_0 ? "is" : "is NOT");

	if (!initWebGLExtensions())
	{
		debug(LOG_ERROR, "Failed to get WebGL extensions");
	}
	GLAD_GL_EXT_texture_filter_anisotropic = enabledWebGLExtensions.count("EXT_texture_filter_anisotropic") > 0;

	debug(LOG_3D, "  * Anisotropic filtering %s supported.", GLAD_GL_EXT_texture_filter_anisotropic ? "is" : "is NOT");
	// FUTURE TODO: Check and output other extensions

#endif

	if (gles)
	{
		GLboolean bShaderCompilerSupported = GL_FALSE;
		glGetBooleanv(GL_SHADER_COMPILER, &bShaderCompilerSupported);
		if (bShaderCompilerSupported != GL_TRUE)
		{
			debug(LOG_FATAL, "Shader compiler is not supported! (GL_SHADER_COMPILER == GL_FALSE)");
			return false;
		}

		// OpenGL ES 3.0 requires fragment shaders to support high precision,
		// so only a non-conforming / broken driver should report otherwise.
		int highpFloatRange[2] = {0}, highpFloatPrecision = 0;
		glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, highpFloatRange, &highpFloatPrecision);
		int highpIntRange[2] = {0}, highpIntPrecision = 0;
		glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_INT, highpIntRange, &highpIntPrecision);

		if (highpFloatPrecision == 0 || highpIntRange[1] == 0)
		{
			debug(LOG_FATAL, "OpenGL ES: Fragment shaders do not support high precision: (highpFloat: %d; highpInt: %d)", highpFloatPrecision, highpIntRange[1]);
			// FUTURE TODO: return false;
		}
	}

	std::pair<int, int> glslVersion(0, 0);
	sscanf((char const *)wzSafeGlGetString(GL_SHADING_LANGUAGE_VERSION), "%d.%d", &glslVersion.first, &glslVersion.second);

	/* Dump information about OpenGL 2.0+ implementation to the console and the dump file */
	GLint glMaxTIUs = 0, glMaxTIUAs = 0, glmaxSamples = 0, glmaxSamplesbuf = 0, glmaxVertexAttribs = 0, glMaxArrayTextureLayers = 0;

	debug(LOG_3D, "  * OpenGL GLSL Version : %s", wzSafeGlGetString(GL_SHADING_LANGUAGE_VERSION));
	ssprintf(opengl.GLSLversion, "OpenGL GLSL Version : %s", wzSafeGlGetString(GL_SHADING_LANGUAGE_VERSION));
	addDumpInfo(opengl.GLSLversion);

	glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &glMaxTIUs);
	debug(LOG_3D, "  * Total number of Texture Image Units (TIUs) supported is %d.", (int) glMaxTIUs);
	glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &glMaxTIUAs);
	debug(LOG_3D, "  * Total number of Texture Image Units ARB(TIUAs) supported is %d.", (int) glMaxTIUAs);
	glGetIntegerv(GL_SAMPLE_BUFFERS, &glmaxSamplesbuf);
	debug(LOG_3D, "  * (current) Max Sample buffer is %d.", (int) glmaxSamplesbuf);
	glGetIntegerv(GL_SAMPLES, &glmaxSamples);
	debug(LOG_3D, "  * (current) Max Sample level is %d.", (int) glmaxSamples);
	glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &glmaxVertexAttribs);
	debug(LOG_3D, "  * (current) Max vertex attribute locations is %d.", (int) glmaxVertexAttribs);
	glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &glMaxArrayTextureLayers);
	debug(LOG_3D, "  * (current) Max array texture layers is %d.", (int) glMaxArrayTextureLayers);
	maxArrayTextureLayers = glMaxArrayTextureLayers;

	uint32_t estimatedVRAMinMiB = get_estimated_vram_mb(false);
	if (estimatedVRAMinMiB > 0)
	{
		debug(LOG_3D, "  * Estimated VRAM is %" PRIu32 " MiB", estimatedVRAMinMiB);
	}

	// IMPORTANT: Reserve enough slots in enabledVertexAttribIndexes based on glmaxVertexAttribs
	if (glmaxVertexAttribs == 0)
	{
		debug(LOG_3D, "GL_MAX_VERTEX_ATTRIBS did not return a value - defaulting to 8");
		glmaxVertexAttribs = 8;
	}
	enabledVertexAttribIndexes.resize(static_cast<size_t>(glmaxVertexAttribs), false);

	wzGLClearErrors();

#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (khr_debug)
	{
		enableDebugMessageCallbacks();
	}
#endif

#if !defined(__EMSCRIPTEN__)
	if (GLAD_GL_VERSION_3_0) // if context is OpenGL 3.0+
	{
		// Very simple VAO code - just bind a single global VAO (this gets things working, but is not optimal)
		vaoId = 0;
		if (glGenVertexArrays == nullptr)
		{
			debug(LOG_FATAL, "glGenVertexArrays is not available, but context is OpenGL 3.0+");
			return false;
		}
		glGenVertexArrays(1, &vaoId);
		wzGLCheckErrors();
		glBindVertexArray(vaoId);
		wzGLCheckErrors();
	}
#endif

#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	if (GLAD_GL_ARB_timer_query)
	{
		glGenQueries(PERF_COUNT, perfpos);
		wzGLCheckErrors();
	}
#endif

	if (GLAD_GL_EXT_texture_filter_anisotropic)
	{
		maxTextureAnisotropy = 0.f;
		glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxTextureAnisotropy);
		debug(LOG_3D, "  * (current) maxTextureAnisotropy: %f", maxTextureAnisotropy);
		wzGLCheckErrors();
	}

	glGenBuffers(1, &scratchbuffer);
	wzGLCheckErrors();

	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	wzGLCheckErrors();

	debug(LOG_INFO, "Success");

	return true;
}

size_t gl_context::numDepthPasses()
{
	return depthPassCount;
}

bool gl_context::setDepthPassProperties(size_t _numDepthPasses, size_t _depthBufferResolution)
{
	const size_t clampedDepthPasses = std::min<size_t>(_numDepthPasses, WZ_MAX_SHADOW_CASCADES);
	if (depthPassCount == clampedDepthPasses
		&& depthBufferResolution == _depthBufferResolution)
	{
		// nothing to do
		return true;
	}

	depthPassCount = clampedDepthPasses;
	depthBufferResolution = _depthBufferResolution;

	return syncPipelineSurfaces();
}

size_t gl_context::getDepthPassDimensions(size_t idx)
{
	return depthBufferResolution;
}

gfx_api::abstract_texture* gl_context::getPipelineSurface(gfx_api::PipelineSurfaceId id)
{
	return _pipelineSurfaces.get(id);
}

uint64_t gl_context::pipelineSurfaceGeneration(gfx_api::PipelineSurfaceId id) const
{
	return _pipelineSurfaces.generation(id);
}

gfx_api::PipelineSurfaceUsage gl_context::pipelineSurfaceUsage(gfx_api::PipelineSurfaceId id) const
{
	return _pipelineSurfaces.usage(id);
}

const gfx_api::ResolvedSurfaceSpec& gl_context::resolvedPipelineSurface(gfx_api::PipelineSurfaceId id) const
{
	return _pipelineSurfaces.spec(id);
}

bool gl_context::isSceneMSAAEnabled() const
{
	return multisamples > 0 && _pipelineSurfaces.has(gfx_api::PipelineSurfaceId::SceneMSAAColor);
}

bool gl_context::isSwapchainMSAAEnabled() const
{
	return false;
}

bool gl_context::isMultisampledColorAttachment(gfx_api::abstract_texture* texture) const
{
	if (auto* renderbuffer = dynamic_cast<gl_gpurendered_renderbuffer*>(texture))
	{
		return renderbuffer->isMultisampled();
	}
	return false;
}

gfx_api::pixel_format gl_context::getDepthStencilFormat() const
{
	return gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
}

gfx_api::PipelineSurfaceSyncInputs gl_context::pipelineSurfaceSyncInputs() const
{
	gfx_api::PipelineSurfaceSyncInputs inputs;
	// Drawable may be 0x0 when minimized; scene dims stay floored (>=2) from the last sensible size.
	inputs.drawableW = viewportWidth;
	inputs.drawableH = viewportHeight;
	inputs.sceneW = sceneFramebufferWidth;
	inputs.sceneH = sceneFramebufferHeight;
	inputs.shadowMapSize = static_cast<uint32_t>(depthBufferResolution);
	inputs.numShadowCascades = static_cast<uint32_t>(std::min<size_t>(depthPassCount, WZ_MAX_SHADOW_CASCADES));
	const uint32_t clampedMsaa = clampedMultiSampleCount();
	inputs.sceneMsaaSamples = (clampedMsaa > 0) ? clampedMsaa : 1u;
	inputs.swapchainMsaaSamples = 1;
	inputs.presentColorFormat = gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	inputs.fsr1SceneUpscale = (getSceneUpscalingMode() == gfx_api::context::scene_upscaling_mode::fsr1);
	inputs.sceneDynamicResolution = sceneDynamicResolutionEnabled();
	inputs.smaa = smaaEnabled();
	inputs.hdrScene = gfx_api::is_float_format(surfaceCapabilities().sceneColorFormat);
	inputs.effects = storedSceneEffectSurfaces();
	inputs.prepassNeeds = gfx_api::prepassNeeds(inputs.effects);
	return inputs;
}

gfx_api::SurfaceCapabilityHints gl_context::surfaceCapabilities() const
{
	gfx_api::SurfaceCapabilityHints caps;
	const uint32_t clampedMsaa = clampedMultiSampleCount();
	// Prefer 10 bits per channel where the driver can render to it.
	// (The extra precision shows as less banding across the gradients terrain and sky produce.)
	// With MSAA: the format must also back a multisampled renderbuffer at the sample count in use -
	// if it can't, the sample count wins (since MSAA is the setting the player chose).
	const bool useFloat = hdrSceneEnabled() && floatSceneColorSupported();
	const bool useTenBit = !useFloat && hasTenBitSceneColorSupport && (clampedMsaa <= 1 || hasTenBitMsaaSupport);
	if (useFloat)
	{
		caps.sceneColorFormat = floatSceneColorFormat;
	}
	else if (useTenBit)
	{
		caps.sceneColorFormat = gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32;
	}
	else if (clampedMsaa > 1)
	{
		caps.sceneColorFormat = gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	}
	else
	{
		caps.sceneColorFormat = gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8;
	}
	// Surfaces after the tonemap use the scene format. Under HDR they hold the tonemap output, since SMAA
	// and FSR need display range input.
	caps.displayColorFormat = caps.sceneColorFormat;
	caps.depthStencilFormat = gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
	caps.depthSampledFormat = gfx_api::pixel_format::FORMAT_D32_SFLOAT;
	// (if any float format renders, RGBA16F does: desktop GL 3 and EXT_color_buffer_float both require it)
	caps.halfFloatColor = (floatSceneColorFormat != gfx_api::pixel_format::invalid);
	return caps;
}

bool gl_context::ensurePipelineSurfaces(const gfx_api::ResolvedSurfaceTable& specs)
{
	PipelineSurfaceAllocator alloc(*this);
	return _pipelineSurfaces.ensure(specs, alloc);
}

[[noreturn]] static void glContextHandleOOMError()
{
	wzDisplayFatalGfxBackendFailure("GL_OUT_OF_MEMORY");
	wzResetGfxSettingsOnFailure();
	abort();
}

static const char *cbframebuffererror(GLenum err);

namespace
{

gfx_api::DynamicFBOKey::Slot dynamicFBOKeySlotFromAttachment(const gfx_api::AttachmentDesc& attachment)
{
	gfx_api::DynamicFBOKey::Slot slot;
	if (auto* pipelineSurface = dynamic_cast<gl_pipeline_surface_proxy*>(attachment.texture))
	{
		slot.isDefaultFramebuffer = true;
		slot.objectId = static_cast<uint32_t>(pipelineSurface->kind);
		return slot;
	}
	if (auto* renderbuffer = dynamic_cast<gl_gpurendered_renderbuffer*>(attachment.texture))
	{
		slot.objectId = renderbuffer->id();
		slot.isRenderbuffer = true;
		return slot;
	}

	auto* gpuTexture = dynamic_cast<gl_gpurendered_texture*>(attachment.texture);
	ASSERT_OR_RETURN(slot, gpuTexture != nullptr, "Dynamic pass attachment must be a GPU-rendered texture or renderbuffer");
	slot.objectId = gpuTexture->id();
	slot.arrayLayer = attachment.arrayLayer;
	return slot;
}

gfx_api::DynamicFBOKey buildDynamicFBOKey(const gfx_api::RenderPassDesc& pass, uint32_t passWidth, uint32_t passHeight)
{
	gfx_api::DynamicFBOKey key;
	key.width = passWidth;
	key.height = passHeight;
	key.colorSlots.reserve(pass.colorAttachments.size());
	for (const auto& colorAttachment : pass.colorAttachments)
	{
		key.colorSlots.push_back(dynamicFBOKeySlotFromAttachment(colorAttachment));
	}
	if (pass.depthAttachment.has_value() && pass.depthAttachment->texture != nullptr)
	{
		key.depthSlot = dynamicFBOKeySlotFromAttachment(pass.depthAttachment.value());
		key.depthUsesStencilAttachment = gfx_api::attachmentDepthHasStencil(pass.depthAttachment.value());
	}
	return key;
}

void bindDynamicPassFramebufferAttachments(const gfx_api::RenderPassDesc& pass)
{
	for (size_t i = 0; i < pass.colorAttachments.size(); ++i)
	{
		const auto& attachment = pass.colorAttachments[i];
		ASSERT_OR_RETURN(, attachment.texture != nullptr, "Unresolved color attachment in dynamic pass");
		if (dynamic_cast<gl_pipeline_surface_proxy*>(attachment.texture) != nullptr)
		{
			continue;
		}
		const GLenum colorAttachment = GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(i);
		if (auto* renderbuffer = dynamic_cast<gl_gpurendered_renderbuffer*>(attachment.texture))
		{
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, colorAttachment, GL_RENDERBUFFER, renderbuffer->id());
		}
		else
		{
			auto* gpuTexture = dynamic_cast<gl_gpurendered_texture*>(attachment.texture);
			ASSERT_OR_RETURN(, gpuTexture != nullptr, "Dynamic pass color attachment must be a GPU-rendered texture or renderbuffer");
			if (gpuTexture->isArray())
			{
				glFramebufferTextureLayer(GL_FRAMEBUFFER, colorAttachment, gpuTexture->id(), 0,
					static_cast<GLint>(attachment.arrayLayer));
			}
			else
			{
				glFramebufferTexture2D(GL_FRAMEBUFFER, colorAttachment, gpuTexture->target(), gpuTexture->id(), 0);
			}
		}
	}

	if (pass.depthAttachment.has_value() && pass.depthAttachment->texture != nullptr)
	{
		if (dynamic_cast<gl_pipeline_surface_proxy*>(pass.depthAttachment->texture) != nullptr)
		{
			return;
		}
		const GLenum depthAttachmentPoint = gfx_api::attachmentDepthHasStencil(pass.depthAttachment.value())
			? GL_DEPTH_STENCIL_ATTACHMENT
			: GL_DEPTH_ATTACHMENT;
		if (auto* depthRenderbuffer = dynamic_cast<gl_gpurendered_renderbuffer*>(pass.depthAttachment->texture))
		{
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, depthAttachmentPoint, GL_RENDERBUFFER, depthRenderbuffer->id());
		}
		else
		{
			auto* depthTexture = dynamic_cast<gl_gpurendered_texture*>(pass.depthAttachment->texture);
			ASSERT_OR_RETURN(, depthTexture != nullptr, "Dynamic pass depth attachment must be a GPU-rendered texture or renderbuffer");
			if (depthTexture->isArray())
			{
				glFramebufferTextureLayer(GL_FRAMEBUFFER, depthAttachmentPoint, depthTexture->id(), 0,
					static_cast<GLint>(pass.depthAttachment->arrayLayer));
			}
			else
			{
				glFramebufferTexture2D(GL_FRAMEBUFFER, depthAttachmentPoint, depthTexture->target(), depthTexture->id(), 0);
			}
		}
	}
}

void configureDynamicPassDrawBuffers(const gfx_api::RenderPassDesc& pass)
{
	std::vector<GLenum> drawBuffers;
	drawBuffers.reserve(pass.colorAttachments.size());
	for (size_t i = 0; i < pass.colorAttachments.size(); ++i)
	{
		drawBuffers.push_back(GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(i));
	}

	if (drawBuffers.size() > 1)
	{
		glDrawBuffers(static_cast<GLsizei>(drawBuffers.size()), drawBuffers.data());
	}
	else if (drawBuffers.empty())
	{
		const GLenum none = GL_NONE;
		glDrawBuffers(1, &none);
		glReadBuffer(GL_NONE);
	}
}

} // anonymous namespace

void gl_context::beginScreenFrame()
{
	if (!uniformBlockAllocators.empty())
	{
#if !defined(WZ_STATIC_GL_BINDINGS)
		if (uniformBlockWriteMethod == UniformBlockWriteMethod::PersistentMap)
		{
			// The persistently mapped ring has no per-write synchronization at all, so
			// the rotation itself must guarantee the GPU is done with a slot before it
			// is rewritten.
			//
			// Fence the slot whose frame just ended, and wait on the incoming slot's
			// fence (inserted a full rotation ago) before reuse.
			if (uniformBlockAllocatorFences[currentUniformBlockAllocator] != nullptr)
			{
				glDeleteSync(uniformBlockAllocatorFences[currentUniformBlockAllocator]);
			}
			uniformBlockAllocatorFences[currentUniformBlockAllocator] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

			const size_t incoming = (currentUniformBlockAllocator + 1) % uniformBlockAllocators.size();
			GLsync& incomingFence = uniformBlockAllocatorFences[incoming];
			if (incomingFence != nullptr)
			{
				// With (frames in flight + 1) slots this should already be signaled -
				// a wait here means the GPU is more than a full rotation behind
				const GLenum waitResult = glClientWaitSync(incomingFence, GL_SYNC_FLUSH_COMMANDS_BIT, 100 * 1000 * 1000ULL); // 100ms
				if (waitResult == GL_TIMEOUT_EXPIRED || waitResult == GL_WAIT_FAILED)
				{
					debug(LOG_ERROR, "Timed out waiting for the GPU to release a uniform ring slot (result: 0x%x)", waitResult);
				}
				glDeleteSync(incomingFence);
				incomingFence = nullptr;
			}
		}
#endif
		currentUniformBlockAllocator = (currentUniformBlockAllocator + 1) % uniformBlockAllocators.size();
		uniformBlockAllocators[currentUniformBlockAllocator].recycle();
		boundUniformRanges.clear();
		advanceFrameUniformGeneration();
	}

	frameHasDrawCommands = false;
	_dynamicFBOCache.releaseAll();

#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	gpuPassTimingFrameOpen = false;
	gpuPassTimingFrameSkipped = false;
	if (_gpuPassTimingEnabled)
	{
		pollGpuPassTimings();
	}
	if (_gpuFrameTimingEnabled && gpuTimingQueriesCreated)
	{
		pollGpuFrameTimings();
		auto& slot = gpuTimingSlots[gpuTimingWriteIdx];
		if (!slot.inFlight)
		{
			if (gles) { glQueryCounterEXT(slot.beginQuery, GL_TIMESTAMP_EXT); }
			else { glQueryCounter(slot.beginQuery, GL_TIMESTAMP); }
			gpuTimingFrameOpen = true;
		}
	}
#endif
}

void gl_context::finishScreenFrame()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (gpuPassTimingFrameOpen)
	{
		auto& slot = gpuPassTimingSlots[gpuPassTimingWriteIdx];
		if (slot.passOpen)
		{
			slot.names.pop_back(); // (no end timestamp)
			slot.passOpen = false;
		}
		gpuPassTimingFrameOpen = false;
		if (!slot.names.empty())
		{
			slot.frameNum = frameNum;
			slot.inFlight = true;
			gpuPassTimingWriteIdx = (gpuPassTimingWriteIdx + 1) % gpuPassTimingSlots.size();
		}
	}
	if (gpuTimingFrameOpen)
	{
		auto& slot = gpuTimingSlots[gpuTimingWriteIdx];
		if (gles) { glQueryCounterEXT(slot.endQuery, GL_TIMESTAMP_EXT); }
		else { glQueryCounter(slot.endQuery, GL_TIMESTAMP); }
		slot.frameNum = frameNum;
		slot.inFlight = true;
		gpuTimingWriteIdx = (gpuTimingWriteIdx + 1) % gpuTimingSlots.size();
		gpuTimingFrameOpen = false;
	}
#endif

	if (frameHasDrawCommands)
	{
		backend_impl->swapWindow();
		glUseProgram(0);
		current_program = nullptr;
	}

	frameHasDrawCommands = false;
	frameNum = std::max<size_t>(frameNum + 1, 1);
	purgeFrameResources();

#if defined(WZ_GL_KHR_DEBUG_SUPPORTED)
	if (khrCallbackOomDetected.load())
	{
		glContextHandleOOMError();
	}
#endif
}

void gl_context::applyAttachmentClears(const gfx_api::RenderPassDesc& pass)
{
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);

	for (size_t i = 0; i < pass.colorAttachments.size(); ++i)
	{
		const auto& colorAttachment = pass.colorAttachments[i];
		if (!colorAttachment.shouldClear())
		{
			continue;
		}
		glClearBufferfv(GL_COLOR, static_cast<GLint>(i),
			colorAttachment.clearValue.color.data());
	}

	if (pass.depthAttachment.has_value() && pass.depthAttachment->shouldClear())
	{
		const gfx_api::ClearValue& clear = pass.depthAttachment->clearValue;
		if (gfx_api::attachmentDepthHasStencil(pass.depthAttachment.value()))
		{
			glClearBufferfi(GL_DEPTH_STENCIL, 0, clear.depth, static_cast<GLint>(clear.stencil));
		}
		else
		{
			glClearBufferfv(GL_DEPTH, 0, &clear.depth);
		}
	}
}

void gl_context::warmCompiledRenderGraph(std::vector<gfx_api::RenderPassDesc>& /*passes*/,
	gfx_api::PassGraphCompileResult& /*compileResult*/)
{
}

const gfx_api::RenderPassDesc* gl_context::activePassDesc() const
{
	return hasActivePass ? &_activePassDesc : nullptr;
}

void gl_context::emitPrePassBarriers(const gfx_api::ExecutionBatch& batch,
	const std::vector<gfx_api::CompiledPass>& compiledPasses)
{
	if (batch.count == 0 || batch.startIndex > compiledPasses.size()
		|| batch.count > compiledPasses.size() - batch.startIndex)
	{
		return;
	}
#if defined(WZ_STATIC_GL_BINDINGS)
	// GLES3/gl3.h has no glMemoryBarrier. These bits are only set for compute.
	return;
#else
	GLbitfield mask = 0;
	const size_t batchEnd = batch.startIndex + batch.count;
	for (size_t b = batch.startIndex; b < batchEnd; ++b)
	{
		for (const gfx_api::ImageBarrierOp& barrierOp : compiledPasses[b].prePassBarriers)
		{
			// Texture fetches after image stores need TEXTURE_FETCH as well, whichever stage samples:
			// SHADER_IMAGE_ACCESS only orders imageLoad/imageStore.
			const bool graphicsSampledRead = barrierOp.dstUse == gfx_api::ImageUse::GraphicsSampled
				|| barrierOp.dstUse == gfx_api::ImageUse::GraphicsDepthSampled;
			// A read whose producer is in an earlier graph has no srcUse, so it relies on
			// imageStoresAwaitFetchBarrier instead.
			const bool externalAfterImageStore = graphicsSampledRead
				&& barrierOp.producerScope == gfx_api::ReadProducerScope::External
				&& imageStoresAwaitFetchBarrier;
			const bool sampled = barrierOp.srcUse == gfx_api::ImageUse::ComputeSampled
				|| barrierOp.dstUse == gfx_api::ImageUse::ComputeSampled
				|| (barrierOp.srcUse == gfx_api::ImageUse::ComputeStorage && graphicsSampledRead)
				|| externalAfterImageStore;
			const bool storage = barrierOp.srcUse == gfx_api::ImageUse::ComputeStorage
				|| barrierOp.dstUse == gfx_api::ImageUse::ComputeStorage;
			if (sampled)
			{
				mask |= GL_TEXTURE_FETCH_BARRIER_BIT;
			}
			if (storage)
			{
				mask |= GL_SHADER_IMAGE_ACCESS_BARRIER_BIT;
			}
		}
		if (!compiledPasses[b].prePassBufferBarriers.empty())
		{
			mask |= GL_SHADER_STORAGE_BARRIER_BIT;
		}
	}
	if (mask != 0 && glMemoryBarrier != nullptr)
	{
		glMemoryBarrier(mask);
		if ((mask & GL_TEXTURE_FETCH_BARRIER_BIT) != 0)
		{
			// The barrier covers every image store issued before it.
			imageStoresAwaitFetchBarrier = false;
		}
	}
#endif
}

void gl_context::beginPass(const gfx_api::RenderPassDesc& pass, const gfx_api::CompiledPass* /*compiledPass*/)
{
	ASSERT_OR_RETURN(, !hasActivePass, "beginPass called while another pass is active");
	if (pass.kind == gfx_api::PassKind::Compute)
	{
		ASSERT_OR_RETURN(, pass.colorAttachments.empty() && !pass.depthAttachment.has_value() && !pass.resolveAttachment.has_value(),
			"Compute pass cannot have graphics attachments");
		setComputePassActive(true);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		_dynamicPassFBO = 0;
		_activePassDesc = pass;
		hasActivePass = true;
		frameHasDrawCommands = true;
		return;
	}
	setComputePassActive(false);
	ASSERT_OR_RETURN(, !_dynamicPassFBO, "Stale pass framebuffer binding");
	ASSERT_OR_RETURN(, pass.viewportSize.has_value(), "Pass requires resolved viewportSize");
	ASSERT_OR_RETURN(, !pass.colorAttachments.empty()
		|| (pass.depthAttachment.has_value() && pass.depthAttachment->texture != nullptr),
		"Pass requires at least one color or depth attachment");

	const uint32_t passWidth = pass.viewportSize->first;
	const uint32_t passHeight = pass.viewportSize->second;

#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (_gpuPassTimingEnabled && !gpuPassTimingFrameSkipped)
	{
		auto& slot = gpuPassTimingSlots[gpuPassTimingWriteIdx];
		if (!gpuPassTimingFrameOpen)
		{
			if (slot.inFlight)
			{
				gpuPassTimingFrameSkipped = true; // the ring is full
			}
			else
			{
				slot.names.clear();
				gpuPassTimingFrameOpen = true;
			}
		}
		slot.passOpen = false;
		if (gpuPassTimingFrameOpen && slot.names.size() < GPU_PASS_TIMING_MAX_PASSES)
		{
			writeGpuTimestamp(slot.queries[2 * slot.names.size()]);
			slot.names.push_back(_gpuPassTimingBatchName.empty() ? std::string("(unnamed pass)") : _gpuPassTimingBatchName);
			slot.passOpen = true;
		}
	}
#endif

	set_depth_range(0.f, 1.f);

	const bool usesDefaultFb = gfx_api::passTargetsSwapchainColor(pass);
	if (usesDefaultFb)
	{
		_dynamicPassFBO = 0;
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}
	else
	{
		const gfx_api::DynamicFBOKey fboKey = buildDynamicFBOKey(pass, passWidth, passHeight);
		_dynamicPassFBO = _dynamicFBOCache.acquire(fboKey, [&]() -> uint32_t {
			GLuint fbo = 0;
			glGenFramebuffers(1, &fbo);
			glBindFramebuffer(GL_FRAMEBUFFER, fbo);
			bindDynamicPassFramebufferAttachments(pass);
			// (draw buffers are framebuffer state, and depend only on the attachments in the key)
			configureDynamicPassDrawBuffers(pass);
			// Checked once, when created: the status can't change while its attachments live, and in WebGL
			// each check waits for the GPU process
			const GLenum fboStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
			ASSERT_OR_RETURN(0, fboStatus == GL_FRAMEBUFFER_COMPLETE,
				"Dynamic pass framebuffer incomplete (%s): %s", pass.debugName.c_str(),
				cbframebuffererror(fboStatus));
			return fbo;
		});
		ASSERT_OR_RETURN(, _dynamicPassFBO != 0, "Failed to acquire dynamic pass framebuffer");
		glBindFramebuffer(GL_FRAMEBUFFER, _dynamicPassFBO);
	}

	glViewport(0, 0, static_cast<GLsizei>(passWidth), static_cast<GLsizei>(passHeight));
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);
	applyAttachmentClears(pass);
	_activePassDesc = pass;
	hasActivePass = true;
	frameHasDrawCommands = true;
}

void gl_context::endPass(const gfx_api::CompiledPass* /*compiledPass*/)
{
	ASSERT_OR_RETURN(, hasActivePass, "endPass called without an active pass");
	if (isComputePassActive())
	{
		setComputePassActive(false);
		_activePassDesc = gfx_api::RenderPassDesc();
		hasActivePass = false;
		currentComputeProgram = nullptr;
		return;
	}

	const uint32_t passWidth = _activePassDesc.viewportSize.has_value()
		? _activePassDesc.viewportSize->first
		: sceneFramebufferWidth;
	const uint32_t passHeight = _activePassDesc.viewportSize.has_value()
		? _activePassDesc.viewportSize->second
		: sceneFramebufferHeight;

	applyAttachmentStoreOps(_activePassDesc, passWidth, passHeight);

	glDisable(GL_SCISSOR_TEST); // (a UI clip's scissor ends with its pass)
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	_dynamicPassFBO = 0;
	glViewport(0, 0, static_cast<GLsizei>(viewportWidth), static_cast<GLsizei>(viewportHeight));
	_activePassDesc = gfx_api::RenderPassDesc();
	hasActivePass = false;

#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (gpuPassTimingFrameOpen)
	{
		auto& slot = gpuPassTimingSlots[gpuPassTimingWriteIdx];
		if (slot.passOpen)
		{
			writeGpuTimestamp(slot.queries[2 * slot.names.size() - 1]);
			slot.passOpen = false;
		}
	}
#endif
}

void gl_context::resolveMsaaColorAttachment(const gfx_api::RenderPassDesc& pass, uint32_t passWidth, uint32_t passHeight)
{
	if (!gfx_api::passNeedsMsaaResolve(pass))
	{
		return;
	}
	auto* resolveTexture = dynamic_cast<gl_gpurendered_texture*>(pass.resolveAttachment->texture);
	ASSERT_OR_RETURN(, resolveTexture != nullptr, "MSAA resolve attachment must be a GPU-rendered texture");

	// If MSAA is enabled, use glBlitFramebuffer from the intermediate MSAA-enabled renderbuffer storage to a standard texture (resolving MSAA)
	GLuint resolveFBO = 0;
	glGenFramebuffers(1, &resolveFBO);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveFBO);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, resolveTexture->target(), resolveTexture->id(), 0);

	glBindFramebuffer(GL_READ_FRAMEBUFFER, _dynamicPassFBO);
	glBlitFramebuffer(0, 0, static_cast<GLint>(passWidth), static_cast<GLint>(passHeight),
		0, 0, static_cast<GLint>(passWidth), static_cast<GLint>(passHeight),
		GL_COLOR_BUFFER_BIT, GL_LINEAR);

	glDeleteFramebuffers(1, &resolveFBO);
}

void gl_context::invalidateDepthStencilAttachment(const gfx_api::RenderPassDesc& pass)
{
	if (!pass.depthAttachment.has_value())
	{
		return;
	}

	glBindFramebuffer(GL_FRAMEBUFFER, _dynamicPassFBO);
	GLenum invalid_ap[2];
	if (gles && GLAD_GL_ES_VERSION_3_0)
	{
		invalid_ap[0] = GL_DEPTH_STENCIL_ATTACHMENT;
		glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, invalid_ap);
	}
#if !defined(__EMSCRIPTEN__)
	else
	{
		invalid_ap[0] = GL_DEPTH_ATTACHMENT;
		invalid_ap[1] = GL_STENCIL_ATTACHMENT;
		if (!gles && GLAD_GL_ARB_invalidate_subdata)
		{
		#if !defined(WZ_STATIC_GL_BINDINGS)
			if (glInvalidateFramebuffer)
		#endif
			{
				glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, invalid_ap);
			}
		}
		else if (gles && GLAD_GL_EXT_discard_framebuffer)
		{
		#if !defined(WZ_STATIC_GL_BINDINGS)
			if (glDiscardFramebufferEXT)
		#endif
			{
				glDiscardFramebufferEXT(GL_FRAMEBUFFER, 2, invalid_ap);
			}
		}
	}
#endif
}

void gl_context::applyAttachmentStoreOps(const gfx_api::RenderPassDesc& pass, uint32_t passWidth, uint32_t passHeight)
{
	const auto storeOpOr = [](const gfx_api::AttachmentDesc& attachment, gfx_api::AttachmentStoreOp defaultOp) {
		return attachment.storeOp.value_or(defaultOp);
	};

	// Performance optimization:
	//
	// Before switching the draw framebuffer, call glInvalidateFramebuffer on any parts of the scene framebuffer(s) that we can
	// NOTE: SceneColor remains the resolved color target used by later passes / blits.
	// However: If using the sceneMsaaRBO, we have to keep that around initially, and only invalidate it after resolving with glBlitFramebuffer
	//
	// Support:
	// - OpenGL:
	//		- ARB_invalidate_subdata extension provides glInvalidateFramebuffer
	//			- NOTE: ARB_invalidate_subdata's API does *not* accept GL_DEPTH_STENCIL_ATTACHMENT
	//		- core in OpenGL 4.3+
	// - OpenGL ES:
	//		- EXT_discard_framebuffer provides glDiscardFramebufferEXT
	//			- NOTE: glDiscardFramebufferEXT does *not* accept GL_DEPTH_STENCIL_ATTACHMENT
	//			- NOTE: glDiscardFramebufferEXT *only* supports GL_FRAMEBUFFER as a target
	//		- core in OpenGL ES 3.0+

	if (gfx_api::passNeedsMsaaResolve(pass)
		&& pass.resolveAttachment.has_value()
		&& storeOpOr(pass.resolveAttachment.value(), gfx_api::AttachmentStoreOp::Store) == gfx_api::AttachmentStoreOp::Store)
	{
		resolveMsaaColorAttachment(pass, passWidth, passHeight);

		if (!pass.colorAttachments.empty()
			&& storeOpOr(pass.colorAttachments[0], gfx_api::AttachmentStoreOp::Store) == gfx_api::AttachmentStoreOp::DontCare)
		{
			GLenum invalidMsaaColorAp[1];
			invalidMsaaColorAp[0] = GL_COLOR_ATTACHMENT0;
			glBindFramebuffer(GL_READ_FRAMEBUFFER, _dynamicPassFBO);
			if (gles && GLAD_GL_ES_VERSION_3_0)
			{
				glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 1, invalidMsaaColorAp);
			}
			else
			{
#if defined(GL_ARB_invalidate_subdata)
				if (!gles && GLAD_GL_ARB_invalidate_subdata && glInvalidateFramebuffer)
				{
					glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 1, invalidMsaaColorAp);
				}
#endif
			}
		}
	}

	if (pass.depthAttachment.has_value()
		&& storeOpOr(pass.depthAttachment.value(), gfx_api::AttachmentStoreOp::Store) == gfx_api::AttachmentStoreOp::Invalidate)
	{
		invalidateDepthStencilAttachment(pass);
	}
}

bool gl_context::supportsInstancedRendering()
{
	return hasInstancedRenderingSupport;
}

bool gl_context::textureFormatIsSupported(gfx_api::pixel_format_target target, gfx_api::pixel_format format, gfx_api::pixel_format_usage::flags usage)
{
	size_t formatIdx = static_cast<size_t>(format);
	ASSERT_OR_RETURN(false, formatIdx < textureFormatsSupport[static_cast<size_t>(target)].size(), "Invalid format index: %zu", formatIdx);
	return (textureFormatsSupport[static_cast<size_t>(target)][formatIdx] & usage) == usage;
}

#if defined(__EMSCRIPTEN__)

static gfx_api::pixel_format_usage::flags getPixelFormatUsageSupport_gl(GLenum target, gfx_api::pixel_format format, bool gles)
{
	gfx_api::pixel_format_usage::flags retVal = gfx_api::pixel_format_usage::none;

	switch (format)
	{
		// UNCOMPRESSED FORMATS
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
			retVal |= gfx_api::pixel_format_usage::sampled_image;
			break;
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
			retVal |= gfx_api::pixel_format_usage::sampled_image;
			break;
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
			retVal |= gfx_api::pixel_format_usage::sampled_image;
			break;
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
			// core in WebGL 2.0
			retVal |= gfx_api::pixel_format_usage::sampled_image;
			break;
		case gfx_api::pixel_format::FORMAT_RG8_UNORM:
			// supported in WebGL2
			retVal |= gfx_api::pixel_format_usage::sampled_image;
			break;
		case gfx_api::pixel_format::FORMAT_R8_UNORM:
			retVal |= gfx_api::pixel_format_usage::sampled_image;
			break;
		// COMPRESSED FORMAT
		case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM:
			if (enabledWebGLExtensions.count("WEBGL_compressed_texture_s3tc") > 0)
			{
				retVal |= gfx_api::pixel_format_usage::sampled_image;
			}
			break;
		case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB:
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB:
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB:
			if (enabledWebGLExtensions.count("WEBGL_compressed_texture_s3tc_srgb") > 0)
			{
				retVal |= gfx_api::pixel_format_usage::sampled_image;
			}
			break;
		case gfx_api::pixel_format::FORMAT_R_BC4_UNORM:
		case gfx_api::pixel_format::FORMAT_RG_BC5_UNORM:
			if (enabledWebGLExtensions.count("EXT_texture_compression_rgtc") > 0)
			{
				retVal |= gfx_api::pixel_format_usage::sampled_image;
			}
			break;
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB:
			if (enabledWebGLExtensions.count("EXT_texture_compression_bptc") > 0)
			{
				retVal |= gfx_api::pixel_format_usage::sampled_image;
			}
			break;
		case gfx_api::pixel_format::FORMAT_RGB8_ETC1:
			// not supported
			break;
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2:
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC:
		case gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB:
		case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB:
		case gfx_api::pixel_format::FORMAT_R11_EAC:
		case gfx_api::pixel_format::FORMAT_RG11_EAC:
			if (enabledWebGLExtensions.count("WEBGL_compressed_texture_etc") > 0)
			{
				retVal |= gfx_api::pixel_format_usage::sampled_image;
			}
			break;
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM:
		case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB:
			if (enabledWebGLExtensions.count("WEBGL_compressed_texture_astc") > 0)
			{
				retVal |= gfx_api::pixel_format_usage::sampled_image;
			}
			break;
		default:
			debug(LOG_INFO, "Unrecognised pixel format");
	}

	return retVal;
}

void gl_context::initPixelFormatsSupport()
{
	// set any existing entries to false
	for (size_t target = 0; target < gfx_api::PIXEL_FORMAT_TARGET_COUNT; target++)
	{
		for (size_t i = 0; i < textureFormatsSupport[target].size(); i++)
		{
			textureFormatsSupport[target][i] = gfx_api::pixel_format_usage::none;
		}
		textureFormatsSupport[target].resize(static_cast<size_t>(gfx_api::MAX_PIXEL_FORMAT) + 1, gfx_api::pixel_format_usage::none);
	}

	// check if 2D texture array support is available
	has2DTextureArraySupport = true; // Texture arrays are supported in OpenGL ES 3.0+ / WebGL 2.0

	#define PIXEL_2D_FORMAT_SUPPORT_SET(x) \
	textureFormatsSupport[static_cast<size_t>(gfx_api::pixel_format_target::texture_2d)][static_cast<size_t>(x)] = getPixelFormatUsageSupport_gl(GL_TEXTURE_2D, x, gles);

	#define PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(x) \
	if (has2DTextureArraySupport) { textureFormatsSupport[static_cast<size_t>(gfx_api::pixel_format_target::texture_2d_array)][static_cast<size_t>(x)] = getPixelFormatUsageSupport_gl(GL_TEXTURE_2D_ARRAY, x, gles); }

	// The following are always guaranteed to be supported
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8)
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R8_UNORM)

	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R8_UNORM)

	// Uncompressed sRGB
	// WebGL: core in WebGL 2.0
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8)
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8)

	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8)

	// RG8
	// WebGL: WebGL 2.0
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG8_UNORM)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG8_UNORM)

	// S3TC
	// WebGL: WEBGL_compressed_texture_s3tc
	if (enabledWebGLExtensions.count("WEBGL_compressed_texture_s3tc") > 0)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM) // DXT1
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM) // DXT3
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM) // DXT5

		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM) // DXT1
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM) // DXT3
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM) // DXT5
	}

	// S3TC sRGB
	// WebGL: WEBGL_compressed_texture_s3tc_srgb
	if (enabledWebGLExtensions.count("WEBGL_compressed_texture_s3tc_srgb") > 0)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB) // DXT1
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB) // DXT3
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB) // DXT5

		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB) // DXT1
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB) // DXT3
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB) // DXT5
	}

	// RGTC
	// WebGL: EXT_texture_compression_rgtc
	if (enabledWebGLExtensions.count("EXT_texture_compression_rgtc") > 0)
	{
		// Note: EXT_texture_compression_rgtc does *NOT* support glCompressedTex*Image3D (even for 2d texture arrays)?
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R_BC4_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG_BC5_UNORM)
	}

	// BPTC
	// WebGL: EXT_texture_compression_bptc
	if (enabledWebGLExtensions.count("EXT_texture_compression_bptc") > 0)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB)
	}

	// ETC1

	// ETC2
	// WebGL: WEBGL_compressed_texture_etc
	if (enabledWebGLExtensions.count("WEBGL_compressed_texture_etc") > 0)
	{
		// NOTES:
		// WebGL 2.0 claims it is supported for 2d texture arrays
		bool canSupport2DTextureArrays = true;

		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB)
		if (canSupport2DTextureArrays)
		{
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2)
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB)
		}

		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB)
		if (canSupport2DTextureArrays)
		{
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC)
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB)
		}

		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R11_EAC)
		if (canSupport2DTextureArrays)
		{
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R11_EAC)
		}

		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG11_EAC)
		if (canSupport2DTextureArrays)
		{
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG11_EAC)
		}
	}

	// ASTC (LDR)
	// WebGL: WEBGL_compressed_texture_astc
	if (enabledWebGLExtensions.count("WEBGL_compressed_texture_astc") > 0)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB)
	}

	// Multisampled color, and the RGBA8 pipeline surfaces (WebGL 2 requires RGBA8 renderbuffers)
	multiSampledBufferInternalFormat = GL_RGBA8;
	multiSampledBufferBaseFormat = GL_RGBA;
	maxMultiSampleBufferFormatSamples = 0;
	glGetInternalformativ(GL_RENDERBUFFER, multiSampledBufferInternalFormat, GL_SAMPLES, 1, &maxMultiSampleBufferFormatSamples);
	maxMultiSampleBufferFormatSamples = std::min<GLint>(std::max<GLint>(maxMultiSampleBufferFormatSamples, 0), 16);
}

#else // !defined(__EMSCRIPTEN__) // Regular OpenGL / OpenGL ES implementation

static gfx_api::pixel_format_usage::flags getPixelFormatUsageSupport_gl(GLenum target, gfx_api::pixel_format format, bool gles)
{
	gfx_api::pixel_format_usage::flags retVal = gfx_api::pixel_format_usage::none;

	auto internal_format = to_gl_internalformat(format, gles);
	if (internal_format == GL_INVALID_ENUM || internal_format == GL_FALSE)
	{
		return retVal;
	}

	if (gles || !GLAD_GL_ARB_internalformat_query2 || !glGetInternalformativ)
	{
		// Special cases:
		switch (format)
		{
			// ASTC:
			case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM:
			case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB:
				//   - While WZ currently only supports ASTC on GLES, some desktop platforms support GLES *and* advertise ASTC support, but may encounter performance issues (in practice)
				//   - In OpenGL mode, glGetInternalformativ could be used to query "full support", but that functionality isn't currently available (and isn't even possible in OpenGL ES?)
				//   - So restrict this to specific platforms for now:
				//     - Android, Apple platforms (which should only advertise this if actually supported)
			#if defined(__ANDROID__) || defined(__APPLE__)
				break; // assume the format is available
			#else
				return gfx_api::pixel_format_usage::none; // immediately return - not available
			#endif
			// All other formats:
			default:
				// the query function is not available, so just assume that the format is available
				break;
		}

		// for now, mark it as available for sampled_image - TODO: investigate whether we can safely assume it's available for other usages
		retVal |= gfx_api::pixel_format_usage::sampled_image;
		return retVal;
	}

	GLint supported = GL_FALSE;
	glGetInternalformativ(target, internal_format, GL_INTERNALFORMAT_SUPPORTED, 1, &supported);
	if (!supported)
	{
		return retVal;
	}

	supported = GL_NONE;
	glGetInternalformativ(target, internal_format, GL_FRAGMENT_TEXTURE, 1, &supported);
	if (supported == GL_FULL_SUPPORT) // ignore caveat support for now
	{
		retVal |= gfx_api::pixel_format_usage::sampled_image;
	}

	GLint shader_image_load = GL_NONE;
	GLint shader_image_store = GL_NONE;
	glGetInternalformativ(target, internal_format, GL_SHADER_IMAGE_LOAD, 1, &shader_image_load);
	glGetInternalformativ(target, internal_format, GL_SHADER_IMAGE_STORE, 1, &shader_image_store);
	if (shader_image_load == GL_FULL_SUPPORT && shader_image_store == GL_FULL_SUPPORT) // ignore caveat support for now
	{
		retVal |= gfx_api::pixel_format_usage::storage_image;
	}

	GLint depth_renderable = GL_FALSE;
	GLint stencil_renderable = GL_FALSE;
	glGetInternalformativ(target, internal_format, GL_DEPTH_RENDERABLE, 1, &depth_renderable);
	glGetInternalformativ(target, internal_format, GL_STENCIL_RENDERABLE, 1, &stencil_renderable);
	if (depth_renderable && stencil_renderable)
	{
		retVal |= gfx_api::pixel_format_usage::depth_stencil_attachment;
	}

	return retVal;
}

void gl_context::initPixelFormatsSupport()
{
	// set any existing entries to false
	for (size_t target = 0; target < gfx_api::PIXEL_FORMAT_TARGET_COUNT; target++)
	{
		for (size_t i = 0; i < textureFormatsSupport[target].size(); i++)
		{
			textureFormatsSupport[target][i] = gfx_api::pixel_format_usage::none;
		}
		textureFormatsSupport[target].resize(static_cast<size_t>(gfx_api::MAX_PIXEL_FORMAT) + 1, gfx_api::pixel_format_usage::none);
	}

	// check if 2D texture array support is available
	has2DTextureArraySupport =
		(!gles && (GLAD_GL_VERSION_3_0 || GLAD_GL_EXT_texture_array)) // Texture arrays are supported in core OpenGL 3.0+, and earlier with EXT_texture_array
		|| (gles && GLAD_GL_ES_VERSION_3_0); // Texture arrays are supported in OpenGL ES 3.0+

	#define PIXEL_2D_FORMAT_SUPPORT_SET(x) \
	textureFormatsSupport[static_cast<size_t>(gfx_api::pixel_format_target::texture_2d)][static_cast<size_t>(x)] = getPixelFormatUsageSupport_gl(GL_TEXTURE_2D, x, gles);

	#define PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(x) \
	if (has2DTextureArraySupport) { textureFormatsSupport[static_cast<size_t>(gfx_api::pixel_format_target::texture_2d_array)][static_cast<size_t>(x)] = getPixelFormatUsageSupport_gl(GL_TEXTURE_2D_ARRAY, x, gles); }

	// The following are always guaranteed to be supported
//	texture2DFormatsSupport[static_cast<size_t>(gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)] = true;
//	texture2DFormatsSupport[static_cast<size_t>(gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8)] = true;
//	texture2DFormatsSupport[static_cast<size_t>(gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8)] = true;
//	texture2DFormatsSupport[static_cast<size_t>(gfx_api::pixel_format::FORMAT_R8_UNORM)] = true;
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8)
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8)
	PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R8_UNORM)

	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8)
	PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R8_UNORM)

	// Uncompressed sRGB
	// Desktop OpenGL: core in 2.1+, or GL_EXT_texture_sRGB
	// OpenGL ES: core in 3.0+
	if ((!gles && (GLAD_GL_VERSION_3_0 || GLAD_GL_EXT_texture_sRGB)) || (gles && GLAD_GL_ES_VERSION_3_0))
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8)

		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8)
	}

	// RG8
	// Desktop OpenGL: OpenGL 3.0+, or GL_ARB_texture_rg
	// OpenGL ES: GL_EXT_texture_rg
	if ((!gles && (GLAD_GL_VERSION_3_0 || GLAD_GL_ARB_texture_rg)) || (gles && GLAD_GL_EXT_texture_rg))
	{
		// NOTES:
		// GL_ARB_texture_rg (and OpenGL 3.0+) supports this format for glTex*Image3D
		// GL_EXT_texture_rg does *NOT* specify support for glTex*Image3D?
		bool canSupport2DTextureArrays = (!gles && (GLAD_GL_VERSION_3_0 || GLAD_GL_ARB_texture_rg));

		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG8_UNORM)
		if (canSupport2DTextureArrays)
		{
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG8_UNORM)
		}
	}

	// R16 / RG16
	// (desktop OpenGL 3.0+ only - not supported on OpenGL ES)
	if (!gles && GLAD_GL_VERSION_3_0)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R16_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG16_UNORM)
	}

	// RGBA16F
	// Desktop OpenGL 3.0+ / OpenGL ES 3.0+ (sampling). Image load/store support is queried per format below.
	if ((!gles && GLAD_GL_VERSION_3_0) || (gles && GLAD_GL_ES_VERSION_3_0))
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT)
	}

	// S3TC
	// Desktop OpenGL: GL_EXT_texture_compression_s3tc
	// OpenGL ES: (May be supported by the same GL_EXT_texture_compression_s3tc, other extensions)
	if (GLAD_GL_EXT_texture_compression_s3tc)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM) // DXT1
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM) // DXT3
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM) // DXT5
		// NOTES:
		// On Desktop OpenGL, the EXT_texture_array extension interacts with the s3tc extension to provide 2d texture array support for these formats
		// The EXT_texture_compression_s3tc docs appear to say that OpenGL ES 3.0.2(?)+ supports passing these formats to glCompressedTex*Image3D for TEXTURE_2D_ARRAY support
		if ((!gles && (GLAD_GL_VERSION_3_0 || GLAD_GL_EXT_texture_array)) // EXT_texture_array is core in OpenGL 3.0+
			|| (gles && GLAD_GL_ES_VERSION_3_0))
		{
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM) // DXT1
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM) // DXT3
			PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM) // DXT5
		}

		// The sRGB forms require a second extension
		// Desktop OpenGL: GL_EXT_texture_sRGB (or, on macOS: EXT_texture_sRGB_decode + EXT_texture_compression_s3tc)
		// OpenGL ES: GL_EXT_texture_compression_s3tc_srgb
		bool supports_s3tc_srgb = false;
		if ((!gles && GLAD_GL_EXT_texture_sRGB) || (gles && GLAD_GL_EXT_texture_compression_s3tc_srgb))
		{
			supports_s3tc_srgb = true;
		}
#if defined(__APPLE__)
		// macOS workaround: macOS OpenGL driver doesn't advertise EXT_texture_sRGB (even when it's supported by the core standard),
		// but the presence of EXT_texture_sRGB_decode implies support for the S3TC sRGB formats
		if (!gles && GLAD_GL_VERSION_3_0 && GLAD_GL_EXT_texture_sRGB_decode)
		{
			supports_s3tc_srgb = true;
		}
#endif
		if (supports_s3tc_srgb)
		{
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB) // DXT1
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB) // DXT3
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB) // DXT5
			if ((!gles && (GLAD_GL_VERSION_3_0 || GLAD_GL_EXT_texture_array))
				|| (gles && GLAD_GL_ES_VERSION_3_0))
			{
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB) // DXT1
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB) // DXT3
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB) // DXT5
			}
		}
	}
	else if (gles)
	{
		if (GLAD_GL_ANGLE_texture_compression_dxt3)
		{
			textureFormatsSupport[static_cast<size_t>(gfx_api::pixel_format_target::texture_2d)][static_cast<size_t>(gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM)] = gfx_api::pixel_format_usage::sampled_image;
		}
		if (GLAD_GL_ANGLE_texture_compression_dxt5)
		{
			textureFormatsSupport[static_cast<size_t>(gfx_api::pixel_format_target::texture_2d)][static_cast<size_t>(gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM)] = gfx_api::pixel_format_usage::sampled_image;
		}
		if ((GLAD_GL_ANGLE_texture_compression_dxt3 || GLAD_GL_ANGLE_texture_compression_dxt5) && GLAD_GL_EXT_texture_compression_dxt1)
		{
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM) // DXT1
		}
	}

	// RGTC
	// Desktop OpenGL: GL_ARB_texture_compression_rgtc (or OpenGL 3.0+ Core?)
	// OpenGL ES: TODO: Could check for GL_EXT_texture_compression_rgtc, but support seems rare
	if (!gles && GLAD_GL_ARB_texture_compression_rgtc)
	{
		// Note: GL_ARB_texture_compression_rgtc does *NOT* support glCompressedTex*Image3D (even for 2d texture arrays)?
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R_BC4_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG_BC5_UNORM)
	}

	// BPTC
	// Desktop OpenGL: GL_ARB_texture_compression_bptc
	// OpenGL ES: GL_EXT_texture_compression_bptc
	if ((!gles && GLAD_GL_ARB_texture_compression_bptc) || (gles && GLAD_GL_EXT_texture_compression_bptc))
	{
		// NOTES:
		// GL_ARB_texture_compression_bptc claims it is supported in glCompressedTex*Image2DARB, glCompressedTex*Image3DARB, but these were folded into core without the ARB suffix in OpenGL 1.3?)
		// GL_EXT_texture_compression_bptc claims it is supported in glCompressedTex*Image2D, glCompressedTex*Image3D
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB)
	}

	// ETC1
	if (gles && GLAD_GL_OES_compressed_ETC1_RGB8_texture)
	{
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC1)
	}

	// ETC2
	// Desktop OpenGL: Mandatory in OpenGL 4.3+, or with GL_ARB_ES3_compatibility
	//	- NOTES:
	//		- Desktop OpenGL (especially 4.3+ where it's required) may claim support for ETC2/EAC,
	//		  but may actually not have hardware support (so it'll just decompress in memory)
	//		- While theoretically the checks in getPixelFormatUsageSupport_gl should detect this,
	//		  it seems GL_FULL_SUPPORT is sometimes returned instead of GL_CAVEAT_SUPPORT (even when
	//		  there is no hardware support and the textures are decompressed by the driver in software)
	//		- To handle this, really restrict when it's permitted on desktop - only permit if S3TC is *not* supported
	// OpenGL ES: Mandatory in OpenGL ES 3.0+
	// IMPORTANT: **MUST** come after S3TC/DXT & RGTC is checked !!
	if ((gles && GLAD_GL_ES_VERSION_3_0) || (!gles && GLAD_GL_ARB_ES3_compatibility))
	{
		// NOTES:
		// OpenGL ES 3.0+ claims it is supported for 2d texture arrays
		// GL_ARB_ES3_compatibility makes no claims about support in glCompressedTex*Image3D?
		bool canSupport2DTextureArrays = (gles && GLAD_GL_ES_VERSION_3_0);

		if (gles || !textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d, gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM, gfx_api::pixel_format_usage::sampled_image))
		{
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2)
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB)
			if (canSupport2DTextureArrays)
			{
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2)
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB)
			}
		}
		if (gles || !textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d, gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM, gfx_api::pixel_format_usage::sampled_image))
		{
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC)
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB)
			if (canSupport2DTextureArrays)
			{
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC)
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB)
			}
		}
		if (gles || !textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d, gfx_api::pixel_format::FORMAT_R_BC4_UNORM, gfx_api::pixel_format_usage::sampled_image))
		{
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R11_EAC)
			if (canSupport2DTextureArrays)
			{
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R11_EAC)
			}
		}
		if (gles || !textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d, gfx_api::pixel_format::FORMAT_RG_BC5_UNORM, gfx_api::pixel_format_usage::sampled_image))
		{
			PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG11_EAC)
			if (canSupport2DTextureArrays)
			{
				PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG11_EAC)
			}
		}
	}

	// ASTC (LDR)
	// Either OpenGL: GL_KHR_texture_compression_astc_ldr
	// However, for now - until more testing is complete - only enable on OpenGL ES
	if (gles && GLAD_GL_KHR_texture_compression_astc_ldr)
	{
		// NOTE: GL_KHR_texture_compression_astc_ldr claims it is supported in glCompressedTex*Image3D
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM)
		PIXEL_2D_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB)
		PIXEL_2D_TEXTURE_ARRAY_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB)
	}

	// Determine multiSampledBufferInternalFormat
	if (!gles)
	{
		// OpenGL
		// - Required formats for render buffer include: GL_RGB10_A2, GL_RGBA8
		// - Notably: GL_RGB8 is *not* a required format, so support may vary
		multiSampledBufferInternalFormat = GL_RGBA8;
		multiSampledBufferBaseFormat = GL_RGBA;
		maxMultiSampleBufferFormatSamples = 0;
		glGetIntegerv(GL_MAX_SAMPLES, &maxMultiSampleBufferFormatSamples);
		if (GLAD_GL_ARB_internalformat_query2 && glGetInternalformativ)
		{
			glGetInternalformativ(GL_RENDERBUFFER, multiSampledBufferInternalFormat, GL_SAMPLES, 1, &maxMultiSampleBufferFormatSamples);
		}
	}
	else
	{
		// OpenGL ES (3.0+)
		// - Required formats for render buffer include: GL_RGB10_A2, GL_RGBA8
		// - Notably: GL_RGB8 is *not* a required format, so support may vary
		multiSampledBufferInternalFormat = GL_RGBA8;
		multiSampledBufferBaseFormat = GL_RGBA;
		maxMultiSampleBufferFormatSamples = 0;
		glGetInternalformativ(GL_RENDERBUFFER, multiSampledBufferInternalFormat, GL_SAMPLES, 1, &maxMultiSampleBufferFormatSamples);
	}

	// Cap maxMultiSampleBufferFormatSamples at 16 (some drivers report supporting 32 but then crash)
	maxMultiSampleBufferFormatSamples = std::min<GLint>(maxMultiSampleBufferFormatSamples, 16);
	maxMultiSampleBufferFormatSamples = std::max<GLint>(maxMultiSampleBufferFormatSamples, 0);
}

#endif

void gl_context::initUniformBufferLimits()
{
	maxUniformBlockSize = wz_GetGLIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, 0);
	maxVertexUniformBlocks = wz_GetGLIntegerv(GL_MAX_VERTEX_UNIFORM_BLOCKS, 0);
	maxFragmentUniformBlocks = wz_GetGLIntegerv(GL_MAX_FRAGMENT_UNIFORM_BLOCKS, 0);
	uniformBufferOffsetAlignment = std::max<GLint>(wz_GetGLIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, 1), 1);

#if defined(WZ_STATIC_GL_BINDINGS)
	// WebGL 2 has no buffer mapping / buffer storage at all
	hasBufferMapping = false;
	hasPersistentBufferStorage = false;
#else
	hasBufferMapping = WZ_UNIFORM_BLOCK_USE_MAPPING && (glMapBufferRange != nullptr) && (glUnmapBuffer != nullptr);

	// Immutable + persistently mappable buffer storage:
	// - Desktop GL: ARB_buffer_storage (Core in 4.4, and a common extension)
	// - OpenGL ES: EXT_buffer_storage (written against ES 3.1, so also require a 3.1+ context)
	// The persistent ring also relies on sync objects (core GL 3.2 / GLES 3.0) to
	// fence the per-frame rotation, so require those too.
	wz_glBufferStorageUnified = nullptr;
	if (!gles && GLAD_GL_ARB_buffer_storage && (glBufferStorage != nullptr))
	{
		wz_glBufferStorageUnified = glBufferStorage;
	}
	else if (gles && GLAD_GL_ES_VERSION_3_1 && GLAD_GL_EXT_buffer_storage && (glBufferStorageEXT != nullptr))
	{
		wz_glBufferStorageUnified = reinterpret_cast<PFNGLBUFFERSTORAGEPROC>(glBufferStorageEXT);
	}
	const bool hasSyncObjects = (glFenceSync != nullptr) && (glClientWaitSync != nullptr) && (glDeleteSync != nullptr);
	hasPersistentBufferStorage = (wz_glBufferStorageUnified != nullptr) && hasBufferMapping && hasSyncObjects;
#endif

	// Preference order:
	// 1. persistent mapping (no per-write driver calls at all)
	// 2. transient unsynchronized mapping
	// 3. glBufferSubData
	if (hasPersistentBufferStorage)
	{
		uniformBlockWriteMethod = UniformBlockWriteMethod::PersistentMap;
	}
	else if (hasBufferMapping)
	{
		uniformBlockWriteMethod = UniformBlockWriteMethod::MapRange;
	}
	else
	{
		uniformBlockWriteMethod = UniformBlockWriteMethod::BufferSubData;
	}

	// Runtime override for testing / driver workarounds, without a rebuild:
	//   WZ_GL_UBO_WRITE = persistent | map | subdata
	if (const char* methodOverride = getenv("WZ_GL_UBO_WRITE"))
	{
		if (strcmp(methodOverride, "persistent") == 0)
		{
			if (hasPersistentBufferStorage)
			{
				uniformBlockWriteMethod = UniformBlockWriteMethod::PersistentMap;
			}
			else
			{
				debug(LOG_INFO, "WZ_GL_UBO_WRITE=persistent requested, but buffer storage is unavailable on this context - ignoring");
			}
		}
		else if (strcmp(methodOverride, "map") == 0)
		{
			if (hasBufferMapping)
			{
				uniformBlockWriteMethod = UniformBlockWriteMethod::MapRange;
			}
			else
			{
				debug(LOG_INFO, "WZ_GL_UBO_WRITE=map requested, but buffer mapping is unavailable on this context - ignoring");
			}
		}
		else if (strcmp(methodOverride, "subdata") == 0)
		{
			uniformBlockWriteMethod = UniformBlockWriteMethod::BufferSubData;
		}
		else
		{
			debug(LOG_INFO, "Unrecognized WZ_GL_UBO_WRITE value \"%s\" (expected persistent | map | subdata) - ignoring", methodOverride);
		}
	}

	// uploadUniformBlock's non-persistent path keys off hasBufferMapping, so make the
	// flag reflect the selected method.
	hasBufferMapping = hasBufferMapping && (uniformBlockWriteMethod == UniformBlockWriteMethod::MapRange);

	debug(LOG_INFO, "Uniform block writes use %s", uniformBlockWriteMethodName(uniformBlockWriteMethod));

	debug(LOG_3D, "Uniform blocks: max size %d bytes, %d vertex / %d fragment blocks, offset alignment %d",
		maxUniformBlockSize, maxVertexUniformBlocks, maxFragmentUniformBlocks, uniformBufferOffsetAlignment);

	const bool persistentAllocators = (uniformBlockWriteMethod == UniformBlockWriteMethod::PersistentMap);
	uniformBlockAllocators.resize(maxFramesInFlight() + 1);
	for (auto& allocator : uniformBlockAllocators)
	{
		allocator.init(uniformBufferOffsetAlignment, WZ_UNIFORM_BLOCK_MIN_SIZE, persistentAllocators);
	}
	currentUniformBlockAllocator = 0;
#if !defined(WZ_STATIC_GL_BINDINGS)
	uniformBlockAllocatorFences.assign(uniformBlockAllocators.size(), nullptr);
#endif
}

static GLuint createLightTexture(GLint internalFormat, GLsizei width, GLsizei height, GLenum format, GLenum type)
{
	GLuint texture = 0;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, type, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	return texture;
}

void gl_context::uploadLightTextures(const void* lights, size_t lightBytes, const void* indices, size_t indexBytes)
{
	// One light in each row
	constexpr GLsizei lightTextureWidth = 3;
	constexpr GLsizei maxLightRows = static_cast<GLsizei>(gfx_api::max_lights);
	constexpr GLsizei maxIndexRows = static_cast<GLsizei>(LightGrid::maxDataInts) / lightIndexTextureWidth;
	const GLsizei lightRows = static_cast<GLsizei>(lightBytes / (lightTextureWidth * sizeof(glm::vec4)));
	const GLsizei indexCount = static_cast<GLsizei>(indexBytes / sizeof(int32_t));
	ASSERT_OR_RETURN(, lightRows <= maxLightRows && indexCount <= maxIndexRows * lightIndexTextureWidth,
		"Too much light data for the textures (%zu and %zu bytes)", lightBytes, indexBytes);

	// The GPU may still be reading the textures of the last frames
	lightTextures.resize(maxFramesInFlight() + 1);
	currentLightTextures = (currentLightTextures + 1) % lightTextures.size();
	auto& textures = lightTextures[currentLightTextures];

	// Nothing else claims these units, so one binding per frame holds for every draw.
	glActiveTexture(GL_TEXTURE0 + lightDataTextureUnit);
	if (textures.data == 0)
	{
		textures.data = createLightTexture(GL_RGBA32F, lightTextureWidth, maxLightRows, GL_RGBA, GL_FLOAT);
	}
	glBindTexture(GL_TEXTURE_2D, textures.data);
	if (lightRows > 0)
	{
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, lightTextureWidth, lightRows, GL_RGBA, GL_FLOAT, lights);
	}

	glActiveTexture(GL_TEXTURE0 + lightIndexTextureUnit);
	if (textures.index == 0)
	{
		textures.index = createLightTexture(GL_R32I, lightIndexTextureWidth, maxIndexRows, GL_RED_INTEGER, GL_INT);
	}
	glBindTexture(GL_TEXTURE_2D, textures.index);
	const GLsizei fullRows = indexCount / lightIndexTextureWidth;
	const GLsizei lastRowCount = indexCount % lightIndexTextureWidth;
	if (fullRows > 0)
	{
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, lightIndexTextureWidth, fullRows, GL_RED_INTEGER, GL_INT, indices);
	}
	if (lastRowCount > 0)
	{
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, fullRows, lastRowCount, 1, GL_RED_INTEGER, GL_INT,
			static_cast<const int32_t*>(indices) + static_cast<size_t>(fullRows) * lightIndexTextureWidth);
	}
	glActiveTexture(GL_TEXTURE0);
}

void gl_context::upload_light_data(const void* lights, size_t lightBytes, const void* indices, size_t indexBytes)
{
	if (lightTransport == gfx_api::data_buffer_transport::texture)
	{
		uploadLightTextures(lights, lightBytes, indices, indexBytes);
		return;
	}
#if !defined(WZ_STATIC_GL_BINDINGS)
	const bool useTexelBuffer = (lightTransport == gfx_api::data_buffer_transport::texel_buffer);
	const GLenum target = useTexelBuffer ? GL_TEXTURE_BUFFER : GL_SHADER_STORAGE_BUFFER;
	if (lightDataBuffer == 0)
	{
		glGenBuffers(1, &lightDataBuffer);
		glGenBuffers(1, &lightIndexBuffer);

		// Size the stores once.
		// Reallocating a store that a buffer texture is already attached to leaves what the texture reads undefined, so every
		// later frame writes into the existing store.
		lightDataBufferSize = gfx_api::max_lights * 3 * sizeof(glm::vec4);
		lightIndexBufferSize = LightGrid::maxDataInts * sizeof(int32_t);
		glBindBuffer(target, lightDataBuffer);
		glBufferData(target, static_cast<GLsizeiptr>(lightDataBufferSize), nullptr, GL_STREAM_DRAW);
		glBindBuffer(target, lightIndexBuffer);
		glBufferData(target, static_cast<GLsizeiptr>(lightIndexBufferSize), nullptr, GL_STREAM_DRAW);
		glBindBuffer(target, 0);

		if (useTexelBuffer)
		{
			glGenTextures(1, &lightDataTexture);
			glGenTextures(1, &lightIndexTexture);
			glBindTexture(GL_TEXTURE_BUFFER, lightDataTexture);
			glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, lightDataBuffer);
			glBindTexture(GL_TEXTURE_BUFFER, lightIndexTexture);
			glTexBuffer(GL_TEXTURE_BUFFER, GL_R32I, lightIndexBuffer);
			glBindTexture(GL_TEXTURE_BUFFER, 0);
		}
		else
		{
			// Binding points are program state rather than per draw state,
			// so like the texture units these are claimed once and held for every draw.
			glBindBufferBase(GL_SHADER_STORAGE_BUFFER, lightDataStorageBinding, lightDataBuffer);
			glBindBufferBase(GL_SHADER_STORAGE_BUFFER, lightIndexStorageBinding, lightIndexBuffer);
		}
	}

	ASSERT_OR_RETURN(, lightBytes <= lightDataBufferSize && indexBytes <= lightIndexBufferSize,
		"Too much light data for the buffers (%zu and %zu bytes)", lightBytes, indexBytes);

	glBindBuffer(target, lightDataBuffer);
	glBufferSubData(target, 0, static_cast<GLsizeiptr>(lightBytes), lights);
	glBindBuffer(target, lightIndexBuffer);
	glBufferSubData(target, 0, static_cast<GLsizeiptr>(indexBytes), indices);
	glBindBuffer(target, 0);

	if (useTexelBuffer)
	{
		// Nothing else claims these units, so one binding per frame holds for every draw.
		glActiveTexture(GL_TEXTURE0 + lightDataTextureUnit);
		glBindTexture(GL_TEXTURE_BUFFER, lightDataTexture);
		glActiveTexture(GL_TEXTURE0 + lightIndexTextureUnit);
		glBindTexture(GL_TEXTURE_BUFFER, lightIndexTexture);
		glActiveTexture(GL_TEXTURE0);
	}
#endif
}

void gl_context::initLightDataTransport()
{
#if defined(WZ_STATIC_GL_BINDINGS)
	// WebGL has neither of these, which leaves textures
	const bool hasTexelBuffers = false;
	const bool hasStorageBuffers = false;
#else
	// texelFetch on a samplerBuffer is core in desktop OpenGL 3.1 but absent from OpenGLES and WebGL
	const bool hasTexelBuffers = !gles && GLAD_GL_VERSION_3_1 && (glTexBuffer != nullptr);
	// The fragment header still requires the ARB extensions under #version 330.
	// A 4.3 core context that does not advertise them cannot compile that shader.
	// Entry points alone are not enough.
	const bool storageEntryPoints = (glShaderStorageBlockBinding != nullptr) && (glGetProgramResourceIndex != nullptr);
	const bool storageViaArb = (GLAD_GL_ARB_shader_storage_buffer_object != 0)
		&& (GLAD_GL_ARB_program_interface_query != 0)
		&& (GLAD_GL_ARB_shader_image_load_store != 0);
	// Contexts may support no storage blocks in vertex shaders, which also read the light data
	GLint maxVertexStorageBlocks = 0;
	if (storageViaArb)
	{
		glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &maxVertexStorageBlocks);
	}
	constexpr GLint LIGHT_DATA_BLOCKS = 2;
	const bool hasStorageBuffers = !gles && storageEntryPoints && storageViaArb && maxVertexStorageBlocks >= LIGHT_DATA_BLOCKS;

	// Preference order:
	// 1. storage buffer (spends no sampler, and the index can be scalarized)
	// 2. texel buffer (wider support, including macOS which stops at OpenGL 4.1)
	// 3. textures (OpenGLES and WebGL)
	if (hasStorageBuffers)
	{
		lightTransport = gfx_api::data_buffer_transport::storage_buffer;
	}
	else if (hasTexelBuffers)
	{
		lightTransport = gfx_api::data_buffer_transport::texel_buffer;
	}
	else
	{
		lightTransport = gfx_api::data_buffer_transport::texture;
	}

	// Runtime override for testing:
	//   WZ_LIGHT_TRANSPORT = texel | storage | texture
	if (const char* transportOverride = getenv("WZ_LIGHT_TRANSPORT"))
	{
		if (strcmp(transportOverride, "texel") == 0)
		{
			if (hasTexelBuffers)
			{
				lightTransport = gfx_api::data_buffer_transport::texel_buffer;
			}
			else
			{
				debug(LOG_INFO, "WZ_LIGHT_TRANSPORT=texel requested, but buffer textures are unavailable on this context - ignoring");
			}
		}
		else if (strcmp(transportOverride, "storage") == 0)
		{
			if (hasStorageBuffers)
			{
				lightTransport = gfx_api::data_buffer_transport::storage_buffer;
			}
			else
			{
				debug(LOG_INFO, "WZ_LIGHT_TRANSPORT=storage requested, but storage buffers are unavailable on this context - ignoring");
			}
		}
		else if (strcmp(transportOverride, "texture") == 0)
		{
			lightTransport = gfx_api::data_buffer_transport::texture;
		}
		else
		{
			debug(LOG_INFO, "Unrecognized WZ_LIGHT_TRANSPORT value \"%s\" (expected texel | storage | texture) - ignoring", transportOverride);
		}
	}
#endif

	debug(LOG_INFO, "  * Point light data uses the %s (texel buffers %s, storage buffers %s)",
		gfx_api::to_string(lightTransport),
		hasTexelBuffers ? "available" : "unavailable",
		hasStorageBuffers ? "available" : "unavailable");
}

// Startup micro-benchmark of the available uniform block write methods.
//
// Attempts to mimic the shape of typical per-draw traffic: many small writes
// at rotating aligned offsets into a streaming uniform buffer, including the
// per-write glBindBuffer(buffer)/glBindBuffer(0) that the SubData and MapRange
// paths pay in uploadUniformBlock (the PersistentMap path pays neither).
//
// A trailing glFinish is included in each measurement to try to ensure that
// work a driver defers out of the submission calls is still accounted for.
//
void gl_context::benchmarkUniformBlockWriteMethods()
{
#if defined(WZ_STATIC_GL_BINDINGS)
	// Only one method exists (glBufferSubData) - nothing to compare
	return;
#else
	if (glGenBuffers == nullptr || glBufferData == nullptr || glBufferSubData == nullptr || glFinish == nullptr)
	{
		return;
	}

	// Typical uniform block payload, written at ring offsets like the real allocator
	constexpr GLsizeiptr kUploadBytes = 256;
	constexpr size_t kRingSlots = 256;
	constexpr size_t kWarmupWrites = 128;
	constexpr size_t kTimedWrites = 2000;

	const GLsizeiptr stride = ((kUploadBytes + uniformBufferOffsetAlignment - 1) / uniformBufferOffsetAlignment) * uniformBufferOffsetAlignment;
	const GLsizeiptr bufferSize = stride * static_cast<GLsizeiptr>(kRingSlots);

	std::vector<unsigned char> src(static_cast<size_t>(kUploadBytes));
	for (size_t i = 0; i < src.size(); ++i)
	{
		src[i] = static_cast<unsigned char>(i * 31u + 7u);
	}

	struct MethodResult
	{
		UniformBlockWriteMethod method = UniformBlockWriteMethod::BufferSubData;
		double totalUs = 0.0;
	};
	std::vector<MethodResult> results;

	// Runs one method: creates its buffer flavor, does warmup + timed writes, cleans up.
	// Returns false if setup failed (result then excluded from the report).
	const auto runMethod = [&](UniformBlockWriteMethod method, MethodResult& out) -> bool
	{
		wzGLClearErrors();
		GLuint buffer = 0;
		glGenBuffers(1, &buffer);
		if (buffer == 0)
		{
			return false;
		}
		glBindBuffer(GL_UNIFORM_BUFFER, buffer);

		void* persistentPtr = nullptr;
		if (method == UniformBlockWriteMethod::PersistentMap)
		{
			if (wz_glBufferStorageUnified == nullptr)
			{
				glBindBuffer(GL_UNIFORM_BUFFER, 0);
				glDeleteBuffers(1, &buffer);
				return false;
			}
			wz_glBufferStorageUnified(GL_UNIFORM_BUFFER, bufferSize, nullptr, WZ_UNIFORM_BLOCK_PERSISTENT_FLAGS);
			if (glGetError() == GL_NO_ERROR)
			{
				persistentPtr = glMapBufferRange(GL_UNIFORM_BUFFER, 0, bufferSize, WZ_UNIFORM_BLOCK_PERSISTENT_FLAGS);
			}
			if (persistentPtr == nullptr)
			{
				glBindBuffer(GL_UNIFORM_BUFFER, 0);
				glDeleteBuffers(1, &buffer);
				wzGLClearErrors();
				return false;
			}
		}
		else
		{
			glBufferData(GL_UNIFORM_BUFFER, bufferSize, nullptr, GL_STREAM_DRAW);
		}
		glBindBuffer(GL_UNIFORM_BUFFER, 0);

		// One write at a ring offset, matching uploadUniformBlock's call pattern for this method
		const auto writeOnce = [&](size_t i)
		{
			const GLintptr offset = static_cast<GLintptr>((i % kRingSlots) * static_cast<size_t>(stride));
			switch (method)
			{
				case UniformBlockWriteMethod::PersistentMap:
					memcpy(static_cast<char*>(persistentPtr) + offset, src.data(), src.size());
					break;
				case UniformBlockWriteMethod::MapRange:
				{
					glBindBuffer(GL_UNIFORM_BUFFER, buffer);
					void* mapped = glMapBufferRange(GL_UNIFORM_BUFFER, offset, kUploadBytes,
						GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT);
					if (mapped != nullptr)
					{
						memcpy(mapped, src.data(), src.size());
						glUnmapBuffer(GL_UNIFORM_BUFFER);
					}
					glBindBuffer(GL_UNIFORM_BUFFER, 0);
					break;
				}
				case UniformBlockWriteMethod::BufferSubData:
					glBindBuffer(GL_UNIFORM_BUFFER, buffer);
					glBufferSubData(GL_UNIFORM_BUFFER, offset, kUploadBytes, src.data());
					glBindBuffer(GL_UNIFORM_BUFFER, 0);
					break;
			}
		};

		for (size_t i = 0; i < kWarmupWrites; ++i)
		{
			writeOnce(i);
		}
		glFinish();

		const auto start = std::chrono::steady_clock::now();
		for (size_t i = 0; i < kTimedWrites; ++i)
		{
			writeOnce(i);
		}
		glFinish();
		const auto end = std::chrono::steady_clock::now();

		if (persistentPtr != nullptr && glUnmapBuffer != nullptr)
		{
			glBindBuffer(GL_UNIFORM_BUFFER, buffer);
			glUnmapBuffer(GL_UNIFORM_BUFFER);
			glBindBuffer(GL_UNIFORM_BUFFER, 0);
		}
		glDeleteBuffers(1, &buffer);
		wzGLClearErrors();

		out.method = method;
		out.totalUs = std::chrono::duration<double, std::micro>(end - start).count();
		return true;
	};

	std::vector<UniformBlockWriteMethod> candidates;
	candidates.push_back(UniformBlockWriteMethod::BufferSubData);
	if ((glMapBufferRange != nullptr) && (glUnmapBuffer != nullptr))
	{
		candidates.push_back(UniformBlockWriteMethod::MapRange);
	}
	if (hasPersistentBufferStorage)
	{
		candidates.push_back(UniformBlockWriteMethod::PersistentMap);
	}

	for (const auto method : candidates)
	{
		MethodResult result;
		if (runMethod(method, result))
		{
			results.push_back(result);
		}
	}

	if (results.empty())
	{
		return;
	}

	debug(LOG_INFO, "UBO write micro-benchmark (%zu x %ld-byte writes at %ld-byte ring offsets):",
		kTimedWrites, static_cast<long>(kUploadBytes), static_cast<long>(stride));
	const MethodResult* fastest = nullptr;
	for (const auto& result : results)
	{
		debug(LOG_INFO, "  * %-28s %9.1f us total, %7.1f ns/write",
			uniformBlockWriteMethodName(result.method), result.totalUs, (result.totalUs * 1000.0) / static_cast<double>(kTimedWrites));
		if (fastest == nullptr || result.totalUs < fastest->totalUs)
		{
			fastest = &result;
		}
	}
	debug(LOG_INFO, "  * fastest: %s (informational only; writes currently use %s)",
		uniformBlockWriteMethodName(fastest->method), uniformBlockWriteMethodName(uniformBlockWriteMethod));
#endif
}

bool gl_context::initInstancedFunctions()
{
#if !defined(WZ_STATIC_GL_BINDINGS)
	wz_dyn_glDrawArraysInstanced = nullptr;
	wz_dyn_glDrawElementsInstanced = nullptr;
	wz_dyn_glVertexAttribDivisor = nullptr;

	if (!gles)
	{
		if (GLAD_GL_VERSION_3_1)
		{
			wz_dyn_glDrawArraysInstanced = glDrawArraysInstanced;
			wz_dyn_glDrawElementsInstanced = glDrawElementsInstanced;
		}
		else if (GLAD_GL_ARB_draw_instanced)
		{
			wz_dyn_glDrawArraysInstanced = glDrawArraysInstancedARB;
			wz_dyn_glDrawElementsInstanced = glDrawElementsInstancedARB;
		}

		if (GLAD_GL_VERSION_3_3)
		{
			wz_dyn_glVertexAttribDivisor = glVertexAttribDivisor;
		}
		else if (GLAD_GL_ARB_instanced_arrays)
		{
			wz_dyn_glVertexAttribDivisor = glVertexAttribDivisorARB;
		}
	}
	else
	{
		if (GLAD_GL_ES_VERSION_3_0)
		{
			wz_dyn_glDrawArraysInstanced = glDrawArraysInstanced;
			wz_dyn_glDrawElementsInstanced = glDrawElementsInstanced;
			wz_dyn_glVertexAttribDivisor = glVertexAttribDivisor;
		}
		else if (GLAD_GL_EXT_instanced_arrays)
		{
			wz_dyn_glDrawArraysInstanced = glDrawArraysInstancedEXT;
			wz_dyn_glDrawElementsInstanced = glDrawElementsInstancedEXT;
			wz_dyn_glVertexAttribDivisor = glVertexAttribDivisorEXT;
		}
		else if (GLAD_GL_ANGLE_instanced_arrays)
		{
			wz_dyn_glDrawArraysInstanced = glDrawArraysInstancedANGLE;
			wz_dyn_glDrawElementsInstanced = glDrawElementsInstancedANGLE;
			wz_dyn_glVertexAttribDivisor = glVertexAttribDivisorANGLE;
		}
	}

	if (!wz_dyn_glDrawArraysInstanced || !wz_dyn_glDrawElementsInstanced || !wz_dyn_glVertexAttribDivisor)
	{
		wz_dyn_glDrawArraysInstanced = nullptr;
		wz_dyn_glDrawElementsInstanced = nullptr;
		wz_dyn_glVertexAttribDivisor = nullptr;
		return false;
	}
#endif
	return true;
}

bool gl_context::initTextureGatherSupport()
{
#if defined(WZ_STATIC_GL_BINDINGS)
	return false;
#else
	if (gles)
	{
		// texture gather is core in GLSL ES 3.10, targeted when the context is OpenGL ES 3.1+
		// (see shader_program_desc::max_es)
		return GLAD_GL_ES_VERSION_3_1;
	}
	// core in GLSL 4.00, otherwise available via the GL_ARB_gpu_shader5 extension
	return GLAD_GL_VERSION_4_0 || GLAD_GL_ARB_gpu_shader5;
#endif
}

// Ask the driver whether a 10 bit scene color target is renderable rather than assuming,
// by building one and checking the framebuffer is complete with it attached.
bool gl_context::initSceneColorFormatSupport(gfx_api::pixel_format format)
{
	wzGLClearErrors();

	GLuint probeTexture = 0;
	glGenTextures(1, &probeTexture);
	glBindTexture(GL_TEXTURE_2D, probeTexture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexImage2D(GL_TEXTURE_2D, 0, to_gl_internalformat(format, gles), 4, 4, 0,
		to_gl_format(format, gles), to_gl_pixel_data_type(format), nullptr);
	bool supported = (glGetError() == GL_NO_ERROR);

	GLuint probeFbo = 0;
	if (supported)
	{
		GLint previousFbo = 0;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
		glGenFramebuffers(1, &probeFbo);
		glBindFramebuffer(GL_FRAMEBUFFER, probeFbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, probeTexture, 0);
		supported = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) && (glGetError() == GL_NO_ERROR);
		glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
	}

	if (probeFbo != 0)
	{
		glDeleteFramebuffers(1, &probeFbo);
	}
	glBindTexture(GL_TEXTURE_2D, 0);
	glDeleteTextures(1, &probeTexture);
	wzGLClearErrors();
	return supported;
}

bool gl_context::floatSceneColorSupported() const
{
	return (floatSceneColorFormat != gfx_api::pixel_format::invalid)
		&& (clampedMultiSampleCount() <= 1 || hasFloatMsaaSupport);
}

// Pick the floating point scene color format, preferring B10G11R11, which is 32 bits per pixel like RGBA8
void gl_context::initFloatSceneColorSupport(GLsizei requestedSamples)
{
	const gfx_api::pixel_format candidates[] = {
		gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32,
		gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT };
	for (auto candidate : candidates)
	{
		if (!initSceneColorFormatSupport(candidate))
		{
			continue;
		}
		const bool msaaOk = (requestedSamples <= 1) || initSceneColorMsaaSupport(candidate, requestedSamples);
		floatSceneColorFormat = candidate;
		hasFloatMsaaSupport = msaaOk;
		if (msaaOk)
		{
			break;
		}
	}
	debug(LOG_INFO, "  * float scene color: %s%s",
		(floatSceneColorFormat != gfx_api::pixel_format::invalid)
			? gfx_api::format_to_str(floatSceneColorFormat) : "unavailable",
		(floatSceneColorFormat != gfx_api::pixel_format::invalid && !hasFloatMsaaSupport)
			? " (not multisampled)" : "");
}

// A format may not support the same MSAA sample counts as RGBA8. Create a test framebuffer at the
// requested count and check that it is complete (the per format query needs newer desktop GL).
bool gl_context::initSceneColorMsaaSupport(gfx_api::pixel_format format, GLsizei samples)
{
	wzGLClearErrors();

	GLint previousFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);

	GLuint probeRenderbuffer = 0;
	glGenRenderbuffers(1, &probeRenderbuffer);
	glBindRenderbuffer(GL_RENDERBUFFER, probeRenderbuffer);
	glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, to_gl_internalformat(format, gles), 4, 4);
	bool supported = (glGetError() == GL_NO_ERROR);
	glBindRenderbuffer(GL_RENDERBUFFER, 0);

	GLuint probeFbo = 0;
	if (supported)
	{
		glGenFramebuffers(1, &probeFbo);
		glBindFramebuffer(GL_FRAMEBUFFER, probeFbo);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, probeRenderbuffer);
		supported = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) && (glGetError() == GL_NO_ERROR);
		glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
	}

	if (probeFbo != 0)
	{
		glDeleteFramebuffers(1, &probeFbo);
	}
	glDeleteRenderbuffers(1, &probeRenderbuffer);
	wzGLClearErrors();
	return supported;
}

bool gl_context::initGpuTimestampSupport()
{
#if !defined(WZ_GL_TIMER_QUERY_SUPPORTED) || defined(WZ_STATIC_GL_BINDINGS)
	return false;
#else
	GLint timestampBits = 0;
	if (gles)
	{
		if (GLAD_GL_EXT_disjoint_timer_query == 0
			|| !glQueryCounterEXT || !glGetQueryObjectui64vEXT || !glGetQueryObjectuivEXT
			|| !glGenQueriesEXT || !glDeleteQueriesEXT || !glGetQueryivEXT)
		{
			return false;
		}
		glGetQueryivEXT(GL_TIMESTAMP_EXT, GL_QUERY_COUNTER_BITS_EXT, &timestampBits);
	}
	else
	{
		if ((!GLAD_GL_VERSION_3_3 && !GLAD_GL_ARB_timer_query)
			|| !glQueryCounter || !glGetQueryObjectui64v || !glGetQueryObjectuiv
			|| !glGenQueries || !glDeleteQueries || !glGetQueryiv)
		{
			return false;
		}
		glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &timestampBits);
	}
	// implementations may accept timestamp queries but report 0 counter bits,
	// in which case every result is meaningless (always zero)
	if (timestampBits <= 0)
	{
		debug(LOG_3D, "GPU timestamp queries unusable (GL_QUERY_COUNTER_BITS is %d)", timestampBits);
		return false;
	}
	return true;
#endif
}

bool gl_context::supportsGpuFrameTiming() const
{
	return hasGpuTimestampSupport;
}

bool gl_context::setGpuFrameTimingEnabled(bool enabled)
{
	if (!hasGpuTimestampSupport)
	{
		_gpuFrameTimingEnabled = false;
		return !enabled;
	}
	if (enabled == _gpuFrameTimingEnabled)
	{
		return true;
	}
	if (enabled)
	{
		createGpuTimingQueries();
	}
	else
	{
		destroyGpuTimingQueries();
	}
	_gpuFrameTimingEnabled = enabled;
	return true;
}

bool gl_context::setGpuPassTimingEnabled(bool enabled)
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (!hasGpuTimestampSupport)
	{
		_gpuPassTimingEnabled = false;
		return !enabled;
	}
	if (enabled == _gpuPassTimingEnabled)
	{
		return true;
	}
	if (enabled)
	{
		for (auto& slot : gpuPassTimingSlots)
		{
			slot = GpuPassTimingSlot();
			slot.queries.assign(2 * GPU_PASS_TIMING_MAX_PASSES, 0);
			if (gles) { glGenQueriesEXT(static_cast<GLsizei>(slot.queries.size()), slot.queries.data()); }
			else { glGenQueries(static_cast<GLsizei>(slot.queries.size()), slot.queries.data()); }
		}
		gpuPassTimingWriteIdx = 0;
		gpuPassTimingReadIdx = 0;
		gpuPassTimingFrameOpen = false;
		_gpuPassTimingEnabled = true;
	}
	else
	{
		destroyGpuPassTimingQueries();
	}
	return true;
#else
	_gpuPassTimingEnabled = false;
	return !enabled;
#endif
}

void gl_context::destroyGpuPassTimingQueries()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	for (auto& slot : gpuPassTimingSlots)
	{
		if (!slot.queries.empty())
		{
			if (gles) { glDeleteQueriesEXT(static_cast<GLsizei>(slot.queries.size()), slot.queries.data()); }
			else { glDeleteQueries(static_cast<GLsizei>(slot.queries.size()), slot.queries.data()); }
		}
		slot = GpuPassTimingSlot();
	}
	gpuPassTimingWriteIdx = 0;
	gpuPassTimingReadIdx = 0;
	gpuPassTimingFrameOpen = false;
#endif
	_gpuPassTimingEnabled = false;
	_lastGpuPassTimings = nullopt;
}

void gl_context::writeGpuTimestamp(GLuint query)
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (gles) { glQueryCounterEXT(query, GL_TIMESTAMP_EXT); }
	else { glQueryCounter(query, GL_TIMESTAMP); }
#else
	(void)query;
#endif
}

void gl_context::pollGpuPassTimings()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	while (gpuPassTimingSlots[gpuPassTimingReadIdx].inFlight)
	{
		auto& slot = gpuPassTimingSlots[gpuPassTimingReadIdx];
		// (queries complete in order: the last end timestamp landing means they all have)
		const GLuint lastQuery = slot.queries[2 * slot.names.size() - 1];
		GLuint resultAvailable = 0;
		if (gles) { glGetQueryObjectuivEXT(lastQuery, GL_QUERY_RESULT_AVAILABLE, &resultAvailable); }
		else { glGetQueryObjectuiv(lastQuery, GL_QUERY_RESULT_AVAILABLE, &resultAvailable); }
		if (!resultAvailable)
		{
			// drop very old measurements so a frame that was never flushed cannot wedge the ring
			if (frameNum > slot.frameNum + 64)
			{
				slot.inFlight = false;
				gpuPassTimingReadIdx = (gpuPassTimingReadIdx + 1) % gpuPassTimingSlots.size();
				continue;
			}
			break;
		}
		bool valid = true;
		if (gles)
		{
			// a disjoint event (ex. a GPU clock change) invalidates any interval spanning it
			GLint disjointOccurred = 0;
			glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjointOccurred);
			valid = !disjointOccurred;
		}
		gfx_api::context::GpuPassTimings timings;
		timings.frameNum = slot.frameNum;
		timings.names = slot.names;
		GLuint64 firstTime = 0;
		for (size_t i = 0; valid && i < slot.names.size(); ++i)
		{
			GLuint64 beginTime = 0;
			GLuint64 endTime = 0;
			if (gles)
			{
				glGetQueryObjectui64vEXT(slot.queries[2 * i], GL_QUERY_RESULT, &beginTime);
				glGetQueryObjectui64vEXT(slot.queries[2 * i + 1], GL_QUERY_RESULT, &endTime);
			}
			else
			{
				glGetQueryObjectui64v(slot.queries[2 * i], GL_QUERY_RESULT, &beginTime);
				glGetQueryObjectui64v(slot.queries[2 * i + 1], GL_QUERY_RESULT, &endTime);
			}
			timings.durationsNs.push_back((endTime >= beginTime) ? static_cast<uint64_t>(endTime - beginTime) : 0u);
			if (i == 0)
			{
				firstTime = beginTime;
			}
			timings.startsNs.push_back((beginTime >= firstTime) ? static_cast<uint64_t>(beginTime - firstTime) : 0u);
		}
		if (valid)
		{
			_lastGpuPassTimings = std::move(timings);
		}
		slot.inFlight = false;
		gpuPassTimingReadIdx = (gpuPassTimingReadIdx + 1) % gpuPassTimingSlots.size();
	}
#endif
}

void gl_context::createGpuTimingQueries()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (gpuTimingQueriesCreated)
	{
		return;
	}
	for (auto& slot : gpuTimingSlots)
	{
		GLuint ids[2] = {0, 0};
		if (gles) { glGenQueriesEXT(2, ids); } else { glGenQueries(2, ids); }
		slot.beginQuery = ids[0];
		slot.endQuery = ids[1];
		slot.inFlight = false;
	}
	gpuTimingWriteIdx = 0;
	gpuTimingReadIdx = 0;
	gpuTimingFrameOpen = false;
	gpuTimingQueriesCreated = true;
#endif
}

void gl_context::destroyGpuTimingQueries()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	if (!gpuTimingQueriesCreated)
	{
		return;
	}
	for (auto& slot : gpuTimingSlots)
	{
		GLuint ids[2] = {slot.beginQuery, slot.endQuery};
		if (gles) { glDeleteQueriesEXT(2, ids); } else { glDeleteQueries(2, ids); }
		slot = GpuTimingSlot();
	}
	gpuTimingFrameOpen = false;
	gpuTimingQueriesCreated = false;
#endif
}

void gl_context::pollGpuFrameTimings()
{
#if defined(WZ_GL_TIMER_QUERY_SUPPORTED) && !defined(WZ_STATIC_GL_BINDINGS)
	while (gpuTimingSlots[gpuTimingReadIdx].inFlight)
	{
		auto& slot = gpuTimingSlots[gpuTimingReadIdx];
		GLuint resultAvailable = 0;
		if (gles) { glGetQueryObjectuivEXT(slot.endQuery, GL_QUERY_RESULT_AVAILABLE, &resultAvailable); }
		else { glGetQueryObjectuiv(slot.endQuery, GL_QUERY_RESULT_AVAILABLE, &resultAvailable); }
		if (!resultAvailable)
		{
			// drop very old measurements so a frame that was never flushed cannot wedge the ring
			if (frameNum > slot.frameNum + 64)
			{
				slot.inFlight = false;
				gpuTimingReadIdx = (gpuTimingReadIdx + 1) % gpuTimingSlots.size();
				continue;
			}
			break;
		}
		GLuint64 beginTime = 0;
		GLuint64 endTime = 0;
		if (gles)
		{
			glGetQueryObjectui64vEXT(slot.beginQuery, GL_QUERY_RESULT, &beginTime);
			glGetQueryObjectui64vEXT(slot.endQuery, GL_QUERY_RESULT, &endTime);
		}
		else
		{
			glGetQueryObjectui64v(slot.beginQuery, GL_QUERY_RESULT, &beginTime);
			glGetQueryObjectui64v(slot.endQuery, GL_QUERY_RESULT, &endTime);
		}
		bool validResult = (endTime >= beginTime);
		if (gles)
		{
			// a disjoint event (ex. a GPU clock change) invalidates any interval spanning it
			GLint disjointOccurred = 0;
			glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjointOccurred);
			if (disjointOccurred)
			{
				validResult = false;
			}
		}
		if (validResult)
		{
			_lastGpuFrameTiming = gfx_api::context::GpuFrameTiming{slot.frameNum, static_cast<uint64_t>(endTime - beginTime)};
		}
		slot.inFlight = false;
		gpuTimingReadIdx = (gpuTimingReadIdx + 1) % gpuTimingSlots.size();
	}
#endif
}

bool gl_context::initTessellationSupport()
{
#if defined(WZ_OS_MAC)
	// Apple's OpenGL tessellation implementation is notoriously problematic
	// macOS gets tessellation via Vulkan (MoltenVK), or falls back
	return false;
#elif defined(WZ_STATIC_GL_BINDINGS)
	return false;
#else
	if (gles)
	{
		// GLES: excluded (ES 3.2 / EXT_tessellation_shader support with the current loader is unverified)
		return false;
	}
	if (!GLAD_GL_VERSION_4_0 && !GLAD_GL_ARB_tessellation_shader)
	{
		return false;
	}
	return glPatchParameteri != nullptr;
#endif
}

bool gl_context::supportsTessellationShaders() const
{
	return hasTessellationSupport;
}

bool gl_context::initCheckBorderClampSupport()
{
	// GL_CLAMP_TO_BORDER is supported on:
	// - OpenGL (any version we support)
	if (!gles)
	{
		return true;
	}
	// - OpenGL ES (3.2+, or with extensions)
	else
	{
#if !defined(WZ_STATIC_GL_BINDINGS) && !defined(__EMSCRIPTEN__)
		return GLAD_GL_ES_VERSION_3_2 || GLAD_GL_EXT_texture_border_clamp || GLAD_GL_OES_texture_border_clamp || GLAD_GL_NV_texture_border_clamp;
#else
		// - WebGL has no support
		return false;
#endif
	}
}

void gl_context::handleWindowSizeChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	markScreenGeometryDirty();

	// Update the viewport to use the new *drawable* size (which may be greater than the new window size
	// if SDL's built-in high-DPI support is enabled and functioning).
	int drawableWidth = 0, drawableHeight = 0;
	backend_impl->getDrawableSize(&drawableWidth, &drawableHeight);
	debug(LOG_WZ, "Logical Size: %d x %d; Drawable Size: %d x %d", screenWidth, screenHeight, drawableWidth, drawableHeight);

	int width = std::max<int>(drawableWidth, 0);
	int height = std::max<int>(drawableHeight, 0);

	glViewport(0, 0, width, height);
	viewportWidth = static_cast<uint32_t>(width);
	viewportHeight = static_cast<uint32_t>(height);
	glCullFace(GL_FRONT);
	//	glEnable(GL_CULL_FACE);

	// Re-create scene FBOs using new size (if drawable size is of reasonable dimensions)
	if (viewportWidth > 0 && viewportHeight > 0)
	{
		uint32_t newSceneFramebufferWidth = scaledSceneDimension(viewportWidth);
		uint32_t newSceneFramebufferHeight = scaledSceneDimension(viewportHeight);

		if (sceneFramebufferWidth != newSceneFramebufferWidth || sceneFramebufferHeight != newSceneFramebufferHeight)
		{
			sceneFramebufferWidth = newSceneFramebufferWidth;
			sceneFramebufferHeight = newSceneFramebufferHeight;
			if (!syncPipelineSurfaces())
			{
				debug(LOG_ERROR, "syncPipelineSurfaces failed after window size change");
			}
		}
	}
	else
	{
		// Some drivers seem to like to occasionally return a drawableSize that has a 0 dimension (ex. when minimized?)
		// In this case, don't bother recreating the scene framebuffer (until it changes to something sensible)
		debug(LOG_INFO, "Delaying scene framebuffer recreation (current Drawable Size: %d x %d)", drawableWidth, drawableHeight);
	}
}

uint32_t gl_context::scaledSceneDimension(uint32_t drawableDimension) const
{
	const uint64_t scaled = static_cast<uint64_t>(drawableDimension) * getSceneRenderScalePercent() / 100u;
	return std::max<uint32_t>(static_cast<uint32_t>(scaled), 2);
}

bool gl_context::setSceneUpscalingMode(gfx_api::context::scene_upscaling_mode mode)
{
	if (mode == getSceneUpscalingMode())
	{
		return true;
	}
	gfx_api::context::setSceneUpscalingMode(mode);
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		// no usable drawable right now, the mode applies when the scene framebuffer is next created
		return true;
	}
	return syncPipelineSurfaces();
}

bool gl_context::setSmaaEnabled(bool enabled)
{
	if (enabled == smaaEnabled())
	{
		return true;
	}
	gfx_api::context::setSmaaEnabled(enabled);
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		// no usable drawable right now, the setting applies when the scene framebuffer is next created
		return true;
	}
	return syncPipelineSurfaces();
}

bool gl_context::setHdrSceneEnabled(bool enabled)
{
	if (enabled == hdrSceneEnabled())
	{
		return true;
	}
	gfx_api::context::setHdrSceneEnabled(enabled);
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		// no usable drawable right now, the setting applies when the scene framebuffer is next created
		return true;
	}
	return syncPipelineSurfaces();
}

bool gl_context::setSceneEffectSurfaces(gfx_api::SceneEffectSurfaces cfg)
{
	cfg = normalizeSceneEffectSurfaces(cfg);
	if (storedSceneEffectSurfaces() == cfg)
	{
		return true;
	}
	storeSceneEffectSurfaces(cfg);
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		return true;
	}
	return syncPipelineSurfaces();
}

bool gl_context::setSceneDynamicResolution(bool enabled)
{
	if (enabled == sceneDynamicResolutionEnabled())
	{
		return true;
	}
	gfx_api::context::setSceneDynamicResolution(enabled);
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		return true;
	}
	return syncPipelineSurfaces();
}

bool gl_context::setSceneRenderScale(uint32_t scalePercent)
{
	const uint32_t oldScalePercent = getSceneRenderScalePercent();
	gfx_api::context::setSceneRenderScale(scalePercent);
	if (getSceneRenderScalePercent() == oldScalePercent)
	{
		return true;
	}
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		// no usable drawable right now, the scale applies when the scene framebuffer is next created
		return true;
	}

	sceneFramebufferWidth = scaledSceneDimension(viewportWidth);
	sceneFramebufferHeight = scaledSceneDimension(viewportHeight);
	if (!syncPipelineSurfaces())
	{
		debug(LOG_ERROR, "Failed to apply scene render scale %" PRIu32 "%% - restoring %" PRIu32 "%%", getSceneRenderScalePercent(), oldScalePercent);
		gfx_api::context::setSceneRenderScale(oldScalePercent);
		sceneFramebufferWidth = scaledSceneDimension(viewportWidth);
		sceneFramebufferHeight = scaledSceneDimension(viewportHeight);
		if (!syncPipelineSurfaces())
		{
			debug(LOG_ERROR, "Failed to restore previous scene surfaces after sync failure");
		}
		return false;
	}
	return true;
}

std::pair<uint32_t, uint32_t> gl_context::getDrawableDimensions()
{
	return {viewportWidth, viewportHeight};
}

bool gl_context::shouldDraw()
{
	return viewportWidth > 0 && viewportHeight > 0;
}

void gl_context::shutdown()
{
	for (auto& allocator : uniformBlockAllocators)
	{
		allocator.destroy();
	}
	uniformBlockAllocators.clear();
#if !defined(WZ_STATIC_GL_BINDINGS)
	if (glDeleteSync != nullptr)
	{
		for (auto& fence : uniformBlockAllocatorFences)
		{
			if (fence != nullptr) { glDeleteSync(fence); }
		}
	}
	uniformBlockAllocatorFences.clear();
#endif

#if !defined(WZ_STATIC_GL_BINDINGS)
	if (glClear)
#endif
	{
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	}

	resetAllPipelineSurfaceSlots();

	if (pDefaultTexture)
	{
		delete pDefaultTexture;
		pDefaultTexture = nullptr;
	}

	if (pDefaultArrayTexture)
	{
		delete pDefaultArrayTexture;
		pDefaultArrayTexture = nullptr;
	}

	if (pDefaultDepthTexture)
	{
		delete pDefaultDepthTexture;
		pDefaultDepthTexture = nullptr;
	}

#if !defined(WZ_STATIC_GL_BINDINGS)
	if (glDeleteBuffers) // glDeleteBuffers might be NULL (if initializing the OpenGL loader library fails)
#endif
	{
		glDeleteBuffers(1, &scratchbuffer);
		scratchbuffer = 0;
	}

#if defined(WZ_GL_TIMER_QUERY_SUPPORTED)
	if (GLAD_GL_ARB_timer_query && glDeleteQueries)
	{
		glDeleteQueries(PERF_COUNT, perfpos);
	}
#endif

	destroyGpuTimingQueries();
	_gpuFrameTimingEnabled = false;
	destroyGpuPassTimingQueries();

#if !defined(__EMSCRIPTEN__)
	if (GLAD_GL_VERSION_3_0) // if context is OpenGL 3.0+
	{
		// Cleanup from very simple VAO code (just bind a single global VAO)
		if (vaoId != 0)
		{
			if (glDeleteVertexArrays != nullptr)
			{
				glDeleteVertexArrays(1, &vaoId);
			}
			vaoId = 0;
		}
	}
#endif

	for (auto& pipelineInfo : createdPipelines)
	{
		if (pipelineInfo.pso)
		{
			delete pipelineInfo.pso;
		}
	}
	createdPipelines.clear();
	for (auto& entry : createdComputePipelines)
	{
		retireComputeProgram(entry.pso);
	}
	createdComputePipelines.clear();

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	if (!debugLiveTextures.empty())
	{
		// Some textures were not properly freed before OpenGL context shutdown
		for (auto texture : debugLiveTextures)
		{
			debug(LOG_ERROR, "Texture resource not cleaned up: %p (name: %s)", (const void*)texture, texture->debugName.c_str());
		}
		ASSERT(debugLiveTextures.empty(), "There are %zu textures that were not cleaned up.", debugLiveTextures.size());
	}
#endif

	glContextAlive = false;
	if (backend_impl)
	{
		backend_impl->destroyGLContext();
	}
}

const size_t& gl_context::current_FrameNum() const
{
	return frameNum;
}

bool gl_context::setSwapIntervalInternal(gfx_api::context::swap_interval_mode mode)
{
	return backend_impl->setSwapInterval(mode);
}

bool gl_context::setSwapInterval(gfx_api::context::swap_interval_mode mode, const SetSwapIntervalCompletionHandler& completionHandler)
{
	auto success = setSwapIntervalInternal(mode);
	if (success && completionHandler)
	{
		completionHandler();
	}
	return success;
}

gfx_api::context::swap_interval_mode gl_context::getSwapInterval() const
{
	return backend_impl->getSwapInterval();
}

bool gl_context::supportsMipLodBias() const
{
#if !defined(__EMSCRIPTEN__)
	if (!gles)
	{
		if (GLAD_GL_VERSION_2_1)
		{
			// glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, ...) should be available in OpenGL 3.0+ (OpenGL 3.3+?)
			// But also can be supported by providing bias to texture() / texture2d() sampling call in shader (so just do that)
			return true;
		}
		return false;
	}
	else
	{
		if (GLAD_GL_ES_VERSION_2_0)
		{
			// Can support on OpenGL ES 2.0+
			// By providing bias to texture() (OpenGL ES 3.0+) or texture2d() (OpenGL ES 2.0) sampling call in shader
			return true;
		}
		return false;
	}
#else
	// Can support on OpenGL ES 2.0+
	// By providing bias to texture() (OpenGL ES 3.0+) or texture2d() (OpenGL ES 2.0) sampling call in shader
	return true;
#endif
}

bool gl_context::supports2DTextureArrays() const
{
	return has2DTextureArraySupport;
}

bool gl_context::supportsIntVertexAttributes() const
{
#if !defined(__EMSCRIPTEN__)
	// glVertexAttribIPointer requires: OpenGL 3.0+ or OpenGL ES 3.0+
	bool hasRequiredVersion = (!gles && GLAD_GL_VERSION_3_0) || (gles && GLAD_GL_ES_VERSION_3_0);
	bool hasRequiredFunction = glVertexAttribIPointer != nullptr;
	return hasRequiredVersion && hasRequiredFunction;
#else
	// Always available in WebGL 2.0
	return true;
#endif
}

size_t gl_context::maxFramesInFlight() const
{
	return 2;
}

gfx_api::lighting_constants gl_context::getShadowConstants()
{
	return shadowConstants;
}

bool gl_context::setShadowConstants(gfx_api::lighting_constants newValues)
{
	if (shadowConstants == newValues)
	{
		return true;
	}

	const gfx_api::lighting_constants previousConstants = shadowConstants;
	shadowConstants = newValues;

	// Must recompile any shaders that used this value
	const auto recompileAffectedPipelines = [this]() {
		bool anyBroken = false;
		for (auto& pipelineInfo : createdPipelines)
		{
			if (pipelineInfo.pso &&
				(pipelineInfo.pso->hasSpecializationConstant_ShadowConstants || pipelineInfo.pso->hasSpecializationConstants_PointLights))
			{
				delete pipelineInfo.pso;
				pipelineInfo.pso = new gl_pipeline_state_object(*this, pipelineInfo.createInfo, shadowConstants);
				anyBroken = anyBroken || pipelineInfo.pso->broken;
			}
		}
		for (auto& entry : createdComputePipelines)
		{
			if (entry.pso == nullptr || entry.createInfo == nullptr)
			{
				continue;
			}
			if (gfx_api::shader_catalog(entry.createInfo->shader_mode).spec_constants == 0)
			{
				continue;
			}
			retireComputeProgram(entry.pso);
			entry.pso = new gl_compute_pipeline_state_object(*this, *entry.createInfo, shadowConstants);
			anyBroken = anyBroken || entry.pso->broken;
		}
		return !anyBroken;
	};

	if (!recompileAffectedPipelines())
	{
		// A program failed to link, most likely the point light arrays overrunning the
		// fragment uniform budget. Put the previous constants back rather than leave the
		// renderer running on broken programs.
		debug(LOG_ERROR, "Failed to compile shaders for the requested lighting constants, reverting");
		shadowConstants = previousConstants;
		if (!recompileAffectedPipelines())
		{
			debug(LOG_FATAL, "Failed to restore the previous lighting constants");
		}
		return false;
	}

	return true;
}

bool gl_context::debugRecompileAllPipelines()
{
	for (auto& pipelineInfo : createdPipelines)
	{
		if (pipelineInfo.pso)
		{
			delete pipelineInfo.pso;
			pipelineInfo.pso = new gl_pipeline_state_object(*this, pipelineInfo.createInfo, shadowConstants);
		}
	}
	for (auto& entry : createdComputePipelines)
	{
		if (entry.pso == nullptr || entry.createInfo == nullptr)
		{
			continue;
		}
		retireComputeProgram(entry.pso);
		entry.pso = new gl_compute_pipeline_state_object(*this, *entry.createInfo, shadowConstants);
	}
	return true;
}

static const char *cbframebuffererror(GLenum err)
{
	switch (err)
	{
		case GL_FRAMEBUFFER_COMPLETE: return "GL_FRAMEBUFFER_COMPLETE";
		case GL_FRAMEBUFFER_UNDEFINED: return "GL_FRAMEBUFFER_UNDEFINED";
		case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT: return "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT";
		case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: return "GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT";
#ifdef GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER
		case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER: return "GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER";
#endif
#ifdef GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER
		case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER: return "GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER";
#endif
		case GL_FRAMEBUFFER_UNSUPPORTED: return "GL_FRAMEBUFFER_UNSUPPORTED";
		case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE: return "GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE";
		case GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS: return "GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS";
		default: return "Other";
	}
}

void gl_context::clearDynamicFBOCache()
{
	_dynamicFBOCache.clear([](uint32_t fboHandle) {
		if (fboHandle == 0)
		{
			return;
		}
		GLuint fbo = fboHandle;
		glDeleteFramebuffers(1, &fbo);
	});
}

void gl_context::PipelineSurfaceAllocator::destroy(gfx_api::PipelineSurfaceId id, gfx_api::abstract_texture* /*texture*/)
{
	ASSERT_OR_RETURN(, id != gfx_api::PipelineSurfaceId::Count, "Invalid pipeline surface id");
	root._surfaceGpu[static_cast<size_t>(id)].texture.reset();
}

bool gl_context::PipelineSurfaceAllocator::create(gfx_api::PipelineSurfaceId id, const gfx_api::ResolvedSurfaceSpec& createSpec,
	gfx_api::abstract_texture*& outTexture)
{
	outTexture = nullptr;
	ASSERT_OR_RETURN(false, id != gfx_api::PipelineSurfaceId::Count, "Invalid pipeline surface id");
	GlSurfaceGpu& gpu = root._surfaceGpu[static_cast<size_t>(id)];

	wzGLClearErrors();

	const GLsizei glSamples = (createSpec.samples > 1) ? static_cast<GLsizei>(createSpec.samples) : 0;

	switch (createSpec.provisionMode)
	{
	case gfx_api::SurfaceProvisionMode::WsiPresentColor:
		gpu.texture = std::make_unique<gl_pipeline_surface_proxy>(GLPipelineSurfaceKind::SwapchainColor);
		break;

	case gfx_api::SurfaceProvisionMode::WsiPresentDepth:
		gpu.texture = std::make_unique<gl_pipeline_surface_proxy>(GLPipelineSurfaceKind::SwapchainDepth);
		break;

	case gfx_api::SurfaceProvisionMode::Allocate:
		switch (createSpec.storageKind)
		{
		case gfx_api::SurfaceStorageKind::StorageColor2D:
		{
			gfx_api::texture* image = root.create_storage_texture(createSpec.width, createSpec.height, createSpec.format, "<storage texture>");
			if (image == nullptr)
			{
				return false;
			}
			gpu.texture.reset(image);
			break;
		}
		case gfx_api::SurfaceStorageKind::SampledColor2D:
		{
			GLenum colorInternalFormat = to_gl_internalformat(createSpec.format, root.gles);
			GLenum colorBaseFormat = to_gl_format(createSpec.format, root.gles);
			GLenum colorType = to_gl_pixel_data_type(createSpec.format);
			switch (createSpec.format)
			{
			case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
				// the RGBA8 formats picked for multisampled buffers at startup
				colorInternalFormat = root.multiSampledBufferInternalFormat;
				colorBaseFormat = root.multiSampledBufferBaseFormat;
				break;
			case gfx_api::pixel_format::FORMAT_RG8_UNORM:
			{
				// compact two channel target, expanded to RGBA8 where RG8 is not renderable
				const bool rg8Supported = root.textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d,
					gfx_api::pixel_format::FORMAT_RG8_UNORM, gfx_api::pixel_format_usage::sampled_image);
				colorInternalFormat = rg8Supported ? GL_RG8 : GL_RGBA8;
				colorBaseFormat = rg8Supported ? GL_RG : GL_RGBA;
				break;
			}
			default:
				break;
			}
			auto* sceneTex = root.create_framebuffer_color_texture(colorInternalFormat, colorBaseFormat, colorType,
				createSpec.width, createSpec.height, "<scene texture>");
			if (!sceneTex)
			{
				debug(LOG_ERROR, "Failed to create scene color texture (%" PRIu32 " x %" PRIu32 ")", createSpec.width, createSpec.height);
				return false;
			}
			// Own immediately so any later ASSERT_GL early-return frees the texture.
			gpu.texture.reset(sceneTex);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			sceneTex->bind();
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			sceneTex->unbind();
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			break;
		}
		case gfx_api::SurfaceStorageKind::MsaaColorAttachment:
		{
			GLenum msaaFormat = GL_RGB8;
			if (createSpec.format == gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32)
			{
				msaaFormat = GL_RGB10_A2;
			}
			else if (createSpec.format == gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)
			{
				msaaFormat = root.multiSampledBufferInternalFormat;
			}
			else if (gfx_api::is_float_format(createSpec.format))
			{
				// HDR scene: OpenGL ES can only resolve to the same format, and 8 bits would lose precision
				msaaFormat = to_gl_internalformat(createSpec.format, root.gles);
			}
			auto msaa = root.create_framebuffer_renderbuffer(msaaFormat, glSamples,
				createSpec.width, createSpec.height, "<scene msaa color>");
			ASSERT_OR_RETURN(false, msaa != nullptr, "Failed to create MSAA color renderbuffer");
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			gpu.texture = std::move(msaa);
			break;
		}
		case gfx_api::SurfaceStorageKind::DepthStencilAttachment:
		{
			GLenum depthInternalFormat = GL_DEPTH24_STENCIL8;
			switch (createSpec.format)
			{
			case gfx_api::pixel_format::FORMAT_D24_UNORM_S8:
				depthInternalFormat = GL_DEPTH24_STENCIL8;
				break;
			case gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT:
				depthInternalFormat = GL_DEPTH32F_STENCIL8;
				break;
			case gfx_api::pixel_format::FORMAT_D32_SFLOAT:
				depthInternalFormat = GL_DEPTH_COMPONENT32F;
				break;
			default:
				debug(LOG_WARNING, "Unsupported depth/stencil format for GL renderbuffer; using DEPTH24_STENCIL8");
				depthInternalFormat = GL_DEPTH24_STENCIL8;
				break;
			}
			auto depthRb = root.create_framebuffer_renderbuffer(depthInternalFormat, glSamples,
				createSpec.width, createSpec.height, "<scene depth stencil>");
			ASSERT_OR_RETURN(false, depthRb != nullptr, "Failed to create depth/stencil renderbuffer");
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			gpu.texture = std::move(depthRb);
			break;
		}
		case gfx_api::SurfaceStorageKind::SampledDepthArray:
		{
#if !defined(__EMSCRIPTEN__)
			if (createSpec.arrayLayers > 1)
			{
				if ((!root.gles && !GLAD_GL_VERSION_3_0) || (root.gles && !GLAD_GL_ES_VERSION_3_0))
				{
					// glFramebufferTextureLayer requires OpenGL 3.0+ / ES 3.0+
					debug(LOG_ERROR, "Cannot create depth texture array - requires OpenGL 3.0+ / OpenGL ES 3.0+ - this will fail");
				}
			}
#endif
			auto* depthMap = root.create_depthmap_texture(createSpec.arrayLayers, createSpec.width, createSpec.height, "<depth map>");
			if (!depthMap)
			{
				debug(LOG_ERROR, "Failed to create depth texture");
				return false;
			}
			GLenum target = depthMap->target();
			depthMap->bind();
			glTexParameteri(target, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
			glTexParameteri(target, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
			depthMap->unbind();
			gpu.texture.reset(depthMap);
			break;
		}
		case gfx_api::SurfaceStorageKind::SampledDepth2D:
		{
			GLenum depthInternalFormat = GL_DEPTH_COMPONENT32F;
			GLenum depthBaseFormat = GL_DEPTH_COMPONENT;
			GLenum depthType = GL_FLOAT;
			switch (createSpec.format)
			{
			case gfx_api::pixel_format::FORMAT_D24_UNORM_S8:
				depthInternalFormat = GL_DEPTH24_STENCIL8;
				depthBaseFormat = GL_DEPTH_STENCIL;
				depthType = GL_UNSIGNED_INT_24_8;
				break;
			case gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT:
				depthInternalFormat = GL_DEPTH32F_STENCIL8;
				depthBaseFormat = GL_DEPTH_STENCIL;
				depthType = GL_FLOAT_32_UNSIGNED_INT_24_8_REV;
				break;
			case gfx_api::pixel_format::FORMAT_D32_SFLOAT:
				depthInternalFormat = GL_DEPTH_COMPONENT32F;
				depthBaseFormat = GL_DEPTH_COMPONENT;
				depthType = GL_FLOAT;
				break;
			default:
				debug(LOG_WARNING, "Unsupported sampled depth format for GL texture; using DEPTH_COMPONENT32F");
				depthInternalFormat = GL_DEPTH_COMPONENT32F;
				depthBaseFormat = GL_DEPTH_COMPONENT;
				depthType = GL_FLOAT;
				break;
			}
			auto* depthTex = root.create_gpurendered_texture(depthInternalFormat, depthBaseFormat, depthType,
				createSpec.width, createSpec.height, "<scene prepass depth>");
			if (!depthTex)
			{
				debug(LOG_ERROR, "Failed to create sampled depth texture (%" PRIu32 " x %" PRIu32 ")", createSpec.width, createSpec.height);
				return false;
			}
			gpu.texture.reset(depthTex);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			depthTex->bind();
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			depthTex->unbind();
			ASSERT_GL_NOERRORS_OR_RETURN(false);
			break;
		}
		case gfx_api::SurfaceStorageKind::None:
			debug(LOG_ERROR, "Allocate surface %u has storageKind None", static_cast<unsigned>(id));
			return false;
		}
		break;
	}

	outTexture = gpu.texture.get();
	return outTexture != nullptr;
}

void gl_context::PipelineSurfaceAllocator::prepareForSurfaceDestroy()
{
	root.clearDynamicFBOCache();
}

void gl_context::PipelineSurfaceAllocator::onChanged()
{
	root.clearDynamicFBOCache();
	root.bumpRenderGraphEpoch();
}

void gl_context::resetAllPipelineSurfaceSlots()
{
	PipelineSurfaceAllocator alloc(*this);
	_pipelineSurfaces.resetAll(alloc);
}

void gl_context::purgeFrameResources()
{
	_dynamicFBOCache.purgeUnused([](uint32_t fboHandle) {
		if (fboHandle == 0)
		{
			return;
		}
		GLuint fbo = fboHandle;
		glDeleteFramebuffers(1, &fbo);
	});
}

optional<std::pair<uint32_t, uint32_t>> gl_context::getRenderTargetDimensions(gfx_api::abstract_texture* texture)
{
	if (texture == nullptr)
	{
		return nullopt;
	}
	if (auto* gpuTexture = dynamic_cast<gl_gpurendered_texture*>(texture))
	{
		if (gpuTexture->tex_width > 0 && gpuTexture->tex_height > 0)
		{
			return std::make_pair(gpuTexture->tex_width, gpuTexture->tex_height);
		}
	}
	if (auto* renderbuffer = dynamic_cast<gl_gpurendered_renderbuffer*>(texture))
	{
		if (renderbuffer->_width > 0 && renderbuffer->_height > 0)
		{
			return std::make_pair(renderbuffer->_width, renderbuffer->_height);
		}
	}
	if (dynamic_cast<gl_pipeline_surface_proxy*>(texture) != nullptr)
	{
		if (viewportWidth > 0 && viewportHeight > 0)
		{
			return std::make_pair(viewportWidth, viewportHeight);
		}
	}
	if (texture == getPipelineSurface(gfx_api::PipelineSurfaceId::SceneColor)
		&& sceneFramebufferWidth > 0 && sceneFramebufferHeight > 0)
	{
		return std::make_pair(sceneFramebufferWidth, sceneFramebufferHeight);
	}
	return nullopt;
}

#if defined(__EMSCRIPTEN__)

static std::vector<std::string> getEmscriptenSupportedGLExtensions()
{
	// Use the GL_NUM_EXTENSIONS / GL_EXTENSIONS implementation to get the list of extensions that *Emscripten* natively supports
	// This may be a subset of all the extensions that the browser supports
	// (WebGL extensions must be enabled to be available)
	auto extensions = wzGLGetStringi_GL_EXTENSIONS_Impl();

	// Remove the "GL_" prefix that Emscripten may add
	const std::string GL_prefix = "GL_";
	for (auto& extensionStr : extensions)
	{
		if (extensionStr.rfind(GL_prefix, 0) == 0)
		{
			extensionStr = extensionStr.substr(GL_prefix.length());
		}
	}

	return extensions;
}

static bool initWebGLExtensions()
{
	// Get list of _supported_ WebGL extensions (which may be a superset of the Emscripten-default-enabled ones)
	std::unordered_set<std::string> supportedWebGLExtensions;
	char* spaceSeparatedExtensions = emscripten_webgl_get_supported_extensions();
	if (!spaceSeparatedExtensions)
	{
		return false;
	}

	debug(LOG_INFO, "Supported WebGL extensions: %s", spaceSeparatedExtensions);

	std::vector<std::string> strings;
	std::istringstream str_stream(spaceSeparatedExtensions);
	std::string s;
	while (getline(str_stream, s, ' ')) {
		supportedWebGLExtensions.insert(s);
	}

	free(spaceSeparatedExtensions);

	// Get the list of Emscripten-enabled / default-supported WebGL extensions
	auto glExtensionsResult = getEmscriptenSupportedGLExtensions();
	std::unordered_set<std::string> emscriptenSupportedExtensionsList(glExtensionsResult.begin(), glExtensionsResult.end());

	// Enable WebGL extensions
	// NOTE: It is possible to compile for Emscripten without auto-enabling of the default set of extensions
	// So we *MUST* always call emscripten_webgl_enable_extension() for each desired extension
	enabledWebGLExtensions.clear();
	auto ctx = emscripten_webgl_get_current_context();
	auto tryEnableWebGLExtension = [&](const char* extensionName, bool bypassEmscriptenSupportedCheck = false) {
		if (supportedWebGLExtensions.count(extensionName) == 0)
		{
			debug(LOG_3D, "Extension not available: %s", extensionName);
			return;
		}
		if (!bypassEmscriptenSupportedCheck && emscriptenSupportedExtensionsList.count(extensionName) == 0)
		{
			debug(LOG_3D, "Skipping due to lack of Emscripten-advertised support: %s", extensionName);
			return;
		}
		if (!emscripten_webgl_enable_extension(ctx, extensionName))
		{
			debug(LOG_3D, "Failed to enable extension: %s", extensionName);
			return;
		}

		debug(LOG_3D, "Enabled extension: %s", extensionName);
		enabledWebGLExtensions.insert(extensionName);
	};

	// NOTE: WebGL 2 includes some features by default (that used to be in extensions)
	// See: https://webgl2fundamentals.org/webgl/lessons/webgl1-to-webgl2.html#features-you-can-take-for-granted

	// general
	tryEnableWebGLExtension("EXT_color_buffer_half_float");
	tryEnableWebGLExtension("EXT_color_buffer_float");
	tryEnableWebGLExtension("EXT_float_blend");
	tryEnableWebGLExtension("EXT_texture_filter_anisotropic", true);
	tryEnableWebGLExtension("OES_texture_float_linear");
	tryEnableWebGLExtension("WEBGL_blend_func_extended");

	// compressed texture format extensions
	tryEnableWebGLExtension("WEBGL_compressed_texture_s3tc", true);
	tryEnableWebGLExtension("WEBGL_compressed_texture_s3tc_srgb", true);
	tryEnableWebGLExtension("EXT_texture_compression_rgtc", true);
	tryEnableWebGLExtension("EXT_texture_compression_bptc", true);
	tryEnableWebGLExtension("WEBGL_compressed_texture_etc", true);
	tryEnableWebGLExtension("WEBGL_compressed_texture_astc", true);

	return true;
}
#endif
