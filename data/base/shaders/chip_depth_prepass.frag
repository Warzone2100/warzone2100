// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Debris chips in the depth + normal prepass. Their faces are flat, so their normals come from the position.

in highp vec3 viewPosition;
out vec4 FragColor;

#define MESH_SSAO_WEIGHT 1.0

void main()
{
	vec3 n = normalize(cross(dFdx(viewPosition), dFdy(viewPosition)));
	// Toward the camera
	n = (dot(n, viewPosition) > 0.0) ? -n : n;
	FragColor = vec4(n * 0.5 + 0.5, MESH_SSAO_WEIGHT);
}
