#version 450

// Design Bay (menu scene) background, with the shadow map

#define MENU_SHADOWS 1
// The fullscreen triangle runs top-down in Vulkan clip space
#define MENU_NDC_Y_SIGN -1.0

#include "menu_background_uniforms.glsl"

layout(set = 1, binding = 0) uniform sampler2D shadowAtlas;
layout(set = 1, binding = 1) uniform sampler2D floorShadow;
layout(set = 1, binding = 2) uniform sampler2D shadowDome;

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

#include "menu_background_shading.glsl"

void main()
{
	float depth;
	vec4 c = menuShadeBackground(depth);
	if (params2.z > 0.5)
	{
		c.rgb = menuSrgbToLinear(c.rgb);
	}
	// Blended over the floor reflection (drawn first): src * a + reflection * (1 - a) = floor + reflection * (1 - a)
	c.rgb /= max(c.a, 0.05);
	FragColor = c;
	gl_FragDepth = depth;
}
