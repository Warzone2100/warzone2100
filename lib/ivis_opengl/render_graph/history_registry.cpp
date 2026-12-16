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
/** @file history_registry.cpp
 * Validity rules for ping-pong history: consecutive commit, slot generation, and config key.
 */

#include "history_registry.h"

#include "gfx_api.h"

#include "lib/framework/debug.h"

namespace gfx_api
{

namespace
{

/// Consecutive config mismatches (while otherwise valid) before the persistent-mismatch log fires.
constexpr uint32_t kConfigMismatchWarnFrames = 300;

const char* historyInvalidReasonName(HistoryInvalidReason reason)
{
	switch (reason)
	{
	case HistoryInvalidReason::None:
		return "valid";
	case HistoryInvalidReason::NotCommitted:
		return "not committed";
	case HistoryInvalidReason::SlotRecreated:
		return "slot recreated";
	case HistoryInvalidReason::CameraCut:
		return "camera cut";
	case HistoryInvalidReason::SceneReset:
		return "scene reset";
	case HistoryInvalidReason::SettingsChanged:
		return "settings changed";
	case HistoryInvalidReason::Explicit:
		return "explicit";
	case HistoryInvalidReason::ConfigMismatch:
		return "config mismatch";
	}
	return "unknown";
}

} // anonymous namespace

bool HistoryRegistry::findTracked(PipelineSurfaceId logical, size_t& index, PipelineSurfaceId& partner) const
{
	for (const TrackedHistorySurface& surface : _tracked)
	{
		if (surface.logical == logical)
		{
			index = static_cast<size_t>(logical);
			partner = surface.partner;
			return true;
		}
	}
	return false;
}

bool HistoryRegistry::slotsUnchangedSinceCommit(const Entry& entry, PipelineSurfaceId logical,
	PipelineSurfaceId partner, const SurfaceGenerationSource& generations)
{
	return entry.generationA == generations.pipelineSurfaceGeneration(logical)
		&& entry.generationB == generations.pipelineSurfaceGeneration(partner);
}

void HistoryRegistry::setHistorySurfaces(std::vector<TrackedHistorySurface> surfaces)
{
	ASSERT_OR_RETURN(, _frameIndex == 0, "install the history surface set before the first beginFrame");
	ASSERT_OR_RETURN(, !surfaces.empty(), "the history surface set cannot be empty");
	_tracked = std::move(surfaces);
}

void HistoryRegistry::beginFrame(const SurfaceGenerationSource& generations)
{
	++_frameIndex;
	_generations = &generations;
	_inFrame = true;
	for (const TrackedHistorySurface& surface : _tracked)
	{
		const size_t index = static_cast<size_t>(surface.logical);
		Entry& entry = _entries[index];
		const uint64_t generationA = generations.pipelineSurfaceGeneration(surface.logical);
		const uint64_t generationB = generations.pipelineSurfaceGeneration(surface.partner);
		entry.thisFrame.valid = entry.lastCommitFrame == _frameIndex - 1
			&& entry.generationA == generationA
			&& entry.generationB == generationB;
		entry.thisFrame.reason = entry.thisFrame.valid ? HistoryInvalidReason::None
			: (entry.lastCommitFrame == _frameIndex - 1
				? HistoryInvalidReason::SlotRecreated
				: HistoryInvalidReason::NotCommitted);
		entry.thisFrame.framesAccumulated = entry.thisFrame.valid ? entry.framesAccumulated : 0;
		entry.committedThisFrame = false;
		if (entry.pendingInvalidation != HistoryInvalidReason::None)
		{
			entry.thisFrame = {};
			entry.thisFrame.reason = entry.pendingInvalidation;
			entry.pendingInvalidation = HistoryInvalidReason::None;
		}
	}
#if defined(DEBUG)
	ASSERT(phase() == static_cast<uint32_t>(_frameIndex & 1u), "history phase drifted from the frame index");
#endif
}

void HistoryRegistry::endFrame()
{
	_inFrame = false;
}

void HistoryRegistry::invalidateEntry(Entry& entry, HistoryInvalidReason reason)
{
	if (!_inFrame || entry.committedThisFrame)
	{
		entry.pendingInvalidation = reason;
	}
	if (_inFrame)
	{
		entry.thisFrame = {};
		entry.thisFrame.reason = reason;
	}
}

void HistoryRegistry::invalidateAll(HistoryInvalidReason reason)
{
	for (const TrackedHistorySurface& surface : _tracked)
	{
		invalidateEntry(_entries[static_cast<size_t>(surface.logical)], reason);
	}
	debug(LOG_3D, "Ping-pong history invalidated (%s)", historyInvalidReasonName(reason));
}

void HistoryRegistry::invalidate(PipelineSurfaceId logical, HistoryInvalidReason reason)
{
	size_t index = 0;
	PipelineSurfaceId partner = PipelineSurfaceId::Count;
	ASSERT_OR_RETURN(, findTracked(logical, index, partner), "invalidate on non-history surface %u", static_cast<unsigned>(logical));
	invalidateEntry(_entries[index], reason);
	debug(LOG_3D, "Ping-pong history invalidated for surface %u (%s)", static_cast<unsigned>(logical), historyInvalidReasonName(reason));
}

HistoryState HistoryRegistry::state(PipelineSurfaceId logical) const
{
	size_t index = 0;
	PipelineSurfaceId partner = PipelineSurfaceId::Count;
	ASSERT_OR_RETURN({}, findTracked(logical, index, partner), "state on non-history surface %u", static_cast<unsigned>(logical));
	const Entry& entry = _entries[index];
	if (entry.thisFrame.valid && _generations != nullptr
		&& !slotsUnchangedSinceCommit(entry, logical, partner, *_generations))
	{
		HistoryState recreated {};
		recreated.reason = HistoryInvalidReason::SlotRecreated;
		return recreated;
	}
	return entry.thisFrame;
}

HistoryState HistoryRegistry::state(PipelineSurfaceId logical, uint64_t configKey) const
{
	HistoryState recorded = state(logical);
	if (recorded.valid && _entries[static_cast<size_t>(logical)].configKey != configKey)
	{
		recorded = {};
		recorded.reason = HistoryInvalidReason::ConfigMismatch;
	}
	return recorded;
}

bool HistoryRegistry::configMatches(PipelineSurfaceId logical, uint64_t configKey)
{
	size_t index = 0;
	PipelineSurfaceId partner = PipelineSurfaceId::Count;
	ASSERT_OR_RETURN(false, findTracked(logical, index, partner), "configMatches on non-history surface %u", static_cast<unsigned>(logical));
	Entry& entry = _entries[index];
	if (entry.configKey == configKey)
	{
		entry.configMismatchStreak = 0;
		return true;
	}
	if (entry.thisFrame.valid && ++entry.configMismatchStreak == kConfigMismatchWarnFrames)
	{
		debug(LOG_ERROR, "History surface %u stays config-mismatched for %u frames: the config key "
			"likely hashes a per-frame input such as the camera or the clock",
			static_cast<unsigned>(logical), static_cast<unsigned>(kConfigMismatchWarnFrames));
	}
	return false;
}

void HistoryRegistry::commit(PipelineSurfaceId logical, uint64_t configKey, bool continuedHistory,
	const SurfaceGenerationSource& generations)
{
	size_t index = 0;
	PipelineSurfaceId partner = PipelineSurfaceId::Count;
	ASSERT_OR_RETURN(, findTracked(logical, index, partner), "commit on non-history surface %u", static_cast<unsigned>(logical));
	Entry& entry = _entries[index];
	ASSERT(!entry.committedThisFrame, "history surface %u committed twice in one frame", static_cast<unsigned>(logical));
	if (entry.committedThisFrame)
	{
		return;
	}
	const bool slotsUnchanged = slotsUnchangedSinceCommit(entry, logical, partner, generations);
	const bool configUnchanged = entry.configKey == configKey;
	const bool continued = continuedHistory && entry.thisFrame.valid && slotsUnchanged && configUnchanged;
	if (entry.thisFrame.valid && !(slotsUnchanged && configUnchanged))
	{
		entry.thisFrame = {};
		entry.thisFrame.reason = slotsUnchanged ? HistoryInvalidReason::ConfigMismatch : HistoryInvalidReason::SlotRecreated;
	}
	entry.framesAccumulated = continued ? entry.framesAccumulated + 1u : 1u;
	entry.lastCommitFrame = _frameIndex;
	entry.generationA = generations.pipelineSurfaceGeneration(logical);
	entry.generationB = generations.pipelineSurfaceGeneration(partner);
	entry.configKey = configKey;
	entry.committedThisFrame = true;
}

HistoryAccess::HistoryAccess(HistoryRegistry* registry, const SurfaceGenerationSource* generations,
	PipelineSurfaceId logical, uint64_t configKey, HistoryInvalidReason reason, uint32_t frames,
	uint64_t frameIndex)
	: _registry(registry)
	, _generations(generations)
	, _logical(logical)
	, _configKey(configKey)
	, _reason(reason)
	, _frames(frames)
	, _frameIndex(frameIndex)
{
}

HistoryAccess::~HistoryAccess() = default;

HistoryAccess::HistoryAccess(HistoryAccess&& other) noexcept
	: _registry(other._registry)
	, _generations(other._generations)
	, _logical(other._logical)
	, _configKey(other._configKey)
	, _reason(other._reason)
	, _frames(other._frames)
	, _frameIndex(other._frameIndex)
	, _committed(other._committed)
{
	other._registry = nullptr;
	other._generations = nullptr;
	other._committed = true;
}

void HistoryAccess::commit()
{
	if (_committed || _registry == nullptr)
	{
		return;
	}
	ASSERT_OR_RETURN(, _generations != nullptr, "HistoryAccess::commit without a generation source");
	ASSERT_OR_RETURN(, _registry->frameIndex() == _frameIndex,
		"HistoryAccess for surface %u acquired in frame %llu, committed in frame %llu",
		static_cast<unsigned>(_logical), static_cast<unsigned long long>(_frameIndex),
		static_cast<unsigned long long>(_registry->frameIndex()));
	_registry->commit(_logical, _configKey, _reason == HistoryInvalidReason::None, *_generations);
	_committed = true;
}

} // namespace gfx_api
