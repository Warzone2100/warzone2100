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
/** @file menuscene_catalog.h
 * Stats-free component catalog for the Design Bay.
 *
 * Reads only the model names (and display names) from body.json / propulsion.json / weapons.json, and the system
 * turrets' (sensor.json, repair.json, brain.json), plus the showcase definition (menuscene/menuscene.json), without
 * touching the stats system.
 */

#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "menuscene_studio.h"
#include "menuscene_unit.h"

namespace menuscene
{

/// Which component a swap replaces
enum class SwapKind : uint8_t
{
	Propulsion,
	Body,
	Weapon,
	Conversion, ///< a ground unit becomes a VTOL (or back): propulsion and weapons change together
};

/// A design by stat ids
struct DesignSpec
{
	std::string body;
	std::string propulsion;
	std::vector<std::string> weapons; ///< the turrets: weapons, or one system turret (a sensor, repair turret or commander)
	int team = -1; ///< palette color index (0-15), or -1 for the rotating default

	bool operator==(const DesignSpec& o) const
	{
		return body == o.body && propulsion == o.propulsion && weapons == o.weapons;
	}
	bool operator!=(const DesignSpec& o) const { return !(*this == o); }
};

/// A design resolved to model file names (and localized names)
struct ResolvedDesign
{
	struct Turret
	{
		std::string mountModel;
		std::string weaponModel;
		std::string name; // localized
		std::string id;
		TurretKind kind = TurretKind::Weapon;
	};

	DesignSpec spec;
	std::string bodyModel;
	std::string propulsionModelLeft;
	std::string propulsionModelRight; // (older data only - new data has one combined model)
	std::string bodyName;       // localized
	std::string propulsionName; // localized
	std::string propulsionType; // "Tracked", "Hover", "Lift", ...
	std::string exhaustModel;   // (a VTOL) its engines' exhaust: an additive, texture-animated model
	bool flying = false;        // a VTOL
	std::vector<Turret> turrets;
	int team = 0;

	/// Every model file this design needs
	std::vector<std::string> allModels() const;
};

struct CatalogTiming
{
	float arrive = 2.0f;
	float assemble = 3.0f;
	float showcase = 6.0f;
	float explode = 1.6f;
	float explodedHold = 1.2f;
	float swap = 1.4f;
	float collapse = 1.0f;
};

struct CatalogCamera
{
	float fovY = 32.f;           ///< degrees
	float elevation = 12.f;      ///< degrees above the horizon
	float orbitDegPerSec = 9.f;  ///< turntable speed
	float fill = 0.6f;           ///< fraction of the scene rect height the tank's bounding sphere fills (regular motion)
};

/// The studio's look (the `studio` block of menuscene.json): the lighting rig and the grade, which occasions modify
struct StudioLook
{
	StudioRig rig;
	StudioGrade grade;
};

/// The formation view (menuscene_formation.h)
struct CatalogFormation
{
	float elevation = 45.f;  ///< degrees above the horizon (the game's camera looks down 40 when a match starts)
	float heading = 25.f;    ///< degrees: which way the units face (on the turntable's scale: 0 faces the camera)
	float fill = 0.9f;       ///< how much of the scene rect (of its half extents) the units fill
	float gap = 0.4f;        ///< between neighbors' footprints, in the largest unit's radii
	float seconds = 1.6f;    ///< the camera's move into the view (and back)
};

/// The Repair Bay vignette (a repair facility working on a damaged unit behind the tank)
struct CatalogRepairBay
{
	bool enabled = false;
	std::string structureId;   ///< structure.json id (for the models)
	std::string pylonModel;    ///< the facility (structureModel)
	std::string padModel;      ///< its base plate (baseModel)
	std::string armModel;      ///< its repair arm: the structure's ECM (or sensor) turret, on the pylon's connector
	std::string armMountModel; ///< (the turret's mount, if it has one)
	std::string flashModel = "fxft.pie"; ///< the repair flash (the game's MI_FLAME)
	float screenX = 0.82f;     ///< where across the scene rect it sits (0 = left edge, 1 = right edge)
	float depth = 520.f;       ///< world units behind the tank
	float arcColour[3] = {0.72f, 0.84f, 1.0f};
	float arcIntensity = 2.6f;
	float arcRadius = 420.f;   ///< world units (reaches the tank: a cool kicker light from behind)
	float repairSeconds = 40.f; ///< seconds of arc time to repair a patient fully
	bool recentDesigns = true; ///< patients are designs the tank showed (else random)
};

/// The Rearming Pad vignette: a VTOL rearming pad behind the tank, where VTOLs land, rearm and take off
struct CatalogRearmPad
{
	bool enabled = false;
	std::string structureId;  ///< structure.json id (for the models)
	std::string padModel;     ///< the pad (structureModel)
	std::string baseModel;    ///< its base plate (baseModel)
	float screenX = 0.2f;     ///< where across the scene rect it sits (0 = left edge, 1 = right edge)
	float depth = 700.f;      ///< world units behind the tank
	bool recentDesigns = true; ///< visitors are VTOLs the tank showed (else random)
	float waitMin = 30.f;      ///< seconds between visitors (random in this range, the first comes sooner)
	float waitMax = 55.f;
};

/// VTOLs in the sequence
struct CatalogVtol
{
	int every = 5;              ///< every Nth whole design is a VTOL (0 = never)
	std::string propulsion;     ///< the lift propulsion's id
	float conversion = 0.5f;    ///< chance that a ground unit converts into the VTOL (or back) instead of a whole new design
};

class Catalog
{
public:
	/// Parses the stats files and the showcase definition. Returns false if no design can be resolved.
	bool load();
	bool loaded() const { return m_loaded; }

	bool resolve(const DesignSpec& spec, ResolvedDesign& out) const;
	bool valid(const DesignSpec& spec) const;

	/// The next whole design: featured designs first (in order), then random ones, every Nth a VTOL. Given the
	/// current design, it may instead convert it (a ground unit into its VTOL twin, or back). Then `converted` is set
	/// and the result differs from `current` in its propulsion and weapons only.
	DesignSpec nextFullDesign(std::mt19937& rng, const DesignSpec* current, bool& converted);
	/// The current design with one component of the given kind replaced (or false if none can be)
	bool swapOne(const DesignSpec& current, SwapKind kind, std::mt19937& rng, DesignSpec& out) const;
	/// Picks which component to swap next (avoids repeating the last kind, and a VTOL never swaps its propulsion)
	SwapKind pickSwapKind(std::mt19937& rng, SwapKind last, bool vtol) const;
	/// Whether a design flies (its propulsion is a lift type)
	bool isVtol(const DesignSpec& spec) const;

	const CatalogTiming& timing() const { return m_timing; }
	const CatalogCamera& camera() const { return m_camera; }
	const StudioLook& look() const { return m_look; }
	const CatalogFormation& formation() const { return m_formation; }
	int swapsPerDesign() const { return m_swapsPerDesign; }

	/// Picks a design for a cue (menu-reactive scene), or false
	bool designForCue(const std::string& cue, DesignSpec& out) const;
	/// Shows these designs next (an occasion's), before the rest of the featured ones
	void feature(const std::vector<DesignSpec>& designs);
	/// A random valid design from the pools (doesn't advance the featured sequence)
	DesignSpec randomDesign(std::mt19937& rng) const;
	/// A random valid VTOL from the VTOL pools (false: VTOLs are off)
	bool randomVtolDesign(std::mt19937& rng, DesignSpec& out) const;

	const CatalogRepairBay& repairBay() const { return m_repairBay; }
	const CatalogRearmPad& rearmPad() const { return m_rearmPad; }

private:
	struct BodyInfo
	{
		std::string id;
		std::string name;
		std::string model;
		std::string size;
		int weaponSlots = 1;
		struct PropModels { std::string left, right, still, moving; };
		std::map<std::string, PropModels> propulsionModels;
	};
	struct PropulsionInfo
	{
		std::string id;
		std::string name;
		std::string model;
		std::string type;
	};
	/// A turret: a weapon, or a system (sensor, repair turret, commander)
	struct WeaponInfo
	{
		std::string id;
		std::string name;
		std::string model;
		std::string mountModel;
		bool vtol = false; ///< a VTOL weapon (numAttackRuns > 0, bomb bays have only a mount model)
		TurretKind kind = TurretKind::Weapon;
	};

	bool loadStats();
	void loadSystems();
	bool weaponUsable(const std::string& id, bool vtol) const;
	bool isSystem(const std::string& id) const;
	DesignSpec randomDesign(std::mt19937& rng, bool vtol) const;
	bool convert(const DesignSpec& current, bool toVtol, std::mt19937& rng, DesignSpec& out) const;
	bool loadShowcase();

	std::map<std::string, BodyInfo> m_bodies;
	std::map<std::string, PropulsionInfo> m_propulsion;
	std::map<std::string, WeaponInfo> m_weapons;

	std::vector<std::string> m_poolBodies;
	std::vector<std::string> m_poolPropulsion;
	std::vector<std::string> m_poolWeapons;
	std::vector<std::string> m_poolSystems; ///< system turrets (ground units only, one per design)
	float m_systemShare = 0.f;              ///< the share of random ground designs carrying a system turret
	/// Whether a random design carries a system (drawn from a stream of its own, so the scene's sequence of weapon
	/// designs, patients and visitors is unaffected until one does)
	mutable std::mt19937 m_systemRng { 0x5e45u };
	std::vector<std::string> m_poolVtolBodies;
	std::vector<std::string> m_poolVtolWeapons;
	std::map<std::string, std::string> m_vtolTwin;   ///< ground weapon -> its VTOL version
	std::map<std::string, std::string> m_groundTwin; ///< VTOL weapon -> its ground version
	CatalogVtol m_vtol;
	size_t m_fullDesigns = 0;
	std::vector<DesignSpec> m_featured;
	std::map<std::string, DesignSpec> m_cues;
	size_t m_nextFeatured = 0;
	int m_swapsPerDesign = 3;

	CatalogTiming m_timing;
	CatalogCamera m_camera;
	StudioLook m_look;
	CatalogFormation m_formation;
	CatalogRepairBay m_repairBay;
	CatalogRearmPad m_rearmPad;
	bool m_loaded = false;
};

} // namespace menuscene
