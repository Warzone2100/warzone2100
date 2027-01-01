// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/
/** @file render_topology_game.cpp
 * Game-side implementation of gfx_api::IRenderTopologyQuery for frame render-graph snapshots.
 */

#include "render_topology_game.h"

#include "loop.h"
#include "hud/intel/intelpanel.h"
#include "main.h"
#include "range_rings.h"
#include "wrappers.h"
#include "titleui/menuscene/menuscene.h"
#include "titleui/menuscene/menuscene_handoff.h"

#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/piedef.h"
#include "lib/ivis_opengl/render_graph/topology.h"
#include "lib/ivis_opengl/screen.h"

class GameRenderTopologyQuery : public gfx_api::IRenderTopologyQuery
{
public:
	bool isTitleScreenActive() const override
	{
		// The command line can set the game mode before a game is loaded, and a failed load leaves it set
		return GetGameMode() == GS_TITLE_SCREEN || !gameInitialised;
	}

	ShadowMode shadowMode() const override
	{
		return pie_getShadowMode();
	}

	bool hasBackdrop() const override
	{
		return screen_GetBackDrop();
	}

	bool titleSceneActive() const override
	{
		return menuScene_UsesOffscreenPasses();
	}

	bool titleSceneShadows() const override
	{
		return menuScene_WantsShadowPass();
	}

	bool titleSceneHandoff() const override
	{
		return menuScene_HandoffCapturing();
	}

	bool loadingHandoff() const override
	{
		return menuScene_HandoffShowing();
	}

	bool headlessOrSkipDrawing() const override
	{
		return headlessGameMode() || !gfx_api::context::get().shouldDraw();
	}

	bool isLoadingScreenActive() const override
	{
		return ::isLoadingScreenActive();
	}

	bool isVideoPlaybackActive() const override
	{
		return loop_GetVideoStatus();
	}

	uint32_t numDepthPasses() const override
	{
		return static_cast<uint32_t>(gfx_api::context::get().numDepthPasses());
	}

	bool sceneMsaa() const override
	{
		return gfx_api::context::get().isSceneMSAAEnabled();
	}

	bool swapchainMsaa() const override
	{
		return gfx_api::context::get().isSwapchainMSAAEnabled();
	}

	uint64_t backendEpoch() const override
	{
		return gfx_api::context::get().getRenderGraphEpoch();
	}

	std::pair<uint32_t, uint32_t> drawableDimensions() const override
	{
		return gfx_api::context::get().getDrawableDimensions();
	}

	std::pair<uint32_t, uint32_t> sceneColorDimensions() const override
	{
		const auto dims = gfx_api::context::get().getPipelineSurfaceDimensions(
			gfx_api::PipelineSurfaceId::SceneColor);
		if (dims.has_value())
		{
			return dims.value();
		}
		return {0, 0};
	}

	bool sceneUpscaleActive() const override
	{
		return gfx_api::context::get().getPipelineSurface(gfx_api::PipelineSurfaceId::UpscaledColor) != nullptr;
	}

	bool hdrSceneActive() const override
	{
		return gfx_api::context::get().getPipelineSurface(gfx_api::PipelineSurfaceId::TonemapColor) != nullptr;
	}

	bool smaaActive() const override
	{
		return gfx_api::context::get().getPipelineSurface(gfx_api::PipelineSurfaceId::SmaaEdges) != nullptr;
	}

	bool smaaIntermediateActive() const override
	{
		return gfx_api::context::get().getPipelineSurface(gfx_api::PipelineSurfaceId::SmaaColor) != nullptr;
	}

	gfx_api::SceneEffectSurfaces sceneEffectSurfaces() const override
	{
		// Follow allocated surfaces rather than raw config. Config is applied in
		// init3DView; before that the two disagree and post-effect passes compile
		// without attachments.
		gfx_api::SceneEffectSurfaces cfg = gfx_api::context::get().storedSceneEffectSurfaces();
		// Keep the range-ring surfaces allocated while the option is on, but drop
		// the passes from this frame's topology when there is nothing to draw:
		// idle frames then skip several scene-sized clears, the fullscreen composite,
		// and (when SSAO and fog - etc - are off) the scene prepass.
		cfg.rangeRings = cfg.rangeRings && range_rings::gatherForFrameAndHasRings();
		return cfg;
	}

	uint32_t shadowMapSize() const override
	{
		return static_cast<uint32_t>(gfx_api::context::get().getDepthPassDimensions(0));
	}

	bool debugOverlaysEnabled() const override
	{
		// SceneDebugOverlays pass is always present; record func is a no-op when toggles are off.
		return true;
	}

	bool inGameWorldFrozen() const override
	{
		// (The HUD's intelligence screen pauses the updates but still draws the world behind it)
		return gameUpdatePaused() && !hudIntelScreenIsOpen();
	}
};

gfx_api::IRenderTopologyQuery& gfx_api::getGameRenderTopologyQuery()
{
	static GameRenderTopologyQuery instance;
	return instance;
}

/// The game as its first frame will show it, from behind the loading screen that comes before it: in the game (not the
/// loading screen nor a video), its world not frozen, the range rings' passes in (as their surfaces are allocated:
/// they come and go with what is selected)
class GameAsItWillShowQuery final : public GameRenderTopologyQuery
{
public:
	bool isTitleScreenActive() const override { return false; }
	bool headlessOrSkipDrawing() const override { return false; }
	bool isLoadingScreenActive() const override { return false; }
	bool isVideoPlaybackActive() const override { return false; }
	bool inGameWorldFrozen() const override { return false; }
	gfx_api::SceneEffectSurfaces sceneEffectSurfaces() const override
	{
		return gfx_api::context::get().storedSceneEffectSurfaces();
	}
};

gfx_api::RenderTopologySnapshot gameTopologySnapshotAsItWillShow()
{
	return gfx_api::render_topology::snapshot(GameAsItWillShowQuery());
}

/// The title screen as it will show, with the Design Bay readied (behind a loading screen)
class TitleSceneTopologyQuery final : public GameRenderTopologyQuery
{
public:
	bool isTitleScreenActive() const override { return true; }
	bool isLoadingScreenActive() const override { return false; }
	bool isVideoPlaybackActive() const override { return false; }
	bool hasBackdrop() const override { return true; }
	bool titleSceneActive() const override { return menuScene_PreparedOffscreen(); }
	bool titleSceneShadows() const override { return menuScene_PreparedOffscreen() && menuScene_ShadowAtlasSize() > 0u; }
	bool titleSceneHandoff() const override { return false; }
};

gfx_api::RenderTopologySnapshot titleSceneTopologySnapshot()
{
	static const TitleSceneTopologyQuery query;
	return gfx_api::render_topology::snapshot(query);
}
