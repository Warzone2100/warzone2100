// Point lights on smoke, rain and snow
// NOTE: Include srgb.glsl, a uniform block with modelUVLightmapMatrix and smoke_light_grid.glsl, and smoke_pointlights.glsl first

// The same from every direction, because smoke scatters light
vec3 smokePointLightAt(sampler2D lightmap, vec3 at, bool linearLighting)
{
	// The lightmap has the lights when per-pixel lighting is off. Otherwise, the light lists have them.
	vec3 light = textureLod(lightmap, (modelUVLightmapMatrix * vec4(at.x, 0.0, at.z, 1.0)).xy, 0.0).rgb;
	if (linearLighting)
	{
		light = wzSrgbToLinear(light);
	}

	ivec2 list = wzLightList(at);
	for (int i = list.x; i < list.x + list.y; ++i)
	{
		int lightIndex = wzLightIndex(i);
		vec4 positionAndInverseRangeSq = wzLightPositionAndInverseRangeSq(lightIndex);
		vec3 fromLight = at - positionAndInverseRangeSq.xyz * vec3(1.0, 1.0, -1.0);
		float distanceSq = dot(fromLight, fromLight);
		if (distanceSq * positionAndInverseRangeSq.w >= 1.0)
		{
			continue;
		}
		vec4 colorAndIntensity = wzLightColorAndIntensity(lightIndex);
		float energy = pointLightEnergyAtPosition(distanceSq, positionAndInverseRangeSq.w) * colorAndIntensity.w;
		vec4 coneAxisAndOffset = wzLightConeAxisAndOffset(lightIndex);
		energy *= pointLightConeFactor(fromLight * inversesqrt(max(distanceSq, 1e-4)), coneAxisAndOffset * vec4(1.0, 1.0, -1.0, 1.0));
		light += colorAndIntensity.rgb * energy;
	}

	// Limits the sum of many lights
	const float MOST = 1.2;
	float brightest = max(max(light.r, max(light.g, light.b)), 1e-4);
	return light * (MOST * (1.0 - exp(-brightest / MOST)) / brightest);
}
