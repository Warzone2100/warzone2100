#version 450

// Design Bay (menu scene): the floor's shadows at half resolution (see menu_floor_shadow_shading.glsl)

#define MENU_SHADOWS 1
// The fullscreen triangle runs top-down in Vulkan clip space
#define MENU_NDC_Y_SIGN -1.0

#include "menu_background_uniforms.glsl"

layout(set = 1, binding = 0) uniform sampler2D shadowAtlas;
layout(set = 1, binding = 1) uniform sampler2D shadowDome;

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

#include "menu_floor_shadow_shading.glsl"

void main()
{
	FragColor = menuFloorShadow();
}
