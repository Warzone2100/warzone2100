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
/** @file menuscene_repairbay.cpp
 * The Repair Bay: behind and beside the Design Bay's tank, a repair facility works on a damaged unit
 * (one of the designs the tank showed). Arc light flickers in bursts, sparks shower onto the pad, smoke thins
 * and the scorching fades as the repair progresses. Then the unit dematerializes and the next one arrives.
 *
 * The facility's models come from the structure stats (menuscene.json names the structure), its flash is the
 * game's repair flash (fxft.pie). Behind a centered menu screen the arc is smoothed into a slow pulse.
 * With minimal motion it is a steady glow and the repair doesn't progress.
 */

#include "menuscene_internal.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/ivisdef.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <algorithm>
#include <cmath>

namespace menuscene
{

static constexpr double ARRIVE_SECONDS = 1.6;
static constexpr double REPAIRED_SECONDS = 2.2;
static constexpr double LEAVE_SECONDS = 1.3;
static constexpr double WAIT_SECONDS = 2.5;
static constexpr size_t RECENT_DESIGNS = 6;

void repairBayRemember(const DesignSpec& spec)
{
	// (a repair facility doesn't take VTOLs)
	if (scene().catalog.isVtol(spec))
	{
		return;
	}
	auto& recent = scene().bay.recent;
	recent.erase(std::remove(recent.begin(), recent.end(), spec), recent.end());
	recent.push_back(spec);
	if (recent.size() > RECENT_DESIGNS)
	{
		recent.erase(recent.begin());
	}
}

void repairBayRelease()
{
	Scene& s = scene();
	s.bay = RepairBay();
	s.particles.erase(std::remove_if(s.particles.begin(), s.particles.end(), [](const Particle& p) { return p.group == kParticleGroupRepairBay; }), s.particles.end());
}

static void enterPhase(RepairBay::Phase phase, double now)
{
	RepairBay& bay = scene().bay;
	bay.phase = phase;
	bay.phaseStart = now;
}

static bool structureModelsReady(const CatalogRepairBay& cfg)
{
	const AssetCache& assets = scene().assets;
	for (const std::string* model : {&cfg.pylonModel, &cfg.padModel, &cfg.flashModel, &cfg.armModel, &cfg.armMountModel})
	{
		if (model->empty())
		{
			continue;
		}
		const AssetCache::State state = assets.state(*model);
		if (state == AssetCache::State::Pending || state == AssetCache::State::Missing)
		{
			return false;
		}
	}
	return assets.state(cfg.pylonModel) == AssetCache::State::Ready;
}

void repairBayHurry(double now)
{
	RepairBay& bay = scene().bay;
	switch (bay.phase)
	{
	case RepairBay::Phase::Arriving:
	case RepairBay::Phase::Repairing:
	case RepairBay::Phase::Repaired:
		// (straight to leaving, as when repaired)
		bay.holo.tweenTo(1.f, now, LEAVE_SECONDS * 0.5, Ease::Out);
		bay.materialize.tweenTo(0.f, now, LEAVE_SECONDS, Ease::InOut);
		enterPhase(RepairBay::Phase::Leaving, now);
		break;
	case RepairBay::Phase::Waiting:
		bay.phaseStart = now - WAIT_SECONDS;
		break;
	case RepairBay::Phase::Loading:
		bay.hasPatient = false; // (choose again)
		break;
	default:
		break;
	}
}

/// The next patient: a design the tank showed recently (not the one on show), else any design
static void choosePatient()
{
	Scene& s = scene();
	RepairBay& bay = s.bay;
	const CatalogRepairBay& cfg = s.catalog.repairBay();
	std::vector<DesignSpec> candidates;
	if (cfg.recentDesigns)
	{
		for (const auto& spec : bay.recent)
		{
			if (spec != s.design.spec && (!bay.hasPatient || spec != bay.patient.spec))
			{
				candidates.push_back(spec);
			}
		}
	}
	DesignSpec spec;
	if (!candidates.empty())
	{
		std::uniform_int_distribution<size_t> pick(0, candidates.size() - 1);
		spec = candidates[pick(s.rng)];
	}
	else
	{
		spec = s.catalog.randomDesign(s.rng);
	}
	ResolvedDesign resolved;
	if (!s.catalog.resolve(spec, resolved))
	{
		return;
	}
	// (an occasion's patient: a gift box, a pumpkin, a ghost, or now and then the duck)
	touchesChoosePatient(resolved);
	bay.patient = resolved;
	bay.hasPatient = true;
	bay.patientParts = UnitParts();
	bay.patientAssembly = Assembly();
	bay.damage = 1.f;
	bay.seed = randomFloat(0.f, 64.f);
	s.assets.request(bay.patient);
}

/// Keeps the pad where the layout wants it: on the floor, `depth` behind the tank, at `screenX` across the scene rect
/// (solved with the rest camera, and followed slowly, so exploded views and layout changes don't shove it around)
static void placeBay(float dt)
{
	Scene& s = scene();
	RepairBay& bay = s.bay;
	const CatalogRepairBay& cfg = s.catalog.repairBay();
	glm::vec3 target;
	if (!vignetteFloorPosition(cfg.screenX, cfg.depth, target))
	{
		return;
	}
	if (!bay.positionValid)
	{
		bay.position = target;
		bay.positionValid = true;
	}
	else
	{
		bay.position += (target - bay.position) * (1.f - std::exp(-dt * 0.8f));
	}
}

static float burstJitter(double now)
{
	// A few incommensurate frequencies (~7-18 Hz), +-22%
	const float t = static_cast<float>(now);
	const float n = 0.5f * std::sin(t * 71.f) + 0.3f * std::sin(t * 113.f + 1.3f) + 0.2f * std::sin(t * 47.f + 0.7f);
	return 0.78f + 0.22f * n;
}

/// The arc: bursts (0.5 - 2.6 s) of flickering light, gaps (0.35 - 1.6 s) with a cooling afterglow
static void updateArc(double now, float dt, bool working)
{
	Scene& s = scene();
	RepairBay& bay = s.bay;
	if (!working)
	{
		bay.inBurst = false;
		bay.arc = 0.f;
	}
	else
	{
		if (!bay.inBurst && now >= bay.nextBurst)
		{
			bay.inBurst = true;
			bay.burstEnd = now + randomFloat(0.5f, 2.6f);
			bay.nextPop = now + randomFloat(0.1f, 0.6f);
		}
		if (bay.inBurst && now >= bay.burstEnd)
		{
			bay.inBurst = false;
			bay.nextBurst = now + randomFloat(0.35f, 1.6f);
		}
		if (bay.inBurst)
		{
			float pop = 0.f;
			if (now >= bay.nextPop)
			{
				pop = 0.35f;
				if (now >= bay.nextPop + 0.05)
				{
					bay.nextPop = now + randomFloat(0.25f, 1.2f);
				}
			}
			bay.arc = burstJitter(now) + pop;
			bay.afterglow = 1.f;
		}
		else
		{
			bay.arc = 0.f;
		}
	}
	if (!bay.inBurst)
	{
		bay.afterglow *= std::exp(-dt / 0.7f);
	}
	if (s.focus == MenuSceneLayoutHints::Focus::Showcase)
	{
		bay.shown = bay.arc;
	}
	else
	{
		// Behind a centered screen (seen through frosted glass): a slow pulse rather than a flicker
		bay.shown += (bay.arc * 0.6f - bay.shown) * (1.f - std::exp(-dt / 0.6f));
	}
}

static void spawnBaySparks(const glm::vec3& at, int count)
{
	Scene& s = scene();
	for (int i = 0; i < count; ++i)
	{
		Particle p;
		p.kind = ParticleKind::WeldSpark;
		p.group = kParticleGroupRepairBay;
		p.pos = at;
		const float angle = randomFloat(0.f, 6.2831853f);
		const float speed = randomFloat(20.f, 70.f);
		p.vel = glm::vec3(std::cos(angle) * speed, randomFloat(15.f, 75.f), std::sin(angle) * speed);
		p.life = randomFloat(0.5f, 1.1f);
		p.size = randomFloat(0.5f, 1.1f);
		p.intensity = randomFloat(1.6f, 2.8f);
		p.colour = (i % 4 == 0) ? glm::vec3(0.8f, 0.9f, 1.0f) : glm::vec3(1.0f, 0.78f, 0.42f);
		s.particles.push_back(p);
	}
}

static void spawnSmoke(const glm::vec3& at, float opacity)
{
	Particle p;
	p.kind = ParticleKind::Smoke;
	p.group = kParticleGroupRepairBay;
	p.pos = at + glm::vec3(randomFloat(-4.f, 4.f), 0.f, randomFloat(-4.f, 4.f));
	p.vel = glm::vec3(randomFloat(-2.f, 2.f), randomFloat(9.f, 16.f), randomFloat(-2.f, 2.f));
	p.life = randomFloat(4.f, 7.f);
	p.size = randomFloat(3.f, 5.f);
	p.growth = randomFloat(2.f, 3.5f);
	p.intensity = opacity;
	p.colour = glm::vec3(0.11f, 0.11f, 0.12f);
	scene().particles.push_back(p);
}

static PartDraw bayDraw(const iIMDShape* shape, const glm::mat4& matrix, float seed)
{
	PartDraw draw;
	draw.kind = PartKind::Body;
	draw.hero = false;
	draw.castsShadow = false;
	draw.shape = shape;
	draw.matrix = matrix;
	draw.anchor = glm::vec3(matrix[3]);
	draw.seed = seed;
	return draw;
}

/// The patient's parts, assembled (at rest), at `base`
static void addPatientDraws(const glm::mat4& base)
{
	Scene& s = scene();
	RepairBay& bay = s.bay;
	const float ember = std::clamp(bay.damage * 2.f - 1.f, 0.f, 1.f) * (0.45f + 0.55f * std::max(bay.shown, bay.afterglow * 0.6f));
	// (The turrets turned away from the work)
	for (const PartPose& pose : poseUnit(bay.patientParts, bay.patientAssembly, 25.f, 0.f))
	{
		PartDraw draw = bayDraw(pose.shape, base * pose.matrix, bay.seed);
		draw.kind = pose.kind;
		draw.slot = pose.slot;
		draw.turretKind = pose.turretKind;
		draw.materialize = bay.materialize.value;
		draw.holo = std::max(bay.holo.value, bay.ghost);
		draw.damage = bay.special ? 0.f : bay.damage * (1.f - bay.ghost);
		draw.ember = bay.special ? 0.f : ember;
		s.frame.draws.push_back(draw);
	}
}

void repairBayUpdate(double now, float dt)
{
	Scene& s = scene();
	RepairBay& bay = s.bay;
	bay.lightColour = glm::vec3(0.f);
	bay.lightRadius = 0.f;

	const CatalogRepairBay& cfg = s.catalog.repairBay();
	if (!cfg.enabled || !s.hasDesign)
	{
		// (the tank comes first)
		return;
	}
	// Requests are no-ops once known. They come back if the frontend released its models
	for (const std::string* model : {&cfg.pylonModel, &cfg.padModel, &cfg.flashModel, &cfg.armModel, &cfg.armMountModel})
	{
		s.assets.request(*model);
	}
	if (bay.phase == RepairBay::Phase::Off)
	{
		enterPhase(RepairBay::Phase::Loading, now);
	}
	if (!structureModelsReady(cfg))
	{
		return;
	}
	if (bay.hasPatient)
	{
		s.assets.request(bay.patient);
	}
	placeBay(dt);
	if (!bay.positionValid)
	{
		return;
	}

	// The patient's cycle
	const double elapsed = now - bay.phaseStart;
	switch (bay.phase)
	{
	case RepairBay::Phase::Off:
	case RepairBay::Phase::Loading:
		if (!bay.hasPatient)
		{
			choosePatient();
		}
		if (bay.hasPatient && s.assets.ready(bay.patient))
		{
			bay.patientParts = unitParts(bay.patient, s.assets);
			bay.patientAssembly = computeAssembly(bay.patientParts);
			if (!bay.patientAssembly.valid)
			{
				bay.hasPatient = false;
				break;
			}
			bay.materialize.set(0.f);
			bay.materialize.tweenTo(1.f, now, ARRIVE_SECONDS, Ease::InOut);
			bay.holo.set(1.f);
			bay.holo.tweenTo(0.f, now + ARRIVE_SECONDS * 0.4, ARRIVE_SECONDS * 0.6, Ease::InOut);
			bay.holo.start = now + ARRIVE_SECONDS * 0.4;
			bay.damage = 1.f;
			enterPhase(RepairBay::Phase::Arriving, now);
		}
		break;
	case RepairBay::Phase::Arriving:
		if (elapsed >= ARRIVE_SECONDS)
		{
			bay.nextBurst = now + 0.6;
			enterPhase(RepairBay::Phase::Repairing, now);
		}
		break;
	case RepairBay::Phase::Repairing:
		if (bay.inBurst)
		{
			bay.damage -= dt / cfg.repairSeconds;
		}
		if (bay.damage <= 0.f)
		{
			bay.damage = 0.f;
			bay.holo.set(0.35f);
			bay.holo.tweenTo(0.f, now, 0.8, Ease::Out);
			enterPhase(RepairBay::Phase::Repaired, now);
		}
		break;
	case RepairBay::Phase::Repaired:
		if (elapsed >= REPAIRED_SECONDS)
		{
			bay.holo.tweenTo(1.f, now, LEAVE_SECONDS * 0.5, Ease::Out);
			bay.materialize.tweenTo(0.f, now + 0.2, LEAVE_SECONDS - 0.2, Ease::InOut);
			bay.materialize.start = now + 0.2;
			enterPhase(RepairBay::Phase::Leaving, now);
		}
		break;
	case RepairBay::Phase::Leaving:
		if (elapsed >= LEAVE_SECONDS)
		{
			bay.hasPatient = false;
			enterPhase(RepairBay::Phase::Waiting, now);
		}
		break;
	case RepairBay::Phase::Waiting:
		if (elapsed >= WAIT_SECONDS)
		{
			enterPhase(RepairBay::Phase::Loading, now);
		}
		break;
	}
	bay.materialize.update(now);
	bay.holo.update(now);

	const bool patientVisible = bay.hasPatient && bay.patientAssembly.valid && s.assets.ready(bay.patient)
		&& bay.phase != RepairBay::Phase::Loading && bay.phase != RepairBay::Phase::Waiting;

	// The facility: its pad, the pylon, and the repair arm on the pylon's connector (the structure's turret)
	const glm::vec3 padPos = bay.position + glm::vec3(0.f, 0.3f, 0.f);
	if (const iIMDShape* pad = s.assets.get(cfg.padModel))
	{
		s.frame.draws.push_back(bayDraw(pad, glm::translate(padPos), 11.f));
	}
	const iIMDShape* pylon = s.assets.get(cfg.pylonModel);
	if (pylon)
	{
		s.frame.draws.push_back(bayDraw(pylon, glm::translate(padPos), 23.f));
	}
	const glm::vec3 pivot = padPos + ((pylon && !pylon->connectors.empty()) ? glm::vec3(pylon->connectors[0].xzy()) : glm::vec3(0.f, 90.f, 0.f));
	const iIMDShape* arm = cfg.armModel.empty() ? nullptr : s.assets.get(cfg.armModel);
	const iIMDShape* armMount = cfg.armMountModel.empty() ? nullptr : s.assets.get(cfg.armMountModel);

	// Where the arm's end reaches (its connector, horizontally from the pivot), so the patient can sit under it
	glm::vec3 tipLocal(0.f, -12.f, -60.f);
	if (arm && !arm->connectors.empty())
	{
		// (as the game draws the repair flash: the arm's connector, 12 lower)
		const auto& c = arm->connectors[0];
		tipLocal = glm::vec3(static_cast<float>(c.x), static_cast<float>(c.z) - 12.f, static_cast<float>(c.y));
	}
	glm::vec3 mountOffset(0.f);
	if (armMount && !armMount->connectors.empty())
	{
		mountOffset = glm::vec3(armMount->connectors[0].xzy());
	}
	const float reach = std::max(30.f, glm::length(glm::vec2(tipLocal.x + mountOffset.x, tipLocal.z + mountOffset.z)));

	// The patient: beside the facility, towards the tank and the camera, under the arm's reach,
	// turned three-quarters to the camera
	const float side = (bay.position.x >= 0.f) ? -1.f : 1.f; // towards the tank (world x)
	const glm::vec3 toPatient = glm::normalize(glm::vec3(side * 0.75f, 0.f, 0.66f));
	const glm::vec3 patientPos = glm::vec3(pivot.x, bay.position.y + 0.4f, pivot.z) + toPatient * reach;
	const float yaw = (side > 0.f) ? -35.f : 35.f;
	const glm::mat4 patientBase = glm::translate(patientPos) * glm::rotate(glm::radians(yaw), glm::vec3(0.f, 1.f, 0.f));
	if (patientVisible)
	{
		addPatientDraws(patientBase);
	}

	// The arm turns its end over the patient (the end is along the arm's -z): a slow sweep over the hull while
	// it works, swung aside while the bay waits
	const float aimDeg = glm::degrees(std::atan2(-toPatient.x, -toPatient.z));
	float armTarget = aimDeg + 55.f * side;
	if (patientVisible && bay.phase != RepairBay::Phase::Leaving)
	{
		armTarget = aimDeg;
		if (bay.phase == RepairBay::Phase::Repairing)
		{
			armTarget += 9.f * std::sin(static_cast<float>(now) * 0.55f);
		}
	}
	if (!bay.armYawValid)
	{
		bay.armYaw = armTarget;
		bay.armYawValid = true;
	}
	bay.armYaw += (armTarget - bay.armYaw) * (1.f - std::exp(-dt * 2.2f));
	glm::mat4 armMatrix = glm::translate(pivot) * glm::rotate(glm::radians(bay.armYaw), glm::vec3(0.f, 1.f, 0.f));
	if (armMount)
	{
		s.frame.draws.push_back(bayDraw(armMount, armMatrix, 29.f));
		armMatrix = armMatrix * glm::translate(mountOffset);
	}
	if (arm)
	{
		s.frame.draws.push_back(bayDraw(arm, armMatrix, 31.f));
	}
	bay.emitter = glm::vec3(armMatrix * glm::vec4(tipLocal, 1.f));

	// The weld point: on the patient's hull, under the arm's end
	if (patientVisible)
	{
		const float hullTop = std::max(bay.patientAssembly.bodyTop * 0.9f, 6.f);
		bay.weldPoint = glm::vec3(bay.emitter.x, patientPos.y + std::min(hullTop, bay.emitter.y - patientPos.y - 4.f), bay.emitter.z);
	}

	const bool working = patientVisible && bay.phase == RepairBay::Phase::Repairing;
	updateArc(now, dt, working);

	// The light: blue-white arc, and a warm afterglow from the hot metal
	const glm::vec3 arcColour(cfg.arcColour[0], cfg.arcColour[1], cfg.arcColour[2]);
	const glm::vec3 lightAt = working ? glm::mix(bay.weldPoint, bay.emitter, 0.35f) : bay.emitter;
	bay.lightPos = lightAt;
	bay.lightColour = arcColour * (cfg.arcIntensity * bay.shown)
		+ glm::vec3(1.0f, 0.45f, 0.15f) * (0.35f * bay.afterglow * (working ? 1.f : 0.f))
		+ arcColour * 0.08f; // the facility's standby glow
	bay.lightRadius = cfg.arcRadius;

	// The repair flash (the game's), at the emitter and, smaller, where it works
	const iIMDShape* flash = s.assets.get(cfg.flashModel);
	if (flash && working && bay.shown > 0.05f)
	{
		const int frames = std::max<int>(1, flash->numFrames);
		const int interval = std::max<int>(1, flash->animInterval);
		const int frame = static_cast<int>(now * 1000.0 / interval) % frames;
		SpriteDraw at;
		at.shape = flash;
		at.pos = bay.emitter;
		at.scale = 0.75f;
		at.intensity = 1.4f * bay.shown;
		at.frame = frame;
		s.frame.sprites.push_back(at);
		SpriteDraw weld = at;
		weld.pos = bay.weldPoint;
		weld.scale = 0.42f;
		weld.intensity = 1.8f * bay.shown;
		weld.frame = (frame + 3) % frames;
		s.frame.sprites.push_back(weld);
	}

	// Sparks while the arc burns, smoke while it's still damaged
	if (working)
	{
		const bool showcase = (s.focus == MenuSceneLayoutHints::Focus::Showcase);
		if (bay.inBurst && now >= bay.nextSparks)
		{
			spawnBaySparks(bay.weldPoint, showcase ? static_cast<int>(randomFloat(3.f, 8.f)) : 2);
			bay.nextSparks = now + randomFloat(0.05f, 0.18f) * (showcase ? 1.0 : 3.0);
		}
		if (bay.damage > 0.12f && now >= bay.nextSmoke)
		{
			const glm::vec3 vent(patientPos.x + randomFloat(-8.f, 8.f), bay.weldPoint.y, patientPos.z + randomFloat(-8.f, 8.f));
			spawnSmoke(vent, 0.42f * std::min(1.f, bay.damage * 1.4f));
			bay.nextSmoke = now + randomFloat(0.18f, 0.35f);
		}
	}
}

} // namespace menuscene
