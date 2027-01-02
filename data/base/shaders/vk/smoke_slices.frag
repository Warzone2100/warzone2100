#version 450

// Adds up the thickness of smoke puffs in four depth slices

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
};

layout(set = 1, binding = 0) uniform sampler2D prepassDepth;
layout(set = 1, binding = 1) uniform sampler2D smokeNoiseTexture;

layout(location = 0) in vec4 puff; // xy = corner, z = seed, w = thickness
layout(location = 1) in float radius;
layout(location = 2) in float viewDepth;

layout(location = 0) out vec4 FragColor;

#define SMOKE_SLICES
#include "view_position.glsl"
#include "srgb.glsl"
#include "../smoke_common.glsl"
#include "../smoke_puff_common.glsl"

void main()
{
	FragColor = smokePuffSlices(gl_FragCoord.xy);
}
