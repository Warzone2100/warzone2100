// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Smoke puffs for their lit color

#include "wz_shader_constants.glsl"

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
#include "smoke_light_grid.glsl"
};

uniform sampler2D lightmap_tex;

in vec2 vertex; // corner (-1 to 1)
in vec4 instancePackedValues; // SmokePuffInstance::positionRadius
in vec4 instanceColour; // SmokePuffInstance::look
in vec4 instanceTeamColour; // SmokePuffInstance::seed

out vec3 puff; // xy = corner, z = thickness
out vec3 litColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "smoke_common.glsl"
#include "smoke_lights_common.glsl"
#include "smoke_puff_vertex_common.glsl"

void main()
{
	gl_Position = smokePuffCorner(instancePackedValues, vertex);
	puff = vec3(vertex, smokePuffThickness(instanceColour.a, gl_Position.w, instancePackedValues.w));

	// Sample the light at 4 points inside the puff, and interpolate between them
	vec3 lit = instancePackedValues.xyz + (cameraRight.xyz * vertex.x + cameraUp.xyz * vertex.y) * (instancePackedValues.w * 0.5);
	vec3 albedo = cameraUp.w > 0.5 ? wzSrgbToLinear(instanceColour.rgb) : instanceColour.rgb;
	litColor = albedo * (smokeMeanSkyLight() + smokePointLightAt(lightmap_tex, lit, cameraUp.w > 0.5));
}
