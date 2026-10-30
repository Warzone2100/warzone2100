#version 450

#include "wz_clip_space.glsl"

// Debris chips in the depth + normal prepass (chip_depth_prepass.frag)

layout(std140, set = 0, binding = 0) uniform globaluniforms {
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
	vec4 chipParams; // x = graphicsTime ms, modulo 2^24
};

#include "chip.glsl"

layout(location = 0) in vec4 chipCorner;
layout(location = 5) in vec4 chipA0;
layout(location = 6) in vec4 chipA1;
layout(location = 7) in vec4 chipA2;
layout(location = 8) in vec4 chipA3;

layout(location = 0) out vec3 viewPosition;

void main()
{
	ChipVertex chip = chipEvaluate(chipCorner, chipA0, chipA1, chipA2, chipA3, chipParams.x);
	viewPosition = (ViewMatrix * vec4(chip.position, 1.0)).xyz;
	if (!chip.visible)
	{
		gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
		return;
	}
	gl_Position = ProjectionMatrix * (ViewMatrix * vec4(chip.position, 1.0));

	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
