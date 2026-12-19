// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) shadow atlas depth pass: one light view, squeezed into its tile of the atlas

layout(std140) uniform cbuffer {
	mat4 ModelViewProjectionMatrix;
	vec4 tile; // xy = NDC scale, zw = NDC offset of the tile
};

in vec4 vertex;
out vec2 tileLocal;

void main()
{
	vec4 p = ModelViewProjectionMatrix * vec4(vertex.xyz, 1.0);
	tileLocal = p.xy / p.w;
	p.xy = (tileLocal * tile.xy + tile.zw) * p.w;
	gl_Position = p;
}
