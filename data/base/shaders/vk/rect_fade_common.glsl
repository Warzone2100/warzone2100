// The textured rect and text programs' constants: rect_common's, and the UI clip's edges and edge fades
// (pie_PushUIClip) in clip space. Each of fadeX and fadeY is (edge, where its fade ends, opposite edge, where its
// fade ends), all 0 for no clip.

layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 transformationMatrix;
	vec2 tuv_offset;
	vec2 tuv_scale;
	vec4 color;
	vec4 fadeX;
	vec4 fadeY;
#ifdef WZ_TEXT_OUTLINE
	vec4 outlineColor;
#endif
};

// How much of a pixel at `position` (clip space, before Vulkan's flip) the clip leaves: 0 outside it, rising over
// each edge's fade
float uiClipFade(vec2 position)
{
	if (fadeY.x == fadeY.y)
	{
		return 1.0;
	}
	vec2 across = clamp(vec2(position.x - fadeX.x, position.x - fadeX.z) / vec2(fadeX.y - fadeX.x, fadeX.w - fadeX.z), 0.0, 1.0);
	vec2 down = clamp(vec2(position.y - fadeY.x, position.y - fadeY.z) / vec2(fadeY.y - fadeY.x, fadeY.w - fadeY.z), 0.0, 1.0);
	return across.x * across.y * down.x * down.y;
}
