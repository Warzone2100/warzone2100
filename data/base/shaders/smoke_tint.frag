// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Adds up the lit color of smoke puffs, weighted by their thickness

#include "wz_shader_constants.glsl"

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
#include "smoke_light_grid.glsl"
};

in vec3 puff; // xy = corner, z = thickness
in vec3 litColor;

out vec4 FragColor;

#define SMOKE_TINT
#include "srgb.glsl"
#include "smoke_common.glsl"
#include "smoke_puff_common.glsl"

void main()
{
	FragColor = smokePuffTint();
}
