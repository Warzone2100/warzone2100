// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2017-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <map>
#include <vector>
#include <tuple>
#include <functional>
#include <typeinfo>
#include <typeindex>
#include <type_traits>
#include <array>

#include "lib/framework/frame.h"
#include "lib/framework/wzstring.h"
#include "lib/framework/loading_task_fwd.h"
#include "screen.h"
#include "pietypes.h"
#include "shader_catalog.h"
#include "gfx_api_formats_def.h"
#include "render_graph/pipeline_surfaces.h"
#include "render_graph/render_pass.h"
#include "render_graph/compile.h"

#include <glm/glm.hpp>

#include "shadows.h"

#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

class ResourceLoadingController;

namespace gfx_api
{
	// Must be implemented by backend (ex. SDL)
	class backend_Null_Impl;   // see: gfx_api_null.h
	class backend_OpenGL_Impl; // see: gfx_api_gl.h
#if defined(WZ_VULKAN_ENABLED)
	class backend_Vulkan_Impl; // see: gfx_api_vk.h
#endif
	class backend_Impl_Factory
	{
	public:
		virtual ~backend_Impl_Factory() {};
		virtual std::unique_ptr<backend_Null_Impl> createNullBackendImpl() const = 0;
		virtual std::unique_ptr<backend_OpenGL_Impl> createOpenGLBackendImpl() const = 0;
#if defined(WZ_VULKAN_ENABLED)
		virtual std::unique_ptr<backend_Vulkan_Impl> createVulkanBackendImpl() const = 0;
#endif
	};
	//
}

namespace gfx_api
{
	enum class backend_type
	{
		null_backend,
		opengl_backend,
		vulkan_backend
	};
}

namespace gfx_api
{
#ifdef GL_ONLY
	using gfxFloat = GLfloat;
	using gfxByte = GLbyte;
	using gfxUByte = GLubyte;
#else
	using gfxFloat = float;
	using gfxByte = char;
	using gfxUByte = unsigned char;
#endif

	struct abstract_texture
	{
		virtual void bind() = 0;
		virtual bool isArray() const = 0;
		virtual bool isDepthFormat() const { return false; }
		virtual void flush() {};
		virtual size_t backend_internal_value() const = 0; // used for backend-specific internal purposes
		virtual ~abstract_texture() {};
	};

	struct texture2dDimensions
	{
		size_t width = 0;
		size_t height = 0;
	};

	struct texture : abstract_texture
	{
		virtual bool upload(const size_t& mip_level, const iV_BaseImage& image) = 0;
		virtual bool upload_sub(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image) = 0;
		virtual unsigned id() = 0;
		virtual texture2dDimensions get_dimensions() const = 0;
		bool isArray() const { return false; }

		texture( const texture& other ) = delete; // non construction-copyable
		texture& operator=( const texture& ) = delete; // non copyable
		texture() {};
	};

	struct texture_array : abstract_texture
	{
		virtual bool upload_layer(const size_t& layer, const size_t& mip_level, const iV_BaseImage& image) = 0;
		virtual unsigned id() = 0;
		bool isArray() const { return true; }

		texture_array( const texture_array& other ) = delete; // non construction-copyable
		texture_array& operator=( const texture_array& ) = delete; // non copyable
		texture_array() {};
	};

	// An abstract base that manages a single gfx buffer
	struct buffer
	{
		enum class usage
		{
			 vertex_buffer,
			 index_buffer,
			 storage_buffer,
		};
		static const size_t USAGE_COUNT = 3;

		// Create a new data store for the buffer. Any existing data store will be deleted.
		// The new data store is created with the specified `size` in bytes.
		// If `data` is not NULL, the data store is initialized with `size` bytes of data from the pointer.
		// - If data is NULL, a data store of the specified `size` is still created, but its contents may be uninitialized (and thus undefined).
		//
		// NOTE: A single buffer instance should only be uploaded / updated *once per frame*.
		//       Buffer uploads / updates may be re-ordered to occur before the processing of *any* draw calls in a frame,
		//       hence re-using a single buffer instance for different data may lead to anything using that buffer (in that frame)
		//       seeing only the last-written data in the buffer.
		//       (i.e. Don't re-use a buffer instance for different data in the same frame - use separate buffer instances.)
		virtual void upload(const size_t& size, const void* data) = 0;

		enum class update_flag {
			// Default behavior
			none,

			// This flag disables asserts caused by multiple updates to a single buffer instance in a single frame
			// *ONLY* use if you are certain the updates are non-overlapping
			non_overlapping_updates_promise
		};

		// Update `size` bytes in the existing data store, from the `start` offset, using the data at `data`.
		// - The `start` offset must be within the range of the existing data store (0 to buffer_size - 1, inclusive).
		// - The `size` of the data specified (+ the offset) must not attempt to write past the end of the existing data store.
		// - A data store must be allocated before it can be updated - call `upload` on a `buffer` instance before `update`.
		//
		// NOTE: A single buffer instance should only be uploaded / updated *once per frame*.
		//       Buffer uploads / updates may be re-ordered to occur before the processing of *any* draw calls in a frame,
		//       hence re-using a single buffer instance for different data may lead to anything using that buffer (in that frame)
		//       seeing only the last-written data in the buffer.
		//       (i.e. Don't re-use a buffer instance for different data in the same frame - use separate buffer instances.)
		virtual void update(const size_t& start, const size_t& size, const void* data, const update_flag flag = update_flag::none) = 0;

		virtual size_t current_buffer_size() = 0;

		virtual void bind() = 0;

		virtual ~buffer() {};

		buffer( const buffer& other ) = delete; // non construction-copyable
		buffer& operator=( const buffer& ) = delete; // non copyable
		buffer() {};
	};

	enum class primitive_type
	{
		lines,
		line_strip,
		triangles,
		triangle_strip,
		// NOTE: Do *NOT* support triangle_fan, for portability reasons
		patch_list_4, // 4-control-point patches (requires context::supportsTessellationShaders())
	};

	enum class index_type
	{
		u16,
		u32,
	};

	enum class polygon_offset
	{
		enabled,
		disabled,
	};

	enum class stencil_mode
	{
		stencil_shadow_silhouette,
		stencil_shadow_quad,
		stencil_disabled,
	};

	enum class cull_mode
	{
		back,
		front,
		shadow_mapping,
		none,
	};

	struct state_description
	{
		const REND_MODE blend_state;
		const DEPTH_MODE depth_mode;
		/// Color write mask: bit 0 = R, 1 = G, 2 = B, 3 = A. 0 writes nothing; 255 writes RGBA.
		const uint8_t output_mask;
		const bool offset;
		const stencil_mode stencil;
		const cull_mode cull;

		constexpr state_description(REND_MODE _blend_state, DEPTH_MODE _depth_mode, uint8_t _output_mask, polygon_offset _polygon_offset, stencil_mode _stencil, cull_mode _cull) :
		blend_state(_blend_state), depth_mode(_depth_mode), output_mask(_output_mask), offset(_polygon_offset == polygon_offset::enabled), stencil(_stencil), cull(_cull) {}
	};

	enum class vertex_attribute_type
	{
		float2,
		float3,
		float4,
//		mat4,
		u8x4_norm,

		// not guaranteed to be supported on all systems:
		u8x4_uint,
		int1
	};

	enum class vertex_attribute_input_rate
	{
		vertex,
		instance
	};

	struct vertex_buffer_input
	{
		const std::size_t id;
		const vertex_attribute_type type;
		const std::size_t offset;

		constexpr vertex_buffer_input(std::size_t _id, vertex_attribute_type _type, std::size_t _offset)
		: id(_id), type(_type), offset(_offset)
		{}
	};

	struct vertex_buffer
	{
		const std::size_t stride;
		const vertex_attribute_input_rate rate;
		const std::vector<vertex_buffer_input> attributes;
		vertex_buffer(std::size_t _stride, vertex_attribute_input_rate _rate, std::vector<vertex_buffer_input>&& _attributes)
		: stride(_stride), rate(_rate), attributes(std::forward<std::vector<vertex_buffer_input>>(_attributes))
		{}
	};

	enum class sampler_type
	{
		bilinear,
		bilinear_repeat,
		bilinear_border,
		anisotropic,
		nearest_clamped,
		nearest_border,
		anisotropic_repeat,
		nearest_depth, // nearest_clamped, for a slot that may receive a depth-format texture read as a float
		bilinear_mip_clamped, // Bilinear within an explicitly chosen mip, clamped to edge (`textureLod` with integer levels).
	};

	enum class border_color
	{
		none,
		transparent_black,
		opaque_black,
		opaque_white
	};

	/// Which stage samples a texture
	enum class shader_stage : uint8_t
	{
		fragment,
		tessellation_evaluation,
		compute,
	};

	// Vulkan descriptor bindings for compute resources, in the same set as the sampled textures
	// (bindings 0 to kMaxComputeSlotsPerKind - 1). OpenGL assigns its own (see glComputeStorageBufferBinding).
	constexpr uint32_t kStorageImageBindingBase = 16;
	constexpr uint32_t kStorageBufferBindingBase = 32;
	constexpr uint32_t kMaxComputeSlotsPerKind = 14;

	struct storage_image_input
	{
		const std::size_t slot;
		const std::size_t binding;
		const char* glsl_name;
	};

	struct storage_buffer_input
	{
		const std::size_t slot;
		const std::size_t binding;
		const char* glsl_name;
	};

	struct texture_input
	{
		const std::size_t id;
		const sampler_type sampler;
		const pixel_format_target target;
		const border_color border;
		const shader_stage stage;
		const char* glsl_name; // GL sampler uniform name; Vulkan ignores it

		constexpr texture_input(std::size_t _id, sampler_type _sampler, pixel_format_target _target, border_color _border, shader_stage _stage = shader_stage::fragment, const char* _glsl_name = nullptr)
		: id(_id), sampler(_sampler), target(_target), border(_border), stage(_stage), glsl_name(_glsl_name)
		{}
	};

	struct pipeline_state_object
	{
		virtual ~pipeline_state_object() {}
		bool broken = false;
	};

	struct pipeline_create_info
	{
		gfx_api::state_description state_desc;
		SHADER_MODE shader_mode;
		gfx_api::primitive_type primitive;
		gfx_api::index_type index;
		std::vector<std::type_index> uniform_blocks;
		std::vector<gfx_api::texture_input> texture_desc;
		std::vector<gfx_api::vertex_buffer> attribute_descriptions;
		std::vector<const char*> uniform_block_names;

		pipeline_create_info(const gfx_api::state_description &state_desc, const SHADER_MODE& shader_mode, const gfx_api::primitive_type& primitive,
								  const gfx_api::index_type& index,
								  const std::vector<std::type_index>& uniform_blocks,
								  const std::vector<gfx_api::texture_input>& texture_desc,
								  const std::vector<gfx_api::vertex_buffer>& attribute_descriptions,
								  const std::vector<const char*>& uniform_block_names)
		: state_desc(state_desc)
		, shader_mode(shader_mode)
		, primitive(primitive)
		, index(index)
		, uniform_blocks(uniform_blocks)
		, texture_desc(texture_desc)
		, attribute_descriptions(attribute_descriptions)
		, uniform_block_names(uniform_block_names)
		{
			// Vulkan binds these by position and OpenGL by declared unit, which agree only while ids run 0, 1, 2 in order
			for (size_t i = 0; i < texture_desc.size(); ++i)
			{
				ASSERT(texture_desc[i].id == i, "Texture %zu declares unit %zu", i, texture_desc[i].id);
			}
		}
	};

	struct lighting_constants
	{
		uint32_t shadowMode = 1;
		uint32_t shadowFilterSize = 5;
		uint32_t shadowCascadesCount = WZ_MAX_SHADOW_CASCADES;
		bool isPointLightPerPixelEnabled = false;
		bool pointLightHeatMap = false; ///< show how many lights each fragment loops over
		bool contactShadowsEnabled = false;

		/// The value of WZ_POINT_LIGHT_ENABLED in the shaders
		uint32_t pointLightMode() const
		{
			return isPointLightPerPixelEnabled ? (pointLightHeatMap ? 2 : 1) : 0;
		}

		bool operator==(const lighting_constants& rhs) const
		{
			return shadowMode == rhs.shadowMode
			&& shadowFilterSize == rhs.shadowFilterSize
			&& shadowCascadesCount == rhs.shadowCascadesCount
			&& isPointLightPerPixelEnabled == rhs.isPointLightPerPixelEnabled
			&& pointLightHeatMap == rhs.pointLightHeatMap
			&& contactShadowsEnabled == rhs.contactShadowsEnabled;
		}
	};

	/// A constant block uploaded once for the current frame and bound by every pipeline that reads it
	struct frame_uniform_allocation
	{
		uint64_t handle = 0; // OpenGL: buffer name. Vulkan: 1-based index into the frame's uploaded blocks
		uint32_t offset = 0;
		uint32_t size = 0;
		uint32_t generation = 0;
		bool valid() const { return generation != 0; }
	};

	/// Typed handle to a frame uniform block - only context::upload_frame_uniform can produce a valid one
	/// (The type is what set_uniforms_at validates the pipeline slot against)
	template<typename T>
	class frame_uniform_block_ref
	{
	public:
		frame_uniform_block_ref() = default;
		bool valid() const { return allocation_.valid(); }
		const frame_uniform_allocation& allocation() const { return allocation_; }
	private:
		friend struct context;
		explicit frame_uniform_block_ref(const frame_uniform_allocation& allocation) : allocation_(allocation) {}
		frame_uniform_allocation allocation_;
	};

	/// How per frame point light data reaches the shaders
	enum class data_buffer_transport
	{
		uniform_block,   ///< std140 arrays in the point lights block, available everywhere
		texel_buffer,    ///< samplerBuffer read with texelFetch, desktop GL 3.1 and Vulkan
		storage_buffer,  ///< readonly std430 buffer block, desktop GL 4.3 and Vulkan
		texture,         ///< 2D textures read with texelFetch, available everywhere
	};

	const char* to_string(data_buffer_transport transport);

	struct compute_pipeline_create_info
	{
		SHADER_MODE shader_mode = SHADER_NONE;
		std::vector<std::type_index> uniform_blocks;
		std::vector<const char*> uniform_block_names;
		std::vector<texture_input> sampled;
		std::vector<storage_image_input> storage_images;
		std::vector<storage_buffer_input> storage_buffers;
	};

	// Backend compute pipelines inherit this so the helper can bind resources without a draw path.
	struct compute_pipeline_state_object : pipeline_state_object
	{
		virtual void bind_sampled_textures(const std::vector<texture_input>&, const std::vector<abstract_texture*>&)
		{
			ASSERT(false, "compute sampled bind is not implemented");
		}
		virtual void bind_storage_images(const std::vector<storage_image_input>&, const std::vector<abstract_texture*>&)
		{
			ASSERT(false, "compute storage-image bind is not implemented");
		}
		virtual void bind_storage_buffers(const std::vector<storage_buffer_input>&, const std::vector<buffer*>&)
		{
			ASSERT(false, "compute storage-buffer bind is not implemented");
		}
	};

	// Clean, display-friendly pieces of the active backend's identity (for
	// UI display - see gfx_api::getBackendInfoForDisplay())
	struct BackendInfoForDisplay
	{
		std::string backend;			// "OpenGL", "Vulkan", "Null"
		std::string version;			// ex. "4.2" / "ES 3.0" (OpenGL), "1.3" (Vulkan), "" (Null)
		std::string renderer;			// cleaned-up renderer / device name
		uint64_t estimatedVRAMinMiB = 0;	// the result of get_estimated_vram_mb()
	};

	/// gfx_api::context implements SurfaceGenerationSource through its existing
	/// pipelineSurfaceGeneration() virtual, so the history registry can read slot
	/// generations without a concrete backend.
	struct context : public SurfaceGenerationSource
	{
		enum class buffer_storage_hint
		{
				static_draw,
				stream_draw,
				dynamic_draw,
		};

		enum class context_value
		{
			MAX_TEXTURE_SIZE,
			MAX_SAMPLES, // max antialiasing
			MAX_ARRAY_TEXTURE_LAYERS,
			MAX_VERTEX_ATTRIBS,
			MAX_VERTEX_OUTPUT_COMPONENTS,
			MAX_TESS_GEN_LEVEL, // 0 if supportsTessellationShaders() is false
		};

		enum class swap_interval_mode
		{
			adaptive_vsync = -1,
			immediate = 0,
			vsync = 1,
		};
		static const swap_interval_mode min_swap_interval_mode = swap_interval_mode::adaptive_vsync;
		static const swap_interval_mode max_swap_interval_mode = swap_interval_mode::vsync;

		virtual ~context() {};
		virtual texture* create_texture(const size_t& mipmap_count, const size_t& width, const size_t& height, const pixel_format& internal_format, const std::string& filename = "") = 0;
		virtual texture_array* create_texture_array(const size_t& mipmap_count, const size_t& layer_count, const size_t& width, const size_t& height, const gfx_api::pixel_format& internal_format, const std::string& filename = "") = 0;
		virtual buffer* create_buffer_object(const buffer::usage&, const buffer_storage_hint& = buffer_storage_hint::static_draw, const std::string& debugName = "") = 0;
		virtual pipeline_state_object* build_pipeline(pipeline_state_object* existing_pso,
													  const pipeline_create_info& createInfo) = 0;
		virtual bool supportsComputeShaders() const { return false; }
		virtual pipeline_state_object* build_compute_pipeline(
			pipeline_state_object* existing,
			const compute_pipeline_create_info& info) = 0;
		virtual void bind_compute_pipeline(pipeline_state_object* pso) = 0;
		virtual void dispatch_compute(uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ) = 0;
		virtual texture* create_storage_texture(size_t width, size_t height,
			pixel_format format, const std::string& debugName) = 0;
		virtual void bind_pipeline(pipeline_state_object*, bool notextures) = 0;
		virtual void bind_index_buffer(buffer&, const index_type&) = 0;
		virtual void unbind_index_buffer(buffer&) = 0;
		virtual void bind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset) = 0;
		virtual void unbind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset) = 0;
		virtual void disable_all_vertex_buffers() = 0;
		virtual void bind_streamed_vertex_buffers(const void* data, const std::size_t size) = 0;
		virtual void bind_textures(const std::vector<texture_input>& attribute_descriptions, const std::vector<abstract_texture*>& textures) = 0;
		virtual void set_constants(const void* buffer, const std::size_t& size) = 0;
		virtual void set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks) = 0;
		/// Upload a constant block once for the current frame.
		/// The returned reference stays usable until the next frame begins, and may be bound by any number of pipelines.
		template<typename T>
		frame_uniform_block_ref<T> upload_frame_uniform(const T& data)
		{
			// Vulkan: many platforms have a maxUniformBufferRange of 64k
			// - see: https://vulkan.gpuinfo.org/displaydevicelimit.php?name=maxUniformBufferRange
			static_assert(sizeof(T) <= 65536, "Uniform block size exceeds 64k");
			return frame_uniform_block_ref<T>(upload_frame_uniform_raw(&data, sizeof(T)));
		}
		virtual frame_uniform_allocation upload_frame_uniform_raw(const void* data, size_t size) = 0;
		/// Bind a frame uniform to a slot of the bound pipeline.
		virtual void set_frame_uniform_at(size_t slot, const frame_uniform_allocation& allocation, std::type_index type) = 0;
		uint32_t frameUniformGeneration() const { return _frameUniformGeneration; }
		/// Which transport carries the point light arrays.
		virtual data_buffer_transport lightDataTransport() const { return data_buffer_transport::uniform_block; }
		/// Replace this frame's point light data.
		virtual void upload_light_data(const void* lights, size_t lightBytes, const void* indices, size_t indexBytes)
		{
			// Does nothing on the uniform block transport, where the same data travels in the block instead.
			(void)lights; (void)lightBytes; (void)indices; (void)indexBytes;
		}
		virtual void draw(const std::size_t& offset, const std::size_t&, const primitive_type&) = 0;
		virtual void draw_elements(const std::size_t& offset, const std::size_t&, const primitive_type&, const index_type&) = 0;
		// Depth-only polygon offset with glPolygonOffset(factor, units) semantics:
		// factor scales the primitive's max depth slope, units scales the minimum
		// resolvable depth difference. (Vulkan: slopeFactor / constantFactor.)
		virtual void set_polygon_offset(const float& factor, const float& units) = 0;
		virtual void set_depth_range(const float& min, const float& max) = 0;
		/// Cuts what the active pass draws next to a rectangle, given as fractions of its viewport (x0, y0, x1, y1, from
		/// the top left), until called again (nullopt: no cut). The UI clip's safety net (pie_PushUIClip): it lasts until
		/// the pass ends
		virtual void set_ui_scissor(const optional<glm::vec4>& normalizedRect) { (void)normalizedRect; }
		virtual int32_t get_context_value(const context_value property) = 0;
		virtual uint64_t get_estimated_vram_mb(bool dedicatedOnly) = 0;
		static context& get();
		static bool initialize(const gfx_api::backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode mode, optional<float> mipLodBias, uint32_t depthMapResolution, gfx_api::backend_type backend);
		static bool isInitialized();
		virtual size_t numDepthPasses() { return 0; }
		virtual bool setDepthPassProperties(size_t numDepthPasses, size_t depthBufferResolution) { return false; }
		virtual void beginPass(const RenderPassDesc& pass, const CompiledPass* compiledPass = nullptr) = 0;
		virtual void endPass(const CompiledPass* compiledPass = nullptr) = 0;

		/// Screen-frame lifecycle (owned by piemode / main loop):
		///
		///   pie_ScreenFrameRenderBegin()
		///     -> wzProcessPendingWindowChanges() // apply queued window mode / resize / display scale
		///     -> reconcileSwapchainAtFrameOpen()  // Vulkan: recreate/surface-lost only; no acquire
		///                                         // (before beginScreenFrame; !_screenFrameOpen)
		///     -> beginScreenFrame()               // per-frame flag reset; releaseAll() on FBO pool;
		///                                         // Vulkan: open transfer (copy) command buffer
		///     -> consumeScreenGeometryDirty() -> screen_updateGeometry() when drawable changed
		///     ... game logic, uploads (TransferRecorder records copy work on Vulkan) ...
		///   pie_ScreenFrameRenderEnd()
		///     ... when !headlessOrSkipDrawing() ...
		///     -> acquireSwapchainForFrameDraw()   // Vulkan: acquire only; never recreate
		///     -> CachedRenderGraph::ensureBuilt(snapshot, historyPhase) + execute() when canRecordSwapchainDraws()
		///     -> finishScreenFrame()              // ALWAYS when gfx initialized: seal/submit/present,
		///                                         // ring advance; WSI recovery deferred to next Begin
		///
		/// Upload paths record into the current frame's copy command buffer throughout the
		/// screen frame. finishScreenFrame() must NOT be gated on graph execution or shouldDraw().
		/// Must pair beginScreenFrame() with finishScreenFrame().
		virtual void beginScreenFrame() = 0;
		virtual void finishScreenFrame() = 0;
		/// Vulkan: recreate swapchain / recover surface at frame open when needed.
		/// Must be called before beginScreenFrame() while no screen frame is open. Does not acquire.
		virtual void reconcileSwapchainAtFrameOpen() {}
		/// Vulkan: acquire a swapchain image immediately before render-graph record.
		/// Must not destroy/recreate the swapchain (defer WSI errors to next Begin reconcile).
		virtual void acquireSwapchainForFrameDraw() {}
		/// True when swapchain image is acquired and safe to record swapchain-targeting passes (Vulkan).
		virtual bool canRecordSwapchainDraws() const { return true; }
		/// Mark UI/backdrop geometry stale after a drawable resize (called from backends).
		/// Consumed at pie_ScreenFrameRenderBegin(); do not call screen_updateGeometry() directly on resize.
		void markScreenGeometryDirty() { _screenGeometryDirty = true; }
		/// Returns true once per dirty signal; used to refresh backdrop VBOs without per-frame work.
		bool consumeScreenGeometryDirty()
		{
			const bool dirty = _screenGeometryDirty;
			_screenGeometryDirty = false;
			return dirty;
		}

		virtual size_t getDepthPassDimensions(size_t idx) { return 0; }
		virtual gfx_api::abstract_texture* getPipelineSurface(PipelineSurfaceId id) { return nullptr; }
		/// Generation of the live GPU object for `id`. Changes on create and destroy. 0 when the backend has no store.
		virtual uint64_t pipelineSurfaceGeneration(PipelineSurfaceId) const { return 0; }
		HistoryRegistry& historyRegistry() { return _historyRegistry; }
		const HistoryRegistry& historyRegistry() const { return _historyRegistry; }
		virtual PipelineSurfaceUsage pipelineSurfaceUsage(PipelineSurfaceId id) const;
		virtual const ResolvedSurfaceSpec& resolvedPipelineSurface(PipelineSurfaceId id) const;
		bool isPipelineSurfaceDepthRole(PipelineSurfaceId id) const
		{
			return isDepthUsage(pipelineSurfaceUsage(id));
		}
		/// Dimensions from the live resolved surface spec (nullopt if disabled / zero extent).
		virtual optional<std::pair<uint32_t, uint32_t>> getPipelineSurfaceDimensions(PipelineSurfaceId id) const;
		/// Sync inputs with sceneW/H replaced by this frame's used scene size (dyn-res fraction).
		/// Drawable, shadow, enable flags, and SSAO divisors stay as last sync / allocation.
		PipelineSurfaceSyncInputs usedSceneSyncInputs();
		/// Catalog used extent for `id` (`MatchScene` / `MatchSceneDivided` track dyn-res).
		std::pair<uint32_t, uint32_t> usedPipelineSurfaceExtent(PipelineSurfaceId id);
		virtual bool isSceneMSAAEnabled() const { return false; }
		virtual bool isSwapchainMSAAEnabled() const { return false; }
		virtual bool isMultisampledColorAttachment(abstract_texture* texture) const { return false; }
		virtual pixel_format getDepthStencilFormat() const { return pixel_format::invalid; }

		/// Per-sync sizes / MSAA / cascades / present format from backend state.
		virtual PipelineSurfaceSyncInputs pipelineSurfaceSyncInputs() const { return {}; }
		/// Backend HW-negotiated formats for catalog format classes.
		virtual SurfaceCapabilityHints surfaceCapabilities() const { return {}; }
		/// Create / update / destroy pipeline surfaces from resolved specs (store + allocator).
		virtual bool ensurePipelineSurfaces(const ResolvedSurfaceTable& specs) = 0;
		/// Resolve catalog against sync inputs + capabilities, then ensure surfaces.
		bool syncPipelineSurfaces();

		/// Purge unused pooled framebuffers/FBOs after the frame accumulation window.
		/// Backends call releaseAll() at beginScreenFrame() and purgeFrameResources() at finish.
		virtual void purgeFrameResources() {}

		virtual optional<std::pair<uint32_t, uint32_t>> getRenderTargetDimensions(abstract_texture* texture) { return nullopt; }

		/// Dimensions of the scene area rendered this frame (the scene color target
		/// scaled by the dynamic render fraction), for the scene pass viewport and
		/// shader inputs that map gl_FragCoord within the scene pass. Falls back to
		/// the drawable size when no scene target exists.
		std::pair<uint32_t, uint32_t> getSceneRenderTargetDimensions();

		/// The mip LOD bias applied by material shaders when sampling textures
		/// (feeds the WZ_MIP_LOAD_BIAS uniform each frame)
		float getMipLodBias() const { return _mipLodBias.value_or(0.f); }
		void setMipLodBias(optional<float> bias) { _mipLodBias = bias; }

		static constexpr uint32_t minSceneRenderScalePercent = 10;
		static constexpr uint32_t maxSceneRenderScalePercent = 100;
		/// Percentage of the drawable size used for the scene render targets (100 = native)
		uint32_t getSceneRenderScalePercent() const { return _sceneRenderScalePercent; }
		/// Resize the scene render targets to a percentage of the drawable size.
		/// Backend overrides store the clamped value via this base implementation
		/// and then rebuild their scene targets to match.
		virtual bool setSceneRenderScale(uint32_t scalePercent)
		{
			_sceneRenderScalePercent = std::clamp(scalePercent, minSceneRenderScalePercent, maxSceneRenderScalePercent);
			return true;
		}
		static constexpr float minSceneRenderFraction = 0.5f;
		/// Dynamic resolution: the fraction of the scene render targets actually
		/// rendered to this frame. Changing it never reallocates targets and never
		/// rebuilds the render graph (the scene pass viewport, the scene shader
		/// dimensions, and the upscale constants all track it at execute time).
		float getSceneRenderFraction() const { return _sceneRenderFraction; }
		void setSceneRenderFraction(float fraction)
		{
			_sceneRenderFraction = std::clamp(fraction, minSceneRenderFraction, 1.f);
		}
		/// Marks dynamic resolution active. Backend overrides keep the FSR1 upscale
		/// chain and its intermediate surface alive even while the scene targets
		/// match the drawable size, so the pass topology stays stable per frame.
		virtual bool setSceneDynamicResolution(bool enabled)
		{
			_sceneDynamicResolution = enabled;
			return true;
		}
		bool sceneDynamicResolutionEnabled() const { return _sceneDynamicResolution; }

		/// The mip LOD bias for material shaders sampling in the scene pass, adding
		/// log2 of the effective scene render scale so texture detail matches the
		/// output size
		float getSceneMipLodBias() const
		{
			float bias = getMipLodBias();
			const float effectiveScale = (static_cast<float>(_sceneRenderScalePercent) / 100.f) * _sceneRenderFraction;
			if (effectiveScale < 1.f)
			{
				bias += std::log2(effectiveScale);
			}
			return bias;
		}

		/// A completed GPU frame timing measurement from timestamp queries
		struct GpuFrameTiming
		{
			/// The frame the measurement belongs to (current_FrameNum numbering)
			size_t frameNum = 0;
			/// GPU time between the frame's first and last rendering commands
			uint64_t durationNs = 0;
		};
		/// True when the backend can measure GPU frame time with timestamp queries
		virtual bool supportsGpuFrameTiming() const { return false; }
		/// Enable or disable per frame GPU timestamp queries.
		/// Results are read without stalling, so each measurement becomes
		/// available a few frames after the frame it measures.
		virtual bool setGpuFrameTimingEnabled(bool enabled) { return !enabled; }
		bool gpuFrameTimingEnabled() const { return _gpuFrameTimingEnabled; }
		/// The most recently completed measurement (compare frameNum to detect new samples)
		optional<GpuFrameTiming> getLastGpuFrameTiming() const { return _lastGpuFrameTiming; }

		/// GPU time per render pass: each execution batch of the render graph, from its start to its end
		struct GpuPassTimings
		{
			/// The frame the measurement belongs to (current_FrameNum numbering)
			size_t frameNum = 0;
			/// The batches in execution order (the passes sharing one render pass, joined by " + ")
			std::vector<std::string> names;
			std::vector<uint64_t> durationsNs;
			/// When each batch started, from when the first one did
			std::vector<uint64_t> startsNs;
		};
		static constexpr size_t GPU_PASS_TIMING_MAX_PASSES = 64;
		/// Enable or disable timing every render pass, every frame (debug: a timing overlay).
		/// As with the frame timing, results are read without stalling, a few frames after the frame
		/// they measure. At most GPU_PASS_TIMING_MAX_PASSES passes per frame are timed.
		virtual bool setGpuPassTimingEnabled(bool enabled) { return !enabled; }
		bool gpuPassTimingEnabled() const { return _gpuPassTimingEnabled; }
		/// The most recently completed measurement (compare frameNum to detect new samples)
		optional<GpuPassTimings> getLastGpuPassTimings() const { return _lastGpuPassTimings; }

		/// When a presented frame actually reached the display, as reported by the presentation engine
		struct PresentationTiming
		{
			/// Identifies the present (see lastPresentId()), increasing by one per present
			uint64_t presentId = 0;
			/// When the frame was first visible, in nanoseconds on the presentation engine's clock
			/// (only differences between reports are meaningful)
			uint64_t actualPresentTimeNs = 0;
		};
		/// True when the backend can report when presented frames reached the display
		virtual bool supportsPresentationTiming() const { return false; }
		/// Appends the presentation times reported since the last call, oldest first.
		/// Each frame is reported a few frames after it was presented, and some may never be.
		virtual void getPresentationTimings(std::vector<PresentationTiming>& out) { (void)out; }
		/// The id given to the most recent present (0 before the first)
		virtual uint64_t lastPresentId() const { return 0; }
		/// The display's refresh period in nanoseconds, if the backend knows it (0 otherwise)
		virtual uint64_t refreshDurationNs() { return 0; }

		/// How the reduced-resolution scene is upscaled to the drawable
		enum class scene_upscaling_mode : uint8_t
		{
			bilinear,
			fsr1,
		};
		scene_upscaling_mode getSceneUpscalingMode() const { return _sceneUpscalingMode; }
		/// Backend overrides store the value via this base implementation and rebuild
		/// their scene targets, creating or dropping the upscale intermediate surface.
		virtual bool setSceneUpscalingMode(scene_upscaling_mode mode)
		{
			_sceneUpscalingMode = mode;
			return true;
		}

		/// Sample color textures through the sRGB transfer function and light in linear space.
		///
		/// Reports the effective value, which is off unless HDR scene rendering is in effect (the tonemap
		/// encodes linear light for display) and every color texture format has an sRGB counterpart.
		bool linearLightingEnabled() const
		{
			return _linearLightingEnabled && hdrSceneInEffect() && _srgbColorFormatsComplete;
		}
		virtual bool setLinearLightingEnabled(bool enabled);

		/// Floating point scene color plus a tonemap pass, instead of writing display range directly
		bool hdrSceneEnabled() const { return _hdrSceneEnabled; }
		/// Whether HDR scene rendering is actually active. A backend falls back to a fixed point scene color,
		/// with no tonemap, when no floating point format is renderable at the sample count MSAA asked for.
		bool hdrSceneInEffect() const { return _hdrSceneEnabled && _floatSceneColorInUse; }
		/// Backend overrides store the value here and renegotiate the scene color format
		virtual bool setHdrSceneEnabled(bool enabled)
		{
			_hdrSceneEnabled = enabled;
			return true;
		}
		/// Whether the device can render the scene at floating point at the current sample count
		virtual bool floatSceneColorSupported() const { return false; }
		/// Whether turning on HDR Lighting would take effect on this device
		bool hdrLightingSupported() const { return floatSceneColorSupported() && _srgbColorFormatsComplete; }

		/// SMAA 1x post-process antialiasing over the scene color
		bool smaaEnabled() const { return _smaaEnabled; }
		/// Backend overrides store the value via this base implementation and rebuild
		/// their scene targets, creating or dropping the SMAA surfaces.
		virtual bool setSmaaEnabled(bool enabled)
		{
			_smaaEnabled = enabled;
			return true;
		}

		/// Commit SSAO/SSR/fog/range-ring catalog requests in one store. Backends rebuild surfaces.
		/// Scene prepass follows `prepassNeeds(cfg)` in pipelineSurfaceSyncInputs().
		virtual bool setSceneEffectSurfaces(SceneEffectSurfaces cfg)
		{
			storeSceneEffectSurfaces(cfg);
			return true;
		}
		/// Last committed catalog request (allocated surfaces, not raw gameplay config).
		SceneEffectSurfaces storedSceneEffectSurfaces() const { return _sceneEffectSurfaces; }

		/// Record draw commands for a compiled pass graph (beginPass / recordFunc / endPass).
		/// Does not submit, present, or advance the frame ring; piemode calls finishScreenFrame()
		/// afterward for GPU commit.
		virtual void executeCompiledRenderGraph(std::vector<RenderPassDesc>& passes,
			const PassGraphCompileResult& compileResult);
		/// Pre-warm backend pass resources after compile (e.g. Vulkan render-pass layout ids).
		virtual void warmCompiledRenderGraph(std::vector<RenderPassDesc>& passes,
			PassGraphCompileResult& compileResult);
		/// Pipeline prewarm (`PipelinePrewarmJob`): build pipelines ahead of their first use, for the render pass a
		/// compiled graph pass will run in. Between frames' recording only (not while a graph executes). Between
		/// begin and end, `pipeline_state_helper<...>::prewarm()` builds a pipeline for that pass
		/// (Vulkan: a pipeline belongs to its render pass's layout, so one bound in several passes is built for each)
		virtual bool beginPipelinePrewarm(const RenderPassDesc& pass, const CompiledPass& compiledPass) { return true; }
		virtual void prewarmPipeline(pipeline_state_object* pso) { }
		virtual void endPipelinePrewarm() { }
		/// When enabled, logs each pipeline built as it is first bound
		/// (one missing from its pass's declarations in `PassPipelineTable`)
		void setPipelineMissReporting(bool enabled) { _pipelineMissReporting = enabled; }
		bool pipelineMissReporting() const { return _pipelineMissReporting; }
		// Emit any out-of-graph pre-pass layout/sync barriers for a batch of passes (the passes
		// sharing one render pass). Called once before beginPass, outside any active render pass.
		virtual void emitPrePassBarriers(const ExecutionBatch& batch,
			const std::vector<CompiledPass>& compiledPasses) {}
		virtual void debugStringMarker(const char *str) = 0;
		virtual void debugSceneBegin(const char *descr) = 0;
		virtual void debugSceneEnd(const char *descr) = 0;
		virtual bool debugPerfAvailable() = 0;
		virtual bool debugPerfStart(size_t sample) = 0;
		virtual void debugPerfStop() = 0;
		virtual void debugPerfBegin(PERF_POINT pp, const char *descr) = 0;
		virtual void debugPerfEnd(PERF_POINT pp) = 0;
		virtual uint64_t debugGetPerfValue(PERF_POINT pp) = 0;
		virtual std::map<std::string, std::string> getBackendGameInfo() = 0;
		virtual const std::string& getFormattedRendererInfoString() const = 0;
		virtual BackendInfoForDisplay getBackendInfoForDisplay() = 0;
		virtual bool getScreenshot(std::function<void (std::unique_ptr<iV_Image>)> callback) = 0;
		virtual void handleWindowSizeChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight) = 0;
		virtual std::pair<uint32_t, uint32_t> getDrawableDimensions() = 0;
		virtual bool isYAxisInverted() const = 0;
		virtual bool shouldDraw() = 0;
		virtual void shutdown() = 0;
		virtual const size_t& current_FrameNum() const = 0;
		typedef std::function<void()> SetSwapIntervalCompletionHandler;
		virtual bool setSwapInterval(swap_interval_mode mode, const SetSwapIntervalCompletionHandler& completionHandler) = 0;
		virtual swap_interval_mode getSwapInterval() const = 0;
		virtual bool textureFormatIsSupported(pixel_format_target target, pixel_format format, pixel_format_usage::flags usage) = 0;
		// True if the backend never samples or reads back textures (the null backend)
		virtual bool discardsTextureData() const { return false; }
		virtual bool supportsMipLodBias() const = 0;
		virtual bool supports2DTextureArrays() const = 0;
		virtual bool supportsIntVertexAttributes() const = 0;
		virtual size_t maxFramesInFlight() const = 0;
		virtual lighting_constants getShadowConstants() = 0;
		virtual bool setShadowConstants(lighting_constants values) = 0;

		/// Monotonic counter bumped when render-graph topology inputs change (resize, depth passes, swapchain recreate, etc.).
		uint64_t getRenderGraphEpoch() const { return _renderGraphEpoch; }
		// tessellation shader support (primitive_type::patch_list_4 + TCS/TES pipeline stages)
		virtual bool supportsTessellationShaders() const { return false; }
		bool isComputePassActive() const { return _computePassActive; }
		/// Pass desc live for the current begin/record/end. Null when no pass is active.
		virtual const RenderPassDesc* activePassDesc() const { return nullptr; }
		// instanced rendering APIs
		virtual bool supportsInstancedRendering() = 0;
		virtual void draw_instanced(const std::size_t& offset, const std::size_t &count, const primitive_type &primitive, std::size_t instance_count) = 0;
		virtual void draw_elements_instanced(const std::size_t& offset, const std::size_t& count, const primitive_type& primitive, const index_type& index, std::size_t instance_count) = 0;
		// debug apis for recompiling pipelines
		virtual bool debugRecompileAllPipelines() = 0;
	public:
		// High-level API for getting a texture object from file / uncompressed bitmap
		gfx_api::texture* loadTextureFromFile(const char *filename, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1, bool quiet = false);
		gfx_api::texture* loadTextureFromUncompressedImage(iV_Image&& image, gfx_api::texture_type textureType, const std::string& filename, int maxWidth = -1, int maxHeight = -1);
		typedef std::function<std::unique_ptr<iV_Image> (int width, int height, int channels)> GenerateDefaultTextureFunc;
		LoadingTask<gfx_api::texture_array*> loadTextureArrayFromFiles(ResourceLoadingController& controller, const std::vector<WzString>& filenames, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1, const GenerateDefaultTextureFunc& defaultTextureGenerator = nullptr, const std::string& debugName = "");
		gfx_api::texture_array* loadTextureArrayFromFilesBlocking(const std::vector<WzString>& filenames, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1, const GenerateDefaultTextureFunc& defaultTextureGenerator = nullptr, const std::string& debugName = "");

		bool loadTextureArrayLayerFromBaseImages(gfx_api::texture_array& array, size_t layer, const std::vector<std::unique_ptr<iV_BaseImage>>& images, const std::string& filename, int maxWidth = -1, int maxHeight = -1);

		optional<unsigned int> getClosestSupportedUncompressedImageFormatChannels(pixel_format_target target, unsigned int channels);
		gfx_api::pixel_format bestUncompressedPixelFormat(gfx_api::pixel_format_target target, gfx_api::texture_type textureType);

		gfx_api::texture* createTextureForCompatibleImageUploads(const size_t& mipmap_count, const iV_Image& bitmap, const std::string& filename);

	protected:
		// True while executeCompiledRenderGraph() is running. Draw/bind APIs must only be called from record callbacks.
		bool renderGraphExecuting() const { return _renderGraphExecuting; }
		void setRenderGraphExecuting(bool executing) { _renderGraphExecuting = executing; }
		void setComputePassActive(bool active) { _computePassActive = active; }
		void bumpRenderGraphEpoch() { ++_renderGraphEpoch; }

		static SceneEffectSurfaces normalizeSceneEffectSurfaces(SceneEffectSurfaces cfg)
		{
			auto normalizeBlurResolution = [](BlurResolution& resolution) {
				resolution.generateDivisor = std::max(resolution.generateDivisor, 1u);
				resolution.blurDivisor = std::max(resolution.blurDivisor, resolution.generateDivisor);
			};
			normalizeBlurResolution(cfg.ssaoResolution);
			normalizeBlurResolution(cfg.ssrResolution);
			normalizeBlurResolution(cfg.contactShadowsResolution);
			return cfg;
		}
		void storeSceneEffectSurfaces(SceneEffectSurfaces cfg)
		{
			_sceneEffectSurfaces = normalizeSceneEffectSurfaces(cfg);
		}

		// GPU frame timing state maintained by the backends
		bool _gpuFrameTimingEnabled = false;
		optional<GpuFrameTiming> _lastGpuFrameTiming;
		bool _gpuPassTimingEnabled = false;
		optional<GpuPassTimings> _lastGpuPassTimings;
		/// The execution batch beginPass starts (set by executeCompiledRenderGraph, for the pass timing's names)
		std::string _gpuPassTimingBatchName;

	protected:
		/// Called by backends to report pipeline builds when first bound (logs when miss reporting is on)
		void reportPipelineBuiltOnFirstUse(const pipeline_create_info& createInfo, optional<size_t> renderPass) const;

		/// Called by backends where the per-frame uniform storage rotates
		/// (This is what makes every reference from the previous frame stale)
		void advanceFrameUniformGeneration()
		{
			if (++_frameUniformGeneration == 0) { _frameUniformGeneration = 1; } // zero means invalid
		}

	private:
		bool _pipelineMissReporting = false;
		HistoryRegistry _historyRegistry;
		uint32_t _frameUniformGeneration = 0;
		bool _renderGraphExecuting = false;
		bool _computePassActive = false;
		uint64_t _renderGraphEpoch = 1;
		bool _screenGeometryDirty = true;
		optional<float> _mipLodBias;
		uint32_t _sceneRenderScalePercent = 100;
		scene_upscaling_mode _sceneUpscalingMode = scene_upscaling_mode::bilinear;
		bool _smaaEnabled = false;
		bool _hdrSceneEnabled = false;
		bool _floatSceneColorInUse = false;
		bool _loggedNoFloatSceneColor = false;
		bool _srgbColorFormatsComplete = false;
		bool _linearLightingEnabled = false;
		SceneEffectSurfaces _sceneEffectSurfaces;
		float _sceneRenderFraction = 1.f;
		bool _sceneDynamicResolution = false;
		/// Record whether the scene color format the backend settled on is floating point
		void updateFloatSceneColorInUse(bool inUse);
		/// Scan the color texture formats the device carries, for both lighting modes
		void initColorTextureFormats();
		virtual bool _initialize(const backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode mode, optional<float> mipLodBias, uint32_t depthMapResolution) = 0;
	};

	/// The format a color texture is sampled through: its sRGB counterpart while linear lighting is on, so
	/// the hardware decodes it. Returns `format` where there is no counterpart or the device cannot sample it.
	pixel_format colorTextureFormat(pixel_format_target target, pixel_format format);

	/// The best color format a scan found, and the best one whose sRGB counterpart the device also carries
	struct color_format_choice
	{
		optional<pixel_format> plain;
		optional<pixel_format> srgb;
		/// The format for the current lighting mode
		optional<pixel_format> forCurrentLighting() const;
		/// False when a format was found but no sRGB version of it
		bool srgbComplete() const { return !plain.has_value() || srgb.has_value(); }
	};

	/// True while every color texture format this device would use has an sRGB counterpart it can sample
	bool srgbColorTextureFormatsComplete();

	/// Log the first color texture that loads without an sRGB format while linear lighting is on
	void noteColorTextureFormat(pixel_format format, const std::string& filename);

	// Clean, display-friendly identity of the active backend (see
	// BackendInfoForDisplay). Requires an initialized gfx context.
	BackendInfoForDisplay getBackendInfoForDisplay();

	// High-level API for getting an uncompressed image (iV_Image) from a file
	std::unique_ptr<iV_Image> loadUncompressedImageFromFile(const char *filename, gfx_api::pixel_format_target target, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1, bool forceRGBA8 = false);

	WzString imageLoadFilenameFromInputFilename(const WzString& filename);
	bool checkImageFilesWouldLoadFromSameParentMountPath(const std::vector<WzString>& filenames, bool ignoreNotFound);

	// Per-texture compression overrides
	bool loadTextureCompressionOverrides();
	optional<max_texture_compression_level> getMaxTextureCompressionLevelOverride(const std::string& filename);

	template<std::size_t id, vertex_attribute_type type, std::size_t offset>
	struct vertex_attribute_description
	{
		static vertex_buffer_input get_desc()
		{
			return vertex_buffer_input{id, type, offset};
		}
	};

	/**
	 * A struct templated by a tuple.
	 * Describes a buffer input.
	 * input_description describes the various vertex attributes fetched from this buffer.
	 */
	template<std::size_t stride, vertex_attribute_input_rate rate, typename... input_description>
	struct vertex_buffer_description
	{
		static vertex_buffer get_desc()
		{
			return { stride, rate, { input_description::get_desc()...} };
		}
	};

	inline constexpr char kSampler_Texture[] = "Texture";
	inline constexpr char kSampler_TextureTcmask[] = "TextureTcmask";
	inline constexpr char kSampler_TextureNormal[] = "TextureNormal";
	inline constexpr char kSampler_TextureSpecular[] = "TextureSpecular";
	inline constexpr char kSampler_shadowMap[] = "shadowMap";
	inline constexpr char kSampler_contactShadowTex[] = "contactShadowTex";
	inline constexpr char kSampler_lightmap_tex[] = "lightmap_tex";
	inline constexpr char kSampler_groundTex[] = "groundTex";
	inline constexpr char kSampler_groundNormal[] = "groundNormal";
	inline constexpr char kSampler_groundSpecular[] = "groundSpecular";
	inline constexpr char kSampler_groundHeight[] = "groundHeight";
	inline constexpr char kSampler_decalTex[] = "decalTex";
	inline constexpr char kSampler_decalNormal[] = "decalNormal";
	inline constexpr char kSampler_decalSpecular[] = "decalSpecular";
	inline constexpr char kSampler_decalHeight[] = "decalHeight";
	inline constexpr char kSampler_terrainBakedHeight[] = "terrainBakedHeight";
	inline constexpr char kSampler_terrainBakedOffset[] = "terrainBakedOffset";
	inline constexpr char kSampler_terrainBakedNormal[] = "terrainBakedNormal";
	inline constexpr char kSampler_tex1[] = "tex1";
	inline constexpr char kSampler_tex2[] = "tex2";
	inline constexpr char kSampler_tex[] = "tex";
	inline constexpr char kSampler_tex_nm[] = "tex_nm";
	inline constexpr char kSampler_tex_sm[] = "tex_sm";
	inline constexpr char kSampler_theTexture[] = "theTexture";
	inline constexpr char kSampler_theTextureArray[] = "theTexture";
	inline constexpr char kSampler_colorTex[] = "colorTex";
	inline constexpr char kSampler_edgesTex[] = "edgesTex";
	inline constexpr char kSampler_areaTex[] = "areaTex";
	inline constexpr char kSampler_searchTex[] = "searchTex";
	inline constexpr char kSampler_blendTex[] = "blendTex";
	inline constexpr char kSampler_depthTexture[] = "depthTexture";
	inline constexpr char kSampler_normalsTexture[] = "normalsTexture";
	inline constexpr char kSampler_noiseTexture[] = "noiseTexture";
	inline constexpr char kSampler_occlusionTexture[] = "occlusionTexture";
	inline constexpr char kSampler_sceneTexture[] = "sceneTexture";
	inline constexpr char kSampler_bloomTexture[] = "bloomTexture";
	inline constexpr char kSampler_ssaoTexture[] = "ssaoTexture";
	inline constexpr char kSampler_prepassNormals[] = "prepassNormals";
	inline constexpr char kSampler_prepassDepth[] = "prepassDepth";
	inline constexpr char kSampler_rangeRingSdf[] = "rangeRingSdf";
	inline constexpr char kSampler_sourceTexture[] = "sourceTexture";
	inline constexpr char kSampler_skyboxTexture[] = "skyboxTexture";
	inline constexpr char kSampler_ssrTexture[] = "ssrTexture";

	template<std::size_t texture_unit, sampler_type sampler, const char* glsl_name,
		pixel_format_target target = pixel_format_target::texture_2d,
		border_color border = border_color::none,
		shader_stage stage = shader_stage::fragment>
	struct texture_description
	{
		static constexpr shader_stage sampled_stage = stage;

		static texture_input get_desc()
		{
			return texture_input{ texture_unit, sampler, target, border, stage, glsl_name };
		}
	};

	/// A texture sampled by the tessellation evaluation stage
	template<std::size_t texture_unit, sampler_type sampler, const char* glsl_name,
		pixel_format_target target = pixel_format_target::texture_2d,
		border_color border = border_color::none>
	using tess_texture_description = texture_description<texture_unit, sampler, glsl_name, target, border, shader_stage::tessellation_evaluation>;

	template<REND_MODE render_mode, DEPTH_MODE depth_mode, uint8_t output_mask, polygon_offset offset, stencil_mode stencil, cull_mode cull>
	struct rasterizer_state
	{
		static state_description get()
		{
			return state_description{ render_mode, depth_mode, output_mask, offset, stencil, cull };
		}
	};

	template<SHADER_MODE T>
	struct constant_buffer_type {};

	template<typename T>
	struct uniform_block_name
	{
		static constexpr const char* value = "cbuffer";
	};

	// Debug builds check that depth-format textures are only bound to depth_map or nearest_depth slots
#if !defined(WZ_GFX_API_DEPTH_SLOT_CHECKS)
#  if !defined(NDEBUG)
#    define WZ_GFX_API_DEPTH_SLOT_CHECKS 1
#  else
#    define WZ_GFX_API_DEPTH_SLOT_CHECKS 0
#  endif
#endif

	inline void check_depth_texture_slots(const std::vector<texture_input>& texture_descs, const std::vector<abstract_texture*>& textures)
	{
		for (size_t i = 0; i < textures.size() && i < texture_descs.size(); ++i)
		{
			if (textures[i] == nullptr || !textures[i]->isDepthFormat())
			{
				continue;
			}
			ASSERT(texture_descs[i].target == pixel_format_target::depth_map || texture_descs[i].sampler == sampler_type::nearest_depth,
				   "Depth-format texture bound to texture slot %zu, which is declared neither pixel_format_target::depth_map nor sampler_type::nearest_depth", texture_descs[i].id);
		}
	}

	template<typename rasterizer, primitive_type primitive, index_type index, typename uniform_inputs, typename vertex_buffer_inputs, typename texture_inputs, SHADER_MODE shader>
	struct pipeline_state_helper
	{
		using texture_tuple = texture_inputs;

		static pipeline_state_helper<rasterizer, primitive, index, uniform_inputs, vertex_buffer_inputs, texture_inputs, shader>& get()
		{
			static pipeline_state_helper < rasterizer, primitive, index, uniform_inputs, vertex_buffer_inputs, texture_inputs, shader> object;
			return object;
		}

		void bind()
		{
			ASSERT(!gfx_api::context::get().isComputePassActive(), "graphics bind during a compute pass");
			if (this->nextpso != nullptr && !this->nextpso->broken)
			{
				if (this->pso != nullptr) delete this->pso;
				this->pso = this->nextpso;
				this->nextpso = nullptr;
			}
			gfx_api::context::get().bind_pipeline(pso, std::tuple_size<texture_inputs>::value == 0);
		}

		template<typename... Args>
		void bind_vertex_buffers(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<vertex_buffer_inputs>::value, "Wrong number of vertex buffer");
			gfx_api::context::get().bind_vertex_buffers(0, { std::make_tuple(args, 0)... });
		}

		template<typename... Args>
		void unbind_vertex_buffers(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<vertex_buffer_inputs>::value, "Wrong number of vertex buffer");
			gfx_api::context::get().unbind_vertex_buffers(0, { std::make_tuple(args, 0)... });
		}

		template<typename...Args>
		void bind_textures(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<texture_inputs>::value, "Wrong number of textures");
#if WZ_GFX_API_DEPTH_SLOT_CHECKS
			check_depth_texture_slots(texture_descriptions(), { args... });
#endif
			gfx_api::context::get().bind_textures(texture_descriptions(), { args... });
		}

		void bind_constants(const constant_buffer_type<shader>& data)
		{
			// Vulkan: Many platforms have a maxUniformBufferRange of 64k
			// - see: https://vulkan.gpuinfo.org/displaydevicelimit.php?name=maxUniformBufferRange
			static_assert(sizeof(constant_buffer_type<shader>) <= 65536, "Constant buffer size exceeds 64k");

			gfx_api::context::get().set_constants(static_cast<const void*>(&data), sizeof(constant_buffer_type<shader>));
		}

		template<typename...Args>
		void set_uniforms(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<uniform_inputs>::value, "Wrong number of uniform inputs");
			gfx_api::context::get().set_uniforms(0, { std::make_tuple(static_cast<const void*>(&args), sizeof(args))... });
		}

		template<typename...Args>
		void set_uniforms_at(const size_t& first, Args&&... args)
		{
			gfx_api::context::get().set_uniforms(first, { std::make_tuple(static_cast<const void*>(&args), sizeof(args))... });
		}

		/// Set the leading `size` bytes of one block, (for a block whose trailing array the shader declares shorter than the reservation)
		template<size_t slot, typename T>
		void set_uniforms_at(const T& data, size_t size)
		{
			static_assert(slot < std::tuple_size<uniform_inputs>::value, "Uniform slot is out of range for this pipeline");
			static_assert(std::is_same<typename std::tuple_element<slot, uniform_inputs>::type, T>::value, "Wrong uniform block type for this slot");
			ASSERT(size <= sizeof(T), "size (%zu) exceeds the block (%zu)", size, sizeof(T));
			gfx_api::context::get().set_uniforms(slot, { std::make_tuple(static_cast<const void*>(&data), size) });
		}

		/// Set one block by value
		template<size_t slot, typename T>
		void set_uniforms_at(const T& data)
		{
			static_assert(slot < std::tuple_size<uniform_inputs>::value, "Uniform slot is out of range for this pipeline");
			static_assert(std::is_same<typename std::tuple_element<slot, uniform_inputs>::type, T>::value, "Wrong uniform block type for this slot");
			gfx_api::context::get().set_uniforms(slot, { std::make_tuple(static_cast<const void*>(&data), sizeof(T)) });
		}

		/// Bind a block already uploaded for this frame
		template<size_t slot, typename T>
		void set_uniforms_at(const frame_uniform_block_ref<T>& ref)
		{
			static_assert(slot < std::tuple_size<uniform_inputs>::value, "Uniform slot is out of range for this pipeline");
			static_assert(std::is_same<typename std::tuple_element<slot, uniform_inputs>::type, T>::value, "Wrong uniform block type for this slot");
			gfx_api::context::get().set_frame_uniform_at(slot, ref.allocation(), std::type_index(typeid(T)));
		}

		void draw(const std::size_t& count, const std::size_t& offset)
		{
			context::get().draw(offset, count, primitive);
		}

		void draw_elements(const std::size_t& count, const std::size_t& offset)
		{
			context::get().draw_elements(offset, count, primitive, index);
		}

		void draw_instanced(const std::size_t& count, const std::size_t& offset, const std::size_t& instance_count)
		{
			context::get().draw_instanced(offset, count, primitive, instance_count);
		}

		void draw_elements_instanced(const std::size_t& count, const std::size_t& offset, const std::size_t& instance_count)
		{
			context::get().draw_elements_instanced(offset, count, primitive, index, instance_count);
		}

		bool recompile()
		{
			ASSERT(!shader_is_compute(shader_catalog(shader)), "graphics pipeline cannot use a compute shader");
			nextpso = gfx_api::context::get().build_pipeline(pso, pipeline_create_info(rasterizer::get(), shader, primitive, index, untuple_typeinfo(uniform_inputs{}), texture_descriptions(), untuple<vertex_buffer>(vertex_buffer_inputs{}), untuple_block_names(uniform_inputs{})));
			return nextpso != nullptr && !nextpso->broken;
		}

		bool isBroken()
		{
			return nextpso ? nextpso->broken : pso->broken;
		}

		/// Build this pipeline ahead of its first use: for the pass being prewarmed (`context::beginPipelinePrewarm`)
		static void prewarm()
		{
			auto& helper = get();
			pipeline_state_object* built = helper.nextpso ? helper.nextpso : helper.pso;
			if (built != nullptr && !built->broken)
			{
				gfx_api::context::get().prewarmPipeline(built);
			}
		}

	private:
		pipeline_state_object* pso = nullptr;
		pipeline_state_object* nextpso = nullptr;

		pipeline_state_helper()
		{
			recompile();
		}

//		// Requires C++14 (+)
//		template<typename...Args>
//		auto untuple(const std::tuple<Args...>&)
//		{
//			auto type_holder = { Args::get_desc()... };
//			using output_type = decltype(type_holder);
//			return std::vector<typename output_type::value_type>(type_holder);
//		}
//
//		std::vector<gfx_api::texture_input> untuple(const std::tuple<>&)
//		{
//			return std::vector<gfx_api::texture_input>{};
//		}

		// C++11, but requires specifying Output type
		template<typename Output, typename...Args>
		static std::vector<Output> untuple(const std::tuple<Args...>&)
		{
			return std::vector<Output>({ Args::get_desc()... });
		}

		// The texture descriptors are built purely from texture_inputs' template arguments
		// (texture_description::get_desc() is static and returns its own non-type parameters), so they
		// are identical for every draw through this pipeline. Build the list once per instantiation
		// rather than allocating a fresh vector on every bind_textures() call.
		static const std::vector<texture_input>& texture_descriptions()
		{
			static const std::vector<texture_input> descriptions = untuple<texture_input>(texture_inputs{});
			return descriptions;
		}

		template<typename...Args>
		std::vector<std::type_index> untuple_typeinfo(const std::tuple<Args...>&) const
		{
			return std::vector<std::type_index>({ std::type_index(typeid(Args))... });
		}

		template<typename...Args>
		static std::vector<const char*> untuple_block_names(const std::tuple<Args...>&)
		{
			return std::vector<const char*>({ uniform_block_name<Args>::value... });
		}
	};

	template<std::size_t slot, const char* glsl_name>
	struct storage_image_description
	{
		static constexpr std::size_t binding = kStorageImageBindingBase + slot;
		static storage_image_input get_desc()
		{
			static_assert(slot < kMaxComputeSlotsPerKind, "storage image slot would overlap the storage buffer bindings");
			return storage_image_input{ slot, binding, glsl_name };
		}
	};

	template<std::size_t slot, const char* glsl_name>
	struct storage_buffer_description
	{
		static constexpr std::size_t binding = kStorageBufferBindingBase + slot;
		static storage_buffer_input get_desc()
		{
			static_assert(slot < kMaxComputeSlotsPerKind, "storage buffer slot is out of range");
			return storage_buffer_input{ slot, binding, glsl_name };
		}
	};

	template<typename... Ts>
	struct sampled_inputs_are_compute : std::integral_constant<bool,
		(... && (Ts::sampled_stage == shader_stage::compute))> {};

	template<>
	struct sampled_inputs_are_compute<> : std::true_type {};

	template<typename Tuple>
	struct tuple_sampled_are_compute;

	template<typename... Ts>
	struct tuple_sampled_are_compute<std::tuple<Ts...>> : sampled_inputs_are_compute<Ts...> {};

	template<typename UniformInputs, typename SampledInputs, typename StorageImageInputs, typename StorageBufferInputs, SHADER_MODE Shader>
	struct compute_pipeline_helper
	{
		static compute_pipeline_helper& get()
		{
			static compute_pipeline_helper object;
			return object;
		}

		void bind()
		{
			ASSERT(gfx_api::context::get().isComputePassActive(), "compute bind outside a compute pass");
			if (this->nextpso != nullptr && !this->nextpso->broken)
			{
				if (this->pso != nullptr)
				{
					delete this->pso;
				}
				this->pso = this->nextpso;
				this->nextpso = nullptr;
			}
			ASSERT_OR_RETURN(, pso != nullptr && !pso->broken, "compute pipeline failed to build");
			gfx_api::context::get().bind_compute_pipeline(pso);
		}

		template<typename... Args>
		void bind_textures(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<SampledInputs>::value, "Wrong number of textures");
			ASSERT(gfx_api::context::get().isComputePassActive(), "bind_textures outside a compute pass");
			if constexpr (sizeof...(args) > 0)
			{
				const abstract_texture* bound[] = { args... };
				if (!computePassDeclares(bound, sizeof...(args), true))
				{
					return;
				}
			}
			auto* compute = dynamic_cast<compute_pipeline_state_object*>(pso);
			ASSERT_OR_RETURN(, compute != nullptr && !compute->broken, "compute pipeline is not bound");
			compute->bind_sampled_textures(sampled_descriptions(), { args... });
		}

		template<typename... Args>
		void bind_storage_images(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<StorageImageInputs>::value, "Wrong number of storage images");
			ASSERT(gfx_api::context::get().isComputePassActive(), "bind_storage_images outside a compute pass");
			if constexpr (sizeof...(args) > 0)
			{
				const abstract_texture* bound[] = { args... };
				if (!computePassDeclares(bound, sizeof...(args), false))
				{
					return;
				}
			}
			auto* compute = dynamic_cast<compute_pipeline_state_object*>(pso);
			ASSERT_OR_RETURN(, compute != nullptr && !compute->broken, "compute pipeline is not bound");
			compute->bind_storage_images(storage_image_descriptions(), { args... });
		}

		template<typename... Args>
		void bind_storage_buffers(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<StorageBufferInputs>::value, "Wrong number of storage buffers");
			ASSERT(gfx_api::context::get().isComputePassActive(), "bind_storage_buffers outside a compute pass");
			if constexpr (sizeof...(args) > 0)
			{
				const buffer* bound[] = { args... };
				const RenderPassDesc* pass = gfx_api::context::get().activePassDesc();
				ASSERT(pass != nullptr, "bind_storage_buffers without an active pass");
				if (pass == nullptr)
				{
					return;
				}
				for (const buffer* buf : bound)
				{
					bool declared = false;
					for (const ComputeBufferUse& entry : pass->storageBuffers)
					{
						if (entry.buf == buf && buf != nullptr)
						{
							declared = true;
							break;
						}
					}
					ASSERT(declared, "storage buffer is not declared on the compute pass");
					if (!declared)
					{
						return;
					}
				}
			}
			auto* compute = dynamic_cast<compute_pipeline_state_object*>(pso);
			ASSERT_OR_RETURN(, compute != nullptr && !compute->broken, "compute pipeline is not bound");
			compute->bind_storage_buffers(storage_buffer_descriptions(), { args... });
		}

	private:
		static bool computePassDeclares(const abstract_texture* const* bound, size_t count, bool sampled)
		{
			if (count == 0)
			{
				return true;
			}
			const RenderPassDesc* pass = gfx_api::context::get().activePassDesc();
			ASSERT(pass != nullptr, "compute bind without an active pass");
			if (pass == nullptr)
			{
				return false;
			}
			const std::vector<ComputeImageUse>& declared = sampled ? pass->sampledInputs : pass->storageImages;
			for (size_t i = 0; i < count; ++i)
			{
				bool found = false;
				for (const ComputeImageUse& image : declared)
				{
					if (image.texture == bound[i] && image.texture != nullptr)
					{
						found = true;
						break;
					}
				}
				ASSERT(found, "compute image is not declared on the pass");
				if (!found)
				{
					return false;
				}
			}
			return true;
		}

	public:

		template<typename... Args>
		void set_uniforms(Args&&... args)
		{
			static_assert(sizeof...(args) == std::tuple_size<UniformInputs>::value, "Wrong number of uniform inputs");
			gfx_api::context::get().set_uniforms(0, { std::make_tuple(static_cast<const void*>(&args), sizeof(args))... });
		}

		template<typename... Args>
		void set_uniforms_at(const size_t& first, Args&&... args)
		{
			gfx_api::context::get().set_uniforms(first, { std::make_tuple(static_cast<const void*>(&args), sizeof(args))... });
		}

		template<size_t slot, typename T>
		void set_uniforms_at(const T& data, size_t size)
		{
			static_assert(slot < std::tuple_size<UniformInputs>::value, "Uniform slot is out of range for this pipeline");
			static_assert(std::is_same<typename std::tuple_element<slot, UniformInputs>::type, T>::value, "Wrong uniform block type for this slot");
			ASSERT(size <= sizeof(T), "size (%zu) exceeds the block (%zu)", size, sizeof(T));
			gfx_api::context::get().set_uniforms(slot, { std::make_tuple(static_cast<const void*>(&data), size) });
		}

		template<size_t slot, typename T>
		void set_uniforms_at(const T& data)
		{
			static_assert(slot < std::tuple_size<UniformInputs>::value, "Uniform slot is out of range for this pipeline");
			static_assert(std::is_same<typename std::tuple_element<slot, UniformInputs>::type, T>::value, "Wrong uniform block type for this slot");
			gfx_api::context::get().set_uniforms(slot, { std::make_tuple(static_cast<const void*>(&data), sizeof(T)) });
		}

		template<size_t slot, typename T>
		void set_uniforms_at(const frame_uniform_block_ref<T>& ref)
		{
			static_assert(slot < std::tuple_size<UniformInputs>::value, "Uniform slot is out of range for this pipeline");
			static_assert(std::is_same<typename std::tuple_element<slot, UniformInputs>::type, T>::value, "Wrong uniform block type for this slot");
			gfx_api::context::get().set_frame_uniform_at(slot, ref.allocation(), std::type_index(typeid(T)));
		}

		void dispatch(uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ = 1)
		{
			ASSERT(gfx_api::context::get().isComputePassActive(), "dispatch outside a compute pass");
			gfx_api::context::get().dispatch_compute(groupsX, groupsY, groupsZ);
		}

		void dispatch_covering(uint32_t threadsX, uint32_t threadsY, uint32_t threadsZ = 1)
		{
			ASSERT(threadsX >= 1 && threadsY >= 1 && threadsZ >= 1, "compute dispatch axis is 0");
			const shader_local_size local = shader_catalog(Shader).local_size;
			dispatch(groups(threadsX, local.x), groups(threadsY, local.y), groups(threadsZ, local.z));
		}

		/// Build this pipeline ahead of its first use
		static void prewarm()
		{
			get();
		}

		bool recompile()
		{
			ASSERT(shader_is_compute(shader_catalog(Shader)), "compute_pipeline_helper requires a compute catalog row");
			// texture_input and the storage inputs have const members, so the vectors are copy-constructed, not assigned.
			compute_pipeline_create_info info{
				Shader,
				untuple_typeinfo(UniformInputs{}),
				untuple_block_names(UniformInputs{}),
				sampled_descriptions(),
				storage_image_descriptions(),
				storage_buffer_descriptions()
			};
			for (size_t i = 0; i < info.sampled.size(); ++i)
			{
				ASSERT(info.sampled[i].id == i, "Sampled texture %zu declares unit %zu", i, info.sampled[i].id);
				ASSERT(info.sampled[i].id < kMaxComputeSlotsPerKind, "Sampled texture unit %zu is out of range", info.sampled[i].id);
				ASSERT(info.sampled[i].stage == shader_stage::compute, "Compute sampled texture must use shader_stage::compute");
			}
			// Every handle the helper holds names the same backend pipeline, so a pending one can serve as
			// `existing` before the first bind.
			pipeline_state_object* existing = (pso != nullptr) ? pso : nextpso;
			pipeline_state_object* built = gfx_api::context::get().build_compute_pipeline(existing, info);
			const bool ok = built != nullptr && !built->broken;
			if (!ok && nextpso != nullptr && !nextpso->broken)
			{
				// Keep a working rebuild that is still waiting for bind().
				delete built;
				return false;
			}
			// bind() never swaps in a failed attempt, so it's deleted here.
			delete nextpso;
			nextpso = built;
			return ok;
		}

	private:
		static_assert(tuple_sampled_are_compute<SampledInputs>::value, "compute sampled textures must use shader_stage::compute");

		pipeline_state_object* pso = nullptr;
		pipeline_state_object* nextpso = nullptr;

		compute_pipeline_helper()
		{
			recompile();
		}

		static uint32_t groups(uint32_t threads, uint32_t local)
		{
			ASSERT(local > 0, "compute local size is 0");
			return (threads + local - 1u) / local;
		}

		template<typename Output, typename... Args>
		static std::vector<Output> untuple(const std::tuple<Args...>&)
		{
			return std::vector<Output>({ Args::get_desc()... });
		}

		static const std::vector<texture_input>& sampled_descriptions()
		{
			static const std::vector<texture_input> descriptions = untuple<texture_input>(SampledInputs{});
			return descriptions;
		}

		static const std::vector<storage_image_input>& storage_image_descriptions()
		{
			static const std::vector<storage_image_input> descriptions = untuple<storage_image_input>(StorageImageInputs{});
			return descriptions;
		}

		static const std::vector<storage_buffer_input>& storage_buffer_descriptions()
		{
			static const std::vector<storage_buffer_input> descriptions = untuple<storage_buffer_input>(StorageBufferInputs{});
			return descriptions;
		}

		template<typename... Args>
		std::vector<std::type_index> untuple_typeinfo(const std::tuple<Args...>&) const
		{
			return std::vector<std::type_index>({ std::type_index(typeid(Args))... });
		}

		template<typename... Args>
		static std::vector<const char*> untuple_block_names(const std::tuple<Args...>&)
		{
			return std::vector<const char*>({ uniform_block_name<Args>::value... });
		}
	};

	constexpr std::size_t position = 0;
	constexpr std::size_t texcoord = 1;
	constexpr std::size_t color = 2;
	constexpr std::size_t normal = 3;
	constexpr std::size_t tangent = 4;

	// for new terrain shader
	constexpr std::size_t terrain_tileNo = 5;
	constexpr std::size_t terrain_grounds = 6;
	constexpr std::size_t terrain_groundWeights = 7;

	// for instanced model rendering
	constexpr std::size_t instance_modelMatrix = 5;
	constexpr std::size_t instance_packedValues = 9;
	constexpr std::size_t instance_Colour = 10;
	constexpr std::size_t instance_TeamColour = 11;

	using notexture = std::tuple<>;

	// NOTE: Be very careful changing these constant_buffer_type structs;
	//		 they must match std140 layout rules (see: the Vulkan shaders)

	/// How a forward transparent shader composes atmospheric fog into its source value.
	/// Opaque draws keep this disabled because the fullscreen FogApply pass owns their fog.
	enum class ForwardFogOutput : int32_t
	{
		Disabled = 0,
		StraightAlpha = 1,
		Premultiplied = 2,
		Additive = 3,
	};

	// Only change once per frame
	struct Draw3DShapeGlobalUniforms
	{
		glm::mat4 ProjectionMatrix;
		glm::mat4 ViewMatrix;
		glm::mat4 ShadowMapMVPMatrix;
		glm::vec4 cameraPos; // in world space
		glm::vec4 sunPos; // in world space
		glm::vec4 sceneColor;
		glm::vec4 ambient;
		glm::vec4 diffuse;
		glm::vec4 specular;
		glm::vec4 fogColor;
		glm::vec4 fogRange; // x = begin, y = end, z = forward fog enabled, w = padding
		float timeState; // graphicsCycle
		float mipLoadBias;
		/// Gain on additive effects' bright cores (0 = none)
		float additiveCoreBoost = 0.f;
		float pad1 = 0.f;
	};

	// Only change per mesh
	struct Draw3DShapePerMeshUniforms
	{
		int tcmask;
		int normalMap;
		int specularMap;
		int hasTangents;
		int fogOutput;
		/// 1 where the result goes straight to the display rather than through the scene tonemap
		int encodeOutput;
		/// 1 when linear lighting is on
		int linearLighting;
	};

	// Change per instance of mesh
	struct Draw3DShapePerInstanceUniforms
	{
		glm::mat4 ModelMatrix;
		glm::mat4 NormalMatrix;
		glm::vec4 colour;
		glm::vec4 teamcolour;
		float shaderStretch;
		float animFrameNumber;
		int ecmState;
		int alphaTest;
	};

	template<>
	struct uniform_block_name<Draw3DShapeGlobalUniforms>
	{
		static constexpr const char* value = "globaluniforms";
	};
	template<>
	struct uniform_block_name<Draw3DShapePerMeshUniforms>
	{
		static constexpr const char* value = "meshuniforms";
	};
	template<>
	struct uniform_block_name<Draw3DShapePerInstanceUniforms>
	{
		static constexpr const char* value = "instanceuniforms";
	};

	// The minimum, and the std140 layout of the block below.
	// (A uniform block is guaranteed only 16 KB, which these very nearly fill.)
	constexpr size_t max_lights = 128;
	constexpr size_t max_indexed_lights = 512;
	constexpr size_t bucket_dimension = 8;

	/// How many lights the active transport can carry.
	/// On the uniform block transport, this is equal to the constants above.
	/// On buffer transports it is larger.
	struct light_capacity
	{
		size_t maxLights = max_lights;
		bool usesLightGrid = false; ///< the shaders look lights up by map tile (buffer transports), not by screen bucket
	};
	const light_capacity& activeLightCapacity();
	void setActiveLightCapacity(const light_capacity& capacity);

	/// What the shaders need to find a fragment's list of lights:
	/// - by its place on the screen: the start and the length of each bucket's list
	/// - by its place on the map: LightGrid::area(), then LightGrid::cellSize()
	using light_lookup_table = std::array<glm::ivec4, bucket_dimension * bucket_dimension>;

	/// Bytes of a globals block that are actually in use.
	/// Only the active part of the trailing light lookup counts.
	template<typename T>
	size_t globals_block_active_size()
	{
		const size_t entries = activeLightCapacity().usesLightGrid ? 2 : std::tuple_size<light_lookup_table>::value;
		return offsetof(T, lightLookup) + entries * sizeof(glm::ivec4);
	}

	// Only change once per frame
	// Declared and bound only on the uniform block transport - the other transports fetch these from a buffer.
	// The light lookup lives in the per-pipeline globals.
	struct PointLightsUniforms
	{
		std::array<glm::vec4, max_lights> PointLightsPositionAndInverseRangeSq;
		std::array<glm::vec4, max_lights> PointLightsColorAndIntensity;
		std::array<glm::vec4, max_lights> PointLightsConeAxisAndOffset;
		std::array<glm::ivec4, max_indexed_lights> indexed_lights;
	};

	// std140 puts every one of these arrays on a 16 byte boundary and rounds the block up to
	// a multiple of 16, neither of which C++ does on its own here.
	static_assert(offsetof(PointLightsUniforms, PointLightsPositionAndInverseRangeSq) % 16 == 0, "std140 requires 16 byte alignment");
	static_assert(offsetof(PointLightsUniforms, PointLightsColorAndIntensity) % 16 == 0, "std140 requires 16 byte alignment");
	static_assert(offsetof(PointLightsUniforms, PointLightsConeAxisAndOffset) % 16 == 0, "std140 requires 16 byte alignment");
	static_assert(offsetof(PointLightsUniforms, indexed_lights) % 16 == 0, "std140 requires 16 byte alignment");
	static_assert(sizeof(PointLightsUniforms) % 16 == 0, "std140 rounds the block up to a multiple of 16");

	template<>
	struct uniform_block_name<PointLightsUniforms>
	{
		static constexpr const char* value = "pointlights";
	};

	// Only change once per frame
	struct Draw3DShapeInstancedGlobalUniforms
	{
		glm::mat4 ProjectionMatrix;
		glm::mat4 ViewMatrix;
		glm::mat4 ModelUVLightmapMatrix;
		glm::mat4 ShadowMapMVPMatrix[WZ_MAX_SHADOW_CASCADES];
		glm::vec4 cameraPos; // in modelSpace
		glm::vec4 sunPos; // in world space
		glm::vec4 sceneColor;
		glm::vec4 ambient;
		glm::vec4 diffuse;
		glm::vec4 specular;
		glm::vec4 fogColor;
		glm::vec4 fogRange; // x = begin, y = end, z = forward fog enabled, w = padding
		glm::vec4 ShadowMapCascadeSplits; // Can't use float[4] (because of std140 layout alignment rules, which don't match C/C++ and waste a lot of space)
		int ShadowMapSize;
		float timeState; // graphicsCycle
		int viewportWidth;
		int viewportheight;
		float mipLoadBias;
		int bucketDimensionUsed;
		/// Gain on additive effects' bright cores (0 = none)
		float additiveCoreBoost = 0.f;
		float pad2 = 0.f;
		glm::vec4 contactShadowUvScaleClamp{1.f, 1.f, 1.f, 1.f};
		// The light lookup is last because its length depends on the transport.
		// (Anything placed after it would shift whenever that changed.)
		light_lookup_table lightLookup;
	};
	static_assert(offsetof(Draw3DShapeInstancedGlobalUniforms, contactShadowUvScaleClamp) % 16 == 0, "Instanced contact-shadow UV clamp must sit where std140 puts a vec4");
	static_assert(offsetof(Draw3DShapeInstancedGlobalUniforms, lightLookup) % 16 == 0, "Instanced light lookup must sit where std140 puts it");

	// Only change per mesh
	struct Draw3DShapeInstancedPerMeshUniforms
	{
		int tcmask;
		int normalMap;
		int specularMap;
		int hasTangents;
		int shieldEffect;
		int fogOutput;
		/// 1 when linear lighting is on
		int linearLighting;
	};

	template<>
	struct uniform_block_name<Draw3DShapeInstancedGlobalUniforms>
	{
		static constexpr const char* value = "globaluniforms";
	};
	template<>
	struct uniform_block_name<Draw3DShapeInstancedPerMeshUniforms>
	{
		static constexpr const char* value = "meshuniforms";
	};

	// interleaved vertex data
	struct Draw3DShapePerInstanceInterleavedData
	{
		glm::mat4 ModelViewMatrix; // 16 bytes * 4 = 64 bytes
		// glm::mat4 NormalMatrix; // can be calculated in the shader
		glm::vec4 shaderStretch_ecmState_alphaTest_animFrameNumber; // 16 bytes
		uint32_t colour; // 4 bytes (stored as u8x4_norm)
		uint32_t teamcolour; // 4 bytes (stored as u8x4_norm)
		// (+ 8 bytes padding for overall struct)
		uint32_t _unused_padding[2] = {};
	};
	static_assert(sizeof(Draw3DShapePerInstanceInterleavedData) % 16 == 0, "Size must be a multiple of 16");
	static_assert(offsetof(Draw3DShapePerInstanceInterleavedData, shaderStretch_ecmState_alphaTest_animFrameNumber) == 64, "Unexpected offset");
	static_assert(offsetof(Draw3DShapePerInstanceInterleavedData, colour) == 80, "Unexpected offset");
	static_assert(offsetof(Draw3DShapePerInstanceInterleavedData, teamcolour) == 84, "Unexpected offset");

	struct Draw3DShapeInstancedDepthOnlyGlobalUniforms
	{
		glm::mat4 ProjectionMatrix;
		glm::mat4 ViewMatrix;
	};

	/// Color (depth+normals) mesh prepass only. Depth-only prepass stays globals-only.
	struct Draw3DShapeDepthPrepassMeshUniforms
	{
		int hasTangents = 0;
		int pad0 = 0;
		int pad1 = 0;
		int pad2 = 0;
	};
	static_assert(sizeof(Draw3DShapeDepthPrepassMeshUniforms) == 16, "std140 mesh prepass UBO must be 16 bytes");

	template<>
	struct uniform_block_name<Draw3DShapeInstancedDepthOnlyGlobalUniforms>
	{
		static constexpr const char* value = "globaluniforms";
	};
	template<>
	struct uniform_block_name<Draw3DShapeDepthPrepassMeshUniforms>
	{
		static constexpr const char* value = "meshuniforms";
	};

	/// Terrain geometry vertex used by the depth-normal prepass.
	struct TerrainGeometryVertex
	{
		Vector3f pos = Vector3f(0.f, 0.f, 0.f);
		Vector3f normal = Vector3f(0.f, 1.f, 0.f);
	};

	/// Position-only view of TerrainGeometryVertex used by depth-only PSOs.
	using TerrainVertexVBODescription = vertex_buffer_description<sizeof(TerrainGeometryVertex), gfx_api::vertex_attribute_input_rate::vertex,
		vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, offsetof(TerrainGeometryVertex, pos)>
	>;

	using TerrainDepthPrepassVertexVBODescription = vertex_buffer_description<sizeof(TerrainGeometryVertex), gfx_api::vertex_attribute_input_rate::vertex,
		vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, offsetof(TerrainGeometryVertex, pos)>,
		vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, offsetof(TerrainGeometryVertex, normal)>
	>;

	struct TerrainDecalVertex
	{
		Vector3f pos = Vector3f(0.f, 0.f, 0.f);
		Vector2f decalUv = Vector2f(0.f, 0.f);
		Vector3f normal = Vector3f(0.f, 1.f, 0.f);
		glm::vec4 decalTangent = glm::vec4(1.f, 0.f, 0.f, 1.f); // applicable only to decal texture!
		int32_t decalNo = 0; // tile #
		uint32_t grounds; // ground texture indexes for splatting. encoded as rgba bytes.
		PIELIGHT groundWeights; // weights of corresponding ground textures. encoded as rgba floats
	};

	struct TerrainCombinedUniforms
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ViewMatrix;
		glm::mat4 ModelUVLightmapMatrix;
		glm::mat4 ShadowMapMVPMatrix[WZ_MAX_SHADOW_CASCADES];
		glm::mat4 groundScale; // array of scales for ground textures, encoded in mat4. scale_i = groundScale[i/4][i%4]
		glm::vec4 cameraPos; // in modelSpace
		glm::vec4 sunPos; // in modelSpace
		glm::vec4 emissiveLight; // light colors/intensity
		glm::vec4 ambientLight;
		glm::vec4 diffuseLight;
		glm::vec4 specularLight;
		glm::vec4 ShadowMapCascadeSplits; // Can't use float[4] (because of std140 layout alignment rules, which don't match C/C++ and waste a lot of space)
		int ShadowMapSize;
		int quality;
		int viewportWidth;
		int viewportheight;
		float tessMaxLevel; // hardware-tessellated terrain only
		float mipLoadBias;
		int bucketDimensionUsed;
		/// 1 when linear lighting is on
		int linearLighting = 0;
		// bucketDimensionUsed begins 8 bytes into a 16-byte slot, so this int
		// finishes that slot and the vec4 below starts where std140 puts it.
		glm::vec4 contactShadowUvScaleClamp{1.f, 1.f, 1.f, 1.f};
		// The light lookup is last because its length depends on the transport.
		// (Anything placed after it would shift whenever that changed.)
		light_lookup_table lightLookup;
	};
	static_assert(offsetof(TerrainCombinedUniforms, contactShadowUvScaleClamp) % 16 == 0, "Terrain contact-shadow UV clamp must sit where std140 puts a vec4");
	static_assert(offsetof(TerrainCombinedUniforms, lightLookup) % 16 == 0, "Terrain light lookup must sit where std140 puts it");
	static_assert(WZ_MAX_SHADOW_CASCADES <= 4, "Packing the ShadowMapCascadeSplits into a vec4 won't work...");

	// position-only view of the TerrainDecalVertex buffer, for the tessellated shadow/depth map pass
	using TerrainPatchCornerVBODescription = vertex_buffer_description<sizeof(TerrainDecalVertex), gfx_api::vertex_attribute_input_rate::vertex,
		vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>
	>;

	// interleaved vertex data
	struct MultiRectPerInstanceInterleavedData
	{
		MultiRectPerInstanceInterleavedData(const glm::mat4 &TransformationMatrix, const glm::vec4 &offset_scale, const uint32_t &colour)
		: TransformationMatrix(TransformationMatrix), offset_scale(offset_scale), colour(colour)
		{ }

		glm::mat4 TransformationMatrix; // 16 bytes * 4 = 64 bytes
		glm::vec4 offset_scale; // 16 bytes (2 vec2)
		uint32_t colour; // 4 bytes (stored as u8x4_norm)
		// (+ 12 bytes padding for overall struct)
		uint32_t _unused_padding[3] = {};
	};
	static_assert(sizeof(MultiRectPerInstanceInterleavedData) % 16 == 0, "Size must be a multiple of 16");
	static_assert(offsetof(MultiRectPerInstanceInterleavedData, offset_scale) == 64, "Unexpected offset");
	static_assert(offsetof(MultiRectPerInstanceInterleavedData, colour) == 80, "Unexpected offset");

	static constexpr size_t SSAO_KERNEL_SIZE = 16;

	struct RangeRingInstance
	{
		glm::vec4 centerRadius; // x, z, R, pad
	};
	static_assert(sizeof(RangeRingInstance) == 16, "RangeRingInstance stride");

}

static inline int to_int(gfx_api::context::swap_interval_mode mode)
{
	return static_cast<int>(mode);
}

static inline gfx_api::context::swap_interval_mode to_swap_mode(int value)
{
	switch (value) {
		case static_cast<int>(gfx_api::context::swap_interval_mode::immediate):
			return gfx_api::context::swap_interval_mode::immediate;
		case static_cast<int>(gfx_api::context::swap_interval_mode::vsync):
			return gfx_api::context::swap_interval_mode::vsync;
		case static_cast<int>(gfx_api::context::swap_interval_mode::adaptive_vsync):
			return gfx_api::context::swap_interval_mode::adaptive_vsync;
		default:
			debug(LOG_WARNING, "Invalid vsync value (%d); defaulting to vsync ON", value);
	}
	return gfx_api::context::swap_interval_mode::vsync;
}
