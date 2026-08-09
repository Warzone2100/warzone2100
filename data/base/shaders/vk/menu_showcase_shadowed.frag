#version 450

// Design Bay (menu scene) model fragment shader, with the shadow map

#define MENU_SHADOWS 1

#include "menu_showcase_uniforms.glsl"

layout(set = 1, binding = 0) uniform sampler2D Texture;
layout(set = 1, binding = 1) uniform sampler2D TextureTcmask;
layout(set = 1, binding = 2) uniform sampler2D TextureNormal;
layout(set = 1, binding = 3) uniform sampler2D TextureSpecular;
layout(set = 1, binding = 4) uniform sampler2D shadowAtlas;
layout(set = 1, binding = 5) uniform sampler2D shadowDome;

layout(location = 0) in vec3 posWorld;
layout(location = 1) in vec3 posModel;
layout(location = 2) in vec3 normalWorld;
layout(location = 3) in vec2 texCoord;
layout(location = 4) in mat3 TangentSpaceMatrix;

layout(location = 0) out vec4 FragColor;

#include "menu_showcase_shading.glsl"

void main()
{
	bool discarded;
	vec4 c = menuShadeModel(discarded);
	if (flags2.y > 0.5)
	{
		c.rgb = menuSrgbToLinear(c.rgb);
	}
	FragColor = c;
	// Dropped by its coverage, not by a discard (through MoltenVK, Metal may still write discarded fragments)
	gl_SampleMask[0] = discarded ? 0 : -1;
}
