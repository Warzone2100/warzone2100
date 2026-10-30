#version 450

// Debris chips in the depth + normal prepass. Their faces are flat, so their normals come from the position.

layout(location = 0) in vec3 viewPosition;
layout(location = 0) out vec4 FragColor;

#define MESH_SSAO_WEIGHT 1.0

void main()
{
	vec3 n = normalize(cross(dFdx(viewPosition), dFdy(viewPosition)));
	// Toward the camera
	n = (dot(n, viewPosition) > 0.0) ? -n : n;
	FragColor = vec4(n * 0.5 + 0.5, MESH_SSAO_WEIGHT);
}
