// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Adds up the thickness of smoke puffs in four depth slices

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
};

uniform sampler2D prepassDepth;
uniform sampler2D smokeNoiseTexture;

in vec4 puff; // xy = corner, z = seed, w = thickness
in float radius;
in float viewDepth;

out vec4 FragColor;

#define SMOKE_SLICES
#include "view_position.glsl"
#include "srgb.glsl"
#include "smoke_common.glsl"
#include "smoke_puff_common.glsl"

void main()
{
	FragColor = smokePuffSlices(gl_FragCoord.xy);
}
