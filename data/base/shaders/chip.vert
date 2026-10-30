// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Debris chips for the instanced mesh fragment shader (tcmask_instanced.frag):
// each instance is a chip's spawn record, evaluated against the current time.

#include "tcmask_instanced.glsl"
#include "srgb.glsl"
#include "chip.glsl"

in vec4 chipCorner;
in vec4 chipA0;
in vec4 chipA1;
in vec4 chipA2;
in vec4 chipA3;

out vec3 normal, lightDir, halfVec;
out mat3 NormalMatrix;
out mat3 TangentSpaceMatrix;
out vec4 colour;
out vec4 teamcolour;
out vec4 packed_ecmState_alphaTest_texCoord;
out vec4 uvLightmap; // uvLightmap in .xy, heightAboveTerrain in .z, heat in .w
out vec3 posModelSpace;
out vec3 posViewSpace;

void main()
{
	ChipVertex chip = chipEvaluate(chipCorner, chipA0, chipA1, chipA2, chipA3, chipTime);
	if (!chip.visible)
	{
		gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
		return;
	}

	normal = chip.normal;
	NormalMatrix = mat3(1.0);
	TangentSpaceMatrix = mat3(1.0);
	posModelSpace = chip.position;
	vec3 cameraVec = normalize(cameraPos.xyz - posModelSpace);
	lightDir = -normalize(lightPosition.xyz);
	halfVec = lightDir + cameraVec;
	uvLightmap = vec4((ModelUVLightmapMatrix * vec4(posModelSpace, 1.0)).xy, 0.0, chip.heat);

	vec4 viewPosition = ViewMatrix * vec4(posModelSpace, 1.0);
	posViewSpace = viewPosition.xyz;
	gl_Position = ProjectionMatrix * viewPosition;

	colour = chip.color;
	if (linearLighting != 0)
	{
		colour.rgb = wzSrgbToLinear(colour.rgb);
	}
	teamcolour = vec4(0.5);
	packed_ecmState_alphaTest_texCoord = vec4(0.0, 0.0, chip.texCoord);
}
