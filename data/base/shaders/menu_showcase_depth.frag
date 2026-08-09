// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core, and GLSL ES 3.00.)

// Design Bay (menu scene) shadow atlas depth pass (depth only - no color output).
// Nothing may spill into a neighboring tile.

in vec2 tileLocal;

void main()
{
	if (abs(tileLocal.x) > 1.0 || abs(tileLocal.y) > 1.0)
	{
		discard;
	}
}
