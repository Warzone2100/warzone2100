#version 450

#include "wz_clip_space.glsl"

// Design Bay (menu scene) particles: dust motes and sparks, as camera facing quads built on the CPU

layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 ViewProj;
	vec4 params; // x = output linear
};

layout(location = 0) in vec4 vertex;
layout(location = 1) in vec4 vertexTexCoord;
layout(location = 2) in vec4 vertexColor;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 colour;

void main()
{
	uv = vertexTexCoord.xy;
	colour = vertexColor;
	gl_Position = ViewProj * vec4(vertex.xyz, 1.0);
	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
