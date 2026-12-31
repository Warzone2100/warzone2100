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
/** @file topology.cpp
 * Topology snapshot construction and topology/materialize hashing.
 */

#include "topology.h"

#include "pipeline_surfaces.h"
#include "shadows.h"

#include "lib/framework/hash_combine.h"

#include <algorithm>

namespace gfx_api
{

uint64_t RenderTopologySnapshot::topologyHash() const
{
	std::size_t h = 0;
	hash_combine(h,
		static_cast<std::size_t>(screenKind),
		features,
		numShadowCascades,
		sceneMsaa ? 1u : 0u,
		swapchainMsaa ? 1u : 0u,
		static_cast<std::size_t>(sceneBlitColorLoad),
		sceneEffects.ssao ? 1u : 0u,
		sceneEffects.ssr ? 1u : 0u,
		sceneEffects.fog ? 1u : 0u,
		sceneEffects.rangeRings ? 1u : 0u,
		sceneEffects.atmosphere ? 1u : 0u,
		sceneEffects.battleHaze ? 1u : 0u,
		sceneEffects.bloom ? 1u : 0u,
		sceneEffects.contactShadows ? 1u : 0u,
		sceneEffects.menuBlur ? 1u : 0u,
		sceneEffects.menuShadowAtlasSize > 0u ? 1u : 0u,
		sceneEffects.menuDof ? 1u : 0u,
		sceneEffects.menuHaze ? 1u : 0u,
		sceneEffects.menuFloorShadow ? 1u : 0u,
		sceneEffects.menuLensFx ? 1u : 0u,
		sceneEffects.menuDetail ? 1u : 0u,
		sceneEffects.menuAccum ? 1u : 0u,
		sceneEffects.menuReflection ? 1u : 0u,
		sceneEffects.menuSmaa ? 1u : 0u,
		sceneEffects.particles ? 1u : 0u);
	return static_cast<uint64_t>(h);
}

uint64_t RenderTopologySnapshot::materializeHash() const
{
	std::size_t h = static_cast<std::size_t>(topologyHash());
	hash_combine(h,
		backendEpoch,
		drawableW,
		drawableH,
		sceneW,
		sceneH,
		shadowMapSize,
		sceneEffects.ssaoResolution.generateDivisor,
		sceneEffects.ssaoResolution.blurDivisor,
		sceneEffects.ssrResolution.generateDivisor,
		sceneEffects.ssrResolution.blurDivisor,
		sceneEffects.contactShadowsResolution.generateDivisor,
		sceneEffects.contactShadowsResolution.blurDivisor,
		sceneEffects.atmosphereDivisor,
		sceneEffects.menuShadowAtlasSize,
		sceneEffects.menuHandoffWidth,
		sceneEffects.menuHandoffHeight);
	return static_cast<uint64_t>(h);
}

namespace render_topology
{

RenderTopologySnapshot snapshot(const IRenderTopologyQuery& query)
{
	RenderTopologySnapshot snapshot;

	if (query.isLoadingScreenActive())
	{
		snapshot.screenKind = RenderScreenKind::Loading;
	}
	else if (query.isVideoPlaybackActive())
	{
		snapshot.screenKind = RenderScreenKind::Video;
	}
	else if (query.isTitleScreenActive())
	{
		snapshot.screenKind = RenderScreenKind::Title;
	}
	else
	{
		snapshot.screenKind = RenderScreenKind::InGame;
	}

	snapshot.backendEpoch = query.backendEpoch();
	snapshot.sceneMsaa = query.sceneMsaa();
	snapshot.swapchainMsaa = query.swapchainMsaa();

	if (query.shadowMode() == ShadowMode::Shadow_Mapping)
	{
		snapshot.numShadowCascades = std::min<uint32_t>(query.numDepthPasses(), WZ_MAX_SHADOW_CASCADES);
		snapshot.shadowMapSize = query.shadowMapSize();
	}

	if (query.hasBackdrop())
	{
		snapshot.features |= RenderFeatures::Backdrop;
		snapshot.sceneBlitColorLoad = AttachmentLoadOp::Load;
	}

	if (snapshot.screenKind == RenderScreenKind::Loading && query.loadingHandoff())
	{
		snapshot.features |= RenderFeatures::LoadingHandoff;
	}

	if (snapshot.screenKind == RenderScreenKind::InGame)
	{
		if (query.inGameWorldFrozen())
		{
			snapshot.features |= RenderFeatures::FrozenWorldOverlay;
		}
		snapshot.features |= RenderFeatures::GameStartFadeSlot;
		if (query.debugOverlaysEnabled())
		{
			snapshot.features |= RenderFeatures::DebugOverlays;
		}
		if (query.sceneUpscaleActive())
		{
			snapshot.features |= RenderFeatures::SceneUpscale;
		}
		if (query.hdrSceneActive())
		{
			snapshot.features |= RenderFeatures::HdrScene;
		}
		if (query.smaaActive())
		{
			snapshot.features |= RenderFeatures::Smaa;
			if (query.smaaIntermediateActive())
			{
				snapshot.features |= RenderFeatures::SmaaIntermediate;
			}
		}
	}

	if (snapshot.screenKind == RenderScreenKind::Title && query.titleSceneActive())
	{
		snapshot.features |= RenderFeatures::TitleScene3D;
		const SceneEffectSurfaces titleEffects = query.sceneEffectSurfaces();
		if (titleEffects.menuShadowAtlasSize > 0 && query.titleSceneShadows())
		{
			snapshot.features |= RenderFeatures::TitleSceneShadows;
			if (titleEffects.menuFloorShadow)
			{
				snapshot.features |= RenderFeatures::TitleSceneFloorShadow;
			}
		}
		if (titleEffects.menuLensFx && titleEffects.menuBlur)
		{
			snapshot.features |= RenderFeatures::TitleSceneLensFx;
		}
		if (titleEffects.menuDof && !snapshot.sceneMsaa)
		{
			snapshot.features |= RenderFeatures::TitleSceneDof;
		}
		if (titleEffects.menuDetail && !snapshot.sceneMsaa)
		{
			snapshot.features |= RenderFeatures::TitleSceneDetail;
			// (the haze needs the shadow atlas, and the detail pass to add it)
			if (titleEffects.menuHaze && (snapshot.features & RenderFeatures::TitleSceneShadows))
			{
				snapshot.features |= RenderFeatures::TitleSceneHaze;
			}
		}
		if (titleEffects.menuAccum && !snapshot.sceneMsaa)
		{
			snapshot.features |= RenderFeatures::TitleSceneAccum;
		}
		// (the reflection is lit with the shadow atlas, and has no multisampled variant)
		if (titleEffects.menuReflection && !snapshot.sceneMsaa && (snapshot.features & RenderFeatures::TitleSceneShadows))
		{
			snapshot.features |= RenderFeatures::TitleSceneReflection;
		}
		// (with scene MSAA, the scene is anti-aliased already)
		if (titleEffects.menuSmaa && !snapshot.sceneMsaa)
		{
			snapshot.features |= RenderFeatures::TitleSceneSmaa;
		}
		if (query.hdrSceneActive())
		{
			snapshot.features |= RenderFeatures::HdrScene;
		}
		if (query.titleSceneHandoff())
		{
			snapshot.features |= RenderFeatures::TitleSceneHandoff;
		}
	}

	const auto drawable = query.drawableDimensions();
	snapshot.drawableW = drawable.first;
	snapshot.drawableH = drawable.second;

	const auto sceneColor = query.sceneColorDimensions();
	snapshot.sceneW = sceneColor.first;
	snapshot.sceneH = sceneColor.second;

	snapshot.sceneEffects = query.sceneEffectSurfaces();
	auto deriveDownsample = [&](ScenePostEffectId effect, uint32_t feature) {
		if (snapshot.screenKind == RenderScreenKind::InGame
			&& snapshot.sceneEffects.enabled(effect)
			&& blurIsCoarser(snapshot.sceneW, snapshot.sceneH,
				snapshot.sceneEffects.blurResolution(effect)))
		{
			snapshot.features |= feature;
		}
	};
	deriveDownsample(ScenePostEffectId::Ssao, RenderFeatures::SSAODownsample);
	deriveDownsample(ScenePostEffectId::Ssr, RenderFeatures::SSRDownsample);
	if (snapshot.screenKind == RenderScreenKind::InGame
		&& snapshot.sceneEffects.contactShadows
		&& blurIsCoarser(snapshot.sceneW, snapshot.sceneH, snapshot.sceneEffects.contactShadowsResolution))
	{
		snapshot.features |= RenderFeatures::ContactShadowsDownsample;
	}

	return snapshot;
}

} // namespace render_topology

} // namespace gfx_api
