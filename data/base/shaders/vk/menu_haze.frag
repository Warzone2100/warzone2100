#version 450

// Design Bay (menu scene): the key light beam's haze at half resolution (see menu_haze_shading.glsl)

#define MENU_SHADOWS 1
// The fullscreen triangle runs top-down in Vulkan clip space
#define MENU_NDC_Y_SIGN -1.0

// (and the contact shading's: the detail pass's constants)
#define MENU_BACKGROUND_UNIFORMS_EXTRA vec4 contactScaleClamp; vec4 contactParams; vec4 contactLens; vec4 contactProj;
#include "menu_background_uniforms.glsl"

layout(set = 1, binding = 0) uniform sampler2D shadowAtlas;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D hazeNoise;
layout(set = 1, binding = 3) uniform sampler2D shadowDome;

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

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
