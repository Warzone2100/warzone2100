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
/** @file menuscene_timings.cpp
 * The GPU timing overlay (debug: --menu-scene-timings, or menuSceneTimings in the config).
 *
 * Every render pass of the title screen's frame is timed on the GPU (gfx_api::context::setGpuPassTimingEnabled),
 * averaged over a second (and at least 5 frames) and shown in the top left corner, with the peak, the frame interval,
 * the quality level and what the shadow atlas redrew. Every 10 seconds the averages also go to the log.
 *
 * With them, the GPU's frame span (gfx_api::context::setGpuFrameTimingEnabled): from the frame's first rendering
 * command to its last. The passes' sum leaves out the time between them, and the span shows it. The log also says
 * how long the GPU spent between the passes, and before which passes the most of it.
 */

#include "menuscene_internal.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/textdraw.h"
#include "../../warzoneconfig.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace menuscene
{

bool timingsFrameOnly = false;

namespace
{

/// The averages over a window of frames
struct Window
{
	struct Pass
	{
		double sumMs = 0.0;
		double peakMs = 0.0;
		size_t frames = 0;
		double gapSumMs = 0.0; ///< the time since the pass before it ended
	};
	std::vector<std::string> order; ///< the passes in execution order (as first seen)
	std::map<std::string, Pass> passes;
	size_t frames = 0;              ///< GPU measurements
	double totalSumMs = 0.0;
	double totalPeakMs = 0.0;
	double intervalSumMs = 0.0;     ///< the time between frames, as the CPU sees it
	size_t intervals = 0;
	double gapsSumMs = 0.0;         ///< the time between the passes (from the first one's start to the last one's end)
	double spanSumMs = 0.0;         ///< the GPU's frame span (its first rendering command to its last)
	double spanPeakMs = 0.0;
	size_t spans = 0;
	// The shadow atlas (on the frames the scene drew)
	size_t atlasFrames = 0;
	double atlasViews = 0.0;        ///< light views drawn (the key light counts one)
	size_t atlasAll = 0, atlasSome = 0, atlasNone = 0;
	double motionSum = 0.0;         ///< sky-map texels the casters moved per frame
	int domeCount = 0;

	void addPasses(const gfx_api::context::GpuPassTimings& timings)
	{
		double total = 0.0;
		const bool withStarts = timings.startsNs.size() == timings.durationsNs.size();
		double previousEndMs = 0.0;
		for (size_t i = 0; i < timings.names.size() && i < timings.durationsNs.size(); ++i)
		{
			const double ms = static_cast<double>(timings.durationsNs[i]) / 1e6;
			auto it = passes.find(timings.names[i]);
			if (it == passes.end())
			{
				order.push_back(timings.names[i]);
				it = passes.emplace(timings.names[i], Pass()).first;
			}
			it->second.sumMs += ms;
			it->second.peakMs = std::max(it->second.peakMs, ms);
			++it->second.frames;
			total += ms;
			if (withStarts)
			{
				const double startMs = static_cast<double>(timings.startsNs[i]) / 1e6;
				// (passes may overlap: no gap then)
				const double gap = (i > 0) ? std::max(startMs - previousEndMs, 0.0) : 0.0;
				it->second.gapSumMs += gap;
				gapsSumMs += gap;
				previousEndMs = std::max(previousEndMs, startMs + ms);
			}
		}
		++frames;
		totalSumMs += total;
		totalPeakMs = std::max(totalPeakMs, total);
	}

	void addSpan(uint64_t durationNs)
	{
		const double ms = static_cast<double>(durationNs) / 1e6;
		spanSumMs += ms;
		spanPeakMs = std::max(spanPeakMs, ms);
		++spans;
	}
};

struct Line
{
	std::unique_ptr<WzText> name;
	std::unique_ptr<WzText> average;
	std::unique_ptr<WzText> peak;
	PIELIGHT colour;
};

struct Timings
{
	bool enabledHere = false;  ///< this module turned the pass timing on
	bool unavailable = false;
	size_t lastFrameNum = static_cast<size_t>(-1);
	bool spanEnabledHere = false; ///< this module turned the frame timing on (for the frame span)
	size_t lastSpanFrameNum = static_cast<size_t>(-1);
	std::chrono::steady_clock::time_point lastFrame;
	bool haveLastFrame = false;
	std::chrono::steady_clock::time_point windowStart;
	std::chrono::steady_clock::time_point logStart;
	Window window;    ///< being collected (1 s)
	Window logWindow; ///< being collected (10 s)
	std::vector<Line> lines;
	int columnName = 0, columnAverage = 0, columnPeak = 0;
	int wideLine = 0; ///< the widest line without values (it may run across the columns)
};

Timings& timings()
{
	static Timings t;
	return t;
}

const char* qualityName()
{
	switch (menuScene_EffectiveQuality())
	{
	case MENU_SCENE_QUALITY::LOW: return "Low";
	case MENU_SCENE_QUALITY::LIVE: return "Live";
	case MENU_SCENE_QUALITY::MEDIUM: return "Medium";
	default: return "High";
	}
}

/// " at 85%": the scene drawn at a part of its targets (Auto quality, or the Render Resolution on Dynamic)
std::string renderScaleNote()
{
	const float fraction = gfx_api::context::get().getSceneRenderFraction();
	return (fraction < 1.f) ? astringf(" at %d%%", static_cast<int>(std::lround(fraction * 100.f))) : std::string();
}

std::string atlasSummary(const Window& w)
{
	if (w.atlasFrames == 0 || w.domeCount <= 0)
	{
		return "no shadow atlas";
	}
	const double n = static_cast<double>(w.atlasFrames);
	return astringf("atlas: %.1f of %d views/frame (all %.0f%%, some %.0f%%, none %.0f%%), motion %.2f texels/frame",
		w.atlasViews / n, w.domeCount + 1, 100.0 * static_cast<double>(w.atlasAll) / n, 100.0 * static_cast<double>(w.atlasSome) / n,
		100.0 * static_cast<double>(w.atlasNone) / n, w.motionSum / n);
}

void addLine(Timings& t, const std::string& name, const std::string& average, const std::string& peak, PIELIGHT colour, iV_fonts font = font_small)
{
	Line line;
	line.name = std::make_unique<WzText>(WzString::fromUtf8(name), font);
	line.average = std::make_unique<WzText>(WzString::fromUtf8(average), font);
	line.peak = std::make_unique<WzText>(WzString::fromUtf8(peak), font);
	line.colour = colour;
	if (average.empty() && peak.empty())
	{
		t.wideLine = std::max(t.wideLine, line.name->width());
	}
	else
	{
		t.columnName = std::max(t.columnName, line.name->width());
		t.columnAverage = std::max(t.columnAverage, line.average->width());
		t.columnPeak = std::max(t.columnPeak, line.peak->width());
	}
	t.lines.push_back(std::move(line));
}

/// The text for a finished window
void buildLines(Timings& t, const Window& w)
{
	t.lines.clear();
	t.columnName = t.columnAverage = t.columnPeak = t.wideLine = 0;
	const auto dims = gfx_api::context::get().getDrawableDimensions();
	addLine(t, astringf("Design Bay GPU timings (%s, %ux%u%s)", qualityName(), dims.first, dims.second, renderScaleNote().c_str()), "avg ms", "peak", WZCOL_WHITE, font_regular);
	if (t.unavailable)
	{
		addLine(t, "GPU timing isn't available with this renderer", "", "", WZCOL_WHITE);
		return;
	}
	if (timingsFrameOnly)
	{
		// (no pass timed: the frame span and the interval only)
		if (w.spans == 0)
		{
			addLine(t, "(waiting for measurements)", "", "", WZCOL_WHITE);
			return;
		}
		addLine(t, "GPU frame span (no pass timed)", astringf("%.2f", w.spanSumMs / static_cast<double>(w.spans)), astringf("%.2f", w.spanPeakMs), WZCOL_WHITE);
		if (w.intervals > 0)
		{
			const double interval = w.intervalSumMs / static_cast<double>(w.intervals);
			addLine(t, astringf("Frame interval (%.0f fps)", interval > 0.0 ? 1000.0 / interval : 0.0), astringf("%.2f", interval), "", pal_RGBA(160, 170, 180, 255));
		}
		return;
	}
	if (w.frames == 0)
	{
		addLine(t, "(waiting for measurements)", "", "", WZCOL_WHITE);
		return;
	}
	const double n = static_cast<double>(w.frames);
	const double total = w.totalSumMs / n;
	for (const std::string& name : w.order)
	{
		const Window::Pass& p = w.passes.at(name);
		// (averaged over every frame of the window: a pass absent from some frames costs nothing in those)
		const double average = p.sumMs / n;
		const bool heavy = total > 0.0 && average > 0.25 * total;
		addLine(t, name, astringf("%.2f", average), astringf("%.2f", p.peakMs), heavy ? pal_RGBA(255, 196, 92, 255) : pal_RGBA(200, 210, 220, 255));
	}
	addLine(t, astringf("GPU total (%zu frames)", w.frames), astringf("%.2f", total), astringf("%.2f", w.totalPeakMs), WZCOL_WHITE);
	addLine(t, "Between passes", astringf("%.2f", w.gapsSumMs / n), "", pal_RGBA(160, 170, 180, 255));
	if (w.spans > 0)
	{
		addLine(t, "GPU frame span (with the time between passes)", astringf("%.2f", w.spanSumMs / static_cast<double>(w.spans)), astringf("%.2f", w.spanPeakMs), pal_RGBA(160, 170, 180, 255));
	}
	if (w.intervals > 0)
	{
		const double interval = w.intervalSumMs / static_cast<double>(w.intervals);
		addLine(t, astringf("Frame interval (%.0f fps)", interval > 0.0 ? 1000.0 / interval : 0.0), astringf("%.2f", interval), "", pal_RGBA(160, 170, 180, 255));
	}
	addLine(t, atlasSummary(w), "", "", pal_RGBA(110, 205, 240, 255));
}

void logWindow(const Window& w, double seconds)
{
	if (timingsFrameOnly)
	{
		if (w.spans > 0)
		{
			const auto dims = gfx_api::context::get().getDrawableDimensions();
			const double interval = (w.intervals > 0) ? w.intervalSumMs / static_cast<double>(w.intervals) : 0.0;
			debug(LOG_INFO, "Design Bay timings (%s, %ux%u%s, %s, %.0f s, %zu frames, no pass timed): frame span %.2f ms (peak %.2f), frame interval %.2f ms",
				qualityName(), dims.first, dims.second, renderScaleNote().c_str(), gfx_api::context::get().getFormattedRendererInfoString().c_str(), seconds, w.spans,
				w.spanSumMs / static_cast<double>(w.spans), w.spanPeakMs, interval);
		}
		return;
	}
	if (w.frames == 0)
	{
		return;
	}
	const double n = static_cast<double>(w.frames);
	std::string passes;
	for (const std::string& name : w.order)
	{
		passes += astringf("%s%s %.2f", passes.empty() ? "" : ", ", name.c_str(), w.passes.at(name).sumMs / n);
	}
	const auto dims = gfx_api::context::get().getDrawableDimensions();
	const double interval = (w.intervals > 0) ? w.intervalSumMs / static_cast<double>(w.intervals) : 0.0;
	std::string span = (w.spans > 0)
		? astringf(", frame span %.2f ms (peak %.2f)", w.spanSumMs / static_cast<double>(w.spans), w.spanPeakMs)
		: std::string();
	// The time between the passes, and the passes after the longest of it
	std::vector<std::pair<double, std::string>> gaps;
	for (const std::string& name : w.order)
	{
		gaps.emplace_back(w.passes.at(name).gapSumMs / n, name);
	}
	std::sort(gaps.begin(), gaps.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
	span += astringf(", between passes %.2f ms (most before", w.gapsSumMs / n);
	for (size_t i = 0; i < gaps.size() && i < 3; ++i)
	{
		span += astringf("%s %s %.2f", (i > 0) ? "," : "", gaps[i].second.c_str(), gaps[i].first);
	}
	span += ")";
	debug(LOG_INFO, "Design Bay timings (%s, %ux%u%s, %s, %.0f s, %zu frames): GPU %.2f ms (peak %.2f)%s, frame interval %.2f ms; %s; %s",
		qualityName(), dims.first, dims.second, renderScaleNote().c_str(), gfx_api::context::get().getFormattedRendererInfoString().c_str(), seconds, w.frames,
		w.totalSumMs / n, w.totalPeakMs, span.c_str(), interval, passes.c_str(), atlasSummary(w).c_str());
}

void noteAtlas(Window& w, const ShadowAtlasState& state, const QualitySettings& quality)
{
	if (quality.atlasSize == 0 || !state.valid)
	{
		return;
	}
	++w.atlasFrames;
	w.atlasViews += state.viewsDrawn;
	w.motionSum += std::min(state.motionTexels, 100.f);
	w.domeCount = state.domeCount;
	switch (state.refresh)
	{
	case ShadowAtlasState::Refresh::All: ++w.atlasAll; break;
	case ShadowAtlasState::Refresh::Some: ++w.atlasSome; break;
	case ShadowAtlasState::Refresh::None: ++w.atlasNone; break;
	}
}

} // anonymous namespace

void timingsRender()
{
	Timings& t = timings();
	auto& ctx = gfx_api::context::get();
	const auto now = std::chrono::steady_clock::now();
	if (!t.enabledHere && !t.unavailable)
	{
		if (timingsFrameOnly ? ctx.supportsGpuFrameTiming() : (ctx.gpuPassTimingEnabled() || ctx.setGpuPassTimingEnabled(true)))
		{
			t.enabledHere = true;
			debug(LOG_INFO, "Design Bay: GPU timing overlay on (%s)", ctx.getFormattedRendererInfoString().c_str());
		}
		else
		{
			t.unavailable = true;
			debug(LOG_INFO, "Design Bay: GPU timing isn't available with this renderer");
		}
		t.windowStart = t.logStart = now;
		buildLines(t, Window());
	}
	// (the frame span: kept on, as dynamic resolution may turn it off when it stops)
	if (t.enabledHere && ctx.supportsGpuFrameTiming() && !ctx.gpuFrameTimingEnabled() && ctx.setGpuFrameTimingEnabled(true))
	{
		t.spanEnabledHere = true;
	}

	// This frame
	if (t.haveLastFrame)
	{
		const double ms = std::chrono::duration<double, std::milli>(now - t.lastFrame).count();
		for (Window* w : {&t.window, &t.logWindow})
		{
			w->intervalSumMs += ms;
			++w->intervals;
		}
	}
	t.lastFrame = now;
	t.haveLastFrame = true;
	const Scene& s = scene();
	if (s.redrawThisFrame)
	{
		noteAtlas(t.window, s.atlasState, s.frame.quality);
		noteAtlas(t.logWindow, s.atlasState, s.frame.quality);
	}
	const auto measured = ctx.getLastGpuPassTimings();
	if (measured.has_value() && measured->frameNum != t.lastFrameNum)
	{
		t.lastFrameNum = measured->frameNum;
		t.window.addPasses(measured.value());
		t.logWindow.addPasses(measured.value());
	}
	const auto span = ctx.getLastGpuFrameTiming();
	if (span.has_value() && span->frameNum != t.lastSpanFrameNum)
	{
		t.lastSpanFrameNum = span->frameNum;
		t.window.addSpan(span->durationNs);
		t.logWindow.addSpan(span->durationNs);
	}
	// (a window is a second, and at least 5 measurements on a slow renderer, up to 10 seconds)
	const auto windowAge = now - t.windowStart;
	const size_t measurements = timingsFrameOnly ? t.window.spans : t.window.frames;
	if ((windowAge >= std::chrono::seconds(1) && measurements >= 5) || windowAge >= std::chrono::seconds(10))
	{
		buildLines(t, t.window);
		t.window = Window();
		t.windowStart = now;
	}
	if (now - t.logStart >= std::chrono::seconds(10))
	{
		logWindow(t.logWindow, std::chrono::duration<double>(now - t.logStart).count());
		t.logWindow = Window();
		t.logStart = now;
	}

	// The panel, in the top left corner
	const int pad = 8;
	const int gap = 18;
	const int x = 12;
	int y = 12;
	int height = pad;
	for (const Line& line : t.lines)
	{
		height += line.name->lineSize() + 2;
	}
	height += pad;
	const int width = pad + std::max(t.columnName + gap + t.columnAverage + gap + t.columnPeak, t.wideLine) + pad;
	pie_UniTransBoxFill(static_cast<float>(x), static_cast<float>(y), static_cast<float>(x + width), static_cast<float>(y + height), pal_RGBA(6, 10, 16, 200));
	y += pad;
	for (const Line& line : t.lines)
	{
		y += line.name->lineSize();
		line.name->render(static_cast<float>(x + pad), static_cast<float>(y), line.colour);
		const int averageRight = x + pad + t.columnName + gap + t.columnAverage;
		line.average->render(static_cast<float>(averageRight - line.average->width()), static_cast<float>(y), line.colour);
		const int peakRight = averageRight + gap + t.columnPeak;
		line.peak->render(static_cast<float>(peakRight - line.peak->width()), static_cast<float>(y), line.colour);
		y += 2;
	}
}

void timingsRelease()
{
	Timings& t = timings();
	if (t.enabledHere && !timingsFrameOnly)
	{
		gfx_api::context::get().setGpuPassTimingEnabled(false);
	}
	if (t.spanEnabledHere)
	{
		gfx_api::context::get().setGpuFrameTimingEnabled(false);
	}
	t = Timings();
}

} // namespace menuscene
