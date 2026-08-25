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
/** @file menuscene_formation.cpp
 * The formation view (see menuscene_formation.h).
 */

#include "menuscene_json.h"
#include "menuscene_formation.h"
#include "menuscene_internal.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_pipelines.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace menuscene
{

/// Minimal motion: the image fades out, the view cuts, and it fades back in
static constexpr double FADE_OUT_SECONDS = 0.25;
static constexpr double FADE_IN_SECONDS = 0.35;
/// How quickly the camera's distance follows the formation's size
static constexpr float CAMERA_SMOOTHING = 0.6f;
/// As the view begins, the other units wait this long (the first unit moves out of their way)
static constexpr double OTHERS_DELAY = 0.45;
/// How quickly units glide to new places (and the framing follows them)
static constexpr float PLACE_SMOOTHING = 0.45f;

static FormationState& state()
{
	return scene().formation;
}

/// Critically damped follow (no overshoot)
static float smoothDamp(float current, float target, float& velocity, float smoothTime, float dt)
{
	const float omega = 2.f / std::max(smoothTime, 1e-3f);
	const float x = omega * dt;
	const float decay = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
	const float change = current - target;
	const float temp = (velocity + omega * change) * dt;
	velocity = (velocity - omega * temp) * decay;
	return target + (change + temp) * decay;
}

static UnitRig* rigOf(FormationSlot& slot, size_t index)
{
	return (index == 0) ? &scene().rig : slot.rig.get();
}

/// A unit's own color when the description gives none
/// (the first keeps the scene's, the others spread over the palette)
static int autoTeam(size_t index)
{
	return (scene().teamColour + 3 * static_cast<int>(index)) % 16;
}

/// The shape of the formation for `count` units, in its own frame (x across it, to the right as the camera sees it,
/// y towards its front, the camera), neighbors about 1 apart, centered: one, a pair, a wedge (the first at its point),
/// a diamond, an arrowhead.
/// (Only its directions between neighbors are used, as solvePlaces spaces them by their sizes.)
static std::vector<glm::vec2> arrangement(size_t count)
{
	std::vector<glm::vec2> places;
	switch (count)
	{
	case 0: break;
	case 1: places = {{0.f, 0.f}}; break;
	// (a pair in echelon, the second to the left and behind, as in the others: no unit crosses another's path as the
	// count changes)
	case 2: places = {{0.5f, 0.22f}, {-0.5f, -0.22f}}; break;
	case 3: places = {{0.f, 0.55f}, {-0.75f, -0.35f}, {0.75f, -0.35f}}; break;
	case 4: places = {{0.f, 0.75f}, {-0.78f, 0.f}, {0.78f, 0.f}, {0.f, -0.75f}}; break;
	default: places = {{0.f, 0.9f}, {-0.78f, 0.15f}, {0.78f, 0.15f}, {-1.5f, -0.62f}, {1.5f, -0.62f}}; break;
	}
	glm::vec2 centroid(0.f);
	for (const auto& p : places)
	{
		centroid += p;
	}
	if (!places.empty())
	{
		centroid /= static_cast<float>(places.size());
	}
	for (auto& p : places)
	{
		p -= centroid;
	}
	return places;
}

/// Which units each unit of an arrangement is placed from (its neighbors ahead of it): a tree from the first, but for
/// the diamond's last, between two (placed between their two placings)
static std::vector<std::vector<size_t>> arrangementLinks(size_t count)
{
	switch (count)
	{
	case 0: return {};
	case 1: return {{}};
	case 2: return {{}, {0}};
	case 3: return {{}, {0}, {0}};
	case 4: return {{}, {0}, {0}, {1, 2}};
	default: return {{}, {0}, {0}, {1}, {2}};
	}
}

/// A unit's footprint on the floor: its assembled bounds (model space x and z, turrets at rest)
struct Footprint2D
{
	glm::vec2 min = glm::vec2(-1.f);
	glm::vec2 max = glm::vec2(1.f);

	/// How far it reaches from its axis in a direction on the floor (world x, z), turned by `headingDeg` as the rig turns
	/// it: the support of its box
	float reach(const glm::vec2& dir, float headingDeg) const
	{
		const glm::vec3 local = glm::vec3(glm::rotate(glm::radians(-headingDeg), glm::vec3(0.f, 1.f, 0.f)) * glm::vec4(dir.x, 0.f, dir.y, 0.f));
		return ((local.x > 0.f) ? max.x : min.x) * local.x + ((local.z > 0.f) ? max.y : min.y) * local.z;
	}
};

/// Where each unit of an arrangement stands so the gaps between neighbors' footprints are all `gap`.
/// Each is placed from its neighbor(s) ahead of it along the arrangement's direction between them, at the distance
/// their footprints reach towards each other plus the gap. Then all are centered.
static std::vector<glm::vec3> solvePlaces(const std::vector<Footprint2D>& footprints, float headingDeg, float gap)
{
	const size_t count = footprints.size();
	const std::vector<glm::vec2> shape = arrangement(count);
	const auto links = arrangementLinks(count);
	// (the arrangement's x is to the right as the camera sees it: world -x)
	auto world = [&shape](size_t k) { return glm::vec2(-shape[k].x, shape[k].y); };
	std::vector<glm::vec2> places(count, glm::vec2(0.f));
	for (size_t k = 1; k < count; ++k)
	{
		glm::vec2 sum(0.f);
		for (size_t from : links[k])
		{
			const glm::vec2 dir = glm::normalize(world(k) - world(from));
			const float distance = footprints[from].reach(dir, headingDeg) + footprints[k].reach(-dir, headingDeg) + gap;
			sum += places[from] + dir * distance;
		}
		places[k] = sum / static_cast<float>(std::max<size_t>(links[k].size(), 1));
	}
	glm::vec2 centroid(0.f);
	for (const auto& p : places)
	{
		centroid += p;
	}
	centroid /= static_cast<float>(std::max<size_t>(count, 1));
	std::vector<glm::vec3> out;
	for (const auto& p : places)
	{
		out.push_back(glm::vec3(p.x - centroid.x, 0.f, p.y - centroid.y));
	}
	return out;
}

static UnitRig::Settings slotRigSettings()
{
	// As the scene's unit (minimal motion, the occasions' sparks and flash), but never its golden finish
	UnitRig::Settings settings = scene().rig.settings();
	settings.tint = glm::vec4(0.f);
	return settings;
}

static UnitRig& ensureRig(FormationSlot& slot, double now)
{
	FormationState& f = state();
	if (!slot.rig)
	{
		slot.rig = std::make_unique<UnitRig>();
		slot.rig->setRandom(&f.rng);
		slot.rig->setSettings(slotRigSettings());
		// (facing the formation's way, held there: a VTOL stays landed)
		slot.rig->faceHeading(scene().catalog.formation().heading, now, 0.0);
		slot.rig->setArrivalStyle(ArrivalStyle::Fabricate);
		slot.placed = false;
	}
	return *slot.rig;
}

static void departSlot(FormationSlot& slot, size_t index, double now)
{
	FormationState& f = state();
	if (index == 0)
	{
		if (scene().rig.hasUnit())
		{
			scene().rig.departAll(now, true);
		}
		formationHeroCleared();
	}
	else if (slot.rig)
	{
		slot.rig->departAll(now, true);
		f.departing.push_back({std::move(slot.rig), slot.team});
	}
	slot.hasShown = false;
	slot.waiting = false;
}

/// The slot's models are loaded: it shows its design now (built in place: a new unit, or the parts that changed)
static void applySlot(FormationSlot& slot, size_t index, double now)
{
	Scene& s = scene();
	UnitRig& rig = (index == 0) ? s.rig : ensureRig(slot, now);
	const UnitParts parts = unitParts(slot.wanted, s.assets);
	rig.setArrivalStyle(ArrivalStyle::Fabricate);
	if (rig.hasUnit() && slot.hasShown)
	{
		// (a new body: its propulsion model is the body's, so it changes in place under it, as does a conversion)
		const bool morph = slot.shown.body != slot.wanted.spec.body || s.catalog.isVtol(slot.shown) != slot.wanted.flying;
		rig.swapTo(parts, now, morph);
	}
	else
	{
		rig.assemble(parts, now);
	}
	slot.shown = slot.wanted.spec;
	slot.hasShown = true;
	slot.waiting = false;
	if (index == 0)
	{
		formationHeroShows(slot.wanted, now);
	}
}

static void syncSlot(FormationSlot& slot, size_t index, const MenuSceneFormation::Unit& unit, double now)
{
	Scene& s = scene();
	FormationState& f = state();
	DesignSpec spec;
	spec.body = unit.body;
	spec.propulsion = unit.propulsion;
	spec.weapons = unit.weapons;
	spec.team = unit.teamColour;
	slot.team = (unit.teamColour >= 0) ? unit.teamColour % 16 : autoTeam(index);
	if (index == 0)
	{
		s.teamColour = slot.team;
	}
	if (slot.spec != spec || (!slot.valid && !slot.tried))
	{
		slot.spec = spec;
		slot.tried = true;
		slot.valid = s.catalog.resolve(spec, slot.wanted);
		if (!slot.valid)
		{
			const std::string what = spec.body + " / " + spec.propulsion;
			if (std::find(f.loggedInvalid.begin(), f.loggedInvalid.end(), what) == f.loggedInvalid.end())
			{
				f.loggedInvalid.push_back(what);
				debug(LOG_WARNING, "Design Bay: a formation's unit (%s) can't be shown: left out", what.c_str());
			}
			if (slot.hasShown || slot.waiting)
			{
				departSlot(slot, index, now);
			}
			return;
		}
		slot.wanted.team = slot.team;
		if (slot.hasShown && slot.shown == spec)
		{
			slot.waiting = false;
		}
		else
		{
			slot.waiting = true;
			s.assets.request(slot.wanted);
		}
	}
	// (the others wait a moment as the view begins: the first unit moves out of their way)
	if (slot.valid && slot.waiting && s.assets.ready(slot.wanted) && (index == 0 || now >= f.othersFrom))
	{
		applySlot(slot, index, now);
	}
}

static void syncSlots(double now)
{
	Scene& s = scene();
	FormationState& f = state();
	const auto& units = f.wanted.units;
	const size_t count = std::min(units.size(), MENU_SCENE_FORMATION_MAX);
	if (f.slots.empty())
	{
		// The scene's unit is the first: as it is now (it changes if the first unit differs)
		FormationSlot first;
		const auto& parts = s.rig.parts();
		if (s.hasDesign && std::any_of(parts.begin(), parts.end(), [](const PartInstance& p) { return !p.leaving; }))
		{
			first.shown = s.design.spec;
			first.hasShown = true;
		}
		first.position = s.rig.position();
		first.placed = true;
		f.slots.push_back(std::move(first));
	}
	while (f.slots.size() > std::max<size_t>(count, 1))
	{
		departSlot(f.slots.back(), f.slots.size() - 1, now);
		f.slots.pop_back();
	}
	if (count == 0 && !f.slots.empty())
	{
		// (none: an empty pad - the scene's unit dissolves too)
		if (f.slots[0].hasShown || f.slots[0].waiting)
		{
			departSlot(f.slots[0], 0, now);
		}
		f.slots[0].valid = false;
		f.slots[0].spec = DesignSpec();
		return;
	}
	f.slots.resize(count);
	for (size_t i = 0; i < count; ++i)
	{
		syncSlot(f.slots[i], i, units[i], now);
	}
	// The highlight
	const int highlight = (f.wanted.highlight >= 0 && static_cast<size_t>(f.wanted.highlight) < count && f.slots[f.wanted.highlight].valid)
		? f.wanted.highlight : -1;
	if (highlight != f.highlight)
	{
		if (highlight >= 0)
		{
			UnitRig* rig = rigOf(f.slots[highlight], static_cast<size_t>(highlight));
			if (rig != nullptr && rig->hasUnit())
			{
				rig->flashSeated(now, 0.55f, 0.6);
			}
			f.highlightAmount.retarget(1.f, now, 0.4, Ease::InOut);
		}
		else
		{
			f.highlightAmount.retarget(0.f, now, 0.4, Ease::InOut);
		}
		f.highlight = highlight;
	}
}

/// The units' places (they glide to new ones) and the formation's size, for the camera and the frame
static void placeUnits(double now, float dt)
{
	Scene& s = scene();
	FormationState& f = state();
	const CatalogFormation& cfg = s.catalog.formation();

	std::vector<size_t> shown;
	float largest = 0.f;
	float centerY = 0.f;
	for (size_t i = 0; i < f.slots.size(); ++i)
	{
		FormationSlot& slot = f.slots[i];
		if (!slot.valid)
		{
			continue;
		}
		shown.push_back(i);
		UnitRig* rig = rigOf(slot, i);
		if (rig != nullptr && rig->hasUnit())
		{
			largest = std::max(largest, rig->framedRadius());
			centerY = std::max(centerY, rig->framedCenterY());
		}
	}
	if (largest <= 0.f)
	{
		largest = std::max(f.unitRadius, 40.f);
		centerY = f.centerY;
	}
	const bool snap = s.minimalMotion;
	const bool hold = s.minimalMotion && f.cutAt >= 0.0;
	if (!hold)
	{
		f.unitRadius = snap ? largest : smoothDamp(f.unitRadius, largest, f.unitRadiusVelocity, PLACE_SMOOTHING, dt);
		f.centerY = snap ? centerY : smoothDamp(f.centerY, centerY, f.centerYVelocity, PLACE_SMOOTHING, dt);
	}

	// The places: the formation's front towards the camera - its rows across the view - whichever way the units face,
	// with equal gaps between neighbors, by their footprints as they are turned
	std::vector<Footprint2D> footprints2D;
	for (size_t i : shown)
	{
		const UnitRig* rig = rigOf(f.slots[i], i);
		Footprint2D fp;
		if (rig != nullptr && rig->hasUnit() && rig->assembly().valid)
		{
			const Assembly& a = rig->assembly();
			fp.min = glm::vec2(a.boundsMin.x, a.boundsMin.z);
			fp.max = glm::vec2(a.boundsMax.x, a.boundsMax.z);
		}
		else
		{
			// (not built yet: a typical unit's, for the largest's size)
			fp.min = glm::vec2(-0.5f, -0.7f) * f.unitRadius;
			fp.max = glm::vec2(0.5f, 0.7f) * f.unitRadius;
		}
		footprints2D.push_back(fp);
	}
	const std::vector<glm::vec3> places = solvePlaces(footprints2D, cfg.heading, cfg.gap * f.unitRadius);
	float reach = 0.75f * f.unitRadius;
	f.footprints.clear();
	for (size_t k = 0; k < shown.size(); ++k)
	{
		const size_t i = shown[k];
		FormationSlot& slot = f.slots[i];
		// (leaving: the scene's unit goes back to the middle)
		// (screen right is world -x)
		const glm::vec3 target = f.leaving ? glm::vec3(0.f) : places[k];
		if (hold)
		{
			// (waiting for the cut)
		}
		else if (!slot.placed || snap)
		{
			slot.position = target;
			slot.velocity = glm::vec3(0.f);
			slot.placed = true;
		}
		else
		{
			for (int c = 0; c < 3; ++c)
			{
				slot.position[c] = smoothDamp(slot.position[c], target[c], slot.velocity[c], PLACE_SMOOTHING, dt);
			}
		}
		UnitRig* rig = rigOf(slot, i);
		if (rig != nullptr)
		{
			rig->setPosition(slot.position, now, 0.0);
		}
		// (what the unit reaches from its axis, turning its turrets: its footprint, not its bounding sphere)
		const bool hasUnit = rig != nullptr && rig->hasUnit();
		const float unitR = hasUnit ? std::max(rig->framedReach(), 0.6f * rig->framedRadius()) : 0.75f * f.unitRadius;
		reach = std::max(reach, glm::length(target) + unitR);
		FormationState::Footprint footprint;
		footprint.position = slot.position;
		footprint.reach = unitR;
		footprint.height = hasUnit ? 2.f * rig->framedCenterY() : 2.f * f.centerY;
		f.footprints.push_back(footprint);
	}
	// (the room a screen asked to frame: as many typical units of the largest's size, placed as the units are)
	f.frameFootprints.clear();
	const size_t frameCount = std::min(f.wanted.frameAtLeast, MENU_SCENE_FORMATION_MAX);
	if (!f.leaving && frameCount > shown.size())
	{
		Footprint2D typical;
		typical.min = glm::vec2(-0.5f, -0.7f) * f.unitRadius;
		typical.max = glm::vec2(0.5f, 0.7f) * f.unitRadius;
		const std::vector<glm::vec3> roomPlaces = solvePlaces(std::vector<Footprint2D>(frameCount, typical), cfg.heading, cfg.gap * f.unitRadius);
		for (const glm::vec3& place : roomPlaces)
		{
			FormationState::Footprint footprint;
			footprint.position = place;
			footprint.reach = 0.75f * f.unitRadius;
			footprint.height = 2.f * f.centerY;
			f.frameFootprints.push_back(footprint);
			reach = std::max(reach, glm::length(place) + footprint.reach);
		}
	}
	if (!hold)
	{
		f.fitRadius = snap ? reach : smoothDamp(f.fitRadius, reach, f.fitRadiusVelocity, PLACE_SMOOTHING, dt);
	}
}

static void startMove(double now, float to)
{
	Scene& s = scene();
	FormationState& f = state();
	if (s.minimalMotion)
	{
		// Fade out, cut, fade in
		f.fade.retarget(1.f, now, FADE_OUT_SECONDS, Ease::InOut);
		f.cutAt = now + FADE_OUT_SECONDS;
		f.cutTo = to;
		return;
	}
	f.cutAt = -1.0;
	const double seconds = static_cast<double>(s.catalog.formation().seconds) * std::max(0.35f, std::abs(to - f.amount.value));
	f.amount.retarget(to, now, seconds, Ease::InOut);
}

static void enter(double now)
{
	Scene& s = scene();
	FormationState& f = state();
	const bool fresh = !f.active;
	f.active = true;
	f.leaving = false;
	if (fresh)
	{
		f.slots.clear();
		f.highlight = -1;
		f.highlightAmount.set(0.f);
		f.unitRadius = std::max(10.f, s.rig.framedRadius());
		f.fitRadius = f.unitRadius;
		f.centerY = s.rig.framedCenterY();
		f.unitRadiusVelocity = f.fitRadiusVelocity = f.centerYVelocity = 0.f;
		f.shotDistance = 0.f;
		f.shotDistanceVelocity = 0.f;
	}
	f.othersFrom = now + (s.minimalMotion ? FADE_OUT_SECONDS : OTHERS_DELAY);
	formationHeroEnters(now);
	s.rig.faceHeading(s.catalog.formation().heading, now, s.minimalMotion ? 0.0 : s.catalog.formation().seconds);
	startMove(now, 1.f);
}

static void leave(double now)
{
	FormationState& f = state();
	f.leaving = true;
	for (size_t i = f.slots.size(); i-- > 1;)
	{
		departSlot(f.slots[i], i, now);
	}
	f.slots.resize(std::min<size_t>(f.slots.size(), 1));
	if (f.highlight != -1)
	{
		f.highlight = -1;
		f.highlightAmount.retarget(0.f, now, 0.4, Ease::InOut);
	}
	formationHeroLeaves(now);
	startMove(now, 0.f);
}

void formationUpdate(double now, float dt)
{
	Scene& s = scene();
	FormationState& f = state();
	if (!f.rngSeeded)
	{
		f.rng.seed(s.seed ^ 0x9e3779b9u);
		f.rngSeeded = true;
	}
	f.requested = s.hints.formation.has_value();
	if (f.requested)
	{
		f.wanted = *s.hints.formation;
	}
	if (f.requested && (!f.active || f.leaving))
	{
		enter(now);
	}
	else if (!f.requested && f.active && !f.leaving)
	{
		leave(now);
	}
	f.fade.update(now);
	f.highlightAmount.update(now);
	if (!f.active)
	{
		return;
	}
	if (f.cutAt >= 0.0 && now >= f.cutAt)
	{
		f.amount.set(f.cutTo);
		f.fade.tweenTo(0.f, now, FADE_IN_SECONDS, Ease::InOut);
		f.cutAt = -1.0;
		if (f.cutTo > 0.5f)
		{
			// (at the cut, the scene's unit stands in its place and faces the formation's way)
			s.rig.faceHeading(s.catalog.formation().heading, now, 0.0);
		}
	}
	f.amount.update(now);
	if (!f.leaving)
	{
		syncSlots(now);
	}
	placeUnits(now, dt);
	if (f.leaving && f.cutAt < 0.0 && f.amount.value <= 0.f && f.amount.target() <= 0.f)
	{
		f.active = false;
		f.leaving = false;
		f.slots.clear();
		s.rig.setPosition(glm::vec3(0.f), now, 0.0);
		formationHeroBack(now);
	}
}

void formationBuildDraws(double now, float dt, std::vector<PartDraw>& out, std::vector<Particle>* sparks)
{
	Scene& s = scene();
	FormationState& f = state();
	const glm::vec3 right = s.camera.valid ? s.camera.right : glm::vec3(1.f, 0.f, 0.f);
	const bool aiming = !s.minimalMotion;
	auto drawRig = [&](UnitRig& rig, int team) {
		rig.setSettings(slotRigSettings());
		rig.update(now, dt, 0.f, aiming, true);
		rig.setScreenRight(right);
		const size_t first = out.size();
		rig.buildDraws(now, out, sparks);
		for (size_t i = first; i < out.size(); ++i)
		{
			out[i].teamColour = team;
		}
	};
	for (size_t i = 1; i < f.slots.size(); ++i)
	{
		if (f.slots[i].rig)
		{
			drawRig(*f.slots[i].rig, f.slots[i].team);
		}
	}
	for (auto& d : f.departing)
	{
		drawRig(*d.rig, d.team);
	}
	f.departing.erase(std::remove_if(f.departing.begin(), f.departing.end(), [](const FormationState::Departing& d) {
		return d.rig->parts().empty();
	}), f.departing.end());
}

bool formationActive()
{
	return state().active;
}

float formationAmount()
{
	const FormationState& f = state();
	return f.active ? std::clamp(f.amount.value, 0.f, 1.f) : 0.f;
}

float formationSetVisibility()
{
	return 1.f - formationAmount();
}

CameraShot formationShot(float uiWidth, float uiHeight, const glm::vec4& framing, float fovY)
{
	FormationState& f = state();
	const CatalogFormation& cfg = scene().catalog.formation();
	CameraShot shot;
	shot.fovY = fovY;
	shot.elevation = glm::radians(cfg.elevation);
	const float tanHalf = std::tan(fovY * 0.5f);
	const float aspect = uiWidth / std::max(uiHeight, 1.f);
	const float rectFracH = std::max(framing.w, 1.f) / std::max(uiHeight, 1.f);
	const float rectFracW = std::max(framing.z, 1.f) / std::max(uiWidth, 1.f);
	shot.target = glm::vec3(0.f, 0.5f * f.centerY, 0.f);
	// The nearest distance at which every unit's box (its reach around its axis, its height) is inside `fill` of the
	// scene rect (the lens shift puts the target at its center): for a point at depth z, its offsets across and up
	// the view must be within z times the rect's half extents (as tangents)
	const glm::vec3 back(0.f, std::sin(shot.elevation), std::cos(shot.elevation)); // (from the target to the camera)
	const glm::vec3 up(0.f, std::cos(shot.elevation), -std::sin(shot.elevation));
	const float kx = cfg.fill * rectFracW * tanHalf * aspect;
	const float ky = cfg.fill * rectFracH * tanHalf;
	float distance = 0.f;
	// (the units, and the room a screen asked for)
	for (const auto* footprints : {&f.footprints, &f.frameFootprints})
	{
		for (const auto& fp : *footprints)
		{
			for (int corner = 0; corner < 8; ++corner)
			{
				const glm::vec3 p = fp.position + glm::vec3((corner & 1) ? fp.reach : -fp.reach, (corner & 2) ? fp.height : 0.f, (corner & 4) ? fp.reach : -fp.reach);
				const glm::vec3 v = p - shot.target;
				const float toward = glm::dot(v, back); // (nearer the camera than the target by this much)
				distance = std::max(distance, std::abs(v.x) / kx + toward);
				distance = std::max(distance, std::abs(glm::dot(v, up)) / ky + toward);
			}
		}
	}
	if (f.footprints.empty())
	{
		// (no units - an empty pad: the camera holds where it was)
		shot.distance = (f.shotDistance > 0.f) ? f.shotDistance : 6.f * f.unitRadius;
		return shot;
	}
	distance = std::max(distance, 4.f * f.unitRadius);
	// The distance follows smoothly: units leaving (dissolving) don't pull the camera in at once, nor do the others'
	// glides to new places make it bob
	const double now = scene().time;
	const float dt = static_cast<float>(std::clamp(now - f.shotTime, 0.0, 0.1));
	f.shotTime = now;
	if (f.shotDistance <= 0.f || scene().minimalMotion)
	{
		f.shotDistance = distance;
		f.shotDistanceVelocity = 0.f;
	}
	else
	{
		f.shotDistance = smoothDamp(f.shotDistance, distance, f.shotDistanceVelocity, CAMERA_SMOOTHING, dt);
	}
	shot.distance = f.shotDistance;
	return shot;
}

void formationApplyFrame(StudioFrame& frame)
{
	const FormationState& f = state();
	frame.fade = std::max(frame.fade, f.fade.value);
	const float t = formationAmount();
	// (the units still dissolving after the view moved back: their contact shadows)
	auto addContact = [&frame](const UnitRig& rig) {
		if (rig.hasUnit() && !rig.parts().empty() && frame.contacts.size() < gfx_api::MENU_CONTACT_MAX)
		{
			const glm::vec3 c = rig.contactCenter();
			frame.contacts.push_back(glm::vec4(c.x, 0.f, c.z, rig.contactRadius()));
		}
	};
	frame.contacts.clear();
	for (size_t i = 1; i < f.slots.size(); ++i)
	{
		if (f.slots[i].rig)
		{
			addContact(*f.slots[i].rig);
		}
	}
	for (const auto& d : f.departing)
	{
		addContact(*d.rig);
	}
	if (t <= 0.f)
	{
		return;
	}
	// The sizes: the largest unit's, and the formation's reach (the pad, the lit volume and the shadow maps grow to it)
	frame.radius = glm::mix(frame.radius, f.unitRadius, t);
	frame.coverRadius = std::max(frame.radius, glm::mix(frame.coverRadius, f.unitRadius, t));
	const float spread = std::max(1.f, (f.fitRadius + 0.35f * f.unitRadius) / (2.3f * std::max(f.unitRadius, 1.f)));
	frame.spread = glm::mix(1.f, spread, t);
	frame.centerY = glm::mix(frame.centerY, f.centerY, t);
	frame.explode *= 1.f - t;
	// The lighting from above: the rim (a light behind, for a low camera) matters less, the beam's haze is thinner
	StudioRig& r = frame.rig;
	r.rimColor *= glm::mix(1.f, 0.55f, t);
	r.beamDensity *= glm::mix(1.f, 0.3f, t);
	r.fillColor *= glm::mix(1.f, 1.2f, t);
	// The highlight: the focus pulls to that unit (with the depth of field)
	if (f.highlight >= 0 && f.highlightAmount.value > 0.001f)
	{
		const FormationSlot& slot = f.slots[static_cast<size_t>(f.highlight)];
		const UnitRig* rig = (f.highlight == 0) ? &scene().rig : slot.rig.get();
		if (rig != nullptr && rig->hasUnit())
		{
			const float amount = f.highlightAmount.value * t;
			frame.focusPull = std::max(frame.focusPull, amount);
			frame.focusPoint = rig->position() + glm::vec3(0.f, rig->framedCenterY(), 0.f);
			frame.focusRange = 0.9f * rig->framedRadius();
			const glm::vec3 c = rig->position();
			frame.ring = glm::vec4(c.x, amount, c.z, 1.15f * rig->framedReach());
		}
	}
}

bool formationHighlightDesign(ResolvedDesign& out)
{
	const FormationState& f = state();
	if (!f.active || f.leaving || f.highlight < 0)
	{
		return false;
	}
	const FormationSlot& slot = f.slots[static_cast<size_t>(f.highlight)];
	if (!slot.valid || !slot.hasShown)
	{
		return false;
	}
	out = slot.wanted;
	return true;
}

void formationRelease()
{
	FormationState& f = state();
	f.active = false;
	f.leaving = false;
	f.slots.clear();
	f.departing.clear();
	f.amount.set(0.f);
	f.fade.set(0.f);
	f.cutAt = -1.0;
	f.highlight = -1;
	f.highlightAmount.set(0.f);
}

// ---------------------------------------------------------------------------------------------------------------
// Debug: a formation from a file (--menu-scene-formation)

namespace
{
struct DebugFormation
{
	std::string path;
	bool tried = false;
	bool loaded = false;
	std::vector<glm::vec2> windows; ///< (scene seconds: from, to)
	struct Step
	{
		double at = 0.0;
		MenuSceneFormation formation;
	};
	std::vector<Step> steps;
};
DebugFormation debugFormation;

void loadDebugFormation()
{
	DebugFormation& d = debugFormation;
	d.tried = true;
	std::ifstream file(d.path);
	if (!file)
	{
		debug(LOG_ERROR, "Design Bay: could not read the formation file %s", d.path.c_str());
		return;
	}
	const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
	if (root.is_discarded() || !root.is_object())
	{
		debug(LOG_ERROR, "Design Bay: could not parse the formation file %s", d.path.c_str());
		return;
	}
	// ("show": [from, to], or several: [[from, to], ...])
	auto show = root.find("show");
	if (show != root.end() && show->is_array() && !show->empty() && (*show)[0].is_array())
	{
		for (const auto& window : *show)
		{
			nlohmann::json wrapped = nlohmann::json::object();
			wrapped["w"] = window;
			d.windows.push_back(jsonRange(wrapped, "w", glm::vec2(0.f, 1e9f)));
		}
	}
	else
	{
		d.windows.push_back(jsonRange(root, "show", glm::vec2(0.f, 1e9f)));
	}
	auto steps = root.find("steps");
	if (steps == root.end() || !steps->is_array())
	{
		debug(LOG_ERROR, "Design Bay: the formation file %s has no steps", d.path.c_str());
		return;
	}
	for (const auto& step : *steps)
	{
		if (!step.is_object())
		{
			continue;
		}
		DebugFormation::Step s;
		s.at = jsonFloat(step, "at", 0.f);
		s.formation.highlight = jsonInt(step, "highlight", -1);
		s.formation.frameAtLeast = static_cast<size_t>(std::max(0, jsonInt(step, "frameAtLeast", 0)));
		auto units = step.find("units");
		if (units != step.end() && units->is_array())
		{
			for (const auto& u : *units)
			{
				if (!u.is_object())
				{
					continue;
				}
				const DesignSpec spec = parseDesign(u);
				MenuSceneFormation::Unit unit;
				unit.body = spec.body;
				unit.propulsion = spec.propulsion;
				unit.weapons = spec.weapons;
				unit.teamColour = spec.team;
				s.formation.units.push_back(unit);
			}
		}
		d.steps.push_back(s);
	}
	std::sort(d.steps.begin(), d.steps.end(), [](const DebugFormation::Step& a, const DebugFormation::Step& b) { return a.at < b.at; });
	d.loaded = !d.steps.empty();
	debug(LOG_INFO, "Design Bay: a debug formation (%zu steps, shown %zu times)", d.steps.size(), d.windows.size());
}
}

void formationSetDebugFile(const std::string& path)
{
	debugFormation = DebugFormation();
	debugFormation.path = path;
}

bool formationDebugHints(double sceneTime, MenuSceneLayoutHints& hints, float uiWidth, float uiHeight)
{
	DebugFormation& d = debugFormation;
	if (d.path.empty())
	{
		return false;
	}
	if (!d.tried)
	{
		loadDebugFormation();
	}
	const bool shown = std::any_of(d.windows.begin(), d.windows.end(), [sceneTime](const glm::vec2& w) { return sceneTime >= w.x && sceneTime < w.y; });
	if (!d.loaded || !shown)
	{
		return false;
	}
	const DebugFormation::Step* current = &d.steps.front();
	for (const auto& step : d.steps)
	{
		if (step.at <= sceneTime)
		{
			current = &step;
		}
	}
	if (current == nullptr)
	{
		return false;
	}
	// A setup screen's layout: tabs on the left, a panel on the right, the scene between them
	const int w = static_cast<int>(uiWidth);
	const int h = static_cast<int>(uiHeight);
	hints.sceneRect = WzRect(static_cast<int>(0.2f * w), 0, static_cast<int>(0.4f * w), h);
	hints.occluders.clear();
	hints.occluders.push_back(WzRect(static_cast<int>(0.03f * w), static_cast<int>(0.12f * h), static_cast<int>(0.17f * w), static_cast<int>(0.76f * h)));
	hints.occluders.push_back(WzRect(static_cast<int>(0.6f * w), static_cast<int>(0.08f * h), static_cast<int>(0.37f * w), static_cast<int>(0.84f * h)));
	hints.focus = MenuSceneLayoutHints::Focus::Showcase;
	hints.formation = current->formation;
	hints.valid = true;
	return true;
}

} // namespace menuscene
