// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay depth of field, from the tiles pass: the largest blur within reach of each 8x8 block of the scene (r),
// and how much the scene's colors vary within reach (g).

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

uniform sampler2D dofTiles;

in vec2 texCoords;
out vec4 FragColor;

void main()
{
	ivec2 block = ivec2(gl_FragCoord.xy);
	// (the last block in use)
	ivec2 last = ivec2(reachUv.zw * reach.zw);
	// (scene pixels: the largest blur, at the aperture's corners, and a pixel's margin)
	float distance = params.z * mix(1.0, 1.1547005, lens2.z) + 1.0;
	int blocks = min(int(ceil(distance / 8.0)), 4);
	float largest = 0.0;
	vec2 least = vec2(1.0);
	vec2 most = vec2(0.0);
	float widest = 0.0;
	for (int y = -4; y <= 4; ++y)
	{
		if (y < -blocks || y > blocks)
		{
			continue;
		}
		for (int x = -4; x <= 4; ++x)
		{
			if (x < -blocks || x > blocks)
			{
				continue;
			}
			vec4 tile = texelFetch(dofTiles, clamp(block + ivec2(x, y), ivec2(0), last), 0);
			largest = max(largest, tile.r);
			least = min(least, tile.gb);
			most = max(most, tile.gb);
			widest = max(widest, tile.a);
		}
	}
	// (warmth's spread doubled, as in the tiles pass, and two levels for the middles' rounding)
	vec2 apart = most - least;
	FragColor = vec4(largest, max(apart.x, apart.y * 2.0) + widest + 2.0 / 255.0, 0.0, 1.0);
}
