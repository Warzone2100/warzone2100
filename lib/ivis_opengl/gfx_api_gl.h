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

#pragma once

#include "gfx_api.h"
#include "gfx_api_frame_resource_cache.h"
#include "render_graph/pass_resolve.h"
#include "render_graph/pipeline_surfaces.h"
#include "render_graph/render_pass.h"

#if defined(__EMSCRIPTEN__)
# define WZ_STATIC_GL_BINDINGS
#endif

#if !defined(__EMSCRIPTEN__) || !defined(WZ_STATIC_GL_BINDINGS)
#include <glad/glad.h>
#else
// Emscripten uses static linking for performance
#include <GLES3/gl3.h>
typedef void* (* GLADloadproc)(const char *name);
#endif
#include <algorithm>
#include <cmath>
#include <functional>
#include <typeindex>
#include <array>

namespace gfx_api
{
	class backend_OpenGL_Impl
	{
	public:
		backend_OpenGL_Impl() {};
		virtual ~backend_OpenGL_Impl() {};

		virtual GLADloadproc getGLGetProcAddress() = 0;

		// Creates an OpenGL context (double-buffered)
		virtual bool createGLContext() = 0;

		virtual bool destroyGLContext() = 0;

		virtual void swapWindow() = 0;

		// Use this function to get the size of a window's underlying drawable in pixels (for use with glViewport).
		virtual void getDrawableSize(int* w, int* h) = 0;

		virtual bool isOpenGLES() const = 0;

		virtual bool setSwapInterval(gfx_api::context::swap_interval_mode mode) = 0;
		virtual gfx_api::context::swap_interval_mode getSwapInterval() const = 0;
	};
}

struct gl_texture final : public gfx_api::texture
{
private:
	friend struct gl_context;
	GLuint _id;
	size_t mip_count = 0;
	gfx_api::pixel_format internal_format = gfx_api::pixel_format::invalid;
	bool gles = false;
	size_t tex_width = 0;
	size_t tex_height = 0;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	std::string debugName;
#endif

	friend struct gl_compute_pipeline_state_object;
	gl_texture();
	virtual ~gl_texture();
public:
	virtual void bind() override;
	virtual size_t backend_internal_value() const override;
	void unbind();
	virtual bool upload(const size_t& mip_level, const iV_BaseImage& image) override;
	virtual bool upload_sub(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image) override;
	virtual unsigned id() override;
	virtual gfx_api::texture2dDimensions get_dimensions() const override;
private:
	bool upload_internal(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image);
};

struct texture_array_mip_level_buffer; // forward-declare

struct gl_texture_array final : public gfx_api::texture_array
{
private:
	friend struct gl_context;
	GLuint _id;
	size_t mip_count = 0;
	size_t layer_count = 0;
	gfx_api::pixel_format internal_format = gfx_api::pixel_format::invalid;
	bool gles = false;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	std::string debugName;
#endif
	texture_array_mip_level_buffer *pInternalBuffer = nullptr;

	friend struct gl_compute_pipeline_state_object;
	gl_texture_array();
	virtual ~gl_texture_array();
public:
	virtual void bind() override;
	virtual size_t backend_internal_value() const override;
	void unbind();
	virtual void flush() override;
	virtual bool upload_layer(const size_t& layer, const size_t& mip_level, const iV_BaseImage& image) override;
	virtual unsigned id() override;
private:
	bool upload_internal(const size_t& layer, const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image);
};

struct gl_gpurendered_texture final : public gfx_api::abstract_texture
{
private:
	friend struct gl_context;
	GLuint _id;
	bool gles = false;
	bool _isArray = false;
	bool _isDepthFormat = false;
	uint32_t tex_width = 0;
	uint32_t tex_height = 0;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	std::string debugName;
#endif

	gl_gpurendered_texture();
	virtual ~gl_gpurendered_texture();
public:
	virtual void bind() override;
	virtual bool isArray() const override { return _isArray; }
	virtual bool isDepthFormat() const override { return _isDepthFormat; }
	virtual size_t backend_internal_value() const override;
	GLenum target() const;
	unsigned id() const;
	void unbind();
};

struct gl_gpurendered_renderbuffer final : public gfx_api::abstract_texture
{
	friend struct gl_context;
	GLuint _id = 0;
	GLsizei _samples = 0;
	uint32_t _width = 0;
	uint32_t _height = 0;
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	std::string debugName;
#endif

	gl_gpurendered_renderbuffer() = default;
	~gl_gpurendered_renderbuffer() override;
public:
	virtual void bind() override;
	virtual bool isArray() const override { return false; }
	virtual size_t backend_internal_value() const override;
	GLuint id() const { return _id; }
	GLsizei samples() const { return _samples; }
	bool isMultisampled() const { return _samples > 1; }
};

enum class GLPipelineSurfaceKind : size_t
{
	SwapchainColor = 200,
	SwapchainDepth = 201,
};

/// Sentinel pipeline surface for the default framebuffer (no GL texture object).
struct gl_pipeline_surface_proxy final : public gfx_api::abstract_texture
{
	GLPipelineSurfaceKind kind = GLPipelineSurfaceKind::SwapchainColor;

	explicit gl_pipeline_surface_proxy(GLPipelineSurfaceKind surfaceKind);
	~gl_pipeline_surface_proxy() override;
	void bind() override;
	bool isArray() const override { return false; }
	size_t backend_internal_value() const override;
};

struct gl_context;

/// Backend-owned GPU objects for one pipeline surface (store holds non-owning texture*).
struct GlSurfaceGpu
{
	std::unique_ptr<gfx_api::abstract_texture> texture;
};

struct gl_buffer final : public gfx_api::buffer
{
	gfx_api::buffer::usage usage;
	gfx_api::context::buffer_storage_hint hint;
	GLuint buffer = 0;
	size_t buffer_size = 0;
	size_t lastUploaded_FrameNum = 0;

public:
	gl_buffer(const gfx_api::buffer::usage& usage, const gfx_api::context::buffer_storage_hint& hint);
	virtual ~gl_buffer() override;

	void bind() override;
	void unbind();
	virtual void upload(const size_t & size, const void * data) override;
	virtual void update(const size_t & start, const size_t & size, const void * data, const update_flag flag = update_flag::none) override;
	virtual size_t current_buffer_size() override;
};

struct gl_pipeline_id final : public gfx_api::pipeline_state_object
{
public:
	size_t psoID = 0;
public:
	gl_pipeline_id(size_t psoID, bool _isbroken) : psoID(psoID)
	{
		broken = _isbroken;
	}
	~gl_pipeline_id() {}
};

struct gl_context;


/// Linear allocator over a chain of uniform buffer objects (like the Vulkan backend's BlockBufferAllocator).
///
/// Callers must rotate between one allocator per frame in flight, so the blocks being written were last read by the GPU enough frames ago.
/// (Nothing else should write to its buffers, since multiple programs may share one buffer object.)
///
/// When initialized with `persistentMapped_ = true` (requires `ARB_buffer_storage` or `EXT_buffer_storage`),
/// each block is immutable storage kept persistently mapped (write-only, coherent) for its whole lifetime, and allocations carry a direct
/// write pointer - so filling a range is a plain memcpy with no map/unmap or glBufferSubData per write.
/// CPU-side access to that pointer must stay write-only and forward-moving: the mapping may be write-combined memory on some drivers,
/// where reads (including compiler-generated read-modify-write) are extremely slow.
struct gl_uniform_block_allocator
{
public:
	struct Allocation
	{
		GLuint buffer = 0;
		GLintptr offset = 0;
		// Direct write pointer for this range when the block is persistently mapped, nullptr otherwise.
		// WRITE-ONLY - *never* read through it.
		void* mappedWrite = nullptr;
		bool valid() const { return buffer != 0; }
	};

	void init(GLint offsetAlignment, GLsizeiptr minimumBlockSize_, bool persistentMapped_ = false);
	bool persistentMapped() const { return persistentMappedMode; }
	// Reserve an aligned range (growing the chain if the current block is full)
	Allocation alloc(GLsizeiptr amount);
	// Rewind for a new frame (consolidating or shrinking as needed)
	void recycle();
	void destroy();

private:
	struct Block
	{
		GLuint buffer = 0;
		GLsizeiptr size = 0;
		// Persistent mapping of the whole block (nullptr when not persistently mapped)
		void* mapped = nullptr;
	};
	void allocateNewBlock(GLsizeiptr minimumSize);
	void freeAllBlocks();

	std::vector<Block> blocks;
	GLsizeiptr currentWritePosInLastBlock = 0;
	GLsizeiptr totalCapacity = 0;
	GLsizeiptr minimumBlockSize = 0;
	GLsizeiptr minimumFirstBlockSize = 0;
	GLint alignment = 1;
	bool persistentMappedMode = false;
};

struct gl_pipeline_state_object final : public gfx_api::pipeline_state_object
{
	gfx_api::state_description desc;
	GLuint program = 0;
	GLuint vertexShader = 0;
	GLuint tessControlShader = 0;
	GLuint tessEvalShader = 0;
	GLuint fragmentShader = 0;
	std::vector<gfx_api::vertex_buffer> vertex_buffer_desc;
	bool hasSpecializationConstant_ShadowConstants = false;
	bool hasSpecializationConstants_PointLights = false;

	std::vector<std::function<void(const void*, size_t)>> uniform_bind_functions;

	// One buffer per uniform block slot.
	// Driver reported size of each block, which a bound range must cover in full.
	// (Zero means the linked program does not read that block.)
	std::vector<GLint> uniformBlockSizes;
	// The range each slot was last given, restored by bind().
	std::vector<std::pair<gl_uniform_block_allocator::Allocation, GLsizeiptr>> uniformBlockRanges;
	// Block type each slot expects - so a frame uniform reaching the wrong slot can be caught
	std::vector<std::type_index> uniformBlockTypes;
	gl_context* owningContext = nullptr;

	gl_pipeline_state_object(gl_context& ctx, const gfx_api::pipeline_create_info& createInfo, const gfx_api::lighting_constants& shadowConstants);
	~gl_pipeline_state_object();
	void set_constants(const void* buffer, const size_t& size);
	void set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks);
	// Bind a range already written for this frame, instead of writing this slot's own copy.
	void set_frame_uniform(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type, uint32_t currentGeneration);

	void bind();

private:
	// Read shader into text buffer
	static std::string readShaderBuf(const std::string& name,  std::vector<std::string> ancestorIncludePaths = {});

	static void patchShaderHandleIncludes(std::string& shaderStr, std::vector<std::string> ancestorIncludePaths);

	// Retrieve shader compilation errors
	static void printShaderInfoLog(code_part part, GLuint shader);

	// Retrieve shader linkage errors
	static void printProgramInfoLog(code_part part, GLuint program);

	void getLocs(const std::vector<std::tuple<std::string, GLint>> &samplersToBind);

	// Point each named block at the binding index matching its slot.
	// Returns false if a block exceeds what the driver accepts.
	bool setupUniformBlocks(gl_context& ctx, const std::vector<const char*>& blockNames, const std::string& programName);

	// Replace the contents of a uniform block slot.
	void uploadUniformBlock(size_t slot, const void* buffer, size_t size);

	friend struct gl_compute_pipeline_state_object;

	void build_program(gl_context& ctx,
					   const std::string& programName,
					   const char * vertex_header, const std::string& vertexPath,
					   const char * tess_header, const std::string& tessControlPath, const std::string& tessEvalPath,
					   const char * fragment_header, const std::string& fragmentPath,
					   const std::vector<std::tuple<std::string, GLint>> &samplersToBind,
					   const gfx_api::lighting_constants& shadowConstants);

};

struct gl_compute_pipeline_handle;

struct gl_compute_pipeline_state_object final : public gfx_api::compute_pipeline_state_object
{
	GLuint program = 0;
	GLuint computeShader = 0;
	std::vector<gfx_api::texture_input> sampled;
	std::vector<gfx_api::storage_image_input> storage_images;
	std::vector<gfx_api::storage_buffer_input> storage_buffers;
	std::vector<std::function<void(const void*, size_t)>> uniform_bind_functions;
	std::vector<GLint> uniformBlockSizes;
	std::vector<std::pair<gl_uniform_block_allocator::Allocation, GLsizeiptr>> uniformBlockRanges;
	std::vector<std::type_index> uniformBlockTypes;
	gl_context* owningContext = nullptr;

	gl_compute_pipeline_state_object(gl_context& ctx, const gfx_api::compute_pipeline_create_info& createInfo, const gfx_api::lighting_constants& shadowConstants);
	~gl_compute_pipeline_state_object();

	void bind();
	void set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks);
	void set_frame_uniform(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type, uint32_t currentGeneration);

	void bind_sampled_textures(const std::vector<gfx_api::texture_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures) override;
	void bind_storage_images(const std::vector<gfx_api::storage_image_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures) override;
	void bind_storage_buffers(const std::vector<gfx_api::storage_buffer_input>& descs, const std::vector<gfx_api::buffer*>& buffers) override;
};

struct gl_context final : public gfx_api::context
{
	std::unique_ptr<gfx_api::backend_OpenGL_Impl> backend_impl;

	gl_pipeline_state_object* current_program = nullptr;
	gl_compute_pipeline_state_object* currentComputeProgram = nullptr;
	// A dispatch has run with storage images bound since the last GL_TEXTURE_FETCH_BARRIER_BIT.
	bool imageStoresAwaitFetchBarrier = false;
	GLuint scratchbuffer = 0;
	size_t scratchbuffer_size = 0;
	bool khr_debug = false;
	gfx_api::lighting_constants shadowConstants;

	bool gles = false;

	// Uniform block limits, queried once at initialization. Uniform buffer objects are
	// core in both OpenGL 3.1 and OpenGL ES 3.0, so only the limits vary.
	GLint maxUniformBlockSize = 0;
	GLint maxVertexUniformBlocks = 0;
	GLint maxFragmentUniformBlocks = 0;
	GLint uniformBufferOffsetAlignment = 1;
	// Whether constants can be written through a mapped range rather than glBufferSubData.
	// Mapping is core in OpenGL 3.0+ and OpenGL ES 3.0+, but absent from WebGL 2.
	bool hasBufferMapping = false;

	// How uniform block contents get from the CPU to the buffer.
	enum class UniformBlockWriteMethod
	{
		BufferSubData,	// glBufferSubData per write
		MapRange,		// glMapBufferRange(UNSYNCHRONIZED) + memcpy + glUnmapBuffer per write
		PersistentMap	// memcpy into a persistently-mapped coherent buffer (ARB/EXT_buffer_storage)
	};
	UniformBlockWriteMethod uniformBlockWriteMethod = UniformBlockWriteMethod::BufferSubData;
	// Whether immutable + persistently mappable buffer storage is usable on this context
	// (desktop: ARB_buffer_storage, GLES 3.1+: EXT_buffer_storage), including the sync
	// objects the ring rotation relies on in that mode.
	bool hasPersistentBufferStorage = false;

	// One per (frames in flight + 1), so blocks written this frame were last read by
	// the GPU a full frame ago and need no synchronization.
	std::vector<gl_uniform_block_allocator> uniformBlockAllocators;
	size_t currentUniformBlockAllocator = 0;
#if !defined(WZ_STATIC_GL_BINDINGS)
	// PersistentMap only: fence inserted when an allocator's frame is finished, waited
	// on before that allocator is rewritten.
	std::vector<GLsync> uniformBlockAllocatorFences;
#endif
	gl_uniform_block_allocator& activeUniformBlockAllocator() { return uniformBlockAllocators[currentUniformBlockAllocator]; }

	// Bind a range, skipping when that index already holds it.
	// (Pipelines restore their own ranges on every bind, so most restores ask for what is already bound.)
	// NOTE: A zero buffer unbinds the index.
	void bindUniformRange(GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size);
	// Fill a reserved range.
	void writeUniformRange(const gl_uniform_block_allocator::Allocation& allocation, const void* data, GLsizeiptr size);
	struct BoundUniformRange { GLuint buffer = 0; GLintptr offset = 0; GLsizeiptr size = 0; };
	std::vector<BoundUniformRange> boundUniformRanges;

	gl_context(bool _debug) : khr_debug(_debug) {}
	~gl_context();

	virtual gfx_api::texture* create_texture(const size_t& mipmap_count, const size_t & width, const size_t & height, const gfx_api::pixel_format & internal_format, const std::string& filename) override;
	virtual gfx_api::texture_array* create_texture_array(const size_t& mipmap_count, const size_t& layer_count, const size_t& width, const size_t& height, const gfx_api::pixel_format& internal_format, const std::string& filename) override;
	virtual gfx_api::buffer * create_buffer_object(const gfx_api::buffer::usage &usage, const buffer_storage_hint& hint = buffer_storage_hint::static_draw, const std::string& debugName = "") override;

	virtual gfx_api::pipeline_state_object * build_pipeline(gfx_api::pipeline_state_object *existing_pso, const gfx_api::pipeline_create_info& createInfo) override;
	virtual gfx_api::pipeline_state_object* build_compute_pipeline(gfx_api::pipeline_state_object* existing, const gfx_api::compute_pipeline_create_info& info) override;
	virtual void bind_compute_pipeline(gfx_api::pipeline_state_object* pso) override;
	virtual void dispatch_compute(uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ) override;
	virtual gfx_api::texture* create_storage_texture(size_t width, size_t height, gfx_api::pixel_format format, const std::string& debugName) override;
	virtual void bind_pipeline(gfx_api::pipeline_state_object* pso, bool notextures) override;
	virtual void bind_index_buffer(gfx_api::buffer&, const gfx_api::index_type&) override;
	virtual void unbind_index_buffer(gfx_api::buffer&) override;
	virtual void bind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset) override;
	virtual void unbind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset) override;
	virtual void disable_all_vertex_buffers() override;
	virtual void bind_streamed_vertex_buffers(const void* data, const std::size_t size) override;
	virtual void bind_textures(const std::vector<gfx_api::texture_input>& texture_descriptions, const std::vector<gfx_api::abstract_texture*>& textures) override;
	virtual void set_constants(const void* buffer, const size_t& size) override;
	virtual void set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks) override;
	virtual gfx_api::frame_uniform_allocation upload_frame_uniform_raw(const void* data, size_t size) override;
	virtual void set_frame_uniform_at(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type) override;
	virtual void draw(const size_t& offset, const size_t &count, const gfx_api::primitive_type &primitive) override;
	virtual void draw_elements(const size_t& offset, const size_t &count, const gfx_api::primitive_type &primitive, const gfx_api::index_type& index) override;
	virtual void set_polygon_offset(const float& factor, const float& units) override;
	virtual void set_depth_range(const float& min, const float& max) override;
	virtual void set_ui_scissor(const optional<glm::vec4>& normalizedRect) override;
	virtual int32_t get_context_value(const context_value property) override;
	virtual uint64_t get_estimated_vram_mb(bool dedicatedOnly) override;

	virtual size_t numDepthPasses() override;
	virtual bool setDepthPassProperties(size_t numDepthPasses, size_t depthBufferResolution) override;
	virtual bool setSceneRenderScale(uint32_t scalePercent) override;
	virtual bool setSceneUpscalingMode(gfx_api::context::scene_upscaling_mode mode) override;
	virtual bool setSmaaEnabled(bool enabled) override;
	virtual bool setHdrSceneEnabled(bool enabled) override;
	virtual bool floatSceneColorSupported() const override;
	virtual bool setSceneEffectSurfaces(gfx_api::SceneEffectSurfaces cfg) override;
	virtual bool setSceneDynamicResolution(bool enabled) override;
	virtual bool supportsGpuFrameTiming() const override;
	virtual bool setGpuFrameTimingEnabled(bool enabled) override;
	virtual bool setGpuPassTimingEnabled(bool enabled) override;
	virtual void beginPass(const gfx_api::RenderPassDesc& pass, const gfx_api::CompiledPass* compiledPass = nullptr) override;
	virtual void endPass(const gfx_api::CompiledPass* compiledPass = nullptr) override;
	virtual void emitPrePassBarriers(const gfx_api::ExecutionBatch& batch,
		const std::vector<gfx_api::CompiledPass>& compiledPasses) override;
	const gfx_api::RenderPassDesc* activePassDesc() const override;
	virtual void beginScreenFrame() override;
	virtual void finishScreenFrame() override;
	virtual size_t getDepthPassDimensions(size_t idx) override;
	virtual gfx_api::abstract_texture* getPipelineSurface(gfx_api::PipelineSurfaceId id) override;
	virtual uint64_t pipelineSurfaceGeneration(gfx_api::PipelineSurfaceId id) const override;
	virtual gfx_api::PipelineSurfaceUsage pipelineSurfaceUsage(gfx_api::PipelineSurfaceId id) const override;
	virtual const gfx_api::ResolvedSurfaceSpec& resolvedPipelineSurface(gfx_api::PipelineSurfaceId id) const override;
	virtual bool isSceneMSAAEnabled() const override;
	virtual bool isSwapchainMSAAEnabled() const override;
	virtual bool isMultisampledColorAttachment(gfx_api::abstract_texture* texture) const override;
	virtual gfx_api::pixel_format getDepthStencilFormat() const override;
	virtual gfx_api::PipelineSurfaceSyncInputs pipelineSurfaceSyncInputs() const override;
	virtual gfx_api::SurfaceCapabilityHints surfaceCapabilities() const override;
	virtual bool ensurePipelineSurfaces(const gfx_api::ResolvedSurfaceTable& specs) override;
	virtual void purgeFrameResources() override;
	virtual optional<std::pair<uint32_t, uint32_t>> getRenderTargetDimensions(gfx_api::abstract_texture* texture) override;
	virtual void warmCompiledRenderGraph(std::vector<gfx_api::RenderPassDesc>& passes,
		gfx_api::PassGraphCompileResult& compileResult) override;
	virtual void debugStringMarker(const char *str) override;
	virtual void debugSceneBegin(const char *descr) override;
	virtual void debugSceneEnd(const char *descr) override;
	virtual bool debugPerfAvailable() override;
	virtual bool debugPerfStart(size_t sample) override;
	virtual void debugPerfStop() override;
	virtual void debugPerfBegin(PERF_POINT pp, const char *descr) override;
	virtual void debugPerfEnd(PERF_POINT pp) override;
	virtual uint64_t debugGetPerfValue(PERF_POINT pp) override;
	virtual std::map<std::string, std::string> getBackendGameInfo() override;
	virtual const std::string& getFormattedRendererInfoString() const override;
	virtual gfx_api::BackendInfoForDisplay getBackendInfoForDisplay() override;
	virtual bool getScreenshot(std::function<void (std::unique_ptr<iV_Image>)> callback) override;
	virtual void handleWindowSizeChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) override;
	virtual std::pair<uint32_t, uint32_t> getDrawableDimensions() override;
	bool isYAxisInverted() const override { return false; }
	virtual bool shouldDraw() override;
	virtual void shutdown() override;
	virtual const size_t& current_FrameNum() const override;
	virtual bool setSwapInterval(gfx_api::context::swap_interval_mode mode, const SetSwapIntervalCompletionHandler& completionHandler) override;
	virtual gfx_api::context::swap_interval_mode getSwapInterval() const override;
	virtual bool textureFormatIsSupported(gfx_api::pixel_format_target target, gfx_api::pixel_format format, gfx_api::pixel_format_usage::flags usage) override;
	virtual bool supportsMipLodBias() const override;
	virtual bool supports2DTextureArrays() const override;
	virtual bool supportsIntVertexAttributes() const override;
	virtual size_t maxFramesInFlight() const override;
	virtual gfx_api::lighting_constants getShadowConstants() override;
	virtual bool setShadowConstants(gfx_api::lighting_constants values) override;
	virtual bool supportsTessellationShaders() const override;
	virtual bool supportsComputeShaders() const override;
	// instanced rendering APIs
	virtual bool supportsInstancedRendering() override;
	virtual void draw_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, std::size_t instance_count) override;
	virtual void draw_elements_instanced(const std::size_t& offset, const std::size_t& count, const gfx_api::primitive_type& primitive, const gfx_api::index_type& index, std::size_t instance_count) override;
	// debug apis for recompiling pipelines
	virtual bool debugRecompileAllPipelines() override;
private:
	// Apply filter and wrap state for `desc.sampler` to the texture bound at `target` on the active unit.
	// GL keeps sampler state on the texture object, so every bind re-applies it.
	void applySamplerState(GLenum target, const gfx_api::texture_input& desc);
	virtual bool _initialize(const gfx_api::backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode mode, optional<float> mipLodBias, uint32_t depthMapResolution) override;
	void initPixelFormatsSupport();
	void initUniformBufferLimits();
	void benchmarkUniformBlockWriteMethods();
	bool initInstancedFunctions();
	bool initCheckBorderClampSupport();
	gl_gpurendered_texture* create_gpurendered_texture(GLenum internalFormat, GLenum format, GLenum type, const size_t& width, const size_t& height, const std::string& filename);
	gl_gpurendered_texture* create_gpurendered_texture_array(GLenum internalFormat, GLenum format, GLenum type, const size_t& width, const size_t& height, const size_t& layer_count, const std::string& filename);
	gl_gpurendered_texture* create_depthmap_texture(const size_t& layer_count, const size_t& width, const size_t& height, const std::string& filename);
	gl_gpurendered_texture* create_framebuffer_color_texture(GLenum internalFormat, GLenum format, GLenum type, const size_t& width, const size_t& height, const std::string& filename);
	/// Create a color or depth/stencil renderbuffer.
	/// Pass samples == 0 for non-multisampled storage; samples > 1 selects glRenderbufferStorageMultisample.
	std::unique_ptr<gl_gpurendered_renderbuffer> create_framebuffer_renderbuffer(GLenum internalFormat, GLsizei samples,
		uint32_t width, uint32_t height, const std::string& filename);
	bool createDefaultTextures();
	void resetAllPipelineSurfaceSlots();

	struct PipelineSurfaceAllocator final : gfx_api::SurfaceAllocator
	{
		gl_context& root;
		explicit PipelineSurfaceAllocator(gl_context& r) : root(r) {}
		bool create(gfx_api::PipelineSurfaceId id, const gfx_api::ResolvedSurfaceSpec& spec,
			gfx_api::abstract_texture*& outTexture) override;
		void destroy(gfx_api::PipelineSurfaceId id, gfx_api::abstract_texture* texture) override;
		void prepareForSurfaceDestroy() override;
		void onChanged() override;
	};

protected:
	friend struct gl_pipeline_state_object;
	friend struct gl_compute_pipeline_state_object;
	friend struct gl_compute_pipeline_handle;
	void wzGLObjectLabel(GLenum identifier, GLuint name, GLsizei length, const GLchar *label);
	void wzGLPushDebugGroup(GLenum source, GLuint id, GLsizei length, const GLchar *message);
	void wzGLPopDebugGroup();
	bool useKHRSuffixedDebugFuncs();

public:
	gfx_api::data_buffer_transport lightDataTransport() const override { return lightTransport; }
	void upload_light_data(const void* lights, size_t lightBytes, const void* indices, size_t indexBytes) override;

private:
	bool initGLContext();
	void initLightDataTransport();
	void uploadLightTextures(const void* lights, size_t lightBytes, const void* indices, size_t indexBytes);
	bool initTessellationSupport();
	bool initTextureGatherSupport();
	/// MSAA sample count actually in use, the requested count clamped to what the
	/// multisampled renderbuffer format accepts, or zero when MSAA is off.
	uint32_t clampedMultiSampleCount() const
	{
		return (multisamples > 0 && maxMultiSampleBufferFormatSamples > 0)
			? std::min<uint32_t>(multisamples, static_cast<uint32_t>(maxMultiSampleBufferFormatSamples))
			: 0u;
	}
	bool initSceneColorFormatSupport(gfx_api::pixel_format format);
	bool initSceneColorMsaaSupport(gfx_api::pixel_format format, GLsizei samples);
	void initFloatSceneColorSupport(GLsizei requestedSamples);
	bool initGpuTimestampSupport();
	void createGpuTimingQueries();
	void destroyGpuTimingQueries();
	void pollGpuFrameTimings();
	void destroyGpuPassTimingQueries();
	void pollGpuPassTimings();
	void writeGpuTimestamp(GLuint query);
	bool ensurePatchVertices4();
	bool enableDebugMessageCallbacks();
	void enableVertexAttribArray(GLuint index);
	void disableVertexAttribArray(GLuint index);
	std::string getOpenGLVersionString() const;
	std::string calculateFormattedRendererInfoString() const;
	bool isBlocklistedGraphicsDriver() const;
	uint32_t getSuggestedDefaultDepthBufferResolution() const;
	bool setSwapIntervalInternal(gfx_api::context::swap_interval_mode mode);

	void applyAttachmentStoreOps(const gfx_api::RenderPassDesc& pass, uint32_t passWidth, uint32_t passHeight);
	static void applyAttachmentClears(const gfx_api::RenderPassDesc& pass);
	void resolveMsaaColorAttachment(const gfx_api::RenderPassDesc& pass, uint32_t passWidth, uint32_t passHeight);
	void invalidateDepthStencilAttachment(const gfx_api::RenderPassDesc& pass);
	void clearDynamicFBOCache();

	uint32_t viewportWidth = 0;
	uint32_t viewportHeight = 0;
	std::vector<bool> enabledVertexAttribIndexes;
	bool hasActivePass = false;
	bool frameHasDrawCommands = false;
	size_t frameNum = 0;
	std::string formattedRendererInfoString;
	std::array<std::vector<gfx_api::pixel_format_usage::flags>, gfx_api::PIXEL_FORMAT_TARGET_COUNT> textureFormatsSupport;
	bool has2DTextureArraySupport = false;
	bool hasInstancedRenderingSupport = false;
	bool hasBorderClampSupport = false;
	bool hasTessellationSupport = false;
	bool computeShadersSupported = false;
	bool hasTextureGatherSupport = false;
	// whether a 10 bit per channel scene colour target is renderable on this driver
	bool hasTenBitMsaaSupport = false; // and whether it is renderable multisampled
	bool hasTenBitSceneColorSupport = false;
	// Best floating point scene color format the driver will render to, or invalid where there is none
	gfx_api::pixel_format floatSceneColorFormat = gfx_api::pixel_format::invalid;
	bool hasFloatMsaaSupport = false;

	// GPU frame timing (a ring of timestamp query pairs, read a few frames late)
	bool hasGpuTimestampSupport = false;
	gfx_api::data_buffer_transport lightTransport = gfx_api::data_buffer_transport::uniform_block;
	GLuint lightDataBuffer = 0;
	GLuint lightIndexBuffer = 0;
	GLuint lightDataTexture = 0;
	GLuint lightIndexTexture = 0;
	size_t lightDataBufferSize = 0;
	size_t lightIndexBufferSize = 0;
	struct LightTextures
	{
		GLuint data = 0;
		GLuint index = 0;
	};
	std::vector<LightTextures> lightTextures;
	size_t currentLightTextures = 0;
	struct GpuTimingSlot
	{
		GLuint beginQuery = 0;
		GLuint endQuery = 0;
		size_t frameNum = 0;
		bool inFlight = false;
	};
	std::array<GpuTimingSlot, 8> gpuTimingSlots;
	size_t gpuTimingWriteIdx = 0;
	size_t gpuTimingReadIdx = 0;
	bool gpuTimingQueriesCreated = false;
	bool gpuTimingFrameOpen = false;
	// GPU pass timing (setGpuPassTimingEnabled): a ring of frames, each a begin / end timestamp pair per pass
	struct GpuPassTimingSlot
	{
		std::vector<GLuint> queries; // 2 per pass, created on enabling
		std::vector<std::string> names;
		size_t frameNum = 0;
		bool passOpen = false;
		bool inFlight = false;
	};
	std::array<GpuPassTimingSlot, 8> gpuPassTimingSlots;
	size_t gpuPassTimingWriteIdx = 0;
	size_t gpuPassTimingReadIdx = 0;
	bool gpuPassTimingFrameOpen = false;    // this frame's slot is being written
	bool gpuPassTimingFrameSkipped = false; // the ring is full: this frame is not timed
	bool patchVertices4Set = false;
	int32_t maxArrayTextureLayers = 0;
	GLfloat maxTextureAnisotropy = 0.f;
	GLuint vaoId = 0;

	struct BuiltPipelineRegistry
	{
		const gfx_api::pipeline_create_info createInfo;
		gl_pipeline_state_object * pso = nullptr;

		BuiltPipelineRegistry(const gfx_api::pipeline_create_info& _createInfo)
		: createInfo(_createInfo)
		{ }
	};
	std::vector<BuiltPipelineRegistry> createdPipelines;

	struct ComputePipelineRegistry
	{
		std::shared_ptr<gfx_api::compute_pipeline_create_info> createInfo;
		gl_compute_pipeline_state_object* pso = nullptr;
	};
	std::vector<ComputePipelineRegistry> createdComputePipelines;
	// Deletes a compute program and forgets it if it is the current one.
	void retireComputeProgram(gl_compute_pipeline_state_object* program);

	gl_texture *pDefaultTexture = nullptr;
	gl_texture_array *pDefaultArrayTexture = nullptr;
	gl_gpurendered_texture *pDefaultDepthTexture = nullptr;

	size_t depthBufferResolution = 4096;
	size_t depthPassCount = WZ_MAX_SHADOW_CASCADES;

	uint32_t sceneFramebufferWidth = 0;
	uint32_t sceneFramebufferHeight = 0;
	uint32_t scaledSceneDimension(uint32_t drawableDimension) const;
	GLenum multiSampledBufferInternalFormat = GL_INVALID_ENUM;
	GLenum multiSampledBufferBaseFormat = GL_INVALID_ENUM;
	GLint maxMultiSampleBufferFormatSamples = 0;
	uint32_t multisamples = 0;

	std::array<GlSurfaceGpu, gfx_api::PIPELINE_SURFACE_COUNT> _surfaceGpu {};
	gfx_api::PipelineSurfaceStore _pipelineSurfaces;
	gfx_api::DynamicFBOCache _dynamicFBOCache;

	GLuint _dynamicPassFBO = 0;
	gfx_api::RenderPassDesc _activePassDesc;
};
