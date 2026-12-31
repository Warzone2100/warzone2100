// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene): the key light beam's haze at half resolution (see menu_haze_shading.glsl)

// (textureGather, for the key shadow's filter: see menu_lighting.glsl)
#if !defined(GL_ES) && defined(GL_ARB_texture_gather)
#extension GL_ARB_texture_gather : enable
#endif

#define MENU_SHADOWS 1
#define MENU_NDC_Y_SIGN 1.0

// (and the contact shading's: the detail pass's constants)
#define MENU_BACKGROUND_UNIFORMS_EXTRA vec4 contactScaleClamp; vec4 contactParams; vec4 contactLens; vec4 contactProj;
#include "menu_background_uniforms.glsl"

uniform sampler2D shadowAtlas;
uniform highp sampler2D sceneDepth;
uniform sampler2D hazeNoise;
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

#include "menu_haze_shading.glsl"

// The contact shading too, into alpha (as menu_contact.frag)
#define uvScaleClamp contactScaleClamp
#define params contactParams
#define lens contactLens
#define proj contactProj
#include "menu_detail_common.glsl"
#undef uvScaleClamp
#undef params
#undef lens
#undef proj

void main()
{
	vec4 color = menuHaze();
	// (the obscurance of the top left of the four full resolution pixels this one covers)
	vec2 px = contactParams.xy / contactScaleClamp.xy;
	vec2 tc = texCoords - 0.5 * px;
	float z = menuDetailDepth(tc);
	float obscurance = 0.0;
	if (texture(sceneDepth, menuDetailUv(tc)).r < 1.0)
	{
		vec3 p = menuDetailPosition(tc, z);
		obscurance = menuDetailObscurance(tc, px, z, p, menuDetailNormal(tc, px, z, p), gl_FragCoord.xy);
	}
	color.a = obscurance;
	FragColor = color;
}
