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
/** @file blueprint.h
 * Topology-stable pass graph blueprint types, `BlueprintBuilder`, and `RecordFuncTable`.
 */

#pragma once

#include "render_pass.h"
#include "render_pass_id.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <optional>
using std::optional;
using std::nullopt;

namespace gfx_api
{

/// <summary>
/// Draw-callback registry keyed by stable pass identity (`PassId`).
///
/// Attaches record callbacks to passes without storing them in
/// `PassGraphTopologyBlueprint`, so topology can be cached, hashed,
/// rematerialized on resize, and debug-dumped independently of game draw code.
///
/// `BlueprintMaterializer` merges this table with the blueprint at
/// materialize time; `CachedRenderGraph` keeps it across rematerializations.
/// </summary>
struct RecordFuncTable
{
	/// Per `PassId` record callbacks. `BlueprintMaterializer` asserts if a blueprint
	/// pass has an empty slot; execute still skips empty funcs as a last resort.
	std::array<RenderPassDesc::RecordFunc, static_cast<size_t>(PassId::Count)> funcs{};

	/// Register the draw callback for a pass slot.
	void set(PassId id, RenderPassDesc::RecordFunc func)
	{
		funcs[static_cast<size_t>(id)] = std::move(func);
	}
};

/// <summary>
/// Declarative attachment slot for a blueprint pass (load/store/clear), before GPU textures exist.
///
/// Describes *what kind* of attachment to bind, not a resolved `AttachmentDesc`.
/// `BlueprintMaterializer` turns each slot into a concrete texture using the current
/// `RenderTopologySnapshot` (pipeline surfaces only).
/// </summary>
struct BlueprintAttachment
{
	/// How the materializer resolves this slot to a texture.
	enum class Target : uint8_t
	{
		/// Named surface from `PipelineSurfaceId` (scene, swapchain, shadow map, …).
		PipelineSurface,
	};

	Target target = Target::PipelineSurface;
	/// Used when `target == PipelineSurface`.
	PipelineSurfaceId surfaceId = PipelineSurfaceId::SceneColor;
	AttachmentLoadOp loadOp = AttachmentLoadOp::Clear;
	AttachmentStoreOp storeOp = AttachmentStoreOp::Store;
	/// Shadow-map cascade layer; only for depth pipeline surfaces that use array layers.
	optional<uint32_t> arrayLayer;
	ClearValue clearValue = ClearValue::colorClear();
};

/// <summary>
/// Cross-pass read dependency declared in topology form (producer `PassId`, not pass index).
///
/// At materialize time, `BlueprintMaterializer` maps `producerPass` to the producer's
/// runtime `PassHandle` and emits a `ReadDesc` on the consumer pass. The compiler /
/// backend use that to insert barriers and to resolve inputs in `RenderPassContext`.
///
/// With `earlierFrameSurface`, the read is of what that pipeline surface holds from an earlier frame
/// (no pass of this graph writes it): the materializer emits an `ExplicitTexture` read of it, which the
/// backend transitions from its runtime-tracked layout.
/// </summary>
struct BlueprintReadEdge
{
	/// A pipeline surface written by an earlier frame (the producer fields are then unused).
	optional<PipelineSurfaceId> earlierFrameSurface;
	/// Stable identity of the pass that wrote the attachment being read.
	PassId producerPass = PassId::Count;
	/// Which output of the producer (color, depth, resolve, …).
	AttachmentRole producerRole = AttachmentRole::PrimaryColor;
	/// Index into the producer's `colorAttachments` when `producerRole == Color`.
	uint32_t attachmentIndex = 0;
};

/// <summary>
/// Rule for choosing pass viewport width/height at materialize time.
///
/// Blueprint stores the rule only; pixel sizes come from `RenderTopologySnapshot`
/// (`drawableW`/`drawableH`, `sceneW`/`sceneH`, or shadow-map dimensions), except
/// `ColorTarget` which uses the primary color attachment's allocated size.
/// </summary>
enum class ViewportRule : uint8_t
{
	/// Swapchain / drawable size (`drawableW` x `drawableH`).
	Drawable,
	/// Offscreen scene color target size (`sceneW` x `sceneH`).
	SceneColorTarget,
	/// Primary color attachment's resolved size (SSAO generate/blur at scene / divisor).
	ColorTarget,
	/// Shadow cascade map size; use `BlueprintPass::viewportCascadeIndex` to pick the cascade.
	DepthCascade,
	/// Depth attachment's resolved size (depth-only passes into a non-cascade surface, ex. the Design Bay shadow atlas).
	DepthTarget,
};

/// Pipeline-surface subresource a compute pass samples or stores into.
struct BlueprintComputeImage
{
	PipelineSurfaceId surface = PipelineSurfaceId::Count;
	uint32_t arrayLayer = 0;
	uint32_t mipLevel = 0;
	/// Bind the Previous slot of a PingPong surface (frame N-1 contents).
	bool history = false;
};

/// Graphics-pass sample of a PingPong surface's Previous slot. There is no in-graph producer:
/// the previous frame wrote it.
struct BlueprintHistoryRead
{
	PipelineSurfaceId surface = PipelineSurfaceId::Count;
	uint32_t arrayLayer = 0;
};

/// <summary>
/// One node in the pass graph: attachments, viewport rule, and inbound read edges.
///
/// Carries a stable `PassId` and debug name but no draw callbacks (those live in
/// `RecordFuncTable`). Becomes one `RenderPassDesc` when materialized.
/// </summary>
struct BlueprintPass
{
	/// Stable pass identity; used to look up `RecordFuncTable` entries.
	PassId id = PassId::Count;
	PassKind kind = PassKind::Graphics;
	std::string debugName;
	std::vector<BlueprintComputeImage> sampledInputs;
	std::vector<BlueprintComputeImage> storageImages;
	std::vector<BlueprintAttachment> colorAttachments;
	optional<BlueprintAttachment> depthAttachment;
	optional<BlueprintAttachment> resolveAttachment;
	ViewportRule viewportRule = ViewportRule::Drawable;
	/// Cascade index when `viewportRule == DepthCascade`.
	uint32_t viewportCascadeIndex = 0;
	/// Producer passes this pass reads from (compile-time topology edges).
	std::vector<BlueprintReadEdge> reads;
	/// Graphics-only samples of a PingPong surface's Previous slot. Appended after `reads`
	/// when the pass is materialized.
	std::vector<BlueprintHistoryRead> historyReads;
};

/// <summary>
/// Immutable pass-graph topology: pass list, attachments, and read edges only.
///
/// Contains no lambdas, viewport pixel sizes, or backend handles. Built from
/// `RenderTopologySnapshot` (see `fromSnapshot`) or `BlueprintBuilder`, then cached
/// by `topologyHash` in `CachedRenderGraph`. Rematerialized separately when
/// `materializeHash` changes (resize, SSAO divisors, backend epoch).
/// </summary>
class PassGraphTopologyBlueprint
{
public:
	/// Ordered pass sequence for this frame topology.
	const std::vector<BlueprintPass>& passes() const { return _passes; }
	/// Whether this topology contains a pass with `id`.
	inline bool containsPass(PassId id) const
	{
		return id < PassId::Count && _passPresence.test(static_cast<size_t>(id));
	}
	/// Hash of pass ids, attachment layout, reads, and viewport rules (not dimensions).
	uint64_t topologyHash() const;
	/// True when any pass samples a Previous slot. Cached graphs then keep one variant per phase.
	bool usesHistory() const { return _usesHistory; }

	/// Build the standard topology for a screen kind / feature set (see frame_blueprint.cpp).
	static PassGraphTopologyBlueprint fromSnapshot(const struct RenderTopologySnapshot& snapshot);

private:
	friend class BlueprintBuilder;
	std::vector<BlueprintPass> _passes;
	std::bitset<static_cast<size_t>(PassId::Count)> _passPresence;
	bool _usesHistory = false;
};

/// Human-readable dump of pass order, attachments, and read edges (debug logging).
std::string dumpBlueprint(const PassGraphTopologyBlueprint& blueprint);

/// Ordered `PassId` sequence of `blueprint` (stable identity, not debug names).
std::vector<PassId> blueprintPassIds(const PassGraphTopologyBlueprint& blueprint);

/// <summary>
/// Fluent builder for `PassGraphTopologyBlueprint` (structure only).
///
/// Call `beginPass`, attach color/depth/resolve slots, set viewport rule and
/// `readFrom` edges, then `build()`. Used by frame blueprint helpers and custom
/// topology setup; does not register `RecordFuncTable` callbacks.
/// </summary>
class BlueprintBuilder
{
public:
	/// Start a new pass; subsequent calls append to this pass until the next `beginPass`.
	BlueprintBuilder& beginPass(PassId id, std::string debugName);
	/// Start a compute pass. It has no color, depth, or resolve attachments.
	BlueprintBuilder& beginComputePass(PassId id, std::string debugName);
	BlueprintBuilder& readSampled(PipelineSurfaceId surface, uint32_t arrayLayer = 0, uint32_t mipLevel = 0);
	/// Sample last frame's contents of a PingPong surface.
	/// Compute: appends a sampled input. Graphics: appends a read after this pass's readFrom edges.
	/// A writer of the surface's Current slot must exist in the same blueprint.
	BlueprintBuilder& readHistory(PipelineSurfaceId surface, uint32_t arrayLayer = 0);
	BlueprintBuilder& useStorageImage(PipelineSurfaceId surface, uint32_t arrayLayer = 0, uint32_t mipLevel = 0);
	/// Add a color attachment bound to a pipeline surface.
	BlueprintBuilder& color(PipelineSurfaceId surface, AttachmentLoadOp load, AttachmentStoreOp store,
		ClearValue clear = ClearValue::colorClear());
	/// Add a depth attachment; `arrayLayer` selects a shadow-map cascade slice when needed.
	BlueprintBuilder& depth(PipelineSurfaceId surface, AttachmentLoadOp load, AttachmentStoreOp store,
		optional<uint32_t> arrayLayer = nullopt,
		ClearValue clear = ClearValue::depthStencilClear());
	/// Add an MSAA resolve target attachment.
	BlueprintBuilder& resolve(PipelineSurfaceId surface, AttachmentLoadOp load, AttachmentStoreOp store,
		ClearValue clear = ClearValue::colorClear());
	/// Set viewport sizing rule for the current pass.
	BlueprintBuilder& viewport(ViewportRule rule, uint32_t cascadeIndex = 0);
	/// Declare that the current pass reads an output from a prior pass (by `PassId`).
	BlueprintBuilder& readFrom(PassId producer, AttachmentRole role = AttachmentRole::PrimaryColor,
		uint32_t attachmentIndex = 0);
	/// Declare that the current pass reads what `surface` holds from an earlier frame. No pass of the graph may
	/// write `surface`. Whether it still holds what was written is the caller's to know
	/// (`context::pipelineSurfaceGeneration`).
	BlueprintBuilder& readEarlierFrame(PipelineSurfaceId surface);

	/// Finish building; invalidates the builder's current-pass cursor.
	PassGraphTopologyBlueprint build();

private:
	std::vector<BlueprintPass> _passes;
	BlueprintPass* _current = nullptr;
};

/// Append the standard offscreen scene pass (MSAA or single-sample) to `builder`.
void addScenePassToBuilder(BlueprintBuilder& builder, PassId id, bool sceneMsaa,
	uint32_t numShadowCascades, bool readContactShadows = false);
/// Append the forward transparent pass after opaque post-effects.
void addSceneTransparentPassToBuilder(BlueprintBuilder& builder, PipelineSurfaceId incomingColor,
	uint32_t numShadowCascades);
/// Append a swapchain-target pass (MSAA resolve when enabled) with shared depth setup.
void addSwapchainPassToBuilder(BlueprintBuilder& builder, PassId id, std::string debugName,
	bool swapchainMsaa, AttachmentLoadOp colorLoad,
	optional<AttachmentLoadOp> depthLoadOverride = nullopt);

} // namespace gfx_api
