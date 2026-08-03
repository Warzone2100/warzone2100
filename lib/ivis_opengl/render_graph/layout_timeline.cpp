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
/** @file layout_timeline.cpp
 * Implementation of layout timeline planning across compiled passes.
 */

#include "layout_timeline.h"

#include "gfx_api.h"
#include "layout_subresource.h"
#include "pass_resolve.h"
#include "pipeline_surfaces.h"
#include "read_scope.h"

#include <unordered_map>

namespace gfx_api
{

namespace
{

SubresourceSyncState graphicsSyncState(CompileImageLayout layout)
{
	SubresourceSyncState state;
	state.layout = layout;
	switch (layout)
	{
	case CompileImageLayout::Undefined:
		state.use = ImageUse::None;
		break;
	case CompileImageLayout::ShaderReadOnly:
		state.use = ImageUse::GraphicsSampled;
		break;
	case CompileImageLayout::DepthReadOnly:
		state.use = ImageUse::GraphicsDepthSampled;
		break;
	case CompileImageLayout::ColorAttachment:
		state.use = ImageUse::ColorAttachment;
		break;
	case CompileImageLayout::DepthAttachment:
		state.use = ImageUse::DepthAttachment;
		break;
	case CompileImageLayout::Present:
		state.use = ImageUse::Present;
		break;
	case CompileImageLayout::Storage:
		ASSERT(false, "graphicsSyncState cannot record a storage image");
		state.use = ImageUse::None;
		break;
	}
	return state;
}

bool sameGraphicsSample(const SubresourceSyncState& oldState, CompileImageLayout newLayout, ImageUse newUse)
{
	return oldState.layout == newLayout
		&& oldState.use == newUse
		&& (newUse == ImageUse::GraphicsSampled || newUse == ImageUse::GraphicsDepthSampled);
}

CompileImageLayout getReadTargetLayout(const ResolvedRead& read)
{
	return read.isDepth ? CompileImageLayout::DepthReadOnly : CompileImageLayout::ShaderReadOnly;
}

enum class PostPassAttachmentKind : uint8_t
{
	Color,
	Resolve,
	Depth,
};

LayoutStateUpdate makeLayoutStateUpdate(const LayoutSubresourceKey& subresource, CompileImageLayout layout)
{
	LayoutStateUpdate update;
	update.texture = subresource.texture;
	update.arrayLayer = subresource.arrayLayer;
	update.mipLevel = subresource.mipLevel;
	update.layout = layout;
	return update;
}

// Final (post-pass) layout for a stored attachment, derived purely from whether the
// produced texture is sampled by a later pass before being overwritten.
//
// The decision is intentionally surface-agnostic: the swapchain is treated like any
// other color target (left in ColorAttachment), and the single PresentSrcKHR transition
// is handled once per frame by the backend rather than baked into a render pass.
std::optional<CompileImageLayout> getAttachmentPostPassLayout(
	const RenderPassDesc& pass,
	const AttachmentDesc& attachment,
	PostPassAttachmentKind kind,
	const LayoutSubresourceSet& sampledAfter,
	size_t colorIndex = 0)
{
	if (attachment.texture == nullptr)
	{
		return std::nullopt;
	}

	const AttachmentStoreOp storeOp = attachmentStoreOpOr(attachment);
	if (storeOp == AttachmentStoreOp::DontCare || storeOp == AttachmentStoreOp::Invalidate
		|| storeOp == AttachmentStoreOp::Resolve)
	{
		return std::nullopt;
	}

	const LayoutSubresourceKey subresource = layoutSubresourceKey(attachment);
	const bool sampledLater = sampledAfter.count(subresource) > 0;

	switch (kind)
	{
	case PostPassAttachmentKind::Color:
		// The multisampled color buffer of an MSAA-resolve pass is never the stored
		// output (it is resolved, not stored); the resolve attachment carries it.
		if (passNeedsMsaaResolve(pass) && colorIndex == 0)
		{
			return std::nullopt;
		}
		return sampledLater ? CompileImageLayout::ShaderReadOnly : CompileImageLayout::ColorAttachment;
	case PostPassAttachmentKind::Resolve:
		if (!passNeedsMsaaResolve(pass))
		{
			return std::nullopt;
		}
		return sampledLater ? CompileImageLayout::ShaderReadOnly : CompileImageLayout::ColorAttachment;
	case PostPassAttachmentKind::Depth:
		return sampledLater ? CompileImageLayout::DepthReadOnly : CompileImageLayout::DepthAttachment;
	}

	return std::nullopt;
}

// Layout an attachment is in as the pass begins (RP initialLayout).
// Clear/DontCare discard previous contents, so the cheapest correct layout is Undefined.
// Load preserves contents, so we must name the layout the producer left the texture in.
CompileImageLayout incomingInitialLayout(const AttachmentDesc& attachment, const LayoutStateMap& layoutState)
{
	if (attachment.texture == nullptr || attachment.loadOp != AttachmentLoadOp::Load)
	{
		return CompileImageLayout::Undefined;
	}
	const auto it = layoutState.find(layoutSubresourceKey(attachment));
	return (it != layoutState.end()) ? it->second.layout : CompileImageLayout::Undefined;
}

void populateCompiledPassInitialLayouts(CompiledPass& compiledPass, const LayoutStateMap& layoutState)
{
	const RenderPassDesc& pass = compiledPass.desc;
	CompiledPassLayoutMetadata& metadata = compiledPass.renderPassLayouts;
	metadata.colorInitialLayouts.clear();
	metadata.resolveInitialLayout.reset();
	metadata.depthInitialLayout = CompileImageLayout::Undefined;

	metadata.colorInitialLayouts.reserve(pass.colorAttachments.size());
	for (const AttachmentDesc& colorAttachment : pass.colorAttachments)
	{
		metadata.colorInitialLayouts.emplace_back(incomingInitialLayout(colorAttachment, layoutState));
	}

	if (pass.resolveAttachment.has_value())
	{
		metadata.resolveInitialLayout = incomingInitialLayout(pass.resolveAttachment.value(), layoutState);
	}

	if (pass.depthAttachment.has_value())
	{
		metadata.depthInitialLayout = incomingInitialLayout(pass.depthAttachment.value(), layoutState);
	}
}

void populateCompiledPassLayoutMetadata(CompiledPass& compiledPass,
	const LayoutSubresourceSet& sampledAfter)
{
	const RenderPassDesc& pass = compiledPass.desc;
	CompiledPassLayoutMetadata& metadata = compiledPass.renderPassLayouts;
	metadata.colorFinalLayouts.clear();
	metadata.resolveFinalLayout.reset();
	metadata.depthFinalLayout = CompileImageLayout::DepthAttachment;

	metadata.colorFinalLayouts.reserve(pass.colorAttachments.size());
	for (size_t i = 0; i < pass.colorAttachments.size(); ++i)
	{
		const AttachmentDesc& colorAttachment = pass.colorAttachments[i];
		const auto postPassLayout = getAttachmentPostPassLayout(pass, colorAttachment,
			PostPassAttachmentKind::Color, sampledAfter, i);
		// nullopt: attachment-optimal RP final layout; compile tracker left unchanged.
		metadata.colorFinalLayouts.emplace_back(postPassLayout.value_or(CompileImageLayout::ColorAttachment));
	}

	if (pass.resolveAttachment.has_value())
	{
		const auto postPassLayout = getAttachmentPostPassLayout(pass, pass.resolveAttachment.value(),
			PostPassAttachmentKind::Resolve, sampledAfter);
		metadata.resolveFinalLayout = postPassLayout.value_or(CompileImageLayout::ColorAttachment);
	}

	if (pass.depthAttachment.has_value())
	{
		const auto postPassLayout = getAttachmentPostPassLayout(pass, pass.depthAttachment.value(),
			PostPassAttachmentKind::Depth, sampledAfter);
		metadata.depthFinalLayout = postPassLayout.value_or(CompileImageLayout::DepthAttachment);
	}
}

void advanceLayoutStateForPassAttachments(const RenderPassDesc& pass,
	const CompiledPassLayoutMetadata& metadata,
	LayoutStateMap& layoutState)
{
	for (size_t i = 0; i < pass.colorAttachments.size(); ++i)
	{
		const AttachmentDesc& attachment = pass.colorAttachments[i];
		if (attachment.texture == nullptr || i >= metadata.colorFinalLayouts.size())
		{
			continue;
		}
		layoutState[layoutSubresourceKey(attachment)] = graphicsSyncState(metadata.colorFinalLayouts[i]);
	}

	if (pass.resolveAttachment.has_value())
	{
		const AttachmentDesc& attachment = pass.resolveAttachment.value();
		if (attachment.texture != nullptr && metadata.resolveFinalLayout.has_value())
		{
			layoutState[layoutSubresourceKey(attachment)] = graphicsSyncState(metadata.resolveFinalLayout.value());
		}
	}

	if (pass.depthAttachment.has_value())
	{
		const AttachmentDesc& attachment = pass.depthAttachment.value();
		if (attachment.texture != nullptr)
		{
			layoutState[layoutSubresourceKey(attachment)] = graphicsSyncState(metadata.depthFinalLayout);
		}
	}
}

void applyPostPassLayoutUpdates(CompiledPass& compiledPass, LayoutStateMap& layoutState,
	const LayoutSubresourceSet& sampledAfter)
{
	const RenderPassDesc& pass = compiledPass.desc;

	if (passNeedsMsaaResolve(pass) && pass.resolveAttachment.has_value())
	{
		const AttachmentDesc& resolveAttachment = pass.resolveAttachment.value();
		const LayoutSubresourceKey subresource = layoutSubresourceKey(resolveAttachment);
		const auto layout = getAttachmentPostPassLayout(pass, resolveAttachment,
			PostPassAttachmentKind::Resolve, sampledAfter);
		if (layout.has_value())
		{
			compiledPass.postPassLayoutUpdates.push_back(makeLayoutStateUpdate(subresource, layout.value()));
			layoutState[subresource] = graphicsSyncState(layout.value());
		}
	}
	else
	{
		for (size_t i = 0; i < pass.colorAttachments.size(); ++i)
		{
			const AttachmentDesc& colorAttachment = pass.colorAttachments[i];
			const LayoutSubresourceKey subresource = layoutSubresourceKey(colorAttachment);
			const auto layout = getAttachmentPostPassLayout(pass, colorAttachment,
				PostPassAttachmentKind::Color, sampledAfter, i);
			if (layout.has_value())
			{
				compiledPass.postPassLayoutUpdates.push_back(makeLayoutStateUpdate(subresource, layout.value()));
				layoutState[subresource] = graphicsSyncState(layout.value());
			}
		}
	}

	if (pass.depthAttachment.has_value())
	{
		const AttachmentDesc& depthAttachment = pass.depthAttachment.value();
		const LayoutSubresourceKey subresource = layoutSubresourceKey(depthAttachment);
		const auto layout = getAttachmentPostPassLayout(pass, depthAttachment,
			PostPassAttachmentKind::Depth, sampledAfter);
		if (layout.has_value())
		{
			compiledPass.postPassLayoutUpdates.push_back(makeLayoutStateUpdate(subresource, layout.value()));
			layoutState[subresource] = graphicsSyncState(layout.value());
		}
	}
}

// For each pass, the set of subresources it is the (most recent) producer of that some later
// pass samples before they are overwritten. This is the single source of truth for whether
// a produced attachment must end the pass in a read-only layout.
std::vector<LayoutSubresourceSet> computeSampledAfter(
	const std::vector<CompiledPass>& passes)
{
	std::vector<LayoutSubresourceSet> sampledAfter(passes.size());
	std::unordered_map<LayoutSubresourceKey, size_t, LayoutSubresourceKeyHash> lastProducer;

	for (size_t i = 0; i < passes.size(); ++i)
	{
		const CompiledPass& compiledPass = passes[i];
		if (compiledPass.skipped)
		{
			continue;
		}
		const RenderPassDesc& pass = compiledPass.desc;

		// Attribute each sample at this pass to the most recent earlier producer of that subresource.
		LayoutSubresourceSet seenReads;
		for (const ResolvedRead& read : compiledPass.resolvedReads)
		{
			const LayoutSubresourceKey readSubresource = layoutSubresourceKey(read);
			if (read.texture == nullptr || !seenReads.insert(readSubresource).second)
			{
				continue;
			}
			if (isPassAttachmentSubresource(pass, readSubresource))
			{
				continue;
			}
			const auto producerIt = lastProducer.find(readSubresource);
			if (producerIt != lastProducer.end())
			{
				sampledAfter[producerIt->second].insert(readSubresource);
			}
		}

		// Register this pass as the producer of each stored attachment output.
		const auto registerStored = [&](const AttachmentDesc& attachment)
		{
			if (attachment.texture != nullptr && attachmentStoreOpOr(attachment) == AttachmentStoreOp::Store)
			{
				lastProducer[layoutSubresourceKey(attachment)] = i;
			}
		};
		for (const AttachmentDesc& colorAttachment : pass.colorAttachments)
		{
			registerStored(colorAttachment);
		}
		if (pass.resolveAttachment.has_value())
		{
			registerStored(pass.resolveAttachment.value());
		}
		if (pass.depthAttachment.has_value())
		{
			registerStored(pass.depthAttachment.value());
		}
	}

	return sampledAfter;
}

void recordImageUse(CompiledPass& compiledPass, LayoutStateMap& layoutState,
	abstract_texture* texture, uint32_t arrayLayer, uint32_t mipLevel, bool isDepth,
	CompileImageLayout newLayout, ImageUse newUse, ReadProducerScope scope, const SubresourceSyncState& oldState)
{
	if (!sameGraphicsSample(oldState, newLayout, newUse))
	{
		ImageBarrierOp barrier;
		barrier.texture = texture;
		barrier.arrayLayer = arrayLayer;
		barrier.mipLevel = mipLevel;
		barrier.isDepth = isDepth;
		barrier.producerScope = scope;
		barrier.oldLayout = oldState.layout;
		barrier.newLayout = newLayout;
		barrier.srcUse = oldState.use;
		barrier.dstUse = newUse;
		compiledPass.prePassBarriers.emplace_back(std::move(barrier));
	}
	layoutState[layoutSubresourceKey(texture, arrayLayer, mipLevel)] = SubresourceSyncState{ newLayout, newUse };
}

} // anonymous namespace

bool planLayoutTimeline(std::vector<CompiledPass>& passes)
{
	LayoutStateMap layoutState;
	std::unordered_map<buffer*, BufferUse> bufferUses;

	std::vector<RenderPassDesc> passDescs;
	passDescs.reserve(passes.size());
	for (const CompiledPass& compiledPass : passes)
	{
		passDescs.push_back(compiledPass.desc);
	}

	auto& ctx = gfx_api::context::get();
	if (gfx_api::abstract_texture* swapchainColor = ctx.getPipelineSurface(PipelineSurfaceId::SwapchainColor))
	{
		// Across frames the swapchain image starts in PresentSrcKHR (left there by the
		// previous frame's single present transition). This only matters for a Load.
		layoutState[layoutSubresourceKey(swapchainColor)] = graphicsSyncState(CompileImageLayout::Present);
	}
	if (gfx_api::abstract_texture* swapchainDepth = ctx.getPipelineSurface(PipelineSurfaceId::SwapchainDepth))
	{
		layoutState[layoutSubresourceKey(swapchainDepth)] = graphicsSyncState(CompileImageLayout::DepthAttachment);
	}

	const auto sampledAfter = computeSampledAfter(passes);

	for (size_t passIndex = 0; passIndex < passes.size(); ++passIndex)
	{
		CompiledPass& compiledPass = passes[passIndex];
		compiledPass.prePassBarriers.clear();
		compiledPass.prePassBufferBarriers.clear();
		compiledPass.postPassLayoutUpdates.clear();
		compiledPass.renderPassLayouts = CompiledPassLayoutMetadata {};
		if (compiledPass.skipped)
		{
			continue;
		}

		const RenderPassDesc& pass = compiledPass.desc;

		LayoutSubresourceSet seenReadSubresources;
		for (size_t readIndex = 0; readIndex < compiledPass.resolvedReads.size(); ++readIndex)
		{
			const ResolvedRead& read = compiledPass.resolvedReads[readIndex];
			const ReadDesc& readDesc = compiledPass.desc.reads[readIndex];
			const LayoutSubresourceKey readSubresource = layoutSubresourceKey(read);
			if (read.texture == nullptr || !seenReadSubresources.insert(readSubresource).second)
			{
				continue;
			}
			if (isPassAttachmentSubresource(pass, readSubresource))
			{
				continue;
			}

			const ReadProducerScope scope = classifyReadProducerScope(readDesc, passDescs, passIndex, layoutState);
			const CompileImageLayout targetLayout = getReadTargetLayout(read);
			const ImageUse dstUse = read.isDepth ? ImageUse::GraphicsDepthSampled : ImageUse::GraphicsSampled;

			if (scope == ReadProducerScope::External)
			{
				recordImageUse(compiledPass, layoutState, read.texture, read.arrayLayer, read.mipLevel, read.isDepth,
					targetLayout, dstUse, ReadProducerScope::External, SubresourceSyncState{});
				continue;
			}

			const auto layoutIt = layoutState.find(readSubresource);
			ASSERT_OR_RETURN(false, layoutIt != layoutState.end(),
				"Pass \"%s\": InGraph read missing layout state (texture=%p layer=%u mip=%u)",
				pass.debugName.c_str(),
				static_cast<void*>(readSubresource.texture),
				readSubresource.arrayLayer,
				readSubresource.mipLevel);

			recordImageUse(compiledPass, layoutState, read.texture, read.arrayLayer, read.mipLevel, read.isDepth,
				targetLayout, dstUse, ReadProducerScope::InGraph, layoutIt->second);
		}

		if (pass.kind == PassKind::Compute)
		{
			const auto planComputeImage = [&](const ComputeImageUse& image, CompileImageLayout newLayout, ImageUse newUse) {
				const LayoutSubresourceKey key = layoutSubresourceKey(image.texture, image.arrayLayer, image.mipLevel);
				const auto it = layoutState.find(key);
				const bool external = it == layoutState.end();
				const SubresourceSyncState oldState = external ? SubresourceSyncState{} : it->second;
				recordImageUse(compiledPass, layoutState, image.texture, image.arrayLayer, image.mipLevel, image.isDepth,
					newLayout, newUse, external ? ReadProducerScope::External : ReadProducerScope::InGraph, oldState);
			};
			for (const ComputeImageUse& image : pass.storageImages)
			{
				planComputeImage(image, CompileImageLayout::Storage, ImageUse::ComputeStorage);
			}
			for (const ComputeImageUse& image : pass.sampledInputs)
			{
				planComputeImage(image, image.isDepth ? CompileImageLayout::DepthReadOnly : CompileImageLayout::ShaderReadOnly,
					ImageUse::ComputeSampled);
			}
			for (const ComputeBufferUse& bufferUse : pass.storageBuffers)
			{
				BufferBarrierOp op;
				op.buf = bufferUse.buf;
				const auto recorded = bufferUses.find(bufferUse.buf);
				op.srcUse = recorded == bufferUses.end() ? BufferUse::External : recorded->second;
				op.dstUse = BufferUse::ComputeReadWrite;
				compiledPass.prePassBufferBarriers.push_back(op);
				bufferUses[bufferUse.buf] = BufferUse::ComputeReadWrite;
			}
			continue;
		}

		// An attachment loaded with no producer earlier in the frame holds an earlier frame's contents, in whatever
		// layout that frame left (or Undefined, newly allocated). As for External reads, the backend transitions it
		// from its runtime-tracked layout to the attachment layout before the pass.
		const auto loadFromEarlierFrame = [&](const AttachmentDesc& attachment, bool isDepth)
		{
			if (attachment.texture == nullptr || attachment.loadOp != AttachmentLoadOp::Load)
			{
				return;
			}
			const LayoutSubresourceKey subresource = layoutSubresourceKey(attachment);
			if (layoutState.find(subresource) != layoutState.end())
			{
				return; // produced (or seeded) earlier in this frame: the compiled timeline knows its layout
			}
			const CompileImageLayout attachmentLayout = isDepth ? CompileImageLayout::DepthAttachment : CompileImageLayout::ColorAttachment;
			ImageBarrierOp barrier;
			barrier.texture = attachment.texture;
			barrier.arrayLayer = subresource.arrayLayer;
			barrier.mipLevel = subresource.mipLevel;
			barrier.isDepth = isDepth;
			barrier.producerScope = ReadProducerScope::External;
			barrier.oldLayout = CompileImageLayout::Undefined; // resolved at runtime
			barrier.newLayout = attachmentLayout;
			compiledPass.prePassBarriers.emplace_back(std::move(barrier));
			layoutState[subresource] = graphicsSyncState(attachmentLayout);
		};
		for (const AttachmentDesc& colorAttachment : pass.colorAttachments)
		{
			loadFromEarlierFrame(colorAttachment, false);
		}
		if (pass.resolveAttachment.has_value())
		{
			loadFromEarlierFrame(pass.resolveAttachment.value(), false);
		}
		if (pass.depthAttachment.has_value())
		{
			loadFromEarlierFrame(pass.depthAttachment.value(), true);
		}

		populateCompiledPassInitialLayouts(compiledPass, layoutState);
		populateCompiledPassLayoutMetadata(compiledPass, sampledAfter[passIndex]);
		advanceLayoutStateForPassAttachments(pass, compiledPass.renderPassLayouts, layoutState);
		applyPostPassLayoutUpdates(compiledPass, layoutState, sampledAfter[passIndex]);
	}

	return true;
}

} // namespace gfx_api
