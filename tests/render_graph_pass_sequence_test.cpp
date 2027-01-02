// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

// Golden PassId sequences from PassGraphTopologyBlueprint::fromSnapshot (no GPU).
// Build and run via CMake with -DWZ_BUILD_RENDER_GRAPH_TEST=ON
// (target: render_graph_pass_sequence_test). Exits nonzero on failure.

#include "lib/framework/wzapp.h"
#include "render_graph/blueprint.h"
#include "render_graph/pipeline_prewarm.h"
#include "render_graph/history_registry.h"
#include "render_graph/topology.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <source_location>
#include <sstream>
#include <string>
#include <vector>

// framework/debug.cpp references these SDL-backend symbols. Stubs keep the
// test free of GPU/window setup (same idea as tests/framework_linktest.cpp).
bool wzIsFullscreen()
{
	return false;
}

bool wzChangeWindowMode(WINDOW_MODE, bool)
{
	return true;
}

void wzDisplayDialog(DialogType, const char*, const char*)
{
}

// ivis and framework call into the game for screenshots, crash dumps, and the
// frame-graph query. Those translation units are not linked into this test.
void wzResetGfxSettingsOnFailure()
{
}

void wzDisplayFatalGfxBackendFailure(const std::string&)
{
}

bool wzPromptToChangeGfxBackendOnFailure(const std::string&)
{
	return false;
}

void wzProcessPendingWindowChanges()
{
}

uint32_t wzGetTicks()
{
	return 0;
}

void inputInitialise()
{
}

void addDumpInfo(const char*)
{
}

void debugOutputSearchPaths()
{
}

void debugOutputSearchPathMountErrors()
{
}

unsigned screenWidth = 0;
unsigned screenHeight = 0;

enum CONSOLE_TEXT_JUSTIFICATION
{
	LEFT_JUSTIFY,
	DEFAULT_JUSTIFY = LEFT_JUSTIFY,
	RIGHT_JUSTIFY,
	CENTRE_JUSTIFY
};

char ConsoleString[255];

bool addConsoleMessage(const char*, CONSOLE_TEXT_JUSTIFICATION, int, bool, unsigned)
{
	return true;
}

WZ_THREAD* wzThreadCreate(int (*)(void*), void*, const char*)
{
	return nullptr;
}

int wzThreadJoin(WZ_THREAD*)
{
	return 0;
}

void wzThreadDetach(WZ_THREAD*)
{
}

void wzThreadStart(WZ_THREAD*)
{
}

void pie_ResetInGame3DFrameContextForFrame()
{
}

namespace
{
class StubTopologyQuery final : public gfx_api::IRenderTopologyQuery
{
public:
	bool isTitleScreenActive() const override { return false; }
	ShadowMode shadowMode() const override { return ShadowMode::Fallback_Stencil_Shadows; }
	bool hasBackdrop() const override { return false; }
	bool headlessOrSkipDrawing() const override { return true; }
	bool isLoadingScreenActive() const override { return false; }
	bool isVideoPlaybackActive() const override { return false; }
	uint32_t numDepthPasses() const override { return 0; }
	bool sceneMsaa() const override { return false; }
	bool swapchainMsaa() const override { return false; }
	uint64_t backendEpoch() const override { return 0; }
	std::pair<uint32_t, uint32_t> drawableDimensions() const override { return {0, 0}; }
	std::pair<uint32_t, uint32_t> sceneColorDimensions() const override { return {0, 0}; }
	bool sceneUpscaleActive() const override { return false; }
	bool smaaActive() const override { return false; }
	bool smaaIntermediateActive() const override { return false; }
	bool hdrSceneActive() const override { return false; }
	gfx_api::SceneEffectSurfaces sceneEffectSurfaces() const override { return {}; }
	uint32_t shadowMapSize() const override { return 0; }
	bool debugOverlaysEnabled() const override { return false; }
	bool inGameWorldFrozen() const override { return false; }
};
} // namespace

gfx_api::IRenderTopologyQuery& gfx_api::getGameRenderTopologyQuery()
{
	static StubTopologyQuery query;
	return query;
}

using gfx_api::PassId;
using gfx_api::RenderFeatures;
using gfx_api::RenderScreenKind;
using gfx_api::RenderTopologySnapshot;

static int failures = 0;
static int checks = 0;

static const char* passIdName(PassId id)
{
	switch (id)
	{
	case PassId::Backdrop: return "Backdrop";
	case PassId::ShadowCascade0: return "ShadowCascade0";
	case PassId::ShadowCascade1: return "ShadowCascade1";
	case PassId::ShadowCascade2: return "ShadowCascade2";
	case PassId::ShadowCascade3: return "ShadowCascade3";
	case PassId::ScenePrepass: return "ScenePrepass";
	case PassId::ScenePass: return "ScenePass";
	case PassId::SceneTransparent: return "SceneTransparent";
	case PassId::ParticleFullRes: return "ParticleFullRes";
	case PassId::SceneTonemap: return "SceneTonemap";
	case PassId::BloomDownsample0: return "BloomDownsample0";
	case PassId::BloomDownsample1: return "BloomDownsample1";
	case PassId::BloomDownsample2: return "BloomDownsample2";
	case PassId::BloomDownsample3: return "BloomDownsample3";
	case PassId::BloomDownsample4: return "BloomDownsample4";
	case PassId::BloomDownsample5: return "BloomDownsample5";
	case PassId::BloomUpsample0: return "BloomUpsample0";
	case PassId::BloomUpsample1: return "BloomUpsample1";
	case PassId::BloomUpsample2: return "BloomUpsample2";
	case PassId::BloomUpsample3: return "BloomUpsample3";
	case PassId::BloomUpsample4: return "BloomUpsample4";
	case PassId::SSAOGenerate: return "SSAOGenerate";
	case PassId::SSAODownsample: return "SSAODownsample";
	case PassId::SSAOBlurH: return "SSAOBlurH";
	case PassId::SSAOBlurV: return "SSAOBlurV";
	case PassId::SSRGenerate: return "SSRGenerate";
	case PassId::SSRDownsample: return "SSRDownsample";
	case PassId::SSRBlurH: return "SSRBlurH";
	case PassId::SSRBlurV: return "SSRBlurV";
	case PassId::SceneCompose: return "SceneCompose";
	case PassId::SmokeSlices: return "SmokeSlices";
	case PassId::SmokeTint: return "SmokeTint";
	case PassId::HazeLight: return "HazeLight";
	case PassId::AtmosphereShade: return "AtmosphereShade";
	case PassId::AtmosphereApply: return "AtmosphereApply";
	case PassId::RangeRingSdfSensor: return "RangeRingSdfSensor";
	case PassId::RangeRingSdfWeapon: return "RangeRingSdfWeapon";
	case PassId::RangeRingSdfMin: return "RangeRingSdfMin";
	case PassId::RangeRingComposite: return "RangeRingComposite";
	case PassId::SceneBlit: return "SceneBlit";
	case PassId::SceneUpscaleEASU: return "SceneUpscaleEASU";
	case PassId::SceneUpscaleRCAS: return "SceneUpscaleRCAS";
	case PassId::SmaaEdges: return "SmaaEdges";
	case PassId::SmaaWeights: return "SmaaWeights";
	case PassId::SmaaBlend: return "SmaaBlend";
	case PassId::TargettingEffects: return "TargettingEffects";
	case PassId::SceneOverlays: return "SceneOverlays";
	case PassId::SceneDebugOverlays: return "SceneDebugOverlays";
	case PassId::GameStartFade: return "GameStartFade";
	case PassId::InGameUI: return "InGameUI";
	case PassId::TitleSceneShadow: return "TitleSceneShadow";
	case PassId::TitleSceneShadowDome: return "TitleSceneShadowDome";
	case PassId::TitleSceneReflection: return "TitleSceneReflection";
	case PassId::TitleSceneReflectionBlur: return "TitleSceneReflectionBlur";
	case PassId::TitleSceneSmaaEdges: return "TitleSceneSmaaEdges";
	case PassId::TitleSceneSmaaWeights: return "TitleSceneSmaaWeights";
	case PassId::TitleSceneSmaaBlend: return "TitleSceneSmaaBlend";
	case PassId::TitleScene: return "TitleScene";
	case PassId::TitleSceneBlur8: return "TitleSceneBlur8";
	case PassId::TitleSceneBlur16: return "TitleSceneBlur16";
	case PassId::TitleSceneComposite: return "TitleSceneComposite";
	case PassId::TitleSceneDof: return "TitleSceneDof";
	case PassId::TitleSceneDofVariation: return "TitleSceneDofVariation";
	case PassId::TitleSceneDofTiles: return "TitleSceneDofTiles";
	case PassId::TitleSceneDofReach: return "TitleSceneDofReach";
	case PassId::TitleSceneDofHalf: return "TitleSceneDofHalf";
	case PassId::TitleSceneHaze: return "TitleSceneHaze";
	case PassId::TitleSceneFloorShadow: return "TitleSceneFloorShadow";
	case PassId::TitleSceneLensFx: return "TitleSceneLensFx";
	case PassId::TitleSceneHandoff: return "TitleSceneHandoff";
	case PassId::TitleSceneContact: return "TitleSceneContact";
	case PassId::TitleSceneDetail: return "TitleSceneDetail";
	case PassId::TitleSceneAccum: return "TitleSceneAccum";
	case PassId::TitleUI: return "TitleUI";
	case PassId::LoadingBackdrop: return "LoadingBackdrop";
	case PassId::LoadingScreen: return "LoadingScreen";
	case PassId::VideoPlayback: return "VideoPlayback";
	case PassId::ContactShadowGenerate: return "ContactShadowGenerate";
	case PassId::ContactShadowDownsample: return "ContactShadowDownsample";
	case PassId::ContactShadowBlurH: return "ContactShadowBlurH";
	case PassId::ContactShadowBlurV: return "ContactShadowBlurV";
	case PassId::Count: return "Count";
	}
	return "?";
}

static const char* surfaceName(gfx_api::PipelineSurfaceId id)
{
	switch (id)
	{
	case gfx_api::PipelineSurfaceId::SceneColor: return "SceneColor";
	case gfx_api::PipelineSurfaceId::SceneMSAAColor: return "SceneMSAAColor";
	case gfx_api::PipelineSurfaceId::SceneDepth: return "SceneDepth";
	case gfx_api::PipelineSurfaceId::UpscaledColor: return "UpscaledColor";
	case gfx_api::PipelineSurfaceId::SmaaEdges: return "SmaaEdges";
	case gfx_api::PipelineSurfaceId::SmaaWeights: return "SmaaWeights";
	case gfx_api::PipelineSurfaceId::SmaaColor: return "SmaaColor";
	case gfx_api::PipelineSurfaceId::ScenePrepassDepth: return "ScenePrepassDepth";
	case gfx_api::PipelineSurfaceId::ScenePrepassNormals: return "ScenePrepassNormals";
	case gfx_api::PipelineSurfaceId::ContactShadowRaw: return "ContactShadowRaw";
	case gfx_api::PipelineSurfaceId::ContactShadowBlurH: return "ContactShadowBlurH";
	case gfx_api::PipelineSurfaceId::ContactShadowBlurred: return "ContactShadowBlurred";
	case gfx_api::PipelineSurfaceId::SSAORaw: return "SSAORaw";
	case gfx_api::PipelineSurfaceId::SSAOBlurH: return "SSAOBlurH";
	case gfx_api::PipelineSurfaceId::SSAOBlurred: return "SSAOBlurred";
	case gfx_api::PipelineSurfaceId::SsrRaw: return "SsrRaw";
	case gfx_api::PipelineSurfaceId::SsrBlurH: return "SsrBlurH";
	case gfx_api::PipelineSurfaceId::SsrBlurred: return "SsrBlurred";
	case gfx_api::PipelineSurfaceId::SceneComposedColor: return "SceneComposedColor";
	case gfx_api::PipelineSurfaceId::RangeRingSdf: return "RangeRingSdf";
	case gfx_api::PipelineSurfaceId::RangeRingSdfDepth: return "RangeRingSdfDepth";
	case gfx_api::PipelineSurfaceId::RangeRingColor: return "RangeRingColor";
	case gfx_api::PipelineSurfaceId::SmokeSlices: return "SmokeSlices";
	case gfx_api::PipelineSurfaceId::SmokeTint: return "SmokeTint";
	case gfx_api::PipelineSurfaceId::HazeLight: return "HazeLight";
	case gfx_api::PipelineSurfaceId::AtmosphereColor: return "AtmosphereColor";
	case gfx_api::PipelineSurfaceId::BloomMip0: return "BloomMip0";
	case gfx_api::PipelineSurfaceId::BloomMip1: return "BloomMip1";
	case gfx_api::PipelineSurfaceId::BloomMip2: return "BloomMip2";
	case gfx_api::PipelineSurfaceId::BloomMip3: return "BloomMip3";
	case gfx_api::PipelineSurfaceId::BloomMip4: return "BloomMip4";
	case gfx_api::PipelineSurfaceId::BloomMip5: return "BloomMip5";
	case gfx_api::PipelineSurfaceId::TonemapColor: return "TonemapColor";
	case gfx_api::PipelineSurfaceId::ShadowMap: return "ShadowMap";
	case gfx_api::PipelineSurfaceId::SwapchainColor: return "SwapchainColor";
	case gfx_api::PipelineSurfaceId::SwapchainMSAAColor: return "SwapchainMSAAColor";
	case gfx_api::PipelineSurfaceId::SwapchainDepth: return "SwapchainDepth";
	case gfx_api::PipelineSurfaceId::Count: return "Count";
	}
	return "?";
}

static const char* loadOpName(gfx_api::AttachmentLoadOp op)
{
	switch (op)
	{
	case gfx_api::AttachmentLoadOp::Clear: return "Clear";
	case gfx_api::AttachmentLoadOp::Load: return "Load";
	case gfx_api::AttachmentLoadOp::DontCare: return "DontCare";
	}
	return "?";
}

static const char* roleName(gfx_api::AttachmentRole role)
{
	switch (role)
	{
	case gfx_api::AttachmentRole::PrimaryColor: return "PrimaryColor";
	case gfx_api::AttachmentRole::Color: return "Color";
	case gfx_api::AttachmentRole::Depth: return "Depth";
	case gfx_api::AttachmentRole::Resolve: return "Resolve";
	}
	return "?";
}

static std::string describe(PassId id) { return passIdName(id); }
static std::string describe(gfx_api::PipelineSurfaceId id) { return surfaceName(id); }
static std::string describe(gfx_api::AttachmentLoadOp op) { return loadOpName(op); }
static std::string describe(gfx_api::AttachmentRole role) { return roleName(role); }


static void noteCheck()
{
	++checks;
}

static void failAt(std::source_location loc, const char* fmt, ...)
{
	++failures;
	std::printf("FAIL %s:%u: ", loc.file_name(), static_cast<unsigned>(loc.line()));
	va_list args;
	va_start(args, fmt);
	std::vprintf(fmt, args);
	va_end(args);
	std::printf("\n");
}

static std::string formatPassIds(const std::vector<PassId>& ids)
{
	std::stringstream strm;
	for (size_t i = 0; i < ids.size(); ++i)
	{
		if (i != 0)
		{
			strm << ", ";
		}
		strm << passIdName(ids[i]);
	}
	return strm.str();
}

static RenderTopologySnapshot inGameBase()
{
	RenderTopologySnapshot snapshot;
	snapshot.screenKind = RenderScreenKind::InGame;
	// Matches render_topology::snapshot() for a live in-game query:
	// GameStartFadeSlot is always set; GameRenderTopologyQuery always enables debug overlays.
	snapshot.features = RenderFeatures::GameStartFadeSlot | RenderFeatures::DebugOverlays;
	snapshot.drawableW = 1920;
	snapshot.drawableH = 1080;
	snapshot.sceneW = 1920;
	snapshot.sceneH = 1080;
	return snapshot;
}

static void expectPassIds(const char* name, const RenderTopologySnapshot& snapshot,
	const std::vector<PassId>& expected, std::source_location loc)
{
	noteCheck();
	const gfx_api::PassGraphTopologyBlueprint blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
	const std::vector<PassId> actual = gfx_api::blueprintPassIds(blueprint);
	if (actual == expected)
	{
		return;
	}
	failAt(loc, "%s\n  expected: [%s]\n  actual:   [%s]",
		name, formatPassIds(expected).c_str(), formatPassIds(actual).c_str());
}

static void expectPassIds(const char* name, const RenderTopologySnapshot& snapshot,
	std::initializer_list<PassId> expected,
	std::source_location loc = std::source_location::current())
{
	expectPassIds(name, snapshot, std::vector<PassId>(expected), loc);
}

static std::vector<PassId> withInGameTail(std::initializer_list<PassId> head)
{
	std::vector<PassId> ids(head);
	ids.insert(ids.end(), {
		PassId::TargettingEffects,
		PassId::SceneOverlays,
		PassId::SceneDebugOverlays,
		PassId::GameStartFade,
		PassId::InGameUI,
	});
	return ids;
}

static void expectInGame(const char* name, const RenderTopologySnapshot& snapshot,
	std::initializer_list<PassId> head,
	std::source_location loc = std::source_location::current())
{
	expectPassIds(name, snapshot, withInGameTail(head), loc);
}

static const gfx_api::BlueprintPass* findPass(const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id)
{
	for (const auto& pass : blueprint.passes())
	{
		if (pass.id == id)
		{
			return &pass;
		}
	}
	return nullptr;
}

/// The pass exists, writes `surface` with `load` as its first color attachment, and reads exactly `producer`
static void expectPassWiring(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface, gfx_api::AttachmentLoadOp load, PassId producer)
{
	++checks;
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	const bool ok = pass != nullptr
		&& !pass->colorAttachments.empty()
		&& pass->colorAttachments[0].surfaceId == surface
		&& pass->colorAttachments[0].loadOp == load
		&& pass->reads.size() == 1
		&& pass->reads[0].producerPass == producer;
	if (!ok)
	{
		++failures;
		std::printf("FAIL %s: %s wiring\n", name, passIdName(id));
	}
}

/// The pass exists and reads exactly `producers`, in order
static void expectPassReads(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	const std::vector<PassId>& producers)
{
	++checks;
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	bool ok = pass != nullptr && pass->reads.size() == producers.size();
	for (size_t i = 0; ok && i < producers.size(); ++i)
	{
		ok = pass->reads[i].producerPass == producers[i];
	}
	if (!ok)
	{
		++failures;
		std::printf("FAIL %s: %s reads\n", name, passIdName(id));
	}
}

/// The pass exists and reads exactly `surface` from an earlier frame
static void expectEarlierFrameRead(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface)
{
	++checks;
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	const bool ok = pass != nullptr
		&& pass->reads.size() == 1
		&& pass->reads[0].earlierFrameSurface == surface;
	if (!ok)
	{
		++failures;
		std::printf("FAIL %s: %s earlier-frame read\n", name, passIdName(id));
	}
}

static const std::vector<PassId>& bloomPasses()
{
	static const std::vector<PassId> passes = {
		PassId::BloomDownsample0, PassId::BloomDownsample1, PassId::BloomDownsample2,
		PassId::BloomDownsample3, PassId::BloomDownsample4, PassId::BloomDownsample5,
		PassId::BloomUpsample4, PassId::BloomUpsample3, PassId::BloomUpsample2,
		PassId::BloomUpsample1, PassId::BloomUpsample0,
	};
	return passes;
}

static std::vector<PassId> withBloom(std::vector<PassId> before, std::vector<PassId> after)
{
	before.insert(before.end(), bloomPasses().begin(), bloomPasses().end());
	before.insert(before.end(), after.begin(), after.end());
	return before;
}

static void expectInGame(const char* name, const RenderTopologySnapshot& snapshot,
	std::vector<PassId> head,
	std::source_location loc = std::source_location::current())
{
	head.insert(head.end(), {
		PassId::TargettingEffects,
		PassId::SceneOverlays,
		PassId::SceneDebugOverlays,
		PassId::GameStartFade,
		PassId::InGameUI,
	});
	expectPassIds(name, snapshot, head, loc);
}


static bool isUnoccludedWhite(const gfx_api::ClearValue& clear)
{
	const auto& color = clear.color;
	return color[0] == 1.f && color[1] == 1.f && color[2] == 1.f && color[3] == 1.f;
}

struct ExpectedRead
{
	PassId producer;
	gfx_api::AttachmentRole role = gfx_api::AttachmentRole::PrimaryColor;
	uint32_t attachmentIndex = 0;
};

static bool sameRead(const ExpectedRead& expected, const gfx_api::BlueprintReadEdge& actual)
{
	return expected.producer == actual.producerPass
		&& expected.role == actual.producerRole
		&& expected.attachmentIndex == actual.attachmentIndex;
}

static std::string formatExpectedReads(const std::vector<ExpectedRead>& reads)
{
	std::stringstream strm;
	for (size_t i = 0; i < reads.size(); ++i)
	{
		if (i != 0)
		{
			strm << ", ";
		}
		strm << describe(reads[i].producer) << "/" << describe(reads[i].role)
			<< "/" << reads[i].attachmentIndex;
	}
	return strm.str();
}

static std::string formatActualReads(const std::vector<gfx_api::BlueprintReadEdge>& reads)
{
	std::stringstream strm;
	for (size_t i = 0; i < reads.size(); ++i)
	{
		if (i != 0)
		{
			strm << ", ";
		}
		strm << describe(reads[i].producerPass) << "/" << describe(reads[i].producerRole)
			<< "/" << reads[i].attachmentIndex;
	}
	return strm.str();
}

/// The pass exists and its read edges match `expected` in order.
static void expectReads(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	std::initializer_list<ExpectedRead> expected,
	std::source_location loc = std::source_location::current())
{
	noteCheck();
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	const std::vector<ExpectedRead> expectedReads(expected);
	bool ok = pass != nullptr && pass->reads.size() == expectedReads.size();
	for (size_t i = 0; ok && i < expectedReads.size(); ++i)
	{
		ok = sameRead(expectedReads[i], pass->reads[i]);
	}
	if (ok)
	{
		return;
	}
	failAt(loc, "%s: %s reads\n  expected: [%s]\n  actual:   [%s]",
		name, passIdName(id), formatExpectedReads(expectedReads).c_str(),
		pass != nullptr ? formatActualReads(pass->reads).c_str() : "missing");
}

static void expectColorChecked(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface, const gfx_api::AttachmentLoadOp* load, std::source_location loc)
{
	noteCheck();
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	const bool surfaceOk = pass != nullptr
		&& pass->colorAttachments.size() == 1
		&& pass->colorAttachments[0].surfaceId == surface;
	const bool loadOk = load == nullptr
		|| (surfaceOk && pass->colorAttachments[0].loadOp == *load);
	if (surfaceOk && loadOk)
	{
		return;
	}
	const char* actualSurface = (pass != nullptr && !pass->colorAttachments.empty())
		? surfaceName(pass->colorAttachments[0].surfaceId) : "missing";
	if (load == nullptr)
	{
		failAt(loc, "%s: %s color: expected %s, got %s", name, passIdName(id), describe(surface).c_str(), actualSurface);
		return;
	}
	failAt(loc, "%s: %s color: expected %s %s, got %s",
		name, passIdName(id), describe(surface).c_str(), describe(*load).c_str(), actualSurface);
}

/// The pass exists and its single color attachment is `surface`.
static void expectColor(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface,
	std::source_location loc = std::source_location::current())
{
	expectColorChecked(name, blueprint, id, surface, nullptr, loc);
}

/// The pass exists and its single color attachment is `surface` with `load`.
static void expectColor(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface, gfx_api::AttachmentLoadOp load,
	std::source_location loc = std::source_location::current())
{
	expectColorChecked(name, blueprint, id, surface, &load, loc);
}

/// The pass exists and its single color attachment is `surface`, cleared to unoccluded white.
static void expectUnoccludedColor(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface,
	std::source_location loc = std::source_location::current())
{
	noteCheck();
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	const bool ok = pass != nullptr
		&& pass->colorAttachments.size() == 1
		&& pass->colorAttachments[0].surfaceId == surface
		&& pass->colorAttachments[0].loadOp == gfx_api::AttachmentLoadOp::Clear
		&& isUnoccludedWhite(pass->colorAttachments[0].clearValue);
	if (!ok)
	{
		failAt(loc, "%s: %s clear: expected %s cleared to white", name, passIdName(id), describe(surface).c_str());
	}
}

/// The pass exists and its depth attachment is `surface`.
static void expectDepth(const char* name, const gfx_api::PassGraphTopologyBlueprint& blueprint, PassId id,
	gfx_api::PipelineSurfaceId surface,
	std::source_location loc = std::source_location::current())
{
	noteCheck();
	const gfx_api::BlueprintPass* pass = findPass(blueprint, id);
	const bool ok = pass != nullptr
		&& pass->depthAttachment.has_value()
		&& pass->depthAttachment.value().surfaceId == surface;
	if (!ok)
	{
		failAt(loc, "%s: %s depth: expected %s", name, passIdName(id), describe(surface).c_str());
	}
}

// The pipelines a prewarm job builds (PipelinePrewarmJob): each compiled pass's declared ones, once each, none for a
// skipped pass. A declaration can go by the pass's attachments and the graph's other passes.
static void prewarmA() {}
static void prewarmB() {}
static void prewarmC() {}
static void prewarmD() {}
static void prewarmE() {}
static void prewarmF() {}

static void expectPrewarmTotal(const char* name, bool withTransparent, size_t expected)
{
	++checks;
	std::vector<gfx_api::RenderPassDesc> passes(3);
	passes[0].passId = PassId::ScenePass;
	passes[0].colorAttachments.resize(1);
	passes[1].passId = PassId::SceneTransparent;
	passes[2].passId = PassId::SceneTonemap;
	gfx_api::PassGraphCompileResult compiled;
	compiled.passes.resize(3);
	for (size_t i = 0; i < 3; ++i)
	{
		compiled.passes[i].graphIndex = i;
	}
	compiled.passes[1].skipped = !withTransparent;
	compiled.passes[2].skipped = true;

	gfx_api::PassPipelineTable table;
	table.set(PassId::ScenePass, [](const gfx_api::PassPipelineContext& ctx, std::vector<gfx_api::PipelinePrewarmFn>& out) {
		out.insert(out.end(), {&prewarmA, &prewarmB, &prewarmA}); // (a duplicate: built once)
		if (!ctx.graphContains(PassId::SceneTransparent) && !ctx.pass.colorAttachments.empty())
		{
			out.insert(out.end(), {&prewarmC, &prewarmF}); // (what the transparent pass would have drawn, drawn here)
		}
	});
	table.set(PassId::SceneTransparent, [](const gfx_api::PassPipelineContext&, std::vector<gfx_api::PipelinePrewarmFn>& out) {
		out.push_back(&prewarmD);
	});
	table.set(PassId::SceneTonemap, [](const gfx_api::PassPipelineContext&, std::vector<gfx_api::PipelinePrewarmFn>& out) {
		out.push_back(&prewarmE); // (skipped: not built)
	});
	const gfx_api::PipelinePrewarmJob job(passes, compiled, table);
	if (job.total() == expected && job.built() == 0 && !job.finished())
	{
		return;
	}
	++failures;
	std::printf("FAIL %s\n  expected %zu pipelines, got %zu (built %zu)\n", name, expected, job.total(), job.built());
}

// ---------------------------------------------------------------------------
// Ping-pong history machinery: pure slot math, registry state machine, catalog state.

static void expectTrue(const char* name, bool condition,
	std::source_location loc = std::source_location::current())
{
	noteCheck();
	if (!condition)
	{
		failAt(loc, "%s", name);
	}
}

static void expectState(const char* name, const gfx_api::HistoryRegistry& registry,
	gfx_api::PipelineSurfaceId id, bool valid, uint32_t frames,
	gfx_api::HistoryInvalidReason reason = gfx_api::HistoryInvalidReason::NotCommitted,
	std::source_location loc = std::source_location::current())
{
	noteCheck();
	const gfx_api::HistoryState state = registry.state(id);
	if (state.valid != valid || state.framesAccumulated != frames || state.reason != reason)
	{
		failAt(loc, "%s: surface %u valid=%d frames=%u reason=%d, expected valid=%d frames=%u reason=%d",
			name, static_cast<unsigned>(id),
			state.valid ? 1 : 0, state.framesAccumulated, static_cast<int>(state.reason),
			valid ? 1 : 0, frames, static_cast<int>(reason));
	}
}

/// historyPhysicalSurface: parity flips the physical slot, non-history is the identity.
static void expectPhysical(const char* name, gfx_api::SurfaceHistoryPolicy policy,
	gfx_api::PipelineSurfaceId partner, gfx_api::HistorySlot slot, uint32_t phase,
	gfx_api::PipelineSurfaceId logical, gfx_api::PipelineSurfaceId expected,
	std::source_location loc = std::source_location::current())
{
	noteCheck();
	gfx_api::PipelineSurfaceCatalogEntry cat;
	cat.historyPolicy = policy;
	cat.historyPartner = partner;
	const gfx_api::PipelineSurfaceId got = gfx_api::historyPhysicalSurface(cat, logical, slot, phase);
	if (got != expected)
	{
		failAt(loc, "%s: got %u, expected %u", name,
			static_cast<unsigned>(got), static_cast<unsigned>(expected));
	}
}

static void historyPhysicalSurfaceTable()
{
	using gfx_api::HistorySlot;
	using gfx_api::PipelineSurfaceId;
	using gfx_api::SurfaceHistoryPolicy;
	// Logical and partner are roles the catalog entry under test declares for itself,
	// not a relationship between the two ids: in a real setup the partner is the hidden
	// PingPongPartner row, a separate catalog entry. Any two ids stand in for the pair
	// here because the entry-based overload never consults the catalog.
	const PipelineSurfaceId logical = PipelineSurfaceId::SSAORaw;
	const PipelineSurfaceId partner = PipelineSurfaceId::SSAOBlurH;
	// Even phase: the logical row is Current.
	expectPhysical("ping-pong phase 0 current", SurfaceHistoryPolicy::PingPong, partner,
		HistorySlot::Current, 0, logical, logical);
	expectPhysical("ping-pong phase 0 previous", SurfaceHistoryPolicy::PingPong, partner,
		HistorySlot::Previous, 0, logical, partner);
	// Odd phase: the partner row is Current.
	expectPhysical("ping-pong phase 1 current", SurfaceHistoryPolicy::PingPong, partner,
		HistorySlot::Current, 1, logical, partner);
	expectPhysical("ping-pong phase 1 previous", SurfaceHistoryPolicy::PingPong, partner,
		HistorySlot::Previous, 1, logical, logical);
	// Parity repeats.
	expectPhysical("ping-pong phase 2 current", SurfaceHistoryPolicy::PingPong, partner,
		HistorySlot::Current, 2, logical, logical);
	expectPhysical("ping-pong phase 3 previous", SurfaceHistoryPolicy::PingPong, partner,
		HistorySlot::Previous, 3, logical, logical);
	// Non-history entries are their own physical surface on every phase.
	expectPhysical("none current", SurfaceHistoryPolicy::None, PipelineSurfaceId::Count,
		HistorySlot::Current, 0, logical, logical);
	expectPhysical("none current odd phase", SurfaceHistoryPolicy::None, PipelineSurfaceId::Count,
		HistorySlot::Current, 1, logical, logical);
	expectPhysical("partner named directly", SurfaceHistoryPolicy::PingPongPartner, logical,
		HistorySlot::Previous, 0, partner, partner);
}

/// SurfaceGenerationSource stub: per-id counters the test bumps to simulate recreations.
class StubGenerations final : public gfx_api::SurfaceGenerationSource
{
public:
	uint64_t pipelineSurfaceGeneration(gfx_api::PipelineSurfaceId id) const override
	{
		const auto it = generations.find(id);
		return it != generations.end() ? it->second : 0;
	}
	void bump(gfx_api::PipelineSurfaceId id)
	{
		++generations[id];
	}

private:
	std::map<gfx_api::PipelineSurfaceId, uint64_t> generations;
};

static void historyRegistryLifecycle()
{
	using gfx_api::PipelineSurfaceId;
	const PipelineSurfaceId A = PipelineSurfaceId::SSAORaw;
	const PipelineSurfaceId B = PipelineSurfaceId::SsrRaw;
	const PipelineSurfaceId Bp = PipelineSurfaceId::SsrBlurH;

	// A/Ap and B/Bp are arbitrary stand-ins: the registry knows only the injected
	// pairs, and a real setup pairs each logical row with its hidden partner slot.
	const PipelineSurfaceId Ap = PipelineSurfaceId::SSAOBlurH;
	StubGenerations generations;
	gfx_api::HistoryRegistry registry;
	registry.setHistorySurfaces({ {A, Ap}, {B, Bp} });

	// Frame 1: nothing committed yet.
	registry.beginFrame(generations);
	expectState("uncommitted", registry, A, false, 0);
	expectTrue("uncommitted config key", !registry.configMatches(A, 42));
	expectTrue("phase tracks the frame index", registry.phase() == 1u);

	// A commit this frame seeds the next frame only.
	registry.commit(A, 42, true, generations);
	expectState("commit seeds the next frame", registry, A, false, 0);

	// Frame 2: valid, one frame accumulated, config key recorded.
	registry.beginFrame(generations);
	expectState("first valid frame", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);
	expectTrue("matching config key", registry.configMatches(A, 42));
	expectTrue("different config key", !registry.configMatches(A, 43));
	expectState("never-committed surface", registry, B, false, 0);

	// Consecutive commits accumulate.
	registry.commit(A, 42, true, generations);
	registry.beginFrame(generations);
	expectState("second consecutive frame", registry, A, true, 2, gfx_api::HistoryInvalidReason::None);

	// Recreating either slot invalidates (commit first, so the streak is otherwise intact).
	registry.commit(A, 42, true, generations);
	generations.bump(Ap);
	registry.beginFrame(generations);
	expectState("partner slot recreated", registry, A, false, 0, gfx_api::HistoryInvalidReason::SlotRecreated);

	// A frame without a commit breaks the streak.
	registry.commit(A, 42, true, generations);
	registry.beginFrame(generations);
	expectState("valid after recommit", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);
	registry.beginFrame(generations);
	expectState("frame without a commit", registry, A, false, 0);

	// invalidateAll is mid-frame only: a cut frame's commit still seeds the next frame.
	registry.beginFrame(generations);
	registry.commit(A, 42, true, generations);
	registry.beginFrame(generations);
	expectState("valid before the cut", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);
	registry.invalidateAll(gfx_api::HistoryInvalidReason::CameraCut);
	expectState("cut drops this frame", registry, A, false, 0, gfx_api::HistoryInvalidReason::CameraCut);
	registry.commit(A, 43, true, generations);
	registry.beginFrame(generations);
	expectState("cut frame seeds the next one", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);
	expectTrue("config key after the cut", registry.configMatches(A, 43));
	expectTrue("stale config key after the cut", !registry.configMatches(A, 42));

	// invalidate() drops one surface; the other keeps its history.
	registry.commit(A, 43, true, generations);
	registry.commit(B, 7, true, generations);
	registry.beginFrame(generations);
	expectState("both surfaces valid", registry, A, true, 2, gfx_api::HistoryInvalidReason::None);
	expectState("second surface valid", registry, B, true, 1, gfx_api::HistoryInvalidReason::None);
	registry.invalidate(A, gfx_api::HistoryInvalidReason::Explicit);
	expectState("explicit invalidate", registry, A, false, 0, gfx_api::HistoryInvalidReason::Explicit);
	expectState("other surface survives", registry, B, true, 1, gfx_api::HistoryInvalidReason::None);
}

/// The decision RenderPassContext::acquireHistory makes, followed by HistoryAccess::commit.
static bool historyWriterFrame(gfx_api::HistoryRegistry& registry, const gfx_api::SurfaceGenerationSource& generations,
	gfx_api::PipelineSurfaceId logical, uint64_t configKey)
{
	const gfx_api::HistoryState recorded = registry.state(logical);
	const bool continued = recorded.valid && registry.configMatches(logical, configKey);
	registry.commit(logical, configKey, continued, generations);
	return continued;
}

static int historyMismatchDiagnostics = 0;
static void countHistoryMismatchDiagnostic(void**, const char* msg, code_part)
{
	if (std::strstr(msg, "config-mismatched") != nullptr)
	{
		++historyMismatchDiagnostics;
	}
}

static void historyRegistryRegressions()
{
	using gfx_api::PipelineSurfaceId;
	const PipelineSurfaceId A = PipelineSurfaceId::SSAORaw;
	const PipelineSurfaceId Ap = PipelineSurfaceId::SSAOBlurH;

	{
		StubGenerations generations;
		gfx_api::HistoryRegistry registry;
		registry.setHistorySurfaces({ {A, Ap} });
		for (int frame = 0; frame < 4; ++frame)
		{
			registry.beginFrame(generations);
			historyWriterFrame(registry, generations, A, 1);
		}
		registry.beginFrame(generations);
		expectTrue("config change restarts the history", !historyWriterFrame(registry, generations, A, 2));
		const gfx_api::HistoryState readerAfterWriter = registry.state(A, 2);
		expectTrue("reader after the writer, config changed", !readerAfterWriter.valid
			&& readerAfterWriter.reason == gfx_api::HistoryInvalidReason::ConfigMismatch);
		registry.beginFrame(generations);
		expectState("frame after a config change", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);

		const gfx_api::HistoryState readerSameKey = registry.state(A, 2);
		const gfx_api::HistoryState readerOldKey = registry.state(A, 1);
		expectTrue("reader with the committed key", readerSameKey.valid);
		expectTrue("reader with a stale key", !readerOldKey.valid
			&& readerOldKey.reason == gfx_api::HistoryInvalidReason::ConfigMismatch);
	}

	{
		debug_enable_switch("error"); // debug_init never runs in this binary
		debug_register_callback(countHistoryMismatchDiagnostic, nullptr, nullptr, nullptr);
		StubGenerations generations;
		gfx_api::HistoryRegistry registry;
		registry.setHistorySurfaces({ {A, Ap} });
		for (uint64_t frame = 0; frame < 400; ++frame)
		{
			registry.beginFrame(generations);
			historyWriterFrame(registry, generations, A, 1000 + frame);
		}
		expectTrue("a per-frame config key is diagnosed once", historyMismatchDiagnostics == 1);
	}

	{
		StubGenerations generations;
		gfx_api::HistoryRegistry registry;
		registry.setHistorySurfaces({ {A, Ap} });
		for (int frame = 0; frame < 3; ++frame)
		{
			registry.beginFrame(generations);
			historyWriterFrame(registry, generations, A, 1);
		}
		registry.beginFrame(generations);
		generations.bump(Ap);
		expectState("slot recreated after beginFrame", registry, A, false, 0, gfx_api::HistoryInvalidReason::SlotRecreated);
		registry.commit(A, 1, true, generations);
		expectState("reader after the writer, slot recreated", registry, A, false, 0, gfx_api::HistoryInvalidReason::SlotRecreated);
		registry.beginFrame(generations);
		expectState("frame after a mid-frame recreation", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);
	}

	{
		StubGenerations generations;
		gfx_api::HistoryRegistry registry;
		registry.setHistorySurfaces({ {A, Ap} });
		for (int frame = 0; frame < 3; ++frame)
		{
			registry.beginFrame(generations);
			historyWriterFrame(registry, generations, A, 1);
			registry.endFrame();
		}
		registry.invalidateAll(gfx_api::HistoryInvalidReason::SceneReset);
		registry.beginFrame(generations);
		expectState("invalidateAll between frames", registry, A, false, 0, gfx_api::HistoryInvalidReason::SceneReset);
		historyWriterFrame(registry, generations, A, 1);
		registry.endFrame();
		registry.invalidate(A, gfx_api::HistoryInvalidReason::Explicit);
		registry.beginFrame(generations);
		expectState("invalidate between frames", registry, A, false, 0, gfx_api::HistoryInvalidReason::Explicit);
		historyWriterFrame(registry, generations, A, 1);
		registry.endFrame();
		registry.beginFrame(generations);
		expectState("frame after deferred invalidations", registry, A, true, 1, gfx_api::HistoryInvalidReason::None);
		historyWriterFrame(registry, generations, A, 1);
		registry.invalidateAll(gfx_api::HistoryInvalidReason::SceneReset);
		registry.endFrame();
		registry.beginFrame(generations);
		expectState("invalidateAll after the writer's commit", registry, A, false, 0, gfx_api::HistoryInvalidReason::SceneReset);
	}
}

static void computeStorageOfAttachedSurfaces()
{
	using gfx_api::PipelineSurfaceId;
	const gfx_api::PassGraphTopologyBlueprint storageOnly = gfx_api::BlueprintBuilder()
		.beginComputePass(PassId::SSAOGenerate, "write").useStorageImage(PipelineSurfaceId::SSAORaw)
		.build();
	expectTrue("compute storage image of an unattached surface", storageOnly.passes().size() == 1);
	const gfx_api::PassGraphTopologyBlueprint storageAndColor = gfx_api::BlueprintBuilder()
		.beginComputePass(PassId::SSAOGenerate, "write").useStorageImage(PipelineSurfaceId::SSAORaw)
		.beginPass(PassId::SSAODownsample, "draw")
		.color(PipelineSurfaceId::SSAORaw, gfx_api::AttachmentLoadOp::Load, gfx_api::AttachmentStoreOp::Store)
		.build();
	expectTrue("compute storage image of a color attachment", storageAndColor.passes().empty());
	const gfx_api::PassGraphTopologyBlueprint storageAndDepth = gfx_api::BlueprintBuilder()
		.beginPass(PassId::SSAODownsample, "depth")
		.depth(PipelineSurfaceId::ScenePrepassDepth, gfx_api::AttachmentLoadOp::Clear, gfx_api::AttachmentStoreOp::Store)
		.beginComputePass(PassId::SSAOGenerate, "write").useStorageImage(PipelineSurfaceId::ScenePrepassDepth)
		.build();
	expectTrue("compute storage image of a depth attachment", storageAndDepth.passes().empty());
}

static void graphicsHistoryReadOfCount()
{
	const gfx_api::PassGraphTopologyBlueprint bp = gfx_api::BlueprintBuilder()
		.beginPass(PassId::SSAODownsample, "draw")
		.color(gfx_api::PipelineSurfaceId::SSAORaw, gfx_api::AttachmentLoadOp::Load, gfx_api::AttachmentStoreOp::Store)
		.readHistory(gfx_api::PipelineSurfaceId::Count)
		.build();
	expectTrue("graphics history read of Count", bp.passes().empty());
}

static void catalogHasNoHistoryRows()
{
	for (size_t i = 0; i < static_cast<size_t>(gfx_api::PipelineSurfaceId::Count); ++i)
	{
		const gfx_api::PipelineSurfaceId id = static_cast<gfx_api::PipelineSurfaceId>(i);
		noteCheck();
		if (gfx_api::isHistorySurface(id) || gfx_api::isHistoryPartnerSurface(id))
		{
			failAt(std::source_location::current(), "surface %u should not be a history row", static_cast<unsigned>(id));
		}
		noteCheck();
		if (gfx_api::historyPhysicalSurface(id, gfx_api::HistorySlot::Current, 0) != id
			|| gfx_api::historyPhysicalSurface(id, gfx_api::HistorySlot::Current, 1) != id)
		{
			failAt(std::source_location::current(), "surface %u should be its own physical row", static_cast<unsigned>(id));
		}
	}
	noteCheck();
	if (!gfx_api::collectHistorySurfaces().empty())
	{
		failAt(std::source_location::current(), "the catalog should track no history pairs");
	}
}

int main()
{
	expectPrewarmTotal("prewarm: with a transparent pass", true, 3);
	expectPrewarmTotal("prewarm: transparents in the scene pass", false, 4);

	historyPhysicalSurfaceTable();
	historyRegistryLifecycle();
	historyRegistryRegressions();
	graphicsHistoryReadOfCount();
	computeStorageOfAttachedSurfaces();
	catalogHasNoHistoryRows();

	expectInGame("bare", inGameBase(), {PassId::ScenePass, PassId::SceneBlit});

	{
		// A read of what a surface holds from an earlier frame: its own kind of edge, in the topology hash
		const auto onePass = [](optional<gfx_api::PipelineSurfaceId> earlier) {
			gfx_api::BlueprintBuilder builder;
			builder.beginPass(PassId::LoadingBackdrop, "LoadingBackdrop")
				.color(gfx_api::PipelineSurfaceId::SwapchainColor, gfx_api::AttachmentLoadOp::Clear, gfx_api::AttachmentStoreOp::Store);
			if (earlier.has_value())
			{
				builder.readEarlierFrame(earlier.value());
			}
			return builder.build();
		};
		const auto none = onePass(nullopt);
		const auto scene = onePass(gfx_api::PipelineSurfaceId::SceneColor);
		const auto tonemap = onePass(gfx_api::PipelineSurfaceId::TonemapColor);
		expectEarlierFrameRead("earlier-frame read", scene, PassId::LoadingBackdrop, gfx_api::PipelineSurfaceId::SceneColor);
		++checks;
		if (none.topologyHash() == scene.topologyHash() || scene.topologyHash() == tonemap.topologyHash())
		{
			++failures;
			std::printf("FAIL earlier-frame read: not in the topology hash\n");
		}
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.fog = true;
		expectInGame("fog-only", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectColor("fog-only", blueprint, PassId::SceneCompose, gfx_api::PipelineSurfaceId::SceneComposedColor);
		expectReads("fog-only", blueprint, PassId::SceneCompose, {
			{PassId::ScenePass},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Depth},
		});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-no-effects", snapshot, {
			PassId::ScenePass, PassId::SceneTonemap, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.fog = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-fog", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::SceneTonemap, PassId::SceneBlit});
	}

	{
		// Without an HDR scene, bloom changes nothing
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.bloom = true;
		expectInGame("bloom-without-hdr", snapshot, {PassId::ScenePass, PassId::SceneBlit});
	}

	{
		// Bloom alone needs neither the prepass nor the transparent split
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.bloom = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-bloom", snapshot, withBloom({PassId::ScenePass}, {PassId::SceneTonemap, PassId::SceneBlit}));

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		using gfx_api::AttachmentLoadOp;
		using gfx_api::PipelineSurfaceId;
		expectColor("hdr-bloom", blueprint, PassId::BloomDownsample0, PipelineSurfaceId::BloomMip0, AttachmentLoadOp::DontCare);
		expectReads("hdr-bloom", blueprint, PassId::BloomDownsample0, {{PassId::ScenePass}});
		expectColor("hdr-bloom", blueprint, PassId::BloomDownsample5, PipelineSurfaceId::BloomMip5, AttachmentLoadOp::DontCare);
		expectReads("hdr-bloom", blueprint, PassId::BloomDownsample5, {{PassId::BloomDownsample4}});
		expectColor("hdr-bloom", blueprint, PassId::BloomUpsample4, PipelineSurfaceId::BloomMip4, AttachmentLoadOp::Load);
		expectReads("hdr-bloom", blueprint, PassId::BloomUpsample4, {{PassId::BloomDownsample5}});
		expectColor("hdr-bloom", blueprint, PassId::BloomUpsample0, PipelineSurfaceId::BloomMip0, AttachmentLoadOp::Load);
		expectReads("hdr-bloom", blueprint, PassId::BloomUpsample0, {{PassId::BloomUpsample1}});
		expectReads("hdr-bloom", blueprint, PassId::SceneTonemap, {{PassId::ScenePass}, {PassId::BloomUpsample0}});
	}

	{
		// After the transparents, onto the last post effect's output
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.fog = true;
		snapshot.sceneEffects.bloom = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-fog-bloom", snapshot, withBloom({PassId::ScenePrepass, PassId::ScenePass, PassId::SceneCompose,
			PassId::SceneTransparent}, {PassId::SceneTonemap, PassId::SceneBlit}));

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectColor("hdr-fog-bloom", blueprint, PassId::BloomDownsample0, gfx_api::PipelineSurfaceId::BloomMip0,
			gfx_api::AttachmentLoadOp::DontCare);
		expectReads("hdr-fog-bloom", blueprint, PassId::BloomDownsample0, {{PassId::SceneTransparent}});
		expectReads("hdr-fog-bloom", blueprint, PassId::SceneTonemap, {{PassId::SceneTransparent}, {PassId::BloomUpsample0}});
	}

	{
		// Scene MSAA: bloom reads the resolved scene
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneMsaa = true;
		snapshot.sceneEffects.bloom = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-bloom-msaa", snapshot, withBloom({PassId::ScenePass}, {PassId::SceneTonemap, PassId::SceneBlit}));
	}

	{
		// The presentation tail is unchanged (SMAA and upscaling work on the tonemapped scene)
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.bloom = true;
		snapshot.features |= RenderFeatures::HdrScene | RenderFeatures::Smaa;
		expectInGame("hdr-bloom-smaa", snapshot, withBloom({PassId::ScenePass},
			{PassId::SceneTonemap, PassId::SmaaEdges, PassId::SmaaWeights, PassId::SmaaBlend}));
	}

	{
		// Particles alone need the prepass (they depth-test against its depth), but no transparent split:
		// the classic transparents draw in ScenePass, which still puts them before the particles
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.particles = true;
		expectInGame("particles-only", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass, PassId::ParticleFullRes, PassId::SceneBlit});
	}

	{
		// Particles draw into the floating point scene, before it is tonemapped
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.fog = true;
		snapshot.sceneEffects.particles = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-fog-particles", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::ParticleFullRes, PassId::SceneTonemap, PassId::SceneBlit});
	}

	{
		// Particles before bloom
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.particles = true;
		snapshot.sceneEffects.bloom = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("hdr-particles-bloom", snapshot, withBloom({PassId::ScenePrepass, PassId::ScenePass,
			PassId::ParticleFullRes}, {PassId::SceneTonemap, PassId::SceneBlit}));

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectColor("hdr-particles-bloom", blueprint, PassId::BloomDownsample0, gfx_api::PipelineSurfaceId::BloomMip0,
			gfx_api::AttachmentLoadOp::DontCare);
		expectReads("hdr-particles-bloom", blueprint, PassId::BloomDownsample0, {{PassId::ParticleFullRes}});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.rangeRings = true;
		expectInGame("rings-only", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::RangeRingSdfSensor, PassId::RangeRingSdfWeapon, PassId::RangeRingSdfMin,
			PassId::RangeRingComposite, PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.atmosphere = true;
		snapshot.sceneEffects.atmosphereDivisor = 2;
		expectInGame("smoke", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SmokeSlices, PassId::SmokeTint, PassId::AtmosphereShade, PassId::AtmosphereApply,
			PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		// Blends onto the resolved scene
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneMsaa = true;
		snapshot.sceneEffects.atmosphere = true;
		expectInGame("smoke-msaa", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SmokeSlices, PassId::SmokeTint, PassId::AtmosphereShade, PassId::AtmosphereApply,
			PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		// After the fog and before the range rings
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.fog = true;
		snapshot.sceneEffects.atmosphere = true;
		snapshot.sceneEffects.battleHaze = true;
		snapshot.sceneEffects.rangeRings = true;
		expectInGame("fog-smoke-haze-rings", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass, PassId::SceneCompose,
			PassId::SmokeSlices, PassId::SmokeTint, PassId::HazeLight, PassId::AtmosphereShade, PassId::AtmosphereApply,
			PassId::RangeRingSdfSensor, PassId::RangeRingSdfWeapon, PassId::RangeRingSdfMin,
			PassId::RangeRingComposite, PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssao = true;
		expectInGame("ssao", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSAOGenerate, PassId::SSAOBlurH, PassId::SSAOBlurV, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectReads("ssao", blueprint, PassId::SceneCompose, {
			{PassId::ScenePass},
			{PassId::SSAOBlurV},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Color, 0},
		});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssao = true;
		snapshot.features |= RenderFeatures::SSAODownsample;
		expectInGame("ssao-downsample", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSAOGenerate, PassId::SSAODownsample, PassId::SSAOBlurH, PassId::SSAOBlurV,
			PassId::SceneCompose, PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssr = true;
		expectInGame("ssr", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSRGenerate, PassId::SSRBlurH, PassId::SSRBlurV, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectReads("ssr", blueprint, PassId::SSRGenerate, {
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Depth},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Color, 0},
			{PassId::ScenePass},
		});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssr = true;
		snapshot.features |= RenderFeatures::SSRDownsample;
		expectInGame("ssr-downsample", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSRGenerate, PassId::SSRDownsample, PassId::SSRBlurH, PassId::SSRBlurV,
			PassId::SceneCompose, PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssao = true;
		snapshot.sceneEffects.ssr = true;
		expectInGame("ssao-ssr", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSAOGenerate, PassId::SSAOBlurH, PassId::SSAOBlurV,
			PassId::SSRGenerate, PassId::SSRBlurH, PassId::SSRBlurV, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::SceneBlit});

		// SSR samples the scene before SSAO is applied
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectReads("ssao-ssr", blueprint, PassId::SSRGenerate, {
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Depth},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Color, 0},
			{PassId::ScenePass},
		});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssao = true;
		snapshot.sceneEffects.fog = true;
		snapshot.sceneEffects.rangeRings = true;
		expectInGame("ssao-fog-rings", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSAOGenerate, PassId::SSAOBlurH, PassId::SSAOBlurV, PassId::SceneCompose,
			PassId::RangeRingSdfSensor, PassId::RangeRingSdfWeapon, PassId::RangeRingSdfMin,
			PassId::RangeRingComposite, PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.ssao = true;
		snapshot.sceneEffects.ssr = true;
		snapshot.sceneEffects.fog = true;
		snapshot.sceneEffects.rangeRings = true;
		snapshot.features |= RenderFeatures::SSAODownsample | RenderFeatures::SSRDownsample;
		expectInGame("all-scene-effects-downsampled", snapshot, {
			PassId::ScenePrepass, PassId::ScenePass,
			PassId::SSAOGenerate, PassId::SSAODownsample, PassId::SSAOBlurH, PassId::SSAOBlurV,
			PassId::SSRGenerate, PassId::SSRDownsample, PassId::SSRBlurH, PassId::SSRBlurV,
			PassId::SceneCompose,
			PassId::RangeRingSdfSensor, PassId::RangeRingSdfWeapon, PassId::RangeRingSdfMin,
			PassId::RangeRingComposite, PassId::SceneTransparent, PassId::SceneBlit});

		// Effects that share the apply pass also share its reads
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectReads("all-scene-effects-downsampled", blueprint, PassId::SceneCompose, {
			{PassId::ScenePass},
			{PassId::SSAOBlurV},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Color, 0},
			{PassId::SSRBlurV},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Depth},
		});
		expectReads("all-scene-effects-downsampled", blueprint, PassId::RangeRingComposite, {
			{PassId::SceneCompose},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Depth},
			{PassId::RangeRingSdfMin},
		});
	}

	{
		// Contact shadows are lighting-prepare: prepass, mask, blur, then the scene.
		// Transparents stay fused in ScenePass. There is no compose pass.
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.contactShadows = true;
		expectInGame("contact", snapshot, {
			PassId::ScenePrepass,
			PassId::ContactShadowGenerate, PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
			PassId::ScenePass, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		using gfx_api::AttachmentRole;
		using gfx_api::PipelineSurfaceId;

		expectColor("contact", blueprint, PassId::ScenePrepass, PipelineSurfaceId::ScenePrepassNormals);
		expectDepth("contact", blueprint, PassId::ScenePrepass, PipelineSurfaceId::ScenePrepassDepth);
		expectUnoccludedColor("contact", blueprint, PassId::ContactShadowGenerate, PipelineSurfaceId::ContactShadowRaw);
		expectReads("contact", blueprint, PassId::ContactShadowGenerate, {
			{PassId::ScenePrepass, AttachmentRole::Depth},
			{PassId::ScenePrepass, AttachmentRole::Color, 0},
		});
		expectUnoccludedColor("contact", blueprint, PassId::ContactShadowBlurH, PipelineSurfaceId::ContactShadowBlurH);
		expectReads("contact", blueprint, PassId::ContactShadowBlurH, {
			{PassId::ContactShadowGenerate},
			{PassId::ScenePrepass, AttachmentRole::Depth},
		});
		expectUnoccludedColor("contact", blueprint, PassId::ContactShadowBlurV, PipelineSurfaceId::ContactShadowRaw);
		expectReads("contact", blueprint, PassId::ContactShadowBlurV, {
			{PassId::ContactShadowBlurH},
			{PassId::ScenePrepass, AttachmentRole::Depth},
		});
		expectReads("contact", blueprint, PassId::ScenePass, {{PassId::ContactShadowBlurV}});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.contactShadows = true;
		snapshot.features |= RenderFeatures::ContactShadowsDownsample;
		expectInGame("contact-downsample", snapshot, {
			PassId::ScenePrepass,
			PassId::ContactShadowGenerate, PassId::ContactShadowDownsample,
			PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
			PassId::ScenePass, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectUnoccludedColor("contact-downsample", blueprint, PassId::ContactShadowDownsample, gfx_api::PipelineSurfaceId::ContactShadowBlurred);
		expectReads("contact-downsample", blueprint, PassId::ContactShadowDownsample, {{PassId::ContactShadowGenerate}});
		expectReads("contact-downsample", blueprint, PassId::ContactShadowBlurH, {
			{PassId::ContactShadowDownsample},
			{PassId::ScenePrepass, gfx_api::AttachmentRole::Depth},
		});
		expectColor("contact-downsample", blueprint, PassId::ContactShadowBlurV, gfx_api::PipelineSurfaceId::ContactShadowBlurred);
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.contactShadows = true;
		snapshot.sceneEffects.fog = true;
		expectInGame("contact-fog", snapshot, {
			PassId::ScenePrepass,
			PassId::ContactShadowGenerate, PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
			PassId::ScenePass, PassId::SceneCompose, PassId::SceneTransparent, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectReads("contact-fog", blueprint, PassId::ScenePass, {{PassId::ContactShadowBlurV}});
		expectReads("contact-fog", blueprint, PassId::SceneTransparent, {});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.contactShadows = true;
		snapshot.sceneEffects.ssao = true;
		expectInGame("contact-ssao", snapshot, {
			PassId::ScenePrepass,
			PassId::ContactShadowGenerate, PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
			PassId::ScenePass,
			PassId::SSAOGenerate, PassId::SSAOBlurH, PassId::SSAOBlurV, PassId::SceneCompose,
			PassId::SceneTransparent, PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.contactShadows = true;
		snapshot.numShadowCascades = 1;
		expectInGame("contact-cascade", snapshot, {
			PassId::ShadowCascade0,
			PassId::ScenePrepass,
			PassId::ContactShadowGenerate, PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
			PassId::ScenePass, PassId::SceneBlit});

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectReads("contact-cascade", blueprint, PassId::ScenePass, {
			{PassId::ShadowCascade0, gfx_api::AttachmentRole::Depth},
			{PassId::ContactShadowBlurV},
		});
	}

	{
		// Contact does not split transparents, so bloom still reads ScenePass.
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.sceneEffects.contactShadows = true;
		snapshot.sceneEffects.bloom = true;
		snapshot.features |= RenderFeatures::HdrScene;
		expectInGame("contact-hdr-bloom", snapshot, withBloom({
			PassId::ScenePrepass,
			PassId::ContactShadowGenerate, PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
			PassId::ScenePass}, {PassId::SceneTonemap, PassId::SceneBlit}));

		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectColor("contact-hdr-bloom", blueprint, PassId::BloomDownsample0, gfx_api::PipelineSurfaceId::BloomMip0,
			gfx_api::AttachmentLoadOp::DontCare);
		expectReads("contact-hdr-bloom", blueprint, PassId::BloomDownsample0, {{PassId::ScenePass}});
		expectReads("contact-hdr-bloom", blueprint, PassId::SceneTonemap, {{PassId::ScenePass}, {PassId::BloomUpsample0}});
	}

	{
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.sceneEffects.contactShadows = true;
		expectPassIds("title-ignores-contact", snapshot, {PassId::TitleUI});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.features |= RenderFeatures::FrozenWorldOverlay;
		snapshot.sceneEffects.contactShadows = true;
		expectPassIds("frozen-ignores-contact", snapshot, {PassId::InGameUI});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.features |= RenderFeatures::Smaa;
		expectInGame("smaa", snapshot, {
			PassId::ScenePass, PassId::SmaaEdges, PassId::SmaaWeights, PassId::SmaaBlend});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.features |= RenderFeatures::Smaa | RenderFeatures::SmaaIntermediate;
		expectInGame("smaa-intermediate", snapshot, {
			PassId::ScenePass, PassId::SmaaEdges, PassId::SmaaWeights, PassId::SmaaBlend,
			PassId::SceneBlit});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.features |= RenderFeatures::FrozenWorldOverlay;
		expectPassIds("frozen", snapshot, {PassId::InGameUI});
	}

	{
		RenderTopologySnapshot snapshot = inGameBase();
		snapshot.features |= RenderFeatures::FrozenWorldOverlay | RenderFeatures::Backdrop;
		expectPassIds("frozen-backdrop", snapshot, {PassId::Backdrop, PassId::InGameUI});
	}

	{
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		expectPassIds("title", snapshot, {PassId::TitleUI});
	}

	{
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::Backdrop;
		expectPassIds("title-backdrop", snapshot, {PassId::Backdrop, PassId::TitleUI});
	}

	{
		// The Design Bay replaces the backdrop pass with its own scene and composite
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::Backdrop | RenderFeatures::TitleScene3D;
		expectPassIds("title-scene", snapshot, {PassId::TitleScene, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene", blueprint, PassId::TitleSceneComposite, {PassId::TitleScene});
		expectPassReads("title-scene", blueprint, PassId::TitleUI, {});
	}

	{
		// With its blur surfaces, the frosted-glass chain runs in two steps (the scene straight to its 1/8 level, which
		// the composite's lens dirt reads, then the 1/16) and the title UI reads its end
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::Backdrop | RenderFeatures::TitleScene3D;
		snapshot.sceneEffects.menuBlur = true;
		expectPassIds("title-scene-blur", snapshot, {
			PassId::TitleScene, PassId::TitleSceneBlur8, PassId::TitleSceneBlur16, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-blur", blueprint, PassId::TitleSceneBlur8, {PassId::TitleScene});
		expectPassReads("title-scene-blur", blueprint, PassId::TitleSceneBlur16, {PassId::TitleSceneBlur8});
		expectPassReads("title-scene-blur", blueprint, PassId::TitleUI, {PassId::TitleSceneBlur16});
		expectPassReads("title-scene-blur", blueprint, PassId::TitleSceneComposite, {PassId::TitleScene, PassId::TitleSceneBlur8});
	}

	{
		// The lens dirt and the streaks at a quarter of the resolution: after the blur chain, from its 1/8 level,
		// and the composite reads them too. Not without the blur chain.
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::Backdrop | RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneLensFx;
		snapshot.sceneEffects.menuBlur = true;
		expectPassIds("title-scene-lens-fx", snapshot, {
			PassId::TitleScene, PassId::TitleSceneBlur8,
			PassId::TitleSceneBlur16, PassId::TitleSceneLensFx, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-lens-fx", blueprint, PassId::TitleSceneLensFx, {PassId::TitleSceneBlur8});
		expectPassReads("title-scene-lens-fx", blueprint, PassId::TitleSceneComposite,
			{PassId::TitleScene, PassId::TitleSceneBlur8, PassId::TitleSceneLensFx});
		snapshot.sceneEffects.menuBlur = false;
		expectPassIds("title-scene-lens-fx-no-blur", snapshot, {
			PassId::TitleScene, PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// The frame kept for the loading screen: the composite's inputs into the handoff surface, before the composite
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::Backdrop | RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneLensFx
			| RenderFeatures::TitleSceneHandoff;
		snapshot.sceneEffects.menuBlur = true;
		expectPassIds("title-scene-handoff", snapshot, {
			PassId::TitleScene, PassId::TitleSceneBlur8, PassId::TitleSceneBlur16, PassId::TitleSceneLensFx,
			PassId::TitleSceneHandoff, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-handoff", blueprint, PassId::TitleSceneHandoff,
			{PassId::TitleScene, PassId::TitleSceneBlur8, PassId::TitleSceneLensFx});
		const gfx_api::BlueprintPass* handoff = findPass(blueprint, PassId::TitleSceneHandoff);
		++checks;
		if (handoff == nullptr || handoff->colorAttachments.size() != 1
			|| handoff->colorAttachments[0].surfaceId != gfx_api::PipelineSurfaceId::MenuHandoff
			|| handoff->colorAttachments[0].storeOp != gfx_api::AttachmentStoreOp::Store)
		{
			++failures;
			std::printf("FAIL title-scene-handoff: must write and store the handoff surface\n");
		}
	}

	{
		// The shadow atlas is the Design Bay's own (it doesn't need the game's shadow cascades)
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows;
		expectPassIds("title-scene-shadows", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleScene, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-shadows", blueprint, PassId::TitleScene, {PassId::TitleSceneShadow, PassId::TitleSceneShadowDome});
		// The sky-visibility maps are loaded: the studio keeps them across frames, redrawing only the stale ones
		++checks;
		const gfx_api::BlueprintPass* dome = findPass(blueprint, PassId::TitleSceneShadowDome);
		if (dome == nullptr || !dome->depthAttachment.has_value()
			|| dome->depthAttachment->surfaceId != gfx_api::PipelineSurfaceId::MenuShadowDome
			|| dome->depthAttachment->loadOp != gfx_api::AttachmentLoadOp::Load
			|| dome->depthAttachment->storeOp != gfx_api::AttachmentStoreOp::Store)
		{
			++failures;
			std::printf("FAIL title-scene-shadows: the sky-visibility maps must be loaded and stored\n");
		}
	}

	{
		// Depth of field: after the scene, before bloom and the tonemap. How the scene's colors vary (from its color),
		// the largest blur in each block (from its depth, taking the variation in), then within reach, read by the
		// half resolution pass and the full resolution pass after it
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneDof | RenderFeatures::HdrScene;
		expectPassIds("title-scene-dof", snapshot, {
			PassId::TitleScene, PassId::TitleSceneDofVariation, PassId::TitleSceneDofTiles, PassId::TitleSceneDofReach,
			PassId::TitleSceneDofHalf, PassId::TitleSceneDof, PassId::SceneTonemap, PassId::TitleSceneComposite,
			PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-dof", blueprint, PassId::TitleSceneDofVariation, {PassId::TitleScene});
		expectPassReads("title-scene-dof", blueprint, PassId::TitleSceneDofTiles,
			{PassId::TitleScene, PassId::TitleSceneDofVariation});
		expectPassReads("title-scene-dof", blueprint, PassId::TitleSceneDofReach, {PassId::TitleSceneDofTiles});
		expectPassReads("title-scene-dof", blueprint, PassId::TitleSceneDofHalf,
			{PassId::TitleScene, PassId::TitleScene, PassId::TitleSceneDofReach});
		expectPassReads("title-scene-dof", blueprint, PassId::TitleSceneDof,
			{PassId::TitleScene, PassId::TitleScene, PassId::TitleSceneDofHalf, PassId::TitleSceneDofReach});
		expectPassReads("title-scene-dof", blueprint, PassId::SceneTonemap, {PassId::TitleSceneDof});
		++checks;
		const auto* halfDesc = findPass(blueprint, PassId::TitleSceneDofHalf);
		if (halfDesc == nullptr || halfDesc->colorAttachments.empty()
			|| halfDesc->colorAttachments[0].surfaceId != gfx_api::PipelineSurfaceId::MenuDofHalfColor
			|| halfDesc->colorAttachments[0].loadOp != gfx_api::AttachmentLoadOp::Load)
		{
			++failures;
			std::printf("FAIL title-scene-dof: the half resolution pass loads and draws into MenuDofHalfColor\n");
		}
		// Not with scene MSAA (its depth isn't sampleable)
		snapshot.sceneMsaa = true;
		expectPassIds("title-scene-dof-msaa", snapshot, {
			PassId::TitleScene, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// The floor's shadows at half resolution: after the shadow atlas, before the scene (which reads them)
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneFloorShadow
			| RenderFeatures::HdrScene;
		expectPassIds("title-scene-floor-shadow", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleSceneFloorShadow, PassId::TitleScene,
			PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-floor-shadow", blueprint, PassId::TitleSceneFloorShadow, {PassId::TitleSceneShadow, PassId::TitleSceneShadowDome});
		expectPassReads("title-scene-floor-shadow", blueprint, PassId::TitleScene,
			{PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleSceneFloorShadow});
		// Not without the shadow atlas
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneFloorShadow | RenderFeatures::HdrScene;
		expectPassIds("title-scene-floor-shadow-no-shadows", snapshot, {
			PassId::TitleScene, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// The shadow atlas in two targets: the key light's map cleared and drawn whole, then the sky-visibility maps
		// loaded, and whatever reads the atlas reads both
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneFloorShadow
			| RenderFeatures::HdrScene;
		expectPassIds("title-scene-shadow-atlas", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleSceneFloorShadow, PassId::TitleScene,
			PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-shadow-atlas", blueprint, PassId::TitleSceneFloorShadow,
			{PassId::TitleSceneShadow, PassId::TitleSceneShadowDome});
		expectPassReads("title-scene-shadow-atlas", blueprint, PassId::TitleScene,
			{PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleSceneFloorShadow});
		const gfx_api::BlueprintPass* key = findPass(blueprint, PassId::TitleSceneShadow);
		const gfx_api::BlueprintPass* dome = findPass(blueprint, PassId::TitleSceneShadowDome);
		++checks;
		if (key == nullptr || !key->depthAttachment.has_value() || key->depthAttachment->surfaceId != gfx_api::PipelineSurfaceId::MenuShadowAtlas
			|| key->depthAttachment->loadOp != gfx_api::AttachmentLoadOp::Clear
			|| dome == nullptr || !dome->depthAttachment.has_value() || dome->depthAttachment->surfaceId != gfx_api::PipelineSurfaceId::MenuShadowDome
			|| dome->depthAttachment->loadOp != gfx_api::AttachmentLoadOp::Load)
		{
			++failures;
			std::printf("FAIL title-scene-shadow-atlas: the key light's map cleared, the sky maps loaded\n");
		}
	}

	{
		// The contact shading at half resolution: after the scene, from its depth, read by the detail pass. In the
		// haze's pass when there is one (its alpha).
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneDetail
			| RenderFeatures::TitleSceneHaze | RenderFeatures::HdrScene;
		expectPassIds("title-scene-contact-in-haze", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleScene, PassId::TitleSceneHaze,
			PassId::TitleSceneDetail, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-contact-in-haze", blueprint, PassId::TitleSceneDetail,
			{PassId::TitleScene, PassId::TitleScene, PassId::TitleSceneHaze});
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneDetail
			| RenderFeatures::HdrScene;
		expectPassIds("title-scene-contact", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleScene, PassId::TitleSceneContact,
			PassId::TitleSceneDetail, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto ownBlueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-contact", ownBlueprint, PassId::TitleSceneContact, {PassId::TitleScene});
		expectPassReads("title-scene-contact", ownBlueprint, PassId::TitleSceneDetail,
			{PassId::TitleScene, PassId::TitleScene, PassId::TitleSceneContact});
	}

	{
		// The beam's haze at half resolution: after the scene, reading its depth and the shadow atlas,
		// and read by the detail pass (to add it)
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneDetail
			| RenderFeatures::TitleSceneHaze | RenderFeatures::HdrScene;
		expectPassIds("title-scene-haze", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleScene, PassId::TitleSceneHaze, PassId::TitleSceneDetail,
			PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-haze", blueprint, PassId::TitleSceneHaze, {PassId::TitleScene, PassId::TitleSceneShadow, PassId::TitleSceneShadowDome});
		expectPassReads("title-scene-haze", blueprint, PassId::TitleSceneDetail,
			{PassId::TitleScene, PassId::TitleScene, PassId::TitleSceneHaze});
		// Not without the detail pass (which adds it), nor without the shadow atlas (the beam is marched through it)
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneHaze
			| RenderFeatures::HdrScene;
		expectPassIds("title-scene-haze-no-detail", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleScene, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneDetail | RenderFeatures::TitleSceneHaze
			| RenderFeatures::HdrScene;
		expectPassIds("title-scene-haze-no-shadows", snapshot, {
			PassId::TitleScene, PassId::TitleSceneContact, PassId::TitleSceneDetail, PassId::SceneTonemap,
			PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// The detail pass (contact shading): after the scene (reading its color and depth), then the depth of field
		// reads its output (and the scene's depth)
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneDetail | RenderFeatures::TitleSceneDof
			| RenderFeatures::HdrScene;
		expectPassIds("title-scene-detail", snapshot, {
			PassId::TitleScene, PassId::TitleSceneContact, PassId::TitleSceneDetail, PassId::TitleSceneDofVariation,
			PassId::TitleSceneDofTiles, PassId::TitleSceneDofReach, PassId::TitleSceneDofHalf, PassId::TitleSceneDof,
			PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-detail", blueprint, PassId::TitleSceneDetail,
			{PassId::TitleScene, PassId::TitleScene, PassId::TitleSceneContact});
		expectPassReads("title-scene-detail", blueprint, PassId::TitleSceneDofVariation, {PassId::TitleSceneDetail});
		expectPassReads("title-scene-detail", blueprint, PassId::TitleSceneDof,
			{PassId::TitleSceneDetail, PassId::TitleScene, PassId::TitleSceneDofHalf, PassId::TitleSceneDofReach});
		// Without the depth of field, the tonemap reads it. The scene's depth is still stored (it is sampled).
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneDetail | RenderFeatures::HdrScene;
		blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-detail-no-dof", blueprint, PassId::SceneTonemap, {PassId::TitleSceneDetail});
		const auto* sceneDesc = findPass(blueprint, PassId::TitleScene);
		if (sceneDesc == nullptr || !sceneDesc->depthAttachment.has_value()
			|| sceneDesc->depthAttachment->surfaceId != gfx_api::PipelineSurfaceId::MenuSceneDepth
			|| sceneDesc->depthAttachment->storeOp != gfx_api::AttachmentStoreOp::Store)
		{
			++failures;
			std::printf("FAIL title-scene-detail: the scene's depth must be stored in MenuSceneDepth\n");
		}
		// Not with scene MSAA (its depth isn't sampleable)
		snapshot.sceneMsaa = true;
		expectPassIds("title-scene-detail-msaa", snapshot, {
			PassId::TitleScene, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// The settled accumulation: after the detail pass and the depth of field, before the tonemap (a running mean of
		// the scene referred image). Its target is loaded and stored (the mean is built over frames).
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneDetail | RenderFeatures::TitleSceneDof
			| RenderFeatures::TitleSceneAccum | RenderFeatures::HdrScene;
		expectPassIds("title-scene-accum", snapshot, {
			PassId::TitleScene, PassId::TitleSceneContact, PassId::TitleSceneDetail, PassId::TitleSceneDofVariation,
			PassId::TitleSceneDofTiles, PassId::TitleSceneDofReach, PassId::TitleSceneDofHalf, PassId::TitleSceneDof,
			PassId::TitleSceneAccum, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-accum", blueprint, PassId::TitleSceneAccum, {PassId::TitleSceneDof});
		expectPassReads("title-scene-accum", blueprint, PassId::SceneTonemap, {PassId::TitleSceneAccum});
		const auto* accum = findPass(blueprint, PassId::TitleSceneAccum);
		if (accum == nullptr || accum->colorAttachments.empty()
			|| accum->colorAttachments[0].surfaceId != gfx_api::PipelineSurfaceId::MenuAccumColor
			|| accum->colorAttachments[0].loadOp != gfx_api::AttachmentLoadOp::Load
			|| accum->colorAttachments[0].storeOp != gfx_api::AttachmentStoreOp::Store)
		{
			++failures;
			std::printf("FAIL title-scene-accum: the mean must be loaded and stored in MenuAccumColor\n");
		}
		// Alone, it reads the scene
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneAccum;
		const auto alone = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-accum-alone", alone, PassId::TitleSceneAccum, {PassId::TitleScene});
		expectPassReads("title-scene-accum-alone", alone, PassId::TitleSceneComposite, {PassId::TitleSceneAccum});
	}

	{
		// The glossy floor: the reflection at half resolution into its own targets, and its blur, after the shadow
		// atlas and before the scene, which reads them
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneReflection;
		expectPassIds("title-scene-reflection", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleSceneReflection, PassId::TitleSceneReflectionBlur,
			PassId::TitleScene, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-reflection", blueprint, PassId::TitleSceneReflection, {PassId::TitleSceneShadow, PassId::TitleSceneShadowDome});
		expectPassReads("title-scene-reflection", blueprint, PassId::TitleSceneReflectionBlur, {PassId::TitleSceneReflection});
		expectPassReads("title-scene-reflection", blueprint, PassId::TitleScene, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleSceneReflection, PassId::TitleSceneReflectionBlur});
		++checks;
		const gfx_api::BlueprintPass* reflection = findPass(blueprint, PassId::TitleSceneReflection);
		if (reflection == nullptr || reflection->colorAttachments.empty()
			|| reflection->colorAttachments[0].surfaceId != gfx_api::PipelineSurfaceId::MenuReflection
			|| reflection->colorAttachments[0].loadOp != gfx_api::AttachmentLoadOp::Clear
			|| !reflection->depthAttachment.has_value()
			|| reflection->depthAttachment->surfaceId != gfx_api::PipelineSurfaceId::MenuReflectionDepth)
		{
			++failures;
			std::printf("FAIL title-scene-reflection: the reflection clears and draws into its own targets\n");
		}
		// Not without the shadow atlas (it lights the reflection), nor with scene MSAA
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneReflection;
		expectPassIds("title-scene-reflection-no-shadows", snapshot, {
			PassId::TitleScene, PassId::TitleSceneComposite, PassId::TitleUI});
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::TitleSceneShadows | RenderFeatures::TitleSceneReflection;
		snapshot.sceneMsaa = true;
		expectPassIds("title-scene-reflection-msaa", snapshot, {
			PassId::TitleSceneShadow, PassId::TitleSceneShadowDome, PassId::TitleScene, PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// Anti-aliasing: SMAA on the display referred scene (after the tonemap), read by the blur chain and the composite
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::HdrScene | RenderFeatures::TitleSceneSmaa;
		snapshot.sceneEffects.menuBlur = true;
		expectPassIds("title-scene-smaa", snapshot, {
			PassId::TitleScene, PassId::SceneTonemap, PassId::TitleSceneSmaaEdges, PassId::TitleSceneSmaaWeights,
			PassId::TitleSceneSmaaBlend, PassId::TitleSceneBlur8,
			PassId::TitleSceneBlur16, PassId::TitleSceneComposite, PassId::TitleUI});
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-smaa", blueprint, PassId::TitleSceneSmaaEdges, {PassId::SceneTonemap});
		expectPassReads("title-scene-smaa", blueprint, PassId::TitleSceneSmaaBlend, {PassId::SceneTonemap, PassId::TitleSceneSmaaWeights});
		expectPassReads("title-scene-smaa", blueprint, PassId::TitleSceneBlur8, {PassId::TitleSceneSmaaBlend});
		expectPassReads("title-scene-smaa", blueprint, PassId::TitleSceneComposite, {PassId::TitleSceneSmaaBlend, PassId::TitleSceneBlur8});
		// Not with scene MSAA
		snapshot.sceneMsaa = true;
		snapshot.sceneEffects.menuBlur = false;
		expectPassIds("title-scene-smaa-msaa", snapshot, {
			PassId::TitleScene, PassId::SceneTonemap, PassId::TitleSceneComposite, PassId::TitleUI});
	}

	{
		// HDR: bloom and the tonemap run between the scene and the blur chain / composite
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Title;
		snapshot.features = RenderFeatures::TitleScene3D | RenderFeatures::HdrScene;
		snapshot.sceneEffects.bloom = true;
		snapshot.sceneEffects.menuBlur = true;
		expectPassIds("title-scene-hdr-bloom", snapshot, withBloom({PassId::TitleScene}, {
			PassId::SceneTonemap, PassId::TitleSceneBlur8,
			PassId::TitleSceneBlur16, PassId::TitleSceneComposite, PassId::TitleUI}), std::source_location::current());
		const auto blueprint = gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot);
		expectPassReads("title-scene-hdr-bloom", blueprint, PassId::SceneTonemap, {PassId::TitleScene, PassId::BloomUpsample0});
		expectPassReads("title-scene-hdr-bloom", blueprint, PassId::TitleSceneBlur8, {PassId::SceneTonemap});
		expectPassReads("title-scene-hdr-bloom", blueprint, PassId::TitleSceneComposite, {PassId::SceneTonemap, PassId::TitleSceneBlur8});
	}

	{
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Loading;
		expectPassIds("loading", snapshot, {PassId::LoadingScreen});
	}

	{
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Loading;
		snapshot.features = RenderFeatures::Backdrop;
		expectPassIds("loading-backdrop", snapshot, {PassId::LoadingBackdrop, PassId::LoadingScreen});
	}

	{
		// The loading screen opening with the Design Bay's last frame, read from an earlier frame (with or without the
		// classic backdrop loaded)
		const uint32_t handoffOnly = RenderFeatures::LoadingHandoff;
		const uint32_t withBackdrop = RenderFeatures::LoadingHandoff | RenderFeatures::Backdrop;
		for (const uint32_t features : {handoffOnly, withBackdrop})
		{
			RenderTopologySnapshot snapshot;
			snapshot.screenKind = RenderScreenKind::Loading;
			snapshot.features = features;
			expectPassIds("loading-handoff", snapshot, {PassId::LoadingBackdrop, PassId::LoadingScreen});
			expectEarlierFrameRead("loading-handoff", gfx_api::PassGraphTopologyBlueprint::fromSnapshot(snapshot),
				PassId::LoadingBackdrop, gfx_api::PipelineSurfaceId::MenuHandoff);
		}
	}

	{
		RenderTopologySnapshot snapshot;
		snapshot.screenKind = RenderScreenKind::Video;
		expectPassIds("video", snapshot, {PassId::VideoPlayback});
	}

	if (failures != 0)
	{
		std::printf("%d/%d checks failed\n", failures, checks);
		return 1;
	}
	std::printf("%d checks passed\n", checks);
	return 0;
}
