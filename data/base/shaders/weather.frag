// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

#include "weather.glsl"

in vec2 dropUv;
in float dropAlpha;
in vec3 dropColor;

out vec4 FragColor;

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
