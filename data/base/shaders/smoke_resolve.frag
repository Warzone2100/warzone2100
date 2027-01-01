// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Shades the smoke slices and the haze

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
};

uniform sampler2D prepassDepth;
uniform sampler2D smokeNoiseTexture;
uniform sampler2D smokeSlicesTexture;
uniform sampler2D smokeTintTexture;
uniform sampler2D groundAirTexture;
uniform sampler2D windTexture;
uniform sampler2D hazeLightTexture;

in vec2 texCoords;

out vec4 FragColor;

#include "srgb.glsl"
#include "smoke_common.glsl"
#include "smoke_resolve_common.glsl"

void main()
{
	FragColor = smokeResolved(texCoords);
}
