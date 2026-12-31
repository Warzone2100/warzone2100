// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Lights the haze from point lights

#include "wz_shader_constants.glsl"

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
#include "smoke_light_grid.glsl"
};

uniform sampler2D groundAirTexture;
uniform sampler2D lightmap_tex;

out vec4 FragColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "smoke_common.glsl"
#include "smoke_lights_common.glsl"
#include "smoke_haze_light_common.glsl"

void main()
{
	FragColor = vec4(hazeLightAt(gl_FragCoord.xy), 1.0);
}
