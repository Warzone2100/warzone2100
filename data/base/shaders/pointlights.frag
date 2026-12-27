// The light arrays, the light lookup and the viewport dimensions all arrive in the
// including stage's uniform block, which must be declared before this file.

// See https://lisyarus.github.io/blog/graphics/2022/07/30/point-light-attenuation.html for explanation
// we want something that looks somewhat physically correct, but must absolutely be 0 past range
float pointLightEnergyAtPosition(float distanceSq, float inverseRangeSq)
{
	float sqNormDist = distanceSq * inverseRangeSq;
	float numerator = max(1.f - sqNormDist, 0.f);
	return numerator * numerator / ( 1.f + 2.f * sqNormDist);
}

// How much of the cone a fragment sits in.
// A light without a cone has no axis and an offset of 1, so this returns 1.
float pointLightConeFactor(vec3 toFragment, vec4 coneAxisAndOffset)
{
	float inside = clamp(dot(toFragment, coneAxisAndOffset.xyz) + coneAxisAndOffset.w, 0.f, 1.f);
	return inside * inside * (3.f - 2.f * inside);
}

vec4 processPointLight(vec3 pointLightVector, float distanceSq, float inverseRangeSq, vec3 fragNormal, vec3 surfaceNormal, vec3 viewVector, vec4 albedo, float gloss, vec3 pointLightColor, float pointLightIntensity, vec4 pointLightConeAxisAndOffset)
{
	float inverseDistance = inversesqrt(max(distanceSq, 1e-8f));
	vec3 lightToFragment = -pointLightVector * inverseDistance;
	vec3 pointLightDir = pointLightVector * inverseDistance;

	float distanceFalloff = pointLightEnergyAtPosition(distanceSq, inverseRangeSq);
	float coneFalloff = pointLightConeFactor(lightToFragment, pointLightConeAxisAndOffset);
	// A cone reaches as far as its range in every direction but lights only the part of that it points at,
	// so a fragment inside the range is often outside the cone. The falloff is exactly zero there.
	if (coneFalloff <= 0.f)
	{
		return vec4(0.f);
	}
	float energy = distanceFalloff * coneFalloff * pointLightIntensity;

	// For cone lights, have the spread lose its blue and then its green toward the rim and toward the edge of the cone.
	const vec3 coolestTint = vec3(1.f, 0.78f, 0.5f);
	float hasCone = (pointLightConeAxisAndOffset.w != 1.f) ? 1.f : 0.f;
	float coolness = hasCone * (1.f - distanceFalloff * coneFalloff);
	vec4 lightColor = vec4(pointLightColor * mix(vec3(1.f), coolestTint, coolness) * energy, 1.f); //to-do: pick average color from effect's texture
	//lightColor.rgb = mix(lightColor.rgb, (lightColor.rgb + 1.5)*energy*2, energy);

	// Normal mapped detail swings either side of unlit from one texel to the next once the light
	// comes in near parallel to the surface, because dot with the light is passing through zero.
	// A rough surface would shadow itself at that angle and read smoother instead of harsher,
	// so lean the shading normal back to the surface as the light flattens out. Nothing changes
	// above 30 degrees.
	float lightElevation = dot(surfaceNormal, pointLightDir);
	float grazing = 1.f - smoothstep(0.f, 0.5f, lightElevation);
	vec3 shadingNormal = normalize(mix(fragNormal, surfaceNormal, grazing));

	// Flattening alone would take most of the light with it, because at this angle the only reason the ground
	// was lit at all is texels tilting toward the light.
	// So: Wrap the flattened result slightly to put that brightness back (without the swing that came with it).
	const float grazingWrap = 0.15f;
	float flatLambert = dot(shadingNormal, pointLightDir);
	float softenedLambert = max((flatLambert + grazingWrap) / (1.f + grazingWrap), 0.f);
	float pointLightLambert = mix(max(dot(fragNormal, pointLightDir), 0.f), softenedLambert, grazing);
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

vec4 wzLightPositionAndInverseRangeSq(int lightIndex)
{
	return texelFetch(lightDataBuffer, lightIndex * 3);
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return texelFetch(lightDataBuffer, lightIndex * 3 + 1);
}

vec4 wzLightConeAxisAndOffset(int lightIndex)
{
	return texelFetch(lightDataBuffer, lightIndex * 3 + 2);
}

int wzLightGridData(int position)
{
	return texelFetch(lightIndexBuffer, position).r;
}
#elif WZ_LIGHT_TRANSPORT == 2
// std430 packs both of these exactly as the buffer texture path lays them out
layout(std430) readonly buffer lightData { vec4 lights[]; };
layout(std430) readonly buffer lightIndexData { int lightGridData[]; };

vec4 wzLightPositionAndInverseRangeSq(int lightIndex)
{
	return lights[lightIndex * 3];
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return lights[lightIndex * 3 + 1];
}

vec4 wzLightConeAxisAndOffset(int lightIndex)
{
	return lights[lightIndex * 3 + 2];
}

int wzLightGridData(int position)
{
	return lightGridData[position];
}
#elif WZ_LIGHT_TRANSPORT == 3
// Each row has one light in the first texture, and 256 ints of the light grid in the second
uniform highp sampler2D lightDataTexture;
uniform highp isampler2D lightIndexTexture;

vec4 wzLightPositionAndInverseRangeSq(int lightIndex)
{
	return texelFetch(lightDataTexture, ivec2(0, lightIndex), 0);
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return texelFetch(lightDataTexture, ivec2(1, lightIndex), 0);
}

vec4 wzLightConeAxisAndOffset(int lightIndex)
{
	return texelFetch(lightDataTexture, ivec2(2, lightIndex), 0);
}

int wzLightGridData(int position)
{
	return texelFetch(lightIndexTexture, ivec2(position & 0xFF, position >> 8), 0).r;
}
#else
vec4 wzLightPositionAndInverseRangeSq(int lightIndex)
{
	return PointLightsPositionAndInverseRangeSq[lightIndex];
}

vec4 wzLightColorAndIntensity(int lightIndex)
{
	return PointLightsColorAndIntensity[lightIndex];
}

vec4 wzLightConeAxisAndOffset(int lightIndex)
{
	return PointLightsConeAxisAndOffset[lightIndex];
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
	ivec2 bucket = ivec2(float(bucketDimensionUsed) * clipSpaceCoord);
	int bucketId = min(bucket.y + bucket.x * bucketDimensionUsed, bucketDimensionUsed * bucketDimensionUsed - 1);
	return bucketOffsetAndSize[bucketId].xy;
}
#else
// See light_grid.h for the layout
ivec2 wzLightList(vec2 clipSpaceCoord, vec3 WorldFragPos)
{
	vec2 mapPos = WorldFragPos.xz * vec2(1.f, -1.f);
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
	vec4 light = vec4(0.f);
	ivec2 lightList = wzLightList(clipSpaceCoord, WorldFragPos);
#if WZ_POINT_LIGHT_ENABLED == 2
	return wzLightHeat(lightList.y);
#endif

	for (int i = 0; i < lightList.y; i++)
	{
		int lightIndex = wzLightIndex(lightList.x + i);
		vec4 positionAndInverseRangeSq = wzLightPositionAndInverseRangeSq(lightIndex);
		vec3 pointLightVector = positionAndInverseRangeSq.xyz * vec3(1.f, 1.f, -1.f) - WorldFragPos;
		// Past the light's reach the attenuation is zero, so skip it before paying for the other fetches and calculations.
		float distanceSq = dot(pointLightVector, pointLightVector);
		float inverseRangeSq = positionAndInverseRangeSq.w;
		if (distanceSq * inverseRangeSq >= 1.f)
		{
			continue;
		}
		vec4 colorAndIntensity = wzLightColorAndIntensity(lightIndex);
		vec4 coneAxisAndOffset = wzLightConeAxisAndOffset(lightIndex);
		// The cone direction arrives in the same space as the position, so it gets the same flip
		coneAxisAndOffset.xyz *= vec3(1.f, 1.f, -1.f);
		light += processPointLight(pointLightVector, distanceSq, inverseRangeSq, fragNormal, surfaceNormal, viewVector, albedo, gloss, colorAndIntensity.rgb, colorAndIntensity.w, coneAxisAndOffset);
	}
	// Instead of clipping, scale the whole sum back by its strongest channel - which caps the brightness and leaves the color in a more reasonable place.
	float peak = max(max(light.r, light.g), light.b);
	if (peak > 1.f)
	{
		light.rgb /= peak;
	}
	return light;
}
