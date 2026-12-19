#version 450

#include "wz_clip_space.glsl"

// Design Bay (menu scene) model vertex shader

#include "menu_showcase_uniforms.glsl"
#include "mesh_shading_normal.glsl"

layout(location = 0) in vec4 vertex;
layout(location = 3) in vec3 vertexNormal;
layout(location = 1) in vec4 vertexTexCoord;
layout(location = 4) in vec4 vertexTangent;

layout(location = 0) out vec3 posWorld;
layout(location = 1) out vec3 posModel;
layout(location = 2) out vec3 normalWorld;
layout(location = 3) out vec2 texCoord;
layout(location = 4) out mat3 TangentSpaceMatrix; // occupies locations 4, 5, 6

void main()
{
	texCoord = vertexTexCoord.xy;
	posModel = vertex.xyz;
	vec4 world = ModelMatrix * vec4(vertex.xyz, 1.0);
	posWorld = world.xyz;
	// As the game does: classic meshes (no tangents) store inverted normals
	normalWorld = wzWorldShadingNormal(mat3(NormalMatrix), vertexNormal, int(flags.w));
	if (flags.w > 0.5)
	{
		vec3 t = normalize(mat3(NormalMatrix) * vertexTangent.xyz);
		vec3 b = cross(normalWorld, t) * vertexTangent.w;
		TangentSpaceMatrix = mat3(t, b, normalWorld);
	}
	else
	{
		TangentSpaceMatrix = mat3(1.0);
	}
	gl_Position = ProjectionMatrix * ViewMatrix * world;
	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
