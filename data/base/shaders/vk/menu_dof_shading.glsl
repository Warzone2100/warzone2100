// Design Bay depth of field: the tank in focus, the bay and the room behind it soft. lens3.y is the mode:
// - 1, the half resolution pass: each pixel gathers the blur of the four scene pixels it covers (as the farthest).
// - 2, the full resolution pass: the half resolution blur, upsampled. It gathers itself only in or near focus,
//   and where in focus, only if something blurred in front reaches it.

// Linear view depth from the depth buffer (the menu camera: a perspective mirrored on z, depth 0..1)
float menuViewDepth(float d)
{
	float n = lens.x;
	float f = lens.y;
	float ndc = d * 2.0 - 1.0;
	return 2.0 * f * n / ((f + n) - ndc * (f - n));
}

// Blur radius (texels): zero across the tank, growing with the distance from the focus
float menuBlurSize(float z)
{
	float defocus = max(abs(z - lens.z) - lens.w, 0.0) / max(z, 1.0);
	float scale = (z < lens.z) ? lens2.y : 1.0;
	return min(defocus * lens2.x * scale, params.z);
}

#ifndef MENU_DOF_HELPERS_ONLY

float menuBlurSizeAt(vec2 uv)
{
	return menuBlurSize(menuViewDepth(texture(sceneDepth, uv).r));
}

// x: the largest blur that can reach a pixel (texels, with the axial chromatic aberration's spread)
// y: how much the scene's colors vary within reach (from the reach pass)
vec2 menuDofWithinReach(vec2 uv)
{
	ivec2 block = min(ivec2(uv / params.xy * 0.125), ivec2(reachUv.zw * reach.zw));
	vec2 within = texelFetch(dofReach, block, 0).rg;
	return vec2(within.x * params.z, within.y);
}

// The largest blur that can reach a pixel (texels)
float menuDofReach(vec2 uv)
{
	return menuDofWithinReach(uv).x;
}

// The blur at uv (scene texture coordinates) of a pixel of this color, depth and blur radius
vec3 menuDofGather(vec2 uv, vec3 color, float centerDepth, float centerSize)
{
	// Axial chromatic aberration: in front of the focus red and blue blur a little more, and behind it green does
	vec3 frontScale = vec3(1.0 + lens3.x, 1.0, 1.0 + lens3.x);
	vec3 backScale = vec3(1.0, 1.0 + lens3.x, 1.0);
	float tot = 1.0;
	int taps = int(params.w);
	float maxRadius = params.z;
	// A tap counts only where a sample's blur reaches it, so the spiral stops at the largest blur that can reach here
	vec2 within = menuDofWithinReach(uv);
	float limit = within.x + 0.5;
	// Where the colors within reach vary little, a third of the taps over the same disc average it as well
	if (within.y < 0.045)
	{
		taps = max(taps / 3, 2);
	}
	int used = 1;
	// Scatter-as-gather on a golden angle spiral (after Dennis Gustafsson). A sample counts when its own blur reaches
	// this pixel, so nearer, in-focus pixels aren't smeared by the background.
	for (int i = 1; i < 96; ++i)
	{
		if (i >= taps)
		{
			break;
		}
		float fi = float(i);
		float radius = maxRadius * sqrt(fi / float(taps));
		if (radius >= limit)
		{
			break;
		}
		used = i + 1;
		float ang = fi * 2.39996323;
		// A hexagonal aperture: the disc of taps squeezed into a hexagon (bright out-of-focus points become hexagons)
		float sector = mod(ang + 0.2618, 1.0471976) - 0.5235988;
		float place = radius * mix(1.0, 0.8660254 / cos(sector), lens2.z);
		vec2 tc = clamp(uv + vec2(cos(ang), sin(ang)) * params.xy * place, vec2(0.0), uvScaleClamp.zw);
		vec3 sampleColor = texture(sceneColor, tc).rgb;
		float sampleDepth = menuViewDepth(texture(sceneDepth, tc).r);
		float sampleSize = menuBlurSize(sampleDepth);
		if (sampleDepth > centerDepth)
		{
			sampleSize = clamp(sampleSize, 0.0, centerSize * 2.0);
		}
		vec3 sizes = min(sampleSize * ((sampleDepth < lens.z) ? frontScale : backScale), vec3(maxRadius));
		vec3 m = smoothstep(vec3(radius - 0.5), vec3(radius + 0.5), sizes);
		// (bright, blurred points weigh more: their bokeh shows)
		float weight = 1.0 + lens2.w * m.g * smoothstep(0.6, 1.4, dot(sampleColor, vec3(0.2126, 0.7152, 0.0722)));
		color += mix(color / tot, sampleColor, m) * weight;
		tot += weight;
	}
	color /= tot;
	return color;
}

// Whether anything nearer than this pixel is blurred enough to reach it (probed on two rings of eight)
bool menuDofForegroundReaches(vec2 uv, float centerDepth)
{
	float maxRadius = params.z;
	// (with the axial chromatic aberration, the widest color's blur)
	float spread = 1.0 + lens3.x;
	for (int ring = 1; ring <= 2; ++ring)
	{
		float dist = maxRadius * 0.5 * float(ring);
		for (int i = 0; i < 8; ++i)
		{
			float ang = float(i) * 0.7853982 + float(ring) * 0.3926991;
			vec2 tc = clamp(uv + vec2(cos(ang), sin(ang)) * params.xy * dist, vec2(0.0), uvScaleClamp.zw);
			float sampleDepth = menuViewDepth(texture(sceneDepth, tc).r);
			if (sampleDepth < centerDepth && menuBlurSize(sampleDepth) * spread >= dist * 0.5)
			{
				return true;
			}
		}
	}
	return false;
}

vec4 menuDof()
{
	vec2 uv = texCoords * uvScaleClamp.xy;
	int mode = int(lens3.y + 0.5);
	if (mode == 1)
	{
		// Half resolution: of the four scene pixels under this one, the farthest (its color and depth)
		vec2 h = params.xy * 0.5;
		vec2 best = uv + vec2(-h.x, -h.y);
		float bestRaw = texture(sceneDepth, best).r;
		vec2 offsets[3] = vec2[3](vec2(h.x, -h.y), vec2(-h.x, h.y), vec2(h.x, h.y));
		for (int i = 0; i < 3; ++i)
		{
			vec2 p = min(uv + offsets[i], uvScaleClamp.zw);
			float raw = texture(sceneDepth, p).r;
			if (raw > bestRaw)
			{
				bestRaw = raw;
				best = p;
			}
		}
		float centerDepth = menuViewDepth(bestRaw);
		float centerSize = menuBlurSize(centerDepth);
		vec3 centerColor = texture(sceneColor, best).rgb;
		// In focus, even the farthest of the four: the full resolution pass gathers here itself, so no gather
		if (centerSize < 0.5 * lens3.w)
		{
			return vec4(centerColor, 1.0);
		}
		return vec4(menuDofGather(uv, centerColor, centerDepth, centerSize), 1.0);
	}

	// The full resolution pass: where something in focus is within a few pixels, gather here
	float centerDepth = menuViewDepth(texture(sceneDepth, uv).r);
	float centerSize = menuBlurSize(centerDepth);
	float nearest = centerSize;
	vec2 r = params.xy * 3.0;
	nearest = min(nearest, menuBlurSizeAt(min(uv + vec2(r.x, 0.0), uvScaleClamp.zw)));
	nearest = min(nearest, menuBlurSizeAt(max(uv - vec2(r.x, 0.0), vec2(0.0))));
	nearest = min(nearest, menuBlurSizeAt(min(uv + vec2(0.0, r.y), uvScaleClamp.zw)));
	nearest = min(nearest, menuBlurSizeAt(max(uv - vec2(0.0, r.y), vec2(0.0))));
	nearest = min(nearest, menuBlurSizeAt(clamp(uv + vec2(r.x, r.y), vec2(0.0), uvScaleClamp.zw)));
	nearest = min(nearest, menuBlurSizeAt(clamp(uv + vec2(-r.x, r.y), vec2(0.0), uvScaleClamp.zw)));
	nearest = min(nearest, menuBlurSizeAt(clamp(uv + vec2(r.x, -r.y), vec2(0.0), uvScaleClamp.zw)));
	nearest = min(nearest, menuBlurSizeAt(clamp(uv - vec2(r.x, r.y), vec2(0.0), uvScaleClamp.zw)));
	// (lens3.zw: where the blur is wholly the half resolution's, and where it starts to be, in texels)
	float halfWeight = smoothstep(lens3.w, lens3.z, nearest);
	vec3 blurred = texture(dofHalf, min(texCoords * halfUv.xy, halfUv.zw)).rgb;
	if (halfWeight >= 1.0)
	{
		return vec4(blurred, 1.0);
	}
	// In focus, with nothing in front blurred enough to reach it, the gather would return the pixel as it is
	vec3 sharp = texture(sceneColor, uv).rgb;
	// (nothing within reach blurs a quarter of the largest blur: nothing in front can reach it)
	vec3 gathered = (centerSize < 0.5 && (menuDofReach(uv) < 0.25 * params.z || !menuDofForegroundReaches(uv, centerDepth)))
		? sharp : menuDofGather(uv, sharp, centerDepth, centerSize);
	return vec4(mix(gathered, blurred, halfWeight), 1.0);
}

#endif // MENU_DOF_HELPERS_ONLY
