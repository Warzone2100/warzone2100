// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Frosted glass panel: the blurred Design Bay behind a menu panel

layout(std140) uniform cbuffer {
	mat4 transformationMatrix;
	vec4 uvScaleClamp;  // of the blurred backdrop
	vec4 drawable;      // xy = 1 / drawable size, z = blur visibility, w = corner radius (px)
	vec4 tint;          // rgb, a = tint amount
	vec4 rect;          // the panel rect in drawable pixels (x0, y0, x1, y1), for the rim highlight
	vec4 shape;         // corner shape (ui_shape.glsl): x = mode, y = soften (px), w = 1 to cut the panel to it
	vec4 corners;       // per corner (top left, top right, bottom left, bottom right), px
};

uniform sampler2D sourceTexture;

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec2 localUv;
out vec4 FragColor;
#else
varying vec2 localUv;
#define FragColor gl_FragColor
#endif

#include "menu_frosted_shading.glsl"

void main()
{
	FragColor = menuFrosted();
}
