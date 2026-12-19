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
/** @file menuscene_unit.cpp
 * A unit's rest-pose geometry (see menuscene_unit.h).
 */

#include "menuscene_unit.h"

#include "lib/ivis_opengl/ivisdef.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <algorithm>
#include <cmath>

namespace menuscene
{

static void growBounds(const iIMDShape* shape, const glm::mat4& matrix, glm::vec3& bmin, glm::vec3& bmax, bool& any)
{
	for (const iIMDShape* level = shape; level != nullptr; level = level->next.get())
	{
		for (int i = 0; i < 8; ++i)
		{
			const glm::vec3 corner(
				(i & 1) ? level->max.x : level->min.x,
				(i & 2) ? level->max.y : level->min.y,
				(i & 4) ? level->max.z : level->min.z);
			const glm::vec3 p = glm::vec3(matrix * glm::vec4(corner, 1.f));
			if (!any)
			{
				bmin = bmax = p;
				any = true;
			}
			else
			{
				bmin = glm::min(bmin, p);
				bmax = glm::max(bmax, p);
			}
		}
	}
}

/// How far a shape reaches from a vertical axis through `pivot`, in any yaw (its vertices)
static float horizontalReach(const iIMDShape* shape, const glm::mat4& matrix, const glm::vec2& pivot)
{
	float reach = 0.f;
	for (const iIMDShape* level = shape; level != nullptr; level = level->next.get())
	{
		for (const Vector3f& point : level->points)
		{
			const glm::vec3 p = glm::vec3(matrix * glm::vec4(point, 1.f));
			reach = std::max(reach, glm::length(glm::vec2(p.x, p.z) - pivot));
		}
	}
	return reach;
}

static glm::vec3 connectorPosition(const iIMDShape* shape, size_t index)
{
	if (shape == nullptr || index >= shape->connectors.size())
	{
		return glm::vec3(0.f);
	}
	// Connectors are stored in game axis order (x, y forward, z up) - see displayCompObj
	return glm::vec3(shape->connectors[index].xzy());
}

void turretMatrices(const Assembly::Turret& turret, const glm::vec3& bodyConnector, float yawDeg, float pitchDeg,
	glm::mat4& mountMatrix, glm::mat4& turretMatrix, bool inverted)
{
	mountMatrix = glm::translate(bodyConnector) * glm::rotate(glm::radians(-yawDeg), glm::vec3(0.f, 1.f, 0.f));
	if (inverted)
	{
		// Upside down under the body, as displayCompObj hangs VTOL weapons
		mountMatrix = mountMatrix * glm::rotate(glm::radians(180.f), glm::vec3(0.f, 0.f, 1.f));
	}
	const float pitch = turret.pitches ? pitchDeg : 0.f;
	turretMatrix = mountMatrix * glm::translate(turret.mountConnector) * glm::rotate(glm::radians(inverted ? -pitch : pitch), glm::vec3(1.f, 0.f, 0.f));
}

Assembly computeAssembly(const UnitParts& parts)
{
	Assembly result;
	if (parts.empty())
	{
		return result;
	}
	result.flying = parts.flying;

	glm::vec3 bmin(0.f), bmax(0.f);
	bool any = false;
	if (parts.body != nullptr)
	{
		growBounds(parts.body, glm::mat4(1.f), bmin, bmax, any);
		result.reach = std::max(result.reach, horizontalReach(parts.body, glm::mat4(1.f), glm::vec2(0.f)));
		result.bodyTop = static_cast<float>(parts.body->max.y);
	}

	for (const iIMDShape* prop : {parts.propulsionLeft, parts.propulsionRight})
	{
		if (prop != nullptr)
		{
			growBounds(prop, glm::mat4(1.f), bmin, bmax, any);
			result.reach = std::max(result.reach, horizontalReach(prop, glm::mat4(1.f), glm::vec2(0.f)));
			if (parts.body == nullptr)
			{
				result.bodyTop = std::max(result.bodyTop, static_cast<float>(prop->max.y));
			}
		}
	}

	// Turrets sit on the body's connectors: none without a body
	if (parts.body != nullptr)
	{
		for (size_t i = 0; i < parts.turrets.size(); ++i)
		{
			Assembly::Turret turret;
			turret.bodyConnector = connectorPosition(parts.body, parts.flying ? kVtolConnectorStart + i : i);
			if (isSystemTurret(parts.turrets[i].kind))
			{
				turret.pitches = false; // (and no mount connector: the system sits where the mount does)
			}
			else
			{
				turret.mountConnector = connectorPosition(parts.turrets[i].mount, 0);
			}
			glm::mat4 mountMatrix, turretMatrix;
			turretMatrices(turret, turret.bodyConnector, 0.f, 0.f, mountMatrix, turretMatrix, parts.flying);
			// (a turret turns around its connector: a long barrel can swing out sideways)
			const glm::vec2 pivot(turret.bodyConnector.x, turret.bodyConnector.z);
			if (parts.turrets[i].mount != nullptr)
			{
				growBounds(parts.turrets[i].mount, mountMatrix, bmin, bmax, any);
				result.reach = std::max(result.reach, glm::length(pivot) + horizontalReach(parts.turrets[i].mount, mountMatrix, pivot));
			}
			if (parts.turrets[i].turret != nullptr)
			{
				growBounds(parts.turrets[i].turret, turretMatrix, bmin, bmax, any);
				result.reach = std::max(result.reach, glm::length(pivot) + horizontalReach(parts.turrets[i].turret, turretMatrix, pivot));
			}
			result.turrets.push_back(turret);
		}
	}

	result.lowest = bmin.y;
	bmin.y = std::min(bmin.y, 0.f);
	result.boundsMin = bmin;
	result.boundsMax = bmax;
	result.center = 0.5f * (bmin + bmax);
	// Turrets turn, so measure the radius around the vertical axis rather than the box center
	const float horizontal = std::max({std::abs(bmin.x), std::abs(bmax.x), std::abs(bmin.z), std::abs(bmax.z)});
	const float vertical = 0.5f * (bmax.y - bmin.y);
	result.radius = std::max(8.f, std::sqrt(horizontal * horizontal + vertical * vertical));
	result.center.x = 0.f;
	result.center.z = 0.f;
	result.valid = true;
	return result;
}

std::vector<PartPose> poseUnit(const UnitParts& parts, const Assembly& assembly, float turretYawDeg, float turretPitchDeg)
{
	std::vector<PartPose> poses;
	poses.reserve(3 + 2 * parts.turrets.size());
	auto add = [&poses, &assembly](PartKind kind, int slot, const iIMDShape* shape, const glm::mat4& matrix, TurretKind turretKind) {
		if (shape == nullptr)
		{
			return;
		}
		PartPose pose;
		pose.kind = kind;
		pose.slot = slot;
		pose.turretKind = turretKind;
		pose.inverted = assembly.flying && (kind == PartKind::Mount || kind == PartKind::Turret);
		pose.shape = shape;
		pose.matrix = matrix;
		poses.push_back(pose);
	};
	add(PartKind::Propulsion, 0, parts.propulsionLeft, glm::mat4(1.f), TurretKind::Weapon);
	add(PartKind::Propulsion, 1, parts.propulsionRight, glm::mat4(1.f), TurretKind::Weapon);
	add(PartKind::Body, 0, parts.body, glm::mat4(1.f), TurretKind::Weapon);
	for (size_t i = 0; i < parts.turrets.size() && i < assembly.turrets.size(); ++i)
	{
		glm::mat4 mountMatrix, turretMatrix;
		const auto& turret = assembly.turrets[i];
		turretMatrices(turret, turret.bodyConnector, turretYawDeg, turretPitchDeg, mountMatrix, turretMatrix, assembly.flying);
		add(PartKind::Mount, static_cast<int>(i), parts.turrets[i].mount, mountMatrix, parts.turrets[i].kind);
		add(PartKind::Turret, static_cast<int>(i), parts.turrets[i].turret, turretMatrix, parts.turrets[i].kind);
	}
	return poses;
}

} // namespace menuscene
