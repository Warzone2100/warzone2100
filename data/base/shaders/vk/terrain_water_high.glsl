// common parts of terrain_water_high.vert and .frag shaders

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform cbuffer {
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

// Light data shares the texture set rather than taking one of its own. The two consumers do not
// agree on which set that is, so each names its own.
#define WZ_LIGHT_DATA_SET 1

// interpolated data. location count = 2
struct FragData {
	// for Shadows
	vec3 posModelSpace;
	vec3 posViewSpace;
};
