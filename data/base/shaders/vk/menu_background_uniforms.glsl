// Design Bay (menu scene) background uniforms (Vulkan) - matches gfx_api::MenuBackgroundConstants
layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 InvViewProj;
	mat4 ViewProj;
	mat4 ShadowMatrix;
	vec4 CameraPos;
	vec4 KeyDir;      // xyz = direction to the key light, w = 1 when the shadow atlas is bound
	vec4 KeyColor;
	vec4 SkyTop;
	vec4 SkyHorizon;
	vec4 FloorColor;
	vec4 GridColor;   // rgb, a = grid cell size
	vec4 FogColor;
	vec4 params;      // x = time, y = pad radius, z = fog density, w = light shaft intensity (without volumetrics)
	vec4 params2;     // x = vignette, y = dim, z = output linear
	vec4 contact;     // xyz = contact shadow center, w = radius
	vec4 shaft;       // xyz = light shaft apex, w = cone half-angle tangent
	vec4 viewport;    // x = ring pulse, y = AO strength, z = seconds since the hex pulse (< 0: none), w = shadow strength
	vec4 FloorParams; // x = reflectivity (0: none drawn), y = 1: clear only, z = gloss, w = 1: the haze has its own pass
	vec4 ReflectionUv[2];  // (the glossy floor) uv scale and clamp of the reflection and its blur
	vec4 ReflectionParams; // x = height at which the reflection is fully blurred, y = blur at contact
	vec4 FloorShadowUv;    // the floor's shadows from their half resolution pass (x > 0: with it): uv scale and clamp
	vec4 Contacts[4];      // more contact shadows (several units): as contact, w = 0: none
	vec4 Ring;             // a ring around a unit (a highlight): xz = center, y = intensity (0: none), w = radius
	// Lighting (gfx_api::MenuLightingConstants)
	vec4 ShadowParams;
	vec4 Atlas;
	vec4 DomeTile;
	vec4 DomeParams;
	vec4 DomeCenter;
	vec4 PointPos;
	vec4 PointColor;
	vec4 PointPos2;
	vec4 PointColor2;
	vec4 Volume;
	vec4 VolumeColor;
	vec4 Beam;
	vec4 Sweep;
	vec4 SweepCenter;
	vec4 SweepColor;
	vec4 Haze;
	vec4 Cookie;
	vec4 SkyReach;
	vec4 DomeDirs[32];
#ifdef MENU_BACKGROUND_UNIFORMS_EXTRA
	MENU_BACKGROUND_UNIFORMS_EXTRA
#endif
};
