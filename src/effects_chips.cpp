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
#include "effects_chips.h"
#include "effects_destruction.h"

#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/piedraw.h"
#include "lib/ivis_opengl/pietypes.h"
#include "chip_motion.h"
#include "display3d.h"
#include "featuredef.h"
#include "game_world.h"
#include "map.h"
#include "spawn_ring.h"
#include "stats.h"
#include "statsdef.h"
#include "structuredef.h"
#include "warzoneconfig.h"
#include "weapon_effects.h"
#include "wrappers.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <map>
#include <nlohmann/json.hpp>
#include <random>
#include <string>

static constexpr uint32_t TIME_WRAP = 1u << 24;  // record times are milliseconds modulo 2^24 (exact in a float)
static constexpr size_t RING_CAPACITY = 8192;     // High quality's limit
static constexpr float SMALL_CHIP_SIZE = 14.f;    // chips smaller across than this get a simpler shape (about 5 pixels at the usual zoom)
static constexpr int SPAWN_MARGIN = 4;           // chips are thrown on screen and this many tiles around it

enum ChipFamily : uint32_t
{
	FAMILY_CLOD = 0,
	FAMILY_ROCK = 1,
	FAMILY_FLAKE = 2,
	FAMILY_SPLINTER = 3,
};

enum ChipFlags : uint32_t
{
	CHIP_SINK = 1,
	CHIP_VANISH = 2,
	CHIP_CRUMBLE = 4,
	CHIP_HOT = 8,
};

struct Range
{
	float lo, hi;
	float at(float t) const { return lo + (hi - lo) * t; }
};

struct ChipMaterial
{
	std::string name;
	uint8_t lo[3] = {128, 128, 128};
	uint8_t hi[3] = {128, 128, 128};
	ChipFamily family = FAMILY_CLOD;
	bool glossy = false;
	float bounce = 1.f;        // scales restitution
	bool crumble = false;      // breaks up on landing
	float paintShare = 0.f;    // share of chips in the hit droid's player color
	float scorchShare = 0.f;   // share of chips burned dark by explosive rounds
	float hotShare = 0.f;      // share of chips from explosive rounds that glow hot and cool
};

/// How a weapon or a destruction throws its chips
struct ChipProfile
{
	Range count = {3.f, 6.f};
	float chance = 1.f;               // that the impact throws any chips at all
	Range size = {6.f, 24.f};         // across, world units
	float sizeExponent = 1.5f;        // of the truncated power law sizes are drawn from
	Range speed = {220.f, 380.f};
	float cone = 45.f;                // half-angle around the spray axis, degrees
	float skew = 0.6f;                // how far an impact's spray leans along the shot
	Range life = {1.8f, 3.0f};        // seconds
	Range spin = {6.f, 19.f};         // rad/s
	Range restitution = {0.4f, 0.5f};
	float retention = 0.55f;
	float lift = 0.f;                 // spawn height above the impact or object position
	float spread = 0.f;               // radius of the disc chips spawn from
};

static constexpr size_t TILESET_COUNT = 3;

/// Everything loaded from the particle data folder's chip sections.
/// Material and profile indices are into `materials` and `profiles`.
struct ChipData
{
	bool loaded = false;
	std::vector<ChipMaterial> materials;
	std::vector<ChipProfile> profiles;
	int terrainDefault = -1;
	std::array<std::array<int, TER_MAX>, TILESET_COUNT> terrain;
	int droidMaterial = -1;
	int structureDefault = -1;
	std::array<int, NUM_DIFF_BUILDINGS> structure;
	int featureDefault = -1;
	std::array<int, FEAT_COUNT> feature;
	std::array<int, WSC_NUM_WEAPON_SUBCLASSES> subclassProfile;
	std::map<std::string, int> weaponProfile;
	int droidDestroyed = -1;
	int structureDestroyed = -1;
	int featureDestroyed = -1;
	int droidCrumbled = -1;
	int structureCrumbled = -1;
	int structureRubble = -1;
};

static const std::vector<uint32_t> RING_LIFETIMES = {1600, 2000, 2800}; // ms (see LifetimeRings)

/// Chips drawn with the same number of corners
struct ChipSet
{
	ChipSet(size_t capacity, int rimCorners) : rings(capacity, RING_LIFETIMES), rimCorners(rimCorners) {}
	LifetimeRings<gfx_api::ChipSpawnRecord> rings;
	std::unique_ptr<gfx_api::buffer> corners;
	std::unique_ptr<gfx_api::buffer> sharedCorners; // for the depth prepass
	std::unique_ptr<gfx_api::buffer> sharedIndices;
	int rimCorners;                    // around the rim, at most
	int cornerCount() const { return rimCorners * 2 * 3; } // a triangle to each of the two apexes for each rim edge
};

struct ChipsState
{
	ChipSet largeChips{RING_CAPACITY / 2, 7};
	ChipSet smallChips{RING_CAPACITY, 4};
	std::array<ChipSet *, 2> sets() { return {&largeChips, &smallChips}; }
	size_t liveCount() const { return largeChips.rings.liveCount() + smallChips.rings.liveCount(); }
	void clear()
	{
		largeChips.rings.clear();
		smallChips.rings.clear();
	}
	std::unique_ptr<gfx_api::texture> grime;
	std::unique_ptr<gfx_api::texture> gloss;
	bool gpuReady = false;
	bool gpuFailed = false;
	bool drawRegistered = false;
	bool loadAttempted = false;
	ChipData data;
};

static ChipsState& chipsState()
{
	static ChipsState s;
	return s;
}

// ---------------------------------------------------------------- data

static const char *DATA_FOLDER = "particles";

static const std::array<std::pair<const char *, TYPE_OF_TERRAIN>, 12> terrainNames = {{
	{"TER_SAND", TER_SAND}, {"TER_SANDYBRUSH", TER_SANDYBRUSH}, {"TER_BAKEDEARTH", TER_BAKEDEARTH},
	{"TER_GREENMUD", TER_GREENMUD}, {"TER_REDBRUSH", TER_REDBRUSH}, {"TER_PINKROCK", TER_PINKROCK},
	{"TER_ROAD", TER_ROAD}, {"TER_WATER", TER_WATER}, {"TER_CLIFFFACE", TER_CLIFFFACE},
	{"TER_RUBBLE", TER_RUBBLE}, {"TER_SHEETICE", TER_SHEETICE}, {"TER_SLUSH", TER_SLUSH},
}};

static const std::array<std::pair<const char *, MAP_TILESET>, TILESET_COUNT> tilesetNames = {{
	{"arizona", MAP_TILESET::ARIZONA}, {"urban", MAP_TILESET::URBAN}, {"rockies", MAP_TILESET::ROCKIES},
}};

// As in the feature and structure stats
static const std::array<std::pair<const char *, FEATURE_TYPE>, 9> featureNames = {{
	{"TANK WRECK", FEAT_TANK}, {"GENERIC ARTEFACT", FEAT_GEN_ARTE}, {"OIL RESOURCE", FEAT_OIL_RESOURCE},
	{"BOULDER", FEAT_BOULDER}, {"VEHICLE", FEAT_VEHICLE}, {"BUILDING", FEAT_BUILDING},
	{"OIL DRUM", FEAT_OIL_DRUM}, {"TREE", FEAT_TREE}, {"SKYSCRAPER", FEAT_SKYSCRAPER},
}};

static const std::array<std::pair<const char *, STRUCTURE_TYPE>, 24> structureNames = {{
	{"HQ", REF_HQ}, {"FACTORY", REF_FACTORY}, {"FACTORY MODULE", REF_FACTORY_MODULE}, {"RESEARCH", REF_RESEARCH},
	{"RESEARCH MODULE", REF_RESEARCH_MODULE}, {"POWER GENERATOR", REF_POWER_GEN}, {"POWER MODULE", REF_POWER_MODULE},
	{"RESOURCE EXTRACTOR", REF_RESOURCE_EXTRACTOR}, {"DEFENSE", REF_DEFENSE}, {"WALL", REF_WALL},
	{"CORNER WALL", REF_WALLCORNER}, {"REPAIR FACILITY", REF_REPAIR_FACILITY}, {"COMMAND RELAY", REF_COMMAND_CONTROL},
	{"DEMOLISH", REF_DEMOLISH}, {"CYBORG FACTORY", REF_CYBORG_FACTORY}, {"VTOL FACTORY", REF_VTOL_FACTORY},
	{"LAB", REF_LAB}, {"GENERIC", REF_GENERIC}, {"REARM PAD", REF_REARM_PAD}, {"MISSILE SILO", REF_MISSILE_SILO},
	{"SAT UPLINK", REF_SAT_UPLINK}, {"GATE", REF_GATE}, {"LASSAT", REF_LASSAT}, {"FORTRESS", REF_FORTRESS},
}};

template<typename Names, typename Value>
static bool lookupName(const Names& names, const std::string& name, Value& value)
{
	for (const auto& entry : names)
	{
		if (name == entry.first)
		{
			value = entry.second;
			return true;
		}
	}
	return false;
}

static bool isCommentKey(const std::string& key)
{
	return !key.empty() && key[0] == '_';
}

static float readNumber(const nlohmann::json& obj, const std::string& key, float def, float lo, float hi, const std::string& where)
{
	auto it = obj.find(key);
	if (it == obj.end())
	{
		return def;
	}
	if (!it->is_number() || it->get<float>() < lo || it->get<float>() > hi)
	{
		debug(LOG_ERROR, "%s: \"%s\" must be a number from %g to %g", where.c_str(), key.c_str(), lo, hi);
		return def;
	}
	return it->get<float>();
}

static Range readRange(const nlohmann::json& obj, const std::string& key, Range def, float lo, float hi, const std::string& where)
{
	auto it = obj.find(key);
	if (it == obj.end())
	{
		return def;
	}
	Range r = def;
	if (it->is_number())
	{
		r = {it->get<float>(), it->get<float>()};
	}
	else if (it->is_array() && it->size() == 2 && (*it)[0].is_number() && (*it)[1].is_number())
	{
		r = {(*it)[0].get<float>(), (*it)[1].get<float>()};
	}
	else
	{
		debug(LOG_ERROR, "%s: \"%s\" must be a number or [min, max]", where.c_str(), key.c_str());
		return def;
	}
	if (r.lo > r.hi || r.lo < lo || r.hi > hi)
	{
		debug(LOG_ERROR, "%s: \"%s\" must be within %g to %g, min first", where.c_str(), key.c_str(), lo, hi);
		return def;
	}
	return r;
}

static bool readBool(const nlohmann::json& obj, const std::string& key, bool def, const std::string& where)
{
	auto it = obj.find(key);
	if (it == obj.end())
	{
		return def;
	}
	if (!it->is_boolean())
	{
		debug(LOG_ERROR, "%s: \"%s\" must be true or false", where.c_str(), key.c_str());
		return def;
	}
	return it->get<bool>();
}

static bool readColor(const nlohmann::json& value, uint8_t (&out)[3])
{
	if (!value.is_array() || value.size() != 3)
	{
		return false;
	}
	for (size_t i = 0; i < 3; ++i)
	{
		if (!value[i].is_number_integer() || value[i].get<int>() < 0 || value[i].get<int>() > 255)
		{
			return false;
		}
		out[i] = static_cast<uint8_t>(value[i].get<int>());
	}
	return true;
}

static void reportUnknownKeys(const nlohmann::json& obj, std::initializer_list<const char *> known, const std::string& where)
{
	for (auto it = obj.begin(); it != obj.end(); ++it)
	{
		if (isCommentKey(it.key()))
		{
			continue;
		}
		if (std::find_if(known.begin(), known.end(), [&](const char *k) { return it.key() == k; }) == known.end())
		{
			debug(LOG_ERROR, "%s: unknown key \"%s\"", where.c_str(), it.key().c_str());
		}
	}
}

static bool readMaterial(const std::string& name, const nlohmann::json& def, ChipMaterial& m)
{
	const std::string where = "chipMaterials." + name;
	if (!def.is_object())
	{
		debug(LOG_ERROR, "%s: expecting an object", where.c_str());
		return false;
	}
	reportUnknownKeys(def, {
		"color", "shape", "glossy", "bounce", "crumble", "paintShare", "scorchShare", "hotShare"
	}, where);
	m.name = name;
	auto color = def.find("color");
	if (color == def.end() || !color->is_array() || color->size() != 2 || !readColor((*color)[0], m.lo) || !readColor((*color)[1], m.hi))
	{
		debug(LOG_ERROR, "%s: \"color\" must be [[r, g, b], [r, g, b]] (0-255)", where.c_str());
		return false;
	}
	auto shapeIt = def.find("shape");
	if (shapeIt != def.end() && !shapeIt->is_string())
	{
		debug(LOG_ERROR, "%s: \"shape\" must be a string", where.c_str());
		return false;
	}
	const std::string shape = (shapeIt != def.end()) ? shapeIt->get<std::string>() : std::string("clod");
	static const std::array<std::pair<const char *, ChipFamily>, 4> shapes = {{
		{"clod", FAMILY_CLOD}, {"rock", FAMILY_ROCK}, {"flake", FAMILY_FLAKE}, {"splinter", FAMILY_SPLINTER},
	}};
	if (!lookupName(shapes, shape, m.family))
	{
		debug(LOG_ERROR, "%s: unknown shape \"%s\" (clod, rock, flake or splinter)", where.c_str(), shape.c_str());
		return false;
	}
	m.glossy = readBool(def, "glossy", false, where);
	m.crumble = readBool(def, "crumble", false, where);
	m.bounce = readNumber(def, "bounce", 1.f, 0.f, 2.f, where);
	m.paintShare = readNumber(def, "paintShare", 0.f, 0.f, 1.f, where);
	m.scorchShare = readNumber(def, "scorchShare", 0.f, 0.f, 1.f, where);
	m.hotShare = readNumber(def, "hotShare", 0.f, 0.f, 1.f, where);
	return true;
}

static ChipProfile readProfile(const std::string& name, const nlohmann::json& def)
{
	const std::string where = "chipProfiles." + name;
	ChipProfile p;
	if (!def.is_object())
	{
		debug(LOG_ERROR, "%s: expecting an object", where.c_str());
		return p;
	}
	reportUnknownKeys(def, {"count", "chance", "size", "sizeExponent", "speed", "cone", "skew", "life", "spin",
		"restitution", "retention", "lift", "spread"}, where);
	p.count = readRange(def, "count", p.count, 0.f, 64.f, where);
	p.chance = readNumber(def, "chance", p.chance, 0.f, 1.f, where);
	p.size = readRange(def, "size", p.size, 1.f, 128.f, where);
	p.sizeExponent = readNumber(def, "sizeExponent", p.sizeExponent, 0.f, 5.f, where);
	p.speed = readRange(def, "speed", p.speed, 0.f, 2000.f, where);
	p.cone = readNumber(def, "cone", p.cone, 0.f, 90.f, where);
	p.skew = readNumber(def, "skew", p.skew, 0.f, 1.f, where);
	p.life = readRange(def, "life", p.life, 0.1f, 20.f, where);
	p.spin = readRange(def, "spin", p.spin, 0.f, 100.f, where);
	p.restitution = readRange(def, "restitution", p.restitution, 0.05f, 0.8f, where);
	p.retention = readNumber(def, "retention", p.retention, 0.05f, 0.95f, where);
	p.lift = readNumber(def, "lift", p.lift, 0.f, 512.f, where);
	p.spread = readNumber(def, "spread", p.spread, 0.f, 512.f, where);
	return p;
}

/// Puts the entries of `from` into `into`, replacing those with the same name. With `tables`, an entry that is an object in
/// both is a table, and its own entries are merged the same way.
static void mergeEntries(nlohmann::json& into, const nlohmann::json& from, bool tables)
{
	for (auto e = from.begin(); e != from.end(); ++e)
	{
		if (isCommentKey(e.key()))
		{
			continue;
		}
		nlohmann::json& entry = into[e.key()];
		if (tables && entry.is_object() && e->is_object())
		{
			mergeEntries(entry, *e, false);
		}
		else
		{
			entry = *e;
		}
	}
}

/// Every *.json in the particle data folder, in name order, merged key by key within each chip section,
/// and within each table of the terrain, object and binding sections
static std::map<std::string, nlohmann::json> readChipSections()
{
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

	std::map<std::string, nlohmann::json> sections;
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
		catch (const std::exception& e)
		{
			debug(LOG_ERROR, "%s is not valid JSON, ignoring it: %s", path.c_str(), e.what());
			continue;
		}
		if (!root.is_object())
		{
			continue;
		}
		for (auto it = root.begin(); it != root.end(); ++it)
		{
			if (it.key().rfind("chip", 0) != 0)
			{
				continue;
			}
			if (!it->is_object())
			{
				debug(LOG_ERROR, "%s: \"%s\" must be an object", path.c_str(), it.key().c_str());
				continue;
			}
			nlohmann::json& section = sections[it.key()];
			if (!section.is_object())
			{
				section = nlohmann::json::object();
			}
			mergeEntries(section, *it, it.key() == "chipTerrain" || it.key() == "chipObjects" || it.key() == "chipBindings");
		}
	}
	return sections;
}

static void loadChipData()
{
	ChipsState& s = chipsState();
	s.loadAttempted = true;
	ChipData d;
	auto sections = readChipSections();
	for (const auto& section : sections)
	{
		static const std::array<const char *, 5> known = {"chipMaterials", "chipTerrain", "chipObjects", "chipProfiles", "chipBindings"};
		if (std::find_if(known.begin(), known.end(), [&](const char *k) { return section.first == k; }) == known.end())
		{
			debug(LOG_ERROR, "%s/: unknown section \"%s\"", DATA_FOLDER, section.first.c_str());
		}
	}

	std::map<std::string, int> materialIndex;
	for (auto it = sections["chipMaterials"].begin(); it != sections["chipMaterials"].end(); ++it)
	{
		ChipMaterial m;
		if (readMaterial(it.key(), it.value(), m))
		{
			materialIndex[it.key()] = static_cast<int>(d.materials.size());
			d.materials.push_back(m);
		}
	}
	auto material = [&](const nlohmann::json& value, const std::string& where) -> int {
		if (!value.is_string() || materialIndex.count(value.get<std::string>()) == 0)
		{
			debug(LOG_ERROR, "%s: expecting the name of a chip material", where.c_str());
			return -1;
		}
		return materialIndex[value.get<std::string>()];
	};

	// Terrain: a default material, then per tileset, terrain type names to materials
	d.terrain.fill({});
	for (auto& tileset : d.terrain)
	{
		tileset.fill(-1);
	}
	for (auto it = sections["chipTerrain"].begin(); it != sections["chipTerrain"].end(); ++it)
	{
		const std::string where = "chipTerrain." + it.key();
		if (it.key() == "default")
		{
			d.terrainDefault = material(it.value(), where);
			continue;
		}
		MAP_TILESET tileset;
		if (!lookupName(tilesetNames, it.key(), tileset) || !it->is_object())
		{
			debug(LOG_ERROR, "%s: expecting a tileset (arizona, urban or rockies) mapping terrain types to materials", where.c_str());
			continue;
		}
		for (auto t = it->begin(); t != it->end(); ++t)
		{
			TYPE_OF_TERRAIN type;
			if (isCommentKey(t.key()))
			{
				continue;
			}
			if (!lookupName(terrainNames, t.key(), type))
			{
				debug(LOG_ERROR, "%s: unknown terrain type \"%s\"", where.c_str(), t.key().c_str());
				continue;
			}
			d.terrain[static_cast<size_t>(tileset)][type] = material(t.value(), where + "." + t.key());
		}
	}

	// Objects: droids, and structures and features by type, each with a default
	d.structure.fill(-1);
	d.feature.fill(-1);
	const nlohmann::json& objects = sections["chipObjects"];
	reportUnknownKeys(objects, {"droid", "structure", "feature"}, "chipObjects");
	if (objects.contains("droid"))
	{
		d.droidMaterial = material(objects["droid"], "chipObjects.droid");
	}
	auto readObjectTable = [&](const char *key, auto& names, auto& table, int& def) {
		auto it = objects.find(key);
		if (it == objects.end())
		{
			return;
		}
		const std::string where = std::string("chipObjects.") + key;
		if (!it->is_object())
		{
			debug(LOG_ERROR, "%s: expecting an object mapping types to materials", where.c_str());
			return;
		}
		for (auto e = it->begin(); e != it->end(); ++e)
		{
			if (isCommentKey(e.key()))
			{
				continue;
			}
			if (e.key() == "default")
			{
				def = material(e.value(), where + ".default");
				continue;
			}
			typename std::decay<decltype(names[0].second)>::type type;
			if (!lookupName(names, e.key(), type))
			{
				debug(LOG_ERROR, "%s: unknown type \"%s\"", where.c_str(), e.key().c_str());
				continue;
			}
			table[type] = material(e.value(), where + "." + e.key());
		}
	};
	readObjectTable("structure", structureNames, d.structure, d.structureDefault);
	readObjectTable("feature", featureNames, d.feature, d.featureDefault);

	// Profiles, then what uses them
	std::map<std::string, int> profileIndex;
	for (auto it = sections["chipProfiles"].begin(); it != sections["chipProfiles"].end(); ++it)
	{
		profileIndex[it.key()] = static_cast<int>(d.profiles.size());
		d.profiles.push_back(readProfile(it.key(), it.value()));
	}
	auto profile = [&](const nlohmann::json& value, const std::string& where) -> int {
		if (value.is_null())
		{
			return -1; // explicitly none
		}
		if (!value.is_string() || profileIndex.count(value.get<std::string>()) == 0)
		{
			debug(LOG_ERROR, "%s: expecting the name of a chip profile, or null", where.c_str());
			return -1;
		}
		return profileIndex[value.get<std::string>()];
	};
	d.subclassProfile.fill(-1);
	const nlohmann::json& bindings = sections["chipBindings"];
	reportUnknownKeys(bindings, {"subclass", "weapon", "destroyed", "crumbled"}, "chipBindings");
	if (bindings.contains("subclass") && bindings["subclass"].is_object())
	{
		for (auto it = bindings["subclass"].begin(); it != bindings["subclass"].end(); ++it)
		{
			if (isCommentKey(it.key()))
			{
				continue;
			}
			bool found = false;
			for (int c = 0; c < WSC_NUM_WEAPON_SUBCLASSES; ++c)
			{
				if (it.key() == getWeaponSubClass(static_cast<WEAPON_SUBCLASS>(c)))
				{
					d.subclassProfile[c] = profile(it.value(), "chipBindings.subclass." + it.key());
					found = true;
				}
			}
			if (!found)
			{
				debug(LOG_ERROR, "chipBindings.subclass: unknown weapon subclass \"%s\"", it.key().c_str());
			}
		}
	}
	if (bindings.contains("weapon") && bindings["weapon"].is_object())
	{
		for (auto it = bindings["weapon"].begin(); it != bindings["weapon"].end(); ++it)
		{
			if (!isCommentKey(it.key()))
			{
				d.weaponProfile[it.key()] = profile(it.value(), "chipBindings.weapon." + it.key());
			}
		}
	}
	if (bindings.contains("destroyed") && bindings["destroyed"].is_object())
	{
		const nlohmann::json& destroyed = bindings["destroyed"];
		reportUnknownKeys(destroyed, {"droid", "structure", "structureSurface", "feature"}, "chipBindings.destroyed");
		d.droidDestroyed = destroyed.contains("droid") ? profile(destroyed["droid"], "chipBindings.destroyed.droid") : -1;
		d.structureDestroyed = destroyed.contains("structure") ? profile(destroyed["structure"], "chipBindings.destroyed.structure") : -1;
		d.structureRubble = destroyed.contains("structureSurface") ? profile(destroyed["structureSurface"], "chipBindings.destroyed.structureSurface") : -1;
		d.featureDestroyed = destroyed.contains("feature") ? profile(destroyed["feature"], "chipBindings.destroyed.feature") : -1;
	}
	if (bindings.contains("crumbled") && bindings["crumbled"].is_object())
	{
		const nlohmann::json& crumbled = bindings["crumbled"];
		reportUnknownKeys(crumbled, {"droid", "structure"}, "chipBindings.crumbled");
		d.droidCrumbled = crumbled.contains("droid") ? profile(crumbled["droid"], "chipBindings.crumbled.droid") : -1;
		d.structureCrumbled = crumbled.contains("structure") ? profile(crumbled["structure"], "chipBindings.crumbled.structure") : -1;
	}

	d.loaded = !d.materials.empty() && !d.profiles.empty();
	if (!d.loaded)
	{
		debug(LOG_WARNING, "No chip materials or profiles in %s/: no debris chips", DATA_FOLDER);
	}
	s.data = std::move(d);
}

static const ChipData& chipData()
{
	ChipsState& s = chipsState();
	if (!s.loadAttempted)
	{
		loadChipData();
	}
	return s.data;
}

// ---------------------------------------------------------------- terrain

static bool renderOnMap(float x, float z)
{
	return worldOnMap(gameWorld.map, static_cast<int>(x), static_cast<int>(-z));
}

float drawnGroundHeight(float x, float z)
{
	if (!renderOnMap(x, z))
	{
		return -100000.f;
	}
	return static_cast<float>(map_Height(gameWorld.map, static_cast<int>(x), static_cast<int>(-z)));
}

glm::vec2 drawnGroundSlope(float x, float z)
{
	const float maxX = static_cast<float>((gameWorld.map.width << TILE_SHIFT) - 1);
	const float maxY = static_cast<float>((gameWorld.map.height << TILE_SHIFT) - 1);
	return chipGroundSlope(drawnGroundHeight, x, z, {0.f, -maxY}, {maxX, 0.f});
}

static glm::vec3 groundNormal(const glm::vec2& slope)
{
	return glm::normalize(glm::vec3(-slope.x, 1.f, -slope.y));
}

/// The material for what was hit or destroyed (-1: none)
static int chipMaterial(const ChipData& d, const ImpactContext& impact)
{
	switch (impact.surface)
	{
	case ImpactSurface::Droid:
		return d.droidMaterial;
	case ImpactSurface::Structure:
		return (impact.objectType < d.structure.size() && d.structure[impact.objectType] >= 0) ? d.structure[impact.objectType] : d.structureDefault;
	case ImpactSurface::Feature:
		return (impact.objectType < d.feature.size() && d.feature[impact.objectType] >= 0) ? d.feature[impact.objectType] : d.featureDefault;
	case ImpactSurface::Ground:
	{
		const size_t tileset = std::min(static_cast<size_t>(currentMapTileset), TILESET_COUNT - 1);
		const int m = (impact.terrainType < TER_MAX) ? d.terrain[tileset][impact.terrainType] : -1;
		return m >= 0 ? m : d.terrainDefault;
	}
	default:
		return -1;
	}
}

// ---------------------------------------------------------------- spawning

/// A direction within `halfAngle` of `axis`, uniform over the cap
static glm::vec3 coneDirection(const glm::vec3& axis, float halfAngle, std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	const float cosT = 1.f - unit(rng) * (1.f - std::cos(halfAngle));
	const float sinT = std::sqrt(std::max(0.f, 1.f - cosT * cosT));
	const float phi = 6.2831853f * unit(rng);
	const glm::vec3 helper = std::fabs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
	const glm::vec3 u = glm::normalize(glm::cross(axis, helper));
	const glm::vec3 v = glm::cross(axis, u);
	return glm::normalize(axis * cosT + (u * std::cos(phi) + v * std::sin(phi)) * sinT);
}

/// Size from a truncated power law between the bounds: small chips are more common
static float drawSize(const Range& bounds, float exponent, float u)
{
	if (std::fabs(exponent - 1.f) < 0.01f)
	{
		return bounds.lo * std::pow(bounds.hi / bounds.lo, u);
	}
	const float lo = std::pow(bounds.lo, 1.f - exponent);
	const float hi = std::pow(bounds.hi, 1.f - exponent);
	return std::pow(lo + u * (hi - lo), 1.f / (1.f - exponent));
}

static bool weaponIsExplosive(const WEAPON_STATS& stats)
{
	return stats.weaponSubClass != WSC_MGUN && stats.weaponSubClass != WSC_GAUSS && stats.weaponSubClass != WSC_AAGUN;
}

static uint32_t packRgb(float r, float g, float b)
{
	auto channel = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.f, 255.f) + 0.5f); };
	return (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

/// The chip's base color (sRGB): the material's range, or for chips from a droid, its paint or burned dark
static uint32_t chipColor(const ChipMaterial& material, const ImpactContext& impact, bool explosive, bool hot,
                          std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	const float pick = unit(rng);
	const float t = unit(rng);
	const float shade = std::min(impact.shade, 1.f);
	auto shaded = [shade](const glm::vec3& c) { return packRgb(c.r * shade, c.g * shade, c.b * shade); };
	if (hot)
	{
		return packRgb(30.f + 20.f * t, 24.f + 16.f * t, 20.f + 12.f * t); // dark under the glow, as it cools
	}
	if (impact.surface == ImpactSurface::Droid && impact.paint.byte.a != 0 && pick < material.paintShare)
	{
		// Painted metal: the player color, a little darker and less saturated than the vehicle's highlights
		const glm::vec3 paint(impact.paint.byte.r, impact.paint.byte.g, impact.paint.byte.b);
		const float luma = glm::dot(paint, glm::vec3(0.3f, 0.59f, 0.11f));
		const glm::vec3 c = glm::mix(glm::vec3(luma), paint, 0.85f) * (0.6f + 0.2f * t);
		return shaded(c);
	}
	if (explosive && pick > 1.f - material.scorchShare)
	{
		return packRgb(22.f + 26.f * t, 20.f + 22.f * t, 18.f + 20.f * t);
	}
	return shaded(glm::mix(glm::vec3(material.lo[0], material.lo[1], material.lo[2]), glm::vec3(material.hi[0], material.hi[1], material.hi[2]), t));
}

/// What the effects quality allows
struct ChipQuality
{
	float countScale;  // scales the profile's count
	size_t liveLimit;  // live small chips at most, and half as many large ones
	int maxHops;
	bool hot;          // hot flakes glow
};

static ChipQuality chipQuality()
{
	switch (war_getEffectsQuality())
	{
		case EFFECTS_QUALITY::LOW: return {0.5f, 2048, 2, false};
		case EFFECTS_QUALITY::MEDIUM: return {1.f, 4096, 3, true};
		case EFFECTS_QUALITY::HIGH: break;
	}
	return {1.f, RING_CAPACITY, 3, true};
}

bool chipsActive()
{
	return (war_getImpactDebris() || war_getDestructionStyle() == DESTRUCTION_STYLE::REMASTERED)
		&& !headlessGameMode() && !chipsState().gpuFailed;
}

/// Throws one chip of a profile and a material from `origin` (drawn coordinates) around `axis`, on top of the velocity
/// it is `carried` along with. `index` tells apart the chips of one impact.
static void spawnChip(const ChipProfile& profile, const ChipMaterial& material, const ImpactContext& impact, const ChipQuality& quality,
                      const glm::vec3& origin, const glm::vec3& axis, float coneAngle, const glm::vec3& carried, bool explosive,
                      bool landOnStructures, unsigned effectTime, int index, std::mt19937& rng)
{
	ChipsState& s = chipsState();
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	const float size = drawSize(profile.size, profile.sizeExponent, unit(rng));
	const float sizeT = (size - profile.size.lo) / std::max(1.f, profile.size.hi - profile.size.lo);
	const float spreadAngle = 6.2831853f * unit(rng);
	const float spreadRadius = profile.spread * std::sqrt(unit(rng));

	ChipPath path;
	path.radius = 0.5f * size;
	path.p0 = origin + glm::vec3(std::cos(spreadAngle) * spreadRadius, profile.lift + path.radius + 2.f, std::sin(spreadAngle) * spreadRadius);
	path.v0 = carried + coneDirection(axis, coneAngle, rng) * profile.speed.at(unit(rng)) * (1.f - 0.25f * sizeT);
	path.maxHops = quality.maxHops;
	path.restitution = std::min(0.8f, profile.restitution.at(unit(rng)) * material.bounce);
	path.retention = profile.retention;
	path.spin = profile.spin.at(unit(rng)) * (1.f - 0.4f * sizeT);
	if (!chipSolveLanding(path.p0, path.v0, path.radius, CHIP_GRAVITY, drawnGroundHeight, path.t1))
	{
		return;
	}
	const glm::vec2 landing(path.p0.x + path.v0.x * path.t1, path.p0.z + path.v0.z * path.t1);
	if (!renderOnMap(landing.x, landing.y))
	{
		return;
	}
	path.slope = drawnGroundSlope(landing.x, landing.y);

	// What the chip lands on
	uint32_t flags = 0;
	const MAPTILE *tile = mapTile(gameWorld.map, map_coord(static_cast<int>(landing.x)), map_coord(static_cast<int>(-landing.y)));
	if (terrainType(tile) == TER_WATER)
	{
		flags |= CHIP_SINK;
	}
	else if (!landOnStructures && TileHasStructure(tile))
	{
		flags |= CHIP_VANISH;
	}
	else if (material.crumble)
	{
		flags |= CHIP_CRUMBLE;
	}
	int hops = quality.maxHops;
	if (terrainType(tile) == TER_CLIFFFACE || glm::length(path.slope) > 0.9f)
	{
		hops = 0; // too steep to bounce: it slides to rest
	}

	if (quality.hot && explosive && unit(rng) < material.hotShare)
	{
		flags |= CHIP_HOT;
	}

	const float life = std::max(profile.life.at(unit(rng)), path.t1 / 0.6f);
	const uint32_t lifeMs = static_cast<uint32_t>(life * 1000.f);
	const uint32_t packed = static_cast<uint32_t>(material.family)
		| (flags << 2)
		| (static_cast<uint32_t>(hops) << 6)
		| (static_cast<uint32_t>(std::round(path.restitution * 255.f)) << 8)
		| (static_cast<uint32_t>(std::round(path.retention * 127.f)) << 16)
		| ((material.glossy ? 1u : 0u) << 23);
	const uint32_t seed = (impact.seed + static_cast<uint32_t>(index) * 0x9e3779b9u) & 0xffffffu;

	gfx_api::ChipSpawnRecord record;
	record.c0 = glm::vec4(path.p0, static_cast<float>(effectTime % TIME_WRAP));
	record.c1 = glm::vec4(path.v0, static_cast<float>(lifeMs));
	record.c2 = glm::vec4(path.t1, path.slope.x, path.slope.y, static_cast<float>(packed));
	const uint32_t color = chipColor(material, impact, explosive, (flags & CHIP_HOT) != 0, rng);
	record.c3 = glm::vec4(path.radius, path.spin, static_cast<float>(seed), static_cast<float>(color));
	(size < SMALL_CHIP_SIZE ? s.smallChips : s.largeChips).rings.append(record, lifeMs, effectTime + lifeMs);
}

/// Throws one profile's chips of one material from `origin` (drawn coordinates) around `axis`.
/// Far off screen it throws none, as they would only take space from those that can be seen.
static void spawnChips(const ChipProfile& profile, const ChipMaterial& material, const ImpactContext& impact,
                       const glm::vec3& origin, const glm::vec3& axis, float coneAngle, bool explosive, bool landOnStructures,
                       unsigned effectTime)
{
	if (!clipXYNear(static_cast<int>(origin.x), static_cast<int>(-origin.z), SPAWN_MARGIN))
	{
		return;
	}
	std::mt19937 rng(impact.seed);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	if (unit(rng) >= profile.chance)
	{
		return;
	}
	const ChipQuality quality = chipQuality();
	// Rounded up with the chance of its fraction
	const float scaledCount = profile.count.at(unit(rng)) * quality.countScale;
	const int count = static_cast<int>(std::floor(scaledCount + unit(rng)));
	for (int i = 0; i < count; ++i)
	{
		spawnChip(profile, material, impact, quality, origin, axis, coneAngle, glm::vec3(0.f), explosive, landOnStructures, effectTime, i, rng);
	}
}

void chipsSpawnImpact(const WEAPON_STATS& stats, const Vector3i& position, const ImpactContext& impact, unsigned effectTime)
{
	if (!chipsActive() || !war_getImpactDebris() || impact.surface == ImpactSurface::Water || impact.surface == ImpactSurface::Cyborg)
	{
		return;
	}
	const ChipData& d = chipData();
	if (!d.loaded)
	{
		return;
	}
	// Weapon, then subclass
	int profileIndex = d.subclassProfile[std::min<size_t>(stats.weaponSubClass, WSC_NUM_WEAPON_SUBCLASSES - 1)];
	auto weapon = d.weaponProfile.find(stats.id.toStdString());
	if (weapon != d.weaponProfile.end())
	{
		profileIndex = weapon->second;
	}
	const int materialIndex = chipMaterial(d, impact);
	if (profileIndex < 0 || materialIndex < 0)
	{
		return;
	}
	const ChipProfile& profile = d.profiles[profileIndex];

	// Drawn coordinates: x, height, -map y
	const glm::vec3 impactPos(position.x, position.y, -static_cast<float>(position.z));
	glm::vec3 travel(impact.direction.x, impact.direction.y, -impact.direction.z);
	travel = glm::length(travel) > 0.f ? glm::normalize(travel) : glm::vec3(0.f, -1.f, 0.f);
	const glm::vec3 travelFlat(travel.x, 0.f, travel.z);

	glm::vec3 axis;
	glm::vec3 origin = impactPos;
	float coneScale = 1.f;
	if (impact.surface == ImpactSurface::Ground)
	{
		// Around the ground normal, leaning along the shot: low hits throw forward, steep ones a crown
		axis = glm::normalize(groundNormal(drawnGroundSlope(impactPos.x, impactPos.z)) + profile.skew * travelFlat);
		origin.y = std::max(impactPos.y, drawnGroundHeight(impactPos.x, impactPos.z));
	}
	else
	{
		// Back toward the shooter and up, rather than through the hull
		axis = glm::normalize(-0.8f * travelFlat + glm::vec3(0.f, 1.f, 0.f));
		coneScale = 1.3f;
	}
	spawnChips(profile, d.materials[materialIndex], impact, origin, axis, glm::radians(profile.cone) * coneScale,
		weaponIsExplosive(stats), false, effectTime);
}

void chipsSpawnDestruction(const ImpactContext& object, const Vector3i& position, unsigned effectTime)
{
	if (!chipsActive() || !destructionRemastered())
	{
		return;
	}
	const ChipData& d = chipData();
	if (!d.loaded)
	{
		return;
	}
	int profileIndex = -1;
	switch (object.surface)
	{
	case ImpactSurface::Droid: profileIndex = d.droidDestroyed; break;
	case ImpactSurface::Structure: profileIndex = d.structureDestroyed; break;
	case ImpactSurface::Feature: profileIndex = d.featureDestroyed; break;
	default: break;
	}
	const int materialIndex = chipMaterial(d, object);
	if (profileIndex < 0 || materialIndex < 0)
	{
		return;
	}
	ChipProfile profile = d.profiles[profileIndex];
	const glm::vec3 origin(position.x, position.y, -static_cast<float>(position.z));
	// Radially out and up, unless a killing hit says otherwise.
	// The object is going, so its own tiles don't swallow the chips.
	glm::vec3 axis(0.f, 1.f, 0.f);
	const glm::vec3 push(object.direction.x, object.direction.y, -object.direction.z);
	if (glm::length(push) > 0.f)
	{
		// Along the killing hit: a heavy one throws farther and higher in a tighter spray, a light one lets it crumble
		const float w = object.weight;
		const glm::vec3 pushFlat(push.x, 0.f, push.z);
		axis = glm::normalize(glm::vec3(0.f, 1.2f - 0.5f * w + std::max(0.f, push.y), 0.f) + pushFlat * (0.4f + w));
		profile.cone *= 1.f - 0.45f * w;
		profile.speed.lo *= 0.6f + 0.7f * w;
		profile.speed.hi *= 0.6f + 0.7f * w;
	}
	spawnChips(profile, d.materials[materialIndex], object, origin, axis, glm::radians(profile.cone), true, true, effectTime);
}

void chipsSpawnCrumble(const ImpactContext& object, const glm::vec3& position, float size, unsigned effectTime)
{
	if (!chipsActive() || !destructionRemastered())
	{
		return;
	}
	const ChipData& d = chipData();
	if (!d.loaded)
	{
		return;
	}
	const int profileIndex = (object.surface == ImpactSurface::Structure) ? d.structureCrumbled : d.droidCrumbled;
	const int materialIndex = chipMaterial(d, object);
	if (profileIndex < 0 || materialIndex < 0)
	{
		return;
	}
	ChipProfile profile = d.profiles[profileIndex];
	const float scale = std::clamp(size / 48.f, 0.4f, 2.f);
	profile.count.lo *= scale;
	profile.count.hi *= scale;
	spawnChips(profile, d.materials[materialIndex], object, position, glm::vec3(0.f, 1.f, 0.f), glm::radians(profile.cone), true, true, effectTime);
}

void chipsSpawnRubble(const ImpactContext& object, const std::vector<RubbleSource>& sources, unsigned effectTime)
{
	if (sources.empty() || !chipsActive() || !destructionRemastered())
	{
		return;
	}
	const glm::vec3& first = sources.front().position;
	const ChipData& d = chipData();
	if (!d.loaded || !clipXYNear(static_cast<int>(first.x), static_cast<int>(-first.z), SPAWN_MARGIN))
	{
		return;
	}
	const int materialIndex = chipMaterial(d, object);
	if (d.structureRubble < 0 || materialIndex < 0)
	{
		return;
	}
	const ChipProfile& profile = d.profiles[d.structureRubble];
	const ChipMaterial& material = d.materials[materialIndex];
	const ChipQuality quality = chipQuality();
	std::mt19937 rng(object.seed);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	for (size_t i = 0; i < sources.size(); ++i)
	{
		if (unit(rng) < quality.countScale)
		{
			spawnChip(profile, material, object, quality, sources[i].position, sources[i].normal, glm::radians(profile.cone), sources[i].velocity,
				false, true, effectTime, static_cast<int>(i), rng);
		}
	}
}

void chipsReloadData()
{
	ChipsState& s = chipsState();
	s.clear();
	loadChipData();
}

// ---------------------------------------------------------------- GPU resources

/// Per vertex: rim index, apex side, corner within the triangle, rim corners at most (see chip.glsl)
static bool createCorners(ChipSet& set)
{
	std::vector<glm::vec4> corners;
	corners.reserve(static_cast<size_t>(set.cornerCount()));
	for (float side : {1.f, -1.f})
	{
		for (int k = 0; k < set.rimCorners; ++k)
		{
			for (int c = 0; c < 3; ++c)
			{
				corners.emplace_back(static_cast<float>(k), side, static_cast<float>(c), static_cast<float>(set.rimCorners));
			}
		}
	}
	// The rim's corners, then both apexes
	const float most = static_cast<float>(set.rimCorners);
	std::vector<glm::vec4> shared;
	for (int k = 0; k < set.rimCorners; ++k)
	{
		shared.emplace_back(static_cast<float>(k), 1.f, 3.f, most);
	}
	shared.emplace_back(0.f, 1.f, 0.f, most);
	shared.emplace_back(0.f, -1.f, 0.f, most);
	std::vector<uint16_t> indices;
	for (int apex : {set.rimCorners, set.rimCorners + 1})
	{
		for (int k = 0; k < set.rimCorners; ++k)
		{
			indices.push_back(static_cast<uint16_t>(apex));
			indices.push_back(static_cast<uint16_t>(k));
			indices.push_back(static_cast<uint16_t>((k + 1) % set.rimCorners));
		}
	}
	auto upload = [](gfx_api::buffer::usage usage, const auto& data, const char *name) {
		std::unique_ptr<gfx_api::buffer> buffer(gfx_api::context::get().create_buffer_object(usage, gfx_api::context::buffer_storage_hint::static_draw, name));
		if (buffer)
		{
			buffer->upload(data.size() * sizeof(data[0]), data.data());
		}
		return buffer;
	};
	set.corners = upload(gfx_api::buffer::usage::vertex_buffer, corners, "chip corners");
	set.sharedCorners = upload(gfx_api::buffer::usage::vertex_buffer, shared, "chip shared corners");
	set.sharedIndices = upload(gfx_api::buffer::usage::index_buffer, indices, "chip shared corner indices");
	return set.corners && set.sharedCorners && set.sharedIndices;
}

static float hashNoise(int x, int y)
{
	uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return static_cast<float>((h ^ (h >> 16)) & 0xffff) / 65535.f;
}

/// Each chip triangle maps its corners to (0,0), (1,0) and (0,1) of one half of these.
/// The grime darkens toward the edges.
/// The gloss is low in the lower half and high in the upper (metal) half.
static std::unique_ptr<gfx_api::texture> createChipTexture(bool gloss, const char *name)
{
	const unsigned int w = 64, h = 128;
	iV_Image image;
	if (!image.allocate(w, h, 4))
	{
		return nullptr;
	}
	unsigned char *px = image.bmp_w();
	for (unsigned int y = 0; y < h; ++y)
	{
		const bool upperHalf = y >= h / 2;
		const float v = (static_cast<float>(y % (h / 2)) + 0.5f) / static_cast<float>(h / 2);
		for (unsigned int x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float edge = std::max(0.f, std::min({u, v, 1.f - u - v}));
			const float noise = hashNoise(static_cast<int>(x), static_cast<int>(y));
			float value;
			if (gloss)
			{
				value = (upperHalf ? 0.3f : 0.05f) * (0.8f + 0.2f * noise);
			}
			else
			{
				const float t = std::clamp(edge / 0.16f, 0.f, 1.f);
				value = (0.62f + 0.38f * t * t * (3.f - 2.f * t)) * (0.94f + 0.06f * noise);
			}
			const unsigned char c = static_cast<unsigned char>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
			unsigned char *p = px + 4 * (y * w + x);
			p[0] = p[1] = p[2] = c;
			p[3] = 255;
		}
	}
	std::unique_ptr<gfx_api::texture> texture(gfx_api::context::get().create_texture(1, w, h, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, name));
	if (!texture || !texture->upload(0, image))
	{
		return nullptr;
	}
	return texture;
}

// ---------------------------------------------------------------- drawing

static void drawChips(const MeshPassContext& pass)
{
	ChipsState& s = chipsState();
	if (s.liveCount() == 0 || !s.gpuReady)
	{
		return;
	}
	const float now = static_cast<float>(graphicsTime % TIME_WRAP);

	auto drawRanges = [&](auto& pso, bool shareCorners) {
		for (const ChipSet *set : s.sets())
		{
			gfx_api::buffer *corners = shareCorners ? set->sharedCorners.get() : set->corners.get();
			if (shareCorners)
			{
				gfx_api::context::get().bind_index_buffer(*set->sharedIndices, gfx_api::index_type::u16);
			}
			for (const auto& ring : set->rings.all())
			{
				if (ring.liveCount() == 0)
				{
					continue;
				}
				for (const auto& range : ring.liveRanges())
				{
					if (range.second == 0)
					{
						continue;
					}
					gfx_api::context::get().bind_vertex_buffers(0, {std::make_tuple(corners, size_t(0)),
						std::make_tuple(ring.gpuBuffer(), range.first * sizeof(gfx_api::ChipSpawnRecord))});
					if (shareCorners)
					{
						pso.draw_elements_instanced(set->cornerCount(), 0, range.second);
					}
					else
					{
						pso.draw_instanced(set->cornerCount(), 0, range.second);
					}
				}
				pso.unbind_vertex_buffers(corners, ring.gpuBuffer());
			}
			if (shareCorners)
			{
				gfx_api::context::get().unbind_index_buffer(*set->sharedIndices);
			}
		}
	};

	switch (pass.depthPassMode)
	{
	case MeshDepthPassMode::None:
	{
		// The mesh pass's own lighting, with the chip clock
		gfx_api::Draw3DShapeInstancedGlobalUniforms globals = pass.globalUniforms;
		globals.chipTime = now;
		const gfx_api::Draw3DShapeInstancedPerMeshUniforms mesh {
			0, 0, 1, 0, 0, static_cast<int>(gfx_api::ForwardFogOutput::Disabled),
			gfx_api::context::get().linearLightingEnabled() ? 1 : 0
		};
		auto& pso = gfx_api::ChipPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(globals);
		pso.set_uniforms_at<1>(mesh);
		pso.bind_textures(s.grime.get(), nullptr, nullptr, s.gloss.get(), pass.lighting.shadowMap, pass.lightmapTexture, pass.lighting.contactShadow);
		drawRanges(pso, false);
		break;
	}
	case MeshDepthPassMode::ScenePrepass:
	{
		auto& pso = gfx_api::ChipDepthPrepassPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(gfx_api::ChipDepthGlobalUniforms{pass.globalUniforms.ProjectionMatrix, pass.globalUniforms.ViewMatrix, glm::vec4(now, 0.f, 0.f, 0.f)});
		drawRanges(pso, true);
		break;
	}
	case MeshDepthPassMode::ScenePrepassDepthOnly:
	{
		auto& pso = gfx_api::ChipDepthPrepassDepthOnlyPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(gfx_api::ChipDepthGlobalUniforms{pass.globalUniforms.ProjectionMatrix, pass.globalUniforms.ViewMatrix, glm::vec4(now, 0.f, 0.f, 0.f)});
		drawRanges(pso, true);
		break;
	}
	case MeshDepthPassMode::ShadowMap:
		break;
	}
}

void chipsDeclarePipelines(MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out)
{
	if (!chipsActive())
	{
		return;
	}
	switch (depthPassMode)
	{
	case MeshDepthPassMode::None:
		out.push_back(&gfx_api::ChipPSO::prewarm);
		break;
	case MeshDepthPassMode::ScenePrepass:
		out.push_back(&gfx_api::ChipDepthPrepassPSO::prewarm);
		break;
	case MeshDepthPassMode::ScenePrepassDepthOnly:
		out.push_back(&gfx_api::ChipDepthPrepassDepthOnlyPSO::prewarm);
		break;
	case MeshDepthPassMode::ShadowMap:
		break;
	}
}

static bool ensureGpu(ChipsState& s)
{
	if (s.gpuReady)
	{
		return true;
	}
	const bool ringsReady = s.largeChips.rings.create("chip ring") && s.smallChips.rings.create("small chip ring");
	const bool cornersReady = createCorners(s.largeChips) && createCorners(s.smallChips);
	s.grime = createChipTexture(false, "chip grime");
	s.gloss = createChipTexture(true, "chip gloss");
	s.gpuReady = ringsReady && cornersReady && s.grime && s.gloss;
	if (!s.gpuReady)
	{
		debug(LOG_ERROR, "Couldn't create the debris chips' GPU resources: no debris chips");
		s.gpuFailed = true;
	}
	return s.gpuReady;
}

void chipsBeginFrame()
{
	ChipsState& s = chipsState();
	if (!chipsActive())
	{
		if (s.drawRegistered)
		{
			pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw::Chips, nullptr);
			s.drawRegistered = false;
		}
		s.clear();
		return;
	}
	if (!ensureGpu(s))
	{
		s.clear();
		return;
	}
	if (!s.drawRegistered)
	{
		pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw::Chips, drawChips);
		s.drawRegistered = true;
	}
	const size_t limit = chipQuality().liveLimit;
	s.largeChips.rings.setLimit(limit / 2);
	s.smallChips.rings.setLimit(limit);
	for (ChipSet *set : s.sets())
	{
		set->rings.flush(graphicsTime);
	}
}

void chipsReset()
{
	ChipsState& s = chipsState();
	s.clear();
	s.loadAttempted = false;
	if (chipsActive())
	{
		loadChipData();
	}
}

void chipsShutdown()
{
	ChipsState& s = chipsState();
	if (s.drawRegistered)
	{
		pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw::Chips, nullptr);
		s.drawRegistered = false;
	}
	for (ChipSet *set : s.sets())
	{
		set->rings.destroy();
		set->corners.reset();
		set->sharedCorners.reset();
		set->sharedIndices.reset();
	}
	s.grime.reset();
	s.gloss.reset();
	s.gpuReady = false;
	s.gpuFailed = false;
}
