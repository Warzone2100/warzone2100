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
/** \file
 *  Measures the GPU time of each render pass, enabled by --passtimings=<file>.
 */

#include "passtimings.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_api.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace passtimings
{

/// Frames skipped at the start, while textures and pipelines load
static constexpr size_t WARM_UP_FRAMES = 30;
/// The results are written after this many frames, then each time the count doubles (in case the run is killed)
static constexpr size_t FIRST_WRITE_FRAMES = 32;

struct PassTimes
{
	size_t order = 0;                 ///< position in the first frame that had it
	std::vector<uint64_t> durationsNs;
};

static std::string s_path;
static bool s_enabled = false;
static size_t s_framesSeen = 0;
static size_t s_framesMeasured = 0;
static size_t s_nextWrite = FIRST_WRITE_FRAMES;
static size_t s_lastFrameNum = 0;
static std::map<std::string, PassTimes> s_passes;

static void write()
{
	FILE *file = fopen(s_path.c_str(), "w");
	if (file == nullptr)
	{
		debug(LOG_ERROR, "Could not write the pass timings to \"%s\"", s_path.c_str());
		return;
	}
	std::vector<const std::pair<const std::string, PassTimes> *> passes;
	for (const auto &pass : s_passes)
	{
		passes.push_back(&pass);
	}
	std::sort(passes.begin(), passes.end(), [](const auto *a, const auto *b) { return a->second.order < b->second.order; });

	fprintf(file, "pass,frames,mean_us,median_us,p95_us\n");
	for (const auto *pass : passes)
	{
		std::vector<uint64_t> sorted = pass->second.durationsNs;
		std::sort(sorted.begin(), sorted.end());
		double total = 0.0;
		for (uint64_t duration : sorted)
		{
			total += static_cast<double>(duration);
		}
		// The mean is over all frames, including those without this pass
		fprintf(file, "%s,%zu,%.1f,%.1f,%.1f\n", pass->first.c_str(), sorted.size(), total / static_cast<double>(s_framesMeasured) / 1000.0,
		        static_cast<double>(sorted[sorted.size() / 2]) / 1000.0, static_cast<double>(sorted[sorted.size() * 95 / 100]) / 1000.0);
	}
	fclose(file);
}

void open(const char *path)
{
	s_path = path;
}

void endOfFrame()
{
	if (s_path.empty())
	{
		return;
	}
	auto &context = gfx_api::context::get();
	if (!s_enabled)
	{
		s_enabled = true; // even if unsupported, so that it only tries once
		if (!context.setGpuPassTimingEnabled(true))
		{
			debug(LOG_ERROR, "This graphics backend can't time render passes");
			s_path.clear();
			return;
		}
	}
	// Results arrive a few frames late, and some frames may be skipped
	const auto timings = context.getLastGpuPassTimings();
	if (!timings.has_value() || timings->frameNum == s_lastFrameNum)
	{
		return;
	}
	s_lastFrameNum = timings->frameNum;
	if (++s_framesSeen <= WARM_UP_FRAMES)
	{
		return;
	}
	++s_framesMeasured;
	for (size_t i = 0; i < timings->names.size() && i < timings->durationsNs.size(); ++i)
	{
		const auto result = s_passes.emplace(timings->names[i], PassTimes());
		if (result.second)
		{
			result.first->second.order = i;
		}
		result.first->second.durationsNs.push_back(timings->durationsNs[i]);
	}
	if (s_framesMeasured == s_nextWrite)
	{
		s_nextWrite *= 2;
		write();
	}
}

void close()
{
	if (s_framesMeasured > 0)
	{
		write();
	}
}

} // namespace passtimings
