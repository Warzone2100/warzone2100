// Shared by the OpenGL and Vulkan versions of smoke_resolve.frag

vec4 smokeSlicesAt(vec2 screenUv)
{
	return textureLod(smokeSlicesTexture, smokeScreenUv(screenUv, sliceUvScaleClamp), 0.0) / SMOKE_TARGET_SCALE;
}

// The haze, premultiplied. The ground texture has the ground's height in R, the density of the haze in G, the share of dust
// in B, and whether the height is known in A.
vec4 groundHaze(vec2 screenUv, float rawDepth)
{
	if (hazeParams.z <= 0.0 || rawDepth >= 1.0)
	{
		return vec4(0.0);
	}
	vec3 surface = smokeSurface(screenUv, rawDepth);
	vec3 toCamera = cameraPos.xyz - surface;
	float viewDistance = length(toCamera);
	toCamera /= viewDistance;
	float path = hazePath(toCamera);

	// The path is short, so the wind and the light are read once in the middle of it
	vec3 middle = surface + toCamera * (path * 0.5);
	vec2 middleMap = vec2(middle.x, -middle.z);
	vec4 wind = textureLod(windTexture, (middleMap - windWindow.xy) * windWindow.zw, 0.0) * (255.0 / 127.0) - (128.0 / 127.0);
	vec2 drifted = cameraRight.w * vec2(0.0021, -0.0013) - (wind.zw * hazeColor.w + wind.xy * drawParams.z) * 0.0011;

	const int STEPS = 3;
	float thickness = 0.0;
	float dust = 0.0;
	for (int i = 0; i < STEPS; ++i)
	{
		vec3 at = surface + toCamera * (path * (float(i) + 0.5) / float(STEPS));
		vec2 mapPosition = vec2(at.x, -at.z);
		vec3 ground = textureLod(groundAirTexture, (mapPosition - groundWindow.xy) * groundWindow.zw, 0.0).rgb;
		if (ground.g <= 0.0)
		{
			continue;
		}
		float height = (at.y - ground.r * hazeParams.w) / hazeParams.x;
		float noise = dot(smokeNoise(smokeNoiseTexture, mapPosition * 0.0011 + drifted), vec2(0.65, 0.35));
		float density = ground.g * (1.0 - smoothstep(0.0, 1.0, height)) * smoothstep(0.15, 0.75, noise + ground.g * 0.25);
		thickness += density;
		dust += density * ground.b;
	}
	thickness *= 1.0 - 0.75 * clamp(length(wind.xy) * 2.5, 0.0, 1.0);
	if (thickness <= 0.001)
	{
		return vec4(0.0);
	}
	vec3 light = textureLod(hazeLightTexture, (middleMap - groundWindow.xy) / (drawParams.w * vec2(textureSize(hazeLightTexture, 0))), 0.0).rgb;
	vec3 albedo = mix(hazeColor.rgb, dustColor.rgb, clamp(dust / thickness, 0.0, 1.0));
	float alpha = (1.0 - exp(-thickness * path * hazeParams.y / float(STEPS))) * hazeParams.z;
	return vec4(smokeFog(smokeSoftClip(albedo * (smokeMeanSkyLight() + light)), viewDistance) * alpha, alpha);
}

vec4 smokeResolved(vec2 screenUv)
{
	float rawDepth = textureLod(prepassDepth, smokeScreenUv(screenUv, depthUvScaleClamp), 0.0).r;
	vec4 result = groundHaze(screenUv, rawDepth);

	vec4 slices = smokeSlicesAt(screenUv);
	if (dot(slices, vec4(1.0)) < 0.01)
	{
		return result;
	}

	// Slopes of all four slices at once
	vec2 texel = depthParams.zw * vec2(1.5, 1.5 * fogRange.z);
	vec4 slopeX = smokeSlicesAt(screenUv + vec2(texel.x, 0.0)) - smokeSlicesAt(screenUv - vec2(texel.x, 0.0));
	vec4 slopeY = smokeSlicesAt(screenUv + vec2(0.0, texel.y)) - smokeSlicesAt(screenUv - vec2(0.0, texel.y));
	// Smoke toward the sun shades it
	vec2 towardsSun = vec2(dot(sunDirection.xyz, cameraRight.xyz), dot(sunDirection.xyz, cameraUp.xyz));
	float shading = exp(-0.4 * dot(smokeSlicesAt(screenUv + towardsSun * vec2(0.02, 0.02 * fogRange.z)), vec4(1.0)));

	vec4 tint = textureLod(smokeTintTexture, smokeScreenUv(screenUv, tintUvScaleClamp), 0.0);
	vec3 litColor = tint.rgb / max(tint.a, 1e-3);
	vec3 meanLight = max(smokeMeanSkyLight(), vec3(1e-3));
	vec3 towardsCamera = cross(cameraUp.xyz, cameraRight.xyz);
	float smoke = 0.0;
	for (int i = 3; i >= 0; --i)
	{
		float alpha = 1.0 - exp(-slices[i]);
		if (alpha < 0.002)
		{
			continue;
		}
		vec3 normal = normalize(towardsCamera * 0.55 - (cameraRight.xyz * slopeX[i] + cameraUp.xyz * slopeY[i]) * 1.6);
		vec3 rgb = smokeSoftClip(litColor * (smokeSkyLight(normal, 0.35 + 0.65 * shading) / meanLight));
		rgb = smokeFog(rgb, (sliceParams.x + float(i) * sliceParams.z) / cameraPos.w);
		result = vec4(rgb * alpha, alpha) + result * (1.0 - alpha);
		smoke = alpha + smoke * (1.0 - alpha);
	}
	return result * min(1.0, sunDirection.w / max(smoke, 1e-3));
}
