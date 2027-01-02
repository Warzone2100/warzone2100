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
/** @file pipeline_surfaces.h
 * Pipeline surface architecture:
 * catalog policies -> resolvePipelineSurfaces -> PipelineSurfaceStore::ensure(SurfaceAllocator)
 * -> backend GPU ownership (VkSurfaceGpu / GlSurfaceGpu). Context exposes get / usage / resolved.
 *
 * Adding a PipelineSurfaceId:
 * 1. Append enum value (before Count) and catalog row (policies + lifetime).
 *    Post-effect rows use EnablePolicy::ScenePostEffect and `sceneEffect`.
 * 2. Implement create/destroy for storageKind in VK and GL PipelineSurfaceAllocator.
 * 3. Wire blueprint attachments / topology if the surface is graph-visible.
 * 4. beginPass attachment binding if new cascade/view rules are needed.
 * 5. LifetimePolicy=Persistent only if it must survive swapchain recreate.
 *
 * Swapchain MSAA: enabled only when sync inputs report swapchainMsaaSamples > 1.
 * GL currently forces samples=1 / isSwapchainMSAAEnabled()==false - catalog row stays
 * for VK parity; surface remains disabled on GL via EnablePolicy::SwapchainMsaaActive.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

#include "../gfx_api_formats_def.h"
#include "scene_post_effect_id.h"

#include <nonstd/optional.hpp>

namespace gfx_api
{

struct abstract_texture;

struct BlurResolution
{
	uint32_t generateDivisor = 1;
	uint32_t blurDivisor = 1;

	bool operator==(const BlurResolution& other) const
	{
		return generateDivisor == other.generateDivisor && blurDivisor == other.blurDivisor;
	}
};

/// Independent SSAO/SSR/fog/range-ring/contact-shadow catalog requests.
/// When any post-effect is enabled the scene prepass provides depth for the separated forward transparents, plus effect-specific capabilities via `prepassNeeds(cfg)`.
/// Contact shadows can also enable the prepass as lighting-prepare while transparents stay fused.
/// With all requests off the transparents draw fused in ScenePass and no prepass runs.
struct SceneEffectSurfaces
{
	bool ssao = false;
	BlurResolution ssaoResolution;
	bool ssr = false;
	BlurResolution ssrResolution;
	bool fog = false;
	bool rangeRings = false;
	/// Smoke and haze (src/atmosphere_pass.cpp), at 1/divisor of the scene's size
	bool atmosphere = false;
	uint32_t atmosphereDivisor = 1;
	/// Haze along the ground (only with `atmosphere`)
	bool battleHaze = false;
	/// Bloom requested (its passes and surfaces exist only while the scene is HDR)
	bool bloom = false;
	bool contactShadows = false;
	BlurResolution contactShadowsResolution;

	PrepassNeed contactPrepassNeed() const
	{
		return contactShadows ? (PrepassNeed::Depth | PrepassNeed::Normals) : PrepassNeed::None;
	}
	/// The Design Bay (title screen) wants its blur chain for frosted-glass panels
	bool menuBlur = false;
	/// The Design Bay's shadow atlas: the key light shadow (size x size) and its sky-visibility maps (size / 2 x size), in
	/// two targets (0 = none)
	uint32_t menuShadowAtlasSize = 0;
	/// The Design Bay's depth of field (a sampleable scene depth and a scene-sized output, its out-of-focus field
	/// gathered at half resolution, the largest blur within reach in two eighth-sized maps, and a half-sized map of
	/// how the scene's colors vary)
	bool menuDof = false;
	/// The Design Bay's key light beam's haze at half resolution, in a pass of its own
	/// (a half-sized target that the detail pass adds)
	bool menuHaze = false;
	/// The Design Bay's floor shadows (the key light's and the sky visibility) at half resolution, in a pass of their
	/// own before the scene (a half-sized target that the background samples)
	bool menuFloorShadow = false;
	/// The Design Bay's lens dirt and anamorphic streaks at a quarter of the resolution, in a pass of their own
	/// before the composite (a quarter-sized target that the composite samples)
	bool menuLensFx = false;
	/// The Design Bay's detail pass (a sampleable scene depth and a scene-sized output), with its contact shading at
	/// half resolution in a pass of its own after the scene (a half-sized target that the detail pass upsamples)
	bool menuDetail = false;
	/// The Design Bay's settled accumulation (a scene-sized running mean)
	bool menuAccum = false;
	/// The Design Bay's glossy floor: the floor reflection at half resolution in targets of its own (color and
	/// depth), and blurred to a quarter
	bool menuReflection = false;
	/// The Design Bay's anti-aliasing (SMAA, with its own edge, weight and output surfaces)
	bool menuSmaa = false;
	/// The size of MenuHandoff (the Design Bay's last frame, for the loading screen), fixed when it's taken (0 = none)
	uint32_t menuHandoffWidth = 0;
	uint32_t menuHandoffHeight = 0;

	/// GPU particle effects: needs the prepass depth, adds a pass before bloom and the tonemap
	bool particles = false;

	bool operator==(const SceneEffectSurfaces& other) const
	{
		return ssao == other.ssao
			&& ssaoResolution == other.ssaoResolution
			&& ssr == other.ssr
			&& ssrResolution == other.ssrResolution
			&& fog == other.fog
			&& rangeRings == other.rangeRings
			&& atmosphere == other.atmosphere
			&& atmosphereDivisor == other.atmosphereDivisor
			&& battleHaze == other.battleHaze
			&& bloom == other.bloom
			&& contactShadows == other.contactShadows
			&& contactShadowsResolution == other.contactShadowsResolution
			&& menuBlur == other.menuBlur
			&& menuShadowAtlasSize == other.menuShadowAtlasSize
			&& menuDof == other.menuDof
			&& menuHaze == other.menuHaze
			&& menuFloorShadow == other.menuFloorShadow
			&& menuLensFx == other.menuLensFx
			&& menuDetail == other.menuDetail
			&& menuAccum == other.menuAccum
			&& menuReflection == other.menuReflection
			&& menuSmaa == other.menuSmaa
			&& menuHandoffWidth == other.menuHandoffWidth
			&& menuHandoffHeight == other.menuHandoffHeight
			&& particles == other.particles;
	}

	bool enabled(ScenePostEffectId id) const
	{
		switch (id)
		{
		case ScenePostEffectId::Ssao:
			return ssao;
		case ScenePostEffectId::Ssr:
			return ssr;
		case ScenePostEffectId::Fog:
			return fog;
		case ScenePostEffectId::Atmosphere:
			return atmosphere;
		case ScenePostEffectId::RangeRings:
			return rangeRings;
		case ScenePostEffectId::Count:
			break;
		}
		return false;
	}

	const BlurResolution& blurResolution(ScenePostEffectId id) const
	{
		if (id == ScenePostEffectId::Ssao)
		{
			return ssaoResolution;
		}
		return ssrResolution; // Callers use this only for blur-owning catalog rows.
	}
};

/// Owner of a separable blur chain. Not a ScenePostEffectId — contact shadows are lighting-prepare.
enum class BlurOwnerId : uint8_t
{
	None,
	Ssao,
	Ssr,
	ContactShadows,
};

inline BlurResolution blurResolution(const SceneEffectSurfaces& cfg, BlurOwnerId owner)
{
	switch (owner)
	{
	case BlurOwnerId::Ssao:
		return cfg.ssaoResolution;
	case BlurOwnerId::Ssr:
		return cfg.ssrResolution;
	case BlurOwnerId::ContactShadows:
		return cfg.contactShadowsResolution;
	case BlurOwnerId::None:
		break;
	}
	return BlurResolution{};
}

inline bool blurOwnerEnabled(const SceneEffectSurfaces& cfg, BlurOwnerId owner)
{
	switch (owner)
	{
	case BlurOwnerId::Ssao:
		return cfg.ssao;
	case BlurOwnerId::Ssr:
		return cfg.ssr;
	case BlurOwnerId::ContactShadows:
		return cfg.contactShadows;
	case BlurOwnerId::None:
		break;
	}
	return false;
}

/// <summary>
/// Named persistent render targets shared across passes (scene, swapchain, shadow map).
///
/// Backends store live GPU objects behind PipelineSurfaceStore; context exposes them via
/// `getPipelineSurface` / usage / resolved-spec accessors. Blueprints refer to surfaces by id.
/// </summary>
enum class PipelineSurfaceId : uint8_t
{
	SceneColor,
	SceneMSAAColor,
	SceneDepth,
	/// Drawable-sized intermediate between the scene upscale and sharpen passes.
	UpscaledColor,
	/// Scene-sized SMAA edge detection output (RG edge flags).
	SmaaEdges,
	/// Scene-sized SMAA blending weights.
	SmaaWeights,
	/// Scene-sized SMAA neighborhood blend output, present only when a scaling
	/// pass consumes it (otherwise the blend writes the swapchain directly).
	SmaaColor,
	/// Scene-sized sampleable depth for SSAO, deferred fog, and SSR.
	ScenePrepassDepth,
	/// Scene-sized view-space normals (RGB) + SSAO application weight (A).
	/// Water writes A = 0 so SSAO skips lakes; SSR uses (1-A) as the reflector mask.
	ScenePrepassNormals,
	/// Contact-shadow generate / shared-size blur V output (R8 visibility, 1 = lit).
	ContactShadowRaw,
	/// Horizontal contact-shadow blur ping-pong (R8).
	ContactShadowBlurH,
	/// Blur-resolution dest when contact-shadow blur is coarser than generate (R8).
	ContactShadowBlurred,
	/// SSAO generate output / final blurred AO when generate and blur share a size.
	SSAORaw,
	/// Horizontal SSAO blur intermediate.
	SSAOBlurH,
	/// Blur-resolution dest when blur is coarser than generate (downsample + blurV).
	SSAOBlurred,
	/// Premultiplied SSR generate / shared-size blur (rgb * confidence, confidence).
	SsrRaw,
	/// Horizontal SSR blur intermediate (same premul contract as SsrRaw).
	SsrBlurH,
	/// Blur-resolution dest when blur is coarser than generate (downsample + blurV).
	SsrBlurred,
	/// Scene-sized lit scene with SSAO, SSR and distance fog applied; feeds SMAA/blit/FSR.
	SceneComposedColor,
	/// Packed per-type range-ring union field (RGB = sensor / weapon / min-range).
	RangeRingSdf,
	/// Scratch depth for the range-ring cone Z-test (not sampled).
	RangeRingSdfDepth,
	/// Scene-sized lit scene with range-ring overlay applied; feeds SMAA/blit/FSR.
	RangeRingColor,
	/// Thickness of smoke in four depth slices, one per channel (`effects.atmosphereDivisor`)
	SmokeSlices,
	/// Lit color of smoke, weighted by its thickness, at half the size of the slices
	SmokeTint,
	/// Point lights on the haze, seen from above (`HAZE_LIGHT_SIZE` a side)
	HazeLight,
	/// Premultiplied smoke and haze (`effects.atmosphereDivisor`)
	AtmosphereColor,
	/// Bloom levels, 1/2 .. 1/64 of the scene
	BloomMip0,
	BloomMip1,
	BloomMip2,
	BloomMip3,
	BloomMip4,
	BloomMip5,
	/// Design Bay blur chain (title screen only): 1/8 of the scene (also the composite's glow), then 1/16, sampled by
	/// frosted-glass menu panels
	MenuBlur8,
	MenuBlur16,
	/// Design Bay shadow atlas (title screen only): the key light shadow, sampled as raw depth
	MenuShadowAtlas,
	/// Design Bay shadow atlas (title screen only): the sky-visibility ("dome") maps, sampled as raw depth
	MenuShadowDome,
	/// Design Bay sampleable scene depth (title screen only, for the depth of field and the detail pass)
	MenuSceneDepth,
	/// Design Bay depth of field output (title screen only)
	MenuDofColor,
	/// Design Bay depth of field, its out-of-focus field at half resolution (title screen only)
	MenuDofHalfColor,
	/// Design Bay depth of field, how the scene's colors vary in each 2x2 pixels (title screen only)
	MenuDofVariation,
	/// Design Bay depth of field, the largest blur in each 8x8 block of the scene, and how much its colors vary (title
	/// screen only)
	MenuDofTiles,
	/// Design Bay depth of field, the largest blur within reach of each 8x8 block of the scene, and how much the scene's
	/// colors vary there (title screen only)
	MenuDofReach,
	/// Design Bay key light beam's haze at half resolution (title screen only, the detail pass adds it)
	MenuHazeColor,
	/// Design Bay floor's shadows (the key light's and the sky visibility) at half resolution (title screen only)
	MenuFloorShadowColor,
	/// Design Bay lens dirt and anamorphic streaks at a quarter of the resolution (title screen only)
	MenuLensFx,
	/// Design Bay contact shading (its obscurance) at half resolution (title screen only)
	MenuContactShade,
	/// Design Bay detail pass output (title screen only)
	MenuDetailColor,
	/// Design Bay settled accumulation: the running mean of the still scene (title screen only)
	MenuAccumColor,
	/// Design Bay floor reflection (title screen only): the mirrored scene at half resolution (alpha codes its height),
	/// its depth, and its blur at a quarter
	MenuReflection,
	MenuReflectionDepth,
	MenuReflectionBlur,
	/// Design Bay anti-aliasing (title screen only): SMAA edges, blend weights, and the anti-aliased scene
	MenuSmaaEdges,
	MenuSmaaWeights,
	MenuSmaaColor,
	/// Design Bay's last frame, kept for the loading screen that follows the title (persistent: it outlives a resize)
	MenuHandoff,
	/// Display referred output of the tonemap pass, present only when the scene is HDR.
	TonemapColor,
	ShadowMap,
	SwapchainColor,
	SwapchainMSAAColor,
	SwapchainDepth,
	/// Array size and invalid id sentinel.
	Count
};

/// <summary>
/// Role of a pipeline surface (drives format defaults and layout/barrier hints).
/// </summary>
enum class PipelineSurfaceUsage : uint8_t
{
	ColorResolve,
	ColorMSAA,
	DepthStencil,
	DepthOnly,
	/// Swapchain / default framebuffer presentable color (not shader-sampled).
	SwapchainPresent,
};

inline bool isDepthUsage(PipelineSurfaceUsage usage)
{
	return usage == PipelineSurfaceUsage::DepthStencil
		|| usage == PipelineSurfaceUsage::DepthOnly;
}

/// How resolve derives width/height from sync inputs.
enum class SurfaceExtentPolicy : uint8_t
{
	MatchDrawable,
	MatchScene,
	/// sceneW/H divided by the owner effect's selected blur-resolution stage.
	MatchSceneDivided,
	/// sceneW/H divided by `effects.atmosphereDivisor` times the row's `extentDivisor`.
	MatchSceneAtmosphere,
	/// `HAZE_LIGHT_SIZE` a side
	HazeLight,
	ShadowMapSquare,
	/// `effects.menuShadowAtlasSize` a side
	MenuShadowAtlas,
	/// `effects.menuShadowAtlasSize` / 2 wide, `effects.menuShadowAtlasSize` high
	MenuShadowDome,
	/// `effects.menuHandoffWidth` x `effects.menuHandoffHeight`
	MenuHandoff,
};

/// Which stage of a scene effect's blur resolution `MatchSceneDivided` uses.
enum class BlurResolutionStage : uint8_t
{
	None,
	Generate,
	Blur,
};

/// Four texels per tile, for the 64 tiles in view
constexpr uint32_t HAZE_LIGHT_SIZE = 256;

/// Number of bloom levels (`PipelineSurfaceId::BloomMip0` ..)
constexpr uint32_t BLOOM_LEVELS = 6;

inline uint32_t divideSurfaceExtent(uint32_t size, uint32_t divisor)
{
	if (size == 0u)
	{
		return 0u;
	}
	if (divisor <= 1u)
	{
		return size; // identical to MatchScene - required for full-res SSAO
	}
	return std::max(size / divisor, 2u);
}

/// True when the resolved blur RT is strictly smaller than the generate RT.
/// Compare extents, not raw divisors: tiny scenes can clamp both to 2.
inline bool blurIsCoarser(uint32_t sceneW, uint32_t sceneH, const BlurResolution& resolution)
{
	return divideSurfaceExtent(sceneW, resolution.generateDivisor) > divideSurfaceExtent(sceneW, resolution.blurDivisor)
		|| divideSurfaceExtent(sceneH, resolution.generateDivisor) > divideSurfaceExtent(sceneH, resolution.blurDivisor);
}

/// How resolve derives MSAA sample count from sync inputs.
enum class SurfaceSamplePolicy : uint8_t
{
	One,
	SceneMsaa,
	SwapchainMsaa,
};

/// Which format source resolve uses (HW capability slot, present format, or companion).
enum class SurfaceFormatClass : uint8_t
{
	/// Scene referred color, everything up to and including the transparents.
	SceneColor,
	/// Display referred color, the presentation tail after the scene is tonemapped.
	/// Separate from SceneColor because SMAA and FSR need LDR input even when the scene is HDR.
	DisplayColor,
	DepthStencil,
	DepthSampled,
	PresentColor,
	MatchCompanion,
	/// Fixed two channel color (backends may widen where unsupported).
	FixedRG8,
	/// Fixed four channel color, independent of the negotiated scene format.
	FixedRGBA8,
	/// Fixed FORMAT_R8_UNORM (e.g. SSAO occlusion buffers).
	SingleChannelR8,
	/// Scene referred color with a full alpha channel: the scene format when it has one, else its nearest with one
	/// (FORMAT_R16G16B16A16_SFLOAT for FORMAT_B10G11R11_UFLOAT_PACK32 and, where it renders, for
	/// FORMAT_A2B10G10R10_UNORM_PACK32, whose alpha has only 2 bits, else FORMAT_RGBA8_UNORM_PACK8).
	SceneColorWithAlpha,
	/// FORMAT_R16G16B16A16_SFLOAT where it can be rendered to, else FORMAT_RGBA8_UNORM_PACK8.
	HalfFloatRGBA,
};

/// Abstract GPU usage flags the backend must honor when allocating.
enum class SurfaceGpuUsage : uint32_t
{
	None = 0,
	ColorAttachment = 1u << 0,
	DepthStencilAttachment = 1u << 1,
	Sampled = 1u << 2,
};

constexpr SurfaceGpuUsage operator|(SurfaceGpuUsage a, SurfaceGpuUsage b)
{
	return static_cast<SurfaceGpuUsage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr SurfaceGpuUsage operator&(SurfaceGpuUsage a, SurfaceGpuUsage b)
{
	return static_cast<SurfaceGpuUsage>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

constexpr bool hasFlag(SurfaceGpuUsage value, SurfaceGpuUsage flag)
{
	return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0u;
}

/// How resolve derives array layer count from sync inputs.
enum class SurfaceArrayLayerPolicy : uint8_t
{
	One,
	ShadowCascadeCount,
};

/// When resolve marks a catalog surface enabled for the current inputs.
enum class SurfaceEnablePolicy : uint8_t
{
	Always,
	SceneMsaaActive,
	SwapchainMsaaActive,
	ShadowCascadesNonZero,
	/// FSR 1.0 upscaling selected and the scene renders below the drawable size.
	FsrUpscaleActive,
	/// SMAA post processing enabled.
	SmaaActive,
	/// SMAA enabled and its blend output feeds a scaling pass instead of the swapchain.
	SmaaIntermediateActive,
	/// Scene color is a floating point format, so a tonemap target is needed.
	HdrSceneActive,
	/// Catalog row owned by a `ScenePostEffectId` (`sceneEffect`).
	ScenePostEffect,
	/// SSAO, SSR or fog is on.
	SceneComposeActive,
	/// Extra buffer when blur resolves smaller than generate (`blurOwner`).
	SeparateBlurBuffers,
	/// Contact-shadow lighting-prepare surfaces (`effects.contactShadows`).
	ContactShadows,
	/// Scene prepass depth/normals when `prepassNeeds` is not None.
	ScenePrepassActive,
	/// Scene prepass normals only when `prepassNeeds` includes Normals (example: SSAO).
	ScenePrepassNormalsActive,
	/// Bloom requested and the scene is HDR.
	BloomActive,
	/// The Design Bay blur chain is requested (title screen only).
	MenuBlurActive,
	/// The Design Bay shadow atlas is requested (title screen only).
	MenuShadowAtlasActive,
	/// The Design Bay depth of field is requested (title screen only).
	MenuDofActive,
	/// The Design Bay's beam haze at half resolution is requested, with the detail pass and the shadow atlas (title screen only).
	MenuHazeActive,
	/// The Design Bay's floor shadows at half resolution are requested, with the shadow atlas (title screen only).
	MenuFloorShadowActive,
	/// The Design Bay's lens effects at a quarter of the resolution are requested, with the blur chain (title screen only).
	MenuLensFxActive,
	/// The Design Bay's contact shading at half resolution is requested, with the detail pass (title screen only).
	MenuContactActive,
	/// The Design Bay's sampleable scene depth: the depth of field or the detail pass is requested (title screen only).
	MenuSceneDepthActive,
	/// The Design Bay detail pass is requested (title screen only).
	MenuDetailActive,
	/// The Design Bay settled accumulation is requested (title screen only).
	MenuAccumActive,
	/// The Design Bay glossy floor is requested (title screen only).
	MenuReflectionActive,
	/// The Design Bay anti-aliasing is requested (title screen only).
	MenuSmaaActive,
	/// The Design Bay's last frame is kept for the loading screen.
	MenuHandoffActive,
};

/// Whether a row is one slot of a temporal history pair.
enum class SurfaceHistoryPolicy : uint8_t
{
	None,
	/// Logical id named by blueprints. `historyPartner` holds the other slot.
	PingPong,
	/// Hidden second slot. Never named by blueprints; resolved through its logical row.
	PingPongPartner,
};

enum class HistorySlot : uint8_t { Current, Previous };

/// How the backend materializes the surface (allocate vs WSI import).
enum class SurfaceProvisionMode : uint8_t
{
	Allocate,
	WsiPresentColor,
	WsiPresentDepth,
};

/// Which GPU constructor the backend allocator uses when provisionMode == Allocate.
enum class SurfaceStorageKind : uint8_t
{
	None,                    // WSI rows; must be None if provisionMode != Allocate
	SampledColor2D,          // VkRenderedImage / GL color texture
	StorageColor2D,          // sampled color image that compute can write
	MsaaColorAttachment,     // Vk MSAA color image / GL MSAA color renderbuffer
	DepthStencilAttachment,  // Vk depth image / GL depth-stencil renderbuffer
	SampledDepthArray,       // VkDepthMapImage + cascade views / GL depth array + compare
	SampledDepth2D,          // 1x sampleable depth texture (attachment + sampled)
};

/// Whether a surface survives swapchain teardown/recreate.
enum class SurfaceLifetimePolicy : uint8_t
{
	SwapchainBound, // reset with swapchain (scene + present surfaces)
	Persistent,    // survives swapchain recreate (ShadowMap)
};

/// Static policy row for one PipelineSurfaceId (never holds runtime sizes/formats).
struct PipelineSurfaceCatalogEntry
{
	PipelineSurfaceUsage usage = PipelineSurfaceUsage::ColorResolve;
	SurfaceExtentPolicy extentPolicy = SurfaceExtentPolicy::MatchDrawable;
	SurfaceSamplePolicy samplePolicy = SurfaceSamplePolicy::One;
	SurfaceFormatClass formatClass = SurfaceFormatClass::SceneColor;
	SurfaceGpuUsage gpuUsage = SurfaceGpuUsage::None;
	SurfaceArrayLayerPolicy arrayLayerPolicy = SurfaceArrayLayerPolicy::One;
	SurfaceEnablePolicy enablePolicy = SurfaceEnablePolicy::Always;
	SurfaceProvisionMode provisionMode = SurfaceProvisionMode::Allocate;
	SurfaceStorageKind storageKind = SurfaceStorageKind::None;
	SurfaceLifetimePolicy lifetimePolicy = SurfaceLifetimePolicy::SwapchainBound;
	PipelineSurfaceId formatCompanion = PipelineSurfaceId::Count; // MatchCompanion only
	BlurResolutionStage blurResolutionStage = BlurResolutionStage::None;
	/// Owner used by ScenePostEffect enable policy (SSAO/SSR/Rings).
	ScenePostEffectId sceneEffect = ScenePostEffectId::Count;
	/// Owner used by SeparateBlurBuffers and divided blur extents.
	BlurOwnerId blurOwner = BlurOwnerId::None;
	/// Fixed divisor for `MatchSceneDivided` rows without a blur-resolution stage (bloom levels).
	uint32_t extentDivisor = 1;
	SurfaceHistoryPolicy historyPolicy = SurfaceHistoryPolicy::None;
	/// The other row of a PingPong / PingPongPartner pair. Count when historyPolicy is None.
	PipelineSurfaceId historyPartner = PipelineSurfaceId::Count;
};

/// Physical row for a logical surface, decided from its catalog entry. Non-history entries return
/// `logical` unchanged. Pure, so tests can drive it with synthetic entries.
PipelineSurfaceId historyPhysicalSurface(const PipelineSurfaceCatalogEntry& cat, PipelineSurfaceId logical,
	HistorySlot slot, uint32_t phase);
/// Catalog-lookup wrapper around the entry-based overload.
PipelineSurfaceId historyPhysicalSurface(PipelineSurfaceId logical, HistorySlot slot, uint32_t phase);
/// True for the logical row of a ping-pong pair (PingPong, not the hidden partner).
bool isHistorySurface(PipelineSurfaceId id);
/// True for the hidden partner row of a ping-pong pair.
bool isHistoryPartnerSurface(PipelineSurfaceId id);

/// One ping-pong pair the history registry tracks: the logical row and its hidden partner.
struct TrackedHistorySurface
{
	PipelineSurfaceId logical = PipelineSurfaceId::Count;
	PipelineSurfaceId partner = PipelineSurfaceId::Count;
};

/// Logical history surfaces in the catalog, paired with their hidden partner slots.
std::vector<TrackedHistorySurface> collectHistorySurfaces();

/// Read-only view of per-surface GPU object generations. `gfx_api::context` implements it
/// through its existing pipelineSurfaceGeneration() virtual; tests install a stub instead.
class SurfaceGenerationSource
{
public:
	virtual ~SurfaceGenerationSource() = default;
	virtual uint64_t pipelineSurfaceGeneration(PipelineSurfaceId id) const = 0;
};

/// Runtime identity produced by resolve; consumed by ensure / matches.
struct ResolvedSurfaceSpec
{
	PipelineSurfaceId id = PipelineSurfaceId::Count;
	PipelineSurfaceUsage usage = PipelineSurfaceUsage::ColorResolve;
	SurfaceProvisionMode provisionMode = SurfaceProvisionMode::Allocate;
	SurfaceStorageKind storageKind = SurfaceStorageKind::None;
	SurfaceGpuUsage gpuUsage = SurfaceGpuUsage::None;
	pixel_format format = pixel_format::invalid;
	uint32_t samples = 1;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t arrayLayers = 1;
	bool enabled = false;
	bool preserveIfDisabled = false; // keep GPU objects when disabled due to zero extent
};

/// Per-sync sizes, sample counts, cascade count, and present format from the backend.
struct PipelineSurfaceSyncInputs
{
	uint32_t drawableW = 0;
	uint32_t drawableH = 0;
	uint32_t sceneW = 0;
	uint32_t sceneH = 0;
	uint32_t shadowMapSize = 0;
	uint32_t numShadowCascades = 0;
	uint32_t sceneMsaaSamples = 1;
	uint32_t swapchainMsaaSamples = 1;
	pixel_format presentColorFormat = pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	bool fsr1SceneUpscale = false;
	/// Dynamic resolution keeps scene-sized intermediates alive even at a 1:1 scene size.
	bool sceneDynamicResolution = false;
	bool smaa = false;
	/// Scene color negotiated to a floating point format, so the scene needs tonemapping to display range.
	bool hdrScene = false;
	/// Allocated scene-effect catalog request (enable flags + SSAO divisors).
	SceneEffectSurfaces effects;
	/// Enabled post-effect prepass capabilities, plus the separated transparents depth need when any effect is enabled (`prepassNeeds(effects)`).
	PrepassNeed prepassNeeds = PrepassNeed::None;
};

/// Backend HW-negotiated formats for each SurfaceFormatClass capability slot.
struct SurfaceCapabilityHints
{
	pixel_format sceneColorFormat = pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	/// Format for the presentation tail, negotiated to the same format as the scene.
	pixel_format displayColorFormat = pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	pixel_format depthStencilFormat = pixel_format::FORMAT_D24_UNORM_S8;
	pixel_format depthSampledFormat = pixel_format::FORMAT_D24_UNORM_S8;
	/// FORMAT_R16G16B16A16_SFLOAT can be rendered to (single sampled).
	bool halfFloatColor = false;
};

constexpr size_t PIPELINE_SURFACE_COUNT = static_cast<size_t>(PipelineSurfaceId::Count);

using PipelineSurfaceCatalogTable = std::array<PipelineSurfaceCatalogEntry, PIPELINE_SURFACE_COUNT>;
using ResolvedSurfaceTable = std::array<ResolvedSurfaceSpec, PIPELINE_SURFACE_COUNT>;

/// Catalog policy row for `id`.
const PipelineSurfaceCatalogEntry& pipelineSurfaceCatalogEntry(PipelineSurfaceId id);
/// Full static catalog table.
const PipelineSurfaceCatalogTable& pipelineSurfaceCatalog();

/// Derive width/height from catalog extent policy and sync inputs.
/// Pass allocated sceneW/H for GPU image size, or used sceneW/H (dyn-res) for the execute viewport.
void resolveExtent(const PipelineSurfaceCatalogEntry& cat, const PipelineSurfaceSyncInputs& inputs,
	uint32_t& width, uint32_t& height);

inline std::pair<uint32_t, uint32_t> resolveCatalogExtent(PipelineSurfaceId id,
	const PipelineSurfaceSyncInputs& inputs)
{
	uint32_t w = 0;
	uint32_t h = 0;
	resolveExtent(pipelineSurfaceCatalogEntry(id), inputs, w, h);
	return {w, h};
}

/// Resolve catalog policies against sync inputs and HW capability hints.
ResolvedSurfaceTable resolvePipelineSurfaces(const PipelineSurfaceSyncInputs& inputs,
	const SurfaceCapabilityHints& caps);

/// Append all catalog IDs with the given lifetime policy (stable enum order).
void collectPipelineSurfaceIdsByLifetime(SurfaceLifetimePolicy policy,
	std::vector<PipelineSurfaceId>& out);

/// Per-id view held by `PipelineSurfaceStore` (non-owning texture pointer).
struct PipelineSurfaceSlotView
{
	ResolvedSurfaceSpec spec {};
	abstract_texture* texture = nullptr;
};

/// Backend port: GPU create/destroy only. Must not mutate the store directly.
struct SurfaceAllocator
{
	virtual ~SurfaceAllocator() = default;
	/// Allocate or import; on success set outTexture non-null. On failure leave outTexture null.
	virtual bool create(PipelineSurfaceId id, const ResolvedSurfaceSpec& spec,
		abstract_texture*& outTexture) = 0;
	/// Destroy GPU objects for id. texture may be null (no-op / clear orphans). Store clears its pointer after.
	virtual void destroy(PipelineSurfaceId id, abstract_texture* texture) = 0;
	/// Called once before any destroy in reset*/ensure mutate paths.
	/// Must clear pass-resource caches and *defer* framebuffer deletes (VK).
	/// Do not flush here - runtime ensure() is not GPU-idle. Hard-reset paths
	/// flush deferred FBs after idle (reset wrappers / swapchain teardown).
	virtual void prepareForSurfaceDestroy() = 0;
	/// Called once if any slot changed (create/destroy). Clear FBO/FB caches + bump epoch.
	virtual void onChanged() = 0;
};

/// Shared resolved-state table + ensure engine (texture ownership stays in the backend allocator).
///
/// Teardown contract:
/// - Store order: prepareForSurfaceDestroy() -> destroy GPU objects -> onChanged()
/// - prepare clears pass FB/FBO caches and defers FB deletes (VK); it does not flush
/// - Runtime ensure (not GPU-idle): defer FBs + defer attachment view/image/memory
/// - Hard reset (after waitForAllIdle): same store order; reset wrappers / swapchain
///   teardown flush deferred FBs; attachment images defer while buffering is live and
///   are freed on buffering destroy, or destroyed immediately once buffering is gone
/// Framebuffers/FBOs must not outlive the image views/attachments they reference.
class PipelineSurfaceStore
{
public:
	abstract_texture* get(PipelineSurfaceId id) const;
	/// Bumps on every successful create and every destroy, so a recreated image cannot match a previous one.
	uint64_t generation(PipelineSurfaceId id) const;
	const ResolvedSurfaceSpec& spec(PipelineSurfaceId id) const;
	bool has(PipelineSurfaceId id) const;
	PipelineSurfaceUsage usage(PipelineSurfaceId id) const;

	bool ensure(const ResolvedSurfaceTable& resolved, SurfaceAllocator& alloc);
	void resetAll(SurfaceAllocator& alloc);
	void resetIds(SurfaceAllocator& alloc, const PipelineSurfaceId* ids, size_t count);
	void resetIds(SurfaceAllocator& alloc, std::initializer_list<PipelineSurfaceId> ids)
	{
		resetIds(alloc, ids.begin(), ids.size());
	}
	void resetIds(SurfaceAllocator& alloc, const std::vector<PipelineSurfaceId>& ids)
	{
		resetIds(alloc, ids.data(), ids.size());
	}

private:
	std::array<PipelineSurfaceSlotView, PIPELINE_SURFACE_COUNT> _slots {};
	std::array<uint64_t, PIPELINE_SURFACE_COUNT> _generations {};

	void bumpGeneration(PipelineSurfaceId id);

	static bool matches(const PipelineSurfaceSlotView& slot, const ResolvedSurfaceSpec& spec);
};

} // namespace gfx_api
