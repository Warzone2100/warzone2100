// Design Bay (menu scene) shared helpers

#ifndef WZ_MENU_COMMON_GLSL
#define WZ_MENU_COMMON_GLSL

// The menu scene lights in display space (as the classic model lighting does), and converts for a linear target
vec3 menuSrgbToLinear(vec3 c)
{
	c = max(c, vec3(0.0));
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 menuLinearToSrgb(vec3 c)
{
	c = max(c, vec3(0.0));
	return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

float menuHash13(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}

float menuHash12(vec2 p)
{
	vec3 p3 = fract(vec3(p.xyx) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.x + p3.y) * p3.z);
}

// Smooth value noise in [0, 1]
float menuNoise3(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	float n000 = menuHash13(i);
	float n100 = menuHash13(i + vec3(1.0, 0.0, 0.0));
	float n010 = menuHash13(i + vec3(0.0, 1.0, 0.0));
	float n110 = menuHash13(i + vec3(1.0, 1.0, 0.0));
	float n001 = menuHash13(i + vec3(0.0, 0.0, 1.0));
	float n101 = menuHash13(i + vec3(1.0, 0.0, 1.0));
	float n011 = menuHash13(i + vec3(0.0, 1.0, 1.0));
	float n111 = menuHash13(i + vec3(1.0, 1.0, 1.0));
	return mix(mix(mix(n000, n100, f.x), mix(n010, n110, f.x), f.y),
	           mix(mix(n001, n101, f.x), mix(n011, n111, f.x), f.y), f.z);
}

float menuFbm3(vec3 p)
{
	return 0.6 * menuNoise3(p) + 0.3 * menuNoise3(p * 2.03 + vec3(17.1)) + 0.1 * menuNoise3(p * 4.11 + vec3(5.3));
}

#endif
