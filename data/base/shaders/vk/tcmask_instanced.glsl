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
	int bucketDimensionUsed;
	float additiveCoreBoost; // gain on additive effects' bright cores (0 = none)
	float pad2;
	vec4 contactShadowUvScaleClamp;
	// Last because it depends on the transport
#if WZ_LIGHT_TRANSPORT == 0
	ivec4 bucketOffsetAndSize[WZ_BUCKET_DIMENSION * WZ_BUCKET_DIMENSION];
#else
	ivec4 lightGridArea; // first column, first row, columns, rows
	ivec4 lightGridCellSize; // x, in world units
#endif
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

// Light data shares the texture set rather than taking one of its own, because the instanced
// mesh pipeline already sits on the four bound sets Vulkan guarantees. The two consumers do not
// agree on which set that is, so each names its own.
#define WZ_LIGHT_DATA_SET 3

// Only the uniform block transport keeps the light arrays here.
// An empty block is not legal, so the whole declaration goes rather than its contents.
#if WZ_LIGHT_TRANSPORT == 0
layout(std140, set = 2, binding = 0) uniform pointlights {
	vec4 PointLightsPositionAndInverseRangeSq[WZ_MAX_POINT_LIGHTS];
	vec4 PointLightsColorAndIntensity[WZ_MAX_POINT_LIGHTS];
	vec4 PointLightsConeAxisAndOffset[WZ_MAX_POINT_LIGHTS];
	ivec4 PointLightsIndex[WZ_MAX_INDEXED_POINT_LIGHTS];
};
#endif
