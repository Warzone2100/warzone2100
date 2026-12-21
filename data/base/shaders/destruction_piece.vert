// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Destroyed structures' pieces for the instanced mesh fragment shader (tcmask_instanced.frag):
// each vertex is placed by its piece's pose.

#include "tcmask_instanced.glsl"
#include "srgb.glsl"

uniform highp sampler2D piecePoses;

#include "destruction_piece.glsl"

in vec4 vertex;
in vec4 vertexTexCoord; // texture coordinates in .xy, piece in .z
in vec3 vertexNormal; // outward
in vec4 vertexTangent; // tangent and handedness, or with an object-space normal map, the normal of the surface whose texture it shows
in vec4 pieceInstance; // origin in .xyz, first pose slot in .w
in vec4 instanceTeamColour;

out vec3 normal, lightDir, halfVec;
out mat3 NormalMatrix;
out mat3 TangentSpaceMatrix;
out vec4 colour;
out vec4 teamcolour;
out vec4 packed_ecmState_alphaTest_texCoord;
out vec4 uvLightmap; // uvLightmap in .xy, heightAboveTerrain in .z, heat in .w
out vec3 posModelSpace;
out vec3 posViewSpace;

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

	colour = vec4(vec3(pose.brightness), 1.0);
	if (linearLighting != 0)
	{
		colour.rgb = wzSrgbToLinear(colour.rgb);
	}
	teamcolour = instanceTeamColour;
	packed_ecmState_alphaTest_texCoord = vec4(0.0, 0.0, vertexTexCoord.xy);
}
