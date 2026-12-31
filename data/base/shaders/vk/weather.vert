#version 450

#include "wz_clip_space.glsl"

// Rain and snow: one instance per drop, with no per-drop data.

#include "wz_shader_constants.glsl"
#include "weather.glsl"

layout(set = 1, binding = 0) uniform sampler2D windTexture;
layout(set = 1, binding = 1) uniform sampler2D lightmap_tex;

#define INSTANCE_ID gl_InstanceIndex

layout(location = 0) in vec4 vertex; // xy = quad corner (-1..1)

layout(location = 0) out vec2 dropUv;
layout(location = 1) out float dropAlpha;
layout(location = 2) out vec3 dropColor;

#include "srgb.glsl"
#include "smoke_pointlights.glsl"
#include "../smoke_lights_common.glsl"

// A drop's corner: its index gives its cell and place, and its speed class moves it. Each fall starts from a new place.
// Rain is a streak along its motion, snow a round flake.
// Both are at least a minimum width on screen, and fainter when widened to it.
// A drop only falls in passes through the box that begin once its delay after the start has passed,
// and before its delay after the stop, so it always joins at the top and leaves at the bottom.

uint weatherHash(uint x)
{
	x ^= x >> 16u;
	x *= 0x7feb352du;
	x ^= x >> 15u;
	x *= 0x846ca68bu;
	x ^= x >> 16u;
	return x;
}

float weatherRand(uint key)
{
	return float(weatherHash(key) & 0xffffffu) / 16777216.0;
}

// The share of a drop at `at` that has melted, because it fell through something hot. `falling` is its velocity.
float weatherMelted(vec3 at, vec3 falling, float resistance)
{
	float nearest = 0.0;
	for (int i = 0; i < WEATHER_HOT_SPOTS && hotSpots[i].w > 0.0; ++i)
	{
		// How long ago the drop was closest to it, while it was hot
		float ago = clamp(dot(at - hotSpots[i].xyz, falling) / dot(falling, falling), hotTimes[i].y, hotTimes[i].x);
		nearest = max(nearest, 1.0 - distance(at - falling * ago, hotSpots[i].xyz) / hotSpots[i].w);
	}
	return smoothstep(0.3 * resistance, 0.3 * resistance + 0.25, nearest);
}

void main()
{
	uint i = uint(INSTANCE_ID);
	uint dropsPerCell = uint(eyePosition.w);
	uint listed = i / dropsPerCell;
	uint n = i % dropsPerCell;
	int cell = cells[listed >> 2u][listed & 3u];
	int columns = int(grid.z);
	vec2 column = grid.xy + vec2(float(cell % columns), float(cell / columns));
	uint key = weatherHash(uint(int(column.x)) ^ weatherHash(uint(int(column.y)))) + n * 8u;

	vec4 speedClass = classes[n & 3u];
	float fallen = boxSize.y * weatherRand(key) + speedClass.x;
	uint pass = uint(speedClass.z);
	if (fallen >= boxSize.y)
	{
		fallen -= boxSize.y;
		pass = (pass + 1u) & 0xffffu;
	}
	// Seconds since this pass through the box began at the top
	float inPass = fallen / speedClass.y;
	float delay = timing.z * weatherRand(key + 1u);
	bool joined = timing.x - inPass >= delay;
	bool left = timing.y >= 0.0 && timing.y - inPass > delay;

	uint start = weatherHash(key + 2u) + pass * 2u;
	vec3 p = vec3(0.0, boxOrigin.y + boxSize.y - fallen, 0.0);
	p.xz = (column + vec2(weatherRand(start), weatherRand(start + 1u))) * grid.w + velocity.xz * (speedClass.y / -velocity.y) * inPass;
	bool inBox = all(greaterThanEqual(p.xz, boxOrigin.xz)) && all(lessThan(p.xz, boxOrigin.xz + boxSize.xz));

	bool snow = boxOrigin.w > 0.5;
	if (snow)
	{
		float phase = 6.2831853 * weatherRand(key + 3u);
		float rate = 0.6 + 0.8 * fract(phase * 7.13);
		p.x += shape.w * sin(boxSize.w * rate + phase);
		p.z += shape.w * cos(boxSize.w * rate * 0.83 + phase * 1.7);
	}

	vec3 unstirred = p;
	// Air that objects have stirred moves drops near the ground
	vec4 air = (textureLod(windTexture, (vec2(p.x, -p.z) - windWindow.xy) * windWindow.zw, 0.0) * 255.0 - 128.0) / 127.0;
	vec2 shift = air.ba * wind.x + air.rg * wind.y;
	p.xz += vec2(shift.x, -shift.y) * (1.0 - smoothstep(0.35 * wind.z, wind.z, p.y - wind.w));

	float fade = clamp((distance(p, eyePosition.xyz) - viewport.z) / (viewport.w - viewport.z), 0.0, 1.0);
	fade *= clamp(fallen / timing.w, 0.0, 1.0);
	if (!joined || left || !inBox)
	{
		fade = 0.0;
	}
	vec4 headClip = projectionMatrix * (viewMatrix * vec4(p, 1.0));
	dropUv = vertex.xy;
	dropAlpha = 0.0;
	dropColor = vec3(0.0);
	if (fade <= 0.0 || headClip.w <= 1.0 || max(abs(headClip.x), abs(headClip.y)) > 1.2 * headClip.w)
	{
		gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
		return;
	}

	// Lit like the ground below (the lightmap's alpha has its brightness, which is 0 beyond the visible terrain)
	float brightness = textureLod(lightmap_tex, (modelUVLightmapMatrix * vec4(p.x, 0.0, p.z, 1.0)).xy, 0.0).a;
	dropColor = color.rgb * mix(0.25, 1.0, brightness) + tint.rgb * smokePointLightAt(lightmap_tex, p, tint.w > 0.5);
	fade *= smoothstep(0.0, 0.3, brightness);

	// Pixels per world unit at the drop's depth
	float pixelsPerUnit = projectionMatrix[1][1] * 0.5 * viewport.y / headClip.w;
	vec3 falling = velocity.xyz * (speedClass.y / -velocity.y);
	float halfWidth = 0.5 * shape.x * pixelsPerUnit * (1.0 - weatherMelted(unstirred, falling, weatherRand(key + 4u)));
	float drawnHalfWidth = max(halfWidth, 0.5 * shape.y);
	dropAlpha = shape.z * fade * halfWidth / drawnHalfWidth;
	vec2 toClip = 2.0 / viewport.xy;
	if (snow)
	{
		gl_Position = headClip + vec4(vertex.xy * drawnHalfWidth * toClip * headClip.w, 0.0, 0.0);
	}
	else
	{
		vec4 tailClip = projectionMatrix * (viewMatrix * vec4(p - velocity.xyz * velocity.w, 1.0));
		tailClip.w = max(tailClip.w, 1.0);
		vec2 head = headClip.xy / headClip.w / toClip;
		vec2 tail = tailClip.xy / tailClip.w / toClip;
		vec2 axis = head - tail;
		float len = length(axis);
		vec2 along = (len > 0.001) ? axis / len : vec2(0.0, 1.0);
		vec2 across = vec2(-along.y, along.x);
		// x = across, y = from the tail (-1) to the head (+1), with the ends extended by the half-width
		vec4 clip = (vertex.y > 0.0) ? headClip : tailClip;
		clip.xy += (across * vertex.x + along * vertex.y) * drawnHalfWidth * toClip * clip.w;
		gl_Position = clip;
	}

	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
