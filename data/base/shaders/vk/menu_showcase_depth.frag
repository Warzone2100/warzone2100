#version 450

// Design Bay (menu scene) shadow atlas depth pass (depth only - no color output).
// Nothing may spill into a neighboring tile.

layout(location = 0) in vec2 tileLocal;

void main()
{
	if (abs(tileLocal.x) > 1.0 || abs(tileLocal.y) > 1.0)
	{
		discard;
	}
}
