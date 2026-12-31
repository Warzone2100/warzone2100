#version 450

// Smoke trails, their shadows, and the glow around projectiles

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
#include "../smoke_light_grid.glsl"
};

layout(set = 1, binding = 0) uniform sampler2D prepassDepth;
layout(set = 1, binding = 1) uniform sampler2D smokeNoiseTexture;
layout(set = 1, binding = 2) uniform sampler2D smokeSlicesTexture;

layout(location = 0) in vec3 worldPos;
layout(location = 1) in vec4 ribbon; // x = across, y = along, z = radius, w = depth
layout(location = 2) in vec4 look; // x = opacity, y = seed, z = kind (0 trail, 0.5 shadow, 1 glow), w = position within a round end
layout(location = 3) in vec4 acrossDirection; // w = share of the smoke that is torn away
layout(location = 4) in vec3 lightColor;

layout(location = 0) out vec4 FragColor;

#include "view_position.glsl"
#include "srgb.glsl"
#include "../smoke_common.glsl"
#include "../smoke_trail_common.glsl"

void main()
{
	FragColor = smokeTrailColor(gl_FragCoord.xy);
}
