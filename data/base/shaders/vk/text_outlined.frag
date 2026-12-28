#version 450

// Looks like text.frag drawn nine times in the outline's color, one point apart, and then once on top

#define WZ_TEXT_OUTLINE
#include "rect_fade_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D tex;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 clipPosition;
layout(location = 0) out vec4 FragColor;

#define TEX(uv) texture(tex, uv)
#define OUTCOLOR FragColor

// `tolerance` keeps rounding errors from deciding whether a pixel right on the edge is inside
vec4 textLayer(vec2 position, vec2 tolerance, vec4 layerColor, float fade)
{
	vec2 inside = step(-tolerance, position) * step(position, vec2(1.0) - tolerance);
	return TEX(position) * inside.x * inside.y * layerColor.a * layerColor * fade;
}

void main()
{
	vec2 point = -tuv_offset; // the rectangle has a margin of one point
	vec2 tolerance = 0.01 * point;
	float fade = uiClipFade(clipPosition);
	vec4 result = vec4(0.0);
	for (int x = -1; x <= 1; x++)
	{
		for (int y = -1; y <= 1; y++)
		{
			vec4 layer = textLayer(uv - vec2(float(x), float(y)) * point, tolerance, outlineColor, fade);
			result = layer + result * (1.0 - layer.a);
		}
	}
	vec4 layer = textLayer(uv, tolerance, color, fade);
	OUTCOLOR = layer + result * (1.0 - layer.a);
}
