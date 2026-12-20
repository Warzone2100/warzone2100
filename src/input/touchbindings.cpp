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

#include "touchbindings.h"
#include "touchfeedback.h"
#include "manager.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/touch_input.h"
#include "lib/gamelib/gtime.h"
#include "../ai.h"
#include "../cameratrace.h"
#include "../display.h"
#include "../display3d.h"
#include "../edit3d.h"
#include "../hud/hudlayout.h"
#include "../hud/hudwidgets.h"
#include "../loop.h"
#include "lib/framework/i18n.h"
#include "lib/widget/form.h"
#include "lib/widget/widget.h"
#include "../objmem.h"
#include "../ordersource.h"
#include "../screens/guidescreen.h"
#include "../worldpoint.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The world touch modes, in priority order, and the one that took the drag in progress
static std::vector<WorldTouchMode *> worldTouchModes;
static void registerWorldTouchModes();
static WorldTouchMode *dragOwner = nullptr;

static nonstd::optional<Vector2i> groundAt(float x, float y)
{
	return WorldPoint::at(Vector2i(static_cast<int>(x), static_cast<int>(y))).ground();
}

// MARK: - Placing a building

static std::shared_ptr<W_SCREEN> placementButtons;

static void confirmPlacement()
{
	if (buildState == BUILD3D_VALID)
	{
		buildState = BUILD3D_FINISHED;
		if (wallDrag.status == DRAG_DRAGGING)
		{
			// (the line being laid, as it is)
			wallDrag.status = DRAG_RELEASED;
		}
	}
}

static bool placementButtonsWanted();

static void showPlacementButtons(bool show)
{
	if (show == (placementButtons != nullptr))
	{
		return;
	}
	if (!show)
	{
		widgRemoveOverlayScreen(placementButtons);
		placementButtons = nullptr;
		return;
	}
	placementButtons = W_SCREEN::make();
	// (the root form takes no input, its buttons do)
	placementButtons->psForm->hide();
	// The buttons go once they no longer apply, even where the bindings don't run (ex. in a menu, or after the game)
	class Watcher : public WIDGET
	{
	public:
		void run(W_CONTEXT *) override
		{
			if (!placementButtonsWanted())
			{
				widgScheduleTask([]() { showPlacementButtons(false); });
			}
		}
	};
	placementButtons->psForm->attach(std::make_shared<Watcher>());
	auto addButton = [](const char *label, int slot, bool primary, std::function<void ()> action) {
		auto button = HudChip::make(WzString::fromUtf8(label));
		placementButtons->psForm->attach(button);
		button->setCardShape(true);
		button->setActive(primary);
		button->onPressed = [action](HudChip &, bool) { widgScheduleTask(action); };
		button->setCalcLayout([slot](WIDGET *psWidget) {
			// Side by side, centered over the objects panel (which is open while a building is being placed)
			const WzRect objects = hudObjectsPanelRect();
			const int w = 140;
			const int h = 44;
			const int gap = 16;
			const int x0 = objects.x() + objects.width() / 2 - w - gap / 2;
			psWidget->setGeometry(x0 + slot * (w + gap), objects.y() - h - gap, w, h);
		});
	};
	addButton(_("Build"), 0, true, confirmPlacement);
	addButton(_("Cancel"), 1, false, kill3DBuilding);
	widgRegisterOverlayScreen(placementButtons, 1);
}

// While a building is being placed with touch, the outline stays where it was put: a tap moves it there, and a drag
// that starts on it moves it along. Resting on it, then dragging, lays out a line (ex. a wall). A drag elsewhere
// pans. The Build button, or a double-tap on the outline, places it. A two-finger tap or the Cancel button stops.
class BuildingPlacementMode : public WorldTouchMode
{
public:
	bool active() const override
	{
		return tryingToGetLocation() && buildState != BUILD3D_FINISHED && inputActiveSource() == InputSource::Touch;
	}

	void update() override
	{
		if (!anchor.has_value())
		{
			// It stays where the mouse left it, or starts in the middle of the view (the last touch was on the menu)
			anchor = (mouseHadIt) ? mousePos : groundAt(static_cast<float>(screenWidth) / 2.f, static_cast<float>(screenHeight) / 2.f);
		}
		setBuildPlacementAnchor(anchor);
		showPlacementButtons(placementButtonsWanted());
	}

	void idle() override
	{
		mouseHadIt = tryingToGetLocation() && buildState != BUILD3D_FINISHED;
		if (anchor.has_value())
		{
			anchor.reset();
			setBuildPlacementAnchor(nonstd::nullopt);
		}
		showPlacementButtons(false);
	}

	bool tap(const TouchGesture &gesture) override
	{
		if (gesture.count == 2 && onOutline(gesture.x, gesture.y))
		{
			confirmPlacement();
			return true;
		}
		moveTo(gesture);
		return true;
	}

	bool longPress(const TouchGesture &) override
	{
		return true;
	}

	bool twoFingerTap(const TouchGesture &) override
	{
		kill3DBuilding();
		return true;
	}

	bool drag(const TouchGesture &gesture) override
	{
		switch (gesture.kind)
		{
			case TouchGestureKind::DragBegin:
				if (!onOutline(gesture.startX, gesture.startY))
				{
					// A pan goes to the camera, and a selection box has no meaning here
					return gesture.mode == TouchDragMode::Box;
				}
				if (gesture.mode == TouchDragMode::Box && canLineBuild())
				{
					laying = true;
					wallDrag.pos = anchor.value();
					wallDrag.pos2 = groundAt(gesture.x, gesture.y).value_or(wallDrag.pos);
					wallDrag.status = DRAG_DRAGGING;
				}
				else
				{
					moving = true;
					moveTo(gesture);
				}
				return true;
			case TouchGestureKind::DragMove:
				if (laying)
				{
					wallDrag.pos2 = groundAt(gesture.x, gesture.y).value_or(wallDrag.pos2);
				}
				else if (moving)
				{
					moveTo(gesture);
				}
				return true;
			case TouchGestureKind::DragEnd:
				if (laying)
				{
					wallDrag.pos2 = groundAt(gesture.x, gesture.y).value_or(wallDrag.pos2);
					if (buildState == BUILD3D_VALID)
					{
						wallDrag.status = DRAG_RELEASED;
						buildState = BUILD3D_FINISHED;
					}
					else
					{
						wallDrag.status = DRAG_INACTIVE;
					}
				}
				laying = moving = false;
				return true;
			default:
				return false;
		}
	}

	void cancelled() override
	{
		if (laying)
		{
			wallDrag.status = DRAG_INACTIVE;
		}
		laying = moving = false;
	}

private:
	// Whether a screen point is on the outline, with a tile's margin for the finger
	bool onOutline(float x, float y) const
	{
		const auto tile = WorldPoint::at(Vector2i(static_cast<int>(x), static_cast<int>(y))).tile();
		if (!tile.has_value() || !anchor.has_value())
		{
			return false;
		}
		return tile->x >= buildSite.xTL - 1 && tile->x <= buildSite.xBR + 1 && tile->y >= buildSite.yTL - 1 && tile->y <= buildSite.yBR + 1;
	}

	// (with no terrain under the finger, the outline stays where it was)
	void moveTo(const TouchGesture &gesture)
	{
		if (auto ground = groundAt(gesture.x, gesture.y))
		{
			anchor = ground;
			setBuildPlacementAnchor(anchor);
		}
	}

	nonstd::optional<Vector2i> anchor;
	bool mouseHadIt = false;
	bool moving = false;
	bool laying = false;
};

static BuildingPlacementMode buildingPlacementMode;

static bool placementButtonsWanted()
{
	return buildingPlacementMode.active() && inputCanDriveGame() && !gamePaused();
}

// MARK: - Placing a delivery point

// While a delivery point is being repositioned with touch, it stays where it is until a tap puts it there. A
// two-finger tap leaves it where it was.
class DeliveryPointMode : public WorldTouchMode
{
public:
	bool active() const override
	{
		return deliveryReposInProgress() && inputActiveSource() == InputSource::Touch;
	}

	bool tap(const TouchGesture &gesture) override
	{
		if (auto ground = groundAt(gesture.x, gesture.y))
		{
			setDeliveryReposAnchor(ground);
			if (deliveryReposValid())
			{
				finishDeliveryPosition();
			}
		}
		return true;
	}

	bool longPress(const TouchGesture &) override
	{
		return true;
	}

	bool twoFingerTap(const TouchGesture &) override
	{
		cancelDeliveryRepos();
		return true;
	}
};

static DeliveryPointMode deliveryPointMode;

static void registerWorldTouchModes()
{
	if (worldTouchModes.empty())
	{
		worldTouchModes = {&buildingPlacementMode, &deliveryPointMode};
	}
}

static WorldTouchMode *activeMode()
{
	for (WorldTouchMode *mode : worldTouchModes)
	{
		if (mode->active())
		{
			return mode;
		}
	}
	return nullptr;
}

static bool panning = false;
static float panLastX = 0.f;
static float panLastY = 0.f;
static bool boxing = false;
static bool inspecting = false;

// A pan's ground speed, in world units per second, decaying while the camera glides on
static constexpr double FLING_TIME_CONSTANT = 0.3;   // seconds
static constexpr float FLING_MIN_SPEED = 30.f;       // the finger's, in logical pixels per second
static constexpr float FLING_MAX_SPEED = 5000.f;
static bool flinging = false;
static double flingVelocityX = 0.0;
static double flingVelocityZ = 0.0;
static double flingStopSpeed = 0.0;
static double flingX = 0.0;
static double flingZ = 0.0;
static Vector2i flingCommitted(0, 0);

struct PanSample
{
	uint64_t timeMs;
	Vector2i camera;
};
static std::vector<PanSample> panSamples;

static void stopFling(camtrace::GlideEnd reason = camtrace::GlideEnd::Other)
{
	if (flinging)
	{
		camtrace::markGlideEnd(reason);
	}
	flinging = false;
	flingVelocityX = flingVelocityZ = 0.0;
}

static void startFling(const TouchGesture &release)
{
	stopFling();
	const float screenSpeed = std::hypot(release.velocityX, release.velocityY);
	if (screenSpeed < FLING_MIN_SPEED || panSamples.empty())
	{
		return;
	}
	const uint32_t windowMs = inputTouchGestureTunables().flingSampleMs;
	const uint64_t windowStart = (release.timeMs > windowMs) ? release.timeMs - windowMs : 0;
	const auto first = std::find_if(panSamples.begin(), panSamples.end(), [windowStart](const PanSample &s) { return s.timeMs >= windowStart; });
	const PanSample &last = panSamples.back();
	if (first == panSamples.end() || last.timeMs <= first->timeMs)
	{
		return;
	}
	const double dt = static_cast<double>(last.timeMs - first->timeMs) / 1000.0;
	const double clamp = std::min(1.0, static_cast<double>(FLING_MAX_SPEED / screenSpeed));
	flingVelocityX = static_cast<double>(last.camera.x - first->camera.x) / dt * clamp;
	flingVelocityZ = static_cast<double>(last.camera.y - first->camera.y) / dt * clamp;
	const double worldSpeed = std::hypot(flingVelocityX, flingVelocityZ);
	if (worldSpeed <= 0.0)
	{
		return;
	}
	flingStopSpeed = worldSpeed * FLING_MIN_SPEED / (screenSpeed * clamp);
	flingX = playerPos.p.x;
	flingZ = playerPos.p.z;
	flingCommitted = Vector2i(playerPos.p.x, playerPos.p.z);
	flinging = true;
	camtrace::markGlideStart(screenSpeed, flingVelocityX, flingVelocityZ);
}

// The exact distance an exponentially decaying velocity covers in dt
static void updateFling()
{
	if (!flinging)
	{
		return;
	}
	if ((inputTouchFingersDown(TouchRoute::World) > 0))
	{
		stopFling(camtrace::GlideEnd::Touched);
		return;
	}
	const double dt = frameTimeDeltaSeconds();
	const double decay = std::exp(-dt / FLING_TIME_CONSTANT);
	const double distance = FLING_TIME_CONSTANT * (1.0 - decay);
	if (playerPos.p.x != flingCommitted.x || playerPos.p.z != flingCommitted.y)
	{
		// (moved by something else, ex. the keyboard)
		flingX = playerPos.p.x;
		flingZ = playerPos.p.z;
	}
	flingX += flingVelocityX * distance;
	flingZ += flingVelocityZ * distance;
	const Vector2i target(static_cast<int>(std::lround(flingX)), static_cast<int>(std::lround(flingZ)));
	const Vector2i before(playerPos.p.x, playerPos.p.z);
	const Vector2i at = cameraMoveTo(target);
	if (at.x != target.x)
	{
		flingX = at.x;
		flingVelocityX = 0.0;
	}
	if (at.y != target.y)
	{
		flingZ = at.y;
		flingVelocityZ = 0.0;
	}
	flingCommitted = at;
	flingVelocityX *= decay;
	flingVelocityZ *= decay;
	camtrace::markGlideStep(flingVelocityX, flingVelocityZ, at.x - before.x, at.y - before.y);
	if (std::hypot(flingVelocityX, flingVelocityZ) < flingStopSpeed)
	{
		stopFling(camtrace::GlideEnd::Slowed);
	}
}

static void stopInspecting()
{
	if (inspecting)
	{
		worldSetInspectHeld(nullptr);
	}
	inspecting = false;
}

static void endGestures()
{
	touchFeedbackEnded();
	if (dragOwner != nullptr)
	{
		dragOwner->cancelled();
		dragOwner = nullptr;
	}
	stopInspecting();
	stopFling();
	if (boxing)
	{
		worldSelectionBoxCancel();
	}
	boxing = false;
	panning = false;
}

// How far from a tap an object may be and still be what the tap meant, in logical pixels
static constexpr int TOUCH_TARGET_RADIUS = 20;

static WorldPoint pointAt(const TouchGesture &gesture)
{
	return WorldPoint::at(Vector2i(static_cast<int>(gesture.x), static_cast<int>(gesture.y)));
}

// The object the last tap acted on, if any. The second tap of a double-tap acts on the same one (or on none) unless
// it lands exactly on another, since the first tap may have changed what a near miss picks.
struct TapTarget
{
	OBJECT_TYPE type;
	uint32_t id;
	uint32_t player;
};
static nonstd::optional<TapTarget> lastTapTarget;
// Whether a mode took the last tap. The second tap of a double-tap goes to the same mode, or nowhere.
static bool lastTapTakenByMode = false;

static BASE_OBJECT *tapTarget(const TouchGesture &tap, const WorldPoint &at)
{
	BASE_OBJECT *target = nullptr;
	if (tap.count == 2)
	{
		target = objectAt(at);
		if (target == nullptr && lastTapTarget.has_value())
		{
			target = getBaseObjFromData(lastTapTarget->id, lastTapTarget->player, lastTapTarget->type);
			target = (target != nullptr && !isDead(target)) ? target : nullptr;
		}
	}
	else
	{
		target = worldTouchTargetAt(at, TOUCH_TARGET_RADIUS);
	}
	lastTapTarget.reset();
	if (target != nullptr)
	{
		lastTapTarget = TapTarget{target->type, target->id, target->player};
	}
	return target;
}

// Taps always have the "left-click orders" meaning, whatever the mouse's setting. Touch has no modifier keys.
static void runTap(const TouchGesture &tap)
{
	if (WorldTouchMode *mode = activeMode())
	{
		if (mode->tap(tap))
		{
			lastTapTakenByMode = true;
			return;
		}
	}
	const bool afterModeTap = lastTapTakenByMode;
	lastTapTakenByMode = false;
	if (tap.count == 2 && afterModeTap)
	{
		return;
	}
	const WorldPoint at = pointAt(tap);
	OrderSourceScope orderScope(pointerOrderSource(at, true));
	BASE_OBJECT *target = tapTarget(tap, at);
	// (as with the mouse, the second tap acts as a tap before its double action)
	worldPrimaryAction(at, target, ClickModifiers(), false);
	if (tap.count == 2)
	{
		worldDoubleAction(target);
	}
}

// On a delivery point, a long-press starts moving it. On one of the player's own objects, it does what a secondary
// click does with "left-click orders". On an enemy, it shows the health bar while the finger stays down.
static void runLongPress(const TouchGesture &gesture)
{
	if (WorldTouchMode *mode = activeMode())
	{
		if (mode->longPress(gesture))
		{
			return;
		}
	}
	const WorldPoint at = pointAt(gesture);
	if (FLAG_POSITION *flag = deliveryPointAt(at.screen()))
	{
		startDeliveryPosition(flag);
		return;
	}
	BASE_OBJECT *target = objectAt(at);
	if (target == nullptr || target->type == OBJ_FEATURE || selectedPlayer >= MAX_PLAYERS)
	{
		return;
	}
	if (target->player == selectedPlayer)
	{
		OrderSourceScope orderScope(pointerOrderSource(at, true));
		worldSecondaryAction(at, target, ClickModifiers(), false);
	}
	else if (!aiCheckAlliances(selectedPlayer, target->player))
	{
		worldSetInspectHeld(target);
		inspecting = true;
	}
}

static void panTo(float x, float y, uint64_t timeMs)
{
	cameraDragGround(panLastX, panLastY, x, y);
	panLastX = x;
	panLastY = y;
	const uint32_t keepMs = 2 * inputTouchGestureTunables().flingSampleMs;
	panSamples.erase(panSamples.begin(), std::find_if(panSamples.begin(), panSamples.end(), [timeMs, keepMs](const PanSample &s) { return s.timeMs + keepMs >= timeMs; }));
	panSamples.push_back({timeMs, Vector2i(playerPos.p.x, playerPos.p.z)});
}

static void boxTo(const TouchGesture &gesture)
{
	worldSelectionBoxDrag(static_cast<int>(gesture.startX), static_cast<int>(gesture.startY),
		static_cast<int>(gesture.x), static_cast<int>(gesture.y));
}

static bool guideOffered = false;

// The first touch in the 3D view in a game adds the touch controls to the game guide, and opens it there if the
// player has never read that topic
static void offerTouchGuide()
{
	if (!guideOffered)
	{
		guideOffered = true;
		addGuideTopic("wz2100::general::touchcontrols", ShowTopicFlags::NeverViewed);
	}
}

void touchProcessWorldBindings()
{
	const std::vector<TouchGesture> gestures = inputTakeTouchGestures();
	if (!inputCanDriveGame())
	{
		endGestures();
		return;
	}

	updateFling();
	registerWorldTouchModes();
	WorldTouchMode *currentMode = activeMode();
	for (WorldTouchMode *mode : worldTouchModes)
	{
		if (mode == currentMode)
		{
			mode->update();
		}
		else
		{
			mode->idle();
		}
	}

	if (std::any_of(gestures.begin(), gestures.end(), [](const TouchGesture &g) { return g.kind != TouchGestureKind::Cancelled; }))
	{
		offerTouchGuide();
	}

	for (const TouchGesture &gesture : gestures)
	{
		if (gesture.kind == TouchGestureKind::Arm)
		{
			const TouchGestureTunables &tunables = inputTouchGestureTunables();
			touchFeedbackArmed(gesture.x, gesture.y, tunables.armDelayMs, tunables.longPressDelayMs);
		}
		else if (gesture.kind != TouchGestureKind::DragMove)
		{
			touchFeedbackEnded();
		}
		switch (gesture.kind)
		{
			case TouchGestureKind::Tap:
				runTap(gesture);
				break;
			case TouchGestureKind::DragBegin:
				if (dragOwner != nullptr || panning || boxing)
				{
					// (the end of the last drag was lost, ex. during a pause)
					endGestures();
				}
				stopFling();
				if (WorldTouchMode *mode = activeMode())
				{
					if (mode->drag(gesture))
					{
						dragOwner = mode;
						break;
					}
				}
				if (gesture.mode == TouchDragMode::Pan)
				{
					// The ground under the finger follows it from where it touched down
					panning = true;
					panLastX = gesture.startX;
					panLastY = gesture.startY;
					panSamples.clear();
					panTo(gesture.x, gesture.y, gesture.timeMs);
				}
				else
				{
					boxing = true;
					boxTo(gesture);
				}
				break;
			case TouchGestureKind::DragMove:
				if (dragOwner != nullptr)
				{
					dragOwner->drag(gesture);
				}
				else if (panning)
				{
					panTo(gesture.x, gesture.y, gesture.timeMs);
				}
				else if (boxing)
				{
					boxTo(gesture);
				}
				break;
			case TouchGestureKind::DragEnd:
				if (dragOwner != nullptr)
				{
					dragOwner->drag(gesture);
					dragOwner = nullptr;
				}
				else if (panning)
				{
					panTo(gesture.x, gesture.y, gesture.timeMs);
					panning = false;
					startFling(gesture);
				}
				else if (boxing)
				{
					// (the box is set again first, since the HUD may have ended it meanwhile, ex. by opening a panel)
					boxTo(gesture);
					worldSelectionBoxEnd(static_cast<int>(gesture.x), static_cast<int>(gesture.y), ClickModifiers());
					boxing = false;
				}
				break;
			case TouchGestureKind::LongPress:
				runLongPress(gesture);
				break;
			case TouchGestureKind::LongPressEnd:
				stopInspecting();
				break;
			case TouchGestureKind::TwoFingerTap:
			{
				if (WorldTouchMode *mode = activeMode())
				{
					if (mode->twoFingerTap(gesture))
					{
						break;
					}
				}
				OrderSourceScope orderScope(pointerOrderSource(pointAt(gesture), true));
				worldDeselect();
				break;
			}
			case TouchGestureKind::Cancelled:
				endGestures();
				break;
			default:
				break;
		}
	}

	if (inputTouchFingersDown(TouchRoute::World) == 0 && (dragOwner != nullptr || panning || boxing || inspecting))
	{
		// (no finger is left to end it, ex. its lift came during a pause)
		endGestures();
	}
}

void touchBindingsGameStarted()
{
	endGestures();
	lastTapTarget.reset();
	lastTapTakenByMode = false;
	guideOffered = false;
}

void touchBindingsShutdown()
{
	endGestures();
	showPlacementButtons(false);
	touchFeedbackShutdown();
}
