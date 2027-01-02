#version 450

#include "wz_clip_space.glsl"

// Smoke puffs for the depth slices

layout(std140, set = 0, binding = 0) uniform cbuffer {
#include "../smoke_frame.glsl"
};

layout(location = 0) in vec2 vertex; // corner (-1 to 1)
layout(location = 9) in vec4 instancePackedValues; // SmokePuffInstance::positionRadius
layout(location = 10) in vec4 instanceColour; // SmokePuffInstance::look
layout(location = 11) in vec4 instanceTeamColour; // SmokePuffInstance::seed

layout(location = 0) out vec4 puff; // xy = corner, z = seed, w = thickness
layout(location = 1) out float radius;
layout(location = 2) out float viewDepth;

#include "../smoke_puff_vertex_common.glsl"

void main()
{
	gl_Position = smokePuffCorner(instancePackedValues, vertex);
	radius = instancePackedValues.w;
	viewDepth = gl_Position.w;
	puff = vec4(vertex, instanceTeamColour.x, smokePuffThickness(instanceColour.a, viewDepth, radius));
	gl_Position.y *= -1.;
	gl_Position.z = (gl_Position.z + gl_Position.w) / 2.0;

	gl_Position = wzFinalizeClip(gl_Position);
}
