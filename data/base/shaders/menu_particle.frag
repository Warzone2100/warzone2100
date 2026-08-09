// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) particles

layout(std140) uniform cbuffer {
	mat4 ViewProj;
	vec4 params; // x = output linear, y = 1: alpha blended (smoke), else additive
};

#include "menu_common.glsl"

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec2 uv;
in vec4 colour;
out vec4 FragColor;
#else
varying vec2 uv;
varying vec4 colour;
#define FragColor gl_FragColor
#endif

void main()
{
	float a;
	if (params.z > 1.5)
	{
		// A disc (a moon): crisp edge, a little darker at the limb
		float d = length(uv * 2.0 - 1.0);
		a = 1.0 - smoothstep(0.96, 1.0, d);
		a *= mix(1.0, 0.82, d * d);
	}
	else if (params.z > 0.5)
	{
		// A scrap of paper (confetti, a petal): a hard-edged rectangle
		a = 1.0;
	}
	else
	{
		float d = length(uv * 2.0 - 1.0);
		a = (1.0 - smoothstep(0.0, 1.0, d));
		a *= a;
	}
	if (params.y > 0.5)
	{
		// Smoke: colour.a is the opacity
		vec3 s = (params.x > 0.5) ? menuSrgbToLinear(colour.rgb) : colour.rgb;
		FragColor = vec4(s, a * colour.a);
		return;
	}
	vec3 c = colour.rgb * a * colour.a;
	if (params.x > 0.5)
	{
		c = menuSrgbToLinear(c);
	}
	FragColor = vec4(c, 1.0);
}
