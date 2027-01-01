#version 450

// Shades the smoke slices and the haze

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
};

layout(set = 1, binding = 0) uniform sampler2D prepassDepth;
layout(set = 1, binding = 1) uniform sampler2D smokeNoiseTexture;
layout(set = 1, binding = 2) uniform sampler2D smokeSlicesTexture;
layout(set = 1, binding = 3) uniform sampler2D smokeTintTexture;
layout(set = 1, binding = 4) uniform sampler2D groundAirTexture;
layout(set = 1, binding = 5) uniform sampler2D windTexture;
layout(set = 1, binding = 6) uniform sampler2D hazeLightTexture;

layout(location = 0) in vec2 texCoords;

layout(location = 0) out vec4 FragColor;

#include "srgb.glsl"
#include "../smoke_common.glsl"
#include "../smoke_resolve_common.glsl"

void main()
{
	FragColor = smokeResolved(texCoords);
}
