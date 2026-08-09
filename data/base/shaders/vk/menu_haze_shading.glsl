// Design Bay: the key light beam's haze at half resolution. Each pixel marches the beam from the camera to the
// surface of the top left full resolution pixel it covers, for the detail pass to upsample by depth.
// Expects the background's uniforms (ReflectionUv[0] = the scene depth's uv scale and clamp, ReflectionParams.zw =
// 1 / its size), MENU_SHADOWS 1 with shadowAtlas and shadowDome, the sceneDepth and hazeNoise samplers, and texCoords.

#include "menu_common.glsl"

// The haze's value noise from the hazeNoise texture: r is a random value per texel, and g the one 37 x 17 texels on.
// Lattice point (x, y, z) is texel (x + 37 z, y + 17 z), so one bilinear lookup blends a layer and the next.
#define MENU_HAZE_NOISE_TEXTURE 1
float menuHazeNoise3(vec3 q)
{
	vec3 i = floor(q);
	vec3 f = fract(q);
	f = f * f * (3.0 - 2.0 * f);
	vec2 uv = i.xy + vec2(37.0, 17.0) * i.z + f.xy + 0.5;
	vec2 layers = textureLod(hazeNoise, uv * (1.0 / 256.0), 0.0).rg;
	return mix(layers.x, layers.y, f.z);
}

#include "menu_lighting.glsl"

vec4 menuHaze()
{
	// (one full resolution pixel, in texCoords)
	vec2 px = ReflectionParams.zw / ReflectionUv[0].xy;
	vec2 tc = texCoords - 0.5 * px;
	float raw = texture(sceneDepth, clamp(tc * ReflectionUv[0].xy, vec2(0.0), ReflectionUv[0].zw)).r;
	vec2 ndc = tc * 2.0 - 1.0;
	ndc.y *= MENU_NDC_Y_SIGN;
	vec3 ro = CameraPos.xyz;
	vec3 pEnd;
	if (raw >= 1.0)
	{
		vec4 farH = InvViewProj * vec4(ndc, 1.0, 1.0);
		pEnd = ro + normalize(farH.xyz / farH.w - ro) * 20000.0;
	}
	else
	{
		vec4 h = InvViewProj * vec4(ndc, raw * 2.0 - 1.0, 1.0);
		pEnd = h.xyz / h.w;
	}
	vec3 haze = (KeyDir.w > 0.5) ? menuVolumetric(ro, pEnd, gl_FragCoord.xy) : vec3(0.0);
	return vec4(haze, 1.0);
}
