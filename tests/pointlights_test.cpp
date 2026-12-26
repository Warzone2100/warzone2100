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

// Unit tests for culling, ranking and listing point lights (lib/ivis_opengl/pielighting_pointlights.cpp, light_grid.cpp and culling.cpp).
// Build with -DWZ_BUILD_POINT_LIGHTS_TEST=ON (target: pointlights_test). Exits nonzero on failure.

#include "lib/framework/wzapp.h"
#include "lib/framework/vector.h" // before anything else that includes glm
#include "lib/ivis_opengl/culling.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/gfx_api_gl.h"
#include "lib/ivis_opengl/gfx_api_null.h"
#if defined(WZ_VULKAN_ENABLED)
#include "lib/ivis_opengl/gfx_api_vk.h"
#endif
#include "lib/ivis_opengl/light_grid.h"
#include "lib/ivis_opengl/pielighting_pointlights.h"
#include "lib/ivis_opengl/render_graph/topology.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

// Stubs for what framework and ivis call in the game and the SDL backend
bool wzIsFullscreen()
{
	return false;
}

bool wzChangeWindowMode(WINDOW_MODE, bool)
{
	return true;
}

void wzDisplayDialog(DialogType, const char*, const char*)
{
}

void wzResetGfxSettingsOnFailure()
{
}

void wzDisplayFatalGfxBackendFailure(const std::string&)
{
}

bool wzPromptToChangeGfxBackendOnFailure(const std::string&)
{
	return false;
}

void wzProcessPendingWindowChanges()
{
}

uint32_t wzGetTicks()
{
	return 0;
}

void inputInitialise()
{
}

void addDumpInfo(const char*)
{
}

void debugOutputSearchPaths()
{
}

void debugOutputSearchPathMountErrors()
{
}

unsigned screenWidth = 0;
unsigned screenHeight = 0;

enum CONSOLE_TEXT_JUSTIFICATION
{
	LEFT_JUSTIFY,
	DEFAULT_JUSTIFY = LEFT_JUSTIFY,
	RIGHT_JUSTIFY,
	CENTRE_JUSTIFY
};

char ConsoleString[255];

bool addConsoleMessage(const char*, CONSOLE_TEXT_JUSTIFICATION, int, bool, unsigned)
{
	return true;
}

WZ_THREAD* wzThreadCreate(int (*)(void*), void*, const char*)
{
	return nullptr;
}

int wzThreadJoin(WZ_THREAD*)
{
	return 0;
}

void wzThreadStart(WZ_THREAD*)
{
}

void wzThreadDetach(WZ_THREAD*)
{
}

void pie_ResetInGame3DFrameContextForFrame()
{
}

namespace
{
class StubTopologyQuery final : public gfx_api::IRenderTopologyQuery
{
public:
	bool isTitleScreenActive() const override { return false; }
	ShadowMode shadowMode() const override { return ShadowMode::Fallback_Stencil_Shadows; }
	bool hasBackdrop() const override { return false; }
	bool headlessOrSkipDrawing() const override { return true; }
	bool isLoadingScreenActive() const override { return false; }
	bool isVideoPlaybackActive() const override { return false; }
	uint32_t numDepthPasses() const override { return 0; }
	bool sceneMsaa() const override { return false; }
	bool swapchainMsaa() const override { return false; }
	uint64_t backendEpoch() const override { return 0; }
	std::pair<uint32_t, uint32_t> drawableDimensions() const override { return {0, 0}; }
	std::pair<uint32_t, uint32_t> sceneColorDimensions() const override { return {0, 0}; }
	bool sceneUpscaleActive() const override { return false; }
	bool smaaActive() const override { return false; }
	bool smaaIntermediateActive() const override { return false; }
	bool hdrSceneActive() const override { return false; }
	gfx_api::SceneEffectSurfaces sceneEffectSurfaces() const override { return {}; }
	uint32_t shadowMapSize() const override { return 0; }
	bool debugOverlaysEnabled() const override { return false; }
	bool inGameWorldFrozen() const override { return false; }
};

class NullImpl final : public gfx_api::backend_Null_Impl
{
public:
	void swapWindow() override { }
	bool setSwapInterval(gfx_api::context::swap_interval_mode) override { return true; }
	gfx_api::context::swap_interval_mode getSwapInterval() const override { return gfx_api::context::swap_interval_mode::vsync; }
};

class NullFactory final : public gfx_api::backend_Impl_Factory
{
public:
	std::unique_ptr<gfx_api::backend_Null_Impl> createNullBackendImpl() const override { return std::make_unique<NullImpl>(); }
	std::unique_ptr<gfx_api::backend_OpenGL_Impl> createOpenGLBackendImpl() const override { return nullptr; }
#if defined(WZ_VULKAN_ENABLED)
	std::unique_ptr<gfx_api::backend_Vulkan_Impl> createVulkanBackendImpl() const override { return nullptr; }
#endif
};
} // namespace

gfx_api::IRenderTopologyQuery& gfx_api::getGameRenderTopologyQuery()
{
	static StubTopologyQuery query;
	return query;
}

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char* what)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL: %s\n", what);
	}
}

using LightManager = renderingRemastered::LightingManager;

struct Camera
{
	glm::mat4 viewProjection = glm::mat4(1.f);
	glm::vec3 position = glm::vec3(0.f);
};

/// The matrices of drawTiles() and pie_PerspectiveGet() at 1920x1080, looking north at the map's origin
static Camera makeCamera(float pitchDegrees = -40.f, float distance = 2600.f, float pivotHeight = 500.f)
{
	constexpr float width = 1920.f;
	constexpr float height = 1080.f;
	const float scale = (height * 5.f / 4.f / 6.f) / 100.f;
	const glm::mat4 projection = glm::frustum(-width / 6.f, width / 6.f, -height / 6.f, height / 6.f, 330.f, 45000.f)
		* glm::scale(glm::mat4(1.f), glm::vec3(1.f, 1.f, -1.f));
	const glm::mat4 view = glm::translate(glm::mat4(1.f), glm::vec3(0.f, 0.f, distance))
		* glm::scale(glm::mat4(1.f), glm::vec3(scale))
		* glm::rotate(glm::mat4(1.f), glm::radians(pitchDegrees), glm::vec3(1.f, 0.f, 0.f))
		* glm::translate(glm::mat4(1.f), glm::vec3(0.f, -pivotHeight, 0.f));
	return {projection * view, glm::vec3(glm::inverse(view) * glm::vec4(0.f, 0.f, 0.f, 1.f))};
}

static LIGHT makeLight(int x, int height, int z, unsigned range, float intensity = 1.f)
{
	LIGHT light;
	light.position = Vector3i(x, height, z);
	light.range = range;
	light.colour.fromRGBA(255, 200, 150, 255);
	light.intensity = intensity;
	return light;
}

static LIGHT makeCone(int x, int height, int z, unsigned range, const glm::vec3& direction, float halfAngleDegrees)
{
	LIGHT light = makeLight(x, height, z, range);
	const glm::vec3 unit = glm::normalize(direction);
	light.direction = Vector3f(unit.x, unit.y, unit.z);
	light.cosOuter = std::cos(glm::radians(halfAngleDegrees));
	return light;
}

/// In world space (z negated)
static glm::vec3 worldPosition(const LIGHT& light)
{
	return glm::vec3(light.position.x, light.position.y, -light.position.z);
}

/// Both ways to find a fragment's lights: by map tile (buffer transports) and by screen bucket (uniform block transport)
static bool useLightGrid = true;

static void setLimit(size_t maxLights)
{
	gfx_api::light_capacity capacity;
	capacity.maxLights = maxLights;
	capacity.usesLightGrid = useLightGrid;
	gfx_api::setActiveLightCapacity(capacity);
}

static void run(LightManager& manager, const std::vector<LIGHT>& lights, const Camera& camera)
{
	LightingData data;
	data.lights = lights;
	LightMap lightmap;
	LightingSceneInfo scene;
	scene.cameraPosition = camera.position;
	scene.groundHeightAt = [](int32_t, int32_t) { return 0; };
	scene.lowestGround = [](int32_t, int32_t, int32_t) { return 0; };
	manager.SetFrameStart();
	manager.ComputeFrameData(data, lightmap, camera.viewProjection, scene);
}

static size_t lightCount(const LightManager& manager)
{
	return useLightGrid ? manager.getPointLightGrid().lights.size() / 3 : manager.getPointLightBuckets().lightsUsed;
}

static size_t listDataSize(const LightManager& manager)
{
	return useLightGrid ? manager.getPointLightGrid().grid.data().size() : manager.getPointLightBuckets().indexEntriesUsed;
}

/// The light's three vec4s, as the shaders read them
static std::array<glm::vec4, 3> uploadedLight(const LightManager& manager, size_t index)
{
	if (useLightGrid)
	{
		const auto& lights = manager.getPointLightGrid().lights;
		return {lights[index * 3], lights[index * 3 + 1], lights[index * 3 + 2]};
	}
	const auto& buckets = manager.getPointLightBuckets();
	return {buckets.positionAndInverseRangeSq[index], buckets.colorAndIntensity[index], buckets.coneAxisAndOffset[index]};
}

/// The light's index in the uploaded list, or -1
static int findLight(const LightManager& manager, const LIGHT& light)
{
	for (size_t i = 0; i < lightCount(manager); ++i)
	{
		const glm::vec3 position = glm::vec3(uploadedLight(manager, i)[0]);
		if (glm::distance(position, glm::vec3(light.position.x, light.position.y, light.position.z)) < 0.5f)
		{
			return static_cast<int>(i);
		}
	}
	return -1;
}

/// The lights that the shaders loop over at a point, as wzLightList() and wzLightIndex() find them in the grid
static std::vector<int> lightsAt(const glm::ivec4& area, int32_t cellSize, const std::vector<int32_t>& data, const glm::vec3& point)
{
	const int column = static_cast<int>(std::floor(point.x / static_cast<float>(cellSize))) - area.x;
	const int row = static_cast<int>(std::floor(-point.z / static_cast<float>(cellSize))) - area.y;
	std::vector<int> lights;
	if (column < 0 || row < 0 || column >= area.z || row >= area.w)
	{
		return lights;
	}
	const size_t header = static_cast<size_t>((row * area.z + column) * 2);
	const int32_t lengthsAndSplit = data[header + 1];
	const int groundLength = lengthsAndSplit & 0xFF;
	const bool inAir = point.y >= static_cast<float>(lengthsAndSplit >> 16);
	const int first = data[header] + (inAir ? groundLength : 0);
	const int length = inAir ? (lengthsAndSplit >> 8) & 0xFF : groundLength;
	for (int entry = first; entry < first + length; ++entry)
	{
		lights.push_back((data[entry / 2] >> ((entry % 2) * 16)) & 0xFFFF);
	}
	return lights;
}

static std::vector<int> lightsAt(const LightManager& manager, const glm::vec3& point, const glm::vec4& clip)
{
	const auto lookup = manager.getLightLookup();
	if (useLightGrid)
	{
		return lightsAt(lookup[0], lookup[1].x, manager.getPointLightGrid().grid.data(), point);
	}
	const auto& buckets = manager.getPointLightBuckets();
	const int dimension = static_cast<int>(buckets.bucketDimensionUsed);
	const int column = static_cast<int>(static_cast<float>(dimension) * (clip.x / clip.w * 0.5f + 0.5f));
	const int row = static_cast<int>(static_cast<float>(dimension) * (clip.y / clip.w * 0.5f + 0.5f));
	const glm::ivec4 bucket = lookup[std::min(row + column * dimension, dimension * dimension - 1)];
	std::vector<int> lights;
	for (int entry = bucket.x; entry < bucket.x + bucket.y; ++entry)
	{
		lights.push_back(buckets.light_index[entry / 4][entry % 4]);
	}
	return lights;
}

static bool coneContains(const Cone& cone, const glm::vec3& point)
{
	const glm::vec3 offset = point - cone.apex;
	const float distance = glm::length(offset);
	return distance <= cone.range && (distance < 1e-3f || glm::dot(offset / distance, cone.direction) >= cone.cosHalfAngle);
}

static glm::vec3 randomUnit(std::mt19937& rng)
{
	std::normal_distribution<float> normal;
	return glm::normalize(glm::vec3(normal(rng), normal(rng), normal(rng)));
}

static void testConeBounds()
{
	std::mt19937 rng(1);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	bool sphereHolds = true;
	bool boxHolds = true;
	bool sphereIsNoLarger = true;
	bool boxIsTight = true;
	for (int i = 0; i < 300; ++i)
	{
		Cone cone;
		cone.apex = glm::vec3(100.f, 50.f, -300.f) * unit(rng);
		cone.direction = randomUnit(rng);
		cone.range = 100.f + 500.f * unit(rng);
		cone.cosHalfAngle = std::cos(glm::radians(5.f + 175.f * unit(rng)));

		const BoundingSphere sphere = boundingSphereOfCone(cone);
		const BoundingBox box = boundingBoxOfCone(cone);
		const glm::vec3& lo = box.minimum;
		const glm::vec3& hi = box.maximum;
		sphereIsNoLarger = sphereIsNoLarger && sphere.radius <= cone.range * 1.0001f;

		glm::vec3 reachedLo = cone.apex;
		glm::vec3 reachedHi = cone.apex;
		for (int j = 0; j < 4000; ++j)
		{
			const glm::vec3 point = cone.apex + randomUnit(rng) * (cone.range * std::cbrt(unit(rng) * 0.2f + 0.8f));
			if (!coneContains(cone, point))
			{
				continue;
			}
			constexpr float tolerance = 0.05f;
			sphereHolds = sphereHolds && glm::distance(point, sphere.center) <= sphere.radius + tolerance;
			for (int axis = 0; axis < 3; ++axis)
			{
				boxHolds = boxHolds && point[axis] >= lo[axis] - tolerance && point[axis] <= hi[axis] + tolerance;
			}
			reachedLo = glm::min(reachedLo, point);
			reachedHi = glm::max(reachedHi, point);
		}
		if (cone.cosHalfAngle < std::cos(glm::radians(25.f)))
		{
			// Narrower cones get too few samples
			const float slack = 0.12f * cone.range;
			for (int axis = 0; axis < 3; ++axis)
			{
				boxIsTight = boxIsTight && reachedLo[axis] - lo[axis] < slack && hi[axis] - reachedHi[axis] < slack;
			}
		}
	}
	check(sphereHolds, "boundingSphereOfCone: the sphere holds every point of the cone");
	check(sphereIsNoLarger, "boundingSphereOfCone: the sphere is never larger than the light's range");
	check(boxHolds, "boundingBoxOfCone: the box holds every point of the cone");
	check(boxIsTight, "boundingBoxOfCone: every side of the box is close to a point of the cone");
}

static void testOutsideCone()
{
	std::mt19937 rng(4);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	int outside = 0;
	int beside = 0;
	bool conservative = true;
	for (int i = 0; i < 20000; ++i)
	{
		Cone cone;
		cone.direction = randomUnit(rng);
		cone.range = 500.f;
		cone.cosHalfAngle = std::cos(glm::radians(5.f + 80.f * unit(rng)));
		const glm::vec3 center = randomUnit(rng) * (900.f * unit(rng));
		const float radius = 10.f + 150.f * unit(rng);
		const bool isOutside = sphereOutsideCone(cone, center, radius);
		outside += isOutside ? 1 : 0;
		bool touches = false;
		for (int j = 0; j < 30; ++j)
		{
			touches = touches || coneContains(cone, center + randomUnit(rng) * (radius * std::cbrt(unit(rng))));
		}
		beside += touches ? 0 : 1;
		conservative = conservative && !(isOutside && touches);
	}
	check(conservative, "sphereOutsideCone: a sphere that is outside has no point in the cone");
	check(outside > beside * 3 / 4, "sphereOutsideCone: most of the spheres that miss the cone are outside");
}

/// Uneven ground, with a cliff
static int32_t testGroundHeight(int32_t tileX, int32_t tileY)
{
	return ((tileX * 37 + tileY * 91) & 63) + (tileX > 5 ? 400 : 0);
}

static int32_t testLowestGround(int32_t tileX, int32_t tileY, int32_t tiles)
{
	int32_t lowest = testGroundHeight(tileX, tileY);
	for (int32_t y = tileY; y <= tileY + tiles; ++y)
	{
		for (int32_t x = tileX; x <= tileX + tiles; ++x)
		{
			lowest = std::min(lowest, testGroundHeight(x, y));
		}
	}
	return lowest;
}

static std::vector<LightGrid::Light> randomGridLights(std::mt19937& rng, int count, float spread, float maxHeight, float maxRange)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	std::vector<LightGrid::Light> lights;
	for (int i = 0; i < count; ++i)
	{
		LightGrid::Light light;
		light.reach.apex = glm::vec3((unit(rng) - 0.5f) * spread, unit(rng) * maxHeight, (unit(rng) - 0.5f) * spread);
		light.reach.direction = randomUnit(rng);
		light.reach.range = maxRange * (0.2f + 0.8f * unit(rng));
		light.reach.cosHalfAngle = (i % 2) ? -1.f : std::cos(glm::radians(10.f + 110.f * unit(rng)));
		light.brightness = 0.1f + unit(rng);
		lights.push_back(light);
	}
	return lights;
}

static void testLightGrid()
{
	std::mt19937 rng(5);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	LightGrid grid;
	grid.build({}, testLowestGround);
	check(grid.area().z == 0 && grid.area().w == 0 && grid.data().empty(), "light grid: it is empty without lights");

	// The wider spread has more tiles than cells, so its cells are larger
	for (const float spread : {3000.f, 40000.f})
	{
		const auto lights = randomGridLights(rng, spread > 10000.f ? 300 : 60, spread, 900.f, 500.f);
		grid.build(lights, testLowestGround);
		check((grid.cellSize() == 128) == (spread < 10000.f), "light grid: the cells are one tile wide, unless there would be too many");
		int reached = 0;
		int missed = 0;
		int listed = 0;
		int listedInReach = 0;
		for (size_t i = 0; i < lights.size(); ++i)
		{
			for (int j = 0; j < 300; ++j)
			{
				const Cone& cone = lights[i].reach;
				const glm::vec3 point = cone.apex + randomUnit(rng) * (cone.range * 0.99f * std::cbrt(unit(rng)));
				const int column = static_cast<int>(std::floor(point.x / 128.f));
				const int row = static_cast<int>(std::floor(-point.z / 128.f));
				if (!coneContains(cone, point) || point.y < static_cast<float>(testLowestGround(column, row, 1)))
				{
					continue;
				}
				++reached;
				const auto found = lightsAt(grid.area(), grid.cellSize(), grid.data(), point);
				missed += std::count(found.begin(), found.end(), static_cast<int>(i)) == 1 ? 0 : 1;
				for (const int light : found)
				{
					++listed;
					listedInReach += coneContains(lights[light].reach, point) ? 1 : 0;
				}
			}
		}
		check(reached > 3000, "light grid: enough points are lit for the next checks to mean something");
		check(missed == 0, "light grid: every light that reaches a point is in that point's list, once");
		check(listedInReach * 3 > listed, "light grid: a good share of the lights in a list reach the point");
	}
}

static void testGroundAndAirLists()
{
	LightGrid::Light lamp;
	lamp.reach.apex = glm::vec3(64.f, 50.f, -64.f);
	lamp.reach.range = 300.f;
	LightGrid::Light shell = lamp;
	shell.reach.apex.y = 900.f;
	LightGrid grid;
	grid.build({lamp, shell}, [](int32_t, int32_t, int32_t) { return 0; });
	const auto at = [&](float height) { return lightsAt(grid.area(), grid.cellSize(), grid.data(), glm::vec3(64.f, height, -64.f)); };
	check(at(0.f) == std::vector<int>{0}, "light grid: a light high in the air is not in the ground list");
	check(at(static_cast<float>(LightGrid::groundListHeight)) == std::vector<int>({0, 1}), "light grid: the air list has every light that reaches above the split");
	check(at(-50.f) == std::vector<int>{0}, "light grid: the ground list has no bottom");
}

static void testLightGridUnderLoad()
{
	std::mt19937 rng(6);
	auto lights = randomGridLights(rng, 2048, 20000.f, 300.f, 1500.f);
	// Dim enough to rank below every other light that reaches the same cells, except for one
	for (int i = 0; i < 40; ++i)
	{
		lights[i].reach.apex = glm::vec3(1000.f, 100.f, -1000.f);
		lights[i].reach.cosHalfAngle = -1.f;
		lights[i].reach.range = 200.f;
		lights[i].brightness = (i == 17) ? 50.f : 0.001f;
	}
	LightGrid grid;
	grid.build(lights, testLowestGround);
	check(grid.data().size() <= LightGrid::maxDataInts, "light grid under load: the data fits in the smallest buffer texture");
	const auto found = lightsAt(grid.area(), grid.cellSize(), grid.data(), glm::vec3(1000.f, 100.f, -1000.f));
	check(!found.empty() && found.size() <= LightGrid::maxLightsPerList, "light grid under load: a list has a limit");
	check(std::count(found.begin(), found.end(), 17) == 1, "light grid under load: a full list keeps its brightest light");

	size_t emptyLists = 0;
	size_t entries = 0;
	for (int i = 0; i < 2000; ++i)
	{
		std::uniform_real_distribution<float> spread(-9000.f, 9000.f);
		const size_t length = lightsAt(grid.area(), grid.cellSize(), grid.data(), glm::vec3(spread(rng), 100.f, spread(rng))).size();
		emptyLists += length == 0 ? 1 : 0;
		entries += length;
	}
	check(emptyLists == 0, "light grid under load: no part of the map goes dark");
	check(entries > 2000, "light grid under load: the space is used");
}

static void testOutsideView()
{
	const Camera camera = makeCamera();
	const ViewPlanes planes = viewPlanesOfMatrix(camera.viewProjection);
	check(sphereOutsideView(planes, glm::vec3(0.f, 30.f, -5000.f), 300.f), "sphereOutsideView: a sphere far behind the camera is outside");
	check(!sphereOutsideView(planes, glm::vec3(0.f, 30.f, 1000.f), 300.f), "sphereOutsideView: a sphere in the middle of the screen is not");
	check(!sphereOutsideView(planes, camera.position, 300.f), "sphereOutsideView: a sphere around the camera is not");

	std::mt19937 rng(2);
	std::uniform_real_distribution<float> spread(-6000.f, 6000.f);
	std::uniform_real_distribution<float> radii(50.f, 900.f);
	bool conservative = true;
	for (int i = 0; i < 20000; ++i)
	{
		const glm::vec3 center(spread(rng), spread(rng) * 0.2f, spread(rng));
		const float radius = radii(rng);
		if (!sphereOutsideView(planes, center, radius))
		{
			continue;
		}
		const glm::vec4 clip = camera.viewProjection * glm::vec4(center + randomUnit(rng) * radius, 1.f);
		conservative = conservative && !(clip.w > 0.f && std::abs(clip.x) < clip.w * 0.999f && std::abs(clip.y) < clip.w * 0.999f);
	}
	check(conservative, "sphereOutsideView: no part of a sphere that is outside is on screen");
}

static void testLightsBehindTheCamera()
{
	const Camera camera = makeCamera();
	std::vector<LIGHT> onScreen;
	for (int i = 0; i < 40; ++i)
	{
		onScreen.push_back(makeLight(-900 + (i % 8) * 250, 30, -400 - (i / 8) * 400, 280));
	}
	std::vector<LIGHT> withFires = onScreen;
	for (int i = 0; i < 100; ++i)
	{
		withFires.push_back(makeLight(-6000 + (i % 10) * 1300, 30, 2600 + (i / 10) * 600, 250));
	}
	LightManager alone;
	LightManager together;
	run(alone, onScreen, camera);
	run(together, withFires, camera);
	check(lightCount(alone) == onScreen.size(), "lights on screen are all kept");
	check(lightCount(together) == onScreen.size(), "lights behind the camera are not kept");
	check(listDataSize(together) == listDataSize(alone), "lights behind the camera take up no room in the lists");
}

static void testLightCloseToTheCamera()
{
	const Camera low = makeCamera(-3.f, 600.f, 60.f);
	const glm::vec3 ahead = low.position + glm::vec3(0.f, -10.f, 200.f);
	const LIGHT lamp = makeLight(static_cast<int>(ahead.x), static_cast<int>(ahead.y), static_cast<int>(-ahead.z), 60);
	LightManager manager;
	run(manager, {lamp}, low);
	check(lightCount(manager) == 1, "a small light just beyond the near plane is kept");
}

static void testLinesOfLights()
{
	const Camera camera = makeCamera();
	std::vector<LIGHT> northSouth;
	std::vector<LIGHT> eastWest;
	for (int i = 0; i < 40; ++i)
	{
		northSouth.push_back(makeLight(10, 30, 200 - i * 100, 300));
		eastWest.push_back(makeLight(-1800 + i * 90, 30, -1500, 300));
	}
	LightManager manager;
	run(manager, eastWest, camera);
	check(lightCount(manager) == eastWest.size(), "an east-west line of lights is kept whole");
	run(manager, northSouth, camera);
	check(lightCount(manager) == northSouth.size(), "a north-south line of lights is kept whole");
}

static void testListsAreComplete()
{
	std::mt19937 rng(3);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	int reached = 0;
	int missed = 0;
	for (const Camera& camera : {makeCamera(), makeCamera(-5.f), makeCamera(-88.f), makeCamera(-3.f, 600.f, 60.f)})
	{
		std::vector<LIGHT> lights;
		for (int i = 0; i < 120; ++i)
		{
			const int x = static_cast<int>((unit(rng) - 0.5f) * 5000.f);
			const int z = static_cast<int>(1500.f - unit(rng) * 6000.f);
			const int height = static_cast<int>(20.f + unit(rng) * unit(rng) * 900.f);
			const unsigned range = static_cast<unsigned>(80.f + unit(rng) * 420.f);
			lights.push_back((i % 2) ? makeLight(x, height, z, range) : makeCone(x, height, z, range, randomUnit(rng), 10.f + unit(rng) * 110.f));
		}
		LightManager manager;
		run(manager, lights, camera);
		for (const auto& light : lights)
		{
			Cone cone;
			cone.apex = worldPosition(light);
			cone.direction = glm::vec3(light.direction.x, light.direction.y, -light.direction.z);
			cone.range = static_cast<float>(light.range);
			cone.cosHalfAngle = light.cosOuter;
			const int lightIndex = findLight(manager, light);
			for (int i = 0; i < 400; ++i)
			{
				const glm::vec3 point = cone.apex + randomUnit(rng) * (cone.range * 0.99f * std::cbrt(unit(rng)));
				const glm::vec4 clip = camera.viewProjection * glm::vec4(point, 1.f);
				const bool onScreen = clip.w > 0.f && clip.z >= -clip.w && std::abs(clip.x) < clip.w && std::abs(clip.y) < clip.w;
				// The grid also has the lights of points off screen, as long as the light itself is in view
				const bool inGrid = useLightGrid && lightIndex >= 0;
				if (!coneContains(cone, point) || !(onScreen || inGrid) || (useLightGrid && point.y < 0.f))
				{
					continue;
				}
				++reached;
				const auto found = lightsAt(manager, point, clip);
				missed += std::count(found.begin(), found.end(), lightIndex) == 1 ? 0 : 1;
			}
		}
	}
	check(reached > 10000, "lists: enough points are lit for the next check to mean something");
	check(missed == 0, "lists: every light that reaches a point is in that point's list, once");
	if (missed != 0)
	{
		std::printf("      (%d of %d missed)\n", missed, reached);
	}
}

static void testRankingUnderLoad()
{
	// One light for each part of the screen that the limit is shared out over, so each gets its first choice
	const size_t limit = useLightGrid ? 256 : 64;
	setLimit(limit);

	const Camera camera = makeCamera();
	std::vector<LIGHT> lights;
	for (int i = 0; i < 400; ++i)
	{
		lights.push_back(makeLight(-1000 + (i % 20) * 100, 30, -200 - (i / 20) * 100, 250, 0.5f));
	}
	// In the middle of a bucket, where its score is highest
	const LIGHT bright = makeLight(240, 60, -760, 260, 3.f);
	lights.push_back(bright);
	LightManager manager;
	run(manager, lights, camera);
	check(lightCount(manager) == limit, "ranking: the limit is used in full");
	check(findLight(manager, bright) >= 0, "ranking: a bright light is kept ahead of dim ones");

	// Low enough to be discounted, but not to nothing
	const LIGHT inTheAir = makeLight(240, 400, -760, 260, 3.f);
	lights.back() = inTheAir;
	run(manager, lights, camera);
	check((findLight(manager, inTheAir) >= 0) == useLightGrid, "ranking: a light high in the air only gives way to the ground where they share a list");

	// Close to the ground, as when tracking a unit
	const Camera low = makeCamera(-3.f, 600.f, 60.f);
	const LIGHT atTheCamera = makeLight(static_cast<int>(low.position.x) + 40, static_cast<int>(low.position.y), static_cast<int>(-low.position.z) - 60, 400);
	lights.back() = atTheCamera;
	run(manager, lights, low);
	check(findLight(manager, atTheCamera) >= 0, "ranking: a light at the camera is kept ahead of those further away");

	setLimit(gfx_api::max_lights);
}

static void testUploadLayout()
{
	const Camera camera = makeCamera();
	const LIGHT cone = makeCone(100, 40, -600, 350, glm::vec3(1.f, 0.f, 0.f), 60.f);
	LightManager manager;
	run(manager, {cone}, camera);
	const auto uploaded = uploadedLight(manager, 0);
	check(glm::vec3(uploaded[0]) == glm::vec3(100.f, 40.f, -600.f), "upload: the first vec4 starts with the position");
	check(std::abs(uploaded[0].w * 350.f * 350.f - 1.f) < 1e-5f, "upload: the first vec4 ends with the inverse of the squared range");
	check(uploaded[1].w == cone.intensity, "upload: the second vec4 ends with the intensity");
	const auto insideCone = [&uploaded](float degrees) {
		const glm::vec3 direction(std::cos(glm::radians(degrees)), std::sin(glm::radians(degrees)), 0.f);
		return glm::dot(direction, glm::vec3(uploaded[2])) + uploaded[2].w;
	};
	check(std::abs(insideCone(60.f)) < 1e-5f, "upload: a cone is dark from its rim");
	check(std::abs(insideCone(glm::degrees(std::acos(0.75f))) - 1.f) < 1e-5f, "upload: a cone is fully lit from halfway between the cosines of its rim and its axis");

	run(manager, {makeLight(100, 40, -600, 350)}, camera);
	check(uploadedLight(manager, 0)[2] == glm::vec4(0.f, 0.f, 0.f, 1.f), "upload: a light without a cone is lit the same in every direction");
}

int main()
{
	NullFactory factory;
	if (!gfx_api::context::initialize(factory, 0, gfx_api::context::swap_interval_mode::vsync, nonstd::nullopt, 0, gfx_api::backend_type::null_backend))
	{
		std::printf("FAIL: could not start the null graphics backend\n");
		return 1;
	}
	testConeBounds();
	testOutsideCone();
	testLightGrid();
	testGroundAndAirLists();
	testLightGridUnderLoad();
	testOutsideView();
	for (const bool grid : {true, false})
	{
		const int failuresBefore = failures;
		useLightGrid = grid;
		setLimit(gfx_api::max_lights);
		testLightsBehindTheCamera();
		testLightCloseToTheCamera();
		testLinesOfLights();
		testListsAreComplete();
		testRankingUnderLoad();
		testUploadLayout();
		if (failures != failuresBefore)
		{
			std::printf("      (by %s)\n", grid ? "map tile" : "screen bucket");
		}
	}

	std::printf("%d checks, %d failures\n", checks, failures);
	return (failures == 0) ? 0 : 1;
}
