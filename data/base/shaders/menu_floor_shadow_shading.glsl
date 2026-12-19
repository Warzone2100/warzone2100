// Design Bay: the floor's shadows at half resolution, the key light's (r) and the sky visibility (g), where each
// pixel's view ray meets the floor (1 where it doesn't).
// Expects the background's uniforms, MENU_SHADOWS 1 with shadowAtlas and shadowDome, and texCoords.

#include "menu_common.glsl"
#include "menu_lighting.glsl"

vec4 menuFloorShadow()
{
	vec2 ndc = texCoords * 2.0 - 1.0;
	ndc.y *= MENU_NDC_Y_SIGN;
	vec4 farH = InvViewProj * vec4(ndc, 1.0, 1.0);
	vec3 ro = CameraPos.xyz;
	vec3 rd = normalize(farH.xyz / farH.w - ro);
	vec2 keySky = vec2(1.0);
	if (KeyDir.w > 0.5 && rd.y < -1e-4)
	{
		keySky = menuFloorShadows(ro + rd * (-ro.y / rd.y), gl_FragCoord.xy);
	}
	return vec4(keySky, 0.0, 1.0);
}
