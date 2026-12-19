// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) background, with the shadow map and the glossy floor (which samples the reflection)

// (textureGather, for the key shadow's filter: see menu_lighting.glsl)
#if !defined(GL_ES) && defined(GL_ARB_texture_gather)
#extension GL_ARB_texture_gather : enable
#endif

#define MENU_SHADOWS 1
#define MENU_GLOSSY 1
#define MENU_NDC_Y_SIGN 1.0

#include "menu_background_uniforms.glsl"

uniform sampler2D shadowAtlas;
uniform sampler2D reflection;
uniform sampler2D reflectionBlur;
uniform sampler2D floorShadow;
uniform sampler2D shadowDome;

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
#define NEWGL
#endif

#ifdef NEWGL
in vec2 texCoords;
out vec4 FragColor;
#else
varying vec2 texCoords;
#define FragColor gl_FragColor
#endif

#include "menu_background_shading.glsl"

void main()
{
	float depth;
	vec4 c = menuShadeBackground(depth);
	if (params2.z > 0.5)
	{
		c.rgb = menuSrgbToLinear(c.rgb);
	}
	// The reflection where the floor lets it through (as the floor blended over the mirror, without the glossy floor)
	FragColor = vec4(c.rgb + menuGlossyReflection * (1.0 - c.a), 1.0);
	gl_FragDepth = depth;
}
