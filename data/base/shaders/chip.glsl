// Debris chips: the closed-form motion of src/chip_motion.cpp and each chip's procedural shape.
// Render space, +Y up. Needs uint arithmetic (GLSL 1.40 / ES 3.00 and later).

const float CHIP_GRAVITY = 800.0;
const float CHIP_REST_SPEED = 25.0;
const float CHIP_SKID_DECELERATION = 600.0;
const float CHIP_SPIN_RETENTION = 0.6;
const float CHIP_TIME_WRAP = 16777216.0;

const uint CHIP_SINK = 1u;
const uint CHIP_VANISH = 2u;
const uint CHIP_CRUMBLE = 4u;
const uint CHIP_HOT = 8u;
const float CHIP_COOLING = 0.6; // seconds for the heat to fall to about a third

uint chipHash(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

// Uniform in [0, 1), from the chip's seed and a stream index
float chipRand(uint seed, uint k)
{
	return float(chipHash(seed * 0x9e3779b9u + k) >> 8) / 16777216.0;
}

vec4 chipQuatMul(vec4 a, vec4 b)
{
	return vec4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz));
}

vec3 chipQuatRotate(vec4 q, vec3 v)
{
	return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

vec4 chipQuatAxisAngle(vec3 axis, float angle)
{
	return vec4(axis * sin(0.5 * angle), cos(0.5 * angle));
}

// The shortest rotation taking unit vector a to unit vector b
vec4 chipQuatBetween(vec3 a, vec3 b)
{
	return normalize(vec4(cross(a, b), 1.0 + dot(a, b)));
}

struct ChipPose
{
	vec3 position;
	float angle;
	float settle;
	bool landed;
};

// Flight to the first landing, hops of shrinking height on the ground plane, then a short slide to rest
ChipPose chipMotion(vec3 p0, vec3 v0, float t1, vec2 slope, float e, float f, float spin, float radius, float restRadius, int maxHops, float age)
{
	ChipPose pose;
	const float g = CHIP_GRAVITY;
	if (age < t1)
	{
		pose.position = p0 + v0 * age - vec3(0.0, 0.5 * g * age * age, 0.0);
		pose.angle = spin * age;
		pose.settle = 0.0;
		pose.landed = false;
		return pose;
	}
	e = clamp(e, 0.05, 0.8);
	f = clamp(f, 0.0, 0.95);
	const float s = CHIP_SPIN_RETENTION;
	vec3 v1 = v0 - vec3(0.0, g * t1, 0.0);
	vec3 landing = p0 + v0 * t1 - vec3(0.0, 0.5 * g * t1 * t1, 0.0);
	float groundAtLanding = landing.y - radius;
	float u1 = -(v1.y - dot(slope, v1.xz));
	float tau = age - t1;
	float a = 2.0 * max(u1, 0.0) / g;
	int hops = (u1 > CHIP_REST_SPEED) ? min(maxHops, int(floor(log(CHIP_REST_SPEED / u1) / log(e)))) : 0;
	float hopsEnd = a * e * (1.0 - pow(e, float(hops))) / (1.0 - e);

	float n, tauHop, u, settle;
	vec2 h;
	vec2 slide = vec2(0.0);
	if (tau < hopsEnd)
	{
		n = floor(log(1.0 - tau * (1.0 - e) / (a * e)) / log(e));
		n = clamp(n, 0.0, float(hops - 1));
		tauHop = tau - a * e * (1.0 - pow(e, n)) / (1.0 - e);
		u = pow(e, n + 1.0) * u1;
		h = pow(f, n + 1.0) * v1.xz;
		settle = (n == float(hops - 1)) ? clamp(tauHop / (2.0 * u / g), 0.0, 1.0) : 0.0;
	}
	else
	{
		n = float(hops);
		tauHop = 0.0;
		u = 0.0;
		h = vec2(0.0);
		settle = 1.0;
		// The last contact keeps a share of the horizontal speed, which friction then brings to a stop
		vec2 slideVelocity = pow(f, n + 1.0) * v1.xz;
		float speed = length(slideVelocity);
		if (speed > 0.0)
		{
			float t = min(tau - hopsEnd, speed / CHIP_SKID_DECELERATION);
			slide = slideVelocity / speed * (speed * t - 0.5 * CHIP_SKID_DECELERATION * t * t);
		}
	}
	float r = mix(radius, restRadius, settle);
	float fe = f * e;
	vec2 travelled = a * v1.xz * fe * (1.0 - pow(fe, n)) / (1.0 - fe);
	vec2 xz = landing.xz + travelled + h * tauHop + slide;
	float ground = groundAtLanding + dot(slope, xz - landing.xz);
	pose.position = vec3(xz.x, ground + r + u * tauHop - 0.5 * g * tauHop * tauHop, xz.y);
	float se = s * e;
	pose.angle = spin * t1 + spin * a * se * (1.0 - pow(se, n)) / (1.0 - se) + spin * pow(s, n + 1.0) * tauHop;
	pose.settle = settle;
	pose.landed = true;
	return pose;
}

// Shape family scale (x, thin y, z) and rim corner count, from the chip's seed.
// Families: 0 clod, 1 rock, 2 flake, 3 splinter. Keeps every corner within the unit sphere.
vec3 chipFamilyScale(uint family, uint seed, out float rimCount)
{
	float r0 = chipRand(seed, 1u);
	float r1 = chipRand(seed, 2u);
	float r2 = chipRand(seed, 3u);
	if (family == 0u)
	{
		rimCount = 4.0 + floor(r0 * 3.0);
		return vec3(1.0, mix(0.55, 0.8, r1), mix(0.8, 1.0, r2));
	}
	if (family == 1u)
	{
		rimCount = 4.0 + floor(r0 * 3.0);
		return vec3(1.0, mix(0.5, 0.75, r1), mix(0.7, 1.0, r2));
	}
	if (family == 2u)
	{
		rimCount = 5.0 + floor(r0 * 3.0);
		return vec3(1.0, mix(0.15, 0.3, r1), mix(0.65, 1.0, r2));
	}
	rimCount = 4.0 + floor(r0 * 2.0);
	return vec3(1.0, mix(0.2, 0.3, r1), mix(0.3, 0.45, r2));
}

// Rim corner k of `rimCount`, around the thin axis, at uneven angles and radii from `nearest` to 1
vec3 chipRimCorner(uint seed, float k, float rimCount, float nearest, vec3 scale)
{
	float kk = mod(k, rimCount);
	float angle = (kk + 0.5 + 0.9 * (chipRand(seed, 10u + uint(kk)) - 0.5)) * 6.2831853 / rimCount;
	float radius = mix(nearest, 1.0, chipRand(seed, 20u + uint(kk)));
	return vec3(cos(angle) * radius, 0.0, sin(angle) * radius) * scale;
}

// Apex above (side > 0) or below the rim, a little off center
vec3 chipApex(uint seed, float side, vec3 scale)
{
	uint k = side > 0.0 ? 30u : 33u;
	vec2 offset = (vec2(chipRand(seed, k), chipRand(seed, k + 1u)) - 0.5) * 0.4;
	return vec3(offset.x, side * mix(0.8, 1.0, chipRand(seed, k + 2u)), offset.y) * scale;
}

// One random rotation per chip (Shoemake)
vec4 chipRandomRotation(uint seed)
{
	float u1 = chipRand(seed, 40u);
	float u2 = 6.2831853 * chipRand(seed, 41u);
	float u3 = 6.2831853 * chipRand(seed, 42u);
	float a = sqrt(1.0 - u1);
	float b = sqrt(u1);
	return vec4(a * sin(u2), a * cos(u2), b * sin(u3), b * cos(u3));
}

struct ChipVertex
{
	vec3 position;  // world (render space)
	vec3 normal;    // world, flat per face
	vec4 color;     // sRGB, per face
	vec2 texCoord;  // grime and gloss lookup
	float heat;     // glow of hot metal (0..1)
	bool visible;
};

// Evaluates one vertex of one chip.
// corner: x = rim index (0-6), y = apex side (+1 / -1),
// z = corner within the triangle (0 apex, 1 rim k, 2 rim k+1, or 3 for a rim k that triangles share),
// w = rim corners at most
ChipVertex chipEvaluate(vec4 corner, vec4 c0, vec4 c1, vec4 c2, vec4 c3, float now)
{
	ChipVertex result;
	result.visible = false;
	result.position = vec3(0.0);
	result.normal = vec3(0.0, 1.0, 0.0);
	result.color = vec4(1.0);
	result.texCoord = vec2(0.0);
	result.heat = 0.0;

	float ageMs = now - c0.w;
	if (ageMs < -0.5 * CHIP_TIME_WRAP)
	{
		ageMs += CHIP_TIME_WRAP;
	}
	float life = c1.w;
	if (ageMs < 0.0 || ageMs > life)
	{
		return result;
	}
	float age = ageMs / 1000.0;

	uint bits = uint(c2.w);
	uint family = bits & 3u;
	uint flags = (bits >> 2u) & 15u;
	int maxHops = int((bits >> 6u) & 3u);
	float e = float((bits >> 8u) & 255u) / 255.0;
	float f = float((bits >> 16u) & 127u) / 127.0;
	float radius = c3.x;
	float spin = c3.y;
	uint seed = uint(c3.z);

	float rimCount;
	vec3 scale = chipFamilyScale(family, seed, rimCount);
	rimCount = min(rimCount, corner.w);
	bool sharedRim = corner.z > 2.5;
	if (corner.x >= rimCount && !sharedRim)
	{
		return result;
	}

	ChipPose pose = chipMotion(c0.xyz, c1.xyz, c2.x, c2.yz, e, f, spin, radius, radius * scale.y, maxHops, age);
	float size = radius;
	vec3 position = pose.position;
	if (pose.landed)
	{
		float sinceLanding = age - c2.x;
		if ((flags & CHIP_SINK) != 0u)
		{
			position.y -= 40.0 * sinceLanding;
			size *= max(0.0, 1.0 - sinceLanding / 0.6);
		}
		else if ((flags & (CHIP_VANISH | CHIP_CRUMBLE)) != 0u)
		{
			size *= max(0.0, 1.0 - sinceLanding / 0.08);
		}
	}
	// Sink into the ground and shrink over the last fifth of the life
	float lifeS = life / 1000.0;
	float fade = clamp((age - 0.8 * lifeS) / (0.2 * lifeS), 0.0, 1.0);
	size *= 1.0 - fade;
	position.y -= fade * radius * scale.y;
	if (size <= 0.01)
	{
		return result;
	}

	// This vertex's triangle: an apex and two neighboring rim corners
	vec3 apex = chipApex(seed, corner.y, scale);
	float nearest = (corner.w < 5.0) ? 0.85 : 0.6; // the simple shape's corners reach farther out, to cover as much
	vec3 rimA = chipRimCorner(seed, min(corner.x, rimCount), rimCount, nearest, scale); // k == rimCount is corner 0
	vec3 rimB = chipRimCorner(seed, corner.x + 1.0, rimCount, nearest, scale);
	vec3 local = (corner.z < 0.5) ? apex : ((corner.z < 1.5 || sharedRim) ? rimA : rimB);
	vec3 faceNormal = normalize(cross(rimA - apex, rimB - apex));
	if (dot(faceNormal, apex + rimA + rimB) < 0.0)
	{
		faceNormal = -faceNormal;
	}

	// Tumble about a random axis, then turn to lie flat on the ground over the last hop
	vec3 axis = normalize(vec3(chipRand(seed, 50u), chipRand(seed, 51u), chipRand(seed, 52u)) - 0.5 + vec3(0.0, 0.0, 0.001));
	vec4 tumble = chipQuatMul(chipQuatAxisAngle(axis, pose.angle), chipRandomRotation(seed));
	vec3 groundNormal = normalize(vec3(-c2.y, 1.0, -c2.z));
	vec4 rest = chipQuatMul(chipQuatBetween(vec3(0.0, 1.0, 0.0), groundNormal),
		chipQuatAxisAngle(vec3(0.0, 1.0, 0.0), 6.2831853 * chipRand(seed, 53u)));
	float settle = smoothstep(0.0, 1.0, pose.settle);
	if (dot(tumble, rest) < 0.0)
	{
		rest = -rest;
	}
	vec4 rotation = normalize(mix(tumble, rest, settle));

	result.position = position + chipQuatRotate(rotation, local) * size;
	result.normal = chipQuatRotate(rotation, faceNormal);

	// Base color from the record, varied per face
	uint rgb = uint(c3.w);
	vec3 base = vec3(float((rgb >> 16u) & 255u), float((rgb >> 8u) & 255u), float(rgb & 255u)) / 255.0;
	float face = corner.x + (corner.y > 0.0 ? 0.0 : 7.0);
	float shade = 1.0 + 0.3 * (chipRand(seed, 60u + uint(face)) - 0.5) + 0.2 * (chipRand(seed, 59u) - 0.5);
	result.color = vec4(clamp(base * shade, 0.0, 1.0), 1.0);

	// Each triangle spans the grime texture's triangle, in the glossy half for metal
	vec2 uv = (corner.z < 0.5) ? vec2(0.0, 0.0) : ((corner.z < 1.5) ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
	bool metal = ((bits >> 23u) & 1u) != 0u;
	result.texCoord = vec2(uv.x, uv.y * 0.5 + (metal ? 0.5 : 0.0));
	if ((flags & CHIP_HOT) != 0u)
	{
		result.heat = (0.75 + 0.25 * chipRand(seed, 61u)) * exp(-age / CHIP_COOLING);
	}
	result.visible = true;
	return result;
}
