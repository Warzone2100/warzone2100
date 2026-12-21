// A destroyed structure's piece's pose, written each frame by effects_destruction.cpp as four RGBA8 texels:
// its position around the instance's origin (three 16-bit values in 1/16 units, offset by 32768), its rotation
// (a quaternion, four 16-bit values from -1 to 1), its scale and its brightness (8 bits each).
// Declare the piecePoses sampler before including this.

#define WZ_PIECE_POSES_PER_ROW 64

struct PiecePose
{
	vec3 position;
	vec4 rotation;
	float scale;
	float brightness;
};

// A 16-bit value from its low and high bytes
float pieceU16(vec2 bytes)
{
	return dot(floor(bytes * 255.0 + 0.5), vec2(1.0, 256.0));
}

// The pose in a slot: the instance's first slot plus the vertex's piece
PiecePose piecePose(float firstSlot, float piece)
{
	int slot = int(firstSlot + piece + 0.5);
	ivec2 base = ivec2((slot % WZ_PIECE_POSES_PER_ROW) * 4, slot / WZ_PIECE_POSES_PER_ROW);
	vec4 t0 = texelFetch(piecePoses, base, 0);
	vec4 t1 = texelFetch(piecePoses, base + ivec2(1, 0), 0);
	vec4 t2 = texelFetch(piecePoses, base + ivec2(2, 0), 0);
	vec4 t3 = texelFetch(piecePoses, base + ivec2(3, 0), 0);
	PiecePose pose;
	pose.position = (vec3(pieceU16(t0.xy), pieceU16(t0.zw), pieceU16(t1.xy)) - 32768.0) / 16.0;
	pose.rotation = normalize(vec4(pieceU16(t1.zw), pieceU16(t2.xy), pieceU16(t2.zw), pieceU16(t3.xy)) - 32767.5);
	pose.scale = t3.z;
	pose.brightness = t3.w;
	return pose;
}

vec3 pieceRotate(vec4 q, vec3 v)
{
	return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

// A piece's rotation as a matrix
mat3 pieceRotation(vec4 q)
{
	return mat3(pieceRotate(q, vec3(1.0, 0.0, 0.0)), pieceRotate(q, vec3(0.0, 1.0, 0.0)), pieceRotate(q, vec3(0.0, 0.0, 1.0)));
}

// The rotation turning unit vector a onto unit vector b, or a reversal where they are opposite
mat3 pieceTurn(vec3 a, vec3 b)
{
	float c = dot(a, b);
	if (c < -0.999)
	{
		return mat3(-1.0);
	}
	vec3 v = cross(a, b);
	mat3 k = mat3(0.0, v.z, -v.y, -v.z, 0.0, v.x, v.y, -v.x, 0.0); // k * x == cross(v, x)
	return mat3(1.0) + k + (k * k) / (1.0 + c);
}
