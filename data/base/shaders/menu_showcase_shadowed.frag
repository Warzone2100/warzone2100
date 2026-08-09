// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) model fragment shader, with the shadow map

// (textureGather, for the key shadow's filter: see menu_lighting.glsl)
#if !defined(GL_ES) && defined(GL_ARB_texture_gather)
#extension GL_ARB_texture_gather : enable
#endif

#define MENU_SHADOWS 1

#include "menu_showcase_uniforms.glsl"

uniform sampler2D Texture;
uniform sampler2D TextureTcmask;
uniform sampler2D TextureNormal;
uniform sampler2D TextureSpecular;
uniform sampler2D shadowAtlas;
uniform sampler2D shadowDome;

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
#define NEWGL
#endif

#ifdef NEWGL
in vec3 posWorld;
in vec3 posModel;
in vec3 normalWorld;
in vec2 texCoord;
in mat3 TangentSpaceMatrix;
out vec4 FragColor;
#else
varying vec3 posWorld;
varying vec3 posModel;
varying vec3 normalWorld;
varying vec2 texCoord;
varying mat3 TangentSpaceMatrix;
#define FragColor gl_FragColor
#endif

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
	if (discarded)
	{
		discard;
	}
}
