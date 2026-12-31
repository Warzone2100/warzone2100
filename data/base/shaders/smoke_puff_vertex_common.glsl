// Shared by the vertex shaders of smoke puffs. NOTE: Include the uniform block (smoke_frame.glsl) first

// Must match PUFF_THICKNESS_SCALE in atmosphere_pass.cpp
const float SMOKE_PUFF_THICKNESS_SCALE = 4.0;

vec4 smokePuffCorner(vec4 positionRadius, vec2 corner)
{
	return viewProjectionMatrix * vec4(positionRadius.xyz + (cameraRight.xyz * corner.x + cameraUp.xyz * corner.y) * positionRadius.w, 1.0);
}

// Fades puffs that are close to the camera
float smokePuffThickness(float thickness, float viewDepth, float radius)
{
	float depthRadius = radius * cameraPos.w;
	return thickness * SMOKE_PUFF_THICKNESS_SCALE * drawParams.x * smoothstep(depthRadius * 0.5, depthRadius * 3.0, viewDepth);
}
