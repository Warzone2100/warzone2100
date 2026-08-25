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
/** @file menuscene_touches.cpp
 * Occasions and surprises in the Design Bay: applies what menuscene_occasions.h resolves - the look, falling
 * confetti and petals, fireworks, a moon, props on the floor and in the sky, attachments on the tank, the Repair
 * Bay's patient - and the rare surprises (a Nexus glitch, a golden unit, the duck).
 *
 * It has its own random source, and does nothing at all on a day with no occasion (the frame is as before).
 */

#include "menuscene_internal.h"

#include "lib/ivis_opengl/ivisdef.h"

#include "../../warzoneconfig.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <algorithm>
#include <cmath>

namespace menuscene
{

static std::string forcedOccasion; ///< --menu-occasion (not saved: "" = not given, "none" = nothing)
static std::string chosenOccasion; ///< shown whatever the date: --menu-occasion, else the Occasion option ("" = by the date)
static bool occasionChanged = false; ///< the Occasion option changed: show it now (not at the next opportunity)

// Seconds between re-checking the date and time (the night shift starts at midnight)
static constexpr double RESOLVE_INTERVAL = 15.0;
// How long a look takes to change
static constexpr float LOOK_EASE_SECONDS = 2.5f;
static constexpr double GLITCH_SECONDS = 2.2;
static constexpr double FLICKER_SECONDS = 0.7;

static const glm::vec3 kGold(1.0f, 0.76f, 0.33f);
static const glm::vec3 kNexusGreen(0.22f, 1.0f, 0.38f);

static bool isSurpriseId(const std::string& id)
{
	return id == "glitch" || id == "golden" || id == "duck" || id == "flyby";
}

static float rnd(Touches& t, float lo, float hi)
{
	std::uniform_real_distribution<float> dist(lo, hi);
	return dist(t.rng);
}

static bool chance(Touches& t, float p)
{
	return p > 0.f && rnd(t, 0.f, 1.f) < p;
}

static float hash1(float x)
{
	const float s = std::sin(x * 12.9898f) * 43758.5453f;
	return s - std::floor(s);
}

/// A saturated color around the hue circle (0..1)
static glm::vec3 hueColour(float h)
{
	h = h - std::floor(h);
	const float offsets[3] = {0.f, 4.f, 2.f};
	glm::vec3 c;
	for (int i = 0; i < 3; ++i)
	{
		const float x = std::fmod(h * 6.f + offsets[i], 6.f);
		c[i] = std::clamp(std::abs(x - 3.f) - 1.f, 0.f, 1.f);
	}
	return c;
}

static void easeLook(LookMod& cur, const LookMod& target, float k)
{
	auto ease = [k](auto& a, const auto& b) { a += (b - a) * k; };
	ease(cur.key, target.key);
	ease(cur.fill, target.fill);
	ease(cur.rim, target.rim);
	ease(cur.ambient, target.ambient);
	ease(cur.beam, target.beam);
	ease(cur.beamDensity, target.beamDensity);
	ease(cur.environment, target.environment);
	ease(cur.keyLift, target.keyLift);
	ease(cur.fog, target.fog);
	ease(cur.dust, target.dust);
	ease(cur.exposure, target.exposure);
	ease(cur.contrast, target.contrast);
	ease(cur.saturation, target.saturation);
	ease(cur.vignette, target.vignette);
	ease(cur.tint, target.tint);
	ease(cur.scanlines, target.scanlines);
	cur.hasHoloColour = target.hasHoloColour;
	cur.holoColour = target.holoColour;
	cur.hueCycle = target.hueCycle;
	cur.flicker = target.flicker;
}

static LookMod targetLook(const Touches& t)
{
	LookMod look;
	for (const Occasion* o : t.active)
	{
		look.stack(o->look);
	}
	return look;
}

/// A point in the sky behind the studio, seen at a point of the screen (with the rest camera): where the ray meets
/// the plane z = -depth, or nearer if the ray reaches the floor first (most of what looks like sky is the far floor,
/// fading into the dark). `sx`: across the scene rect (0..1), `sy`: down the screen (0..1). `distance`: from the camera.
static bool skyPoint(float sx, float sy, float depth, glm::vec3& out, float* distance = nullptr, float radius = 0.f)
{
	const Scene& s = scene();
	const CameraFrame& cam = s.restCamera;
	if (!cam.valid)
	{
		return false;
	}
	const float uiX = s.framing.x + s.framing.z * sx;
	const float ndcX = uiX / std::max(1.f, cam.uiWidth) * 2.f - 1.f;
	const float ndcY = 1.f - sy * 2.f;
	const glm::mat4 inv = glm::inverse(cam.viewProj);
	auto unproject = [&](float z) {
		const glm::vec4 p = inv * glm::vec4(ndcX, ndcY, z, 1.f);
		return glm::vec3(p) / p.w;
	};
	glm::vec3 dir = unproject(0.6f) - unproject(0.2f);
	if (glm::dot(dir, cam.target - cam.position) < 0.f)
	{
		dir = -dir;
	}
	dir = glm::normalize(dir);
	if (std::abs(dir.z) < 1e-5f)
	{
		return false;
	}
	float k = (-depth - cam.position.z) / dir.z;
	if (k <= 0.f)
	{
		return false;
	}
	// Short of the floor, with all of it well above (`radius` is its size, as a fraction of the screen's height)
	const float tanHalf = std::tan(glm::radians(s.catalog.camera().fovY) * 0.5f);
	const float sink = -dir.y + 2.f * radius * tanHalf;
	if (sink > 1e-4f)
	{
		const float floorK = (cam.position.y - 30.f) / sink;
		k = std::min(k, std::max(floorK * 0.9f, cam.nearPlane * 4.f));
	}
	out = cam.position + dir * k;
	if (distance != nullptr)
	{
		*distance = k;
	}
	return true;
}

/// A point far along the ray through a point of the screen (the sky is drawn behind everything: it can be past the
/// floor). The rest camera's: it doesn't shift as the tank explodes or the camera dollies
static bool skyRay(float sx, float sy, float distance, glm::vec3& out, float& outDistance)
{
	const Scene& s = scene();
	const CameraFrame& cam = s.restCamera;
	if (!cam.valid)
	{
		return false;
	}
	const float uiX = s.framing.x + s.framing.z * sx;
	const glm::vec2 ndc(uiX / std::max(1.f, cam.uiWidth) * 2.f - 1.f, 1.f - sy * 2.f);
	const glm::mat4 inv = glm::inverse(cam.viewProj);
	auto unproject = [&](float z) {
		const glm::vec4 p = inv * glm::vec4(ndc, z, 1.f);
		return glm::vec3(p) / p.w;
	};
	glm::vec3 dir = unproject(0.6f) - unproject(0.2f);
	if (glm::dot(dir, cam.target - cam.position) < 0.f)
	{
		dir = -dir;
	}
	distance = std::min(distance, cam.farPlane * 0.8f);
	out = cam.position + glm::normalize(dir) * distance;
	outDistance = distance;
	return true;
}

/// The height of the screen, in world units, at a distance from the camera
static float screenHeightAt(float distance)
{
	return 2.f * distance * std::tan(glm::radians(scene().catalog.camera().fovY) * 0.5f);
}

static bool modelsReady(const std::vector<std::string>& models)
{
	const Scene& s = scene();
	return std::all_of(models.begin(), models.end(), [&s](const std::string& m) {
		return s.assets.state(m) == AssetCache::State::Ready;
	});
}

static void requestModels()
{
	Scene& s = scene();
	Touches& t = s.touches;
	for (const Occasion* o : t.active)
	{
		for (const auto& a : o->attachments)
		{
			s.assets.request(a.model);
		}
		for (const auto& p : o->props)
		{
			s.assets.request(p.model);
		}
		if (!o->patient.model.empty())
		{
			s.assets.request(o->patient.model);
		}
		if (!o->bodyModel.empty())
		{
			s.assets.request(o->bodyModel);
		}
	}
	if (!t.book.surprises.duckModel.empty() && (t.book.surprises.duck > 0.f || t.forcedId == "duck"))
	{
		s.assets.request(t.book.surprises.duckModel);
	}
}

static void resolve(double now, bool first)
{
	Scene& s = scene();
	Touches& t = s.touches;
	if (!t.enabled || !chosenOccasion.empty())
	{
		return;
	}
	const LocalClock clock = occasionClockNow(now - t.sceneStart);
	std::vector<const Occasion*> active = t.book.resolve(clock);
	if (active != t.active || first)
	{
		t.active = active;
		std::string ids;
		for (const Occasion* o : t.active)
		{
			ids += (ids.empty() ? "" : ", ") + o->id;
		}
		const CivilDate date = clock.date();
		debug(LOG_INFO, "Design Bay: %04d-%02d-%02d %05.2f h: occasions: %s", date.year, date.month, date.day, clock.hourOfDay(), ids.empty() ? "none" : ids.c_str());
		t.attachmentsSet = false;
		requestModels();
	}
}

void touchesStart(double now)
{
	Scene& s = scene();
	Touches& t = s.touches;
	const bool changed = occasionChanged;
	occasionChanged = false;
	const LookMod previousLook = t.look;
	const bool hadBody = t.bodyOverride; // (the duck on show: replaced by a whole new design)
	t = Touches();
	t.started = true;
	t.sceneStart = now;
	t.rng.seed(s.seed ^ 0x5BD1E995u);
	t.book.load();

	// The Occasion option (with Seasonal Surprises on, not in a reproducible capture), unless --menu-occasion
	chosenOccasion = forcedOccasion;
	if (chosenOccasion.empty() && war_getMenuSceneSurprises() && !captureMode())
	{
		chosenOccasion = war_getMenuSceneOccasion();
		if (!chosenOccasion.empty() && t.book.find(chosenOccasion) == nullptr)
		{
			debug(LOG_WARNING, "Design Bay: no occasion \"%s\" in menuscene/occasions.json: going by the date", chosenOccasion.c_str());
			chosenOccasion.clear();
		}
	}

	if (chosenOccasion == "none")
	{
		return;
	}
	if (!chosenOccasion.empty())
	{
		t.enabled = true;
		if (isSurpriseId(chosenOccasion))
		{
			t.forcedSurprise = true;
			t.forcedId = chosenOccasion;
		}
		else if (const Occasion* o = t.book.find(chosenOccasion))
		{
			t.active.push_back(o);
		}
		else
		{
			debug(LOG_WARNING, "Design Bay: no occasion \"%s\" in menuscene/occasions.json", chosenOccasion.c_str());
		}
		debug(LOG_INFO, "Design Bay: occasion chosen: %s", chosenOccasion.c_str());
		requestModels();
	}
	else
	{
		// (a reproducible capture shows occasions only for a given date)
		t.enabled = war_getMenuSceneSurprises() && (!captureMode() || hasOccasionClockOverride());
		resolve(now, true);
	}
	// (a newly chosen occasion eases from the look before it)
	t.look = changed ? previousLook : targetLook(t);

	// The occasion's featured designs come first
	bool newDesign = false;
	for (const Occasion* o : t.active)
	{
		if (!o->featured.empty())
		{
			s.catalog.feature(o->featured);
			newDesign = true;
			break;
		}
	}
	if (!changed)
	{
		return;
	}
	// A newly chosen occasion shows now what would otherwise wait for its opportunity
	bool newPatient = false;
	newDesign = newDesign || hadBody;
	for (const Occasion* o : t.active)
	{
		newDesign = newDesign || !o->bodyModel.empty();
		newPatient = newPatient || !o->patient.model.empty() || o->patient.ghost > 0.f;
	}
	if (newPatient)
	{
		repairBayHurry(now);
	}
	if (newDesign && s.hasDesign)
	{
		// (a whole new design next, after a short showcase)
		s.swapsDone = s.catalog.swapsPerDesign();
		if (s.stage == Stage::Showcase)
		{
			if (s.hasNext && !s.nextIsFull)
			{
				s.hasNext = false;
			}
			s.stageDuration = std::min(s.stageDuration, (now - s.stageStart) + 1.0);
		}
	}
}

void touchesRelease()
{
	Touches& t = scene().touches;
	t.started = false;
	t.active.clear();
	t.attachments.clear();
	t.attachmentsSet = false;
}

// ---------------------------------------------------------------------------------------------------------------
// Particles

static void emit(double now, float dt)
{
	Scene& s = scene();
	Touches& t = s.touches;
	const float r = std::max(10.f, sceneFramedRadius());
	const float background = (s.focus == MenuSceneLayoutHints::Focus::Showcase) ? 1.f : 0.6f;
	size_t index = 0;
	for (const Occasion* o : t.active)
	{
		for (const EmitterSpec& e : o->emitters)
		{
			if (t.emitCarry.size() <= index)
			{
				t.emitCarry.resize(index + 1, 0.f);
			}
			float& carry = t.emitCarry[index++];
			carry += e.rate * background * dt;
			while (carry >= 1.f)
			{
				carry -= 1.f;
				Particle p;
				p.kind = e.kind;
				const float top = 3.0f * r;
				if (e.inBeam)
				{
					// Through the back light
					p.pos = glm::vec3(rnd(t, -2.6f * r, 2.6f * r), top, rnd(t, -3.6f * r, -0.8f * r));
				}
				else
				{
					// (not too near the camera)
					p.pos = glm::vec3(rnd(t, -3.0f * r, 3.0f * r), top, rnd(t, -2.2f * r, 0.7f * r));
				}
				const float fall = rnd(t, e.fall.x, e.fall.y) * (r / 50.f);
				p.vel = glm::vec3(rnd(t, -2.f, 2.f), -fall, rnd(t, -2.f, 2.f));
				p.life = top / fall + 1.5f;
				p.size = rnd(t, e.size.x, e.size.y) * (r / 50.f);
				p.phase = rnd(t, 0.f, 6.2831853f);
				p.phaseRate = rnd(t, 2.5f, 6.5f) * ((p.kind == ParticleKind::Petal) ? 0.45f : 1.f);
				p.colour = e.colours[static_cast<size_t>(rnd(t, 0.f, static_cast<float>(e.colours.size()) - 0.001f))];
				p.intensity = 1.f;
				s.particles.push_back(p);
			}
		}
	}
	(void)now;
}

static void fireworks(double now)
{
	Scene& s = scene();
	Touches& t = s.touches;
	const FireworksSpec* spec = nullptr;
	for (const Occasion* o : t.active)
	{
		if (o->fireworks.enabled)
		{
			spec = &o->fireworks;
			break;
		}
	}
	if (spec == nullptr)
	{
		return;
	}
	const bool forced = !chosenOccasion.empty();
	if (!forced && !spec->active(occasionClockNow(now - t.sceneStart)))
	{
		return;
	}
	if (now < t.nextFirework)
	{
		return;
	}
	t.nextFirework = now + rnd(t, spec->every.x, spec->every.y);
	const float depth = rnd(t, 2200.f, 3200.f);
	glm::vec3 center;
	float distance = depth;
	if (!skyPoint(rnd(t, 0.1f, 0.9f), rnd(t, 0.04f, 0.2f), depth, center, &distance))
	{
		return;
	}
	// (sized by how big the screen is at that distance)
	const float screen = screenHeightAt(distance);
	const float speed = screen * rnd(t, 0.09f, 0.14f);
	const size_t a = static_cast<size_t>(rnd(t, 0.f, static_cast<float>(spec->colours.size()) - 0.001f));
	const size_t b = static_cast<size_t>(rnd(t, 0.f, static_cast<float>(spec->colours.size()) - 0.001f));
	const int count = 56;
	for (int i = 0; i < count; ++i)
	{
		// Evenly over the sphere (a Fibonacci spiral), a little jittered
		const float y = 1.f - 2.f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
		const float ring = std::sqrt(std::max(0.f, 1.f - y * y));
		const float phi = static_cast<float>(i) * 2.39996323f + rnd(t, -0.1f, 0.1f);
		const glm::vec3 dir(ring * std::cos(phi), y, ring * std::sin(phi));
		Particle p;
		p.kind = ParticleKind::Firework;
		p.pos = center;
		p.vel = dir * speed * rnd(t, 0.85f, 1.f);
		p.life = rnd(t, 1.8f, 2.8f);
		p.size = screen * 0.0045f;
		p.intensity = rnd(t, 3.f, 4.5f);
		p.colour = spec->colours[(i % 3 == 0) ? b : a];
		p.phase = rnd(t, 0.f, 100.f);
		s.particles.push_back(p);
	}
}

/// Holi: a puff of colored powder where a part locks on
static void lockBursts()
{
	Scene& s = scene();
	Touches& t = s.touches;
	const Occasion* burst = nullptr;
	for (const Occasion* o : t.active)
	{
		if (o->lockBurst && !o->dustColours.empty())
		{
			burst = o;
			break;
		}
	}
	if (burst == nullptr)
	{
		return;
	}
	const float r = std::max(10.f, sceneFramedRadius());
	for (const glm::vec3& at : s.rig.lockEvents())
	{
		const glm::vec3 colour = burst->dustColours[static_cast<size_t>(rnd(t, 0.f, static_cast<float>(burst->dustColours.size()) - 0.001f))];
		for (int i = 0; i < 9; ++i)
		{
			Particle p;
			p.kind = ParticleKind::Smoke;
			p.pos = at + glm::vec3(rnd(t, -0.1f, 0.1f), rnd(t, -0.05f, 0.1f), rnd(t, -0.1f, 0.1f)) * r;
			const float a = rnd(t, 0.f, 6.2831853f);
			p.vel = glm::vec3(std::cos(a), rnd(t, 0.2f, 0.8f), std::sin(a)) * (r * rnd(t, 0.4f, 0.9f));
			p.life = rnd(t, 1.8f, 2.8f);
			p.size = r * rnd(t, 0.08f, 0.14f);
			p.growth = r * 0.12f;
			p.intensity = rnd(t, 0.45f, 0.7f);
			p.colour = colour * 0.85f;
			s.particles.push_back(p);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Props and attachments

static void updateAttachments(double now)
{
	Scene& s = scene();
	Touches& t = s.touches;
	if (t.attachmentsSet)
	{
		return;
	}
	std::vector<std::string> models;
	for (const Occasion* o : t.active)
	{
		for (const auto& a : o->attachments)
		{
			models.push_back(a.model);
		}
	}
	if (!modelsReady(models))
	{
		return;
	}
	std::vector<Attachment> list;
	for (const Occasion* o : t.active)
	{
		for (const auto& a : o->attachments)
		{
			Attachment attachment = a.attachment;
			attachment.shape = s.assets.get(a.model);
			list.push_back(attachment);
		}
	}
	if (!list.empty() || !t.attachments.empty())
	{
		s.rig.setAttachments(list, now);
	}
	t.attachments = list;
	t.attachmentsSet = true;
}

static PartDraw propDraw(const iIMDShape* shape, const glm::mat4& matrix, float seed)
{
	PartDraw draw;
	draw.kind = PartKind::Body;
	draw.slot = -1;
	draw.hero = false;
	draw.shape = shape;
	draw.matrix = matrix;
	draw.anchor = glm::vec3(matrix[3]);
	draw.seed = seed;
	return draw;
}

/// How far a model reaches from its own vertical axis, in any yaw (its vertices)
static float modelReach(const iIMDShape* shape)
{
	float reach = 0.f;
	for (const iIMDShape* level = shape; level != nullptr; level = level->next.get())
	{
		for (const Vector3f& point : level->points)
		{
			reach = std::max(reach, glm::length(glm::vec2(point.x, point.z)));
		}
	}
	return reach;
}

/// A prop on the floor around the unit, moved past whatever the unit reaches as it turns, so it never cuts into it -
/// whatever the design, its turrets' aim, or the turntable's turn. `backwards`: moved away from the camera (it stays
/// where it was across the screen, rather than sliding out towards the menu), unless it stands in front of the unit
/// (that would hide it behind): then straight out, as a ring of props is
static glm::vec3 clearOfUnit(const glm::vec3& pos, float propReach, bool backwards)
{
	const Scene& s = scene();
	const float clear = s.rig.framedReach() + propReach + std::max(3.f, 0.06f * s.rig.framedRadius());
	const glm::vec2 xz(pos.x, pos.z);
	const float distance = glm::length(xz);
	if (distance >= clear)
	{
		return pos;
	}
	if (backwards)
	{
		glm::vec2 view(-s.restCamera.position.x, -s.restCamera.position.z);
		if (glm::dot(view, view) > 1e-6f)
		{
			view = glm::normalize(view);
			const float along = glm::dot(xz, view);
			const float side = glm::length(xz - along * view);
			if (side > 0.6f * clear)
			{
				const float t = std::sqrt(clear * clear - side * side) - along;
				const glm::vec2 moved = xz + std::max(0.f, t) * view;
				return glm::vec3(moved.x, pos.y, moved.y);
			}
		}
	}
	const glm::vec2 dir = (distance > 1e-3f) ? xz / distance : glm::vec2(1.f, 0.f);
	return glm::vec3(dir.x * clear, pos.y, dir.y * clear);
}

static void addProps(double now)
{
	Scene& s = scene();
	Touches& t = s.touches;
	const float r = std::max(10.f, sceneFramedRadius());
	const float time = s.minimalMotion ? 0.f : static_cast<float>(now);
	int serial = 0;
	for (const Occasion* o : t.active)
	{
		for (const PropSpec& prop : o->props)
		{
			const iIMDShape* shape = s.assets.get(prop.model);
			if (shape == nullptr)
			{
				continue;
			}
			for (int i = 0; i < prop.count; ++i, ++serial)
			{
				const float seed = static_cast<float>(serial) * 7.31f;
				glm::vec3 pos(0.f);
				float yaw = prop.yaw + hash1(seed) * 40.f - 20.f;
				bool sky = false;
				float skyScale = 1.f;
				float rising = 1.f;
				switch (prop.place)
				{
				case PropSpec::Place::PadRing:
				{
					// Around the pad's ring, leaving the front (towards the camera) clear
					const float a = glm::radians(40.f + 280.f * (static_cast<float>(i) + 0.5f) / static_cast<float>(prop.count));
					const float ring = 2.3f * r * (1.f + prop.offset.x);
					pos = glm::vec3(ring * std::sin(a), 0.f, ring * std::cos(a));
					yaw += glm::degrees(a);
					pos = clearOfUnit(pos, modelReach(shape) * prop.scale, false);
					break;
				}
				case PropSpec::Place::Floor:
					pos = glm::vec3(prop.offset.x * r, 0.f, prop.offset.z * r) + glm::vec3(static_cast<float>(i) * 0.6f * r, 0.f, 0.f);
					pos = clearOfUnit(pos, modelReach(shape) * prop.scale, true);
					break;
				case PropSpec::Place::RepairBay:
					if (!s.bay.positionValid)
					{
						continue;
					}
					pos = s.bay.position + prop.offset + glm::vec3(static_cast<float>(i) * 18.f, 0.f, 0.f);
					break;
				case PropSpec::Place::Sky:
				{
					sky = true;
					float sx = prop.offset.x + (hash1(seed + 1.f) - 0.5f) * 0.5f * static_cast<float>(prop.count > 1);
					float sy = prop.offset.y + (hash1(seed + 2.f) - 0.5f) * 0.3f * static_cast<float>(prop.count > 1);
					const float depth = prop.offset.z * (1.f + 0.4f * hash1(seed + 3.f));
					if (prop.rises)
					{
						// Far behind the studio: rising slowly from the floor into the dark, swaying, fading in
						// and out, and round again
						const float cycle = 60.f + 30.f * hash1(seed + 4.f);
						const float phase = std::fmod(time / cycle + hash1(seed + 5.f), 1.f);
						glm::vec3 base;
						if (!vignetteFloorPosition(std::clamp(sx, 0.f, 1.f), depth, base))
						{
							continue;
						}
						const float distance = glm::length(base - s.restCamera.position);
						const float height = screenHeightAt(distance) * 0.9f;
						pos = base + glm::vec3(std::sin(time * 0.35f + seed) * 0.01f * height, phase * height, 0.f);
						skyScale = distance / 400.f;
						rising = std::min(1.f, std::min(phase * 8.f, (1.f - phase) * 5.f));
					}
					else
					{
						float distance = depth;
						if (!skyPoint(sx, sy, depth, pos, &distance))
						{
							continue;
						}
						skyScale = distance / 400.f;
					}
					yaw = time * 6.f + seed * 30.f;
					break;
				}
				}
				const float scale = prop.scale * (sky ? skyScale : 1.f);
				PartDraw draw = propDraw(shape, glm::translate(pos) * glm::rotate(glm::radians(yaw), glm::vec3(0.f, 1.f, 0.f)) * glm::scale(glm::vec3(scale)), seed);
				draw.tint = prop.tint;
				draw.emissive = prop.emissive;
				draw.materialize = rising;
				if (prop.flicker > 0.f && !s.minimalMotion)
				{
					const float f = 0.82f + 0.12f * std::sin(time * 13.f + seed) + 0.06f * std::sin(time * 29.f + seed * 3.f);
					draw.emissive = glm::vec4(glm::vec3(prop.emissive) * glm::mix(1.f, f, prop.flicker), prop.emissive.a);
				}
				draw.castsShadow = !sky;
				draw.haze = sky ? 0.15f : -1.f;
				s.frame.draws.push_back(draw);
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// The update

void touchesUpdate(double now, float dt)
{
	Scene& s = scene();
	Touches& t = s.touches;
	if (!t.started || !t.enabled)
	{
		return;
	}
	if (chosenOccasion.empty() && now >= t.nextResolve)
	{
		t.nextResolve = now + RESOLVE_INTERVAL;
		resolve(now, false);
	}
	easeLook(t.look, targetLook(t), 1.f - std::exp(-dt / LOOK_EASE_SECONDS));

	if (!s.minimalMotion)
	{
		emit(now, dt);
		fireworks(now);
		lockBursts();
	}

	// Friday the 13th: a light flickers now and then
	if (t.look.flicker > 0.f && !s.minimalMotion)
	{
		if (t.nextFlicker <= 0.0)
		{
			t.nextFlicker = now + rnd(t, 0.4f, 1.6f) * static_cast<double>(t.look.flicker);
		}
		if (now >= t.nextFlicker)
		{
			t.flickerStart = now;
			t.nextFlicker = now + FLICKER_SECONDS + rnd(t, 0.4f, 1.6f) * static_cast<double>(t.look.flicker);
		}
	}
	if (t.glitchStart >= 0.0 && now > t.glitchStart + GLITCH_SECONDS)
	{
		t.glitchStart = -1.0;
	}

	updateAttachments(now);
	addProps(now);
}

void touchesRigSettings(UnitRig::Settings& settings)
{
	const Touches& t = scene().touches;
	if (!t.started || !t.enabled)
	{
		return;
	}
	for (const Occasion* o : t.active)
	{
		if (settings.sparkColours.empty() && !o->sparkColours.empty())
		{
			settings.sparkColours = o->sparkColours;
		}
		if (settings.flashColour.a <= 0.f && o->lockFlash.a > 0.f)
		{
			settings.flashColour = o->lockFlash;
		}
	}
	if (t.golden)
	{
		settings.tint = glm::vec4(kGold, 1.f);
		settings.flashColour = glm::vec4(kGold, 1.f);
		if (settings.sparkColours.empty())
		{
			settings.sparkColours = {glm::vec3(1.f, 0.85f, 0.45f), glm::vec3(1.f, 0.7f, 0.25f), glm::vec3(1.f, 0.95f, 0.7f)};
		}
	}
}

static float glitchEnvelope(double now)
{
	const Touches& t = scene().touches;
	if (t.glitchStart < 0.0 || now < t.glitchStart)
	{
		return 0.f;
	}
	const float x = static_cast<float>((now - t.glitchStart) / GLITCH_SECONDS);
	if (x >= 1.f)
	{
		return 0.f;
	}
	return std::min(1.f, x * 8.f) * std::min(1.f, (1.f - x) * 3.f);
}

void touchesApplyFrame(StudioFrame& f, size_t heroDrawsEnd)
{
	Scene& s = scene();
	Touches& t = s.touches;
	if (!t.started || !t.enabled)
	{
		return;
	}
	const float time = static_cast<float>(s.time);
	const LookMod& m = t.look;
	StudioRig& r = f.rig;
	r.keyColor *= m.key;
	r.fillColor *= m.fill;
	r.rimColor *= m.rim;
	r.skyAmbient *= m.ambient;
	r.groundAmbient *= m.ambient;
	r.beamColor *= m.beam;
	r.beamDensity *= m.beamDensity;
	r.environment *= m.environment;
	if (m.keyLift > 0.f)
	{
		r.keyDir = glm::normalize(glm::mix(r.keyDir, glm::vec3(0.f, 1.f, 0.f), m.keyLift * 0.6f));
	}
	if (m.hasHoloColour)
	{
		r.holoColor = m.holoColour;
	}
	f.fog += m.fog;
	StudioGrade& g = f.grade;
	g.exposure *= m.exposure;
	g.contrast *= m.contrast;
	g.saturation *= m.saturation;
	g.vignette *= m.vignette;
	g.tint *= m.tint;
	g.scanlines = std::max(g.scanlines, m.scanlines);

	// Holi: the lights slowly cycle through saturated colors
	if (m.hueCycle > 0.f)
	{
		const float phase = s.minimalMotion ? 0.f : time / m.hueCycle;
		const float keyLevel = glm::length(r.keyColor);
		r.keyColor = glm::mix(r.keyColor, glm::normalize(hueColour(phase) + glm::vec3(0.35f)) * keyLevel, 0.45f);
		r.rimColor = hueColour(phase + 0.33f) * (glm::length(r.rimColor) * 1.5f);
		r.beamColor = hueColour(phase + 0.66f) * glm::length(r.beamColor) * 0.9f;
	}
	// Friday the 13th: the key light stutters
	if (t.flickerStart >= 0.0 && s.time - t.flickerStart < FLICKER_SECONDS)
	{
		const float on = (hash1(std::floor(time * 24.f)) > 0.45f) ? 1.f : 0.18f;
		r.keyColor *= on;
		r.beamColor *= 0.4f + 0.6f * on;
	}

	// The moon
	for (const Occasion* o : t.active)
	{
		if (!o->moon.enabled)
		{
			continue;
		}
		SkyDisc disc;
		float distance = 0.f;
		if (skyRay(o->moon.screenX, o->moon.screenY, 6000.f, disc.pos, distance))
		{
			disc.radius = o->moon.size * screenHeightAt(distance);
			disc.colour = o->moon.colour;
			disc.haloColour = o->moon.halo;
			f.skyDiscs.push_back(disc);
		}
		break;
	}

	// A Nexus glitch: green holograms and rim, stuttering, and the image tears
	const float glitch = glitchEnvelope(s.time);
	if (glitch > 0.f)
	{
		const bool stutter = hash1(std::floor(time * 14.f) + 3.f) > 0.5f;
		g.glitch = glitch * (stutter ? 1.f : 0.3f);
		r.holoColor = kNexusGreen;
		r.rimColor = glm::mix(r.rimColor, kNexusGreen * 1.4f, glitch) * (stutter ? 1.6f : 0.5f);
		for (size_t i = 0; i < std::min(heroDrawsEnd, f.draws.size()); ++i)
		{
			if (stutter)
			{
				f.draws[i].holo = std::max(f.draws[i].holo, 0.45f * glitch);
			}
		}
	}
}

void touchesOnFullDesign(double now)
{
	Scene& s = scene();
	Touches& t = s.touches;
	(void)now;
	if (!t.started || !t.enabled)
	{
		return;
	}
	++t.fullDesigns;
	t.golden = (t.forcedId == "golden") || chance(t, t.book.surprises.golden);
	if (t.golden)
	{
		debug(LOG_INFO, "Design Bay: a golden design");
	}
	for (const Occasion* o : t.active)
	{
		if (o->teamColour >= 0)
		{
			s.teamColour = o->teamColour;
			break;
		}
	}
}

void touchesOnShowcase(double now)
{
	Scene& s = scene();
	Touches& t = s.touches;
	if (!t.started || !t.enabled || s.minimalMotion || t.glitchStart >= 0.0)
	{
		return;
	}
	if ((t.forcedId == "glitch") || chance(t, t.book.surprises.glitch))
	{
		t.glitchStart = now + rnd(t, 0.8f, 2.5f);
		debug(LOG_INFO, "Design Bay: a Nexus glitch at t=%.2f", t.glitchStart);
	}
}

bool touchesFlyby()
{
	Touches& t = scene().touches;
	if (!t.started || !t.enabled)
	{
		return false;
	}
	const bool flyby = (t.forcedId == "flyby") || chance(t, t.book.surprises.flyby);
	if (flyby)
	{
		debug(LOG_INFO, "Design Bay: a VTOL flies by at t=%.2f", scene().time);
	}
	return flyby;
}

void touchesAdjustDesign(ResolvedDesign& design, UnitParts& parts, bool fullDesign, SwapKind swap)
{
	Scene& s = scene();
	Touches& t = s.touches;
	if (!t.started || !t.enabled)
	{
		return;
	}
	const Occasion* occasion = nullptr;
	for (const Occasion* o : t.active)
	{
		if (!o->bodyModel.empty())
		{
			occasion = o;
			break;
		}
	}
	if (occasion == nullptr)
	{
		t.bodyOverride = false;
		return;
	}
	if (fullDesign)
	{
		t.bodyOverride = !occasion->bodyFirstOnly || t.fullDesigns <= 1;
	}
	else if (swap == SwapKind::Body || swap == SwapKind::Conversion || swap == SwapKind::Propulsion)
	{
		t.bodyOverride = !occasion->bodyFirstOnly && swap != SwapKind::Conversion;
	}
	const iIMDShape* body = s.assets.get(occasion->bodyModel);
	if (!t.bodyOverride || body == nullptr)
	{
		t.bodyOverride = false;
		return;
	}
	// The body is replaced, and its propulsion dropped (it sits on the pad). The turrets go on its connectors.
	parts.body = body;
	parts.propulsionLeft = nullptr;
	parts.propulsionRight = nullptr;
	parts.exhaust = nullptr;
	parts.flying = false;
	if (!occasion->bodyName.empty())
	{
		design.bodyName = gettext(occasion->bodyName.c_str());
	}
	if (!occasion->propulsionName.empty())
	{
		design.propulsionName = gettext(occasion->propulsionName.c_str());
	}
}

bool touchesHop()
{
	const Touches& t = scene().touches;
	if (!t.started || !t.enabled)
	{
		return false;
	}
	return std::any_of(t.active.begin(), t.active.end(), [](const Occasion* o) { return o->hop; });
}

glm::vec3 touchesDustColour(const glm::vec3& usual)
{
	Touches& t = scene().touches;
	if (!t.started || !t.enabled)
	{
		return usual;
	}
	for (const Occasion* o : t.active)
	{
		if (!o->dustColours.empty())
		{
			return o->dustColours[static_cast<size_t>(rnd(t, 0.f, static_cast<float>(o->dustColours.size()) - 0.001f))];
		}
	}
	return usual * t.look.dust;
}

float touchesCaptionGlitch(double now)
{
	return glitchEnvelope(now);
}

void touchesChoosePatient(ResolvedDesign& patient)
{
	Scene& s = scene();
	Touches& t = s.touches;
	s.bay.ghost = 0.f;
	s.bay.special = false;
	if (!t.started || !t.enabled)
	{
		return;
	}
	std::string model;
	for (const Occasion* o : t.active)
	{
		const PatientSpec& p = o->patient;
		if ((p.model.empty() && p.ghost <= 0.f) || !chance(t, p.chance))
		{
			continue;
		}
		model = p.model;
		s.bay.ghost = p.ghost;
		break;
	}
	const Surprises& surprises = t.book.surprises;
	if (model.empty() && !surprises.duckModel.empty() && ((t.forcedId == "duck") || chance(t, surprises.duck)))
	{
		model = surprises.duckModel;
	}
	if (model.empty() || s.assets.state(model) != AssetCache::State::Ready)
	{
		return;
	}
	ResolvedDesign replaced;
	replaced.spec = patient.spec; // (so it isn't chosen again next)
	replaced.bodyModel = model;
	patient = replaced;
	s.bay.special = true;
}

} // namespace menuscene

// ---------------------------------------------------------------------------------------------------------------
// Public API

void menuScene_SetOccasionOverride(const std::string& occasion)
{
	menuscene::forcedOccasion = occasion;
}

void menuScene_SetOccasion(const std::string& occasion)
{
	using namespace menuscene;
	if (occasion == war_getMenuSceneOccasion())
	{
		return;
	}
	war_setMenuSceneOccasion(occasion);
	if (!forcedOccasion.empty())
	{
		return; // (--menu-occasion wins, for this run)
	}
	occasionChanged = true;
	Scene& s = scene();
	if (s.touches.started)
	{
		// (resolved again on the next update, as attachments dissolve out and the new ones in)
		touchesRelease();
		s.rig.setAttachments({}, s.time);
	}
}

std::vector<std::pair<std::string, std::string>> menuScene_OccasionChoices()
{
	using namespace menuscene;
	OccasionBook book;
	book.load();
	std::vector<std::pair<std::string, std::string>> choices;
	for (const Occasion& o : book.occasions)
	{
		choices.emplace_back(o.id, o.name);
	}
	return choices;
}

bool menuScene_SetDateOverride(const std::string& value)
{
	menuscene::LocalClock clock;
	if (!menuscene::parseLocalClock(value, clock))
	{
		return false;
	}
	menuscene::setOccasionClockOverride(clock);
	return true;
}
