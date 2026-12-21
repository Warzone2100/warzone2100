// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Destroyed structures' pieces in the depth + normal prepass (tcmask_depth_prepass_instanced.frag)

layout(std140) uniform globaluniforms {
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
};

layout(std140) uniform meshuniforms {
	int hasTangents;
	int pad0;
	int pad1;
	int pad2;
};

uniform highp sampler2D piecePoses;

#include "destruction_piece.glsl"

in vec4 vertex;
in vec4 vertexTexCoord; // texture coordinates in .xy, piece in .z
in vec3 vertexNormal; // outward
in vec4 pieceInstance; // origin in .xyz, first pose slot in .w

out vec3 viewNormal;

void main()
{
	PiecePose pose = piecePose(pieceInstance.w, vertexTexCoord.z);
	vec3 position = pieceInstance.xyz + pose.position + pieceRotate(pose.rotation, vertex.xyz * pose.scale);
	gl_Position = ProjectionMatrix * (ViewMatrix * vec4(position, 1.0));
	viewNormal = mat3(ViewMatrix) * normalize(pieceRotate(pose.rotation, vertexNormal));
}
