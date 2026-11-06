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

// Unit tests for imdGetNextLine() in lib/ivis_opengl/imdlinereader.h.
// Build with -DWZ_BUILD_IMD_LINE_TEST=ON (target: imd_line_test). Exits nonzero on failure.

#include "lib/ivis_opengl/imdlinereader.h"

#include <cstdio>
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

int main()
{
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
