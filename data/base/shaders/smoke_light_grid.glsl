	// Members of the uniform block, after smoke_frame.glsl: the light grid of SmokeLitConstants
	ivec4 lightGridArea;
	int lightGridCellSize;

	// Which transport carries the light arrays: 1 buffer texture, 2 storage buffer, 3 textures.
	// Patched at load on OpenGL, fixed at build time on Vulkan (wz_shader_constants.glsl).
#ifndef WZ_LIGHT_TRANSPORT
#define WZ_LIGHT_TRANSPORT 3
#endif
