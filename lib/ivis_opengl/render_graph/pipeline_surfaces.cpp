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
/** @file pipeline_surfaces.cpp
 * Catalog table, resolvePipelineSurfaces, PipelineSurfaceStore ensure engine, and sync helpers.
 */

#include "pipeline_surfaces.h"

#include "gfx_api.h"

#include "lib/framework/wzapp.h"

namespace gfx_api
{
namespace
{

constexpr PipelineSurfaceCatalogEntry makeCatalogEntry(
	PipelineSurfaceUsage usage,
	SurfaceExtentPolicy extentPolicy,
	SurfaceSamplePolicy samplePolicy,
	SurfaceFormatClass formatClass,
	SurfaceGpuUsage gpuUsage,
	SurfaceArrayLayerPolicy arrayLayerPolicy,
	SurfaceEnablePolicy enablePolicy,
	SurfaceProvisionMode provisionMode,
	SurfaceStorageKind storageKind,
	SurfaceLifetimePolicy lifetimePolicy,
	PipelineSurfaceId formatCompanion = PipelineSurfaceId::Count,
	BlurResolutionStage blurResolutionStage = BlurResolutionStage::None,
	ScenePostEffectId sceneEffect = ScenePostEffectId::Count,
	BlurOwnerId blurOwner = BlurOwnerId::None,
	uint32_t extentDivisor = 1)
{
	PipelineSurfaceCatalogEntry entry;
	entry.usage = usage;
	entry.extentPolicy = extentPolicy;
	entry.samplePolicy = samplePolicy;
	entry.formatClass = formatClass;
	entry.gpuUsage = gpuUsage;
	entry.arrayLayerPolicy = arrayLayerPolicy;
	entry.enablePolicy = enablePolicy;
	entry.provisionMode = provisionMode;
	entry.storageKind = storageKind;
	entry.lifetimePolicy = lifetimePolicy;
	entry.formatCompanion = formatCompanion;
	entry.blurResolutionStage = blurResolutionStage;
	entry.sceneEffect = sceneEffect;
	entry.blurOwner = blurOwner;
	entry.extentDivisor = extentDivisor;
	return entry;
}

// Unused for now: no catalog entry declares a history policy on this branch.
// The future temporal-reprojection blueprints (volumetric fog, TAA) will
// declare their ping-pong rows through this helper.
[[maybe_unused]] constexpr PipelineSurfaceCatalogEntry withHistory(PipelineSurfaceCatalogEntry entry,
	SurfaceHistoryPolicy policy, PipelineSurfaceId partner)
{
	entry.historyPolicy = policy;
	entry.historyPartner = partner;
	return entry;
}

constexpr PipelineSurfaceCatalogEntry makeBloomLevelEntry(uint32_t divisor)
{
	return makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::BloomActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		divisor);
}

constexpr PipelineSurfaceCatalogEntry makeMenuReflectionEntry(uint32_t divisor)
{
	return makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuReflectionActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		divisor);
}

constexpr PipelineSurfaceCatalogEntry makeMenuBlurLevelEntry(uint32_t divisor)
{
	return makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DisplayColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuBlurActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		divisor);
}

constexpr PipelineSurfaceCatalogTable PIPELINE_SURFACE_CATALOG = {{
	// SceneColor
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::Always,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// SceneMSAAColor
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorMSAA,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::SceneMsaa,
		SurfaceFormatClass::MatchCompanion,
		SurfaceGpuUsage::ColorAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SceneMsaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::MsaaColorAttachment,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::SceneColor),
	// SceneDepth
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthStencil,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::SceneMsaa,
		SurfaceFormatClass::DepthStencil,
		SurfaceGpuUsage::DepthStencilAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::Always,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::DepthStencilAttachment,
		SurfaceLifetimePolicy::SwapchainBound),
	// UpscaledColor
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchDrawable,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DisplayColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::FsrUpscaleActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// SmaaEdges
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRG8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SmaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// SmaaWeights holds four independent blend weights, so it must not follow a
	// scene color format with reduced alpha precision
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SmaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// SmaaColor
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DisplayColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SmaaIntermediateActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// ScenePrepassDepth - 1x sampleable depth for SSAO and deferred fog
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthOnly,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthSampled,
		SurfaceGpuUsage::DepthStencilAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePrepassActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledDepth2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// ScenePrepassNormals - view-space normals (RGB) + SSAO application weight (A).
	// Water writes A = 0: SSAO skips lakes; SSR treats (1-A) as the reflector mask.
	// A later effect that needs both AO-on-water and an SSR mask should add a
	// dedicated channel or surface, not pack more into RGB.
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePrepassNormalsActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// ContactShadowRaw - generate / shared-size blur V (R8, 1 = lit)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ContactShadows,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Generate,
		ScenePostEffectId::Count,
		BlurOwnerId::ContactShadows),
	// ContactShadowBlurH - horizontal-blur ping-pong at blur resolution
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ContactShadows,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Blur,
		ScenePostEffectId::Count,
		BlurOwnerId::ContactShadows),
	// ContactShadowBlurred - blur-res dest when blur is coarser than generate
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SeparateBlurBuffers,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Blur,
		ScenePostEffectId::Count,
		BlurOwnerId::ContactShadows),
	// SSAORaw - generate output / final blurred AO
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Generate,
		ScenePostEffectId::Ssao,
		BlurOwnerId::Ssao),
	// SSAOBlurH - horizontal-blur ping-pong at blur resolution
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Blur,
		ScenePostEffectId::Ssao,
		BlurOwnerId::Ssao),
	// SSAOBlurred - blur-res dest when blur is coarser than generate
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SeparateBlurBuffers,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Blur,
		ScenePostEffectId::Ssao,
		BlurOwnerId::Ssao),
	// SsrRaw - generate output / final blurred SSR when generate and blur share a size.
	// Premultiplied (rgb * confidence, confidence). Alpha is a classifier, so this
	// must not follow caps.sceneColorFormat (2-bit or missing A).
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Generate,
		ScenePostEffectId::Ssr,
		BlurOwnerId::Ssr),
	// SsrBlurH - horizontal-blur ping-pong at blur resolution (same premul contract)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Blur,
		ScenePostEffectId::Ssr,
		BlurOwnerId::Ssr),
	// SsrBlurred - blur-res destination when blur is coarser than generate (same premul contract)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SeparateBlurBuffers,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::Blur,
		ScenePostEffectId::Ssr,
		BlurOwnerId::Ssr),
	// SceneComposedColor - lit scene with SSAO, SSR and distance fog applied
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SceneComposeActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// RangeRingSdf - packed per-type union field (RGB)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::RangeRings),
	// RangeRingSdfDepth - cone Z-test scratch (not sampled)
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthOnly,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthStencil,
		SurfaceGpuUsage::DepthStencilAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::DepthStencilAttachment,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::RangeRings),
	// RangeRingColor - lit scene with range-ring overlay
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::RangeRings),
	// SmokeSlices - thickness of smoke in four depth slices
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneAtmosphere,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::HalfFloatRGBA,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Atmosphere),
	// SmokeTint - lit color of smoke, weighted by its thickness
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneAtmosphere,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::HalfFloatRGBA,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Atmosphere,
		BlurOwnerId::None,
		2u),
	// HazeLight - point lights on the haze
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::HazeLight,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::HalfFloatRGBA,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Atmosphere),
	// AtmosphereColor - premultiplied smoke and haze
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneAtmosphere,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColorWithAlpha,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::ScenePostEffect,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Atmosphere),
	// BloomMip0 - 1/2 of the scene
	makeBloomLevelEntry(2u),
	// BloomMip1 - 1/4 of the scene
	makeBloomLevelEntry(4u),
	// BloomMip2 - 1/8 of the scene
	makeBloomLevelEntry(8u),
	// BloomMip3 - 1/16 of the scene
	makeBloomLevelEntry(16u),
	// BloomMip4 - 1/32 of the scene
	makeBloomLevelEntry(32u),
	// BloomMip5 - 1/64 of the scene
	makeBloomLevelEntry(64u),
	// MenuBlur8, MenuBlur16 - 1/8 and 1/16 of the scene (Design Bay frosted glass)
	makeMenuBlurLevelEntry(8u),
	makeMenuBlurLevelEntry(16u),
	// MenuShadowAtlas - Design Bay key light shadow + sky-visibility maps, sampled as raw depth
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthOnly,
		SurfaceExtentPolicy::MenuShadowAtlas,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthSampled,
		SurfaceGpuUsage::DepthStencilAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuShadowAtlasActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledDepth2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuShadowDome - Design Bay sky-visibility maps, when the atlas is split (sampled as raw depth)
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthOnly,
		SurfaceExtentPolicy::MenuShadowDome,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthSampled,
		SurfaceGpuUsage::DepthStencilAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuShadowAtlasActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledDepth2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuSceneDepth - Design Bay sampleable scene depth (for the depth of field and the detail pass)
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthOnly,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthSampled,
		SurfaceGpuUsage::DepthStencilAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuSceneDepthActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledDepth2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuDofColor - Design Bay depth of field output (scene referred)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuDofActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuDofHalfColor - Design Bay depth of field, the out-of-focus field gathered at half resolution (scene referred)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuDofActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		2u),
	// MenuDofVariation - Design Bay depth of field, how the scene's colors vary in each 2x2 pixels (roughly as
	// displayed: the least and most luminance and warmth)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuDofActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		2u),
	// MenuDofTiles - Design Bay depth of field, the largest blur in each 8x8 block of the scene (as a share of the
	// largest blur, rounded up), and how much its colors vary (for the shortcut where the scene is smooth)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuDofActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		8u),
	// MenuDofReach - Design Bay depth of field, the largest blur within reach of each 8x8 block of the scene, and how
	// much the scene's colors vary there
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRG8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuDofActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		8u),
	// MenuHazeColor - Design Bay key light beam's haze at half resolution (display referred: added before the
	// conversion to linear), and in alpha the contact shading's obscurance (with the contact shading at half resolution)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColorWithAlpha,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuHazeActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		2u),
	// MenuFloorShadowColor - Design Bay floor's shadows at half resolution (r = the key light's, g = the sky visibility)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuFloorShadowActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		2u),
	// MenuLensFx - Design Bay lens dirt (r, / 2) and anamorphic streaks' luminance (g, / 4) at a quarter of the
	// resolution (both smooth)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRG8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuLensFxActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		4u),
	// MenuContactShade - Design Bay contact shading's obscurance at half resolution
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SingleChannelR8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuContactActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		2u),
	// MenuDetailColor - Design Bay detail pass output (scene referred)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuDetailActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuAccumColor - Design Bay settled accumulation (scene referred)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::SceneColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuAccumActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuReflection - Design Bay floor reflection at half resolution (scene referred, alpha holds the reflected
	// surface's height)
	makeMenuReflectionEntry(2u),
	// MenuReflectionDepth - its depth
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthStencil,
		SurfaceExtentPolicy::MatchSceneDivided,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthStencil,
		SurfaceGpuUsage::DepthStencilAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuReflectionActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::DepthStencilAttachment,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::Count,
		BlurResolutionStage::None,
		ScenePostEffectId::Count,
		BlurOwnerId::None,
		2u),
	// MenuReflectionBlur - a quarter of the scene (the reflection, blurred: a glossy floor)
	makeMenuReflectionEntry(4u),
	// MenuSmaaEdges, MenuSmaaWeights, MenuSmaaColor - Design Bay SMAA (as SmaaEdges, SmaaWeights, SmaaColor)
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRG8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuSmaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::FixedRGBA8,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuSmaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DisplayColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuSmaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// MenuHandoff - the Design Bay's last frame for the loading screen, in the swapchain's format (so it holds what was
	// on screen exactly), at the size it was taken. Persistent: a resize stretches it rather than losing it
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MenuHandoff,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::PresentColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::MenuHandoffActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::Persistent),
	// TonemapColor: scene mapped to display range, the first display referred surface
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorResolve,
		SurfaceExtentPolicy::MatchScene,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DisplayColor,
		SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::HdrSceneActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledColor2D,
		SurfaceLifetimePolicy::SwapchainBound),
	// ShadowMap
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthOnly,
		SurfaceExtentPolicy::ShadowMapSquare,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::DepthSampled,
		SurfaceGpuUsage::DepthStencilAttachment | SurfaceGpuUsage::Sampled,
		SurfaceArrayLayerPolicy::ShadowCascadeCount,
		SurfaceEnablePolicy::ShadowCascadesNonZero,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::SampledDepthArray,
		SurfaceLifetimePolicy::Persistent),
	// SwapchainColor
	makeCatalogEntry(
		PipelineSurfaceUsage::SwapchainPresent,
		SurfaceExtentPolicy::MatchDrawable,
		SurfaceSamplePolicy::One,
		SurfaceFormatClass::PresentColor,
		SurfaceGpuUsage::ColorAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::Always,
		SurfaceProvisionMode::WsiPresentColor,
		SurfaceStorageKind::None,
		SurfaceLifetimePolicy::SwapchainBound),
	// SwapchainMSAAColor - see header note: GL keeps this disabled via sync inputs / EnablePolicy.
	makeCatalogEntry(
		PipelineSurfaceUsage::ColorMSAA,
		SurfaceExtentPolicy::MatchDrawable,
		SurfaceSamplePolicy::SwapchainMsaa,
		SurfaceFormatClass::MatchCompanion,
		SurfaceGpuUsage::ColorAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::SwapchainMsaaActive,
		SurfaceProvisionMode::Allocate,
		SurfaceStorageKind::MsaaColorAttachment,
		SurfaceLifetimePolicy::SwapchainBound,
		PipelineSurfaceId::SwapchainColor),
	// SwapchainDepth
	makeCatalogEntry(
		PipelineSurfaceUsage::DepthStencil,
		SurfaceExtentPolicy::MatchDrawable,
		SurfaceSamplePolicy::SwapchainMsaa,
		SurfaceFormatClass::DepthStencil,
		SurfaceGpuUsage::DepthStencilAttachment,
		SurfaceArrayLayerPolicy::One,
		SurfaceEnablePolicy::Always,
		SurfaceProvisionMode::WsiPresentDepth,
		SurfaceStorageKind::None,
		SurfaceLifetimePolicy::SwapchainBound),
}};

static constexpr bool catalogRowsEquivalentIgnoringHistory(const PipelineSurfaceCatalogEntry& a, const PipelineSurfaceCatalogEntry& b)
{
	return a.usage == b.usage
		&& a.extentPolicy == b.extentPolicy
		&& a.samplePolicy == b.samplePolicy
		&& a.formatClass == b.formatClass
		&& a.gpuUsage == b.gpuUsage
		&& a.arrayLayerPolicy == b.arrayLayerPolicy
		&& a.enablePolicy == b.enablePolicy
		&& a.provisionMode == b.provisionMode
		&& a.storageKind == b.storageKind
		&& a.lifetimePolicy == b.lifetimePolicy
		&& a.formatCompanion == b.formatCompanion
		&& a.blurResolutionStage == b.blurResolutionStage
		&& a.sceneEffect == b.sceneEffect
		&& a.blurOwner == b.blurOwner
		&& a.extentDivisor == b.extentDivisor;
}

// Not constexpr, so a failing rule stops constant evaluation at its marker and the compile error names it.
[[maybe_unused]] static bool catalogRule_allocateRowNeedsStorageKind(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_wsiRowHasNoStorageKind(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_gpuUsageMatchesStorageKind(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_onlyShadowMapAndMenuHandoffArePersistent(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_matchCompanionNeedsPrecedingCompanion(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_scenePostEffectRowNeedsSceneEffect(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_contactShadowsRowOwnership(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_sceneEffectOnlyOnEffectRows(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_blurRowNeedsBlurOwner(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_historyRowNeedsPartner(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_historyPairRules(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_nonHistoryRowNamesNoPartner(size_t) { return false; }
[[maybe_unused]] static bool catalogRule_exactlyTwoPersistentRows(size_t) { return false; }

/// Every catalog rule, evaluated at compile time. Returns false on the first violation;
/// the static_assert below pins the whole table.
static constexpr bool pipelineSurfaceCatalogIsValid()
{
	size_t persistentCount = 0;
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		const PipelineSurfaceCatalogEntry& cat = PIPELINE_SURFACE_CATALOG[i];
		if (cat.provisionMode == SurfaceProvisionMode::Allocate)
		{
			if (cat.storageKind == SurfaceStorageKind::None)
			{
				return catalogRule_allocateRowNeedsStorageKind(i);
			}
		}
		else if (cat.storageKind != SurfaceStorageKind::None)
		{
			return catalogRule_wsiRowHasNoStorageKind(i);
		}

		SurfaceGpuUsage expected = SurfaceGpuUsage::None;
		switch (cat.storageKind)
		{
		case SurfaceStorageKind::SampledColor2D:
		case SurfaceStorageKind::StorageColor2D:
			expected = SurfaceGpuUsage::ColorAttachment | SurfaceGpuUsage::Sampled;
			break;
		case SurfaceStorageKind::MsaaColorAttachment:
			expected = SurfaceGpuUsage::ColorAttachment;
			break;
		case SurfaceStorageKind::DepthStencilAttachment:
			expected = SurfaceGpuUsage::DepthStencilAttachment;
			break;
		case SurfaceStorageKind::SampledDepthArray:
		case SurfaceStorageKind::SampledDepth2D:
			expected = SurfaceGpuUsage::DepthStencilAttachment | SurfaceGpuUsage::Sampled;
			break;
		case SurfaceStorageKind::None:
			expected = (cat.provisionMode == SurfaceProvisionMode::WsiPresentDepth)
				? SurfaceGpuUsage::DepthStencilAttachment
				: SurfaceGpuUsage::ColorAttachment;
			break;
		}
		if (cat.gpuUsage != expected)
		{
			return catalogRule_gpuUsageMatchesStorageKind(i);
		}

		if (cat.lifetimePolicy == SurfaceLifetimePolicy::Persistent)
		{
			++persistentCount;
			if (static_cast<PipelineSurfaceId>(i) != PipelineSurfaceId::ShadowMap
				&& static_cast<PipelineSurfaceId>(i) != PipelineSurfaceId::MenuHandoff)
			{
				return catalogRule_onlyShadowMapAndMenuHandoffArePersistent(i);
			}
		}

		if (cat.formatClass == SurfaceFormatClass::MatchCompanion)
		{
			if (cat.formatCompanion == PipelineSurfaceId::Count
				|| static_cast<size_t>(cat.formatCompanion) >= i)
			{
				return catalogRule_matchCompanionNeedsPrecedingCompanion(i);
			}
		}

		if (cat.enablePolicy == SurfaceEnablePolicy::ScenePostEffect)
		{
			if (cat.sceneEffect == ScenePostEffectId::Count)
			{
				return catalogRule_scenePostEffectRowNeedsSceneEffect(i);
			}
		}
		else if (cat.enablePolicy == SurfaceEnablePolicy::ContactShadows)
		{
			if (cat.sceneEffect != ScenePostEffectId::Count
				|| cat.blurOwner != BlurOwnerId::ContactShadows)
			{
				return catalogRule_contactShadowsRowOwnership(i); // ContactShadows row: no sceneEffect, blurOwner ContactShadows
			}
		}
		else if (cat.enablePolicy != SurfaceEnablePolicy::SeparateBlurBuffers)
		{
			if (cat.sceneEffect != ScenePostEffectId::Count)
			{
				return catalogRule_sceneEffectOnlyOnEffectRows(i);
			}
		}
		if (cat.blurResolutionStage != BlurResolutionStage::None
			|| cat.enablePolicy == SurfaceEnablePolicy::SeparateBlurBuffers)
		{
			if (cat.blurOwner == BlurOwnerId::None)
			{
				return catalogRule_blurRowNeedsBlurOwner(i);
			}
		}

		if (cat.historyPolicy != SurfaceHistoryPolicy::None)
		{
			if (cat.historyPartner == PipelineSurfaceId::Count
				|| static_cast<size_t>(cat.historyPartner) >= PIPELINE_SURFACE_COUNT)
			{
				return catalogRule_historyRowNeedsPartner(i);
			}
			const PipelineSurfaceCatalogEntry& partner = PIPELINE_SURFACE_CATALOG[static_cast<size_t>(cat.historyPartner)];
			if (partner.historyPartner != static_cast<PipelineSurfaceId>(i)
				|| (cat.historyPolicy == SurfaceHistoryPolicy::PingPong)
					!= (partner.historyPolicy == SurfaceHistoryPolicy::PingPongPartner)
				|| !catalogRowsEquivalentIgnoringHistory(cat, partner)
				|| cat.samplePolicy != SurfaceSamplePolicy::One
				|| (cat.storageKind != SurfaceStorageKind::StorageColor2D
					&& cat.storageKind != SurfaceStorageKind::SampledColor2D))
			{
				return catalogRule_historyPairRules(i); // history pair rules: symmetric partners, mirrored fields, single-sample, sampled color kind
			}
		}
		else if (cat.historyPartner != PipelineSurfaceId::Count)
		{
			return catalogRule_nonHistoryRowNamesNoPartner(i);
		}
	}
	return persistentCount == 2 || catalogRule_exactlyTwoPersistentRows(persistentCount);
}

static_assert(pipelineSurfaceCatalogIsValid(),
	"The pipeline surface catalog is inconsistent; see pipelineSurfaceCatalogIsValid in pipeline_surfaces.cpp");

bool evalEnablePolicy(const PipelineSurfaceCatalogEntry& cat, const PipelineSurfaceSyncInputs& inputs)
{
	switch (cat.enablePolicy)
	{
	case SurfaceEnablePolicy::Always:
		return true;
	case SurfaceEnablePolicy::SceneMsaaActive:
		return inputs.sceneMsaaSamples > 1u;
	case SurfaceEnablePolicy::SwapchainMsaaActive:
		return inputs.swapchainMsaaSamples > 1u;
	case SurfaceEnablePolicy::ShadowCascadesNonZero:
		return inputs.numShadowCascades > 0u;
	case SurfaceEnablePolicy::FsrUpscaleActive:
		return inputs.fsr1SceneUpscale
			&& (inputs.sceneW != inputs.drawableW || inputs.sceneH != inputs.drawableH
				|| inputs.sceneDynamicResolution);
	case SurfaceEnablePolicy::SmaaActive:
		return inputs.smaa;
	case SurfaceEnablePolicy::HdrSceneActive:
		return inputs.hdrScene;
	case SurfaceEnablePolicy::SmaaIntermediateActive:
		return inputs.smaa
			&& (inputs.sceneW != inputs.drawableW || inputs.sceneH != inputs.drawableH
				|| inputs.sceneDynamicResolution);
	case SurfaceEnablePolicy::ScenePostEffect:
		return inputs.effects.enabled(cat.sceneEffect);
	case SurfaceEnablePolicy::SceneComposeActive:
		return inputs.effects.ssao || inputs.effects.ssr || inputs.effects.fog;
	case SurfaceEnablePolicy::SeparateBlurBuffers:
		return blurOwnerEnabled(inputs.effects, cat.blurOwner)
			&& blurIsCoarser(inputs.sceneW, inputs.sceneH, blurResolution(inputs.effects, cat.blurOwner));
	case SurfaceEnablePolicy::ContactShadows:
		return inputs.effects.contactShadows;
	case SurfaceEnablePolicy::ScenePrepassActive:
		return inputs.prepassNeeds != PrepassNeed::None;
	case SurfaceEnablePolicy::ScenePrepassNormalsActive:
		return hasFlag(inputs.prepassNeeds, PrepassNeed::Normals);
	case SurfaceEnablePolicy::BloomActive:
		return inputs.effects.bloom && inputs.hdrScene;
	case SurfaceEnablePolicy::MenuBlurActive:
		return inputs.effects.menuBlur;
	case SurfaceEnablePolicy::MenuShadowAtlasActive:
		return inputs.effects.menuShadowAtlasSize > 0u;
	case SurfaceEnablePolicy::MenuDofActive:
		return inputs.effects.menuDof;
	case SurfaceEnablePolicy::MenuHazeActive:
		return inputs.effects.menuHaze && inputs.effects.menuDetail && inputs.effects.menuShadowAtlasSize > 0u;
	case SurfaceEnablePolicy::MenuFloorShadowActive:
		return inputs.effects.menuFloorShadow && inputs.effects.menuShadowAtlasSize > 0u;
	case SurfaceEnablePolicy::MenuLensFxActive:
		return inputs.effects.menuLensFx && inputs.effects.menuBlur;
	case SurfaceEnablePolicy::MenuContactActive:
		return inputs.effects.menuDetail;
	case SurfaceEnablePolicy::MenuSceneDepthActive:
		return inputs.effects.menuDof || inputs.effects.menuDetail;
	case SurfaceEnablePolicy::MenuDetailActive:
		return inputs.effects.menuDetail;
	case SurfaceEnablePolicy::MenuAccumActive:
		return inputs.effects.menuAccum;
	case SurfaceEnablePolicy::MenuReflectionActive:
		return inputs.effects.menuReflection;
	case SurfaceEnablePolicy::MenuSmaaActive:
		return inputs.effects.menuSmaa;
	case SurfaceEnablePolicy::MenuHandoffActive:
		return inputs.effects.menuHandoffWidth > 0u && inputs.effects.menuHandoffHeight > 0u;
	}
	ASSERT(false, "Unknown SurfaceEnablePolicy");
	return false;
}

uint32_t resolveSamples(SurfaceSamplePolicy policy, const PipelineSurfaceSyncInputs& inputs)
{
	switch (policy)
	{
	case SurfaceSamplePolicy::One:
		return 1u;
	case SurfaceSamplePolicy::SceneMsaa:
		return inputs.sceneMsaaSamples > 0u ? inputs.sceneMsaaSamples : 1u;
	case SurfaceSamplePolicy::SwapchainMsaa:
		return inputs.swapchainMsaaSamples > 0u ? inputs.swapchainMsaaSamples : 1u;
	}
	return 1u;
}

uint32_t resolveArrayLayers(SurfaceArrayLayerPolicy policy, const PipelineSurfaceSyncInputs& inputs)
{
	switch (policy)
	{
	case SurfaceArrayLayerPolicy::One:
		return 1u;
	case SurfaceArrayLayerPolicy::ShadowCascadeCount:
		return inputs.numShadowCascades;
	}
	return 1u;
}

pixel_format resolveFormat(SurfaceFormatClass formatClass, PipelineSurfaceId formatCompanion,
	const PipelineSurfaceSyncInputs& inputs, const SurfaceCapabilityHints& caps,
	const ResolvedSurfaceTable& out)
{
	switch (formatClass)
	{
	case SurfaceFormatClass::SceneColor:
		return caps.sceneColorFormat;
	case SurfaceFormatClass::DisplayColor:
		return caps.displayColorFormat;
	case SurfaceFormatClass::DepthStencil:
		return caps.depthStencilFormat;
	case SurfaceFormatClass::DepthSampled:
		return caps.depthSampledFormat;
	case SurfaceFormatClass::PresentColor:
		return inputs.presentColorFormat;
	case SurfaceFormatClass::MatchCompanion:
		ASSERT(formatCompanion != PipelineSurfaceId::Count, "MatchCompanion requires formatCompanion");
		ASSERT(static_cast<size_t>(formatCompanion) < PIPELINE_SURFACE_COUNT,
			"Invalid formatCompanion id");
		return out[static_cast<size_t>(formatCompanion)].format;
	case SurfaceFormatClass::FixedRG8:
		return pixel_format::FORMAT_RG8_UNORM;
	case SurfaceFormatClass::FixedRGBA8:
		return pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	case SurfaceFormatClass::SingleChannelR8:
		return pixel_format::FORMAT_R8_UNORM;
	case SurfaceFormatClass::SceneColorWithAlpha:
		switch (caps.sceneColorFormat)
		{
		case pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
			return pixel_format::FORMAT_R16G16B16A16_SFLOAT;
		case pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
			return caps.halfFloatColor ? pixel_format::FORMAT_R16G16B16A16_SFLOAT : pixel_format::FORMAT_RGBA8_UNORM_PACK8;
		case pixel_format::FORMAT_RGB8_UNORM_PACK8:
			return pixel_format::FORMAT_RGBA8_UNORM_PACK8;
		default:
			return caps.sceneColorFormat;
		}
	case SurfaceFormatClass::HalfFloatRGBA:
		return caps.halfFloatColor ? pixel_format::FORMAT_R16G16B16A16_SFLOAT : pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	}
	return pixel_format::invalid;
}

} // namespace

void resolveExtent(const PipelineSurfaceCatalogEntry& cat, const PipelineSurfaceSyncInputs& inputs,
	uint32_t& width, uint32_t& height)
{
	switch (cat.extentPolicy)
	{
	case SurfaceExtentPolicy::MatchDrawable:
		width = inputs.drawableW;
		height = inputs.drawableH;
		break;
	case SurfaceExtentPolicy::MatchScene:
		width = inputs.sceneW;
		height = inputs.sceneH;
		break;
	case SurfaceExtentPolicy::MatchSceneDivided:
	{
		uint32_t divisor = cat.extentDivisor;
		if (cat.blurResolutionStage != BlurResolutionStage::None)
		{
			const BlurResolution resolution = blurResolution(inputs.effects, cat.blurOwner);
			divisor = cat.blurResolutionStage == BlurResolutionStage::Generate
				? resolution.generateDivisor
				: resolution.blurDivisor;
		}
		width = divideSurfaceExtent(inputs.sceneW, divisor);
		height = divideSurfaceExtent(inputs.sceneH, divisor);
		break;
	}
	case SurfaceExtentPolicy::MatchSceneAtmosphere:
	{
		const uint32_t divisor = std::max(inputs.effects.atmosphereDivisor, 1u) * cat.extentDivisor;
		width = divideSurfaceExtent(inputs.sceneW, divisor);
		height = divideSurfaceExtent(inputs.sceneH, divisor);
		break;
	}
	case SurfaceExtentPolicy::HazeLight:
		width = HAZE_LIGHT_SIZE;
		height = HAZE_LIGHT_SIZE;
		break;
	case SurfaceExtentPolicy::ShadowMapSquare:
		width = inputs.shadowMapSize;
		height = inputs.shadowMapSize;
		break;
	case SurfaceExtentPolicy::MenuShadowAtlas:
		width = inputs.effects.menuShadowAtlasSize;
		height = inputs.effects.menuShadowAtlasSize;
		break;
	case SurfaceExtentPolicy::MenuShadowDome:
		width = inputs.effects.menuShadowAtlasSize / 2u;
		height = inputs.effects.menuShadowAtlasSize;
		break;
	case SurfaceExtentPolicy::MenuHandoff:
		width = inputs.effects.menuHandoffWidth;
		height = inputs.effects.menuHandoffHeight;
		break;
	}
}

const PipelineSurfaceCatalogTable& pipelineSurfaceCatalog()
{
	return PIPELINE_SURFACE_CATALOG;
}

const PipelineSurfaceCatalogEntry& pipelineSurfaceCatalogEntry(PipelineSurfaceId id)
{
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	return PIPELINE_SURFACE_CATALOG[static_cast<size_t>(id)];
}

PipelineSurfaceId historyPhysicalSurface(const PipelineSurfaceCatalogEntry& cat, PipelineSurfaceId logical,
	HistorySlot slot, uint32_t phase)
{
	if (cat.historyPolicy == SurfaceHistoryPolicy::None)
	{
		ASSERT(slot == HistorySlot::Current, "Previous slot requested for non-history surface %u", static_cast<unsigned>(logical));
		return logical;
	}
	ASSERT_OR_RETURN(logical, cat.historyPolicy == SurfaceHistoryPolicy::PingPong,
		"History partner %u named directly", static_cast<unsigned>(logical));
	const bool partner = ((phase & 1u) != 0u) != (slot == HistorySlot::Previous);
	return partner ? cat.historyPartner : logical;
}

PipelineSurfaceId historyPhysicalSurface(PipelineSurfaceId logical, HistorySlot slot, uint32_t phase)
{
	return historyPhysicalSurface(pipelineSurfaceCatalogEntry(logical), logical, slot, phase);
}

bool isHistorySurface(PipelineSurfaceId id)
{
	return id != PipelineSurfaceId::Count
		&& pipelineSurfaceCatalogEntry(id).historyPolicy == SurfaceHistoryPolicy::PingPong;
}

bool isHistoryPartnerSurface(PipelineSurfaceId id)
{
	return id != PipelineSurfaceId::Count
		&& pipelineSurfaceCatalogEntry(id).historyPolicy == SurfaceHistoryPolicy::PingPongPartner;
}

void collectPipelineSurfaceIdsByLifetime(SurfaceLifetimePolicy policy,
	std::vector<PipelineSurfaceId>& out)
{
	out.clear();
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		if (PIPELINE_SURFACE_CATALOG[i].lifetimePolicy == policy)
		{
			out.push_back(static_cast<PipelineSurfaceId>(i));
		}
	}
}

std::vector<TrackedHistorySurface> collectHistorySurfaces()
{
	std::vector<TrackedHistorySurface> tracked;
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		const PipelineSurfaceId id = static_cast<PipelineSurfaceId>(i);
		if (isHistorySurface(id))
		{
			tracked.push_back(TrackedHistorySurface{ id, PIPELINE_SURFACE_CATALOG[i].historyPartner });
		}
	}
	return tracked;
}

bool context::syncPipelineSurfaces()
{
	const PipelineSurfaceSyncInputs inputs = pipelineSurfaceSyncInputs();
	// The tonemap surface below is decided by the same value, so the shaders' linear lighting flag matches it
	updateFloatSceneColorInUse(inputs.hdrScene);
	const ResolvedSurfaceTable specs = resolvePipelineSurfaces(inputs, surfaceCapabilities());
	const ResolvedSurfaceSpec& scene = specs[static_cast<size_t>(PipelineSurfaceId::SceneColor)];
	const ResolvedSurfaceSpec& current = resolvedPipelineSurface(PipelineSurfaceId::SceneColor);
	if (scene.enabled && (scene.width != current.width || scene.height != current.height))
	{
		debug(LOG_3D, "Creating scene targets: %" PRIu32 " x %" PRIu32 " (drawable: %" PRIu32 " x %" PRIu32 ")", scene.width, scene.height, inputs.drawableW, inputs.drawableH);
	}
	return ensurePipelineSurfaces(specs);
}

PipelineSurfaceSyncInputs context::usedSceneSyncInputs()
{
	PipelineSurfaceSyncInputs inputs = pipelineSurfaceSyncInputs();
	const auto usedScene = getSceneRenderTargetDimensions();
	inputs.sceneW = usedScene.first;
	inputs.sceneH = usedScene.second;
	return inputs;
}

std::pair<uint32_t, uint32_t> context::usedPipelineSurfaceExtent(PipelineSurfaceId id)
{
	const std::pair<uint32_t, uint32_t> used = resolveCatalogExtent(id, usedSceneSyncInputs());
	const ResolvedSurfaceSpec& spec = resolvedPipelineSurface(id);
	if (spec.enabled && spec.width > 0 && spec.height > 0)
	{
		ASSERT(used.first <= spec.width && used.second <= spec.height,
			"usedPipelineSurfaceExtent: used (%" PRIu32 " x %" PRIu32 ") exceeds allocated (%" PRIu32 " x %" PRIu32 ") for surface %u",
			used.first, used.second, spec.width, spec.height, static_cast<unsigned>(id));
	}
	return used;
}

PipelineSurfaceUsage context::pipelineSurfaceUsage(PipelineSurfaceId id) const
{
	return pipelineSurfaceCatalogEntry(id).usage;
}

const ResolvedSurfaceSpec& context::resolvedPipelineSurface(PipelineSurfaceId id) const
{
	static const auto EMPTY_SPECS = [] {
		std::array<ResolvedSurfaceSpec, PIPELINE_SURFACE_COUNT> table {};
		for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
		{
			table[i].id = static_cast<PipelineSurfaceId>(i);
			table[i].enabled = false;
		}
		return table;
	}();
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	return EMPTY_SPECS[static_cast<size_t>(id)];
}

optional<std::pair<uint32_t, uint32_t>> context::getPipelineSurfaceDimensions(PipelineSurfaceId id) const
{
	const ResolvedSurfaceSpec& spec = resolvedPipelineSurface(id);
	if (!spec.enabled || spec.width == 0 || spec.height == 0)
	{
		return nullopt;
	}
	return {{spec.width, spec.height}};
}

ResolvedSurfaceTable resolvePipelineSurfaces(const PipelineSurfaceSyncInputs& inputs,
	const SurfaceCapabilityHints& caps)
{
	ResolvedSurfaceTable out {};
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		const PipelineSurfaceId id = static_cast<PipelineSurfaceId>(i);
		const PipelineSurfaceCatalogEntry& cat = PIPELINE_SURFACE_CATALOG[i];
		ResolvedSurfaceSpec& spec = out[i];

		spec.id = id;
		spec.usage = cat.usage;
		spec.provisionMode = cat.provisionMode;
		spec.storageKind = cat.storageKind;
		spec.gpuUsage = cat.gpuUsage;
		spec.enabled = evalEnablePolicy(cat, inputs);
		spec.preserveIfDisabled = false;

		uint32_t width = 0;
		uint32_t height = 0;
		resolveExtent(cat, inputs, width, height);

		if ((cat.extentPolicy == SurfaceExtentPolicy::ShadowMapSquare && inputs.shadowMapSize == 0u)
			|| ((cat.extentPolicy == SurfaceExtentPolicy::MenuShadowAtlas || cat.extentPolicy == SurfaceExtentPolicy::MenuShadowDome)
				&& inputs.effects.menuShadowAtlasSize == 0u))
		{
			spec.enabled = false;
			spec.preserveIfDisabled = false;
			width = 0;
			height = 0;
		}
		else if (spec.enabled
			&& (cat.extentPolicy == SurfaceExtentPolicy::MatchDrawable
				|| cat.extentPolicy == SurfaceExtentPolicy::MatchScene
				|| cat.extentPolicy == SurfaceExtentPolicy::MatchSceneDivided)
			&& (width == 0u || height == 0u))
		{
			spec.enabled = false;
			spec.preserveIfDisabled = true;
			width = 0;
			height = 0;
		}

		spec.width = width;
		spec.height = height;
		spec.samples = resolveSamples(cat.samplePolicy, inputs);
		spec.arrayLayers = resolveArrayLayers(cat.arrayLayerPolicy, inputs);
		spec.format = resolveFormat(cat.formatClass, cat.formatCompanion, inputs, caps, out);
	}
	return out;
}

abstract_texture* PipelineSurfaceStore::get(PipelineSurfaceId id) const
{
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	return _slots[static_cast<size_t>(id)].texture;
}

uint64_t PipelineSurfaceStore::generation(PipelineSurfaceId id) const
{
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	return _generations[static_cast<size_t>(id)];
}

void PipelineSurfaceStore::bumpGeneration(PipelineSurfaceId id)
{
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	++_generations[static_cast<size_t>(id)];
}

const ResolvedSurfaceSpec& PipelineSurfaceStore::spec(PipelineSurfaceId id) const
{
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	return _slots[static_cast<size_t>(id)].spec;
}

bool PipelineSurfaceStore::has(PipelineSurfaceId id) const
{
	return get(id) != nullptr;
}

PipelineSurfaceUsage PipelineSurfaceStore::usage(PipelineSurfaceId id) const
{
	ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
	const PipelineSurfaceSlotView& slot = _slots[static_cast<size_t>(id)];
	if (slot.spec.id == id)
	{
		return slot.spec.usage;
	}
	return pipelineSurfaceCatalogEntry(id).usage;
}

bool PipelineSurfaceStore::matches(const PipelineSurfaceSlotView& slot, const ResolvedSurfaceSpec& spec)
{
	if (slot.spec.enabled != spec.enabled
		|| slot.spec.format != spec.format
		|| slot.spec.samples != spec.samples
		|| slot.spec.width != spec.width
		|| slot.spec.height != spec.height
		|| slot.spec.arrayLayers != spec.arrayLayers
		|| slot.spec.gpuUsage != spec.gpuUsage
		|| slot.spec.provisionMode != spec.provisionMode
		|| slot.spec.storageKind != spec.storageKind
		|| slot.spec.usage != spec.usage)
	{
		return false;
	}
	if (spec.enabled)
	{
		return slot.texture != nullptr;
	}
	if (spec.preserveIfDisabled)
	{
		return true;
	}
	return slot.texture == nullptr;
}

bool PipelineSurfaceStore::ensure(const ResolvedSurfaceTable& resolved, SurfaceAllocator& alloc)
{
	bool changed = false;
	bool prepareCalled = false;
	auto ensurePrepared = [&]() {
		if (!prepareCalled)
		{
			alloc.prepareForSurfaceDestroy();
			prepareCalled = true;
		}
	};
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		const auto id = static_cast<PipelineSurfaceId>(i);
		const ResolvedSurfaceSpec& spec = resolved[i];
		PipelineSurfaceSlotView& slot = _slots[i];
		if (matches(slot, spec))
		{
			slot.spec = spec;
			continue;
		}
		if (!spec.enabled)
		{
			if (spec.preserveIfDisabled)
			{
				slot.spec = spec;
				continue;
			}
			if (slot.texture != nullptr)
			{
				ensurePrepared();
				alloc.destroy(id, slot.texture);
				slot.texture = nullptr;
				bumpGeneration(id);
				changed = true;
			}
			slot.spec = spec;
			continue;
		}
		if (slot.texture != nullptr)
		{
			ensurePrepared();
			alloc.destroy(id, slot.texture);
			slot.texture = nullptr;
			bumpGeneration(id);
			changed = true;
		}
		abstract_texture* created = nullptr;
		if (!alloc.create(id, spec, created) || created == nullptr)
		{
			slot.spec = ResolvedSurfaceSpec {};
			slot.texture = nullptr;
			// Partial store state; caller should treat as hard failure and re-sync / abort init.
			if (changed)
			{
				alloc.onChanged();
			}
			return false;
		}
		slot.texture = created;
		slot.spec = spec;
		bumpGeneration(id);
		changed = true;
	}
	if (changed)
	{
		alloc.onChanged();
	}
	return true;
}

void PipelineSurfaceStore::resetAll(SurfaceAllocator& alloc)
{
	alloc.prepareForSurfaceDestroy();
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		const auto id = static_cast<PipelineSurfaceId>(i);
		PipelineSurfaceSlotView& slot = _slots[i];
		alloc.destroy(id, slot.texture);
		if (slot.texture != nullptr)
		{
			bumpGeneration(id);
		}
		slot.texture = nullptr;
		slot.spec = ResolvedSurfaceSpec {};
	}
	alloc.onChanged();
}

void PipelineSurfaceStore::resetIds(SurfaceAllocator& alloc, const PipelineSurfaceId* ids, size_t count)
{
	alloc.prepareForSurfaceDestroy();
	for (size_t i = 0; i < count; ++i)
	{
		const PipelineSurfaceId id = ids[i];
		ASSERT(id != PipelineSurfaceId::Count, "Invalid pipeline surface ID");
		PipelineSurfaceSlotView& slot = _slots[static_cast<size_t>(id)];
		alloc.destroy(id, slot.texture);
		if (slot.texture != nullptr)
		{
			bumpGeneration(id);
		}
		slot.texture = nullptr;
		slot.spec = ResolvedSurfaceSpec {};
	}
	alloc.onChanged();
}

} // namespace gfx_api
