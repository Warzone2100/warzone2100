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
#include "effects_weather.h"

#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/culling.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/piedef.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/pietypes.h"
#include "atmos.h"
#include "atmosphere.h"
#include "game_world.h"
#include "lighting.h"
#include "map.h"
#include "scene_effect_surfaces.h"
#include "terrain.h"
#include "warzoneconfig.h"
#include "wrappers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

static constexpr int SPEED_CLASSES = 4;
static constexpr float BOX_HEIGHT = 1100.f;    // drops fall from here (classic weather's from 1000)
static constexpr float TOP_FADE = 150.f;       // drops fade in over this distance below the top
static constexpr float CELL_SIZE = 512.f;      // only the cells in view are drawn
static constexpr float DRIFT_LIMIT = 4096.f;   // farthest the wind carries a drop as it falls
static constexpr float WIND_FADE_HEIGHT = 700.f; // stirred air moves drops below this height above the ground
static constexpr float HEAT_SPREAD_SECONDS = 0.15f;
static constexpr uint32_t PASS_WRAP = 1u << 16;
static const char *DATA_FOLDER = "particles";

/// How rain or snow looks, from the "weather" section of the particle data folder
struct WeatherKind
{
	uint32_t count;
	float fallSpeed;        // units/s
	float speedSpread;      // the speed classes fall this share slower and faster
	glm::vec2 wind;         // along map x and y, units/s
	float width;            // world units
	float streak;           // seconds of motion a rain streak shows (0 for a round flake)
	float sway;             // world units
	float alpha;
	glm::vec3 tint;         // sRGB, multiplies the lit color
	float sunShare;         // how much of the sun's light the drops catch
	float rampSeconds;      // drops join over this long when it starts, and leave over this long when it stops
};

// Without data: rain a little slower than classic weather's 700-1000 units/s, snow as its 80-120
static const WeatherKind DEFAULT_RAIN = {10000, 700.f, 0.15f, {20.f, 20.f}, 1.5f, 0.04f, 0.f, 0.4f,
	{170.f / 255.f, 200.f / 255.f, 1.f}, 0.5f, 6.f};
static const WeatherKind DEFAULT_SNOW = {7000, 90.f, 0.2f, {0.f, 0.f}, 5.f, 0.f, 15.f, 0.8f,
	{1.f, 1.f, 1.f}, 0.7f, 8.f};

struct WeatherState
{
	bool loaded = false;
	WeatherKind rain = DEFAULT_RAIN;
	WeatherKind snow = DEFAULT_SNOW;
	WeatherFrameInputs inputs {};
	WT_CLASS falling = WT_NONE;   // what is drawn: starting, falling, or stopping
	uint32_t startTime = 0;       // graphicsTime
	bool stopping = false;
	uint32_t stopTime = 0;
	std::array<float, SPEED_CLASSES> fallen {};    // how far each speed class has fallen, modulo the box's height
	std::array<uint32_t, SPEED_CLASSES> passes {}; // how many times each speed class has fallen through the box
	uint32_t lastTime = 0;
	bool fullStrengthStart = false; // the first frame after a reset: weather already set skips the ramp
	bool skipRamp = false;          // the drops falling now started at full strength
	std::unique_ptr<gfx_api::buffer> quad;
	gfx_api::constant_buffer_type<SHADER_WEATHER> constants;
};

static WeatherState& weatherState()
{
	static WeatherState state;
	return state;
}

static float readNumber(const nlohmann::json& obj, const char *key, float def, float lo, float hi,
                        const std::string& where)
{
	auto it = obj.find(key);
	if (it == obj.end())
	{
		return def;
	}
	if (!it->is_number())
	{
		debug(LOG_ERROR, "%s: \"%s\" must be a number", where.c_str(), key);
		return def;
	}
	return std::clamp(it->get<float>(), lo, hi);
}

static WeatherKind readKind(const nlohmann::json& def, WeatherKind kind, const std::string& where)
{
	if (!def.is_object())
	{
		debug(LOG_ERROR, "%s: expecting an object", where.c_str());
		return kind;
	}
	static const std::array<const char *, 11> known = {
		"count", "fallSpeed", "speedSpread", "wind", "width", "streak", "sway", "alpha", "tint", "sunShare",
		"rampSeconds"
	};
	for (auto it = def.begin(); it != def.end(); ++it)
	{
		const bool isKnown = std::find_if(known.begin(), known.end(),
			[&](const char *k) { return it.key() == k; }) != known.end();
		if (it.key().rfind("_", 0) != 0 && !isKnown)
		{
			debug(LOG_ERROR, "%s: unknown key \"%s\"", where.c_str(), it.key().c_str());
		}
	}
	const float count = readNumber(def, "count", static_cast<float>(kind.count), 0.f, 100000.f, where);
	kind.count = static_cast<uint32_t>(count);
	kind.fallSpeed = readNumber(def, "fallSpeed", kind.fallSpeed, 1.f, 5000.f, where);
	kind.speedSpread = readNumber(def, "speedSpread", kind.speedSpread, 0.f, 0.9f, where);
	kind.width = readNumber(def, "width", kind.width, 0.1f, 100.f, where);
	kind.streak = readNumber(def, "streak", kind.streak, 0.f, 1.f, where);
	kind.sway = readNumber(def, "sway", kind.sway, 0.f, 200.f, where);
	kind.alpha = readNumber(def, "alpha", kind.alpha, 0.f, 1.f, where);
	kind.sunShare = readNumber(def, "sunShare", kind.sunShare, 0.f, 2.f, where);
	kind.rampSeconds = readNumber(def, "rampSeconds", kind.rampSeconds, 0.f, 60.f, where);
	auto wind = def.find("wind");
	if (wind != def.end())
	{
		if (wind->is_array() && wind->size() == 2 && (*wind)[0].is_number() && (*wind)[1].is_number())
		{
			kind.wind = glm::vec2((*wind)[0].get<float>(), (*wind)[1].get<float>());
		}
		else
		{
			debug(LOG_ERROR, "%s: \"wind\" must be [x, y] (units/s)", where.c_str());
		}
	}
	const float strongest = DRIFT_LIMIT * kind.fallSpeed / BOX_HEIGHT;
	kind.wind = glm::clamp(kind.wind, glm::vec2(-strongest), glm::vec2(strongest));
	auto tint = def.find("tint");
	if (tint != def.end())
	{
		bool valid = tint->is_array() && tint->size() == 3;
		for (size_t c = 0; valid && c < 3; ++c)
		{
			valid = (*tint)[c].is_number_integer() && (*tint)[c].get<int>() >= 0 && (*tint)[c].get<int>() <= 255;
		}
		if (valid)
		{
			kind.tint = glm::vec3((*tint)[0].get<int>(), (*tint)[1].get<int>(), (*tint)[2].get<int>()) / 255.f;
		}
		else
		{
			debug(LOG_ERROR, "%s: \"tint\" must be [r, g, b] (0-255)", where.c_str());
		}
	}
	return kind;
}

/// Reads the "weather" sections of the data folder's files in name order,
/// a later file's rain or snow replacing an earlier one's
static void loadWeatherData()
{
	WeatherState& s = weatherState();
	s.loaded = true;
	s.rain = DEFAULT_RAIN;
	s.snow = DEFAULT_SNOW;
	std::vector<std::string> files;
	WZ_PHYSFS_enumerateFiles(DATA_FOLDER, [&](const char *file) -> bool {
		std::string name(file);
		if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
		{
			files.push_back(name);
		}
		return true;
	});
	std::sort(files.begin(), files.end());
	for (const auto& file : files)
	{
		const std::string path = std::string(DATA_FOLDER) + "/" + file;
		std::vector<char> buffer;
		if (!loadFileToBufferVector(path.c_str(), buffer, false, false))
		{
			continue;
		}
		nlohmann::json root;
		try
		{
			root = nlohmann::json::parse(buffer.begin(), buffer.end());
		}
		catch (const std::exception&)
		{
			continue; // the chip loader reports it
		}
		auto weather = root.is_object() ? root.find("weather") : root.end();
		if (!root.is_object() || weather == root.end())
		{
			continue;
		}
		if (!weather->is_object())
		{
			debug(LOG_ERROR, "%s: \"weather\" must be an object", path.c_str());
			continue;
		}
		for (auto it = weather->begin(); it != weather->end(); ++it)
		{
			const std::string where = path + ": weather." + it.key();
			if (it.key() == "rain")
			{
				s.rain = readKind(it.value(), s.rain, where);
			}
			else if (it.key() == "snow")
			{
				s.snow = readKind(it.value(), s.snow, where);
			}
			else if (it.key().rfind("_", 0) != 0)
			{
				debug(LOG_ERROR, "%s: unknown weather (rain or snow)", where.c_str());
			}
		}
	}
}

static const WeatherKind& fallingKind(const WeatherState& s)
{
	return (s.falling == WT_SNOWING) ? s.snow : s.rain;
}

static glm::vec3 boxSize(const WeatherFrameInputs& inputs)
{
	return glm::vec3(inputs.boxSize.x, BOX_HEIGHT, inputs.boxSize.y);
}

static float speedScale(const WeatherKind& kind, int speedClass)
{
	const float fromSlowest = static_cast<float>(speedClass) / static_cast<float>(SPEED_CLASSES - 1);
	return 1.f + kind.speedSpread * (2.f * fromSlowest - 1.f);
}

/// Low draws a third of the drops, Medium two thirds and High all of them
static uint32_t qualityShare()
{
	switch (war_getEffectsQuality())
	{
		case EFFECTS_QUALITY::LOW: return 1;
		case EFFECTS_QUALITY::MEDIUM: return 2;
		case EFFECTS_QUALITY::HIGH: break;
	}
	return 3;
}

bool weatherEnhanced()
{
	return atmosGetWeatherEnabled() && war_getWeatherStyle() == WEATHER_STYLE::ENHANCED;
}

/// What should be falling now
static WT_CLASS wantedWeather()
{
	if (!weatherEnhanced() || headlessGameMode())
	{
		return WT_NONE;
	}
	return atmosGetWeatherType();
}

bool weatherActive()
{
	return weatherState().falling != WT_NONE;
}

/// Starts, stops and moves the drops
static void advanceWeather(const WeatherFrameInputs& inputs)
{
	WeatherState& s = weatherState();
	if (!s.loaded)
	{
		loadWeatherData();
	}
	s.inputs = inputs;
	const WT_CLASS wanted = wantedWeather();
	if (wanted != WT_NONE && (wanted != s.falling || s.stopping))
	{
		// Starts afresh, or again while the drops were leaving: they join over the ramp
		s.falling = wanted;
		s.startTime = graphicsTime;
		s.stopping = false;
		s.lastTime = graphicsTime;
		s.skipRamp = s.fullStrengthStart;
	}
	else if (wanted == WT_NONE && s.falling != WT_NONE && !s.stopping)
	{
		s.stopping = true;
		s.stopTime = graphicsTime;
	}
	s.fullStrengthStart = false;
	if (s.falling == WT_NONE || inputs.boxSize.x <= 0.f || inputs.boxSize.y <= 0.f)
	{
		return;
	}
	const WeatherKind& kind = fallingKind(s);
	if (s.stopping)
	{
		// Every drop is gone once the slowest has fallen through the box after the longest delay
		const float slowest = kind.fallSpeed * speedScale(kind, 0);
		const float gone = kind.rampSeconds + BOX_HEIGHT / std::max(slowest, 1.f);
		if (static_cast<float>(graphicsTime - s.stopTime) / 1000.f > gone)
		{
			s.falling = WT_NONE;
			s.stopping = false;
			return;
		}
	}
	// graphicsTime stands still while the game is paused, and so do the drops
	const float dt = std::min(static_cast<float>(graphicsTime - s.lastTime) / 1000.f, 0.25f);
	s.lastTime = graphicsTime;
	for (int c = 0; c < SPEED_CLASSES; ++c)
	{
		s.fallen[c] += kind.fallSpeed * speedScale(kind, c) * dt;
		while (s.fallen[c] >= BOX_HEIGHT)
		{
			s.fallen[c] -= BOX_HEIGHT;
			s.passes[c] = (s.passes[c] + 1) % PASS_WRAP;
		}
	}
}

void weatherBeginFrame(const WeatherFrameInputs& inputs)
{
	advanceWeather(inputs);
	// The particle pass only exists while drops are falling. Other changes to the surfaces set it up or drop it too.
	if (gfx_api::context::get().storedSceneEffectSurfaces().particles != (weatherEnhanced() && weatherActive()))
	{
		applySceneEffectSurfaces();
	}
}

/// Lists the cells that may have drops in view, and returns how many
static size_t findCells(const WeatherKind& kind, const glm::mat4& viewProjection, gfx_api::constant_buffer_type<SHADER_WEATHER>& c)
{
	const glm::vec2 low(c.boxOrigin.x, c.boxOrigin.z);
	const glm::vec2 high = low + glm::vec2(c.boxSize.x, c.boxSize.z);
	const glm::vec2 wind(kind.wind.x, -kind.wind.y);
	const glm::vec2 drift = wind * (BOX_HEIGHT / kind.fallSpeed);
	const glm::ivec2 first(glm::floor((low - glm::max(drift, 0.f)) / CELL_SIZE));
	const glm::ivec2 last(glm::floor((high - glm::min(drift, 0.f)) / CELL_SIZE));
	// How far drops may reach outside their cell
	const float around = kind.sway + kind.width;
	const glm::vec2 before = glm::min(drift, 0.f) - glm::max(wind * kind.streak, 0.f) - around;
	const glm::vec2 after = glm::max(drift, 0.f) - glm::min(wind * kind.streak, 0.f) + around;
	const int columns = last.x - first.x + 1;
	c.grid = glm::vec4(glm::vec2(first), static_cast<float>(columns), CELL_SIZE);

	const ViewPlanes planes = viewPlanesOfMatrix(viewProjection);
	const size_t most = 4 * std::size(c.cells);
	size_t count = 0;
	for (int row = 0; row <= last.y - first.y; ++row)
	{
		for (int column = 0; column < columns && count < most; ++column)
		{
			const glm::vec2 corner = glm::vec2(first + glm::ivec2(column, row)) * CELL_SIZE;
			const glm::vec3 lo(corner.x + before.x, -around, corner.y + before.y);
			const glm::vec3 hi(corner.x + CELL_SIZE + after.x, BOX_HEIGHT + kind.fallSpeed * kind.streak + around, corner.y + CELL_SIZE + after.y);
			const bool outside = std::any_of(planes.begin(), planes.end(), [&](const glm::vec4& plane) {
				const glm::vec3 inmost(plane.x > 0.f ? hi.x : lo.x, plane.y > 0.f ? hi.y : lo.y, plane.z > 0.f ? hi.z : lo.z);
				return glm::dot(glm::vec3(plane), inmost) + plane.w < 0.f;
			});
			if (!outside)
			{
				c.cells[count / 4][static_cast<int>(count % 4)] = row * columns + column;
				++count;
			}
		}
	}
	return count;
}

/// Lists the hot spots that keep the most drops away
static void findHotSpots(const WeatherKind& kind, bool snow, gfx_api::constant_buffer_type<SHADER_WEATHER>& c)
{
	struct Found
	{
		glm::vec4 place;
		glm::vec4 times;
		float weight;
	};
	static std::vector<Found> found;
	found.clear();
	const float slowest = kind.fallSpeed * speedScale(kind, 0);
	for (const atmosphere::HotSpot& spot : atmosphere::hotSpots())
	{
		if (spot.start > graphicsTime || (spot.burning && !snow))
		{
			continue;
		}
		const float sinceStart = static_cast<float>(graphicsTime - spot.start) / 1000.f;
		const float sinceEnd = (graphicsTime > spot.end) ? static_cast<float>(graphicsTime - spot.end) / 1000.f : 0.f;
		// It spreads quickly. Rain is harder to keep away.
		const float radius = spot.radius * std::min(sinceStart / HEAT_SPREAD_SECONDS, 1.f) * (snow ? 1.f : 0.6f);
		// What fell through it leaves a gap that reaches the ground after a while
		const float left = 1.f - sinceEnd * slowest / (2.f * spot.radius);
		if (left > 0.f && radius > 0.f)
		{
			found.push_back({glm::vec4(spot.position.x, spot.position.y, -spot.position.z, radius), glm::vec4(sinceStart, sinceEnd, 0.f, 0.f), radius * left});
		}
	}
	const size_t most = std::size(c.hotSpots);
	std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.weight > b.weight; });
	// Those that are about to be left out shrink, so that drops don't suddenly return
	const float leftOut = (found.size() > most) ? found[most].weight : 0.f;
	for (size_t i = 0; i < most; ++i)
	{
		c.hotSpots[i] = glm::vec4(0.f);
		if (i < found.size())
		{
			c.hotSpots[i] = found[i].place;
			c.hotSpots[i].w *= std::min(4.f * (1.f - leftOut / found[i].weight), 1.f);
			c.hotTimes[i] = found[i].times;
		}
	}
}

void weatherRecordView(const glm::mat4& projectionMatrix, const glm::mat4& viewMatrix, const glm::uvec2& viewportSize)
{
	WeatherState& s = weatherState();
	const atmosphere::WindTexture wind = atmosphere::windTexture();
	gfx_api::texture* lightmap = getTerrainLightmapTexture();
	if (s.falling == WT_NONE || s.inputs.boxSize.x <= 0.f || s.inputs.boxSize.y <= 0.f || wind.texture == nullptr || lightmap == nullptr)
	{
		return;
	}
	if (!s.quad)
	{
		const float quadVertices[] = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
		s.quad.reset(gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer,
			gfx_api::context::buffer_storage_hint::static_draw, "weather quad"));
		s.quad->upload(sizeof(quadVertices), quadVertices);
	}

	const WeatherKind& kind = fallingKind(s);
	const glm::vec3 size = boxSize(s.inputs);
	const bool snow = s.falling == WT_SNOWING;
	auto& c = s.constants;
	c.projectionMatrix = projectionMatrix;
	c.viewMatrix = viewMatrix;
	c.modelUVLightmapMatrix = getModelUVLightmapMatrix();
	// The drops stay put in the world as the box moves
	const glm::vec2 center = s.inputs.boxCenter;
	c.boxOrigin = glm::vec4(center.x - 0.5f * size.x, 0.f, -center.y - 0.5f * size.z, snow ? 1.f : 0.f);
	c.boxSize = glm::vec4(size, static_cast<float>(graphicsTime % 3600000) / 1000.f);
	for (int i = 0; i < SPEED_CLASSES; ++i)
	{
		c.classes[i] = glm::vec4(s.fallen[i], kind.fallSpeed * speedScale(kind, i), static_cast<float>(s.passes[i]), 0.f);
	}
	c.velocity = glm::vec4(kind.wind.x, -kind.fallSpeed, -kind.wind.y, kind.streak);
	c.shape = glm::vec4(kind.width, 1.f, kind.alpha, kind.sway);
	glm::vec3 tint = kind.tint;
	if (gfx_api::context::get().linearLightingEnabled())
	{
		tint = glm::vec3(srgbChannelToLinear(tint.r), srgbChannelToLinear(tint.g), srgbChannelToLinear(tint.b));
	}
	const glm::vec3 light = glm::vec3(pie_GetSceneLighting0(LIGHT_AMBIENT))
		+ kind.sunShare * glm::vec3(pie_GetSceneLighting0(LIGHT_DIFFUSE));
	c.color = glm::vec4(light * tint, 1.f);
	c.tint = glm::vec4(tint, gfx_api::context::get().linearLightingEnabled() ? 1.f : 0.f);
	const auto& lightGrid = getCurrentLightingManager().getPointLightGrid().grid;
	c.lightGridArea = lightGrid.area();
	c.lightGridCellSize = lightGrid.cellSize();
	c.viewport = glm::vec4(static_cast<float>(viewportSize.x), static_cast<float>(viewportSize.y), 150.f, 400.f);
	const float perCell = static_cast<float>(kind.count * qualityShare()) / 3.f * CELL_SIZE * CELL_SIZE / s.inputs.countArea;
	const uint32_t dropsPerCell = (kind.count > 0) ? std::max(1u, static_cast<uint32_t>(std::lround(perCell))) : 0;
	c.eyePosition = glm::vec4(s.inputs.eyePosition, static_cast<float>(dropsPerCell));
	const float sinceStart = s.skipRamp ? 1000.f : std::min(static_cast<float>(graphicsTime - s.startTime) / 1000.f, 1000.f);
	const float sinceStop = s.stopping ? static_cast<float>(graphicsTime - s.stopTime) / 1000.f : -1.f;
	c.timing = glm::vec4(sinceStart, sinceStop, kind.rampSeconds, TOP_FADE);
	findHotSpots(kind, snow, c);
	c.windWindow = wind.window;
	c.wind = glm::vec4(wind.maxShift, wind.maxSpeed * wind.age, WIND_FADE_HEIGHT,
		static_cast<float>(map_Height(gameWorld.map, static_cast<int>(center.x), static_cast<int>(center.y))));

	const uint32_t drops = dropsPerCell * static_cast<uint32_t>(findCells(kind, projectionMatrix * viewMatrix, c));
	if (drops == 0)
	{
		return;
	}
	auto& pso = gfx_api::WeatherPSO::get();
	pso.bind();
	pso.bind_constants(c);
	pso.bind_textures(wind.texture, lightmap);
	gfx_api::context::get().bind_vertex_buffers(0, {std::make_tuple(s.quad.get(), size_t(0))});
	pso.draw_instanced(4, 0, drops);
	pso.unbind_vertex_buffers(s.quad.get());
}

void weatherReloadData()
{
	loadWeatherData();
}

void weatherReset()
{
	WeatherState& s = weatherState();
	s.falling = WT_NONE;
	s.stopping = false;
	s.skipRamp = false;
	s.fullStrengthStart = true;
	s.loaded = false;
	if (weatherEnhanced() && !headlessGameMode())
	{
		loadWeatherData();
	}
}

void weatherShutdown()
{
	weatherState().quad.reset();
}
