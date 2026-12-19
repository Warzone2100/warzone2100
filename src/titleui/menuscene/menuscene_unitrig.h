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
/** @file menuscene_unitrig.h
 * The unit rig: a unit on the studio's turntable, and every way it moves - parts flying in and locking on, parts
 * swapping, the exploded view, the turntable, turrets looking around, settling to a hero angle - plus its draw list.
 * A VTOL hovers over the pad with its engines lit, lands when settled (engines off) and takes off again. A unit can
 * also convert between ground and air (its propulsion and weapons change, and it lifts off or lands).
 *
 * It has no timeline of its own: a director (the title screen's autoplay cycle, or a player using a design screen)
 * tells it what to do, and every change starts from wherever the parts are, so it can be interrupted at any time.
 */

#pragma once

#include "menuscene_anim.h"
#include "menuscene_studio.h"
#include "menuscene_unit.h"

#include <random>
#include <vector>

namespace menuscene
{

/// One part on show (or leaving)
struct PartInstance
{
	PartKind kind = PartKind::Body;
	int slot = 0;
	TurretKind turretKind = TurretKind::Weapon;
	bool inverted = false;                     ///< hung under a VTOL
	const iIMDShape* shape = nullptr;
	Anim<glm::vec3> offset { glm::vec3(0.f) }; ///< world space displacement (arrival / departure)
	Anim<float> materialize { 1.f };           ///< dissolve: 0 = invisible, 1 = solid
	Anim<float> holo { 0.f };                  ///< hologram look
	Anim<float> alpha { 1.f };
	Anim<float> flash { 0.f };                 ///< lock-on rim flash
	Anim<float> spin { 0.f };                  ///< degrees around its own vertical axis (arrival)
	bool leaving = false;
	double removeAt = 0.0;
	bool lockPending = false;                  ///< spark + flash when the arrival ends
	double lockAt = 0.0;
	float seed = 0.f;
	bool fabricating = false;                  ///< built up through a rising plane (ArrivalStyle::Fabricate)
	Anim<float> build { 1.f };                 ///< 0..1: how much is built
};

/// How parts arrive
enum class ArrivalStyle : uint8_t
{
	Hologram,  ///< they fly in as holograms and materialize (dissolving in)
	Fabricate, ///< they're built up in place, through a glowing plane rising through them, like a 3D printer
};

/// Where an attachment sits on its part. The surface anchors find the part's actual surface (a ray against its
/// triangles), at `Attachment::at` across its bounds. The front is the model's -z.
enum class AttachAnchor : uint8_t
{
	BodyFront, ///< on the body's front face: at = (across, up)
	BodyTop,   ///< on the body's top: at = (across, along from the front)
	BodyBack,  ///< on the body's back face: at = (across, up)
	WeaponTip, ///< the first turret's muzzle (its connector, else its front)
	MountTop,  ///< on the top of the first turret's mount (or the turret, without one): at = (across, along)
	Connector, ///< one of the body's connectors
};

/// A small model fixed to a part (antlers on the body, a bow on the barrel). It follows the part through the
/// turntable, the exploded view and the dissolves, and is never labeled.
struct Attachment
{
	const iIMDShape* shape = nullptr;
	AttachAnchor anchor = AttachAnchor::BodyFront;
	int connector = 0;                  ///< (Connector)
	glm::vec2 at = glm::vec2(0.f, 0.5f); ///< (surface anchors) across: -1..1 of the half width, up / along: 0..1
	glm::vec3 offset = glm::vec3(0.f);  ///< from the anchor, in the part's model space (times `scale`)
	float scale = 1.f;                  ///< (1: the model's own size, scaled with the part's size if `fit`)
	bool fit = false;                   ///< scale with the part's width (1 = a medium body's), within 0.65 .. 1.4
	float yaw = 0.f;                    ///< degrees
	float pitch = 0.f;                  ///< degrees
	glm::vec4 tint = glm::vec4(0.f);
	glm::vec4 emissive = glm::vec4(0.f);
	float holo = 0.f;                   ///< a hologram (0..1), flickering if `flicker`
	bool flicker = false;
	float bob = 0.f;                    ///< bobs up and down, by this much (model units)
};

struct TurretState
{
	Anim<glm::vec3> connector { glm::vec3(0.f) };
	Anim<float> yaw { 0.f };
	Anim<float> pitch { 0.f };
	double nextAim = 0.0;
	TurretKind kind = TurretKind::Weapon; ///< (a sensor sweeps instead of aiming)
};

class UnitRig
{
public:
	struct Settings
	{
		double tempo = 1.0;         ///< scales every motion's duration (a design screen wants it snappier than the title)
		bool minimalMotion = false; ///< parts cross-dissolve in place: no flying, spinning or sparks
		std::vector<glm::vec3> sparkColours; ///< the lock-on sparks' colors (empty: blue and orange)
		glm::vec4 flashColour = glm::vec4(0.f); ///< the lock-on flash's color (a = amount, 0: the rim color)
		glm::vec4 tint = glm::vec4(0.f);        ///< a metal finish on every part (a golden unit, a = amount)
	};

	/// The random source (part seeds, turret aims, sparks), which must be set before use
	void setRandom(std::mt19937* rng) { m_rng = rng; }
	void setSettings(const Settings& settings) { m_settings = settings; }
	const Settings& settings() const { return m_settings; }
	/// Screen right in world space: parts arrive from and leave to the sides of the screen
	void setScreenRight(const glm::vec3& right) { m_screenRight = right; }

	/// Drops the unit (nothing on show)
	void clear();
	bool hasUnit() const { return m_hasUnit; }
	const UnitParts& unit() const { return m_unit; }
	const Assembly& assembly() const { return m_assembly; }
	const std::vector<PartInstance>& parts() const { return m_parts; }

	// What the director asks for (each starts from wherever the parts are now)

	/// A whole unit flies in: propulsion, body, then the turrets
	void assemble(const UnitParts& unit, double now);
	/// The parts that differ leave and the new ones arrive. `morphPropulsion`: the propulsion changes in place under
	/// the body (its model belongs to the body). Between a ground unit and a VTOL, it lifts off or lands too.
	void swapTo(const UnitParts& unit, double now, bool morphPropulsion);
	/// Every part leaves (a new unit comes next). `inPlace`: they dissolve where they are.
	void departAll(double now, bool inPlace = false);
	/// Back to the assembled rest pose, turned to the nearest hero angle (a three-quarter view). A VTOL lands.
	void settle(double now, double seconds);
	/// Lets the turntable turn again after a settle. A VTOL takes off.
	void stopSettling(double now);
	bool settling() const { return m_turntableSettling; }
	void setExplode(float target, double now, double seconds, Ease ease);
	/// A rim flash on every seated part except the propulsion (the parts re-seating)
	void flashSeated(double now, float amount, double seconds);
	/// The hover bob's amplitude (0: none)
	void setHoverBob(float amplitude, double now, double seconds);
	/// Turns the turntable (a drag)
	void turn(float degrees) { m_turntable += degrees; }
	/// Turns to face `degrees` (the turntable's angle) and holds it there - as settled - until stopSettling
	void faceHeading(float degrees, double now, double seconds);
	/// Where the turntable stands on the floor (the studio's center: the origin). It glides there over `seconds`.
	void setPosition(const glm::vec3& position, double now, double seconds);
	glm::vec3 position() const { return m_position.value; }
	glm::vec3 targetPosition() const { return m_position.target(); }
	/// How parts arrive from now on (the title screen alternates per design). Minimal motion always dissolves in place
	void setArrivalStyle(ArrivalStyle style) { m_arrival = style; }
	ArrivalStyle arrivalStyle() const { return m_arrival; }
	/// Small models fixed to the parts. New ones dissolve in (and removed ones out) over `seconds`.
	void setAttachments(const std::vector<Attachment>& attachments, double now, double seconds = 0.8);
	/// Where parts locked on during the last buildDraws (world space)
	const std::vector<glm::vec3>& lockEvents() const { return m_lockEvents; }
	/// A hologram of another unit over this one, in the arrivals' hologram look. It shows the parts the unit doesn't
	/// have - one a change would replace (a preview: the unit's own part dims), or one it lacks (a partial design's
	/// placeholder) - and follows the turntable, the turrets and the exploded view. It dissolves in over `seconds`,
	/// and an empty UnitParts dissolves it out.
	void setHologram(const UnitParts& unit, double now, double seconds = 0.35);
	/// How visible the hologram is (0..1)
	float hologram() const { return m_hologram.visible.value; }

	/// Advances every motion. `spinDegrees`: the turntable's turn this frame (when not settling). `aimTurrets`: the
	/// turrets look around. `turretsHome`: otherwise they turn back to the front.
	void update(double now, float dt, float spinDegrees, bool aimTurrets, bool turretsHome);
	/// The parts' draws (appended to `out`). A part that just locked on flashes, and throws sparks into `sparks`
	/// (if given, along with the dust a VTOL's engines blow when they light).
	/// A VTOL's exhaust goes to `effects` and its glow to `glow` (if given).
	void buildDraws(double now, std::vector<PartDraw>& out, std::vector<Particle>* sparks,
		std::vector<SpriteDraw>* effects = nullptr, StudioPointLight* glow = nullptr);

	// What the camera and the renderer need

	float explode() const { return m_explode.value; }
	float turntable() const { return m_turntable; }
	/// The unit's actual size
	float radius() const;
	/// The size framed (camera distance, exploded spacing), following the radius smoothly
	float framedRadius() const;
	/// The center height framed (follows the unit's smoothly)
	float framedCenterY() const;
	/// How far the unit reaches from the turntable's axis, in any turn (and its turrets in any aim): what props on
	/// the floor keep clear of. Follows the unit's smoothly - quickly as it grows, slowly as it shrinks (the old
	/// parts are still leaving)
	float framedReach() const;
	/// The contact shadow under the unit (from the last buildDraws)
	glm::vec3 contactCenter() const { return m_contactCenter; }
	float contactRadius() const { return m_contactRadius; }
	/// How high the unit is off the floor (a VTOL)
	float height() const { return m_lift; }

private:
	float randomFloat(float lo, float hi);
	glm::vec3 explodeVector(const PartInstance& part) const;
	glm::vec3 travelVector(const PartInstance& part, bool arriving, bool fullAssembly) const;
	/// A VTOL's heights: resting on its lowest point, and hovering
	float landedHeight() const;
	float hoverHeight() const;
	bool airborneWanted() const { return m_unit.flying && !m_settings.minimalMotion && !m_turntableSettling; }
	void spawnGust(std::vector<Particle>& out, const glm::vec3& center, int count);
	void beginArrival(PartInstance& part, double now, double delay, bool fullAssembly, bool inPlace);
	void beginDeparture(PartInstance& part, double now, bool fullAssembly, bool inPlace);
	std::vector<PartInstance> partsOf(const UnitParts& unit) const;
	void syncTurrets(double now, bool tween);
	void updateTurrets(double now, bool aiming, bool home);
	void updateFramedSize(float dt);
	void spawnSparks(std::vector<Particle>& out, const glm::vec3& pos, int count, float scale);

	std::mt19937* m_rng = nullptr;
	Settings m_settings;
	glm::vec3 m_screenRight = glm::vec3(1.f, 0.f, 0.f);

	UnitParts m_unit;
	Assembly m_assembly;
	bool m_hasUnit = false;
	std::vector<PartInstance> m_parts;
	std::vector<TurretState> m_turrets;

	Anim<float> m_explode { 0.f };
	Anim<float> m_hoverBob { 0.f };
	Anim<float> m_settleYaw { 0.f };
	Anim<float> m_hover { 0.f };    ///< how high the unit is (a VTOL)
	Anim<float> m_engines { 0.f };  ///< a VTOL's engines: 0 = off, 1 = lit
	float m_prevEngines = 0.f;
	float m_lift = 0.f;
	float m_turntable = 32.f; ///< degrees
	bool m_turntableSettling = false;
	Anim<glm::vec3> m_position { glm::vec3(0.f) }; ///< the turntable's place on the floor

	float m_framedRadius = 0.f;
	/// The size and center height last framed (kept through clear(): with no unit - before the first arrives, after the
	/// scene was put away - the camera stays where a unit had it, and the next one's framing eases in from there)
	float m_restRadius = 0.f;
	float m_restCenterY = 0.f;
	float m_framedCenterY = 0.f;
	float m_framedRadiusVelocity = 0.f;
	float m_framedReach = 0.f;
	float m_framedReachVelocity = 0.f;
	float m_framedCenterVelocity = 0.f;
	bool m_framedValid = false;

	glm::vec3 m_contactCenter = glm::vec3(0.f);
	float m_contactRadius = 40.f;

	struct AttachmentInstance
	{
		Attachment spec;
		Anim<float> visible { 0.f };
		bool removing = false;
	};
	std::vector<AttachmentInstance> m_attachments;

	struct Hologram
	{
		UnitParts unit;
		Assembly assembly;
		std::vector<PartInstance> parts;
		Anim<float> visible { 0.f };
	};
	Hologram m_hologram;
	/// Whether the hologram shows another part where this one is (or none: the change removes it)
	bool hologramReplaces(const PartInstance& part) const;
	bool unitHas(const PartInstance& part) const;
	void buildHologramDraws(double now, const glm::mat4& base, std::vector<PartDraw>& out) const;
	ArrivalStyle m_arrival = ArrivalStyle::Hologram;
	std::vector<glm::vec3> m_lockEvents;
	void buildAttachmentDraws(double now, std::vector<PartDraw>& out, size_t firstDraw);

	/// Surface anchors found so far (each a ray against every triangle of the part)
	struct SurfaceAnchor
	{
		const iIMDShape* shape = nullptr;
		AttachAnchor anchor = AttachAnchor::BodyTop;
		glm::vec2 at = glm::vec2(0.f);
		glm::vec3 point = glm::vec3(0.f);
	};
	std::vector<SurfaceAnchor> m_surfaceAnchors;
	glm::vec3 surfaceAnchor(const iIMDShape* shape, AttachAnchor anchor, const glm::vec2& at);
};

} // namespace menuscene
