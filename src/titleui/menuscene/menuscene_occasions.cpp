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
/** @file menuscene_occasions.cpp
 * Occasions: the data and the date logic (see menuscene_occasions.h).
 */

#include "menuscene_json.h" // (first: nlohmann/json)

#include "menuscene_occasions.h"

#include "lib/framework/wztime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <optional>

namespace menuscene
{

static constexpr char kOccasionsFile[] = "menuscene/occasions.json";

// ---------------------------------------------------------------------------------------------------------------
// Dates

int64_t daysFromCivil(const CivilDate& date)
{
	// (Howard Hinnant's days_from_civil)
	const int64_t y = static_cast<int64_t>(date.year) - (date.month <= 2 ? 1 : 0);
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const int64_t yoe = y - era * 400;
	const int64_t m = date.month;
	const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + date.day - 1;
	const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

CivilDate civilFromDays(int64_t z)
{
	z += 719468;
	const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const int64_t doe = z - era * 146097;
	const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const int64_t mp = (5 * doy + 2) / 153;
	CivilDate out;
	out.day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
	out.month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
	out.year = static_cast<int>(yoe + era * 400 + (out.month <= 2 ? 1 : 0));
	return out;
}

int weekdayFromDays(int64_t days)
{
	// 1970-01-01 was a Thursday
	return static_cast<int>(((days % 7) + 11) % 7);
}

CivilDate westernEaster(int year)
{
	const int a = year % 19;
	const int b = year / 100;
	const int c = year % 100;
	const int d = b / 4;
	const int e = b % 4;
	const int f = (b + 8) / 25;
	const int g = (b - f + 1) / 3;
	const int h = (19 * a + b - d - g + 15) % 30;
	const int i = c / 4;
	const int k = c % 4;
	const int l = (32 + 2 * e + 2 * i - h - k) % 7;
	const int m = (a + 11 * h + 22 * l) / 451;
	CivilDate out;
	out.year = year;
	out.month = (h + l - 7 * m + 114) / 31;
	out.day = ((h + l - 7 * m + 114) % 31) + 1;
	return out;
}

CivilDate orthodoxEaster(int year)
{
	// Meeus' Julian algorithm, then Julian -> Gregorian (+13 days from 1900 to 2099)
	const int a = year % 4;
	const int b = year % 7;
	const int c = year % 19;
	const int d = (19 * c + 15) % 30;
	const int e = (2 * a + 4 * b - d + 34) % 7;
	CivilDate julian;
	julian.year = year;
	julian.month = (d + e + 114) / 31;
	julian.day = ((d + e + 114) % 31) + 1;
	const int offset = (year >= 2100) ? 14 : 13;
	return civilFromDays(daysFromCivil(julian) + offset);
}

CivilDate marchEquinox(int year)
{
	// Meeus, Astronomical Algorithms, ch. 27 (years 1000 - 3000): the mean equinox, good to minutes
	const double Y = (static_cast<double>(year) - 2000.0) / 1000.0;
	const double jde = 2451623.80984 + 365242.37404 * Y + 0.05169 * Y * Y - 0.00411 * Y * Y * Y - 0.00057 * Y * Y * Y * Y;
	return civilFromDays(static_cast<int64_t>(std::floor(jde - 2440587.5)));
}

int64_t LocalClock::days() const
{
	return static_cast<int64_t>(std::floor(seconds / 86400.0));
}

CivilDate LocalClock::date() const
{
	return civilFromDays(days());
}

int LocalClock::weekday() const
{
	return weekdayFromDays(days());
}

double LocalClock::hourOfDay() const
{
	return (seconds - static_cast<double>(days()) * 86400.0) / 3600.0;
}

LocalClock LocalClock::fromCivil(const CivilDate& date, int hour, int minute)
{
	LocalClock clock;
	clock.seconds = static_cast<double>(daysFromCivil(date)) * 86400.0 + hour * 3600.0 + minute * 60.0;
	return clock;
}

static std::optional<LocalClock> clockOverride;

LocalClock occasionClockNow(double elapsedSeconds)
{
	if (clockOverride.has_value())
	{
		LocalClock clock = clockOverride.value();
		clock.seconds += elapsedSeconds;
		return clock;
	}
	const std::time_t now = std::time(nullptr);
	const auto local = getLocalTimeOpt(now, true);
	if (!local.has_value())
	{
		return LocalClock();
	}
	CivilDate date;
	date.year = local->tm_year + 1900;
	date.month = local->tm_mon + 1;
	date.day = local->tm_mday;
	LocalClock clock = LocalClock::fromCivil(date, local->tm_hour, local->tm_min);
	clock.seconds += local->tm_sec;
	return clock;
}

bool parseLocalClock(const std::string& value, LocalClock& out)
{
	int y = 0, mo = 0, d = 0, h = 12, mi = 0; // (a date alone: noon)
	char sep = 0;
	const int n = std::sscanf(value.c_str(), "%d-%d-%d%c%d:%d", &y, &mo, &d, &sep, &h, &mi);
	if (n != 3 && !(n == 6 && (sep == 'T' || sep == ' ')))
	{
		return false;
	}
	if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59)
	{
		return false;
	}
	out = LocalClock::fromCivil(CivilDate{y, mo, d}, h, mi);
	return true;
}

void setOccasionClockOverride(const LocalClock& clock)
{
	clockOverride = clock;
}

bool hasOccasionClockOverride()
{
	return clockOverride.has_value();
}

// ---------------------------------------------------------------------------------------------------------------
// Rules

static bool inHours(float from, float to, double hour)
{
	if (from < 0.f || to < 0.f)
	{
		return true;
	}
	if (from <= to)
	{
		return hour >= from && hour < to;
	}
	return hour >= from || hour < to; // (wraps midnight)
}

bool OccasionWhen::matches(const LocalClock& clock) const
{
	if (!inHours(hourFrom, hourTo, clock.hourOfDay()))
	{
		return false;
	}
	const int64_t today = clock.days();
	if (weekday >= 0 && weekdayFromDays(today) != weekday)
	{
		return false;
	}
	auto isNear = [&](const CivilDate& date) {
		const int64_t t = daysFromCivil(date);
		return today >= t - before && today <= t + after;
	};
	const int year = clock.date().year;
	switch (kind)
	{
	case Kind::Never:
		return false;
	case Kind::Daily:
		return true;
	case Kind::Fixed:
		if (month == 0)
		{
			return clock.date().day == day; // (every month: on the day itself)
		}
		for (int y = year - 1; y <= year + 1; ++y)
		{
			if (isNear(CivilDate{y, month, day}))
			{
				return true;
			}
		}
		return false;
	case Kind::Easter:
	case Kind::OrthodoxEaster:
	case Kind::MarchEquinox:
		for (int y = year - 1; y <= year + 1; ++y)
		{
			const CivilDate date = (kind == Kind::Easter) ? westernEaster(y) : (kind == Kind::OrthodoxEaster) ? orthodoxEaster(y) : marchEquinox(y);
			if (isNear(date))
			{
				return true;
			}
		}
		return false;
	case Kind::Dates:
		return std::any_of(dates.begin(), dates.end(), isNear);
	}
	return false;
}

bool OccasionWhen::lastDate(CivilDate& out) const
{
	if (kind != Kind::Dates || dates.empty())
	{
		return false;
	}
	out = *std::max_element(dates.begin(), dates.end(), [](const CivilDate& a, const CivilDate& b) {
		return daysFromCivil(a) < daysFromCivil(b);
	});
	return true;
}

bool Occasion::matches(const LocalClock& clock) const
{
	return std::any_of(when.begin(), when.end(), [&clock](const OccasionWhen& w) { return w.matches(clock); });
}

bool FireworksSpec::active(const LocalClock& clock) const
{
	if (!enabled)
	{
		return false;
	}
	const int year = clock.date().year;
	for (int y = year - 1; y <= year + 1; ++y)
	{
		const double at = LocalClock::fromCivil(CivilDate{y, month, day}).seconds + static_cast<double>(hour) * 3600.0;
		if (clock.seconds >= at - minutesBefore * 60.0 && clock.seconds <= at + minutesAfter * 60.0)
		{
			return true;
		}
	}
	return false;
}

void LookMod::stack(const LookMod& o)
{
	key *= o.key;
	fill *= o.fill;
	rim *= o.rim;
	ambient *= o.ambient;
	beam *= o.beam;
	beamDensity *= o.beamDensity;
	environment *= o.environment;
	keyLift = std::max(keyLift, o.keyLift);
	if (o.hasHoloColour)
	{
		hasHoloColour = true;
		holoColour = o.holoColour;
	}
	fog += o.fog;
	dust *= o.dust;
	exposure *= o.exposure;
	contrast *= o.contrast;
	saturation *= o.saturation;
	vignette *= o.vignette;
	tint *= o.tint;
	scanlines = std::max(scanlines, o.scanlines);
	hueCycle = (o.hueCycle > 0.f) ? o.hueCycle : hueCycle;
	flicker = (o.flicker > 0.f) ? o.flicker : flicker;
}

// ---------------------------------------------------------------------------------------------------------------
// Parsing

static std::vector<glm::vec3> parseColours(const nlohmann::json& obj, const char* key)
{
	std::vector<glm::vec3> out;
	auto it = obj.find(key);
	if (it == obj.end() || !it->is_array())
	{
		return out;
	}
	for (const auto& c : *it)
	{
		if (c.is_array() && c.size() == 3 && c[0].is_number() && c[1].is_number() && c[2].is_number())
		{
			out.emplace_back(c[0].get<float>(), c[1].get<float>(), c[2].get<float>());
		}
	}
	return out;
}

static glm::vec4 parseVec4(const nlohmann::json& obj, const char* key, const glm::vec4& defaultValue)
{
	auto it = obj.find(key);
	if (it == obj.end() || !it->is_array() || it->size() != 4)
	{
		return defaultValue;
	}
	glm::vec4 v;
	for (int i = 0; i < 4; ++i)
	{
		if (!(*it)[i].is_number())
		{
			return defaultValue;
		}
		v[i] = (*it)[i].get<float>();
	}
	return v;
}

static int weekdayFromName(const std::string& name)
{
	static const char* names[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
	for (int i = 0; i < 7; ++i)
	{
		if (name == names[i])
		{
			return i;
		}
	}
	return -1;
}

static bool parseCivilDate(const std::string& value, CivilDate& out)
{
	int y = 0, m = 0, d = 0;
	if (std::sscanf(value.c_str(), "%d-%d-%d", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31)
	{
		return false;
	}
	out = CivilDate{y, m, d};
	return true;
}

static OccasionWhen parseWhen(const nlohmann::json& obj, const std::string& id)
{
	OccasionWhen when;
	const std::string date = jsonString(obj, "date");
	const std::string easter = jsonString(obj, "easter");
	if (!date.empty())
	{
		int m = 0, d = 0;
		if (date.size() > 2 && date[0] == '*' && std::sscanf(date.c_str() + 2, "%d", &d) == 1)
		{
			when.kind = OccasionWhen::Kind::Fixed;
			when.month = 0;
			when.day = d;
		}
		else if (std::sscanf(date.c_str(), "%d-%d", &m, &d) == 2 && m >= 1 && m <= 12 && d >= 1 && d <= 31)
		{
			when.kind = OccasionWhen::Kind::Fixed;
			when.month = m;
			when.day = d;
		}
	}
	else if (!easter.empty())
	{
		when.kind = (easter == "orthodox") ? OccasionWhen::Kind::OrthodoxEaster : OccasionWhen::Kind::Easter;
	}
	else if (jsonString(obj, "equinox") == "march")
	{
		when.kind = OccasionWhen::Kind::MarchEquinox;
	}
	else if (obj.contains("dates") && obj["dates"].is_array())
	{
		when.kind = OccasionWhen::Kind::Dates;
		for (const auto& v : obj["dates"])
		{
			CivilDate d;
			if (v.is_string() && parseCivilDate(v.get<std::string>(), d))
			{
				when.dates.push_back(d);
			}
		}
	}
	else if (jsonBool(obj, "daily", false))
	{
		when.kind = OccasionWhen::Kind::Daily;
	}
	if (when.kind == OccasionWhen::Kind::Never)
	{
		debug(LOG_WARNING, "Design Bay: occasion \"%s\" has no date rule it understands", id.c_str());
	}
	when.before = std::max(0, jsonInt(obj, "before", 0));
	when.after = std::max(0, jsonInt(obj, "after", 0));
	const std::string weekday = jsonString(obj, "weekday");
	when.weekday = weekday.empty() ? -1 : weekdayFromName(weekday);
	const glm::vec2 hours = jsonRange(obj, "hours", glm::vec2(-1.f));
	when.hourFrom = hours.x;
	when.hourTo = hours.y;
	return when;
}

static LookMod parseLook(const nlohmann::json& obj)
{
	LookMod look;
	look.key = jsonVec3(obj, "key", look.key);
	look.fill = jsonVec3(obj, "fill", look.fill);
	look.rim = jsonVec3(obj, "rim", look.rim);
	look.ambient = jsonVec3(obj, "ambient", look.ambient);
	look.beam = jsonVec3(obj, "beam", look.beam);
	look.beamDensity = jsonFloat(obj, "beamDensity", look.beamDensity);
	look.environment = jsonFloat(obj, "environment", look.environment);
	look.keyLift = std::clamp(jsonFloat(obj, "keyLift", look.keyLift), 0.f, 1.f);
	if (obj.contains("holo"))
	{
		look.hasHoloColour = true;
		look.holoColour = jsonVec3(obj, "holo", glm::vec3(0.35f, 0.85f, 1.0f));
	}
	look.fog = jsonFloat(obj, "fog", look.fog);
	look.dust = jsonVec3(obj, "dust", look.dust);
	look.exposure = jsonFloat(obj, "exposure", look.exposure);
	look.contrast = jsonFloat(obj, "contrast", look.contrast);
	look.saturation = jsonFloat(obj, "saturation", look.saturation);
	look.vignette = jsonFloat(obj, "vignette", look.vignette);
	look.tint = jsonVec3(obj, "tint", look.tint);
	look.scanlines = std::clamp(jsonFloat(obj, "scanlines", look.scanlines), 0.f, 1.f);
	look.hueCycle = std::max(0.f, jsonFloat(obj, "hueCycle", look.hueCycle));
	look.flicker = std::max(0.f, jsonFloat(obj, "flicker", look.flicker));
	return look;
}

static ParticleKind particleKindFromName(const std::string& name, bool& ok)
{
	ok = true;
	if (name == "confetti") { return ParticleKind::Confetti; }
	if (name == "petals") { return ParticleKind::Petal; }
	ok = false;
	return ParticleKind::Confetti;
}

static bool parseAnchor(const std::string& name, AttachAnchor& out)
{
	static const std::pair<const char*, AttachAnchor> anchors[] = {
		{"bodyFront", AttachAnchor::BodyFront}, {"bodyTop", AttachAnchor::BodyTop}, {"bodyBack", AttachAnchor::BodyBack},
		{"weaponTip", AttachAnchor::WeaponTip}, {"mountTop", AttachAnchor::MountTop}, {"connector", AttachAnchor::Connector},
	};
	for (const auto& a : anchors)
	{
		if (name == a.first)
		{
			out = a.second;
			return true;
		}
	}
	return false;
}

static Occasion parseOccasion(const nlohmann::json& obj)
{
	Occasion o;
	o.id = jsonString(obj, "id");
	o.name = jsonString(obj, "name");
	if (o.name.empty())
	{
		o.name = o.id;
	}
	o.stacks = jsonBool(obj, "stacks", false);
	auto when = obj.find("when");
	if (when != obj.end() && when->is_object())
	{
		o.when.push_back(parseWhen(*when, o.id));
	}
	else if (when != obj.end() && when->is_array())
	{
		for (const auto& w : *when)
		{
			if (w.is_object())
			{
				o.when.push_back(parseWhen(w, o.id));
			}
		}
	}
	if (obj.contains("look") && obj["look"].is_object())
	{
		o.look = parseLook(obj["look"]);
	}
	o.teamColour = std::clamp(jsonInt(obj, "teamColour", -1), -1, 15);
	if (obj.contains("featured") && obj["featured"].is_array())
	{
		for (const auto& f : obj["featured"])
		{
			if (f.is_object())
			{
				o.featured.push_back(parseDesign(f));
			}
		}
	}
	if (obj.contains("particles") && obj["particles"].is_array())
	{
		for (const auto& p : obj["particles"])
		{
			if (!p.is_object())
			{
				continue;
			}
			EmitterSpec e;
			bool ok = false;
			e.kind = particleKindFromName(jsonString(p, "kind"), ok);
			if (!ok)
			{
				debug(LOG_WARNING, "Design Bay: occasion \"%s\": unknown particle kind", o.id.c_str());
				continue;
			}
			e.rate = std::max(0.f, jsonFloat(p, "rate", 0.f));
			e.colours = parseColours(p, "colours");
			e.size = jsonRange(p, "size", e.size);
			e.fall = jsonRange(p, "fall", e.fall);
			e.inBeam = jsonBool(p, "inBeam", false);
			if (e.colours.empty())
			{
				e.colours.push_back(glm::vec3(1.f));
			}
			o.emitters.push_back(e);
		}
	}
	if (obj.contains("fireworks") && obj["fireworks"].is_object())
	{
		const auto& f = obj["fireworks"];
		FireworksSpec& fw = o.fireworks;
		int m = 0, d = 0, h = 0, mi = 0;
		const std::string at = jsonString(f, "at");
		if (std::sscanf(at.c_str(), "%d-%dT%d:%d", &m, &d, &h, &mi) == 4)
		{
			fw.enabled = true;
			fw.month = m;
			fw.day = d;
			fw.hour = static_cast<float>(h) + static_cast<float>(mi) / 60.f;
		}
		fw.minutesBefore = jsonFloat(f, "before", fw.minutesBefore);
		fw.minutesAfter = jsonFloat(f, "after", fw.minutesAfter);
		fw.every = jsonRange(f, "every", fw.every);
		fw.colours = parseColours(f, "colours");
		if (fw.colours.empty())
		{
			fw.colours.push_back(glm::vec3(1.f, 0.85f, 0.6f));
		}
	}
	if (obj.contains("moon") && obj["moon"].is_object())
	{
		const auto& m = obj["moon"];
		o.moon.enabled = true;
		o.moon.screenX = jsonFloat(m, "screenX", o.moon.screenX);
		o.moon.screenY = jsonFloat(m, "screenY", o.moon.screenY);
		o.moon.size = jsonFloat(m, "size", o.moon.size);
		o.moon.colour = jsonVec3(m, "colour", o.moon.colour);
		o.moon.halo = jsonVec3(m, "halo", o.moon.halo);
	}
	if (obj.contains("props") && obj["props"].is_array())
	{
		for (const auto& p : obj["props"])
		{
			if (!p.is_object())
			{
				continue;
			}
			PropSpec prop;
			prop.model = jsonString(p, "model");
			const std::string place = jsonString(p, "place");
			prop.place = (place == "padRing") ? PropSpec::Place::PadRing : (place == "sky") ? PropSpec::Place::Sky
				: (place == "repairBay") ? PropSpec::Place::RepairBay : PropSpec::Place::Floor;
			prop.count = std::clamp(jsonInt(p, "count", 1), 1, 32);
			prop.offset = jsonVec3(p, "offset", prop.offset);
			prop.scale = jsonFloat(p, "scale", prop.scale);
			prop.yaw = jsonFloat(p, "yaw", prop.yaw);
			prop.tint = parseVec4(p, "tint", prop.tint);
			prop.emissive = parseVec4(p, "emissive", prop.emissive);
			prop.flicker = jsonFloat(p, "flicker", prop.flicker);
			prop.rises = jsonBool(p, "rises", false);
			if (!prop.model.empty())
			{
				o.props.push_back(prop);
			}
		}
	}
	if (obj.contains("attachments") && obj["attachments"].is_array())
	{
		for (const auto& a : obj["attachments"])
		{
			if (!a.is_object())
			{
				continue;
			}
			AttachmentSpec spec;
			spec.model = jsonString(a, "model");
			if (spec.model.empty() || !parseAnchor(jsonString(a, "anchor"), spec.attachment.anchor))
			{
				debug(LOG_WARNING, "Design Bay: occasion \"%s\": an attachment needs a model and an anchor", o.id.c_str());
				continue;
			}
			spec.attachment.connector = jsonInt(a, "connector", 0);
			spec.attachment.at = jsonRange(a, "at", spec.attachment.at);
			spec.attachment.offset = jsonVec3(a, "offset", glm::vec3(0.f));
			spec.attachment.scale = jsonFloat(a, "scale", 1.f);
			spec.attachment.fit = jsonBool(a, "fit", false);
			spec.attachment.yaw = jsonFloat(a, "yaw", 0.f);
			spec.attachment.pitch = jsonFloat(a, "pitch", 0.f);
			spec.attachment.tint = parseVec4(a, "tint", glm::vec4(0.f));
			spec.attachment.emissive = parseVec4(a, "emissive", glm::vec4(0.f));
			spec.attachment.holo = std::clamp(jsonFloat(a, "holo", 0.f), 0.f, 1.f);
			spec.attachment.flicker = jsonBool(a, "flicker", false);
			spec.attachment.bob = jsonFloat(a, "bob", 0.f);
			o.attachments.push_back(spec);
		}
	}
	if (obj.contains("patient") && obj["patient"].is_object())
	{
		const auto& p = obj["patient"];
		o.patient.model = jsonString(p, "model");
		o.patient.scale = jsonFloat(p, "scale", 1.f);
		o.patient.chance = std::clamp(jsonFloat(p, "chance", 1.f), 0.f, 1.f);
		o.patient.ghost = std::clamp(jsonFloat(p, "ghost", 0.f), 0.f, 1.f);
	}
	if (obj.contains("body") && obj["body"].is_object())
	{
		o.bodyModel = jsonString(obj["body"], "model");
		o.bodyName = jsonString(obj["body"], "name");
		o.propulsionName = jsonString(obj["body"], "propulsionName");
		o.bodyFirstOnly = jsonBool(obj["body"], "firstDesignOnly", true);
	}
	o.sparkColours = parseColours(obj, "sparks");
	o.lockFlash = parseVec4(obj, "lockFlash", glm::vec4(0.f));
	o.lockBurst = jsonBool(obj, "lockBurst", false);
	o.dustColours = parseColours(obj, "dustColours");
	o.hop = jsonBool(obj, "hop", false);
	return o;
}

void OccasionBook::load()
{
	*this = OccasionBook();
	loaded = true;

	nlohmann::json root;
	if (!loadJsonFile(kOccasionsFile, root, true))
	{
		return;
	}
	if (root.contains("occasions") && root["occasions"].is_array())
	{
		for (const auto& o : root["occasions"])
		{
			if (!o.is_object())
			{
				continue;
			}
			Occasion occasion = parseOccasion(o);
			if (occasion.id.empty())
			{
				continue;
			}
			// A table of dates that is about to run out (it needs extending from an almanac)
			for (const auto& when : occasion.when)
			{
				CivilDate last;
				if (when.lastDate(last) && daysFromCivil(last) < occasionClockNow(0.0).days() + 2 * 365)
				{
					debug(LOG_INFO, "Design Bay: occasion \"%s\": its dates run out in %d", occasion.id.c_str(), last.year);
				}
			}
			occasions.push_back(occasion);
		}
	}
	if (root.contains("surprises") && root["surprises"].is_object())
	{
		const auto& s = root["surprises"];
		surprises.glitch = std::clamp(jsonFloat(s, "glitch", 0.f), 0.f, 1.f);
		surprises.golden = std::clamp(jsonFloat(s, "golden", 0.f), 0.f, 1.f);
		surprises.duck = std::clamp(jsonFloat(s, "duck", 0.f), 0.f, 1.f);
		surprises.flyby = std::clamp(jsonFloat(s, "flyby", 0.f), 0.f, 1.f);
		surprises.duckModel = jsonString(s, "duckModel");
		surprises.duckScale = jsonFloat(s, "duckScale", 1.f);
	}
}

const Occasion* OccasionBook::find(const std::string& id) const
{
	for (const auto& o : occasions)
	{
		if (o.id == id)
		{
			return &o;
		}
	}
	return nullptr;
}

std::vector<const Occasion*> OccasionBook::resolve(const LocalClock& clock) const
{
	std::vector<const Occasion*> out;
	for (const auto& o : occasions)
	{
		if (!o.stacks && o.matches(clock))
		{
			out.push_back(&o);
			break;
		}
	}
	for (const auto& o : occasions)
	{
		if (o.stacks && o.matches(clock))
		{
			out.push_back(&o);
		}
	}
	return out;
}

} // namespace menuscene
