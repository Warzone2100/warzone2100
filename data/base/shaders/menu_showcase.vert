// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) model vertex shader

#include "menu_showcase_uniforms.glsl"
#include "mesh_shading_normal.glsl"

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
#define NEWGL
#endif

#ifdef NEWGL
in vec4 vertex;
in vec3 vertexNormal;
in vec4 vertexTexCoord;
in vec4 vertexTangent;
out vec3 posWorld;
out vec3 posModel;
out vec3 normalWorld;
out vec2 texCoord;
out mat3 TangentSpaceMatrix;
#else
attribute vec4 vertex;
attribute vec3 vertexNormal;
attribute vec4 vertexTexCoord;
attribute vec4 vertexTangent;
varying vec3 posWorld;
varying vec3 posModel;
varying vec3 normalWorld;
varying vec2 texCoord;
varying mat3 TangentSpaceMatrix;
#endif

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
}
