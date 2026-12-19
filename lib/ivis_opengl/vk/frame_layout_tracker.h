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
/** @file frame_layout_tracker.h
 * Runtime per-subresource layout map and swapchain present transition for the current frame.
 */

#pragma once

#if defined(WZ_VULKAN_ENABLED)

#include "vk/vulkan_hpp_include.h"

#include "render_graph/compile.h"
#include "render_graph/layout_subresource.h"

#include <unordered_map>
#include <utility>
#include <vector>

struct VkRoot;

namespace gfx_api::vk
{

/// Last layout plus the stages and write accesses since the last barrier on the subresource.
/// `stages` empty means unknown: callers fall back to layout-derived sync.
struct TrackedImageState
{
	::vk::ImageLayout layout = ::vk::ImageLayout::eUndefined;
	::vk::PipelineStageFlags stages {};
	/// Write access bits only. Reads need an execution dependency, not a memory one.
	::vk::AccessFlags writeAccess {};
};

/// <summary>
/// Runtime per-subresource layout map for the current frame.
///
/// Separate from compile-time `LayoutStateMap` in `layout_timeline`. Consumed by
/// `PrePassBarrierEmitter` (External read old layouts and the stages that last used them),
/// post-pass updates from `CompiledPass` and the single swapchain present transition.
/// </summary>
class FrameLayoutTracker
{
public:
	/// Clears all tracked layouts and the swapchain-touched flag.
	void reset();
	/// As `reset`, but keeps the layouts of `keep`'s subresources (images that outlive a swapchain recreate).
	void resetKeeping(const std::vector<gfx_api::abstract_texture*>& keep);
	/// Resets per-frame swapchain write tracking at frame start.
	void beginFrame();
	/// Marks that the swapchain color surface was written this frame.
	void noteSwapchainWrite();
	/// True when a render pass wrote to the swapchain color surface this frame.
	bool swapchainTouchedThisFrame() const { return _swapchainTouchedThisFrame; }
	void set(gfx_api::abstract_texture* texture, ::vk::ImageLayout layout);
	void set(const gfx_api::LayoutSubresourceKey& subresource, ::vk::ImageLayout layout);
	/// Records a barrier: layout becomes `layout`, and stages/access reset to the barrier's destination scope.
	void setAfterBarrier(const gfx_api::LayoutSubresourceKey& subresource, ::vk::ImageLayout layout,
		::vk::PipelineStageFlags dstStages, ::vk::AccessFlags dstAccess);
	/// Adds a use that needed no barrier (same-layout read). Layout is unchanged.
	/// No-op when the subresource is not already tracked.
	void noteUse(const gfx_api::LayoutSubresourceKey& subresource, ::vk::PipelineStageFlags stages);
	void erase(gfx_api::abstract_texture* texture);
	void erase(const gfx_api::LayoutSubresourceKey& subresource);
	/// Drops every tracked subresource of the texture (all layers and mips).
	void eraseTexture(gfx_api::abstract_texture* texture);
	/// Returns tracked layout for the subresource, or eUndefined when not in the map.
	::vk::ImageLayout get(gfx_api::abstract_texture* texture) const;
	::vk::ImageLayout get(const gfx_api::LayoutSubresourceKey& subresource) const;
	/// Full tracked state, or a default (undefined layout, empty scope) when not in the map.
	TrackedImageState state(const gfx_api::LayoutSubresourceKey& subresource) const;

	/// Applies `CompiledPass::postPassLayoutUpdates` after a graph pass ends.
	void applyPostPassUpdates(const gfx_api::CompiledPass& pass);

	/// Single frame-level swapchain -> Present transition. No-op if swapchain not touched or texture is null.
	void transitionSwapchainToPresent(VkRoot& root, ::vk::CommandBuffer cmd,
		gfx_api::abstract_texture* swapchainColor);

private:
	std::unordered_map<gfx_api::LayoutSubresourceKey, TrackedImageState, gfx_api::LayoutSubresourceKeyHash> _states;
	bool _swapchainTouchedThisFrame = false;
};

} // namespace gfx_api::vk

#endif // defined(WZ_VULKAN_ENABLED)
