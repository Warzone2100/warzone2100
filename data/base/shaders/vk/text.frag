#version 450

// Text, cut and faded by the UI clip (rect_fade_common.glsl)

#include "rect_fade_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D tex;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 clipPosition;
layout(location = 0) out vec4 FragColor;

void main()
{
	// (premultiplied: the text blend mode takes the faded color as is)
	vec4 texColour = texture(tex, uv) * color.a;
	FragColor = texColour * color * uiClipFade(clipPosition);

	// gl_FragData[1] apparently fails to compile for some people, see #4584.
	// GL::SC(Error:High) : 0:12(2): error: array index must be < 1
	//gl_FragData[0] = texColour * color;
	//gl_FragData[1] = texColour;
}
