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
/** @file blueprint.cpp
 * `BlueprintBuilder` implementation and swapchain/scene pass blueprint helpers.
 */

#include "blueprint.h"

#include "lib/framework/hash_combine.h"
#include "lib/framework/wzapp.h"

#include <array>
#include <fmt/format.h>
#include <fmt/ostream.h>
#include <sstream>
#include <string>

namespace gfx_api
{

namespace
{

static BlueprintAttachment makePipelineColorAttachment(PipelineSurfaceId surface, AttachmentLoadOp load,
	AttachmentStoreOp store, ClearValue clear = ClearValue::colorClear())
{
	BlueprintAttachment attachment;
	attachment.target = BlueprintAttachment::Target::PipelineSurface;
	attachment.surfaceId = surface;
	attachment.loadOp = load;
	attachment.storeOp = store;
	attachment.clearValue = clear;
	return attachment;
}

static BlueprintAttachment makePipelineDepthAttachment(PipelineSurfaceId surface, AttachmentLoadOp load,
	AttachmentStoreOp store, optional<uint32_t> arrayLayer = nullopt,
	ClearValue clear = ClearValue::depthStencilClear())
{
	BlueprintAttachment attachment;
	attachment.target = BlueprintAttachment::Target::PipelineSurface;
	attachment.surfaceId = surface;
	attachment.loadOp = load;
	attachment.storeOp = store;
	attachment.arrayLayer = arrayLayer;
	attachment.clearValue = clear;
	return attachment;
}

void hashBlueprintAttachment(std::size_t& h, const BlueprintAttachment& attachment)
{
	hash_combine(h,
		static_cast<std::size_t>(attachment.target),
		static_cast<std::size_t>(attachment.surfaceId),
		static_cast<std::size_t>(attachment.loadOp),
		static_cast<std::size_t>(attachment.storeOp),
		attachment.arrayLayer.has_value() ? 1u : 0u);
	if (attachment.arrayLayer.has_value())
	{
		hash_combine(h, attachment.arrayLayer.value());
	}
}

void hashBlueprintReadEdge(std::size_t& h, const BlueprintReadEdge& edge)
{
	if (edge.earlierFrameSurface.has_value())
	{
		hash_combine(h, 1u, static_cast<std::size_t>(edge.earlierFrameSurface.value()));
		return;
	}
	hash_combine(h,
		static_cast<std::size_t>(edge.producerPass),
		static_cast<std::size_t>(edge.producerRole),
		edge.attachmentIndex);
}

void rejectHistoryPartner(PipelineSurfaceId surface, const char* call)
{
	ASSERT(!isHistoryPartnerSurface(surface), "%s cannot name history partner %u", call, static_cast<unsigned>(surface));
}

/// True when every ping-pong write has one writer, every Previous-slot read has that writer,
/// and every Current-slot sample of a ping-pong surface comes after the writer.
bool validateHistoryUsage(const std::vector<BlueprintPass>& passes)
{
	std::array<int, PIPELINE_SURFACE_COUNT> writerPass;
	writerPass.fill(-1);
	std::array<bool, PIPELINE_SURFACE_COUNT> readsPrevious;
	readsPrevious.fill(false);
	bool ok = true;

	auto noteWriter = [&](PipelineSurfaceId surface, size_t passIndex) {
		if (!isHistorySurface(surface))
		{
			return;
		}
		int& recorded = writerPass[static_cast<size_t>(surface)];
		if (recorded >= 0 && recorded != static_cast<int>(passIndex))
		{
			ASSERT(false, "Ping-pong surface %u has more than one writer", static_cast<unsigned>(surface));
			ok = false;
			return;
		}
		recorded = static_cast<int>(passIndex);
	};

	for (size_t passIndex = 0; passIndex < passes.size(); ++passIndex)
	{
		const BlueprintPass& pass = passes[passIndex];
		for (const BlueprintComputeImage& image : pass.storageImages)
		{
			if (isHistoryPartnerSurface(image.surface) || image.history)
			{
				ASSERT(false, "Storage image %u cannot be a history partner or a Previous-slot write",
					static_cast<unsigned>(image.surface));
				ok = false;
			}
			noteWriter(image.surface, passIndex);
		}
		for (const BlueprintAttachment& attachment : pass.colorAttachments)
		{
			if (isHistoryPartnerSurface(attachment.surfaceId))
			{
				ASSERT(false, "Color attachment cannot name history partner %u",
					static_cast<unsigned>(attachment.surfaceId));
				ok = false;
			}
			noteWriter(attachment.surfaceId, passIndex);
		}
		if (pass.depthAttachment.has_value())
		{
			rejectHistoryPartner(pass.depthAttachment->surfaceId, "BlueprintBuilder::depth");
			ok = ok && !isHistoryPartnerSurface(pass.depthAttachment->surfaceId);
		}
		if (pass.resolveAttachment.has_value())
		{
			rejectHistoryPartner(pass.resolveAttachment->surfaceId, "BlueprintBuilder::resolve");
			ok = ok && !isHistoryPartnerSurface(pass.resolveAttachment->surfaceId);
		}
	}

	for (size_t passIndex = 0; passIndex < passes.size(); ++passIndex)
	{
		const BlueprintPass& pass = passes[passIndex];
		for (const BlueprintComputeImage& image : pass.sampledInputs)
		{
			if (isHistoryPartnerSurface(image.surface))
			{
				ASSERT(false, "Sampled input cannot name history partner %u", static_cast<unsigned>(image.surface));
				ok = false;
				continue;
			}
			if (image.history && !isHistorySurface(image.surface))
			{
				ASSERT(false, "History read of non-history surface %u", static_cast<unsigned>(image.surface));
				ok = false;
				continue;
			}
			if (!isHistorySurface(image.surface))
			{
				continue;
			}
			const int writer = writerPass[static_cast<size_t>(image.surface)];
			if (image.history)
			{
				readsPrevious[static_cast<size_t>(image.surface)] = true;
				if (writer < 0)
				{
					ASSERT(false, "History read of surface %u has no writer", static_cast<unsigned>(image.surface));
					ok = false;
				}
				continue;
			}
			if (writer < 0 || writer >= static_cast<int>(passIndex))
			{
				ASSERT(false, "Current-slot read of surface %u must follow its writer", static_cast<unsigned>(image.surface));
				ok = false;
			}
		}
		for (const BlueprintHistoryRead& read : pass.historyReads)
		{
			if (!isHistorySurface(read.surface) || writerPass[static_cast<size_t>(read.surface)] < 0)
			{
				ASSERT(false, "Graphics history read of surface %u has no writer", static_cast<unsigned>(read.surface));
				ok = false;
				continue;
			}
			readsPrevious[static_cast<size_t>(read.surface)] = true;
		}
	}

	// A written ping-pong surface without a Previous-slot read never alternates: its single
	// compiled variant binds one physical slot forever, while the registry still records
	// consecutive commits. Warm-up is a shader concern (HistoryAccess validity), not a graph shape.
	for (size_t i = 0; i < PIPELINE_SURFACE_COUNT; ++i)
	{
		if (writerPass[i] >= 0 && !readsPrevious[i])
		{
			ASSERT(false, "Ping-pong surface %u is written but never read: drop the history policy or add a readHistory",
				static_cast<unsigned>(i));
			ok = false;
		}
	}
	return ok;
}

/// True when no compute pass uses a surface as a storage image that a render pass attaches.
/// NOTE: Vulkan would need tracked attachment barriers for that (the layout and the compute writes).
bool validateComputeStorageUsage(const std::vector<BlueprintPass>& passes)
{
	std::array<bool, PIPELINE_SURFACE_COUNT> attached {};
	const auto noteAttachment = [&](const BlueprintAttachment& attachment) {
		if (attachment.surfaceId < PipelineSurfaceId::Count)
		{
			attached[static_cast<size_t>(attachment.surfaceId)] = true;
		}
	};
	for (const BlueprintPass& pass : passes)
	{
		for (const BlueprintAttachment& attachment : pass.colorAttachments)
		{
			noteAttachment(attachment);
		}
		if (pass.depthAttachment.has_value())
		{
			noteAttachment(*pass.depthAttachment);
		}
		if (pass.resolveAttachment.has_value())
		{
			noteAttachment(*pass.resolveAttachment);
		}
	}
	bool ok = true;
	for (const BlueprintPass& pass : passes)
	{
		for (const BlueprintComputeImage& image : pass.storageImages)
		{
			if (image.surface < PipelineSurfaceId::Count && attached[static_cast<size_t>(image.surface)])
			{
				ASSERT(false, "Compute pass \"%s\" uses surface %u as a storage image, which a render pass attaches",
					pass.debugName.c_str(), static_cast<unsigned>(image.surface));
				ok = false;
			}
		}
	}
	return ok;
}

} // anonymous namespace

BlueprintBuilder& BlueprintBuilder::beginPass(PassId id, std::string debugName)
{
	_passes.push_back({});
	_current = &_passes.back();
	_current->id = id;
	_current->debugName = std::move(debugName);
	return *this;
}

BlueprintBuilder& BlueprintBuilder::beginComputePass(PassId id, std::string debugName)
{
	beginPass(id, std::move(debugName));
	_current->kind = PassKind::Compute;
	return *this;
}

BlueprintBuilder& BlueprintBuilder::color(PipelineSurfaceId surface, AttachmentLoadOp load, AttachmentStoreOp store,
	ClearValue clear)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::color without beginPass");
	ASSERT(_current->kind == PassKind::Graphics, "BlueprintBuilder::color on a compute pass");
	rejectHistoryPartner(surface, "BlueprintBuilder::color");
	_current->colorAttachments.push_back(makePipelineColorAttachment(surface, load, store, clear));
	return *this;
}

BlueprintBuilder& BlueprintBuilder::depth(PipelineSurfaceId surface, AttachmentLoadOp load, AttachmentStoreOp store,
	optional<uint32_t> arrayLayer, ClearValue clear)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::depth without beginPass");
	ASSERT(_current->kind == PassKind::Graphics, "BlueprintBuilder::depth on a compute pass");
	rejectHistoryPartner(surface, "BlueprintBuilder::depth");
	_current->depthAttachment = makePipelineDepthAttachment(surface, load, store, arrayLayer, clear);
	return *this;
}

BlueprintBuilder& BlueprintBuilder::resolve(PipelineSurfaceId surface, AttachmentLoadOp load, AttachmentStoreOp store,
	ClearValue clear)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::resolve without beginPass");
	ASSERT(_current->kind == PassKind::Graphics, "BlueprintBuilder::resolve on a compute pass");
	rejectHistoryPartner(surface, "BlueprintBuilder::resolve");
	_current->resolveAttachment = makePipelineColorAttachment(surface, load, store, clear);
	return *this;
}

BlueprintBuilder& BlueprintBuilder::viewport(ViewportRule rule, uint32_t cascadeIndex)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::viewport without beginPass");
	_current->viewportRule = rule;
	_current->viewportCascadeIndex = cascadeIndex;
	return *this;
}

BlueprintBuilder& BlueprintBuilder::readFrom(PassId producer, AttachmentRole role, uint32_t attachmentIndex)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::readFrom without beginPass");
	ASSERT(_current->kind == PassKind::Graphics, "BlueprintBuilder::readFrom on a compute pass");
	BlueprintReadEdge edge;
	edge.producerPass = producer;
	edge.producerRole = role;
	edge.attachmentIndex = attachmentIndex;
	_current->reads.push_back(edge);
	return *this;
}

BlueprintBuilder& BlueprintBuilder::readSampled(PipelineSurfaceId surface, uint32_t arrayLayer, uint32_t mipLevel)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::readSampled without beginPass");
	ASSERT(_current->kind == PassKind::Compute, "BlueprintBuilder::readSampled on a graphics pass");
	ASSERT(surface != PipelineSurfaceId::Count, "BlueprintBuilder::readSampled requires a surface");
	rejectHistoryPartner(surface, "BlueprintBuilder::readSampled");
	_current->sampledInputs.push_back(BlueprintComputeImage{ surface, arrayLayer, mipLevel });
	return *this;
}

BlueprintBuilder& BlueprintBuilder::readHistory(PipelineSurfaceId surface, uint32_t arrayLayer)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::readHistory without beginPass");
	ASSERT(isHistorySurface(surface), "BlueprintBuilder::readHistory on non-history surface %u", static_cast<unsigned>(surface));
	if (_current->kind == PassKind::Compute)
	{
		BlueprintComputeImage image { surface, arrayLayer, 0 };
		image.history = true;
		_current->sampledInputs.push_back(image);
	}
	else
	{
		_current->historyReads.push_back(BlueprintHistoryRead { surface, arrayLayer });
	}
	return *this;
}

BlueprintBuilder& BlueprintBuilder::useStorageImage(PipelineSurfaceId surface, uint32_t arrayLayer, uint32_t mipLevel)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::useStorageImage without beginPass");
	ASSERT(_current->kind == PassKind::Compute, "BlueprintBuilder::useStorageImage on a graphics pass");
	ASSERT(surface != PipelineSurfaceId::Count, "BlueprintBuilder::useStorageImage requires a surface");
	rejectHistoryPartner(surface, "BlueprintBuilder::useStorageImage");
	_current->storageImages.push_back(BlueprintComputeImage{ surface, arrayLayer, mipLevel });
	return *this;
}

BlueprintBuilder& BlueprintBuilder::readEarlierFrame(PipelineSurfaceId surface)
{
	ASSERT(_current != nullptr, "BlueprintBuilder::readEarlierFrame without beginPass");
	BlueprintReadEdge edge;
	edge.earlierFrameSurface = surface;
	_current->reads.push_back(edge);
	return *this;
}

PassGraphTopologyBlueprint BlueprintBuilder::build()
{
	if (!validateHistoryUsage(_passes) || !validateComputeStorageUsage(_passes))
	{
		_passes.clear();
		_current = nullptr;
		return {};
	}

	PassGraphTopologyBlueprint blueprint;
	for (const BlueprintPass& pass : _passes)
	{
		if (pass.id < PassId::Count)
		{
			blueprint._passPresence.set(static_cast<size_t>(pass.id));
		}
		if (!pass.historyReads.empty())
		{
			blueprint._usesHistory = true;
		}
		for (const BlueprintComputeImage& image : pass.sampledInputs)
		{
			if (image.history)
			{
				blueprint._usesHistory = true;
			}
		}
	}
	blueprint._passes = std::move(_passes);
	// A surface read from an earlier frame isn't written by this one (its read would see this frame's contents)
	for (const BlueprintPass& reader : blueprint._passes)
	{
		for (const BlueprintReadEdge& edge : reader.reads)
		{
			if (!edge.earlierFrameSurface.has_value())
			{
				continue;
			}
			const PipelineSurfaceId surface = edge.earlierFrameSurface.value();
			for (const BlueprintPass& writer : blueprint._passes)
			{
				bool writes = writer.depthAttachment.has_value() && writer.depthAttachment->surfaceId == surface;
				writes = writes || (writer.resolveAttachment.has_value() && writer.resolveAttachment->surfaceId == surface);
				for (const BlueprintAttachment& colorAttachment : writer.colorAttachments)
				{
					writes = writes || colorAttachment.surfaceId == surface;
				}
				ASSERT(!writes, "Pass \"%s\" reads surface %u from an earlier frame, but pass \"%s\" writes it",
					reader.debugName.c_str(), static_cast<unsigned>(surface), writer.debugName.c_str());
			}
		}
	}
	_current = nullptr;
	return blueprint;
}

uint64_t PassGraphTopologyBlueprint::topologyHash() const
{
	std::size_t h = 0;
	hash_combine(h, _passes.size());
	for (const BlueprintPass& pass : _passes)
	{
		hash_combine(h,
			static_cast<std::size_t>(pass.id),
			static_cast<std::size_t>(pass.kind),
			static_cast<std::size_t>(pass.viewportRule),
			pass.viewportCascadeIndex);
		for (const BlueprintComputeImage& image : pass.sampledInputs)
		{
			hash_combine(h, static_cast<std::size_t>(image.surface), image.arrayLayer, image.mipLevel,
				static_cast<std::size_t>(image.history));
		}
		for (const BlueprintComputeImage& image : pass.storageImages)
		{
			hash_combine(h, static_cast<std::size_t>(image.surface), image.arrayLayer, image.mipLevel);
		}

		for (const BlueprintAttachment& colorAttachment : pass.colorAttachments)
		{
			hashBlueprintAttachment(h, colorAttachment);
		}
		if (pass.depthAttachment.has_value())
		{
			hashBlueprintAttachment(h, pass.depthAttachment.value());
		}
		if (pass.resolveAttachment.has_value())
		{
			hashBlueprintAttachment(h, pass.resolveAttachment.value());
		}
		for (const BlueprintReadEdge& read : pass.reads)
		{
			hashBlueprintReadEdge(h, read);
		}
		for (const BlueprintHistoryRead& read : pass.historyReads)
		{
			hash_combine(h, static_cast<std::size_t>(read.surface), read.arrayLayer);
		}
	}
	return static_cast<uint64_t>(h);
}

void addScenePassToBuilder(BlueprintBuilder& builder, PassId id, bool sceneMsaa,
	uint32_t numShadowCascades, bool readContactShadows)
{
	builder.beginPass(id, "ScenePass");
	if (sceneMsaa)
	{
		builder.color(PipelineSurfaceId::SceneMSAAColor, AttachmentLoadOp::Clear, AttachmentStoreOp::DontCare)
			.resolve(PipelineSurfaceId::SceneColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store);
	}
	else
	{
		builder.color(PipelineSurfaceId::SceneColor, AttachmentLoadOp::Clear, AttachmentStoreOp::Store);
	}
	builder.depth(PipelineSurfaceId::SceneDepth, AttachmentLoadOp::Clear, AttachmentStoreOp::Invalidate)
		.viewport(ViewportRule::SceneColorTarget);

	for (uint32_t i = 0; i < numShadowCascades; ++i)
	{
		builder.readFrom(shadowCascadePassId(i), AttachmentRole::Depth);
	}
	if (readContactShadows)
	{
		builder.readFrom(PassId::ContactShadowBlurV, AttachmentRole::PrimaryColor);
	}
}

void addSceneTransparentPassToBuilder(BlueprintBuilder& builder, PipelineSurfaceId incomingColor,
	uint32_t numShadowCascades)
{
	builder.beginPass(PassId::SceneTransparent, "SceneTransparent")
		.color(incomingColor, AttachmentLoadOp::Load, AttachmentStoreOp::Store)
		.depth(PipelineSurfaceId::ScenePrepassDepth, AttachmentLoadOp::Load, AttachmentStoreOp::Invalidate)
		.viewport(ViewportRule::SceneColorTarget);

	for (uint32_t i = 0; i < numShadowCascades; ++i)
	{
		builder.readFrom(shadowCascadePassId(i), AttachmentRole::Depth);
	}
}

void addSwapchainPassToBuilder(BlueprintBuilder& builder, PassId id, std::string debugName,
	bool swapchainMsaa, AttachmentLoadOp colorLoad, optional<AttachmentLoadOp> depthLoadOverride)
{
	builder.beginPass(id, std::move(debugName));
	if (swapchainMsaa)
	{
		builder.color(PipelineSurfaceId::SwapchainMSAAColor, colorLoad, AttachmentStoreOp::DontCare)
			.resolve(PipelineSurfaceId::SwapchainColor, AttachmentLoadOp::DontCare, AttachmentStoreOp::Store);
	}
	else
	{
		builder.color(PipelineSurfaceId::SwapchainColor, colorLoad, AttachmentStoreOp::Store);
	}

	const AttachmentLoadOp depthLoad = depthLoadOverride.has_value()
		? depthLoadOverride.value()
		: ((colorLoad == AttachmentLoadOp::Clear) ? AttachmentLoadOp::Clear : AttachmentLoadOp::Load);
	builder.depth(PipelineSurfaceId::SwapchainDepth, depthLoad, AttachmentStoreOp::DontCare)
		.viewport(ViewportRule::Drawable);
}

std::string dumpBlueprint(const PassGraphTopologyBlueprint& blueprint)
{
	std::ostringstream out;
	fmt::print(out, "Blueprint passes={} hash=0x{:x}\n",
		blueprint.passes().size(), blueprint.topologyHash());
	for (size_t i = 0; i < blueprint.passes().size(); ++i)
	{
		const BlueprintPass& pass = blueprint.passes()[i];
		fmt::print(out, "  [{}] {} id={} reads={}\n",
			i, pass.debugName, static_cast<unsigned>(pass.id), pass.reads.size());
	}
	return out.str();
}

std::vector<PassId> blueprintPassIds(const PassGraphTopologyBlueprint& blueprint)
{
	std::vector<PassId> ids;
	ids.reserve(blueprint.passes().size());
	for (const BlueprintPass& pass : blueprint.passes())
	{
		ids.push_back(pass.id);
	}
	return ids;
}

} // namespace gfx_api
