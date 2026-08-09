// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay settled accumulation: while the scene is still, each frame (drawn a fraction of a pixel aside) is
// blended into a running mean for a supersampled image. While it moves, alpha is 1 (a copy).

layout(std140) uniform cbuffer {
	vec4 uvScaleClamp; // of the scene color
	vec4 params;       // x = this frame's weight (1 = a copy), yzw = (unused)
};

uniform sampler2D sceneColor;

in vec2 texCoords;
out vec4 FragColor;

void main()
{
	vec3 c = texture(sceneColor, min(texCoords * uvScaleClamp.xy, uvScaleClamp.zw)).rgb;
	FragColor = vec4(c, params.x);
}
