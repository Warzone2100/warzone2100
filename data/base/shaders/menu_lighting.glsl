// Design Bay lighting, shared by the model and background shaders: the key light's soft shadow (PCSS), the sky
// visibility (ambient occlusion from depth maps over the hemisphere), the local lights and the back light beam.
// Expects the lighting uniforms and, when MENU_SHADOWS is 1, the shadowAtlas and shadowDome samplers.

#ifndef WZ_MENU_LIGHTING_GLSL
#define WZ_MENU_LIGHTING_GLSL

#define MENU_DOME_MAX 32

// Interleaved gradient noise (per-pixel rotation / jitter)
float menuIGN(vec2 p)
{
	return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

const vec2 kMenuDisc[16] = vec2[16](
	vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725), vec2(-0.09418410, -0.92938870), vec2(0.34495938, 0.29387760),
	vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464), vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
	vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420), vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
	vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590), vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790)
);

// A local light (xyz, w = radius, 0 = off) at P: irradiance (rgb), and the direction to it
vec3 menuPointLight(vec4 pos, vec3 colour, vec3 P, out vec3 L)
{
	L = vec3(0.0, 1.0, 0.0);
	if (pos.w <= 0.0)
	{
		return vec3(0.0);
	}
	vec3 v = pos.xyz - P;
	float dist = length(v);
	L = v / max(dist, 1e-3);
	float x = dist / pos.w;
	float window = clamp(1.0 - x * x * x * x, 0.0, 1.0);
	window *= window;
	return colour * (window / (1.0 + 18.0 * x * x));
}

// The Repair Bay's arc light
vec3 menuArcLight(vec3 P, out vec3 L)
{
	return menuPointLight(PointPos, PointColor.rgb, P, L);
}

// The second local light (a VTOL's engines)
vec3 menuGlowLight(vec3 P, out vec3 L)
{
	return menuPointLight(PointPos2, PointColor2.rgb, P, L);
}

// A light sweep (a bright bar passing over the unit): how much of it at p, 0..1
float menuSweep(vec3 p)
{
	if (SweepCenter.w <= 0.0)
	{
		return 0.0;
	}
	float x = (dot(p - SweepCenter.xyz, Sweep.xyz) - Sweep.w) / SweepCenter.w;
	return exp(-x * x);
}

// A light pattern (a gobo): 1 in the light, 1 - Cookie.w in the dark bands, at uv (in units of the light's view)
float menuCookiePattern(vec2 uv)
{
	if (Cookie.x < 0.5)
	{
		return 1.0;
	}
	float soft = max(Cookie.z, 0.01) * 0.5;
	float slats = smoothstep(0.5 - soft, 0.5 + soft, 0.5 + 0.5 * cos(uv.x * Cookie.y * 6.2831853));
	float bands = slats;
	if (Cookie.x > 1.5)
	{
		bands *= smoothstep(0.5 - soft, 0.5 + soft, 0.5 + 0.5 * cos(uv.y * Cookie.y * 6.2831853));
	}
	return mix(1.0 - Cookie.w, 1.0, bands);
}

// Drifting noise in the haze: how dense it is at p (1 on average)
#ifndef MENU_HAZE_NOISE_TEXTURE
// The haze's value noise (a shader can define MENU_HAZE_NOISE_TEXTURE and give its own menuHazeNoise3() first)
float menuHazeNoise3(vec3 q)
{
	return menuNoise3(q);
}
#endif

float menuHazeNoise(vec3 p)
{
	if (Haze.x <= 0.0)
	{
		return 1.0;
	}
	vec3 q = p * Haze.y + vec3(1.0, 0.25, -0.6) * (Haze.z * Haze.y * Haze.w);
	float n = 0.65 * menuHazeNoise3(q) + 0.35 * menuHazeNoise3(q * 2.17 + vec3(7.3, 1.9, 4.1));
	return mix(1.0, 0.25 + 1.5 * n, Haze.x);
}

#if MENU_SHADOWS

// World -> key light shadow uv (0..1 over the key light's region) and depth
vec3 menuKeyCoord(vec3 worldPos)
{
	vec4 p = ShadowMatrix * vec4(worldPos, 1.0);
	return p.xyz / p.w;
}

float menuKeyDepthAt(vec2 keyUv)
{
	return textureLod(shadowAtlas, clamp(keyUv, vec2(0.0), vec2(1.0)) * Atlas.xy, 0.0).r;
}

// textureGather: GLSL 4.00, GLSL ES 3.10, or GL_ARB_texture_gather (the shader enables it first, where supported)
#if defined(GL_ARB_texture_gather) || (!defined(GL_ES) && __VERSION__ >= 400) || (defined(GL_ES) && __VERSION__ >= 310)
#define MENU_TEXTURE_GATHER 1
#else
#define MENU_TEXTURE_GATHER 0
#endif

// A 2x2 bilinear-weighted depth comparison: smooth edges from a raw depth map
float menuKeyLitBilinear(vec2 keyUv, float receiver)
{
	vec2 size = Atlas.xy / Atlas.zw; // the key region, in texels
	vec2 st = keyUv * size - 0.5;
	vec2 base = floor(st);
	vec2 f = st - base;
	vec2 texel = 1.0 / size;
	vec2 uv0 = (base + 0.5) * texel;
#if MENU_TEXTURE_GATHER
	// (one at a time past the right edge of the key light's map, where the four texels clamp differently)
	if (base.x < size.x)
	{
		// The same four texels in one lookup (w: uv0, z: next in x, x: next in y, y: next in both)
		vec4 lit = step(vec4(receiver), textureGather(shadowAtlas, clamp(uv0 + 0.5 * texel, vec2(0.0), vec2(1.0)) * Atlas.xy));
		return mix(mix(lit.w, lit.z, f.x), mix(lit.x, lit.y, f.x), f.y);
	}
#endif
	float a = step(receiver, menuKeyDepthAt(uv0));
	float b = step(receiver, menuKeyDepthAt(uv0 + vec2(texel.x, 0.0)));
	float c = step(receiver, menuKeyDepthAt(uv0 + vec2(0.0, texel.y)));
	float d = step(receiver, menuKeyDepthAt(uv0 + texel));
	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Percentage-closer soft shadow: hard where the shadow touches its caster, softer further away
float menuKeyShadow(vec3 worldPos, vec3 N, float NdotL, vec2 fragCoord)
{
	float slope = 1.0 - clamp(NdotL, 0.0, 1.0);
	vec3 c = menuKeyCoord(worldPos + N * ShadowParams.x * (0.5 + slope));
	if (c.x <= 0.0 || c.x >= 1.0 || c.y <= 0.0 || c.y >= 1.0)
	{
		return 1.0;
	}
	// (beyond the far plane: shadowed only behind a caster - an empty texel is lit)
	float receiver = min(c.z, 0.9999) - ShadowParams.y;
	float angle = menuIGN(fragCoord) * 6.2831853;
	float ca = cos(angle);
	float sa = sin(angle);
	mat2 rot = mat2(ca, sa, -sa, ca);

	// Blocker search
	float search = ShadowParams.z;
	float blockerSum = 0.0;
	float blockers = 0.0;
	for (int i = 0; i < 16; ++i)
	{
		float d = menuKeyDepthAt(c.xy + rot * kMenuDisc[i] * search);
		if (d < receiver)
		{
			blockerSum += d;
			blockers += 1.0;
		}
	}
	if (blockers < 0.5)
	{
		return 1.0;
	}
	// Penumbra from the receiver - blocker distance (a directional light of some angular size)
	float avgBlocker = blockerSum / blockers;
	float texel = Atlas.z / Atlas.x;
	float radius = clamp((receiver - avgBlocker) * ShadowParams.w, texel * 1.5, search);
	float lit = 0.0;
	for (int i = 0; i < 16; ++i)
	{
		lit += menuKeyLitBilinear(c.xy + rot * kMenuDisc[i] * radius, receiver);
	}
	return lit / 16.0;
}

// The key light's shadow in one filtered lookup, hard edged (for what is seen blurred: the floor's reflection)
float menuKeyShadowSimple(vec3 worldPos, vec3 N, float NdotL)
{
	float slope = 1.0 - clamp(NdotL, 0.0, 1.0);
	vec3 c = menuKeyCoord(worldPos + N * ShadowParams.x * (0.5 + slope));
	if (c.x <= 0.0 || c.x >= 1.0 || c.y <= 0.0 || c.y >= 1.0)
	{
		return 1.0;
	}
	return menuKeyLitBilinear(c.xy, min(c.z, 0.9999) - ShadowParams.y);
}

// The key light's pattern at a point (its light space), 1 without one
float menuKeyCookie(vec3 worldPos)
{
	if (Cookie.x < 0.5)
	{
		return 1.0;
	}
	vec3 c = menuKeyCoord(worldPos);
	return menuCookiePattern(c.xy);
}

// Sky visibility: the cosine-weighted fraction of the hemisphere directions that see past the model
float menuSkyVisibility(vec3 worldPos, vec3 N)
{
	int count = int(DomeParams.x + 0.5);
	if (count <= 0)
	{
		return 1.0;
	}
	vec3 rel = worldPos + N * DomeParams.w - DomeCenter.xyz;
	// Away from the unit the occlusion fades out, and beyond that it isn't looked up
	float reach = 0.0;
	if (SkyReach.y > 0.0)
	{
		reach = smoothstep(SkyReach.x, SkyReach.y, length(rel));
		if (reach >= 1.0)
		{
			return 1.0;
		}
	}
	float e = DomeCenter.w;
	float D = DomeParams.z;
	float bias = DomeParams.w / (2.0 * D);
	float cols = DomeParams.y;
	float vis = 0.0;
	float wsum = 0.0;
	for (int i = 0; i < MENU_DOME_MAX; ++i)
	{
		if (i >= count)
		{
			break;
		}
		vec3 d = DomeDirs[i].xyz;
		float w = dot(N, d);
		if (w <= 0.0)
		{
			continue;
		}
		wsum += w;
		// The same view as the depth pass: lookAt(center + d * L, center, +y), orthographic
		vec3 s = normalize(cross(-d, vec3(0.0, 1.0, 0.0)));
		vec3 u = cross(s, -d);
		vec2 uv = vec2(dot(s, rel), dot(u, rel)) / e * 0.5 + 0.5;
		if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0)
		{
			vis += w;
			continue;
		}
		// (beyond the map's far plane a receiver is shadowed only behind a caster)
		float depth = min(0.5 - dot(d, rel) / (2.0 * D), 0.9999);
		float fi = float(i);
		vec2 tile = vec2(mod(fi, cols), floor(fi / cols));
		vec2 atlasUv = DomeTile.xy + (tile + uv) * DomeTile.zw;
		vis += w * step(depth - bias, textureLod(shadowDome, atlasUv, 0.0).r);
	}
	return mix((wsum > 0.0) ? vis / wsum : 1.0, 1.0, reach);
}

// Depth test against one of the sky-visibility maps: 1 = lit from direction i
float menuDomeLit(int i, vec3 worldPos)
{
	vec3 d = DomeDirs[i].xyz;
	vec3 rel = worldPos - DomeCenter.xyz;
	vec3 s = normalize(cross(-d, vec3(0.0, 1.0, 0.0)));
	vec3 u = cross(s, -d);
	vec2 uv = vec2(dot(s, rel), dot(u, rel)) / DomeCenter.w * 0.5 + 0.5;
	if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0)
	{
		return 1.0;
	}
	float depth = min(0.5 - dot(d, rel) / (2.0 * DomeParams.z), 0.9999);
	float fi = float(i);
	vec2 tile = vec2(mod(fi, DomeParams.y), floor(fi / DomeParams.y));
	return step(depth, textureLod(shadowDome, DomeTile.xy + (tile + uv) * DomeTile.zw, 0.0).r);
}

// Light scattered towards the camera along the view ray (ro -> pEnd) inside the back light's beam.
// The beam runs along one of the sky-visibility directions, so that direction's depth map shadows it.
vec3 menuVolumetric(vec3 ro, vec3 pEnd, vec2 fragCoord)
{
	if (Volume.x < 0.5 || DomeParams.x < 0.5)
	{
		return vec3(0.0);
	}
	vec3 rd = pEnd - ro;
	float tMax = length(rd);
	if (tMax < 1e-3)
	{
		return vec3(0.0);
	}
	rd /= tMax;
	int beamDir = int(VolumeColor.w + 0.5);
	// The beam: a cylinder along the light direction
	vec3 a = DomeDirs[beamDir].xyz;
	vec3 oc = ro - Beam.xyz;
	vec3 rdp = rd - a * dot(rd, a);
	vec3 ocp = oc - a * dot(oc, a);
	float A = dot(rdp, rdp);
	if (A < 1e-6)
	{
		return vec3(0.0);
	}
	float B = dot(rdp, ocp);
	float C = dot(ocp, ocp) - Beam.w * Beam.w;
	float disc = B * B - A * C;
	if (disc <= 0.0)
	{
		return vec3(0.0);
	}
	float sq = sqrt(disc);
	float t0 = max((-B - sq) / A, 0.0);
	float t1 = min((-B + sq) / A, tMax);
	if (t1 <= t0)
	{
		return vec3(0.0);
	}
	int steps = int(Volume.x);
	float dt = (t1 - t0) / float(steps);
	float jitter = menuIGN(fragCoord + vec2(17.0, 31.0));
	float sum = 0.0;
	for (int i = 0; i < 48; ++i)
	{
		if (i >= steps)
		{
			break;
		}
		vec3 p = ro + rd * (t0 + (float(i) + jitter) * dt);
		if (p.y < 0.0)
		{
			continue;
		}
		vec3 q = p - Beam.xyz;
		float radial = length(q - a * dot(q, a)) / Beam.w;
		float density = (1.0 - smoothstep(0.35, 1.0, radial)) * exp(-p.y * Volume.w) * menuHazeNoise(p);
		if (Cookie.x > 0.5)
		{
			// (the pattern, across the beam)
			vec3 side = normalize(cross(a, abs(a.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
			vec3 qp = q - a * dot(q, a);
			density *= menuCookiePattern(vec2(dot(qp, side), dot(qp, cross(a, side))) / (2.0 * Beam.w));
		}
		sum += density * menuDomeLit(beamDir, p);
	}
	// Henyey-Greenstein phase (unnormalized: the density carries the scale)
	float g = Volume.z;
	float cosTheta = dot(rd, a);
	float phase = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * cosTheta, 1e-4), 1.5);
	return VolumeColor.rgb * (sum * dt * Volume.y * phase);
}

// The floor's shadows at a point on it: x = the key light's (through its pattern), y = the sky visibility
vec2 menuFloorShadows(vec3 p, vec2 fragCoord)
{
	return vec2(menuKeyShadow(p, vec3(0.0, 1.0, 0.0), 1.0, fragCoord) * menuKeyCookie(p), menuSkyVisibility(p, vec3(0.0, 1.0, 0.0)));
}

#endif // MENU_SHADOWS

#endif
