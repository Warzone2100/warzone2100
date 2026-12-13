// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.20 - 1.50 core.)

// rect.vert, passing the clip space position on for the UI clip's edge fades (rect_fade_common.glsl)

#include "rect_fade_common.glsl"

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec4 vertex;
out vec2 uv;
out vec2 clipPosition;
#else
attribute vec4 vertex;
varying vec2 uv;
varying vec2 clipPosition;
#endif

void main()
{
	gl_Position = transformationMatrix * vertex;
	clipPosition = gl_Position.xy / gl_Position.w;
	uv = tuv_scale * vertex.xy + tuv_offset;
}
