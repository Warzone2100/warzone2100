#version 450

// Lights the haze from point lights

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
#include "../smoke_light_grid.glsl"
};

layout(set = 1, binding = 0) uniform sampler2D groundAirTexture;
layout(set = 1, binding = 1) uniform sampler2D lightmap_tex;

layout(location = 0) out vec4 FragColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "../smoke_common.glsl"
#include "../smoke_lights_common.glsl"
#include "../smoke_haze_light_common.glsl"

void main()
{
	FragColor = vec4(hazeLightAt(gl_FragCoord.xy), 1.0);
}
