#version 450

// Design Bay settled accumulation: while the scene is still, each frame (drawn a fraction of a pixel aside) is
// blended into a running mean for a supersampled image. While it moves, alpha is 1 (a copy).

layout(std140, set = 0, binding = 0) uniform cbuffer {
	vec4 uvScaleClamp; // of the scene color
	vec4 params;       // x = this frame's weight (1 = a copy), yzw = (unused)
};

layout(set = 1, binding = 0) uniform sampler2D sceneColor;

layout(location = 0) in vec2 texCoords;
layout(location = 0) out vec4 FragColor;

void main()
{
	vec3 c = texture(sceneColor, min(texCoords * uvScaleClamp.xy, uvScaleClamp.zw)).rgb;
	FragColor = vec4(c, params.x);
}
