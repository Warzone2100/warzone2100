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

// Unit tests for TouchGestureRecognizer (lib/framework/touchgestures.h).
// Build with -DWZ_BUILD_TOUCH_GESTURES_TEST=ON (target: touchgestures_test). Exits nonzero on failure.

#include "lib/framework/touchgestures.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char *what, double actual = 0.0, double expected = 0.0)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL %s (got %.9g, expected %.9g)\n", what, actual, expected);
	}
}

static TouchEvent down(uint64_t id, float x, float y, uint64_t t) { return {TouchEventKind::Down, id, x, y, t}; }
static TouchEvent move(uint64_t id, float x, float y, uint64_t t) { return {TouchEventKind::Move, id, x, y, t}; }
static TouchEvent up(uint64_t id, float x, float y, uint64_t t) { return {TouchEventKind::Up, id, x, y, t}; }
static TouchEvent cancel(uint64_t id, float x, float y, uint64_t t) { return {TouchEventKind::Cancel, id, x, y, t}; }

struct Run
{
	std::vector<TouchGesture> gestures;
	TouchTransform total;   ///< translate summed, scale multiplied, rotate summed
	bool hadTransform = false;
	float firstStartX = 0.f;   ///< where the fingers were before the first change: its focal point less its translation
	float firstStartY = 0.f;
	float lastFocalX = 0.f;
	float lastFocalY = 0.f;
};

/// Feeds the events, calling endFrame() at every multiple of frameMs (and once at endMs)
static Run run(const std::vector<TouchEvent> &events, uint64_t frameMs, uint64_t endMs, const TouchGestureTunables &tunables = TouchGestureTunables())
{
	TouchGestureRecognizer recognizer(tunables);
	Run r;
	auto collect = [&]() {
		for (const auto &g : recognizer.takeGestures())
		{
			r.gestures.push_back(g);
		}
		TouchTransform t;
		if (recognizer.takeTransform(t))
		{
			if (!r.hadTransform)
			{
				r.firstStartX = t.focalX - t.translateX;
				r.firstStartY = t.focalY - t.translateY;
			}
			r.lastFocalX = t.focalX;
			r.lastFocalY = t.focalY;
			r.hadTransform = true;
			r.total.translateX += t.translateX;
			r.total.translateY += t.translateY;
			r.total.scale *= t.scale;
			r.total.rotate += t.rotate;
		}
	};
	size_t next = 0;
	for (uint64_t frameEnd = frameMs; ; frameEnd += frameMs)
	{
		const uint64_t limit = std::min(frameEnd, endMs);
		while (next < events.size() && events[next].timeMs <= limit)
		{
			recognizer.handleEvent(events[next++]);
		}
		recognizer.endFrame(limit);
		collect();
		if (limit >= endMs)
		{
			break;
		}
	}
	return r;
}

static std::string kinds(const Run &r)
{
	static const char *names[] = {"Tap", "Arm", "LongPress", "LongPressEnd", "DragBegin", "DragMove", "DragEnd", "TwoFingerTap", "Cancelled"};
	std::string s;
	for (const auto &g : r.gestures)
	{
		if (g.kind == TouchGestureKind::DragMove)
		{
			continue;
		}
		if (!s.empty())
		{
			s += " ";
		}
		s += names[static_cast<size_t>(g.kind)];
		if (g.kind == TouchGestureKind::Tap && g.count > 1)
		{
			s += "2";
		}
		if (g.kind == TouchGestureKind::DragBegin)
		{
			s += (g.mode == TouchDragMode::Box) ? "(Box)" : "(Pan)";
		}
	}
	return s;
}

static void expectKinds(const Run &r, const char *expected, const char *what)
{
	const std::string actual = kinds(r);
	++checks;
	if (actual != expected)
	{
		++failures;
		std::printf("FAIL %s: got \"%s\", expected \"%s\"\n", what, actual.c_str(), expected);
	}
}

static const TouchGesture *find(const Run &r, TouchGestureKind kind)
{
	for (const auto &g : r.gestures)
	{
		if (g.kind == kind)
		{
			return &g;
		}
	}
	return nullptr;
}

/// Two fingers, A at (cx - d, cy) and B at (cx + d, cy), each moved by f(step) in alternating events
template<typename F>
static std::vector<TouchEvent> twoFingerSteps(int steps, F positions)
{
	std::vector<TouchEvent> ev;
	float ax, ay, bx, by;
	positions(0, ax, ay, bx, by);
	ev.push_back(down(1, ax, ay, 0));
	ev.push_back(down(2, bx, by, 20));
	uint64_t t = 40;
	for (int i = 1; i <= steps; ++i)
	{
		positions(i, ax, ay, bx, by);
		ev.push_back(move(1, ax, ay, t));
		ev.push_back(move(2, bx, by, t + 1));
		t += 16;
	}
	ev.push_back(up(1, ax, ay, t));
	ev.push_back(up(2, bx, by, t + 1));
	return ev;
}

static void scenarios()
{
	expectKinds(run({down(1, 100, 100, 0), up(1, 101, 100, 80)}, 16, 1000), "Tap", "quick tap");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 0)}, 16, 1000), "Tap", "down and up in one batch");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 80), down(1, 104, 102, 250), up(1, 104, 102, 320)}, 16, 1000), "Tap Tap2", "double-tap");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 80), down(1, 104, 102, 500), up(1, 104, 102, 560)}, 16, 1000), "Tap Tap", "taps too far apart in time");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 80), down(1, 200, 100, 200), up(1, 200, 100, 260)}, 16, 1000), "Tap Tap", "taps too far apart in space");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 80), down(1, 100, 100, 120), cancel(1, 100, 100, 150), down(1, 100, 100, 200), up(1, 100, 100, 260)}, 16, 1000),
		"Tap Tap", "a cancelled touch ends the double-tap window");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 80), down(1, 100, 100, 200), up(1, 100, 100, 260), down(1, 100, 100, 400), up(1, 100, 100, 460)}, 16, 1000),
		"Tap Tap2 Tap", "a third tap starts again");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 300)}, 16, 1000), "Arm Tap", "rest, then lift");

	{
		const Run r = run({down(1, 100, 100, 0), move(1, 130, 100, 250), move(1, 160, 120, 270), up(1, 160, 120, 300)}, 16, 1000);
		expectKinds(r, "Arm DragBegin(Box) DragEnd", "rest, then drag");
		const TouchGesture *b = find(r, TouchGestureKind::DragBegin);
		check(b != nullptr && b->startX == 100.f && b->startY == 100.f, "box drag starts where the finger touched down");
	}
	{
		const Run r = run({down(1, 100, 100, 0), move(1, 120, 100, 30), move(1, 160, 100, 50), move(1, 200, 100, 70), up(1, 220, 100, 80)}, 16, 1000);
		expectKinds(r, "DragBegin(Pan) DragEnd", "quick drag pans");
		const TouchGesture *e = find(r, TouchGestureKind::DragEnd);
		check(e != nullptr && e->velocityX > 1000.f, "flick has a release velocity", e ? e->velocityX : 0, 1000);
	}
	{
		const Run r = run({down(1, 300, 100, 0), move(1, 280, 100, 30), move(1, 240, 100, 50), move(1, 200, 100, 70), up(1, 180, 100, 80)}, 16, 1000);
		const TouchGesture *e = find(r, TouchGestureKind::DragEnd);
		check(e != nullptr && e->velocityX < -1000.f, "a flick to the left has a leftward velocity", e ? e->velocityX : 0, -1000);
	}
	{
		const Run r = run({down(1, 100, 100, 0), move(1, 120, 100, 30), move(1, 200, 100, 70), up(1, 200, 100, 400)}, 16, 1000);
		const TouchGesture *e = find(r, TouchGestureKind::DragEnd);
		check(e != nullptr && e->velocityX == 0.f, "a drag that stopped before the lift doesn't fling", e ? e->velocityX : -1, 0);
	}
	{
		const Run r = run({down(1, 100, 100, 0), up(1, 100, 100, 600)}, 16, 1000);
		expectKinds(r, "Arm LongPress LongPressEnd", "long-press");
		const TouchGesture *lp = find(r, TouchGestureKind::LongPress);
		check(lp != nullptr && lp->timeMs == 400, "long-press fires at its deadline", lp ? static_cast<double>(lp->timeMs) : 0, 400);
	}
	expectKinds(run({down(1, 100, 100, 0), move(1, 140, 100, 600), up(1, 140, 100, 700)}, 16, 1000), "Arm LongPress LongPressEnd DragBegin(Box) DragEnd", "long-press, then drag");
	{
		TouchGestureTunables noArm;
		noArm.longPressDelayMs = noArm.armDelayMs;
		expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 300)}, 16, 1000, noArm), "LongPress LongPressEnd", "a long-press as soon as the arm skips the arm");
		expectKinds(run({down(1, 100, 100, 0), move(1, 140, 100, 300), up(1, 140, 100, 400)}, 16, 1000, noArm),
			"LongPress LongPressEnd DragBegin(Box) DragEnd", "a drag after a long-press that skipped the arm draws a box");
	}
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 80), down(1, 104, 102, 250), up(1, 104, 102, 560)}, 16, 1000), "Tap Arm Tap2", "a double-tap whose second touch rests");
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 250), down(1, 102, 100, 350), up(1, 102, 100, 400)}, 16, 1000), "Arm Tap Tap2", "a double-tap whose first touch rests");
	expectKinds(run({down(1, 100, 100, 0), down(1, 100, 100, 20), up(1, 100, 100, 80)}, 16, 1000), "Tap", "a second down for a finger already down is ignored");
	{
		// A tunable changed while a finger rests applies to that finger
		TouchGestureRecognizer recognizer;
		recognizer.handleEvent(down(1, 100, 100, 0));
		recognizer.endFrame(100);
		TouchGestureTunables longer;
		longer.longPressDelayMs = 1000;
		recognizer.setTunables(longer);
		recognizer.endFrame(600);
		const std::vector<TouchGesture> early = recognizer.takeGestures();
		check(early.size() == 1 && early[0].kind == TouchGestureKind::Arm, "a longer long-press delay set mid-touch holds the long-press", early.size(), 1);
		recognizer.endFrame(1100);
		const std::vector<TouchGesture> late = recognizer.takeGestures();
		check(late.size() == 1 && late[0].kind == TouchGestureKind::LongPress, "the long-press comes at the new delay", late.size(), 1);
	}

	// Stalls: the events arrive late, in one batch
	expectKinds(run({down(1, 100, 100, 0), up(1, 100, 100, 120)}, 500, 1000), "Tap", "quick tap read after a stall");
	{
		const Run r = run({down(1, 100, 100, 0), move(1, 140, 100, 500), up(1, 140, 100, 520)}, 600, 1000);
		expectKinds(r, "Arm LongPress LongPressEnd DragBegin(Box) DragEnd", "timers fire before a later event in the same batch");
		const TouchGesture *a = find(r, TouchGestureKind::Arm);
		check(a != nullptr && a->timeMs == 200, "arm keeps its deadline across a stall", a ? static_cast<double>(a->timeMs) : 0, 200);
	}

	// Two fingers
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 40), up(2, 200, 100, 100), up(1, 100, 100, 120)}, 16, 1000), "TwoFingerTap", "two-finger tap");
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 40), up(2, 200, 100, 400), up(1, 100, 100, 420)}, 16, 1000), "", "two-finger hold is no tap");
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 40), up(2, 200, 100, 290), up(1, 100, 100, 300)}, 16, 1000), "TwoFingerTap", "two-finger tap at its time limit");
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 40), up(2, 200, 100, 291), up(1, 100, 100, 300)}, 16, 1000), "", "two-finger tap past its time limit");
	{
		const Run r = run({down(1, 100, 100, 0), down(2, 300, 100, 20), down(3, 500, 100, 40), move(1, 80, 100, 80), move(2, 320, 100, 80),
			move(3, 520, 100, 80), up(1, 80, 100, 120), up(2, 320, 100, 120), up(3, 520, 100, 120)}, 16, 1000);
		expectKinds(r, "", "a third finger before the two move");
		check(!r.hadTransform, "a third finger before the two move blocks the transform", r.hadTransform, 0);
	}
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 300), up(2, 200, 100, 340), up(1, 100, 100, 360)}, 16, 1000), "Arm Cancelled", "second finger after the arm");
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 500), up(2, 200, 100, 540), up(1, 100, 100, 560)}, 16, 1000), "Arm LongPress Cancelled", "second finger after a long-press");
	expectKinds(run({down(1, 100, 100, 0), move(1, 130, 100, 250), down(2, 300, 100, 300), up(2, 300, 100, 320), up(1, 130, 100, 340)}, 16, 1000),
		"Arm DragBegin(Box) Cancelled", "second finger cancels a box");

	{
		// P1: spreading to twice the distance, one event per finger per frame
		const Run r = run(twoFingerSteps(20, [](int i, float &ax, float &ay, float &bx, float &by) {
			const float d = 100.f + 5.f * static_cast<float>(i);
			ax = 400.f - d; ay = 300.f; bx = 400.f + d; by = 300.f;
		}), 16, 2000);
		check(r.hadTransform && std::abs(r.total.scale - 2.f) < 1e-4f, "spread to twice the distance zooms 2x", r.total.scale, 2.0);
		check(std::abs(r.total.translateX) < 1e-3f && std::abs(r.total.translateY) < 1e-3f, "spread doesn't pan", r.total.translateX, 0);
		check(std::abs(r.total.rotate) < 1e-4f, "spread doesn't rotate", r.total.rotate, 0);
		check(std::abs(r.lastFocalX - 400.f) < 1e-3f && std::abs(r.lastFocalY - 300.f) < 1e-3f, "spread keeps its focal point", r.lastFocalX, 400);
	}
	{
		// P1: a two-finger pan of 200 px
		const Run r = run(twoFingerSteps(20, [](int i, float &ax, float &ay, float &bx, float &by) {
			const float dx = 10.f * static_cast<float>(i);
			ax = 300.f + dx; ay = 300.f; bx = 500.f + dx; by = 300.f;
		}), 16, 2000);
		check(std::abs(r.total.translateX - 200.f) < 1e-3f, "two-finger pan moves as far as the fingers", r.total.translateX, 200);
		check(std::abs(r.total.scale - 1.f) < 1e-3f, "two-finger pan doesn't zoom", r.total.scale, 1);
		check(std::abs(r.firstStartX - 400.f) < 1e-3f, "the first change starts where the fingers began", r.firstStartX, 400);
		check(std::abs(r.lastFocalX - 600.f) < 1e-3f, "the focal point follows the fingers", r.lastFocalX, 600);
	}
	{
		// A quarter turn
		const Run r = run(twoFingerSteps(45, [](int i, float &ax, float &ay, float &bx, float &by) {
			const float a = 3.14159265f * 0.5f * static_cast<float>(i) / 45.f;
			ax = 400.f - 100.f * std::cos(a); ay = 300.f - 100.f * std::sin(a);
			bx = 400.f + 100.f * std::cos(a); by = 300.f + 100.f * std::sin(a);
		}), 16, 2000);
		const float expected = 3.14159265f * 0.5f - TouchGestureTunables().rotateThreshold;
		check(std::abs(r.total.rotate - expected) < 0.06f, "quarter turn rotates (less the threshold)", r.total.rotate, expected);
	}
	{
		const Run r = run(twoFingerSteps(10, [](int i, float &ax, float &ay, float &bx, float &by) {
			const float a = 0.15f * static_cast<float>(i) / 10.f;
			ax = 400.f - 100.f * std::cos(a); ay = 300.f - 100.f * std::sin(a);
			bx = 400.f + 100.f * std::cos(a); by = 300.f + 100.f * std::sin(a);
			const float d = 100.f + 4.f * static_cast<float>(i);
			ax = 400.f - d * std::cos(a); bx = 400.f + d * std::cos(a);
		}), 16, 2000);
		check(r.total.rotate == 0.f, "a small twist while pinching doesn't rotate", r.total.rotate, 0);
	}
	{
		// Finger B passes through finger A
		const Run r = run(twoFingerSteps(40, [](int i, float &ax, float &ay, float &bx, float &by) {
			ax = 400.f; ay = 300.f;
			bx = 500.f - 5.f * static_cast<float>(i); by = 300.f + 2.f;
		}), 16, 2000);
		check(std::abs(r.total.rotate) < 0.2f, "fingers crossing don't spin the camera", r.total.rotate, 0);
		check(std::isfinite(r.total.scale) && r.total.scale > 0.f, "fingers crossing keep the scale finite");
	}
	{
		// A pan turns into a transform when the second finger lands
		std::vector<TouchEvent> ev = {down(1, 100, 100, 0), move(1, 150, 100, 30), down(2, 300, 100, 50)};
		uint64_t t = 66;
		for (int i = 1; i <= 10; ++i, t += 16)
		{
			ev.push_back(move(1, 150.f + 10.f * i, 100, t));
			ev.push_back(move(2, 300.f + 10.f * i, 100, t + 1));
		}
		ev.push_back(up(1, 250, 100, t));
		ev.push_back(up(2, 400, 100, t + 1));
		const Run r = run(ev, 16, 1000);
		expectKinds(r, "DragBegin(Pan) DragEnd", "pan continues as a transform");
		check(std::abs(r.total.translateX - 100.f) < 0.5f, "no slop lost when a pan becomes a transform", r.total.translateX, 100);
		const TouchGesture *e = find(r, TouchGestureKind::DragEnd);
		check(e != nullptr && e->velocityX == 0.f, "a pan that becomes a transform doesn't fling", e ? e->velocityX : -1, 0);

		// Lifting or cancelling one finger ends the transform, and the other finger is blocked
		for (const TouchEventKind end : {TouchEventKind::Up, TouchEventKind::Cancel})
		{
			std::vector<TouchEvent> ended(ev.begin(), ev.end() - 2);
			ended.push_back({end, 2, 400, 100, t});
			ended.push_back(move(1, 300, 100, t + 20));
			ended.push_back(move(1, 400, 100, t + 40));
			ended.push_back(up(1, 400, 100, t + 60));
			const Run er = run(ended, 16, 1000);
			const char *what = (end == TouchEventKind::Up) ? "a finger lifted from a pan's transform" : "a finger cancelled from a pan's transform";
			expectKinds(er, "DragBegin(Pan) DragEnd", what);
			check(std::abs(er.total.translateX - 100.f) < 0.5f, what, er.total.translateX, 100);
		}
	}
	{
		// Cancelling one finger mid-pinch ends the transform
		std::vector<TouchEvent> ev = twoFingerSteps(5, [](int i, float &ax, float &ay, float &bx, float &by) {
			const float d = 100.f + 5.f * static_cast<float>(i);
			ax = 400.f - d; ay = 300.f; bx = 400.f + d; by = 300.f;
		});
		ev.resize(ev.size() - 2);
		const uint64_t t = ev.back().timeMs + 16;
		ev.push_back(cancel(1, 275, 300, t));
		ev.push_back(move(2, 600, 300, t + 16));
		ev.push_back(up(2, 600, 300, t + 32));
		const Run r = run(ev, 16, 1000);
		expectKinds(r, "", "a finger cancelled mid-pinch");
		check(std::abs(r.total.scale - 1.25f) < 1e-3f, "a finger cancelled mid-pinch stops the zoom", r.total.scale, 1.25);
	}
	{
		// P2: the finger left after a pinch neither drags nor taps
		std::vector<TouchEvent> ev = twoFingerSteps(10, [](int i, float &ax, float &ay, float &bx, float &by) {
			const float d = 100.f + 5.f * static_cast<float>(i);
			ax = 400.f - d; ay = 300.f; bx = 400.f + d; by = 300.f;
		});
		const TouchEvent lastUp = ev.back();
		ev.pop_back();
		ev.push_back(move(2, lastUp.x + 80.f, lastUp.y + 40.f, lastUp.timeMs + 50));
		ev.push_back(up(2, lastUp.x + 80.f, lastUp.y + 40.f, lastUp.timeMs + 900));
		expectKinds(run(ev, 16, 2000), "", "the finger left after a pinch is blocked");
	}
	{
		// Three fingers end the transform, and it doesn't resume
		std::vector<TouchEvent> ev = {down(1, 300, 300, 0), down(2, 500, 300, 10), move(1, 280, 300, 30), move(2, 520, 300, 31),
			down(3, 400, 500, 50), move(1, 200, 300, 70), move(2, 600, 300, 71), up(3, 400, 500, 90), move(1, 100, 300, 110), move(2, 700, 300, 111),
			up(1, 100, 300, 130), up(2, 700, 300, 131)};
		const Run r = run(ev, 16, 1000);
		check(std::abs(r.total.scale - (240.f / 200.f)) < 1e-3f, "a third finger stops the transform", r.total.scale, 1.2);
	}

	// Cancellation (P3, P4)
	expectKinds(run({down(1, 100, 100, 0), cancel(1, 100, 100, 50), up(1, 100, 100, 60)}, 16, 1000), "", "cancelled touch is no tap");
	expectKinds(run({down(1, 100, 100, 0), move(1, 200, 100, 50), cancel(1, 200, 100, 80)}, 16, 1000), "DragBegin(Pan) Cancelled", "cancelled drag");
	expectKinds(run({down(1, 100, 100, 0), down(2, 200, 100, 30), cancel(1, 100, 100, 60), up(2, 200, 100, 80)}, 16, 1000), "", "cancel during a two-finger tap");
	{
		TouchGestureRecognizer recognizer;
		recognizer.handleEvent(down(1, 100, 100, 0));
		recognizer.endFrame(250);
		recognizer.cancelAll(260);
		recognizer.handleEvent(up(1, 100, 100, 300));
		recognizer.endFrame(300);
		Run r;
		r.gestures = recognizer.takeGestures();
		expectKinds(r, "Arm Cancelled", "cancelAll ends an armed touch");
		check(recognizer.idle(), "cancelAll forgets the fingers");
	}
	{
		TouchGestureRecognizer recognizer;
		recognizer.handleEvent(down(1, 300, 300, 0));
		recognizer.handleEvent(down(2, 500, 300, 10));
		check(!recognizer.transforming(), "two resting fingers aren't a transform yet");
		recognizer.handleEvent(move(2, 540, 300, 30));
		check(recognizer.transforming(), "two moving fingers are a transform");
		recognizer.handleEvent(up(2, 540, 300, 50));
		check(!recognizer.transforming(), "lifting a finger ends the transform");
	}
}

// MARK: - Randomized

struct SequenceCheck
{
	bool open = false;
	bool hadTwoFingers = false;
	bool armOpen = false;
	bool longPressOpen = false;
	bool dragOpen = false;
	int taps = 0;
};

static std::vector<TouchEvent> randomEvents(std::mt19937 &rng, int count)
{
	std::uniform_int_distribution<int> action(0, 99);
	std::uniform_real_distribution<float> pos(0.f, 1000.f);
	std::normal_distribution<float> jitter(0.f, 6.f);
	std::uniform_int_distribution<int> gap(0, 40);
	std::vector<TouchEvent> ev;
	std::vector<std::pair<uint64_t, std::pair<float, float>>> fingers;
	uint64_t t = 0;
	uint64_t nextId = 1;
	for (int i = 0; i < count || !fingers.empty(); ++i)
	{
		const int a = action(rng);
		t += static_cast<uint64_t>(a < 5 ? 600 : (a < 15 ? 0 : gap(rng)));
		const bool winding = i >= count;
		if (!winding && (fingers.empty() || (a < 30 && fingers.size() < 3)))
		{
			const float x = pos(rng);
			const float y = pos(rng);
			fingers.push_back({nextId, {x, y}});
			ev.push_back(down(nextId++, x, y, t));
		}
		else if (winding || a < 50)
		{
			const size_t k = static_cast<size_t>(rng() % fingers.size());
			const auto f = fingers[k];
			fingers.erase(fingers.begin() + static_cast<long>(k));
			ev.push_back((!winding && a < 33) ? cancel(f.first, f.second.first, f.second.second, t) : up(f.first, f.second.first, f.second.second, t));
		}
		else
		{
			auto &f = fingers[static_cast<size_t>(rng() % fingers.size())];
			const float scale = (a < 75) ? 1.f : 8.f;
			f.second.first += jitter(rng) * scale;
			f.second.second += jitter(rng) * scale;
			ev.push_back(move(f.first, f.second.first, f.second.second, t));
		}
	}
	return ev;
}

static void checkSequence(const std::vector<TouchEvent> &events, unsigned seed)
{
	TouchGestureRecognizer recognizer;
	SequenceCheck seq;
	bool ok = true;
	auto fail = [&](const char *what) {
		if (ok)
		{
			std::printf("FAIL random seed %u: %s\n", seed, what);
		}
		ok = false;
	};
	for (const auto &e : events)
	{
		if (e.kind == TouchEventKind::Down && recognizer.idle())
		{
			seq = SequenceCheck();
			seq.open = true;
		}
		recognizer.handleEvent(e);
		recognizer.endFrame(e.timeMs);
		if (recognizer.fingerCount() >= 2)
		{
			seq.hadTwoFingers = true;
		}
		for (const auto &g : recognizer.takeGestures())
		{
			switch (g.kind)
			{
				case TouchGestureKind::Arm:
					if (seq.armOpen) { fail("Arm twice"); }
					seq.armOpen = true;
					break;
				case TouchGestureKind::Tap:
					++seq.taps;
					if (seq.longPressOpen || seq.dragOpen) { fail("Tap during a long-press or drag"); }
					seq.armOpen = false;
					break;
				case TouchGestureKind::LongPress:
					if (seq.longPressOpen) { fail("LongPress twice"); }
					seq.longPressOpen = true;
					seq.armOpen = false;
					break;
				case TouchGestureKind::LongPressEnd:
					if (!seq.longPressOpen) { fail("LongPressEnd without LongPress"); }
					seq.longPressOpen = false;
					break;
				case TouchGestureKind::DragBegin:
					if (seq.dragOpen) { fail("DragBegin twice"); }
					seq.dragOpen = true;
					seq.armOpen = false;
					break;
				case TouchGestureKind::DragMove:
					if (!seq.dragOpen) { fail("DragMove outside a drag"); }
					break;
				case TouchGestureKind::DragEnd:
					if (!seq.dragOpen) { fail("DragEnd without DragBegin"); }
					seq.dragOpen = false;
					break;
				case TouchGestureKind::Cancelled:
					if (!seq.armOpen && !seq.longPressOpen && !seq.dragOpen) { fail("Cancelled with nothing in progress"); }
					seq.armOpen = seq.longPressOpen = seq.dragOpen = false;
					break;
				case TouchGestureKind::TwoFingerTap:
					break;
			}
		}
		TouchTransform t;
		if (recognizer.takeTransform(t))
		{
			if (!std::isfinite(t.translateX) || !std::isfinite(t.translateY) || !std::isfinite(t.rotate) || !std::isfinite(t.scale) || t.scale <= 0.f)
			{
				fail("transform not finite");
			}
		}
		if (recognizer.idle() && seq.open)
		{
			if (seq.armOpen || seq.longPressOpen || seq.dragOpen) { fail("gesture left open after every finger lifted"); }
			if (seq.hadTwoFingers && seq.taps > 0) { fail("Tap from a touch that had two fingers"); }
			seq.open = false;
		}
	}
	check(ok, "random sequence invariants");
}

static bool sameGestures(const Run &a, const Run &b)
{
	if (a.gestures.size() != b.gestures.size())
	{
		return false;
	}
	for (size_t i = 0; i < a.gestures.size(); ++i)
	{
		const TouchGesture &x = a.gestures[i];
		const TouchGesture &y = b.gestures[i];
		if (x.kind != y.kind || x.count != y.count || x.mode != y.mode || x.timeMs != y.timeMs || x.x != y.x || x.y != y.y
			|| x.velocityX != y.velocityX || x.velocityY != y.velocityY)
		{
			return false;
		}
	}
	return true;
}

static void randomized()
{
	for (unsigned seed = 1; seed <= 10000; ++seed)
	{
		std::mt19937 rng(seed);
		const std::vector<TouchEvent> events = randomEvents(rng, 40);
		checkSequence(events, seed);

		const uint64_t endMs = events.back().timeMs + 1000;
		const Run fine = run(events, 1, endMs);
		for (uint64_t frameMs : {16u, 100u, 500u})
		{
			const Run coarse = run(events, frameMs, endMs);
			const bool same = sameGestures(fine, coarse)
				&& std::abs(fine.total.translateX - coarse.total.translateX) < 1e-2f
				&& std::abs(fine.total.translateY - coarse.total.translateY) < 1e-2f
				&& std::abs(fine.total.scale - coarse.total.scale) < 1e-3f * fine.total.scale
				&& std::abs(fine.total.rotate - coarse.total.rotate) < 1e-4f;
			if (!same)
			{
				std::printf("FAIL random seed %u: frames of %u ms differ from frames of 1 ms\n", seed, static_cast<unsigned>(frameMs));
			}
			check(same, "frame-split equivalence");
		}
	}
}

int main()
{
	scenarios();
	randomized();
	std::printf("%d checks, %d failures\n", checks, failures);
	return (failures == 0) ? 0 : 1;
}
