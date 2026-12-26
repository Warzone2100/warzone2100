// common shadow map functions shared by terrainDecails.frag / tcmask_instanced.frag shaders

// Set to 1 for targets without sampler border colors
#ifndef WZ_EMULATE_SAMPLER_BORDER
#define WZ_EMULATE_SAMPLER_BORDER 0
#endif

// Shadow map lookup with depth comparison (1.0 where lit).
// Outside the map it returns the sampler's opaque white border.
// (When emulated, the border is applied after the lookup, which must stay in uniform control flow.)
float wzShadowTexture(vec4 uvLayerDepthRef)
{
	float lit = texture( shadowMap, uvLayerDepthRef );
#if WZ_EMULATE_SAMPLER_BORDER
	bool outsideMap = any(lessThan(uvLayerDepthRef.xy, vec2(0.0))) || any(greaterThan(uvLayerDepthRef.xy, vec2(1.0)));
	lit = outsideMap ? 1.0 : lit;
#endif
	return lit;
}

float getShadowMapDepthComp(vec2 base_uv, float u, float v, vec2 shadowMapSizeInv, int cascadeIndex, float z)
{
	vec2 uv = base_uv + vec2(u, v) * shadowMapSizeInv;
	return wzShadowTexture( vec4(uv, cascadeIndex, z) );
}

float wzApplyContactVisibility(float sunVisibility)
{
	if (WZ_CONTACT_SHADOWS != 0)
	{
		vec2 csUv = gl_FragCoord.xy / vec2(float(viewportWidth), float(viewportHeight));
		csUv = clamp(csUv * contactShadowUvScaleClamp.xy, vec2(0.0), contactShadowUvScaleClamp.zw);
		// Same sun as the cascades. Lift the mask into that [0.5, 1] range, then take the darker estimate.
		float contact = mix(0.5, 1.0, clamp(texture(contactShadowTex, csUv).r, 0.0, 1.0));
		return min(sunVisibility, contact);
	}
	return sunVisibility;
}

// Must match CASCADE_BLEND in shadowcascades.cpp
#define WZ_SHADOW_CASCADE_BLEND 0.1

float getShadowCascadeVisibility(int cascadeIndex, vec3 fragPosModelSpace, float bias)
{
	vec4 shadowPos = ShadowMapMVPMatrix[cascadeIndex] * vec4(fragPosModelSpace, 1.0);
	vec3 pos = shadowPos.xyz / shadowPos.w;

	float visibility = 0.f;

	if (WZ_SHADOW_MODE == 1)
	{
		// Optimized PCF algorithm
		// See: https://therealmjp.github.io/posts/shadow-maps/
		// And: http://www.ludicon.com/castano/blog/articles/shadow-mapping-summary-part-1/

		vec2 shadowMapSize = vec2(float(ShadowMapSize), float(ShadowMapSize));

		float lightDepth = pos.z;

		lightDepth += bias;

		vec2 uv = pos.xy * shadowMapSize; // 1 unit - 1 texel

		vec2 shadowMapSizeInv = 1.0 / shadowMapSize;

		vec2 base_uv;
		base_uv.x = floor(uv.x + 0.5);
		base_uv.y = floor(uv.y + 0.5);

		float s = (uv.x + 0.5 - base_uv.x);
		float t = (uv.y + 0.5 - base_uv.y);

		base_uv -= vec2(0.5, 0.5);
		base_uv *= shadowMapSizeInv;

		float sum = 0;

		if (WZ_SHADOW_FILTER_SIZE <= 3)
		{
			// 3x3

			float uw0 = (3 - 2 * s);
			float uw1 = (1 + 2 * s);

			float u0 = (2 - s) / uw0 - 1;
			float u1 = s / uw1 + 1;

			float vw0 = (3 - 2 * t);
			float vw1 = (1 + 2 * t);

			float v0 = (2 - t) / vw0 - 1;
			float v1 = t / vw1 + 1;

			sum += uw0 * vw0 * getShadowMapDepthComp(base_uv, u0, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw0 * getShadowMapDepthComp(base_uv, u1, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw0 * vw1 * getShadowMapDepthComp(base_uv, u0, v1, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw1 * getShadowMapDepthComp(base_uv, u1, v1, shadowMapSizeInv, cascadeIndex, lightDepth);

			visibility = sum * 1.0f / 16;

		} // (WZ_SHADOW_FILTER_SIZE <= 3)

		if (WZ_SHADOW_FILTER_SIZE > 3 && WZ_SHADOW_FILTER_SIZE <= 5)
		{
			// 5x5

			float uw0 = (4 - 3 * s);
			float uw1 = 7;
			float uw2 = (1 + 3 * s);

			float u0 = (3 - 2 * s) / uw0 - 2;
			float u1 = (3 + s) / uw1;
			float u2 = s / uw2 + 2;

			float vw0 = (4 - 3 * t);
			float vw1 = 7;
			float vw2 = (1 + 3 * t);

			float v0 = (3 - 2 * t) / vw0 - 2;
			float v1 = (3 + t) / vw1;
			float v2 = t / vw2 + 2;

			sum += uw0 * vw0 * getShadowMapDepthComp(base_uv, u0, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw0 * getShadowMapDepthComp(base_uv, u1, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw0 * getShadowMapDepthComp(base_uv, u2, v0, shadowMapSizeInv, cascadeIndex, lightDepth);

			sum += uw0 * vw1 * getShadowMapDepthComp(base_uv, u0, v1, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw1 * getShadowMapDepthComp(base_uv, u1, v1, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw1 * getShadowMapDepthComp(base_uv, u2, v1, shadowMapSizeInv, cascadeIndex, lightDepth);

			sum += uw0 * vw2 * getShadowMapDepthComp(base_uv, u0, v2, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw2 * getShadowMapDepthComp(base_uv, u1, v2, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw2 * getShadowMapDepthComp(base_uv, u2, v2, shadowMapSizeInv, cascadeIndex, lightDepth);

			visibility = sum * 1.0f / 144;

		} // (WZ_SHADOW_FILTER_SIZE > 3 && WZ_SHADOW_FILTER_SIZE <= 5)

		if (WZ_SHADOW_FILTER_SIZE > 5)
		{
			// 7x7

			float uw0 = (5 * s - 6);
			float uw1 = (11 * s - 28);
			float uw2 = -(11 * s + 17);
			float uw3 = -(5 * s + 1);

			float u0 = (4 * s - 5) / uw0 - 3;
			float u1 = (4 * s - 16) / uw1 - 1;
			float u2 = -(7 * s + 5) / uw2 + 1;
			float u3 = -s / uw3 + 3;

			float vw0 = (5 * t - 6);
			float vw1 = (11 * t - 28);
			float vw2 = -(11 * t + 17);
			float vw3 = -(5 * t + 1);

			float v0 = (4 * t - 5) / vw0 - 3;
			float v1 = (4 * t - 16) / vw1 - 1;
			float v2 = -(7 * t + 5) / vw2 + 1;
			float v3 = -t / vw3 + 3;

			sum += uw0 * vw0 * getShadowMapDepthComp(base_uv, u0, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw0 * getShadowMapDepthComp(base_uv, u1, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw0 * getShadowMapDepthComp(base_uv, u2, v0, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw3 * vw0 * getShadowMapDepthComp(base_uv, u3, v0, shadowMapSizeInv, cascadeIndex, lightDepth);

			sum += uw0 * vw1 * getShadowMapDepthComp(base_uv, u0, v1, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw1 * getShadowMapDepthComp(base_uv, u1, v1, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw1 * getShadowMapDepthComp(base_uv, u2, v1, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw3 * vw1 * getShadowMapDepthComp(base_uv, u3, v1, shadowMapSizeInv, cascadeIndex, lightDepth);

			sum += uw0 * vw2 * getShadowMapDepthComp(base_uv, u0, v2, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw2 * getShadowMapDepthComp(base_uv, u1, v2, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw2 * getShadowMapDepthComp(base_uv, u2, v2, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw3 * vw2 * getShadowMapDepthComp(base_uv, u3, v2, shadowMapSizeInv, cascadeIndex, lightDepth);

			sum += uw0 * vw3 * getShadowMapDepthComp(base_uv, u0, v3, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw1 * vw3 * getShadowMapDepthComp(base_uv, u1, v3, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw2 * vw3 * getShadowMapDepthComp(base_uv, u2, v3, shadowMapSizeInv, cascadeIndex, lightDepth);
			sum += uw3 * vw3 * getShadowMapDepthComp(base_uv, u3, v3, shadowMapSizeInv, cascadeIndex, lightDepth);

			visibility = sum * 1.0f / 2704;

		} // (WZ_SHADOW_FILTER_SIZE > 5)

	} // (WZ_SHADOW_MODE == 1)

	if (WZ_SHADOW_MODE == 2)
	{
		// PCF

		visibility = wzShadowTexture( vec4(pos.xy, cascadeIndex, (pos.z+bias)) );

		if (WZ_SHADOW_FILTER_SIZE >= 2)
		{
			const float edgeVal = 0.5+float((WZ_SHADOW_FILTER_SIZE-2)/2);
			const float startVal = -edgeVal;
			const float endVal = edgeVal + 0.5;
			const float texelIncrement = 1.0/float(ShadowMapSize);
			const float visibilityIncrement = 0.5 / WZ_SHADOW_FILTER_SIZE;
			for (float y=startVal; y<endVal; y+=1.0)
			{
				for (float x=startVal; x<endVal; x+=1.0)
				{
					visibility -= visibilityIncrement*(1.0-wzShadowTexture( vec4(pos.xy + vec2(x*texelIncrement, y*texelIncrement), cascadeIndex, (pos.z+bias)) ));
				}
			}
		} // (WZ_SHADOW_FILTER_SIZE >= 2)
	} // (WZ_SHADOW_MODE == 2)

	return clamp(visibility, 0.5, 1.0); //to-do: min value must be the value of final ambient component
}

float getShadowVisibility(vec3 fragPosModelSpace, vec3 fragPosViewSpace, float NdotL, float offset)
{
	if (WZ_SHADOW_MODE == 0 || WZ_SHADOW_FILTER_SIZE == 0)
	{
		// no shadow-mapping
		return wzApplyContactVisibility(1.0);
	}
	else
	{
		// Shadow Mapping

		float depthValue = abs(fragPosViewSpace.z); // linear, like the splits

		int cascadeIndex = 0;
		float splitDepth = ShadowMapCascadeSplits.x;
	//	for (int i = 0; i < WZ_SHADOW_CASCADES_COUNT - 1; ++i)
	//	{
	//		if (depthValue >= ShadowMapCascadeSplits[i])
	//		{
	//			cascadeIndex = i + 1;
	//		}
	//	}
		// unrolled loop, using vec4 swizzles
		if (WZ_SHADOW_CASCADES_COUNT > 1)
		{
			if (depthValue >= ShadowMapCascadeSplits.x)
			{
				cascadeIndex = 1;
				splitDepth = ShadowMapCascadeSplits.y;
			}
		}
		if (WZ_SHADOW_CASCADES_COUNT > 2)
		{
			if (depthValue >= ShadowMapCascadeSplits.y)
			{
				cascadeIndex = 2;
				splitDepth = ShadowMapCascadeSplits.z;
			}
		}
		if (WZ_SHADOW_CASCADES_COUNT > 3)
		{
			if (depthValue >= ShadowMapCascadeSplits.z)
			{
				cascadeIndex = 3;
			}
		}

		float bias = (sqrt(1.0 - NdotL*NdotL) / NdotL) * offset; // should be faster than tan(acos(NdotL))

		float visibility = getShadowCascadeVisibility(cascadeIndex, fragPosModelSpace, bias);

		if (WZ_SHADOW_CASCADES_COUNT > 1)
		{
			int nextCascadeIndex = min(cascadeIndex + 1, int(WZ_SHADOW_CASCADES_COUNT) - 1);
			float blendStart = splitDepth * (1.0 - WZ_SHADOW_CASCADE_BLEND);
			float nextCascadeWeight = (nextCascadeIndex > cascadeIndex) ? clamp((depthValue - blendStart) / (splitDepth - blendStart), 0.0, 1.0) : 0.0;
#if !WZ_EMULATE_SAMPLER_BORDER // (see wzShadowTexture)
			if (nextCascadeWeight > 0.0)
#endif
			{
				visibility = mix(visibility, getShadowCascadeVisibility(nextCascadeIndex, fragPosModelSpace, bias), nextCascadeWeight);
			}
		}

		return wzApplyContactVisibility(visibility);
	}
}
