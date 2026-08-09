// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay depth of field: the least and most luminance (r, g) and warmth (b, a) in each 2x2 pixels, for the
// tiles pass. At half resolution, so neighboring pixels read neighboring texels.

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

in vec2 texCoords;
out vec4 FragColor;

void main()
{
	ivec2 first = ivec2(gl_FragCoord.xy) * 2;
	// (the last scene pixel in use)
	ivec2 last = ivec2(uvScaleClamp.zw / params.xy);
	// (luminance and warmth, encoded as stored)
	vec2 least = vec2(1.0);
	vec2 most = vec2(0.0);
	for (int i = 0; i < 4; ++i)
	{
		vec3 shown = sqrt(clamp(texelFetch(sceneColor, min(first + ivec2(i & 1, i >> 1), last), 0).rgb, vec3(0.0), vec3(4.0)));
		vec2 measure = vec2(dot(shown, vec3(0.2126, 0.7152, 0.0722)) * 0.5, (shown.r - shown.b) * 0.25 + 0.5);
		least = min(least, measure);
		most = max(most, measure);
	}
	FragColor = vec4(floor(least.x * 255.0), ceil(most.x * 255.0), floor(least.y * 255.0), ceil(most.y * 255.0)) / 255.0;
}
