#version 450

#include "wz_clip_space.glsl"

// Destroyed structures' pieces in the depth-only prepass (prepass_depth_only.frag)

layout(std140, set = 0, binding = 0) uniform globaluniforms
{
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
};

layout(set = 1, binding = 0) uniform highp sampler2D piecePoses;

#include "destruction_piece.glsl"

layout(location = 0) in vec4 vertex;
layout(location = 1) in vec4 vertexTexCoord; // texture coordinates in .xy, piece in .z
layout(location = 5) in vec4 pieceInstance; // origin in .xyz, first pose slot in .w

void main()
{
	PiecePose pose = piecePose(pieceInstance.w, vertexTexCoord.z);
	vec3 position = pieceInstance.xyz + pose.position + pieceRotate(pose.rotation, vertex.xyz * pose.scale);
	gl_Position = ProjectionMatrix * (ViewMatrix * vec4(position, 1.0));

	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
