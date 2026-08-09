#version 450

// Design Bay (menu scene) detail (see menu_detail_shading.glsl)

#define MENU_NDC_Y_SIGN -1.0

layout(std140, set = 0, binding = 0) uniform cbuffer {
	vec4 uvScaleClamp; // of the scene color / depth
	vec4 params;       // xy = 1 / scene size, z = pixels per unit of view-space slope (focal length, pixels), w = resolution scale
	vec4 lens;         // x = near plane, y = far plane, z = contact shading radius (world), w = its strength
	vec4 proj;         // the projection: x = [0][0], y = [1][1], z = [2][0], w = [2][1]
	vec4 detail;       // x = crease strength, z = 1: the contact shading is in the haze's alpha
	vec4 haze;         // the beam's haze from its half resolution pass: x = 1 to add it, y = 1: the output is linear, z = vignette, w = scale
	vec4 hazeUv;       // of the haze
	vec4 contactUv;    // the contact shading from its half resolution pass: uv scale and clamp
};

layout(set = 1, binding = 0) uniform sampler2D sceneColor;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D hazeColor;
layout(set = 1, binding = 3) uniform sampler2D contactShade;

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

#include "menu_detail_shading.glsl"

void main()
{
	FragColor = menuDetail();
}
