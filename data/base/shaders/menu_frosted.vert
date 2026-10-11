// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Frosted glass panel: the blurred Design Bay behind a menu panel

layout(std140) uniform cbuffer {
	mat4 transformationMatrix;
	vec4 uvScaleClamp;  // of the blurred backdrop
	vec4 drawable;      // xy = 1 / drawable size, z = blur visibility, w = corner radius (px)
	vec4 tint;          // rgb, a = tint amount
	vec4 rect;          // the panel rect in drawable pixels (x0, y0, x1, y1), for the rim highlight
	vec4 shape;         // corner shape (ui_shape.glsl): x = mode, y = soften (px), w = 1 to cut the panel to it
	vec4 corners;       // per corner (top left, top right, bottom left, bottom right), px
};

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec4 vertex;
out vec2 localUv;
#else
attribute vec4 vertex;
varying vec2 localUv;
#endif

void main()
{
	localUv = vertex.xy;
	gl_Position = transformationMatrix * vec4(vertex.xy, 0.0, 1.0);
}
