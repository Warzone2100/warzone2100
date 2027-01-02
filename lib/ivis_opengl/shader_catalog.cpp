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

#include "shader_catalog.h"

#include "lib/framework/frame.h"

#include <array>

namespace gfx_api
{

namespace
{

constexpr shader_spec_mask SPEC_SHADOW =
	spec_shadow_mode | spec_shadow_filter_size | spec_shadow_cascades | spec_contact_shadows;
constexpr shader_spec_mask SPEC_SHADOW_AND_LIGHTS =
	SPEC_SHADOW | spec_point_light_enabled;

constexpr shader_program_desc make_program(
	const char* friendly_name,
	const char* vert,
	const char* frag,
	const char* tesc = nullptr,
	const char* tese = nullptr,
	shader_spec_mask spec = 0,
	shader_es_version max_es = shader_es_version::es_300)
{
	return shader_program_desc{friendly_name, vert, frag, tesc, tese, spec, max_es};
}

constexpr std::array<shader_program_desc, SHADER_MAX> make_catalog_table()
{
	std::array<shader_program_desc, SHADER_MAX> t{};
	t[SHADER_COMPONENT] = make_program("Component program", "tcmask.vert", "tcmask.frag");
	t[SHADER_COMPONENT_INSTANCED] = make_program("Component program", "tcmask_instanced.vert", "tcmask_instanced.frag", nullptr, nullptr, SPEC_SHADOW_AND_LIGHTS);
	t[SHADER_COMPONENT_DEPTH_INSTANCED] = make_program("Component program", "tcmask_depth_instanced.vert", "tcmask_depth_instanced.frag");
	t[SHADER_COMPONENT_DEPTH_PREPASS_INSTANCED] = make_program("Component depth prepass program", "tcmask_depth_prepass_instanced.vert", "tcmask_depth_prepass_instanced.frag");
	t[SHADER_COMPONENT_DEPTH_PREPASS_DEPTHONLY_INSTANCED] = make_program("Component depth-only prepass program", "tcmask_depth_prepass_depthonly_instanced.vert", "prepass_depth_only.frag");
	t[SHADER_NOLIGHT] = make_program("Plain program", "nolight.vert", "nolight.frag");
	t[SHADER_NOLIGHT_INSTANCED] = make_program("Plain program", "nolight_instanced.vert", "nolight_instanced.frag");
	t[SHADER_TERRAIN_DEPTH] = make_program("terrain_depth program", "terrain_depth.vert", "terraindepth.frag");
	t[SHADER_TERRAIN_DEPTHMAP] = make_program("terrain_depthmap program", "terrain_depth_only.vert", "terrain_depth_only.frag");
	t[SHADER_TERRAIN_DEPTH_PREPASS] = make_program("terrain_depth_prepass program", "terrain_depth_prepass.vert", "terrain_depth_prepass.frag");
	t[SHADER_TERRAIN_DEPTH_PREPASS_DEPTHONLY] = make_program("terrain_depth_prepass depth-only program", "terrain_depth_prepass.vert", "prepass_depth_only.frag");
	t[SHADER_WATER] = make_program("water program", "terrain_water.vert", "water.frag");
	t[SHADER_WATER_DEPTH_PREPASS] = make_program("water_depth_prepass program", "water_depth_prepass.vert", "water_depth_prepass.frag");
	t[SHADER_WATER_DEPTH_PREPASS_DEPTHONLY] = make_program("water_depth_prepass depth-only program", "water_depth_prepass.vert", "prepass_depth_only.frag");
	t[SHADER_WATER_DEPTH_PREPASS_BUMP] = make_program("water bump depth prepass program", "water_depth_prepass_bump.vert", "water_depth_prepass_bump.frag");
	t[SHADER_RECT] = make_program("Rect program", "rect.vert", "rect.frag");
	t[SHADER_RECT_INSTANCED] = make_program("Rect instanced program", "rect_instanced.vert", "rect_instanced.frag");
	t[SHADER_TEXRECT] = make_program("Textured rect program", "rect_fade.vert", "texturedrect_fade.frag");
	t[SHADER_GFX_COLOUR] = make_program("gfx_color program", "gfx_color.vert", "gfx.frag");
	t[SHADER_GFX_TEXT] = make_program("gfx_text program", "gfx_text.vert", "texturedrect.frag");
	t[SHADER_SKYBOX] = make_program("skybox program", "skybox.vert", "skybox.frag");
	t[SHADER_GENERIC_COLOR] = make_program("generic color program", "generic.vert", "rect.frag");
	t[SHADER_CONSTRUCTION_LINE] = make_program("construction line program", "construction_line.vert", "construction_line.frag");
	t[SHADER_LINE] = make_program("line program", "line.vert", "rect.frag");
	t[SHADER_TEXT] = make_program("Text program", "rect_fade.vert", "text.frag");
	t[SHADER_TEXT_OUTLINED] = make_program("Outlined text program", "text_outlined.vert", "text_outlined.frag");
	t[SHADER_UI_BOX] = make_program("UI box program", "uibox.vert", "uibox.frag");
	t[SHADER_TERRAIN_COMBINED_CLASSIC] = make_program("terrain decals program", "terrain_combined.vert", "terrain_combined_classic.frag", nullptr, nullptr, SPEC_SHADOW);
	t[SHADER_TERRAIN_COMBINED_MEDIUM] = make_program("terrain decals program", "terrain_combined.vert", "terrain_combined_medium.frag", nullptr, nullptr, SPEC_SHADOW);
	t[SHADER_TERRAIN_COMBINED_HIGH] = make_program("terrain decals program", "terrain_combined.vert", "terrain_combined_high.frag", nullptr, nullptr, SPEC_SHADOW_AND_LIGHTS);
	t[SHADER_TERRAIN_DEPTHMAP_TESS] = make_program("terrain_depthmap tess program", "terrain_depth_tess.vert", "terrain_depth_only.frag", "terrain_depth_tess.tesc", "terrain_depthmap_tess.tese");
	t[SHADER_TERRAIN_DEPTH_PREPASS_TESS] = make_program("terrain_depth_prepass tess program", "terrain_depth_prepass_tess.vert", "terrain_depth_prepass_tess.frag", "terrain_depth_prepass_tess.tesc", "terrain_depth_prepass_tess.tese");
	t[SHADER_TERRAIN_DEPTH_PREPASS_TESS_DEPTHONLY] = make_program("terrain_depth_prepass tess depth-only program", "terrain_depth_prepass_tess.vert", "prepass_depth_only.frag", "terrain_depth_prepass_tess.tesc", "terrain_depth_prepass_tess.tese");
	t[SHADER_TERRAIN_COMBINED_MEDIUM_TESS] = make_program("terrain decals tess program", "terrain_combined_tess.vert", "terrain_combined_medium.frag", "terrain_combined_tess.tesc", "terrain_combined_tess.tese", SPEC_SHADOW);
	t[SHADER_TERRAIN_COMBINED_HIGH_TESS] = make_program("terrain decals tess program", "terrain_combined_tess.vert", "terrain_combined_high.frag", "terrain_combined_tess.tesc", "terrain_combined_tess.tese", SPEC_SHADOW_AND_LIGHTS);
	t[SHADER_WATER_CLASSIC] = make_program("classic water program", "terrain_water_classic.vert", "terrain_water_classic.frag");
	t[SHADER_WATER_HIGH] = make_program("high water program", "terrain_water_high.vert", "terrain_water_high.frag", nullptr, nullptr, SPEC_SHADOW_AND_LIGHTS);
	t[SHADER_WORLD_TO_SCREEN] = make_program("World to screen quad program", "world_to_screen.vert", "world_to_screen.frag");
	t[SHADER_FSR1_EASU] = make_program("FSR1 EASU program", "world_to_screen.vert", "fsr1_easu.frag", nullptr, nullptr, 0, shader_es_version::es_310);
	t[SHADER_FSR1_RCAS] = make_program("FSR1 RCAS program", "world_to_screen.vert", "fsr1_rcas.frag");
	t[SHADER_SMAA_EDGES] = make_program("SMAA edge detection program", "smaa_edges.vert", "smaa_edges.frag");
	t[SHADER_SMAA_WEIGHTS] = make_program("SMAA blending weights program", "smaa_weights.vert", "smaa_weights.frag");
	t[SHADER_SMAA_BLEND] = make_program("SMAA neighborhood blending program", "smaa_blend.vert", "smaa_blend.frag");
	t[SHADER_SSAO_GENERATE] = make_program("SSAO generate program", "postprocess_fullscreen.vert", "ssao_generate.frag");
	t[SHADER_SSAO_BLUR] = make_program("SSAO blur program", "postprocess_fullscreen.vert", "ssao_blur.frag");
	t[SHADER_BILINEAR_RESAMPLE] = make_program("bilinear resample program", "postprocess_fullscreen.vert", "bilinear_resample.frag");
	t[SHADER_SCENE_COMPOSE] = make_program("Scene compose program", "postprocess_fullscreen.vert", "scene_compose.frag");
	t[SHADER_SSR_GENERATE] = make_program("SSR generate program", "postprocess_fullscreen.vert", "ssr_generate.frag");
	t[SHADER_SSR_BLUR] = make_program("SSR blur program", "postprocess_fullscreen.vert", "ssr_blur.frag");
	t[SHADER_CONTACT_SHADOW_GENERATE] = make_program("Contact shadow generate program", "postprocess_fullscreen.vert", "contact_shadow_generate.frag");
	t[SHADER_CONTACT_SHADOW_BLUR] = make_program("Contact shadow blur program", "postprocess_fullscreen.vert", "ssao_blur.frag");
	t[SHADER_SCENE_TONEMAP] = make_program("Scene tonemap program", "postprocess_fullscreen.vert", "scene_tonemap.frag");
	t[SHADER_CHIP] = make_program("Chip program", "chip.vert", "tcmask_instanced.frag", nullptr, nullptr, SPEC_SHADOW_AND_LIGHTS);
	t[SHADER_CHIP_DEPTH_PREPASS] = make_program("Chip depth prepass program", "chip_depth_prepass.vert", "chip_depth_prepass.frag");
	t[SHADER_CHIP_DEPTH_PREPASS_DEPTHONLY] = make_program("Chip depth-only prepass program", "chip_depth_prepass_depthonly.vert", "prepass_depth_only.frag");
	t[SHADER_DESTRUCTION_PIECE] = make_program("Destruction piece program", "destruction_piece.vert", "tcmask_instanced.frag", nullptr, nullptr, SPEC_SHADOW_AND_LIGHTS);
	t[SHADER_DESTRUCTION_PIECE_SHADOW] = make_program("Destruction piece shadow program", "destruction_piece_shadow.vert", "tcmask_depth_instanced.frag");
	t[SHADER_DESTRUCTION_PIECE_DEPTH_PREPASS] = make_program("Destruction piece depth prepass program", "destruction_piece_depth_prepass.vert", "tcmask_depth_prepass_instanced.frag");
	t[SHADER_DESTRUCTION_PIECE_DEPTH_PREPASS_DEPTHONLY] = make_program("Destruction piece depth-only prepass program", "destruction_piece_depth_prepass_depthonly.vert", "prepass_depth_only.frag");
	t[SHADER_WEATHER] = make_program("Weather program", "weather.vert", "weather.frag");
	t[SHADER_SMOKE_TRAIL] = make_program("Smoke trail program", "smoke_trail.vert", "smoke_trail.frag");
	t[SHADER_SMOKE_SLICES] = make_program("Smoke slices program", "smoke_slices.vert", "smoke_slices.frag");
	t[SHADER_SMOKE_TINT] = make_program("Smoke tint program", "smoke_tint.vert", "smoke_tint.frag");
	t[SHADER_SMOKE_HAZE_LIGHT] = make_program("Smoke haze light program", "postprocess_fullscreen.vert", "smoke_haze_light.frag");
	t[SHADER_SMOKE_RESOLVE] = make_program("Smoke resolve program", "postprocess_fullscreen.vert", "smoke_resolve.frag");
	t[SHADER_ATMOSPHERE_APPLY] = make_program("Atmosphere apply program", "postprocess_fullscreen.vert", "atmosphere_apply.frag");
	t[SHADER_RANGE_RING_SDF] = make_program("Range ring SDF program", "range_ring_sdf.vert", "range_ring_sdf.frag");
	t[SHADER_RANGE_RING_COMPOSITE] = make_program("Range ring composite program", "postprocess_fullscreen.vert", "range_ring_composite.frag");
	t[SHADER_BLOOM_DOWNSAMPLE] = make_program("Bloom downsample program", "postprocess_fullscreen.vert", "bloom_downsample.frag");
	t[SHADER_BLOOM_UPSAMPLE] = make_program("Bloom upsample program", "postprocess_fullscreen.vert", "bloom_upsample.frag");
	t[SHADER_MENU_SHOWCASE] = make_program("Design Bay model program", "menu_showcase.vert", "menu_showcase.frag");
	t[SHADER_MENU_SHOWCASE_SHADOWED] = make_program("Design Bay shadowed model program", "menu_showcase.vert", "menu_showcase_shadowed.frag");
	t[SHADER_MENU_SHOWCASE_DEPTH] = make_program("Design Bay shadow depth program", "menu_showcase_depth.vert", "menu_showcase_depth.frag");
	t[SHADER_MENU_SHOWCASE_DEPTH_KEY] = make_program("Design Bay key light depth program", "menu_showcase_depth.vert", "menu_showcase_depth_key.frag");
	t[SHADER_MENU_BACKGROUND] = make_program("Design Bay background program", "postprocess_fullscreen.vert", "menu_background.frag");
	t[SHADER_MENU_BACKGROUND_SHADOWED] = make_program("Design Bay shadowed background program", "postprocess_fullscreen.vert", "menu_background_shadowed.frag");
	t[SHADER_MENU_BACKGROUND_GLOSSY] = make_program("Design Bay glossy floor background program", "postprocess_fullscreen.vert", "menu_background_glossy.frag");
	t[SHADER_MENU_PARTICLE] = make_program("Design Bay particle program", "menu_particle.vert", "menu_particle.frag");
	t[SHADER_MENU_FROSTED] = make_program("Frosted glass panel program", "menu_frosted.vert", "menu_frosted.frag");
	t[SHADER_MENU_SPRITE] = make_program("Design Bay sprite program", "menu_particle.vert", "menu_sprite.frag");
	t[SHADER_MENU_DETAIL] = make_program("Design Bay detail program", "postprocess_fullscreen.vert", "menu_detail.frag");
	t[SHADER_MENU_HAZE] = make_program("Design Bay haze program", "postprocess_fullscreen.vert", "menu_haze.frag");
	t[SHADER_MENU_FLOOR_SHADOW] = make_program("Design Bay floor shadow program", "postprocess_fullscreen.vert", "menu_floor_shadow.frag");
	t[SHADER_MENU_LENS_FX] = make_program("Design Bay lens effects program", "postprocess_fullscreen.vert", "menu_lens_fx.frag");
	t[SHADER_MENU_BLUR8] = make_program("Design Bay frosted glass downsample program", "postprocess_fullscreen.vert", "menu_blur8.frag");
	t[SHADER_MENU_CONTACT] = make_program("Design Bay contact shading program", "postprocess_fullscreen.vert", "menu_contact.frag");
	t[SHADER_MENU_DOF] = make_program("Design Bay depth of field program", "postprocess_fullscreen.vert", "menu_dof.frag");
	t[SHADER_MENU_DOF_VARIATION] = make_program("Design Bay depth of field variation program", "postprocess_fullscreen.vert", "menu_dof_variation.frag");
	t[SHADER_MENU_DOF_TILES] = make_program("Design Bay depth of field tiles program", "postprocess_fullscreen.vert", "menu_dof_tiles.frag");
	t[SHADER_MENU_DOF_REACH] = make_program("Design Bay depth of field reach program", "postprocess_fullscreen.vert", "menu_dof_reach.frag");
	t[SHADER_MENU_ACCUM] = make_program("Design Bay settled accumulation program", "postprocess_fullscreen.vert", "menu_accum.frag");
	t[SHADER_MENU_COMPOSITE] = make_program("Design Bay composite program", "postprocess_fullscreen.vert", "menu_composite.frag");
	t[SHADER_DEBUG_TEXTURE2D_QUAD] = make_program("Debug texture quad program", "quad_texture2d.vert", "quad_texture2d.frag");
	t[SHADER_DEBUG_TEXTURE2DARRAY_QUAD] = make_program("Debug texture array quad program", "quad_texture2darray.vert", "quad_texture2darray.frag");
	t[SHADER_DEBUG_TESS_QUAD] = make_program("Debug tessellated quad program", "tess_quad.vert", "tess_quad.frag", "tess_quad.tesc", "tess_quad.tese");

	return t;
}

constexpr bool has_stage(const shader_program_desc& desc, shader_stage_kind kind)
{
	for (uint8_t i = 0; i < desc.stage_count && i < MAX_SHADER_STAGES; ++i)
	{
		const shader_stage_file& stage = desc.stages[i];
		if (stage.kind == kind && stage.basename != nullptr && stage.basename[0] != '\0')
		{
			return true;
		}
	}
	return false;
}

constexpr bool program_is_valid(const shader_program_desc& desc)
{
	if (shader_is_compute(desc))
	{
		return desc.local_size.x > 0 && desc.local_size.y > 0 && desc.local_size.z > 0;
	}
	return desc.stage_count >= 2
		&& has_stage(desc, shader_stage_kind::vertex)
		&& has_stage(desc, shader_stage_kind::fragment)
		&& !has_stage(desc, shader_stage_kind::compute);
}

constexpr bool catalog_is_complete(const std::array<shader_program_desc, SHADER_MAX>& t)
{
	for (int i = SHADER_NONE + 1; i < SHADER_MAX; ++i)
	{
		if (!program_is_valid(t[static_cast<size_t>(i)]))
		{
			return false;
		}
	}
	return true;
}

constexpr auto CATALOG_TABLE = make_catalog_table();
static_assert(catalog_is_complete(CATALOG_TABLE), "missing catalog row for a SHADER_MODE");

} // namespace

const shader_program_desc& shader_catalog(SHADER_MODE mode)
{
	ASSERT(mode > SHADER_NONE && mode < SHADER_MAX, "Invalid SHADER_MODE %d", static_cast<int>(mode));
	return CATALOG_TABLE[static_cast<size_t>(mode)];
}

std::string gl_shader_path(const char* basename)
{
	ASSERT_OR_RETURN({}, basename != nullptr && basename[0] != '\0', "Empty shader basename");
	return std::string("shaders/") + basename;
}

std::string vk_spv_path(const char* basename)
{
	ASSERT_OR_RETURN({}, basename != nullptr && basename[0] != '\0', "Empty shader basename");
	return std::string("shaders/vk/") + basename + ".spv";
}

const shader_stage_file* find_stage(const shader_program_desc& desc, shader_stage_kind kind)
{
	for (uint8_t i = 0; i < desc.stage_count && i < MAX_SHADER_STAGES; ++i)
	{
		if (desc.stages[i].kind == kind && desc.stages[i].basename != nullptr)
		{
			return &desc.stages[i];
		}
	}
	return nullptr;
}

bool shader_has_tessellation(const shader_program_desc& desc)
{
	return find_stage(desc, shader_stage_kind::tess_control) != nullptr
		|| find_stage(desc, shader_stage_kind::tess_eval) != nullptr;
}

} // namespace gfx_api
