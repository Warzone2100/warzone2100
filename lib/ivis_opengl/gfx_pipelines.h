// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/** @file gfx_pipelines.h
 * Draw-side PSO recipes: pipeline_state_helper aliases and constant_buffer_type specializations.
 * Include this from draw TUs. gfx_api.h does not include this header.
 */

#pragma once

#include "gfx_api.h"

namespace gfx_api
{

	template<REND_MODE render_mode, SHADER_MODE shader, DEPTH_MODE depth_mode>
	using Draw3DShape = typename gfx_api::pipeline_state_helper<rasterizer_state<render_mode, depth_mode, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u16,
	std::tuple<
	Draw3DShapeGlobalUniforms,
	Draw3DShapePerMeshUniforms,
	Draw3DShapePerInstanceUniforms
	>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float4, 0>>,
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<tangent, gfx_api::vertex_attribute_type::float4, 0>>
	>,
	std::tuple<
	texture_description<0, sampler_type::anisotropic, kSampler_Texture>, // diffuse
	texture_description<1, sampler_type::bilinear, kSampler_TextureTcmask>, // team color mask
	texture_description<2, sampler_type::anisotropic, kSampler_TextureNormal>, // normal map
	texture_description<3, sampler_type::anisotropic, kSampler_TextureSpecular> // specular map
	>, shader>;

	using Draw3DShapeOpaque = Draw3DShape<REND_OPAQUE, SHADER_COMPONENT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeAlpha = Draw3DShape<REND_ALPHA, SHADER_COMPONENT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapePremul = Draw3DShape<REND_PREMULTIPLIED, SHADER_COMPONENT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeAdditive = Draw3DShape<REND_ADDITIVE, SHADER_COMPONENT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightOpaque = Draw3DShape<REND_OPAQUE, SHADER_NOLIGHT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightAlpha = Draw3DShape<REND_ALPHA, SHADER_NOLIGHT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightPremul = Draw3DShape<REND_PREMULTIPLIED, SHADER_NOLIGHT, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightAdditive = Draw3DShape<REND_ADDITIVE, SHADER_NOLIGHT, DEPTH_CMP_LEQ_WRT_ON>;

	using Draw3DShapeAlphaNoDepthWRT = Draw3DShape<REND_ALPHA, SHADER_COMPONENT, DEPTH_CMP_LEQ_WRT_OFF>;
	using Draw3DShapeNoLightAlphaNoDepthWRT = Draw3DShape<REND_ALPHA, SHADER_NOLIGHT, DEPTH_CMP_LEQ_WRT_OFF>;

	template<REND_MODE render_mode, SHADER_MODE shader, DEPTH_MODE depth_mode>
	using Draw3DShapeInstanced = typename gfx_api::pipeline_state_helper<rasterizer_state<render_mode, depth_mode, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u16,
	std::tuple<
	Draw3DShapeInstancedGlobalUniforms,
	Draw3DShapeInstancedPerMeshUniforms
	>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float4, 0>>,
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<tangent, gfx_api::vertex_attribute_type::float4, 0>>,
	// instance data
	vertex_buffer_description<sizeof(Draw3DShapePerInstanceInterleavedData), gfx_api::vertex_attribute_input_rate::instance,
		vertex_attribute_description<instance_modelMatrix, gfx_api::vertex_attribute_type::float4, 0>,
		vertex_attribute_description<instance_modelMatrix + 1, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)>,
		vertex_attribute_description<instance_modelMatrix + 2, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*2>,
		vertex_attribute_description<instance_modelMatrix + 3, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*3>,
		vertex_attribute_description<instance_packedValues, gfx_api::vertex_attribute_type::float4, offsetof(Draw3DShapePerInstanceInterleavedData, shaderStretch_ecmState_alphaTest_animFrameNumber)>,
		vertex_attribute_description<instance_Colour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, colour)>,
		vertex_attribute_description<instance_TeamColour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, teamcolour)>
		>
	>,
	std::tuple<
	texture_description<0, sampler_type::anisotropic, kSampler_Texture>, // diffuse
	texture_description<1, sampler_type::bilinear, kSampler_TextureTcmask>, // team color mask
	texture_description<2, sampler_type::anisotropic, kSampler_TextureNormal>, // normal map
	texture_description<3, sampler_type::anisotropic, kSampler_TextureSpecular>, // specular map
	texture_description<4, sampler_type::bilinear_border, kSampler_shadowMap, pixel_format_target::depth_map, border_color::opaque_white>,  // depth / shadow map
	texture_description<5, sampler_type::bilinear, kSampler_lightmap_tex>, // lightmap
	texture_description<6, sampler_type::bilinear, kSampler_contactShadowTex> // contact shadow visibility
	>, shader>;

	using Draw3DShapeOpaque_Instanced = Draw3DShapeInstanced<REND_OPAQUE, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeAlpha_Instanced = Draw3DShapeInstanced<REND_ALPHA, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapePremul_Instanced = Draw3DShapeInstanced<REND_PREMULTIPLIED, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeAdditive_Instanced = Draw3DShapeInstanced<REND_ADDITIVE, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightOpaque_Instanced = Draw3DShapeInstanced<REND_OPAQUE, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightAlpha_Instanced = Draw3DShapeInstanced<REND_ALPHA, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightPremul_Instanced = Draw3DShapeInstanced<REND_PREMULTIPLIED, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;
	using Draw3DShapeNoLightAdditive_Instanced = Draw3DShapeInstanced<REND_ADDITIVE, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_ON>;

	using Draw3DShapeAlphaNoDepthWRT_Instanced = Draw3DShapeInstanced<REND_ALPHA, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_OFF>;
	using Draw3DShapeNoLightAlphaNoDepthWRT_Instanced = Draw3DShapeInstanced<REND_ALPHA, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_OFF>;
	using Draw3DShapeAdditiveNoDepthWRT_Instanced = Draw3DShapeInstanced<REND_ADDITIVE, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_OFF>;
	using Draw3DShapeNoLightAdditiveNoDepthWRT_Instanced = Draw3DShapeInstanced<REND_ADDITIVE, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_OFF>;
	using Draw3DShapePremulNoDepthWRT_Instanced = Draw3DShapeInstanced<REND_PREMULTIPLIED, SHADER_COMPONENT_INSTANCED, DEPTH_CMP_LEQ_WRT_OFF>;
	using Draw3DShapeNoLightPremulNoDepthWRT_Instanced = Draw3DShapeInstanced<REND_PREMULTIPLIED, SHADER_NOLIGHT_INSTANCED, DEPTH_CMP_LEQ_WRT_OFF>;

	using Draw3DShapeDepthOnly_Instanced = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::shadow_mapping>, primitive_type::triangles, index_type::u16,
	std::tuple<
	Draw3DShapeInstancedDepthOnlyGlobalUniforms
	>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
//	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float4, 0>>,
//	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<tangent, gfx_api::vertex_attribute_type::float4, 0>>,
	// instance data
	vertex_buffer_description<sizeof(Draw3DShapePerInstanceInterleavedData), gfx_api::vertex_attribute_input_rate::instance,
		vertex_attribute_description<instance_modelMatrix, gfx_api::vertex_attribute_type::float4, 0>,
		vertex_attribute_description<instance_modelMatrix + 1, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)>,
		vertex_attribute_description<instance_modelMatrix + 2, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*2>,
		vertex_attribute_description<instance_modelMatrix + 3, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*3>,
		vertex_attribute_description<instance_packedValues, gfx_api::vertex_attribute_type::float4, offsetof(Draw3DShapePerInstanceInterleavedData, shaderStretch_ecmState_alphaTest_animFrameNumber)>,
		vertex_attribute_description<instance_Colour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, colour)>,
		vertex_attribute_description<instance_TeamColour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, teamcolour)>
		>
	>, notexture, SHADER_COMPONENT_DEPTH_INSTANCED>;

	/// Mesh scene depth+normals prepass (view-space normals encoded to color RT0).
	using Draw3DShapeDepthPrepass_Instanced = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u16,
	std::tuple<
	Draw3DShapeInstancedDepthOnlyGlobalUniforms,
	Draw3DShapeDepthPrepassMeshUniforms
	>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<sizeof(Draw3DShapePerInstanceInterleavedData), gfx_api::vertex_attribute_input_rate::instance,
		vertex_attribute_description<instance_modelMatrix, gfx_api::vertex_attribute_type::float4, 0>,
		vertex_attribute_description<instance_modelMatrix + 1, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)>,
		vertex_attribute_description<instance_modelMatrix + 2, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*2>,
		vertex_attribute_description<instance_modelMatrix + 3, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*3>,
		vertex_attribute_description<instance_packedValues, gfx_api::vertex_attribute_type::float4, offsetof(Draw3DShapePerInstanceInterleavedData, shaderStretch_ecmState_alphaTest_animFrameNumber)>,
		vertex_attribute_description<instance_Colour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, colour)>,
		vertex_attribute_description<instance_TeamColour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, teamcolour)>
		>
	>, notexture, SHADER_COMPONENT_DEPTH_PREPASS_INSTANCED>;

	/// Mesh scene depth-only prepass (no color attachment - PrepassNeed::Normals absent)
	using Draw3DShapeDepthPrepassDepthOnly_Instanced = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u16,
	std::tuple<
	Draw3DShapeInstancedDepthOnlyGlobalUniforms
	>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<sizeof(Draw3DShapePerInstanceInterleavedData), gfx_api::vertex_attribute_input_rate::instance,
		vertex_attribute_description<instance_modelMatrix, gfx_api::vertex_attribute_type::float4, 0>,
		vertex_attribute_description<instance_modelMatrix + 1, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)>,
		vertex_attribute_description<instance_modelMatrix + 2, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*2>,
		vertex_attribute_description<instance_modelMatrix + 3, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*3>,
		vertex_attribute_description<instance_packedValues, gfx_api::vertex_attribute_type::float4, offsetof(Draw3DShapePerInstanceInterleavedData, shaderStretch_ecmState_alphaTest_animFrameNumber)>,
		vertex_attribute_description<instance_Colour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, colour)>,
		vertex_attribute_description<instance_TeamColour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(Draw3DShapePerInstanceInterleavedData, teamcolour)>
		>
	>, notexture, SHADER_COMPONENT_DEPTH_PREPASS_DEPTHONLY_INSTANCED>;

	template<>
	struct constant_buffer_type<SHADER_GENERIC_COLOR>
	{
		glm::mat4 transform_matrix;
		glm::vec2 unused;
		glm::vec2 unused2;
		glm::vec4 colour;
	};

	template<>
	struct constant_buffer_type<SHADER_CONSTRUCTION_LINE>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ModelViewMatrix;
		glm::vec4 color;
		glm::vec4 fogColor;
		glm::vec4 fogRange;
	};

	using TransColouredTrianglePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ADDITIVE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_CONSTRUCTION_LINE>>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>
	>, notexture, SHADER_CONSTRUCTION_LINE>;
	using DrawStencilShadow = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_OFF, 0, polygon_offset::disabled, stencil_mode::stencil_shadow_silhouette, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_GENERIC_COLOR>>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>
	>, notexture, SHADER_GENERIC_COLOR>;

	template<>
	struct constant_buffer_type<SHADER_TERRAIN_DEPTH>
	{
		glm::mat4 transform_matrix;
		glm::vec4 paramX;
		glm::vec4 paramY;
		glm::vec4 paramXLight;
		glm::vec4 paramYLight;
		glm::mat4 unused;
		glm::mat4 texture_matrix;
		int texture0;
		int texture1;
	};

	using TerrainDepth = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 0, polygon_offset::enabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_TERRAIN_DEPTH>>,
	std::tuple<
		TerrainVertexVBODescription
	>, std::tuple<texture_description<0, sampler_type::bilinear_repeat, kSampler_lightmap_tex>>, SHADER_TERRAIN_DEPTH>;

	template<>
	struct constant_buffer_type<SHADER_TERRAIN_DEPTHMAP>
	{
		glm::mat4 transform_matrix;
	};

	using TerrainDepthOnlyForDepthMap = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 0, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_TERRAIN_DEPTHMAP>>,
	std::tuple<
		TerrainVertexVBODescription
	>, std::tuple<texture_description<0, sampler_type::bilinear_repeat, kSampler_Texture>>, SHADER_TERRAIN_DEPTHMAP>;

	template<>
	struct constant_buffer_type<SHADER_TERRAIN_DEPTH_PREPASS>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ViewMatrix;
	};

	using TerrainDepthPrepass = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::enabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_TERRAIN_DEPTH_PREPASS>>,
	std::tuple<
		TerrainDepthPrepassVertexVBODescription
	>, notexture, SHADER_TERRAIN_DEPTH_PREPASS>;

	/// Terrain scene depth-only prepass (no color attachment - PrepassNeed::Normals absent)
	using TerrainDepthPrepassDepthOnly = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::enabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_TERRAIN_DEPTH_PREPASS>>,
	std::tuple<
		TerrainDepthPrepassVertexVBODescription
	>, notexture, SHADER_TERRAIN_DEPTH_PREPASS_DEPTHONLY>;

	template<>
	struct constant_buffer_type<SHADER_WATER_DEPTH_PREPASS>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ViewMatrix;
	};

	using WaterDepthPrepass = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_WATER_DEPTH_PREPASS>>,
	std::tuple<
		vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float4, 0>> // WaterVertex, w is depth
	>, notexture, SHADER_WATER_DEPTH_PREPASS>;

	/// Water scene depth-only prepass (no color attachment - PrepassNeed::Normals absent)
	using WaterDepthPrepassDepthOnly = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_WATER_DEPTH_PREPASS>>,
	std::tuple<
		vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float4, 0>> // WaterVertex, w is depth
	>, notexture, SHADER_WATER_DEPTH_PREPASS_DEPTHONLY>;

	template<>
	struct constant_buffer_type<SHADER_WATER_DEPTH_PREPASS_BUMP>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ViewMatrix;
		float timeSec;
		float mipLoadBias;
		float pad0 = 0.f;
		float pad1 = 0.f;
	};

	using WaterDepthPrepassBump = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_WATER_DEPTH_PREPASS_BUMP>>,
	std::tuple<
		vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float4, 0>>
	>, std::tuple<
		texture_description<0, sampler_type::anisotropic_repeat, kSampler_tex_nm, pixel_format_target::texture_2d_array>
	>, SHADER_WATER_DEPTH_PREPASS_BUMP>;

	template<REND_MODE render_mode, SHADER_MODE shader>
	using TerrainCombinedTemplate = typename gfx_api::pipeline_state_helper<rasterizer_state<render_mode, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<TerrainCombinedUniforms>,
	std::tuple<
	vertex_buffer_description<sizeof(TerrainDecalVertex), gfx_api::vertex_attribute_input_rate::vertex, // TerrainDecalVertex struct
	vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>,
	vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float2, offsetof(TerrainDecalVertex, decalUv)>,
	vertex_attribute_description<normal,   gfx_api::vertex_attribute_type::float3, offsetof(TerrainDecalVertex, normal)>,
	vertex_attribute_description<tangent,  gfx_api::vertex_attribute_type::float4, offsetof(TerrainDecalVertex, decalTangent)>,
	vertex_attribute_description<terrain_tileNo,   gfx_api::vertex_attribute_type::int1, offsetof(TerrainDecalVertex, decalNo)>,
	vertex_attribute_description<terrain_grounds,  gfx_api::vertex_attribute_type::u8x4_uint, offsetof(TerrainDecalVertex, grounds)>,
	vertex_attribute_description<terrain_groundWeights, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(TerrainDecalVertex, groundWeights)>
	>
	>, std::tuple<
	texture_description<0, sampler_type::bilinear, kSampler_lightmap_tex>, // lightmap
	texture_description<1, sampler_type::anisotropic_repeat, kSampler_groundTex, pixel_format_target::texture_2d_array>, // ground
	texture_description<2, sampler_type::anisotropic_repeat, kSampler_groundNormal, pixel_format_target::texture_2d_array>, // ground normal
	texture_description<3, sampler_type::anisotropic_repeat, kSampler_groundSpecular, pixel_format_target::texture_2d_array>, // ground specular
	texture_description<4, sampler_type::anisotropic_repeat, kSampler_groundHeight, pixel_format_target::texture_2d_array>, // ground height
	texture_description<5, sampler_type::anisotropic, kSampler_decalTex, pixel_format_target::texture_2d_array>, // decal
	texture_description<6, sampler_type::anisotropic, kSampler_decalNormal, pixel_format_target::texture_2d_array>, // decal normal
	texture_description<7, sampler_type::anisotropic, kSampler_decalSpecular, pixel_format_target::texture_2d_array>, // decal specular
	texture_description<8, sampler_type::anisotropic, kSampler_decalHeight, pixel_format_target::texture_2d_array>,  // decal height
	texture_description<9, sampler_type::bilinear_border, kSampler_shadowMap, pixel_format_target::depth_map, border_color::opaque_white>,  // depth / shadow map
	texture_description<10, sampler_type::bilinear, kSampler_contactShadowTex> // contact shadow visibility
	>, shader>;

	using TerrainCombined_Classic = TerrainCombinedTemplate<REND_ALPHA, SHADER_TERRAIN_COMBINED_CLASSIC>;
	using TerrainCombined_Medium = TerrainCombinedTemplate<REND_OPAQUE, SHADER_TERRAIN_COMBINED_MEDIUM>;
	using TerrainCombined_High = TerrainCombinedTemplate<REND_OPAQUE, SHADER_TERRAIN_COMBINED_HIGH>;

	// Hardware-tessellated terrain variants: one patch per tile over the tile-corner
	// vertices, with the TES evaluating the baked surface fields (requires
	// context::supportsTessellationShaders()).
	// Unlike the CPU path there is no separate terrain depth prepass: this pass
	// writes depth itself, with a polygon offset applied at draw time
	// so the depth buffer contents stay biased slightly farther than the terrain.
	// Structure baseplates rely on that bias to avoid z-fighting. The offset
	// biases depth only, not the rasterized position.
	template<SHADER_MODE shader>
	using TerrainCombinedTessTemplate = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::enabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::patch_list_4, index_type::u32,
	std::tuple<TerrainCombinedUniforms>,
	std::tuple<
	vertex_buffer_description<sizeof(TerrainDecalVertex), gfx_api::vertex_attribute_input_rate::vertex, // TerrainDecalVertex struct
	vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>,
	vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float2, offsetof(TerrainDecalVertex, decalUv)>,
	vertex_attribute_description<tangent,  gfx_api::vertex_attribute_type::float4, offsetof(TerrainDecalVertex, decalTangent)>,
	vertex_attribute_description<terrain_tileNo,   gfx_api::vertex_attribute_type::int1, offsetof(TerrainDecalVertex, decalNo)>,
	vertex_attribute_description<terrain_grounds,  gfx_api::vertex_attribute_type::u8x4_uint, offsetof(TerrainDecalVertex, grounds)>,
	vertex_attribute_description<terrain_groundWeights, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(TerrainDecalVertex, groundWeights)>
	>
	>, std::tuple<
	texture_description<0, sampler_type::bilinear, kSampler_lightmap_tex>, // lightmap
	texture_description<1, sampler_type::anisotropic_repeat, kSampler_groundTex, pixel_format_target::texture_2d_array>, // ground
	texture_description<2, sampler_type::anisotropic_repeat, kSampler_groundNormal, pixel_format_target::texture_2d_array>, // ground normal
	texture_description<3, sampler_type::anisotropic_repeat, kSampler_groundSpecular, pixel_format_target::texture_2d_array>, // ground specular
	texture_description<4, sampler_type::anisotropic_repeat, kSampler_groundHeight, pixel_format_target::texture_2d_array>, // ground height
	texture_description<5, sampler_type::anisotropic, kSampler_decalTex, pixel_format_target::texture_2d_array>, // decal
	texture_description<6, sampler_type::anisotropic, kSampler_decalNormal, pixel_format_target::texture_2d_array>, // decal normal
	texture_description<7, sampler_type::anisotropic, kSampler_decalSpecular, pixel_format_target::texture_2d_array>, // decal specular
	texture_description<8, sampler_type::anisotropic, kSampler_decalHeight, pixel_format_target::texture_2d_array>,  // decal height
	texture_description<9, sampler_type::bilinear_border, kSampler_shadowMap, pixel_format_target::depth_map, border_color::opaque_white>,  // depth / shadow map
	texture_description<10, sampler_type::bilinear, kSampler_contactShadowTex>, // contact shadow visibility
	tess_texture_description<11, sampler_type::bilinear, kSampler_terrainBakedHeight>, // baked terrain height
	tess_texture_description<12, sampler_type::bilinear, kSampler_terrainBakedOffset>, // baked terrain outline offset
	tess_texture_description<13, sampler_type::bilinear, kSampler_terrainBakedNormal>  // baked terrain normal
	>, shader>;

	using TerrainCombinedTess_Medium = TerrainCombinedTessTemplate<SHADER_TERRAIN_COMBINED_MEDIUM_TESS>;
	using TerrainCombinedTess_High = TerrainCombinedTessTemplate<SHADER_TERRAIN_COMBINED_HIGH_TESS>;

	template<>
	struct constant_buffer_type<SHADER_TERRAIN_DEPTHMAP_TESS>
	{
		glm::mat4 ModelViewProjectionMatrix; // this pass's MVP (the light's, for shadow cascades)
		glm::mat4 tessCameraMVP; // the MAIN camera's MVP: tessellation factors must match the color pass
		glm::vec4 shadowFall; // VisibleShadows::fall in terrain.cpp
		glm::vec4 paramY; // unused by this pass (retained to match the terrain depth shader interface)
		glm::mat4 texture_matrix;
		glm::vec4 tessParams; // x = max tess level, y = viewport height (pixels)
	};
	using TerrainDepthMapTessUniforms = constant_buffer_type<SHADER_TERRAIN_DEPTHMAP_TESS>;

	using TerrainDepthOnlyForDepthMapTess = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 0, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::patch_list_4, index_type::u32,
	std::tuple<TerrainDepthMapTessUniforms>,
	std::tuple<
		TerrainPatchCornerVBODescription
	>, std::tuple<
		tess_texture_description<0, sampler_type::bilinear, kSampler_terrainBakedHeight>, // baked terrain height
		tess_texture_description<1, sampler_type::bilinear, kSampler_terrainBakedOffset>, // baked terrain outline offset
		tess_texture_description<2, sampler_type::bilinear, kSampler_terrainBakedNormal>  // baked terrain normal
	>, SHADER_TERRAIN_DEPTHMAP_TESS>;

	template<>
	struct constant_buffer_type<SHADER_TERRAIN_DEPTH_PREPASS_TESS>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ViewMatrix;
		glm::mat4 tessCameraMVP; // tessellation factors must match the color pass
		glm::vec4 tessParams; // x = max tess level, y = viewport height (pixels)
	};

	using TerrainDepthPrepassTessUniforms = constant_buffer_type<SHADER_TERRAIN_DEPTH_PREPASS_TESS>;

	using TerrainDepthPrepassTess = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::enabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::patch_list_4, index_type::u32,
	std::tuple<TerrainDepthPrepassTessUniforms>,
	std::tuple<
		TerrainPatchCornerVBODescription
	>, std::tuple<
		tess_texture_description<0, sampler_type::bilinear, kSampler_terrainBakedHeight>, // baked terrain height
		tess_texture_description<1, sampler_type::bilinear, kSampler_terrainBakedOffset>, // baked terrain outline offset
		tess_texture_description<2, sampler_type::bilinear, kSampler_terrainBakedNormal>  // baked terrain normal
	>, SHADER_TERRAIN_DEPTH_PREPASS_TESS>;

	/// Tessellated terrain scene depth-only prepass (no color attachment - PrepassNeed::Normals absent)
	using TerrainDepthPrepassTessDepthOnly = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::enabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::patch_list_4, index_type::u32,
	std::tuple<TerrainDepthPrepassTessUniforms>,
	std::tuple<
		TerrainPatchCornerVBODescription
	>, std::tuple<
		tess_texture_description<0, sampler_type::bilinear, kSampler_terrainBakedHeight>, // baked terrain height
		tess_texture_description<1, sampler_type::bilinear, kSampler_terrainBakedOffset>, // baked terrain outline offset
		tess_texture_description<2, sampler_type::bilinear, kSampler_terrainBakedNormal>  // baked terrain normal
	>, SHADER_TERRAIN_DEPTH_PREPASS_TESS_DEPTHONLY>;

	template<>
	struct constant_buffer_type<SHADER_WATER>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ModelUVLightmapMatrix;
		glm::mat4 ModelUV1Matrix;
		glm::mat4 ModelUV2Matrix;
		glm::vec4 cameraPos; // in modelSpace
		glm::vec4 sunPos; // in modelSpace
		glm::vec4 emissiveLight; // light colors/intensity
		glm::vec4 ambientLight;
		glm::vec4 diffuseLight;
		glm::vec4 specularLight;
		float timeSec;
		float mipLoadBias;
		float pad0 = 0.f;
		/// 1 when linear lighting is on
		int linearLighting = 0;
	};

	using WaterPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_MULTIPLICATIVE, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_WATER>>,
	std::tuple<
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float4, 0>> // WaterVertex, w is depth
	>, std::tuple<
		texture_description<0, sampler_type::anisotropic_repeat, kSampler_tex1>, // tex1
		texture_description<1, sampler_type::anisotropic_repeat, kSampler_tex2>, // tex2
		texture_description<2, sampler_type::bilinear, kSampler_lightmap_tex> // lightmap
	>, SHADER_WATER>;

	template<>
	struct constant_buffer_type<SHADER_WATER_HIGH>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ViewMatrix;
		glm::mat4 ModelUVLightmapMatrix;
		glm::mat4 ShadowMapMVPMatrix[WZ_MAX_SHADOW_CASCADES];
		glm::vec4 cameraPos; // in modelSpace
		glm::vec4 sunPos; // in modelSpace
		glm::vec4 emissiveLight; // light colors/intensity
		glm::vec4 ambientLight;
		glm::vec4 diffuseLight;
		glm::vec4 specularLight;
		glm::vec4 ShadowMapCascadeSplits; // Can't use float[4] (because of std140 layout alignment rules, which don't match C/C++ and waste a lot of space)
		int ShadowMapSize;
		float timeSec;
		float mipLoadBias;
		int viewportWidth;
		int viewportHeight;
		int lightGridCellSize; // LightGrid::cellSize()
		/// 1 when linear lighting is on
		int linearLighting = 0;
		float pad2 = 0.f;
		// lightGridCellSize begins 4 bytes into a 16-byte slot. linearLighting
		// and pad2 finish it, so the vec4 starts where std140 puts it.
		glm::vec4 contactShadowUvScaleClamp{1.f, 1.f, 1.f, 1.f};
		glm::ivec4 lightGridArea; // LightGrid::area()
	};
	// std140 starts an ivec4 array on a 16-byte boundary, while glm::ivec4 only needs 4, so the C++ side must pad by hand.
	static_assert(offsetof(constant_buffer_type<SHADER_WATER_HIGH>, contactShadowUvScaleClamp) % 16 == 0, "Water contact-shadow UV clamp must sit where std140 puts a vec4");
	static_assert(offsetof(constant_buffer_type<SHADER_WATER_HIGH>, lightGridArea) % 16 == 0, "Water light grid area must sit where std140 puts it");

	using WaterHighPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_WATER_HIGH>>,
	std::tuple<
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float4, 0>> // WaterVertex, w is depth
	>, std::tuple<
		texture_description<0, sampler_type::anisotropic_repeat, kSampler_tex, pixel_format_target::texture_2d_array>, // textures
		texture_description<1, sampler_type::anisotropic_repeat, kSampler_tex_nm, pixel_format_target::texture_2d_array>, // normal maps
		texture_description<2, sampler_type::anisotropic_repeat, kSampler_tex_sm, pixel_format_target::texture_2d_array>, // specular maps
		texture_description<3, sampler_type::bilinear, kSampler_lightmap_tex>, // lightmap
		texture_description<4, sampler_type::bilinear_border, kSampler_shadowMap, pixel_format_target::depth_map, border_color::opaque_white>,  // depth / shadow map
		texture_description<5, sampler_type::bilinear, kSampler_contactShadowTex> // contact shadow visibility
	>, SHADER_WATER_HIGH>;

	template<>
	struct constant_buffer_type<SHADER_WATER_CLASSIC>
	{
		glm::mat4 ModelViewProjectionMatrix;
		glm::mat4 ModelUVLightmapMatrix;
		glm::mat4 ShadowMapMVPMatrix;
		glm::mat4 ModelUV1Matrix;
		glm::mat4 ModelUV2Matrix;
		glm::vec4 cameraPos; // in modelSpace
		glm::vec4 sunPos; // in modelSpace
		float timeSec;
		float mipLoadBias;
		float pad0 = 0.f;
		/// 1 when linear lighting is on
		int linearLighting = 0;
	};

	using WaterClassicPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangles, index_type::u32,
	std::tuple<constant_buffer_type<SHADER_WATER_CLASSIC>>,
	std::tuple<
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float4, 0>> // WaterVertex, w is depth
	>, std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_lightmap_tex>, // lightmap
		texture_description<1, sampler_type::anisotropic_repeat, kSampler_tex2, pixel_format_target::texture_2d> // water decal texture
	>, SHADER_WATER_CLASSIC>;

	using gfx_tc = vertex_buffer_description<8, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float2, 0>>;
	using gfx_colour = vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<color, gfx_api::vertex_attribute_type::u8x4_norm, 0>>;
	using gfx_vtx2 = vertex_buffer_description<8, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>>;
	using gfx_vtx3 = vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>;

	template<>
	struct constant_buffer_type<SHADER_GFX_TEXT>
	{
		glm::mat4 transform_matrix;
		glm::vec2 offset;
		glm::vec2 size;
		glm::vec4 color;
		int texture; // IGNORED
	};

	template<>
	struct constant_buffer_type<SHADER_SKYBOX>
	{
		glm::mat4 transform_matrix;
		glm::vec4 color;
		glm::vec4 fog_color;
		int fog_enabled;
		int linearLighting;
	};

	template<>
	struct constant_buffer_type<SHADER_GFX_COLOUR>
	{
		glm::mat4 transform_matrix;
//		glm::vec2 offset;
//		glm::vec2 size;
//		glm::vec4 color;
//		int texture;
	};

	template<REND_MODE rm, DEPTH_MODE dm, primitive_type primitive, typename VTX, typename Second, SHADER_MODE shader, typename texture>
	using GFX = typename gfx_api::pipeline_state_helper<rasterizer_state<rm, dm, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive, index_type::u16, std::tuple<constant_buffer_type<shader>>, std::tuple<VTX, Second>, texture, shader>;
	using VideoPSO = GFX<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, primitive_type::triangle_strip, gfx_vtx2, gfx_tc, SHADER_GFX_TEXT, std::tuple<texture_description<0, gfx_api::sampler_type::bilinear, kSampler_Texture>>>;
	using BackDropPSO = GFX<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, primitive_type::triangle_strip, gfx_vtx2, gfx_tc, SHADER_GFX_TEXT, std::tuple<texture_description<0, gfx_api::sampler_type::nearest_clamped, kSampler_Texture>>>;
	using SkyboxPSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_ALPHA, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>,
		primitive_type::triangles,
		index_type::u16,
		std::tuple<constant_buffer_type<SHADER_SKYBOX>>,
		std::tuple<
			gfx_vtx3, gfx_tc
		>,
		std::tuple<texture_description<0, gfx_api::sampler_type::bilinear_repeat, kSampler_theTexture>>,
		SHADER_SKYBOX
	>;


	using RadarPSO = GFX<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, primitive_type::triangle_strip, gfx_vtx2, gfx_tc, SHADER_GFX_TEXT, std::tuple<texture_description<0, gfx_api::sampler_type::nearest_clamped, kSampler_Texture>>>;
	using RadarViewInsideFillPSO = GFX<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, primitive_type::triangle_strip, gfx_vtx2, gfx_colour, SHADER_GFX_COLOUR, notexture>;
	using RadarViewOutlinePSO = GFX<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, primitive_type::line_strip, gfx_vtx2, gfx_colour, SHADER_GFX_COLOUR, notexture>;
	// UI shapes (PieShapes): colored triangles, either winding
	using Shapes2DPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_GFX_COLOUR>>, std::tuple<gfx_vtx2, gfx_colour>, notexture, SHADER_GFX_COLOUR>;

	template<>
	struct constant_buffer_type<SHADER_TEXT>
	{
		glm::mat4 transform_matrix;
		glm::vec2 offset;
		glm::vec2 size;
		glm::vec4 color;
		// The UI clip's edges and edge fades (pie_PushUIClip), in clip space: (edge, where its fade ends, opposite
		// edge, where its fade ends) across and down. All 0: none (shaders/rect_fade_common.glsl)
		glm::vec4 fade_x = glm::vec4(0.f);
		glm::vec4 fade_y = glm::vec4(0.f);
	};
	static_assert(offsetof(constant_buffer_type<SHADER_TEXT>, fade_x) == 96, "Must match std140 layout");

	using DrawImageTextPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_TEXT, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_TEXT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_Texture>>, SHADER_TEXT>;

	template<>
	struct constant_buffer_type<SHADER_TEXT_OUTLINED>
	{
		glm::mat4 transform_matrix;
		glm::vec2 offset;
		glm::vec2 size;
		glm::vec4 color;
		glm::vec4 fade_x = glm::vec4(0.f);
		glm::vec4 fade_y = glm::vec4(0.f);
		glm::vec4 outline_color;
	};
	static_assert(offsetof(constant_buffer_type<SHADER_TEXT_OUTLINED>, outline_color) == 128, "Must match std140 layout");

	using DrawImageTextOutlinedPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_TEXT, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_TEXT_OUTLINED>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_Texture>>, SHADER_TEXT_OUTLINED>;

	template<>
	struct constant_buffer_type<SHADER_RECT>
	{
		glm::mat4 transform_matrix;
		glm::vec2 offset;
		glm::vec2 size;
		glm::vec4 colour;
	};

	using ShadowBox2DPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_RECT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, notexture, SHADER_RECT>;
	using UniTransBoxPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_RECT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, notexture, SHADER_RECT>;

	// Styled UI box: gradient fill (with shaped falloff + dithering) and optional
	// SDF corners (rounded, chamfered or hex ends) / border, all in a single draw over the shared unit quad.
	// NOTE: layout must match the std140 uniform block in shaders/vk/uibox.{vert,frag}.
	template<>
	struct constant_buffer_type<SHADER_UI_BOX>
	{
		glm::mat4 transform_matrix;
		glm::vec2 size;				// quad size in pixels (for SDF / border math)
		glm::vec2 gradient_dir;		// (0,1)=vertical, (1,0)=horizontal, (0,0)=flat fill
		glm::vec4 colour_a;			// fill at gradient start
		glm::vec4 colour_b;			// fill at gradient end
		glm::vec4 border_colour;
		glm::vec4 corner_radii;		// px per corner: (topLeft, topRight, bottomLeft, bottomRight) - 0 = sharp
		glm::vec4 clip_rect;		// visible region in quad-local pixels (x0, y0, x1, y1) - x1 <= x0 = no clipping
		float gradient_exponent;	// 1.0 = linear, 2.0 matches an (1-t)^2 falloff from colour_a
		float border_width;			// in pixels, 0 = no border
		float edge_softness;		// alpha fade width at the SDF edge, in pixels (1.0 = crisp AA)
		float dash_length = 0.f;	// border dashes along each straight side, in pixels, 0 = solid border
		float dash_gap = 0.f;		// least gap between dashes, in pixels
		float shape_mode = 0.f;		// corner shape (ui_shape.glsl): 0 = rounded, 1 = chamfered, 2 = hex ends
		float shape_soften = 0.f;	// chamfered and hex ends: how much their corners are rounded, in pixels
		float _padding = 0.f;		// std140 alignment of clip_fade
		glm::vec4 clip_fade = glm::vec4(0.f); // fade lengths inside clip_rect's edges, in pixels: (top, bottom, left, right) - 0 = a crisp cut
	};
	static_assert(sizeof(constant_buffer_type<SHADER_UI_BOX>) % 16 == 0, "Must match std140 layout size");
	static_assert(offsetof(constant_buffer_type<SHADER_UI_BOX>, colour_a) == 80, "Must match std140 layout");
	static_assert(offsetof(constant_buffer_type<SHADER_UI_BOX>, corner_radii) == 128, "Must match std140 layout");
	static_assert(offsetof(constant_buffer_type<SHADER_UI_BOX>, gradient_exponent) == 160, "Must match std140 layout");
	static_assert(offsetof(constant_buffer_type<SHADER_UI_BOX>, dash_gap) == 176, "Must match std140 layout");
	static_assert(offsetof(constant_buffer_type<SHADER_UI_BOX>, clip_fade) == 192, "Must match std140 layout");

	using UIBoxPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_UI_BOX>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, notexture, SHADER_UI_BOX>;

	template<>
	struct constant_buffer_type<SHADER_TEXRECT>
	{
		glm::mat4 transform_matrix;
		glm::vec2 offset;
		glm::vec2 size;
		glm::vec4 color;
		// The UI clip's edges and edge fades (pie_PushUIClip), in clip space: (edge, where its fade ends, opposite
		// edge, where its fade ends) across and down. All 0: none (shaders/rect_fade_common.glsl)
		glm::vec4 fade_x = glm::vec4(0.f);
		glm::vec4 fade_y = glm::vec4(0.f);
	};
	static_assert(offsetof(constant_buffer_type<SHADER_TEXRECT>, fade_x) == 96, "Must match std140 layout");

	using DrawImagePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_TEXRECT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, std::tuple<texture_description<0, sampler_type::bilinear, kSampler_Texture>>, SHADER_TEXRECT>;

	using DrawImageAnisotropicPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_TEXRECT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, std::tuple<texture_description<0, sampler_type::anisotropic, kSampler_Texture>>, SHADER_TEXRECT>;

	using BoxFillPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_RECT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, notexture, SHADER_RECT>;
	using BoxFillAlphaPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_shadow_quad, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_RECT>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, notexture, SHADER_RECT>;

	template<>
	struct constant_buffer_type<SHADER_RECT_INSTANCED>
	{
		glm::mat4 ProjectionMatrix;
	};

	using BoxFillPSO_Instanced = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_RECT_INSTANCED>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>,
	// instance data
	vertex_buffer_description<sizeof(MultiRectPerInstanceInterleavedData), gfx_api::vertex_attribute_input_rate::instance,
		vertex_attribute_description<instance_modelMatrix, gfx_api::vertex_attribute_type::float4, 0>,
		vertex_attribute_description<instance_modelMatrix + 1, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)>,
		vertex_attribute_description<instance_modelMatrix + 2, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*2>,
		vertex_attribute_description<instance_modelMatrix + 3, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)*3>,
		vertex_attribute_description<instance_packedValues, gfx_api::vertex_attribute_type::float4, offsetof(MultiRectPerInstanceInterleavedData, offset_scale)>,
		vertex_attribute_description<instance_Colour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(MultiRectPerInstanceInterleavedData, colour)>
		>
	>, notexture, SHADER_RECT_INSTANCED>;

	template<>
	struct constant_buffer_type<SHADER_LINE>
	{
		glm::mat4 mat;
		glm::vec2 p0;
		glm::vec2 p1;
		glm::vec4 colour;
	};

	using LinePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::back>, primitive_type::lines, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_LINE>>,
	std::tuple<
	vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>, notexture, SHADER_LINE>;

	template<>
	struct constant_buffer_type<SHADER_DEBUG_TEXTURE2D_QUAD>
	{
		glm::mat4 transform_matrix;
		glm::mat4 uv_transform_matrix;
		glm::ivec4 swizzle;
		glm::vec4 color;
		int texture;
	};

	using DebugDrawTexture2DToQuad = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_TEXT, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_DEBUG_TEXTURE2D_QUAD>>,
	std::tuple<
		vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_theTexture>>, SHADER_DEBUG_TEXTURE2D_QUAD>;

	template<>
	struct constant_buffer_type<SHADER_DEBUG_TEXTURE2DARRAY_QUAD>
	{
		glm::mat4 transform_matrix;
		glm::mat4 uv_transform_matrix;
		glm::ivec4 swizzle;
		glm::vec4 color;
		int layer;
		int texture;
	};

	using DebugDrawTexture2DArrayToQuad = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_TEXT, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_DEBUG_TEXTURE2DARRAY_QUAD>>,
	std::tuple<
		vertex_buffer_description<4, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::u8x4_norm, 0>>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_theTextureArray, pixel_format_target::texture_2d_array>>, SHADER_DEBUG_TEXTURE2DARRAY_QUAD>;

	template<>
	struct constant_buffer_type<SHADER_DEBUG_TESS_QUAD>
	{
		glm::mat4 transform_matrix;
		glm::vec4 color;
		float tessLevel;
	};

	// Dev-only tessellation smoke-test pipeline (only usable when context::supportsTessellationShaders())
	using DebugDrawTessQuad = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::patch_list_4, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_DEBUG_TESS_QUAD>>,
	std::tuple<
		vertex_buffer_description<sizeof(glm::vec2), gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>>
	>, notexture, SHADER_DEBUG_TESS_QUAD>;

	template<>
	struct constant_buffer_type<SHADER_WORLD_TO_SCREEN>
	{
		// xy = rendered sub-rect fraction of the source, zw = UV clamp inside its edge
		glm::vec4 uvScaleClamp;
	};

	using WorldToScreenPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_WORLD_TO_SCREEN>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_Texture, pixel_format_target::texture_2d>>, SHADER_WORLD_TO_SCREEN>;

	template<>
	struct constant_buffer_type<SHADER_FSR1_EASU>
	{
		// the standard FsrEasuCon constant vectors
		glm::vec4 con0;
		glm::vec4 con1;
		glm::vec4 con2;
		glm::vec4 con3;
		// UV clamps keeping taps inside the rendered input viewport
		// (xy for plain taps, zw for gather quad centers)
		glm::vec4 con4;
	};

	using Fsr1EasuPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_FSR1_EASU>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_Texture, pixel_format_target::texture_2d>>, SHADER_FSR1_EASU>;

	template<>
	struct constant_buffer_type<SHADER_FSR1_RCAS>
	{
		glm::vec4 con0; // x = exp2(-sharpness) per FsrRcasCon
		glm::vec4 con1; // xy = input texel size
	};

	using Fsr1RcasPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_FSR1_RCAS>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_Texture, pixel_format_target::texture_2d>>, SHADER_FSR1_RCAS>;

	template<>
	struct constant_buffer_type<SHADER_SMAA_EDGES>
	{
		// xy = 1 / input size, zw = input size
		glm::vec4 rtMetrics;
		// xy = rendered sub-rect fraction of the input, zw = UV clamp inside its edge
		glm::vec4 uvScaleClamp;
		// x = luma contrast threshold
		glm::vec4 params;
	};

	using SmaaEdgesPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SMAA_EDGES>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<texture_description<0, sampler_type::bilinear, kSampler_colorTex, pixel_format_target::texture_2d>>, SHADER_SMAA_EDGES>;

	template<>
	struct constant_buffer_type<SHADER_SMAA_WEIGHTS>
	{
		// xy = 1 / input size, zw = input size
		glm::vec4 rtMetrics;
		// xy = rendered sub-rect fraction of the input, zw = UV clamp inside its edge
		glm::vec4 uvScaleClamp;
		// x = max orthogonal search steps, y = max diagonal search steps (0 disables
		// diagonal processing), z = corner rounding [0..1] (1 disables corner processing)
		glm::vec4 params;
	};

	using SmaaWeightsPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SMAA_WEIGHTS>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_edgesTex, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::bilinear, kSampler_areaTex, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::nearest_clamped, kSampler_searchTex, pixel_format_target::texture_2d>
	>, SHADER_SMAA_WEIGHTS>;

	template<>
	struct constant_buffer_type<SHADER_SMAA_BLEND>
	{
		// xy = 1 / input size, zw = input size
		glm::vec4 rtMetrics;
		// xy = rendered sub-rect fraction of the input, zw = UV clamp inside its edge
		glm::vec4 uvScaleClamp;
	};

	using SmaaBlendPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SMAA_BLEND>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_colorTex, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::bilinear, kSampler_blendTex, pixel_format_target::texture_2d>
	>, SHADER_SMAA_BLEND>;

	template<>
	struct constant_buffer_type<SHADER_SSAO_GENERATE>
	{
		glm::mat4 invProjectionMatrix;
		glm::mat4 projectionMatrix;
		glm::vec4 params; // radius, biasFactor, minBias, rangeScale
		glm::vec2 noiseScale;
		float sampleCount;
		float padding;
		glm::vec4 kernel[SSAO_KERNEL_SIZE];
		glm::vec4 uvScaleClamp;
	};

	using SSAOGeneratePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SSAO_GENERATE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_depthTexture, pixel_format_target::texture_2d>, // depth
		texture_description<1, sampler_type::nearest_clamped, kSampler_normalsTexture, pixel_format_target::texture_2d>, // normals
		texture_description<2, sampler_type::bilinear_repeat, kSampler_noiseTexture, pixel_format_target::texture_2d> // noise
	>, SHADER_SSAO_GENERATE>;

	// Shared transport/mechanics only. Effect shaders still own validity,
	// accumulation, clear values, formats, and compose semantics.
	struct DepthAwareBlurConstants
	{
		glm::vec2 blurDirection;
		float depthSigma;
		float tapPairs;
		glm::vec4 valueUvScaleClamp;
		glm::vec4 depthUvScaleClamp;
	};
	static_assert(sizeof(DepthAwareBlurConstants) == 48, "Depth-aware blur cbuffer must match std140");
	static_assert(offsetof(DepthAwareBlurConstants, valueUvScaleClamp) % 16 == 0, "Blur UV clamp must sit where std140 puts a vec4");

	template<>
	struct constant_buffer_type<SHADER_SSAO_BLUR> : DepthAwareBlurConstants {};

	using SSAOBlurPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SSAO_BLUR>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_occlusionTexture, pixel_format_target::texture_2d>, // occlusion
		texture_description<1, sampler_type::nearest_depth, kSampler_depthTexture, pixel_format_target::texture_2d> // depth
	>, SHADER_SSAO_BLUR>;

	struct BilinearResampleConstants
	{
		glm::vec4 uvScaleClamp;
	};

	template<>
	struct constant_buffer_type<SHADER_BILINEAR_RESAMPLE> : BilinearResampleConstants {};

	using BilinearResamplePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_BILINEAR_RESAMPLE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_sourceTexture, pixel_format_target::texture_2d>
	>, SHADER_BILINEAR_RESAMPLE>;

	template<>
	struct constant_buffer_type<SHADER_SCENE_COMPOSE>
	{
		glm::mat4 invProjectionMatrix;
		glm::vec4 sceneUvScaleClamp;
		glm::vec4 depthUvScaleClamp;
		glm::vec4 normalsUvScaleClamp;
		glm::vec4 ssaoUvScaleClamp;
		glm::vec4 ssrUvScaleClamp;
		glm::vec4 fogColor;
		float fogBegin = 0.f;
		float fogEnd = 0.f;
		float fogEnabled = 0.f;
		/// 0 when SSAO is off
		float ssaoIntensity = 0.f;
		/// 0 when SSR is off
		float ssrIntensity = 0.f;
		float ssrF0 = 0.f;
		/// 1 when linear lighting is on
		float linearLighting = 0.f;
		/// 1 when the scene color was resolved from MSAA (the prepass is single-sample)
		float sceneMsaa = 0.f;
	};
	static_assert(sizeof(constant_buffer_type<SHADER_SCENE_COMPOSE>) == 192, "Scene compose cbuffer must match std140");
	static_assert(offsetof(constant_buffer_type<SHADER_SCENE_COMPOSE>, fogColor) == 144, "The vec4s must follow the matrix with no gap");

	using SceneComposePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SCENE_COMPOSE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_sceneTexture, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_depth, kSampler_prepassDepth, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::nearest_clamped, kSampler_prepassNormals, pixel_format_target::texture_2d>,
		texture_description<3, sampler_type::bilinear, kSampler_ssaoTexture, pixel_format_target::texture_2d>,
		texture_description<4, sampler_type::bilinear, kSampler_ssrTexture, pixel_format_target::texture_2d>
	>, SHADER_SCENE_COMPOSE>;

	template<>
	struct constant_buffer_type<SHADER_SSR_GENERATE>
	{
		glm::mat4 invProjectionMatrix;
		glm::mat4 projectionMatrix;
		glm::mat4 viewToSkyLocal;
		glm::vec4 params;
		glm::vec4 generatePixelUV; // xy = 1 / used viewport of this pass (not alloc size)
		glm::vec4 prepassUvScaleClamp;
		glm::vec4 sceneUvScaleClamp;
		glm::vec4 skyFogColor;
		float stepCount;
		float skyboxAvailable = 0.f;
		glm::vec2 projZCoeffs{}; // x = P[2][2], y = P[3][2]; see wzGetViewZ
		/// 1 when linear lighting is on
		float linearLighting = 0.f;
		float padding0 = 0.f;
		float padding1 = 0.f;
		float padding2 = 0.f;
	};

	using SSRGeneratePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SSR_GENERATE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>>
	>,
	std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_depthTexture, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_clamped, kSampler_normalsTexture, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::bilinear, kSampler_sceneTexture, pixel_format_target::texture_2d>,
		texture_description<3, sampler_type::bilinear_repeat, kSampler_skyboxTexture, pixel_format_target::texture_2d>
	>, SHADER_SSR_GENERATE>;

	template<>
	struct constant_buffer_type<SHADER_SSR_BLUR> : DepthAwareBlurConstants {};

	using SSRBlurPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SSR_BLUR>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>>
	>,
	std::tuple<
		texture_description<0, sampler_type::nearest_clamped, kSampler_ssrTexture, pixel_format_target::texture_2d>, // premul SSR
		texture_description<1, sampler_type::nearest_depth, kSampler_depthTexture, pixel_format_target::texture_2d>  // depth
	>, SHADER_SSR_BLUR>;

	template<>
	struct constant_buffer_type<SHADER_CONTACT_SHADOW_GENERATE>
	{
		glm::mat4 invProjectionMatrix;
		glm::mat4 projectionMatrix;
		glm::mat4 viewMatrix;
		glm::vec4 sunDirWorld;
		glm::vec4 params;              // x=maxRayLength, y=thicknessCap, z=nearPlane, w=rayBias
		glm::vec4 fadeParams;          // x=minRayStart, y=fadeStartViewZ, z=fadeEndViewZ, w=edgeFadeWidth
		glm::vec4 generatePixelUV;     // xy = 1 / generate viewport
		glm::vec4 prepassUvScaleClamp;
		glm::vec2 projZCoeffs;
		float stepCount;
		float padding = 0.f;
	};
	// 3 mat4 + 5 vec4 + one std140 vec2/float/float group. The vec2 starts on a
	// 16-byte boundary, so the two floats pack beside it and the block ends on one.
	static_assert(sizeof(constant_buffer_type<SHADER_CONTACT_SHADOW_GENERATE>) == 288, "Contact-shadow generate cbuffer must match std140");
	static_assert(offsetof(constant_buffer_type<SHADER_CONTACT_SHADOW_GENERATE>, projZCoeffs) % 16 == 0, "projZCoeffs must sit where std140 puts a vec2 after a vec4");
	static_assert(offsetof(constant_buffer_type<SHADER_CONTACT_SHADOW_GENERATE>, stepCount) == offsetof(constant_buffer_type<SHADER_CONTACT_SHADOW_GENERATE>, projZCoeffs) + sizeof(glm::vec2), "stepCount must follow projZCoeffs with no gap");

	using ContactShadowGeneratePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_CONTACT_SHADOW_GENERATE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_depthTexture, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_clamped, kSampler_normalsTexture, pixel_format_target::texture_2d>
	>, SHADER_CONTACT_SHADOW_GENERATE>;

	template<>
	struct constant_buffer_type<SHADER_CONTACT_SHADOW_BLUR> : DepthAwareBlurConstants {};

	using ContactShadowBlurPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_CONTACT_SHADOW_BLUR>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_occlusionTexture, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_depth, kSampler_depthTexture, pixel_format_target::texture_2d>
	>, SHADER_CONTACT_SHADOW_BLUR>;

	template<>
	struct constant_buffer_type<SHADER_SCENE_TONEMAP>
	{
		glm::vec4 uvScaleClamp;
		float tonemapKnee;
		/// 1 when linear lighting is on, so the result has to be encoded for display
		float encodeOutput;
		float padding0;
		float padding1;
		glm::vec4 bloomUvScaleClamp; // of bloom level 0
		glm::vec4 bloomParams;       // xy = 1 / bloom level 0 size, z = tent radius, w = bloom strength (0 = no bloom)
	};

	using SceneTonemapPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_SCENE_TONEMAP>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_sceneTexture, pixel_format_target::texture_2d>, // scene
		texture_description<1, sampler_type::bilinear, kSampler_bloomTexture, pixel_format_target::texture_2d> // bloom level 0
	>, SHADER_SCENE_TONEMAP>;

	// Bloom (bloom_pass.cpp)
	template<>
	struct constant_buffer_type<SHADER_BLOOM_DOWNSAMPLE>
	{
		glm::vec4 uvScaleClamp; // of the source
		glm::vec4 params;       // xy = 1 / source size, z = 1 for the 9-tap fit, w = threshold (first step only)
	};

	template<>
	struct constant_buffer_type<SHADER_BLOOM_UPSAMPLE>
	{
		glm::vec4 uvScaleClamp; // of the smaller level being read
		glm::vec4 params;       // xy = 1 / its texture size, z = tent radius
	};


	template<REND_MODE BlendMode, SHADER_MODE Shader>
	using BloomPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<BlendMode, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<Shader>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>,
	std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_sourceTexture, pixel_format_target::texture_2d>
	>, Shader>;

	using BloomDownsamplePSO = BloomPSO<REND_OPAQUE, SHADER_BLOOM_DOWNSAMPLE>;
	// REND_ADDITIVE scales by the source alpha, so the bloom shaders write alpha 1
	using BloomUpsamplePSO = BloomPSO<REND_ADDITIVE, SHADER_BLOOM_UPSAMPLE>;

	// Design Bay: the animated 3D main menu backdrop (src/titleui/menuscene)
	inline constexpr char kSampler_menuShadowAtlas[] = "shadowAtlas";
	inline constexpr char kSampler_menuShadowDome[] = "shadowDome";
	inline constexpr char kSampler_menuSceneColor[] = "sceneColor";
	inline constexpr char kSampler_menuReflection[] = "reflection";
	inline constexpr char kSampler_menuReflectionBlur[] = "reflectionBlur";
	inline constexpr char kSampler_menuSceneDepth[] = "sceneDepth";
	inline constexpr char kSampler_menuDofHalf[] = "dofHalf";
	inline constexpr char kSampler_menuDofTiles[] = "dofTiles";
	inline constexpr char kSampler_menuDofVariation[] = "dofVariation";
	inline constexpr char kSampler_menuDofReach[] = "dofReach";
	inline constexpr char kSampler_menuHaze[] = "hazeColor";
	inline constexpr char kSampler_menuHazeNoise[] = "hazeNoise";
	inline constexpr char kSampler_menuContact[] = "contactShade";
	inline constexpr char kSampler_menuFloorShadow[] = "floorShadow";
	inline constexpr char kSampler_menuGlow[] = "glowTexture";
	inline constexpr char kSampler_menuLensFx[] = "lensFxTexture";
	/// Sky-visibility ("dome") directions the shadow atlas holds at most
	static constexpr size_t MENU_DOME_MAX = 32;
	/// Contact shadows the background takes besides the unit's own (the other units on show)
	static constexpr size_t MENU_CONTACT_MAX = 4;

	/// What the model, background and particle shaders share about the lighting (std140: all vec4s)
	struct MenuLightingConstants
	{
		glm::vec4 shadowParams;  // x = normal offset (world), y = depth bias, z = blocker search radius (key uv), w = penumbra (key uv per depth unit)
		glm::vec4 atlas;         // xy = key light region uv scale, zw = 1 / atlas size (texels)
		glm::vec4 domeTile;      // xy = dome region uv origin, zw = one tile's uv size
		glm::vec4 domeParams;    // x = direction count (0 = none), y = tile columns, z = depth half range (world), w = normal offset (world)
		glm::vec4 domeCenter;    // xyz = center, w = orthographic half extent
		glm::vec4 pointPos;      // the Repair Bay's arc light: xyz, w = radius (0 = off)
		glm::vec4 pointColor;    // rgb (intensity premultiplied)
		glm::vec4 pointPos2;     // a second local light (a VTOL's engines): xyz, w = radius (0 = off)
		glm::vec4 pointColor2;   // rgb
		glm::vec4 volume;        // x = steps (0 = off), y = density, z = phase g, w = height falloff
		glm::vec4 volumeColor;   // rgb
		glm::vec4 beam;          // xyz = a point on the key light beam axis, w = beam radius
		glm::vec4 sweep;         // a light sweep: xyz = its direction across the unit, w = how far along (world, from sweepCenter)
		glm::vec4 sweepCenter;   // xyz = the unit's center, w = the band's half width (world, 0 = no sweep)
		glm::vec4 sweepColor;    // rgb (intensity premultiplied)
		glm::vec4 haze;          // drifting noise in the beam's haze: x = amount (0 = even), y = frequency (1 / world), z = drift (world / s), w = time
		glm::vec4 cookie;        // a patterned key light (and beam): x = pattern (0 none, 1 slats, 2 grid), y = stripes across the key light's view, z = softness, w = depth of the dark bands
		glm::vec4 skyReach;      // the sky occlusion fades out from x to y (world, from domeCenter), and isn't looked up beyond (y = 0: everywhere)
		glm::vec4 domeDirs[MENU_DOME_MAX]; // xyz = direction towards the "sky light"
	};

	struct MenuShowcaseConstants
	{
		glm::mat4 projectionMatrix;
		glm::mat4 viewMatrix;
		glm::mat4 modelMatrix;
		glm::mat4 normalMatrix;
		glm::mat4 shadowMatrix;  // world -> key light shadow uv + depth
		glm::vec4 cameraPos;
		glm::vec4 keyDir;        // xyz = direction to the key light, w = 1 when the shadow atlas is bound (2: lit more simply)
		glm::vec4 keyColor;      // rgb, a = wrap
		glm::vec4 fillDir;
		glm::vec4 fillColor;
		glm::vec4 rimColor;      // rgb, a = rim exponent
		glm::vec4 skyAmbient;    // rgb, a = studio environment (softbox) strength
		glm::vec4 groundAmbient; // rgb, a = ambient strength
		glm::vec4 teamColour;
		glm::vec4 params;        // x = materialize, y = hologram, z = alpha, w = flash
		glm::vec4 params2;       // x = time, y = dissolve edge width, z = clip plane enabled, w = AO strength
		glm::vec4 clipPlane;
		glm::vec4 holoColor;     // rgb, a = scanline frequency
		glm::vec4 flags;         // x = tcmask, y = normal map, z = specular map, w = has tangents
		glm::vec4 flags2;        // x = albedo is linear, y = output linear, z = dissolve seed, w = mirrored (floor reflection)
		glm::vec4 material;      // x = micro detail, y = derived bump height, z = derived material amount, w = damage
		glm::vec4 extra;         // x = reflection fade height, y = volumetric on this draw, z = ember glow, w = distance haze
		glm::vec4 tint;          // rgb = a metal finish's color (gold), a = amount (0 = the model's own)
		glm::vec4 emissive;      // rgb = glow (premultiplied), a = 1: only the bright texels glow (a carved face), 0: all
		glm::vec4 flashColor;    // rgb = the lock-on flash's color, a = amount (0 = the rim / hologram colors)
		glm::vec4 slice;         // fabrication: x = 1 draw below the plane, -1 above it (0 = all), y = the plane's height (world), z = its glow's width
		MenuLightingConstants lighting;
	};
	template<> struct constant_buffer_type<SHADER_MENU_SHOWCASE> : MenuShowcaseConstants {};
	template<> struct constant_buffer_type<SHADER_MENU_SHOWCASE_SHADOWED> : MenuShowcaseConstants {};

	template<typename Rasterizer, SHADER_MODE Shader, typename Textures>
	using MenuShowcasePSOBase = typename gfx_api::pipeline_state_helper<Rasterizer, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<Shader>>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float4, 0>>,
	vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<tangent, gfx_api::vertex_attribute_type::float4, 0>>
	>, Textures, Shader>;

	using MenuShowcaseTextures = std::tuple<
	texture_description<0, sampler_type::anisotropic, kSampler_Texture>, // diffuse
	texture_description<1, sampler_type::bilinear, kSampler_TextureTcmask>, // team color mask
	texture_description<2, sampler_type::anisotropic, kSampler_TextureNormal>, // normal map
	texture_description<3, sampler_type::anisotropic, kSampler_TextureSpecular> // specular map
	>;
	using MenuShowcaseShadowedTextures = std::tuple<
	texture_description<0, sampler_type::anisotropic, kSampler_Texture>, // diffuse
	texture_description<1, sampler_type::bilinear, kSampler_TextureTcmask>, // team color mask
	texture_description<2, sampler_type::anisotropic, kSampler_TextureNormal>, // normal map
	texture_description<3, sampler_type::anisotropic, kSampler_TextureSpecular>, // specular map
	texture_description<4, sampler_type::nearest_depth, kSampler_menuShadowAtlas, pixel_format_target::texture_2d>, // shadow atlas (raw depth)
	texture_description<5, sampler_type::nearest_depth, kSampler_menuShadowDome, pixel_format_target::texture_2d> // its sky-visibility maps
	>;

	template<REND_MODE BlendMode, cull_mode Cull>
	using MenuShowcasePSO = MenuShowcasePSOBase<rasterizer_state<BlendMode, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, Cull>,
		SHADER_MENU_SHOWCASE, MenuShowcaseTextures>;
	template<REND_MODE BlendMode, cull_mode Cull>
	using MenuShowcaseShadowedPSO = MenuShowcasePSOBase<rasterizer_state<BlendMode, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, Cull>,
		SHADER_MENU_SHOWCASE_SHADOWED, MenuShowcaseShadowedTextures>;

	using MenuShowcaseOpaquePSO = MenuShowcasePSO<REND_OPAQUE, cull_mode::back>;
	using MenuShowcaseAlphaPSO = MenuShowcasePSO<REND_ALPHA, cull_mode::back>;
	using MenuShowcaseShadowedOpaquePSO = MenuShowcaseShadowedPSO<REND_OPAQUE, cull_mode::back>;
	using MenuShowcaseShadowedAlphaPSO = MenuShowcaseShadowedPSO<REND_ALPHA, cull_mode::back>;
	// The floor reflection draws mirrored models: their winding is reversed, so no culling (depth sorts them)
	using MenuShowcaseMirroredPSO = MenuShowcasePSO<REND_OPAQUE, cull_mode::none>;
	using MenuShowcaseShadowedMirroredPSO = MenuShowcaseShadowedPSO<REND_OPAQUE, cull_mode::none>;

	template<>
	struct constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH>
	{
		glm::mat4 modelViewProjectionMatrix;
		glm::vec4 tile; // xy = NDC scale, zw = NDC offset of this light view's tile in the atlas
	};
	template<> struct constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH_KEY> : constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH> {};

	// No culling: classic models don't agree on their winding
	using MenuShowcaseDepthPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH>>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>
	>, notexture, SHADER_MENU_SHOWCASE_DEPTH>;
	// The key light's view filling its target: nothing to keep in a tile, so no discard
	using MenuShowcaseDepthKeyPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH_KEY>>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>
	>, notexture, SHADER_MENU_SHOWCASE_DEPTH_KEY>;
	// The same shader, clearing one tile of the atlas (a quad at the far plane, written whatever is there)
	using MenuShowcaseDepthClearPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_SHOWCASE_DEPTH>>,
	std::tuple<
	vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>
	>, notexture, SHADER_MENU_SHOWCASE_DEPTH>;

	struct MenuBackgroundConstants
	{
		glm::mat4 invViewProj;
		glm::mat4 viewProj;
		glm::mat4 shadowMatrix;
		glm::vec4 cameraPos;
		glm::vec4 keyDir;     // w = 1 when the shadow atlas is bound
		glm::vec4 keyColor;
		glm::vec4 skyTop;
		glm::vec4 skyHorizon;
		glm::vec4 floorColor;
		glm::vec4 gridColor;  // rgb, a = grid cell size
		glm::vec4 fogColor;   // rgb, a = amount
		glm::vec4 params;     // x = time, y = pad radius, z = fog density, w = light shaft intensity (without volumetrics)
		glm::vec4 params2;    // x = vignette, y = dim, z = output linear, w = unused
		glm::vec4 contact;    // xz = contact shadow center, y = fade (0 = full strength), w = radius
		glm::vec4 shaft;      // xyz = light shaft apex, w = cone half-angle tangent
		glm::vec4 viewport;   // x = ring pulse, y = AO strength, z = seconds since the hex pulse (< 0: none), w = shadow strength
		glm::vec4 floorParams; // x = reflectivity (0 = no reflection drawn), y = 1: clear only, z = floor gloss
		glm::vec4 reflectionUv[2]; // (the glossy floor) uv scale and clamp of the reflection and its blur
		glm::vec4 reflectionParams; // x = the height (world) at which the reflection is fully blurred, y = blur at contact (0..1)
		glm::vec4 floorShadowUv; // the floor's shadows from their half resolution pass (x > 0: with it): uv scale and clamp
		glm::vec4 contacts[MENU_CONTACT_MAX]; // more contact shadows (several units): as `contact`, w = 0: none
		glm::vec4 ring;       // a ring around a unit (a highlight): xz = center, y = intensity (0: none), w = radius
		MenuLightingConstants lighting;
	};
	template<> struct constant_buffer_type<SHADER_MENU_BACKGROUND> : MenuBackgroundConstants {};
	template<> struct constant_buffer_type<SHADER_MENU_BACKGROUND_SHADOWED> : MenuBackgroundConstants {};
	template<> struct constant_buffer_type<SHADER_MENU_BACKGROUND_GLOSSY> : MenuBackgroundConstants {};

	template<REND_MODE BlendMode, SHADER_MODE Shader, typename Textures>
	using MenuBackgroundPSOBase = typename gfx_api::pipeline_state_helper<rasterizer_state<BlendMode, DEPTH_CMP_ALWAYS_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<Shader>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, Textures, Shader>;
	// (the floor's shadows: from their half resolution pass, or - unused - the atlas again)
	using MenuBackgroundShadowTextures = std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_menuShadowAtlas, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::bilinear, kSampler_menuFloorShadow, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::nearest_depth, kSampler_menuShadowDome, pixel_format_target::texture_2d>
	>;

	// The background writes the depth of the pad itself (gl_FragDepth), so it always passes.
	// The alpha variants blend the floor over the reflection drawn before it (the sky writes alpha 1).
	using MenuBackgroundPSO = MenuBackgroundPSOBase<REND_OPAQUE, SHADER_MENU_BACKGROUND, notexture>;
	using MenuBackgroundAlphaPSO = MenuBackgroundPSOBase<REND_ALPHA, SHADER_MENU_BACKGROUND, notexture>;
	using MenuBackgroundShadowedPSO = MenuBackgroundPSOBase<REND_OPAQUE, SHADER_MENU_BACKGROUND_SHADOWED, MenuBackgroundShadowTextures>;
	using MenuBackgroundShadowedAlphaPSO = MenuBackgroundPSOBase<REND_ALPHA, SHADER_MENU_BACKGROUND_SHADOWED, MenuBackgroundShadowTextures>;
	/// The glossy floor: samples the reflection (drawn in its own pass) and its blur, instead of blending over it
	using MenuBackgroundGlossyTextures = std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_menuShadowAtlas, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::bilinear, kSampler_menuReflection, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::bilinear, kSampler_menuReflectionBlur, pixel_format_target::texture_2d>,
		texture_description<3, sampler_type::bilinear, kSampler_menuFloorShadow, pixel_format_target::texture_2d>,
		texture_description<4, sampler_type::nearest_depth, kSampler_menuShadowDome, pixel_format_target::texture_2d>
	>;
	using MenuBackgroundGlossyPSO = MenuBackgroundPSOBase<REND_OPAQUE, SHADER_MENU_BACKGROUND_GLOSSY, MenuBackgroundGlossyTextures>;

	template<>
	struct constant_buffer_type<SHADER_MENU_PARTICLE>
	{
		glm::mat4 viewProj;
		glm::vec4 params; // x = output linear, y = alpha blended, z = shape (0 = soft dot, 1 = paper rectangle, 2 = disc)
	};

	/// One particle vertex: world position, corner uv, color (rgb, a = intensity)
	struct MenuParticleVertex
	{
		float pos[3];
		float uv[2];
		float colour[4];
	};

	template<REND_MODE BlendMode, DEPTH_MODE DepthMode = DEPTH_CMP_LEQ_WRT_OFF>
	using MenuParticlePSOBase = typename gfx_api::pipeline_state_helper<rasterizer_state<BlendMode, DepthMode, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_PARTICLE>>,
	std::tuple<
		vertex_buffer_description<sizeof(MenuParticleVertex), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>,
			vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float2, 3 * sizeof(float)>,
			vertex_attribute_description<color, gfx_api::vertex_attribute_type::float4, 5 * sizeof(float)>
		>
	>, notexture, SHADER_MENU_PARTICLE>;
	/// Sparks, dust, glows (additive)
	using MenuParticlePSO = MenuParticlePSOBase<REND_ADDITIVE>;
	/// Smoke (alpha blended: the vertex color's alpha is the opacity)
	using MenuParticleAlphaPSO = MenuParticlePSOBase<REND_ALPHA>;
	/// The sky (a moon, its halo): drawn over the background before anything else, so no depth test
	using MenuSkyPSO = MenuParticlePSOBase<REND_ADDITIVE, DEPTH_CMP_ALWAYS_WRT_OFF>;
	using MenuSkyAlphaPSO = MenuParticlePSOBase<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF>;

	template<>
	struct constant_buffer_type<SHADER_MENU_SPRITE>
	{
		glm::mat4 viewProj;
		glm::vec4 params; // x = output linear
	};

	/// Textured, additive camera-facing quads (the game's repair flash)
	using MenuSpritePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ADDITIVE, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_SPRITE>>,
	std::tuple<
		vertex_buffer_description<sizeof(MenuParticleVertex), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>,
			vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float2, 3 * sizeof(float)>,
			vertex_attribute_description<color, gfx_api::vertex_attribute_type::float4, 5 * sizeof(float)>
		>
	>, std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_Texture, pixel_format_target::texture_2d>
	>, SHADER_MENU_SPRITE>;

	template<>
	struct constant_buffer_type<SHADER_MENU_DETAIL>
	{
		glm::vec4 uvScaleClamp; // of the scene color / depth
		glm::vec4 params;       // xy = 1 / scene size, z = pixels per unit of view-space slope (focal length, pixels), w = resolution scale
		glm::vec4 lens;         // x = near plane, y = far plane, z = contact shading radius (world), w = its strength
		glm::vec4 proj;         // the projection: x = [0][0], y = [1][1], z = [2][0], w = [2][1]
		glm::vec4 detail;       // x = crease strength, y = edge highlight strength, z = 1: the contact shading in the haze's alpha, w = (unused)
		glm::vec4 haze;         // the beam's haze from its half resolution pass: x = 1 to add it, y = 1: the output is linear, z = vignette, w = scale
		glm::vec4 hazeUv;       // of the haze
		glm::vec4 contactUv;    // the contact shading from its half resolution pass (x > 0: with it): uv scale and clamp
	};

	using MenuDetailPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_DETAIL>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_clamped, kSampler_menuSceneColor, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_depth, kSampler_menuSceneDepth, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::bilinear, kSampler_menuHaze, pixel_format_target::texture_2d>,
		texture_description<3, sampler_type::bilinear, kSampler_menuContact, pixel_format_target::texture_2d>
	>, SHADER_MENU_DETAIL>;

	/// The contact shading at half resolution (the detail pass's constants: see menu_contact.frag)
	template<> struct constant_buffer_type<SHADER_MENU_CONTACT> : constant_buffer_type<SHADER_MENU_DETAIL> {};
	using MenuContactPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_CONTACT>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_menuSceneDepth, pixel_format_target::texture_2d>
	>, SHADER_MENU_CONTACT>;

	/// The key light beam's haze at half resolution (the background's constants: see menu_haze_shading.glsl), and with
	/// it the contact shading into its alpha (the detail pass's constants, see menu_detail_common.glsl)
	template<> struct constant_buffer_type<SHADER_MENU_HAZE> : MenuBackgroundConstants
	{
		glm::vec4 contactScaleClamp;
		glm::vec4 contactParams;
		glm::vec4 contactLens;
		glm::vec4 contactProj;
	};
	using MenuHazePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_HAZE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_menuShadowAtlas, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_depth, kSampler_menuSceneDepth, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::bilinear_repeat, kSampler_menuHazeNoise, pixel_format_target::texture_2d>,
		texture_description<3, sampler_type::nearest_depth, kSampler_menuShadowDome, pixel_format_target::texture_2d>
	>, SHADER_MENU_HAZE>;

	/// The floor's shadows at half resolution (the background's constants: see menu_floor_shadow_shading.glsl)
	template<> struct constant_buffer_type<SHADER_MENU_FLOOR_SHADOW> : MenuBackgroundConstants {};
	using MenuFloorShadowPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_FLOOR_SHADOW>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_menuShadowAtlas, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_depth, kSampler_menuShadowDome, pixel_format_target::texture_2d>
	>, SHADER_MENU_FLOOR_SHADOW>;

	template<>
	struct constant_buffer_type<SHADER_MENU_DOF>
	{
		glm::vec4 uvScaleClamp; // of the scene color / depth
		glm::vec4 params;       // xy = 1 / scene size, z = max blur radius (texels), w = taps
		glm::vec4 lens;         // x = near plane, y = far plane, z = focus distance, w = in-focus half range
		glm::vec4 lens2;        // x = blur per unit of defocus (texels), y = foreground blur scale, z = hexagonal aperture, w = highlight weight
		glm::vec4 lens3;        // x = axial chromatic aberration, y = mode (1 the half resolution pass, 2 the full resolution pass after it), zw = (2) where the blur is wholly the half resolution's, and where it starts to be (texels)
		glm::vec4 halfUv;       // (mode 2) of the half resolution pass's output
		glm::vec4 reachUv;      // of the largest blur within reach (or, in its own pass, of the largest blur in each block)
		glm::vec4 reach;        // zw = the size of the largest blur within reach (texels), xy unused
	};

	using MenuDofPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_DOF>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_menuSceneColor, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_depth, kSampler_menuSceneDepth, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::bilinear, kSampler_menuDofHalf, pixel_format_target::texture_2d>,
		texture_description<3, sampler_type::nearest_clamped, kSampler_menuDofReach, pixel_format_target::texture_2d>
	>, SHADER_MENU_DOF>;

	/// How the scene's colors vary in each 2x2 pixels (the depth of field's constants: see menu_dof_variation.frag)
	template<> struct constant_buffer_type<SHADER_MENU_DOF_VARIATION> : constant_buffer_type<SHADER_MENU_DOF> {};
	using MenuDofVariationPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_DOF_VARIATION>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_clamped, kSampler_menuSceneColor, pixel_format_target::texture_2d>
	>, SHADER_MENU_DOF_VARIATION>;

	/// The depth of field's largest blur in each 8x8 block of the scene, then within reach of each block (the depth
	/// of field's constants: see menu_dof_tiles.frag and menu_dof_reach.frag)
	template<> struct constant_buffer_type<SHADER_MENU_DOF_TILES> : constant_buffer_type<SHADER_MENU_DOF> {};
	using MenuDofTilesPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_DOF_TILES>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_menuSceneDepth, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::nearest_clamped, kSampler_menuDofVariation, pixel_format_target::texture_2d>
	>, SHADER_MENU_DOF_TILES>;

	template<> struct constant_buffer_type<SHADER_MENU_DOF_REACH> : constant_buffer_type<SHADER_MENU_DOF> {};
	using MenuDofReachPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_DOF_REACH>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_clamped, kSampler_menuDofTiles, pixel_format_target::texture_2d>
	>, SHADER_MENU_DOF_REACH>;

	template<>
	struct constant_buffer_type<SHADER_MENU_ACCUM>
	{
		glm::vec4 uvScaleClamp; // of the scene color
		glm::vec4 params;       // x = this frame's weight in the running mean (1 = a copy), yzw = (unused)
	};

	template<REND_MODE blend>
	using MenuAccumPSOBase = typename gfx_api::pipeline_state_helper<rasterizer_state<blend, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_ACCUM>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::nearest_clamped, kSampler_menuSceneColor, pixel_format_target::texture_2d>
	>, SHADER_MENU_ACCUM>;
	// (alpha blended: the frame at its weight over the mean so far)
	using MenuAccumPSO = MenuAccumPSOBase<REND_ALPHA>;
	// (the first frame, at weight 1, is copied rather than blended, as a new target may hold anything, NaNs included)
	using MenuAccumCopyPSO = MenuAccumPSOBase<REND_OPAQUE>;

	template<>
	struct constant_buffer_type<SHADER_MENU_COMPOSITE>
	{
		glm::vec4 uvScaleClamp;     // of the scene
		glm::vec4 glowUvScaleClamp; // of the glow (blur chain) level
		glm::vec4 grade;            // x = contrast, y = saturation, z = warm highlights / cool shadows, w = exposure
		glm::vec4 lens;             // x = vignette, y = grain, z = lens dirt, w = chromatic aberration (uv at the corners)
		glm::vec4 params;           // x = time, y = aspect, z = glow available, w = dim
		glm::vec4 tint;             // rgb = a final color multiplier (1 = none)
		glm::vec4 fx;               // x = scanlines (a retro look), y = glitch (horizontal tearing), z = anamorphic streaks, w = their threshold
		glm::vec4 lensFxUv;         // the lens dirt and the streaks from their low resolution pass (x > 0: with it): uv scale and clamp
		glm::vec4 fx2;              // x = halation
	};

	using MenuCompositePSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_COMPOSITE>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_menuSceneColor, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::bilinear, kSampler_menuGlow, pixel_format_target::texture_2d>,
		texture_description<2, sampler_type::bilinear, kSampler_menuLensFx, pixel_format_target::texture_2d>
	>, SHADER_MENU_COMPOSITE>;

	/// The lens dirt and the anamorphic streaks at a quarter of the resolution (the composite's constants: see menu_lens.glsl)
	template<> struct constant_buffer_type<SHADER_MENU_LENS_FX> : constant_buffer_type<SHADER_MENU_COMPOSITE> {};
	using MenuLensFxPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_LENS_FX>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_menuGlow, pixel_format_target::texture_2d>
	>, SHADER_MENU_LENS_FX>;

	/// The frosted glass's blur chain straight from the scene down to an eighth of its size (see menu_blur8.frag)
	template<>
	struct constant_buffer_type<SHADER_MENU_BLUR8>
	{
		glm::vec4 uvScaleClamp; // of the source
		glm::vec4 params;       // xy = 1 / source size
	};
	using MenuBlur8PSO = BloomPSO<REND_OPAQUE, SHADER_MENU_BLUR8>;

	template<>
	struct constant_buffer_type<SHADER_MENU_FROSTED>
	{
		glm::mat4 transformationMatrix;
		glm::vec4 uvScaleClamp; // of the blurred backdrop
		glm::vec4 drawable;     // xy = 1 / drawable size, z = opacity
		glm::vec4 tint;         // rgb, a = tint amount
		glm::vec4 rect;         // the panel's UI rectangle (x0, y0, x1, y1)
		glm::vec4 shape = glm::vec4(0.f);   // corner shape (shaders/ui_shape.glsl): x = mode, y = soften (px), w = 1 to cut the panel to it
		glm::vec4 corners = glm::vec4(0.f); // per corner (top left, top right, bottom left, bottom right), px
	};

	using MenuFrostedPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_ALPHA, DEPTH_CMP_ALWAYS_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_MENU_FROSTED>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		texture_description<0, sampler_type::bilinear, kSampler_sourceTexture, pixel_format_target::texture_2d>
	>, SHADER_MENU_FROSTED>;
	// Debris chips: procedural meshes, one instance per spawn record, evaluated by the vertex shader.
	// The scene pipeline reuses the instanced mesh fragment shader and its uniform blocks and textures.
	struct ChipSpawnRecord
	{
		glm::vec4 c0; // spawn position (drawn coordinates: x, height, -map y), birth time (ms, modulo 2^24)
		glm::vec4 c1; // launch velocity (units/s), lifetime (ms)
		glm::vec4 c2; // first landing time (s), ground slope along x and z, packed family, flags, hops and bounciness
		glm::vec4 c3; // bounding radius, spin (rad/s), seed, base color (sRGB, 8 bits per channel)
	};
	static_assert(sizeof(ChipSpawnRecord) == 64, "Chip records are four float4 attributes");

	template<typename UniformBlocks, typename Textures, SHADER_MODE shader>
	using ChipPSOTemplate = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangles, index_type::u16,
	UniformBlocks,
	std::tuple<
		vertex_buffer_description<sizeof(glm::vec4), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<chip_corner, gfx_api::vertex_attribute_type::float4, 0>
		>,
		vertex_buffer_description<sizeof(ChipSpawnRecord), gfx_api::vertex_attribute_input_rate::instance,
			vertex_attribute_description<chip_a0, gfx_api::vertex_attribute_type::float4, 0>,
			vertex_attribute_description<chip_a1, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4)>,
			vertex_attribute_description<chip_a2, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4) * 2>,
			vertex_attribute_description<chip_a3, gfx_api::vertex_attribute_type::float4, sizeof(glm::vec4) * 3>
		>
	>,
	Textures, shader>;

	using ChipPSO = ChipPSOTemplate<
		std::tuple<Draw3DShapeInstancedGlobalUniforms, Draw3DShapeInstancedPerMeshUniforms>,
		std::tuple<
			texture_description<0, sampler_type::bilinear, kSampler_Texture>, // grime
			texture_description<1, sampler_type::bilinear, kSampler_TextureTcmask>,
			texture_description<2, sampler_type::anisotropic, kSampler_TextureNormal>,
			texture_description<3, sampler_type::bilinear, kSampler_TextureSpecular>, // gloss
			texture_description<4, sampler_type::bilinear_border, kSampler_shadowMap, pixel_format_target::depth_map, border_color::opaque_white>,
			texture_description<5, sampler_type::bilinear, kSampler_lightmap_tex>,
			texture_description<6, sampler_type::bilinear, kSampler_contactShadowTex>
		>, SHADER_CHIP>;
	using ChipDepthPrepassPSO = ChipPSOTemplate<std::tuple<ChipDepthGlobalUniforms>, notexture, SHADER_CHIP_DEPTH_PREPASS>;
	using ChipDepthPrepassDepthOnlyPSO = ChipPSOTemplate<std::tuple<ChipDepthGlobalUniforms>, notexture, SHADER_CHIP_DEPTH_PREPASS_DEPTHONLY>;

	// Destroyed structures' pieces: one mesh for all the pieces cut from a structure model, each vertex tagged with its piece
	// (texcoord.z) and placed by that piece's pose, read in the vertex stage from a small texture (see effects_destruction.cpp).
	// One instance per destroyed structure. The scene pipeline reuses the instanced mesh fragment shader and its uniform
	// blocks and textures.
	struct DestructionPieceInstance
	{
		glm::vec4 originAndSlot; // where its pieces' poses are measured from (drawn coordinates), and its first pose slot
		uint32_t teamcolour;     // u8x4_norm
		uint32_t _unused_padding[3] = {};
	};
	static_assert(sizeof(DestructionPieceInstance) == 32, "Piece instances are two float4s");

	template<typename UniformBlocks, typename Textures, cull_mode Cull, SHADER_MODE shader>
	using DestructionPiecePSOTemplate = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, Cull>, primitive_type::triangles, index_type::u32,
	UniformBlocks,
	std::tuple<
		vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<position, gfx_api::vertex_attribute_type::float3, 0>>,
		vertex_buffer_description<12, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<normal, gfx_api::vertex_attribute_type::float3, 0>>,
		vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<texcoord, gfx_api::vertex_attribute_type::float4, 0>>,
		vertex_buffer_description<16, gfx_api::vertex_attribute_input_rate::vertex, vertex_attribute_description<tangent, gfx_api::vertex_attribute_type::float4, 0>>,
		vertex_buffer_description<sizeof(DestructionPieceInstance), gfx_api::vertex_attribute_input_rate::instance,
			vertex_attribute_description<piece_instance, gfx_api::vertex_attribute_type::float4, 0>,
			vertex_attribute_description<instance_TeamColour, gfx_api::vertex_attribute_type::u8x4_norm, offsetof(DestructionPieceInstance, teamcolour)>
		>
	>,
	Textures, shader>;

	using DestructionPiecePosesTexture = std::tuple<vertex_texture_description<0, sampler_type::nearest_clamped, kSampler_piecePoses>>;
	using DestructionPiecePSO = DestructionPiecePSOTemplate<
		std::tuple<Draw3DShapeInstancedGlobalUniforms, Draw3DShapeInstancedPerMeshUniforms>,
		std::tuple<
			texture_description<0, sampler_type::anisotropic, kSampler_Texture>,
			texture_description<1, sampler_type::bilinear, kSampler_TextureTcmask>,
			texture_description<2, sampler_type::anisotropic, kSampler_TextureNormal>,
			texture_description<3, sampler_type::anisotropic, kSampler_TextureSpecular>,
			texture_description<4, sampler_type::bilinear_border, kSampler_shadowMap, pixel_format_target::depth_map, border_color::opaque_white>,
			texture_description<5, sampler_type::bilinear, kSampler_lightmap_tex>,
			texture_description<6, sampler_type::bilinear, kSampler_contactShadowTex>,
			vertex_texture_description<7, sampler_type::nearest_clamped, kSampler_piecePoses>
		>, cull_mode::back, SHADER_DESTRUCTION_PIECE>;
	using DestructionPieceShadowPSO = DestructionPiecePSOTemplate<std::tuple<Draw3DShapeInstancedDepthOnlyGlobalUniforms>,
		DestructionPiecePosesTexture, cull_mode::shadow_mapping, SHADER_DESTRUCTION_PIECE_SHADOW>;
	using DestructionPieceDepthPrepassPSO = DestructionPiecePSOTemplate<std::tuple<Draw3DShapeInstancedDepthOnlyGlobalUniforms, Draw3DShapeDepthPrepassMeshUniforms>,
		DestructionPiecePosesTexture, cull_mode::back, SHADER_DESTRUCTION_PIECE_DEPTH_PREPASS>;
	using DestructionPieceDepthPrepassDepthOnlyPSO = DestructionPiecePSOTemplate<std::tuple<Draw3DShapeInstancedDepthOnlyGlobalUniforms>,
		DestructionPiecePosesTexture, cull_mode::back, SHADER_DESTRUCTION_PIECE_DEPTH_PREPASS_DEPTHONLY>;

	// Rain and snow: one instance per drop, placed by its index (no instance buffer)
	template<>
	struct constant_buffer_type<SHADER_WEATHER>
	{
		glm::mat4 projectionMatrix;
		glm::mat4 viewMatrix;
		glm::mat4 modelUVLightmapMatrix;
		/// xyz = the box's low corner (drawn coordinates: x, height, -map y), w = 1 for snow
		glm::vec4 boxOrigin;
		/// xyz = the box's size, w = seconds (wrapped) for the snow's sway
		glm::vec4 boxSize;
		/// xy = first column and row of cells, z = columns, w = cell size (world units)
		glm::vec4 grid;
		/// Each speed class: x = distance fallen (modulo the box's height), y = fall speed (units/s),
		/// z = times fallen through the box (wrapped)
		glm::vec4 classes[4];
		/// xyz = the rain's mean velocity (units/s), w = streak length (s)
		glm::vec4 velocity;
		/// x = width (world units), y = minimum width (pixels), z = alpha, w = sway (world units)
		glm::vec4 shape;
		/// rgb = a drop's color in sunlight
		glm::vec4 color;
		/// rgb = a drop's color, w = 1 for linear lighting
		glm::vec4 tint;
		/// xy = viewport size (pixels), zw = distances from the camera over which drops fade in
		glm::vec4 viewport;
		/// xyz = the eye (drawn coordinates), w = drops in each cell
		glm::vec4 eyePosition;
		/// x = seconds since the weather started, y = since it stopped (-1 while it hasn't),
		/// z = seconds over which drops join or leave, w = distance below the top over which they fade in
		glm::vec4 timing;
		/// The wind texture: xy = its origin (map x, y), zw = 1 / its size
		glm::vec4 windWindow;
		/// x = the longest shift the wind texture can hold, y = distance its fastest air moved since it was written,
		/// z = height above the ground where it has no more effect, w = height of the ground in the middle of the view
		glm::vec4 wind;
		/// Hot places that melt drops: xyz = center (drawn coordinates), w = radius (0 after the last one)
		glm::vec4 hotSpots[16];
		/// x = seconds since it got hot, y = since it cooled down
		glm::vec4 hotTimes[16];
		/// The light grid (LightGrid::area() and cellSize())
		glm::ivec4 lightGridArea;
		int lightGridCellSize;
		int padding[3];
		/// The cells in view (row * columns + column)
		glm::ivec4 cells[256];
	};

	using WeatherPSO = typename gfx_api::pipeline_state_helper<rasterizer_state<REND_PREMULTIPLIED, DEPTH_CMP_LEQ_WRT_OFF, 255, polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>, primitive_type::triangle_strip, index_type::u16,
	std::tuple<constant_buffer_type<SHADER_WEATHER>>,
	std::tuple<
		vertex_buffer_description<2 * sizeof(gfxFloat), gfx_api::vertex_attribute_input_rate::vertex,
			vertex_attribute_description<position, gfx_api::vertex_attribute_type::float2, 0>
		>
	>, std::tuple<
		vertex_texture_description<0, sampler_type::bilinear, kSampler_windTexture>,
		vertex_texture_description<1, sampler_type::bilinear, kSampler_lightmap_tex>
	>, SHADER_WEATHER>;

	/// The constants that all atmosphere passes share (smoke_frame.glsl).
	/// World positions are x, height, -y in map coordinates.
	struct SmokeFrameConstants
	{
		glm::mat4 viewProjectionMatrix;
		glm::mat4 invViewProjectionMatrix;
		glm::mat4 modelUVLightmapMatrix;
		glm::vec4 cameraPos;            // w = depth per world unit
		glm::vec4 cameraRight;          // w = time in seconds
		glm::vec4 cameraUp;             // w = 1 for linear lighting
		glm::vec4 sunDirection;         // xyz = toward the sun, w = highest opacity of all smoke and haze
		glm::vec4 ambientLight;
		glm::vec4 sunLight;
		glm::vec4 trailAlbedo;
		glm::vec4 fogColor;             // a = 1 when there is fog
		glm::vec4 fogRange;             // xy = begin and end in world units, z = -1 if the framebuffer's y axis points down, else 1
		glm::vec4 depthUvScaleClamp;    // for the prepass depth
		glm::vec4 depthParams;          // xy = z coefficients of the projection, zw = 1 / viewport size
		glm::vec4 sliceParams;          // x = depth of the first slice, y = 1 / z, z = distance between slices
		glm::vec4 sliceUvScaleClamp;
		glm::vec4 tintUvScaleClamp;
		glm::vec4 groundWindow;         // xy = origin of the ground texture (map x, y), zw = 1 / its size
		glm::vec4 windWindow;           // same for the wind texture
		glm::vec4 hazeColor;            // w = longest shift the wind texture can hold
		glm::vec4 dustColor;            // w is unused
		glm::vec4 hazeParams;           // x = height, y = density, z = highest opacity, w = scale of the ground texture's heights
		glm::vec4 drawParams;           // x = opacity of all smoke, y = 1 while drawing shadows,
		                                // z = distance the wind texture's fastest air moved since it was written,
		                                // w = world units per texel of the haze light
	};
	static_assert(sizeof(SmokeFrameConstants) == 512, "Smoke cbuffer std140 size");

	/// Adds the light grid, for the stages that light smoke (smoke_light_grid.glsl)
	struct SmokeLitConstants
	{
		SmokeFrameConstants frame;
		glm::ivec4 lightGridArea; // LightGrid::area()
		int lightGridCellSize; // LightGrid::cellSize()
		int padding[3];
	};
	static_assert(offsetof(SmokeLitConstants, lightGridArea) % 16 == 0, "Smoke light grid area must sit where std140 puts it");

	template<> struct constant_buffer_type<SHADER_SMOKE_SLICES> : SmokeFrameConstants {};
	template<> struct constant_buffer_type<SHADER_SMOKE_TRAIL> : SmokeLitConstants {};
	template<> struct constant_buffer_type<SHADER_SMOKE_TINT> : SmokeLitConstants {};
	template<> struct constant_buffer_type<SHADER_SMOKE_HAZE_LIGHT> : SmokeLitConstants {};
	template<> struct constant_buffer_type<SHADER_SMOKE_RESOLVE> : SmokeFrameConstants {};

	/// One piece of a trail, or the glow around a projectile
	struct SmokeTrailInstance
	{
		glm::mat4 points;               // xyz = the 4 control points of the curve,
		                                // w = age (0 to 1) of the 2 inner ones, and how torn those are in the outer ones
		glm::vec4 alongAndDrop;         // for the 2 inner points: xy = distance along the trail, zw = distance to the ground along the sunlight
		std::array<uint8_t, 4> look;    // xy = start and end radius (out of 64), z = opacity, w = seed
		std::array<uint8_t, 4> part;    // xy = part of the curve, z = round ends (1/3 first, 2/3 last, 1 both), w = 1 for a glow
	};
	static_assert(sizeof(SmokeTrailInstance) == 88, "SmokeTrailInstance stride");

	/// One puff of smoke, drawn as a quad that faces the camera
	struct SmokePuffInstance
	{
		glm::vec4 positionRadius;       // w = radius
		std::array<uint8_t, 4> look;    // rgb = albedo as displayed, a = thickness (out of 4)
		std::array<uint8_t, 4> seed;    // only x
	};
	static_assert(sizeof(SmokePuffInstance) == 24, "SmokePuffInstance stride");

	using SmokeTrailPSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_PREMULTIPLIED, DEPTH_CMP_ALWAYS_WRT_OFF, 255,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		std::tuple<constant_buffer_type<SHADER_SMOKE_TRAIL>>,
		std::tuple<
			vertex_buffer_description<sizeof(glm::vec2), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float2, 0>>, // x = row along the piece, y = side (-1 or 1)
			vertex_buffer_description<sizeof(SmokeTrailInstance), vertex_attribute_input_rate::instance,
				vertex_attribute_description<instance_modelMatrix, vertex_attribute_type::float4, 0>,
				vertex_attribute_description<instance_modelMatrix + 1, vertex_attribute_type::float4, 16>,
				vertex_attribute_description<instance_modelMatrix + 2, vertex_attribute_type::float4, 32>,
				vertex_attribute_description<instance_modelMatrix + 3, vertex_attribute_type::float4, 48>,
				vertex_attribute_description<instance_packedValues, vertex_attribute_type::float4, 64>,
				vertex_attribute_description<instance_Colour, vertex_attribute_type::u8x4_norm, 80>,
				vertex_attribute_description<instance_TeamColour, vertex_attribute_type::u8x4_norm, 84>>
		>,
		std::tuple<
			texture_description<0, sampler_type::nearest_depth, kSampler_prepassDepth, pixel_format_target::texture_2d>,
			texture_description<1, sampler_type::bilinear_repeat, kSampler_smokeNoiseTexture, pixel_format_target::texture_2d>,
			texture_description<2, sampler_type::bilinear, kSampler_smokeSlicesTexture, pixel_format_target::texture_2d>,
			vertex_texture_description<3, sampler_type::bilinear, kSampler_lightmap_tex>
		>,
		SHADER_SMOKE_TRAIL>;

	template<SHADER_MODE shader, typename Uniforms, typename Textures>
	using SmokePuffPSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_ACCUMULATE, DEPTH_CMP_ALWAYS_WRT_OFF, 255,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		Uniforms,
		std::tuple<
			vertex_buffer_description<sizeof(glm::vec2), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float2, 0>>, // corner (-1 to 1)
			vertex_buffer_description<sizeof(SmokePuffInstance), vertex_attribute_input_rate::instance,
				vertex_attribute_description<instance_packedValues, vertex_attribute_type::float4, 0>,
				vertex_attribute_description<instance_Colour, vertex_attribute_type::u8x4_norm, 16>,
				vertex_attribute_description<instance_TeamColour, vertex_attribute_type::u8x4_norm, 20>>
		>,
		Textures, shader>;

	/// Adds up the thickness of smoke in four depth slices, one per channel
	using SmokeSlicesPSO = SmokePuffPSO<SHADER_SMOKE_SLICES, std::tuple<constant_buffer_type<SHADER_SMOKE_SLICES>>, std::tuple<
		texture_description<0, sampler_type::nearest_depth, kSampler_prepassDepth, pixel_format_target::texture_2d>,
		texture_description<1, sampler_type::bilinear_repeat, kSampler_smokeNoiseTexture, pixel_format_target::texture_2d>>>;
	/// Adds up the lit color of smoke, weighted by its thickness (in alpha)
	using SmokeTintPSO = SmokePuffPSO<SHADER_SMOKE_TINT, std::tuple<constant_buffer_type<SHADER_SMOKE_TINT>>, std::tuple<
		vertex_texture_description<0, sampler_type::bilinear, kSampler_lightmap_tex>>>;

	/// Lights the haze from point lights, seen from above
	using SmokeHazeLightPSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		std::tuple<constant_buffer_type<SHADER_SMOKE_HAZE_LIGHT>>,
		std::tuple<
			vertex_buffer_description<2 * sizeof(gfxFloat), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float2, 0>>
		>,
		std::tuple<
			texture_description<0, sampler_type::bilinear, kSampler_groundAirTexture, pixel_format_target::texture_2d>,
			texture_description<1, sampler_type::bilinear, kSampler_lightmap_tex, pixel_format_target::texture_2d>
		>,
		SHADER_SMOKE_HAZE_LIGHT>;

	/// Shades the slices and the haze
	using SmokeResolvePSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_PREMULTIPLIED, DEPTH_CMP_ALWAYS_WRT_OFF, 255,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		std::tuple<constant_buffer_type<SHADER_SMOKE_RESOLVE>>,
		std::tuple<
			vertex_buffer_description<2 * sizeof(gfxFloat), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float2, 0>>
		>,
		std::tuple<
			texture_description<0, sampler_type::nearest_depth, kSampler_prepassDepth, pixel_format_target::texture_2d>,
			texture_description<1, sampler_type::bilinear_repeat, kSampler_smokeNoiseTexture, pixel_format_target::texture_2d>,
			texture_description<2, sampler_type::bilinear, kSampler_smokeSlicesTexture, pixel_format_target::texture_2d>,
			texture_description<3, sampler_type::bilinear, kSampler_smokeTintTexture, pixel_format_target::texture_2d>,
			texture_description<4, sampler_type::bilinear, kSampler_groundAirTexture, pixel_format_target::texture_2d>,
			texture_description<5, sampler_type::bilinear, kSampler_windTexture, pixel_format_target::texture_2d>,
			texture_description<6, sampler_type::bilinear, kSampler_hazeLightTexture, pixel_format_target::texture_2d>
		>,
		SHADER_SMOKE_RESOLVE>;

	template<>
	struct constant_buffer_type<SHADER_ATMOSPHERE_APPLY>
	{
		glm::vec4 colorUvScaleClamp;
		glm::vec4 depthUvScaleClamp;
		glm::vec4 atmosphereSize;   // xy = size in pixels, zw = 1 / size
		glm::vec4 depthParams;      // xy = z coefficients of the projection, z = depth difference within one surface, w = highest opacity
	};

	/// Blends smoke and haze over the scene
	using AtmosphereApplyPSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_PREMULTIPLIED, DEPTH_CMP_ALWAYS_WRT_OFF, 255,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		std::tuple<constant_buffer_type<SHADER_ATMOSPHERE_APPLY>>,
		std::tuple<
			vertex_buffer_description<2 * sizeof(gfxFloat), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float2, 0>>
		>,
		std::tuple<
			texture_description<0, sampler_type::bilinear, kSampler_atmosphereTexture, pixel_format_target::texture_2d>,
			texture_description<1, sampler_type::nearest_depth, kSampler_prepassDepth, pixel_format_target::texture_2d>
		>,
		SHADER_ATMOSPHERE_APPLY>;

	template<>
	struct constant_buffer_type<SHADER_RANGE_RING_SDF>
	{
		glm::mat4 orthoViewProj;
		glm::vec4 mapOriginExtent; // xy origin.xz, zw size.xz (0 size = no clip)
		glm::vec4 sdfParams; // x = sdfBand in world units (8-bit encode range)
	};
	static_assert(sizeof(constant_buffer_type<SHADER_RANGE_RING_SDF>) == 96, "Range ring SDF cbuffer std140 size");

	// LEQ depth write: overlapping cones in one channel keep the nearer fragment
	// (cheap union). ColorMask selects R/G/B of the packed SDF target.
	template<uint8_t ColorMask>
	using RangeRingSdfMaskedPSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_OPAQUE, DEPTH_CMP_LEQ_WRT_ON, ColorMask,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		std::tuple<constant_buffer_type<SHADER_RANGE_RING_SDF>>,
		std::tuple<
			vertex_buffer_description<sizeof(glm::vec4), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float4, 0>>,
			vertex_buffer_description<sizeof(RangeRingInstance), vertex_attribute_input_rate::instance,
				vertex_attribute_description<instance_packedValues, vertex_attribute_type::float4, 0>>
		>,
		notexture,
		SHADER_RANGE_RING_SDF>;

	using RangeRingSdfSensorPSO = RangeRingSdfMaskedPSO<0x01>;
	using RangeRingSdfWeaponPSO = RangeRingSdfMaskedPSO<0x02>;
	using RangeRingSdfMinPSO = RangeRingSdfMaskedPSO<0x04>;

	template<>
	struct constant_buffer_type<SHADER_RANGE_RING_COMPOSITE>
	{
		glm::mat4 invProjectionMatrix;
		glm::mat4 invViewMatrix;
		glm::vec4 uvScaleClamp;
		glm::vec4 sdfOriginExtent;
		glm::vec4 sdfUvScaleClamp;
		glm::vec4 sensorColor;
		glm::vec4 weaponColor;
		glm::vec4 minRangeColor;
		float fillAlpha;
		float sdfBand;
		/// 1 when linear lighting is on
		float linearLighting;
		float padding2;
	};
	static_assert(sizeof(constant_buffer_type<SHADER_RANGE_RING_COMPOSITE>) == 240, "Range ring composite cbuffer std140 size");

	using RangeRingCompositePSO = typename gfx_api::pipeline_state_helper<
		rasterizer_state<REND_OPAQUE, DEPTH_CMP_ALWAYS_WRT_OFF, 255,
			polygon_offset::disabled, stencil_mode::stencil_disabled, cull_mode::none>,
		primitive_type::triangles, index_type::u16,
		std::tuple<constant_buffer_type<SHADER_RANGE_RING_COMPOSITE>>,
		std::tuple<
			vertex_buffer_description<2 * sizeof(gfxFloat), vertex_attribute_input_rate::vertex,
				vertex_attribute_description<position, vertex_attribute_type::float2, 0>>
		>,
		std::tuple<
			texture_description<0, sampler_type::bilinear, kSampler_sceneTexture, pixel_format_target::texture_2d>, // scene
			texture_description<1, sampler_type::nearest_depth, kSampler_prepassDepth, pixel_format_target::texture_2d>, // prepassDepth
			texture_description<2, sampler_type::bilinear, kSampler_rangeRingSdf, pixel_format_target::texture_2d> // rangeRingSdf
		>,
		SHADER_RANGE_RING_COMPOSITE>;

}
