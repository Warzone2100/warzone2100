// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Debris chips in the depth + normal prepass (chip_depth_prepass.frag)

layout(std140) uniform globaluniforms {
	mat4 ProjectionMatrix;
	mat4 ViewMatrix;
	vec4 chipParams; // x = graphicsTime ms, modulo 2^24
};

#include "chip.glsl"

in vec4 chipCorner;
in vec4 chipA0;
in vec4 chipA1;
in vec4 chipA2;
in vec4 chipA3;

out highp vec3 viewPosition;

void main()
{
	ChipVertex chip = chipEvaluate(chipCorner, chipA0, chipA1, chipA2, chipA3, chipParams.x);
	viewPosition = (ViewMatrix * vec4(chip.position, 1.0)).xyz;
	gl_Position = chip.visible ? ProjectionMatrix * (ViewMatrix * vec4(chip.position, 1.0)) : vec4(0.0, 0.0, 0.0, 1.0);
}
