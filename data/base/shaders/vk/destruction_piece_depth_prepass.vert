#version 450

#include "wz_clip_space.glsl"

// Destroyed structures' pieces in the depth + normal prepass (tcmask_depth_prepass_instanced.frag)

layout(std140, set = 0, binding = 0) uniform globaluniforms
{
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
};

layout(std140, set = 1, binding = 0) uniform meshuniforms
{
	int hasTangents;
	int pad0;
	int pad1;
	int pad2;
};

layout(set = 2, binding = 0) uniform highp sampler2D piecePoses;

#include "destruction_piece.glsl"

layout(location = 0) in vec4 vertex;
layout(location = 1) in vec4 vertexTexCoord; // texture coordinates in .xy, piece in .z
layout(location = 3) in vec3 vertexNormal; // outward
layout(location = 5) in vec4 pieceInstance; // origin in .xyz, first pose slot in .w

layout(location = 0) out vec3 viewNormal;

void main()
{
	PiecePose pose = piecePose(pieceInstance.w, vertexTexCoord.z);
	vec3 position = pieceInstance.xyz + pose.position + pieceRotate(pose.rotation, vertex.xyz * pose.scale);
	gl_Position = ProjectionMatrix * (ViewMatrix * vec4(position, 1.0));
	viewNormal = mat3(ViewMatrix) * normalize(pieceRotate(pose.rotation, vertexNormal));

	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
