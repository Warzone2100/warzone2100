// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay contact shading at half resolution, for the detail pass to upsample (with its constants)

#define MENU_NDC_Y_SIGN 1.0

layout(std140) uniform cbuffer {
	vec4 uvScaleClamp; // of the scene color / depth
	vec4 params;       // xy = 1 / scene size, z = pixels per unit of view-space slope (focal length, pixels), w = resolution scale
	vec4 lens;         // x = near plane, y = far plane, z = contact shading radius (world), w = its strength
	vec4 proj;         // the projection: x = [0][0], y = [1][1], z = [2][0], w = [2][1]
	vec4 detail;       // x = crease strength, z = 1: the contact shading is in the haze's alpha
	vec4 haze;         // the beam's haze from its half resolution pass: x = 1 to add it, y = 1: the output is linear, z = vignette, w = scale
	vec4 hazeUv;       // of the haze
	vec4 contactUv;    // the contact shading from its half resolution pass: uv scale and clamp
};

uniform highp sampler2D sceneDepth;

in vec2 texCoords;
out vec4 FragColor;

#include "menu_detail_common.glsl"

void main()
{
	// (uvScaleClamp and params are the scene depth's, px is one full resolution pixel in texCoords)
	vec2 px = params.xy / uvScaleClamp.xy;
	vec2 tc = texCoords - 0.5 * px;
	float z = menuDetailDepth(tc);
	float obscurance = 0.0;
	if (texture(sceneDepth, menuDetailUv(tc)).r < 1.0)
	{
		vec3 p = menuDetailPosition(tc, z);
		obscurance = menuDetailObscurance(tc, px, z, p, menuDetailNormal(tc, px, z, p), gl_FragCoord.xy);
	}
	FragColor = vec4(obscurance, 0.0, 0.0, 1.0);
}
