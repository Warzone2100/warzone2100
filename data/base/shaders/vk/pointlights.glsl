// See https://lisyarus.github.io/blog/graphics/2022/07/30/point-light-attenuation.html for explanation
// we want something that looks somewhat physically correct, but must absolutely be 0 past range
float pointLightEnergyAtPosition(float distanceSq, float rangeSq)
{
	float sqNormDist = distanceSq / rangeSq;
	float numerator = max(1.f - sqNormDist, 0.f);
	return numerator * numerator / ( 1.f + 2.f * sqNormDist);
}

// How much of the cone a fragment sits in.
// A cosOuter of -1 means the light has no cone (which is what every light without a direction carries), so this returns 1 and nothing changes.
// The inner edge is derived from the outer rather than stored, which keeps the transport to one vec4 per light and costs a constant.
float pointLightConeFactor(vec3 toFragment, vec4 directionAndCos)
{
	if (directionAndCos.w <= -1.f)
	{
		return 1.f;
	}
	// A wide falloff, because a hard rim on the ground makes a cone read as a hard beam rather than as something glowing.
	// (At 0.5 a 60 degree cone fades from about 40 degrees.)
	const float coneSoftness = 0.5f;
	float cosOuter = directionAndCos.w;
	float cosInner = mix(cosOuter, 1.f, coneSoftness);
	float alignment = dot(toFragment, directionAndCos.xyz);
	return smoothstep(cosOuter, cosInner, alignment);
}

vec4 processPointLight(vec3 pointLightVector, float distanceSq, float rangeSq, vec3 fragNormal, vec3 surfaceNormal, vec3 viewVector, vec4 albedo, float gloss, vec3 pointLightColor, float pointLightIntensity, vec4 pointLightDirectionAndCos)
{
	float inverseDistance = inversesqrt(max(distanceSq, 1e-8f));
	vec3 lightToFragment = -pointLightVector * inverseDistance;
	vec3 pointLightDir = pointLightVector * inverseDistance;

	float distanceFalloff = pointLightEnergyAtPosition(distanceSq, rangeSq);
	float coneFalloff = pointLightConeFactor(lightToFragment, pointLightDirectionAndCos);
	// A cone reaches as far as its range in every direction but lights only the part of that it points at,
	// so a fragment inside the range is often outside the cone. The falloff is exactly zero there.
	if (coneFalloff <= 0.f)
	{
		return vec4(0.f);
	}
	float energy = distanceFalloff * coneFalloff * pointLightIntensity;

	// For cone lights, have the spread lose its blue and then its green toward the rim and toward the edge of the cone.
	const vec3 coolestTint = vec3(1.f, 0.78f, 0.5f);
	float hasCone = (pointLightDirectionAndCos.w > -1.f) ? 1.f : 0.f;
	float coolness = hasCone * (1.f - distanceFalloff * coneFalloff);
	vec4 lightColor = vec4(pointLightColor * mix(vec3(1.f), coolestTint, coolness) * energy, 1.f); //to-do: pick average color from effect's texture
	//lightColor.rgb = mix(lightColor.rgb, (lightColor.rgb + 1.5)*energy*2, energy);

	// Normal mapped detail swings either side of unlit from one texel to the next once the light
	// comes in near parallel to the surface, because dot with the light is passing through zero.
	// A rough surface would shadow itself at that angle and read smoother instead of harsher,
	// so lean the shading normal back to the surface as the light flattens out. Nothing changes
	// above 30 degrees.
	float lightElevation = dot(surfaceNormal, pointLightDir);
	float grazing = 1.0 - smoothstep(0.0, 0.5, lightElevation);
	vec3 shadingNormal = normalize(mix(fragNormal, surfaceNormal, grazing));

	// Flattening alone would take most of the light with it, because at this angle the only reason the ground
	// was lit at all is texels tilting toward the light.
	// So: Wrap the flattened result slightly to put that brightness back (without the swing that came with it).
	const float grazingWrap = 0.15;
	float flatLambert = dot(shadingNormal, pointLightDir);
	float softenedLambert = max((flatLambert + grazingWrap) / (1.0 + grazingWrap), 0.0);
	float pointLightLambert = mix(max(dot(fragNormal, pointLightDir), 0.0), softenedLambert, grazing);
	vec3 pointLightHalfVec = normalize(pointLightDir + viewVector);
	// pow(..., 16.f) is four multiplies, and the base is already clamped into range
	float specBase = max(dot(shadingNormal, pointLightHalfVec), 0.f);
	float spec2 = specBase * specBase;
	float spec4 = spec2 * spec2;
	float spec8 = spec4 * spec4;
	float pointLightBlinn = min(spec8 * spec8, 1.f);
	return lightColor * (pointLightLambert * albedo + pointLightBlinn * gloss);
}

// Accessors for the light arrays. The loop below reads light data only through these.
#if WZ_LIGHT_TRANSPORT == 1
// A buffer texture carries one format, so the light vec4s share a float buffer at a
// stride of three texels and the light grid gets an integer buffer of its own.
uniform samplerBuffer lightDataBuffer;
uniform isamplerBuffer lightIndexBuffer;

vec4 wzLightPositionAndRange(int lightIndex)
{
	return texelFetch(lightDataBuffer, lightIndex * 3);
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return texelFetch(lightDataBuffer, lightIndex * 3 + 1);
}

vec4 wzLightDirectionAndCos(int lightIndex)
{
	return texelFetch(lightDataBuffer, lightIndex * 3 + 2);
}

int wzLightGridData(int position)
{
	return texelFetch(lightIndexBuffer, position).r;
}
#elif WZ_LIGHT_TRANSPORT == 2
// std430 packs both of these exactly as the buffer texture path lays them out
// Bindings sit above the texture ids in the same set, and must match the values in gfx_api_vk.cpp
layout(std430, set = WZ_LIGHT_DATA_SET, binding = 14) readonly buffer lightData { vec4 lights[]; };
layout(std430, set = WZ_LIGHT_DATA_SET, binding = 15) readonly buffer lightIndexData { int lightGridData[]; };

vec4 wzLightPositionAndRange(int lightIndex)
{
	return lights[lightIndex * 3];
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return lights[lightIndex * 3 + 1];
}

vec4 wzLightDirectionAndCos(int lightIndex)
{
	return lights[lightIndex * 3 + 2];
}

int wzLightGridData(int position)
{
	return lightGridData[position];
}
#else
vec4 wzLightPositionAndRange(int lightIndex)
{
	return PointLightsPositionAndRange[lightIndex];
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return PointLightsColorAndIntensity[lightIndex];
}

vec4 wzLightDirectionAndCos(int lightIndex)
{
	return PointLightsDirectionAndCos[lightIndex];
}

int wzLightIndex(int entryInLightList)
{
	return PointLightsIndex[entryInLightList / 4][entryInLightList % 4];
}
#endif

// The first entry and the length of the list of lights that may reach a fragment
// This expects that we have :
// - on the uniform block transport: bucketOffsetAndSize of ivec4[] and bucketDimensionUsed of int
// - on the others: lightGridArea and lightGridCellSize of ivec4
#if WZ_LIGHT_TRANSPORT == 0
ivec2 wzLightList(vec2 clipSpaceCoord, vec3 WorldFragPos)
{
	ivec2 bucket = ivec2(bucketDimensionUsed * clipSpaceCoord);
	int bucketId = min(bucket.y + bucket.x * bucketDimensionUsed, bucketDimensionUsed * bucketDimensionUsed - 1);
	return bucketOffsetAndSize[bucketId].xy;
}
#else
// See light_grid.h for the layout
ivec2 wzLightList(vec2 clipSpaceCoord, vec3 WorldFragPos)
{
	vec2 mapPos = WorldFragPos.xz * vec2(1., -1.);
	ivec2 cell = ivec2(floor(mapPos / float(lightGridCellSize.x))) - lightGridArea.xy;
	if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, lightGridArea.zw)))
	{
		return ivec2(0);
	}
	int header = (cell.y * lightGridArea.z + cell.x) * 2;
	int first = wzLightGridData(header);
	int lengthsAndSplit = wzLightGridData(header + 1);
	int groundLength = lengthsAndSplit & 0xFF;
	if (WorldFragPos.y < float(lengthsAndSplit >> 16))
	{
		return ivec2(first, groundLength);
	}
	return ivec2(first + groundLength, (lengthsAndSplit >> 8) & 0xFF);
}

int wzLightIndex(int entryInLightList)
{
	int pair = wzLightGridData(entryInLightList / 2);
	return ((entryInLightList & 1) == 0 ? pair : pair >> 16) & 0xFFFF;
}
#endif

// From blue through green and yellow to red, for up to 32 lights
vec4 wzLightHeat(int lightCount)
{
	float heat = min(float(lightCount) / 32.f, 1.f);
	vec3 color = vec3(smoothstep(0.25f, 0.5f, heat), smoothstep(0.f, 0.25f, heat) - smoothstep(0.5f, 1.f, heat), 1.f - smoothstep(0.25f, 0.5f, heat));
	return lightCount == 0 ? vec4(0.f) : vec4(color, 1.f);
}

// This function expects that we have the light accessors declared above.
// Everything here is in world space.
vec4 iterateOverAllPointLights(
	vec2 clipSpaceCoord,
	vec3 WorldFragPos,
	vec3 fragNormal,
	vec3 surfaceNormal,
	vec3 viewVector,
	vec4 albedo,
	float gloss
) {
	vec4 light = vec4(0);
	ivec2 lightList = wzLightList(clipSpaceCoord, WorldFragPos);
	if (WZ_POINT_LIGHT_ENABLED == 2)
	{
		return wzLightHeat(lightList.y);
	}

	for (int i = 0; i < lightList.y; i++)
	{
		int lightIndex = wzLightIndex(lightList.x + i);
		vec4 positionAndRange = wzLightPositionAndRange(lightIndex);
		vec3 pointLightVector = positionAndRange.xyz * vec3(1., 1., -1.) - WorldFragPos;
		// Past the light's reach the attenuation is zero, so skip it before paying for the other fetches and calculations.
		float distanceSq = dot(pointLightVector, pointLightVector);
		float rangeSq = positionAndRange.w * positionAndRange.w;
		if (distanceSq >= rangeSq)
		{
			continue;
		}
		vec4 colorAndIntensity = wzLightColorAndIntensity(lightIndex);
		vec4 directionAndCos = wzLightDirectionAndCos(lightIndex);
		// The cone direction arrives in the same space as the position, so it gets the same flip
		directionAndCos.xyz *= vec3(1.f, 1.f, -1.f);
		light += processPointLight(pointLightVector, distanceSq, rangeSq, fragNormal, surfaceNormal, viewVector, albedo, gloss, colorAndIntensity.rgb, colorAndIntensity.w, directionAndCos);
	}
	// Instead of clipping, scale the whole sum back by its strongest channel - which caps the brightness and leaves the color in a more reasonable place.
	float peak = max(max(light.r, light.g), light.b);
	if (peak > 1.f)
	{
		light.rgb /= peak;
	}
	return light;
}
