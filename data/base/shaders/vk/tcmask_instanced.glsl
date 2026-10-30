// common parts of tcmask/nolight_instanced.vert and .frag shaders

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform globaluniforms
{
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

layout(std140, set = 1, binding = 0) uniform meshuniforms
{
	int tcmask;
	int normalmap;
	int specularmap;
	int hasTangents;
	int shieldEffect;
	int fogOutput;
	int linearLighting;
};

// Light data shares the texture set rather than taking one of its own. The two consumers do not
// agree on which set that is, so each names its own.
#define WZ_LIGHT_DATA_SET 2
