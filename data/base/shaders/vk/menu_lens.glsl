// Design Bay lens effects: the lens dirt and the anamorphic streaks.
// Expects the composite's uniforms, the glowTexture sampler (the 1/8 glow level) and menu_common.glsl.

// Smudges and specks on the "lens", lit only by bright light (the glow level of the blur chain)
float menuLensDirt(vec2 p)
{
	float smudge = smoothstep(0.42, 0.85, menuFbm3(vec3(p * 2.7, 1.7)));
	// Specks: at most one per cell, up to 0.4 cells in radius, so a pixel checks its own cell and its neighbors
	vec2 cell = p * 6.0;
	vec2 id = floor(cell);
	vec2 f = fract(cell);
	float spot = 0.0;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			vec2 nid = id + vec2(float(x), float(y));
			float h = menuHash12(nid);
			if (h <= 0.55)
			{
				continue;
			}
			vec2 center = vec2(float(x), float(y)) + vec2(menuHash12(nid + vec2(13.1, 3.7)), menuHash12(nid + vec2(7.7, 19.3)));
			float r = 0.12 + 0.28 * h;
			spot = max(spot, (1.0 - smoothstep(r * 0.55, r, length(f - center))) * (0.4 + 0.6 * h));
		}
	}
	return 0.2 + smudge * 0.9 + spot * 0.7;
}

// The anamorphic streaks' luminance: very bright points smear sideways (from the glow level)
float menuStreakLuma(vec2 uv)
{
	vec3 streak = vec3(0.0);
	float stepX = 0.0125 / max(params.y, 0.5);
	for (int i = 1; i <= 10; ++i)
	{
		float w = exp(-float(i) * 0.32);
		for (int side = -1; side <= 1; side += 2)
		{
			vec2 suv = vec2(uv.x + float(side * i) * stepX, uv.y);
			vec3 g = texture(glowTexture, clamp(suv * glowUvScaleClamp.xy, vec2(0.0), glowUvScaleClamp.zw)).rgb;
			streak += max(g - vec3(fx.w), vec3(0.0)) * w;
		}
	}
	return dot(streak, vec3(0.2126, 0.7152, 0.0722));
}
