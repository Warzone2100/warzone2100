// Design Bay detail, from the scene's depth: the contact shading and creases, and the beam's haze added

#include "menu_detail_common.glsl"

// The four nearest pixels of a half resolution pass around a pixel at view depth z: the first's cell and the four's
// weights, bilinear and by how near each one's depth is to z (so the unit doesn't take the wall's)
vec4 menuDetailHalfWeights(vec2 tc, float z, out vec2 i0)
{
	vec2 px = params.xy / uvScaleClamp.xy;
	vec2 hp = tc / px * 0.5 - 0.5;
	i0 = floor(hp);
	vec2 fr = hp - i0;
	vec4 w;
	for (int k = 0; k < 4; ++k)
	{
		vec2 o = vec2(mod(float(k), 2.0), floor(float(k) * 0.5));
		vec2 b = mix(vec2(1.0) - fr, fr, o);
		float zr = menuDetailDepth(((i0 + o) * 2.0 + 0.5) * px);
		w[k] = b.x * b.y * (exp(-50.0 * abs(zr - z) / max(z, 1.0)) + 1e-4);
	}
	return w / max(w.x + w.y + w.z + w.w, 1e-8);
}

vec4 menuDetailHalfSample(sampler2D tex, vec4 uv, vec2 i0, vec4 w)
{
	vec2 px = params.xy / uvScaleClamp.xy;
	vec4 sum = vec4(0.0);
	for (int k = 0; k < 4; ++k)
	{
		vec2 o = vec2(mod(float(k), 2.0), floor(float(k) * 0.5));
		sum += texture(tex, min((i0 + o + 0.5) * 2.0 * px * uv.xy, uv.zw)) * w[k];
	}
	return sum;
}

// The key light beam's haze at this pixel (view depth z), upsampled from its half resolution pass
vec3 menuDetailHaze(vec2 tc, float z)
{
	vec2 i0;
	vec4 w = menuDetailHalfWeights(tc, z, i0);
	return menuDetailHalfSample(hazeColor, hazeUv, i0, w).rgb;
}

vec4 menuDetailWithHaze(vec4 c)
{
	if (haze.x < 0.5)
	{
		return c;
	}
	// (outside the beam - most of the screen - its four nearest pixels hold none: their bilinear blend is 0)
	vec3 nearHaze = texture(hazeColor, min(texCoords * hazeUv.xy, hazeUv.zw)).rgb;
	if (dot(nearHaze, vec3(1.0)) <= 0.0)
	{
		return c;
	}
	// Added in display space (as the background and the models lit), vignetted and dimmed as the background was
	vec2 vc = texCoords - 0.5;
	vec3 h = menuDetailHaze(texCoords, menuDetailDepth(texCoords)) * max(1.0 - haze.z * dot(vc, vc) * 2.2, 0.0) * haze.w;
	vec3 color = (haze.y > 0.5) ? menuSrgbToLinear(menuLinearToSrgb(c.rgb) + h) : c.rgb + h;
	return vec4(color, c.a);
}

vec4 menuDetailShade()
{
	vec2 tc = texCoords;
	vec3 color = texture(sceneColor, menuDetailUv(tc)).rgb;
	float raw = texture(sceneDepth, menuDetailUv(tc)).r;
	if (raw >= 1.0)
	{
		// (nothing drawn here)
		return vec4(color, 1.0);
	}
	vec2 px = params.xy / uvScaleClamp.xy;    // one pixel, in texCoords
	float z = menuDetailDepth(tc);

	float shade = 1.0;

	// Contact shading: from its half resolution pass (upsampled by depth)
	if (lens.w > 0.0)
	{
		vec2 i0;
		vec4 w = menuDetailHalfWeights(tc, z, i0);
		// (detail.z: in the haze's alpha, from its pass)
		vec4 halfRes = menuDetailHalfSample(contactShade, contactUv, i0, w);
		float obscurance = (detail.z > 0.5) ? halfRes.a : halfRes.r;
		shade *= 1.0 - lens.w * obscurance;
	}

	// Creases: where the surface curves away (1 / depth is less here than across its neighbors) the fold is shaded,
	// but not across an edge between surfaces
	if (detail.x > 0.0)
	{
		float stepPx = max(1.0, floor(1.5 * params.w + 0.5));
		float w = 1.0 / z;
		float wl = 1.0 / menuDetailDepth(tc - vec2(px.x, 0.0) * stepPx);
		float wr = 1.0 / menuDetailDepth(tc + vec2(px.x, 0.0) * stepPx);
		float wd = 1.0 / menuDetailDepth(tc - vec2(0.0, px.y) * stepPx);
		float wu = 1.0 / menuDetailDepth(tc + vec2(0.0, px.y) * stepPx);
		// (as a change of view-space slope: pixels per unit of slope / (stepPx pixels) / w)
		float toSlope = params.z / (stepPx * w);
		float kx = (w - 0.5 * (wl + wr)) * toSlope;
		float ky = (w - 0.5 * (wd + wu)) * toSlope;
		float jumpX = max(abs(wl - w), abs(wr - w)) / (w * stepPx);
		float jumpY = max(abs(wd - w), abs(wu - w)) / (w * stepPx);
		float validX = 1.0 - smoothstep(0.003, 0.006, jumpX);
		float validY = 1.0 - smoothstep(0.003, 0.006, jumpY);
		float k = kx * validX + ky * validY;      // > 0: convex (a ridge), < 0: concave (a crease)
		shade *= 1.0 - detail.x * smoothstep(0.1, 0.6, -k);
	}

	return vec4(color * shade, 1.0);
}

vec4 menuDetail()
{
	return menuDetailWithHaze(menuDetailShade());
}
