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
/** @file frame_blueprint.cpp
 * Screen-kind blueprint templates (in-game, title, loading, video) built from topology snapshots.
 */

#include "blueprint.h"
#include "scene_post_effects.h"
#include "separable_blur_prepare.h"
#include "topology.h"

#include "lib/framework/wzapp.h"

#include <array>
#include <optional>
#include <string>

namespace gfx_api
{

namespace
{

/// Returns the pass that leaves the finished bloom in BloomMip0
PassId appendBloomPasses(BlueprintBuilder& builder, PassId incomingColor)
{
	static constexpr std::array<PassId, BLOOM_LEVELS> kDownsample = {
		PassId::BloomDownsample0, PassId::BloomDownsample1, PassId::BloomDownsample2,
		PassId::BloomDownsample3, PassId::BloomDownsample4, PassId::BloomDownsample5,
	};
	static constexpr std::array<PassId, BLOOM_LEVELS - 1> kUpsample = {
		PassId::BloomUpsample0, PassId::BloomUpsample1, PassId::BloomUpsample2,
		PassId::BloomUpsample3, PassId::BloomUpsample4,
	};
	static constexpr std::array<PipelineSurfaceId, BLOOM_LEVELS> kLevel = {
		PipelineSurfaceId::BloomMip0, PipelineSurfaceId::BloomMip1, PipelineSurfaceId::BloomMip2,
		PipelineSurfaceId::BloomMip3, PipelineSurfaceId::BloomMip4, PipelineSurfaceId::BloomMip5,
	};

	PassId previous = incomingColor;
	for (uint32_t i = 0; i < BLOOM_LEVELS; ++i)
	{
		builder.beginPass(kDownsample[i], "BloomDownsample" + std::to_string(i))
			.color(kLevel[i], AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(previous, AttachmentRole::PrimaryColor);
		previous = kDownsample[i];
	}
	// Each level keeps its own downsample and gains everything below it
	for (uint32_t i = BLOOM_LEVELS - 1; i-- > 0;)
	{
		builder.beginPass(kUpsample[i], "BloomUpsample" + std::to_string(i))
			.color(kLevel[i], AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(previous, AttachmentRole::PrimaryColor);
		previous = kUpsample[i];
	}
	return previous;
}

/// Particle effects over whichever pass last wrote the scene color (SceneTransparent only exists with a post effect),
/// depth-tested against the single-sample prepass depth
PassId appendParticlePasses(BlueprintBuilder& builder, PipelineSurfaceId incomingColorSurface)
{
	builder.beginPass(PassId::ParticleFullRes, "ParticleFullRes")
		.color(incomingColorSurface, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
		.depth(PipelineSurfaceId::ScenePrepassDepth, AttachmentLoadOp::Load, AttachmentStoreOp::Invalidate)
		.viewport(ViewportRule::SceneColorTarget);
	return PassId::ParticleFullRes;
}

struct SceneReferredPasses
{
	PassId color;                ///< the new incoming color pass
	std::optional<PassId> bloom; ///< the pass leaving the bloom for the tonemap to add, if bloom is on
};

/// Adds the passes on the scene-referred color, between the transparents (and post effects) and the tonemap.
/// `particlesOnto` is the surface the particles are drawn onto, or none where there are none to draw (the title scene).
SceneReferredPasses appendSceneReferredPasses(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot,
	PassId incomingColor, std::optional<PipelineSurfaceId> particlesOnto)
{
	SceneReferredPasses result {incomingColor, std::nullopt};
	// Particles first, so bright particles bloom too
	if (snapshot.sceneEffects.particles && particlesOnto.has_value())
	{
		result.color = appendParticlePasses(builder, particlesOnto.value());
	}
	if (snapshot.sceneEffects.bloom && (snapshot.features & RenderFeatures::HdrScene))
	{
		result.bloom = appendBloomPasses(builder, result.color);
	}
	return result;
}

void emitContactShadowPreparePasses(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot)
{
	const ClearValue unoccluded = ClearValue::colorClear(1.f, 1.f, 1.f, 1.f);
	builder.beginPass(PassId::ContactShadowGenerate, "ContactShadowGenerate")
		.color(PipelineSurfaceId::ContactShadowRaw, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, unoccluded)
		.viewport(ViewportRule::ColorTarget)
		.readFrom(PassId::ScenePrepass, AttachmentRole::Depth)
		.readFrom(PassId::ScenePrepass, AttachmentRole::Color, 0);
	emitSeparableBlurPasses(builder, snapshot, {
		PassId::ContactShadowGenerate, PassId::ContactShadowDownsample,
		PassId::ContactShadowBlurH, PassId::ContactShadowBlurV,
		PipelineSurfaceId::ContactShadowRaw, PipelineSurfaceId::ContactShadowBlurH,
		PipelineSurfaceId::ContactShadowBlurred,
		"ContactShadowDownsample", "ContactShadowBlurH", "ContactShadowBlurV",
		unoccluded, RenderFeatures::ContactShadowsDownsample,
	});
}

void appendPresentation(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot, PassId incomingColor)
{
	const bool smaaActive = (snapshot.features & RenderFeatures::Smaa) != 0;
	const bool smaaIntermediate = (snapshot.features & RenderFeatures::SmaaIntermediate) != 0;
	if (smaaActive)
	{
		// SMAA: edge detection and blending weights at scene resolution, then
		// the neighborhood blend either into a scene-sized intermediate for a
		// following scaling pass or straight into the swapchain
		builder.beginPass(PassId::SmaaEdges, std::string("SmaaEdges"));
		builder.color(PipelineSurfaceId::SmaaEdges, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor);

		builder.beginPass(PassId::SmaaWeights, std::string("SmaaWeights"));
		builder.color(PipelineSurfaceId::SmaaWeights, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(PassId::SmaaEdges, AttachmentRole::PrimaryColor);

		builder.beginPass(PassId::SmaaBlend, std::string("SmaaBlend"));
		if (smaaIntermediate)
		{
			builder.color(PipelineSurfaceId::SmaaColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
				.viewport(ViewportRule::SceneColorTarget);
		}
		else if (snapshot.swapchainMsaa)
		{
			builder.color(PipelineSurfaceId::SwapchainMSAAColor, snapshot.sceneBlitColorLoad, AttachmentStoreOp::DontCare)
				.resolve(PipelineSurfaceId::SwapchainColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
				.depth(PipelineSurfaceId::SwapchainDepth, AttachmentLoadOp::Load, AttachmentStoreOp::DontCare)
				.viewport(ViewportRule::Drawable);
		}
		else
		{
			builder.color(PipelineSurfaceId::SwapchainColor, snapshot.sceneBlitColorLoad, AttachmentStoreOp::Store)
				.depth(PipelineSurfaceId::SwapchainDepth, AttachmentLoadOp::Load, AttachmentStoreOp::DontCare)
				.viewport(ViewportRule::Drawable);
		}
		builder.readFrom(incomingColor, AttachmentRole::PrimaryColor)
			.readFrom(PassId::SmaaWeights, AttachmentRole::PrimaryColor);
	}

	// the blit or upscale chain consumes the anti-aliased intermediate when present,
	// otherwise the last apply output (or raw) scene color
	const PassId sceneOutputSource = smaaIntermediate ? PassId::SmaaBlend : incomingColor;

	if (snapshot.features & RenderFeatures::SceneUpscale)
	{
		// FSR1: edge adaptive upscale into a drawable-sized intermediate,
		// then sharpen from the intermediate into the swapchain
		builder.beginPass(PassId::SceneUpscaleEASU, std::string("SceneUpscaleEASU"));
		builder.color(PipelineSurfaceId::UpscaledColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::Drawable)
			.readFrom(sceneOutputSource, AttachmentRole::PrimaryColor);

		builder.beginPass(PassId::SceneUpscaleRCAS, std::string("SceneUpscaleRCAS"));
		if (snapshot.swapchainMsaa)
		{
			builder.color(PipelineSurfaceId::SwapchainMSAAColor, snapshot.sceneBlitColorLoad, AttachmentStoreOp::DontCare)
				.resolve(PipelineSurfaceId::SwapchainColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store);
		}
		else
		{
			builder.color(PipelineSurfaceId::SwapchainColor, snapshot.sceneBlitColorLoad, AttachmentStoreOp::Store);
		}
		builder.depth(PipelineSurfaceId::SwapchainDepth, AttachmentLoadOp::Load, AttachmentStoreOp::DontCare)
			.viewport(ViewportRule::Drawable)
			.readFrom(PassId::SceneUpscaleEASU, AttachmentRole::PrimaryColor);
	}
	else if (!smaaActive || smaaIntermediate)
	{
		builder.beginPass(PassId::SceneBlit, std::string("SceneBlit"));
		if (snapshot.swapchainMsaa)
		{
			builder.color(PipelineSurfaceId::SwapchainMSAAColor, snapshot.sceneBlitColorLoad, AttachmentStoreOp::DontCare)
				.resolve(PipelineSurfaceId::SwapchainColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store);
		}
		else
		{
			builder.color(PipelineSurfaceId::SwapchainColor, snapshot.sceneBlitColorLoad, AttachmentStoreOp::Store);
		}
		builder.depth(PipelineSurfaceId::SwapchainDepth, AttachmentLoadOp::Load, AttachmentStoreOp::DontCare)
			.viewport(ViewportRule::Drawable)
			.readFrom(sceneOutputSource, AttachmentRole::PrimaryColor);
	}
}

PassGraphTopologyBlueprint buildInGameBlueprint(const RenderTopologySnapshot& snapshot)
{
	ASSERT(snapshot.screenKind == RenderScreenKind::InGame, "buildInGameBlueprint: wrong screen kind");

	if (snapshot.features & RenderFeatures::FrozenWorldOverlay)
	{
		BlueprintBuilder builder;

		if (snapshot.features & RenderFeatures::Backdrop)
		{
			addSwapchainPassToBuilder(builder, PassId::Backdrop, "Backdrop", snapshot.swapchainMsaa,
				AttachmentLoadOp::Clear, AttachmentLoadOp::Clear);
		}

		addSwapchainPassToBuilder(builder, PassId::InGameUI, "InGameUI", snapshot.swapchainMsaa,
			AttachmentLoadOp::Load, AttachmentLoadOp::Clear);

		return builder.build();
	}

	BlueprintBuilder builder;

	if (snapshot.features & RenderFeatures::Backdrop)
	{
		addSwapchainPassToBuilder(builder, PassId::Backdrop, "Backdrop", snapshot.swapchainMsaa,
			AttachmentLoadOp::Clear, AttachmentLoadOp::Clear);
	}

	for (uint32_t i = 0; i < snapshot.numShadowCascades; ++i)
	{
		builder.beginPass(shadowCascadePassId(i), "ShadowCascade" + std::to_string(i))
			.depth(PipelineSurfaceId::ShadowMap, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, i)
			.viewport(ViewportRule::DepthCascade, i);
	}

	const PrepassNeed scenePrepassNeeds = prepassNeeds(snapshot);
	if (scenePrepassNeeds != PrepassNeed::None)
	{
		builder.beginPass(PassId::ScenePrepass, "ScenePrepass");
		if (hasFlag(scenePrepassNeeds, PrepassNeed::Normals))
		{
			// When Normals is off the pass runs depth-only (record follows the attachment count, see recordScenePrepass)
			// and skips the normals rasterization entirely.
			builder.color(PipelineSurfaceId::ScenePrepassNormals, AttachmentLoadOp::Clear, AttachmentStoreOp::Store);
		}
		builder.depth(PipelineSurfaceId::ScenePrepassDepth, AttachmentLoadOp::Clear, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget);
	}

	if (snapshot.sceneEffects.contactShadows)
	{
		emitContactShadowPreparePasses(builder, snapshot);
	}

	addScenePassToBuilder(builder, PassId::ScenePass, snapshot.sceneMsaa, snapshot.numShadowCascades,
		snapshot.sceneEffects.contactShadows);

	PassId incomingColor = PassId::ScenePass;
	PipelineSurfaceId incomingColorSurface = PipelineSurfaceId::SceneColor;
	for (const ScenePostEffectDesc& effect : kScenePostEffects)
	{
		if (!effectEnabled(snapshot, effect.id))
		{
			continue;
		}
		if (effect.emitPreparePasses)
		{
			effect.emitPreparePasses(builder, snapshot, incomingColor);
		}
		if (effect.applyPass != PassId::Count)
		{
			emitApplyPass(builder, effect, incomingColor);
			incomingColor = effect.applyPass;
			incomingColorSurface = effect.applyOutput;
		}
	}

	// The transparents only need their own pass when a post-effect sits between them and the opaque scene.
	// With every effect off, we instead fuse them back into ScenePass (see recordScenePass): no prepass, no extra pass roundtrip,
	// and scene MSAA covers the transparents again.
	if (anyScenePostEffectEnabled(snapshot))
	{
		addSceneTransparentPassToBuilder(builder, incomingColorSurface, snapshot.numShadowCascades);
		incomingColor = PassId::SceneTransparent;
	}

	const SceneReferredPasses sceneReferred = appendSceneReferredPasses(builder, snapshot, incomingColor, incomingColorSurface);
	incomingColor = sceneReferred.color;

	// Everything above is scene referred, and the tonemap brings it to display range before presentation
	if (snapshot.features & RenderFeatures::HdrScene)
	{
		builder.beginPass(PassId::SceneTonemap, "SceneTonemap")
			.color(PipelineSurfaceId::TonemapColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor);
		if (sceneReferred.bloom.has_value())
		{
			builder.readFrom(sceneReferred.bloom.value(), AttachmentRole::PrimaryColor);
		}
		incomingColor = PassId::SceneTonemap;
	}

	appendPresentation(builder, snapshot, incomingColor);

	addSwapchainPassToBuilder(builder, PassId::TargettingEffects, "TargettingEffects", snapshot.swapchainMsaa,
		AttachmentLoadOp::Load, AttachmentLoadOp::Clear);
	addSwapchainPassToBuilder(builder, PassId::SceneOverlays, "3DSceneOverlays", snapshot.swapchainMsaa,
		AttachmentLoadOp::Load);
	if (snapshot.features & RenderFeatures::DebugOverlays)
	{
		addSwapchainPassToBuilder(builder, PassId::SceneDebugOverlays, "3DSceneDebugOverlays", snapshot.swapchainMsaa,
			AttachmentLoadOp::Load);
	}

	if (snapshot.features & RenderFeatures::GameStartFadeSlot)
	{
		addSwapchainPassToBuilder(builder, PassId::GameStartFade, "GameStartFade", snapshot.swapchainMsaa,
			AttachmentLoadOp::Load);
	}

	addSwapchainPassToBuilder(builder, PassId::InGameUI, "InGameUI", snapshot.swapchainMsaa,
		AttachmentLoadOp::Load, AttachmentLoadOp::Clear);

	return builder.build();
}

/// The Design Bay (src/titleui/menuscene): shadow atlas, scene, (depth of field), (bloom + tonemap), blur chain, composite, then the title UI
PassGraphTopologyBlueprint buildTitleSceneBlueprint(const RenderTopologySnapshot& snapshot)
{
	BlueprintBuilder builder;

	const bool shadows = (snapshot.features & RenderFeatures::TitleSceneShadows) != 0;
	if (shadows)
	{
		// The key light's map, cleared and drawn whole each frame, then the sky-visibility maps: loaded, the studio keeps
		// what they hold across frames and redraws (and clears) only the stale ones
		builder.beginPass(PassId::TitleSceneShadow, "TitleSceneShadow")
			.depth(PipelineSurfaceId::MenuShadowAtlas, AttachmentLoadOp::Clear, AttachmentStoreOp::Store)
			.viewport(ViewportRule::DepthTarget);
		builder.beginPass(PassId::TitleSceneShadowDome, "TitleSceneShadowDome")
			.depth(PipelineSurfaceId::MenuShadowDome, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::DepthTarget);
	}
	// (what reads the atlas reads both its targets)
	auto readShadows = [&]() {
		builder.readFrom(PassId::TitleSceneShadow, AttachmentRole::Depth);
		builder.readFrom(PassId::TitleSceneShadowDome, AttachmentRole::Depth);
	};

	const bool dof = (snapshot.features & RenderFeatures::TitleSceneDof) != 0 && !snapshot.sceneMsaa;
	const bool detail = (snapshot.features & RenderFeatures::TitleSceneDetail) != 0 && !snapshot.sceneMsaa;
	const bool reflection = shadows && (snapshot.features & RenderFeatures::TitleSceneReflection) != 0 && !snapshot.sceneMsaa;
	// The floor's shadows (the key light's and the sky visibility) at half resolution: the background samples them.
	// Loaded: on a frame the scene skips, the pass keeps its last output
	const bool floorShadow = shadows && (snapshot.features & RenderFeatures::TitleSceneFloorShadow) != 0;
	if (floorShadow)
	{
		builder.beginPass(PassId::TitleSceneFloorShadow, "TitleSceneFloorShadow")
			.color(PipelineSurfaceId::MenuFloorShadowColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget);
		readShadows();
	}
	if (reflection)
	{
		// The glossy floor: the mirrored scene at half resolution in targets of its own, then blurred to a quarter.
		// The floor samples both, sharper where the reflected surface is near it
		builder.beginPass(PassId::TitleSceneReflection, "TitleSceneReflection")
			.color(PipelineSurfaceId::MenuReflection, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, ClearValue::colorClear(0.f, 0.f, 0.f, 0.f))
			.depth(PipelineSurfaceId::MenuReflectionDepth, AttachmentLoadOp::Clear, AttachmentStoreOp::Invalidate)
			.viewport(ViewportRule::ColorTarget);
		readShadows();
		builder.beginPass(PassId::TitleSceneReflectionBlur, "TitleSceneReflectionBlur")
			.color(PipelineSurfaceId::MenuReflectionBlur, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(PassId::TitleSceneReflection, AttachmentRole::PrimaryColor);
	}
	builder.beginPass(PassId::TitleScene, "TitleScene");
	if (snapshot.sceneMsaa)
	{
		builder.color(PipelineSurfaceId::SceneMSAAColor, AttachmentLoadOp::Clear, AttachmentStoreOp::DontCare)
			.resolve(PipelineSurfaceId::SceneColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store);
	}
	else
	{
		// Loaded, so a frame the scene skips (a throttled, settled background) keeps the last one
		builder.color(PipelineSurfaceId::SceneColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store);
	}
	// Sampled by the detail pass and the depth of field (which keep their last output on a frame the scene skips)
	const PipelineSurfaceId sceneDepth = (dof || detail) ? PipelineSurfaceId::MenuSceneDepth : PipelineSurfaceId::SceneDepth;
	const AttachmentStoreOp sceneDepthStore = (dof || detail) ? AttachmentStoreOp::Store : AttachmentStoreOp::Invalidate;
	builder.depth(sceneDepth, AttachmentLoadOp::Clear, sceneDepthStore);
	builder.viewport(ViewportRule::SceneColorTarget);
	if (shadows)
	{
		readShadows();
	}
	if (floorShadow)
	{
		builder.readFrom(PassId::TitleSceneFloorShadow, AttachmentRole::PrimaryColor);
	}
	if (reflection)
	{
		builder.readFrom(PassId::TitleSceneReflection, AttachmentRole::PrimaryColor);
		builder.readFrom(PassId::TitleSceneReflectionBlur, AttachmentRole::PrimaryColor);
	}
	// What the scene's color and depth are read from
	const PassId scenePass = PassId::TitleScene;

	PassId incomingColor = scenePass;
	// The key light beam's haze at half resolution, from the scene's depth (the detail pass adds it)
	const bool haze = detail && shadows && (snapshot.features & RenderFeatures::TitleSceneHaze) != 0;
	// The contact shading at half resolution, from the scene's depth (the detail pass upsamples it): in the haze's
	// pass when there is one (its alpha). Loaded: on a frame the scene skips, the pass keeps its last output
	if (detail && !haze)
	{
		builder.beginPass(PassId::TitleSceneContact, "TitleSceneContact")
			.color(PipelineSurfaceId::MenuContactShade, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(scenePass, AttachmentRole::Depth);
	}
	if (haze)
	{
		builder.beginPass(PassId::TitleSceneHaze, "TitleSceneHaze")
			.color(PipelineSurfaceId::MenuHazeColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(scenePass, AttachmentRole::Depth);
		readShadows();
	}
	if (detail)
	{
		// Contact shading from the scene's depth. Loaded: on a frame the scene skips (a throttled, settled
		// background) the pass keeps its last output
		builder.beginPass(PassId::TitleSceneDetail, "TitleSceneDetail")
			.color(PipelineSurfaceId::MenuDetailColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(scenePass, AttachmentRole::PrimaryColor)
			.readFrom(scenePass, AttachmentRole::Depth);
		if (haze)
		{
			builder.readFrom(PassId::TitleSceneHaze, AttachmentRole::PrimaryColor);
		}
		else
		{
			builder.readFrom(PassId::TitleSceneContact, AttachmentRole::PrimaryColor);
		}
		incomingColor = PassId::TitleSceneDetail;
	}
	if (dof)
	{
		// The largest blur in each 8x8 block of the scene, then within reach of each: both gathers go only as far as
		// it. And how much the colors vary, for the shortcut where the scene is smooth: measured in each 2x2 pixels
		// first, where neighboring pixels read neighboring texels
		builder.beginPass(PassId::TitleSceneDofVariation, "TitleSceneDofVariation")
			.color(PipelineSurfaceId::MenuDofVariation, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor);
		builder.beginPass(PassId::TitleSceneDofTiles, "TitleSceneDofTiles")
			.color(PipelineSurfaceId::MenuDofTiles, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(scenePass, AttachmentRole::Depth)
			.readFrom(PassId::TitleSceneDofVariation, AttachmentRole::PrimaryColor);
		builder.beginPass(PassId::TitleSceneDofReach, "TitleSceneDofReach")
			.color(PipelineSurfaceId::MenuDofReach, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(PassId::TitleSceneDofTiles, AttachmentRole::PrimaryColor);
		// The out-of-focus field gathered at half resolution (a quarter of the pixels). The full resolution pass
		// upsamples it, and gathers only where the scene is in focus or near it.
		builder.beginPass(PassId::TitleSceneDofHalf, "TitleSceneDofHalf")
			.color(PipelineSurfaceId::MenuDofHalfColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor)
			.readFrom(scenePass, AttachmentRole::Depth)
			.readFrom(PassId::TitleSceneDofReach, AttachmentRole::PrimaryColor);
		// Loaded: on a frame the scene skips (a throttled, settled background) the pass keeps its last output
		builder.beginPass(PassId::TitleSceneDof, "TitleSceneDof")
			.color(PipelineSurfaceId::MenuDofColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor)
			.readFrom(scenePass, AttachmentRole::Depth)
			.readFrom(PassId::TitleSceneDofHalf, AttachmentRole::PrimaryColor)
			.readFrom(PassId::TitleSceneDofReach, AttachmentRole::PrimaryColor);
		incomingColor = PassId::TitleSceneDof;
	}
	if ((snapshot.features & RenderFeatures::TitleSceneAccum) != 0 && !snapshot.sceneMsaa)
	{
		// The settled accumulation: blends each frame into a running mean while the scene is still (a copy while it
		// moves). Loaded: the mean is built over frames, and kept on a frame the scene skips
		builder.beginPass(PassId::TitleSceneAccum, "TitleSceneAccum")
			.color(PipelineSurfaceId::MenuAccumColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor);
		incomingColor = PassId::TitleSceneAccum;
	}

	if (snapshot.features & RenderFeatures::HdrScene)
	{
		const SceneReferredPasses sceneReferred = appendSceneReferredPasses(builder, snapshot, incomingColor, std::nullopt);
		builder.beginPass(PassId::SceneTonemap, "SceneTonemap")
			.color(PipelineSurfaceId::TonemapColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(sceneReferred.color, AttachmentRole::PrimaryColor);
		if (sceneReferred.bloom.has_value())
		{
			builder.readFrom(sceneReferred.bloom.value(), AttachmentRole::PrimaryColor);
		}
		incomingColor = PassId::SceneTonemap;
	}

	// Anti-aliasing (SMAA) on the display referred scene: the frosted glass and the composite read its output
	if ((snapshot.features & RenderFeatures::TitleSceneSmaa) != 0 && !snapshot.sceneMsaa)
	{
		builder.beginPass(PassId::TitleSceneSmaaEdges, "TitleSceneSmaaEdges")
			.color(PipelineSurfaceId::MenuSmaaEdges, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor);
		builder.beginPass(PassId::TitleSceneSmaaWeights, "TitleSceneSmaaWeights")
			.color(PipelineSurfaceId::MenuSmaaWeights, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(PassId::TitleSceneSmaaEdges, AttachmentRole::PrimaryColor);
		builder.beginPass(PassId::TitleSceneSmaaBlend, "TitleSceneSmaaBlend")
			.color(PipelineSurfaceId::MenuSmaaColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::SceneColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor)
			.readFrom(PassId::TitleSceneSmaaWeights, AttachmentRole::PrimaryColor);
		incomingColor = PassId::TitleSceneSmaaBlend;
	}

	// The blur chain reads the display referred scene, so frosted glass shows what is on screen
	std::optional<PassId> blurOutput;
	std::optional<PassId> glowSource;
	if (snapshot.sceneEffects.menuBlur)
	{
		// In two steps: the scene straight to its 1/8 level, then the 1/16
		builder.beginPass(PassId::TitleSceneBlur8, "TitleSceneBlur8")
			.color(PipelineSurfaceId::MenuBlur8, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(incomingColor, AttachmentRole::PrimaryColor);
		builder.beginPass(PassId::TitleSceneBlur16, "TitleSceneBlur16")
			.color(PipelineSurfaceId::MenuBlur16, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(PassId::TitleSceneBlur8, AttachmentRole::PrimaryColor);
		blurOutput = PassId::TitleSceneBlur16;
		// The composite's lens dirt lights up with the 1/8 level
		glowSource = PassId::TitleSceneBlur8;
	}

	// The lens dirt and the anamorphic streaks at a quarter of the resolution, from the glow level (both smooth): the
	// composite samples them. Every frame (a sixteenth of the pixels)
	const bool lensFx = glowSource.has_value() && (snapshot.features & RenderFeatures::TitleSceneLensFx) != 0;
	if (lensFx)
	{
		builder.beginPass(PassId::TitleSceneLensFx, "TitleSceneLensFx")
			.color(PipelineSurfaceId::MenuLensFx, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget)
			.readFrom(glowSource.value(), AttachmentRole::PrimaryColor);
	}

	// What the composite reads: the scene, then the glow level and the lens effects when the frame has them
	auto readCompositeInputs = [&]() {
		builder.readFrom(incomingColor, AttachmentRole::PrimaryColor);
		if (glowSource.has_value())
		{
			builder.readFrom(glowSource.value(), AttachmentRole::PrimaryColor);
		}
		if (lensFx)
		{
			builder.readFrom(PassId::TitleSceneLensFx, AttachmentRole::PrimaryColor);
		}
	};

	// On the frame before a game loads, the composite also into the surface the loading screen opens with (without the
	// title UI, which goes as the loading bar comes)
	if (snapshot.features & RenderFeatures::TitleSceneHandoff)
	{
		builder.beginPass(PassId::TitleSceneHandoff, "TitleSceneHandoff")
			.color(PipelineSurfaceId::MenuHandoff, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
			.viewport(ViewportRule::ColorTarget);
		readCompositeInputs();
	}

	addSwapchainPassToBuilder(builder, PassId::TitleSceneComposite, "TitleSceneComposite", snapshot.swapchainMsaa,
		AttachmentLoadOp::Clear, AttachmentLoadOp::Clear);
	readCompositeInputs();

	addSwapchainPassToBuilder(builder, PassId::TitleUI, "TitleUI", snapshot.swapchainMsaa, AttachmentLoadOp::Load);
	if (blurOutput.has_value())
	{
		builder.readFrom(blurOutput.value(), AttachmentRole::PrimaryColor);
	}

	return builder.build();
}

PassGraphTopologyBlueprint buildTitleBlueprint(const RenderTopologySnapshot& snapshot)
{
	ASSERT(snapshot.screenKind == RenderScreenKind::Title, "buildTitleBlueprint: wrong screen kind");

	if (snapshot.features & RenderFeatures::TitleScene3D)
	{
		return buildTitleSceneBlueprint(snapshot);
	}

	BlueprintBuilder builder;

	if (snapshot.features & RenderFeatures::Backdrop)
	{
		addSwapchainPassToBuilder(builder, PassId::Backdrop, "Backdrop", snapshot.swapchainMsaa,
			AttachmentLoadOp::Clear, AttachmentLoadOp::Clear);
	}

	const AttachmentLoadOp titleColorLoad = (snapshot.features & RenderFeatures::Backdrop)
		? AttachmentLoadOp::Load
		: AttachmentLoadOp::Clear;
	addSwapchainPassToBuilder(builder, PassId::TitleUI, "TitleUI", snapshot.swapchainMsaa, titleColorLoad);

	return builder.build();
}

PassGraphTopologyBlueprint buildLoadingBlueprint(const RenderTopologySnapshot& snapshot)
{
	ASSERT(snapshot.screenKind == RenderScreenKind::Loading, "buildLoadingBlueprint: wrong screen kind");

	BlueprintBuilder builder;

	// The backdrop: the Design Bay's last frame when the title handed it over, else the classic image
	const bool handoff = (snapshot.features & RenderFeatures::LoadingHandoff) != 0;
	const bool backdrop = handoff || (snapshot.features & RenderFeatures::Backdrop) != 0;
	if (backdrop)
	{
		addSwapchainPassToBuilder(builder, PassId::LoadingBackdrop, "LoadingBackdrop", snapshot.swapchainMsaa,
			AttachmentLoadOp::Clear, AttachmentLoadOp::Clear);
		if (handoff)
		{
			builder.readEarlierFrame(PipelineSurfaceId::MenuHandoff);
		}
	}

	const AttachmentLoadOp loadingColorLoad = backdrop
		? AttachmentLoadOp::Load
		: AttachmentLoadOp::Clear;
	addSwapchainPassToBuilder(builder, PassId::LoadingScreen, "LoadingScreen", snapshot.swapchainMsaa,
		loadingColorLoad);

	return builder.build();
}

PassGraphTopologyBlueprint buildVideoBlueprint(const RenderTopologySnapshot& snapshot)
{
	ASSERT(snapshot.screenKind == RenderScreenKind::Video, "buildVideoBlueprint: wrong screen kind");

	BlueprintBuilder builder;
	// Video mode stops the backdrop pass (see loop_SetVideoPlaybackMode); always clear swapchain.
	addSwapchainPassToBuilder(builder, PassId::VideoPlayback, "VideoPlayback", snapshot.swapchainMsaa,
		AttachmentLoadOp::Clear);

	return builder.build();
}

} // anonymous namespace

PassGraphTopologyBlueprint PassGraphTopologyBlueprint::fromSnapshot(const RenderTopologySnapshot& snapshot)
{
	switch (snapshot.screenKind)
	{
	case RenderScreenKind::InGame:
		return buildInGameBlueprint(snapshot);
	case RenderScreenKind::Title:
		return buildTitleBlueprint(snapshot);
	case RenderScreenKind::Loading:
		return buildLoadingBlueprint(snapshot);
	case RenderScreenKind::Video:
		return buildVideoBlueprint(snapshot);
	}
	return {};
}

} // namespace gfx_api
