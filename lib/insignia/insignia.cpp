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

#include "insignia.h"

#include <nlohmann/json.hpp>
#include <sodium.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace insignia
{

static const unsigned char builtinData[] = {
#include "insignia-v1.json.inc"
};

bool Features::operator==(Features const &o) const
{
	return shape == o.shape && division == o.division && charge == o.charge && fieldColor == o.fieldColor
		&& secondColor == o.secondColor && chargeColor == o.chargeColor && count == o.count && notches == o.notches
		&& band == o.band && bandColor == o.bandColor && chiefColor == o.chiefColor && chiefCharge == o.chiefCharge;
}

namespace
{

struct Named
{
	std::string name;
	std::string path;
};

struct Color
{
	std::string name;
	std::string hex;
	std::string ink;
};

struct Placement
{
	std::string transform;
	std::string shadow;
	std::string strokeWidth;
};

struct Notch
{
	std::string x1, y1, x2, y2;
};

struct Blocked
{
	int charge = 0;
	int anyColor = -1;              ///< the rule matches this color anywhere in the scheme, or
	std::vector<int> divisions;     ///< these divisions
};

typedef std::array<int, 3> Scheme;

/// A layer's stream: block i is SHA-256(output || tag || layer || i as 4 bytes, big-endian), read from the most
/// significant bit. A choice among n reads ceil(log2(n)) bits, and reads again while the value is n or more.
class Stream
{
public:
	Stream(Output const &output, std::string const &tag, char const *layer)
	{
		message.assign(output.begin(), output.end());
		message.insert(message.end(), tag.begin(), tag.end());
		for (char const *c = layer; *c; ++c)
		{
			message.push_back(static_cast<uint8_t>(*c));
		}
		message.resize(message.size() + 4);
	}

	int pick(int n)
	{
		if (n < 1)
		{
			throw std::logic_error("a choice among no values");
		}
		if (n == 1)
		{
			return 0;
		}
		int k = 0;
		while ((1 << k) < n)
		{
			++k;
		}
		for (;;)
		{
			int v = 0;
			for (int i = 0; i < k; ++i)
			{
				v = v * 2 + bit();
			}
			if (v < n)
			{
				return v;
			}
		}
	}

private:
	int bit()
	{
		const uint32_t i = pos++;
		const uint32_t b = i >> 8;
		while (blocks.size() <= b)
		{
			const uint32_t n = static_cast<uint32_t>(blocks.size());
			const size_t at = message.size() - 4;
			message[at] = static_cast<uint8_t>(n >> 24);
			message[at + 1] = static_cast<uint8_t>(n >> 16);
			message[at + 2] = static_cast<uint8_t>(n >> 8);
			message[at + 3] = static_cast<uint8_t>(n);
			Output h;
			crypto_hash_sha256(h.data(), message.data(), message.size());
			blocks.push_back(h);
		}
		return (blocks[b][(i & 255) >> 3] >> (7 - (i & 7))) & 1;
	}

	std::vector<uint8_t> message;
	std::vector<Output> blocks;
	uint32_t pos = 0;
};

}

struct Mark::Data
{
	std::string salt;
	uint32_t passes = 0;
	uint64_t memoryBytes = 0;
	std::string streamTag;
	std::string alphabet;
	std::vector<int> groups;
	std::vector<Color> palette;
	std::vector<std::vector<int>> contrast;
	int minSecondField = 0, minChargeField = 0, minChargeSecond = 0, minBandField = 0, minChiefField = 0;
	int starColor = -1;             ///< the color a star never touches
	int star = -1;
	std::vector<Blocked> blocked;
	std::vector<Named> shapes, divisions, bands, charges;
	std::vector<std::vector<Placement>> arrangements;
	std::vector<Notch> notches;
	std::string outline, bezel, notchOn, notchOff, notchOnWidth, notchOffWidth, outer, inner, chief, chiefCharge;

	std::vector<Scheme> schemes;
	size_t starSchemes = 0;

	int colorCount() const { return static_cast<int>(palette.size()); }

	/// The colors a band may take on this scheme. A star's band is never the star's excluded color.
	std::vector<int> bandColors(Scheme const &s, int charge) const
	{
		std::vector<int> ok;
		for (int i = 0; i < colorCount(); ++i)
		{
			if (i != s[0] && i != s[1] && i != s[2] && contrast[i][s[0]] >= minBandField
				&& !(charge == star && i == starColor))
			{
				ok.push_back(i);
			}
		}
		return ok;
	}

	std::vector<int> chiefColors(int field) const
	{
		std::vector<int> ok;
		for (int i = 0; i < colorCount(); ++i)
		{
			if (i != field && contrast[i][field] >= minChiefField)
			{
				ok.push_back(i);
			}
		}
		return ok;
	}

	bool isBlocked(Features const &f) const
	{
		for (auto const &b : blocked)
		{
			if (f.charge != b.charge)
			{
				continue;
			}
			if (b.anyColor >= 0 && (f.fieldColor == b.anyColor || f.secondColor == b.anyColor || f.chargeColor == b.anyColor))
			{
				return true;
			}
			if (std::find(b.divisions.begin(), b.divisions.end(), f.division) != b.divisions.end())
			{
				return true;
			}
		}
		return false;
	}
};

// ---- loading ------------------------------------------------------------------------------------

using nlohmann::json;

static std::string str(json const &j, char const *key)
{
	return j.at(key).get<std::string>();
}

template <typename T>
static int indexOf(std::vector<T> const &list, std::string const &name)
{
	for (size_t i = 0; i < list.size(); ++i)
	{
		if (list[i].name == name)
		{
			return static_cast<int>(i);
		}
	}
	throw std::runtime_error("unknown name: " + name);
}

static std::vector<Named> namedList(json const &j, char const *key)
{
	std::vector<Named> out;
	for (auto const &e : j.at(key))
	{
		out.push_back(Named{str(e, "name"), str(e, "path")});
	}
	return out;
}

static bool isXmlName(std::string const &s)
{
	if (s.empty() || !std::isalpha(static_cast<unsigned char>(s[0])))
	{
		return false;
	}
	return std::all_of(s.begin(), s.end(), [](char c) {
		return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
	});
}

std::unique_ptr<Mark> Mark::fromJSON(std::string const &text, std::string *error)
{
	auto d = std::make_unique<Data>();
	try {
		json j = json::parse(text);
		if (str(j, "version") != "wz2100-insignia-v1")
		{
			throw std::runtime_error("unsupported data version");
		}
		auto const &a = j.at("argon2id");
		d->salt = str(a, "salt");
		d->passes = a.at("passes").get<uint32_t>();
		d->memoryBytes = a.at("memoryKiB").get<uint64_t>() * 1024;
		if (a.at("version").get<int>() != 19 || a.at("lanes").get<int>() != 1 || a.at("outputBytes").get<int>() != 32
			|| d->salt.size() != crypto_pwhash_SALTBYTES)
		{
			throw std::runtime_error("Argon2id settings libsodium can't run");
		}
		d->streamTag = str(j, "streamTag");
		d->alphabet = str(j.at("fingerprint"), "alphabet");
		d->groups = j.at("fingerprint").at("groups").get<std::vector<int>>();
		if (d->alphabet.size() != 16)
		{
			throw std::runtime_error("the fingerprint alphabet must have 16 letters");
		}
		for (auto const &c : j.at("palette"))
		{
			d->palette.push_back(Color{str(c, "name"), str(c, "hex"), str(c, "ink")});
		}
		d->contrast = j.at("contrast").get<std::vector<std::vector<int>>>();
		if (d->contrast.size() != d->palette.size())
		{
			throw std::runtime_error("the contrast table doesn't match the palette");
		}
		for (auto const &row : d->contrast)
		{
			if (row.size() != d->palette.size())
			{
				throw std::runtime_error("the contrast table doesn't match the palette");
			}
		}
		d->shapes = namedList(j, "shapes");
		d->divisions = namedList(j, "divisions");
		d->bands = namedList(j, "bands");
		d->charges = namedList(j, "charges");
		for (auto const &arr : j.at("arrangements"))
		{
			std::vector<Placement> placements;
			for (auto const &p : arr.at("charges"))
			{
				placements.push_back(Placement{str(p, "transform"), str(p, "shadow"), str(p, "strokeWidth")});
			}
			d->arrangements.push_back(std::move(placements));
		}
		for (auto const &n : j.at("notches"))
		{
			d->notches.push_back(Notch{str(n, "x1"), str(n, "y1"), str(n, "x2"), str(n, "y2")});
		}
		if (d->notches.size() != Features().notches.size())
		{
			throw std::runtime_error("there must be 8 notches");
		}
		auto const &dr = j.at("drawing");
		d->outline = str(dr, "outline");
		d->bezel = str(dr, "bezel");
		d->notchOn = str(dr, "notchOn");
		d->notchOff = str(dr, "notchOff");
		d->notchOnWidth = str(dr, "notchOnWidth");
		d->notchOffWidth = str(dr, "notchOffWidth");
		d->outer = str(dr, "outer");
		d->inner = str(dr, "inner");
		d->chief = str(dr, "chief");
		d->chiefCharge = str(dr, "chiefCharge");

		auto const &r = j.at("rules");
		d->minSecondField = r.at("secondColor").at("minContrastField").get<int>();
		d->minChargeField = r.at("chargeColor").at("minContrastField").get<int>();
		d->minChargeSecond = r.at("chargeColor").at("minContrastSecond").get<int>();
		d->minBandField = r.at("bandColor").at("minContrastField").get<int>();
		d->minChiefField = r.at("chiefColor").at("minContrastField").get<int>();
		d->starColor = indexOf(d->palette, str(r, "starColorExcluded"));
		d->star = indexOf(d->charges, "Star");
		for (auto const &b : r.at("blocked"))
		{
			Blocked rule;
			rule.charge = indexOf(d->charges, str(b, "charge"));
			if (b.contains("anyColor"))
			{
				rule.anyColor = indexOf(d->palette, str(b, "anyColor"));
			}
			else
			{
				for (auto const &div : b.at("division"))
				{
					rule.divisions.push_back(indexOf(d->divisions, div.get<std::string>()));
				}
			}
			d->blocked.push_back(std::move(rule));
		}

		if (d->shapes.empty() || d->divisions.empty() || d->charges.size() < 2 || d->arrangements.empty())
		{
			throw std::runtime_error("an empty table");
		}

		// every valid (field, second, charge) scheme, in a fixed order
		auto const &C = d->contrast;
		const int n = d->colorCount();
		for (int t1 = 0; t1 < n; ++t1)
		{
			for (int t2 = 0; t2 < n; ++t2)
			{
				if (t2 == t1 || C[t2][t1] < d->minSecondField)
				{
					continue;
				}
				bool any = false;
				for (int t3 = 0; t3 < n; ++t3)
				{
					if (t3 != t1 && t3 != t2 && C[t3][t1] >= d->minChargeField && C[t3][t2] >= d->minChargeSecond)
					{
						d->schemes.push_back(Scheme{t1, t2, t3});
						any = true;
					}
				}
				if (!any)
				{
					throw std::runtime_error("no charge color for a scheme");
				}
			}
		}
		for (auto const &s : d->schemes)
		{
			const bool red = std::find(s.begin(), s.end(), d->starColor) != s.end();
			if (!red)
			{
				++d->starSchemes;
			}
			if (d->bandColors(s, -1).empty() || d->chiefColors(s[0]).empty() || (!red && d->bandColors(s, d->star).empty()))
			{
				throw std::runtime_error("an empty color list");
			}
		}
		if (d->schemes.empty() || d->starSchemes == 0)
		{
			throw std::runtime_error("no color schemes");
		}
	}
	catch (std::exception const &e) {
		if (error)
		{
			*error = e.what();
		}
		return nullptr;
	}
	return std::unique_ptr<Mark>(new Mark(std::move(d)));
}

Mark const &Mark::v1()
{
	static std::unique_ptr<Mark> mark = [] {
		std::string error;
		auto m = fromJSON(std::string(reinterpret_cast<char const *>(builtinData), sizeof(builtinData)), &error);
		if (!m)
		{
			fprintf(stderr, "The built-in insignia data is broken: %s\n", error.c_str());
			abort();
		}
		return m;
	}();
	return *mark;
}

Mark::Mark(std::unique_ptr<Data> data) : d(std::move(data)) { }
Mark::~Mark() = default;

size_t Mark::schemeCount() const
{
	return d->schemes.size();
}

// ---- derivation ---------------------------------------------------------------------------------

std::vector<uint8_t> Mark::markInput(std::vector<uint8_t> const &id)
{
	return id;
}

bool Mark::derive(std::vector<uint8_t> const &input, Output &output) const
{
	return crypto_pwhash(output.data(), output.size(), reinterpret_cast<char const *>(input.data()), input.size(),
		reinterpret_cast<unsigned char const *>(d->salt.data()), d->passes, static_cast<size_t>(d->memoryBytes),
		crypto_pwhash_ALG_ARGON2ID13) == 0;
}

Features Mark::features(Output const &output) const
{
	auto layer = [&](char const *name) { return Stream(output, d->streamTag, name); };
	auto count = [](auto const &list) { return static_cast<int>(list.size()); };
	Features f;
	f.shape = layer("shape").pick(count(d->shapes));
	f.division = layer("division").pick(count(d->divisions));
	Stream rc = layer("charge");
	f.charge = rc.pick(count(d->charges));
	// one even pick among the valid schemes. For a star the stream draws again until the scheme has no red.
	Stream rs = layer("colors");
	Scheme s = d->schemes[rs.pick(count(d->schemes))];
	if (f.charge == d->star)
	{
		while (std::find(s.begin(), s.end(), d->starColor) != s.end())
		{
			s = d->schemes[rs.pick(count(d->schemes))];
		}
	}
	f.fieldColor = s[0];
	f.secondColor = s[1];
	f.chargeColor = s[2];
	while (d->isBlocked(f))
	{
		f.charge = rc.pick(count(d->charges));
	}
	f.count = layer("count").pick(count(d->arrangements));
	Stream rn = layer("notches");
	for (auto &notch : f.notches)
	{
		notch = static_cast<uint8_t>(rn.pick(2));
	}
	f.band = layer("band").pick(count(d->bands) + 1);
	f.bandColor = -1;
	if (f.band)
	{
		auto ok = d->bandColors(s, f.charge);
		f.bandColor = ok[layer("band color").pick(count(ok))];
	}
	auto ok = d->chiefColors(f.fieldColor);
	f.chiefColor = ok[layer("chief color").pick(count(ok))];
	// a star in a red chief draws again, like a star on a red field
	Stream rh = layer("chief charge");
	f.chiefCharge = rh.pick(count(d->charges));
	while (f.chiefCharge == d->star && f.chiefColor == d->starColor)
	{
		f.chiefCharge = rh.pick(count(d->charges));
	}
	return f;
}

double Mark::bits(Features const &f) const
{
	auto lg = [](size_t n) { return std::log2(static_cast<double>(n)); };
	double b = lg(d->shapes.size()) + lg(d->divisions.size()) + lg(d->charges.size());
	b += lg(f.charge == d->star ? d->starSchemes : d->schemes.size());
	b += lg(d->arrangements.size()) + static_cast<double>(d->notches.size()) + lg(d->bands.size() + 1);
	if (f.band)
	{
		b += lg(d->bandColors(Scheme{f.fieldColor, f.secondColor, f.chargeColor}, f.charge).size());
	}
	b += lg(d->chiefColors(f.fieldColor).size());
	return b + lg(d->charges.size() - (f.chiefColor == d->starColor ? 1 : 0));
}

std::string Mark::fingerprint(Output const &output) const
{
	std::string letters;
	for (size_t i = 0; i < 6; ++i)
	{
		letters += d->alphabet[output[i] >> 4];
		letters += d->alphabet[output[i] & 15];
	}
	std::string out;
	size_t at = 0;
	for (int n : d->groups)
	{
		if (!out.empty())
		{
			out += ' ';
		}
		out += letters.substr(at, static_cast<size_t>(n));
		at += static_cast<size_t>(n);
	}
	return out;
}

// ---- drawing ------------------------------------------------------------------------------------

std::string Mark::svg(Features const &f, int size, std::string const &id) const
{
	if (size < 1 || !isXmlName(id))
	{
		return std::string();
	}
	auto const &shape = d->shapes[f.shape].path;
	auto const &ol = d->outline;
	auto const &P = d->palette;
	const std::string sz = std::to_string(size);
	std::string s;
	s.reserve(4096);
	s += "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\" width=\"" + sz + "\" height=\"" + sz + "\">";
	s += "<defs><clipPath id=\"" + id + "\"><path d=\"" + shape + "\"/></clipPath>";
	s += "<linearGradient id=\"" + id + "g\" x1=\"0\" y1=\"0\" x2=\"0\" y2=\"1\"><stop offset=\"0\" stop-color=\"#fff\" stop-opacity=\".16\"/>"
		"<stop offset=\".5\" stop-color=\"#fff\" stop-opacity=\"0\"/><stop offset=\"1\" stop-color=\"#000\" stop-opacity=\".22\"/></linearGradient></defs>";
	for (size_t i = 0; i < d->notches.size(); ++i)
	{
		auto const &n = d->notches[i];
		const bool on = f.notches[i] != 0;
		s += "<line x1=\"" + n.x1 + "\" y1=\"" + n.y1 + "\" x2=\"" + n.x2 + "\" y2=\"" + n.y2 + "\" stroke=\""
			+ (on ? d->notchOn : d->notchOff) + "\" stroke-width=\"" + (on ? d->notchOnWidth : d->notchOffWidth) + "\"/>";
	}
	s += "<g transform=\"" + d->outer + "\"><path d=\"" + shape + "\" fill=\"" + d->bezel + "\"/>";
	s += "<g transform=\"" + d->inner + "\"><path d=\"" + shape + "\" fill=\"" + P[f.fieldColor].hex + "\" stroke=\"" + ol + "\" stroke-width=\"1.4\"/>";
	auto const &div = d->divisions[f.division].path;
	if (!div.empty())
	{
		s += "<path d=\"" + div + "\" fill=\"" + P[f.secondColor].hex + "\" clip-path=\"url(#" + id + ")\" stroke=\"" + ol
			+ "\" stroke-width=\"1.6\" stroke-linejoin=\"miter\"/>";
	}
	if (f.band)
	{
		s += "<path d=\"" + d->bands[f.band - 1].path + "\" fill=\"" + P[f.bandColor].hex + "\" stroke=\"" + ol
			+ "\" stroke-width=\"1.6\" clip-path=\"url(#" + id + ")\"/>";
	}
	auto const &cc = P[f.chiefColor];
	s += "<path d=\"" + d->chief + "\" fill=\"" + cc.hex + "\" stroke=\"" + ol + "\" stroke-width=\"1.6\" stroke-linejoin=\"miter\" clip-path=\"url(#" + id + ")\"/>";
	s += "<path d=\"" + d->charges[f.chiefCharge].path + "\" transform=\"" + d->chiefCharge + "\" fill=\"" + cc.ink + "\"/>";
	s += "<path d=\"" + shape + "\" fill=\"url(#" + id + "g)\"/>";
	auto const &ch = d->charges[f.charge].path;
	for (auto const &a : d->arrangements[f.count])
	{
		s += "<path d=\"" + ch + "\" transform=\"" + a.shadow + "\" fill=\"#000\" fill-opacity=\".45\"/>";
		s += "<path d=\"" + ch + "\" transform=\"" + a.transform + "\" fill=\"" + P[f.chargeColor].hex + "\" stroke=\"" + ol
			+ "\" stroke-width=\"" + a.strokeWidth + "\" stroke-linejoin=\"round\" paint-order=\"stroke\"/>";
	}
	s += "</g><path d=\"" + shape + "\" fill=\"none\" stroke=\"#fff\" stroke-opacity=\".5\" stroke-width=\"1.1\"/></g></svg>";
	return s;
}

std::string Mark::describe(Features const &f) const
{
	auto lower = [](std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	};
	auto lc = [&](int i) { return lower(d->palette[i].name); };
	auto an = [](std::string const &w) {
		return (!w.empty() && std::string("aeiou").find(w[0]) != std::string::npos ? "an " : "a ") + w;
	};
	static char const *const counts[] = {"one", "two", "three", "four"};
	std::string out = d->palette[f.fieldColor].name + " " + lower(d->shapes[f.shape].name);
	if (!d->divisions[f.division].path.empty())
	{
		out += ", " + lower(d->divisions[f.division].name) + " " + lc(f.secondColor);
	}
	if (f.band)
	{
		out += ", " + an(lc(f.bandColor)) + " " + lower(d->bands[f.band - 1].name);
	}
	out += std::string(", ") + (f.count < 4 ? counts[f.count] : "many") + " " + lc(f.chargeColor) + " "
		+ lower(d->charges[f.charge].name) + (f.count ? "s" : "");
	out += ", " + lc(f.chiefColor) + " chief with " + an(lower(d->charges[f.chiefCharge].name));
	return out;
}

}
