// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.40 - 1.50 core.)

#include "view_position.glsl"
#include "distance_fog.glsl"
#include "srgb.glsl"

layout(std140) uniform cbuffer {
	mat4 invProjectionMatrix;
	vec4 sceneUvScaleClamp;
	vec4 depthUvScaleClamp;
	vec4 normalsUvScaleClamp;
	vec4 ssaoUvScaleClamp;
	vec4 ssrUvScaleClamp;
	vec4 fogColor;
	float fogBegin;
	float fogEnd;
	float fogEnabled;
	float ssaoIntensity; // 0 = SSAO is off
	float ssrIntensity;  // 0 = SSR is off
	float ssrF0;
	float linearLighting;
	float sceneMsaa;
};

uniform sampler2D sceneTexture;
uniform highp sampler2D prepassDepth;
uniform sampler2D prepassNormals;
uniform sampler2D ssaoTexture;
uniform sampler2D ssrTexture;

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
#define NEWGL
#else
#define texture(tex, uv) texture2D(tex, uv)
#endif

#ifdef NEWGL
in vec2 texCoords;
#else
varying vec2 texCoords;
#endif

#ifdef NEWGL
out vec4 FragColor;
#else
// Uses gl_FragColor
#endif

// Applies SSAO, SSR and fog. The textures of an effect that is off aren't bound.
// They were tuned for display values, so under linear lighting they run in display space.

const float SKY_DEPTH_THRESHOLD = 0.9999;
const float SSR_WEIGHT_EPSILON = 1e-3;
const float NORMAL_LENGTH_EPSILON = 1e-5;
// Schlick F(N,V). ScenePass has already alpha-blended water over the terrain
// (recordScenePass draws water before opaque meshes). This pass runs
// after that, so the amount is how much SSR replaces that water+bed color;
// (1 - F) keeps the ScenePass water look. No min-F floor: that replaced
// look-down water with sky/SSR.
// Exponent 5 stays near F0 until grazing. 3 lifts the default RTS tilt without
// the glassy mid-angles of 2. Look-down is still F0.
const float SCHLICK_EXPONENT = 3.0;

vec3 getViewPosition(float depth)
{
	return wzGetViewPosition(texCoords, depth, invProjectionMatrix);
}

float samplePrepassDepth()
{
	return texture(prepassDepth, clamp(texCoords * depthUvScaleClamp.xy, vec2(0.0), depthUvScaleClamp.zw)).r;
}

// weight is the prepass normals' A (1 = apply). Water prepass writes 0, so lakes get no AO.
vec3 applySsao(vec3 color, float weight)
{
	vec2 aoUv = clamp(texCoords * ssaoUvScaleClamp.xy, vec2(0.0), ssaoUvScaleClamp.zw);
	// Can be negative when ssaoIntensity is above 1
	return color * max(mix(1.0, texture(ssaoTexture, aoUv).r, ssaoIntensity * weight), 0.0);
}

vec3 applySsr(vec3 color, vec4 normals)
{
	// The inverse of the SSAO weight identifies SSR-eligible water
	float ssrWeight = 1.0 - normals.a;
	if (ssrWeight < SSR_WEIGHT_EPSILON)
	{
		return color;
	}
	vec4 ssr = texture(ssrTexture, clamp(texCoords * ssrUvScaleClamp.xy, vec2(0.0), ssrUvScaleClamp.zw));
	if (ssr.a < SSR_WEIGHT_EPSILON)
	{
		return color;
	}

	vec3 N = normals.xyz * 2.0 - 1.0;
	float nLen = length(N);
	N = (nLen < NORMAL_LENGTH_EPSILON) ? vec3(0.0, 0.0, -1.0) : (N / nLen);
	// View space is +Z into the scene. Toward-camera V makes ndotv = 1 when
	// looking down at water (same quantity as generate's dot(N, -V)).
	vec3 V = normalize(-getViewPosition(samplePrepassDepth()));
	float ndotv = clamp(dot(N, V), 0.0, 1.0);
	float F = ssrF0 + (1.0 - ssrF0) * pow(1.0 - ndotv, SCHLICK_EXPONENT);

	// ssrIntensity is an overall gain, not a floor.
	// ssr is premultiplied; unpremultiply for the mix color, keep a as the weight.
	vec3 refl = ssr.rgb / max(ssr.a, SSR_WEIGHT_EPSILON);
	return mix(color, refl, clamp(ssrWeight * F * ssr.a * ssrIntensity, 0.0, 1.0));
}

// With MSAA, a pixel's color can mix terrain and sky, but its prepass depth is from the pixel's middle alone.
// Where that is sky, the nearest depth next to it stands in, or the terrain's share would show unfogged
// (a dark line where distant hills meet the sky).
float sampleFogDepth()
{
	float depth = samplePrepassDepth();
	if (sceneMsaa > 0.5 && depth >= SKY_DEPTH_THRESHOLD)
	{
		vec2 uv = texCoords * depthUvScaleClamp.xy;
		vec2 texel = 1.0 / vec2(textureSize(prepassDepth, 0));
		depth = min(depth, texture(prepassDepth, clamp(uv + vec2(texel.x, 0.0), vec2(0.0), depthUvScaleClamp.zw)).r);
		depth = min(depth, texture(prepassDepth, clamp(uv - vec2(texel.x, 0.0), vec2(0.0), depthUvScaleClamp.zw)).r);
		depth = min(depth, texture(prepassDepth, clamp(uv + vec2(0.0, texel.y), vec2(0.0), depthUvScaleClamp.zw)).r);
		depth = min(depth, texture(prepassDepth, clamp(uv - vec2(0.0, texel.y), vec2(0.0), depthUvScaleClamp.zw)).r);
	}
	return depth;
}

vec3 applyFog(vec3 color)
{
	float depth = sampleFogDepth();
	if (depth >= SKY_DEPTH_THRESHOLD)
	{
		// Sky / no prepass geometry: skybox already applied its own fog in ScenePass
		return color;
	}
	vec3 fog = (linearLighting > 0.5) ? wzLinearToSrgb(fogColor.rgb) : fogColor.rgb;
	return mix(color, fog, wzDistanceFogAmount(length(getViewPosition(depth)), fogBegin, fogEnd));
}

void main()
{
	vec3 color = texture(sceneTexture, clamp(texCoords * sceneUvScaleClamp.xy, vec2(0.0), sceneUvScaleClamp.zw)).rgb;
	if (linearLighting > 0.5)
	{
		color = wzLinearToSrgb(color);
	}

	if (ssaoIntensity > 0.0 || ssrIntensity > 0.0)
	{
		vec4 normals = texture(prepassNormals, clamp(texCoords * normalsUvScaleClamp.xy, vec2(0.0), normalsUvScaleClamp.zw));
		if (ssaoIntensity > 0.0)
		{
			color = applySsao(color, normals.a);
		}
		if (ssrIntensity > 0.0)
		{
			color = applySsr(color, normals);
		}
	}
	if (fogEnabled > 0.5)
	{
		color = applyFog(color);
	}

	if (linearLighting > 0.5)
	{
		color = wzSrgbToLinear(color);
	}

	#ifdef NEWGL
	FragColor = vec4(color, 1.0);
	#else
	gl_FragColor = vec4(color, 1.0);
	#endif
}
