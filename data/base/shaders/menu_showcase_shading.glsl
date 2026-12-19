// Design Bay model shading: a small studio rig (key, fill, rim, sky and ground ambient, softbox reflections), lit in
// display space like the classic model lighting. Classic textures have no material maps, so a height comes from the
// texture's luminance, and metalness and roughness from its saturation and the team mask.
// Expects the menu showcase cbuffer, the model samplers (with shadowAtlas and shadowDome when MENU_SHADOWS is 1),
// and the varyings (posWorld, posModel, normalWorld, texCoord, TangentSpaceMatrix).

#include "menu_common.glsl"
#include "tangentspace.glsl"
#include "menu_lighting.glsl"

float menuLuma(vec3 c)
{
	return dot(c, vec3(0.299, 0.587, 0.114));
}

// A rounded-rectangle studio light ("softbox") around `dir`, seen along the reflection vector R
float menuSoftbox(vec3 R, vec3 dir, vec2 halfSize, float soft)
{
	float c = dot(R, dir);
	if (c <= 0.05)
	{
		return 0.0;
	}
	vec3 bx = normalize(cross(vec3(0.0, 1.0, 0.0), dir));
	vec3 by = cross(dir, bx);
	vec2 p = vec2(dot(R, bx), dot(R, by)) / c;
	vec2 q = abs(p) - halfSize;
	float dist = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
	return 1.0 - smoothstep(-soft, soft, dist);
}

// What a reflection sees: the key softbox, two cool strip lights behind the tank, a dim overhead panel and the room
vec3 menuStudioEnvironment(vec3 R, float rough, float keyShadow)
{
	float soft = 0.02 + rough * rough * 1.1;
	float energy = 1.0 / (1.0 + rough * rough * 5.0);
	vec3 keyBox = KeyColor.rgb * 1.7 * menuSoftbox(R, normalize(KeyDir.xyz), vec2(0.42, 0.30), soft) * mix(0.12, 1.0, keyShadow);
	vec3 strips = RimColor.rgb * 2.4 * (menuSoftbox(R, normalize(vec3(0.95, 0.25, -0.55)), vec2(0.06, 0.75), soft)
		+ menuSoftbox(R, normalize(vec3(-0.95, 0.30, -0.45)), vec2(0.06, 0.75), soft));
	vec3 top = SkyAmbient.rgb * 0.9 * menuSoftbox(R, normalize(vec3(0.1, 1.0, 0.15)), vec2(0.55, 0.55), soft);
	vec3 room = mix(GroundAmbient.rgb * 0.22, SkyAmbient.rgb * 0.16, smoothstep(-0.3, 0.6, R.y));
	return (keyBox + strips + top) * energy + room;
}

// `discarded`: the fragment is to be dropped (by the caller)
vec4 menuShadeModel(out bool discarded)
{
	discarded = false;
	// Derivatives first, while every pixel of the quad still runs (after a discard its neighbors may not, on Metal).
	// The textures below are sampled with these.
	vec3 dp1 = dFdx(posWorld);
	vec3 dp2 = dFdy(posWorld);
	vec2 duv1 = dFdx(texCoord);
	vec2 duv2 = dFdy(texCoord);

	// Clip plane (Classic / Remastered wipe)
	if (params2.z > 0.5 && dot(vec4(posWorld, 1.0), ClipPlane) < 0.0)
	{
		discarded = true;
		return vec4(0.0);
	}

	// Dissolve in (materialize) - noise in model space so the pattern sticks to the part
	float materialize = params.x;
	float edgeWidth = params2.y;
	float dissolve = materialize * (1.0 + edgeWidth);
	// (nothing to dissolve once fully materialized)
	if (materialize < 0.999 || dissolve < 1.0)
	{
		dissolve -= menuFbm3(posModel * 0.085 + vec3(flags2.z * 7.13));
		if (dissolve < 0.0)
		{
			discarded = true;
			return vec4(0.0);
		}
	}
	float edgeGlow = (materialize < 0.999) ? (1.0 - smoothstep(0.0, edgeWidth, dissolve)) : 0.0;

	vec4 diffuseMap = textureGrad(Texture, texCoord, duv1, duv2);
	vec3 albedo = diffuseMap.rgb;
	if (flags2.x > 0.5)
	{
		albedo = menuLinearToSrgb(albedo);
	}
	float tc = 0.0;
	if (flags.x > 0.5)
	{
		// Team color, grain merged through the mask (as in the game)
		tc = textureGrad(TextureTcmask, texCoord, duv1, duv2).r;
		albedo = max(albedo + (TeamColour.rgb - 0.5) * tc, vec3(0.0));
	}

	vec3 N = normalize(normalWorld);
	if (flags.y > 0.5)
	{
		N = normalize(wzDecodeNormalMap(textureGrad(TextureNormal, texCoord, duv1, duv2).xyz, int(flags.w), TangentSpaceMatrix, mat3(NormalMatrix)));
	}

	// Derived material (models without their own normal map)
	float cavity = 0.0;
	float metal = 0.0;
	float rough = 0.5;
	if (Material.z > 0.0 && flags.y < 0.5)
	{
		vec2 texSize = vec2(textureSize(Texture, 0));
		vec2 tx = 1.0 / texSize;
		float hC = menuLuma(diffuseMap.rgb);
		float hL = menuLuma(textureGrad(Texture, texCoord - vec2(tx.x, 0.0), duv1, duv2).rgb);
		float hR = menuLuma(textureGrad(Texture, texCoord + vec2(tx.x, 0.0), duv1, duv2).rgb);
		float hD = menuLuma(textureGrad(Texture, texCoord - vec2(0.0, tx.y), duv1, duv2).rgb);
		float hU = menuLuma(textureGrad(Texture, texCoord + vec2(0.0, tx.y), duv1, duv2).rgb);
		// Darker than its neighbors: a panel line or a crevice
		cavity = clamp(((hL + hR + hU + hD) * 0.25 - hC) * 5.0, 0.0, 1.0) * Material.z;

		// Height = luminance, its gradient carried onto the surface through the uv gradients (no tangents needed)
		float dhdu = (hR - hL) * 0.5 * texSize.x;
		float dhdv = (hU - hD) * 0.5 * texSize.y;
		float footprint = max(length(duv1 * texSize), length(duv2 * texSize));
		float bumpFade = clamp(2.0 - footprint, 0.0, 1.0) * (1.0 - 0.75 * tc);
		vec3 dp2perp = cross(dp2, N);
		vec3 dp1perp = cross(N, dp1);
		float det = dot(dp1, dp2perp);
		if (abs(det) > 1e-10)
		{
			vec3 gu = (dp2perp * duv1.x + dp1perp * duv2.x) / det;
			vec3 gv = (dp2perp * duv1.y + dp1perp * duv2.y) / det;
			vec3 grad = (dhdu * gu + dhdv * gv) * Material.y * bumpFade;
			N = normalize(N - grad);
		}

		// Unsaturated, mid-to-light gray and not team paint: bare metal
		float mx = max(albedo.r, max(albedo.g, albedo.b));
		float mn = min(albedo.r, min(albedo.g, albedo.b));
		float sat = (mx - mn) / max(mx, 1e-3);
		metal = (1.0 - tc) * (1.0 - smoothstep(0.12, 0.38, sat)) * smoothstep(0.10, 0.32, mx) * 0.8 * Material.z;
		rough = mix(0.52, 0.30, metal / 0.8) + cavity * 0.25;
	}

	// Micro detail: a fine cast-metal grain where the texture is magnified
	if (Material.x > 0.0)
	{
		vec3 q = posModel * 0.9 + vec3(flags2.z * 3.1);
		float e = 0.35;
		float h0 = menuNoise3(q);
		vec3 g = vec3(menuNoise3(q + vec3(e, 0.0, 0.0)) - h0, menuNoise3(q + vec3(0.0, e, 0.0)) - h0, menuNoise3(q + vec3(0.0, 0.0, e)) - h0) / e;
		g = mat3(NormalMatrix) * g;
		g -= N * dot(g, N);
		float pixelSize = length(dp1);
		float fade = clamp(2.0 - pixelSize * 4.0, 0.0, 1.0);
		N = normalize(N - g * Material.x * fade);
		rough = clamp(rough + (h0 - 0.5) * 0.12 * fade, 0.05, 1.0);
	}

	// Battle damage (the Repair Bay's patient): scorching, and embers that cool first
	float ember = 0.0;
	float damage = Material.w;
	if (damage > 0.0)
	{
		float sn = menuFbm3(posModel * 0.11 + vec3(flags2.z * 1.7, 3.0, 5.0));
		float scorch = smoothstep(0.66 - 0.36 * damage, 0.80 - 0.30 * damage, sn) * min(damage * 1.6, 1.0);
		albedo *= mix(vec3(1.0), vec3(0.15, 0.13, 0.12), scorch);
		rough = mix(rough, 0.85, scorch);
		metal *= 1.0 - scorch;
		float spots = smoothstep(0.80, 0.90, menuFbm3(posModel * 0.55 + vec3(9.0, flags2.z, 2.0)));
		ember = spots * scorch * Extra.z;
	}

	// A metal finish (a golden design): the texture's detail survives as the finish's light and dark
	if (Tint.a > 0.0)
	{
		float lum = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
		albedo = mix(albedo, Tint.rgb * (0.35 + 1.3 * lum), Tint.a);
		metal = mix(metal, 0.95, Tint.a);
		rough = mix(rough, 0.26, Tint.a);
	}

	// The floor reflection draws the model mirrored: light the real model, as seen by the mirrored camera
	vec3 P = posWorld;
	vec3 V = normalize(CameraPos.xyz - posWorld);
	bool mirrored = flags2.w > 0.5;
	if (mirrored)
	{
		P.y = -P.y;
		N.y = -N.y;
		V.y = -V.y;
	}

	// Fabrication: the part is built up through a rising plane (the built part below it, a ghost of the rest above)
	float sliceGlow = 0.0;
	if (Slice.x != 0.0)
	{
		float above = P.y - Slice.y;
		if ((Slice.x > 0.0) ? (above > 0.0) : (above < 0.0))
		{
			discarded = true;
			return vec4(0.0);
		}
		sliceGlow = exp(-abs(above) / max(Slice.z, 0.01));
	}

	vec3 L = normalize(KeyDir.xyz);
	float NdotL = dot(N, L);
	float shadow = 1.0;
	float ao = 1.0;
#if MENU_SHADOWS
	if (KeyDir.w > 1.5)
	{
		// (the floor's reflection at half resolution: seen blurred, so a simpler key shadow and no sky visibility)
		shadow = menuKeyShadowSimple(P, N, NdotL) * menuKeyCookie(P);
	}
	else if (KeyDir.w > 0.5)
	{
		shadow = menuKeyShadow(P, N, NdotL, gl_FragCoord.xy) * menuKeyCookie(P);
		ao = mix(1.0, menuSkyVisibility(P, N), params2.w);
	}
#endif
	ao *= 1.0 - cavity * 0.4;

	float wrap = KeyColor.a;
	float key = max((NdotL + wrap) / (1.0 + wrap), 0.0) * mix(0.28, 1.0, shadow);
	float fill = max(dot(N, normalize(FillDir.xyz)), 0.0);
	vec3 hemi = mix(GroundAmbient.rgb, SkyAmbient.rgb, N.y * 0.5 + 0.5) * GroundAmbient.a;
	vec3 arcL;
	vec3 arc = menuArcLight(P, arcL);
	float arcDiffuse = max(dot(N, arcL), 0.0);
	vec3 glowL;
	vec3 glow = menuGlowLight(P, glowL);
	float glowDiffuse = max(dot(N, glowL), 0.0);

	vec3 diffuseLight = hemi * ao + KeyColor.rgb * key + FillColor.rgb * fill * mix(0.5, 1.0, ao) + arc * arcDiffuse + glow * glowDiffuse;
	vec3 diffuse = albedo * (1.0 - metal * 0.55) * diffuseLight;

	// Reflections of the studio
	float NdotV = max(dot(N, V), 0.0);
	vec3 R = reflect(-V, N);
	vec3 F0 = mix(vec3(0.04), albedo, metal);
	vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - NdotV, 5.0);
	float specMask = (flags.z > 0.5) ? textureGrad(TextureSpecular, texCoord, duv1, duv2).r : 1.0;
	vec3 env = menuStudioEnvironment(R, rough, shadow);
	vec3 spec = env * F * mix(1.0, ao, 0.85) * specMask * SkyAmbient.a;
	vec3 Ha = normalize(arcL + V);
	spec += arc * pow(max(dot(N, Ha), 0.0), mix(90.0, 14.0, rough)) * F * 3.0 * step(0.0, dot(N, arcL));
	vec3 Hg = normalize(glowL + V);
	spec += glow * pow(max(dot(N, Hg), 0.0), mix(90.0, 14.0, rough)) * F * 3.0 * step(0.0, dot(N, glowL));

	float fresnel = 1.0 - NdotV;
	float rim = pow(fresnel, RimColor.a) * mix(0.4, 1.0, ao);

	float flash = params.w;
	vec3 flashRim = mix(RimColor.rgb, FlashColor.rgb, FlashColor.a);
	vec3 flashGlow = mix(HoloColor.rgb, FlashColor.rgb, FlashColor.a);
	vec3 lit = diffuse + spec
		+ RimColor.rgb * rim + flashRim * rim * 2.5 * flash
		+ flashGlow * flash * 0.12
		+ vec3(1.0, 0.42, 0.10) * ember * 1.1;
	// A light sweep: a bright bar passing over the surface, mostly as a reflection (stronger on metal and edges)
	float sweep = menuSweep(P);
	if (sweep > 0.001)
	{
		lit += SweepColor.rgb * sweep * (albedo * 0.3 + F * 1.1 + vec3(0.2 * fresnel)) * mix(0.5, 1.0, ao);
	}
	// Glowing parts (a carved pumpkin's face, a paper lantern, a lamp's flame)
	if (dot(Emissive.rgb, vec3(1.0)) > 0.0)
	{
		float glowMask = (Emissive.a > 0.5) ? smoothstep(0.55, 0.85, dot(diffuseMap.rgb, vec3(0.3333))) : 1.0;
		lit += Emissive.rgb * glowMask;
	}

	// Hologram (the part before it materializes, or while it ghosts away)
	float holo = params.y;
	float alpha = params.z * diffuseMap.a;
	if (holo > 0.0)
	{
		float scan = 0.65 + 0.35 * step(0.5, fract(posWorld.y * HoloColor.a - params2.x * 0.8));
		vec3 holoColor = HoloColor.rgb * (0.18 + 1.6 * fresnel * fresnel) * scan;
		lit = mix(lit, holoColor, holo);
		alpha *= mix(1.0, 0.25 + 0.75 * fresnel, holo);
	}

	// The dissolve front glows (and the fabrication's slice: hot where it's being laid down)
	lit += HoloColor.rgb * edgeGlow * 2.2;
	lit += mix(HoloColor.rgb, vec3(1.0, 0.95, 0.85), 0.35) * sliceGlow * ((Slice.x > 0.0) ? 2.6 : 0.8);

	// Distance haze (the Repair Bay, far behind the tank)
	lit = mix(lit, vec3(0.055, 0.065, 0.08), Extra.w);

	if (mirrored)
	{
		// The reflection fades with its height above the floor. Its alpha holds the height for the glossy floor's blur
		// (1 at the floor, 0.1 from 1.2x the fade height up).
		lit *= exp(-max(P.y, 0.0) / max(Extra.x, 1.0));
		alpha = 1.0 - 0.9 * clamp(max(P.y, 0.0) / max(Extra.x * 1.2, 1.0), 0.0, 1.0);
	}
#if MENU_SHADOWS
	else if (Extra.y > 0.5)
	{
		// The light beam's haze between the camera and this surface
		lit += menuVolumetric(CameraPos.xyz, posWorld, gl_FragCoord.xy);
	}
#endif

	return vec4(lit, alpha);
}
