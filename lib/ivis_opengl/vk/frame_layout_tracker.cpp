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
/** @file frame_layout_tracker.cpp
 * Implementation of `FrameLayoutTracker` layout get/set and present transition.
 */

#if defined(WZ_VULKAN_ENABLED)

#include "vk/frame_layout_tracker.h"

#include "gfx_api_vk.h"
#include "render_graph/layout_subresource.h"
#include "vk/layout_sync.h"
#include "vk/layout_translation.h"

#include <algorithm>

namespace gfx_api::vk
{

namespace
{

constexpr ::vk::AccessFlags kTrackedWriteAccessMask =
	::vk::AccessFlagBits::eShaderWrite
	| ::vk::AccessFlagBits::eColorAttachmentWrite
	| ::vk::AccessFlagBits::eDepthStencilAttachmentWrite
	| ::vk::AccessFlagBits::eTransferWrite;

} // namespace

void FrameLayoutTracker::reset()
{
	_states.clear();
	_swapchainTouchedThisFrame = false;
}

void FrameLayoutTracker::resetKeeping(const std::vector<gfx_api::abstract_texture*>& keep)
{
	for (auto it = _states.begin(); it != _states.end();)
	{
		if (std::find(keep.begin(), keep.end(), it->first.texture) != keep.end())
		{
			++it;
		}
		else
		{
			it = _states.erase(it);
		}
	}
	_swapchainTouchedThisFrame = false;
}

void FrameLayoutTracker::beginFrame()
{
	_swapchainTouchedThisFrame = false;
}

void FrameLayoutTracker::noteSwapchainWrite()
{
	_swapchainTouchedThisFrame = true;
}

void FrameLayoutTracker::set(gfx_api::abstract_texture* texture, ::vk::ImageLayout layout)
{
	set(gfx_api::layoutSubresourceKey(texture), layout);
}

void FrameLayoutTracker::set(const gfx_api::LayoutSubresourceKey& subresource, ::vk::ImageLayout layout)
{
	if (subresource.texture == nullptr)
	{
		return;
	}
	// Layout-derived scope. Exact for attachment writes (post-pass updates); conservative elsewhere.
	const LayoutSync producer = layoutProducerSync(layout);
	TrackedImageState tracked;
	tracked.layout = layout;
	tracked.stages = producer.stage;
	tracked.writeAccess = producer.access & kTrackedWriteAccessMask;
	_states[subresource] = tracked;
}

void FrameLayoutTracker::setAfterBarrier(const gfx_api::LayoutSubresourceKey& subresource, ::vk::ImageLayout layout,
	::vk::PipelineStageFlags dstStages, ::vk::AccessFlags dstAccess)
{
	if (subresource.texture == nullptr)
	{
		return;
	}
	TrackedImageState tracked;
	tracked.layout = layout;
	tracked.stages = dstStages;
	tracked.writeAccess = dstAccess & kTrackedWriteAccessMask;
	_states[subresource] = tracked;
}

void FrameLayoutTracker::noteUse(const gfx_api::LayoutSubresourceKey& subresource, ::vk::PipelineStageFlags stages)
{
	if (subresource.texture == nullptr || !stages)
	{
		return;
	}
	const auto it = _states.find(subresource);
	if (it == _states.end())
	{
		return;
	}
	it->second.stages |= stages;
}

void FrameLayoutTracker::erase(gfx_api::abstract_texture* texture)
{
	erase(gfx_api::layoutSubresourceKey(texture));
}

void FrameLayoutTracker::erase(const gfx_api::LayoutSubresourceKey& subresource)
{
	if (subresource.texture != nullptr)
	{
		_states.erase(subresource);
	}
}

void FrameLayoutTracker::eraseTexture(gfx_api::abstract_texture* texture)
{
	if (texture == nullptr)
	{
		return;
	}
	for (auto it = _states.begin(); it != _states.end();)
	{
		if (it->first.texture == texture)
		{
			it = _states.erase(it);
		}
		else
		{
			++it;
		}
	}
}

::vk::ImageLayout FrameLayoutTracker::get(gfx_api::abstract_texture* texture) const
{
	return get(gfx_api::layoutSubresourceKey(texture));
}

::vk::ImageLayout FrameLayoutTracker::get(const gfx_api::LayoutSubresourceKey& subresource) const
{
	return state(subresource).layout;
}

TrackedImageState FrameLayoutTracker::state(const gfx_api::LayoutSubresourceKey& subresource) const
{
	if (subresource.texture == nullptr)
	{
		return {};
	}
	const auto it = _states.find(subresource);
	if (it != _states.end())
	{
		return it->second;
	}
	return {};
}

void FrameLayoutTracker::applyPostPassUpdates(const gfx_api::CompiledPass& pass)
{
	for (const gfx_api::LayoutStateUpdate& update : pass.postPassLayoutUpdates)
	{
		if (update.texture == nullptr)
		{
			continue;
		}
		set(gfx_api::layoutSubresourceKey(update.texture, update.arrayLayer, update.mipLevel),
			toVkImageLayout(update.layout));
	}
}

void FrameLayoutTracker::transitionSwapchainToPresent(VkRoot& root, ::vk::CommandBuffer cmd,
	gfx_api::abstract_texture* swapchainColor)
{
	if (!_swapchainTouchedThisFrame || swapchainColor == nullptr)
	{
		return;
	}

	::vk::ImageLayout oldLayout = get(swapchainColor);
	if (oldLayout == ::vk::ImageLayout::ePresentSrcKHR)
	{
		// Swapchain was written this frame but tracker was not reset to ColorAttachment after the write.
		oldLayout = ::vk::ImageLayout::eColorAttachmentOptimal;
	}
	root.transitionImageLayout(cmd, swapchainColor, oldLayout,
		::vk::ImageLayout::ePresentSrcKHR,
		::vk::PipelineStageFlagBits::eColorAttachmentOutput, ::vk::PipelineStageFlagBits::eBottomOfPipe,
		::vk::AccessFlagBits::eColorAttachmentWrite, ::vk::AccessFlags());
}

} // namespace gfx_api::vk

#endif // defined(WZ_VULKAN_ENABLED)
