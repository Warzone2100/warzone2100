// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Blends smoke and haze over the scene

// gfx_pipelines.h describes the members
layout(std140) uniform cbuffer {
	vec4 colorUvScaleClamp;
	vec4 depthUvScaleClamp;
	vec4 atmosphereSize;
	vec4 depthParams;
};

uniform sampler2D atmosphereTexture;
uniform sampler2D prepassDepth;

in vec2 texCoords;

out vec4 FragColor;

#include "view_position.glsl"
#include "atmosphere_apply_common.glsl"

void main()
{
	FragColor = atmosphereAt(texCoords);
}
