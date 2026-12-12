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

#include "touchfeedback.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/math_ext.h" // for M_PI on MSVC
#include "lib/framework/touch_input.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/widget/form.h"
#include "lib/widget/widget.h"
#include "../loop.h"

#include <cmath>
#include <limits>
#include <vector>

static constexpr int RING_RADIUS = 28;
static constexpr int RING_SEGMENTS = 32;

struct ArmedTouch
{
	float x = 0.f;
	float y = 0.f;
	uint32_t armedAt = 0;          // realTime
	uint32_t untilLongPress = 0;   // ms
	bool pen = false;
};
static nonstd::optional<ArmedTouch> armedTouch;

static std::shared_ptr<W_SCREEN> feedbackScreen;

// An arc of a circle, from the top, clockwise over `fraction` of a turn
static void drawArc(float cx, float cy, float radius, float fraction, PIELIGHT colour)
{
	const int segments = std::max(1, static_cast<int>(std::ceil(RING_SEGMENTS * fraction)));
	std::vector<glm::ivec4> lines;
	lines.reserve(static_cast<size_t>(segments));
	auto pointAt = [&](int i) {
		const float turn = fraction * static_cast<float>(i) / static_cast<float>(segments);
		const float angle = 2.f * static_cast<float>(M_PI) * turn - static_cast<float>(M_PI) / 2.f;
		return glm::ivec2(static_cast<int>(cx + radius * std::cos(angle)), static_cast<int>(cy + radius * std::sin(angle)));
	};
	for (int i = 0; i < segments; ++i)
	{
		const glm::ivec2 a = pointAt(i);
		const glm::ivec2 b = pointAt(i + 1);
		lines.emplace_back(a.x, a.y, b.x, b.y);
	}
	iV_Lines(lines, colour);
}

class TouchFeedbackWidget : public WIDGET
{
public:
	TouchFeedbackWidget()
	{
		setTransparentToMouse(true);
	}

	void display(int, int) override
	{
		// (the touch bindings don't run while the game is paused, so they may not see the finger lift)
		if (armedTouch.has_value() && (armedTouch->pen ? !inputPenTipPress().has_value() : inputTouchFingersDown(TouchRoute::World) == 0))
		{
			armedTouch.reset();
		}
		if (!armedTouch.has_value() || gameUpdatePaused())
		{
			return;
		}
		const ArmedTouch &touch = armedTouch.value();
		const float elapsed = static_cast<float>(realTime - touch.armedAt);
		const float progress = (touch.untilLongPress == 0) ? 1.f : std::min(1.f, elapsed / static_cast<float>(touch.untilLongPress));
		drawArc(touch.x, touch.y, static_cast<float>(RING_RADIUS), 1.f, pal_RGBA(255, 255, 255, 90));
		drawArc(touch.x, touch.y, static_cast<float>(RING_RADIUS), progress, pal_RGBA(255, 255, 255, 230));
	}
};

static void ensureFeedbackScreen()
{
	if (feedbackScreen)
	{
		return;
	}
	feedbackScreen = W_SCREEN::make();
	feedbackScreen->psForm->hide();
	auto widget = std::make_shared<TouchFeedbackWidget>();
	feedbackScreen->psForm->attach(widget);
	widget->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(screenWidth), static_cast<int>(screenHeight));
	});
	widgRegisterOverlayScreen(feedbackScreen, std::numeric_limits<uint16_t>::max() - 1);
}

void touchFeedbackArmed(float x, float y, uint32_t armDelayMs, uint32_t longPressDelayMs)
{
	ensureFeedbackScreen();
	ArmedTouch touch;
	touch.x = x;
	touch.y = y;
	touch.armedAt = realTime;
	touch.untilLongPress = (longPressDelayMs > armDelayMs) ? longPressDelayMs - armDelayMs : 0;
	armedTouch = touch;
}

void touchFeedbackPenArmed(float x, float y, uint32_t heldMs, uint32_t longPressDelayMs)
{
	touchFeedbackArmed(x, y, heldMs, longPressDelayMs);
	armedTouch->pen = true;
}

void touchFeedbackEnded()
{
	armedTouch.reset();
}

void touchFeedbackShutdown()
{
	armedTouch.reset();
	if (feedbackScreen)
	{
		widgRemoveOverlayScreen(feedbackScreen);
		feedbackScreen = nullptr;
	}
}
