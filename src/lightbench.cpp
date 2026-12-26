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


#include "lib/framework/frame.h"

#include "lightbench.h"

#if defined(WZ_PERF_COUNTERS)

#include "lib/framework/fixedpoint.h"
#include "lib/framework/math_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/piedef.h"
#include "lib/ivis_opengl/pielighting.h"
#include "lib/ivis_opengl/piepalette.h"

#include "display3d.h"
#include "dynamicresolution.h"
#include "game_world.h"
#include "keybind.h"
#include "map.h"
#include "multiplay.h"
#include "terrain.h"
#include "version.h"
#include "warzoneconfig.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>

namespace lightbench
{
bool g_enabled = false;

using Clock = std::chrono::steady_clock;

struct Step
{
	size_t inView;   ///< lights in front of the camera
	size_t behind;   ///< lights behind the camera
};

// The first step repeats at the end, to show how far the timings drifted
static constexpr std::array<Step, 11> steps = {{
	{0, 0}, {25, 0}, {50, 0}, {50, 200}, {100, 0}, {200, 0}, {400, 0}, {800, 0}, {1600, 0}, {1600, 400}, {0, 0}
}};
static constexpr size_t maxInView = 1600;
static constexpr size_t maxBehind = 400;

static constexpr UDWORD settleTime = 3000;     ///< in ms, for the map to fade in and the textures to load
static constexpr size_t warmupFrames = 30;     ///< discarded, as GPU timings arrive a few frames late
static constexpr size_t measuredFrames = 200;

static FILE *outFile = nullptr;
static bool started = false;
static UDWORD firstFrameTime = 0;
static size_t currentStep = 0;
static size_t stepFrames = 0;
static size_t lastGpuFrame = 0;
static std::vector<double> gpuMs;
static std::vector<double> cpuMs;
static std::vector<double> frameMs;
static Clock::time_point lastFrameTime;
static size_t lightsKept = 0;
static glm::ivec2 gridSize(0);
static double lightsPerFragment = 0;
static Clock::time_point listsStart;
static std::vector<LIGHT> inViewLights;
static std::vector<LIGHT> behindLights;

bool open(const char *path)
{
	outFile = fopen(path, "w");
	if (outFile == nullptr)
	{
		debug(LOG_ERROR, "Could not open %s for the light benchmark", path);
		return false;
	}
	g_enabled = true;
	return true;
}

static void finish(int exitCode)
{
	fclose(outFile);
	outFile = nullptr;
	g_enabled = false;
	wzQuit(exitCode);
}

/// From 0 up to 1 (std::uniform_real_distribution may differ between standard libraries)
static float unitRandom(std::mt19937 &rng)
{
	return static_cast<float>(rng() >> 8) / static_cast<float>(1u << 24);
}

/// The position is in tiles from the point the camera looks at. (The camera faces -y)
static LIGHT makeLight(std::mt19937 &rng, size_t index, float tilesX, float tilesY)
{
	const int x = clip<int>(playerPos.p.x + static_cast<int>(tilesX * TILE_UNITS), TILE_UNITS, world_coord(gameWorld.map.width - 1) - 1);
	const int y = clip<int>(playerPos.p.z + static_cast<int>(tilesY * TILE_UNITS), TILE_UNITS, world_coord(gameWorld.map.height - 1) - 1);
	const int ground = map_Height(gameWorld.map, x, y);

	LIGHT light;
	switch (index % 10)
	{
	case 0:
	case 1:
	case 2:
	case 3:
	{
		// headlights
		const float heading = unitRandom(rng) * glm::radians(360.f);
		light.position = Vector3i(x, ground + 32, y);
		light.direction = glm::normalize(Vector3f(std::sin(heading), -0.22f, std::cos(heading)));
		light.cosOuter = 0.848f; // a half angle of 32 degrees
		light.range = 512;
		light.intensity = 1.6f;
		light.colour = pal_Colour(255, 240, 205);
		break;
	}
	case 9:
		// a fire
		light.position = Vector3i(x, ground + 28, y);
		light.range = 300;
		light.colour = pal_Colour(255, 147, 41);
		break;
	default:
		// a lamp on a building
		light.position = Vector3i(x, ground + 80, y);
		light.range = 256;
		light.colour = pal_Colour(255, 214, 150);
		break;
	}
	return light;
}

static void placeLights()
{
	std::mt19937 rng(2100);
	inViewLights.clear();
	for (size_t i = 0; i < maxInView; ++i)
	{
		const float tilesX = unitRandom(rng) * 28.f - 14.f;
		const float tilesY = unitRandom(rng) * 25.f - 22.f;
		inViewLights.push_back(makeLight(rng, i, tilesX, tilesY));
	}
	behindLights.clear();
	for (size_t i = 0; i < maxBehind; ++i)
	{
		// The camera is about 7 tiles behind the point it looks at
		const float tilesX = unitRandom(rng) * 60.f - 30.f;
		const float tilesY = unitRandom(rng) * 28.f + 16.f;
		behindLights.push_back(makeLight(rng, 9, tilesX, tilesY));
	}
}

static void holdCamera()
{
	playerPos.p.x = world_coord(gameWorld.map.width) / 2;
	playerPos.p.z = world_coord(gameWorld.map.height) / 2;
	playerPos.p.y = calculateCameraHeightAt(gameWorld.map, playerPos.p.x, playerPos.p.z);
	playerPos.r = Vector3i(DEG(360 + INITIAL_STARTING_PITCH), 0, 0);
	setViewDistance(STARTDISTANCE);
}

static void start()
{
	if (!war_getPointLightPerPixelLighting() || getTerrainShaderQuality() != TerrainShaderQuality::NORMAL_MAPPING)
	{
		debug(LOG_ERROR, "The light benchmark needs Terrain Appearance set to Remastered (HQ), and Point Lights to Per-Pixel (HQ)");
		finish(1);
		return;
	}

	auto &ctx = gfx_api::context::get();
	if (!ctx.supportsGpuFrameTiming())
	{
		debug(LOG_WARNING, "This graphics driver has no usable GPU timing, so the light benchmark only has the frame time");
	}
	if (war_getRenderResolutionPercent() == 0)
	{
		// Dynamic resolution would hide the cost of the lights
		dynamicResolutionSetFractionOverride(1.f);
	}

	const float ambient[4] = {0.15f, 0.17f, 0.25f, 1.f};
	const float sun[4] = {0.10f, 0.12f, 0.20f, 1.f};
	pie_Lighting0(LIGHT_AMBIENT, ambient);
	pie_Lighting0(LIGHT_DIFFUSE, sun);
	pie_Lighting0(LIGHT_SPECULAR, sun);

	placeLights();

	const auto sceneSize = ctx.usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::SceneColor);
	const auto &capacity = gfx_api::activeLightCapacity();
	fprintf(outFile, "# %s\n", version_getFormattedVersionString(false));
	fprintf(outFile, "# %s\n", ctx.getFormattedRendererInfoString().c_str());
	fprintf(outFile, "# scene %" PRIu32 "x%" PRIu32 ", map %dx%d, light data in a %s, at most %zu lights\n",
	        sceneSize.first, sceneSize.second, gameWorld.map.width, gameWorld.map.height,
	        gfx_api::to_string(ctx.lightDataTransport()), capacity.maxLights);
	fprintf(outFile, "lightsInView,lightsBehind,lightsKept,grid,lightsPerFragment,listsCpuMs,gpuMs,gpuMsP95,frameMs\n");
	started = true;
}

static double percentile(std::vector<double> &samples, double fraction)
{
	if (samples.empty())
	{
		return std::numeric_limits<double>::quiet_NaN();
	}
	const size_t index = std::min(static_cast<size_t>(static_cast<double>(samples.size()) * fraction), samples.size() - 1);
	std::nth_element(samples.begin(), samples.begin() + index, samples.end());
	return samples[index];
}

static void writeRow()
{
	const Step &step = steps[currentStep];
	fprintf(outFile, "%zu,%zu,%zu,%dx%d,%.1f,%.3f,%.3f,%.3f,%.3f\n",
	        step.inView, step.behind, lightsKept, gridSize.x, gridSize.y, lightsPerFragment,
	        percentile(cpuMs, 0.5), percentile(gpuMs, 0.5), percentile(gpuMs, 0.95), percentile(frameMs, 0.5));
	fflush(outFile);
}

void beginFrame()
{
	if (!g_enabled)
	{
		return;
	}
	holdCamera();
	if (!started)
	{
		if (firstFrameTime == 0)
		{
			if (runningMultiplayer())
			{
				debug(LOG_ERROR, "The light benchmark reveals the map, so it does not run in a multiplayer game");
				finish(1);
				return;
			}
			enableGodMode(); // unexplored ground is drawn black
			firstFrameTime = std::max<UDWORD>(realTime, 1);
		}
		if (realTime - firstFrameTime >= settleTime)
		{
			start();
		}
		return;
	}

	auto &ctx = gfx_api::context::get();
	if (ctx.supportsGpuFrameTiming() && !ctx.gpuFrameTimingEnabled())
	{
		// Pinning the dynamic resolution turns it off again
		ctx.setGpuFrameTimingEnabled(true);
	}
	const auto timing = ctx.getLastGpuFrameTiming();
	if (timing.has_value() && timing->frameNum != lastGpuFrame)
	{
		lastGpuFrame = timing->frameNum;
		if (stepFrames > warmupFrames)
		{
			gpuMs.push_back(static_cast<double>(timing->durationNs) / 1e6);
		}
	}
	const auto now = Clock::now();
	if (stepFrames > warmupFrames)
	{
		frameMs.push_back(std::chrono::duration<double, std::milli>(now - lastFrameTime).count());
	}
	lastFrameTime = now;
	if (++stepFrames <= warmupFrames + measuredFrames)
	{
		return;
	}
	writeRow();
	gpuMs.clear();
	cpuMs.clear();
	frameMs.clear();
	stepFrames = 0;
	if (++currentStep >= steps.size())
	{
		debug(LOG_INFO, "The light benchmark is done");
		finish(0);
	}
}

void replaceLights(LightingData &lightData)
{
	if (!started || !g_enabled)
	{
		return;
	}
	const Step &step = steps[currentStep];
	lightData.lights.assign(inViewLights.begin(), inViewLights.begin() + step.inView);
	lightData.lights.insert(lightData.lights.end(), behindLights.begin(), behindLights.begin() + step.behind);
	listsStart = Clock::now();
}

/// How many lights a fragment on the ground loops over, on average
static double averageGroundListLength(const LightGrid &grid, const glm::mat4 &viewProjection, const glm::vec3 &cameraPosition)
{
	const glm::ivec4 &area = grid.area();
	double lights = 0;
	double screenArea = 0;
	for (int y = 0; y < gameWorld.map.height; ++y)
	{
		for (int x = 0; x < gameWorld.map.width; ++x)
		{
			const glm::vec3 center(world_coord(x) + TILE_UNITS / 2, map_TileHeight(gameWorld.map, x, y), -(world_coord(y) + TILE_UNITS / 2));
			const glm::vec4 clip = viewProjection * glm::vec4(center, 1.f);
			if (clip.w <= 0.f || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w)
			{
				continue;
			}
			const double tileScreenArea = std::max(cameraPosition.y - center.y, 0.f) / (clip.w * clip.w * clip.w);
			screenArea += tileScreenArea;
			const int column = (world_coord(x) / grid.cellSize()) - area.x;
			const int row = (world_coord(y) / grid.cellSize()) - area.y;
			if (column >= 0 && row >= 0 && column < area.z && row < area.w)
			{
				lights += tileScreenArea * (grid.data()[(row * area.z + column) * 2 + 1] & 0xFF);
			}
		}
	}
	return screenArea > 0 ? lights / screenArea : 0;
}

void recordLists(const ILightingManager &lightManager, const glm::mat4 &viewProjection, const LightingSceneInfo &scene)
{
	if (!started || !g_enabled)
	{
		return;
	}
	const auto elapsed = Clock::now() - listsStart;
	if (stepFrames > warmupFrames)
	{
		cpuMs.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
	}
	if (stepFrames < warmupFrames + measuredFrames)
	{
		return;
	}
	if (gfx_api::activeLightCapacity().usesLightGrid)
	{
		const auto &lights = lightManager.getPointLightGrid();
		lightsKept = lights.lights.size() / 3;
		gridSize = glm::ivec2(lights.grid.area().z, lights.grid.area().w);
		lightsPerFragment = averageGroundListLength(lights.grid, viewProjection, scene.cameraPosition);
	}
	else
	{
		const auto &buckets = lightManager.getPointLightBuckets();
		lightsKept = buckets.lightsUsed;
		gridSize = glm::ivec2(static_cast<int>(buckets.bucketDimensionUsed));
		lightsPerFragment = static_cast<double>(buckets.indexEntriesUsed) / (gridSize.x * gridSize.y);
	}
}

} // namespace lightbench

#else // !defined(WZ_PERF_COUNTERS)

namespace lightbench
{
bool open(const char *)
{
	debug(LOG_ERROR, "This build has no light benchmark. Configure with -DWZ_PERF_COUNTERS=ON.");
	return false;
}
}

#endif // defined(WZ_PERF_COUNTERS)
