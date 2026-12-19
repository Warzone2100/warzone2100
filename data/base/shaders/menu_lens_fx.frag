// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay lens effects at a quarter of the resolution, for the composite (with its constants): the lens dirt
// (r, / 2) and the anamorphic streaks' luminance (g, / 4)

layout(std140) uniform cbuffer {
	vec4 uvScaleClamp;     // of the scene
	vec4 glowUvScaleClamp; // of the glow (blur chain) level
	vec4 grade;            // x = contrast, y = saturation, z = split tone, w = exposure
	vec4 lens;             // x = vignette, y = grain, z = lens dirt, w = chromatic aberration (lateral)
	vec4 params;           // x = time, y = aspect, z = glow available, w = dim
	vec4 tint;             // rgb = a final color multiplier
	vec4 fx;               // x = scanlines (retro), y = glitch (horizontal tearing), z = anamorphic streaks, w = their threshold
	vec4 lensFxUv;         // the lens dirt and the streaks from their low resolution pass (x > 0: with it): uv scale and clamp
};

uniform sampler2D glowTexture;

#include "menu_common.glsl"

in vec2 texCoords;
out vec4 FragColor;

#include "menu_lens.glsl"

void main()
{
	vec2 uv = texCoords;
	float dirt = (lens.z > 0.0) ? menuLensDirt(vec2(uv.x * params.y, uv.y)) : 0.0;
	float streak = (fx.z > 0.0) ? menuStreakLuma(uv) : 0.0;
	FragColor = vec4(clamp(dirt * 0.5, 0.0, 1.0), clamp(streak * 0.25, 0.0, 1.0), 0.0, 1.0);
}
