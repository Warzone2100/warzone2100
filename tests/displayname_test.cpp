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

// Checks lib/framework/displayname: what player names it refuses and why, what sanitizing leaves, and which names
// look alike. Also that its Unicode data is from utf8proc's version.

#include "lib/framework/displayname.h"
#include "lib/framework/wzapp.h"

#include <utf8proc/utf8proc.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

// Stubs for the SDL-backend symbols framework/debug.cpp references (as in tests/framework_linktest.cpp)
bool wzIsFullscreen()
{
	return false;
}

bool wzChangeWindowMode(WINDOW_MODE, bool)
{
	return true;
}

void wzDisplayDialog(DialogType, const char*, const char*)
{
}

// Threads for framework/background_tasks.cpp (the game's are SDL's)
struct WZ_THREAD
{
	int (*func)(void *) = nullptr;
	void *data = nullptr;
	std::thread thread;
};

WZ_THREAD *wzThreadCreate(int (*threadFunc)(void *), void *data, const char *)
{
	WZ_THREAD *thread = new WZ_THREAD;
	thread->func = threadFunc;
	thread->data = data;
	return thread;
}

void wzThreadStart(WZ_THREAD *thread)
{
	thread->thread = std::thread([thread]() { thread->func(thread->data); });
}

int wzThreadJoin(WZ_THREAD *thread)
{
	if (thread->thread.joinable())
	{
		thread->thread.join();
	}
	delete thread;
	return 0;
}

void wzThreadDetach(WZ_THREAD *thread)
{
	thread->thread.detach();
	delete thread;
}

static int failed = 0;

static void expect(bool ok, std::string const &what)
{
	if (!ok)
	{
		++failed;
		printf("FAIL %s\n", what.c_str());
	}
}

static bool hasProblem(std::string const &name, DisplayNameProblem problem)
{
	const auto problems = checkPlayerName(name);
	return std::find(problems.begin(), problems.end(), problem) != problems.end();
}

static void testValid()
{
	for (const char *name : {"Buddy", "Player 1", "[WZ]-x+y_z", "Zo\xC3\xAB", "\xD0\x92\xD0\xB0\xD1\x81\xD1\x8F", "\xE6\x9D\xB1\xE4\xBA\xAC" "Tokyo",
		"\xE0\xB9\x84\xE0\xB8\x81\xE0\xB9\x88", "\xEC\x84\x9C\xEC\x9A\xB8" "Seoul", "Ahmed \xD8\xA3\xD8\xAD\xD9\x85\xD8\xAF"})
	{
		const auto problems = checkPlayerName(name);
		expect(problems.empty(), std::string("valid: ") + name + (problems.empty() ? "" : std::string(" (") + displayNameProblemToString(problems.front()) + ")"));
		expect(sanitizePlayerName(name) == name, std::string("sanitizing keeps: ") + name);
	}
}

static void testProblems()
{
	struct Case { std::string name; DisplayNameProblem problem; };
	const std::vector<Case> cases = {
		{"", DisplayNameProblem::Empty},
		{"ABCDEFGHIJKLMNOP", DisplayNameProblem::TooLong},
		{std::string("ab\xC0\x80"), DisplayNameProblem::InvalidUTF8},
		{"Zoe\xCC\x88", DisplayNameProblem::NotNormalized},
		{"a\tb", DisplayNameProblem::ControlChar},
		{"a\xC2\x85" "b", DisplayNameProblem::ControlChar},
		{"\xE2\x80\xAE" "evil", DisplayNameProblem::FormatChar},
		{"a\xE2\x80\x8B" "b", DisplayNameProblem::FormatChar},
		{"a\xCD\x8F" "b", DisplayNameProblem::DefaultIgnorable},
		{"a\xE3\x85\xA4" "b", DisplayNameProblem::BlankGlyph},
		{"a\xE2\xA0\x80" "b", DisplayNameProblem::BlankGlyph},
		{"a\xC2\xA0" "b", DisplayNameProblem::NonASCIISpace},
		{"a\xEE\x80\x80" "b", DisplayNameProblem::PrivateUse},
		{"a\xEF\xB7\x90" "b", DisplayNameProblem::Unassigned},
		{"a\xEF\xBF\xBD" "b", DisplayNameProblem::ReplacementChar},
		{"a.b", DisplayNameProblem::Punctuation},
		{" ab", DisplayNameProblem::LeadingSpace},
		{"ab ", DisplayNameProblem::TrailingSpace},
		{"a  b", DisplayNameProblem::RepeatedSpace},
		{"\xCC\x81" "ab", DisplayNameProblem::OrphanMark},
		{"\xE0\xA4\x83" "ab", DisplayNameProblem::OrphanMark},
		{"a\xCC\xB1\xCC\xB2\xCC\xB3\xCC\xB4", DisplayNameProblem::TooManyMarks},
		{"\xE2\x80\x8B", DisplayNameProblem::TooFewVisible},
		{"\xD0\x92uddy", DisplayNameProblem::MixedScripts},
		{"\xCE\x91\xCE\x92\xCE\x93 abc", DisplayNameProblem::MixedScripts},
	};
	for (const auto &c : cases)
	{
		expect(hasProblem(c.name, c.problem), "problem " + std::to_string(static_cast<int>(c.problem)) + ": " + c.name);
		expect(displayNameProblemToString(c.problem)[0] != '\0', "text for problem " + std::to_string(static_cast<int>(c.problem)));
	}
}

static void testSanitize()
{
	struct Case { std::string in; std::string out; };
	const std::vector<Case> cases = {
		{"  a  b  ", "a b"},
		{"a.b", "a_b"},
		{"Zoe\xCC\x88", "Zo\xC3\xAB"},
		{"e\xE2\x80\x8B\xCC\x81", "\xC3\xA9"},
		{"\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94",
			"\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94\xD0\x94"},
		{std::string("ab\xD0"), "ab"},
		{"\xE2\x80\x8B\xE2\x80\x8B", ""},
		{"\xCC\x81" "x\xCC\x81\xCC\x82\xCC\x83\xCC\x84", "x\xCC\x81\xCC\x82\xCC\x83"},
	};
	for (const auto &c : cases)
	{
		const std::string out = sanitizePlayerName(c.in);
		expect(out == c.out, "sanitize: \"" + c.in + "\" gave \"" + out + "\"");
	}
	// (mixed scripts are left, for the caller to refuse)
	expect(sanitizePlayerName("\xD0\x92uddy") == "\xD0\x92uddy", "sanitizing leaves mixed scripts");
}

static void testLookAlike()
{
	const char *buddy[] = {"Buddy", "BUDDY", "buddy", "\xD0\x92uddy", "\xEF\xBC\xA2\xEF\xBD\x95\xEF\xBD\x84\xEF\xBD\x84\xEF\xBD\x99"};
	for (const char *name : buddy)
	{
		expect(displayNamesLookAlike("Buddy", name), std::string("looks like Buddy: ") + name);
	}
	expect(displayNamesLookAlike("paypal", "\xD1\x80\xD0\xB0\xD1\x83\xD1\x80\xD0\xB0l"), "paypal in Cyrillic looks like paypal");
	expect(displayNamesLookAlike("\xD0\x92\xD0\xB0\xD1\x81\xD1\x8F", "\xD0\x92\xD0\x90\xD0\xA1\xD0\xAF"), "Cyrillic names ignore case");
	expect(!displayNamesLookAlike("Buddy", "Bobby"), "Buddy doesn't look like Bobby");
	expect(!displayNamesLookAlike("\xD0\x92\xD0\xB0\xD1\x81\xD1\x8F", "Vasya"), "a name doesn't look like its transliteration");
}

static void testUnicodeVersion()
{
	expect(strcmp(displayNameUnicodeVersion(), utf8proc_unicode_version()) == 0,
		std::string("Unicode data ") + displayNameUnicodeVersion() + " is from utf8proc's version " + utf8proc_unicode_version());
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	testValid();
	testProblems();
	testSanitize();
	testLookAlike();
	testUnicodeVersion();
	if (failed)
	{
		printf("%d check(s) failed\n", failed);
		return 1;
	}
	printf("All display name checks passed\n");
	return 0;
}
