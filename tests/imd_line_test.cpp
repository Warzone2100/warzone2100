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

// Unit tests for imdGetNextLine() and IMD_LineFields in lib/ivis_opengl/imdlinereader.h.
// Build with -DWZ_BUILD_IMD_LINE_TEST=ON (target: imd_line_test). Exits nonzero on failure.

#include "lib/ivis_opengl/imdlinereader.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

static int failures = 0;
static int checks = 0;

/// All the lines imdGetNextLine() returns for text, stopping after a generous step limit.
static std::vector<std::string> readAll(const std::string &text, bool &finished)
{
	std::vector<std::string> lines;
	const char *p = text.data();
	const char *end = text.data() + text.size();
	IMD_Line line;
	finished = false;
	for (size_t steps = 0; steps <= text.size() + 1; ++steps)
	{
		if (!imdGetNextLine(p, end, line))
		{
			finished = true;
			return lines;
		}
		lines.push_back(line.lineContents);
		if (line.pNextLineBegin < p || line.pNextLineBegin > end)
		{
			return lines;   // not finished: the reader went backwards or past the end
		}
		p = line.pNextLineBegin;
	}
	return lines;
}

/// The lines as the PIE format defines them: split at '\n' and '\r', drop everything from a '#',
/// and skip lines with nothing but spaces and tabs left.
static std::vector<std::string> reference(const std::string &text)
{
	std::vector<std::string> lines;
	std::string current;
	auto flush = [&]() {
		const std::string content = current.substr(0, current.find('#'));
		if (content.find_first_not_of(" \t") != std::string::npos)
		{
			lines.push_back(content);
		}
		current.clear();
	};
	for (char c : text)
	{
		if (c == '\n' || c == '\r')
		{
			flush();
		}
		else
		{
			current += c;
		}
	}
	flush();
	return lines;
}

static std::string printable(const std::string &s)
{
	std::string out;
	for (char c : s)
	{
		if (c == '\n') { out += "\\n"; }
		else if (c == '\r') { out += "\\r"; }
		else if (c == '\t') { out += "\\t"; }
		else { out += c; }
	}
	return out;
}

static void check(const std::string &text, const std::vector<std::string> &expected)
{
	++checks;
	bool finished = false;
	const std::vector<std::string> actual = readAll(text, finished);
	if (!finished || actual != expected)
	{
		++failures;
		std::printf("FAIL: \"%s\"%s\n  got:     ", printable(text).c_str(), finished ? "" : " (did not finish)");
		for (const auto &l : actual) { std::printf(" [%s]", printable(l).c_str()); }
		std::printf("\n  expected:");
		for (const auto &l : expected) { std::printf(" [%s]", printable(l).c_str()); }
		std::printf("\n");
	}
}


// ---- IMD_LineFields ----

static bool sameBits(float a, float b)
{
	return std::memcmp(&a, &b, sizeof(float)) == 0;
}

static void checkFields(bool ok, const char *what)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL: %s\n", what);
	}
}

static bool floatIs(const char *text, float expected)
{
	const std::string line(text);
	IMD_LineFields fields(line);
	float value = -12345.f;
	return fields.readFloat(value) && sameBits(value, expected);
}

static bool floatRejected(const char *text)
{
	const std::string line(text);
	IMD_LineFields fields(line);
	float value = 0.f;
	return !fields.readFloat(value);
}

static void testFields()
{
	// the fields of a textured, animated polygon line, as sscanf's "%x %u %u %u %u %d %d %f %f %f %f %f %f %f %f" reads them
	{
		const std::string line = "4200 3 0 1 2 8 50 16 16 0.25 0.5\t1 .75   +0.125 -0";
		IMD_LineFields fields(line);
		uint32_t flags = 0, npoints = 0, a = 0, b = 0, c = 0;
		int frames = 0, rate = 0;
		float w = 0, h = 0, uv[6] = {};
		bool ok = fields.readHex(flags) && fields.readUnsigned(npoints) && fields.readUnsigned(a) && fields.readUnsigned(b) && fields.readUnsigned(c)
		          && fields.readInt(frames) && fields.readInt(rate) && fields.readFloat(w) && fields.readFloat(h);
		for (float &x : uv)
		{
			ok = ok && fields.readFloat(x);
		}
		checkFields(ok && flags == 0x4200 && npoints == 3 && a == 0 && b == 1 && c == 2 && frames == 8 && rate == 50 && w == 16.f && h == 16.f
		            && uv[0] == 0.25f && uv[1] == 0.5f && uv[2] == 1.f && uv[3] == 0.75f && uv[4] == 0.125f && sameBits(uv[5], -0.f), "polygon line");
		checkFields(!fields.readFloat(uv[0]), "nothing left after the last field");
	}

	// what sscanf also accepts
	{
		const std::string line = "0x200 +7 -3 1.5-2";
		IMD_LineFields fields(line);
		uint32_t flags = 0, u = 0;
		int i = 0;
		float x = 0, y = 0;
		checkFields(fields.readHex(flags) && flags == 0x200, "hex with 0x");
		checkFields(fields.readUnsigned(u) && u == 7, "leading +");
		checkFields(fields.readInt(i) && i == -3, "negative int");
		checkFields(fields.readFloat(x) && fields.readFloat(y) && x == 1.5f && y == -2.f, "a number ending where the next one's sign starts");
	}

	// the nearest float, including ties, subnormals and underflow (as a correct strtof gives)
	checkFields(floatIs("0.1", 0.1f), "0.1");
	checkFields(floatIs("16777217", 16777216.f), "halfway between two floats rounds to even");
	checkFields(floatIs("16777219", 16777220.f), "halfway between two floats rounds to even (up)");
	checkFields(floatIs("1e-40", 1e-40f), "subnormal");
	checkFields(floatIs("1e-60", 0.f), "underflow to zero");
	checkFields(floatIs("3.4028235e38", 3.4028235e38f), "largest float");

	// what is rejected
	checkFields(floatRejected("nan"), "nan");
	checkFields(floatRejected("-inf"), "infinity");
	checkFields(floatRejected("1e39"), "too large for a float");
	checkFields(floatRejected(""), "empty");
	checkFields(floatRejected("   "), "only spaces");
	checkFields(floatRejected("abc"), "not a number");
	checkFields(floatRejected("+-1"), "two signs");
	{
		const std::string line = "-1 4294967296 0x";
		IMD_LineFields fields(line);
		uint32_t u = 0;
		checkFields(!fields.readUnsigned(u), "negative unsigned");
		const std::string tooLarge = "4294967296";
		IMD_LineFields fields2(tooLarge);
		checkFields(!fields2.readUnsigned(u), "unsigned too large");
		const std::string hexOnly = "0x";
		IMD_LineFields fields3(hexOnly);
		checkFields(fields3.readHex(u) && u == 0, "\"0x\" alone reads as 0, as with sscanf");
	}

	// random short decimals, the way model files write them, against sscanf
	std::mt19937 rng(2100);
	char text[64];
	for (int i = 0; i < 200000; ++i)
	{
		const int whole = static_cast<int>(rng() % 20001) - 10000;
		const int decimals = static_cast<int>(rng() % 7);
		unsigned limit = 1;
		for (int d = 0; d < decimals; ++d)
		{
			limit *= 10;
		}
		const unsigned fraction = static_cast<unsigned>(rng() % limit);
		if (decimals > 0)
		{
			std::snprintf(text, sizeof(text), "%d.%0*u", whole, decimals, fraction);
		}
		else
		{
			std::snprintf(text, sizeof(text), "%d", whole);
		}
		float expected = 0.f;
		std::sscanf(text, "%f", &expected);
		if (!floatIs(text, expected))
		{
			checkFields(false, text);
		}
	}
	++checks;
}

int main()
{
	testFields();

	// files without comments
	check("PIE 4\nTYPE 10200\n", {"PIE 4", "TYPE 10200"});
	check("PIE 4\r\nTYPE 10200\r\n", {"PIE 4", "TYPE 10200"});
	check("PIE 4\n\n\n\tPOINTS 3", {"PIE 4", "\tPOINTS 3"});
	check("", {});
	check("\n\r\n", {});

	// comments
	check("PIE 4\n# comment\nTYPE 10200\n", {"PIE 4", "TYPE 10200"});
	check("# first\n# second\nPIE 4\n", {"PIE 4"});
	check("PIE 4\n  \t# indented comment\nTYPE 1\n", {"PIE 4", "TYPE 1"});
	check("PIE 4\nTYPE 1 # trailing comment\n", {"PIE 4", "TYPE 1 "});
	check("PIE 4\n#\n\n#x\r\nA\n", {"PIE 4", "A"});
	check("PIE 4\n# comment on the last line", {"PIE 4"});
	check("PIE 4\n# comment on the last line\n\n", {"PIE 4"});
	check("#", {});

	// lines with only spaces and tabs
	check("PIE 4\n   \nTYPE 1\n", {"PIE 4", "TYPE 1"});
	check("PIE 4\n\t \t", {"PIE 4"});

	// random text from the characters that matter, against the reference
	std::mt19937 rng(2100);
	const char alphabet[] = {'a', '1', ' ', '\t', '#', '\n', '\r'};
	std::uniform_int_distribution<size_t> pick(0, sizeof(alphabet) - 1);
	std::uniform_int_distribution<size_t> length(0, 40);
	for (int i = 0; i < 20000; ++i)
	{
		std::string text;
		for (size_t n = length(rng); n > 0; --n)
		{
			text += alphabet[pick(rng)];
		}
		check(text, reference(text));
	}

	std::printf("%d of %d checks failed\n", failures, checks);
	return failures == 0 ? 0 : 1;
}
