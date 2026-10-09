// Corner shapes for UI boxes, as signed distances in pixels (negative inside), for a box centered on the origin.
//
// shapeMode:
//   0 = rounded: `corner` is the corner's radius
//   1 = chamfered: `corner` is the length of the 45 degree cut along each side, and every corner of the result
//       (the cut's two ends included) is rounded by `soften` pixels
//   2 = hex ends: `corner` is how far the left and right ends come to a point (the slanted sides run from the
//       middle of each end to `corner` in from it, along the top and bottom), rounded by `soften` like chamfers
// The box is symmetric about both axes except for the corner size, which the caller picks for the quadrant.

float uiShapeSegmentDistance(vec2 p, vec2 a, vec2 b)
{
	vec2 pa = p - a;
	vec2 ba = b - a;
	float lengthSquared = dot(ba, ba);
	float t = (lengthSquared > 0.0) ? clamp(dot(pa, ba) / lengthSquared, 0.0, 1.0) : 0.0;
	return length(pa - ba * t);
}

float uiShapeRoundedDistance(vec2 p, vec2 halfSize, float radius)
{
	vec2 q = abs(p) - (halfSize - vec2(radius, radius));
	return length(max(q, vec2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - radius;
}

float uiShapeDistance(vec2 p, vec2 halfSize, float corner, float shapeMode, float soften)
{
	float smallest = min(halfSize.x, halfSize.y);
	if (shapeMode < 0.5)
	{
		return uiShapeRoundedDistance(p, halfSize, min(corner, smallest));
	}
	float r = clamp(soften, 0.0, smallest);
	vec2 cut = (shapeMode < 1.5) ? vec2(min(corner, smallest)) : vec2(min(corner, halfSize.x), halfSize.y);
	// The shape shrunk by r (its sides each moved in by r), whose distance less r rounds every corner by r
	float a = halfSize.x - r;
	float b = halfSize.y - r;
	if (cut.x < 0.01 || cut.y < 0.01)
	{
		return uiShapeRoundedDistance(p, halfSize, r);
	}
	// The cut's line, through (halfSize.x, halfSize.y - cut.y) and (halfSize.x - cut.x, halfSize.y), moved in by r
	vec2 n = normalize(vec2(cut.y, cut.x));
	float d = dot(n, vec2(halfSize.x, halfSize.y - cut.y)) - r;
	vec2 v1 = vec2(a, (d - n.x * a) / n.y);
	vec2 v2 = vec2((d - n.y * b) / n.x, b);
	if (v1.y >= b || v2.x >= a)
	{
		// A cut smaller than the rounding: only the rounding shows
		return uiShapeRoundedDistance(p, halfSize, r);
	}
	// A cut that reaches past the middle of a side (hex ends) meets the axis instead
	if (v1.y < 0.0)
	{
		v1 = vec2(d / n.x, 0.0);
	}
	if (v2.x < 0.0)
	{
		v2 = vec2(0.0, d / n.y);
	}
	vec2 q = abs(p);
	float inside = max(max(q.x - a, q.y - b), dot(n, q) - d);
	if (inside <= 0.0)
	{
		return inside - r;
	}
	float outside = min(min(uiShapeSegmentDistance(q, vec2(v1.x, 0.0), v1), uiShapeSegmentDistance(q, v1, v2)),
	                    uiShapeSegmentDistance(q, v2, vec2(0.0, v2.y)));
	return outside - r;
}
