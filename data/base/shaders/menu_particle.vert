// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) particles: dust motes and sparks, as camera facing quads built on the CPU

layout(std140) uniform cbuffer {
	mat4 ViewProj;
	vec4 params; // x = output linear
};

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec4 vertex;
in vec4 vertexTexCoord;
in vec4 vertexColor;
out vec2 uv;
out vec4 colour;
#else
attribute vec4 vertex;
attribute vec4 vertexTexCoord;
attribute vec4 vertexColor;
varying vec2 uv;
varying vec4 colour;
#endif

void main()
{
	uv = vertexTexCoord.xy;
	colour = vertexColor;
	gl_Position = ViewProj * vec4(vertex.xyz, 1.0);
}
