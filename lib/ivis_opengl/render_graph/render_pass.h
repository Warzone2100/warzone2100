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
/** @file render_pass.h
 * `RenderPassDesc`, read descriptors, and `RenderPassContext` for graph pass recording.
 */

#pragma once

#include "attachment.h"
#include "pipeline_surfaces.h"
#include "render_pass_id.h"
#include "history_registry.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <optional>
using std::optional;
using std::nullopt;

namespace gfx_api
{

struct abstract_texture;
struct buffer;

/// Whether a pass records draws or a compute dispatch.
enum class PassKind : uint8_t
{
	Graphics,
	Compute,
};

/// Image subresource a compute pass samples or stores into.
struct ComputeImageUse
{
	abstract_texture* texture = nullptr;
	uint32_t arrayLayer = 0;
	uint32_t mipLevel = 0;
	bool isDepth = false;
	/// Bind the Previous slot. `texture` is already the physical image for this phase.
	bool history = false;
	/// Logical ping-pong surface when this image is one of its slots.
	optional<PipelineSurfaceId> logicalSurface;
};

/// Storage buffer a compute pass binds.
struct ComputeBufferUse
{
	buffer* buf = nullptr;
};

/// Runtime index of a pass within a materialized `vector<RenderPassDesc>` (execution order).
using PassHandle = size_t;
static constexpr PassHandle INVALID_PASS_HANDLE = ~PassHandle(0);

/// <summary>
/// Which producer attachment a pass read refers to when `ReadSource::PassOutput`.
/// </summary>
enum class AttachmentRole : uint8_t
{
	/// Resolve target if MSAA resolve exists, else `colorAttachments[0]`.
	PrimaryColor,
	/// `colorAttachments[attachmentIndex]`.
	Color,
	/// `depthAttachment` (includes `arrayLayer` from producer).
	Depth,
	/// `resolveAttachment`.
	Resolve,
	/// `storageImages[attachmentIndex]` written by a compute pass.
	Storage,
};

/// <summary>
/// How a `ReadDesc` input is resolved at compile / materialize time.
/// </summary>
enum class ReadSource : uint8_t
{
	/// Direct `abstract_texture*` on the read descriptor.
	ExplicitTexture,
	/// Output of a prior pass in the same graph (`producerPass` + `AttachmentRole`).
	PassOutput,
};

/// <summary>
/// Declared input dependency for a pass (compile resolves to textures + layouts).
/// </summary>
struct ReadDesc
{
	ReadSource source = ReadSource::ExplicitTexture;
	/// Used when `source == ExplicitTexture`.
	abstract_texture* texture = nullptr;
	/// The pipeline surface `texture` is, when it is one (ex. a surface an earlier frame wrote).
	optional<PipelineSurfaceId> pipelineSurfaceId;
	/// Used when `source == PassOutput` (materializer maps from `PassId` to this handle).
	PassHandle producerPass = INVALID_PASS_HANDLE;
	AttachmentRole producerRole = AttachmentRole::PrimaryColor;
	uint32_t attachmentIndex = 0;
	optional<uint32_t> arrayLayer;
	optional<uint32_t> mipLevel;
	/// Sample the Previous slot. The texture is the physical image for this phase.
	bool history = false;
	/// Logical ping-pong surface. Set for history reads; unset for other explicit textures.
	optional<PipelineSurfaceId> logicalSurface;
};

/// One ping-pong surface a pass reads (previous slot) or writes (current slot).
/// The history registry turns this into acquireHistory / peekHistory.
struct PassHistoryBinding
{
	PipelineSurfaceId logical = PipelineSurfaceId::Count;
	bool readsPrevious = false;
	bool writesCurrent = false;
};

/// <summary>
/// Compile-time resolved read: concrete texture, subresource, and depth flag for barriers.
/// </summary>
struct ResolvedRead
{
	abstract_texture* texture = nullptr;
	uint32_t arrayLayer = 0;
	uint32_t mipLevel = 0;
	bool isDepth = false;
	/// Previous-slot sample. Copied from `ReadDesc::history` for explicit history reads.
	bool history = false;
	/// Producer pipeline surface when `source == PassOutput`. For an explicit history read, the logical ping-pong
	/// surface, else `ReadDesc::pipelineSurfaceId`.
	optional<PipelineSurfaceId> pipelineSurfaceId;
};

class RenderPassContext;

/// <summary>
/// Fully materialized render pass: GPU attachments, viewport, reads, and record callback.
///
/// Output of `BlueprintMaterializer`; consumed by `compilePassGraph` and
/// `executeCompiledRenderGraph`. `passId` retains stable `PassId` for debugging and callbacks.
/// </summary>
struct RenderPassDesc
{
	std::string debugName;
	PassKind kind = PassKind::Graphics;

	/// Records draw calls for this pass; must only call gfx_api bind/draw while the pass is active.
	using RecordFunc = std::function<void(const RenderPassContext&)>;
	/// Draw callback; often populated from `RecordFuncTable` at materialize time.
	RecordFunc recordFunc;

	std::vector<AttachmentDesc> colorAttachments;
	optional<AttachmentDesc> depthAttachment;
	optional<AttachmentDesc> resolveAttachment;
	optional<std::pair<uint32_t, uint32_t>> viewportSize;
	std::vector<ReadDesc> reads;
	/// Ping-pong surfaces this pass reads or writes. Empty when the pass does not touch history.
	std::vector<PassHistoryBinding> histories;
	std::vector<ComputeImageUse> sampledInputs;
	std::vector<ComputeImageUse> storageImages;
	std::vector<ComputeBufferUse> storageBuffers;
	/// Stable pass identity; `PassId::Count` means unset.
	/// A hand-built compute desc may use `Count`. Blueprint materialize still rejects it.
	PassId passId = PassId::Count;

	void addStorageBuffer(buffer* buf);
};

/// <summary>
/// Per-pass data passed to `RecordFunc` callbacks after reads are compile-resolved.
///
/// ScenePass contract: when shadow cascades > 0, `reads[i]` is cascade `i` Depth
/// (`PassOutput`); all share the same ShadowMap array texture - bind once via
/// `getRead(0)`. When cascades == 0, `readCount() == 0`.
/// </summary>
class RenderPassContext
{
public:
	RenderPassContext(const RenderPassDesc& desc, std::vector<ResolvedRead> resolvedReads);

	/// Number of compile-resolved reads (matches `RenderPassDesc::reads` size on success).
	size_t readCount() const { return _resolvedReads.size(); }
	/// Resolved input texture for `reads[index]` (barriers already emitted).
	abstract_texture* getRead(size_t index) const;
	/// Full resolved read metadata (texture + layer/mip/depth flag).
	const ResolvedRead& resolvedRead(size_t index) const;

	/// Number of tracked color writes (`RenderPassDesc::colorAttachments`).
	size_t writeCount() const { return _desc.colorAttachments.size(); }
	/// Color write texture (null if unresolved or out of range). Parallel to `getRead`.
	abstract_texture* getWrite(size_t index = 0) const;
	abstract_texture* getSampledInput(size_t index) const;
	abstract_texture* getStorageImage(size_t index) const;
	buffer* getStorageBuffer(size_t index) const;
	/// Full tracked color-write attachment (texture + load/store + `pipelineSurfaceId`).
	const AttachmentDesc& writeAttachment(size_t index = 0) const;
	/// Catalog id of the tracked color write; unset if the write is not a pipeline surface.
	optional<PipelineSurfaceId> writeSurfaceId(size_t index = 0) const
	{
		return writeAttachment(index).pipelineSurfaceId;
	}
	/// Tracked depth write, or null if this pass has no depth attachment.
	const AttachmentDesc* writeDepthAttachment() const
	{
		return _desc.depthAttachment ? &*_desc.depthAttachment : nullptr;
	}
	/// Used extent of the primary color write (dyn-res viewport rewritten in
	/// `applyUsedCatalogViewports`). Not the allocated image size.
	optional<std::pair<uint32_t, uint32_t>> writeViewportSize() const
	{
		return _desc.viewportSize;
	}

	/// Stable id from `RenderPassDesc::passId`.
	PassId passId() const { return _desc.passId; }

	/// Writer-only. Asserts this pass writes `logical`'s Current slot.
	/// Valid when frame N-1 committed, generations are unchanged, and `configKey` matches.
	/// `configKey` must hash only inputs that change the *meaning* of the accumulated data
	/// (grid dimensions, shader constants); hashing a per-frame value such as the camera or
	/// the clock keeps the history permanently invalid.
	[[nodiscard]] HistoryAccess acquireHistory(PipelineSurfaceId logical, uint64_t configKey) const;
	/// Reader-side query. Asserts this pass reads the Previous slot.
	/// `configKey` is the writer's config key for the data this reader expects.
	HistoryState peekHistory(PipelineSurfaceId logical, uint64_t configKey) const;

private:
	const RenderPassDesc& _desc;
	std::vector<ResolvedRead> _resolvedReads;
};

} // namespace gfx_api
