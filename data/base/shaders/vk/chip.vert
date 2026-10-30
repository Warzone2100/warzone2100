#version 450

#include "wz_clip_space.glsl"

// Debris chips for the instanced mesh fragment shader (tcmask_instanced.frag):
// each instance is a chip's spawn record, evaluated against the current time.

#include "tcmask_instanced.glsl"
#include "srgb.glsl"
#include "chip.glsl"

layout(location = 0) in vec4 chipCorner;
layout(location = 5) in vec4 chipA0;
layout(location = 6) in vec4 chipA1;
layout(location = 7) in vec4 chipA2;
layout(location = 8) in vec4 chipA3;

layout(location = 0) out vec3 normal;
layout(location = 1) out vec3 lightDir;
layout(location = 2) out vec3 halfVec;
layout(location = 3) out mat3 NormalMatrix;
layout(location = 6) out mat3 TangentSpaceMatrix;
layout(location = 9) out vec4 colour;
layout(location = 10) out vec4 teamcolour;
layout(location = 11) out vec4 packed_ecmState_alphaTest_texCoord;
layout(location = 12) out vec4 uvLightmap; // uvLightmap in .xy, heightAboveTerrain in .z, heat in .w
layout(location = 13) out vec3 posModelSpace;
layout(location = 14) out vec3 posViewSpace;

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

	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	colour = chip.color;
	if (linearLighting != 0)
	{
		colour.rgb = wzSrgbToLinear(colour.rgb);
	}
	teamcolour = vec4(0.5);
	packed_ecmState_alphaTest_texCoord = vec4(0.0, 0.0, chip.texCoord);

	gl_Position = wzFinalizeClip(gl_Position);
}
