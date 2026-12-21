#version 450

#include "wz_clip_space.glsl"

// Destroyed structures' pieces for the instanced mesh fragment shader (tcmask_instanced.frag):
// each vertex is placed by its piece's pose.

#include "tcmask_instanced.glsl"
#include "srgb.glsl"

layout(set = 2, binding = 7) uniform highp sampler2D piecePoses;

#include "destruction_piece.glsl"

layout(location = 0) in vec4 vertex;
layout(location = 1) in vec4 vertexTexCoord; // texture coordinates in .xy, piece in .z
layout(location = 3) in vec3 vertexNormal; // outward
layout(location = 4) in vec4 vertexTangent; // tangent and handedness, or with an object-space normal map, the normal of the surface whose texture it shows
layout(location = 5) in vec4 pieceInstance; // origin in .xyz, first pose slot in .w
layout(location = 11) in vec4 instanceTeamColour;

layout(location = 0) out vec3 normal;
layout(location = 1) out vec3 lightDir;
layout(location = 2) out vec3 halfVec;
layout(location = 3) out mat3 NormalMatrix;
layout(location = 6) out mat3 TangentSpaceMatrix;
layout(location = 9) out vec4 colour;
layout(location = 10) out vec4 teamcolour;
layout(location = 11) out vec4 packed_ecmState_alphaTest_texCoord;
layout(location = 12) out vec4 uvLightmap; // uvLightmap in .xy, heightAboveTerrain in .z, heat in .w
layout(location = 13) out vec3 posModelSpace;
layout(location = 14) out vec3 posViewSpace;

void main()
{
	PiecePose pose = piecePose(pieceInstance.w, vertexTexCoord.z);
	posModelSpace = pieceInstance.xyz + pose.position + pieceRotate(pose.rotation, vertex.xyz * pose.scale);
	mat3 rotation = pieceRotation(pose.rotation);
	normal = normalize(rotation * vertexNormal);
	if (hasTangents != 0)
	{
		vec3 t = normalize(rotation * vertexTangent.xyz);
		TangentSpaceMatrix = mat3(t, cross(normal, t) * vertexTangent.w, normal);
		NormalMatrix = rotation;
	}
	else
	{
		// An object-space normal map gives the normal of the surface whose texture this shows: turn it onto this face
		TangentSpaceMatrix = mat3(1.0);
		NormalMatrix = rotation * pieceTurn(normalize(vertexTangent.xyz), normalize(vertexNormal));
	}
	vec3 cameraVec = normalize(cameraPos.xyz - posModelSpace);
	lightDir = -normalize(lightPosition.xyz);
	halfVec = lightDir + cameraVec;
	uvLightmap = vec4((ModelUVLightmapMatrix * vec4(posModelSpace, 1.0)).xy, 0.0, 0.0);

	vec4 viewPosition = ViewMatrix * vec4(posModelSpace, 1.0);
	posViewSpace = viewPosition.xyz;
	gl_Position = ProjectionMatrix * viewPosition;

	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	colour = vec4(vec3(pose.brightness), 1.0);
	if (linearLighting != 0)
	{
		colour.rgb = wzSrgbToLinear(colour.rgb);
	}
	teamcolour = instanceTeamColour;
	packed_ecmState_alphaTest_texCoord = vec4(0.0, 0.0, vertexTexCoord.xy);

	gl_Position = wzFinalizeClip(gl_Position);
}
