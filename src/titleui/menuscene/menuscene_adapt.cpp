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
/** @file menuscene_adapt.cpp
 * How the Design Bay is drawn, adapted to how fast the GPU draws it.
 *
 * - At very high pixel counts the scene draws a fraction of its targets whatever the GPU, at most RESOLUTION_CAP's
 *   pixels (the UI stays at full resolution).
 * - From the GPU's time for the frames that draw the scene (timestamps, smoothed), against a budget of 60 fps (or
 *   the display's frame time, if longer), the render resolution goes down to 75% of native, and back up with
 *   headroom. It's a sub-rectangle of the targets (no reallocation). Under a Render Resolution below 100%, the floor
 *   stays at 75% of native (ex. at 80%, down to 75/80 of the targets, and at 75% or below, not at all).
 * - With the quality on Auto, still over budget at the floor for a few seconds, the quality goes one level down
 *   (High, Medium, Low) once the unit isn't center stage. Not back up within the session, and not saved.
 * - When even the floor would be over budget (estimated by scaling the GPU time by the pixels), the resolution goes
 *   straight to the floor, and with the quality on Auto a level down is due at once.
 *
 * Every quality level adapts its resolution (the title screen's own, not the game's Render Resolution option).
 * A quality from the command line or a capture doesn't adapt, and nothing adapts without GPU timestamps.
 */

#include "menuscene_internal.h"
#include "menuscene_adapt.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/gfx_api.h"

#include "../../dynamicresolution.h"
#include "../../warzoneconfig.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace menuscene
{

namespace
{

/// The lowest resolution, as a share of the native one (the Render Resolution's scale and the fraction together),
/// or of the capped one
constexpr float MIN_SCALE = 0.75f;
/// The most pixels the scene draws, by default (2560 x 1440)
constexpr uint64_t RESOLUTION_CAP = 2560ull * 1440ull;
constexpr float FRACTION_STEP = 0.05f;
constexpr size_t ADJUST_INTERVAL_FRAMES = 30;
/// Frames not sampled after the scene starts or changes quality (its first frames: surfaces, caches)
constexpr size_t WARMUP_FRAMES = 60;
/// Step the resolution down above this share of the budget, back up below the lower one
constexpr double UPPER_BUDGET_SHARE = 0.90;
constexpr double LOWER_BUDGET_SHARE = 0.70;
constexpr double SMOOTHING_ALPHA = 0.10;
/// Over budget at the lowest resolution this long: a quality level down
constexpr double DROP_AFTER_SECONDS = 3.0;
/// ... once the unit isn't center stage, or after this long anyway
constexpr double DROP_WAIT_SECONDS = 15.0;
constexpr double MIN_FRAME_RATE = 60.0;

struct AdaptState
{
	bool timingEnabledHere = false; ///< this enabled the GPU frame timing (so disables it again)
	bool fractionSet = false;       ///< this set the scene's render fraction (so resets it)
	float fraction = 1.f;
	int qualityDrops = 0;
	double smoothedNs = 0.0;
	bool haveSample = false;
	size_t lastSampleFrame = 0;
	size_t framesSinceAdjust = 0;
	size_t warmup = WARMUP_FRAMES;
	double overBudgetSeconds = 0.0;
	double dropPendingSeconds = -1.0; ///< a drop is due (and has waited this long), or -1
	/// The frames the scene drew in full (a measurement is used only for those), by frame number
	std::array<size_t, 16> drawnFrames = {};
	size_t drawnNext = 0;
	bool loggedUnavailable = false;
};

AdaptState state;
/// The most pixels the scene draws (0: no cap), set with --menu-scene-res-cap
uint64_t resolutionCap = RESOLUTION_CAP;
float loggedCapFraction = 1.f;

/// The highest fraction of the scene's targets: all of them, or few enough to stay within the resolution cap
/// (no lower than gfx_api::context::minSceneRenderFraction)
float maxFraction()
{
	if (resolutionCap == 0)
	{
		return 1.f;
	}
	auto& ctx = gfx_api::context::get();
	const auto drawable = ctx.getDrawableDimensions();
	const double targetScale = static_cast<double>(ctx.getSceneRenderScalePercent()) / 100.0;
	const double pixels = static_cast<double>(drawable.first) * drawable.second * targetScale * targetScale;
	if (!(pixels > static_cast<double>(resolutionCap)))
	{
		return 1.f;
	}
	const float fraction = static_cast<float>(std::sqrt(static_cast<double>(resolutionCap) / pixels));
	return std::clamp(fraction, gfx_api::context::minSceneRenderFraction, 1.f);
}

/// The lowest fraction of the scene's targets: down to MIN_SCALE of the native resolution whatever the targets'
/// scale, or of the capped resolution
float minFraction(float highest)
{
	const float targetScale = static_cast<float>(gfx_api::context::get().getSceneRenderScalePercent()) / 100.f;
	const float share = std::min(MIN_SCALE / std::max(targetScale, 0.01f), 1.f);
	return std::clamp(share * highest, gfx_api::context::minSceneRenderFraction, highest);
}

void logCap(float highest)
{
	if (highest != loggedCapFraction)
	{
		loggedCapFraction = highest;
		const auto drawable = gfx_api::context::get().getDrawableDimensions();
		debug(LOG_INFO, "Design Bay: drawing at most %d%% of the resolution (at most %llu pixels, the window %ux%u)",
			static_cast<int>(std::lround(highest * 100.f)), static_cast<unsigned long long>(resolutionCap),
			static_cast<unsigned>(drawable.first), static_cast<unsigned>(drawable.second));
	}
}

double budgetNs()
{
	float refresh = wzGetCurrentDisplayRefreshRate();
	if (!(refresh > 0.f))
	{
		refresh = 60.f;
	}
	return 1e9 / std::min(static_cast<double>(refresh), MIN_FRAME_RATE);
}

bool drewFrame(size_t frameNum)
{
	return std::find(state.drawnFrames.begin(), state.drawnFrames.end(), frameNum) != state.drawnFrames.end();
}

void restartSampling()
{
	state.haveSample = false;
	state.framesSinceAdjust = 0;
	state.warmup = WARMUP_FRAMES;
	state.overBudgetSeconds = 0.0;
	state.drawnFrames.fill(0);
}

void setFraction(float fraction)
{
	auto& ctx = gfx_api::context::get();
	if (fraction < 1.f || state.fractionSet || ctx.getSceneRenderFraction() != 1.f)
	{
		ctx.setSceneRenderFraction(fraction);
		state.fractionSet = fraction < 1.f;
	}
	state.fraction = fraction;
}

} // anonymous namespace

AdaptMode adaptMode()
{
	if (captureMode() || qualityOverridden())
	{
		return AdaptMode::Off;
	}
	if (war_getMenuSceneQuality() == MENU_SCENE_QUALITY::AUTO)
	{
		return AdaptMode::Full;
	}
	return AdaptMode::ResolutionOnly;
}

int adaptQualityDrops()
{
	return state.qualityDrops;
}

float adaptFraction()
{
	return state.fraction;
}

bool adaptUpdate(double dt, bool centerStage)
{
	auto& ctx = gfx_api::context::get();
	// (pinned for testing: --drs-fraction)
	if (const auto pinned = dynamicResolutionFractionOverride())
	{
		setFraction(pinned.value());
		return false;
	}
	const float highest = maxFraction();
	logCap(highest);
	const AdaptMode mode = adaptMode();
	if (mode == AdaptMode::Off || !ctx.supportsGpuFrameTiming())
	{
		if (mode != AdaptMode::Off && !state.loggedUnavailable)
		{
			state.loggedUnavailable = true;
			debug(LOG_INFO, "Design Bay: no GPU frame timing with this renderer, so its quality doesn't adapt");
		}
		setFraction(highest);
		return false;
	}
	if (!ctx.gpuFrameTimingEnabled())
	{
		if (!ctx.setGpuFrameTimingEnabled(true))
		{
			setFraction(highest);
			return false;
		}
		state.timingEnabledHere = true;
	}

	// The latest measurement, if of a frame the scene drew in full
	const auto timing = ctx.getLastGpuFrameTiming();
	if (timing.has_value() && timing->frameNum != state.lastSampleFrame)
	{
		state.lastSampleFrame = timing->frameNum;
		if (state.warmup > 0)
		{
			--state.warmup;
		}
		else if (drewFrame(timing->frameNum))
		{
			const double ns = static_cast<double>(timing->durationNs);
			state.smoothedNs = state.haveSample ? state.smoothedNs + SMOOTHING_ALPHA * (ns - state.smoothedNs) : ns;
			state.haveSample = true;
		}
	}
	if (!state.haveSample)
	{
		setFraction(std::min(state.fraction, highest));
		return false;
	}

	const double budget = budgetNs();
	const bool over = state.smoothedNs > UPPER_BUDGET_SHARE * budget;
	// (the Render Resolution or the window may have changed meanwhile)
	const float lowest = minFraction(highest);
	state.fraction = std::clamp(state.fraction, lowest, highest);
	bool dropQuality = false;
	if (++state.framesSinceAdjust >= ADJUST_INTERVAL_FRAMES)
	{
		state.framesSinceAdjust = 0;
		float fraction = state.fraction;
		const double floorShare = static_cast<double>(lowest) / static_cast<double>(std::max(state.fraction, 0.01f));
		const bool overAtFloor = state.smoothedNs * floorShare * floorShare > UPPER_BUDGET_SHARE * budget;
		if (over && overAtFloor)
		{
			fraction = lowest;
			if (mode == AdaptMode::Full && state.qualityDrops < 2 && state.dropPendingSeconds < 0.0)
			{
				debug(LOG_INFO, "Design Bay: over budget even at %d%% (GPU %.2f ms a frame at %d%%, budget %.2f ms)",
					static_cast<int>(std::lround(lowest * 100.f)), state.smoothedNs / 1e6,
					static_cast<int>(std::lround(state.fraction * 100.f)), budget / 1e6);
				state.dropPendingSeconds = 0.0;
			}
		}
		else if (over)
		{
			fraction -= FRACTION_STEP;
		}
		else if (state.smoothedNs < LOWER_BUDGET_SHARE * budget)
		{
			fraction += FRACTION_STEP;
		}
		fraction = std::clamp(fraction, lowest, highest);
		if (fraction != state.fraction)
		{
			debug(LOG_INFO, "Design Bay: drawing at %d%% (GPU %.2f ms a frame, budget %.2f ms)",
				static_cast<int>(std::lround(fraction * 100.f)), state.smoothedNs / 1e6, budget / 1e6);
			state.fraction = fraction;
		}
	}

	// Still over budget at the lowest resolution: a quality level down (once the unit isn't center stage)
	if (mode == AdaptMode::Full && state.qualityDrops < 2)
	{
		state.overBudgetSeconds = (over && state.fraction <= lowest) ? state.overBudgetSeconds + dt : 0.0;
		if (state.dropPendingSeconds < 0.0 && state.overBudgetSeconds >= DROP_AFTER_SECONDS)
		{
			state.dropPendingSeconds = 0.0;
		}
		if (state.dropPendingSeconds >= 0.0)
		{
			state.dropPendingSeconds += dt;
			if (!centerStage || state.dropPendingSeconds >= DROP_WAIT_SECONDS)
			{
				++state.qualityDrops;
				debug(LOG_INFO, "Design Bay: a quality level down (GPU %.2f ms a frame at %d%%, budget %.2f ms)",
					state.smoothedNs / 1e6, static_cast<int>(std::lround(state.fraction * 100.f)), budget / 1e6);
				state.dropPendingSeconds = -1.0;
				dropQuality = true;
				restartSampling();
			}
		}
	}
	setFraction(state.fraction);
	return dropQuality;
}

void adaptNoteFrame(bool drawsScene)
{
	if (drawsScene && gfx_api::context::isInitialized())
	{
		state.drawnFrames[state.drawnNext] = gfx_api::context::get().current_FrameNum();
		state.drawnNext = (state.drawnNext + 1) % state.drawnFrames.size();
	}
}

void adaptRelease()
{
	if (!gfx_api::context::isInitialized())
	{
		state = AdaptState();
		return;
	}
	auto& ctx = gfx_api::context::get();
	if (state.fractionSet)
	{
		ctx.setSceneRenderFraction(1.f);
	}
	if (state.timingEnabledHere)
	{
		ctx.setGpuFrameTimingEnabled(false);
	}
	// (the quality drops stay for the session)
	const int drops = state.qualityDrops;
	const bool logged = state.loggedUnavailable;
	state = AdaptState();
	loggedCapFraction = 1.f;
	state.qualityDrops = drops;
	state.loggedUnavailable = logged;
}

} // namespace menuscene

void menuScene_SetResolutionCap(uint32_t width, uint32_t height)
{
	menuscene::resolutionCap = static_cast<uint64_t>(width) * height;
}
