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
/** @file menuscene_anim.h
 * Interruptible tweens (Anim) and their easing curves.
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)

#include <glm/glm.hpp>

#include <algorithm>

namespace menuscene
{

enum class Ease : uint8_t
{
	Linear,
	InOut,   ///< cubic in-out
	Out,     ///< cubic out
	OutBack, ///< overshoots a little, then settles (lock-on)
	In,      ///< cubic in
};

float applyEase(Ease ease, float t);

inline float mixValue(float a, float b, float t) { return a + (b - a) * t; }
inline glm::vec3 mixValue(const glm::vec3& a, const glm::vec3& b, float t) { return a + (b - a) * t; }

/// A value that can tween to a new target, always starting from wherever it is now
/// (so interrupting a tween, ex. settling behind a menu screen, is continuous).
template<typename T>
struct Anim
{
	T value {};
	T from {};
	T to {};
	double start = 0.0;
	double duration = 0.0;
	Ease ease = Ease::Linear;
	bool active = false;

	Anim() = default;
	explicit Anim(T v) : value(v), from(v), to(v) {}

	void set(T v)
	{
		value = from = to = v;
		active = false;
	}
	void tweenTo(T target, double now, double seconds, Ease e)
	{
		if (seconds <= 0.0)
		{
			set(target);
			return;
		}
		from = value;
		to = target;
		start = now;
		duration = seconds;
		ease = e;
		active = true;
	}
	void update(double now)
	{
		if (!active)
		{
			return;
		}
		const float k = static_cast<float>(std::min(1.0, std::max(0.0, (now - start) / duration)));
		value = mixValue(from, to, applyEase(ease, k));
		if (k >= 1.f)
		{
			value = to;
			active = false;
		}
	}
	T target() const { return active ? to : value; }
	/// Tween to `target` unless already there or heading there
	void retarget(T newTarget, double now, double seconds, Ease e)
	{
		if (target() != newTarget)
		{
			tweenTo(newTarget, now, seconds, e);
		}
	}
};

} // namespace menuscene
