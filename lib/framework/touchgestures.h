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

/** \file
 *  Touch gesture recognition: turns finger events into taps, long-presses, drags and two-finger transforms.
 *
 *  Coordinates are logical pixels and times are milliseconds, both as the caller supplies them. Times are the
 *  events' own timestamps, so a stall between an event and its processing doesn't change what is recognized.
 *  Timers (arming the selection box, long-press) fire at their deadline, before any later event and at
 *  endFrame(), so the result doesn't depend on how the events are split into frames.
 *
 *  Has no dependencies on SDL or the rest of the game (see tests/touchgestures_test.cpp).
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct TouchGestureTunables
{
	float slop = 10.f;                  ///< how far a finger may move before a touch becomes a drag
	uint32_t armDelayMs = 200;          ///< resting this long arms the selection box
	uint32_t longPressDelayMs = 400;
	uint32_t doubleTapTimeMs = 300;     ///< from the first tap's lift to the second tap's touch-down
	float doubleTapRadius = 24.f;
	uint32_t twoFingerTapMaxMs = 250;   ///< from the second finger's touch-down to the first lift
	float minSpan = 24.f;               ///< below this finger distance, scale and rotation pause
	float rotateThreshold = 0.21f;      ///< radians of twist (about 12 degrees) before rotation is reported
	uint32_t flingSampleMs = 100;       ///< the window of samples a drag's release velocity is measured over
};

enum class TouchEventKind : uint8_t
{
	Down,
	Move,
	Up,
	Cancel,
};

struct TouchEvent
{
	TouchEventKind kind = TouchEventKind::Move;
	uint64_t fingerId = 0;
	float x = 0.f;
	float y = 0.f;
	uint64_t timeMs = 0;
};

enum class TouchGestureKind : uint8_t
{
	Tap,            ///< count is 2 for a double-tap
	Arm,            ///< the finger rested: a drag from here draws a selection box
	LongPress,
	LongPressEnd,
	DragBegin,
	DragMove,
	DragEnd,        ///< velocity is the release velocity (zero unless the finger was still moving)
	TwoFingerTap,
	Cancelled,      ///< whatever was in progress ended without completing
};

enum class TouchDragMode : uint8_t
{
	Pan,
	Box,
};

/// Every Arm is followed by exactly one Tap, LongPress, DragBegin or Cancelled.
/// Every LongPress is followed by exactly one LongPressEnd or Cancelled, and every DragBegin by exactly one
/// DragEnd or Cancelled.
struct TouchGesture
{
	TouchGestureKind kind = TouchGestureKind::Tap;
	float x = 0.f;               ///< where the finger is (the centroid for TwoFingerTap)
	float y = 0.f;
	float startX = 0.f;          ///< (drags) where the finger touched down
	float startY = 0.f;
	float velocityX = 0.f;       ///< (DragEnd) pixels per second
	float velocityY = 0.f;
	TouchDragMode mode = TouchDragMode::Pan;
	uint8_t count = 1;
	uint64_t timeMs = 0;
};

/// The change in a two-finger transform since it was last taken
struct TouchTransform
{
	float focalX = 0.f;          ///< the current centroid of the two fingers
	float focalY = 0.f;
	float translateX = 0.f;
	float translateY = 0.f;
	float scale = 1.f;           ///< > 1 when the fingers spread
	float rotate = 0.f;          ///< radians, positive clockwise on screen (y down)
};

class TouchGestureRecognizer
{
public:
	explicit TouchGestureRecognizer(const TouchGestureTunables &tunables = TouchGestureTunables());

	void setTunables(const TouchGestureTunables &tunables);
	const TouchGestureTunables &tunables() const { return config; }

	/// Events must arrive in timestamp order
	void handleEvent(const TouchEvent &event);
	/// Fires the timers that are due by nowMs. Call once per frame, after the frame's events, with a time no later
	/// than any event still to come.
	void endFrame(uint64_t nowMs);
	/// Ends everything in progress (ex. on focus loss) and forgets every finger
	void cancelAll(uint64_t nowMs);

	/// The gestures recognized since the last call, in order
	std::vector<TouchGesture> takeGestures();
	/// The two-finger transform accumulated since the last call. False if there was none.
	bool takeTransform(TouchTransform &out);

	size_t fingerCount() const { return fingers.size(); }
	bool idle() const { return fingers.empty(); }
	bool transforming() const { return state == State::Transform; }

private:
	enum class State : uint8_t
	{
		Idle,
		Pending,        ///< one finger, within slop
		Armed,          ///< one finger, rested past the arm delay
		LongPressed,
		Dragging,
		Multi,          ///< two fingers, not yet moving
		Transform,      ///< two fingers, moving
		Blocked,        ///< the gesture is over, until every finger lifts
	};

	struct Finger
	{
		uint64_t id = 0;
		float x = 0.f;
		float y = 0.f;
		float downX = 0.f;
		float downY = 0.f;
		uint64_t downTimeMs = 0;
	};

	struct Sample
	{
		float x;
		float y;
		uint64_t timeMs;
	};

	void advanceTo(uint64_t timeMs);
	void onDown(const TouchEvent &event);
	void onMove(const TouchEvent &event);
	void onUp(const TouchEvent &event);
	void abandon(uint64_t timeMs);
	void startMulti(uint64_t timeMs);
	void updateTransform();
	void emit(TouchGestureKind kind, float x, float y, uint64_t timeMs);
	Finger *findFinger(uint64_t id);
	bool beyondSlop(const Finger &f) const;

private:
	TouchGestureTunables config;
	State state = State::Idle;
	std::vector<Finger> fingers;
	std::vector<TouchGesture> pending;

	TouchDragMode dragMode = TouchDragMode::Pan;
	std::vector<Sample> samples;

	bool hasLastTap = false;
	float lastTapX = 0.f;
	float lastTapY = 0.f;
	uint64_t lastTapUpMs = 0;
	uint8_t lastTapCount = 0;

	uint64_t multiStartMs = 0;
	bool multiTapEligible = false;
	float multiStartX[2] = {};
	float multiStartY[2] = {};
	float multiStartSpan = 0.f;
	float baseX[2] = {};
	float baseY[2] = {};
	float twistTotal = 0.f;
	bool rotationUnlocked = false;
	bool hasTransform = false;
	TouchTransform transform;
};
