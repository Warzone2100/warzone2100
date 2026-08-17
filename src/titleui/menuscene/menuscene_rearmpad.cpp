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
/** @file menuscene_rearmpad.cpp
 * The Rearming Pad: a VTOL rearming pad behind the tank, on the other side from the Repair Bay. VTOLs (ones the tank
 * showed, else random ones) fly in, land on it (their engines blowing dust across the pad), turn their engines off
 * while their weapons are rearmed, then take off and fly away into the haze. One comes now and then (every 30 - 55 s
 * by default), and the pad and its visitors stand back in the haze, dimmer than the tank.
 *
 * Its models come from the structure stats (menuscene.json names the structure). It draws from its own random source
 * (its models still share the loading queue with the tank's, so it can shift the tank's timing a little). Behind a
 * centered menu screen the visitor stays on the pad. With minimal motion visitors appear and leave on the pad,
 * without flying.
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

static constexpr double APPROACH_SECONDS = 5.0;
static constexpr double DESCEND_SECONDS = 2.2;
static constexpr double LANDED_SECONDS = 1.2;   ///< engines spool down
static constexpr double REARM_SECONDS = 5.0;
static constexpr double ASCEND_SECONDS = 2.2;   ///< engines light, then up
static constexpr double DEPART_SECONDS = 4.5;
static constexpr double MINIMAL_STAY_SECONDS = 20.0;
static constexpr double FLYBY_SECONDS = 10.0;  ///< a rare surprise: a VTOL flies across the background
/// The pad and its visitors stand back in the haze: dimmer and flatter than the tank (and the Repair Bay). The pad
/// faces the key light, so it takes more.
static constexpr float PAD_HAZE = 0.72f;
static constexpr float VISITOR_HAZE = 0.6f;
static constexpr float EXHAUST_SCALE = 0.55f;
static constexpr size_t RECENT_VISITORS = 6;
/// Degrees: a three-quarter view of its front on the pad (towards the camera and the middle of the scene)
static constexpr float LANDING_HEADING = 215.f;

static float padRandom(float lo, float hi)
{
	std::uniform_real_distribution<float> dist(lo, hi);
	return dist(scene().pad.rng);
}

void rearmPadRemember(const DesignSpec& spec)
{
	Scene& s = scene();
	if (!s.catalog.isVtol(spec))
	{
		return;
	}
	auto& recent = s.pad.recent;
	recent.erase(std::remove(recent.begin(), recent.end(), spec), recent.end());
	recent.push_back(spec);
	if (recent.size() > RECENT_VISITORS)
	{
		recent.erase(recent.begin());
	}
}

void rearmPadRelease()
{
	Scene& s = scene();
	auto recent = std::move(s.pad.recent);
	s.pad = RearmPad();
	s.pad.recent = std::move(recent);
	s.particles.erase(std::remove_if(s.particles.begin(), s.particles.end(), [](const Particle& p) { return p.group == kParticleGroupRearmPad; }), s.particles.end());
}

static void enterPhase(RearmPad::Phase phase, double now)
{
	RearmPad& pad = scene().pad;
	pad.phase = phase;
	pad.phaseStart = now;
}

static bool padModelsReady(const CatalogRearmPad& cfg)
{
	const AssetCache& assets = scene().assets;
	for (const std::string* model : {&cfg.padModel, &cfg.baseModel})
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
	return assets.state(cfg.padModel) == AssetCache::State::Ready;
}

/// The next visitor: a VTOL the tank showed recently (not the one on show), else a random one
static bool chooseVisitor()
{
	Scene& s = scene();
	RearmPad& pad = s.pad;
	const CatalogRearmPad& cfg = s.catalog.rearmPad();
	std::vector<DesignSpec> candidates;
	if (cfg.recentDesigns)
	{
		for (const auto& spec : pad.recent)
		{
			if (spec != s.design.spec && (!pad.hasVisitor || spec != pad.visitor.spec))
			{
				candidates.push_back(spec);
			}
		}
	}
	DesignSpec spec;
	if (!candidates.empty())
	{
		std::uniform_int_distribution<size_t> pick(0, candidates.size() - 1);
		spec = candidates[pick(pad.rng)];
	}
	else if (!s.catalog.randomVtolDesign(pad.rng, spec))
	{
		return false;
	}
	ResolvedDesign resolved;
	if (!s.catalog.resolve(spec, resolved) || !resolved.flying)
	{
		return false;
	}
	pad.visitor = resolved;
	pad.hasVisitor = true;
	pad.visitorParts = UnitParts();
	pad.visitorAssembly = Assembly();
	pad.seed = padRandom(0.f, 64.f);
	s.assets.request(pad.visitor);
	return true;
}

static float padTop()
{
	const Scene& s = scene();
	const CatalogRearmPad& cfg = s.catalog.rearmPad();
	float top = 0.f;
	for (const std::string* model : {&cfg.padModel, &cfg.baseModel})
	{
		if (const iIMDShape* shape = model->empty() ? nullptr : s.assets.get(*model))
		{
			top = std::max(top, static_cast<float>(shape->max.y));
		}
	}
	return top;
}

/// (relative to the pad)
static glm::vec3 landedPosition()
{
	const RearmPad& pad = scene().pad;
	return glm::vec3(0.f, padTop() + std::max(0.f, -pad.visitorAssembly.lowest), 0.f);
}

static glm::vec3 hoverPosition()
{
	const RearmPad& pad = scene().pad;
	return landedPosition() + glm::vec3(0.f, std::max(30.f, 0.8f * pad.visitorAssembly.radius), 0.f);
}

/// Degrees to turn a model to face along `dir` (horizontal). (The game's models face -z: turned by this, their front
/// is along `dir`)
static float headingAlong(const glm::vec3& dir)
{
	return glm::degrees(std::atan2(-dir.x, -dir.z));
}

static float lerpAngle(float a, float b, float t)
{
	float d = std::fmod(b - a, 360.f);
	if (d > 180.f) { d -= 360.f; }
	if (d < -180.f) { d += 360.f; }
	return a + d * t;
}

static float easeOutCubic(float t) { return 1.f - std::pow(1.f - std::clamp(t, 0.f, 1.f), 3.f); }
static float easeInCubic(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * t; }
static float easeInOutCubic(float t) { return applyEase(Ease::InOut, t); }

static void spawnGust(const glm::vec3& center, float radius, int count)
{
	Scene& s = scene();
	for (int i = 0; i < count; ++i)
	{
		Particle p;
		p.kind = ParticleKind::Gust;
		p.group = kParticleGroupRearmPad;
		const float a = padRandom(0.f, 6.2831853f);
		const glm::vec3 dir(std::cos(a), 0.f, std::sin(a));
		p.pos = glm::vec3(center.x, center.y + 1.5f, center.z) + dir * padRandom(0.2f, 0.5f) * radius;
		p.vel = dir * padRandom(60.f, 130.f) + glm::vec3(0.f, padRandom(2.f, 9.f), 0.f);
		p.life = padRandom(0.9f, 1.6f);
		p.size = padRandom(1.4f, 3.0f);
		p.intensity = padRandom(0.18f, 0.34f);
		p.colour = glm::vec3(0.95f, 0.86f, 0.74f);
		s.particles.push_back(p);
	}
}

static PartDraw padDraw(const iIMDShape* shape, const glm::mat4& matrix, float seed)
{
	PartDraw draw;
	draw.kind = PartKind::Body;
	draw.hero = false;
	draw.castsShadow = false;
	draw.shape = shape;
	draw.matrix = matrix;
	draw.anchor = glm::vec3(matrix[3]);
	draw.seed = seed;
	draw.haze = PAD_HAZE;
	return draw;
}

void rearmPadUpdate(double now, float dt)
{
	Scene& s = scene();
	RearmPad& pad = s.pad;
	const CatalogRearmPad& cfg = s.catalog.rearmPad();
	if (!cfg.enabled)
	{
		return;
	}
	if (!pad.seeded)
	{
		pad.rng.seed(s.seed ^ 0x9E3779B9u);
		pad.seeded = true;
	}
	for (const std::string* model : {&cfg.padModel, &cfg.baseModel})
	{
		if (!model->empty())
		{
			s.assets.request(*model);
		}
	}
	if (pad.phase == RearmPad::Phase::Off)
	{
		// (the first visitor comes a while after the menu appears)
		pad.waitSeconds = padRandom(cfg.waitMin * 0.4f, cfg.waitMax * 0.45f);
		enterPhase(RearmPad::Phase::Waiting, now);
	}
	if (!padModelsReady(cfg))
	{
		return;
	}
	if (pad.hasVisitor)
	{
		s.assets.request(pad.visitor);
	}

	// Where it stands (followed slowly, like the Repair Bay)
	glm::vec3 target;
	if (vignetteFloorPosition(cfg.screenX, cfg.depth, target))
	{
		if (!pad.positionValid)
		{
			pad.position = target;
			pad.positionValid = true;
		}
		else
		{
			pad.position += (target - pad.position) * (1.f - std::exp(-dt * 0.8f));
		}
	}
	if (!pad.positionValid)
	{
		return;
	}

	const bool showcase = (s.focus == MenuSceneLayoutHints::Focus::Showcase);
	const bool minimal = s.minimalMotion;
	const double elapsed = now - pad.phaseStart;

	// The visitor's cycle
	switch (pad.phase)
	{
	case RearmPad::Phase::Off:
	case RearmPad::Phase::Loading:
		if (!pad.hasVisitor && !chooseVisitor())
		{
			break;
		}
		if (pad.hasVisitor && s.assets.ready(pad.visitor))
		{
			pad.visitorParts = unitParts(pad.visitor, s.assets);
			pad.visitorAssembly = computeAssembly(pad.visitorParts);
			if (!pad.visitorAssembly.valid)
			{
				pad.hasVisitor = false;
				break;
			}
			if (minimal)
			{
				// (no flying: it appears on the pad)
				pad.visitorPos = landedPosition();
				pad.heading = LANDING_HEADING;
				pad.materialize.set(0.f);
				pad.materialize.tweenTo(1.f, now, 1.5, Ease::InOut);
				pad.engines.set(0.f);
				enterPhase(RearmPad::Phase::Rearming, now);
				break;
			}
			if (!showcase)
			{
				break; // (a new visitor waits for the main menu)
			}
			if (touchesFlyby())
			{
				// Across the whole background, high and far, without stopping (centered on the scene, not the pad)
				const float y = hoverPosition().y + 70.f;
				const float side = (padRandom(0.f, 1.f) < 0.5f) ? -1.f : 1.f;
				pad.pathFrom = glm::vec3(-pad.position.x - side * 1500.f, y, -450.f);
				pad.pathTo = glm::vec3(-pad.position.x + side * 1500.f, y + 60.f, -600.f);
				pad.visitorPos = pad.pathFrom;
				pad.heading = headingAlong(pad.pathTo - pad.pathFrom);
				pad.materialize.set(0.f);
				pad.materialize.tweenTo(1.f, now, 1.0, Ease::Out);
				pad.engines.set(1.f);
				pad.rearm.set(0.f);
				enterPhase(RearmPad::Phase::Flyby, now);
				break;
			}
			// In from far behind, high up (out of the haze, clear of the menu), slowing to a hover over the pad
			pad.pathFrom = glm::vec3(-150.f, hoverPosition().y + 260.f, -950.f);
			pad.pathTo = hoverPosition();
			pad.visitorPos = pad.pathFrom;
			pad.headingFrom = headingAlong(pad.pathTo - pad.pathFrom);
			pad.heading = pad.headingFrom;
			pad.materialize.set(0.f);
			pad.materialize.tweenTo(1.f, now, 1.2, Ease::Out);
			pad.engines.set(1.f);
			pad.rearm.set(0.f);
			enterPhase(RearmPad::Phase::Approach, now);
		}
		break;

	case RearmPad::Phase::Approach:
	{
		const float t = static_cast<float>(elapsed / APPROACH_SECONDS);
		pad.visitorPos = glm::mix(pad.pathFrom, pad.pathTo, easeOutCubic(t));
		// It faces where it flies, then turns to its landing heading as it slows
		pad.heading = lerpAngle(pad.headingFrom, LANDING_HEADING, std::clamp((t - 0.55f) / 0.45f, 0.f, 1.f));
		if (elapsed >= APPROACH_SECONDS)
		{
			pad.pathFrom = pad.visitorPos;
			pad.pathTo = landedPosition();
			enterPhase(RearmPad::Phase::Descend, now);
		}
		break;
	}

	case RearmPad::Phase::Descend:
	{
		const float t = static_cast<float>(elapsed / DESCEND_SECONDS);
		pad.visitorPos = glm::mix(pad.pathFrom, pad.pathTo, easeInOutCubic(t));
		pad.heading = LANDING_HEADING;
		if (elapsed >= DESCEND_SECONDS)
		{
			pad.visitorPos = pad.pathTo;
			spawnGust(pad.position + glm::vec3(0.f, padTop(), 0.f), pad.visitorAssembly.radius, 22);
			pad.engines.tweenTo(0.f, now + 0.2, LANDED_SECONDS - 0.2, Ease::InOut);
			enterPhase(RearmPad::Phase::Landed, now);
		}
		break;
	}

	case RearmPad::Phase::Landed:
		if (elapsed >= LANDED_SECONDS)
		{
			pad.rearm.set(0.f);
			pad.rearm.tweenTo(1.f, now, REARM_SECONDS, Ease::Linear);
			enterPhase(RearmPad::Phase::Rearming, now);
		}
		break;

	case RearmPad::Phase::Rearming:
		if (minimal)
		{
			// A while on the pad, then it dissolves and the next one appears
			if (elapsed >= MINIMAL_STAY_SECONDS && pad.materialize.target() > 0.5f)
			{
				pad.materialize.tweenTo(0.f, now, 1.5, Ease::InOut);
			}
			if (elapsed >= MINIMAL_STAY_SECONDS + 1.6)
			{
				pad.hasVisitor = false;
				pad.waitSeconds = padRandom(cfg.waitMin, cfg.waitMax);
				enterPhase(RearmPad::Phase::Waiting, now);
			}
			break;
		}
		if (elapsed >= REARM_SECONDS && showcase)
		{
			// (behind a centered screen it stays on the pad)
			pad.engines.tweenTo(1.f, now, 0.5, Ease::InOut);
			pad.pathFrom = pad.visitorPos;
			pad.pathTo = hoverPosition();
			enterPhase(RearmPad::Phase::Ascend, now);
		}
		break;

	case RearmPad::Phase::Ascend:
	{
		// Engines first, then up
		const float t = static_cast<float>((elapsed - 0.5) / (ASCEND_SECONDS - 0.5));
		pad.visitorPos = glm::mix(pad.pathFrom, pad.pathTo, easeInOutCubic(t));
		if (elapsed >= ASCEND_SECONDS)
		{
			pad.pathFrom = pad.visitorPos;
			// (back the way it came: up and away into the haze)
			pad.pathTo = glm::vec3(-120.f, pad.visitorPos.y + 340.f, -1300.f);
			pad.headingFrom = pad.heading;
			enterPhase(RearmPad::Phase::Depart, now);
		}
		break;
	}

	case RearmPad::Phase::Depart:
	{
		const float t = static_cast<float>(elapsed / DEPART_SECONDS);
		pad.visitorPos = glm::mix(pad.pathFrom, pad.pathTo, easeInCubic(t));
		pad.heading = lerpAngle(pad.headingFrom, headingAlong(pad.pathTo - pad.pathFrom), std::clamp(t * 2.5f, 0.f, 1.f));
		if (elapsed >= DEPART_SECONDS - 1.2 && pad.materialize.target() > 0.5f)
		{
			pad.materialize.tweenTo(0.f, now, 1.2, Ease::In);
		}
		if (elapsed >= DEPART_SECONDS)
		{
			pad.hasVisitor = false;
			pad.engines.set(0.f);
			pad.waitSeconds = padRandom(cfg.waitMin, cfg.waitMax);
			enterPhase(RearmPad::Phase::Waiting, now);
		}
		break;
	}

	case RearmPad::Phase::Flyby:
	{
		const float t = static_cast<float>(elapsed / FLYBY_SECONDS);
		pad.visitorPos = glm::mix(pad.pathFrom, pad.pathTo, t);
		if (elapsed >= FLYBY_SECONDS - 1.0 && pad.materialize.target() > 0.5f)
		{
			pad.materialize.tweenTo(0.f, now, 1.0, Ease::In);
		}
		if (elapsed >= FLYBY_SECONDS)
		{
			pad.hasVisitor = false;
			pad.engines.set(0.f);
			pad.waitSeconds = padRandom(cfg.waitMin, cfg.waitMax);
			enterPhase(RearmPad::Phase::Waiting, now);
		}
		break;
	}

	case RearmPad::Phase::Waiting:
		if (elapsed >= pad.waitSeconds)
		{
			enterPhase(RearmPad::Phase::Loading, now);
		}
		break;
	}
	pad.materialize.update(now);
	pad.engines.update(now);
	pad.rearm.update(now);

	// The pad
	const glm::vec3 padPos = pad.position + glm::vec3(0.f, 0.3f, 0.f);
	if (const iIMDShape* base = cfg.baseModel.empty() ? nullptr : s.assets.get(cfg.baseModel))
	{
		s.frame.draws.push_back(padDraw(base, glm::translate(padPos), 13.f));
	}
	if (const iIMDShape* padShape = s.assets.get(cfg.padModel))
	{
		s.frame.draws.push_back(padDraw(padShape, glm::translate(padPos), 17.f));
	}

	// The visitor
	const bool visitorVisible = pad.hasVisitor && pad.visitorAssembly.valid && s.assets.ready(pad.visitor)
		&& pad.phase != RearmPad::Phase::Loading && pad.phase != RearmPad::Phase::Waiting && pad.materialize.value > 0.001f;
	if (visitorVisible)
	{
		const float t = static_cast<float>(now);
		const float airborne = pad.engines.value;
		const float bob = minimal ? 0.f : airborne * 1.8f * std::sin(t * 1.1f + pad.seed);
		const glm::mat4 base = glm::translate(pad.position + pad.visitorPos + glm::vec3(0.f, bob, 0.f))
			* glm::rotate(glm::radians(pad.heading), glm::vec3(0.f, 1.f, 0.f));
		// Rearming: its weapons flicker out as holograms and back
		const float rearmHolo = std::sin(pad.rearm.value * 3.1415926f);
		glm::mat4 propulsionMatrix(1.f);
		bool hasPropulsion = false;
		for (const PartPose& pose : poseUnit(pad.visitorParts, pad.visitorAssembly, 0.f, 0.f))
		{
			PartDraw draw = padDraw(pose.shape, base * pose.matrix, pad.seed);
			draw.kind = pose.kind;
			draw.slot = pose.slot;
			draw.turretKind = pose.turretKind;
			draw.materialize = pad.materialize.value;
			const bool weapon = (pose.kind == PartKind::Mount || pose.kind == PartKind::Turret);
			draw.holo = weapon ? rearmHolo : 0.f;
			draw.haze = VISITOR_HAZE;
			s.frame.draws.push_back(draw);
			if (pose.kind == PartKind::Propulsion && pose.slot == 0)
			{
				propulsionMatrix = draw.matrix;
				hasPropulsion = true;
			}
		}
		// Its engines: the exhaust, and a gust of dust as they light on the pad
		if (pad.visitorParts.exhaust != nullptr && hasPropulsion && airborne > 0.01f)
		{
			const float flicker = 0.88f + 0.08f * std::sin(t * 29.f + pad.seed) + 0.04f * std::sin(t * 53.f);
			SpriteDraw exhaust;
			exhaust.shape = pad.visitorParts.exhaust;
			exhaust.billboard = false;
			exhaust.matrix = propulsionMatrix;
			exhaust.intensity = airborne * pad.materialize.value * flicker * EXHAUST_SCALE;
			const int frames = std::max<int>(1, pad.visitorParts.exhaust->numFrames);
			const int interval = std::max<int>(1, pad.visitorParts.exhaust->animInterval);
			exhaust.frame = static_cast<int>(now * 1000.0 / interval) % frames;
			s.frame.sprites.push_back(exhaust);
		}
		if (pad.phase == RearmPad::Phase::Ascend && pad.prevEngines < 0.3f && airborne >= 0.3f && !minimal)
		{
			spawnGust(pad.position + glm::vec3(0.f, padTop(), 0.f), pad.visitorAssembly.radius, 22);
		}
		pad.prevEngines = airborne;
	}
}

} // namespace menuscene
