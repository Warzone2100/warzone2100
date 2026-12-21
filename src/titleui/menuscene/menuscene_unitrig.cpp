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
/** @file menuscene_unitrig.cpp
 * The unit rig (see menuscene_unitrig.h).
 */

#include "menuscene_unitrig.h"

#include "lib/ivis_opengl/ivisdef.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>

#include <algorithm>
#include <cmath>

namespace menuscene
{

float applyEase(Ease ease, float t)
{
	t = std::clamp(t, 0.f, 1.f);
	switch (ease)
	{
	case Ease::Linear:
		return t;
	case Ease::InOut:
		return (t < 0.5f) ? 4.f * t * t * t : 1.f - std::pow(-2.f * t + 2.f, 3.f) / 2.f;
	case Ease::Out:
		return 1.f - std::pow(1.f - t, 3.f);
	case Ease::OutBack:
	{
		const float c1 = 1.20158f;
		const float c3 = c1 + 1.f;
		return 1.f + c3 * std::pow(t - 1.f, 3.f) + c1 * std::pow(t - 1.f, 2.f);
	}
	case Ease::In:
		return t * t * t;
	}
	return t;
}

/// Critically damped follow (no overshoot, starts and stops gently)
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

/// The center of a part's model (model space)
static glm::vec3 partAnchor(const PartInstance& part)
{
	const iIMDShape* shape = part.shape;
	if (!shape)
	{
		return glm::vec3(0.f);
	}
	return 0.5f * (glm::vec3(shape->min.x, shape->min.y, shape->min.z) + glm::vec3(shape->max.x, shape->max.y, shape->max.z));
}

float UnitRig::randomFloat(float lo, float hi)
{
	ASSERT_OR_RETURN(lo, m_rng != nullptr, "UnitRig: no random source");
	std::uniform_real_distribution<float> dist(lo, hi);
	return dist(*m_rng);
}

void UnitRig::clear()
{
	m_unit = UnitParts();
	m_assembly = Assembly();
	m_hasUnit = false;
	m_parts.clear();
	m_turrets.clear();
	m_framedValid = false;
	m_hover.set(0.f);
	m_engines.set(0.f);
	m_prevEngines = 0.f;
	m_lift = 0.f;
	m_explode.set(0.f);
	m_hoverBob.set(0.f);
	m_lockEvents.clear();
	m_surfaceAnchors.clear();
	m_attachments.clear();
	m_hologram = Hologram();
	// The turntable turns freely again (a scene put away while it was settled would otherwise keep it held)
	m_turntableSettling = false;
	m_settleYaw.set(m_turntable);
}

void UnitRig::setHologram(const UnitParts& unit, double now, double seconds)
{
	const bool none = unit.empty() && unit.turrets.empty();
	if (none)
	{
		m_hologram.visible.retarget(0.f, now, seconds, Ease::Out);
		return;
	}
	m_hologram.unit = unit;
	m_hologram.assembly = computeAssembly(unit);
	m_hologram.parts = partsOf(unit);
	for (auto& part : m_hologram.parts)
	{
		// (its flicker's phase, fixed per part rather than drawn from the scene's random sequence)
		part.seed = 17.3f * static_cast<float>(part.slot) + 5.1f * static_cast<float>(part.kind) + 2.f;
	}
	m_hologram.visible.retarget(1.f, now, seconds, Ease::InOut);
}

bool UnitRig::unitHas(const PartInstance& part) const
{
	for (const auto& p : m_parts)
	{
		if (!p.leaving && p.kind == part.kind && p.slot == part.slot && p.shape == part.shape)
		{
			return true;
		}
	}
	return false;
}

bool UnitRig::hologramReplaces(const PartInstance& part) const
{
	if (m_hologram.visible.value <= 0.f || part.leaving)
	{
		return false;
	}
	for (const auto& h : m_hologram.parts)
	{
		if (h.kind == part.kind && h.slot == part.slot)
		{
			return h.shape != part.shape;
		}
	}
	return true;
}

void UnitRig::buildHologramDraws(double now, const glm::mat4& base, std::vector<PartDraw>& out) const
{
	const float visible = m_hologram.visible.value;
	if (visible <= 0.001f)
	{
		return;
	}
	for (const auto& part : m_hologram.parts)
	{
		if (unitHas(part))
		{
			continue;
		}
		glm::mat4 local(1.f);
		if (part.kind == PartKind::Mount || part.kind == PartKind::Turret)
		{
			const size_t slot = static_cast<size_t>(part.slot);
			if (slot >= m_hologram.assembly.turrets.size())
			{
				continue;
			}
			// (the hologram's turret looks where the unit's does)
			const bool aimed = slot < m_turrets.size();
			glm::mat4 mountMatrix, turretMatrix;
			turretMatrices(m_hologram.assembly.turrets[slot], m_hologram.assembly.turrets[slot].bodyConnector,
				aimed ? m_turrets[slot].yaw.value : 0.f, aimed ? m_turrets[slot].pitch.value : 0.f, mountMatrix, turretMatrix, part.inverted);
			local = (part.kind == PartKind::Mount) ? mountMatrix : turretMatrix;
		}
		PartDraw draw;
		draw.kind = part.kind;
		draw.slot = part.slot;
		draw.turretKind = part.turretKind;
		draw.shape = part.shape;
		draw.matrix = glm::translate(explodeVector(part) * m_explode.value) * base * local;
		draw.anchor = glm::vec3(draw.matrix * glm::vec4(partAnchor(part), 1.f));
		draw.materialize = visible;
		draw.alpha = 0.8f;
		draw.seed = part.seed;
		draw.castsShadow = false;
		draw.leaving = true; // (never labeled)
		// The arrivals' hologram, not quite stable
		float holo = 1.f;
		if (!m_settings.minimalMotion)
		{
			const float phase = static_cast<float>(now) + part.seed;
			const float f = std::sin(phase * 7.3f) + std::sin(phase * 13.1f + 1.f);
			holo = (f > 1.5f) ? 0.55f : 1.f;
		}
		draw.holo = holo;
		out.push_back(draw);
	}
}

/// Where a ray first meets a shape's triangles (model space, either side): the distance along `dir`, or < 0
static float rayHit(const iIMDShape* shape, const glm::vec3& origin, const glm::vec3& dir)
{
	float best = -1.f;
	for (const iIMDPoly& poly : shape->polys)
	{
		if (poly.pindex[0] >= shape->points.size() || poly.pindex[1] >= shape->points.size() || poly.pindex[2] >= shape->points.size())
		{
			continue;
		}
		const Vector3f& pa = shape->points[poly.pindex[0]];
		const Vector3f& pb = shape->points[poly.pindex[1]];
		const Vector3f& pc = shape->points[poly.pindex[2]];
		const glm::vec3 a(pa.x, pa.y, pa.z), b(pb.x, pb.y, pb.z), c(pc.x, pc.y, pc.z);
		// (Moller-Trumbore)
		const glm::vec3 e1 = b - a, e2 = c - a;
		const glm::vec3 p = glm::cross(dir, e2);
		const float det = glm::dot(e1, p);
		if (std::abs(det) < 1e-6f)
		{
			continue;
		}
		const float inv = 1.f / det;
		const glm::vec3 s = origin - a;
		const float u = glm::dot(s, p) * inv;
		if (u < 0.f || u > 1.f)
		{
			continue;
		}
		const glm::vec3 q = glm::cross(s, e1);
		const float v = glm::dot(dir, q) * inv;
		if (v < 0.f || u + v > 1.f)
		{
			continue;
		}
		const float t = glm::dot(e2, q) * inv;
		if (t > 0.f && (best < 0.f || t < best))
		{
			best = t;
		}
	}
	return best;
}

/// A point on a part's surface, through a spot across its bounds (see AttachAnchor). On top: straight down onto it.
/// On the front (or back): the face's furthest point within a band of heights around the spot, so it lands on the
/// tip of a wedge or the edge of a slope rather than in a recess. Falls back towards the middle where a ray misses
/// (a gap in the mesh), and to the bounds if they all do.
static glm::vec3 surfacePoint(const iIMDShape* shape, AttachAnchor anchor, const glm::vec2& at)
{
	const glm::vec3 lo(shape->min.x, shape->min.y, shape->min.z);
	const glm::vec3 hi(shape->max.x, shape->max.y, shape->max.z);
	const glm::vec3 mid = 0.5f * (lo + hi);
	const glm::vec3 half = 0.5f * (hi - lo);
	const bool face = (anchor == AttachAnchor::BodyFront || anchor == AttachAnchor::BodyBack);
	for (float shrink : {1.f, 0.75f, 0.5f, 0.25f, 0.f})
	{
		const glm::vec2 spot(at.x * shrink, 0.5f + (at.y - 0.5f) * shrink);
		if (face)
		{
			const float dirZ = (anchor == AttachAnchor::BodyFront) ? 1.f : -1.f;
			const float startZ = (anchor == AttachAnchor::BodyFront) ? lo.z - 10.f : hi.z + 10.f;
			float best = -1.f;
			glm::vec3 bestPoint(0.f);
			for (float band : {0.f, -0.1f, 0.1f, -0.2f, 0.2f})
			{
				const float up = std::clamp(spot.y + band, 0.05f, 0.95f);
				const glm::vec3 origin(mid.x + spot.x * half.x, lo.y + up * (hi.y - lo.y), startZ);
				const float t = rayHit(shape, origin, glm::vec3(0.f, 0.f, dirZ));
				if (t >= 0.f && (best < 0.f || t < best - 0.5f))
				{
					best = t;
					bestPoint = origin + glm::vec3(0.f, 0.f, dirZ * t);
				}
			}
			if (best >= 0.f)
			{
				return bestPoint;
			}
			continue;
		}
		const glm::vec3 origin(mid.x + spot.x * half.x, hi.y + 10.f, lo.z + spot.y * (hi.z - lo.z));
		const float t = rayHit(shape, origin, glm::vec3(0.f, -1.f, 0.f));
		if (t >= 0.f)
		{
			return origin + glm::vec3(0.f, -t, 0.f);
		}
	}
	switch (anchor)
	{
	case AttachAnchor::BodyFront: return glm::vec3(mid.x, mid.y, lo.z);
	case AttachAnchor::BodyBack: return glm::vec3(mid.x, mid.y, hi.z);
	default: return glm::vec3(mid.x, hi.y, mid.z);
	}
}

glm::vec3 UnitRig::surfaceAnchor(const iIMDShape* shape, AttachAnchor anchor, const glm::vec2& at)
{
	// (models only change when the model cache is cleared, and then the director clears the rig, and this with it)
	for (const SurfaceAnchor& known : m_surfaceAnchors)
	{
		if (known.shape == shape && known.anchor == anchor && known.at == at)
		{
			return known.point;
		}
	}
	if (m_surfaceAnchors.size() >= 64)
	{
		m_surfaceAnchors.clear(); // (a long session through many designs: start over rather than grow)
	}
	SurfaceAnchor found;
	found.shape = shape;
	found.anchor = anchor;
	found.at = at;
	found.point = surfacePoint(shape, anchor, at);
	m_surfaceAnchors.push_back(found);
	return found.point;
}

void UnitRig::setAttachments(const std::vector<Attachment>& attachments, double now, double seconds)
{
	auto same = [](const Attachment& a, const Attachment& b) {
		return a.shape == b.shape && a.anchor == b.anchor && a.connector == b.connector && a.offset == b.offset;
	};
	// Gone: dissolve out
	for (auto& instance : m_attachments)
	{
		const bool kept = std::any_of(attachments.begin(), attachments.end(), [&](const Attachment& a) { return same(a, instance.spec); });
		if (!kept && !instance.removing)
		{
			instance.removing = true;
			instance.visible.retarget(0.f, now, seconds, Ease::InOut);
		}
	}
	// New: dissolve in (changed placement or look: updated in place)
	for (const Attachment& a : attachments)
	{
		auto it = std::find_if(m_attachments.begin(), m_attachments.end(), [&](const AttachmentInstance& i) { return same(a, i.spec); });
		if (it != m_attachments.end())
		{
			it->spec = a;
			if (it->removing)
			{
				it->removing = false;
				it->visible.retarget(1.f, now, seconds, Ease::InOut);
			}
			continue;
		}
		AttachmentInstance instance;
		instance.spec = a;
		instance.visible.set(0.f);
		instance.visible.tweenTo(1.f, now, seconds, Ease::InOut);
		m_attachments.push_back(instance);
	}
}

void UnitRig::buildAttachmentDraws(double now, std::vector<PartDraw>& out, size_t firstDraw)
{
	for (auto& instance : m_attachments)
	{
		instance.visible.update(now);
	}
	m_attachments.erase(std::remove_if(m_attachments.begin(), m_attachments.end(), [](const AttachmentInstance& i) {
		return i.removing && i.visible.value <= 0.001f;
	}), m_attachments.end());

	const size_t partDraws = out.size();
	for (const auto& instance : m_attachments)
	{
		const Attachment& a = instance.spec;
		if (a.shape == nullptr || instance.visible.value <= 0.001f)
		{
			continue;
		}
		// Its part: the one on show (not one leaving)
		PartKind kind = PartKind::Body;
		if (a.anchor == AttachAnchor::WeaponTip)
		{
			kind = PartKind::Turret;
		}
		else if (a.anchor == AttachAnchor::MountTop)
		{
			kind = PartKind::Mount;
		}
		const PartDraw* parent = nullptr;
		for (size_t i = firstDraw; i < partDraws; ++i)
		{
			const PartDraw& d = out[i];
			if (!d.leaving && d.kind == kind && d.slot == 0)
			{
				parent = &out[i];
				break;
			}
		}
		if (parent == nullptr && a.anchor == AttachAnchor::MountTop)
		{
			for (size_t i = firstDraw; i < partDraws && parent == nullptr; ++i)
			{
				parent = (!out[i].leaving && out[i].kind == PartKind::Turret && out[i].slot == 0) ? &out[i] : nullptr;
			}
		}
		if (parent == nullptr || parent->shape == nullptr)
		{
			continue;
		}
		const iIMDShape* ps = parent->shape;
		const glm::vec3 lo(ps->min.x, ps->min.y, ps->min.z);
		const glm::vec3 hi(ps->max.x, ps->max.y, ps->max.z);
		const glm::vec3 mid = 0.5f * (lo + hi);
		glm::vec3 anchor = mid;
		switch (a.anchor)
		{
		case AttachAnchor::BodyFront:
		case AttachAnchor::BodyTop:
		case AttachAnchor::BodyBack:
		case AttachAnchor::MountTop:
			// (on the part's own surface: a body's top is rarely flat, and its bounds' corners are in the air)
			anchor = surfaceAnchor(ps, a.anchor, a.at);
			break;
		case AttachAnchor::WeaponTip:
			anchor = !ps->connectors.empty() ? glm::vec3(ps->connectors[0].xzy()) : glm::vec3(mid.x, mid.y, lo.z);
			break;
		case AttachAnchor::Connector:
			if (a.connector >= 0 && static_cast<size_t>(a.connector) < ps->connectors.size())
			{
				anchor = glm::vec3(ps->connectors[static_cast<size_t>(a.connector)].xzy());
			}
			break;
		}
		float scale = a.scale;
		if (a.fit)
		{
			// (a medium body is ~36 wide: a Viper gets smaller antlers than a Python)
			scale *= std::clamp((hi.x - lo.x) / 36.f, 0.65f, 1.4f);
		}
		PartDraw draw = *parent;
		draw.attachment = true;
		draw.shape = a.shape;
		const float phase = static_cast<float>(now) * 1.3f + static_cast<float>(&instance - m_attachments.data()) * 2.1f;
		const glm::vec3 bob(0.f, m_settings.minimalMotion ? 0.f : a.bob * std::sin(phase), 0.f);
		draw.matrix = parent->matrix * glm::translate(anchor + a.offset * scale + bob)
			* glm::rotate(glm::radians(a.yaw), glm::vec3(0.f, 1.f, 0.f))
			* glm::rotate(glm::radians(a.pitch), glm::vec3(1.f, 0.f, 0.f))
			* glm::scale(glm::vec3(scale));
		draw.anchor = glm::vec3(draw.matrix * glm::vec4(0.f, 0.f, 0.f, 1.f));
		draw.materialize = parent->materialize * instance.visible.value;
		draw.castsShadow = parent->castsShadow && instance.visible.value > 0.5f;
		draw.tint = (a.tint.a > 0.f) ? a.tint : parent->tint;
		draw.emissive = a.emissive;
		if (a.holo > 0.f)
		{
			float holo = a.holo;
			if (a.flicker && !m_settings.minimalMotion)
			{
				// (a hologram that isn't quite stable)
				const float f = std::sin(phase * 7.3f) + std::sin(phase * 13.1f + 1.f);
				holo *= (f > 1.4f) ? 0.35f : 1.f;
			}
			draw.holo = std::max(draw.holo, holo);
			draw.castsShadow = false;
		}
		out.push_back(draw);
	}
}

float UnitRig::landedHeight() const
{
	// (resting on whatever hangs lowest under it)
	return std::max(0.f, -m_assembly.lowest);
}

float UnitRig::hoverHeight() const
{
	return landedHeight() + std::max(16.f, 0.45f * radius());
}

float UnitRig::radius() const
{
	return std::max(10.f, m_assembly.radius);
}

namespace
{
/// With no unit yet, and none framed before: a typical one's size (most frame at 45-60) and center height
constexpr float DEFAULT_FRAMED_RADIUS = 50.f;
constexpr float DEFAULT_FRAMED_CENTER_Y = 25.f;
}

float UnitRig::framedRadius() const
{
	if (m_framedValid)
	{
		return std::max(10.f, m_framedRadius);
	}
	if (!m_hasUnit)
	{
		return (m_restRadius > 0.f) ? m_restRadius : DEFAULT_FRAMED_RADIUS;
	}
	return radius();
}

float UnitRig::framedReach() const
{
	return m_framedValid ? m_framedReach : m_assembly.reach;
}

float UnitRig::framedCenterY() const
{
	if (m_framedValid)
	{
		return m_framedCenterY;
	}
	if (!m_hasUnit)
	{
		return (m_restRadius > 0.f) ? m_restCenterY : DEFAULT_FRAMED_CENTER_Y;
	}
	return m_assembly.center.y;
}

void UnitRig::updateFramedSize(float dt)
{
	const float targetRadius = radius();
	const float targetCenterY = m_assembly.center.y + m_hover.target();
	if (!m_hasUnit && m_restRadius > 0.f)
	{
		// No unit: hold the last framing (the next unit's eases in from it)
		m_framedRadius = m_restRadius;
		m_framedCenterY = m_restCenterY;
		m_framedReach = m_assembly.reach;
		m_framedReachVelocity = 0.f;
		m_framedRadiusVelocity = 0.f;
		m_framedCenterVelocity = 0.f;
		m_framedValid = true;
		return;
	}
	if (!m_framedValid || !m_hasUnit)
	{
		m_framedRadius = targetRadius;
		m_framedCenterY = targetCenterY;
		m_framedReach = m_assembly.reach;
		m_framedReachVelocity = 0.f;
		m_framedRadiusVelocity = 0.f;
		m_framedCenterVelocity = 0.f;
		m_framedValid = m_hasUnit;
		return;
	}
	// Settles in about a second
	m_framedRadius = smoothDamp(m_framedRadius, targetRadius, m_framedRadiusVelocity, 0.35f, dt);
	m_framedCenterY = smoothDamp(m_framedCenterY, targetCenterY, m_framedCenterVelocity, 0.35f, dt);
	const float targetReach = m_assembly.reach;
	m_framedReach = smoothDamp(m_framedReach, targetReach, m_framedReachVelocity, (targetReach > m_framedReach) ? 0.15f : 0.6f, dt);
	m_restRadius = std::max(10.f, m_framedRadius);
	m_restCenterY = m_framedCenterY;
}

/// The exploded-view offset of a part (world space, at explode = 1)
glm::vec3 UnitRig::explodeVector(const PartInstance& part) const
{
	const float r = framedRadius();
	switch (part.kind)
	{
	case PartKind::Propulsion: return glm::vec3(0.f);
	case PartKind::Body: return glm::vec3(0.f, 0.55f * r, 0.f);
	// (a VTOL's turrets hang under it, so they drop below the body, and the whole VTOL rises to make room)
	case PartKind::Mount: return part.inverted ? glm::vec3(0.f, -0.35f * r, 0.f) : glm::vec3(0.f, 1.0f * r, 0.f);
	case PartKind::Turret: return part.inverted ? glm::vec3(0.f, -0.62f * r, 0.f) : glm::vec3(0.f, 1.38f * r, 0.f);
	}
	return glm::vec3(0.f);
}

/// Where a part comes from (or goes to), relative to its place
glm::vec3 UnitRig::travelVector(const PartInstance& part, bool arriving, bool fullAssembly) const
{
	const float r = radius();
	const glm::vec3 right = m_screenRight;
	const glm::vec3 up(0.f, 1.f, 0.f);
	if (part.inverted)
	{
		// A VTOL's turrets come in from the side and below (and leave the same way)
		return arriving ? right * 2.4f * r - up * 0.5f * r : -right * 2.4f * r - up * 0.3f * r;
	}
	switch (part.kind)
	{
	case PartKind::Propulsion:
		return arriving ? -right * 2.8f * r : right * 2.8f * r;
	case PartKind::Body:
		if (fullAssembly)
		{
			return arriving ? up * 2.4f * r : up * 1.2f * r;
		}
		return arriving ? right * 2.6f * r + up * 0.4f * r : -right * 2.6f * r + up * 0.4f * r;
	case PartKind::Mount:
		return arriving ? up * 2.6f * r : up * 2.4f * r + right * 1.1f * r;
	case PartKind::Turret:
		return arriving ? up * 3.0f * r : up * 2.8f * r + right * 1.3f * r;
	}
	return glm::vec3(0.f);
}

void UnitRig::beginArrival(PartInstance& part, double now, double delay, bool fullAssembly, bool inPlace)
{
	const double tempo = m_settings.tempo;
	const double start = now + delay * tempo;
	const double duration = 0.95 * tempo;
	const bool minimal = m_settings.minimalMotion;
	if (m_arrival == ArrivalStyle::Fabricate && !minimal)
	{
		// Built in place: a plane rises through it, the built part solid below, a ghost of the rest above
		const double build = 1.15 * tempo;
		part.offset.set(glm::vec3(0.f));
		part.materialize.set(1.f);
		part.holo.set(0.f);
		part.alpha.set(1.f);
		part.spin.set(0.f);
		part.fabricating = true;
		part.build.set(0.f);
		part.build.tweenTo(1.f, start, build, Ease::InOut);
		part.build.start = start;
		part.lockPending = true;
		part.lockAt = start + build;
		part.seed = randomFloat(0.f, 64.f);
		return;
	}
	part.fabricating = false;
	part.build.set(1.f);
	const glm::vec3 from = (inPlace || minimal) ? glm::vec3(0.f) : travelVector(part, true, fullAssembly);
	part.offset.set(from);
	part.offset.tweenTo(glm::vec3(0.f), start, duration, Ease::OutBack);
	part.offset.start = start; // (tweenTo starts "now", so delay it)
	part.materialize.set(0.f);
	part.materialize.tweenTo(1.f, start + 0.1 * tempo, (minimal ? 1.2 : 0.75) * tempo, Ease::InOut);
	part.materialize.start = start + 0.1 * tempo;
	part.holo.set(1.f);
	part.holo.tweenTo(0.f, start + 0.35 * tempo, (minimal ? 1.2 : 0.8) * tempo, Ease::InOut);
	part.holo.start = start + 0.35 * tempo;
	part.alpha.set(1.f);
	part.spin.set((!minimal && !inPlace && (part.kind == PartKind::Mount || part.kind == PartKind::Turret)) ? 90.f : 0.f);
	if (part.spin.value != 0.f)
	{
		part.spin.tweenTo(0.f, start, duration, Ease::Out);
		part.spin.start = start;
	}
	part.lockPending = true;
	part.lockAt = start + duration * 0.82;
	part.seed = randomFloat(0.f, 64.f);
}

void UnitRig::beginDeparture(PartInstance& part, double now, bool fullAssembly, bool inPlace)
{
	const double tempo = m_settings.tempo;
	part.leaving = true;
	part.lockPending = false;
	const double duration = 0.8 * tempo;
	if (!inPlace && !m_settings.minimalMotion)
	{
		part.offset.tweenTo(part.offset.value + travelVector(part, false, fullAssembly), now, duration, Ease::In);
	}
	part.holo.tweenTo(1.f, now, 0.35 * tempo, Ease::Out);
	part.materialize.tweenTo(0.f, now + 0.15 * tempo, duration - 0.1 * tempo, Ease::InOut);
	part.removeAt = now + duration + 0.1 * tempo;
}

/// Every (kind, slot, model) the unit draws
std::vector<PartInstance> UnitRig::partsOf(const UnitParts& unit) const
{
	std::vector<PartInstance> parts;
	auto add = [&parts, &unit](PartKind kind, int slot, const iIMDShape* shape, TurretKind turretKind) {
		if (shape == nullptr)
		{
			return;
		}
		PartInstance part;
		part.kind = kind;
		part.slot = slot;
		part.turretKind = turretKind;
		part.inverted = unit.flying && (kind == PartKind::Mount || kind == PartKind::Turret);
		part.shape = shape;
		parts.push_back(part);
	};
	add(PartKind::Propulsion, 0, unit.propulsionLeft, TurretKind::Weapon);
	add(PartKind::Propulsion, 1, unit.propulsionRight, TurretKind::Weapon);
	add(PartKind::Body, 0, unit.body, TurretKind::Weapon);
	if (unit.body != nullptr)
	{
		for (size_t i = 0; i < unit.turrets.size(); ++i)
		{
			add(PartKind::Mount, static_cast<int>(i), unit.turrets[i].mount, unit.turrets[i].kind);
			add(PartKind::Turret, static_cast<int>(i), unit.turrets[i].turret, unit.turrets[i].kind);
		}
	}
	return parts;
}

void UnitRig::syncTurrets(double now, bool tween)
{
	const size_t count = m_assembly.turrets.size();
	if (m_turrets.size() < count)
	{
		m_turrets.resize(count);
		for (size_t i = 0; i < count; ++i)
		{
			if (!tween || m_turrets[i].connector.value == glm::vec3(0.f))
			{
				m_turrets[i].connector.set(m_assembly.turrets[i].bodyConnector);
			}
		}
	}
	for (size_t i = 0; i < count; ++i)
	{
		m_turrets[i].kind = (i < m_unit.turrets.size()) ? m_unit.turrets[i].kind : TurretKind::Weapon;
		if (tween)
		{
			m_turrets[i].connector.tweenTo(m_assembly.turrets[i].bodyConnector, now, 0.9 * m_settings.tempo, Ease::InOut);
		}
		else
		{
			m_turrets[i].connector.set(m_assembly.turrets[i].bodyConnector);
		}
	}
}

void UnitRig::assemble(const UnitParts& unit, double now)
{
	m_unit = unit;
	m_assembly = computeAssembly(m_unit);
	m_hasUnit = true;
	m_parts = partsOf(m_unit);
	m_turrets.clear();
	syncTurrets(now, false);

	// A VTOL assembles in the air and lights its engines once its lift pods lock on (unless it is to stay landed)
	const double tempo = m_settings.tempo;
	const bool airborne = airborneWanted();
	m_hover.set(m_unit.flying ? (airborne ? hoverHeight() : landedHeight()) : 0.f);
	m_engines.set(0.f);
	if (airborne)
	{
		m_engines.tweenTo(1.f, now + 0.75 * tempo, 0.5 * tempo, Ease::InOut);
	}

	// Staggered arrivals: propulsion, body, then the turrets
	for (auto& part : m_parts)
	{
		double delay = 0.0;
		switch (part.kind)
		{
		case PartKind::Propulsion: delay = 0.0; break;
		case PartKind::Body: delay = 0.45; break;
		case PartKind::Mount: delay = 0.95 + 0.18 * part.slot; break;
		case PartKind::Turret: delay = 1.2 + 0.18 * part.slot; break;
		}
		beginArrival(part, now, delay, true, false);
	}
}

void UnitRig::swapTo(const UnitParts& unit, double now, bool morphPropulsion)
{
	const bool wasFlying = m_unit.flying;
	m_unit = unit;
	m_assembly = computeAssembly(m_unit);
	m_hasUnit = true;

	const double tempo = m_settings.tempo;
	if (m_unit.flying && !wasFlying)
	{
		// Converted into a VTOL: the engines light once the lift pods are on, then it lifts off
		if (airborneWanted())
		{
			m_engines.tweenTo(1.f, now + 0.6 * tempo, 0.5 * tempo, Ease::InOut);
			m_hover.tweenTo(hoverHeight(), now + 0.9 * tempo, 1.3 * tempo, Ease::InOut);
		}
		else
		{
			m_hover.tweenTo(landedHeight(), now, 0.6 * tempo, Ease::InOut);
		}
	}
	else if (!m_unit.flying && wasFlying)
	{
		// Converted back: the engines die down and it settles onto its new propulsion
		m_engines.tweenTo(0.f, now + 0.2 * tempo, 0.6 * tempo, Ease::InOut);
		m_hover.tweenTo(0.f, now + 0.3 * tempo, 1.1 * tempo, Ease::InOut);
	}
	else if (m_unit.flying)
	{
		// (a different body or weapon: a different height)
		m_hover.tweenTo(airborneWanted() ? hoverHeight() : landedHeight(), now, 0.9 * tempo, Ease::InOut);
	}
	std::vector<PartInstance> wanted = partsOf(m_unit);

	// Parts that are no longer wanted leave
	for (auto& part : m_parts)
	{
		if (part.leaving)
		{
			continue;
		}
		const bool kept = std::any_of(wanted.begin(), wanted.end(), [&part](const PartInstance& w) {
			// (the same model hung under a VTOL is a different part: a converted Lancer flips under the body)
			return w.kind == part.kind && w.slot == part.slot && w.shape == part.shape && w.inverted == part.inverted;
		});
		if (!kept)
		{
			const bool inPlace = morphPropulsion && part.kind == PartKind::Propulsion;
			beginDeparture(part, now, false, inPlace);
		}
	}
	// New parts arrive
	for (auto& w : wanted)
	{
		const bool have = std::any_of(m_parts.begin(), m_parts.end(), [&w](const PartInstance& p) {
			return !p.leaving && p.kind == w.kind && p.slot == w.slot && p.shape == w.shape && p.inverted == w.inverted;
		});
		if (!have)
		{
			const bool inPlace = morphPropulsion && w.kind == PartKind::Propulsion;
			beginArrival(w, now, inPlace ? 0.25 : 0.35, false, inPlace);
			m_parts.push_back(w);
		}
	}
	// Turrets follow the new body's connectors
	syncTurrets(now, true);
}

void UnitRig::departAll(double now, bool inPlace)
{
	for (auto& part : m_parts)
	{
		beginDeparture(part, now, true, inPlace);
	}
}

void UnitRig::settle(double now, double seconds)
{
	for (auto& part : m_parts)
	{
		if (part.leaving)
		{
			part.alpha.tweenTo(0.f, now, 0.3, Ease::Out);
			part.removeAt = std::min(part.removeAt, now + 0.32);
			continue;
		}
		part.offset.tweenTo(glm::vec3(0.f), now, seconds, Ease::InOut);
		// (a part still waiting for its turn is built now, rather than when its turn comes)
		if (part.fabricating)
		{
			part.build.tweenTo(1.f, now, seconds * 0.6, Ease::Out);
		}
		part.materialize.tweenTo(1.f, now, seconds * 0.6, Ease::Out);
		part.holo.tweenTo(0.f, now, seconds * 0.6, Ease::Out);
		part.alpha.tweenTo(1.f, now, seconds * 0.6, Ease::Out);
		part.spin.tweenTo(0.f, now, seconds, Ease::InOut);
		part.lockPending = false;
	}
	for (auto& turret : m_turrets)
	{
		turret.yaw.tweenTo(0.f, now, seconds, Ease::InOut);
		turret.pitch.tweenTo(0.f, now, seconds, Ease::InOut);
	}
	syncTurrets(now, true);
	m_explode.tweenTo(0.f, now, seconds, Ease::InOut);

	// Ease the turntable to the nearest hero angle (a three-quarter view)
	const float heroAngles[] = {32.f, -32.f + 360.f};
	float current = std::fmod(m_turntable, 360.f);
	if (current < 0.f)
	{
		current += 360.f;
	}
	float bestDelta = 1e9f;
	for (float hero : heroAngles)
	{
		float delta = hero - current;
		while (delta > 180.f) { delta -= 360.f; }
		while (delta < -180.f) { delta += 360.f; }
		if (std::abs(delta) < std::abs(bestDelta))
		{
			bestDelta = delta;
		}
	}
	m_settleYaw.set(current);
	m_settleYaw.tweenTo(current + bestDelta, now, seconds * 1.4, Ease::InOut);
	m_turntable = current;
	m_turntableSettling = true;

	// A VTOL lands on the pad, then its engines go off
	if (m_unit.flying)
	{
		m_hover.tweenTo(landedHeight(), now, seconds * 1.6, Ease::InOut);
		m_engines.tweenTo(0.f, now + seconds * 1.1, 0.5, Ease::InOut);
	}
}

void UnitRig::faceHeading(float degrees, double now, double seconds)
{
	float current = std::fmod(m_turntable, 360.f);
	float delta = std::fmod(degrees - current, 360.f);
	while (delta > 180.f) { delta -= 360.f; }
	while (delta < -180.f) { delta += 360.f; }
	m_settleYaw.set(current);
	m_settleYaw.tweenTo(current + delta, now, seconds, Ease::InOut);
	m_turntable = (seconds <= 0.0) ? current + delta : current;
	m_turntableSettling = true;
}

void UnitRig::setPosition(const glm::vec3& position, double now, double seconds)
{
	m_position.tweenTo(position, now, seconds, Ease::InOut);
}

void UnitRig::stopSettling(double now)
{
	m_turntableSettling = false;
	// A VTOL takes off again: engines first, then up
	if (airborneWanted())
	{
		const double tempo = m_settings.tempo;
		m_engines.tweenTo(1.f, now, 0.5 * tempo, Ease::InOut);
		m_hover.tweenTo(hoverHeight(), now + 0.45 * tempo, 1.4 * tempo, Ease::InOut);
	}
}

void UnitRig::setExplode(float target, double now, double seconds, Ease ease)
{
	m_explode.tweenTo(target, now, seconds, ease);
}

void UnitRig::flashSeated(double now, float amount, double seconds)
{
	for (auto& part : m_parts)
	{
		if (!part.leaving && part.kind != PartKind::Propulsion)
		{
			part.flash.set(amount);
			part.flash.tweenTo(0.f, now, seconds, Ease::Out);
		}
	}
}

void UnitRig::setHoverBob(float amplitude, double now, double seconds)
{
	m_hoverBob.retarget(amplitude, now, seconds, Ease::InOut);
}

void UnitRig::updateTurrets(double now, bool aiming, bool home)
{
	const double tempo = m_settings.tempo;
	for (auto& turret : m_turrets)
	{
		if (aiming && now >= turret.nextAim && turret.kind == TurretKind::Sensor)
		{
			// A sensor sweeps slowly from side to side, level
			const float side = (turret.yaw.target() > 0.f) ? -1.f : 1.f;
			const double seconds = randomFloat(4.0f, 5.5f) * tempo;
			turret.yaw.tweenTo(side * randomFloat(55.f, 75.f), now, seconds, Ease::InOut);
			turret.pitch.tweenTo(0.f, now, 0.6 * tempo, Ease::InOut);
			turret.nextAim = now + seconds + randomFloat(0.2f, 0.8f) * tempo;
		}
		else if (aiming && now >= turret.nextAim)
		{
			turret.yaw.tweenTo(randomFloat(-55.f, 55.f), now, randomFloat(1.0f, 1.6f) * tempo, Ease::InOut);
			turret.pitch.tweenTo(randomFloat(-2.f, 10.f), now, 1.2 * tempo, Ease::InOut);
			turret.nextAim = now + randomFloat(2.4f, 4.0f) * tempo;
		}
		else if (!aiming && home && (turret.yaw.target() != 0.f || turret.pitch.target() != 0.f))
		{
			turret.yaw.tweenTo(0.f, now, 0.9 * tempo, Ease::InOut);
			turret.pitch.tweenTo(0.f, now, 0.9 * tempo, Ease::InOut);
			turret.nextAim = now + 1.5 * tempo;
		}
		turret.connector.update(now);
		turret.yaw.update(now);
		turret.pitch.update(now);
	}
}

void UnitRig::update(double now, float dt, float spinDegrees, bool aimTurrets, bool turretsHome)
{
	// Turntable
	if (m_turntableSettling)
	{
		m_settleYaw.update(now);
		m_turntable = m_settleYaw.value;
	}
	else
	{
		m_turntable += spinDegrees;
	}
	m_turntable = std::fmod(m_turntable, 360.f);

	// (switched to minimal motion while flying: land)
	if (m_unit.flying && m_settings.minimalMotion && m_engines.target() > 0.f)
	{
		m_engines.tweenTo(0.f, now, 0.5, Ease::InOut);
		m_hover.tweenTo(landedHeight(), now, 0.8, Ease::InOut);
	}
	m_explode.update(now);
	m_hologram.visible.update(now);
	if (m_hologram.visible.value <= 0.f && m_hologram.visible.target() <= 0.f)
	{
		m_hologram.parts.clear();
	}
	m_hoverBob.update(now);
	m_position.update(now);
	m_hover.update(now);
	m_engines.update(now);
	for (auto& part : m_parts)
	{
		part.offset.update(now);
		part.materialize.update(now);
		part.holo.update(now);
		part.alpha.update(now);
		part.flash.update(now);
		part.spin.update(now);
		part.build.update(now);
		if (part.fabricating && now >= part.build.start && part.build.value >= 1.f)
		{
			part.fabricating = false;
		}
	}
	m_parts.erase(std::remove_if(m_parts.begin(), m_parts.end(), [now](const PartInstance& p) {
		return p.leaving && now >= p.removeAt;
	}), m_parts.end());

	// (a VTOL's weapons face forward)
	updateTurrets(now, aimTurrets && !m_unit.flying, turretsHome);
	updateFramedSize(dt);
}

void UnitRig::spawnSparks(std::vector<Particle>& out, const glm::vec3& pos, int count, float scale)
{
	for (int i = 0; i < count; ++i)
	{
		Particle p;
		p.kind = ParticleKind::Spark;
		p.pos = pos;
		const float a = randomFloat(0.f, 6.2831853f);
		const float speed = randomFloat(35.f, 115.f) * scale;
		p.vel = glm::vec3(std::cos(a) * speed, randomFloat(20.f, 95.f) * scale, std::sin(a) * speed);
		p.life = randomFloat(0.35f, 0.75f);
		p.size = randomFloat(0.9f, 1.8f) * scale;
		p.intensity = randomFloat(1.4f, 2.6f);
		const auto& palette = m_settings.sparkColours;
		p.colour = !palette.empty() ? palette[static_cast<size_t>(i) % palette.size()]
			: ((i % 3 == 0) ? glm::vec3(1.0f, 0.62f, 0.25f) : glm::vec3(0.45f, 0.9f, 1.0f));
		out.push_back(p);
	}
}

void UnitRig::spawnGust(std::vector<Particle>& out, const glm::vec3& center, int count)
{
	const float r = radius();
	for (int i = 0; i < count; ++i)
	{
		Particle p;
		p.kind = ParticleKind::Gust;
		const float a = randomFloat(0.f, 6.2831853f);
		const glm::vec3 dir(std::cos(a), 0.f, std::sin(a));
		p.pos = glm::vec3(center.x, 1.5f, center.z) + dir * randomFloat(0.15f, 0.4f) * r;
		p.vel = dir * randomFloat(70.f, 150.f) + glm::vec3(0.f, randomFloat(2.f, 10.f), 0.f);
		p.life = randomFloat(0.9f, 1.7f);
		p.size = randomFloat(1.2f, 2.6f);
		p.intensity = randomFloat(0.25f, 0.45f);
		p.colour = glm::vec3(0.95f, 0.86f, 0.74f);
		out.push_back(p);
	}
}

void UnitRig::buildDraws(double now, std::vector<PartDraw>& out, std::vector<Particle>* sparks,
	std::vector<SpriteDraw>* effects, StudioPointLight* glow)
{
	const float t = static_cast<float>(now);
	float bob = m_hoverBob.value * std::sin(t * 1.7f) * 1.6f;
	glm::mat4 sway(1.f);
	const float airborne = m_engines.value;
	if (m_unit.flying && !m_settings.minimalMotion && airborne > 0.f)
	{
		// Hovering: a slow bob, and a little pitch and roll
		bob += airborne * 2.4f * std::sin(t * 1.25f);
		sway = glm::rotate(glm::radians(1.6f * airborne * std::sin(t * 0.83f)), glm::vec3(1.f, 0.f, 0.f))
			* glm::rotate(glm::radians(1.3f * airborne * std::sin(t * 0.61f + 1.3f)), glm::vec3(0.f, 0.f, 1.f));
	}
	// (an exploded VTOL rises to make room for its weapons below it)
	m_lift = m_hover.value + (m_unit.flying ? m_explode.value * 0.5f * framedRadius() : 0.f);
	const glm::mat4 base = glm::translate(m_position.value + glm::vec3(0.f, m_lift + bob, 0.f)) * glm::rotate(glm::radians(m_turntable), glm::vec3(0.f, 1.f, 0.f)) * sway;
	glm::mat4 propulsionMatrix(1.f);
	float propulsionVisible = 0.f;
	const size_t firstDraw = out.size();
	m_lockEvents.clear();

	for (auto& part : m_parts)
	{
		const iIMDShape* shape = part.shape;
		if (!shape)
		{
			continue;
		}
		glm::mat4 local(1.f);
		if (part.kind == PartKind::Mount || part.kind == PartKind::Turret)
		{
			const size_t slot = static_cast<size_t>(part.slot);
			if (slot < m_turrets.size() && slot < m_assembly.turrets.size())
			{
				glm::mat4 mountMatrix, turretMatrix;
				turretMatrices(m_assembly.turrets[slot], m_turrets[slot].connector.value,
					m_turrets[slot].yaw.value, m_turrets[slot].pitch.value, mountMatrix, turretMatrix, part.inverted);
				local = (part.kind == PartKind::Mount) ? mountMatrix : turretMatrix;
			}
		}
		if (part.spin.value != 0.f)
		{
			local = local * glm::rotate(glm::radians(part.spin.value), glm::vec3(0.f, 1.f, 0.f));
		}
		const glm::vec3 worldOffset = part.offset.value + explodeVector(part) * m_explode.value;

		PartDraw draw;
		draw.kind = part.kind;
		draw.slot = part.slot;
		draw.turretKind = part.turretKind;
		draw.leaving = part.leaving;
		draw.shape = shape;
		draw.matrix = glm::translate(worldOffset) * base * local;
		draw.anchor = glm::vec3(draw.matrix * glm::vec4(partAnchor(part), 1.f));
		draw.materialize = part.materialize.value;
		draw.holo = part.holo.value;
		draw.alpha = part.alpha.value;
		if (hologramReplaces(part))
		{
			// (a part the hologram would replace dims)
			draw.alpha *= 1.f - 0.6f * m_hologram.visible.value;
		}
		draw.flash = part.flash.value;
		draw.seed = part.seed;
		draw.castsShadow = part.materialize.value > 0.5f && part.holo.value < 0.5f;
		draw.tint = m_settings.tint;
		draw.flashColour = m_settings.flashColour;
		if (part.fabricating)
		{
			// The plane, through the part's bounds in world space (as it stands now)
			float lo = 1e9f, hi = -1e9f;
			for (int corner = 0; corner < 8; ++corner)
			{
				const glm::vec3 cornerPos((corner & 1) ? shape->max.x : shape->min.x, (corner & 2) ? shape->max.y : shape->min.y, (corner & 4) ? shape->max.z : shape->min.z);
				const float y = (draw.matrix * glm::vec4(cornerPos, 1.f)).y;
				lo = std::min(lo, y);
				hi = std::max(hi, y);
			}
			const float width = std::max(0.6f, 0.04f * (hi - lo));
			const float plane = glm::mix(lo - width, hi + width, part.build.value);
			draw.slice = glm::vec4(1.f, plane, width, 0.f);
			draw.castsShadow = part.build.value > 0.5f;
			if (part.build.value > 0.001f || now >= part.build.start)
			{
				out.push_back(draw);
			}
			// The rest, as a faint hologram above the plane
			PartDraw ghost = draw;
			ghost.slice = glm::vec4(-1.f, plane, width, 0.f);
			ghost.holo = 1.f;
			ghost.alpha = 0.35f;
			ghost.flash = 0.f;
			ghost.castsShadow = false;
			out.push_back(ghost);
		}
		else
		{
			out.push_back(draw);
		}
		if (part.kind == PartKind::Propulsion && part.slot == 0 && !part.leaving)
		{
			propulsionMatrix = draw.matrix;
			propulsionVisible = part.materialize.value * (1.f - part.holo.value) * part.alpha.value;
		}

		// Lock-on: sparks where the part seats
		if (part.lockPending && now >= part.lockAt)
		{
			part.lockPending = false;
			part.flash.set(1.f);
			part.flash.tweenTo(0.f, now, 0.5, Ease::Out);
			m_lockEvents.push_back(draw.anchor);
			if (sparks != nullptr && !m_settings.minimalMotion)
			{
				const glm::vec3 anchor = draw.anchor;
				const glm::vec3 seat(anchor.x, (part.kind == PartKind::Propulsion) ? 1.f : std::max(1.f, anchor.y - 6.f), anchor.z);
				spawnSparks(*sparks, seat, (part.kind == PartKind::Body) ? 22 : 14, (part.kind == PartKind::Body) ? 1.f : 0.75f);
			}
		}
	}
	buildAttachmentDraws(now, out, firstDraw);
	buildHologramDraws(now, base, out);
	m_contactCenter = glm::vec3(base[3]);
	m_contactRadius = std::max(20.f, 0.5f * std::max(m_assembly.boundsMax.x - m_assembly.boundsMin.x, m_assembly.boundsMax.z - m_assembly.boundsMin.z));

	// A VTOL's engines: the exhaust (the game's animated flame model), its warm glow, and a gust of dust as they light
	if (m_unit.flying && m_unit.exhaust != nullptr && airborne > 0.01f && propulsionVisible > 0.01f)
	{
		const float flicker = 0.88f + 0.08f * std::sin(t * 31.f) + 0.04f * std::sin(t * 57.f + 1.7f);
		const float intensity = airborne * propulsionVisible * flicker;
		if (effects != nullptr)
		{
			SpriteDraw exhaust;
			exhaust.shape = m_unit.exhaust;
			exhaust.billboard = false;
			exhaust.matrix = propulsionMatrix;
			exhaust.intensity = intensity;
			const int frames = std::max<int>(1, m_unit.exhaust->numFrames);
			const int interval = std::max<int>(1, m_unit.exhaust->animInterval);
			exhaust.frame = static_cast<int>(now * 1000.0 / interval) % frames;
			effects->push_back(exhaust);
		}
		if (glow != nullptr)
		{
			const iIMDShape* shape = m_unit.exhaust;
			const glm::vec3 local(0.f, static_cast<float>(shape->min.y) - 4.f, 0.5f * static_cast<float>(shape->min.z + shape->max.z));
			glow->position = glm::vec3(propulsionMatrix * glm::vec4(local, 1.f));
			// (the flame is white-hot with a blue edge)
			glow->colour = glm::vec3(0.62f, 0.72f, 1.0f) * (1.7f * intensity);
			glow->radius = 1.5f * radius();
		}
	}
	if (sparks != nullptr && m_unit.flying && !m_settings.minimalMotion && m_prevEngines < 0.05f && airborne >= 0.05f)
	{
		spawnGust(*sparks, m_contactCenter, 30);
	}
	m_prevEngines = airborne;
}

} // namespace menuscene
