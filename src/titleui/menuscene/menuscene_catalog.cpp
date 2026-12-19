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
/** @file menuscene_catalog.cpp
 * Stats-free component catalog for the Design Bay (see menuscene_catalog.h).
 */

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "menuscene_catalog.h"
#include "menuscene_json.h"

#include "lib/framework/frame.h"
#include "lib/framework/file.h"
#include "lib/framework/physfs_ext.h"

#include <algorithm>

namespace menuscene
{

static constexpr char kShowcaseFile[] = "menuscene/menuscene.json";

static std::string localized(const std::string& name)
{
	// Stat names are translated the same way the game does it (getLocalizedStatsName)
	return name.empty() ? name : std::string(gettext(name.c_str()));
}

std::vector<std::string> ResolvedDesign::allModels() const
{
	std::vector<std::string> models;
	auto add = [&models](const std::string& m) {
		if (!m.empty() && std::find(models.begin(), models.end(), m) == models.end())
		{
			models.push_back(m);
		}
	};
	add(propulsionModelLeft);
	add(propulsionModelRight);
	add(exhaustModel);
	add(bodyModel);
	for (const auto& turret : turrets)
	{
		add(turret.mountModel);
		add(turret.weaponModel);
	}
	return models;
}

bool Catalog::loadStats()
{
	nlohmann::json bodies, propulsion, weapons;
	if (!loadJsonFile("stats/body.json", bodies)
		|| !loadJsonFile("stats/propulsion.json", propulsion)
		|| !loadJsonFile("stats/weapons.json", weapons))
	{
		return false;
	}

	for (auto it = propulsion.begin(); it != propulsion.end(); ++it)
	{
		if (!it.value().is_object())
		{
			continue;
		}
		PropulsionInfo info;
		info.id = it.key();
		info.name = jsonString(it.value(), "name");
		info.model = jsonString(it.value(), "model");
		info.type = jsonString(it.value(), "type");
		m_propulsion[info.id] = std::move(info);
	}

	for (auto it = bodies.begin(); it != bodies.end(); ++it)
	{
		const auto& value = it.value();
		if (!value.is_object())
		{
			continue;
		}
		BodyInfo info;
		info.id = it.key();
		info.name = jsonString(value, "name");
		info.model = jsonString(value, "model");
		info.size = jsonString(value, "size");
		info.weaponSlots = std::max(1, jsonInt(value, "weaponSlots", 1));
		auto extra = value.find("propulsionExtraModels");
		if (extra != value.end() && extra->is_object())
		{
			for (auto p = extra->begin(); p != extra->end(); ++p)
			{
				if (!p.value().is_object())
				{
					continue;
				}
				BodyInfo::PropModels models;
				models.left = jsonString(p.value(), "left");
				models.right = jsonString(p.value(), "right");
				models.still = jsonString(p.value(), "still");
				models.moving = jsonString(p.value(), "moving");
				info.propulsionModels[p.key()] = std::move(models);
			}
		}
		m_bodies[info.id] = std::move(info);
	}

	for (auto it = weapons.begin(); it != weapons.end(); ++it)
	{
		const auto& value = it.value();
		if (!value.is_object())
		{
			continue;
		}
		WeaponInfo info;
		info.id = it.key();
		info.name = jsonString(value, "name");
		info.model = jsonString(value, "model");
		info.mountModel = jsonString(value, "mountModel");
		info.vtol = jsonInt(value, "numAttackRuns", 0) > 0;
		m_weapons[info.id] = std::move(info);
	}

	// VTOL weapons and their ground twins: "VTOL Lancer" is the VTOL version of "Lancer"
	// (only weapons are in m_weapons at this point, the systems come after)
	std::map<std::string, std::string> groundByName;
	for (const auto& it : m_weapons)
	{
		if (!it.second.vtol && !it.second.name.empty())
		{
			groundByName.emplace(it.second.name, it.first);
		}
	}
	static const std::string kVtolPrefix = "VTOL ";
	for (const auto& it : m_weapons)
	{
		if (!it.second.vtol || it.second.name.compare(0, kVtolPrefix.size(), kVtolPrefix) != 0)
		{
			continue;
		}
		auto ground = groundByName.find(it.second.name.substr(kVtolPrefix.size()));
		if (ground != groundByName.end() && m_vtolTwin.count(ground->second) == 0)
		{
			m_vtolTwin[ground->second] = it.first;
			m_groundTwin[it.first] = ground->second;
		}
	}
	loadSystems();
	return !m_bodies.empty() && !m_propulsion.empty() && !m_weapons.empty();
}

/// Loads the system turrets beside the weapons, with the models displayCompObj draws (a commander's is its brain's
/// turret weapon). A mod without these files has none.
void Catalog::loadSystems()
{
	struct Source
	{
		const char* file;
		TurretKind kind;
		const char* modelKey;
	};
	static const Source sources[] = {
		{"stats/sensor.json", TurretKind::Sensor, "sensorModel"},
		{"stats/repair.json", TurretKind::Repair, "model"},
		{"stats/brain.json", TurretKind::Brain, nullptr},
	};
	for (const Source& source : sources)
	{
		nlohmann::json list;
		if (!loadJsonFile(source.file, list, true))
		{
			continue;
		}
		for (auto it = list.begin(); it != list.end(); ++it)
		{
			const auto& value = it.value();
			if (!value.is_object() || m_weapons.count(it.key()) != 0)
			{
				continue;
			}
			WeaponInfo info;
			info.id = it.key();
			info.name = jsonString(value, "name");
			info.kind = source.kind;
			if (source.modelKey != nullptr)
			{
				info.model = jsonString(value, source.modelKey);
				info.mountModel = jsonString(value, "mountModel");
			}
			else
			{
				// (a commander: its brain's turret weapon)
				auto turret = m_weapons.find(jsonString(value, "turret"));
				if (turret == m_weapons.end() || turret->second.kind != TurretKind::Weapon)
				{
					continue;
				}
				info.model = turret->second.model;
				info.mountModel = turret->second.mountModel;
			}
			m_weapons[info.id] = std::move(info);
		}
	}
}

bool Catalog::isSystem(const std::string& id) const
{
	auto it = m_weapons.find(id);
	return it != m_weapons.end() && it->second.kind != TurretKind::Weapon;
}

bool Catalog::weaponUsable(const std::string& id, bool vtol) const
{
	auto it = m_weapons.find(id);
	if (it == m_weapons.end() || it->second.vtol != vtol)
	{
		return false;
	}
	// (A VTOL bomb bay is only a mount model)
	return !it->second.model.empty() || (vtol && !it->second.mountModel.empty());
}

DesignSpec parseDesign(const nlohmann::json& obj)
{
	DesignSpec spec;
	spec.body = jsonString(obj, "body");
	spec.propulsion = jsonString(obj, "propulsion");
	auto weapons = obj.find("weapons");
	if (weapons != obj.end() && weapons->is_array())
	{
		for (const auto& w : *weapons)
		{
			if (w.is_string())
			{
				spec.weapons.push_back(w.get<std::string>());
			}
		}
	}
	spec.team = jsonInt(obj, "team", -1);
	return spec;
}

static CatalogRepairBay parseRepairBay(const nlohmann::json& vignettes)
{
	auto bay = vignettes.find("repairBay");
	if (bay == vignettes.end() || !bay->is_object() || !bay->value("enabled", true))
	{
		return CatalogRepairBay();
	}
	CatalogRepairBay result;
	result.structureId = jsonString(*bay, "structure");
	if (result.structureId.empty())
	{
		return CatalogRepairBay();
	}
	// The facility's models, from the structure stats (no stats system needed)
	nlohmann::json structures;
	if (!loadJsonFile("stats/structure.json", structures))
	{
		return CatalogRepairBay();
	}
	auto structure = structures.find(result.structureId);
	if (structure == structures.end() || !structure->is_object())
	{
		debug(LOG_INFO, "Design Bay: no structure %s for the Repair Bay", result.structureId.c_str());
		return CatalogRepairBay();
	}
	auto models = structure->find("structureModel");
	if (models != structure->end() && models->is_array() && !models->empty() && models->front().is_string())
	{
		result.pylonModel = models->front().get<std::string>();
	}
	else
	{
		result.pylonModel = jsonString(*structure, "structureModel");
	}
	result.padModel = jsonString(*structure, "baseModel");
	if (result.pylonModel.empty())
	{
		return CatalogRepairBay();
	}
	// The arm: the structure's turret, as the game picks it (a weapon, else its ECM, else its sensor -
	// whose model the stats call "sensorModel")
	auto turretModels = [&result](const char* statsFile, const std::string& id) {
		if (id.empty() || !result.armModel.empty())
		{
			return;
		}
		nlohmann::json stats;
		if (!loadJsonFile(statsFile, stats))
		{
			return;
		}
		auto entry = stats.find(id);
		if (entry == stats.end() || !entry->is_object())
		{
			return;
		}
		result.armModel = jsonString(*entry, "sensorModel");
		result.armMountModel = result.armModel.empty() ? std::string() : jsonString(*entry, "mountModel");
	};
	turretModels("stats/ecm.json", jsonString(*structure, "ecmID"));
	turretModels("stats/sensor.json", jsonString(*structure, "sensorID"));
	const std::string flash = jsonString(*bay, "flashModel");
	if (!flash.empty())
	{
		result.flashModel = flash;
	}
	auto placement = bay->find("placement");
	if (placement != bay->end() && placement->is_object())
	{
		result.screenX = std::clamp(jsonFloat(*placement, "screenX", result.screenX), -0.5f, 1.5f);
		result.depth = std::max(0.f, jsonFloat(*placement, "depth", result.depth));
	}
	auto arc = bay->find("arc");
	if (arc != bay->end() && arc->is_object())
	{
		auto colour = arc->find("colour");
		if (colour != arc->end() && colour->is_array() && colour->size() == 3)
		{
			for (size_t i = 0; i < 3; ++i)
			{
				if ((*colour)[i].is_number())
				{
					result.arcColour[i] = std::clamp((*colour)[i].get<float>(), 0.f, 4.f);
				}
			}
		}
		result.arcIntensity = std::max(0.f, jsonFloat(*arc, "intensity", result.arcIntensity));
		result.arcRadius = std::max(10.f, jsonFloat(*arc, "radius", result.arcRadius));
	}
	result.repairSeconds = std::max(5.f, jsonFloat(*bay, "repairSeconds", result.repairSeconds));
	result.recentDesigns = jsonString(*bay, "patients") != "random";
	result.enabled = true;
	return result;
}

static CatalogRearmPad parseRearmPad(const nlohmann::json& vignettes)
{
	auto pad = vignettes.find("rearmPad");
	if (pad == vignettes.end() || !pad->is_object() || !pad->value("enabled", true))
	{
		return CatalogRearmPad();
	}
	CatalogRearmPad result;
	result.structureId = jsonString(*pad, "structure");
	nlohmann::json structures;
	if (result.structureId.empty() || !loadJsonFile("stats/structure.json", structures))
	{
		return CatalogRearmPad();
	}
	auto structure = structures.find(result.structureId);
	if (structure == structures.end() || !structure->is_object())
	{
		debug(LOG_INFO, "Design Bay: no structure %s for the Rearming Pad", result.structureId.c_str());
		return CatalogRearmPad();
	}
	auto models = structure->find("structureModel");
	if (models != structure->end() && models->is_array() && !models->empty() && models->front().is_string())
	{
		result.padModel = models->front().get<std::string>();
	}
	else
	{
		result.padModel = jsonString(*structure, "structureModel");
	}
	result.baseModel = jsonString(*structure, "baseModel");
	if (result.padModel.empty())
	{
		return CatalogRearmPad();
	}
	auto placement = pad->find("placement");
	if (placement != pad->end() && placement->is_object())
	{
		result.screenX = std::clamp(jsonFloat(*placement, "screenX", result.screenX), -0.5f, 1.5f);
		result.depth = std::max(0.f, jsonFloat(*placement, "depth", result.depth));
	}
	result.recentDesigns = jsonString(*pad, "visitors") != "random";
	auto wait = pad->find("wait");
	if (wait != pad->end() && wait->is_array() && wait->size() == 2 && (*wait)[0].is_number() && (*wait)[1].is_number())
	{
		result.waitMin = std::max(0.f, (*wait)[0].get<float>());
		result.waitMax = std::max(result.waitMin, (*wait)[1].get<float>());
	}
	result.enabled = true;
	return result;
}

/// The studio's look: the lighting rig and the grade
static void parseStudio(const nlohmann::json& studio, StudioLook& look)
{
	StudioRig& r = look.rig;
	if (studio.contains("rig") && studio["rig"].is_object())
	{
		const auto& rig = studio["rig"];
		if (rig.contains("key") && rig["key"].is_object())
		{
			const auto& key = rig["key"];
			const glm::vec3 dir = jsonVec3(key, "dir", glm::vec3(0.f));
			if (glm::length(dir) > 1e-3f)
			{
				r.keyDir = glm::normalize(dir);
			}
			r.keyColor = jsonVec3(key, "colour", r.keyColor);
			r.wrap = jsonFloat(key, "wrap", r.wrap);
			r.keyAngularRadius = jsonFloat(key, "softness", r.keyAngularRadius);
			if (key.contains("cookie") && key["cookie"].is_object())
			{
				const auto& cookie = key["cookie"];
				const std::string pattern = jsonString(cookie, "pattern");
				r.cookie = (pattern == "slats") ? 1 : (pattern == "grid") ? 2 : 0;
				r.cookieStripes = jsonFloat(cookie, "stripes", r.cookieStripes);
				r.cookieSoftness = std::clamp(jsonFloat(cookie, "softness", r.cookieSoftness), 0.f, 1.f);
				r.cookieDepth = std::clamp(jsonFloat(cookie, "depth", r.cookieDepth), 0.f, 1.f);
			}
		}
		if (rig.contains("fill") && rig["fill"].is_object())
		{
			const auto& fill = rig["fill"];
			const glm::vec3 dir = jsonVec3(fill, "dir", glm::vec3(0.f));
			if (glm::length(dir) > 1e-3f)
			{
				r.fillDir = glm::normalize(dir);
			}
			r.fillColor = jsonVec3(fill, "colour", r.fillColor);
		}
		if (rig.contains("rim") && rig["rim"].is_object())
		{
			r.rimColor = jsonVec3(rig["rim"], "colour", r.rimColor);
			r.rimPower = jsonFloat(rig["rim"], "power", r.rimPower);
		}
		if (rig.contains("ambient") && rig["ambient"].is_object())
		{
			r.skyAmbient = jsonVec3(rig["ambient"], "sky", r.skyAmbient);
			r.groundAmbient = jsonVec3(rig["ambient"], "ground", r.groundAmbient);
		}
		r.environment = jsonFloat(rig, "environment", r.environment);
		if (rig.contains("holo") && rig["holo"].is_object())
		{
			r.holoColor = jsonVec3(rig["holo"], "colour", r.holoColor);
			r.scanlineFrequency = jsonFloat(rig["holo"], "scanlines", r.scanlineFrequency);
		}
		if (rig.contains("beam") && rig["beam"].is_object())
		{
			r.beamColor = jsonVec3(rig["beam"], "colour", r.beamColor);
			r.beamDensity = jsonFloat(rig["beam"], "density", r.beamDensity);
			if (rig["beam"].contains("haze") && rig["beam"]["haze"].is_object())
			{
				const auto& haze = rig["beam"]["haze"];
				r.hazeNoise = std::clamp(jsonFloat(haze, "noise", r.hazeNoise), 0.f, 1.f);
				r.hazeScale = jsonFloat(haze, "scale", r.hazeScale);
				r.hazeDrift = jsonFloat(haze, "drift", r.hazeDrift);
			}
		}
		if (rig.contains("material") && rig["material"].is_object())
		{
			const auto& m = rig["material"];
			r.microDetail = jsonFloat(m, "microDetail", r.microDetail);
			r.bumpHeight = jsonFloat(m, "bumpHeight", r.bumpHeight);
			r.aoStrength = jsonFloat(m, "ao", r.aoStrength);
		}
		r.floorReflectivity = jsonFloat(rig, "floorReflectivity", r.floorReflectivity);
	}
	if (studio.contains("grade") && studio["grade"].is_object())
	{
		const auto& g = studio["grade"];
		StudioGrade& grade = look.grade;
		grade.contrast = jsonFloat(g, "contrast", grade.contrast);
		grade.saturation = jsonFloat(g, "saturation", grade.saturation);
		grade.splitTone = jsonFloat(g, "splitTone", grade.splitTone);
		grade.exposure = jsonFloat(g, "exposure", grade.exposure);
		grade.vignette = jsonFloat(g, "vignette", grade.vignette);
		grade.grain = jsonFloat(g, "grain", grade.grain);
	}
}

bool Catalog::loadShowcase()
{
	nlohmann::json root;
	if (!loadJsonFile(kShowcaseFile, root))
	{
		return false;
	}

	auto readPool = [&root](const char* key, std::vector<std::string>& out) {
		auto pools = root.find("pools");
		if (pools == root.end() || !pools->is_object())
		{
			return;
		}
		auto pool = pools->find(key);
		if (pool == pools->end() || !pool->is_array())
		{
			return;
		}
		for (const auto& v : *pool)
		{
			if (v.is_string())
			{
				out.push_back(v.get<std::string>());
			}
		}
	};
	auto studio = root.find("studio");
	if (studio != root.end() && studio->is_object())
	{
		parseStudio(*studio, m_look);
	}

	readPool("body", m_poolBodies);
	readPool("propulsion", m_poolPropulsion);
	readPool("weapon", m_poolWeapons);
	readPool("systems", m_poolSystems);

	// Drop pool entries the stats don't know (ex. a mod that removes them)
	m_poolBodies.erase(std::remove_if(m_poolBodies.begin(), m_poolBodies.end(), [this](const std::string& id) {
		auto it = m_bodies.find(id);
		return it == m_bodies.end() || it->second.model.empty();
	}), m_poolBodies.end());
	m_poolPropulsion.erase(std::remove_if(m_poolPropulsion.begin(), m_poolPropulsion.end(), [this](const std::string& id) {
		return m_propulsion.find(id) == m_propulsion.end();
	}), m_poolPropulsion.end());
	m_poolWeapons.erase(std::remove_if(m_poolWeapons.begin(), m_poolWeapons.end(), [this](const std::string& id) {
		return !weaponUsable(id, false) || isSystem(id);
	}), m_poolWeapons.end());
	m_poolSystems.erase(std::remove_if(m_poolSystems.begin(), m_poolSystems.end(), [this](const std::string& id) {
		return !weaponUsable(id, false) || !isSystem(id);
	}), m_poolSystems.end());

	// VTOLs: their own pools, a lift propulsion that every pool body has a model for, and how often they come
	auto vtol = root.find("vtol");
	if (vtol != root.end() && vtol->is_object())
	{
		m_vtol.every = std::max(0, jsonInt(*vtol, "every", m_vtol.every));
		m_vtol.propulsion = jsonString(*vtol, "propulsion");
		m_vtol.conversion = std::clamp(jsonFloat(*vtol, "conversion", m_vtol.conversion), 0.f, 1.f);
		auto readList = [&vtol](const char* key, std::vector<std::string>& out) {
			auto list = vtol->find(key);
			if (list != vtol->end() && list->is_array())
			{
				for (const auto& v : *list)
				{
					if (v.is_string())
					{
						out.push_back(v.get<std::string>());
					}
				}
			}
		};
		readList("body", m_poolVtolBodies);
		readList("weapon", m_poolVtolWeapons);
	}
	auto lift = m_propulsion.find(m_vtol.propulsion);
	if (lift == m_propulsion.end() || lift->second.type != "Lift")
	{
		m_poolVtolBodies.clear();
		m_poolVtolWeapons.clear();
	}
	m_poolVtolBodies.erase(std::remove_if(m_poolVtolBodies.begin(), m_poolVtolBodies.end(), [this](const std::string& id) {
		auto it = m_bodies.find(id);
		if (it == m_bodies.end() || it->second.model.empty())
		{
			return true;
		}
		auto models = it->second.propulsionModels.find(m_vtol.propulsion);
		return models == it->second.propulsionModels.end() || models->second.left.empty();
	}), m_poolVtolBodies.end());
	m_poolVtolWeapons.erase(std::remove_if(m_poolVtolWeapons.begin(), m_poolVtolWeapons.end(), [this](const std::string& id) {
		return !weaponUsable(id, true);
	}), m_poolVtolWeapons.end());
	if (m_poolVtolBodies.empty() || m_poolVtolWeapons.empty())
	{
		m_poolVtolBodies.clear();
		m_poolVtolWeapons.clear();
	}

	auto featured = root.find("featured");
	if (featured != root.end() && featured->is_array())
	{
		for (const auto& f : *featured)
		{
			if (!f.is_object())
			{
				continue;
			}
			DesignSpec spec = parseDesign(f);
			if (valid(spec))
			{
				m_featured.push_back(spec);
			}
			else
			{
				debug(LOG_INFO, "Design Bay: skipping featured design %s / %s", spec.body.c_str(), spec.propulsion.c_str());
			}
		}
	}

	auto cues = root.find("cues");
	if (cues != root.end() && cues->is_object())
	{
		for (auto it = cues->begin(); it != cues->end(); ++it)
		{
			if (it.value().is_object())
			{
				DesignSpec spec = parseDesign(it.value());
				if (valid(spec))
				{
					m_cues[it.key()] = spec;
				}
			}
		}
	}

	auto sequence = root.find("sequence");
	if (sequence != root.end() && sequence->is_object())
	{
		m_swapsPerDesign = std::max(1, jsonInt(*sequence, "swapsPerDesign", m_swapsPerDesign));
		m_systemShare = std::clamp(jsonFloat(*sequence, "systemShare", m_systemShare), 0.f, 1.f);
	}

	auto timing = root.find("timing");
	if (timing != root.end() && timing->is_object())
	{
		m_timing.arrive = jsonFloat(*timing, "arrive", m_timing.arrive);
		m_timing.assemble = jsonFloat(*timing, "assemble", m_timing.assemble);
		m_timing.showcase = jsonFloat(*timing, "showcase", m_timing.showcase);
		m_timing.explode = jsonFloat(*timing, "explode", m_timing.explode);
		m_timing.explodedHold = jsonFloat(*timing, "explodedHold", m_timing.explodedHold);
		m_timing.swap = jsonFloat(*timing, "swap", m_timing.swap);
		m_timing.collapse = jsonFloat(*timing, "collapse", m_timing.collapse);
	}

	auto camera = root.find("camera");
	if (camera != root.end() && camera->is_object())
	{
		m_camera.fovY = std::clamp(jsonFloat(*camera, "fovY", m_camera.fovY), 10.f, 90.f);
		m_camera.elevation = std::clamp(jsonFloat(*camera, "elevationDeg", m_camera.elevation), -10.f, 60.f);
		m_camera.orbitDegPerSec = jsonFloat(*camera, "orbitDegPerSec", m_camera.orbitDegPerSec);
		m_camera.fill = std::clamp(jsonFloat(*camera, "fill", m_camera.fill), 0.2f, 1.f);
	}

	auto formation = root.find("formation");
	if (formation != root.end() && formation->is_object())
	{
		m_formation.elevation = std::clamp(jsonFloat(*formation, "elevationDeg", m_formation.elevation), 10.f, 70.f);
		m_formation.heading = jsonFloat(*formation, "headingDeg", m_formation.heading);
		m_formation.fill = std::clamp(jsonFloat(*formation, "fill", m_formation.fill), 0.2f, 2.f);
		m_formation.gap = std::clamp(jsonFloat(*formation, "gap", m_formation.gap), 0.f, 3.f);
		m_formation.seconds = std::clamp(jsonFloat(*formation, "seconds", m_formation.seconds), 0.2f, 5.f);
	}

	auto vignettes = root.find("vignettes");
	if (vignettes != root.end() && vignettes->is_object())
	{
		m_repairBay = parseRepairBay(*vignettes);
		m_rearmPad = parseRearmPad(*vignettes);
	}

	return true;
}


bool Catalog::load()
{
	m_loaded = false;
	m_bodies.clear();
	m_propulsion.clear();
	m_weapons.clear();
	m_poolBodies.clear();
	m_poolPropulsion.clear();
	m_poolWeapons.clear();
	m_poolSystems.clear();
	m_systemShare = 0.f;
	m_systemRng.seed(0x5e45u);
	m_poolVtolBodies.clear();
	m_poolVtolWeapons.clear();
	m_vtolTwin.clear();
	m_groundTwin.clear();
	m_vtol = CatalogVtol();
	m_fullDesigns = 0;
	m_featured.clear();
	m_cues.clear();
	m_nextFeatured = 0;
	m_repairBay = CatalogRepairBay();
	m_rearmPad = CatalogRearmPad();

	if (!loadStats())
	{
		return false;
	}
	loadShowcase(); // optional: without it, the pools fall back to below

	if (m_poolBodies.empty() || m_poolPropulsion.empty() || m_poolWeapons.empty())
	{
		// No (usable) showcase definition - fall back to a classic trio, if the stats have it
		static const char* defaultBodies[] = {"Body5REC", "Body11ABT", "Body9REC"};
		static const char* defaultProps[] = {"wheeled01", "HalfTrack", "tracked01", "hover01"};
		static const char* defaultWeapons[] = {"Rocket-LtA-T", "Cannon4AUTOMk1", "MG4ROTARYMk1"};
		for (auto id : defaultBodies) { if (m_bodies.count(id) && m_poolBodies.empty()) { m_poolBodies.push_back(id); } }
		for (auto id : defaultProps) { if (m_propulsion.count(id)) { m_poolPropulsion.push_back(id); } }
		for (auto id : defaultWeapons) { if (m_weapons.count(id)) { m_poolWeapons.push_back(id); } }
	}

	if (m_featured.empty() && !m_poolBodies.empty() && !m_poolPropulsion.empty() && !m_poolWeapons.empty())
	{
		DesignSpec spec;
		spec.body = m_poolBodies.front();
		spec.propulsion = m_poolPropulsion.front();
		spec.weapons.push_back(m_poolWeapons.front());
		if (valid(spec))
		{
			m_featured.push_back(spec);
		}
	}

	m_loaded = !m_featured.empty();
	if (!m_loaded)
	{
		debug(LOG_WARNING, "Design Bay: no design could be resolved from the stats");
	}
	return m_loaded;
}

bool Catalog::resolve(const DesignSpec& spec, ResolvedDesign& out) const
{
	auto body = m_bodies.find(spec.body);
	auto prop = m_propulsion.find(spec.propulsion);
	if (body == m_bodies.end() || prop == m_propulsion.end() || body->second.model.empty())
	{
		return false;
	}
	out = ResolvedDesign();
	out.spec = spec;
	out.bodyModel = body->second.model;
	out.bodyName = localized(body->second.name);
	out.propulsionName = localized(prop->second.name);
	out.propulsionType = prop->second.type;
	out.flying = (prop->second.type == "Lift");

	auto propModels = body->second.propulsionModels.find(spec.propulsion);
	if (propModels != body->second.propulsionModels.end() && !propModels->second.left.empty())
	{
		out.propulsionModelLeft = propModels->second.left;
		out.propulsionModelRight = propModels->second.right;
		if (out.flying)
		{
			out.exhaustModel = propModels->second.moving;
		}
	}
	else
	{
		out.propulsionModelLeft = prop->second.model;
	}
	if (out.propulsionModelLeft.empty())
	{
		return false;
	}

	const size_t slots = static_cast<size_t>(body->second.weaponSlots);
	for (size_t i = 0; i < spec.weapons.size() && i < slots; ++i)
	{
		auto weapon = m_weapons.find(spec.weapons[i]);
		if (weapon == m_weapons.end() || !weaponUsable(weapon->first, weapon->second.vtol))
		{
			return false;
		}
		ResolvedDesign::Turret turret;
		turret.id = weapon->first;
		turret.mountModel = weapon->second.mountModel;
		turret.weaponModel = weapon->second.model;
		turret.name = localized(weapon->second.name);
		turret.kind = weapon->second.kind;
		out.turrets.push_back(std::move(turret));
	}
	if (out.turrets.empty())
	{
		return false;
	}
	out.team = (spec.team >= 0) ? (spec.team % 16) : 0;
	return true;
}

bool Catalog::valid(const DesignSpec& spec) const
{
	ResolvedDesign resolved;
	if (!resolve(spec, resolved))
	{
		return false;
	}
	// A VTOL carries VTOL weapons only (and needs its body's lift model), a ground unit none.
	// A system turret is the design's only turret, and never on a VTOL.
	for (const auto& weapon : spec.weapons)
	{
		auto it = m_weapons.find(weapon);
		if (it == m_weapons.end() || it->second.vtol != resolved.flying)
		{
			return false;
		}
		if (it->second.kind != TurretKind::Weapon && (resolved.flying || spec.weapons.size() != 1))
		{
			return false;
		}
	}
	if (resolved.flying)
	{
		auto body = m_bodies.find(spec.body);
		auto models = body->second.propulsionModels.find(spec.propulsion);
		if (models == body->second.propulsionModels.end() || models->second.left.empty())
		{
			return false;
		}
	}
	return true;
}

bool Catalog::isVtol(const DesignSpec& spec) const
{
	auto prop = m_propulsion.find(spec.propulsion);
	return prop != m_propulsion.end() && prop->second.type == "Lift";
}

static const std::string& pickOther(const std::vector<std::string>& pool, const std::string& current, std::mt19937& rng)
{
	if (pool.size() <= 1)
	{
		return pool.front();
	}
	std::uniform_int_distribution<size_t> dist(0, pool.size() - 1);
	for (int attempt = 0; attempt < 8; ++attempt)
	{
		const std::string& candidate = pool[dist(rng)];
		if (candidate != current)
		{
			return candidate;
		}
	}
	return pool.front() != current ? pool.front() : pool.back();
}

static void fillWeaponSlots(DesignSpec& spec, size_t slots, const std::vector<std::string>& pool, std::mt19937& rng)
{
	while (spec.weapons.size() > slots)
	{
		spec.weapons.pop_back();
	}
	while (spec.weapons.size() < slots && !pool.empty())
	{
		spec.weapons.push_back(pickOther(pool, spec.weapons.empty() ? std::string() : spec.weapons.back(), rng));
	}
}

void Catalog::feature(const std::vector<DesignSpec>& designs)
{
	std::vector<DesignSpec> usable;
	for (const auto& spec : designs)
	{
		if (valid(spec))
		{
			usable.push_back(spec);
		}
		else
		{
			debug(LOG_INFO, "Design Bay: skipping featured design %s / %s", spec.body.c_str(), spec.propulsion.c_str());
		}
	}
	m_featured.insert(m_featured.begin() + static_cast<std::ptrdiff_t>(std::min(m_nextFeatured, m_featured.size())), usable.begin(), usable.end());
}

DesignSpec Catalog::nextFullDesign(std::mt19937& rng, const DesignSpec* current, bool& converted)
{
	converted = false;
	const size_t index = m_fullDesigns++;
	if (m_nextFeatured < m_featured.size())
	{
		return m_featured[m_nextFeatured++];
	}
	// Every Nth design flies
	const bool vtolTurn = m_vtol.every > 0 && !m_poolVtolBodies.empty() && ((index + 1) % static_cast<size_t>(m_vtol.every)) == 0;
	if (current != nullptr && vtolTurn != isVtol(*current) && m_vtol.conversion > 0.f)
	{
		// Sometimes the unit on show converts instead (if its weapons have twins)
		std::uniform_real_distribution<float> chance(0.f, 1.f);
		DesignSpec spec;
		if (chance(rng) < m_vtol.conversion && convert(*current, vtolTurn, rng, spec))
		{
			converted = true;
			return spec;
		}
	}
	return randomDesign(rng, vtolTurn);
}

DesignSpec Catalog::randomDesign(std::mt19937& rng, bool vtol) const
{
	const auto& bodies = vtol ? m_poolVtolBodies : m_poolBodies;
	const auto& weapons = vtol ? m_poolVtolWeapons : m_poolWeapons;
	for (int attempt = 0; attempt < 16 && !bodies.empty() && (vtol || !m_poolPropulsion.empty()); ++attempt)
	{
		DesignSpec spec;
		std::uniform_int_distribution<size_t> b(0, bodies.size() - 1);
		spec.body = bodies[b(rng)];
		if (vtol)
		{
			spec.propulsion = m_vtol.propulsion;
		}
		else
		{
			std::uniform_int_distribution<size_t> p(0, m_poolPropulsion.size() - 1);
			spec.propulsion = m_poolPropulsion[p(rng)];
		}
		auto body = m_bodies.find(spec.body);
		if (body == m_bodies.end())
		{
			continue;
		}
		std::uniform_real_distribution<float> share(0.f, 1.f);
		if (!vtol && !m_poolSystems.empty() && m_systemShare > 0.f && share(m_systemRng) < m_systemShare)
		{
			// A sensor, repair turret or commander instead of weapons
			spec.weapons = {pickOther(m_poolSystems, std::string(), m_systemRng)};
		}
		else
		{
			fillWeaponSlots(spec, static_cast<size_t>(body->second.weaponSlots), weapons, rng);
		}
		if (valid(spec))
		{
			return spec;
		}
	}
	return m_featured.front();
}

bool Catalog::convert(const DesignSpec& current, bool toVtol, std::mt19937& rng, DesignSpec& out) const
{
	if (isVtol(current) == toVtol || (toVtol && m_poolVtolBodies.empty()) || (!toVtol && m_poolPropulsion.empty()))
	{
		return false;
	}
	const auto& twins = toVtol ? m_vtolTwin : m_groundTwin;
	DesignSpec spec = current;
	for (auto& weapon : spec.weapons)
	{
		auto twin = twins.find(weapon);
		if (twin == twins.end())
		{
			return false;
		}
		weapon = twin->second;
	}
	spec.propulsion = toVtol ? m_vtol.propulsion : pickOther(m_poolPropulsion, std::string(), rng);
	if (!valid(spec))
	{
		return false;
	}
	out = spec;
	return true;
}

bool Catalog::swapOne(const DesignSpec& current, SwapKind kind, std::mt19937& rng, DesignSpec& out) const
{
	const bool vtol = isVtol(current);
	const auto& bodies = vtol ? m_poolVtolBodies : m_poolBodies;
	const auto& weapons = vtol ? m_poolVtolWeapons : m_poolWeapons;
	for (int attempt = 0; attempt < 8; ++attempt)
	{
		DesignSpec spec = current;
		switch (kind)
		{
		case SwapKind::Propulsion:
			// (a VTOL keeps its lift)
			if (vtol || m_poolPropulsion.size() < 2) { return false; }
			spec.propulsion = pickOther(m_poolPropulsion, current.propulsion, rng);
			break;
		case SwapKind::Body:
		{
			if (bodies.size() < 2) { return false; }
			spec.body = pickOther(bodies, current.body, rng);
			auto body = m_bodies.find(spec.body);
			if (body != m_bodies.end() && !(spec.weapons.size() == 1 && isSystem(spec.weapons[0])))
			{
				fillWeaponSlots(spec, static_cast<size_t>(body->second.weaponSlots), weapons, rng);
			}
			break;
		}
		case SwapKind::Weapon:
		{
			if (spec.weapons.empty()) { return false; }
			if (isSystem(current.weapons[0]))
			{
				// (a system design swaps to another system)
				if (m_poolSystems.size() < 2) { return false; }
				spec.weapons[0] = pickOther(m_poolSystems, current.weapons[0], rng);
				break;
			}
			if (weapons.size() < 2) { return false; }
			// Swap the first turret (a second turret keeps its weapon, so only one thing changes)
			spec.weapons[0] = pickOther(weapons, current.weapons[0], rng);
			break;
		}
		case SwapKind::Conversion:
			return false; // (see nextFullDesign)
		}
		if (spec != current && valid(spec))
		{
			out = spec;
			return true;
		}
	}
	return false;
}

SwapKind Catalog::pickSwapKind(std::mt19937& rng, SwapKind last, bool vtol) const
{
	if (vtol)
	{
		// (no propulsion swaps: alternate weapon and body, mostly weapons)
		std::uniform_int_distribution<int> dist(0, 2);
		const SwapKind kind = (dist(rng) == 0) ? SwapKind::Body : SwapKind::Weapon;
		return (kind == last && last == SwapKind::Body) ? SwapKind::Weapon : kind;
	}
	static constexpr std::array<SwapKind, 3> kinds = {SwapKind::Weapon, SwapKind::Propulsion, SwapKind::Body};
	std::uniform_int_distribution<size_t> dist(0, kinds.size() - 1);
	for (int attempt = 0; attempt < 4; ++attempt)
	{
		SwapKind kind = kinds[dist(rng)];
		if (kind != last)
		{
			return kind;
		}
	}
	return (last == SwapKind::Weapon) ? SwapKind::Propulsion : SwapKind::Weapon;
}

DesignSpec Catalog::randomDesign(std::mt19937& rng) const
{
	return randomDesign(rng, false);
}

bool Catalog::randomVtolDesign(std::mt19937& rng, DesignSpec& out) const
{
	if (m_poolVtolBodies.empty() || m_poolVtolWeapons.empty())
	{
		return false;
	}
	out = randomDesign(rng, true);
	return isVtol(out);
}

bool Catalog::designForCue(const std::string& cue, DesignSpec& out) const
{
	auto it = m_cues.find(cue);
	if (it == m_cues.end())
	{
		return false;
	}
	out = it->second;
	return true;
}

} // namespace menuscene
