// Shared by the OpenGL and Vulkan versions of smoke_trail.frag

vec4 smokeTrailColor(vec2 fragCoord)
{
	float across = ribbon.x;
	float radius = ribbon.z;
	float opacity = look.x;
	float kind = look.z;

	vec2 screenUv = fragCoord * depthParams.zw;
	float sceneDepth = wzGetViewZ(textureLod(prepassDepth, smokeScreenUv(screenUv, depthUvScaleClamp), 0.0).r, depthParams.xy);
	float depth = ribbon.w;
	// Puffs are shaded in another pass, so the ones in front have to hide the trail here
	vec4 slices = textureLod(smokeSlicesTexture, smokeScreenUv(screenUv, sliceUvScaleClamp), 0.0) / SMOKE_TARGET_SCALE;
	float letThrough = smokeSlicesLetThrough(slices, depth);

	if (kind > 0.25 && kind < 0.75)
	{
		// The shadow on the ground, but not on objects or past an edge
		float bulge = max(0.0, 1.0 - across * across - look.w * look.w);
		float offGround = abs(sceneDepth - depth) / (70.0 * cameraPos.w);
		return vec4(0.0, 0.0, 0.0, opacity * letThrough * bulge * (1.0 - smoothstep(0.4, 1.0, offGround)));
	}

	if (kind >= 0.75)
	{
		// The glow around a projectile
		float strength = max(0.0, 1.0 - length(vec2(across, ribbon.y)));
		vec3 glow = lightColor * strength * strength + vec3(1.0, 0.93, 0.8) * smoothstep(0.72, 0.95, strength);
		glow *= opacity * letThrough * smokeInFront(sceneDepth, depth, radius * cameraPos.w);
		return vec4(cameraUp.w > 0.5 ? wzSrgbToLinear(min(glow, vec3(1.0))) : glow, 0.0);
	}

	// A tube, worn away by noise as it ages
	float bulge = sqrt(max(0.0, 1.0 - across * across - look.w * look.w));
	float aged = clamp(1.0 - opacity, 0.0, 1.0);
	vec2 noiseUv = vec2(ribbon.y * 0.0022 + look.y * 7.0, across * radius * 0.0055 + look.y * 3.0);
	vec2 grain = smokeNoise(smokeNoiseTexture, noiseUv);
	float noise = grain.x * 0.6 + grain.y * 0.4;
	float thickness = bulge * bulge * opacity * smoothstep(0.0, 0.42, noise * 1.5 + bulge * 0.42 - 0.72 - aged * 0.12 - acrossDirection.w * 0.9) * 2.3;
	thickness *= smokeInFront(sceneDepth, depth, radius * cameraPos.w);

	float alpha = min(1.0 - exp(-thickness), sunDirection.w) * letThrough;
	if (alpha < 0.004)
	{
		return vec4(0.0);
	}
	vec3 toCamera = cameraPos.xyz - worldPos;
	float viewDistance = length(toCamera);
	vec3 normal = normalize(normalize(acrossDirection.xyz) * (across + (grain.y - 0.5) * aged) + toCamera / viewDistance * (bulge + 0.05));
	vec3 rgb = smokeSoftClip(trailAlbedo.rgb * (smokeSkyLight(normal, 1.0) + lightColor));
	return vec4(smokeFog(rgb, viewDistance) * alpha, alpha);
}
