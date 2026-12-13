#version 450

#include "wz_clip_space.glsl"

// rect.vert, passing the clip space position on for the UI clip's edge fades (rect_fade_common.glsl)

#include "rect_fade_common.glsl"

layout(location = 0) in vec4 vertex;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 clipPosition;

void main()
{
	gl_Position = transformationMatrix * vertex;
	clipPosition = gl_Position.xy / gl_Position.w;
	uv = tuv_scale * vertex.xy + tuv_offset;
	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
