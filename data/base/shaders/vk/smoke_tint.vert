#version 450

#include "wz_clip_space.glsl"

// Smoke puffs for their lit color

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
#include "../smoke_light_grid.glsl"
};

layout(set = 1, binding = 0) uniform sampler2D lightmap_tex;

layout(location = 0) in vec2 vertex; // corner (-1 to 1)
layout(location = 9) in vec4 instancePackedValues; // SmokePuffInstance::positionRadius
layout(location = 10) in vec4 instanceColour; // SmokePuffInstance::look
layout(location = 11) in vec4 instanceTeamColour; // SmokePuffInstance::seed

layout(location = 0) out vec3 puff; // xy = corner, z = thickness
layout(location = 1) out vec3 litColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "../smoke_common.glsl"
#include "../smoke_lights_common.glsl"
#include "../smoke_puff_vertex_common.glsl"

void main()
{
	gl_Position = smokePuffCorner(instancePackedValues, vertex);
	puff = vec3(vertex, smokePuffThickness(instanceColour.a, gl_Position.w, instancePackedValues.w));

	// Sample the light at 4 points inside the puff, and interpolate between them
	vec3 lit = instancePackedValues.xyz + (cameraRight.xyz * vertex.x + cameraUp.xyz * vertex.y) * (instancePackedValues.w * 0.5);
	vec3 albedo = cameraUp.w > 0.5 ? wzSrgbToLinear(instanceColour.rgb) : instanceColour.rgb;
	litColor = albedo * (smokeMeanSkyLight() + smokePointLightAt(lightmap_tex, lit, cameraUp.w > 0.5));
	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
