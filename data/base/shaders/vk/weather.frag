#version 450

#include "weather.glsl"

layout(location = 0) in vec2 dropUv;
layout(location = 1) in float dropAlpha;
layout(location = 2) in vec3 dropColor;

layout(location = 0) out vec4 FragColor;

void main()
{
	float a;
	if (boxOrigin.w > 0.5)
	{
		a = 1.0 - smoothstep(0.35, 1.0, length(dropUv));
	}
	else
	{
		// Soft across, and fading from the head back to the tail
		a = (1.0 - smoothstep(0.3, 1.0, abs(dropUv.x))) * clamp(0.5 + 0.5 * dropUv.y, 0.0, 1.0);
	}
	a *= dropAlpha;
	FragColor = vec4(dropColor * a, a);
}
