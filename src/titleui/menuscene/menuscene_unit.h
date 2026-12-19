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
/** @file menuscene_unit.h
 * A unit as models: its parts (UnitParts, model pointers, any of which may be missing) and their rest-pose geometry
 * (Assembly) - the connector chain `displayCompObj` uses: body connector -> turret yaw -> mount -> mount connector
 * -> pitch -> turret.
 *
 * Where the models come from is up to the caller. The title screen resolves stat ids from the stats files and loads
 * the models itself (menuscene_assets.h).
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)

#include <glm/glm.hpp>

#include <vector>

struct iIMDShape;

namespace menuscene
{

/// What a part is
enum class PartKind : uint8_t
{
	Propulsion,
	Body,
	Mount,  ///< a turret's mount (its yaw)
	Turret, ///< what sits on the mount: a weapon, sensor, ...
};

/// What a turret is (for the labels, as a design screen shows every kind)
enum class TurretKind : uint8_t
{
	Weapon,
	Sensor,
	ECM,
	Construct,
	Repair,
	Brain, ///< a commander's turret (drawn as its turret weapon)
};

/// Whether a turret is drawn as displayCompObj draws a system: on the mount's base, turning but not pitching
inline bool isSystemTurret(TurretKind kind)
{
	return kind == TurretKind::Sensor || kind == TurretKind::ECM || kind == TurretKind::Construct || kind == TurretKind::Repair;
}

/// A unit's models. Any of them may be missing: a design being edited, a body with no propulsion (it floats),
/// a mount with no turret. Turrets need the body (their places are its connectors).
/// A flying unit (a VTOL) carries its turrets upside down under the body, on the body's VTOL hardpoints.
struct UnitParts
{
	struct Turret
	{
		const iIMDShape* mount = nullptr;
		const iIMDShape* turret = nullptr;
		TurretKind kind = TurretKind::Weapon;
	};

	const iIMDShape* body = nullptr;
	const iIMDShape* propulsionLeft = nullptr;  ///< (or the one combined model)
	const iIMDShape* propulsionRight = nullptr; ///< (older data only)
	const iIMDShape* exhaust = nullptr;         ///< (a VTOL) its engines' exhaust: additive, texture animated
	std::vector<Turret> turrets;
	bool flying = false;

	bool empty() const { return body == nullptr && propulsionLeft == nullptr && propulsionRight == nullptr; }
};

/// Rest-pose geometry of an assembled unit (all in model space, y up, floor at y = 0)
struct Assembly
{
	struct Turret
	{
		glm::vec3 bodyConnector = glm::vec3(0.f); ///< where the mount sits on the body
		glm::vec3 mountConnector = glm::vec3(0.f); ///< where the turret sits on the mount
		bool pitches = true; ///< (a system turret - sensor, ECM, constructor, repair - sits on the mount's base and only turns)
	};
	std::vector<Turret> turrets; ///< one per UnitParts turret (none without a body)
	bool flying = false;         ///< turrets hang inverted from the VTOL hardpoints
	float lowest = 0.f;          ///< the lowest point (below 0: what hangs under a VTOL)
	glm::vec3 boundsMin = glm::vec3(0.f);
	glm::vec3 boundsMax = glm::vec3(0.f);
	glm::vec3 center = glm::vec3(0.f);
	float radius = 1.f;
	float reach = 1.f;   ///< how far it reaches from the vertical axis, turning on the turntable and turning its turrets
	float bodyTop = 0.f; ///< the top of the body (or of the propulsion without one)
	bool valid = false;  ///< false: no parts at all
};

Assembly computeAssembly(const UnitParts& parts);

/// The body connector a VTOL's first turret uses (the ones before it are the ground turrets'), as displayCompObj
constexpr size_t kVtolConnectorStart = 5;

/// The mount and turret matrices of a turret, in model space. `inverted`: hung upside down under a VTOL (it pitches
/// down rather than up)
void turretMatrices(const Assembly::Turret& turret, const glm::vec3& bodyConnector, float yawDeg, float pitchDeg,
	glm::mat4& mountMatrix, glm::mat4& turretMatrix, bool inverted = false);

/// One part placed in model space
struct PartPose
{
	PartKind kind = PartKind::Body;
	int slot = 0; ///< propulsion: 0 = left / combined, 1 = right, mount / turret: the turret index
	TurretKind turretKind = TurretKind::Weapon;
	bool inverted = false; ///< (a VTOL's mount or turret)
	const iIMDShape* shape = nullptr;
	glm::mat4 matrix = glm::mat4(1.f);
};

/// Every part of an assembled unit, with all its turrets at the same yaw and pitch
std::vector<PartPose> poseUnit(const UnitParts& parts, const Assembly& assembly, float turretYawDeg, float turretPitchDeg);

} // namespace menuscene
