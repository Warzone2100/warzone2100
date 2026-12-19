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
/** @file topology.h
 * Frame topology snapshot, feature flags, and `IRenderTopologyQuery` facade.
 */

#pragma once

#include "attachment.h"
#include "pipeline_surfaces.h"
#include "../piedef.h"

#include <cstdint>
#include <utility>

namespace gfx_api
{

/// <summary>
/// Which frame-graph template to build (`PassGraphTopologyBlueprint::fromSnapshot`).
/// </summary>
enum class RenderScreenKind : uint8_t
{
	InGame,
	Title,
	Loading,
	Video,
};

/// <summary>
/// Optional pass/feature flags OR'd into `RenderTopologySnapshot::features`.
/// </summary>
struct RenderFeatures
{
	enum : uint32_t
	{
		/// Include a backdrop swapchain pass before main content.
		Backdrop           = 1u << 0,
		/// Reserve the in-game start fade pass slot (in-game topology only).
		GameStartFadeSlot  = 1u << 1,
		/// Include the debug overlay pass slot (in-game topology only).
		DebugOverlays      = 1u << 2,
		/// In-game world frozen: UI/backdrop-only pass graph (no 3D scene passes).
		FrozenWorldOverlay = 1u << 3,
		/// Replace the scene blit with the FSR1 upscale + sharpen pass pair.
		SceneUpscale       = 1u << 4,
		/// Insert the SMAA edge detection, blending weight and neighborhood blend passes.
		Smaa               = 1u << 5,
		/// The SMAA blend writes a scene-sized intermediate consumed by the
		/// blit or upscale chain (otherwise it writes the swapchain directly).
		SmaaIntermediate   = 1u << 6,
		/// Downsample generate AO into the blur target when blur is coarser.
		SSAODownsample     = 1u << 7,
		/// Downsample generated SSR into the blur target when blur is coarser.
		SSRDownsample      = 1u << 8,
		/// Scene color is HDR, so a tonemap pass converts it to display range.
		HdrScene           = 1u << 9,
		/// Downsample generated contact shadows into the blur target when blur is coarser.
		ContactShadowsDownsample = 1u << 10,
		/// Title screen: draw the Design Bay through the title scene passes (instead of the backdrop pass).
		TitleScene3D       = 1u << 11,
		/// Title screen: the Design Bay renders its shadow atlas first.
		TitleSceneShadows  = 1u << 12,
		/// Title screen: the Design Bay's depth of field passes (scene depth sampled after the scene): the largest blur
		/// within reach of each pixel from eighth-sized maps (how the scene's colors vary measured at half resolution
		/// first, for fewer taps where it is smooth), the out-of-focus field gathered at half resolution, then the full
		/// resolution pass, which upsamples it and gathers only where the scene is in focus or near it.
		TitleSceneDof      = 1u << 13,
		/// Title screen: the Design Bay's glossy floor (the reflection drawn at half resolution, more simply lit, and
		/// blurred before the scene).
		TitleSceneReflection = 1u << 14,
		/// Title screen: the Design Bay's anti-aliasing (SMAA on the display referred scene, before its composite).
		TitleSceneSmaa     = 1u << 15,
		/// Title screen: the Design Bay's detail pass (contact shading, from the scene depth sampled after the scene, at
		/// half resolution in a pass of its own, TitleSceneContact, which the detail pass upsamples).
		TitleSceneDetail   = 1u << 16,
		/// Title screen: the Design Bay's settled accumulation (the scene blended into a running mean while it is
		/// still: a supersampled image), before the tonemap.
		TitleSceneAccum    = 1u << 17,
		/// Title screen: the Design Bay's key light beam's haze at half resolution, in a pass of its own
		/// (TitleSceneHaze) after the scene, which the detail pass adds. With TitleSceneDetail and TitleSceneShadows.
		TitleSceneHaze     = 1u << 18,
		/// Title screen: the Design Bay's floor shadows (the key light's and the sky visibility) at half resolution, in
		/// a pass of their own before the scene (TitleSceneFloorShadow), which the background samples. With
		/// TitleSceneShadows.
		TitleSceneFloorShadow = 1u << 19,
		/// Title screen: the Design Bay's lens dirt and anamorphic streaks at a quarter of the resolution, in a pass
		/// of their own before the composite (TitleSceneLensFx), which the composite samples. With the blur chain.
		TitleSceneLensFx   = 1u << 20,
		/// Title screen: the Design Bay's frame also goes into the surface the loading screen opens with
		/// (TitleSceneHandoff), on the frame before a game loads.
		TitleSceneHandoff  = 1u << 21,
		/// Loading screen: its backdrop is the Design Bay's last frame (read from an earlier frame).
		LoadingHandoff     = 1u << 22,
	};
};

/// <summary>
/// Per-frame inputs that drive blueprint selection, materialization, and cache keys.
///
/// Collected from `IRenderTopologyQuery` via `render_topology::snapshot`. Split into
/// `topologyHash` (graph shape / MSAA / features) and `materializeHash` (adds allocated
/// sizes, effect divisors, and `backendEpoch`) so `CachedRenderGraph` can rebuild blueprint vs rematerialize passes separately. Used extents / dyn-res fraction are not hashed.
/// </summary>
struct RenderTopologySnapshot
{
	RenderScreenKind screenKind = RenderScreenKind::InGame;
	/// `RenderFeatures` bit mask.
	uint32_t features = 0;
	/// Active shadow-map passes when shadow mapping is enabled.
	uint32_t numShadowCascades = 0;
	bool sceneMsaa = false;
	bool swapchainMsaa = false;
	/// Color load op for the scene-to-swapchain blit pass (`Load` when backdrop is present).
	AttachmentLoadOp sceneBlitColorLoad = AttachmentLoadOp::Clear;
	/// Bumps when swapchain/surfaces are recreated; part of `materializeHash` only.
	uint64_t backendEpoch = 0;
	uint32_t drawableW = 0;
	uint32_t drawableH = 0;
	uint32_t sceneW = 0;
	uint32_t sceneH = 0;
	uint32_t shadowMapSize = 0;
	/// Allocated scene-effect enable flags and resolution divisors. Enable flags are part of
	/// `topologyHash`; divisors are part of `materializeHash` only.
	SceneEffectSurfaces sceneEffects;

	bool operator==(const RenderTopologySnapshot& other) const
	{
		return screenKind == other.screenKind
			&& features == other.features
			&& numShadowCascades == other.numShadowCascades
			&& sceneMsaa == other.sceneMsaa
			&& swapchainMsaa == other.swapchainMsaa
			&& sceneBlitColorLoad == other.sceneBlitColorLoad
			&& backendEpoch == other.backendEpoch
			&& drawableW == other.drawableW
			&& drawableH == other.drawableH
			&& sceneW == other.sceneW
			&& sceneH == other.sceneH
			&& shadowMapSize == other.shadowMapSize
			&& sceneEffects == other.sceneEffects;
	}

	/// Hash of screen kind, features (including effect downsample passes), cascade count, MSAA flags, scene blit load op, and effect enables.
	uint64_t topologyHash() const;
	/// `topologyHash` plus allocated dimensions, `backendEpoch`, `shadowMapSize`, and effect divisors.
	uint64_t materializeHash() const;
};

/// <summary>
/// Game-state facade used to build a `RenderTopologySnapshot` each frame.
///
/// Implemented by the active screen / game loop; keeps render_graph free of direct
/// calls into pie, loop, or loading code.
/// </summary>
class IRenderTopologyQuery
{
public:
	virtual ~IRenderTopologyQuery() = default;

	virtual bool isTitleScreenActive() const = 0;
	virtual ShadowMode shadowMode() const = 0;
	virtual bool hasBackdrop() const = 0;
	virtual bool headlessOrSkipDrawing() const = 0;
	virtual bool isLoadingScreenActive() const = 0;
	virtual bool isVideoPlaybackActive() const = 0;
	virtual uint32_t numDepthPasses() const = 0;
	virtual bool sceneMsaa() const = 0;
	virtual bool swapchainMsaa() const = 0;
	virtual uint64_t backendEpoch() const = 0;
	virtual std::pair<uint32_t, uint32_t> drawableDimensions() const = 0;
	virtual std::pair<uint32_t, uint32_t> sceneColorDimensions() const = 0;
	/// True when the backend has an upscale intermediate surface for the FSR1 pass pair.
	virtual bool sceneUpscaleActive() const = 0;
	/// True when the backend has the SMAA edge/weight surfaces for the SMAA pass chain.
	virtual bool smaaActive() const = 0;
	/// True when the backend has a scene-sized SMAA blend output surface for a
	/// following scaling pass to consume.
	virtual bool smaaIntermediateActive() const = 0;
	/// True when the backend has a tonemap target, which it allocates only for an HDR scene format.
	virtual bool hdrSceneActive() const = 0;
	/// Allocated scene-effect surfaces (not raw gameplay config).
	virtual SceneEffectSurfaces sceneEffectSurfaces() const = 0;
	virtual uint32_t shadowMapSize() const = 0;
	/// True when the in-game debug overlay pass slot should exist (persistent toggles only).
	virtual bool debugOverlaysEnabled() const = 0;
	/// True when in-game simulation/rendering is frozen but UI overlays still need to draw.
	virtual bool inGameWorldFrozen() const = 0;
	/// True when the title screen draws the Design Bay through its render-graph passes.
	virtual bool titleSceneActive() const { return false; }
	/// True when the Design Bay wants its shadow map pass.
	virtual bool titleSceneShadows() const { return false; }
	/// True when the Design Bay keeps this frame for the loading screen that follows (its surface allocated).
	virtual bool titleSceneHandoff() const { return false; }
	/// True when the loading screen shows the Design Bay's last frame (its surface still holding it).
	virtual bool loadingHandoff() const { return false; }
};

namespace render_topology
{

/// Fill a `RenderTopologySnapshot` from current game/screen state.
RenderTopologySnapshot snapshot(const IRenderTopologyQuery& query);

} // namespace render_topology

/// Global query instance used during normal gameplay frame setup.
IRenderTopologyQuery& getGameRenderTopologyQuery();

} // namespace gfx_api
