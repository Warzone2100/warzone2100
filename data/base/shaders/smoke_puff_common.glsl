// Shared by the OpenGL and Vulkan versions of smoke_slices.frag and smoke_tint.frag

// Thickness at `corner` of the quad (-1 to 1), like a ball with a soft edge
float smokePuffBall(vec2 corner)
{
	float inside = max(0.0, 1.0 - dot(corner, corner));
	return inside * sqrt(inside);
}

#ifdef SMOKE_SLICES
// The thickness, divided between the two slices nearest to the puff's depth
vec4 smokePuffSlices(vec2 fragCoord)
{
	float ball = smokePuffBall(puff.xy);
	if (ball <= 0.0)
	{
		return vec4(0.0);
	}
	// Each puff has its own part of the noise, which wears away its thin parts first
	float angle = puff.z * 40.0 + cameraRight.w * 0.05;
	vec2 turned = mat2(cos(angle), sin(angle), -sin(angle), cos(angle)) * puff.xy;
	vec2 noiseUv = turned * (0.10 + radius * 0.0007) + vec2(puff.z * 13.0, puff.z * 29.0);
	float noise = dot(smokeNoise(smokeNoiseTexture, noiseUv), vec2(0.65, 0.35));
	float thickness = puff.w * ball * smoothstep(0.12, 0.62, noise + ball * 0.45 - 0.18);

	vec2 screenUv = fragCoord * depthParams.zw;
	float sceneDepth = wzGetViewZ(textureLod(prepassDepth, smokeScreenUv(screenUv, depthUvScaleClamp), 0.0).r, depthParams.xy);
	thickness *= smokeInFront(sceneDepth, viewDepth, radius * 0.8 * cameraPos.w);

	float slice = clamp((viewDepth - sliceParams.x) * sliceParams.y, 0.0, 3.0);
	vec4 share = max(vec4(0.0), 1.0 - abs(vec4(slice) - vec4(0.0, 1.0, 2.0, 3.0)));
	return share * (thickness * SMOKE_TARGET_SCALE);
}
#endif

#ifdef SMOKE_TINT
vec4 smokePuffTint()
{
	float weight = puff.z * smokePuffBall(puff.xy) * SMOKE_TARGET_SCALE;
	return vec4(litColor * weight, weight);
}
#endif
