#version 450

// texturedrect.frag, cut and faded by the UI clip (rect_fade_common.glsl)

#include "rect_fade_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D tex;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 clipPosition;

layout(location = 0) out vec4 FragColor;

void main()
{
	FragColor = texture(tex, uv) * color;
	FragColor.a *= uiClipFade(clipPosition);
}
