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
/** @file menuscene_occasions.h
 * Occasions: small touches on holidays and other dates, and rare surprises on ordinary days (the Seasonal Surprises
 * option). This is the data and the date logic (which occasions are on at a given local date and time).
 * The scene applies them (menuscene_touches.cpp).
 *
 * Data: menuscene/occasions.json (a mod can replace it, or add its own dates).
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)

#include "menuscene_catalog.h"
#include "menuscene_studio.h"
#include "menuscene_unitrig.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace menuscene
{

// ---------------------------------------------------------------------------------------------------------------
// Dates

/// A day on the proleptic Gregorian calendar
struct CivilDate
{
	int year = 2000;
	int month = 1; ///< 1..12
	int day = 1;   ///< 1..31
	bool operator==(const CivilDate& o) const { return year == o.year && month == o.month && day == o.day; }
};

/// Days since 1970-01-01
int64_t daysFromCivil(const CivilDate& date);
CivilDate civilFromDays(int64_t days);
/// 0 = Sunday .. 6 = Saturday
int weekdayFromDays(int64_t days);
/// Western (Gregorian) Easter Sunday: the anonymous Gregorian algorithm
CivilDate westernEaster(int year);
/// Orthodox Easter Sunday (Julian computus), as a Gregorian date
CivilDate orthodoxEaster(int year);
/// The March equinox (Meeus), in UTC, to the day
CivilDate marchEquinox(int year);

/// The local clock occasions go by: seconds since 1970-01-01 00:00 *local* time (no time zone: it's what the
/// player's calendar and clock show)
struct LocalClock
{
	double seconds = 0.0;

	int64_t days() const;
	CivilDate date() const;
	int weekday() const;
	double hourOfDay() const; ///< 0..24
	static LocalClock fromCivil(const CivilDate& date, int hour = 0, int minute = 0);
};

/// Now, on the player's clock (or the --menu-date override, advanced by `elapsedSeconds`)
LocalClock occasionClockNow(double elapsedSeconds);
/// Parses YYYY-MM-DD[THH:MM] (a date alone is noon), false if malformed
bool parseLocalClock(const std::string& value, LocalClock& out);
/// The --menu-date override: the clock starts here (and runs with the scene's time)
void setOccasionClockOverride(const LocalClock& clock);
bool hasOccasionClockOverride();

// ---------------------------------------------------------------------------------------------------------------
// The studio's look, and how an occasion changes it

/// Changes to the look: multipliers (1 = none) and overrides
struct LookMod
{
	glm::vec3 key = glm::vec3(1.f);
	glm::vec3 fill = glm::vec3(1.f);
	glm::vec3 rim = glm::vec3(1.f);
	glm::vec3 ambient = glm::vec3(1.f);  ///< sky and ground ambient
	glm::vec3 beam = glm::vec3(1.f);     ///< the back light's haze color
	float beamDensity = 1.f;
	float environment = 1.f;
	float keyLift = 0.f;                 ///< raises the key light (0..1: towards overhead)
	bool hasHoloColour = false;
	glm::vec3 holoColour = glm::vec3(0.f);
	float fog = 0.f;                     ///< added
	glm::vec3 dust = glm::vec3(1.f);     ///< the dust motes' color (multiplier)

	float exposure = 1.f;
	float contrast = 1.f;
	float saturation = 1.f;
	float vignette = 1.f;
	glm::vec3 tint = glm::vec3(1.f);
	float scanlines = 0.f;               ///< (max of all)

	float hueCycle = 0.f;                ///< seconds per cycle: the lights slowly cycle through saturated colors (0: off)
	float flicker = 0.f;                 ///< mean seconds between the key light flickering (0: never)

	/// Combines another on top
	void stack(const LookMod& o);
};

// ---------------------------------------------------------------------------------------------------------------
// Occasions

/// When an occasion is on
struct OccasionWhen
{
	enum class Kind : uint8_t { Never, Fixed, Easter, OrthodoxEaster, MarchEquinox, Dates, Daily };
	Kind kind = Kind::Never;
	int month = 0;      ///< (Fixed) 1..12, or 0: every month
	int day = 0;        ///< (Fixed)
	int weekday = -1;   ///< and on this weekday (0 = Sunday), or -1
	std::vector<CivilDate> dates; ///< (Dates)
	int before = 0;     ///< days before the date
	int after = 0;      ///< days after
	float hourFrom = -1.f; ///< and only in these local hours (from > to wraps midnight), -1: all day
	float hourTo = -1.f;

	bool matches(const LocalClock& clock) const;
	/// The last date in a table (Dates), else none
	bool lastDate(CivilDate& out) const;
};

/// A burst of particles that fall (confetti, petals)
struct EmitterSpec
{
	ParticleKind kind = ParticleKind::Confetti;
	float rate = 0.f;                      ///< per second
	std::vector<glm::vec3> colours;
	glm::vec2 size = glm::vec2(2.2f, 3.4f);
	glm::vec2 fall = glm::vec2(10.f, 18.f); ///< world units per second
	bool inBeam = false;                   ///< (petals) drift through the back light rather than over the whole studio
};

/// Fireworks in the sky behind, around a moment (local midnight on New Year's Eve)
struct FireworksSpec
{
	bool enabled = false;
	int month = 1;
	int day = 1;
	float hour = 0.f;
	float minutesBefore = 20.f;
	float minutesAfter = 60.f;
	glm::vec2 every = glm::vec2(1.2f, 3.5f); ///< seconds between bursts
	std::vector<glm::vec3> colours;

	bool active(const LocalClock& clock) const;
};

/// A model placed on the floor or in the sky
struct PropSpec
{
	std::string model;
	enum class Place : uint8_t { PadRing, Floor, Sky, RepairBay } place = Place::Floor;
	int count = 1;
	glm::vec3 offset = glm::vec3(0.f); ///< (Floor: from the tank's pad, in its radii, Sky: screenX, screenY, depth)
	float scale = 1.f;                 ///< (Sky: its size as if 400 units from the camera)
	float yaw = 0.f;
	glm::vec4 tint = glm::vec4(0.f);
	glm::vec4 emissive = glm::vec4(0.f);
	float flicker = 0.f;               ///< its glow flickers (a flame)
	bool rises = false;                ///< (Sky) slowly rises and sways (lanterns), and comes round again
};

/// A disc in the sky (a moon)
struct SkyDiscSpec
{
	bool enabled = false;
	float screenX = 0.25f; ///< across the scene rect
	float screenY = 0.3f;  ///< down the screen (0 = top)
	float size = 0.07f;    ///< radius, as a fraction of the screen height
	glm::vec3 colour = glm::vec3(1.f, 0.93f, 0.78f);
	glm::vec3 halo = glm::vec3(0.10f, 0.09f, 0.07f);
};

/// The Repair Bay's patient replaced by a model (a gift box, a pumpkin, a duck), or given a look (a ghost)
struct PatientSpec
{
	std::string model;  ///< (empty: designs as usual)
	float scale = 1.f;
	float chance = 1.f; ///< of each patient
	float ghost = 0.f;  ///< 0..1: the hologram look
};

struct AttachmentSpec
{
	std::string model;
	Attachment attachment; ///< (its shape is set once the model loads)
};

struct Occasion
{
	std::string id;
	std::string name;      ///< (shown in the Occasion option's list)
	bool stacks = false;   ///< combines with others (a time of day), rather than being the day's one occasion
	std::vector<OccasionWhen> when; ///< (any of them)
	LookMod look;
	int teamColour = -1;
	std::vector<DesignSpec> featured; ///< the session's first designs
	std::vector<EmitterSpec> emitters;
	FireworksSpec fireworks;
	SkyDiscSpec moon;
	std::vector<PropSpec> props;
	std::vector<AttachmentSpec> attachments;
	PatientSpec patient;
	std::string bodyModel;            ///< the tank's body replaced (connector 0 carries the turret)
	std::string bodyName;             ///< (its caption, translated)
	std::string propulsionName;       ///< (its propulsion is dropped: what the caption calls that)
	bool bodyFirstOnly = true;        ///< only the session's first design (until its body is swapped)
	std::vector<glm::vec3> sparkColours;
	glm::vec4 lockFlash = glm::vec4(0.f);    ///< the lock-on flash's color
	bool lockBurst = false;           ///< a puff of colored powder where a part locks on (the dust's colors)
	std::vector<glm::vec3> dustColours; ///< (the dust motes become colored powder)
	bool hop = false;                 ///< every propulsion bobs, as a hover does

	bool matches(const LocalClock& clock) const;
};

/// The rare surprises on an ordinary day (chances per opportunity)
struct Surprises
{
	float glitch = 0.f;  ///< per showcase: a Nexus glitch
	float golden = 0.f;  ///< per whole design: a golden unit
	float duck = 0.f;    ///< per Repair Bay patient: the duck
	float flyby = 0.f;   ///< per Rearming Pad wait: a VTOL flies across the background
	std::string duckModel;
	float duckScale = 1.f;
};

/// Everything in occasions.json
struct OccasionBook
{
	std::vector<Occasion> occasions;
	Surprises surprises;
	bool loaded = false;

	/// Reads menuscene/occasions.json (optional)
	void load();
	const Occasion* find(const std::string& id) const;
	/// What is on at `clock`: the first matching occasion that doesn't stack (precedence: the file's order), then
	/// every matching one that stacks
	std::vector<const Occasion*> resolve(const LocalClock& clock) const;
};

} // namespace menuscene
