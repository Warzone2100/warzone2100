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
 * pieBlitFunc.c
 *
 */
/***************************************************************************/

#include "lib/framework/frame.h"
#include "lib/framework/fixedpoint.h"
#include "lib/gamelib/gtime.h"
#include <time.h>
#include <algorithm>
#include <vector>

#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piedef.h"
#include "lib/ivis_opengl/piemode.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/piefunc.h"
#include "lib/ivis_opengl/pielight_convert.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/tex.h"
#include "piematrix.h"
#include "screen.h"
#include <glm/gtc/type_ptr.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

/***************************************************************************/
/*
 *	Local Variables
 */
/***************************************************************************/

#define NUM_RADAR_TEXTURES 2
static GFX *radarGfx[NUM_RADAR_TEXTURES] = {nullptr};
static size_t currRadarGfx = 0;

/***************************************************************************/
/*
 *	Static function forward declarations
 */
/***************************************************************************/

static Vector2i makePieImage(IMAGEFILE *imageFile, unsigned id, PIERECT *dest = nullptr, int x = 0, int y = 0);

/***************************************************************************/
/*
 *	Source
 */
/***************************************************************************/

GFX::GFX(GFXTYPE type, int coordsPerVertex) : mType(type), mCoordsPerVertex(coordsPerVertex), mSize(0)
{
}

void GFX::loadTexture(const char *filename, gfx_api::texture_type textureType, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	ASSERT(mType == GFX_TEXTURE, "Wrong GFX type");
	const char *extension = strrchr(filename, '.'); // determine the filetype
	if (!extension || (strcmp(extension, ".png") != 0
#if defined(BASIS_ENABLED)
		&& strcmp(extension, ".ktx2") != 0
#endif
		))
	{
		debug(LOG_ERROR, "Bad image filename: %s", filename);
		return;
	}
	if (mTexture)
		delete mTexture;
	mTexture = gfx_api::context::get().loadTextureFromFile(filename, textureType, maxWidth, maxHeight);
}

void GFX::loadTexture(iV_Image&& bitmap, gfx_api::texture_type textureType, const std::string& filename, int maxWidth /*= -1*/, int maxHeight /*= -1*/)
{
	ASSERT(mType == GFX_TEXTURE, "Wrong GFX type");
	if (mTexture)
		delete mTexture;
	mTexture = gfx_api::context::get().loadTextureFromUncompressedImage(std::move(bitmap), textureType, filename, maxWidth, maxHeight);
}

void GFX::makeTexture(size_t width, size_t height, const gfx_api::pixel_format& format, const std::string& debugName)
{
	ASSERT(mType == GFX_TEXTURE, "Wrong GFX type");
	if (mTexture)
		delete mTexture;
	mTexture = nullptr;
	if (width > 0 && height > 0)
	{
		mTexture = gfx_api::context::get().create_texture(1, width, height, format, debugName);
	}
}

void GFX::makeCompatibleTexture(const iV_Image* image /*= nullptr*/, const std::string& filename)
{
	ASSERT(mType == GFX_TEXTURE, "Wrong GFX type");
	if (mTexture)
		delete mTexture;
	mTexture = nullptr;
	if (!image)
	{
		return;
	}
	mTexture = gfx_api::context::get().createTextureForCompatibleImageUploads(1, *image, filename);
}

void GFX::updateTexture(const iV_Image& image /*= nullptr*/)
{
	ASSERT(mType == GFX_TEXTURE, "Wrong GFX type");
	ASSERT_OR_RETURN(, mTexture != nullptr, "Null texture??");
	mTexture->upload(0u, image);
}

void GFX::buffers(int vertices, const void *vertBuf, const void *auxBuf)
{
	if (!mBuffers[VBO_VERTEX])
		mBuffers[VBO_VERTEX] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "GFX::VBO_VERTEX");
	mBuffers[VBO_VERTEX]->upload(vertices * mCoordsPerVertex * sizeof(gfx_api::gfxFloat), vertBuf);

	if (mType == GFX_TEXTURE)
	{
		if (!mBuffers[VBO_TEXCOORD])
			mBuffers[VBO_TEXCOORD] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "GFX::VBO_TEXCOORD");
		mBuffers[VBO_TEXCOORD]->upload(vertices * 2 * sizeof(gfx_api::gfxFloat), auxBuf);
	}
	else if (mType == GFX_COLOUR)
	{
		// reusing texture buffer for colours for now
		if (!mBuffers[VBO_TEXCOORD])
			mBuffers[VBO_TEXCOORD] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::static_draw, "GFX::VBO_TEXCOORD");
		mBuffers[VBO_TEXCOORD]->upload(vertices * 4 * sizeof(gfx_api::gfxByte), auxBuf);
	}
	mSize = vertices;
}

GFX::~GFX()
{
	for (auto* buffer : mBuffers)
	{
		delete buffer;
	}
	if (mTexture)
		delete mTexture;
}

void iV_Line(int x0, int y0, int x1, int y1, PIELIGHT colour)
{
	const glm::vec4 color = pielightToRGBAVec4(colour);
	const auto &mat = glm::ortho(0.f, static_cast<float>(pie_GetVideoBufferWidth()), static_cast<float>(pie_GetVideoBufferHeight()), 0.f);
	gfx_api::LinePSO::get().bind();
	gfx_api::LinePSO::get().bind_constants({ mat, glm::vec2(x0, y0), glm::vec2(x1, y1), color });
	gfx_api::LinePSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	gfx_api::LinePSO::get().draw(2, 0);
	gfx_api::LinePSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void iV_Lines(const std::vector<glm::ivec4> &lines, PIELIGHT colour)
{
	const glm::vec4 color = pielightToRGBAVec4(colour);
	const auto &mat = glm::ortho(0.f, static_cast<float>(pie_GetVideoBufferWidth()), static_cast<float>(pie_GetVideoBufferHeight()), 0.f);
	gfx_api::LinePSO::get().bind();
	gfx_api::LinePSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	for (const auto &line : lines)
	{
		gfx_api::LinePSO::get().bind_constants({ mat, glm::vec2(line.x, line.y), glm::vec2(line.z, line.w), color });
		gfx_api::LinePSO::get().draw(2, 0);
	}
	gfx_api::LinePSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

/**
 *	Assumes render mode set up externally, draws filled rectangle.
 */
template<typename PSO>
static void pie_DrawRect(float x0, float y0, float x1, float y1, PIELIGHT colour)
{
	if (x0 > x1)
	{
		std::swap(x0, x1);
	}
	if (y0 > y1)
	{
		std::swap(y0, y1);
	}
	const auto& center = Vector2f(x0, y0);
	const auto& mvp = defaultProjectionMatrix() * glm::translate(Vector3f(center, 0.f)) * glm::scale(glm::vec3(x1 - x0, y1 - y0, 1.f));

	PSO::get().bind();
	PSO::get().bind_constants({ mvp, glm::vec2{}, glm::vec2{}, pielightToRGBAVec4(colour) });
	PSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	PSO::get().draw(4, 0);
	PSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void pie_DrawMultiRect(std::vector<PIERECT_DrawRequest> rects)
{
	if (rects.empty()) { return; }

	const auto projectionMatrix = defaultProjectionMatrix();
	bool didEnableRect = false;
	gfx_api::BoxFillPSO::get().bind();

	for (auto it = rects.begin(); it != rects.end(); ++it)
	{
		if (it->x0 > it->x1)
		{
			std::swap(it->x0, it->x1);
		}
		if (it->y0 > it->y1)
		{
			std::swap(it->y0, it->y1);
		}
		const auto& colour = it->color;
		const auto& center = Vector2f(it->x0, it->y0);
		const auto& mvp = projectionMatrix * glm::translate(Vector3f(center, 0.f)) * glm::scale(glm::vec3(it->x1 - it->x0, it->y1 - it->y0, 1.f));
		gfx_api::BoxFillPSO::get().bind_constants({ mvp, glm::vec2(0.f), glm::vec2(0.f), pielightToRGBAVec4(colour) });
		if (!didEnableRect)
		{
			gfx_api::BoxFillPSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
			didEnableRect = true;
		}

		gfx_api::BoxFillPSO::get().draw(4, 0);
	}
	gfx_api::BoxFillPSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void BatchedMultiRectRenderer::resizeRectGroups(size_t count)
{
	groupsData.resize(count);
}

void BatchedMultiRectRenderer::addRect(PIERECT_DrawRequest rect, size_t rectGroup /*= 0*/)
{
	if (rect.x0 > rect.x1)
	{
		std::swap(rect.x0, rect.x1);
	}
	if (rect.y0 > rect.y1)
	{
		std::swap(rect.y0, rect.y1);
	}
	const auto center = Vector2f(rect.x0, rect.y0);
	const glm::mat4 matrix = glm::translate(Vector3f(center, 0.f)) * glm::scale(glm::vec3(rect.x1 - rect.x0, rect.y1 - rect.y0, 1.f));

	groupsData[rectGroup].push_back(gfx_api::MultiRectPerInstanceInterleavedData{ matrix, glm::vec4(0.f, 0.f, 0.f, 0.f), rect.color.rgba() });
	++totalAddedRects;
}

void BatchedMultiRectRenderer::addRectF(PIERECT_DrawRequest_f rect, size_t rectGroup /*= 0*/)
{
	if (rect.x0 > rect.x1)
	{
		std::swap(rect.x0, rect.x1);
	}
	if (rect.y0 > rect.y1)
	{
		std::swap(rect.y0, rect.y1);
	}
	const auto center = Vector2f(rect.x0, rect.y0);
	const glm::mat4 matrix = glm::translate(Vector3f(center, 0.f)) * glm::scale(glm::vec3(rect.x1 - rect.x0, rect.y1 - rect.y0, 1.f));

	groupsData[rectGroup].push_back(gfx_api::MultiRectPerInstanceInterleavedData{ matrix, glm::vec4(0.f, 0.f, 0.f, 0.f), rect.color.rgba() });
	++totalAddedRects;
}

void BatchedMultiRectRenderer::drawAllRects(glm::mat4 projectionMatrix /*= defaultProjectionMatrix()*/)
{
	drawRects(nullopt, projectionMatrix);
}

BatchedMultiRectRenderer::UploadedRectsInstanceBufferInfo BatchedMultiRectRenderer::uploadAllRectInstances()
{
	UploadedRectsInstanceBufferInfo result;

	instancesData.clear();
	instancesData.reserve(totalAddedRects);
	for (size_t i = 0; i < groupsData.size(); ++i)
	{
		auto& groupInstanceData = groupsData[i];
		size_t startIdxOfGroupInstances = instancesData.size();
		instancesData.insert(instancesData.end(), groupInstanceData.begin(), groupInstanceData.end());
		result.groupInfo.push_back(UploadedRectsInstanceBufferInfo::GroupBufferInfo(startIdxOfGroupInstances * sizeof(gfx_api::MultiRectPerInstanceInterleavedData), groupInstanceData.size()));
	}

	ASSERT(totalAddedRects == instancesData.size(), "totalAddedRects not up-to-date!");
	result.totalInstances = instancesData.size();

	if (result.totalInstances != 0)
	{
		ASSERT_OR_RETURN(UploadedRectsInstanceBufferInfo(), !instanceDataBuffers.empty(), "No buffers available - unexpectedly called before init");

		// Upload buffer
		++currInstanceBufferIdx;
		if (currInstanceBufferIdx >= instanceDataBuffers.size())
		{
			currInstanceBufferIdx = 0;
		}
		instanceDataBuffers[currInstanceBufferIdx]->upload(instancesData.size() * sizeof(gfx_api::MultiRectPerInstanceInterleavedData), instancesData.data());
		result.buffer = instanceDataBuffers[currInstanceBufferIdx];
	}
	else
	{
		result.buffer = nullptr;
	}

	return result;
}

void pie_DrawMultiRect_NonInstanced(const std::vector<gfx_api::MultiRectPerInstanceInterleavedData>& instances)
{
	if (instances.empty()) { return; }

	const auto projectionMatrix = defaultProjectionMatrix();
	bool didEnableRect = false;
	gfx_api::BoxFillPSO::get().bind();

	for (auto it = instances.begin(); it != instances.end(); ++it)
	{
		const auto mvp = projectionMatrix * it->TransformationMatrix;
		gfx_api::BoxFillPSO::get().bind_constants({ mvp, glm::vec2(0.f), glm::vec2(0.f),
			glm::vec4((it->colour & 0xff) / 255.f, ((it->colour >> 8) & 0xff) / 255.f, ((it->colour >> 16) & 0xff) / 255.f, ((it->colour >> 24) & 0xff) / 255.f) });
		if (!didEnableRect)
		{
			gfx_api::BoxFillPSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
			didEnableRect = true;
		}

		gfx_api::BoxFillPSO::get().draw(4, 0);
	}
	gfx_api::BoxFillPSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void BatchedMultiRectRenderer::drawRects(optional<size_t> rectGroup, glm::mat4 projectionMatrix /*= defaultProjectionMatrix()*/)
{
	if (groupsData.empty()) { return; }

	if (!useInstancedRendering)
	{
		for (size_t i = rectGroup.value_or(0); i < groupsData.size(); ++i)
		{
			if (rectGroup.has_value() && rectGroup.value() != i) { break; }
			auto& rectsData = groupsData[i];
			if (rectsData.empty()) { continue; }
			pie_DrawMultiRect_NonInstanced(rectsData);
		}

		return;
	}

	// otherwise, use instanced rendering
	if (!currentUploadedRectInfo.has_value())
	{
		currentUploadedRectInfo = uploadAllRectInstances();
	}

	auto& uploadedInfo = currentUploadedRectInfo.value();
	if (uploadedInfo.totalInstances == 0)
	{
		return;
	}
	ASSERT_OR_RETURN(, uploadedInfo.totalInstances == totalAddedRects, "Rects were added after instance data was uploaded - make sure to call clear() before adding rects after draw!");

	size_t instanceBufferOffset = 0;
	size_t instancesCount = uploadedInfo.totalInstances;

	if (rectGroup.has_value())
	{
		instanceBufferOffset = uploadedInfo.groupInfo[rectGroup.value()].bufferOffset;
		instancesCount = uploadedInfo.groupInfo[rectGroup.value()].instancesCount;
	}

	if (instancesCount == 0)
	{
		return;
	}

	// draw instances
	gfx_api::BoxFillPSO_Instanced::get().bind();
	gfx_api::BoxFillPSO_Instanced::get().bind_constants({ projectionMatrix });
	gfx_api::context::get().bind_vertex_buffers(0, {
		std::make_tuple(pie_internal::rectBuffer, 0),
		std::make_tuple(uploadedInfo.buffer, instanceBufferOffset)});
	gfx_api::BoxFillPSO_Instanced::get().draw_instanced(4, 0, instancesCount);
	gfx_api::BoxFillPSO_Instanced::get().unbind_vertex_buffers(pie_internal::rectBuffer, instanceDataBuffers[currInstanceBufferIdx]);
}

bool BatchedMultiRectRenderer::initialize()
{
	reset();

	if (!gfx_api::context::get().supportsInstancedRendering())
	{
		useInstancedRendering = false;
		return true;
	}

	// check for minimum required vertex attributes (and vertex outputs) for the instanced shaders
	int32_t max_vertex_attribs = gfx_api::context::get().get_context_value(gfx_api::context::context_value::MAX_VERTEX_ATTRIBS);
	int32_t max_vertex_output_components = gfx_api::context::get().get_context_value(gfx_api::context::context_value::MAX_VERTEX_OUTPUT_COMPONENTS);
	size_t maxInstancedMeshShaderVertexAttribs = std::max({gfx_api::instance_modelMatrix, gfx_api::instance_packedValues, gfx_api::instance_Colour, gfx_api::instance_TeamColour}) + 1;
	constexpr size_t min_required_vertex_output_components = 11 * 4; // from the shaders - see tcmask_instanced.vert / nolight_instanced.vert
	if (max_vertex_attribs < maxInstancedMeshShaderVertexAttribs)
	{
		debug(LOG_INFO, "Disabling instanced rendering - Insufficient MAX_VERTEX_ATTRIBS (%" PRIi32 "; need: %zu)", max_vertex_attribs, maxInstancedMeshShaderVertexAttribs);
		useInstancedRendering = false;
		return true;
	}
	if (max_vertex_output_components < min_required_vertex_output_components)
	{
		debug(LOG_INFO, "Disabling instanced rendering - Insufficient MAX_VERTEX_OUTPUT_COMPONENTS (%" PRIi32 "; need: %zu)", max_vertex_output_components, min_required_vertex_output_components);
		useInstancedRendering = false;
		return true;
	}

	instanceDataBuffers.resize(gfx_api::context::get().maxFramesInFlight() + 1);
	for (size_t i = 0; i < instanceDataBuffers.size(); ++i)
	{
		instanceDataBuffers[i] = gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer, gfx_api::context::buffer_storage_hint::stream_draw, "BatchedMultiRectRenderer::instanceDataBuffer[" + std::to_string(i) + "]");
	}
	useInstancedRendering = true;
	return true;
}

void BatchedMultiRectRenderer::clear()
{
	for (auto& rects : groupsData)
	{
		rects.clear();
	}
	totalAddedRects = 0;
	currentUploadedRectInfo.reset();
	instancesData.clear();
}

void BatchedMultiRectRenderer::reset()
{
	clear();
	size_t numGroups = groupsData.size();
	groupsData.clear();
	groupsData.resize(numGroups);
	for (auto buffer : instanceDataBuffers)
	{
		delete buffer;
	}
	instanceDataBuffers.clear();
}

void iV_ShadowBox(int x0, int y0, int x1, int y1, int pad, PIELIGHT first, PIELIGHT second, PIELIGHT fill)
{
	pie_DrawRect<gfx_api::ShadowBox2DPSO>(x0 + pad, y0 + pad, x1 - pad, y1 - pad, fill);
	iV_Box2(x0, y0, x1, y1, first, second);
}

/***************************************************************************/

void iV_Box2(int x0, int y0, int x1, int y1, PIELIGHT first, PIELIGHT second)
{
	const glm::mat4 mat = glm::ortho(0.f, static_cast<float>(pie_GetVideoBufferWidth()), static_cast<float>(pie_GetVideoBufferHeight()), 0.f);
	const glm::vec4 firstColor = pielightToRGBAVec4(first);
	gfx_api::LinePSO::get().bind();
	gfx_api::LinePSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	gfx_api::LinePSO::get().bind_constants({ mat, glm::vec2(x0, y1), glm::vec2(x0, y0), firstColor });
	gfx_api::LinePSO::get().draw(2, 0);
	gfx_api::LinePSO::get().bind_constants({ mat, glm::vec2(x0, y0), glm::vec2(x1, y0), firstColor });
	gfx_api::LinePSO::get().draw(2, 0);

	const glm::vec4 secondColor = pielightToRGBAVec4(second);
	gfx_api::LinePSO::get().bind_constants({ mat, glm::vec2(x1, y0), glm::vec2(x1, y1), secondColor });
	gfx_api::LinePSO::get().draw(2, 0);
	gfx_api::LinePSO::get().bind_constants({ mat, glm::vec2(x0, y1), glm::vec2(x1, y1), secondColor });
	gfx_api::LinePSO::get().draw(2, 0);
	gfx_api::LinePSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

/***************************************************************************/

void pie_DeclareInterfacePipelines(std::vector<void (*)()>& out)
{
	out.insert(out.end(), {
		&gfx_api::DrawImagePSO::prewarm, &gfx_api::DrawImageAnisotropicPSO::prewarm, &gfx_api::DrawImageTextPSO::prewarm,
		&gfx_api::DrawImageTextOutlinedPSO::prewarm,
		&gfx_api::BoxFillPSO::prewarm, &gfx_api::BoxFillAlphaPSO::prewarm, &gfx_api::BoxFillPSO_Instanced::prewarm,
		&gfx_api::UIBoxPSO::prewarm, &gfx_api::UniTransBoxPSO::prewarm, &gfx_api::ShadowBox2DPSO::prewarm, &gfx_api::LinePSO::prewarm,
		&gfx_api::Shapes2DPSO::prewarm,
		&gfx_api::RadarPSO::prewarm, &gfx_api::RadarViewInsideFillPSO::prewarm, &gfx_api::RadarViewOutlinePSO::prewarm,
	});
}

void pie_BoxFill(int x0, int y0, int x1, int y1, PIELIGHT colour)
{
	pie_DrawRect<gfx_api::BoxFillPSO>(x0, y0, x1, y1, colour);
}

void pie_BoxFillf(float x0, float y0, float x1, float y1, PIELIGHT colour)
{
	pie_DrawRect<gfx_api::BoxFillPSO>(x0, y0, x1, y1, colour);
}

void pie_BoxFill_alpha(int x0, int y0, int x1, int y1, PIELIGHT colour)
{
	pie_DrawRect<gfx_api::BoxFillAlphaPSO>(x0, y0, x1, y1, colour);
}

/***************************************************************************/

void iV_TransBoxFill(float x0, float y0, float x1, float y1)
{
	pie_UniTransBoxFill(x0, y0, x1, y1, WZCOL_TRANSPARENT_BOX);
}

/***************************************************************************/

void pie_UniTransBoxFill(float x0, float y0, float x1, float y1, PIELIGHT light)
{
	pie_DrawRect<gfx_api::UniTransBoxPSO>(x0, y0, x1, y1, light);
}

namespace
{

/// The UI clip stack (pie_PushUIClip): each entry is its rect intersected with the one below, with each edge's fade
/// taken from the clip that edge comes from
struct UiClipEntry
{
	WzRect rect;
	UiClipFade fade;
};
std::vector<UiClipEntry> uiClipStack;

struct UiBoxShapeParams
{
	float mode = 0.f;
	float soften = 0.f;
};

/// The quad-local clip (x0, y0, x1, y1) and fade lengths for a box at (x0, y0)-(x1, y1), from an explicit clip and the
/// UI clip in force. False if nothing of it shows
bool uiBoxClip(float x0, float y0, float x1, float y1, const WzRect *screenClip, glm::vec4 &clipRectLocal, glm::vec4 &clipFade)
{
	clipRectLocal = glm::vec4(0.f); // (x1 <= x0): clipping disabled
	clipFade = glm::vec4(0.f);
	float cx0 = x0, cy0 = y0, cx1 = x1, cy1 = y1;
	bool clipping = false;
	if (screenClip != nullptr)
	{
		cx0 = std::max(static_cast<float>(screenClip->x()), cx0);
		cy0 = std::max(static_cast<float>(screenClip->y()), cy0);
		cx1 = std::min(static_cast<float>(screenClip->x() + screenClip->width()), cx1);
		cy1 = std::min(static_cast<float>(screenClip->y() + screenClip->height()), cy1);
		clipping = true;
	}
	if (!uiClipStack.empty())
	{
		const UiClipEntry &clip = uiClipStack.back();
		const float ux0 = static_cast<float>(clip.rect.left());
		const float uy0 = static_cast<float>(clip.rect.top());
		const float ux1 = static_cast<float>(clip.rect.right());
		const float uy1 = static_cast<float>(clip.rect.bottom());
		// An edge fades where the UI clip's edge is the one that cuts (and the box reaches into its fade)
		if (uy0 >= cy0) { cy0 = uy0; clipFade.x = clip.fade.top; }
		if (uy1 <= cy1) { cy1 = uy1; clipFade.y = clip.fade.bottom; }
		if (ux0 >= cx0) { cx0 = ux0; clipFade.z = clip.fade.left; }
		if (ux1 <= cx1) { cx1 = ux1; clipFade.w = clip.fade.right; }
		if (y0 >= cy0 + clipFade.x) { clipFade.x = 0.f; }
		if (y1 <= cy1 - clipFade.y) { clipFade.y = 0.f; }
		if (x0 >= cx0 + clipFade.z) { clipFade.z = 0.f; }
		if (x1 <= cx1 - clipFade.w) { clipFade.w = 0.f; }
		clipping = true;
	}
	if (!clipping)
	{
		return true;
	}
	if (cx0 >= cx1 || cy0 >= cy1)
	{
		return false; // fully clipped away
	}
	const bool fades = clipFade.x > 0.f || clipFade.y > 0.f || clipFade.z > 0.f || clipFade.w > 0.f;
	if (fades || cx0 > x0 || cy0 > y0 || cx1 < x1 || cy1 < y1)
	{
		clipRectLocal = glm::vec4(cx0 - x0, cy0 - y0, cx1 - x0, cy1 - y0); // quad-local pixels
	}
	// else: fully visible - leave clipping disabled
	return true;
}

}

/// The UI clip in clip space, for the text and image shaders: (edge, where its fade ends, opposite edge, where its fade
/// ends) across (x) or down (y). The edges sit half a pixel out, so a crisp edge (a fade of 1 pixel) is anti-aliased
/// like the boxes' cut
static glm::vec4 uiClipFadeAxis(bool across)
{
	if (uiClipStack.empty())
	{
		return glm::vec4(0.f);
	}
	const UiClipEntry &clip = uiClipStack.back();
	const glm::mat4 &projection = defaultProjectionMatrix();
	auto toClipSpace = [&](float value) {
		const glm::vec4 point = across ? glm::vec4(value, 0.f, 0.f, 1.f) : glm::vec4(0.f, value, 0.f, 1.f);
		const glm::vec4 result = projection * point;
		return across ? result.x / result.w : result.y / result.w;
	};
	const float start = static_cast<float>(across ? clip.rect.left() : clip.rect.top()) - 0.5f;
	const float end = static_cast<float>(across ? clip.rect.right() : clip.rect.bottom()) + 0.5f;
	const float startFade = std::max(across ? clip.fade.left : clip.fade.top, 1.f);
	const float endFade = std::max(across ? clip.fade.right : clip.fade.bottom, 1.f);
	return glm::vec4(toClipSpace(start), toClipSpace(start + startFade), toClipSpace(end), toClipSpace(end - endFade));
}

static glm::vec4 uiClipFadeX()
{
	return uiClipFadeAxis(true);
}

static glm::vec4 uiClipFadeY()
{
	return uiClipFadeAxis(false);
}

static void applyUIScissor()
{
	if (uiClipStack.empty())
	{
		gfx_api::context::get().set_ui_scissor(nullopt);
		return;
	}
	const WzRect &rect = uiClipStack.back().rect;
	const float width = static_cast<float>(std::max(pie_GetVideoBufferWidth(), 1));
	const float height = static_cast<float>(std::max(pie_GetVideoBufferHeight(), 1));
	gfx_api::context::get().set_ui_scissor(glm::vec4(rect.left() / width, rect.top() / height, rect.right() / width, rect.bottom() / height));
}

void pie_PushUIClip(const WzRect &rect, const UiClipFade &fade)
{
	UiClipEntry entry {rect, fade};
	if (!uiClipStack.empty())
	{
		const UiClipEntry &parent = uiClipStack.back();
		const int left = std::max(rect.left(), parent.rect.left());
		const int top = std::max(rect.top(), parent.rect.top());
		const int right = std::max(left, std::min(rect.right(), parent.rect.right()));
		const int bottom = std::max(top, std::min(rect.bottom(), parent.rect.bottom()));
		entry.rect = WzRect(left, top, right - left, bottom - top);
		auto pick = [](int mine, int theirs, float myFade, float theirFade, bool larger) {
			if (mine == theirs)
			{
				return std::max(myFade, theirFade);
			}
			return ((mine > theirs) == larger) ? myFade : theirFade;
		};
		entry.fade.top = pick(rect.top(), parent.rect.top(), fade.top, parent.fade.top, true);
		entry.fade.left = pick(rect.left(), parent.rect.left(), fade.left, parent.fade.left, true);
		entry.fade.bottom = pick(rect.bottom(), parent.rect.bottom(), fade.bottom, parent.fade.bottom, false);
		entry.fade.right = pick(rect.right(), parent.rect.right(), fade.right, parent.fade.right, false);
	}
	uiClipStack.push_back(entry);
	applyUIScissor();
}

void pie_PopUIClip()
{
	ASSERT_OR_RETURN(, !uiClipStack.empty(), "No UI clip to pop");
	uiClipStack.pop_back();
	applyUIScissor();
}

nonstd::optional<WzRect> pie_CurrentUIClip()
{
	if (uiClipStack.empty())
	{
		return nonstd::nullopt;
	}
	return uiClipStack.back().rect;
}

float pie_UIClipFadeAt(float x, float y)
{
	if (uiClipStack.empty())
	{
		return 1.f;
	}
	const UiClipEntry &clip = uiClipStack.back();
	auto edge = [](float inside, float fade) {
		return fade > 0.f ? std::clamp(inside / fade, 0.f, 1.f) : 1.f;
	};
	return edge(x - static_cast<float>(clip.rect.left()), clip.fade.left) * edge(static_cast<float>(clip.rect.right()) - x, clip.fade.right)
	       * edge(y - static_cast<float>(clip.rect.top()), clip.fade.top) * edge(static_cast<float>(clip.rect.bottom()) - y, clip.fade.bottom);
}

static void pie_DrawUIBoxWithMVP(const glm::mat4& mvp, float w, float h, PIELIGHT from, PIELIGHT to, glm::vec2 gradientDir, float falloffExponent, glm::vec4 cornerRadii, PIELIGHT borderColour, float borderWidth, float edgeSoftness = 1.f, glm::vec4 clipRectLocal = glm::vec4(0.f), glm::vec2 dash = glm::vec2(0.f), UiBoxShapeParams shape = {}, glm::vec4 clipFade = glm::vec4(0.f))
{
	gfx_api::constant_buffer_type<SHADER_UI_BOX> constants = { mvp, Vector2f(w, h), gradientDir,
		pielightToRGBAVec4(from), pielightToRGBAVec4(to), pielightToRGBAVec4(borderColour),
		cornerRadii, clipRectLocal, std::max(falloffExponent, 0.001f), borderWidth, std::max(edgeSoftness, 1.f),
		std::max(dash.x, 0.f), std::max(dash.y, 0.f) };
	constants.shape_mode = shape.mode;
	constants.shape_soften = shape.soften;
	constants.clip_fade = clipFade;
	gfx_api::UIBoxPSO::get().bind();
	gfx_api::UIBoxPSO::get().bind_constants(constants);
	gfx_api::UIBoxPSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	gfx_api::UIBoxPSO::get().draw(4, 0);
	gfx_api::UIBoxPSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

// screenClip (optional): the visible region in the same (screen) space as
// x0/y0/x1/y1 - the box's shape is computed for the full rect, then cut at
// the clip edges (partially visible corners render as truncated arcs).
// The UI clip in force (pie_PushUIClip) cuts it too, and fades it at its edges.
static void pie_DrawUIBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, glm::vec2 gradientDir, float falloffExponent, glm::vec4 cornerRadii, PIELIGHT borderColour, float borderWidth, float edgeSoftness = 1.f, const WzRect* screenClip = nullptr, glm::vec2 dash = glm::vec2(0.f), UiBoxShapeParams shape = {})
{
	if (x0 > x1)
	{
		std::swap(x0, x1);
	}
	if (y0 > y1)
	{
		std::swap(y0, y1);
	}
	const float w = x1 - x0;
	const float h = y1 - y0;
	if (w <= 0.f || h <= 0.f)
	{
		return;
	}
	glm::vec4 clipRectLocal;
	glm::vec4 clipFade;
	if (!uiBoxClip(x0, y0, x1, y1, screenClip, clipRectLocal, clipFade))
	{
		return;
	}
	const auto& mvp = defaultProjectionMatrix() * glm::translate(Vector3f(x0, y0, 0.f)) * glm::scale(glm::vec3(w, h, 1.f));
	pie_DrawUIBoxWithMVP(mvp, w, h, from, to, gradientDir, falloffExponent, cornerRadii, borderColour, borderWidth, edgeSoftness, clipRectLocal, dash, shape, clipFade);
}

static void pie_DrawStyledUIBox(float x0, float y0, float x1, float y1, const UiBoxStyle &style, const WzRect *screenClip)
{
	glm::vec4 corners = style.corners;
	if (style.shape == UiBoxShape::HexEnds)
	{
		// One point per end (the shader picks a corner per quadrant, so both of an end's corners carry it)
		const float left = std::max(corners.x, corners.z);
		const float right = std::max(corners.y, corners.w);
		corners = glm::vec4(left, right, left, right);
	}
	UiBoxShapeParams shape;
	shape.mode = static_cast<float>(static_cast<uint8_t>(style.shape));
	shape.soften = (style.shape == UiBoxShape::Rounded) ? 0.f : std::max(style.soften, 0.f);
	const PIELIGHT bottom = style.fillBottom.value_or(style.fill);
	const glm::vec2 gradientDir = style.fillBottom.has_value() ? glm::vec2(0.f, 1.f) : glm::vec2(0.f, 0.f);
	pie_DrawUIBox(x0, y0, x1, y1, style.fill, bottom, gradientDir, 1.f, corners, style.border, style.borderWidth, style.edgeSoftness,
	              screenClip, glm::vec2(style.dashLength, style.dashGap), shape);
}

void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, const UiBoxStyle &style)
{
	pie_DrawStyledUIBox(x0, y0, x1, y1, style, nullptr);
}

void pie_DrawRoundedBoxClipped(float x0, float y0, float x1, float y1, const UiBoxStyle &style, const WzRect &clipRect)
{
	pie_DrawStyledUIBox(x0, y0, x1, y1, style, &clipRect);
}

void pie_FillGradientBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontal /*= false*/, float falloffExponent /*= 1.f*/)
{
	pie_DrawUIBox(x0, y0, x1, y1, from, to, horizontal ? glm::vec2(1.f, 0.f) : glm::vec2(0.f, 1.f), falloffExponent, glm::vec4(0.f), pal_RGBA(0, 0, 0, 0), 0.f);
}

void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius)
{
	pie_DrawUIBox(x0, y0, x1, y1, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), pal_RGBA(0, 0, 0, 0), 0.f);
}

void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth)
{
	pie_DrawUIBox(x0, y0, x1, y1, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), borderColour, borderWidth);
}

void pie_DrawDashedRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth, float dashLength, float dashGap)
{
	pie_DrawUIBox(x0, y0, x1, y1, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), borderColour, borderWidth, 1.f, nullptr, glm::vec2(dashLength, dashGap));
}

void pie_DrawSoftRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, float edgeSoftness)
{
	pie_DrawUIBox(x0, y0, x1, y1, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), pal_RGBA(0, 0, 0, 0), 0.f, edgeSoftness);
}

void pie_DrawSoftRoundedBoxRotated(float centerX, float centerY, float width, float height, float angleRadians, PIELIGHT fill, float cornerRadius, float edgeSoftness)
{
	if (width <= 0.f || height <= 0.f)
	{
		return;
	}
	// Rotation about the box center. The SDF runs in quad-local space (the
	// vertex shader passes the unit-quad uv through), so the soft shape is
	// unaffected by the clip-space rotation.
	const auto& mvp = defaultProjectionMatrix()
		* glm::translate(Vector3f(centerX, centerY, 0.f))
		* glm::rotate(angleRadians, glm::vec3(0.f, 0.f, 1.f))
		* glm::translate(Vector3f(-width / 2.f, -height / 2.f, 0.f))
		* glm::scale(glm::vec3(width, height, 1.f));
	pie_DrawUIBoxWithMVP(mvp, width, height, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), pal_RGBA(0, 0, 0, 0), 0.f, edgeSoftness);
}

void pie_DrawRoundedBoxTransformed(const glm::mat4 &modelViewProjection, float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth, float edgeSoftness)
{
	const float w = x1 - x0;
	const float h = y1 - y0;
	if (w <= 0.f || h <= 0.f)
	{
		return;
	}
	const glm::mat4 mvp = modelViewProjection * glm::translate(Vector3f(x0, y0, 0.f)) * glm::scale(glm::vec3(w, h, 1.f));
	pie_DrawUIBoxWithMVP(mvp, w, h, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), borderColour, borderWidth, edgeSoftness);
}

void pie_DrawGradientRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontalGradient, float falloffExponent, float cornerRadius, PIELIGHT borderColour, float borderWidth)
{
	pie_DrawUIBox(x0, y0, x1, y1, from, to, horizontalGradient ? glm::vec2(1.f, 0.f) : glm::vec2(0.f, 1.f), falloffExponent, glm::vec4(cornerRadius), borderColour, borderWidth);
}

void pie_DrawGradientRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontalGradient, float falloffExponent, const glm::vec4& cornerRadii, PIELIGHT borderColour, float borderWidth)
{
	pie_DrawUIBox(x0, y0, x1, y1, from, to, horizontalGradient ? glm::vec2(1.f, 0.f) : glm::vec2(0.f, 1.f), falloffExponent, cornerRadii, borderColour, borderWidth);
}

void pie_DrawRoundedBox(float x0, float y0, float x1, float y1, PIELIGHT fill, const glm::vec4& cornerRadii, PIELIGHT borderColour, float borderWidth)
{
	pie_DrawUIBox(x0, y0, x1, y1, fill, fill, glm::vec2(0.f, 0.f), 1.f, cornerRadii, borderColour, borderWidth);
}

void pie_DrawRoundedBoxClipped(float x0, float y0, float x1, float y1, PIELIGHT fill, float cornerRadius, PIELIGHT borderColour, float borderWidth, const WzRect& clipRect)
{
	pie_DrawUIBox(x0, y0, x1, y1, fill, fill, glm::vec2(0.f, 0.f), 1.f, glm::vec4(cornerRadius), borderColour, borderWidth, 1.f, &clipRect);
}

void pie_DrawGradientRoundedBoxClipped(float x0, float y0, float x1, float y1, PIELIGHT from, PIELIGHT to, bool horizontalGradient, float falloffExponent, const glm::vec4& cornerRadii, PIELIGHT borderColour, float borderWidth, const WzRect& clipRect)
{
	pie_DrawUIBox(x0, y0, x1, y1, from, to, horizontalGradient ? glm::vec2(1.f, 0.f) : glm::vec2(0.f, 1.f), falloffExponent, cornerRadii, borderColour, borderWidth, 1.f, &clipRect);
}

/***************************************************************************/

bool assertValidImage(IMAGEFILE *imageFile, unsigned id)
{
	ASSERT_OR_RETURN(false, imageFile != nullptr, "Null imageFile (id: %u)", id);
	ASSERT_OR_RETURN(false, id < imageFile->imageDefs.size(), "Out of range 1: %u/%d", id, (int)imageFile->imageDefs.size());
	ASSERT_OR_RETURN(false, imageFile->imageDefs[id].TPageID < imageFile->pages.size(), "Out of range 2: %zu", imageFile->imageDefs[id].TPageID);
	return true;
}

template<typename PSO>
static void iv_DrawImageImpl(gfx_api::texture& TextureID, Vector2f offset, Vector2f size, Vector2f TextureUV, Vector2f TextureSize, PIELIGHT colour, const glm::mat4 &modelViewProjection, SHADER_MODE mode = SHADER_TEXRECT)
{
	glm::mat4 transformMat = modelViewProjection * glm::translate(glm::vec3(offset.x, offset.y, 0.f)) * glm::scale(glm::vec3(size.x, size.y, 1.f));

	PSO::get().bind();
	PSO::get().bind_constants({ transformMat,
		TextureUV,
		TextureSize,
		pielightToRGBAVec4(colour), uiClipFadeX(), uiClipFadeY()});
	PSO::get().bind_textures(&TextureID);
	PSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	PSO::get().draw(4, 0);
	PSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void iV_DrawImageAnisotropic(gfx_api::texture& TextureID, Vector2i Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour)
{
	glm::mat4 mvp = defaultProjectionMatrix() * glm::translate(glm::vec3(Position.x, Position.y, 0)) * glm::rotate(angle, glm::vec3(0.f, 0.f, 1.f));

	iv_DrawImageImpl<gfx_api::DrawImageAnisotropicPSO>(TextureID, offset, size, Vector2f(0.f, 0.f), Vector2f(1.f, 1.f), colour, mvp);
}

void iV_DrawImageText(gfx_api::texture& TextureID, Vector2f Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour)
{
	glm::mat4 mvp = defaultProjectionMatrix() * glm::translate(glm::vec3(Position.x, Position.y, 0)) * glm::rotate(RADIANS(angle), glm::vec3(0.f, 0.f, 1.f));

	iv_DrawImageImpl<gfx_api::DrawImageTextPSO>(TextureID, offset, size, Vector2f(0.f, 0.f), Vector2f(1.f, 1.f), colour, mvp, SHADER_TEXT);
}

void iV_DrawImageTextOutlined(gfx_api::texture& TextureID, Vector2f position, Vector2f size, PIELIGHT colour, PIELIGHT outlineColour)
{
	if (size.x <= 0.f || size.y <= 0.f)
	{
		return;
	}
	const glm::vec2 outlinedSize = size + Vector2f(2.f, 2.f);
	const glm::mat4 transform = defaultProjectionMatrix() * glm::translate(glm::vec3(position.x - 1.f, position.y - 1.f, 0.f)) * glm::scale(glm::vec3(outlinedSize, 1.f));

	gfx_api::DrawImageTextOutlinedPSO::get().bind();
	gfx_api::DrawImageTextOutlinedPSO::get().bind_constants({ transform,
		-1.f / size, outlinedSize / size,
		pielightToRGBAVec4(colour), uiClipFadeX(), uiClipFadeY(), pielightToRGBAVec4(outlineColour) });
	gfx_api::DrawImageTextOutlinedPSO::get().bind_textures(&TextureID);
	gfx_api::DrawImageTextOutlinedPSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	gfx_api::DrawImageTextOutlinedPSO::get().draw(4, 0);
	gfx_api::DrawImageTextOutlinedPSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void iV_DrawTextureTinted(gfx_api::texture& TextureID, Vector2f position, Vector2f size, PIELIGHT colour, const glm::mat4 &modelViewProjection)
{
	const glm::mat4 mvp = modelViewProjection * glm::translate(glm::vec3(position.x, position.y, 0.f));
	iv_DrawImageImpl<gfx_api::DrawImagePSO>(TextureID, Vector2f(0.f, 0.f), size, Vector2f(0.f, 0.f), Vector2f(1.f, 1.f), colour, mvp);
}

void iV_DrawTextureRegions(gfx_api::texture& TextureID, Vector2i textureSize, const std::vector<TextureRegionDraw> &regions)
{
	iV_DrawTextureRegions(TextureID, textureSize, regions, defaultProjectionMatrix());
}

void iV_DrawTextureRegions(gfx_api::texture& TextureID, Vector2i textureSize, const std::vector<TextureRegionDraw> &regions, const glm::mat4 &modelViewProjection)
{
	if (regions.empty() || textureSize.x <= 0 || textureSize.y <= 0)
	{
		return;
	}
	const glm::mat4 &projection = modelViewProjection;
	const float invWidth = 1.f / static_cast<float>(textureSize.x);
	const float invHeight = 1.f / static_cast<float>(textureSize.y);
	const glm::vec4 fadeX = uiClipFadeX();
	const glm::vec4 fadeY = uiClipFadeY();
	gfx_api::DrawImagePSO::get().bind();
	gfx_api::DrawImagePSO::get().bind_textures(&TextureID);
	gfx_api::DrawImagePSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
	for (const TextureRegionDraw &region : regions)
	{
		const glm::mat4 transform = projection * glm::translate(glm::vec3(region.position.x, region.position.y, 0.f)) * glm::scale(glm::vec3(region.size.x, region.size.y, 1.f));
		gfx_api::DrawImagePSO::get().bind_constants({ transform,
			Vector2f(region.texturePosition.x * invWidth, region.texturePosition.y * invHeight),
			Vector2f(region.textureSize.x * invWidth, region.textureSize.y * invHeight),
			pielightToRGBAVec4(region.colour),
			fadeX, fadeY
		});
		gfx_api::DrawImagePSO::get().draw(4, 0);
	}
	gfx_api::DrawImagePSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

void iV_DrawImageTextClipped(gfx_api::texture& TextureID, Vector2i textureSize, Vector2f Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour, const WzClippingRectF& clippingRect)
{
	glm::mat4 mvp = defaultProjectionMatrix() * glm::translate(glm::vec3(Position.x, Position.y, 0)) * glm::rotate(RADIANS(angle), glm::vec3(0.f, 0.f, 1.f));

	gfx_api::gfxFloat invTextureSizeX = 1.f / textureSize.x;
	gfx_api::gfxFloat invTextureSizeY = 1.f / textureSize.y;
	float tu = clippingRect.x() * invTextureSizeX;
	float tv = clippingRect.y() * invTextureSizeY;
	float su = clippingRect.width() * invTextureSizeX;
	float sv = clippingRect.height() * invTextureSizeY;

	iv_DrawImageImpl<gfx_api::DrawImageTextPSO>(TextureID, offset, size, Vector2f(tu, tv), Vector2f(su, sv), colour, mvp, SHADER_TEXT);
}

template<typename PSO>
static inline void pie_DrawImageTemplate(IMAGEFILE *imageFile, int id, Vector2i size, const PIERECT *dest, PIELIGHT colour, const glm::mat4 &modelViewProjection, Vector2i textureInset = Vector2i(0, 0))
{
	AtlasImageDef const &image2 = imageFile->imageDefs[id];
	size_t texPage = imageFile->pages[image2.TPageID].id;
	gfx_api::gfxFloat invTextureSize = 1.f / (float)imageFile->pages[image2.TPageID].size;
	float tu = (float)(image2.Tu + textureInset.x) * invTextureSize;
	float tv = (float)(image2.Tv + textureInset.y) * invTextureSize;
	float su = (float)(size.x - (textureInset.x * 2)) * invTextureSize;
	float sv = (float)(size.y - (textureInset.y * 2)) * invTextureSize;

	glm::mat4 mvp = modelViewProjection * glm::translate(glm::vec3((float)dest->x, (float)dest->y, 0.f));

	iv_DrawImageImpl<PSO>(pie_Texture(texPage), Vector2i(0, 0), Vector2f(dest->w, dest->h), Vector2f(tu, tv), Vector2f(su, sv), colour, mvp);
}

static void pie_DrawImage(IMAGEFILE *imageFile, int id, Vector2i size, const PIERECT *dest, PIELIGHT colour, const glm::mat4 &modelViewProjection, Vector2i textureInset = Vector2i(0, 0))
{
	pie_DrawImageTemplate<gfx_api::DrawImagePSO>(imageFile, id, size, dest, colour, modelViewProjection, textureInset);
}

static void pie_DrawMultipleImages(const std::list<PieDrawImageRequest>& requests)
{
	if (requests.empty()) { return; }

	bool didEnableRect = false;
	gfx_api::DrawImagePSO::get().bind();

	for (auto& request : requests)
	{
		// The following is the equivalent of:
		// pie_DrawImage(request.imageFile, request.ID, request.size, &request.dest, request.colour, request.modelViewProjection, request.textureInset)
		// but is tweaked to use custom implementation of iv_DrawImageImpl that does not disable the shader after every glDrawArrays call.

		AtlasImageDef const &image2 = request.imageFile->imageDefs[request.ID];
		size_t texPage = request.imageFile->pages[image2.TPageID].id;
		gfx_api::gfxFloat invTextureSize = 1.f / (float)request.imageFile->pages[image2.TPageID].size;
		float tu = (float)(image2.Tu + request.textureInset.x) * invTextureSize;
		float tv = (float)(image2.Tv + request.textureInset.y) * invTextureSize;
		float su = (float)(request.size.x - (request.textureInset.x * 2)) * invTextureSize;
		float sv = (float)(request.size.y - (request.textureInset.y * 2)) * invTextureSize;

		glm::mat4 mvp = request.modelViewProjection * glm::translate(glm::vec3((float)request.dest.x, (float)request.dest.y, 0.f));

		gfx_api::texture& TextureID = pie_Texture(texPage);
		Vector2f offset = Vector2f(0.f, 0.f);
		Vector2f size = Vector2f(request.dest.w, request.dest.h);
		Vector2f TextureUV = Vector2f(tu, tv);
		Vector2f TextureSize = Vector2f(su, sv);
		glm::mat4 transformMat = mvp * glm::translate(glm::vec3(offset.x, offset.y, 0.f)) * glm::scale(glm::vec3(size.x, size.y, 1.f));

		gfx_api::DrawImagePSO::get().bind_constants({ transformMat,
			TextureUV,
			TextureSize,
			pielightToRGBAVec4(request.colour),
			uiClipFadeX(), uiClipFadeY()
		});

		gfx_api::DrawImagePSO::get().bind_textures(&TextureID);

		if (!didEnableRect)
		{
			gfx_api::DrawImagePSO::get().bind_vertex_buffers(pie_internal::rectBuffer);
			didEnableRect = true;
		}

		gfx_api::DrawImagePSO::get().draw(4, 0);
	}
	gfx_api::DrawImagePSO::get().unbind_vertex_buffers(pie_internal::rectBuffer);
}

static Vector2i makePieImage(IMAGEFILE *imageFile, unsigned id, PIERECT *dest, int x, int y)
{
	AtlasImageDef const &image = imageFile->imageDefs[id];
	Vector2i pieImage;
	pieImage.x = image.Width;
	pieImage.y = image.Height;
	if (dest != nullptr)
	{
		dest->x = x + image.XOffset;
		dest->y = y + image.YOffset;
		dest->w = image.Width;
		dest->h = image.Height;
	}
	return pieImage;
}

static Vector2i makePieImagef(IMAGEFILE *imageFile, unsigned id, PIERECT *dest, float x, float y)
{
	AtlasImageDef const &image = imageFile->imageDefs[id];
	Vector2i pieImage;
	pieImage.x = image.Width;
	pieImage.y = image.Height;
	if (dest != nullptr)
	{
		dest->x = x + static_cast<float>(image.XOffset);
		dest->y = y + static_cast<float>(image.YOffset);
		dest->w = static_cast<float>(image.Width);
		dest->h = static_cast<float>(image.Height);
	}
	return pieImage;
}

void iV_DrawImage2(const WzString &filename, float x, float y, float width, float height)
{
	if (filename.isEmpty()) { return; }
	AtlasImageDef *image = iV_GetImage(filename);
	ASSERT_OR_RETURN(, image != nullptr, "No image found for filename: %s", filename.toUtf8().c_str());
	iV_DrawImage2(image, x, y, width, height);
}

void iV_DrawImage2(const AtlasImageDef *image, float x, float y, float width, float height)
{
	ASSERT_NOT_NULLPTR_OR_RETURN(, image);
	const gfx_api::gfxFloat invTextureSize = image->invTextureSize;
	const int tu = image->Tu;
	const int tv = image->Tv;
	const int w = width > 0 ? static_cast<int>(width) : static_cast<int>(image->Width);
	const int h = height > 0 ? static_cast<int>(height) : static_cast<int>(image->Height);
	x += image->XOffset;
	y += image->YOffset;

	glm::mat4 mvp = defaultProjectionMatrix() * glm::translate(glm::vec3(x, y, 0));
	iv_DrawImageImpl<gfx_api::DrawImagePSO>(pie_Texture(image->textureId), Vector2i(0, 0), Vector2i(w, h),
		Vector2f(tu * invTextureSize, tv * invTextureSize),
		Vector2f(image->Width * invTextureSize, image->Height * invTextureSize),
		WZCOL_WHITE, mvp);
}

void iV_DrawImage(IMAGEFILE *ImageFile, UWORD ID, int x, int y, const glm::mat4 &modelViewProjection, BatchedImageDrawRequests* pBatchedRequests, uint8_t alpha)
{
	if (!assertValidImage(ImageFile, ID))
	{
		return;
	}

	PIERECT dest;
	Vector2i pieImage = makePieImage(ImageFile, ID, &dest, x, y);

	if (pBatchedRequests == nullptr)
	{
		gfx_api::DrawImagePSO::get().bind();
		pie_DrawImage(ImageFile, ID, pieImage, &dest, pal_RGBA(255, 255, 255, alpha), modelViewProjection);
	}
	else
	{
		pBatchedRequests->queuePieImageDraw(REND_ALPHA, ImageFile, ID, pieImage, dest, pal_RGBA(255, 255, 255, alpha), modelViewProjection);
		pBatchedRequests->draw(); // draw only if not deferred
	}
}

void iV_DrawImageTint(IMAGEFILE *ImageFile, UWORD ID, float x, float y, PIELIGHT color, optional<Vector2f> size, const glm::mat4 &modelViewProjection, BatchedImageDrawRequests* pBatchedRequests)
{
	if (!assertValidImage(ImageFile, ID))
	{
		return;
	}

	PIERECT dest;
	Vector2i pieImage = makePieImagef(ImageFile, ID, &dest, x, y);
	if (size.has_value())
	{
		dest.w = size.value().x;
		dest.h = size.value().y;
	}

	if (pBatchedRequests == nullptr)
	{
		gfx_api::DrawImagePSO::get().bind();
		pie_DrawImage(ImageFile, ID, pieImage, &dest, color, modelViewProjection);
	}
	else
	{
		pBatchedRequests->queuePieImageDraw(REND_ALPHA, ImageFile, ID, pieImage, dest, color, modelViewProjection);
		pBatchedRequests->draw(); // draw only if not deferred
	}
}

void iV_DrawImageFileAnisotropicTint(IMAGEFILE *ImageFile, UWORD ID, int x, int y, Vector2f size, PIELIGHT color, const glm::mat4 &modelViewProjection)
{
	if (!assertValidImage(ImageFile, ID))
	{
		return;
	}

	PIERECT dest;
	Vector2i pieImage = makePieImage(ImageFile, ID, &dest, x, y);
	dest.w = size.x;
	dest.h = size.y;

	gfx_api::DrawImageAnisotropicPSO::get().bind();
	pie_DrawImageTemplate<gfx_api::DrawImageAnisotropicPSO>(ImageFile, ID, pieImage, &dest, color, modelViewProjection);
}

void iV_DrawImageFileAnisotropic(IMAGEFILE *ImageFile, UWORD ID, int x, int y, Vector2f size, const glm::mat4 &modelViewProjection, uint8_t alpha)
{
	iV_DrawImageFileAnisotropicTint(ImageFile, ID, x, y, size, pal_RGBA(255, 255, 255, alpha), modelViewProjection);
}

void iV_DrawImageTc(AtlasImage image, AtlasImage imageTc, int x, int y, PIELIGHT colour, const glm::mat4 &modelViewProjection)
{
	if (!assertValidImage(image.images, image.id) || !assertValidImage(imageTc.images, imageTc.id))
	{
		return;
	}

	PIERECT dest;
	Vector2i pieImage   = makePieImage(image.images, image.id, &dest, x, y);
	Vector2i pieImageTc = makePieImage(imageTc.images, imageTc.id);

	gfx_api::DrawImagePSO::get().bind();

	pie_DrawImage(image.images, image.id, pieImage, &dest, WZCOL_WHITE, modelViewProjection);
	pie_DrawImage(imageTc.images, imageTc.id, pieImageTc, &dest, colour, modelViewProjection);
}

// Repeat a texture
void iV_DrawImageRepeatX(IMAGEFILE *ImageFile, UWORD ID, int x, int y, int Width, const glm::mat4 &modelViewProjection, bool enableHorizontalTilingSeamWorkaround, BatchedImageDrawRequests *pBatchedRequests)
{
	if (Width <= 0)
	{
		return;
	}

	static BatchedImageDrawRequests localBatch;
	if (pBatchedRequests == nullptr)
	{
		localBatch.clear();
		pBatchedRequests = &localBatch;
	}

	if (!assertValidImage(ImageFile, ID))
	{
		return;
	}
	const AtlasImageDef *Image = &ImageFile->imageDefs[ID];

	REND_MODE mode = REND_OPAQUE;

	PIERECT dest;
	Vector2i pieImage = makePieImage(ImageFile, ID, &dest, x, y);

	unsigned int usableImageWidth = Image->Width;
	unsigned int imageXInset = 0;
	if (enableHorizontalTilingSeamWorkaround && Image->Width > 2)
	{
		// Inset the portion of the image that is used by 1 on both the left + right sides
		usableImageWidth -= 2;
		imageXInset = 1;
		dest.w -= 2;
	}
	assert(usableImageWidth > 0);

	unsigned hRemainder = (Width % usableImageWidth);

	for (unsigned hRep = 0; hRep < Width / usableImageWidth; hRep++)
	{
		pBatchedRequests->queuePieImageDraw(mode, ImageFile, ID, pieImage, dest, WZCOL_WHITE, modelViewProjection, Vector2i(imageXInset, 0));
		dest.x += usableImageWidth;
	}

	// draw remainder
	if (hRemainder > 0)
	{
		pieImage.x = hRemainder;
		dest.w = hRemainder;
		pBatchedRequests->queuePieImageDraw(mode, ImageFile, ID, pieImage, dest, WZCOL_WHITE, modelViewProjection, Vector2i(imageXInset, 0));
	}

	// draw batched requests (unless batch is deferred)
	pBatchedRequests->draw();
}

void iV_DrawImageRepeatY(IMAGEFILE *ImageFile, UWORD ID, int x, int y, int Height, const glm::mat4 &modelViewProjection, BatchedImageDrawRequests* pBatchedRequests)
{
	if (Height <= 0)
	{
		return;
	}

	static BatchedImageDrawRequests localBatch;
	if (pBatchedRequests == nullptr)
	{
		localBatch.clear();
		pBatchedRequests = &localBatch;
	}

	if (!assertValidImage(ImageFile, ID))
	{
		return;
	}
	const AtlasImageDef *Image = &ImageFile->imageDefs[ID];

	REND_MODE mode = REND_OPAQUE;

	PIERECT dest;
	Vector2i pieImage = makePieImage(ImageFile, ID, &dest, x, y);

	unsigned vRemainder = Height % Image->Height;

	for (unsigned vRep = 0; vRep < Height / Image->Height; vRep++)
	{
		pBatchedRequests->queuePieImageDraw(mode, ImageFile, ID, pieImage, dest, WZCOL_WHITE, modelViewProjection);
		dest.y += Image->Height;
	}

	// draw remainder
	if (vRemainder > 0)
	{
		pieImage.y = vRemainder;
		dest.h = vRemainder;
		pBatchedRequests->queuePieImageDraw(mode, ImageFile, ID, pieImage, dest, WZCOL_WHITE, modelViewProjection);
	}

	// draw batched requests (unless batch is deferred)
	pBatchedRequests->draw();
}

bool pie_InitRadar()
{
	for (size_t i = 0; i < NUM_RADAR_TEXTURES; ++i)
	{
		radarGfx[i] = new GFX(GFX_TEXTURE, 2);
	}
	currRadarGfx = 0;
	return true;
}

bool pie_ShutdownRadar()
{
	for (size_t i = 0; i < NUM_RADAR_TEXTURES; ++i)
	{
		if (radarGfx[i] == nullptr)
		{
			continue;
		}
		delete radarGfx[i];
		radarGfx[i] = nullptr;
	}
	currRadarGfx = 0;
	pie_ViewingWindow_Shutdown();
	return true;
}

void pie_SetRadar(gfx_api::gfxFloat x, gfx_api::gfxFloat y, gfx_api::gfxFloat width, gfx_api::gfxFloat height, size_t twidth, size_t theight)
{
	for (size_t i = 0; i < NUM_RADAR_TEXTURES; ++i)
	{
		if (radarGfx[i] == nullptr)
		{
			continue;
		}
		radarGfx[i]->makeTexture(twidth, theight, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, std::string("mem::radarTexture[") + std::to_string(i) + "]");
		//	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);  // Want GL_LINEAR (or GL_LINEAR_MIPMAP_NEAREST) for min filter, but GL_NEAREST for mag filter. // TODO: Add a gfx_api::sampler_type to handle this case? bilinear, but nearest for mag?
		gfx_api::gfxFloat texcoords[] = { 0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f };
		gfx_api::gfxFloat vertices[] = { x, y,  x + width, y,  x, y + height,  x + width, y + height };
		radarGfx[i]->buffers(4, vertices, texcoords);
	}
}

/** Store radar texture with given width and height. */
void pie_DownLoadRadar(const iV_Image& bitmap)
{
	currRadarGfx++;
	if (currRadarGfx >= NUM_RADAR_TEXTURES)
	{
		currRadarGfx = 0;
	}
	radarGfx[currRadarGfx]->updateTexture(bitmap);
}

/** Display radar texture using the given height and width, depending on zoom level. */
void pie_RenderRadar(const glm::mat4 &modelViewProjectionMatrix)
{
	gfx_api::RadarPSO::get().bind();
	gfx_api::RadarPSO::get().bind_constants({ modelViewProjectionMatrix, glm::vec2(0), glm::vec2(0), glm::vec4(1), 0 });
	radarGfx[currRadarGfx]->draw<gfx_api::RadarPSO>(modelViewProjectionMatrix);
}

/// Load and display a random backdrop picture.
void pie_LoadBackDrop(SCREENTYPE screenType)
{
	switch (screenType)
	{
	case SCREEN_RANDOMBDROP:
		screen_SetRandomBackdrop("texpages/bdrops/", "backdrop");
		break;
	case SCREEN_MISSIONEND:
		screen_SetRandomBackdrop("texpages/bdrops/", "missionend");
		break;
	}
}

glm::mat4 defaultProjectionMatrix()
{
        float w = pie_GetVideoBufferWidth();
        float h = pie_GetVideoBufferHeight();

        return glm::ortho(0.f, static_cast<float>(w), static_cast<float>(h), 0.f);
}


void BatchedImageDrawRequests::clear()
{
	ASSERT(_imageDrawRequests.empty(), "Clearing a BatchedImageDrawRequests that isn't empty. Images have not been drawn!");
	_imageDrawRequests.clear();
}

bool BatchedImageDrawRequests::draw(bool force /*= false*/)
{
	if (deferRender && !force) { return false; }
	pie_DrawMultipleImages(_imageDrawRequests);
	_imageDrawRequests.clear();
	return true;
}

void iV_DebugDrawTextureToQuad(gfx_api::abstract_texture& texture, size_t layer, Vector2f Position, Vector2f offset, Vector2f size, float angle, PIELIGHT colour, glm::ivec4 channelSwizzle, glm::mat4 textureUVTransform)
{
	glm::mat4 modelViewProjection = defaultProjectionMatrix() * glm::translate(glm::vec3(Position.x, Position.y, 0)) * glm::rotate(RADIANS(angle), glm::vec3(0.f, 0.f, 1.f));
	glm::mat4 mvpFinal = modelViewProjection * glm::translate(glm::vec3(offset.x, offset.y, 0.f)) * glm::scale(glm::vec3(size.x, size.y, 1.f));

	Vector2f TextureUV(0.f, 0.f);
	Vector2f TextureSize(1.f, 1.f);

	glm::mat4 uvTransformMatrix = glm::mat4(1.f) * glm::scale(glm::vec3(TextureSize, 1.f)) * glm::translate(glm::vec3(TextureUV, 0.f)) * textureUVTransform;

	if (texture.isArray())
	{
		gfx_api::DebugDrawTexture2DArrayToQuad::get().bind();
		gfx_api::DebugDrawTexture2DArrayToQuad::get().bind_constants({ mvpFinal,
			uvTransformMatrix,
			channelSwizzle,
			pielightToRGBAVec4(colour),
			static_cast<int>(layer),
			0});
		gfx_api::DebugDrawTexture2DArrayToQuad::get().bind_textures(&texture);
		gfx_api::DebugDrawTexture2DArrayToQuad::get().bind_vertex_buffers(pie_internal::rectBuffer);
		gfx_api::DebugDrawTexture2DArrayToQuad::get().draw(4, 0);
		gfx_api::DebugDrawTexture2DArrayToQuad::get().unbind_vertex_buffers(pie_internal::rectBuffer);
	}
	else
	{
		gfx_api::DebugDrawTexture2DToQuad::get().bind();
		gfx_api::DebugDrawTexture2DToQuad::get().bind_constants({ mvpFinal,
			uvTransformMatrix,
			channelSwizzle,
			pielightToRGBAVec4(colour),
			0});
		gfx_api::DebugDrawTexture2DToQuad::get().bind_textures(&texture);
		gfx_api::DebugDrawTexture2DToQuad::get().bind_vertex_buffers(pie_internal::rectBuffer);
		gfx_api::DebugDrawTexture2DToQuad::get().draw(4, 0);
		gfx_api::DebugDrawTexture2DToQuad::get().unbind_vertex_buffers(pie_internal::rectBuffer);
	}
}
