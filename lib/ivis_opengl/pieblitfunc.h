/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/***************************************************************************/
/*
 * pieBlitFunc.h
 *
 * patch for existing ivis rectangle draw functions.
 *
 */
/***************************************************************************/

#ifndef _pieBlitFunc_h
#define _pieBlitFunc_h

/***************************************************************************/

#include "gfx_pipelines.h"
#include "lib/framework/frame.h"
#include "lib/framework/string_ext.h"
#include "lib/framework/vector.h"
#include "lib/framework/wzstring.h"
#include "lib/framework/geometry.h"
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <nonstd/optional.hpp>
#include "piedef.h"
#include "ivisdef.h"
#include "pietypes.h"
#include "piepalette.h"
#include "pieclip.h"
#include <list>
#include <vector>
#include <map>
#include <memory>

/***************************************************************************/
/*
 *	Global Definitions
 */
/***************************************************************************/
#define NUM_BACKDROPS 7

/* These are Qamly's hacks used for map previews. They need to be power of
 * two sized until we clean up this mess properly. */
#define BACKDROP_HACK_WIDTH 512
#define BACKDROP_HACK_HEIGHT 512

/***************************************************************************/
/*
 *	Global Classes
 */
/***************************************************************************/

enum GFXTYPE
{
	GFX_TEXTURE,
	GFX_COLOUR,
	GFX_COUNT
};

/// Generic graphics using VBOs drawing class
class GFX
{
public:
	/// Initialize class and allocate GPU resources
	GFX(GFXTYPE type, int coordsPerVertex = 3);

	/// Destroy GPU held resources
	~GFX();

	GFX( const GFX& other ) = delete; // non construction-copyable
	GFX& operator=( const GFX& ) = delete; // non copyable

	/// Load texture data from file, allocate space for it, and put it on the GPU
	void loadTexture(const char *filename, gfx_api::texture_type textureType, int maxWidth = -1, int maxHeight = -1);

	void loadTexture(iV_Image&& bitmap, gfx_api::texture_type textureType, const std::string& filename, int maxWidth = -1, int maxHeight = -1);

	/// Allocate space on the GPU for texture of given parameters. If image is non-NULL,
	/// then that memory buffer is uploaded to the GPU.
	void makeTexture(size_t width, size_t height, const gfx_api::pixel_format& format = gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, const std::string& debugName = "");
	void makeCompatibleTexture(const iV_Image* image /*= nullptr*/, const std::string& filename);

	/// Upload given memory buffer to already allocated texture space on the GPU
	void updateTexture(const iV_Image& image /*= nullptr*/);

	gfx_api::texture* getTexture() const { return mTexture; }

	/// Upload vertex and texture buffer data to the GPU
	void buffers(int vertices, const void *vertBuf, const void *texBuf);

	/// Draw everything
	template<typename PSO>
	typename std::enable_if<(std::tuple_size<typename PSO::texture_tuple>::value != 0), void>::type draw(const glm::mat4 &modelViewProjectionMatrix)
	{
		if(!mTexture) return;
		PSO::get().bind_textures(mTexture);
		PSO::get().bind_vertex_buffers(mBuffers[VBO_VERTEX], mBuffers[VBO_TEXCOORD]);
		PSO::get().draw(mSize, 0);
		PSO::get().unbind_vertex_buffers(mBuffers[VBO_VERTEX], mBuffers[VBO_TEXCOORD]);
	}

	template<typename PSO>
	typename std::enable_if<(std::tuple_size<typename PSO::texture_tuple>::value == 0), void>::type draw(const glm::mat4 &modelViewProjectionMatrix)
	{
		PSO::get().bind_constants({ modelViewProjectionMatrix });
		PSO::get().bind_vertex_buffers(mBuffers[VBO_VERTEX], mBuffers[VBO_TEXCOORD]);
		PSO::get().draw(mSize, 0);
		PSO::get().unbind_vertex_buffers(mBuffers[VBO_VERTEX], mBuffers[VBO_TEXCOORD]);
	}

private:
	GFXTYPE mType;
	int mCoordsPerVertex;
	gfx_api::buffer* mBuffers[VBO_COUNT] = { nullptr };
	gfx_api::texture* mTexture = nullptr;
	int mSize;
};

/***************************************************************************/
/*
 *	Global ProtoTypes
 */
/***************************************************************************/
glm::mat4 defaultProjectionMatrix();
void iV_ShadowBox(int x0, int y0, int x1, int y1, int pad, PIELIGHT first, PIELIGHT second, PIELIGHT fill);
void iV_Line(int x0, int y0, int x1, int y1, PIELIGHT colour);
void iV_Lines(const std::vector<glm::ivec4> &lines, PIELIGHT colour);
void iV_Box2(int x0, int y0, int x1, int y1, PIELIGHT first, PIELIGHT second);
static inline void iV_Box(int x0, int y0, int x1, int y1, PIELIGHT first)
{
	iV_Box2(x0, y0, x1, y1, first, first);
}
/// The pipelines the interface's drawing binds - images, text, boxes, lines, the radar (to build them ahead: see
/// render_graph/pipeline_prewarm.h)
void pie_DeclareInterfacePipelines(std::vector<void (*)()>& out);
void pie_BoxFill(int x0, int y0, int x1, int y1, PIELIGHT colour);
void pie_BoxFillf(float x0, float y0, float x1, float y1, PIELIGHT colour);
void pie_BoxFill_alpha(int x0, int y0, int x1, int y1, PIELIGHT colour);
void pie_DrawMultiRect(std::vector<PIERECT_DrawRequest> rects);
class BatchedMultiRectRenderer
{
public:
	void resizeRectGroups(size_t count);
	void addRect(PIERECT_DrawRequest rectRequest, size_t rectGroup = 0);
	void addRectF(PIERECT_DrawRequest_f rectRequest, size_t rectGroup = 0);
	void drawAllRects(glm::mat4 projectionMatrix = defaultProjectionMatrix());
	void drawRects(optional<size_t> rectGroup, glm::mat4 projectionMatrix = defaultProjectionMatrix());
public:
	bool initialize();
	void clear();
	void reset();
private:
	struct UploadedRectsInstanceBufferInfo
	{
		gfx_api::buffer* buffer = nullptr;
		size_t totalInstances = 0;
		struct GroupBufferInfo
		{
			size_t bufferOffset = 0;
			size_t instancesCount = 0;

			GroupBufferInfo(size_t bufferOffset, size_t instancesCount)
			: bufferOffset(bufferOffset), instancesCount(instancesCount)
			{ }
		};
		std::vector<GroupBufferInfo> groupInfo;
	};
	UploadedRectsInstanceBufferInfo uploadAllRectInstances();
private:
	bool useInstancedRendering = false;
	std::vector<std::vector<gfx_api::MultiRectPerInstanceInterleavedData>> groupsData;
	size_t totalAddedRects = 0;

	std::vector<gfx_api::MultiRectPerInstanceInterleavedData> instancesData;
	std::vector<gfx_api::buffer*> instanceDataBuffers;
	size_t currInstanceBufferIdx = 0;
	optional<UploadedRectsInstanceBufferInfo> currentUploadedRectInfo;
};
struct PIERECT  ///< Screen rectangle.
{
	float x, y, w, h;
};
struct PieDrawImageRequest {
public:
	PieDrawImageRequest(REND_MODE rendMode, IMAGEFILE *imageFile, int ID, Vector2i size, const PIERECT& dest, PIELIGHT colour, const glm::mat4& modelViewProjection, Vector2i textureInset = Vector2i(0, 0))
	: rendMode(rendMode),
	imageFile(imageFile),
	ID(ID),
	size(size),
	dest(dest),
	colour(colour),
	modelViewProjection(modelViewProjection),
	textureInset(textureInset)
	{ }

public:
	REND_MODE rendMode;

	IMAGEFILE *imageFile;
	int ID;
	Vector2i size;
	const PIERECT dest;
	PIELIGHT colour;
	glm::mat4 modelViewProjection;
	Vector2i textureInset;
};
struct BatchedImageDrawRequests {
public:
	BatchedImageDrawRequests(bool deferRender = false)
	: deferRender(deferRender)
	{ }
public:
	void queuePieImageDraw(REND_MODE rendMode, IMAGEFILE *imageFile, int id, Vector2i size, const PIERECT& dest, PIELIGHT colour, const glm::mat4& modelViewProjection, Vector2i textureInset = Vector2i(0, 0))
	{
		queuePieImageDraw(PieDrawImageRequest(rendMode, imageFile, id, size, dest, colour, modelViewProjection, textureInset));
	}
	void queuePieImageDraw(const PieDrawImageRequest& request)
	{
		_imageDrawRequests.push_back(request);
	}
	void queuePieImageDraw(const PieDrawImageRequest&& request)
	{
		_imageDrawRequests.push_back(std::move(request));
	}

	bool draw(bool force = false);
	void clear();
public:
	bool deferRender = false;
private:
	std::list<PieDrawImageRequest> _imageDrawRequests;
};

void iV_DrawImageAnisotropic(gfx_api::texture& TextureID, Vector2i Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour);
void iV_DrawImageText(gfx_api::texture& TextureID, Vector2f Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour);
/// iV_DrawImageText() with an outline of one point
void iV_DrawImageTextOutlined(gfx_api::texture& TextureID, Vector2f position, Vector2f size, PIELIGHT colour, PIELIGHT outlineColour);
/// A whole texture (straight alpha) drawn into a rectangle, multiplied by the given color
void iV_DrawTextureTinted(gfx_api::texture& TextureID, Vector2f position, Vector2f size, PIELIGHT colour, const glm::mat4 &modelViewProjection = defaultProjectionMatrix());
/// A region of a texture (ex. an atlas) drawn into a rectangle, multiplied by the given color
struct TextureRegionDraw
{
	Vector2f position;
	Vector2f size;
	Vector2i texturePosition;  ///< (in the texture's pixels)
	Vector2i textureSize;
	PIELIGHT colour;
};
/// Draws regions of one texture of textureSize pixels (straight alpha), binding the pipeline and the texture once
void iV_DrawTextureRegions(gfx_api::texture& TextureID, Vector2i textureSize, const std::vector<TextureRegionDraw> &regions);
/// The same, with the regions in their own space, drawn through modelViewProjection (ex. rotated with the radar)
void iV_DrawTextureRegions(gfx_api::texture& TextureID, Vector2i textureSize, const std::vector<TextureRegionDraw> &regions, const glm::mat4 &modelViewProjection);
void iV_DrawImageTextClipped(gfx_api::texture& TextureID, Vector2i textureSize, Vector2f Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour, const WzClippingRectF& clippingRect);
void iV_DrawImage(IMAGEFILE *ImageFile, UWORD ID, int x, int y, const glm::mat4 &modelViewProjection = defaultProjectionMatrix(), BatchedImageDrawRequests* pBatchedRequests = nullptr, uint8_t alpha = 255);
void iV_DrawImageTint(IMAGEFILE *ImageFile, UWORD ID, float x, float y, PIELIGHT color, optional<Vector2f> size = nullopt, const glm::mat4 &modelViewProjection = defaultProjectionMatrix(), BatchedImageDrawRequests* pBatchedRequests = nullptr);
void iV_DrawImageFileAnisotropic(IMAGEFILE *ImageFile, UWORD ID, int x, int y, Vector2f size, const glm::mat4 &modelViewProjection = defaultProjectionMatrix(), uint8_t alpha = 255);
void iV_DrawImageFileAnisotropicTint(IMAGEFILE *ImageFile, UWORD ID, int x, int y, Vector2f size, PIELIGHT color, const glm::mat4 &modelViewProjection = defaultProjectionMatrix());
void iV_DrawImage2(const WzString &filename, float x, float y, float width = -0.0f, float height = -0.0f);
void iV_DrawImage2(const AtlasImageDef *image, float x, float y, float width = -0.0f, float height = -0.0f);
void iV_DrawImageTc(AtlasImage image, AtlasImage imageTc, int x, int y, PIELIGHT colour, const glm::mat4 &modelViewProjection = defaultProjectionMatrix());
void iV_DrawImageRepeatX(IMAGEFILE *ImageFile, UWORD ID, int x, int y, int Width, const glm::mat4 &modelViewProjection = defaultProjectionMatrix(), bool enableHorizontalTilingSeamWorkaround = false, BatchedImageDrawRequests* pBatchedRequests = nullptr);
void iV_DrawImageRepeatY(IMAGEFILE *ImageFile, UWORD ID, int x, int y, int Height, const glm::mat4 &modelViewProjection = defaultProjectionMatrix(), BatchedImageDrawRequests* pBatchedRequests = nullptr);

static inline void iV_DrawImageImage(AtlasImage image, int x, int y, uint8_t alpha = 255)
{
	iV_DrawImage(image.images, image.id, x, y, defaultProjectionMatrix(), nullptr, alpha);
}
static inline void iV_DrawImageTc(IMAGEFILE *imageFile, unsigned id, unsigned idTc, int x, int y, PIELIGHT colour)
{
	iV_DrawImageTc(AtlasImage(imageFile, id), AtlasImage(imageFile, idTc), x, y, colour);
}

void iV_TransBoxFill(float x0, float y0, float x1, float y1);
void pie_UniTransBoxFill(float x0, float y0, float x1, float y1, PIELIGHT colour);

// Styled single-draw boxes (SHADER_UI_BOX): smooth dithered gradient fills and/or
// anti-aliased rounded corners with an optional border. Alpha-blended.
//
// falloffExponent shapes the gradient: 1.0 = linear, e > 1 biases toward `from`
// such that the blend weight of `from` is (1-t)^e (ex. 2.0 = quadratic falloff).
void pie_FillGradientBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontal = false, float falloffExponent = 1.f);
void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius);
void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth);
void pie_DrawGradientRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontalGradient, float falloffExponent, float cornerRadius, PIELIGHT borderColour, float borderWidth);
// Per-corner radius variants - cornerRadii = (topLeft, topRight, bottomLeft,
// bottomRight) in pixels, 0 = that corner is sharp (ex. tabs rounded only on
// top, or a box with one side cut off by the layout)
void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, const glm::vec4& cornerRadii, PIELIGHT borderColour, float borderWidth);
void pie_DrawGradientRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontalGradient, float falloffExponent, const glm::vec4& cornerRadii, PIELIGHT borderColour, float borderWidth);
// Clipped variants: clipRect (same screen space as x0/y0/x1/y1) bounds the
// visible region. The box's shape - corners, gradient, border - is computed
// for the FULL rect and then cut at the clip edges, so partially visible
// rounded corners render as truncated arcs (unlike shrinking the rect, which
// reshapes the corners). Draws nothing when the rect is fully outside.
void pie_DrawRoundedBoxClipped(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth, const WzRect& clipRect);
void pie_DrawGradientRoundedBoxClipped(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontalGradient, float falloffExponent, const glm::vec4& cornerRadii, PIELIGHT borderColour, float borderWidth, const WzRect& clipRect);
/// Corner shapes of the styled boxes (shaders/ui_shape.glsl)
enum class UiBoxShape : uint8_t
{
	Rounded = 0,   ///< quarter circles
	Chamfered = 1, ///< 45 degree cuts, every corner of the result softened (an octagon, for a square)
	HexEnds = 2,   ///< the left and right ends come to a point (a cut two opposite corners: Chamfered with two zero corners)
};

/// One styled box: its shape, fill (flat, or a gradient) and border, for pie_DrawRoundedBox
struct UiBoxStyle
{
	UiBoxShape shape = UiBoxShape::Rounded;
	/// Per corner (topLeft, topRight, bottomLeft, bottomRight), in pixels: the radius (Rounded) or the length of the cut
	/// along each side (Chamfered). HexEnds uses the larger of each end's two as how far in that end's point starts.
	/// 0 = a sharp corner (Chamfered and HexEnds still soften it)
	glm::vec4 corners = glm::vec4(0.f);
	/// Chamfered and HexEnds: how much every corner is rounded, in pixels
	float soften = 2.f;
	PIELIGHT fill = {};
	/// A vertical gradient from `fill` (top) to this (bottom), if set
	nonstd::optional<PIELIGHT> fillBottom;
	PIELIGHT border = {};
	float borderWidth = 0.f;
	/// Border dashes along each straight side, in pixels (0 = a solid border), at least dashGap apart
	float dashLength = 0.f;
	float dashGap = 0.f;
	/// Alpha fade width at the edge, in pixels (1 = crisp anti-aliasing)
	float edgeSoftness = 1.f;
};
/// The styled box. Any clip and edge fade set by pie_PushUIClip applies, as with the other boxes here
void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, const UiBoxStyle &style);
/// The same, cut at clipRect (screen space)
void pie_DrawRoundedBoxClipped(float x0, float y0, float x1, float y1, const UiBoxStyle &style, const WzRect &clipRect);

/// Edge fades for a clipped region (ex. a scrolling list's ends): how far in from each edge drawing fades out, in
/// pixels (0 = a crisp cut)
struct UiClipFade
{
	float top = 0.f;
	float bottom = 0.f;
	float left = 0.f;
	float right = 0.f;
};
/// Clips what is drawn after it - the styled boxes here, text and images (iV_DrawImage*, WzText) - to `rect` (screen
/// space), fading out over the fade lengths inside its edges, until the matching pie_PopUIClip. PieShapes too, by the
/// fade at each of their vertices. Nested clips intersect
/// (each edge fades as the clip it comes from asks). Other draws are cut at the rect's edges by a scissor rectangle,
/// without a fade.
void pie_PushUIClip(const WzRect &rect, const UiClipFade &fade = {});
void pie_PopUIClip();
/// The clip in force (pie_PushUIClip), if any
nonstd::optional<WzRect> pie_CurrentUIClip();
/// How much of what's drawn at (x, y) the fades of the clip in force leave: 0 at an edge that fades, rising to 1 over its
/// fade (an edge with a crisp cut doesn't count)
float pie_UIClipFadeAt(float x, float y);

// Rounded box with a dashed border (whole dashes on the straight sides, at least dashGap apart, and whole corners)
void pie_DrawDashedRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth, float dashLength, float dashGap);
// Rounded box with a wide, soft alpha falloff at the edge (ex. glowing dots/motes)
void pie_DrawSoftRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, float edgeSoftness);
// Same soft box, rotated by angleRadians about its center (positive = clockwise on screen).
// centerX/centerY position the box center on screen.
void pie_DrawSoftRoundedBoxRotated(float centerX, float centerY, float width, float height, float angleRadians, PIELIGHT fill, float cornerRadius, float edgeSoftness);
/// A rounded box in its own space, drawn through modelViewProjection (ex. rotated with the radar). That space should
/// keep the screen's scale, as its edges are smoothed over its pixels
void pie_DrawRoundedBoxTransformed(const glm::mat4 &modelViewProjection, float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth, float edgeSoftness = 1.f);

bool assertValidImage(IMAGEFILE *imageFile, unsigned id);

bool pie_InitRadar();
bool pie_ShutdownRadar();
void pie_DownLoadRadar(const iV_Image& bitmap);
void pie_RenderRadar(const glm::mat4 &modelViewProjectionMatrix);
void pie_SetRadar(gfx_api::gfxFloat x, gfx_api::gfxFloat y, gfx_api::gfxFloat width, gfx_api::gfxFloat height, size_t twidth, size_t theight);

enum SCREENTYPE
{
	SCREEN_RANDOMBDROP,
	SCREEN_MISSIONEND,
};

void pie_LoadBackDrop(SCREENTYPE screenType);

// Debug: Draw a texture to a screen quad, given a position, offset, size (in screen coordinates), angle, and colour
// Optionally takes a channelSwizzle - glm::ivec4(0,0,0,3) for example, to just use the red channel (preserving the last channel)
void iV_DebugDrawTextureToQuad(gfx_api::abstract_texture& texture, size_t layer, Vector2f Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour, glm::ivec4 channelSwizzle = glm::ivec4(0,1,2,3), glm::mat4 textureUVTransform = glm::mat4(1.f));

#endif //
