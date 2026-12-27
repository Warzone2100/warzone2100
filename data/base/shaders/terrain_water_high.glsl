// Constants shared by the high water vertex and fragment stages.
// Member order must match gfx_api::constant_buffer_type<SHADER_WATER_HIGH> exactly.

#include "wz_shader_constants.glsl"

// Which transport carries the light arrays: 1 buffer texture, 2 storage buffer, 3 textures.
// Patched at load on OpenGL, fixed at build time on Vulkan.
#define WZ_LIGHT_TRANSPORT 3

layout(std140) uniform cbuffer {
	mat4 ModelViewProjectionMatrix;
	mat4 ViewMatrix;
	mat4 ModelUVLightmapMatrix;
	mat4 ShadowMapMVPMatrix[WZ_MAX_SHADOW_CASCADES];
	vec4 cameraPos; // in modelSpace
	vec4 sunPos; // in modelSpace, normalized
	vec4 emissiveLight; // light colors/intensity
	vec4 ambientLight;
	vec4 diffuseLight;
	vec4 specularLight;
	vec4 ShadowMapCascadeSplits;
	int ShadowMapSize;
	float timeSec;
	float WZ_MIP_LOAD_BIAS;
	int viewportWidth;
	int viewportHeight;
	int lightGridCellSize; // in world units
	int linearLighting;
	float pad2;
	vec4 contactShadowUvScaleClamp;
	ivec4 lightGridArea; // first column, first row, columns, rows
};
