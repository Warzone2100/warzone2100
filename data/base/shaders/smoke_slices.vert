// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Smoke puffs for the depth slices

layout(std140) uniform cbuffer {
#include "smoke_frame.glsl"
};

in vec2 vertex; // corner (-1 to 1)
in vec4 instancePackedValues; // SmokePuffInstance::positionRadius
in vec4 instanceColour; // SmokePuffInstance::look
in vec4 instanceTeamColour; // SmokePuffInstance::seed

out vec4 puff; // xy = corner, z = seed, w = thickness
out float radius;
out float viewDepth;

#include "smoke_puff_vertex_common.glsl"

void main()
{
	gl_Position = smokePuffCorner(instancePackedValues, vertex);
	radius = instancePackedValues.w;
	viewDepth = gl_Position.w;
	puff = vec4(vertex, instanceTeamColour.x, smokePuffThickness(instanceColour.a, viewDepth, radius));
}
