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

// Checks lib/insignia against lib/insignia/test/vectors-v1.json: the mark input, Argon2id through libsodium, the
// fingerprint, the features and the SVG text.
//   insignia_test [path/to/vectors-v1.json] [--no-argon2]

#include "lib/insignia/insignia.h"

#include <nlohmann/json.hpp>
#include <sodium.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#ifndef INSIGNIA_VECTORS
#define INSIGNIA_VECTORS "lib/insignia/test/vectors-v1.json"
#endif

using nlohmann::json;

static int failed = 0;

static void expect(bool ok, std::string const &what)
{
	if (!ok)
	{
		++failed;
		printf("FAIL %s\n", what.c_str());
	}
}

static std::string toHex(uint8_t const *data, size_t size)
{
	std::string out(size * 2 + 1, '\0');
	sodium_bin2hex(&out[0], out.size(), data, size);
	out.pop_back();
	return out;
}

static std::vector<uint8_t> fromHex(std::string const &hex)
{
	std::vector<uint8_t> out(hex.size() / 2);
	size_t len = 0;
	sodium_hex2bin(out.data(), out.size(), hex.c_str(), hex.size(), nullptr, &len, nullptr);
	out.resize(len);
	return out;
}

static std::vector<uint8_t> fromBase64(std::string const &text)
{
	std::vector<uint8_t> out(text.size());
	size_t len = 0;
	sodium_base642bin(out.data(), out.size(), text.c_str(), text.size(), nullptr, &len, nullptr, sodium_base64_VARIANT_ORIGINAL);
	out.resize(len);
	return out;
}

static insignia::Output toOutput(std::string const &hex)
{
	insignia::Output o = {};
	auto bytes = fromHex(hex);
	if (bytes.size() == o.size())
	{
		std::copy(bytes.begin(), bytes.end(), o.begin());
	}
	return o;
}

static insignia::Features toFeatures(json const &j)
{
	insignia::Features f;
	f.shape = j.at("shape").get<int>();
	f.division = j.at("division").get<int>();
	f.charge = j.at("charge").get<int>();
	f.fieldColor = j.at("fieldColor").get<int>();
	f.secondColor = j.at("secondColor").get<int>();
	f.chargeColor = j.at("chargeColor").get<int>();
	f.count = j.at("count").get<int>();
	auto notches = j.at("notches").get<std::vector<int>>();
	for (size_t i = 0; i < f.notches.size() && i < notches.size(); ++i)
	{
		f.notches[i] = static_cast<uint8_t>(notches[i]);
	}
	f.band = j.at("band").get<int>();
	f.bandColor = j.at("bandColor").get<int>();
	f.chiefColor = j.at("chiefColor").get<int>();
	f.chiefCharge = j.at("chiefCharge").get<int>();
	return f;
}

int main(int argc, char **argv)
{
	std::string path = INSIGNIA_VECTORS;
	bool argon2 = true;
	for (int i = 1; i < argc; ++i)
	{
		if (!strcmp(argv[i], "--no-argon2"))
		{
			argon2 = false;
		}
		else
		{
			path = argv[i];
		}
	}
	if (sodium_init() < 0)
	{
		printf("libsodium failed to start\n");
		return 1;
	}
	std::ifstream file(path);
	if (!file)
	{
		printf("Can't open %s\n", path.c_str());
		return 1;
	}
	std::stringstream text;
	text << file.rdbuf();
	json V = json::parse(text.str());
	auto const &mark = insignia::Mark::v1();

	size_t marks = 0, features = 0;
	for (auto const &m : V.at("marks"))
	{
		const std::string label = m.at("label").get<std::string>();
		auto input = insignia::Mark::markInput(fromBase64(m.at("id").get<std::string>()));
		expect(toHex(input.data(), input.size()) == m.at("input").get<std::string>(), "input of " + label);
		if (argon2)
		{
			insignia::Output out = {};
			expect(mark.derive(input, out) && toHex(out.data(), out.size()) == m.at("output").get<std::string>(), "Argon2id of " + label);
		}
		expect(mark.fingerprint(toOutput(m.at("output").get<std::string>())) == m.at("fingerprint").get<std::string>(), "fingerprint of " + label);
		auto f = mark.features(toOutput(m.at("output").get<std::string>()));
		expect(f == toFeatures(m.at("features")), "features of " + label);
		expect(mark.svg(f) == m.at("svg").get<std::string>(), "SVG of " + label);
		++marks;
	}
	for (auto const &e : V.at("features"))
	{
		const std::string label = e.at("label").get<std::string>();
		auto f = mark.features(toOutput(e.at("output").get<std::string>()));
		expect(f == toFeatures(e.at("features")), "features of " + label);
		std::string svg = mark.svg(f);
		uint8_t hash[crypto_hash_sha256_BYTES];
		crypto_hash_sha256(hash, reinterpret_cast<unsigned char const *>(svg.data()), svg.size());
		expect(toHex(hash, sizeof(hash)) == e.at("svgSha256").get<std::string>(), "SVG of " + label);
		++features;
	}
	if (failed)
	{
		printf("%d failed\n", failed);
		return 1;
	}
	printf("ok: %zu marks%s, %zu feature vectors\n", marks, argon2 ? " (with Argon2id)" : "", features);
	return 0;
}
