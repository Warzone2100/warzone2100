// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Smoke trails, their shadows, and the glow around projectiles

#include "wz_shader_constants.glsl"

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
#include "smoke_light_grid.glsl"
};

uniform sampler2D lightmap_tex;

in vec2 vertex; // x = row along the piece, y = side (-1 or 1)
in mat4 instanceModelMatrix; // SmokeTrailInstance::points
in vec4 instancePackedValues; // SmokeTrailInstance::alongAndDrop
in vec4 instanceColour; // SmokeTrailInstance::look
in vec4 instanceTeamColour; // SmokeTrailInstance::part

out vec3 worldPos;
out vec4 ribbon; // x = across, y = along, z = radius, w = depth
out vec4 look; // x = opacity, y = seed, z = kind (0 trail, 0.5 shadow, 1 glow), w = position within a round end
out vec4 acrossDirection; // w = share of the smoke that is torn away
out vec3 lightColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "smoke_lights_common.glsl"
#include "smoke_trail_vertex_common.glsl"

void main()
{
	gl_Position = smokeTrailVertex(vertex, instanceModelMatrix, instancePackedValues, instanceColour, instanceTeamColour);
}
