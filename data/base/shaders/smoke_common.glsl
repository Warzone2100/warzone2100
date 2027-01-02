// How smoke and haze look, shared by the atmosphere passes
// NOTE: Include srgb.glsl and the uniform block (smoke_frame.glsl) first

// Leaves room to add up thicknesses above 1 in 8 bit targets
const float SMOKE_TARGET_SCALE = 0.25;

vec2 smokeScreenUv(vec2 screenUv, vec4 uvScaleClamp)
{
	return clamp(screenUv * uvScaleClamp.xy, vec2(0.0), uvScaleClamp.zw);
}

// World position of a depth buffer sample
vec3 smokeSurface(vec2 screenUv, float rawDepth)
{
	vec4 position = invViewProjectionMatrix * vec4((screenUv * 2.0 - 1.0) * vec2(1.0, fogRange.z), rawDepth * 2.0 - 1.0, 1.0);
	return position.xyz / position.w;
}

// Length of the view ray's path through the haze, limited for low views
float hazePath(vec3 toCamera)
{
	return hazeParams.x / max(toCamera.y, 0.3);
}

// Two channels of tileable noise, the second one finer
vec2 smokeNoise(sampler2D noise, vec2 uv)
{
	return textureLod(noise, uv, 0.0).rg;
}

// Light from the sky and the sun on smoke whose surface faces `normal`, wrapped around to the side facing away
vec3 smokeSkyLight(vec3 normal, float sunReaching)
{
	const float wrap = 0.35;
	float sun = max(0.0, (dot(normal, sunDirection.xyz) + wrap) / (1.0 + wrap));
	return ambientLight.rgb * (0.75 + 0.35 * normal.y) + sunLight.rgb * (sun * sunReaching);
}

// Average of smokeSkyLight()
vec3 smokeMeanSkyLight()
{
	return ambientLight.rgb * 0.85 + sunLight.rgb * 0.5;
}

// Compresses colors above `knee` so that they stay below 1, keeping their hue
vec3 smokeSoftClip(vec3 color)
{
	const float knee = 0.6;
	float peak = max(color.r, max(color.g, color.b));
	if (peak <= knee)
	{
		return color;
	}
	return color * ((knee + (1.0 - knee) * (1.0 - exp((knee - peak) / (1.0 - knee)))) / peak);
}

// Share of something at `depth` with this `radius` that is in front of the scene. It also softens where smoke meets the ground.
float smokeInFront(float sceneDepth, float depth, float radius)
{
	return clamp((sceneDepth - depth) / max(radius, 1e-3) * 0.5 + 0.5, 0.0, 1.0);
}

vec3 smokeFog(vec3 rgb, float viewDistance)
{
	if (fogColor.a < 0.5)
	{
		return rgb;
	}
	float amount = clamp((viewDistance - fogRange.x) / max(fogRange.y - fogRange.x, 1e-6), 0.0, 1.0);
	if (cameraUp.w > 0.5)
	{
		return wzSrgbToLinear(mix(wzLinearToSrgb(rgb), wzLinearToSrgb(fogColor.rgb), amount));
	}
	return mix(rgb, fogColor.rgb, amount);
}

// Share of the light from `depth` that passes through the smoke slices in front of it
float smokeSlicesLetThrough(vec4 slices, float depth)
{
	vec4 inFront = clamp(vec4((depth - sliceParams.x) * sliceParams.y + 0.5) - vec4(0.0, 1.0, 2.0, 3.0), 0.0, 1.0);
	return exp(-dot(slices, inFront));
}
