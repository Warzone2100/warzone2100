// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay depth of field: the largest blur in each 8x8 block of the scene, as a share of the largest anywhere
// (r). For the reach pass, the middle of the block's luminance (g) and warmth (b), and the wider of their ranges (a),
// from the variation pass (dofVariation, with reachUv and reach.zw of it).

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

uniform highp sampler2D sceneDepth;
uniform sampler2D dofVariation;

in vec2 texCoords;
out vec4 FragColor;

#define MENU_DOF_HELPERS_ONLY 1
#include "menu_dof_shading.glsl"

void main()
{
	ivec2 first = ivec2(gl_FragCoord.xy) * 8;
	// (the last scene pixel in use)
	ivec2 last = ivec2(uvScaleClamp.zw / params.xy);
	float largest = 0.0;
	for (int y = 0; y < 8; ++y)
	{
		for (int x = 0; x < 8; ++x)
		{
			float z = menuViewDepth(texelFetch(sceneDepth, min(first + ivec2(x, y), last), 0).r);
			largest = max(largest, menuBlurSize(z));
		}
	}
	float share = min(largest * (1.0 + lens3.x), params.z) / params.z;
	// (the 4x4 of 2x2 pixels in this block: the least and most luminance, then warmth)
	ivec2 firstQuad = ivec2(gl_FragCoord.xy) * 4;
	ivec2 lastQuad = ivec2(reachUv.zw * reach.zw);
	vec4 bounds = vec4(1.0, 0.0, 1.0, 0.0);
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			vec4 quad = texelFetch(dofVariation, min(firstQuad + ivec2(x, y), lastQuad), 0);
			bounds = vec4(min(bounds.x, quad.r), max(bounds.y, quad.g), min(bounds.z, quad.b), max(bounds.w, quad.a));
		}
	}
	// (the middles to the nearest level: the reach pass allows for the half level that loses)
	vec2 middle = floor(vec2(bounds.x + bounds.y, bounds.z + bounds.w) * 0.5 * 255.0 + 0.5) / 255.0;
	// (warmth's range doubled, as it's stored at a quarter scale and luminance at half)
	float widest = max(bounds.y - bounds.x, (bounds.w - bounds.z) * 2.0);
	vec3 variation = vec3(middle, ceil(widest * 255.0) / 255.0);
	FragColor = vec4(ceil(share * 255.0) / 255.0, variation);
}
