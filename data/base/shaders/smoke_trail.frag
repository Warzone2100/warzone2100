// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Smoke trails, their shadows, and the glow around projectiles

#include "wz_shader_constants.glsl"

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
#include "smoke_light_grid.glsl"
};

uniform sampler2D prepassDepth;
uniform sampler2D smokeNoiseTexture;
uniform sampler2D smokeSlicesTexture;

in vec3 worldPos;
in vec4 ribbon; // x = across, y = along, z = radius, w = depth
in vec4 look; // x = opacity, y = seed, z = kind (0 trail, 0.5 shadow, 1 glow), w = position within a round end
in vec4 acrossDirection; // w = share of the smoke that is torn away
in vec3 lightColor;

out vec4 FragColor;

#include "view_position.glsl"
#include "srgb.glsl"
#include "smoke_common.glsl"
#include "smoke_trail_common.glsl"

void main()
{
	FragColor = smokeTrailColor(gl_FragCoord.xy);
}
