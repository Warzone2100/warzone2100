#version 450

// Adds up the lit color of smoke puffs, weighted by their thickness

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
#include "../smoke_light_grid.glsl"
};

layout(location = 0) in vec3 puff; // xy = corner, z = thickness
layout(location = 1) in vec3 litColor;

layout(location = 0) out vec4 FragColor;

#define SMOKE_TINT
#include "srgb.glsl"
#include "../smoke_common.glsl"
#include "../smoke_puff_common.glsl"

void main()
{
	FragColor = smokePuffTint();
}
