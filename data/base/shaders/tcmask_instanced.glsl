// Constants shared by the instanced model vertex and fragment stages.
// Member order must match gfx_api::Draw3DShapeInstancedGlobalUniforms and
// gfx_api::Draw3DShapeInstancedPerMeshUniforms exactly.

#include "wz_shader_constants.glsl"

// Which transport carries the light arrays: 1 buffer texture, 2 storage buffer, 3 textures.
// Patched at load on OpenGL, fixed at build time on Vulkan.
#define WZ_LIGHT_TRANSPORT 3

layout(std140) uniform globaluniforms {
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
	mat4 ModelUVLightmapMatrix;
	mat4 ShadowMapMVPMatrix[WZ_MAX_SHADOW_CASCADES];
	vec4 cameraPos; // in model space
	vec4 lightPosition; // in world space
	vec4 sceneColor;
	vec4 ambient;
	vec4 diffuse;
	vec4 specular;
	vec4 fogColor;
	vec4 fogRange;
	vec4 ShadowMapCascadeSplits;
	int ShadowMapSize;
	float graphicsCycle;
	int viewportWidth;
	int viewportHeight;
	float WZ_MIP_LOAD_BIAS;
	int lightGridCellSize; // in world units
	float additiveCoreBoost; // gain on additive effects' bright cores (0 = none)
	float chipTime; // the chip clock (graphicsTime ms, modulo 2^24), read only by the chip shaders
	vec4 contactShadowUvScaleClamp;
	ivec4 lightGridArea; // first column, first row, columns, rows
};

layout(std140) uniform meshuniforms {
	int tcmask;
	int normalmap;
	int specularmap;
	int hasTangents;
	int shieldEffect;
	int fogOutput;
	int linearLighting;
};
