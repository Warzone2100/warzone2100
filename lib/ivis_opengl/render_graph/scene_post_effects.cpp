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
/** @file scene_post_effects.cpp
 * Post-effect registry, prepare-pass emitters, and generic apply-pass emission.
 */

#include "scene_post_effects.h"
#include "separable_blur_prepare.h"

#include "lib/framework/wzapp.h"

#include <algorithm>
#include <vector>

namespace gfx_api
{

namespace
{

void emitSsaoPreparePasses(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot)
{
	const ClearValue ssaoUnoccludedClear = ClearValue::colorClear(1.f, 1.f, 1.f, 1.f);

	builder.beginPass(PassId::SSAOGenerate, "SSAOGenerate")
		.color(PipelineSurfaceId::SSAORaw, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, ssaoUnoccludedClear)
		.viewport(ViewportRule::ColorTarget)
		.readFrom(PassId::ScenePrepass, AttachmentRole::Depth) // 0: prepass depth
		.readFrom(PassId::ScenePrepass, AttachmentRole::Color, /*attachmentIndex=*/0); // 1: prepass normals

	emitSeparableBlurPasses(builder, snapshot, {
		PassId::SSAOGenerate, PassId::SSAODownsample, PassId::SSAOBlurH, PassId::SSAOBlurV,
		PipelineSurfaceId::SSAORaw, PipelineSurfaceId::SSAOBlurH, PipelineSurfaceId::SSAOBlurred,
		"SSAODownsample", "SSAOBlurH", "SSAOBlurV", ssaoUnoccludedClear,
		RenderFeatures::SSAODownsample,
	});
}

void emitSsrPreparePasses(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot)
{
	const ClearValue noReflection = ClearValue::colorClear(0.f, 0.f, 0.f, 0.f);

	builder.beginPass(PassId::SSRGenerate, "SSRGenerate")
		.color(PipelineSurfaceId::SsrRaw, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store, noReflection)
		.viewport(ViewportRule::ColorTarget)
		.readFrom(PassId::ScenePrepass, AttachmentRole::Depth) // 0: prepass depth
		.readFrom(PassId::ScenePrepass, AttachmentRole::Color, /*attachmentIndex=*/0) // 1: prepass normals
		.readFrom(PassId::ScenePass, AttachmentRole::PrimaryColor); // 2: opaque scene

	emitSeparableBlurPasses(builder, snapshot, {
		PassId::SSRGenerate, PassId::SSRDownsample, PassId::SSRBlurH, PassId::SSRBlurV,
		PipelineSurfaceId::SsrRaw, PipelineSurfaceId::SsrBlurH, PipelineSurfaceId::SsrBlurred,
		"SSRDownsample", "SSRBlurH", "SSRBlurV", noReflection,
		RenderFeatures::SSRDownsample,
		AttachmentLoadOp::DontCare,
	});
}

void emitAtmospherePreparePasses(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot)
{
	const ClearValue nothing = ClearValue::colorClear(0.f, 0.f, 0.f, 0.f);

	builder.beginPass(PassId::SmokeSlices, "SmokeSlices")
		.color(PipelineSurfaceId::SmokeSlices, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, nothing)
		.viewport(ViewportRule::ColorTarget)
		.readFrom(PassId::ScenePrepass, AttachmentRole::Depth); // 0: prepass depth

	builder.beginPass(PassId::SmokeTint, "SmokeTint")
		.color(PipelineSurfaceId::SmokeTint, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, nothing)
		.viewport(ViewportRule::ColorTarget);

	if (snapshot.sceneEffects.battleHaze)
	{
		builder.beginPass(PassId::HazeLight, "HazeLight")
			.color(PipelineSurfaceId::HazeLight, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, nothing)
			.viewport(ViewportRule::ColorTarget);
	}

	builder.beginPass(PassId::AtmosphereShade, "AtmosphereShade")
		.color(PipelineSurfaceId::AtmosphereColor, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, nothing)
		.viewport(ViewportRule::ColorTarget)
		.readFrom(PassId::ScenePrepass, AttachmentRole::Depth) // 0: prepass depth
		.readFrom(PassId::SmokeSlices, AttachmentRole::PrimaryColor) // 1: smoke slices
		.readFrom(PassId::SmokeTint, AttachmentRole::PrimaryColor); // 2: smoke tint
	if (snapshot.sceneEffects.battleHaze)
	{
		builder.readFrom(PassId::HazeLight, AttachmentRole::PrimaryColor); // 3: haze light
	}
}

void emitRangeRingPreparePasses(BlueprintBuilder& builder, const RenderTopologySnapshot&)
{
	static constexpr ClearValue SDF_UNCOVERED = ClearValue::colorClear(1.f, 1.f, 1.f, 1.f);

	// Scratch depth is cleared per pass so sensor/weapon/min do not occlude each other.
	builder.beginPass(PassId::RangeRingSdfSensor, "RangeRingSdfSensor")
		.color(PipelineSurfaceId::RangeRingSdf, AttachmentLoadOp::Clear, AttachmentStoreOp::Store, SDF_UNCOVERED)
		.depth(PipelineSurfaceId::RangeRingSdfDepth, AttachmentLoadOp::Clear, AttachmentStoreOp::DontCare)
		.viewport(ViewportRule::SceneColorTarget);

	builder.beginPass(PassId::RangeRingSdfWeapon, "RangeRingSdfWeapon")
		.color(PipelineSurfaceId::RangeRingSdf, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
		.depth(PipelineSurfaceId::RangeRingSdfDepth, AttachmentLoadOp::Clear, AttachmentStoreOp::DontCare)
		.viewport(ViewportRule::SceneColorTarget);

	builder.beginPass(PassId::RangeRingSdfMin, "RangeRingSdfMin")
		.color(PipelineSurfaceId::RangeRingSdf, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
		.depth(PipelineSurfaceId::RangeRingSdfDepth, AttachmentLoadOp::Clear, AttachmentStoreOp::DontCare)
		.viewport(ViewportRule::SceneColorTarget);
}

} // anonymous namespace

bool effectEnabled(const RenderTopologySnapshot& snapshot, ScenePostEffectId id)
{
	return snapshot.sceneEffects.enabled(id);
}

namespace
{

template <typename Enabled>
PrepassNeed unionPrepassNeeds(Enabled&& enabled)
{
	PrepassNeed needs = PrepassNeed::None;
	for (const ScenePostEffectDesc& effect : kScenePostEffects)
	{
		if (enabled(effect.id))
		{
			needs = needs | effect.prepassNeed;
		}
	}
	return needs;
}

template <typename Enabled>
bool anyEffectEnabled(Enabled&& enabled)
{
	for (const ScenePostEffectDesc& effect : kScenePostEffects)
	{
		if (enabled(effect.id))
		{
			return true;
		}
	}
	return false;
}

// These arrays own the storage viewed by ScenePostEffectDesc::applyReads.
static constexpr auto kSsaoApplyReads = std::array{
	ScenePostEffectRead::incomingColor(),
	ScenePostEffectRead::passOutput(PassId::SSAOBlurV),
	ScenePostEffectRead::passOutput(PassId::ScenePrepass, AttachmentRole::Color, 0),
};

static constexpr auto kSsrApplyReads = std::array{
	ScenePostEffectRead::incomingColor(),
	ScenePostEffectRead::passOutput(PassId::SSRBlurV),
	ScenePostEffectRead::passOutput(PassId::ScenePrepass, AttachmentRole::Color, 0),
	ScenePostEffectRead::passOutput(PassId::ScenePrepass, AttachmentRole::Depth),
};

static constexpr auto kFogApplyReads = std::array{
	ScenePostEffectRead::incomingColor(),
	ScenePostEffectRead::passOutput(PassId::ScenePrepass, AttachmentRole::Depth),
};

static constexpr auto kAtmosphereApplyReads = std::array{
	ScenePostEffectRead::passOutput(PassId::AtmosphereShade),
	ScenePostEffectRead::passOutput(PassId::ScenePrepass, AttachmentRole::Depth),
};

static constexpr auto kRangeRingApplyReads = std::array{
	ScenePostEffectRead::incomingColor(),
	ScenePostEffectRead::passOutput(PassId::ScenePrepass, AttachmentRole::Depth),
	ScenePostEffectRead::passOutput(PassId::RangeRingSdfMin),
};

} // anonymous namespace

bool anyScenePostEffectEnabled(const RenderTopologySnapshot& snapshot)
{
	return anyEffectEnabled([&](ScenePostEffectId id) { return effectEnabled(snapshot, id); });
}

bool anyScenePostEffectEnabled(const SceneEffectSurfaces& cfg)
{
	return anyEffectEnabled([&](ScenePostEffectId id) { return cfg.enabled(id); });
}

PrepassNeed prepassNeeds(const RenderTopologySnapshot& snapshot)
{
	PrepassNeed needs = unionPrepassNeeds([&](ScenePostEffectId id) { return effectEnabled(snapshot, id); });
	if (anyScenePostEffectEnabled(snapshot))
	{
		// A post-effect sits between opaque ScenePass and the transparents, so the blueprint separates them into SceneTransparent,
		// which depth-tests forward transparents against the single-sample prepass depth.
		// (With no effect enabled, the passes fuse - transparents draw in ScenePass - and no prepass is required at all.)
		needs = needs | PrepassNeed::Depth;
	}
	needs = needs | snapshot.sceneEffects.contactPrepassNeed();
	if (snapshot.sceneEffects.particles)
	{
		// The particle pass depth-tests against the single-sample prepass depth (whatever the scene's MSAA)
		needs = needs | PrepassNeed::Depth;
	}
	return needs;
}

PrepassNeed prepassNeeds(const SceneEffectSurfaces& cfg)
{
	// Keep surface allocation in lockstep with the in-game blueprint requirement above.
	PrepassNeed needs = unionPrepassNeeds([&](ScenePostEffectId id) { return cfg.enabled(id); });
	if (anyScenePostEffectEnabled(cfg) || cfg.particles)
	{
		needs = needs | PrepassNeed::Depth;
	}
	needs = needs | cfg.contactPrepassNeed();
	return needs;
}

/// Emit the apply pass that the enabled effects in [first, last) share. Returns the pass and its output.
static ScenePostEffectsOutput emitApplyPass(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot,
	const ScenePostEffectDesc* first, const ScenePostEffectDesc* last, const ScenePostEffectsOutput& incoming)
{
	const char* debugName = first->applyDebugName != nullptr ? first->applyDebugName : "ScenePostEffect";
	const bool blendsOntoIncoming = first->applyOutput == PipelineSurfaceId::Count;
	const PipelineSurfaceId surface = blendsOntoIncoming ? incoming.surface : first->applyOutput;

	builder.beginPass(first->applyPass, debugName)
		.color(surface, blendsOntoIncoming ? AttachmentLoadOp::Load : AttachmentLoadOp::DontCare, AttachmentStoreOp::Store)
		.viewport(ViewportRule::SceneColorTarget);

	std::vector<ScenePostEffectRead> emitted;
	for (const ScenePostEffectDesc* effect = first; effect != last; ++effect)
	{
		if (!effectEnabled(snapshot, effect->id))
		{
			continue;
		}
		ASSERT(effect->applyOutput == first->applyOutput, "emitApplyPass: the effects of %s name different outputs", debugName);
		for (const ScenePostEffectRead& read : effect->applyReads)
		{
			if (std::find(emitted.begin(), emitted.end(), read) != emitted.end())
			{
				continue;
			}
			emitted.push_back(read);
			switch (read.source)
			{
			case ScenePostEffectRead::Source::IncomingColor:
				ASSERT(!blendsOntoIncoming, "emitApplyPass: %s reads the color it blends onto", debugName);
				builder.readFrom(incoming.color, AttachmentRole::PrimaryColor, 0);
				break;
			case ScenePostEffectRead::Source::PassOutput:
				ASSERT(read.edge.producerPass != PassId::Count,
					"emitApplyPass: fixed read has no producer (%s)", debugName);
				ASSERT(read.edge.attachmentIndex == 0 || read.edge.producerRole == AttachmentRole::Color,
					"emitApplyPass: attachment index is only valid for Color reads (%s)", debugName);
				builder.readFrom(read.edge.producerPass, read.edge.producerRole, read.edge.attachmentIndex);
				break;
			}
		}
	}
	return {first->applyPass, surface};
}

ScenePostEffectsOutput emitScenePostEffects(BlueprintBuilder& builder, const RenderTopologySnapshot& snapshot,
	PassId opaqueScene, PipelineSurfaceId opaqueSceneSurface)
{
	ScenePostEffectsOutput output = {opaqueScene, opaqueSceneSurface};
	const ScenePostEffectDesc* const end = kScenePostEffects.data() + kScenePostEffects.size();
	for (const ScenePostEffectDesc* first = kScenePostEffects.data(); first != end;)
	{
		// [first, last) will share an apply pass, so all of their prepare passes come before it
		const ScenePostEffectDesc* last = first;
		bool anyEnabled = false;
		for (; last != end && last->applyPass == first->applyPass; ++last)
		{
			if (!effectEnabled(snapshot, last->id))
			{
				continue;
			}
			anyEnabled = true;
			if (last->emitPreparePasses)
			{
				last->emitPreparePasses(builder, snapshot);
			}
		}
		if (anyEnabled && first->applyPass != PassId::Count)
		{
			output = emitApplyPass(builder, snapshot, first, last, output);
		}
		first = last;
	}
	return output;
}

const std::array<ScenePostEffectDesc, static_cast<size_t>(ScenePostEffectId::Count)> kScenePostEffects = {{
	{
		.id = ScenePostEffectId::Ssao,
		.prepassNeed = PrepassNeed::Depth | PrepassNeed::Normals,
		.emitPreparePasses = emitSsaoPreparePasses,
		.applyPass = PassId::SceneCompose,
		.applyDebugName = "SceneCompose",
		.applyOutput = PipelineSurfaceId::SceneComposedColor,
		.applyReads = kSsaoApplyReads,
	},
	{
		.id = ScenePostEffectId::Ssr,
		.prepassNeed = PrepassNeed::Depth | PrepassNeed::Normals,
		.emitPreparePasses = emitSsrPreparePasses,
		.applyPass = PassId::SceneCompose,
		.applyDebugName = "SceneCompose",
		.applyOutput = PipelineSurfaceId::SceneComposedColor,
		.applyReads = kSsrApplyReads,
	},
	{
		.id = ScenePostEffectId::Fog,
		.prepassNeed = PrepassNeed::Depth,
		.applyPass = PassId::SceneCompose,
		.applyDebugName = "SceneCompose",
		.applyOutput = PipelineSurfaceId::SceneComposedColor,
		.applyReads = kFogApplyReads,
	},
	{
		// Before the range rings, so that smoke doesn't hide them
		.id = ScenePostEffectId::Atmosphere,
		.prepassNeed = PrepassNeed::Depth,
		.emitPreparePasses = emitAtmospherePreparePasses,
		.applyPass = PassId::AtmosphereApply,
		.applyDebugName = "AtmosphereApply",
		.applyReads = kAtmosphereApplyReads,
	},
	{
		.id = ScenePostEffectId::RangeRings,
		.prepassNeed = PrepassNeed::Depth,
		.emitPreparePasses = emitRangeRingPreparePasses,
		.applyPass = PassId::RangeRingComposite,
		.applyDebugName = "RangeRingComposite",
		.applyOutput = PipelineSurfaceId::RangeRingColor,
		.applyReads = kRangeRingApplyReads,
	},
}};

} // namespace gfx_api
