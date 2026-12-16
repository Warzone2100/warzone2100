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
/** @file cached_render_graph.h
 * Cached frame render graph: blueprint rebuild, materialize, compile, and execute.
 */

#pragma once

#include "render_pass.h"
#include "blueprint.h"
#include "compile.h"
#include "topology.h"
#include "pipeline_prewarm.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace gfx_api
{

/// <summary>
/// Frame render-graph cache: blueprint, materialized passes, and compile result.
///
/// Owned by piemode (`pie_GetCachedFrameRenderGraph`). `ensureBuilt` rebuilds when
/// `RenderTopologySnapshot::materializeHash` changes (includes topology, allocated sizes,
/// SSAO divisors, and `backendEpoch`). A blueprint that samples history keeps two compiled
/// variants, one per phase; every other blueprint keeps a single variant. `execute` records
/// via `executeCompiledRenderGraph`; GPU submit and present are handled by `finishScreenFrame()`
/// in piemode.
/// </summary>
class CachedRenderGraph
{
public:
	/// Builds `PassGraphTopologyBlueprint` when topology changes (typically `fromSnapshot`).
	using BlueprintFactory = std::function<PassGraphTopologyBlueprint(const RenderTopologySnapshot&)>;

	void setBlueprintFactory(BlueprintFactory factory);
	/// Draw callbacks keyed by `PassId`; reused across rematerializations.
	void setRecordFuncs(RecordFuncTable funcs);

	/// Rebuild or rematerialize the variant for `historyPhase`; compile and warm backend layouts.
	void ensureBuilt(const RenderTopologySnapshot& snapshot, uint32_t historyPhase);
	/// Record the pass list for the phase of the last ensureBuilt call (no submit/present).
	/// Taking no phase argument makes a mismatched ensure/execute pair unrepresentable.
	void execute();
	/// True when the current blueprint contains `id`.
	/// Valid during `execute` (record callbacks may consult it to learn the frame's pass composition).
	bool blueprintContainsPass(PassId id) const;

	/// The pipelines each pass may bind (for `prewarmJob`).
	void setPassPipelines(PassPipelineTable table);
	/// The graph `snapshot` describes (one not shown yet, ex. behind a loading screen), built and compiled
	/// apart from the cached one (which it leaves as it is), and the pipelines its passes declare, to build ahead
	/// of its first frame. Empty if it can't be built.
	PipelinePrewarmJob prewarmJob(const RenderTopologySnapshot& snapshot) const;

private:
	struct Variant
	{
		std::vector<RenderPassDesc> passes;
		PassGraphCompileResult compileResult;
		uint64_t materializeHash = 0;
	};

	PassGraphTopologyBlueprint _blueprint;
	uint64_t _cachedTopologyHash = 0;
	bool _blueprintFailed = false;
#if defined(DEBUG)
	uint64_t _rebuildCount = 0;
#endif
	std::array<Variant, 2> _variants {};
	/// Phase of the last ensureBuilt call: the variant execute() records.
	uint32_t _ensuredPhase = 0;
	BlueprintFactory _blueprintFactory;
	RecordFuncTable _recordFuncs;
	PassPipelineTable _passPipelines;

	/// History blueprints alternate slots. Every other blueprint reuses variant 0.
	size_t variantIndex(uint32_t phase) const { return _blueprint.usesHistory() ? (phase & 1u) : 0u; }
	void invalidateCache(bool clearTopologyHash = true);
};

} // namespace gfx_api
