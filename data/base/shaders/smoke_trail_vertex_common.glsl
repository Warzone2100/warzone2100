// Shared by the OpenGL and Vulkan versions of smoke_trail.vert

// Rows of vertices for the curve. There is one more on each side, for round ends.
const float SMOKE_TRAIL_CURVE_ROWS = 3.0;
// Outside the view, for pieces that don't need to be drawn
const vec4 SMOKE_TRAIL_NOWHERE = vec4(2.0, 2.0, 2.0, 1.0);
// Must match TRAIL_RADIUS_SCALE in atmosphere_pass.cpp
const float SMOKE_TRAIL_RADIUS_SCALE = 64.0;
const vec3 SMOKE_GLOW_COLOR = vec3(1.0, 0.55, 0.22);
// Must match GLOW_RADIUS in atmosphere_pass.cpp
const float SMOKE_GLOW_RADIUS = 30.0;

// Number of straight strips for the curve of a whole segment, by how much its direction changes
float smokeTrailStrips(vec3 slopeFrom, vec3 slopeTo)
{
	float bend = dot(slopeFrom, slopeTo) / sqrt(max(dot(slopeFrom, slopeFrom) * dot(slopeTo, slopeTo), 1e-6));
	return bend > 0.995 ? 1.0 : (bend > 0.96 ? 2.0 : SMOKE_TRAIL_CURVE_ROWS);
}

// Must match SmokeTrailStyle::radiusAt()
float smokeTrailRadius(vec4 style, float aged)
{
	return SMOKE_TRAIL_RADIUS_SCALE * mix(style.x, style.y, sqrt(aged));
}

// Must match SmokeTrailStyle::opacityAt()
float smokeTrailOpacity(vec4 style, float aged)
{
	const float THINNING = 0.43; // at 1, twice the width would be half the opacity
	return style.z * (1.0 - aged) * style.x / mix(style.x, mix(style.x, style.y, sqrt(aged)), THINNING);
}

// Darkness of the shadow of smoke with this opacity, `drop` from the ground along the sunlight
float smokeTrailShadow(float opacity, float drop)
{
	const float DARKEST = 0.6;
	return DARKEST * (1.0 - exp(-2.0 * opacity)) * (1.0 - smoothstep(250.0, 1100.0, drop * sunDirection.y)) * smoothstep(0.1, 0.2, sunDirection.y);
}

vec4 smokeTrailVertex(vec2 vertex, mat4 points, vec4 alongAndDrop, vec4 style, vec4 part)
{
	float seed = style.w;
	bool shadow = drawParams.y > 0.5;
	bool glow = part.w > 0.5;

	if (glow)
	{
		// A quad around the first point, from two of the rows
		vec2 corner = vec2(vertex.y, vertex.x < 2.5 ? -1.0 : 1.0);
		vec3 center = points[1].xyz;
		worldPos = center + (cameraRight.xyz * corner.x + cameraUp.xyz * corner.y) * SMOKE_GLOW_RADIUS;
		acrossDirection = vec4(cameraRight.xyz, 0.0);
		look = vec4(shadow ? 0.0 : style.z, seed, 1.0, 0.0);
		lightColor = SMOKE_GLOW_COLOR;
		vec4 clip = viewProjectionMatrix * vec4(shadow ? center : worldPos, 1.0);
		ribbon = vec4(corner, SMOKE_GLOW_RADIUS, clip.w);
		return clip;
	}

	// Skip invisible pieces as a whole, because a strip with only some of its vertices would stretch across the view
	float strongest = smokeTrailOpacity(style, min(points[1].w, points[2].w)) * (1.0 - min(points[0].w, points[3].w));
	strongest = shadow ? smokeTrailShadow(strongest, min(alongAndDrop.z, alongAndDrop.w)) : strongest;
	if (strongest < 0.004)
	{
		return SMOKE_TRAIL_NOWHERE;
	}

	vec3 before = points[0].xyz;
	vec3 from = points[1].xyz;
	vec3 to = points[2].xyz;
	vec3 after = points[3].xyz;
	// Rows that aren't needed collapse at the end of the piece
	float strips = shadow ? 1.0 : ceil(smokeTrailStrips(to - before, after - from) * (part.y - part.x) - 0.01);
	float t = mix(part.x, part.y, clamp((vertex.x - 1.0) / strips, 0.0, 1.0));
	// Catmull-Rom
	vec3 position = 0.5 * (2.0 * from + (to - before) * t + (2.0 * before - 5.0 * from + 4.0 * to - after) * (t * t) + (3.0 * from - before - 3.0 * to + after) * (t * t * t));
	float aged = mix(points[1].w, points[2].w, t);
	// Torn smoke spreads and thins
	float torn = mix(points[0].w, points[3].w, t);
	float radius = smokeTrailRadius(style, aged) * (1.0 + 0.7 * torn);
	float opacity = drawParams.x * smokeTrailOpacity(style, aged) * min(1.0, 0.4 + 12.0 * aged) * (1.0 - torn);
	float along = mix(alongAndDrop.x, alongAndDrop.y, t);

	vec3 direction = mix(to - before, after - from, t);
	direction = dot(direction, direction) > 1e-3 ? direction : to - from;
	direction = dot(direction, direction) > 1e-3 ? normalize(direction) : cameraRight.xyz;

	if (shadow)
	{
		// Project it onto the ground, wider and fainter with distance. Low trails would hide a shadow of the same width.
		float drop = mix(alongAndDrop.z, alongAndDrop.w, t);
		position -= sunDirection.xyz * drop;
		position.y += 3.0;
		float height = drop * sunDirection.y;
		radius = radius * 1.35 + height * 0.05;
		opacity = smokeTrailShadow(opacity, drop);
	}

	vec3 across = cross(direction, shadow ? vec3(0.0, 1.0, 0.0) : cameraPos.xyz - position);
	// A trail that points at the camera has no side
	across = dot(across, across) > 1e-4 ? normalize(across) : cameraRight.xyz;

	// Only the ends of the whole trail are round
	// (1 = the first, 2 = the last, 3 = both, see ROUND_FIRST_END in atmosphere_pass.cpp)
	int roundEnds = int(part.z * 3.0 + 0.5);
	float cap = 0.0;
	if (vertex.x < 0.5 && (roundEnds == 1 || roundEnds == 3))
	{
		cap = -1.0;
	}
	else if (vertex.x > SMOKE_TRAIL_CURVE_ROWS + 1.5 && roundEnds >= 2)
	{
		cap = 1.0;
	}
	lightColor = shadow ? vec3(0.0) : smokePointLightAt(lightmap_tex, position, cameraUp.w > 0.5);
	position += direction * (radius * cap);
	along += radius * cap;

	worldPos = position + across * (radius * vertex.y);
	acrossDirection = vec4(across, torn);
	look = vec4(opacity, seed, shadow ? 0.5 : 0.0, abs(cap));
	vec4 clip = viewProjectionMatrix * vec4(worldPos, 1.0);
	ribbon = vec4(vertex.y, along, radius, clip.w);
	return clip;
}
