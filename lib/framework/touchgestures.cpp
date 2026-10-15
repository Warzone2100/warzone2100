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

#include "touchgestures.h"

#include <algorithm>
#include <cmath>

static constexpr float kPi = 3.14159265358979323846f;

static float distanceBetween(float x1, float y1, float x2, float y2)
{
	return std::hypot(x2 - x1, y2 - y1);
}

static float wrapAngle(float angle)
{
	while (angle > kPi)
	{
		angle -= 2.f * kPi;
	}
	while (angle <= -kPi)
	{
		angle += 2.f * kPi;
	}
	return angle;
}

TouchGestureRecognizer::TouchGestureRecognizer(const TouchGestureTunables &tunables)
	: config(tunables)
{ }

void TouchGestureRecognizer::setTunables(const TouchGestureTunables &tunables)
{
	config = tunables;
}

TouchGestureRecognizer::Finger *TouchGestureRecognizer::findFinger(uint64_t id)
{
	auto it = std::find_if(fingers.begin(), fingers.end(), [id](const Finger &f) { return f.id == id; });
	return (it != fingers.end()) ? &*it : nullptr;
}

bool TouchGestureRecognizer::beyondSlop(const Finger &f) const
{
	return distanceBetween(f.x, f.y, f.downX, f.downY) > config.slop;
}

void TouchGestureRecognizer::emit(TouchGestureKind kind, float x, float y, uint64_t timeMs)
{
	TouchGesture gesture;
	gesture.kind = kind;
	gesture.x = x;
	gesture.y = y;
	if (!fingers.empty())
	{
		gesture.startX = fingers.front().downX;
		gesture.startY = fingers.front().downY;
	}
	gesture.mode = dragMode;
	gesture.timeMs = timeMs;
	pending.push_back(gesture);
}

void TouchGestureRecognizer::handleEvent(const TouchEvent &event)
{
	advanceTo(event.timeMs);
	switch (event.kind)
	{
		case TouchEventKind::Down:
			onDown(event);
			break;
		case TouchEventKind::Move:
			onMove(event);
			break;
		case TouchEventKind::Up:
			onUp(event);
			break;
		case TouchEventKind::Cancel:
			if (findFinger(event.fingerId) == nullptr)
			{
				break;
			}
			abandon(event.timeMs);
			// (a cancelled touch can't start a double-tap)
			hasLastTap = false;
			auto isCancelled = [&](const Finger &f) { return f.id == event.fingerId; };
			fingers.erase(std::remove_if(fingers.begin(), fingers.end(), isCancelled), fingers.end());
			if (fingers.empty())
			{
				state = State::Idle;
			}
			break;
	}
}

void TouchGestureRecognizer::endFrame(uint64_t nowMs)
{
	advanceTo(nowMs);
}

void TouchGestureRecognizer::cancelAll(uint64_t nowMs)
{
	abandon(nowMs);
	fingers.clear();
	samples.clear();
	state = State::Idle;
	hasLastTap = false;
	hasTransform = false;
	transform = TouchTransform();
}

std::vector<TouchGesture> TouchGestureRecognizer::takeGestures()
{
	std::vector<TouchGesture> result;
	result.swap(pending);
	return result;
}

bool TouchGestureRecognizer::takeTransform(TouchTransform &out)
{
	if (!hasTransform)
	{
		return false;
	}
	out = transform;
	transform = TouchTransform();
	hasTransform = false;
	return true;
}

void TouchGestureRecognizer::advanceTo(uint64_t timeMs)
{
	if (fingers.size() != 1)
	{
		return;
	}
	const Finger &f = fingers.front();
	const uint64_t armAt = f.downTimeMs + config.armDelayMs;
	const uint64_t longPressAt = f.downTimeMs + config.longPressDelayMs;
	if (state == State::Pending)
	{
		if (config.longPressDelayMs <= config.armDelayMs)
		{
			if (timeMs >= longPressAt)
			{
				state = State::LongPressed;
				emit(TouchGestureKind::LongPress, f.x, f.y, longPressAt);
			}
			return;
		}
		if (timeMs >= armAt)
		{
			state = State::Armed;
			emit(TouchGestureKind::Arm, f.x, f.y, armAt);
		}
	}
	if (state == State::Armed && timeMs >= longPressAt)
	{
		state = State::LongPressed;
		emit(TouchGestureKind::LongPress, f.x, f.y, longPressAt);
	}
}

void TouchGestureRecognizer::abandon(uint64_t timeMs)
{
	const float x = fingers.empty() ? 0.f : fingers.front().x;
	const float y = fingers.empty() ? 0.f : fingers.front().y;
	switch (state)
	{
		case State::Armed:
		case State::LongPressed:
		case State::Dragging:
			emit(TouchGestureKind::Cancelled, x, y, timeMs);
			break;
		default:
			break;
	}
	samples.clear();
	state = State::Blocked;
}

void TouchGestureRecognizer::startMulti(uint64_t timeMs)
{
	multiStartMs = timeMs;
	for (size_t i = 0; i < 2; ++i)
	{
		multiStartX[i] = baseX[i] = fingers[i].x;
		multiStartY[i] = baseY[i] = fingers[i].y;
	}
	multiStartSpan = distanceBetween(multiStartX[0], multiStartY[0], multiStartX[1], multiStartY[1]);
	twistTotal = 0.f;
	rotationUnlocked = false;
	samples.clear();
	state = State::Multi;
}

void TouchGestureRecognizer::onDown(const TouchEvent &event)
{
	if (findFinger(event.fingerId) != nullptr)
	{
		return;
	}
	Finger f;
	f.id = event.fingerId;
	f.x = f.downX = event.x;
	f.y = f.downY = event.y;
	f.downTimeMs = event.timeMs;
	fingers.push_back(f);

	if (fingers.size() == 1)
	{
		state = State::Pending;
		dragMode = TouchDragMode::Pan;
		samples.clear();
		samples.push_back({event.x, event.y, event.timeMs});
		return;
	}

	if (fingers.size() == 2)
	{
		const Finger &first = fingers.front();
		switch (state)
		{
			case State::Pending:
				startMulti(event.timeMs);
				multiTapEligible = true;
				return;
			case State::Armed:
			case State::LongPressed:
				emit(TouchGestureKind::Cancelled, first.x, first.y, event.timeMs);
				startMulti(event.timeMs);
				multiTapEligible = false;
				return;
			case State::Dragging:
				if (dragMode == TouchDragMode::Pan)
				{
					// The pan carries on as a transform
					emit(TouchGestureKind::DragEnd, first.x, first.y, event.timeMs);
					startMulti(event.timeMs);
					multiTapEligible = false;
					state = State::Transform;
				}
				else
				{
					emit(TouchGestureKind::Cancelled, first.x, first.y, event.timeMs);
					startMulti(event.timeMs);
					multiTapEligible = false;
				}
				return;
			default:
				return;
		}
	}

	// Three or more fingers end any two-finger gesture
	if (state == State::Multi || state == State::Transform)
	{
		state = State::Blocked;
	}
}

void TouchGestureRecognizer::onMove(const TouchEvent &event)
{
	Finger *f = findFinger(event.fingerId);
	if (f == nullptr)
	{
		return;
	}
	f->x = event.x;
	f->y = event.y;

	switch (state)
	{
		case State::Pending:
		case State::Armed:
			if (beyondSlop(*f))
			{
				dragMode = (state == State::Armed) ? TouchDragMode::Box : TouchDragMode::Pan;
				state = State::Dragging;
				samples.push_back({event.x, event.y, event.timeMs});
				emit(TouchGestureKind::DragBegin, event.x, event.y, event.timeMs);
			}
			return;
		case State::LongPressed:
			if (beyondSlop(*f))
			{
				emit(TouchGestureKind::LongPressEnd, event.x, event.y, event.timeMs);
				dragMode = TouchDragMode::Box;
				state = State::Dragging;
				samples.push_back({event.x, event.y, event.timeMs});
				emit(TouchGestureKind::DragBegin, event.x, event.y, event.timeMs);
			}
			return;
		case State::Dragging:
		{
			samples.push_back({event.x, event.y, event.timeMs});
			const uint64_t keepFrom = (event.timeMs > 2 * config.flingSampleMs) ? event.timeMs - 2 * config.flingSampleMs : 0;
			auto isKept = [keepFrom](const Sample &s) { return s.timeMs >= keepFrom; };
			samples.erase(samples.begin(), std::find_if(samples.begin(), samples.end(), isKept));
			emit(TouchGestureKind::DragMove, event.x, event.y, event.timeMs);
			return;
		}
		case State::Multi:
		{
			bool moved = false;
			for (size_t i = 0; i < 2; ++i)
			{
				moved = moved || distanceBetween(fingers[i].x, fingers[i].y, multiStartX[i], multiStartY[i]) > config.slop;
			}
			const float span = distanceBetween(fingers[0].x, fingers[0].y, fingers[1].x, fingers[1].y);
			moved = moved || std::abs(span - multiStartSpan) > config.slop;
			if (moved)
			{
				// The transform counts from where the second finger landed
				state = State::Transform;
				multiTapEligible = false;
				updateTransform();
			}
			return;
		}
		case State::Transform:
			updateTransform();
			return;
		default:
			return;
	}
}

void TouchGestureRecognizer::updateTransform()
{
	const float prevCx = (baseX[0] + baseX[1]) * 0.5f;
	const float prevCy = (baseY[0] + baseY[1]) * 0.5f;
	const float curCx = (fingers[0].x + fingers[1].x) * 0.5f;
	const float curCy = (fingers[0].y + fingers[1].y) * 0.5f;
	transform.translateX += curCx - prevCx;
	transform.translateY += curCy - prevCy;
	transform.focalX = curCx;
	transform.focalY = curCy;

	const float prevSpan = distanceBetween(baseX[0], baseY[0], baseX[1], baseY[1]);
	const float curSpan = distanceBetween(fingers[0].x, fingers[0].y, fingers[1].x, fingers[1].y);
	if (prevSpan >= config.minSpan && curSpan >= config.minSpan)
	{
		transform.scale *= curSpan / prevSpan;
		const float prevAngle = std::atan2(baseY[1] - baseY[0], baseX[1] - baseX[0]);
		const float curAngle = std::atan2(fingers[1].y - fingers[0].y, fingers[1].x - fingers[0].x);
		const float delta = wrapAngle(curAngle - prevAngle);
		if (rotationUnlocked)
		{
			transform.rotate += delta;
		}
		else
		{
			twistTotal += delta;
			rotationUnlocked = std::abs(twistTotal) > config.rotateThreshold;
		}
	}

	for (size_t i = 0; i < 2; ++i)
	{
		baseX[i] = fingers[i].x;
		baseY[i] = fingers[i].y;
	}
	hasTransform = true;
}

void TouchGestureRecognizer::onUp(const TouchEvent &event)
{
	Finger *f = findFinger(event.fingerId);
	if (f == nullptr)
	{
		return;
	}
	if (state == State::Transform && fingers.size() == 2)
	{
		f->x = event.x;
		f->y = event.y;
		updateTransform();
	}
	f->x = event.x;
	f->y = event.y;

	switch (state)
	{
		case State::Pending:
		case State::Armed:
		{
			uint8_t count = 1;
			if (hasLastTap && lastTapCount == 1
				&& f->downTimeMs >= lastTapUpMs && f->downTimeMs - lastTapUpMs <= config.doubleTapTimeMs
				&& distanceBetween(f->downX, f->downY, lastTapX, lastTapY) <= config.doubleTapRadius)
			{
				count = 2;
			}
			emit(TouchGestureKind::Tap, event.x, event.y, event.timeMs);
			pending.back().count = count;
			hasLastTap = true;
			lastTapX = event.x;
			lastTapY = event.y;
			lastTapUpMs = event.timeMs;
			lastTapCount = count;
			break;
		}
		case State::LongPressed:
			emit(TouchGestureKind::LongPressEnd, event.x, event.y, event.timeMs);
			hasLastTap = false;
			break;
		case State::Dragging:
		{
			samples.push_back({event.x, event.y, event.timeMs});
			const uint64_t windowStart = (event.timeMs > config.flingSampleMs) ? event.timeMs - config.flingSampleMs : 0;
			auto first = std::find_if(samples.begin(), samples.end(), [windowStart](const Sample &s) { return s.timeMs >= windowStart; });
			emit(TouchGestureKind::DragEnd, event.x, event.y, event.timeMs);
			if (first != samples.end() && event.timeMs > first->timeMs)
			{
				const float dt = static_cast<float>(event.timeMs - first->timeMs) / 1000.f;
				pending.back().velocityX = (event.x - first->x) / dt;
				pending.back().velocityY = (event.y - first->y) / dt;
			}
			samples.clear();
			hasLastTap = false;
			break;
		}
		case State::Multi:
		{
			const float cx = (fingers[0].x + fingers[1].x) * 0.5f;
			const float cy = (fingers[0].y + fingers[1].y) * 0.5f;
			if (multiTapEligible && event.timeMs - multiStartMs <= config.twoFingerTapMaxMs)
			{
				emit(TouchGestureKind::TwoFingerTap, cx, cy, event.timeMs);
			}
			state = State::Blocked;
			hasLastTap = false;
			break;
		}
		case State::Transform:
			state = State::Blocked;
			hasLastTap = false;
			break;
		default:
			break;
	}

	auto isLifted = [&](const Finger &finger) { return finger.id == event.fingerId; };
	fingers.erase(std::remove_if(fingers.begin(), fingers.end(), isLifted), fingers.end());
	if (fingers.empty())
	{
		state = State::Idle;
		samples.clear();
	}
}
