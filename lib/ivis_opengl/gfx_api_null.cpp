/*
	This file is part of Warzone 2100.
	Copyright (C) 2017-2020  Warzone 2100 Project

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
#include "gfx_api_null.h"
#include "lib/exceptionhandler/dumpinfo.h"

// MARK: null_texture

null_texture::null_texture()
{
	// no-op
}

null_texture::~null_texture()
{
	// no-op
}

void null_texture::bind()
{
	// no-op
}

bool null_texture::upload(const size_t& mip_level, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);
	// no-op
	return true;
}

bool null_texture::upload_sub(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);
	// no-op
	return true;
}

unsigned null_texture::id()
{
	return 0;
}

gfx_api::texture2dDimensions null_texture::get_dimensions() const
{
	return {tex_width, tex_height};
}

size_t null_texture::backend_internal_value() const
{
	return 0;
}

// MARK: null_texture_array

null_texture_array::null_texture_array()
{
	// no-op
}

null_texture_array::~null_texture_array()
{
	// no-op
}

void null_texture_array::bind()
{
	// no-op
}

bool null_texture_array::upload_layer(const size_t& layer, const size_t& mip_level, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);
	// no-op
	return true;
}

unsigned null_texture_array::id()
{
	return 0;
}

size_t null_texture_array::backend_internal_value() const
{
	return 0;
}

// MARK: null_buffer

null_buffer::null_buffer(const gfx_api::buffer::usage& usage, const gfx_api::context::buffer_storage_hint& hint)
: usage(usage)
, hint(hint)
{
	// no-op
}

null_buffer::~null_buffer()
{
	// no-op
}

void null_buffer::bind()
{
	// no-op
}

void null_buffer::upload(const size_t & size, const void * data)
{
	size_t current_FrameNum = gfx_api::context::get().current_FrameNum();
#if defined(DEBUG)
	ASSERT(lastUploaded_FrameNum != current_FrameNum, "Attempt to upload to buffer more than once per frame");
#endif
	lastUploaded_FrameNum = current_FrameNum;

	ASSERT(size > 0, "Attempt to upload buffer of size 0");
	buffer_size = size;
	// no-op
}

void null_buffer::update(const size_t & start, const size_t & size, const void * data, const update_flag flag)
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
	// no-op
}

size_t null_buffer::current_buffer_size()
{
	return buffer_size;
}

// MARK: null_pipeline_state_object

null_pipeline_state_object::null_pipeline_state_object(const gfx_api::state_description& _desc, const std::vector<gfx_api::vertex_buffer>& _vertex_buffer_desc)
: desc(_desc), vertex_buffer_desc(_vertex_buffer_desc)
{
	// no-op
}

// MARK: null_context

null_context::~null_context()
{
	// nothing - any cleanup should occur in null_context::shutdown()
}

gfx_api::texture* null_context::create_texture(const size_t& mipmap_count, const size_t & width, const size_t & height, const gfx_api::pixel_format & internal_format, const std::string& filename)
{
	auto* new_texture = new null_texture();
	new_texture->internal_format = internal_format;
	new_texture->tex_width = width;
	new_texture->tex_height = height;
	return new_texture;
}

gfx_api::texture_array* null_context::create_texture_array(const size_t& mipmap_count, const size_t& layer_count, const size_t& width, const size_t& height, const gfx_api::pixel_format& internal_format, const std::string& filename)
{
	ASSERT(mipmap_count > 0, "mipmap_count must be > 0");
	auto* new_texture = new null_texture_array();
	new_texture->internal_format = internal_format;
	return new_texture;
}

gfx_api::buffer * null_context::create_buffer_object(const gfx_api::buffer::usage &usage, const buffer_storage_hint& hint /*= buffer_storage_hint::static_draw*/, const std::string& debugName /*= ""*/)
{
	return new null_buffer(usage, hint);
}

gfx_api::pipeline_state_object * null_context::build_pipeline(gfx_api::pipeline_state_object *existing_pso, const gfx_api::pipeline_create_info& createInfo)
{
	return new null_pipeline_state_object(createInfo.state_desc, createInfo.attribute_descriptions);
}

struct null_compute_pipeline_state_object final : public gfx_api::compute_pipeline_state_object
{
	void bind_sampled_textures(const std::vector<gfx_api::texture_input>&, const std::vector<gfx_api::abstract_texture*>&) override {}
	void bind_storage_images(const std::vector<gfx_api::storage_image_input>&, const std::vector<gfx_api::abstract_texture*>&) override {}
	void bind_storage_buffers(const std::vector<gfx_api::storage_buffer_input>&, const std::vector<gfx_api::buffer*>&) override {}
};

gfx_api::pipeline_state_object* null_context::build_compute_pipeline(gfx_api::pipeline_state_object*, const gfx_api::compute_pipeline_create_info&)
{
	auto* pso = new null_compute_pipeline_state_object();
	pso->broken = false;
	return pso;
}

void null_context::bind_compute_pipeline(gfx_api::pipeline_state_object*)
{
}

void null_context::dispatch_compute(uint32_t, uint32_t, uint32_t)
{
}

gfx_api::texture* null_context::create_storage_texture(size_t width, size_t height, gfx_api::pixel_format format, const std::string&)
{
	auto* new_texture = new null_texture();
	new_texture->internal_format = format;
	new_texture->tex_width = width;
	new_texture->tex_height = height;
	return new_texture;
}

void null_context::bind_pipeline(gfx_api::pipeline_state_object* pso, bool notextures)
{
	ASSERT(!isComputePassActive(), "graphics pipeline bind inside a compute pass");
	null_pipeline_state_object* new_program = static_cast<null_pipeline_state_object*>(pso);
	if (current_program != new_program)
	{
		current_program = new_program;
	}
}

void null_context::bind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	for (size_t i = 0, e = vertex_buffers_offset.size(); i < e && (first + i) < current_program->vertex_buffer_desc.size(); ++i)
	{
		auto* buffer = static_cast<null_buffer*>(std::get<0>(vertex_buffers_offset[i]));
		if (buffer == nullptr)
		{
			continue;
		}
		ASSERT(buffer->usage == gfx_api::buffer::usage::vertex_buffer, "bind_vertex_buffers called with non-vertex-buffer");
		// no-op
	}
}

void null_context::unbind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	// no-op
}

void null_context::disable_all_vertex_buffers()
{
	// no-op
}

void null_context::bind_streamed_vertex_buffers(const void* data, const std::size_t size)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	ASSERT(size > 0, "bind_streamed_vertex_buffers called with size 0");
	// no-op
}

void null_context::bind_index_buffer(gfx_api::buffer& _buffer, const gfx_api::index_type&)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	auto& buffer = static_cast<null_buffer&>(_buffer);
	ASSERT(buffer.usage == gfx_api::buffer::usage::index_buffer, "Passed gfx_api::buffer is not an index buffer");
	// no-op
}

void null_context::unbind_index_buffer(gfx_api::buffer&)
{
	// no-op
}

void null_context::bind_textures(const std::vector<gfx_api::texture_input>& texture_descriptions, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	ASSERT(textures.size() <= texture_descriptions.size(), "Received more textures than expected");
	// no-op
}

void null_context::set_constants(const void* buffer, const size_t& size)
{
	if (isComputePassActive())
	{
		return;
	}
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	// no-op
}

void null_context::set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks)
{
	if (isComputePassActive())
	{
		return;
	}
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	// no-op
}

gfx_api::frame_uniform_allocation null_context::upload_frame_uniform_raw(const void* data, size_t size)
{
	// Nothing is uploaded, but the reference still has to pass the checks its consumers make
	gfx_api::frame_uniform_allocation result;
	result.handle = 1;
	result.size = static_cast<uint32_t>(size);
	result.generation = frameUniformGeneration();
	return result;
}

void null_context::set_frame_uniform_at(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type)
{
	if (isComputePassActive())
	{
		return;
	}
	ASSERT_OR_RETURN(, current_program != nullptr, "current_program == NULL");
	// no-op
}

void null_context::draw(const size_t& offset, const size_t &count, const gfx_api::primitive_type &primitive)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	// no-op
}

void null_context::draw_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, std::size_t instance_count)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	// no-op
}

void null_context::draw_elements(const size_t& offset, const size_t &count, const gfx_api::primitive_type &primitive, const gfx_api::index_type& index)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	// no-op
}

void null_context::draw_elements_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, const gfx_api::index_type& index, std::size_t instance_count)
{
	ASSERT(!isComputePassActive(), "draw inside a compute pass");
	// no-op
}

void null_context::set_polygon_offset(const float& factor, const float& units)
{
	// no-op
}

void null_context::set_depth_range(const float& min, const float& max)
{
	// no-op
}

int32_t null_context::get_context_value(const context_value property)
{
	// provide some fake, large-enough values to avoid issues
	switch(property)
	{
		case gfx_api::context::context_value::MAX_TEXTURE_SIZE:
			return 4096;
		case gfx_api::context::context_value::MAX_SAMPLES:
			return 0;
		case gfx_api::context::context_value::MAX_ARRAY_TEXTURE_LAYERS:
			return 2048;
		case gfx_api::context::context_value::MAX_VERTEX_ATTRIBS:
			return 16;
		case gfx_api::context::context_value::MAX_VERTEX_OUTPUT_COMPONENTS:
			return 64;
		case gfx_api::context::context_value::MAX_TESS_GEN_LEVEL:
			return 0; // no tessellation support
	}
	debug(LOG_FATAL, "Unsupported property");
	return 0;
}

uint64_t null_context::get_estimated_vram_mb(bool dedicatedOnly)
{
	return 0;
}

// MARK: null_context - debug

void null_context::debugStringMarker(const char *str)
{
	// no-op
}

void null_context::debugSceneBegin(const char *descr)
{
	// no-op
}

void null_context::debugSceneEnd(const char *descr)
{
	// no-op
}

bool null_context::debugPerfAvailable()
{
	return false;
}

bool null_context::debugPerfStart(size_t sample)
{
	return false;
}

void null_context::debugPerfStop()
{
	// no-op
}

void null_context::debugPerfBegin(PERF_POINT pp, const char *descr)
{
	// no-op
}

void null_context::debugPerfEnd(PERF_POINT pp)
{
	// no-op
}

uint64_t null_context::debugGetPerfValue(PERF_POINT pp)
{
	return 0;
}

std::map<std::string, std::string> null_context::getBackendGameInfo()
{
	std::map<std::string, std::string> backendGameInfo;
	backendGameInfo["null_gfx_backend"] = "true";
	return backendGameInfo;
}

const std::string& null_context::getFormattedRendererInfoString() const
{
	return formattedRendererInfoString;
}

gfx_api::BackendInfoForDisplay null_context::getBackendInfoForDisplay()
{
	gfx_api::BackendInfoForDisplay info;
	info.backend = "Null";
	info.version = "";
	info.renderer = "";
	info.estimatedVRAMinMiB = get_estimated_vram_mb(false);
	return info;
}

bool null_context::getScreenshot(std::function<void (std::unique_ptr<CapturedFrame>)> callback)
{
	return false;
}

bool null_context::_initialize(const gfx_api::backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode mode, optional<float> mipLodBias, uint32_t depthMapResolution)
{
	// obtain backend_Null_Impl from impl
	backend_impl = impl.createNullBackendImpl();
	if (!backend_impl)
	{
		debug(LOG_ERROR, "Failed to get Null / headless backend implementation");
		return false;
	}

	if (!setSwapIntervalInternal(mode))
	{
		// default to vsync on
		debug(LOG_3D, "Failed to set swap interval: %d; defaulting to vsync on", to_int(mode));
		setSwapIntervalInternal(gfx_api::context::swap_interval_mode::vsync);
	}

	return true;
}

void null_context::warmCompiledRenderGraph(std::vector<gfx_api::RenderPassDesc>& /*passes*/,
	gfx_api::PassGraphCompileResult& /*compileResult*/)
{
}

void null_context::beginPass(const gfx_api::RenderPassDesc& pass, const gfx_api::CompiledPass* /*compiledPass*/)
{
	if (pass.kind == gfx_api::PassKind::Compute)
	{
		setComputePassActive(true);
		_activePassDesc = &pass;
	}
	else
	{
		setComputePassActive(false);
		_activePassDesc = nullptr;
	}
}

void null_context::endPass(const gfx_api::CompiledPass* /*compiledPass*/)
{
	setComputePassActive(false);
	_activePassDesc = nullptr;
}

void null_context::beginScreenFrame()
{
	purgeFrameResources();
	advanceFrameUniformGeneration();
}

bool null_context::ensurePipelineSurfaces(const gfx_api::ResolvedSurfaceTable& /*specs*/)
{
	return true;
}

void null_context::finishScreenFrame()
{
	// Backend is expected to handle throttling / sleeping, also for a frame that drew nothing
	// (headless, nothing is drawn: without it, the main loop would never sleep)
	backend_impl->swapWindow();
	current_program = nullptr;

	frameNum = std::max<size_t>(frameNum + 1, 1);
	purgeFrameResources();
}

void null_context::purgeFrameResources()
{
}

void null_context::handleWindowSizeChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	markScreenGeometryDirty();
}

std::pair<uint32_t, uint32_t> null_context::getDrawableDimensions()
{
	return {0,0};
}

bool null_context::shouldDraw()
{
	return false;
}

void null_context::shutdown()
{
	// no-op
}

const size_t& null_context::current_FrameNum() const
{
	return frameNum;
}

bool null_context::setSwapIntervalInternal(gfx_api::context::swap_interval_mode mode)
{
	return backend_impl->setSwapInterval(mode);
}

bool null_context::setSwapInterval(gfx_api::context::swap_interval_mode mode, const SetSwapIntervalCompletionHandler& completionHandler)
{
	auto success = setSwapIntervalInternal(mode);
	if (success && completionHandler)
	{
		completionHandler();
	}
	return success;
}

gfx_api::context::swap_interval_mode null_context::getSwapInterval() const
{
	return backend_impl->getSwapInterval();
}

bool null_context::textureFormatIsSupported(gfx_api::pixel_format_target target, gfx_api::pixel_format format, gfx_api::pixel_format_usage::flags usage)
{
	// Report the compressed formats as unsupported, so the texture loaders don't transcode every texture on the CPU for a backend that discards it.
	if ((format >= gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM && format <= gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM)
	    || (format >= gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB && format <= gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB))
	{
		return false;
	}
	return true;
}

bool null_context::supportsMipLodBias() const
{
	return true;
}

bool null_context::supports2DTextureArrays() const
{
	return true;
}

bool null_context::supportsIntVertexAttributes() const
{
	return true;
}

size_t null_context::maxFramesInFlight() const
{
	return 1;
}

gfx_api::lighting_constants null_context::getShadowConstants()
{
	return gfx_api::lighting_constants();
}

bool null_context::setShadowConstants(gfx_api::lighting_constants newValues)
{
	return true;
}

bool null_context::debugRecompileAllPipelines()
{
	return true;
}

bool null_context::supportsInstancedRendering()
{
	return false;
}
