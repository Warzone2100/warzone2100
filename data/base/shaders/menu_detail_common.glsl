// Design Bay detail, shared by the detail pass and the contact shading's half resolution pass: a pixel's view-space
// position and normal from the scene's depth, and the contact shading (after McGuire et al., "The Alchemy
// screen-space ambient obscurance algorithm").
// Expects the detail pass's uvScaleClamp, params, lens and proj, and sceneDepth.

#include "menu_common.glsl"

vec2 menuDetailUv(vec2 tc)
{
	return min(tc * uvScaleClamp.xy, uvScaleClamp.zw);
}

// Linear view depth from the depth buffer (the menu camera: a perspective mirrored on z, depth 0..1)
float menuDetailDepth(vec2 tc)
{
	float n = lens.x;
	float f = lens.y;
	float ndc = texture(sceneDepth, menuDetailUv(tc)).r * 2.0 - 1.0;
	return 2.0 * f * n / ((f + n) - ndc * (f - n));
}

// View-space position of a pixel (texCoords) at a view depth (the projection's lens shift undone)
vec3 menuDetailPosition(vec2 tc, float z)
{
	vec2 ndc = tc * 2.0 - 1.0;
	ndc.y *= MENU_NDC_Y_SIGN;
	return vec3((ndc - proj.zw) * z / proj.xy, z);
}

// The normal at a pixel (px is one pixel, in texCoords), from the smoother neighbor on each axis
vec3 menuDetailNormal(vec2 tc, vec2 px, float z, vec3 p)
{
	float zl = menuDetailDepth(tc - vec2(px.x, 0.0));
	float zr = menuDetailDepth(tc + vec2(px.x, 0.0));
	float zd = menuDetailDepth(tc - vec2(0.0, px.y));
	float zu = menuDetailDepth(tc + vec2(0.0, px.y));
	vec3 dx = (abs(zr - z) < abs(z - zl)) ? menuDetailPosition(tc + vec2(px.x, 0.0), zr) - p : p - menuDetailPosition(tc - vec2(px.x, 0.0), zl);
	vec3 dy = (abs(zu - z) < abs(z - zd)) ? menuDetailPosition(tc + vec2(0.0, px.y), zu) - p : p - menuDetailPosition(tc - vec2(0.0, px.y), zd);
	vec3 n = cross(dx, dy);
	float nLength = length(n);
	n = (nLength > 1e-12) ? n / nLength : vec3(0.0, 0.0, -1.0);   // (never normalize a zero: a NaN)
	return (dot(n, p) > 0.0) ? -n : n;
}

// Contact shading, the obscurance (0..1) at a pixel, from samples on a golden-angle spiral over a disc of the radius
// (world units). The spiral differs on each pixel of a 2x2 block (`cell`), for a dither the later passes soften.
float menuDetailObscurance(vec2 tc, vec2 px, float z, vec3 p, vec3 n, vec2 fragCoord)
{
	float radius = lens.z;
	float radiusPx = clamp(radius * params.z / z, 2.0 * params.w, 64.0 * params.w);
	vec2 cell = mod(floor(fragCoord), 2.0);
	float cellIndex = cell.x * 2.0 + cell.y;
	float spin = cellIndex * 1.5707963 + 0.3;
	float bias = 0.04 * radius;
	float obscurance = 0.0;
	for (int i = 0; i < 12; ++i)
	{
		float fi = float(i);
		float a = spin + fi * 2.39996323;
		vec2 o = vec2(cos(a), sin(a)) * (radiusPx * sqrt((fi + 0.25 * cellIndex + 0.125) / 12.0)) * px;
		vec3 q = menuDetailPosition(tc + o, menuDetailDepth(tc + o));
		vec3 v = q - p;
		float vv = dot(v, v);
		// (only what is within the radius: not the far wall behind an edge)
		float within = 1.0 - smoothstep(0.6 * radius * radius, radius * radius, vv);
		obscurance += max(dot(v, n) - bias, 0.0) / (vv + 0.02 * radius * radius) * within;
	}
	return clamp(obscurance * radius / 6.0, 0.0, 1.0);
}
