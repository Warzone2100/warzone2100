// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.20 - 1.50 core.)

// Text, cut and faded by the UI clip (rect_fade_common.glsl)

#include "rect_fade_common.glsl"
uniform sampler2D Texture;

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec2 uv;
in vec2 clipPosition;
#else
varying vec2 uv;
varying vec2 clipPosition;
#endif

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
out vec4 FragColor;
#else
// Uses gl_FragColor
#endif

void main()
{
	// (premultiplied: the text blend mode takes the faded color as is)
	float fade = uiClipFade(clipPosition);
	#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
	vec4 texColour = texture(Texture, uv) * color.a;
	FragColor = texColour * color * fade;
	#else
	vec4 texColour = texture2D(Texture, uv) * color.a;
	gl_FragColor = texColour * color * fade;
	#endif

	// gl_FragData[1] apparently fails to compile for some people, see #4584.
	// GL::SC(Error:High) : 0:12(2): error: array index must be < 1
	//gl_FragData[0] = texColour * color;
	//gl_FragData[1] = texColour;
}
