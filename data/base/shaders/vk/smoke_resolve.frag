#version 450

// Shades the smoke slices

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
};

layout(set = 1, binding = 0) uniform sampler2D smokeSlicesTexture;
layout(set = 1, binding = 1) uniform sampler2D smokeTintTexture;

layout(location = 0) in vec2 texCoords;

layout(location = 0) out vec4 FragColor;

#include "../smoke_common.glsl"
#include "../smoke_resolve_common.glsl"

void main()
{
	FragColor = smokeResolved(texCoords);
}
