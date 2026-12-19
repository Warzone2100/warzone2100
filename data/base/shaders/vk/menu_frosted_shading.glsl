// Frosted glass: the blurred backdrop at this pixel's screen position (no flip in GL or Vulkan), tinted, with a rim

#include "menu_common.glsl"
#include "ui_shape.glsl"

vec4 menuFrosted()
{
	vec2 screenUv = gl_FragCoord.xy * drawable.xy;
	vec2 uv = min(screenUv * uvScaleClamp.xy, uvScaleClamp.zw);
	// A small tent on top of the (already blurred) chain hides its block structure
	vec2 texel = drawable.xy * 6.0 * uvScaleClamp.xy;
	vec3 blurred = 0.25 * texture(sourceTexture, uv).rgb
		+ 0.1875 * (texture(sourceTexture, min(uv + vec2(texel.x, 0.0), uvScaleClamp.zw)).rgb
		          + texture(sourceTexture, max(uv - vec2(texel.x, 0.0), vec2(0.0))).rgb
		          + texture(sourceTexture, min(uv + vec2(0.0, texel.y), uvScaleClamp.zw)).rgb
		          + texture(sourceTexture, max(uv - vec2(0.0, texel.y), vec2(0.0))).rgb);
	vec3 c = mix(blurred, tint.rgb, tint.a);
	// grain, so the glass doesn't band
	c += (menuHash12(gl_FragCoord.xy) - 0.5) / 128.0;
	// a faint lighter edge along the top of the panel
	float topEdge = 1.0 - smoothstep(0.0, 0.035, localUv.y);
	c += vec3(0.06) * topEdge;
	float alpha = drawable.z;
	if (shape.w > 0.5)
	{
		// Cut to the panel's shape (rect is its UI rectangle)
		vec2 size = rect.zw - rect.xy;
		vec2 p = localUv * size - size * 0.5;
		float corner = (p.x < 0.0) ? ((p.y < 0.0) ? corners.x : corners.z) : ((p.y < 0.0) ? corners.y : corners.w);
		alpha *= clamp(0.5 - uiShapeDistance(p, size * 0.5, corner, shape.x, shape.y), 0.0, 1.0);
	}
	return vec4(c, alpha);
}
