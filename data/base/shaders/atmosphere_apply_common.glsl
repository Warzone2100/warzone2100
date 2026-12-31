// Shared by the OpenGL and Vulkan versions of atmosphere_apply.frag

vec4 atmosphereLimited(vec4 color)
{
	return color * min(1.0, depthParams.w / max(color.a, 1e-3));
}

// Upsamples the smoke. At the edges of objects, it prefers texels that were shaded at a similar depth, so that smoke
// doesn't bleed over the edges.
vec4 atmosphereAt(vec2 uv)
{
	vec4 plain = textureLod(atmosphereTexture, clamp(uv * colorUvScaleClamp.xy, vec2(0.0), colorUvScaleClamp.zw), 0.0);
	if (max(plain.a, max(plain.r, max(plain.g, plain.b))) < 0.002)
	{
		return vec4(0.0);
	}

	vec2 texel = uv * atmosphereSize.xy - 0.5;
	vec2 corner = floor(texel);
	vec2 f = texel - corner;
	float here = wzGetViewZ(textureLod(prepassDepth, clamp(uv * depthUvScaleClamp.xy, vec2(0.0), depthUvScaleClamp.zw), 0.0).r, depthParams.xy);

	// Depth differences to the four nearest texels
	vec4 away;
	for (int i = 0; i < 4; ++i)
	{
		vec2 there = clamp((corner + vec2(float(i & 1), float(i >> 1)) + 0.5) * atmosphereSize.zw, vec2(0.0), vec2(1.0));
		away[i] = abs(wzGetViewZ(textureLod(prepassDepth, clamp(there * depthUvScaleClamp.xy, vec2(0.0), depthUvScaleClamp.zw), 0.0).r, depthParams.xy) - here);
	}
	if (max(max(away.x, away.y), max(away.z, away.w)) < depthParams.z)
	{
		return atmosphereLimited(plain);
	}

	vec4 sum = vec4(0.0);
	float total = 0.0;
	for (int i = 0; i < 4; ++i)
	{
		vec2 offset = vec2(float(i & 1), float(i >> 1));
		vec2 there = clamp((corner + offset + 0.5) * atmosphereSize.zw, vec2(0.0), vec2(1.0));
		vec2 bilinear = mix(1.0 - f, f, offset);
		float weight = (bilinear.x * bilinear.y + 1e-3) / (depthParams.z * 0.25 + away[i]);
		sum += textureLod(atmosphereTexture, clamp(there * colorUvScaleClamp.xy, vec2(0.0), colorUvScaleClamp.zw), 0.0) * weight;
		total += weight;
	}
	return atmosphereLimited(sum / total);
}
