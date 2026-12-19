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
/** @file blueprint_materializer.cpp
 * Implementation of blueprint materialization (surfaces, viewports, record callbacks).
 */

#include "blueprint_materializer.h"

#include "gfx_api.h"
#include "pipeline_surfaces.h"

#include "lib/framework/wzapp.h"

#include <unordered_map>

namespace gfx_api
{

BlueprintMaterializer::BlueprintMaterializer(const RenderTopologySnapshot& snapshot, uint32_t historyPhase)
	: _snapshot(snapshot)
	, _historyPhase(historyPhase)
{
}

AttachmentDesc BlueprintMaterializer::resolveAttachment(const BlueprintAttachment& attachment) const
{
	ASSERT(attachment.target == BlueprintAttachment::Target::PipelineSurface,
		"BlueprintMaterializer: only PipelineSurface attachments are supported");
	auto& ctx = gfx_api::context::get();
	const PipelineSurfaceId physical = historyPhysicalSurface(attachment.surfaceId, HistorySlot::Current, _historyPhase);
	abstract_texture* texture = ctx.getPipelineSurface(physical);
	const bool isDepth = isDepthUsage(ctx.pipelineSurfaceUsage(physical));
	AttachmentDesc desc = isDepth
		? AttachmentDesc::depth(texture, attachment.loadOp, attachment.clearValue)
		: AttachmentDesc::color(texture, attachment.loadOp, attachment.clearValue);
	desc.storeOp = attachment.storeOp;
	if (attachment.arrayLayer.has_value())
	{
		desc.arrayLayer = attachment.arrayLayer.value();
	}
	// Catalog id stays the blueprint surface. The bound image is the current physical slot.
	desc.pipelineSurfaceId = attachment.surfaceId;
	return desc;
}

std::pair<uint32_t, uint32_t> BlueprintMaterializer::resolveViewport(const BlueprintPass& pass) const
{
	switch (pass.viewportRule)
	{
	case ViewportRule::Drawable:
		return {_snapshot.drawableW, _snapshot.drawableH};
	case ViewportRule::SceneColorTarget:
		return {_snapshot.sceneW, _snapshot.sceneH};
	case ViewportRule::ColorTarget:
	{
		if (pass.colorAttachments.empty())
		{
			return {0, 0};
		}
		const auto dims = gfx_api::context::get().getPipelineSurfaceDimensions(pass.colorAttachments[0].surfaceId);
		return dims.value_or(std::pair<uint32_t, uint32_t>{0, 0});
	}
	case ViewportRule::DepthCascade:
	{
		const size_t dim = gfx_api::context::get().getDepthPassDimensions(pass.viewportCascadeIndex);
		return {static_cast<uint32_t>(dim), static_cast<uint32_t>(dim)};
	}
	case ViewportRule::DepthTarget:
	{
		if (!pass.depthAttachment.has_value())
		{
			return {0, 0};
		}
		const auto dims = gfx_api::context::get().getPipelineSurfaceDimensions(pass.depthAttachment->surfaceId);
		return dims.value_or(std::pair<uint32_t, uint32_t>{0, 0});
	}
	}
	return {0, 0};
}

std::vector<RenderPassDesc> BlueprintMaterializer::materialize(const PassGraphTopologyBlueprint& blueprint,
	const RecordFuncTable& recordFuncs) const
{
	std::vector<RenderPassDesc> passes;
	std::unordered_map<PassId, PassHandle> idToHandle;

	passes.reserve(blueprint.passes().size());
	idToHandle.reserve(blueprint.passes().size());

	for (const BlueprintPass& bpPass : blueprint.passes())
	{
		RenderPassDesc desc;
		desc.debugName = bpPass.debugName;
		desc.kind = bpPass.kind;
		desc.passId = bpPass.id;

		const size_t funcIndex = static_cast<size_t>(bpPass.id);
		if (funcIndex >= static_cast<size_t>(PassId::Count))
		{
			debug(LOG_ERROR, "BlueprintMaterializer: invalid PassId=%zu", funcIndex);
			return {};
		}
		desc.recordFunc = recordFuncs.funcs[funcIndex];
		ASSERT_OR_RETURN({}, static_cast<bool>(desc.recordFunc), "missing record func for pass %s (PassId=%u)",
			bpPass.debugName.c_str(), static_cast<unsigned>(bpPass.id));

		auto& ctx = gfx_api::context::get();
		const auto resolveComputeImage = [this, &ctx](const BlueprintComputeImage& image) {
			ComputeImageUse use;
			use.arrayLayer = image.arrayLayer;
			use.mipLevel = image.mipLevel;
			const PipelineSurfaceId physical = historyPhysicalSurface(image.surface,
				image.history ? HistorySlot::Previous : HistorySlot::Current, _historyPhase);
			use.texture = ctx.getPipelineSurface(physical);
			const SurfaceStorageKind storageKind = ctx.resolvedPipelineSurface(physical).storageKind;
			use.isDepth = storageKind == SurfaceStorageKind::DepthStencilAttachment
				|| storageKind == SurfaceStorageKind::SampledDepthArray
				|| storageKind == SurfaceStorageKind::SampledDepth2D;
			use.history = image.history;
			if (isHistorySurface(image.surface))
			{
				use.logicalSurface = image.surface;
			}
			return use;
		};

		if (bpPass.kind == PassKind::Compute)
		{
			desc.sampledInputs.reserve(bpPass.sampledInputs.size());
			for (const BlueprintComputeImage& image : bpPass.sampledInputs)
			{
				desc.sampledInputs.push_back(resolveComputeImage(image));
			}
			desc.storageImages.reserve(bpPass.storageImages.size());
			for (const BlueprintComputeImage& image : bpPass.storageImages)
			{
				desc.storageImages.push_back(resolveComputeImage(image));
			}
		}
		else
		{
			desc.colorAttachments.reserve(bpPass.colorAttachments.size());
			for (const BlueprintAttachment& colorAttachment : bpPass.colorAttachments)
			{
				desc.colorAttachments.emplace_back(resolveAttachment(colorAttachment));
			}
			if (bpPass.depthAttachment.has_value())
			{
				desc.depthAttachment = resolveAttachment(bpPass.depthAttachment.value());
			}
			if (bpPass.resolveAttachment.has_value())
			{
				desc.resolveAttachment = resolveAttachment(bpPass.resolveAttachment.value());
			}

			const auto viewport = resolveViewport(bpPass);
			if (viewport.first > 0 && viewport.second > 0)
			{
				desc.viewportSize = viewport;
			}
		}

		const PassHandle myHandle = passes.size();
		if (!idToHandle.emplace(bpPass.id, myHandle).second)
		{
			debug(LOG_ERROR, "BlueprintMaterializer: duplicate PassId=%u", static_cast<unsigned>(bpPass.id));
			return {};
		}

		desc.reads.reserve(bpPass.reads.size() + bpPass.historyReads.size());
		for (const BlueprintReadEdge& edge : bpPass.reads)
		{
			ReadDesc read;
			if (edge.earlierFrameSurface.has_value())
			{
				// (what the surface holds from an earlier frame: an explicit texture, transitioned from its tracked layout)
				read.source = ReadSource::ExplicitTexture;
				read.texture = gfx_api::context::get().getPipelineSurface(edge.earlierFrameSurface.value());
				read.pipelineSurfaceId = edge.earlierFrameSurface;
				if (read.texture == nullptr)
				{
					debug(LOG_ERROR, "BlueprintMaterializer: surface %u read from an earlier frame by PassId=%u isn't allocated",
						static_cast<unsigned>(edge.earlierFrameSurface.value()), static_cast<unsigned>(bpPass.id));
					return {};
				}
				desc.reads.emplace_back(std::move(read));
				continue;
			}
			read.source = ReadSource::PassOutput;
			const auto producerIt = idToHandle.find(edge.producerPass);
			if (producerIt == idToHandle.end())
			{
				debug(LOG_ERROR, "BlueprintMaterializer: unresolved producer PassId=%u for consumer PassId=%u",
					static_cast<unsigned>(edge.producerPass), static_cast<unsigned>(bpPass.id));
				return {};
			}
			read.producerPass = producerIt->second;
			read.producerRole = edge.producerRole;
			read.attachmentIndex = edge.attachmentIndex;
			desc.reads.emplace_back(std::move(read));
		}
		for (const BlueprintHistoryRead& historyRead : bpPass.historyReads)
		{
			ReadDesc read;
			read.source = ReadSource::ExplicitTexture;
			const PipelineSurfaceId physical = historyPhysicalSurface(historyRead.surface, HistorySlot::Previous, _historyPhase);
			read.texture = ctx.getPipelineSurface(physical);
			read.arrayLayer = historyRead.arrayLayer;
			read.history = true;
			read.logicalSurface = historyRead.surface;
			desc.reads.emplace_back(std::move(read));
		}

		auto noteHistory = [&desc](PipelineSurfaceId surface, bool readsPrevious, bool writesCurrent) {
			if (!isHistorySurface(surface))
			{
				return;
			}
			for (PassHistoryBinding& binding : desc.histories)
			{
				if (binding.logical != surface)
				{
					continue;
				}
				binding.readsPrevious = binding.readsPrevious || readsPrevious;
				binding.writesCurrent = binding.writesCurrent || writesCurrent;
				return;
			}
			desc.histories.push_back(PassHistoryBinding{ surface, readsPrevious, writesCurrent });
		};
		for (const BlueprintComputeImage& image : bpPass.sampledInputs)
		{
			if (image.history)
			{
				noteHistory(image.surface, true, false);
			}
		}
		for (const BlueprintComputeImage& image : bpPass.storageImages)
		{
			noteHistory(image.surface, false, true);
		}
		for (const BlueprintAttachment& colorAttachment : bpPass.colorAttachments)
		{
			noteHistory(colorAttachment.surfaceId, false, true);
		}
		if (bpPass.depthAttachment.has_value())
		{
			noteHistory(bpPass.depthAttachment->surfaceId, false, true);
		}
		if (bpPass.resolveAttachment.has_value())
		{
			noteHistory(bpPass.resolveAttachment->surfaceId, false, true);
		}
		for (const BlueprintHistoryRead& historyRead : bpPass.historyReads)
		{
			noteHistory(historyRead.surface, true, false);
		}

		passes.emplace_back(std::move(desc));
	}

	return passes;
}

} // namespace gfx_api
