// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) depth of field (see menu_dof_shading.glsl)

layout(std140) uniform cbuffer {
	vec4 uvScaleClamp; // of the scene color / depth
	vec4 params;       // xy = 1 / scene size, z = max blur radius (texels), w = taps
	vec4 lens;         // x = near plane, y = far plane, z = focus distance, w = in-focus half range
	vec4 lens2;        // x = blur per unit of defocus (texels), y = foreground blur scale, z = hexagonal aperture (0..1), w = highlight weight
	vec4 lens3;        // x = axial chromatic aberration (how much more one color blurs than the others), y = mode
	                   // (1 the half resolution pass, 2 the full resolution pass after it),
	                   // zw = (mode 2) where the blur is wholly the half resolution's, and where it starts to be (texels)
	vec4 halfUv;       // (mode 2) of the half resolution pass's output
	vec4 reachUv;      // of the largest blur within reach (in the reach pass: of the largest blur in each block)
	vec4 reach;        // zw = the size of the largest blur within reach (texels), xy unused
};

uniform sampler2D sceneColor;
uniform highp sampler2D sceneDepth;
uniform sampler2D dofHalf;
uniform sampler2D dofReach;

in vec2 texCoords;
out vec4 FragColor;

#include "menu_dof_shading.glsl"

void main()
{
	FragColor = menuDof();
}
