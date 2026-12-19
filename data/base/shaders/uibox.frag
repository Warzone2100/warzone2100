// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.20 - 1.50 core.)

// Styled UI box: gradient fill with shaped falloff and ordered dithering,
// plus optional SDF corners (rounded, chamfered or hex ends) and border, in a single pass.

layout(std140) uniform cbuffer {
	mat4 transformationMatrix;
	vec2 size;				// quad size in pixels
	vec2 gradientDir;		// (0,1)=vertical, (1,0)=horizontal, (0,0)=flat colorA
	vec4 colorA;			// fill at gradient start
	vec4 colorB;			// fill at gradient end
	vec4 borderColor;
	vec4 cornerRadii;		// px per corner: (topLeft, topRight, bottomLeft, bottomRight) - 0 = sharp
	vec4 clipRect;			// visible region in quad-local pixels (x0, y0, x1, y1) - x1 <= x0 = no clipping
	float gradientExponent;	// 1.0 = linear, 2.0 = (1-t)^2 falloff from colorA
	float borderWidth;		// pixels, 0 = none
	float edgeSoftness;		// alpha fade width at the SDF edge, pixels (1.0 = crisp AA)
	float dashLength;		// border dashes, pixels along each straight side, 0 = solid border
	float dashGap;			// least gap between dashes, pixels
	float shapeMode;		// corner shape (ui_shape.glsl): 0 = rounded, 1 = chamfered, 2 = hex ends
	float shapeSoften;		// chamfered and hex: how much their corners are rounded, pixels
	float shapePadding;
	vec4 clipFade;			// fade lengths inside clipRect's edges, pixels: (top, bottom, left, right) - 0 = a crisp cut
};

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec2 uv;
out vec4 FragColor;
#else
varying vec2 uv;
#endif

#include "ui_shape.glsl"

// How much of a border fragment a dash covers: along each straight side, whole dashes evenly spaced with a gap at
// both ends, with the rounded corners whole
float dashCoverage(vec2 p, float cornerRadius)
{
	vec2 halfSize = size * 0.5;
	if (abs(p.x) > halfSize.x - cornerRadius && abs(p.y) > halfSize.y - cornerRadius)
	{
		return 1.0;
	}
	float along;
	float sideLength;
	if (halfSize.y - abs(p.y) < halfSize.x - abs(p.x))
	{
		vec2 ends = (p.y < 0.0) ? cornerRadii.xy : cornerRadii.zw;
		along = p.x + halfSize.x - ends.x;
		sideLength = size.x - ends.x - ends.y;
	}
	else
	{
		vec2 ends = (p.x < 0.0) ? cornerRadii.xz : cornerRadii.yw;
		along = p.y + halfSize.y - ends.x;
		sideLength = size.y - ends.x - ends.y;
	}
	float count = max(1.0, floor((sideLength - dashGap) / (dashLength + dashGap)));
	float gap = (sideLength - count * dashLength) / (count + 1.0);
	float local = along - gap;
	float period = dashLength + gap;
	float index = floor(local / period);
	if (index < 0.0 || index >= count)
	{
		return 0.0;
	}
	float within = local - index * period;
	return clamp(min(within, dashLength - within) + 0.5, 0.0, 1.0);
}

void main()
{
	// Gradient: shaped so that with exponent e, the blend weight toward colorA
	// is exactly (1-t)^e - i.e. e=2 reproduces a quadratic "175*(1-t)^2" falloff.
	float t = clamp(dot(uv, gradientDir), 0.0, 1.0);
	t = 1.0 - pow(1.0 - t, gradientExponent);
	vec4 fill = mix(colorA, colorB, t);

	// Ordered dither (+-0.5/255, incl. alpha) to prevent mach banding on wide,
	// dark gradients in 8-bit render targets.
	float noise = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
	fill += vec4((noise - 0.5) * (1.0 / 255.0));

	// Signed distance to the box's shape, in pixels (negative = inside),
	// with a per-corner size (radius, or cut) selected by this fragment's quadrant
	// (uv origin is the top-left corner, so p.y < 0 is the top half)
	vec2 p = uv * size - size * 0.5;
	float cornerRadius = (p.x < 0.0) ? ((p.y < 0.0) ? cornerRadii.x : cornerRadii.z)
	                                 : ((p.y < 0.0) ? cornerRadii.y : cornerRadii.w);
	float dist = uiShapeDistance(p, size * 0.5, cornerRadius, shapeMode, shapeSoften);

	vec4 shaded = fill;
	if (borderWidth > 0.0)
	{
		float borderMix = clamp(dist + borderWidth + 0.5, 0.0, 1.0);
		if (dashLength > 0.0)
		{
			borderMix *= dashCoverage(p, cornerRadius);
		}
		// Mixed premultiplied, so a see-through fill's color doesn't bleed into the border's
		// anti-aliased pixels (a faint white fill would light up the slanted and curved edges)
		vec4 mixed = mix(vec4(fill.rgb * fill.a, fill.a), vec4(borderColor.rgb * borderColor.a, borderColor.a), borderMix);
		shaded = (mixed.a > 0.0001) ? vec4(mixed.rgb / mixed.a, mixed.a) : vec4(borderColor.rgb, 0.0);
	}
	// Anti-aliased edge - widths > 1px give a soft, blurred-looking rim.
	// Soft rims are smoothstepped: a linear ramp's start/end derivative
	// kinks read as harsh edges at wide widths. Crisp (<= 1px) AA edges
	// keep the plain linear ramp.
	float edgeT = clamp((0.5 - dist) / max(edgeSoftness, 1.0), 0.0, 1.0);
	if (edgeSoftness > 1.0)
	{
		edgeT = edgeT * edgeT * (3.0 - 2.0 * edgeT);
	}
	shaded.a *= edgeT;

	// Optional clip: cut the (full) shape at the clip rect's edges, with a
	// crisp 1px AA cut - partially visible rounded corners render as
	// truncated arcs, not reshaped ones. Edges with a fade length fade out
	// over that many pixels inside the clip instead (a scrolling list's ends)
	if (clipRect.z > clipRect.x && clipRect.w > clipRect.y)
	{
		vec2 pos = uv * size;
		vec2 clipCenter = (clipRect.xy + clipRect.zw) * 0.5;
		vec2 clipHalfExtent = (clipRect.zw - clipRect.xy) * 0.5;
		vec2 cq = abs(pos - clipCenter) - clipHalfExtent;
		float clipDist = length(max(cq, vec2(0.0, 0.0))) + min(max(cq.x, cq.y), 0.0);
		shaded.a *= clamp(0.5 - clipDist, 0.0, 1.0);
		vec4 inset = vec4(pos.y - clipRect.y, clipRect.w - pos.y, pos.x - clipRect.x, clipRect.z - pos.x);
		vec4 fade = clamp(inset / max(clipFade, vec4(0.001)), 0.0, 1.0);
		fade = mix(vec4(1.0), fade, step(vec4(0.5), clipFade));
		shaded.a *= fade.x * fade.y * fade.z * fade.w;
	}

	#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
	FragColor = shaded;
	#else
	gl_FragColor = shaded;
	#endif
}
