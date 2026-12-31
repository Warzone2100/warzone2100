#version 450

#include "wz_clip_space.glsl"

// Smoke trails, their shadows, and the glow around projectiles

#include "wz_shader_constants.glsl"

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
#include "../smoke_light_grid.glsl"
};

layout(set = 1, binding = 3) uniform sampler2D lightmap_tex;

layout(location = 0) in vec2 vertex; // x = row along the piece, y = side (-1 or 1)
layout(location = 5) in mat4 instanceModelMatrix; // SmokeTrailInstance::points
layout(location = 9) in vec4 instancePackedValues; // SmokeTrailInstance::alongAndDrop
layout(location = 10) in vec4 instanceColour; // SmokeTrailInstance::look
layout(location = 11) in vec4 instanceTeamColour; // SmokeTrailInstance::part

layout(location = 0) out vec3 worldPos;
layout(location = 1) out vec4 ribbon; // x = across, y = along, z = radius, w = depth
layout(location = 2) out vec4 look; // x = opacity, y = seed, z = kind (0 trail, 0.5 shadow, 1 glow), w = position within a round end
layout(location = 3) out vec4 acrossDirection; // w = share of the smoke that is torn away
layout(location = 4) out vec3 lightColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "../smoke_lights_common.glsl"
#include "../smoke_trail_vertex_common.glsl"

void main()
{
	gl_Position = smokeTrailVertex(vertex, instanceModelMatrix, instancePackedValues, instanceColour, instanceTeamColour);
	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
