// Shared by the OpenGL and Vulkan versions of smoke_resolve.frag

vec4 smokeSlicesAt(vec2 screenUv)
{
	return textureLod(smokeSlicesTexture, smokeScreenUv(screenUv, sliceUvScaleClamp), 0.0) / SMOKE_TARGET_SCALE;
}

vec4 smokeResolved(vec2 screenUv)
{
	vec4 slices = smokeSlicesAt(screenUv);
	if (dot(slices, vec4(1.0)) < 0.01)
	{
		return vec4(0.0);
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
	vec4 result = vec4(0.0);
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
	}
	return result * min(1.0, sunDirection.w / max(result.a, 1e-3));
}
