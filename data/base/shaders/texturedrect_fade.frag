// Version directive is set by Warzone when loading the shader
// (This shader supports GLSL 1.20 - 1.50 core.)

// texturedrect.frag, cut and faded by the UI clip (rect_fade_common.glsl)

#include "rect_fade_common.glsl"
uniform sampler2D Texture;

#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
in vec2 uv;
in vec2 clipPosition;
out vec4 FragColor;
#else
varying vec2 uv;
varying vec2 clipPosition;
#endif

void main()
{
	#if (!defined(GL_ES) && (__VERSION__ >= 130)) || (defined(GL_ES) && (__VERSION__ >= 300))
	FragColor = texture(Texture, uv) * color;
	FragColor.a *= uiClipFade(clipPosition);
	#else
	gl_FragColor = texture2D(Texture, uv) * color;
	gl_FragColor.a *= uiClipFade(clipPosition);
	#endif
}
