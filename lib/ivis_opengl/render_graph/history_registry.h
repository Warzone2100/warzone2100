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
/** @file history_registry.h
 * Per-surface validity of ping-pong history, and the only object that can commit a write.
 */

#pragma once

#include "pipeline_surfaces.h"

#include <array>
#include <cstdint>
#include <vector>

namespace gfx_api
{

class RenderPassContext;

/// Why a history sample is unusable this frame. `None` when it is usable.
enum class HistoryInvalidReason : uint8_t
{
	None,
	/// Frame N-1 did not commit this surface.
	NotCommitted,
	/// A physical slot was recreated since the last commit.
	SlotRecreated,
	/// The camera cut (teleport or a frame gap). Also the input cause for invalidate().
	CameraCut,
	/// The scene was rebuilt from scratch.
	SceneReset,
	/// A setting that changes the meaning of the accumulated data changed.
	SettingsChanged,
	/// A consumer asked to drop the history.
	Explicit,
	/// Consumer-side: the config key differs from the last commit's (HistoryAccess only).
	ConfigMismatch,
};

/// Frozen view of one surface for the current screen frame.
struct HistoryState
{
	/// True when frame N-1 committed this surface and neither slot was recreated.
	bool valid = false;
	/// Consecutive committed frames ending at frame N-1. Zero when `valid` is false.
	uint32_t framesAccumulated = 0;
	/// Why the sample is unusable. `None` when `valid` is true.
	HistoryInvalidReason reason = HistoryInvalidReason::None;
};

/// Tracks which ping-pong surfaces may be reprojected this frame.
///
/// The tracked pairs come from the surface catalog by default (installed at construction);
/// tests install their own with setHistorySurfaces before the first beginFrame. Slot
/// generations are read through SurfaceGenerationSource, so no live graphics context
/// is needed to drive the state machine.
class HistoryRegistry
{
public:
	/// Installs the tracked ping-pong pairs, replacing the catalog default.
	/// Must run before the first beginFrame.
	void setHistorySurfaces(std::vector<TrackedHistorySurface> surfaces);
	/// Once per screen frame. Advances the phase and freezes each surface's validity.
	/// Keeps a pointer to `generations`, which must stay valid while the registry is used.
	void beginFrame(const SurfaceGenerationSource& generations);
	/// Invalidations requested between endFrame and the next beginFrame apply to that next frame.
	void endFrame();
	uint64_t frameIndex() const { return _frameIndex; }
	uint32_t phase() const { return static_cast<uint32_t>(_frameIndex & 1u); }
	/// Drops every history for the rest of this frame, and for the next one when called between frames
	/// or after the surface's commit.
	/// The next commit starts again at one frame.
	void invalidateAll(HistoryInvalidReason reason);
	void invalidate(PipelineSurfaceId logical, HistoryInvalidReason reason);
	HistoryState state(PipelineSurfaceId logical) const;
	/// As state(), but also invalid when `configKey` differs from the last commit's
	/// (unlike configMatches, not counted toward the mismatch diagnostic).
	HistoryState state(PipelineSurfaceId logical, uint64_t configKey) const;
	/// True when `configKey` is the key stored by the last commit of `logical`.
	/// Counts consecutive mismatches while the surface is otherwise valid and logs once
	/// when they persist: the usual cause is a config key that hashes a per-frame input.
	bool configMatches(PipelineSurfaceId logical, uint64_t configKey);
	/// Records this frame's write. `configKey` must hash only inputs that change the
	/// *meaning* of the accumulated data (grid dimensions, shader constants); hashing a
	/// per-frame value such as the camera or the clock keeps the history permanently invalid.
	/// `continuedHistory` is false when this frame's write didn't build on the Previous slot.
	void commit(PipelineSurfaceId logical, uint64_t configKey, bool continuedHistory,
		const SurfaceGenerationSource& generations);

private:
	struct Entry
	{
		uint64_t lastCommitFrame = ~uint64_t{0};
		uint64_t generationA = 0;
		uint64_t generationB = 0;
		uint64_t configKey = 0;
		uint32_t framesAccumulated = 0;
		uint32_t configMismatchStreak = 0;
		HistoryState thisFrame {};
		bool committedThisFrame = false;
		HistoryInvalidReason pendingInvalidation = HistoryInvalidReason::None;
	};

	/// True with `index`/`partner` filled when `logical` is a tracked history surface.
	bool findTracked(PipelineSurfaceId logical, size_t& index, PipelineSurfaceId& partner) const;
	void invalidateEntry(Entry& entry, HistoryInvalidReason reason);
	static bool slotsUnchangedSinceCommit(const Entry& entry, PipelineSurfaceId logical, PipelineSurfaceId partner,
		const SurfaceGenerationSource& generations);

	std::array<Entry, PIPELINE_SURFACE_COUNT> _entries {};
	/// The catalog's history pairs by default; setHistorySurfaces replaces them for tests.
	std::vector<TrackedHistorySurface> _tracked = collectHistorySurfaces();
	uint64_t _frameIndex = 0;
	const SurfaceGenerationSource* _generations = nullptr;
	bool _inFrame = false;
};

/// Move-only right to commit the Current slot of one ping-pong surface, in the frame it was acquired.
/// Destroying it without `commit` leaves the surface invalid next frame.
class HistoryAccess
{
public:
	bool valid() const { return _reason == HistoryInvalidReason::None; }
	/// Why this frame cannot sample history (None when it can).
	HistoryInvalidReason reason() const { return _reason; }
	uint32_t framesAccumulated() const { return _frames; }
	/// Records this frame's write. A second call does nothing.
	void commit();
	~HistoryAccess();
	HistoryAccess(HistoryAccess&& other) noexcept;
	HistoryAccess(const HistoryAccess&) = delete;
	HistoryAccess& operator=(const HistoryAccess&) = delete;

private:
	friend class RenderPassContext;
	HistoryAccess(HistoryRegistry* registry, const SurfaceGenerationSource* generations,
		PipelineSurfaceId logical, uint64_t configKey, HistoryInvalidReason reason, uint32_t frames,
		uint64_t frameIndex);

	HistoryRegistry* _registry = nullptr;
	const SurfaceGenerationSource* _generations = nullptr;
	PipelineSurfaceId _logical = PipelineSurfaceId::Count;
	uint64_t _configKey = 0;
	HistoryInvalidReason _reason = HistoryInvalidReason::None;
	uint32_t _frames = 0;
	uint64_t _frameIndex = 0;
	bool _committed = false;
};

} // namespace gfx_api
