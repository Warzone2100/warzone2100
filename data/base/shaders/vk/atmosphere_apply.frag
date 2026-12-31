#version 450

// Blends smoke and haze over the scene

// gfx_pipelines.h describes the members
layout(std140, set = 0, binding = 0) uniform cbuffer {
	vec4 colorUvScaleClamp;
	vec4 depthUvScaleClamp;
	vec4 atmosphereSize;
	vec4 depthParams;
};

layout(set = 1, binding = 0) uniform sampler2D atmosphereTexture;
layout(set = 1, binding = 1) uniform sampler2D prepassDepth;

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

#include "view_position.glsl"
#include "../atmosphere_apply_common.glsl"

void main()
{
	FragColor = atmosphereAt(texCoords);
}
