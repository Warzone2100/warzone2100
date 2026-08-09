#version 450

// Design Bay (menu scene) textured sprites (the game's repair flash), additive

layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 ViewProj;
	vec4 params; // x = output linear
};

layout(set = 1, binding = 0) uniform sampler2D Texture;

#include "menu_common.glsl"

layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 colour;
layout(location = 0) out vec4 FragColor;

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
