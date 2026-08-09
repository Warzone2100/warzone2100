#version 450

#include "wz_clip_space.glsl"

// Design Bay (menu scene) shadow atlas depth pass: one light view, squeezed into its tile of the atlas

layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 ModelViewProjectionMatrix;
	vec4 tile; // xy = NDC scale, zw = NDC offset of the tile
};

layout(location = 0) in vec4 vertex;
layout(location = 0) out vec2 tileLocal;

void main()
{
	vec4 p = ModelViewProjectionMatrix * vec4(vertex.xyz, 1.0);
	tileLocal = p.xy / p.w;
	p.xy = (tileLocal * tile.xy + tile.zw) * p.w;
	gl_Position = p;
	// Like the game's shadow pass: no y flip, depth remapped to 0..1
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
