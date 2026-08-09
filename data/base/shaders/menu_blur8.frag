// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay frosted glass: the scene down to an eighth of its size, the first of the blur chain's two steps.
// 6x6 bilinear taps two texels apart cover 12x12 texels with a tent, so neighboring pixels' blocks overlap.

layout(std140) uniform cbuffer {
	vec4 uvScaleClamp; // of the source
	vec4 params;       // xy = 1 / source size
};

uniform sampler2D sourceTexture;

in vec2 texCoords;
out vec4 FragColor;

void main()
{
	vec2 uv = texCoords * uvScaleClamp.xy;
	vec2 texel = params.xy;
	vec3 sum = vec3(0.0);
	for (int y = 0; y < 6; ++y)
	{
		float wy = 3.0 - abs(float(y) - 2.5) + 0.5;
		for (int x = 0; x < 6; ++x)
		{
			float wx = 3.0 - abs(float(x) - 2.5) + 0.5;
			vec2 o = vec2(float(x) * 2.0 - 5.0, float(y) * 2.0 - 5.0) * texel;
			sum += texture(sourceTexture, clamp(uv + o, 0.5 * texel, uvScaleClamp.zw)).rgb * (wx * wy);
		}
	}
	FragColor = vec4(sum * (1.0 / 144.0), 1.0);
}
