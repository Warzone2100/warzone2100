// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) textured sprites (the game's repair flash), additive

layout(std140) uniform cbuffer {
	mat4 ViewProj;
	vec4 params; // x = output linear
};

uniform sampler2D Texture;

#include "menu_common.glsl"

in vec2 uv;
in vec4 colour;
out vec4 FragColor;

void main()
{
	vec4 t = texture(Texture, uv);
	vec3 c = t.rgb * colour.rgb;
	if (params.x > 0.5)
	{
		c = menuSrgbToLinear(c);
	}
	// (additive: src * alpha + dst)
	FragColor = vec4(c, t.a * colour.a);
}
