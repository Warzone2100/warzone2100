// Shared by the OpenGL and Vulkan versions of smoke_haze_light.frag

// Point lights on the haze at one texel of the haze light. Texels are fixed in the world, so that the light doesn't
// flicker as the camera moves.
vec3 hazeLightAt(vec2 pixel)
{
	vec2 mapPosition = groundWindow.xy + pixel * drawParams.w;
	vec2 uv = (mapPosition - groundWindow.xy) * groundWindow.zw;
	vec4 ground = textureLod(groundAirTexture, uv, 0.0);
	if (hazeParams.z <= 0.0 || ground.a < 0.01 || max(uv.x, uv.y) > 1.0)
	{
		return vec3(0.0); // no haze nearby
	}
	float height = ground.r / ground.a * hazeParams.w + hazeParams.x * 0.5;
	return smokePointLightAt(lightmap_tex, vec3(mapPosition.x, height, -mapPosition.y), cameraUp.w > 0.5);
}
