// Design Bay background: the sky, the studio pad (floor, hex grid, rings, shadows, the arc light), the key light's
// beam and fog. Writes depth for the floor, so parts below the pad are hidden. Its alpha lets the floor reflection
// (drawn first) show through.
// Expects the background cbuffer, `texCoords` (0..1 across the target) and, when MENU_SHADOWS is 1, `shadowAtlas`
// and `shadowDome`.

#ifndef MENU_GLOSSY
#define MENU_GLOSSY 0
#endif
#if MENU_GLOSSY
// The glossy floor's reflection at this pixel (in the output's space), set by menuShadeBackground
vec3 menuGlossyReflection = vec3(0.0);
#endif

#include "menu_common.glsl"
#include "menu_lighting.glsl"


// The hexagonal grid's cell at p (cell "radius" 1): xy = its center, z = the distance to its nearest edge
vec3 menuHexCell(vec2 p)
{
	const vec2 s = vec2(1.0, 1.7320508);
	vec4 hC = floor(vec4(p, p - vec2(0.5, 1.0)) / s.xyxy) + 0.5;
	vec4 h = vec4(p - hC.xy * s, p - (hC.zw + 0.5) * s);
	bool first = dot(h.xy, h.xy) < dot(h.zw, h.zw);
	vec2 local = abs(first ? h.xy : h.zw);
	vec2 center = first ? hC.xy * s : (hC.zw + 0.5) * s;
	float hexDist = max(dot(local, s * 0.5), local.x);
	return vec3(center, 0.5 - hexDist);
}

// Distance to the nearest edge of a hexagonal grid (cell "radius" 1)
float menuHexEdgeDistance(vec2 p)
{
	return menuHexCell(p).z;
}

// Closest distance between the view ray (limited to maxT) and the light shaft axis, and how far along the shaft
vec2 menuShaftDistance(vec3 ro, vec3 rd, float maxT)
{
	vec3 a0 = shaft.xyz;
	vec3 ad = normalize(-a0 + vec3(0.0, 0.0, 0.0));
	vec3 w0 = ro - a0;
	float b = dot(rd, ad);
	float d = dot(rd, w0);
	float e = dot(ad, w0);
	float denom = 1.0 - b * b;
	float t = (denom > 1e-4) ? (b * e - d) / denom : 0.0;
	t = clamp(t, 0.0, maxT);
	vec3 p = ro + rd * t;
	float along = max(dot(p - a0, ad), 0.0);
	float dist = length((p - a0) - ad * along);
	return vec2(dist, along);
}

vec4 menuShadeBackground(out float depth)
{
	if (FloorParams.y > 0.5)
	{
		// Clears the target before the floor reflection draws
		depth = 1.0;
		return vec4(0.0, 0.0, 0.0, 1.0);
	}
	vec2 ndc = texCoords * 2.0 - 1.0;
	ndc.y *= MENU_NDC_Y_SIGN;
	vec4 nearH = InvViewProj * vec4(ndc, -1.0, 1.0);
	vec4 farH = InvViewProj * vec4(ndc, 1.0, 1.0);
	vec3 ro = CameraPos.xyz;
	vec3 farP = farH.xyz / farH.w;
	vec3 rd = normalize(farP - ro);

	float time = params.x;
	float padRadius = params.y;
	vec3 color;
	depth = 1.0;
	float hitT = 1e6;
	float alpha = 1.0;

	// Sky: a dark, slightly cool gradient
	float up = clamp(rd.y, -1.0, 1.0);
	vec3 sky = mix(SkyHorizon.rgb, SkyTop.rgb, smoothstep(-0.05, 0.55, up));
	sky += SkyHorizon.rgb * 0.35 * exp(-abs(up) * 18.0); // horizon haze
	color = sky;

	if (rd.y < -1e-4)
	{
		float t = -ro.y / rd.y;
		vec3 p = ro + rd * t;
		hitT = t;
		vec2 xz = p.xz;
		float r = length(xz);

		vec3 floorCol = FloorColor.rgb;

		// Key light pool on the pad
		float pool = exp(-pow(r / (padRadius * 1.15), 2.0));
		floorCol += KeyColor.rgb * 0.22 * pool;

		// Hex grid, anti-aliased, fading out beyond the pad
		float cell = GridColor.a;
		vec2 gp = xz / cell;
		vec3 hexCell = menuHexCell(gp);
		float edge = hexCell.z;
		float aa = fwidth(edge) * 1.2 + 1e-4;
		float line = 1.0 - smoothstep(0.0, aa * 1.5 + 0.015, edge);
		float gridFade = 1.0 - smoothstep(padRadius * 0.85, padRadius * 2.2, r);
		floorCol += GridColor.rgb * line * gridFade * (0.35 + 0.65 * pool);
		// The hex pulse after a design completes: a wave of cells lights up from the unit outwards
		if (viewport.z >= 0.0)
		{
			float cellR = length(hexCell.xy) * cell;
			float local = viewport.z - cellR / (padRadius * 1.4) - menuHash12(hexCell.xy) * 0.12;
			float reach = 1.0 - smoothstep(padRadius * 0.9, padRadius * 2.0, cellR);
			float wave = exp(-local * local / 0.008) * reach;
			float face = smoothstep(0.0, 0.04, local) * (1.0 - smoothstep(0.04, 0.5, local)) * reach;
			floorCol += GridColor.rgb * gridFade * (line * wave * 2.4 + face * (0.10 + 0.12 * (1.0 - smoothstep(0.0, 0.35, edge))));
		}

		// Rings around the pad: a crisp outer ring and a slow pulse traveling outward
		float ringW = fwidth(r) * 1.5 + 0.3;
		float ring = 1.0 - smoothstep(0.0, ringW, abs(r - padRadius));
		float inner = 1.0 - smoothstep(0.0, ringW, abs(r - padRadius * 0.62));
		float pulseR = fract(time * 0.12) * padRadius * 2.2;
		float pulse = (1.0 - smoothstep(0.0, padRadius * 0.08, abs(r - pulseR))) * (1.0 - fract(time * 0.12)) * viewport.x;
		floorCol += GridColor.rgb * (ring * 1.4 + inner * 0.35 + pulse * 0.6);

		// Shadows: the key light's soft shadow and the sky occlusion with the shadow atlas, else a contact blob
		float contactR = contact.w;
		float shadow = mix(1.0 - 0.55 * (1.0 - contact.y), 1.0, smoothstep(contactR * 0.25, contactR * 1.25, length(xz - contact.xz)));
		// (several units on show: theirs too)
		for (int i = 0; i < 4; ++i)
		{
			float otherR = Contacts[i].w;
			if (otherR > 0.0)
			{
				shadow *= mix(1.0 - 0.55 * (1.0 - Contacts[i].y), 1.0, smoothstep(otherR * 0.25, otherR * 1.25, length(xz - Contacts[i].xz)));
			}
		}
#if MENU_SHADOWS
		if (KeyDir.w > 0.5)
		{
			// (or at half resolution, in a pass of its own: the floor is a plane, so they upsample without edges)
			vec2 keySky;
			if (FloorShadowUv.x > 0.0)
			{
				keySky = texture(floorShadow, min(texCoords * FloorShadowUv.xy, FloorShadowUv.zw)).rg;
			}
			else
			{
				keySky = menuFloorShadows(p, gl_FragCoord.xy);
			}
			shadow = mix(1.0 - viewport.w, 1.0, keySky.x) * mix(1.0, keySky.y, viewport.y);
		}
#endif
		floorCol *= shadow;
		// A highlighted unit: a bright ring around it, with a soft glow
		if (Ring.y > 0.0)
		{
			float rr = length(xz - Ring.xz);
			float rw = fwidth(rr) * 1.5 + 0.3;
			float crisp = 1.0 - smoothstep(0.0, rw, abs(rr - Ring.w));
			float glowR = exp(-pow((rr - Ring.w) / (Ring.w * 0.14), 2.0));
			floorCol += GridColor.rgb * Ring.y * (crisp * 1.8 + glowR * 0.3);
		}
		// A light sweep crosses the pad too (faintly)
		floorCol += SweepColor.rgb * menuSweep(p) * 0.12 * pool;

		// The Repair Bay's arc light: a pool on the floor, and its glint on the polished pad
		vec3 arcL;
		vec3 arc = menuArcLight(p, arcL);
		floorCol += arc * max(arcL.y, 0.0) * 0.5;
		vec3 Ha = normalize(arcL - rd);
		floorCol += arc * pow(max(Ha.y, 0.0), 70.0) * FloorParams.z;
		// The second local light (a VTOL's engines): a warm pool under it
		vec3 glowL;
		vec3 glow = menuGlowLight(p, glowL);
		floorCol += glow * max(glowL.y, 0.0) * 0.6;
		vec3 Hg = normalize(glowL - rd);
		floorCol += glow * pow(max(Hg.y, 0.0), 70.0) * FloorParams.z;

		// The reflection shows through more at grazing angles, and only near the pad
		if (FloorParams.x > 0.0)
		{
			float fres = 0.04 + 0.96 * pow(1.0 - clamp(-rd.y, 0.0, 1.0), 5.0);
			float near = 1.0 - smoothstep(padRadius * 1.4, padRadius * 3.2, r);
			alpha = 1.0 - FloorParams.x * mix(0.6, 1.0, fres) * near;
#if MENU_GLOSSY
			// A glossy floor: the reflection is sharp where a surface meets the floor, and blurrier the higher it is
			// (its alpha holds the height)
			vec4 sharp = texture(reflection, min(texCoords * ReflectionUv[0].xy, ReflectionUv[0].zw));
			vec3 blur1 = texture(reflectionBlur, min(texCoords * ReflectionUv[1].xy, ReflectionUv[1].zw)).rgb;
			// (the narrower blur taken as halfway to the wider)
			vec3 blur0 = mix(sharp.rgb, blur1, 0.5);
			float height = (sharp.a > 0.05) ? (1.0 - sharp.a) / 0.9 : 1.0;
			float rough = clamp(ReflectionParams.y + (1.0 - ReflectionParams.y) * height, 0.0, 1.0);
			vec3 refl = mix(sharp.rgb, blur0, smoothstep(0.0, 0.5, rough));
			menuGlossyReflection = mix(refl, blur1, smoothstep(0.45, 1.0, rough));
			// (added by the caller, in the output's space, weighted by 1 - alpha: as the blend over the mirror was)
#endif
		}

		// Fade the pad into the horizon
		float distFade = exp(-t * params.z);
		color = mix(sky, floorCol, distFade);
		alpha = mix(1.0, alpha, distFade);

		vec4 clip = ViewProj * vec4(p, 1.0);
		depth = clamp(0.5 * (clip.z / clip.w) + 0.5, 0.0, 1.0);
	}

	// The key light's beam: ray marched through its shadow, or a painted shaft without the shadow atlas
	bool marched = false;
#if MENU_SHADOWS
	if (KeyDir.w > 0.5 && Volume.x > 0.5)
	{
		// (or at half resolution, in a pass of its own: the detail pass adds it)
		if (FloorParams.w < 0.5)
		{
			color += menuVolumetric(ro, ro + rd * min(hitT, 20000.0), gl_FragCoord.xy);
		}
		marched = true;
	}
#endif
	if (!marched)
	{
		vec2 sd = menuShaftDistance(ro, rd, min(hitT, 6000.0));
		float coneR = 6.0 + sd.y * shaft.w;
		float shaftAmount = exp(-pow(sd.x / coneR, 2.0)) * smoothstep(0.0, 200.0, sd.y);
		float flicker = 0.85 + 0.15 * menuNoise3(vec3(time * 0.35, sd.y * 0.004, 0.0));
		color += KeyColor.rgb * params.w * shaftAmount * flicker;
	}

	// Fog
	color = mix(color, FogColor.rgb, FogColor.a);

	// Vignette and dim
	vec2 vc = texCoords - 0.5;
	color *= 1.0 - params2.x * dot(vc, vc) * 2.2;
	color *= 1.0 - params2.y;

	// Dither away banding in the dark gradients
	color += (menuHash12(gl_FragCoord.xy + vec2(time * 60.0)) - 0.5) / 255.0;
	return vec4(max(color, vec3(0.0)), alpha);
}
