// Design Bay (menu scene) model uniforms (Vulkan) - matches gfx_api::MenuShowcaseConstants
layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
	mat4 ModelMatrix;
	mat4 NormalMatrix;
	mat4 ShadowMatrix;  // world -> key light shadow uv + depth
	vec4 CameraPos;
	vec4 KeyDir;        // xyz = direction to the key light, w = 1 when the shadow atlas is bound (2: lit more simply)
	vec4 KeyColor;      // rgb, a = wrap
	vec4 FillDir;
	vec4 FillColor;
	vec4 RimColor;      // rgb, a = rim exponent
	vec4 SkyAmbient;    // rgb, a = studio environment (softbox) strength
	vec4 GroundAmbient; // rgb, a = ambient strength
	vec4 TeamColour;
	vec4 params;        // x = materialize, y = hologram, z = alpha, w = flash
	vec4 params2;       // x = time, y = dissolve edge width, z = clip plane enabled, w = AO strength
	vec4 ClipPlane;
	vec4 HoloColor;     // rgb, a = scanline frequency
	vec4 flags;         // x = tcmask, y = normal map, z = specular map, w = has tangents
	vec4 flags2;        // x = albedo is linear, y = output linear, z = dissolve seed, w = mirrored (floor reflection)
	vec4 Material;      // x = micro detail, y = derived bump height, z = derived material amount, w = damage
	vec4 Extra;         // x = reflection fade height, y = volumetric on this draw, z = ember glow, w = distance haze
	vec4 Tint;          // rgb = a metal finish's color (gold), a = amount
	vec4 Emissive;      // rgb = glow, a = 1: only the bright texels glow
	vec4 FlashColor;    // rgb = the lock-on flash's color, a = amount
	vec4 Slice;         // fabrication: x = 1 below the plane, -1 above it (0 = all), y = the plane's height, z = glow width
	// Lighting (gfx_api::MenuLightingConstants)
	vec4 ShadowParams;  // x = normal offset, y = depth bias, z = blocker search radius (key uv), w = penumbra per depth unit
	vec4 Atlas;         // xy = key region uv scale, zw = 1 / atlas size
	vec4 DomeTile;      // xy = dome region uv origin, zw = tile uv size
	vec4 DomeParams;    // x = count, y = columns, z = depth half range, w = normal offset
	vec4 DomeCenter;    // xyz, w = orthographic half extent
	vec4 PointPos;      // xyz, w = radius (0 = off)
	vec4 PointColor;    // rgb
	vec4 PointPos2;     // a second local light (a VTOL's engines): xyz, w = radius (0 = off)
	vec4 PointColor2;   // rgb
	vec4 Volume;        // x = steps, y = density, z = phase g, w = height falloff
	vec4 VolumeColor;   // rgb, w = the beam's sky-visibility direction (its shadow)
	vec4 Beam;          // xyz = point on the beam axis, w = radius
	vec4 Sweep;         // a light sweep: xyz = direction, w = position along it (from SweepCenter)
	vec4 SweepCenter;   // xyz = the unit's center, w = half width (0 = none)
	vec4 SweepColor;
	vec4 Haze;          // x = noise amount, y = frequency, z = drift speed, w = time
	vec4 Cookie;        // x = pattern (0 none, 1 slats, 2 grid), y = stripes, z = softness, w = depth
	vec4 SkyReach;      // the sky occlusion fades out from x to y (world, from DomeCenter), y = 0: everywhere
	vec4 DomeDirs[32];
};
