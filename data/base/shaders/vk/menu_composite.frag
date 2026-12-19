#version 450

// Design Bay (menu scene) composite into the swapchain: grade, vignette, grain and lens dirt

layout(std140, set = 0, binding = 0) uniform cbuffer {
	vec4 uvScaleClamp;     // of the scene
	vec4 glowUvScaleClamp; // of the glow (blur chain) level
	vec4 grade;            // x = contrast, y = saturation, z = split tone, w = exposure
	vec4 lens;             // x = vignette, y = grain, z = lens dirt, w = chromatic aberration (lateral)
	vec4 params;           // x = time, y = aspect, z = glow available, w = dim
	vec4 tint;             // rgb = a final color multiplier
	vec4 fx;               // x = scanlines (retro), y = glitch (horizontal tearing), z = anamorphic streaks, w = their threshold
	vec4 lensFxUv;         // the lens dirt and the streaks from their low resolution pass (x > 0: with it): uv scale and clamp
	vec4 fx2;              // x = halation
};

layout(set = 1, binding = 0) uniform sampler2D sceneColor;
layout(set = 1, binding = 1) uniform sampler2D glowTexture;
layout(set = 1, binding = 2) uniform sampler2D lensFxTexture;

#include "menu_common.glsl"

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

vec3 menuSampleScene(vec2 uv)
{
	return texture(sceneColor, clamp(uv * uvScaleClamp.xy, vec2(0.0), uvScaleClamp.zw)).rgb;
}

void main()
{
	vec2 uv = texCoords;
	// A glitch: a few horizontal bands tear sideways, flickering (the Nexus)
	if (fx.y > 0.0)
	{
		float band = floor(uv.y * 24.0 + floor(params.x * 13.0) * 7.0);
		float h = menuHash12(vec2(band, floor(params.x * 17.0)));
		uv.x += (h > 0.72) ? (h - 0.72) * 0.35 * fx.y * sign(h - 0.86) : 0.0;
	}
	vec2 centered = uv - 0.5;
	// The glow level (a 1/8 blur of what is bright): where light is, around here
	vec3 glow = vec3(0.0);
	if (params.z > 0.5)
	{
		glow = texture(glowTexture, clamp(uv * glowUvScaleClamp.xy, vec2(0.0), glowUvScaleClamp.zw)).rgb;
	}

	// Lateral chromatic aberration: a spectral spread along the radius, stronger towards the edges and around bright
	// light
	vec3 c;
	if (lens.w > 0.0)
	{
		float bright = smoothstep(0.2, 1.1, dot(glow, vec3(0.2126, 0.7152, 0.0722)));
		vec2 spread = centered * lens.w * (dot(centered, centered) * 5.0 * (1.0 + 2.0 * bright) + 0.6 * bright);
		vec3 a = menuSampleScene(uv - spread);
		vec3 b = menuSampleScene(uv - spread * 0.5);
		vec3 m = menuSampleScene(uv);
		vec3 d = menuSampleScene(uv + spread * 0.5);
		vec3 e = menuSampleScene(uv + spread);
		c = vec3(0.5 * (a.r + b.r), 0.25 * (b.g + d.g) + 0.5 * m.g, 0.5 * (d.b + e.b));
		// Light spilling just past bright edges takes a violet tint (purple fringing)
		vec3 spill = max(glow - max(m, vec3(0.05)) - vec3(0.12), vec3(0.0));
		c += vec3(0.42, 0.22, 1.0) * dot(spill, vec3(0.3333)) * 0.09;
	}
	else
	{
		c = menuSampleScene(uv);
	}

	// Halation: a warm glow around the brightest light
	if (params.z > 0.5 && fx2.x > 0.0)
	{
		// (mostly around the light, less on it: a warm fringe, not a tint)
		float glowLum = dot(glow, vec3(0.2126, 0.7152, 0.0722));
		float hot = glowLum * smoothstep(0.05, 0.4, glowLum) * (1.0 - 0.75 * smoothstep(0.2, 0.8, dot(c, vec3(0.2126, 0.7152, 0.0722))));
		c += vec3(1.0, 0.32, 0.12) * hot * fx2.x;
	}

	// The lens dirt and the streaks from their low resolution pass (r = the dirt / 2, g = the streaks' luminance / 4)
	vec2 lensFx = vec2(0.0);
	if (lensFxUv.x > 0.0)
	{
		lensFx = texture(lensFxTexture, clamp(uv * lensFxUv.xy, vec2(0.0), lensFxUv.zw)).rg * vec2(2.0, 4.0);
	}

	// Lens dirt
	if (params.z > 0.5 && lens.z > 0.0)
	{
		vec3 bright = max(glow - vec3(0.16), vec3(0.0));
		c += bright * lensFx.x * lens.z;
	}

	// Anamorphic streaks: very bright points smear sideways, blue-tinted
	if (params.z > 0.5 && fx.z > 0.0)
	{
		c += vec3(0.45, 0.62, 1.0) * lensFx.y * fx.z;
	}

	// Grade (display referred): exposure, saturation, a gentle S-curve, cool shadows and warm highlights
	c *= grade.w;
	float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
	c = mix(vec3(l), c, grade.y);
	vec3 cs = clamp(c, 0.0, 1.0);
	c = mix(c, cs * cs * (3.0 - 2.0 * cs), grade.x);
	c += mix(vec3(-0.010, 0.0, 0.018), vec3(0.020, 0.007, -0.016), smoothstep(0.08, 0.7, l)) * grade.z;

	// An occasion's color, and a retro look (scanlines)
	c *= tint.rgb;
	if (fx.x > 0.0)
	{
		c *= 1.0 - fx.x * 0.18 * step(0.5, fract(gl_FragCoord.y * 0.5));
	}

	// Vignette
	vec2 vc = centered * vec2(params.y, 1.0) / max(params.y, 1.0);
	c *= 1.0 - lens.x * smoothstep(0.18, 0.75, length(vc) * 1.2);
	c *= 1.0 - params.w;

	// Fine grain, mostly in the mid tones (it also breaks up banding)
	float grain = menuHash12(gl_FragCoord.xy + vec2(fract(params.x * 7.13) * 193.0, fract(params.x * 3.71) * 71.0)) - 0.5;
	c += grain * lens.y * (0.35 + 0.65 * (1.0 - abs(l * 2.0 - 1.0)));

	FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
