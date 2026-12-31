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
/** \file
 *  Render routines for 3D coloured and shaded transparency rendering.
 */

#include <unordered_map>
#include <string.h>

#include "lib/ivis_opengl/piedraw.h"
#include "lib/framework/frame.h"
#include "lib/framework/hash_combine.h"
#include "lib/framework/pool_allocator.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/imd.h"
#include "lib/ivis_opengl/piefunc.h"
#include "lib/ivis_opengl/tex.h"
#include "lib/ivis_opengl/piedef.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/pielight_convert.h"
#include "piematrix.h"
#include "pielighting.h"
#include "screen.h"

#include <string.h>
#include <vector>
#include <algorithm>
#include <array>
#include <unordered_set>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>


#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtautological-constant-out-of-range-compare"
#endif
#include "3rdparty/ska_sort.hpp"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#define BUFFER_OFFSET(i) (reinterpret_cast<char *>(i))
#define SHADOW_END_DISTANCE (8000*8000) // Keep in sync with lighting.c:FOG_END

/*
 *	Local Variables
 */

static size_t pieCount = 0;
static size_t polyCount = 0;
static size_t drawCallsCount = 0;
static bool shadows = false;
static bool shadowsHasBeenInit = false;
static ShadowMode shadowMode = ShadowMode::Shadow_Mapping;
static uint32_t numShadowCascades = WZ_MAX_SHADOW_CASCADES;
static gfx_api::gfxFloat lighting0[LIGHT_MAX][4];
static gfx_api::gfxFloat lightingDefault[LIGHT_MAX][4];

/*
 * Function declarations
 */

static bool canInstancedMeshRendererUseInstancedRendering(bool quiet = false);

/*
 *	Source
 */

//! One channel of the sRGB display encoding back to linear light
float srgbChannelToLinear(float value)
{
	return (value <= 0.04045f) ? (value / 12.92f) : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

void pie_InitLighting()
{
	// set scene color, ambient, diffuse and specular light intensities of sun
	// diffuse lighting is turned off because players dislike it
	// These are display values, like the ones scripts (setSunIntensity) and saved games set.
	// They stay that way here, and are decoded where they go to a scene shader (sceneLighting()).
	const gfx_api::gfxFloat defaultLight[LIGHT_MAX][4] = {
		{0.0f, 0.0f, 0.0f, 1.0f}, // LIGHT_EMISSIVE
		{0.5f, 0.5f, 0.5f, 1.0f}, // LIGHT_AMBIENT
		{1.0f, 1.0f, 1.0f, 1.0f}, // LIGHT_DIFFUSE
		{1.0f, 1.0f, 1.0f, 1.0f}  // LIGHT_SPECULAR
	};
	memcpy(lighting0, defaultLight, sizeof(lighting0));
	memcpy(lightingDefault, defaultLight, sizeof(lightingDefault));
}

//! A light parameter for a scene shader.
//! The light constants are display values, so under linear lighting they are converted to linear like other colors.
static glm::vec4 sceneLighting(const gfx_api::gfxFloat (&c)[4])
{
	glm::vec4 result(c[0], c[1], c[2], c[3]);
	if (gfx_api::context::get().linearLightingEnabled())
	{
		result.r = srgbChannelToLinear(result.r);
		result.g = srgbChannelToLinear(result.g);
		result.b = srgbChannelToLinear(result.b);
	}
	return result;
}

glm::vec4 pie_GetLighting0(LIGHTING_TYPE entry)
{
	auto c = lighting0[entry];
	return glm::vec4(c[0], c[1], c[2], c[3]);
}

glm::vec4 pie_GetSceneLighting0(LIGHTING_TYPE entry)
{
	return sceneLighting(lighting0[entry]);
}

void pie_Lighting0(LIGHTING_TYPE entry, const float value[4])
{
	lighting0[entry][0] = value[0];
	lighting0[entry][1] = value[1];
	lighting0[entry][2] = value[2];
	lighting0[entry][3] = value[3];
}

static inline bool isShadowMappingEnabled()
{
	return (shadows && shadowMode == ShadowMode::Shadow_Mapping);
}

static bool refreshShadowShaders()
{
	bool success = true;
	if (gfx_api::context::isInitialized())
	{
		auto shadowConstants = gfx_api::context::get().getShadowConstants();
		bool bShadowMappingEnabled = isShadowMappingEnabled();
		uint32_t actualNumCascadesAndPasses = (bShadowMappingEnabled) ? numShadowCascades : 0;
		if (bShadowMappingEnabled)
		{
			shadowConstants.shadowMode = 1; // Possible future TODO: Could get this from the config file to allow testing alternative filter methods
			shadowConstants.shadowCascadesCount = actualNumCascadesAndPasses;
		}
		else
		{
			shadowConstants.shadowMode = 0; // Disable shader-drawn / shadow-mapping shadows
		}

		// Preserve existing shadowFilterSize

		success = gfx_api::context::get().setShadowConstants(shadowConstants);

		// Trigger depth pass buffer free / rebuild if needed
		success = gfx_api::context::get().setDepthPassProperties(actualNumCascadesAndPasses, gfx_api::context::get().getDepthPassDimensions(0)) && success;
	}
	return success;
}

void pie_setShadows(bool drawShadows)
{
	shadows = drawShadows;
	refreshShadowShaders();
}

optional<bool> pie_supportsShadowMapping()
{
	if (!gfx_api::context::isInitialized())
	{
		// can't determine support yet
		return nullopt;
	}

	// double-check that current system supports instanced rendering - *only* if instanced rendering is possible does WZ support shadow mapping
	return gfx_api::context::get().supportsInstancedRendering();
}

bool pie_setShadowMapResolution(uint32_t resolution)
{
	ASSERT_OR_RETURN(false, resolution && !(resolution & (resolution - 1)), "Expecting power-of-2 resolution, received: %" PRIu32, resolution);
	bool bShadowMappingEnabled = isShadowMappingEnabled();
	return gfx_api::context::get().setDepthPassProperties((bShadowMappingEnabled) ? numShadowCascades : 0, resolution);
}

uint32_t pie_getShadowMapResolution()
{
	return static_cast<uint32_t>(gfx_api::context::get().getDepthPassDimensions(0));
}

bool pie_setShadowMode(ShadowMode mode)
{
	if (mode == shadowMode && shadowsHasBeenInit)
	{
		return true;
	}
	ASSERT_OR_RETURN(false, gfx_api::context::isInitialized(), "Can't set shadow mode until gfx backend is initialized");
	bool successfulChangeToInputMode = true;
	if (mode == ShadowMode::Shadow_Mapping)
	{
		// double-check that current system supports instanced rendering - *only* if instanced rendering is possible does WZ support shadow mapping
		if (!pie_supportsShadowMapping().value_or(false))
		{
			// for now, only the fallback stencil shadows are supported
			mode = ShadowMode::Fallback_Stencil_Shadows;
			successfulChangeToInputMode = false;
		}
		// double check that all conditions pass for the InstancedMeshRenderer to use instanced rendering (this may include additional checks)
		if (!canInstancedMeshRendererUseInstancedRendering(true))
		{
			// if the InstancedMeshRenderer can't use instanced rendering, use only the fallback stencil shadows
			mode = ShadowMode::Fallback_Stencil_Shadows;
			successfulChangeToInputMode = false;
		}
	}
	shadowMode = mode;
	refreshShadowShaders();
	shadowsHasBeenInit = true;
	return successfulChangeToInputMode;
}

ShadowMode pie_getShadowMode()
{
	return shadowMode;
}

bool pie_setShadowCascades(uint32_t newValue)
{
	if (newValue == 0 || newValue > WZ_MAX_SHADOW_CASCADES)
	{
		return false;
	}
	if (numShadowCascades == newValue)
	{
		return true;
	}
	const uint32_t previousValue = numShadowCascades;
	numShadowCascades = newValue;
	if (!refreshShadowShaders())
	{
		numShadowCascades = previousValue;
		refreshShadowShaders();
		return false;
	}
	return true;
}

uint32_t pie_getShadowCascades()
{
	return numShadowCascades;
}

static Vector3f currentSunPosition(0.f, 0.f, 0.f); // world space

void pie_BeginLighting(const Vector3f &light)
{
	currentSunPosition = light;
}

/***************************************************************************
 * pie_Draw3dShape
 *
 * Project and render a pumpkin image to render surface
 * Will support zbuffering, texturing, coloured lighting and alpha effects
 * Avoids recalculating vertex projections for every poly
 ***************************************************************************/

struct ShadowcastingShape
{
	glm::mat4	modelViewMatrix;
	const iIMDShape	*shape;
	int		flag;
	int		flag_data;
	glm::vec4	light;
};

struct SHAPE
{
	glm::mat4	modelMatrix;
	const iIMDShape	*shape;
	int		frame;
	PIELIGHT	colour;
	PIELIGHT	teamcolour;
	int		flag;
	int		flag_data;
	float		stretch;
};

static std::vector<ShadowcastingShape> scshapes;
static gfx_api::buffer* pZeroedVertexBuffer = nullptr;

static gfx_api::buffer* getZeroedVertexBuffer(size_t size)
{
	static size_t currentSize = 0;
	if (!pZeroedVertexBuffer || (currentSize < size))
	{
		if (pZeroedVertexBuffer)
		{
			delete pZeroedVertexBuffer;
		}
		pZeroedVertexBuffer = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "zeroedVertexBuffer");
		std::vector<UBYTE> tempZeroes(size, 0);
		pZeroedVertexBuffer->upload(size, tempZeroes.data());
		currentSize = size;
	}
	return pZeroedVertexBuffer;
}

void pie_Draw3DButton(const iIMDShape *shape, PIELIGHT teamcolour, const glm::mat4 &modelMatrix, const glm::mat4 &viewMatrix)
{
	const auto& textures = shape->getTextures();
	auto* tcmask = textures.tcmaskpage != iV_TEX_INVALID ? &pie_Texture(textures.tcmaskpage) : nullptr;
	auto* normalmap = textures.normalpage != iV_TEX_INVALID ? &pie_Texture(textures.normalpage) : nullptr;
	auto* specularmap = textures.specularpage != iV_TEX_INVALID ? &pie_Texture(textures.specularpage) : nullptr;

	gfx_api::buffer* pTangentBuffer = (shape->buffers[VBO_TANGENT] != nullptr) ? shape->buffers[VBO_TANGENT] : getZeroedVertexBuffer(shape->vertexCount * 4 * sizeof(gfx_api::gfxFloat));

	const PIELIGHT colour = WZCOL_WHITE;
	glm::vec4 sceneColor = sceneLighting(lightingDefault[LIGHT_EMISSIVE]);
	glm::vec4 ambient = sceneLighting(lightingDefault[LIGHT_AMBIENT]);
	glm::vec4 diffuse = sceneLighting(lightingDefault[LIGHT_DIFFUSE]);
	glm::vec4 specular = sceneLighting(lightingDefault[LIGHT_SPECULAR]);
	gfx_api::Draw3DShapeOpaque::get().bind();

	gfx_api::Draw3DShapeGlobalUniforms globalUniforms {
		pie_UIPerspectiveGet(), viewMatrix, glm::mat4(1.f),
		// The button "camera" sits at the origin looking down -Z
		// Callers pass an identity view matrix, so world space and eye space coincide here
		glm::vec4(0.f, 0.f, 0.f, 0.f),
		glm::vec4(getDefaultSunPosition(), 0.f),
		sceneColor, ambient, diffuse, specular,
		glm::vec4(0.f), glm::vec4(0.f),
		0.f, gfx_api::context::get().getMipLodBias()
	};

	gfx_api::Draw3DShapePerMeshUniforms meshUniforms {
		tcmask ? 1 : 0, normalmap != nullptr, specularmap != nullptr, shape->buffers[VBO_TANGENT] != nullptr,
		static_cast<int>(gfx_api::ForwardFogOutput::Disabled),
		// Buttons skip the tonemap, so the shader encodes them itself
		gfx_api::context::get().linearLightingEnabled() ? 1 : 0,
		gfx_api::context::get().linearLightingEnabled() ? 1 : 0
	};

	gfx_api::Draw3DShapePerInstanceUniforms instanceUniforms {
		modelMatrix,
		glm::mat4(glm::transpose(glm::inverse(glm::mat3(modelMatrix)))),
		// The team color stays display encoded, because the shader blends it in display space
		pie_SceneColourToVec4(colour), pal_PIELIGHTtoVec4(teamcolour),
		0.f, 0.f, 0, !(shape->flags & pie_PREMULTIPLIED)
	};

	// TODO: Maybe use a separate shader that doesn't bother querying the shadow map?

	gfx_api::Draw3DShapeOpaque::get().set_uniforms(globalUniforms, meshUniforms, instanceUniforms);

	gfx_api::Draw3DShapeOpaque::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap);
	gfx_api::Draw3DShapeOpaque::get().bind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
	gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
	gfx_api::Draw3DShapeOpaque::get().draw_elements(shape->polys.size() * 3, 0);
	polyCount += shape->polys.size();
	gfx_api::Draw3DShapeOpaque::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
	gfx_api::context::get().unbind_index_buffer(*shape->buffers[VBO_INDEX]);
}

struct templatedState
{
	SHADER_MODE shader = SHADER_NONE;
	const iIMDShape * shape = nullptr;
	int pieFlag = 0;

	templatedState()
	: shader(SHADER_NONE), shape(nullptr), pieFlag(0)
	{ }

	templatedState(SHADER_MODE shader, const iIMDShape * shape, int pieFlag)
	: shader(shader), shape(shape), pieFlag(pieFlag)
	{ }

	bool operator==(const templatedState& rhs) const
	{
		return (shader == rhs.shader)
		&& (shape == rhs.shape)
		&& (pieFlag == rhs.pieFlag);
	}
	bool operator!=(const templatedState& rhs) const
	{
		return !operator==(rhs);
	}
};

namespace std {
	template <> struct hash<templatedState>
	{
		size_t operator()(const templatedState & x) const
		{
			std::size_t h = 0;
			hash_combine(h, static_cast<size_t>(x.shader), x.shape, x.pieFlag);
			return h;
		}
	};
}

// Ensure the uniforms are set for a shader once until reset
struct ShaderOnce
{
public:
	template<typename T>
	void perform_once(const std::function<void (void)>& func)
	{
		auto type = std::type_index(typeid(T));
		if (performed_once.count(type) > 0)
		{
			return;
		}
		func();
		performed_once.insert(type);
	}

	void reset()
	{
		performed_once.clear();
	}

private:
	std::unordered_set<std::type_index> performed_once;
};

static gfx_api::ForwardFogOutput forwardFogOutputForFlags(int pieFlag)
{
	if (pieFlag & pie_ADDITIVE)
	{
		return gfx_api::ForwardFogOutput::Additive;
	}
	if (pieFlag & pie_PREMULTIPLIED)
	{
		return gfx_api::ForwardFogOutput::Premultiplied;
	}
	if (pieFlag & pie_TRANSLUCENT)
	{
		return gfx_api::ForwardFogOutput::StraightAlpha;
	}
	return gfx_api::ForwardFogOutput::Disabled;
}

template<SHADER_MODE shader, typename AdditivePSO, typename AlphaPSO, typename AlphaNoDepthWRTPSO, typename PremultipliedPSO, typename OpaquePSO>
static void draw3dShapeTemplated(const templatedState &lastState, ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeGlobalUniforms& globalUniforms, const PIELIGHT &colour, const PIELIGHT &teamcolour, const float& stretch, const int& ecmState, const glm::mat4 & modelMatrix, const iIMDShape * shape, int pieFlag, int frame)
{
	// NOTE: takes the MODEL matrix, not the ModelView matrix. Everything the
	// shaders derive from it - NormalMatrix, world-space positions - has to land
	// in the same space as lightPosition (currentSunPosition) and cameraPos,
	// both of which are world space. The shaders form ModelView themselves from
	// the global ViewMatrix, exactly as the instanced path does.
	templatedState currentState = templatedState(shader, shape, pieFlag);

	const auto& textures = shape->getTextures();
	auto* tcmask = textures.tcmaskpage != iV_TEX_INVALID ? &pie_Texture(textures.tcmaskpage) : nullptr;
	auto* normalmap = textures.normalpage != iV_TEX_INVALID ? &pie_Texture(textures.normalpage) : nullptr;
	auto* specularmap = textures.specularpage != iV_TEX_INVALID ? &pie_Texture(textures.specularpage) : nullptr;

	gfx_api::Draw3DShapePerMeshUniforms meshUniforms {
		tcmask ? 1 : 0, normalmap != nullptr, specularmap != nullptr, shape->buffers[VBO_TANGENT] != nullptr,
		static_cast<int>(forwardFogOutputForFlags(pieFlag)),
		0, // in scene, so the tonemap encodes it
		gfx_api::context::get().linearLightingEnabled() ? 1 : 0
	};

	gfx_api::Draw3DShapePerInstanceUniforms instanceUniforms {
		modelMatrix,
		glm::mat4(glm::transpose(glm::inverse(glm::mat3(modelMatrix)))),
		// The team color stays display encoded, because the shader blends it in display space
		pie_SceneColourToVec4(colour), pal_PIELIGHTtoVec4(teamcolour),
		stretch, float(frame), ecmState, !(pieFlag & pie_PREMULTIPLIED)
	};

	gfx_api::buffer* pTangentBuffer = (shape->buffers[VBO_TANGENT] != nullptr) ? shape->buffers[VBO_TANGENT] : getZeroedVertexBuffer(shape->vertexCount * 4 * sizeof(gfx_api::gfxFloat));

	/* Set tranlucency */
	if (pieFlag & pie_ADDITIVE)
	{
		AdditivePSO::get().bind();
		globalsOnce.perform_once<AdditivePSO>([&globalUniforms]{
			AdditivePSO::get().set_uniforms_at(0, globalUniforms);
		});
		if (currentState != lastState)
		{
			AdditivePSO::get().set_uniforms_at(1, meshUniforms);
			AdditivePSO::get().bind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
			AdditivePSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap);
			gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
		}
		AdditivePSO::get().set_uniforms_at(2, instanceUniforms);
		AdditivePSO::get().draw_elements(shape->polys.size() * 3, 0);
//		AdditivePSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		if (!(pieFlag & pie_NODEPTHWRITE))
		{
			AlphaPSO::get().bind();
			globalsOnce.perform_once<AlphaPSO>([&globalUniforms]{
				AlphaPSO::get().set_uniforms_at(0, globalUniforms);
			});
			if (currentState != lastState)
			{
				AlphaPSO::get().set_uniforms_at(1, meshUniforms);
				AlphaPSO::get().bind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
				AlphaPSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap);
				gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
			}
			AlphaPSO::get().set_uniforms_at(2, instanceUniforms);
			AlphaPSO::get().draw_elements(shape->polys.size() * 3, 0);
	//		AlphaPSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
		}
		else
		{
			AlphaNoDepthWRTPSO::get().bind();
			globalsOnce.perform_once<AlphaNoDepthWRTPSO>([&globalUniforms]{
				AlphaNoDepthWRTPSO::get().set_uniforms_at(0, globalUniforms);
			});
			if (currentState != lastState)
			{
				AlphaNoDepthWRTPSO::get().set_uniforms_at(1, meshUniforms);
				AlphaNoDepthWRTPSO::get().bind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
				AlphaNoDepthWRTPSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap);
				gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
			}
			AlphaNoDepthWRTPSO::get().set_uniforms_at(2, instanceUniforms);
			AlphaNoDepthWRTPSO::get().draw_elements(shape->polys.size() * 3, 0);
	//		AlphaPSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
		}
	}
	else if (pieFlag & pie_PREMULTIPLIED)
	{
		PremultipliedPSO::get().bind();
		globalsOnce.perform_once<PremultipliedPSO>([&globalUniforms]{
			PremultipliedPSO::get().set_uniforms_at(0, globalUniforms);
		});
		if (currentState != lastState)
		{
			PremultipliedPSO::get().set_uniforms_at(1, meshUniforms);
			PremultipliedPSO::get().bind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
			PremultipliedPSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap);
			gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
		}
		PremultipliedPSO::get().set_uniforms_at(2, instanceUniforms);
		PremultipliedPSO::get().draw_elements(shape->polys.size() * 3, 0);
//		PremultipliedPSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
	}
	else
	{
		OpaquePSO::get().bind();
		globalsOnce.perform_once<OpaquePSO>([&globalUniforms]{
			OpaquePSO::get().set_uniforms_at(0, globalUniforms);
		});
		if (currentState != lastState)
		{
			OpaquePSO::get().set_uniforms_at(1, meshUniforms);
			OpaquePSO::get().bind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD], pTangentBuffer);
			OpaquePSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap);
			gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
		}
		OpaquePSO::get().set_uniforms_at(2, instanceUniforms);
		OpaquePSO::get().draw_elements(shape->polys.size() * 3, 0);
//		OpaquePSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
	}
}

PIELIGHT straightAlphaToPremultiplied(PIELIGHT colour)
{
	colour.byte.r = static_cast<uint8_t>((static_cast<uint16_t>(colour.byte.r) * static_cast<uint16_t>(colour.byte.a)) / 255);
	colour.byte.g = static_cast<uint8_t>((static_cast<uint16_t>(colour.byte.g) * static_cast<uint16_t>(colour.byte.a)) / 255);
	colour.byte.b = static_cast<uint8_t>((static_cast<uint16_t>(colour.byte.b) * static_cast<uint16_t>(colour.byte.a)) / 255);
	return colour;
}

static inline gfx_api::Draw3DShapePerInstanceInterleavedData GenerateInstanceData(int frame, PIELIGHT colour, PIELIGHT teamcolour, int pieFlag, int pieFlagData, glm::mat4 const &modelMatrix, float stretchDepth)
{
	int ecmState = (pieFlag & pie_ECM) ? 1 : 0;

	/* Set translucency */
	if (pieFlag & pie_ADDITIVE)
	{
		colour.byte.a = (UBYTE)pieFlagData;
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		colour.byte.a = (UBYTE)pieFlagData;
	}

	if (pieFlag & pie_PREMULTIPLIED)
	{
		colour = straightAlphaToPremultiplied(colour);
		teamcolour = straightAlphaToPremultiplied(teamcolour);
	}

	return gfx_api::Draw3DShapePerInstanceInterleavedData {
		modelMatrix,
		glm::vec4(stretchDepth, ecmState, !(pieFlag & pie_PREMULTIPLIED), float(frame)),
		colour.rgba(), teamcolour.rgba()
	};
}

static templatedState pie_Draw3DShape2(const templatedState &lastState, ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeGlobalUniforms& globalUniforms, const iIMDShape *shape, int frame, PIELIGHT colour, PIELIGHT teamcolour, int pieFlag, int pieFlagData, glm::mat4 const &modelMatrix, float stretchDepth)
{
	bool light = true;
	int ecmState = 0;

	++drawCallsCount;

	/* Set translucency */
	if (pieFlag & pie_ADDITIVE)
	{
		colour.byte.a = (UBYTE)pieFlagData;
		light = false;
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		colour.byte.a = (UBYTE)pieFlagData;
		light = false;
	}
	else if (pieFlag & pie_PREMULTIPLIED)
	{
		light = false;
	}

	if (pieFlag & pie_ECM)
	{
		light = true;
		ecmState = 1;
	}

	frame %= std::max<int>(1, shape->numFrames);

	templatedState currentState = templatedState((light) ? SHADER_COMPONENT : SHADER_NOLIGHT, shape, pieFlag);

	if (light)
	{
		draw3dShapeTemplated<SHADER_COMPONENT, gfx_api::Draw3DShapeAdditive, gfx_api::Draw3DShapeAlpha, gfx_api::Draw3DShapeAlphaNoDepthWRT, gfx_api::Draw3DShapePremul, gfx_api::Draw3DShapeOpaque>(lastState, globalsOnce, globalUniforms, colour, teamcolour, stretchDepth, ecmState, modelMatrix, shape, pieFlag, frame);
	}
	else
	{
		draw3dShapeTemplated<SHADER_NOLIGHT, gfx_api::Draw3DShapeNoLightAdditive, gfx_api::Draw3DShapeNoLightAlpha, gfx_api::Draw3DShapeNoLightAlphaNoDepthWRT, gfx_api::Draw3DShapeNoLightPremul, gfx_api::Draw3DShapeNoLightOpaque>(lastState, globalsOnce, globalUniforms, colour, teamcolour, stretchDepth, ecmState, modelMatrix, shape, pieFlag, frame);
	}

	polyCount += shape->polys.size();

	return currentState;
}

static inline bool edgeLessThan(EDGE const &e1, EDGE const &e2)
{
	return e1.sort_key < e2.sort_key;
}

static inline uint64_t edgeSortKey(uint32_t from, uint32_t to)
{
	return static_cast<uint64_t>(from) << 32 | to;
}

static inline void flipEdge(EDGE &e)
{
	std::swap(e.from, e.to);
	e.sort_key = edgeSortKey(e.from, e.to);
}

/// scale the height according to the flags
static inline float scale_y(float y, int flag, int flag_data)
{
	float tempY = y;
	if (flag & pie_RAISE)
	{
		tempY = y - flag_data;
		if (y - flag_data < 0)
		{
			tempY = 0;
		}
	}
	else if (flag & pie_HEIGHT_SCALED)
	{
		if (y > 0)
		{
			tempY = (y * flag_data) / pie_RAISE_SCALE;
		}
	}
	return tempY;
}

std::size_t hash_vec4(const glm::vec4& vec)
{
	std::size_t h=0;
	hash_combine(h, vec[0], vec[1], vec[2], vec[3]);
	return h;
}

struct ShadowDrawParameters {
	int flag;
	int flag_data;
	//		glm::mat4 modelViewMatrix; // the modelViewMatrix doesn't change any of the vertex / buffer calculations
	glm::vec4 light;

	ShadowDrawParameters(int flag, int flag_data, const glm::vec4 &light)
	: flag(flag)
	, flag_data(flag_data)
	, light(light)
	{ }

	bool operator ==(const ShadowDrawParameters &b) const
	{
		return (flag == b.flag) && (flag_data == b.flag_data) && (light == b.light);
	}
};

namespace std {
	template <>
	struct hash<ShadowDrawParameters>
	{
		std::size_t operator()(const ShadowDrawParameters& k) const
		{
			std::size_t h = 0;
			hash_combine(h, k.flag, k.flag_data, hash_vec4(k.light));
			return h;
		}
	};
}

struct ShadowCache {

	struct CachedShadowData {
		uint64_t lastQueriedFrameCount = 0;
		std::vector<Vector3f> vertexes;

		CachedShadowData() { }
	};

	typedef std::unordered_map<ShadowDrawParameters, CachedShadowData> ShadowDrawParametersToCachedDataMap;
	typedef std::unordered_map<const iIMDShape *, ShadowDrawParametersToCachedDataMap, std::hash<const iIMDShape *>> ShapeMap;

	const CachedShadowData* findCacheForShadowDraw(const iIMDShape *shape, int flag, int flag_data, const glm::vec4 &light)
	{
		auto it = shapeMap.find(shape);
		if (it == shapeMap.end()) {
			return nullptr;
		}
		auto it_cachedData = it->second.find(ShadowDrawParameters(flag, flag_data, light));
		if (it_cachedData == it->second.end()) {
			return nullptr;
		}
		// update the frame in which we requested this shadow cache
		it_cachedData->second.lastQueriedFrameCount = _currentFrame;
		return &(it_cachedData->second);
	}

	CachedShadowData& createCacheForShadowDraw(iIMDShape *shape, int flag, int flag_data, const glm::vec4 &light)
	{
		auto result = shapeMap[shape].emplace(ShadowDrawParameters(flag, flag_data, light), CachedShadowData());
		result.first->second.lastQueriedFrameCount = _currentFrame;
		return result.first->second;
	}

	void addPremultipliedVertexes(const CachedShadowData& cachedData, const glm::mat4 &modelViewMatrix)
	{
		float mat_a = modelViewMatrix[0].x;
		float mat_b = modelViewMatrix[1].x;
		float mat_c = modelViewMatrix[2].x;
		float mat_d = modelViewMatrix[3].x;
		float mat_e = modelViewMatrix[0].y;
		float mat_f = modelViewMatrix[1].y;
		float mat_g = modelViewMatrix[2].y;
		float mat_h = modelViewMatrix[3].y;
		float mat_i = modelViewMatrix[0].z;
		float mat_j = modelViewMatrix[1].z;
		float mat_k = modelViewMatrix[2].z;
		float mat_l = modelViewMatrix[3].z;
		float premult_x;
		float premult_y;
		float premult_z;
		for (auto &vertex : cachedData.vertexes)
		{
			premult_x = vertex.x*mat_a + vertex.y*mat_b + vertex.z*mat_c + mat_d;
			premult_y = vertex.x*mat_e + vertex.y*mat_f + vertex.z*mat_g + mat_h;
			premult_z = vertex.x*mat_i + vertex.y*mat_j + vertex.z*mat_k + mat_l;
			vertexes.push_back(Vector3f(premult_x, premult_y, premult_z));
		}
	}

	const std::vector<Vector3f>& getPremultipliedVertexes()
	{
		return vertexes;
	}

	void clearPremultipliedVertexes()
	{
		vertexes.clear();
	}

	void setCurrentFrame(uint64_t currentFrame)
	{
		_currentFrame = currentFrame;
	}

	size_t removeUnused()
	{
		std::vector<ShapeMap::iterator> unusedShapes;
		size_t oldItemsRemoved = 0;
		for (auto it_shape = shapeMap.begin(); it_shape != shapeMap.end(); ++it_shape)
		{
			std::vector<ShadowDrawParametersToCachedDataMap::iterator> unusedBuffersForShape;
			for (auto it_shadowDrawParams = it_shape->second.begin(); it_shadowDrawParams != it_shape->second.end(); ++it_shadowDrawParams)
			{
				if (it_shadowDrawParams->second.lastQueriedFrameCount != _currentFrame)
				{
					unusedBuffersForShape.push_back(it_shadowDrawParams);
				}
			}
			for (auto &item : unusedBuffersForShape)
			{
				it_shape->second.erase(item);
				++oldItemsRemoved;
			}
			if (it_shape->second.empty())
			{
				// remove from the root shapeMap
				unusedShapes.push_back(it_shape);
			}
		}
		for (auto &item : unusedShapes)
		{
			shapeMap.erase(item);
		}
		return oldItemsRemoved;
	}
private:
	uint64_t _currentFrame = 0;
	ShapeMap shapeMap;
	std::vector<Vector3f> vertexes;
};

enum DrawShadowResult {
	DRAW_SUCCESS_CACHED,
	DRAW_SUCCESS_UNCACHED
};

/// Draw the shadow for a shape
/// Prequisite:
///		Caller must call the following before all calls to pie_DrawShadow():
///			const auto &program = pie_ActivateShader(SHADER_GENERIC_COLOR, pie_PerspectiveGet(), glm::vec4());
///			glEnableVertexAttribArray(program.locVertex);
///		and must call the following after all calls to pie_DrawShadow():
///			glDisableVertexAttribArray(program.locVertex);
///			pie_DeactivateShader();
///		The only place this is currently called is pie_ShadowDrawLoop(), which handles this properly.
static inline DrawShadowResult pie_DrawShadow(ShadowCache &shadowCache, iIMDShape *shape, int flag, int flag_data, const glm::vec4 &light, const glm::mat4 &modelViewMatrix)
{
	static std::vector<EDGE> edgelist;  // Static, to save allocations.
	static std::vector<EDGE> edgelistFlipped;  // Static, to save allocations.
	static std::vector<EDGE> edgelistFiltered;  // Static, to save allocations.
	EDGE *drawlist = nullptr;

	size_t edge_count;
	DrawShadowResult result;

	// Find cached data (if available)
	// Note: The modelViewMatrix is not used for calculating the sorted / filtered vertices, so it's not included
	const ShadowCache::CachedShadowData *pCached = shadowCache.findCacheForShadowDraw(shape, flag, flag_data, light);
	if (pCached == nullptr)
	{
		const Vector3f *pVertices = shape->pShadowPoints->data();
		if (flag & pie_STATIC_SHADOW && shape->shadowEdgeList)
		{
			drawlist = shape->shadowEdgeList;
			edge_count = shape->nShadowEdges;
		}
		else
		{
			edgelist.clear();
			glm::vec3 p[3];
			for (const iIMDPoly &poly : *(shape->pShadowPolys))
			{
				for (int j = 0; j < 3; ++j)
				{
					uint32_t current = poly.pindex[j];
					p[j] = glm::vec3(pVertices[current].x, scale_y(pVertices[current].y, flag, flag_data), pVertices[current].z);
				}
				if (glm::dot(glm::cross(p[2] - p[0], p[1] - p[0]), glm::vec3(light)) > 0.0f)
				{
					for (int n = 0; n < 3; ++n)
					{
						// Add the edges
						uint32_t from = poly.pindex[n];
						uint32_t to = poly.pindex[(n + 1)%3];
						edgelist.push_back({from, to, edgeSortKey(from, to)});
					}
				}
			}

			// Remove duplicate pairs from the edge list. For example, in the list ((1 2), (2 6), (6 2), (3, 4)), remove (2 6) and (6 2).
			edgelistFlipped = edgelist;
			std::for_each(edgelistFlipped.begin(), edgelistFlipped.end(), flipEdge);
			ska_sort(edgelist.begin(), edgelist.end(), [](const EDGE & edge)
			{
				return edge.sort_key;
			});
			ska_sort(edgelistFlipped.begin(), edgelistFlipped.end(), [](const EDGE & edge)
			{
				return edge.sort_key;
			});
			edgelistFiltered.resize(edgelist.size());
			edgelistFiltered.erase(std::set_difference(edgelist.begin(), edgelist.end(), edgelistFlipped.begin(), edgelistFlipped.end(), edgelistFiltered.begin(), edgeLessThan), edgelistFiltered.end());

			edge_count = edgelistFiltered.size();
			drawlist = edgelistFiltered.data();
			//debug(LOG_WARNING, "we have %i edges", edge_count);

			if (flag & pie_STATIC_SHADOW)
			{
				// then store it in the imd
				shape->nShadowEdges = edge_count;
				if (edge_count > 0)
				{
					shape->shadowEdgeList = (EDGE *)realloc(shape->shadowEdgeList, sizeof(EDGE) * shape->nShadowEdges);
					std::copy(drawlist, drawlist + edge_count, shape->shadowEdgeList);
				}
			}
		}

		std::vector<Vector3f> vertexes;
		vertexes.reserve(edge_count * 6);
		for (size_t i = 0; i < edge_count; i++)
		{
			int a = drawlist[i].from, b = drawlist[i].to;

			glm::vec3 v1(pVertices[b].x, scale_y(pVertices[b].y, flag, flag_data), pVertices[b].z);
			glm::vec3 v3(pVertices[a].x + light[0], scale_y(pVertices[a].y, flag, flag_data) + light[1], pVertices[a].z + light[2]);

			vertexes.push_back(v1);
			vertexes.push_back(glm::vec3(pVertices[b].x + light[0], scale_y(pVertices[b].y, flag, flag_data) + light[1], pVertices[b].z + light[2])); //v2
			vertexes.push_back(v3);

			vertexes.push_back(v3);
			vertexes.push_back(glm::vec3(pVertices[a].x, scale_y(pVertices[a].y, flag, flag_data), pVertices[a].z)); //v4
			vertexes.push_back(v1);
		}

		ShadowCache::CachedShadowData& cache = shadowCache.createCacheForShadowDraw(shape, flag, flag_data, light);
		cache.vertexes = std::move(vertexes);
		result = DRAW_SUCCESS_UNCACHED;
		pCached = &cache;
	}
	else
	{
		result = DRAW_SUCCESS_CACHED;
	}

	// Aggregate the vertexes (pre-computed with the modelViewMatrix)
	shadowCache.addPremultipliedVertexes(*pCached, modelViewMatrix);

	return result;
}

static bool canInstancedMeshRendererUseInstancedRendering(bool quiet /*= false*/)
{
	if (!gfx_api::context::get().supportsInstancedRendering())
	{
		return false;
	}

	// check for minimum required vertex attributes (and vertex outputs) for the instanced shaders
	int32_t max_vertex_attribs = gfx_api::context::get().get_context_value(gfx_api::context::context_value::MAX_VERTEX_ATTRIBS);
	int32_t max_vertex_output_components = gfx_api::context::get().get_context_value(gfx_api::context::context_value::MAX_VERTEX_OUTPUT_COMPONENTS);
	size_t maxInstancedMeshShaderVertexAttribs = std::max({gfx_api::instance_modelMatrix, gfx_api::instance_packedValues, gfx_api::instance_Colour, gfx_api::instance_TeamColour}) + 1;
	constexpr size_t min_required_vertex_output_components = 12 * 4 + 1; // from the shaders - see tcmask_instanced.vert / nolight_instanced.vert
	if (max_vertex_attribs < maxInstancedMeshShaderVertexAttribs)
	{
		if (!quiet)
		{
			debug(LOG_INFO, "Disabling instanced rendering - Insufficient MAX_VERTEX_ATTRIBS (%" PRIi32 "; need: %zu)", max_vertex_attribs, maxInstancedMeshShaderVertexAttribs);
		}
		return false;
	}
	if (max_vertex_output_components < min_required_vertex_output_components)
	{
		if (!quiet)
		{
			debug(LOG_INFO, "Disabling instanced rendering - Insufficient MAX_VERTEX_OUTPUT_COMPONENTS (%" PRIi32 "; need: %zu)", max_vertex_output_components, min_required_vertex_output_components);
		}
		return false;
	}

	// passed all context checks
	return true;
}

template <typename Key, typename Value>
class InsertionOrderMap
{
public:
	typedef std::pair<Key, Value> Pair;
	typedef std::vector<Pair> PairVector;
	typedef typename PairVector::iterator iterator;
	typedef typename PairVector::const_iterator const_iterator;
	using ValueAllocator = typename Value::allocator_type;
public:

	explicit InsertionOrderMap(const ValueAllocator& alloc)
		: allocator(alloc)
	{}

	Value& operator[](const Key& k)
	{
		auto it = keyToValuesIdxMap.find(k);
		if (it != keyToValuesIdxMap.end())
		{
			return values[it->second].second;
		}
		auto idx = usedCount++;
		if (idx < values.size())
		{
			// Re-use a slot left over from a previous frame. Its value was emptied by
			// clearRetainingCapacity(), so this hands back a vector that kept its capacity.
			values[idx].first = k;
		}
		else
		{
			values.emplace_back(k, allocator);
		}
		keyToValuesIdxMap[k] = idx;
		return values[idx].second;
	}
	// Empties the map for the next frame while keeping the slots (and so the capacity of each value)
	// allocated. Slots are handed back out in insertion order, so the order this map exists to
	// preserve is still the current frame's, not the order keys were first seen in.
	void clearRetainingCapacity() noexcept
	{
		for (size_t i = 0; i < usedCount; ++i)
		{
			values[i].second.clear();
		}
		usedCount = 0;
		keyToValuesIdxMap.clear();
	}
	// Drops slots retained beyond what the last frame actually used. Must run before
	// clearRetainingCapacity(), which is what resets usedCount.
	void compact()
	{
		values.erase(values.begin() + usedCount, values.end());
	}
	// Drops the retained slots as well. For teardown, not for per-frame use.
	void releaseMemory() noexcept
	{
		usedCount = 0;
		PairVector().swap(values);
		std::unordered_map<Key, size_t>().swap(keyToValuesIdxMap);
	}
	iterator begin() noexcept { return values.begin(); }
	iterator end() noexcept { return values.begin() + usedCount; }
	const_iterator cbegin() const noexcept { return values.cbegin(); }
	const_iterator cend() const noexcept { return values.cbegin() + usedCount; }
private:
	PairVector values;
	// Number of leading entries in `values` that are live this frame. Anything past it is a retained
	// but currently unused slot.
	size_t usedCount = 0;
	std::unordered_map<Key, size_t> keyToValuesIdxMap;
	const ValueAllocator& allocator;
};

class InstancedMeshRenderer
{
public:

	InstancedMeshRenderer();

	// Queues a mesh for drawing
	bool Draw3DShape(const iIMDShape *shape, int frame, PIELIGHT teamcolour, PIELIGHT colour, int pieFlag, int pieFlagData, const glm::mat4 &modelMatrix, const glm::mat4 &viewMatrix, float stretchDepth);

	// Finalizes queued meshes, ready for one or more DrawAll calls
	// (After this is called, Draw3DShape should not be called until the InstancedMeshRenderer is clear()-ed)
	bool FinalizeInstances();

	enum DrawParts
	{
		ShadowCastingShapes = 0x1,
		TranslucentShapes = 0x2,
		AdditiveShapes = 0x4,
		OldShadows = 0x8
	};
	static constexpr int DrawParts_All = DrawParts::ShadowCastingShapes | DrawParts::TranslucentShapes | DrawParts::AdditiveShapes;

	/// The pipelines DrawAll may bind for these parts (as Draw3DShapes_Instanced / Draw3DShapes_Old pick them)
	void DeclarePipelines(int drawParts, MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out) const;
	bool instancedRendering() const { return useInstancedRendering; }

	// Draws all queued meshes, given a projection + view matrix
	bool DrawAll(uint64_t currentGameFrame, const glm::mat4 &projectionMatrix, const glm::mat4 &viewMatrix, const Vector3f &cameraPos, const ShadowCascadesInfo& shadowMVPMatrix, const gfx_api::SceneLightingInputs& lighting, int drawParts = DrawParts_All, MeshDepthPassMode depthPassMode = MeshDepthPassMode::None, MeshFogMode fogMode = MeshFogMode::Disabled);
public:
	// New, instanced rendering
	void Draw3DShapes_Instanced(uint64_t currentGameFrame, ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const gfx_api::SceneLightingInputs& lighting, int drawParts = DrawParts_All, MeshDepthPassMode depthPassMode = MeshDepthPassMode::None);
	// Old, non-instanced rendering
	void Draw3DShapes_Old(uint64_t currentGameFrame, ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeGlobalUniforms& globalUniforms, int drawParts = DrawParts_All);
public:
	bool initialize();
	void clear();
	// Drops the batch storage retained across frames by clear(). Call when the match ends, so a
	// finished game's peak batch memory (and the shape pointers its keys hold) is not kept around.
	void releaseBatchMemory();
	void reset();
	void setLightmap(gfx_api::texture* _lightmapTexture, const glm::mat4& _modelUVLightmapMatrix)
	{
		lightmapTexture = _lightmapTexture;
		modelUVLightmapMatrix = _modelUVLightmapMatrix;
	}
private:
	bool useInstancedRendering = false;

	static inline constexpr MemoryPoolOptions memPoolOpts {
		32, // minimal_supported_block_size
		65536, // largest_required_block_size
		512, // required_capacity_for_smallest_sub_pool
		8 // minimal_required_capacity
	};

	MemoryPool memoryPool{ memPoolOpts };
	PoolAllocator<SHAPE> poolAllocator;
	// InsertionOrderMap holds its value allocator by reference, so the batches need an allocator of
	// their own exact type to point at rather than a converted temporary.
	PoolAllocator<gfx_api::Draw3DShapePerInstanceInterleavedData> instanceDataPoolAllocator;

	using ShapeVector = std::vector<SHAPE, PoolAllocator<SHAPE>>;
	// The instanced batches hold the interleaved data the buffer upload wants, built when the mesh is
	// queued. Only the non-instanced fallback path still needs a SHAPE per instance.
	using InstanceDataVector = std::vector<gfx_api::Draw3DShapePerInstanceInterleavedData, PoolAllocator<gfx_api::Draw3DShapePerInstanceInterleavedData>>;
	typedef templatedState MeshInstanceKey;
	std::unordered_map<MeshInstanceKey, InstanceDataVector, std::hash<MeshInstanceKey>, std::equal_to<MeshInstanceKey>, PoolAllocator<std::pair<const MeshInstanceKey, InstanceDataVector>>> instanceMeshes;
	InsertionOrderMap<MeshInstanceKey, InstanceDataVector> instanceGroundMeshes;
	InsertionOrderMap<MeshInstanceKey, InstanceDataVector> instanceTranslucentMeshes;
	InsertionOrderMap<MeshInstanceKey, InstanceDataVector> instanceTranslucentMeshesNoDepthWrite;
	InsertionOrderMap<MeshInstanceKey, InstanceDataVector> instanceAdditiveMeshes;
	size_t instancesCount = 0;
	size_t translucentInstancesCount = 0;
	size_t additiveInstancesCount = 0;

	// Batches are retained across frames, so without a sweep a long match accumulates one for every
	// mesh it has ever drawn, each holding its capacity and a shape pointer, and FinalizeInstances
	// walks the dead ones every frame to skip them. Long enough that a batch drawn even rarely is
	// unlikely to be dropped and re-inserted repeatedly.
	static constexpr uint32_t batchCompactionIntervalFrames = 600;
	uint32_t framesSinceBatchCompaction = 0;

	ShapeVector tshapes;
	ShapeVector groundShapes;
	ShapeVector shapes;

	std::vector<gfx_api::Draw3DShapePerInstanceInterleavedData> instancesData;
	std::vector<gfx_api::buffer*> instanceDataBuffers;
	size_t currInstanceBufferIdx = 0;

	gfx_api::texture* lightmapTexture = nullptr;
	glm::mat4 modelUVLightmapMatrix = glm::mat4();

private:
	struct InstancedDrawCall
	{
		templatedState state;
		size_t instance_count;
		size_t startingIdxInInstancesBuffer = 0;

		InstancedDrawCall(const templatedState& state, size_t instance_count, size_t startingIdxInInstancesBuffer)
		:	state(state),
			instance_count(instance_count),
			startingIdxInInstancesBuffer(startingIdxInInstancesBuffer)
		{ }
	};
	std::vector<InstancedDrawCall> finalizedDrawCalls;
	size_t startIdxGroundDrawCalls = 0;
	size_t startIdxTranslucentDrawCalls = 0;
	size_t startIdxTranslucentNoDepthWriteDrawCalls = 0;
	size_t startIdxAdditiveDrawCalls = 0;
};

InstancedMeshRenderer::InstancedMeshRenderer()
	: poolAllocator(memoryPool),
	instanceDataPoolAllocator(memoryPool),
	instanceMeshes(instanceDataPoolAllocator),
	instanceGroundMeshes(instanceDataPoolAllocator),
	instanceTranslucentMeshes(instanceDataPoolAllocator),
	instanceTranslucentMeshesNoDepthWrite(instanceDataPoolAllocator),
	instanceAdditiveMeshes(instanceDataPoolAllocator),
	tshapes(poolAllocator),
	groundShapes(poolAllocator),
	shapes(poolAllocator)
{
}

bool InstancedMeshRenderer::initialize()
{
	reset();

	if (!canInstancedMeshRendererUseInstancedRendering(false))
	{
		useInstancedRendering = false;
		return true;
	}

	instanceDataBuffers.resize(gfx_api::context::get().maxFramesInFlight() + 1);
	for (size_t i = 0; i < instanceDataBuffers.size(); ++i)
	{
		instanceDataBuffers[i] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::stream_draw, "InstancedMeshRenderer::instanceDataBuffer[" + std::to_string(i) + "]");
	}
	useInstancedRendering = true;
	return true;
}

void InstancedMeshRenderer::clear()
{
	// Empty the batches but keep them, along with the capacity of each batch's vector. Consecutive
	// frames draw a near-identical set of meshes, so destroying the batches here only means regrowing
	// every one of them from zero next frame. Batches left empty are skipped in FinalizeInstances().
	//
	// Every so often, drop the ones that went unused instead of keeping them forever. A batch that is
	// still empty here was not drawn into during the previous frame, since this runs at the start of
	// one. Re-inserting it later costs a single insert, which is what first use would have cost anyway.
	if (++framesSinceBatchCompaction >= batchCompactionIntervalFrames)
	{
		framesSinceBatchCompaction = 0;

		bool erasedAny = false;
		for (auto it = instanceMeshes.begin(); it != instanceMeshes.end(); )
		{
			if (it->second.empty())
			{
				it = instanceMeshes.erase(it);
				erasedAny = true;
			}
			else
			{
				it->second.clear();
				++it;
			}
		}
		if (erasedAny)
		{
			// Give back the bucket array the dropped batches were sized for
			instanceMeshes.rehash(0);
		}

		// Runs before clearRetainingCapacity(), which resets the used-slot count these read
		instanceGroundMeshes.compact();
		instanceTranslucentMeshes.compact();
		instanceTranslucentMeshesNoDepthWrite.compact();
		instanceAdditiveMeshes.compact();
	}
	else
	{
		for (auto& mesh : instanceMeshes)
		{
			mesh.second.clear();
		}
	}

	instanceGroundMeshes.clearRetainingCapacity();
	instanceTranslucentMeshes.clearRetainingCapacity();
	instanceTranslucentMeshesNoDepthWrite.clearRetainingCapacity();
	instanceAdditiveMeshes.clearRetainingCapacity();
	instancesCount = 0;
	translucentInstancesCount = 0;
	additiveInstancesCount = 0;
	tshapes.clear();
	groundShapes.clear();
	shapes.clear();
	lightmapTexture = nullptr;
	modelUVLightmapMatrix = glm::mat4();
}

void InstancedMeshRenderer::releaseBatchMemory()
{
	instanceMeshes.clear();
	instanceMeshes.rehash(0);
	instanceGroundMeshes.releaseMemory();
	instanceTranslucentMeshes.releaseMemory();
	instanceTranslucentMeshesNoDepthWrite.releaseMemory();
	instanceAdditiveMeshes.releaseMemory();
	instancesCount = 0;
	translucentInstancesCount = 0;
	additiveInstancesCount = 0;
	framesSinceBatchCompaction = 0;
	ShapeVector(poolAllocator).swap(tshapes);
	ShapeVector(poolAllocator).swap(groundShapes);
	ShapeVector(poolAllocator).swap(shapes);
	std::vector<gfx_api::Draw3DShapePerInstanceInterleavedData>().swap(instancesData);
	std::vector<InstancedDrawCall>().swap(finalizedDrawCalls);
	lightmapTexture = nullptr;
	modelUVLightmapMatrix = glm::mat4();
}

void InstancedMeshRenderer::reset()
{
	releaseBatchMemory();
	for (auto buffer : instanceDataBuffers)
	{
		delete buffer;
	}
	instanceDataBuffers.clear();
}

bool InstancedMeshRenderer::Draw3DShape(const iIMDShape *shape, int frame, PIELIGHT teamcolour, PIELIGHT colour, int pieFlag, int pieFlagData, const glm::mat4 &modelMatrix, const glm::mat4 &viewMatrix, float stretchDepth)
{
	bool light = true;

	if (pieFlag & pie_ADDITIVE)
	{
		light = false;
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		light = false;
	}
	else if (pieFlag & pie_PREMULTIPLIED)
	{
		light = false;
	}

	if (pieFlag & pie_ECM)
	{
		light = true;
	}

	if (pieFlag & pie_FORCELIGHT)
	{
		light = true;
	}

	frame %= std::max<int>(1, shape->numFrames);

	templatedState currentState = templatedState((light) ? ((useInstancedRendering) ? SHADER_COMPONENT_INSTANCED : SHADER_COMPONENT) : ((useInstancedRendering) ? SHADER_NOLIGHT_INSTANCED : SHADER_NOLIGHT), shape, pieFlag);

	glm::mat4 shapeModelMatrix = modelMatrix;

	if (pieFlag & pie_SHIELD)
	{
		shapeModelMatrix = glm::scale(shapeModelMatrix, glm::vec3(pie_SHIELD_FACTOR, pie_SHIELD_FACTOR, pie_SHIELD_FACTOR));
	}

	if (pieFlag & pie_HEIGHT_SCALED)	// construct
	{
		shapeModelMatrix = glm::scale(shapeModelMatrix, glm::vec3(1.0f, (float)pieFlagData / (float)pie_RAISE_SCALE, 1.0f));
	}
	if (pieFlag & pie_RAISE)		// collapse
	{
		shapeModelMatrix = glm::translate(shapeModelMatrix, glm::vec3(1.0f, (-shape->max.y * (pie_RAISE_SCALE - pieFlagData)) * (1.0f / pie_RAISE_SCALE), 1.0f));
	}

	// The instanced path stores the interleaved data directly, so no SHAPE is built for it at all.
	// Only the non-instanced fallback still needs one.
	auto fallbackShape = [&]() {
		SHAPE tshape;
		tshape.shape = shape;
		tshape.frame = frame;
		tshape.colour = colour;
		tshape.teamcolour = teamcolour;
		tshape.flag = pieFlag;
		tshape.flag_data = pieFlagData;
		tshape.stretch = stretchDepth;
		tshape.modelMatrix = shapeModelMatrix;
		return tshape;
	};

	if (pieFlag & (pie_ADDITIVE | pie_PREMULTIPLIED))
	{
		if (useInstancedRendering)
		{
			instanceAdditiveMeshes[currentState].push_back(GenerateInstanceData(frame, colour, teamcolour, pieFlag, pieFlagData, shapeModelMatrix, stretchDepth));
		}
		else
		{
			tshapes.push_back(fallbackShape());
		}
		++additiveInstancesCount;
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		if (useInstancedRendering)
		{
			if (pieFlag & pie_GROUND)
			{
				instanceGroundMeshes[currentState].push_back(GenerateInstanceData(frame, colour, teamcolour, pieFlag, pieFlagData, shapeModelMatrix, stretchDepth));
			}
			else if (pieFlag & pie_NODEPTHWRITE)
			{
				instanceTranslucentMeshesNoDepthWrite[currentState].push_back(GenerateInstanceData(frame, colour, teamcolour, pieFlag, pieFlagData, shapeModelMatrix, stretchDepth));
			}
			else
			{
				instanceTranslucentMeshes[currentState].push_back(GenerateInstanceData(frame, colour, teamcolour, pieFlag, pieFlagData, shapeModelMatrix, stretchDepth));
			}
		}
		else
		{
			((pieFlag & pie_GROUND) ? groundShapes : tshapes).push_back(fallbackShape());
		}
		++translucentInstancesCount;
	}
	else
	{
		if (shadows && (pieFlag & pie_SHADOW || pieFlag & pie_STATIC_SHADOW) && (shadowMode == ShadowMode::Fallback_Stencil_Shadows))
		{
			float distance;

			// draw a shadow
			ShadowcastingShape scshape;
			scshape.modelViewMatrix = viewMatrix * modelMatrix;
			distance = scshape.modelViewMatrix[3][0] * scshape.modelViewMatrix[3][0];
			distance += scshape.modelViewMatrix[3][1] * scshape.modelViewMatrix[3][1];
			distance += scshape.modelViewMatrix[3][2] * scshape.modelViewMatrix[3][2];

			// if object is too far in the fog don't generate a shadow.
			if (distance < SHADOW_END_DISTANCE)
			{
				// Calculate the light position relative to the object
				// (currentSunPosition is world space, so this is inverse of the Model matrix)
				glm::vec4 pos_light0 = glm::vec4(currentSunPosition, 0.f);
				glm::mat4 invmat = glm::inverse(modelMatrix);

				scshape.light = invmat * pos_light0;
				scshape.shape = shape;
				scshape.flag = pieFlag;
				scshape.flag_data = pieFlagData;

				scshapes.push_back(scshape);
			}
		}
		if (useInstancedRendering)
		{
			auto [it, _] = instanceMeshes.try_emplace(currentState, instanceDataPoolAllocator);
			it->second.push_back(GenerateInstanceData(frame, colour, teamcolour, pieFlag, pieFlagData, shapeModelMatrix, stretchDepth));
		}
		else
		{
			shapes.push_back(fallbackShape());
		}

		++instancesCount;
	}

	return true;
}

static InstancedMeshRenderer instancedMeshRenderer;

void pie_InitializeInstancedRenderer()
{
	instancedMeshRenderer.initialize();
}

void pie_ReleaseMeshBatchMemory()
{
	instancedMeshRenderer.releaseBatchMemory();
}

void pie_CleanUp()
{
	instancedMeshRenderer.reset();
	scshapes.clear();
	if (pZeroedVertexBuffer)
	{
		delete pZeroedVertexBuffer;
		pZeroedVertexBuffer = nullptr;
	}
}

bool pie_Draw3DShape(const iIMDShape *shape, int frame, int team, PIELIGHT colour, int pieFlag, int pieFlagData, const glm::mat4 &modelMatrix, const glm::mat4 &viewMatrix, float stretchDepth, bool onlySingleLevel)
{
	pieCount++;

	ASSERT(frame >= 0, "Negative frame %d", frame);
	ASSERT(team >= 0, "Negative team %d", team);

	bool retVal = false;
	const bool drawAllLevels = (shape->modelLevel == 0) && !onlySingleLevel;
	const PIELIGHT teamcolour = shape->getTeamColourForModel(team);

	const iIMDShape *pCurrShape = shape;
	do
	{
		if (pieFlag & pie_BUTTON)
		{
			pie_Draw3DButton(pCurrShape, teamcolour, modelMatrix, viewMatrix);
			retVal = true;
		}
		else
		{
			retVal = instancedMeshRenderer.Draw3DShape(pCurrShape, frame, teamcolour, colour, pieFlag, pieFlagData, modelMatrix, viewMatrix, stretchDepth);
		}

		pCurrShape = pCurrShape->next.get();

	} while (drawAllLevels && pCurrShape && retVal);

	return retVal;
}

static void pie_ShadowDrawLoop(ShadowCache &shadowCache, const glm::mat4& projectionMatrix)
{
//	size_t cachedShadowDraws = 0;
//	size_t uncachedShadowDraws = 0;
	for (unsigned i = 0; i < scshapes.size(); i++)
	{
		/*DrawShadowResult result =*/ pie_DrawShadow(shadowCache, const_cast<iIMDShape*>(scshapes[i].shape), scshapes[i].flag, scshapes[i].flag_data, scshapes[i].light, scshapes[i].modelViewMatrix);
//		if (result == DRAW_SUCCESS_CACHED)
//		{
//			++cachedShadowDraws;
//		}
//		else
//		{
//			++uncachedShadowDraws;
//		}
	}

	const auto &premultipliedVertexes = shadowCache.getPremultipliedVertexes();
	if (premultipliedVertexes.size() > 0)
	{
		// Draw the shadow volume
		gfx_api::DrawStencilShadow::get().bind();
		// The vertexes returned by shadowCache.getPremultipliedVertexes() are pre-multiplied by the modelViewMatrix
		// Thus we only need to include the perspective matrix
		gfx_api::DrawStencilShadow::get().bind_constants({ projectionMatrix, glm::vec2(0.f), glm::vec2(0.f), glm::vec4(0.f) });
		gfx_api::context::get().bind_streamed_vertex_buffers(premultipliedVertexes.data(), sizeof(Vector3f) * premultipliedVertexes.size());

		// Batch into glDrawArrays calls of <= SHADOW_BATCH_MAX
		static const size_t SHADOW_BATCH_MAX = 8192 * 3; // must be divisible by 3
		size_t vertex_count = premultipliedVertexes.size();
		for (size_t startingIndex = 0; startingIndex < vertex_count; startingIndex += SHADOW_BATCH_MAX)
		{
			gfx_api::DrawStencilShadow::get().draw(std::min(vertex_count - startingIndex, SHADOW_BATCH_MAX), startingIndex);
		}

		gfx_api::context::get().disable_all_vertex_buffers();
	}

	shadowCache.clearPremultipliedVertexes();

//	debug(LOG_INFO, "Cached shadow draws: %lu, uncached shadow draws: %lu", cachedShadowDraws, uncachedShadowDraws);
}

static ShadowCache shadowCache;

static void pie_DrawShadows(uint64_t currentGameFrame, const glm::mat4& projectionMatrix)
{
	const int width = pie_GetVideoBufferWidth();
	const int height = pie_GetVideoBufferHeight();
	shadowCache.setCurrentFrame(currentGameFrame);

	pie_ShadowDrawLoop(shadowCache, projectionMatrix);

	PIELIGHT grey;
	grey.byte = { 0, 0, 0, 128 };
	pie_BoxFill_alpha(0, 0, width, height, grey);

	scshapes.resize(0);
	shadowCache.removeUnused();
}

struct less_than_shape
{
	inline bool operator() (const SHAPE& shape1, const SHAPE& shape2)
	{
		return (shape1.shape < shape2.shape);
	}
};

static ShaderOnce perFrameUniformsShaderOnce;

void pie_StartMeshes()
{
	instancedMeshRenderer.clear();
}

void pie_UpdateLightmap(gfx_api::texture* lightmapTexture, const glm::mat4& modelUVLightmapMatrix)
{
	instancedMeshRenderer.setLightmap(lightmapTexture, modelUVLightmapMatrix);
}

void pie_FinalizeMeshes(uint64_t currentGameFrame)
{
	instancedMeshRenderer.FinalizeInstances();
}

// MeshDrawParts (piedraw.h) is the pass-facing view of InstancedMeshRenderer::DrawParts,
// and pie_DrawAllMeshes static_casts between them  - assert equality
static_assert(static_cast<int>(MeshDrawParts::Opaque) == InstancedMeshRenderer::DrawParts::ShadowCastingShapes,
	"MeshDrawParts::Opaque must equal DrawParts::ShadowCastingShapes");
static_assert(static_cast<int>(MeshDrawParts::Translucent) == InstancedMeshRenderer::DrawParts::TranslucentShapes,
	"MeshDrawParts::Translucent must equal DrawParts::TranslucentShapes");
static_assert(static_cast<int>(MeshDrawParts::Additive) == InstancedMeshRenderer::DrawParts::AdditiveShapes,
	"MeshDrawParts::Additive must equal DrawParts::AdditiveShapes");
static_assert(static_cast<int>(MeshDrawParts::All)
	== (InstancedMeshRenderer::DrawParts::ShadowCastingShapes
		| InstancedMeshRenderer::DrawParts::TranslucentShapes
		| InstancedMeshRenderer::DrawParts::AdditiveShapes),
	"MeshDrawParts::All mismatch?");
static_assert((static_cast<int>(MeshDrawParts::All) & InstancedMeshRenderer::DrawParts::OldShadows) == 0,
	"MeshDrawParts must omit the OldShadows bit");

/// The draw parts pie_DrawAllMeshes draws for these arguments
static int meshDrawParts(MeshDepthPassMode depthPassMode, MeshDrawParts drawFilter)
{
	int drawParts = static_cast<int>(drawFilter);
	if (shadowMode == ShadowMode::Fallback_Stencil_Shadows
		&& (drawParts & InstancedMeshRenderer::DrawParts::ShadowCastingShapes) != 0)
	{
		drawParts |= InstancedMeshRenderer::DrawParts::OldShadows;
	}
	if (depthPassMode == MeshDepthPassMode::ShadowMap)
	{
		drawParts = 0;
		if (shadows)
		{
			drawParts |= InstancedMeshRenderer::DrawParts::ShadowCastingShapes;
		}
	}
	else if (depthPassMode == MeshDepthPassMode::ScenePrepass || depthPassMode == MeshDepthPassMode::ScenePrepassDepthOnly)
	{
		// Opaque bucket only (no translucent / additive / stencil shadows).
		drawParts = InstancedMeshRenderer::DrawParts::ShadowCastingShapes;
	}
	return drawParts;
}

void InstancedMeshRenderer::DeclarePipelines(int drawParts, MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out) const
{
	auto add = [&out](std::initializer_list<void (*)()> fns) { out.insert(out.end(), fns); };
	if ((drawParts & DrawParts::OldShadows) != 0)
	{
		// (pie_DrawShadows: the stencil volumes, then the darkening)
		add({&gfx_api::DrawStencilShadow::prewarm, &gfx_api::BoxFillAlphaPSO::prewarm});
	}
	if (!useInstancedRendering)
	{
		// Draw3DShapes_Old, through pie_Draw3DShape2: opaque parts lit, translucent, premultiplied and additive ones
		// unlit unless they are ECM'd
		if ((drawParts & DrawParts::ShadowCastingShapes) != 0)
		{
			// (Alpha: what lies on the ground, which is lit too)
			add({&gfx_api::Draw3DShapeOpaque::prewarm, &gfx_api::Draw3DShapeAlpha::prewarm});
		}
		if ((drawParts & DrawParts::TranslucentShapes) != 0)
		{
			add({&gfx_api::Draw3DShapeAdditive::prewarm, &gfx_api::Draw3DShapeAlpha::prewarm, &gfx_api::Draw3DShapeAlphaNoDepthWRT::prewarm, &gfx_api::Draw3DShapePremul::prewarm,
				&gfx_api::Draw3DShapeNoLightAdditive::prewarm, &gfx_api::Draw3DShapeNoLightAlpha::prewarm, &gfx_api::Draw3DShapeNoLightAlphaNoDepthWRT::prewarm, &gfx_api::Draw3DShapeNoLightPremul::prewarm});
		}
		return;
	}
	// Draw3DShapes_Instanced, through pie_Draw3DShape2_Instanced
	if ((drawParts & DrawParts::ShadowCastingShapes) != 0)
	{
		switch (depthPassMode)
		{
		case MeshDepthPassMode::ShadowMap: add({&gfx_api::Draw3DShapeDepthOnly_Instanced::prewarm}); break;
		case MeshDepthPassMode::ScenePrepass: add({&gfx_api::Draw3DShapeDepthPrepass_Instanced::prewarm}); break;
		case MeshDepthPassMode::ScenePrepassDepthOnly: add({&gfx_api::Draw3DShapeDepthPrepassDepthOnly_Instanced::prewarm}); break;
		case MeshDepthPassMode::None: add({&gfx_api::Draw3DShapeOpaque_Instanced::prewarm, &gfx_api::Draw3DShapeAlpha_Instanced::prewarm}); break; // (the opaque bucket and what lies on the ground are lit)
		}
	}
	if (depthPassMode != MeshDepthPassMode::None)
	{
		return;
	}
	// (translucent and additive parts are unlit, unless they are ECM'd or forced lit)
	if ((drawParts & DrawParts::TranslucentShapes) != 0)
	{
		add({&gfx_api::Draw3DShapeAlpha_Instanced::prewarm, &gfx_api::Draw3DShapeAlphaNoDepthWRT_Instanced::prewarm,
			&gfx_api::Draw3DShapeNoLightAlpha_Instanced::prewarm, &gfx_api::Draw3DShapeNoLightAlphaNoDepthWRT_Instanced::prewarm});
	}
	if ((drawParts & DrawParts::AdditiveShapes) != 0)
	{
		// (the additive bucket holds the premultiplied parts too)
		add({&gfx_api::Draw3DShapeAdditive_Instanced::prewarm, &gfx_api::Draw3DShapeAdditiveNoDepthWRT_Instanced::prewarm,
			&gfx_api::Draw3DShapePremul_Instanced::prewarm, &gfx_api::Draw3DShapePremulNoDepthWRT_Instanced::prewarm,
			&gfx_api::Draw3DShapeNoLightAdditive_Instanced::prewarm, &gfx_api::Draw3DShapeNoLightAdditiveNoDepthWRT_Instanced::prewarm,
			&gfx_api::Draw3DShapeNoLightPremul_Instanced::prewarm, &gfx_api::Draw3DShapeNoLightPremulNoDepthWRT_Instanced::prewarm});
	}
}

void pie_DeclareMeshPipelines(MeshDepthPassMode depthPassMode, MeshDrawParts drawFilter, std::vector<void (*)()>& out)
{
	const int drawParts = meshDrawParts(depthPassMode, drawFilter);
	if (drawParts != 0)
	{
		instancedMeshRenderer.DeclarePipelines(drawParts, depthPassMode, out);
	}
}

void pie_DeclareButtonPipelines(std::vector<void (*)()>& out)
{
	out.push_back(&gfx_api::Draw3DShapeOpaque::prewarm);
}

uint32_t pie_MeshPipelineVariant()
{
	return (instancedMeshRenderer.instancedRendering() ? 1u : 0u) | (shadows ? 2u : 0u) | (static_cast<uint32_t>(shadowMode) << 8);
}

void pie_DrawAllMeshes(uint64_t currentGameFrame, const glm::mat4 &projectionMatrix, const glm::mat4& viewMatrix, const Vector3f &cameraPos, const ShadowCascadesInfo& shadowMVPMatrix, const gfx_api::SceneLightingInputs& lighting, MeshDepthPassMode depthPassMode, MeshDrawParts drawFilter, MeshFogMode fogMode)
{
	const int drawParts = meshDrawParts(depthPassMode, drawFilter);
	if (drawParts == 0)
	{
		return;
	}
	instancedMeshRenderer.DrawAll(currentGameFrame, projectionMatrix, viewMatrix, cameraPos, shadowMVPMatrix, lighting, drawParts, depthPassMode, fogMode);
}

bool InstancedMeshRenderer::FinalizeInstances()
{
	if (!useInstancedRendering)
	{
		// nothing to do - without instanced rendering we just issue *tons* of draw calls...
		return true;
	}

	instancesData.clear();
	finalizedDrawCalls.clear();

	if (instancesCount + translucentInstancesCount + additiveInstancesCount == 0)
	{
		return true;
	}

	instancesData.reserve(instancesCount + translucentInstancesCount + additiveInstancesCount);

	for (const auto& mesh : instanceMeshes)
	{
		const auto& meshInstances = mesh.second;
		if (meshInstances.empty())
		{
			// A batch retained from an earlier frame that nothing drew into this time
			continue;
		}
		size_t startingIdxInInstancesBuffer = instancesData.size();
		instancesData.insert(instancesData.end(), meshInstances.begin(), meshInstances.end());
		finalizedDrawCalls.emplace_back(mesh.first, meshInstances.size(), startingIdxInInstancesBuffer);
	}

	startIdxGroundDrawCalls = finalizedDrawCalls.size();

	for (const auto& mesh : instanceGroundMeshes)
	{
		const auto& meshInstances = mesh.second;
		size_t startingIdxInInstancesBuffer = instancesData.size();
		instancesData.insert(instancesData.end(), meshInstances.begin(), meshInstances.end());
		finalizedDrawCalls.emplace_back(mesh.first, meshInstances.size(), startingIdxInInstancesBuffer);
	}

	startIdxTranslucentDrawCalls = finalizedDrawCalls.size();

	for (const auto& mesh : instanceTranslucentMeshes)
	{
		const auto& meshInstances = mesh.second;
		size_t startingIdxInInstancesBuffer = instancesData.size();
		instancesData.insert(instancesData.end(), meshInstances.begin(), meshInstances.end());
		finalizedDrawCalls.emplace_back(mesh.first, meshInstances.size(), startingIdxInInstancesBuffer);
	}

	startIdxTranslucentNoDepthWriteDrawCalls = finalizedDrawCalls.size();

	for (const auto& mesh : instanceTranslucentMeshesNoDepthWrite)
	{
		const auto& meshInstances = mesh.second;
		size_t startingIdxInInstancesBuffer = instancesData.size();
		instancesData.insert(instancesData.end(), meshInstances.begin(), meshInstances.end());
		finalizedDrawCalls.emplace_back(mesh.first, meshInstances.size(), startingIdxInInstancesBuffer);
	}

	startIdxAdditiveDrawCalls = finalizedDrawCalls.size();

	for (const auto& mesh : instanceAdditiveMeshes)
	{
		const auto& meshInstances = mesh.second;
		size_t startingIdxInInstancesBuffer = instancesData.size();
		instancesData.insert(instancesData.end(), meshInstances.begin(), meshInstances.end());
		finalizedDrawCalls.emplace_back(mesh.first, meshInstances.size(), startingIdxInInstancesBuffer);
	}

	// Upload buffer
	++currInstanceBufferIdx;
	if (currInstanceBufferIdx >= instanceDataBuffers.size())
	{
		currInstanceBufferIdx = 0;
	}
	instanceDataBuffers[currInstanceBufferIdx]->upload(instancesData.size() * sizeof(gfx_api::Draw3DShapePerInstanceInterleavedData), instancesData.data());

	instancesData.clear();

	return true;
}

bool InstancedMeshRenderer::DrawAll(uint64_t currentGameFrame, const glm::mat4& projectionMatrix, const glm::mat4& viewMatrix, const Vector3f &cameraPos, const ShadowCascadesInfo& shadowCascades, const gfx_api::SceneLightingInputs& lighting, int drawParts, MeshDepthPassMode depthPassMode, MeshFogMode fogMode)
{
	perFrameUniformsShaderOnce.reset();

	// Generate global (per-frame) uniforms
	glm::vec4 sceneColor = sceneLighting(lighting0[LIGHT_EMISSIVE]);
	glm::vec4 ambient = sceneLighting(lighting0[LIGHT_AMBIENT]);
	glm::vec4 diffuse = sceneLighting(lighting0[LIGHT_DIFFUSE]);
	glm::vec4 specular = sceneLighting(lighting0[LIGHT_SPECULAR]);
	const auto& renderState = getCurrentRenderState();
	const bool forwardFogEnabled = fogMode == MeshFogMode::ForwardDistance && pie_GetFogEnabled();
	const glm::vec4 fogColor = pie_SceneColourToVec4(pie_GetFogColour());
	// fogRange.w carries the linear lighting flag for the fog mix in the forward shaders
	const glm::vec4 fogRange(renderState.fogBegin, renderState.fogEnd, forwardFogEnabled ? 1.f : 0.f, gfx_api::context::get().linearLightingEnabled() ? 1.f : 0.f);
	const float additiveCoreBoost = gfx_api::context::get().hdrSceneInEffect() ? pie_GetAdditiveCoreBoost() : 0.f;

	if (useInstancedRendering)
	{

		auto dimension = gfx_api::context::get().getSceneRenderTargetDimensions();
		gfx_api::Draw3DShapeInstancedGlobalUniforms globalUniforms {
			projectionMatrix, viewMatrix, modelUVLightmapMatrix, {shadowCascades.shadowMVPMatrix[0], shadowCascades.shadowMVPMatrix[1], shadowCascades.shadowMVPMatrix[2]},
			glm::vec4(cameraPos, 0.f), glm::vec4(currentSunPosition, 0.f),
			sceneColor, ambient, diffuse, specular, fogColor, fogRange,
			{shadowCascades.shadowCascadeSplit[0], shadowCascades.shadowCascadeSplit[1], shadowCascades.shadowCascadeSplit[2], pie_getPerspectiveZFar()}, shadowCascades.shadowMapSize,
			pie_GetShaderTime(), static_cast<int>(dimension.first), static_cast<int>(dimension.second), gfx_api::context::get().getSceneMipLodBias(),
			getCurrentLightingManager().getPointLightGrid().grid.cellSize(), additiveCoreBoost, 0.f,
			lighting.contactUvScaleClamp,
			getCurrentLightingManager().getPointLightGrid().grid.area()
		};
		Draw3DShapes_Instanced(currentGameFrame, perFrameUniformsShaderOnce, globalUniforms, lighting, drawParts, depthPassMode);
	}
	else
	{
		gfx_api::Draw3DShapeGlobalUniforms globalUniforms {
			projectionMatrix, viewMatrix, shadowCascades.shadowMVPMatrix[0],
			glm::vec4(cameraPos, 0.f),
			glm::vec4(currentSunPosition, 0.f), sceneColor, ambient, diffuse, specular, fogColor, fogRange,
			pie_GetShaderTime(), gfx_api::context::get().getSceneMipLodBias(), additiveCoreBoost
		};
		Draw3DShapes_Old(currentGameFrame, perFrameUniformsShaderOnce, globalUniforms, drawParts);
	}

	return true;
}

template<SHADER_MODE shader, typename Draw3DInstancedPSO>
static void drawInstanced3dShapeTemplated_Inner(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape * shape, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count, const gfx_api::SceneLightingInputs& lighting, gfx_api::texture* lightmapTexture, bool shieldEffect, gfx_api::ForwardFogOutput fogOutput)
{
	const auto& textures = shape->getTextures();
	auto* tcmask = textures.tcmaskpage != iV_TEX_INVALID ? &pie_Texture(textures.tcmaskpage) : nullptr;
	auto* normalmap = textures.normalpage != iV_TEX_INVALID ? &pie_Texture(textures.normalpage) : nullptr;
	auto* specularmap = textures.specularpage != iV_TEX_INVALID ? &pie_Texture(textures.specularpage) : nullptr;

	gfx_api::Draw3DShapeInstancedPerMeshUniforms meshUniforms {
		tcmask ? 1 : 0, normalmap != nullptr, specularmap != nullptr, shape->buffers[VBO_TANGENT] != nullptr,
		shieldEffect ? 1 : 0, static_cast<int>(fogOutput),
		gfx_api::context::get().linearLightingEnabled() ? 1 : 0
	};

	gfx_api::buffer* pTangentBuffer = (shape->buffers[VBO_TANGENT] != nullptr) ? shape->buffers[VBO_TANGENT] : getZeroedVertexBuffer(shape->vertexCount * 4 * sizeof(gfx_api::gfxFloat));

	Draw3DInstancedPSO::get().bind();
	gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
	globalsOnce.template perform_once<Draw3DInstancedPSO>([&globalUniforms]{
		Draw3DInstancedPSO::get().template set_uniforms_at<0>(globalUniforms);
	});

	Draw3DInstancedPSO::get().template set_uniforms_at<1>(meshUniforms);
	gfx_api::context::get().bind_vertex_buffers(0, {
		std::make_tuple(shape->buffers[VBO_VERTEX], 0),
		std::make_tuple(shape->buffers[VBO_NORMAL], 0),
		std::make_tuple(shape->buffers[VBO_TEXCOORD], 0),
		std::make_tuple(pTangentBuffer, 0),
		std::make_tuple(instanceDataBuffer, instanceBufferOffset) });
	Draw3DInstancedPSO::get().bind_textures(&pie_Texture(textures.texpage), tcmask, normalmap, specularmap, lighting.shadowMap, lightmapTexture, lighting.contactShadow);

	Draw3DInstancedPSO::get().draw_elements_instanced(shape->polys.size() * 3, 0, instance_count);
//	Draw3DInstancedPSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
}

static void drawInstanced3dShapeDepthOnly(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape * shape, int pieFlag, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count)
{
	if (pieFlag & pie_NODEPTHWRITE)
	{
		return;
	}

	gfx_api::Draw3DShapeDepthOnly_Instanced::get().bind();
	gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
	globalsOnce.perform_once<gfx_api::Draw3DShapeDepthOnly_Instanced>([&globalUniforms]{
		gfx_api::Draw3DShapeInstancedDepthOnlyGlobalUniforms depthGlobals = {globalUniforms.ProjectionMatrix, globalUniforms.ViewMatrix};
		gfx_api::Draw3DShapeDepthOnly_Instanced::get().set_uniforms_at(0, depthGlobals);
	});

//	gfx_api::Draw3DShapeDepthOnly_Instanced::get().set_uniforms_at(1, meshUniforms);
	gfx_api::context::get().bind_vertex_buffers(0, {
		std::make_tuple(shape->buffers[VBO_VERTEX], 0),
		std::make_tuple(shape->buffers[VBO_NORMAL], 0),
//		std::make_tuple(shape->buffers[VBO_TEXCOORD], 0),
//		std::make_tuple(pTangentBuffer, 0),
		std::make_tuple(instanceDataBuffer, instanceBufferOffset) });
//	gfx_api::Draw3DShapeDepthOnly_Instanced::get().bind_textures(&pie_Texture(shape->texpage), tcmask, normalmap, specularmap);

	gfx_api::Draw3DShapeDepthOnly_Instanced::get().draw_elements_instanced(shape->polys.size() * 3, 0, instance_count);
//	Draw3DInstancedPSO::get().unbind_vertex_buffers(shape->buffers[VBO_VERTEX], shape->buffers[VBO_NORMAL], shape->buffers[VBO_TEXCOORD]);
}

// Shared body for the scene-prepass mesh draw.
// `PrepassPSO` is either the depth+normal PSO (normals attachment bound) or the depth-only PSO (no color attachment bound).
// Both share vertex layout and the depth-only global uniform block. Only the color PSO binds meshuniforms (hasTangents).
template<typename PrepassPSO, bool BindMeshHasTangents>
static void drawInstanced3dShapeDepthPrepassImpl(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape * shape, int pieFlag, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count)
{
	if (pieFlag & pie_NODEPTHWRITE)
	{
		return;
	}

	PrepassPSO::get().bind();
	gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);
	globalsOnce.perform_once<PrepassPSO>([&globalUniforms]{
		gfx_api::Draw3DShapeInstancedDepthOnlyGlobalUniforms depthGlobals = {globalUniforms.ProjectionMatrix, globalUniforms.ViewMatrix};
		PrepassPSO::get().set_uniforms_at(0, depthGlobals);
	});

	if constexpr (BindMeshHasTangents)
	{
		gfx_api::Draw3DShapeDepthPrepassMeshUniforms meshUniforms;
		meshUniforms.hasTangents = (shape->buffers[VBO_TANGENT] != nullptr) ? 1 : 0;
		PrepassPSO::get().template set_uniforms_at<1>(meshUniforms);
	}

	gfx_api::context::get().bind_vertex_buffers(0, {
		std::make_tuple(shape->buffers[VBO_VERTEX], 0),
		std::make_tuple(shape->buffers[VBO_NORMAL], 0),
		std::make_tuple(instanceDataBuffer, instanceBufferOffset) });

	PrepassPSO::get().draw_elements_instanced(shape->polys.size() * 3, 0, instance_count);
}

static void drawInstanced3dShapeDepthPrepass(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape * shape, int pieFlag, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count)
{
	drawInstanced3dShapeDepthPrepassImpl<gfx_api::Draw3DShapeDepthPrepass_Instanced, true>(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count);
}

static void drawInstanced3dShapeDepthPrepassDepthOnly(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape * shape, int pieFlag, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count)
{
	drawInstanced3dShapeDepthPrepassImpl<gfx_api::Draw3DShapeDepthPrepassDepthOnly_Instanced, false>(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count);
}

template<SHADER_MODE shader, typename AdditivePSO, typename AdditiveNoDepthWRTPSO, typename AlphaPSO, typename AlphaNoDepthWRTPSO, typename PremultipliedPSO, typename PremultipliedNoDepthWRTPSO, typename OpaquePSO>
static void drawInstanced3dShapeTemplated(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape * shape, int pieFlag, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count, const gfx_api::SceneLightingInputs& lighting, gfx_api::texture* lightmapTexture)
{
	bool shieldEffect = pieFlag & pie_SHIELD;
	const gfx_api::ForwardFogOutput fogOutput = forwardFogOutputForFlags(pieFlag);

	/* Set tranlucency */
	if (pieFlag & pie_ADDITIVE)
	{
		if (!(pieFlag & pie_NODEPTHWRITE))
		{
			return drawInstanced3dShapeTemplated_Inner<shader, AdditivePSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
		}
		else
		{
			return drawInstanced3dShapeTemplated_Inner<shader, AdditiveNoDepthWRTPSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
		}
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		if (!(pieFlag & pie_NODEPTHWRITE))
		{
			return drawInstanced3dShapeTemplated_Inner<shader, AlphaPSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
		}
		else
		{
			return drawInstanced3dShapeTemplated_Inner<shader, AlphaNoDepthWRTPSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
		}
	}
	else if (pieFlag & pie_PREMULTIPLIED)
	{
		if (!(pieFlag & pie_NODEPTHWRITE))
		{
			return drawInstanced3dShapeTemplated_Inner<shader, PremultipliedPSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
		}
		else
		{
			return drawInstanced3dShapeTemplated_Inner<shader, PremultipliedNoDepthWRTPSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
		}
	}
	else
	{
		return drawInstanced3dShapeTemplated_Inner<shader, OpaquePSO>(globalsOnce, globalUniforms, shape, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture, shieldEffect, fogOutput);
	}
}

static void pie_Draw3DShape2_Instanced(ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const iIMDShape *shape, int pieFlag, gfx_api::buffer* instanceDataBuffer, size_t instanceBufferOffset, size_t instance_count, MeshDepthPassMode depthPassMode, const gfx_api::SceneLightingInputs& lighting, gfx_api::texture* lightmapTexture)
{
	bool light = true;

	++drawCallsCount;

	/* Set translucency */
	if (pieFlag & pie_ADDITIVE)
	{
		light = false;
	}
	else if (pieFlag & pie_TRANSLUCENT)
	{
		light = false;
	}
	else if (pieFlag & pie_PREMULTIPLIED)
	{
		light = false;
	}

	if (pieFlag & pie_ECM)
	{
		light = true;
	}

	if (pieFlag & pie_FORCELIGHT)
	{
		light = true;
	}

//	gfx_api::context::get().bind_index_buffer(*shape->buffers[VBO_INDEX], gfx_api::index_type::u16);

	if (depthPassMode == MeshDepthPassMode::ShadowMap)
	{
		drawInstanced3dShapeDepthOnly(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count);
	}
	else if (depthPassMode == MeshDepthPassMode::ScenePrepass)
	{
		drawInstanced3dShapeDepthPrepass(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count);
	}
	else if (depthPassMode == MeshDepthPassMode::ScenePrepassDepthOnly)
	{
		drawInstanced3dShapeDepthPrepassDepthOnly(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count);
	}
	else if (light)
	{
		drawInstanced3dShapeTemplated<SHADER_COMPONENT_INSTANCED, gfx_api::Draw3DShapeAdditive_Instanced, gfx_api::Draw3DShapeAdditiveNoDepthWRT_Instanced, gfx_api::Draw3DShapeAlpha_Instanced, gfx_api::Draw3DShapeAlphaNoDepthWRT_Instanced, gfx_api::Draw3DShapePremul_Instanced, gfx_api::Draw3DShapePremulNoDepthWRT_Instanced, gfx_api::Draw3DShapeOpaque_Instanced>(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture);
	}
	else
	{
		drawInstanced3dShapeTemplated<SHADER_NOLIGHT_INSTANCED, gfx_api::Draw3DShapeNoLightAdditive_Instanced, gfx_api::Draw3DShapeNoLightAdditiveNoDepthWRT_Instanced, gfx_api::Draw3DShapeNoLightAlpha_Instanced, gfx_api::Draw3DShapeNoLightAlphaNoDepthWRT_Instanced, gfx_api::Draw3DShapeNoLightPremul_Instanced, gfx_api::Draw3DShapeNoLightPremulNoDepthWRT_Instanced, gfx_api::Draw3DShapeNoLightOpaque_Instanced>(globalsOnce, globalUniforms, shape, pieFlag, instanceDataBuffer, instanceBufferOffset, instance_count, lighting, lightmapTexture);
	}

	polyCount += shape->polys.size();
}

struct ExtraOpaqueMeshDraw
{
	std::function<void (const MeshPassContext&)> draw;
	bool castsShadows = false;
};
static std::array<ExtraOpaqueMeshDraw, static_cast<size_t>(ExtraMeshDraw::Count)> extraOpaqueMeshDraws;

void pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw slot, std::function<void (const MeshPassContext&)> draw, bool castsShadows)
{
	extraOpaqueMeshDraws[static_cast<size_t>(slot)] = ExtraOpaqueMeshDraw{std::move(draw), castsShadows};
}

bool pie_InstancedMeshRendering()
{
	return instancedMeshRenderer.instancedRendering();
}

void InstancedMeshRenderer::Draw3DShapes_Instanced(uint64_t currentGameFrame, ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeInstancedGlobalUniforms& globalUniforms, const gfx_api::SceneLightingInputs& lighting, int drawParts, MeshDepthPassMode depthPassMode)
{
	const bool opaque = (drawParts & DrawParts::ShadowCastingShapes) == DrawParts::ShadowCastingShapes;
	auto drawExtraOpaque = [&]() {
		if (!opaque)
		{
			return;
		}
		for (const ExtraOpaqueMeshDraw& extra : extraOpaqueMeshDraws)
		{
			if (extra.draw && (depthPassMode != MeshDepthPassMode::ShadowMap || extra.castsShadows))
			{
				extra.draw(MeshPassContext{depthPassMode, globalUniforms, lighting, lightmapTexture});
			}
		}
	};
	if (finalizedDrawCalls.empty())
	{
		drawExtraOpaque();
		return;
	}

	// The contact mask under a translucent or additive mesh describes the opaque surface behind it.
	const gfx_api::SceneLightingInputs transparentLighting = lighting.withoutContact();

	if ((drawParts & DrawParts::ShadowCastingShapes) == DrawParts::ShadowCastingShapes)
	{
		// Draw opaque models
		gfx_api::context::get().debugStringMarker("Remaining passes - opaque models");
		for (size_t i = 0; i < startIdxGroundDrawCalls; ++i)
		{
			const auto& call = finalizedDrawCalls[i];
			const iIMDShape * shape = call.state.shape;
			const int pieFlag = call.state.pieFlag;
			if (depthPassMode == MeshDepthPassMode::ShadowMap && !(pieFlag & pie_SHADOW || pieFlag & pie_STATIC_SHADOW))
			{
				continue;
			}
			size_t instanceBufferOffset = static_cast<size_t>(sizeof(gfx_api::Draw3DShapePerInstanceInterleavedData) * call.startingIdxInInstancesBuffer);
			pie_Draw3DShape2_Instanced(perFrameUniformsShaderOnce, globalUniforms, shape, call.state.pieFlag, instanceDataBuffers[currInstanceBufferIdx], instanceBufferOffset, call.instance_count, depthPassMode, lighting, lightmapTexture);
		}
		if (startIdxGroundDrawCalls > 0)
		{
			// unbind last index buffer bound inside pie_Draw3DShape2
			gfx_api::context::get().unbind_index_buffer(*((finalizedDrawCalls[startIdxGroundDrawCalls-1].state.shape)->buffers[VBO_INDEX]));
		}
	}
	// After the opaque meshes and before anything translucent, which the same pass may draw next
	drawExtraOpaque();

	if ((drawParts & DrawParts::OldShadows) == DrawParts::OldShadows)
	{
		// Draw shadows
		gfx_api::context::get().debugStringMarker("Remaining passes - shadows");
		if (shadows)
		{
			pie_DrawShadows(currentGameFrame, globalUniforms.ProjectionMatrix);
		}
	}

	if (opaque && depthPassMode == MeshDepthPassMode::None && startIdxGroundDrawCalls < startIdxTranslucentDrawCalls)
	{
		// Draw translucent models that lie on the ground
		gfx_api::context::get().debugStringMarker("Remaining passes - ground models");
		for (size_t i = startIdxGroundDrawCalls; i < startIdxTranslucentDrawCalls; ++i)
		{
			const auto& call = finalizedDrawCalls[i];
			const iIMDShape * shape = call.state.shape;
			size_t instanceBufferOffset = static_cast<size_t>(sizeof(gfx_api::Draw3DShapePerInstanceInterleavedData) * call.startingIdxInInstancesBuffer);
			pie_Draw3DShape2_Instanced(perFrameUniformsShaderOnce, globalUniforms, shape, call.state.pieFlag, instanceDataBuffers[currInstanceBufferIdx], instanceBufferOffset, call.instance_count, depthPassMode, transparentLighting, lightmapTexture);
		}
		// unbind last index buffer bound inside pie_Draw3DShape2
		gfx_api::context::get().unbind_index_buffer(*((finalizedDrawCalls[startIdxTranslucentDrawCalls-1].state.shape)->buffers[VBO_INDEX]));
	}

	if ((drawParts & DrawParts::TranslucentShapes) == DrawParts::TranslucentShapes)
	{
		// Draw translucent models next
		gfx_api::context::get().debugStringMarker("Remaining passes - translucent models");
		for (size_t i = startIdxTranslucentDrawCalls; i < startIdxTranslucentNoDepthWriteDrawCalls; ++i)
		{
			const auto& call = finalizedDrawCalls[i];
			const iIMDShape * shape = call.state.shape;
			size_t instanceBufferOffset = static_cast<size_t>(sizeof(gfx_api::Draw3DShapePerInstanceInterleavedData) * call.startingIdxInInstancesBuffer);
			pie_Draw3DShape2_Instanced(perFrameUniformsShaderOnce, globalUniforms, shape, call.state.pieFlag, instanceDataBuffers[currInstanceBufferIdx], instanceBufferOffset, call.instance_count, depthPassMode, transparentLighting, lightmapTexture);
		}
		if (startIdxTranslucentDrawCalls < startIdxTranslucentNoDepthWriteDrawCalls)
		{
			// unbind last index buffer bound inside pie_Draw3DShape2
			gfx_api::context::get().unbind_index_buffer(*((finalizedDrawCalls[startIdxTranslucentNoDepthWriteDrawCalls-1].state.shape)->buffers[VBO_INDEX]));
		}

		// Draw translucent (no depth write) models after
		gfx_api::context::get().debugStringMarker("Remaining passes - translucent (no depth write) models");
		for (size_t i = startIdxTranslucentNoDepthWriteDrawCalls; i < startIdxAdditiveDrawCalls; ++i)
		{
			const auto& call = finalizedDrawCalls[i];
			const iIMDShape * shape = call.state.shape;
			size_t instanceBufferOffset = static_cast<size_t>(sizeof(gfx_api::Draw3DShapePerInstanceInterleavedData) * call.startingIdxInInstancesBuffer);
			pie_Draw3DShape2_Instanced(perFrameUniformsShaderOnce, globalUniforms, shape, call.state.pieFlag, instanceDataBuffers[currInstanceBufferIdx], instanceBufferOffset, call.instance_count, depthPassMode, transparentLighting, lightmapTexture);
		}
		if (startIdxTranslucentNoDepthWriteDrawCalls < startIdxAdditiveDrawCalls)
		{
			// unbind last index buffer bound inside pie_Draw3DShape2
			gfx_api::context::get().unbind_index_buffer(*((finalizedDrawCalls[startIdxAdditiveDrawCalls-1].state.shape)->buffers[VBO_INDEX]));
		}
	}

	if ((drawParts & DrawParts::AdditiveShapes) == DrawParts::AdditiveShapes)
	{
		// Draw additive models last
		gfx_api::context::get().debugStringMarker("Remaining passes - additive models");
		for (size_t i = startIdxAdditiveDrawCalls; i < finalizedDrawCalls.size(); ++i)
		{
			const auto& call = finalizedDrawCalls[i];
			const iIMDShape * shape = call.state.shape;
			size_t instanceBufferOffset = static_cast<size_t>(sizeof(gfx_api::Draw3DShapePerInstanceInterleavedData) * call.startingIdxInInstancesBuffer);
			pie_Draw3DShape2_Instanced(perFrameUniformsShaderOnce, globalUniforms, shape, call.state.pieFlag, instanceDataBuffers[currInstanceBufferIdx], instanceBufferOffset, call.instance_count, depthPassMode, transparentLighting, lightmapTexture);
		}
		if (startIdxAdditiveDrawCalls < finalizedDrawCalls.size())
		{
			// unbind last index buffer bound inside pie_Draw3DShape2
			gfx_api::context::get().unbind_index_buffer(*((finalizedDrawCalls.back().state.shape)->buffers[VBO_INDEX]));
		}
	}

	if (drawParts != 0)
	{
		gfx_api::context::get().disable_all_vertex_buffers();
	}

	gfx_api::context::get().debugStringMarker("Remaining passes - done");
}

void InstancedMeshRenderer::Draw3DShapes_Old(uint64_t currentGameFrame, ShaderOnce& globalsOnce, const gfx_api::Draw3DShapeGlobalUniforms& globalUniforms, int drawParts)
{
	templatedState lastState;
	if ((drawParts & DrawParts::ShadowCastingShapes) == DrawParts::ShadowCastingShapes)
	{
		// Draw models
		// sort list to reduce state changes
		std::sort(shapes.begin(), shapes.end(), less_than_shape());
		gfx_api::context::get().debugStringMarker("Remaining passes - opaque models");
		for (SHAPE const &shape : shapes)
		{
			lastState = pie_Draw3DShape2(lastState, perFrameUniformsShaderOnce, globalUniforms, shape.shape, shape.frame, shape.colour, shape.teamcolour, shape.flag, shape.flag_data, shape.modelMatrix, shape.stretch);
		}
		gfx_api::context::get().disable_all_vertex_buffers();
		if (!shapes.empty())
		{
			// unbind last index buffer bound inside pie_Draw3DShape2
			gfx_api::context::get().unbind_index_buffer(*((shapes.back().shape)->buffers[VBO_INDEX]));
		}
	}

	if ((drawParts & DrawParts::OldShadows) == DrawParts::OldShadows)
	{
		gfx_api::context::get().debugStringMarker("Remaining passes - shadows");
		// Draw shadows
		if (shadows)
		{
			pie_DrawShadows(currentGameFrame, globalUniforms.ProjectionMatrix);
		}
	}

	if ((drawParts & DrawParts::ShadowCastingShapes) == DrawParts::ShadowCastingShapes && !groundShapes.empty())
	{
		// Draw translucent models that lie on the ground
		gfx_api::context::get().debugStringMarker("Remaining passes - ground models");
		lastState = templatedState();
		for (SHAPE const &shape : groundShapes)
		{
			lastState = pie_Draw3DShape2(lastState, perFrameUniformsShaderOnce, globalUniforms, shape.shape, shape.frame, shape.colour, shape.teamcolour, shape.flag, shape.flag_data, shape.modelMatrix, shape.stretch);
		}
		gfx_api::context::get().disable_all_vertex_buffers();
		// unbind last index buffer bound inside pie_Draw3DShape2
		gfx_api::context::get().unbind_index_buffer(*((groundShapes.back().shape)->buffers[VBO_INDEX]));
	}

	if ((drawParts & DrawParts::TranslucentShapes) == DrawParts::TranslucentShapes)
	{
		// Draw translucent models last
		// TODO, sort list by Z order to do translucency correctly
		gfx_api::context::get().debugStringMarker("Remaining passes - translucent models");
		lastState = templatedState();
		for (SHAPE const &shape : tshapes)
		{
			lastState = pie_Draw3DShape2(lastState, perFrameUniformsShaderOnce, globalUniforms, shape.shape, shape.frame, shape.colour, shape.teamcolour, shape.flag, shape.flag_data, shape.modelMatrix, shape.stretch);
		}
		gfx_api::context::get().disable_all_vertex_buffers();
		if (!tshapes.empty())
		{
			// unbind last index buffer bound inside pie_Draw3DShape2
			gfx_api::context::get().unbind_index_buffer(*((tshapes.back().shape)->buffers[VBO_INDEX]));
		}
	}

	gfx_api::context::get().debugStringMarker("Remaining passes - done");
}

void pie_GetResetCounts(size_t *pPieCount, size_t *pPolyCount)
{
	*pPieCount  = pieCount;
	*pPolyCount = polyCount;

	pieCount = 0;
	polyCount = 0;
	drawCallsCount = 0;
}
