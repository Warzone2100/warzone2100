/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/** @file
 *  The main interface functions to the widget library
 */

#include "lib/framework/frame.h"
#include "lib/framework/string_ext.h"
#include "lib/framework/utf.h"
#include "lib/ivis_opengl/textdraw.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/netplay/netplay.h"
#include "lib/gamelib/gtime.h"
#include "lib/framework/input.h"
#include "lib/framework/touch_input.h"

#include "widget.h"

#include <utility>
#if defined(WZ_CC_MSVC)
#include "widgbase.h"		// this is generated on the pre-build event.
#endif
#include "widgint.h"

#include "form.h"
#include "label.h"
#include "button.h"
#include "editbox.h"
#include "bar.h"
#include "slider.h"
#include "tip.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <unordered_set>
#include <deque>

static	bool	bWidgetsInitialized = false;
static	bool	bWidgetsActive = true;

/* The widget the mouse is over this update */
static auto psMouseOverWidget = std::weak_ptr<WIDGET>();
static bool bMouseOverWheelScrollConsumer = false;
static auto psClickDownWidgetScreen = std::shared_ptr<W_SCREEN>();
static auto psMouseOverWidgetScreen = std::weak_ptr<W_SCREEN>();
static auto psLastRunScreen = std::weak_ptr<W_SCREEN>();

struct WIDGET_KEYSTATE
{
public:
	bool pressed = false;
	W_CONTEXT dragStartPos = W_CONTEXT::ZeroContext();
	W_CONTEXT dragLastPos = W_CONTEXT::ZeroContext();
	std::shared_ptr<WIDGET> capturedDragWidget;
	// A touch press an ancestor's touch drag may yet take over (WIDGET::touchDragAxes), and where it started
	std::weak_ptr<WIDGET> touchPressedWidget;
	W_CONTEXT touchPressStart = W_CONTEXT::ZeroContext();
	// The pressed widget's own drag, held back until the touch slop decides whose it is
	bool touchDragHeld = false;
	// The ancestor that took the drag over (the pointer's hover goes to it until the release)
	std::weak_ptr<WIDGET> touchDragContainer;
public:
	void reset()
	{
		pressed = false;
		dragStartPos = W_CONTEXT::ZeroContext();
		dragLastPos = W_CONTEXT::ZeroContext();
		capturedDragWidget.reset();
		resetTouch();
	}
	void resetTouch()
	{
		touchPressedWidget.reset();
		touchPressStart = W_CONTEXT::ZeroContext();
		touchDragHeld = false;
		touchDragContainer.reset();
	}
};
static std::array<WIDGET_KEYSTATE, WKEY_SECONDARY + 1> widgetKeyCurrentState;
// The rest of a touch press that a second finger cancelled: its moves only hover, and its release does nothing
static bool touchPressCancelledUntilRelease = false;
// The widget a touch drag was last taken over by: while it goes on scrolling (a flick), the hover stays on it
static std::weak_ptr<WIDGET> lastTouchDragContainer;

static WIDGET_AUDIOCALLBACK AudioCallback = nullptr;
static SWORD HilightAudioID = -1;
static SWORD ClickedAudioID = -1;
static SWORD ErrorAudioID = -1;

static WIDGET_KEY lastReleasedKey_DEPRECATED = WKEY_NONE;

static std::deque<std::shared_ptr<WIDGET>> widgetDeletionQueue;
static std::vector<std::function<void()>> widgetScheduledTasks;

static bool debugBoundingBoxesOnly = false;

#ifdef DEBUG
#include "lib/framework/demangle.hpp"
static std::unordered_set<const WIDGET*> debugLiveWidgets;
static std::shared_ptr<W_SCREEN> psCurrentlyRunningScreen;
#endif

// Verify overlay screen reserved bits
#define Bits(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o) \
if (!m##d##a##l##j##y.n##e##s[h##ec##b##a##e].g##S##n##o##f##or) { return; }
#define OverlayScreenAssert(s, z) \
if (s == nullptr) { return; } \
if ((z & 0xFFF0) == 0xFFF0 && (z & 0xC) == 0xC && !(z & 0x3)) \
{ \
	Bits(P,ted,f,et,layer,ctat,is,sel,i,a,k,l,N,p,e); \
}

struct OverlayScreen
{
	std::shared_ptr<W_SCREEN> psScreen;
	uint16_t zOrder;
};
static std::shared_ptr<std::vector<OverlayScreen>> overlayList = std::make_shared<std::vector<OverlayScreen>>(); // changed through changeOverlays()
static std::unordered_set<std::shared_ptr<W_SCREEN>> overlaySet; // for quick lookup
static std::unordered_set<std::shared_ptr<W_SCREEN>> overlaysToDelete;

// Copies the list first if an enumeration is using it
static std::vector<OverlayScreen>& changeOverlays()
{
	if (overlayList.use_count() > 1)
	{
		overlayList = std::make_shared<std::vector<OverlayScreen>>(*overlayList);
	}
	return *overlayList;
}

static void runScheduledTasks()
{
	auto tasksCopy = std::move(widgetScheduledTasks);
	for (auto task: tasksCopy)
	{
		task();
	}
}

static void deleteOldWidgets()
{
	while (!widgetDeletionQueue.empty())
	{
		std::shared_ptr<WIDGET> guiltyWidget = widgetDeletionQueue.front();
		widgDelete(guiltyWidget.get());
		widgetDeletionQueue.pop_front();
	}
}

static inline void _widgDebugAssertIfRunningScreen(const char *function)
{
#ifdef DEBUG
	if (psCurrentlyRunningScreen != nullptr)
	{
		debug(LOG_INFO, "%s is being called from within a screen's click / run handlers", function);
		if (assertEnabled)
		{
			(void)wz_assert(psCurrentlyRunningScreen == nullptr);
		}
	}
#else
	// do nothing
#endif
}
#define widgDebugAssertIfRunningScreen() _widgDebugAssertIfRunningScreen(__FUNCTION__)

/* Initialise the widget module */
bool widgInitialise()
{
	bWidgetsInitialized = true;
	tipInitialise();
	return true;
}


// Reset the widgets.
//
void widgReset(void)
{
	tipInitialise();
}


/* Shut down the widget module */
void widgShutDown(void)
{
	psClickDownWidgetScreen = nullptr;
	psMouseOverWidgetScreen.reset();
	for (auto& state : widgetKeyCurrentState)
	{
		state.reset();
	}
	tipShutdown();
	changeOverlays().clear();
	overlaySet.clear();
	overlaysToDelete.clear();
	deleteOldWidgets();
	widgetScheduledTasks.clear();
#ifdef DEBUG
	if (!debugLiveWidgets.empty())
	{
		// Some widgets still exist - there may be reference cycles, non-cleared references, or other bugs
		for (auto widget : debugLiveWidgets)
		{
			debug(LOG_ERROR, "Widget not cleaned up: %p (type: %s)", (const void*)widget, cxxDemangle(typeid(*widget).name()).c_str());
		}
		ASSERT(debugLiveWidgets.empty(), "There are %zu widgets that were not cleaned up.", debugLiveWidgets.size());
	}
#endif
	bWidgetsInitialized = false;
}

void widgScheduleTask(std::function<void ()> task)
{
	widgetScheduledTasks.push_back(task);
}

void widgRegisterOverlayScreen(const std::shared_ptr<W_SCREEN> &psScreen, uint16_t zOrder)
{
	OverlayScreenAssert(psScreen, zOrder);
	auto &overlays = changeOverlays();
	OverlayScreen newOverlay {psScreen, zOrder};
	auto it = std::find_if(overlays.begin(), overlays.end(), [psScreen](const OverlayScreen& overlay) -> bool {
		return overlay.psScreen == psScreen;
	});
	if (it != overlays.end())
	{
		// screen already exists in overlay stack

		// check if it's queued for removal, and if so clear that status
		if (overlaysToDelete.count(psScreen))
		{
			debug(LOG_WZ, "Overlay was queued for deletion, but is being re-added - clear the queued deletion");
			overlaysToDelete.erase(psScreen);
		}

		if (zOrder == it->zOrder)
		{
			// no need to update - duplicate call (same zOrder)
			return;
		}
		else
		{
			// remove the existing entry
			overlays.erase(it);
			it = overlays.end();
			// fall-through to inserting it again in the new zOrder
		}
	}
	// the screens are stored in decreasing z-order
	overlays.insert(std::upper_bound(overlays.begin(), overlays.end(), newOverlay, [](const OverlayScreen& a, const OverlayScreen& b){ return a.zOrder > b.zOrder; }), newOverlay);
	overlaySet.insert(psScreen);
}

// Note: If priorScreen is not the "regular" screen (i.e. if priorScreen is an overlay screen) it should already be registered
void widgRegisterOverlayScreenOnTopOfScreen(const std::shared_ptr<W_SCREEN> &psScreen, const std::shared_ptr<W_SCREEN> &priorScreen)
{
	auto &overlays = changeOverlays();
	auto it = std::find_if(overlays.begin(), overlays.end(), [priorScreen](const OverlayScreen& overlay) -> bool {
		return overlay.psScreen == priorScreen;
	});
	if (it != overlays.end())
	{
		OverlayScreen newOverlay {psScreen, it->zOrder}; // use the same z-order as priorScreen, but insert *before* it in the list (i.e. "above" it, since overlays are stored in decreasing z-order)
		overlays.insert(it, newOverlay);
		overlaySet.insert(psScreen);
	}
	else
	{
		// priorScreen does not exist in the overlays list, so it is probably the "regular" screen
		// so use z-order 0
		OverlayScreen newOverlay {psScreen, 0};
		it = std::find_if(overlays.begin(), overlays.end(), [](const OverlayScreen& overlay) -> bool {
			return overlay.zOrder == 0;
		});
		if (it != overlays.end())
		{
			// found existing screen with z-order 0
			// insert *before* it in the list (i.e. "above" it, since overlays are stored in decreasing z-order)
			overlays.insert(it, newOverlay);
			overlaySet.insert(psScreen);
		}
		else
		{
			// just insert this overlay at the bottom of the overlay list
			overlays.insert(overlays.end(), newOverlay);
			overlaySet.insert(psScreen);
		}
	}
}

void widgRemoveOverlayScreen(const std::shared_ptr<W_SCREEN> &psScreen)
{
	const auto &overlays = *overlayList;
	auto it = std::find_if(overlays.begin(), overlays.end(), [psScreen](const OverlayScreen& overlay) -> bool {
		return overlay.psScreen == psScreen;
	});
	if (it != overlays.end())
	{
		overlaysToDelete.insert(psScreen);
	}
}

bool isRegisteredOverlayScreen(const std::shared_ptr<W_SCREEN> &psScreen)
{
	return std::any_of(overlayList->begin(), overlayList->end(), [psScreen](const OverlayScreen& overlay) -> bool {
		return overlay.psScreen == psScreen;
	});
}

static void cleanupDeletedOverlays()
{
	if (overlaysToDelete.empty()) { return; }
	auto &overlays = changeOverlays();
	overlays.erase(
		std::remove_if(
			overlays.begin(), overlays.end(),
			[](const OverlayScreen& a) { return overlaysToDelete.count(a.psScreen) > 0; }
		),
		overlays.end()
	);
	for (const auto& overlayToDelete : overlaysToDelete)
	{
		overlaySet.erase(overlayToDelete);
	}
	overlaysToDelete.clear();
}

bool WIDGET::isMouseOverWidget() const
{
	return psMouseOverWidget.lock().get() == this;
}

void WIDGET::setTransparentToClicks(bool hasClickTransparency)
{
	isTransparentToClicks = hasClickTransparency;
}

void WIDGET::setTransparentToMouse(bool hasMouseTransparency)
{
	isTransparentToMouse = hasMouseTransparency;
}

bool WIDGET::transparentToClicks() const
{
	return isTransparentToClicks;
}

int32_t WIDGET::idealWidth()
{
	if (!defaultIdealWidth.has_value())
	{
		defaultIdealWidth = width();
	}

	return defaultIdealWidth.value();
}

int32_t WIDGET::idealHeight()
{
	if (!defaultIdealHeight.has_value())
	{
		defaultIdealHeight = height();
	}

	return defaultIdealHeight.value();
}

template<typename Iterator>
static inline void iterateOverlayScreens(Iterator iter, Iterator end, const std::function<bool (const OverlayScreen& overlay)>& func)
{
	ASSERT_OR_RETURN(, func.operator bool(), "Requires a valid func");
	for ( ; iter != end; ++iter )
	{
		if (!func(*iter))
		{
			break; // stop enumerating
		}
	}
	// now that we aren't in the middle of enumerating overlays, handling removing any that were queued for deletion
	cleanupDeletedOverlays();
}

// enumerate the overlay screens in decreasing z-order (i.e. "top-down")
static inline void forEachOverlayScreen(const std::function<bool (const OverlayScreen& overlay)>& func)
{
	// the screens are stored in decreasing z-order
	const auto screens = overlayList;
	iterateOverlayScreens(screens->cbegin(), screens->cend(), func);
}

void widgForEachOverlayScreen(const std::function<bool (const std::shared_ptr<W_SCREEN>& psScreen, uint16_t zOrder)>& func)
{
	if (!func) { return; }
	forEachOverlayScreen([func](const OverlayScreen& overlay) -> bool {
		return func(overlay.psScreen, overlay.zOrder);
	});
}

// enumerate the overlay screens in increasing z-order (i.e. "bottom-up")
static inline void forEachOverlayScreenBottomUp(const std::function<bool (const OverlayScreen& overlay)>& func)
{
	const auto screens = overlayList;
	iterateOverlayScreens(screens->crbegin(), screens->crend(), func);
}

void widgOverlaysScreenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight)
{
	forEachOverlayScreenBottomUp([oldWidth, oldHeight, newWidth, newHeight](const OverlayScreen& overlay) -> bool
	{
		overlay.psScreen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
		return true; // keep enumerating
	});
}

static bool isScreenARegisteredOverlay(const std::shared_ptr<W_SCREEN> &psScreen)
{
	if (!psScreen) { return false; }
	return overlaySet.count(psScreen) > 0;
}

bool isMouseOverScreen(const std::shared_ptr<W_SCREEN>& psScreen)
{
	return psMouseOverWidgetScreen.lock() == psScreen;
}

static void findMagnetTargetRecursive(const std::shared_ptr<WIDGET>& psWidget, const WzRect& clipRect, Vector2i screenPos, Vector2f moveDir, float moveMagnitude, int searchRange, float minAlongMotion, bool excludeContainingPoint, optional<WidgetMagnetTarget>& best, float& bestScore)
{
	// clip to the ancestors so scrolled-away widgets are not candidates
	const WzRect geometry = psWidget->screenGeometry();
	const int clippedLeft = std::max(clipRect.left(), geometry.left());
	const int clippedTop = std::max(clipRect.top(), geometry.top());
	const int clippedRight = std::min(clipRect.right(), geometry.right());
	const int clippedBottom = std::min(clipRect.bottom(), geometry.bottom());
	if (clippedRight <= clippedLeft || clippedBottom <= clippedTop)
	{
		return;
	}
	const WzRect visibleRect(clippedLeft, clippedTop, clippedRight - clippedLeft, clippedBottom - clippedTop);

	// mouse-transparent widgets cannot be clicked, e.g. decorative section
	// header buttons, so they are never attraction candidates
	if (psWidget->visible() && !psWidget->transparentToMouse() && psWidget->isGamepadCursorMagnetTarget()
		&& !(excludeContainingPoint && visibleRect.contains(screenPos.x, screenPos.y)))
	{
		float centerX = (float)(visibleRect.left() + visibleRect.right()) / 2.f;
		float centerY = (float)(visibleRect.top() + visibleRect.bottom()) / 2.f;
		const float radius = (float)std::min(visibleRect.width(), visibleRect.height()) / 2.f;
		if (const auto magnetPoint = psWidget->gamepadCursorMagnetPoint())
		{
			// widget-supplied grab point, kept inside the visible area
			centerX = (float)std::clamp(geometry.left() + magnetPoint->x, visibleRect.left(), visibleRect.right());
			centerY = (float)std::clamp(geometry.top() + magnetPoint->y, visibleRect.top(), visibleRect.bottom());
		}
		// score by distance and direction to the nearest point of the visible
		// rect, so wide widgets are reached by their near edge rather than
		// their far-away center
		const float nearestX = (float)std::clamp(screenPos.x, visibleRect.left(), visibleRect.right() - 1);
		const float nearestY = (float)std::clamp(screenPos.y, visibleRect.top(), visibleRect.bottom() - 1);
		const float dx = nearestX - (float)screenPos.x;
		const float dy = nearestY - (float)screenPos.y;
		const float edgeDistance = std::sqrt(dx * dx + dy * dy);
		if (edgeDistance <= (float)searchRange)
		{
			bool candidateOk = true;
			float score = edgeDistance;
			if (moveMagnitude > 0.01f && edgeDistance > 1.f)
			{
				const float alongMotion = ((dx * moveDir.x) + (dy * moveDir.y)) / (edgeDistance * moveMagnitude);
				if (alongMotion < minAlongMotion)
				{
					candidateOk = false;
				}
				else
				{
					score *= (2.f - alongMotion);
				}
			}
			if (candidateOk && (!best.has_value() || score < bestScore))
			{
				best = WidgetMagnetTarget{Vector2i((int)centerX, (int)centerY), (int)radius};
				bestScore = score;
			}
		}
	}

	// minimized forms and forms with disabled children cannot deliver clicks
	// to their descendants, so none of them attract
	if (!psWidget->allowChildGamepadCursorMagnetTargets())
	{
		return;
	}

	// hidden children prune their subtree, but a hidden root form still walks
	// its visible children, matching the mouse-target recursion (notifications
	// hide their overlay's root form for mouse transparency). Children walk
	// top-down like mouse targeting, so equal scores - e.g. overlapping
	// widgets both containing the point - resolve to the one a click would hit
	const auto& childWidgets = psWidget->children();
	for (auto i = childWidgets.size(); i--;)
	{
		const auto& psChild = childWidgets[i];
		if (!psChild->visible())
		{
			continue;
		}
		findMagnetTargetRecursive(psChild, visibleRect, screenPos, moveDir, moveMagnitude, searchRange, minAlongMotion, excludeContainingPoint, best, bestScore);
	}
}

std::shared_ptr<W_SCREEN> widgGetLastRunScreen()
{
	return psLastRunScreen.lock();
}

std::shared_ptr<W_SCREEN> widgGetMouseOverScreen()
{
	return psMouseOverWidgetScreen.lock();
}

optional<WidgetMagnetTarget> widgFindGamepadCursorMagnetTarget(const std::shared_ptr<W_SCREEN>& baseScreen, Vector2i screenPos, Vector2f moveDir, int searchRange, float minAlongMotion, bool excludeContainingPoint, const std::shared_ptr<W_SCREEN>& onlyScreen)
{
	optional<WidgetMagnetTarget> best;
	float bestScore = 0.f;
	const float moveMagnitude = std::sqrt(moveDir.x * moveDir.x + moveDir.y * moveDir.y);
	const WzRect unclipped(-1000000, -1000000, 2000000, 2000000);

	if (onlyScreen)
	{
		findMagnetTargetRecursive(onlyScreen->psForm, unclipped, screenPos, moveDir, moveMagnitude, searchRange, minAlongMotion, excludeContainingPoint, best, bestScore);
		return best;
	}
	for (const auto& overlay : *overlayList)
	{
		findMagnetTargetRecursive(overlay.psScreen->psForm, unclipped, screenPos, moveDir, moveMagnitude, searchRange, minAlongMotion, excludeContainingPoint, best, bestScore);
	}
	if (baseScreen)
	{
		findMagnetTargetRecursive(baseScreen->psForm, unclipped, screenPos, moveDir, moveMagnitude, searchRange, minAlongMotion, excludeContainingPoint, best, bestScore);
	}
	return best;
}

bool isMouseOverScreenOverlayChild(int mx, int my)
{
	if (auto mouseOverScreen = psMouseOverWidgetScreen.lock())
	{
		return isScreenARegisteredOverlay(mouseOverScreen);
	}
	bool bMouseIsOverOverlayChild = false;
	if (auto mouseOverWidget = psMouseOverWidget.lock())
	{
		// Fallback - the mouse is over a widget, but the widget does not have a screen pointer
		// Hit-test each overlay screen to identify if the mouse is over one
		// (Note: This can currently occur with DropdownWidget members.)
		forEachOverlayScreen([mx, my, &bMouseIsOverOverlayChild](const OverlayScreen& overlay)
		{
			auto psRoot = overlay.psScreen->psForm;

			// Hit-test all children of root form
			for (const auto &psCurr: psRoot->children())
			{
				if (!psCurr->visible() || !psCurr->hitTest(mx, my))
				{
					continue;  // Skip any hidden widgets, or widgets the click missed.
				}

				// hit test succeeded for child widget
				bMouseIsOverOverlayChild = true;
				return false; // stop enumerating
			}
			return true; // keep enumerating
		});
	}
	return bMouseIsOverOverlayChild;
}

// Returns whether the current mouse position is over a widget (or an ancestor of it) that consumes mouse wheel scroll
// When multiple screens are run in a frame, the answer reflects the most recent widgRunScreen call
bool isMouseOverWheelScrollConsumingWidget()
{
	return bMouseOverWheelScrollConsumer;
}

bool isMouseClickDownOnScreenOverlayChild()
{
	if (!psClickDownWidgetScreen) { return false; }
	return isScreenARegisteredOverlay(psClickDownWidgetScreen);
}

W_INIT::W_INIT()
	: formID(0)
	, majorID(0)
	, id(0)
	, style(0)
	, x(0), y(0)
	, width(0), height(0)
	, pDisplay(nullptr)
	, pCallback(nullptr)
	, pUserData(nullptr)
	, UserData(0)
	, calcLayout(nullptr)
	, onDelete(nullptr)
	, customHitTest(nullptr)
	, initPUserDataFunc(nullptr)
{}

WIDGET::WIDGET(W_INIT const *init, WIDGET_TYPE type)
	: id(init->id)
	, type(type)
	, style(init->style)
	, displayFunction(init->pDisplay)
	, callback(init->pCallback)
	, pUserData(init->pUserData)
	, UserData(init->UserData)
	, calcLayout(init->calcLayout)
	, onDelete(init->onDelete)
	, customHitTest(init->customHitTest)
	, dim(init->x, init->y, init->width, init->height)
	, dirty(true)
{
	/* Initialize and set the pUserData if necessary */
	if (init->initPUserDataFunc != nullptr)
	{
		assert(pUserData == nullptr); // if the initPUserDataFunc is set, pUserData should not be already set
		pUserData = init->initPUserDataFunc();
	}

	// if calclayout is not null, call it
	callCalcLayout();

#ifdef DEBUG
	debugLiveWidgets.insert(this);
#endif
}

WIDGET::WIDGET(WIDGET_TYPE type)
	: id(0xFFFFEEEEu)
	, type(type)
	, style(0)
	, displayFunction(nullptr)
	, callback(nullptr)
	, pUserData(nullptr)
	, UserData(0)
	, calcLayout(nullptr)
	, onDelete(nullptr)
	, customHitTest(nullptr)
	, dim(0, 0, 1, 1)
	, dirty(true)
{
#ifdef DEBUG
	debugLiveWidgets.insert(this);
#endif
}

WIDGET::~WIDGET()
{
	if (onDelete != nullptr)
	{
		onDelete(this);	// Call the onDelete function to handle any extra logic
	}

#ifdef DEBUG
	debugLiveWidgets.erase(this);
#endif
}

void WIDGET::deleteLater()
{
	auto shared_widget_ptr = shared_from_this();
	ASSERT_OR_RETURN(, std::find(widgetDeletionQueue.begin(), widgetDeletionQueue.end(), shared_widget_ptr) == widgetDeletionQueue.end(), "Called deleteLater() twice on the same widget.");
	widgetDeletionQueue.push_back(shared_widget_ptr);
}

void WIDGET::setGeometry(WzRect const &r)
{
	if (dim == r)
	{
		return;  // Nothing to do.
	}
	dim = r;
	geometryChanged();
	dirty = true;
}

void WIDGET::setGeometryFromScreenRect(WzRect const &r)
{
	auto strongParent = parent();
	ASSERT_OR_RETURN(, strongParent != nullptr, "No parent - failed");
	int xOffset = strongParent->screenPosX();
	int yOffset = strongParent->screenPosY();
	WzRect parentRelativeRect = WzRect(r.x() - xOffset, r.y() - yOffset, r.width(), r.height());
	setGeometry(parentRelativeRect);
}

void WIDGET::screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight)
{
	// Default implementation of screenSizeDidChange calls its own calcLayout callback function (if present)
	callCalcLayout();

	// Then propagates the event to all children
	for (auto const &psCurr: childWidgets)
	{
		psCurr->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
	}
}

void WIDGET::setCalcLayout(const WIDGET_CALCLAYOUT_FUNC& calcLayoutFunc)
{
	calcLayout = calcLayoutFunc;
	callCalcLayout();
}

void WIDGET::callCalcLayout()
{
	if (calcLayout)
	{
		calcLayout(this);
	}
#ifdef DEBUG
//	// FOR DEBUGGING:
//	// To help track down WIDGETs missing a calc layout function
//	// (because something isn't properly re-adjusting when live window resizing occurs)
//	// uncomment the else branch below.
//	else
//	{
//		debug(LOG_ERROR, "Object is missing calc layout function");
//	}
#endif
}

void WIDGET::setOnDelete(const WIDGET_ONDELETE_FUNC& onDeleteFunc)
{
	onDelete = onDeleteFunc;
}

void WIDGET::setCustomHitTest(const WIDGET_HITTEST_FUNC& newCustomHitTestFunc)
{
	customHitTest = newCustomHitTestFunc;
}

void WIDGET::attach(const std::shared_ptr<WIDGET> &widget, ChildZPos zPos /*= ChildZPos::Front*/)
{
	ASSERT_OR_RETURN(, widget != nullptr && widget->parentWidget.expired(), "Bad attach.");
	widget->parentWidget = shared_from_this();
	widget->setScreenPointer(screenPointer.lock());
	switch (zPos)
	{
	case ChildZPos::Front:
		// insert at the end of the list of children, and thus the top of the z-order (childWidgets order is bottom -> top)
		childWidgets.push_back(widget);
		break;
	case ChildZPos::Back:
		// insert at the very beginning of the list of children
		childWidgets.insert(childWidgets.begin(), widget);
		break;
	}
}

void WIDGET::detach(const std::shared_ptr<WIDGET> &widget)
{
	ASSERT_OR_RETURN(, widget != nullptr && !widget->parentWidget.expired(), "Bad detach.");

	widget->parentWidget.reset();
	widget->setScreenPointer(nullptr);

	auto it = std::find(childWidgets.begin(), childWidgets.end(), widget);
	if (it != childWidgets.end())
	{
		childWidgets.erase(it);
	}

	widgetLost(widget.get());
}

void WIDGET::setScreenPointer(const std::shared_ptr<W_SCREEN> &screen)
{
	if (screenPointer.lock() == screen)
	{
		return;
	}

	if (isMouseOverWidget())
	{
		psMouseOverWidget.reset();
	}

	if (auto lockedScreen = screenPointer.lock())
	{
		if (lockedScreen->hasFocus(*this))
		{
			lockedScreen->psFocus.reset();
			this->focusLost();
		}
		if (lockedScreen->isLastHighlight(*this))
		{
			lockedScreen->lastHighlight.reset();
			this->highlightLost();
		}
	}

	screenPointer = screen;
	for (auto const &child: childWidgets)
	{
		child->setScreenPointer(screen);
	}
}

void WIDGET::widgetLost(WIDGET *widget)
{
	if (auto lockedParent = parentWidget.lock())
	{
		lockedParent->widgetLost(widget);  // We don't care about the lost widget, maybe the parent does. (Special code for W_TABFORM.)
	}
}

W_SCREEN::~W_SCREEN()
{
	if (auto focusedWidget = psFocus.lock())
	{
		// must trigger a resignation of focus
		if (bWidgetsInitialized) // do not call focusLost if widgets have already shutdown / are not initialized
		{
			focusedWidget->focusLost();
		}
	}
	psFocus.reset();
}

void W_SCREEN::initialize(const std::shared_ptr<W_FORM>& customRootForm)
{
	if (customRootForm)
	{
		auto customRootFormParent = customRootForm->parent();
		if (customRootFormParent)
		{
			customRootFormParent->detach(customRootForm);
		}
		psForm = customRootForm;
		psForm->setScreenPointer(shared_from_this());
		return;
	}

	W_FORMINIT sInit;
	sInit.id = 0;
	sInit.style = WFORM_PLAIN | WFORM_INVISIBLE;
	sInit.x = 0;
	sInit.y = 0;
	sInit.width = screenWidth - 1;
	sInit.height = screenHeight - 1;

	psForm = std::make_shared<W_FORM>(&sInit);
	psForm->screenPointer = shared_from_this();
}

void W_SCREEN::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	// resize the top-level form
	psForm->setGeometry(0, 0, screenWidth, screenHeight);

	// inform the top-level form of the event
	psForm->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

/* Check whether an ID has been used on a form */
static bool widgCheckIDForm(WIDGET *psForm, UDWORD id)
{
	if (psForm->id == id)
	{
		return true;
	}
	for (auto const &child: psForm->children())
	{
		if (widgCheckIDForm(child.get(), id))
		{
			return true;
		}
	}
	return false;
}

static bool widgAddWidget(const std::shared_ptr<W_SCREEN> &psScreen, W_INIT const *psInit, const std::shared_ptr<WIDGET> &widget)
{
	ASSERT_OR_RETURN(false, widget != nullptr, "Invalid widget");
	ASSERT_OR_RETURN(false, psScreen != nullptr, "Invalid screen pointer");
	ASSERT_OR_RETURN(false, !widgCheckIDForm(psScreen->psForm.get(), psInit->id), "ID number has already been used (%d)", psInit->id);
	// Find the form to add the widget to.
	W_FORM *psParent;
	if (psInit->formID == 0)
	{
		/* Add to the base form */
		psParent = psScreen->psForm.get();
	}
	else
	{
		psParent = (W_FORM *)widgGetFromID(psScreen, psInit->formID);
	}
	ASSERT_OR_RETURN(false, psParent != nullptr && psParent->type == WIDG_FORM, "Could not find parent form from formID");

	psParent->attach(widget);
	return true;
}

/* Add a form to the widget screen */
W_FORM *widgAddForm(const std::shared_ptr<W_SCREEN> &psScreen, const W_FORMINIT *psInit)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	std::shared_ptr<W_FORM> psForm = nullptr;
	if (psInit->style & WFORM_CLICKABLE)
	{
		psForm = std::make_shared<W_CLICKFORM>(psInit);
	}
	else
	{
		psForm = std::make_shared<W_FORM>(psInit);
	}

	return widgAddWidget(psScreen, psInit, psForm) ? psForm.get() : nullptr;
}

/* Add a label to the widget screen */
W_LABEL *widgAddLabel(const std::shared_ptr<W_SCREEN> &psScreen, const W_LABINIT *psInit)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	auto psLabel = std::make_shared<W_LABEL>(psInit);
	return widgAddWidget(psScreen, psInit, psLabel) ? psLabel.get() : nullptr;
}

/* Add a button to the widget screen */
W_BUTTON *widgAddButton(const std::shared_ptr<W_SCREEN> &psScreen, const W_BUTINIT *psInit)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	auto psButton = std::make_shared<W_BUTTON>(psInit);
	return widgAddWidget(psScreen, psInit, psButton) ? psButton.get() : nullptr;
}

/* Add an edit box to the widget screen */
W_EDITBOX *widgAddEditBox(const std::shared_ptr<W_SCREEN> &psScreen, const W_EDBINIT *psInit)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	auto psEdBox = std::make_shared<W_EDITBOX>(psInit);
	return widgAddWidget(psScreen, psInit, psEdBox) ? psEdBox.get() : nullptr;
}

/* Add a bar graph to the widget screen */
W_BARGRAPH *widgAddBarGraph(const std::shared_ptr<W_SCREEN> &psScreen, const W_BARINIT *psInit)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	auto psBarGraph = std::make_shared<W_BARGRAPH>(psInit);
	return widgAddWidget(psScreen, psInit, psBarGraph) ? psBarGraph.get() : nullptr;
}

/* Add a slider to a form */
W_SLIDER *widgAddSlider(const std::shared_ptr<W_SCREEN> &psScreen, const W_SLDINIT *psInit)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	auto psSlider = std::make_shared<W_SLIDER>(psInit);
	return widgAddWidget(psScreen, psInit, psSlider) ? psSlider.get() : nullptr;
}

/* Delete a widget from the screen */
void widgDelete(WIDGET *widget)
{
	if (!widget)
	{
		return;
	}
	widgDebugAssertIfRunningScreen();

	if (auto lockedScreen = widget->screenPointer.lock())
	{
		if (auto widgetWithFocus = lockedScreen->getWidgetWithFocus())
		{
			if (widgetWithFocus->hasAncestor(widget))
			{
				// must trigger a resignation of focus
				lockedScreen->setFocus(nullptr);
			}
		}
		if (lockedScreen->psForm.get() == widget)
		{
			lockedScreen->psForm = nullptr;
		}
	}

	if (auto parent = widget->parent())
	{
		parent->detach(widget);
	}
}

/* Delete a widget from the screen */
void widgDelete(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	widgDelete(widgGetFromID(psScreen, id));
}
void widgDeleteLater(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	auto psWidget = widgGetFromID(psScreen, id);
	if (psWidget)
	{
		psWidget->deleteLater();
	}
}

/* Find a widget on a form from its id number */
std::shared_ptr<WIDGET> widgFormGetFromID(const std::shared_ptr<WIDGET>& widget, UDWORD id)
{
	ASSERT_OR_RETURN(nullptr, widget != nullptr, "Invalid widget pointer");
	if (widget->id == id)
	{
		return widget->shared_from_this();
	}
	for (auto const &child: widget->children())
	{
		std::shared_ptr<WIDGET> w = widgFormGetFromID(child, id);
		if (w != nullptr)
		{
			return w;
		}
	}
	return nullptr;
}

/* Find a widget in a screen from its ID number */
WIDGET *widgGetFromID(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	return widgFormGetFromID(psScreen->psForm, id).get();
}

void widgHide(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(, psWidget != nullptr, "Couldn't find widget from id.");

	psWidget->hide();
}

void widgReveal(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(, psWidget != nullptr, "Couldn't find widget from id.");

	psWidget->show();
}

/* Return the ID of the widget the mouse was over this frame */
UDWORD widgGetMouseOver(const std::shared_ptr<W_SCREEN> &psScreen)
{
	ASSERT_OR_RETURN(0, psScreen != nullptr, "Invalid screen pointer");
	/* Don't actually need the screen parameter at the moment - but it might be
	   handy if psMouseOverWidget needs to stop being a static and moves into
	   the screen structure */

	if (auto lockedMouserOverWidget = psMouseOverWidget.lock())
	{
		return lockedMouserOverWidget->id;
	}

	return 0;
}

bool isMouseOverSomeWidget(const std::shared_ptr<W_SCREEN> &psScreen)
{
	if (auto lockedMouserOverWidget = psMouseOverWidget.lock())
	{
		return lockedMouserOverWidget != psScreen->psForm;
	}

	return false;
}

// The widget the pointer would be over at a point (global coordinates): on an overlay screen, or else on psScreen
static std::shared_ptr<WIDGET> widgetUnderPoint(const std::shared_ptr<W_SCREEN> &psScreen, int x, int y)
{
	std::shared_ptr<WIDGET> target;
	forEachOverlayScreen([&target, x, y](const OverlayScreen& overlay) -> bool
	{
		W_CONTEXT context = W_CONTEXT::ZeroContext();
		context.mx = x;
		context.my = y;
		target = overlay.psScreen->psForm->findMouseTargetRecursive(&context, WKEY_NONE, true);
		return !target;
	});
	if (!target && psScreen != nullptr && psScreen->psForm != nullptr)
	{
		W_CONTEXT context = W_CONTEXT::ZeroContext();
		context.mx = x;
		context.my = y;
		target = psScreen->psForm->findMouseTargetRecursive(&context, WKEY_NONE, true);
	}
	return target;
}

std::shared_ptr<WIDGET> widgPointerTarget(const std::shared_ptr<W_SCREEN> &psScreen, int x, int y)
{
	std::shared_ptr<WIDGET> target = widgetUnderPoint(psScreen, x, y);
	if (!target || !target->visible() || target->transparentToMouse())
	{
		return nullptr;
	}
	if (psScreen != nullptr && target == psScreen->psForm)
	{
		return nullptr;
	}
	return target;
}

bool widgPointerHitTest(const std::shared_ptr<W_SCREEN> &psScreen, int x, int y)
{
	return widgPointerTarget(psScreen, x, y) != nullptr;
}

/* Return the user data for a widget */
void *widgGetUserData(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(nullptr, psScreen != nullptr, "Invalid screen pointer");
	WIDGET	*psWidget;

	psWidget = widgGetFromID(psScreen, id);
	if (psWidget)
	{
		return psWidget->pUserData;
	}

	return nullptr;
}


/* Return the user data for a widget */
UDWORD widgGetUserData2(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(0, psScreen != nullptr, "Invalid screen pointer");
	WIDGET	*psWidget;

	psWidget = widgGetFromID(psScreen, id);
	if (psWidget)
	{
		return psWidget->UserData;
	}

	return 0;
}


/* Set user data for a widget */
void widgSetUserData(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id, void *UserData)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	WIDGET	*psWidget;

	psWidget = widgGetFromID(psScreen, id);
	if (psWidget)
	{
		psWidget->pUserData = UserData;
	}
}

/* Set user data for a widget */
void widgSetUserData2(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id, UDWORD UserData)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	WIDGET	*psWidget;

	psWidget = widgGetFromID(psScreen, id);
	if (psWidget)
	{
		psWidget->UserData = UserData;
	}
}

void WIDGET::setTip(std::string)
{
	ASSERT(false, "Can't set widget type %u's tip.", type);
}

void WIDGET::setHelp(optional<WidgetHelp> help)
{
	ASSERT(false, "Can't set widget type %u's help.", type);
}

/* Set tip string for a widget */
void widgSetTip(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id, std::string pTip)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	WIDGET *psWidget = widgGetFromID(psScreen, id);

	if (!psWidget)
	{
		return;
	}

	psWidget->setTip(std::move(pTip));
}

/* Return which key was used to press the last returned widget */
UDWORD widgGetButtonKey_DEPRECATED(const std::shared_ptr<W_SCREEN> &psScreen)
{
	ASSERT_OR_RETURN(lastReleasedKey_DEPRECATED, psScreen != nullptr, "Invalid screen pointer");
	/* Don't actually need the screen parameter at the moment - but it might be
	   handy if released needs to stop being a static and moves into
	   the screen structure */

	return lastReleasedKey_DEPRECATED;
}

unsigned WIDGET::getState() const
{
	ASSERT(false, "Can't get widget type %u's state.", type);
	return 0;
}

/* Get a button or clickable form's state */
UDWORD widgGetButtonState(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(0, psScreen != nullptr, "Invalid screen pointer");
	/* Get the button */
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(0, psWidget, "Couldn't find widget by ID %u", id);

	return psWidget->getState();
}

void WIDGET::setFlash(bool)
{
	ASSERT(false, "Can't set widget type %u's flash.", type);
}

void widgSetButtonFlash(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	/* Get the button */
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(, psWidget, "Couldn't find widget by ID %u", id);

	psWidget->setFlash(true);
}

void widgClearButtonFlash(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	/* Get the button */
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(, psWidget, "Couldn't find widget by ID %u", id);

	psWidget->setFlash(false);
}


void WIDGET::setState(unsigned)
{
	ASSERT(false, "Can't set widget type %u's state.", type);
}

/* Set a button or clickable form's state */
void widgSetButtonState(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id, UDWORD state)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	/* Get the button */
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(, psWidget, "Couldn't find widget by ID %u", id);

	psWidget->setState(state);
}

WzString WIDGET::getString() const
{
	ASSERT(false, "Can't get widget type %u's string.", type);
	return WzString();
}

/* Return a pointer to a buffer containing the current string of a widget.
 * NOTE: The string must be copied out of the buffer
 */
const char *widgGetString(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	ASSERT_OR_RETURN("", psScreen != nullptr, "Invalid screen pointer");
	const WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN("", psWidget, "Couldn't find widget by ID %u", id);

	static WzString ret;  // Must be static so it isn't immediately freed when this function returns.
	ret = psWidget->getString();
	return ret.toUtf8().c_str();
}

const WzString& widgGetWzString(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id)
{
	static WzString emptyString = WzString();
	ASSERT_OR_RETURN(emptyString, psScreen != nullptr, "Invalid screen pointer");
	const WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(emptyString, psWidget, "Couldn't find widget by ID %u", id);

	static WzString ret;  // Must be static so it isn't immediately freed when this function returns.
	ret = psWidget->getString();
	return ret;
}

void WIDGET::setString(WzString)
{
	ASSERT(false, "Can't set widget type %u's string.", type);
}

/* Set the text in a widget */
void widgSetString(const std::shared_ptr<W_SCREEN> &psScreen, UDWORD id, const char *pText)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	/* Get the widget */
	WIDGET *psWidget = widgGetFromID(psScreen, id);
	ASSERT_OR_RETURN(, psWidget, "Couldn't find widget by ID %u", id);

	if (psWidget->type == WIDG_EDITBOX && psScreen->hasFocus(*psWidget))
	{
		psScreen->setFocus(nullptr);
	}

	psWidget->setString(WzString::fromUtf8(pText));
}

void WIDGET::processCallbacksRecursive(W_CONTEXT *psContext)
{
	/* Go through all the widgets on the form */
	for (auto const &psCurr: childWidgets)
	{
		/* Call the callback */
		if (psCurr->callback)
		{
			psCurr->callback(psCurr.get(), psContext);
		}

		/* and then recurse */
		W_CONTEXT sFormContext(psContext);
		sFormContext.mx = psContext->mx - psCurr->x();
		sFormContext.my = psContext->my - psCurr->y();
		sFormContext.xOffset = psContext->xOffset + psCurr->x();
		sFormContext.yOffset = psContext->yOffset + psCurr->y();
		psCurr->processCallbacksRecursive(&sFormContext);
	}
}

/* Process all the widgets on a form.
 * mx and my are the coords of the mouse relative to the form origin.
 */
void WIDGET::runRecursive(W_CONTEXT *psContext)
{
	/* Process the form's widgets */
	for (auto const &psCurr: childWidgets)
	{
		/* Skip any hidden widgets */
		if (!psCurr->visible())
		{
			continue;
		}

		/* Found a sub form, so set up the context */
		W_CONTEXT sFormContext(psContext);
		sFormContext.mx = psContext->mx - psCurr->x();
		sFormContext.my = psContext->my - psCurr->y();
		sFormContext.xOffset = psContext->xOffset + psCurr->x();
		sFormContext.yOffset = psContext->yOffset + psCurr->y();

		/* Process it */
		psCurr->runRecursive(&sFormContext);

		/* Run the widget */
		psCurr->run(psContext);
	}
}

void WIDGET::manuallyCallRun(W_CONTEXT *psContext)
{
	run(psContext);
}

bool WIDGET::hitTest(int x, int y) const
{
	// default hit-testing bounding rect (based on the widget's x, y, width, height)
	bool hitTestResult = dim.contains(x, y);

	if(customHitTest)
	{
		// if the default bounding-rect hit-test succeeded, use the custom hit-testing func
		hitTestResult = hitTestResult && customHitTest(this, x, y);
	}

	return hitTestResult;
}

/* How far (logical pixels) from a widget a near touch may land */
static const int NEAR_TOUCH_RANGE = 12;

static W_CONTEXT contextForWidget(const W_CONTEXT &screenContext, const WIDGET &widget);

struct WIDGET::NearTouchTarget
{
	std::shared_ptr<WIDGET> widget;
	Vector2i point = Vector2i(0, 0); ///< where the press lands (screen coordinates)
	int distanceSq = INT_MAX;
};

/* Finds the nearest widget that takes near touches among this widget's children, clipped to their ancestors */
void WIDGET::findNearTouchTargetRecursive(const WzRect &clipRect, Vector2i touch, NearTouchTarget &best) const
{
	if (!allowChildGamepadCursorMagnetTargets())
	{
		return;  // (its children can't be clicked either)
	}
	const auto distanceSqTo = [touch](Vector2i point) {
		const Vector2i delta = point - touch;
		return delta.x * delta.x + delta.y * delta.y;
	};
	for (auto i = childWidgets.size(); i--;)
	{
		const auto &child = childWidgets[i];
		if (!child->visible())
		{
			continue;
		}
		const WzRect geometry = child->screenGeometry();
		const int left = std::max(clipRect.left(), geometry.left());
		const int top = std::max(clipRect.top(), geometry.top());
		const int right = std::min(clipRect.right(), geometry.right());
		const int bottom = std::min(clipRect.bottom(), geometry.bottom());
		if (right <= left || bottom <= top)
		{
			continue;
		}
		const Vector2i nearest(std::clamp(touch.x, left, right - 1), std::clamp(touch.y, top, bottom - 1));
		const int rectDistanceSq = distanceSqTo(nearest);
		if (rectDistanceSq > NEAR_TOUCH_RANGE * NEAR_TOUCH_RANGE || rectDistanceSq >= best.distanceSq)
		{
			continue;  // (out of range, or nothing in it can be nearer)
		}
		if (!child->transparentToMouse() && child->takesNearTouches())
		{
			// Step toward the center until the hit test passes (at once, unless it's custom)
			const Vector2i toCenter((left + right) / 2 - nearest.x, (top + bottom) / 2 - nearest.y);
			const int steps = std::max({std::abs(toCenter.x), std::abs(toCenter.y), 1});
			for (int step = 0; step <= steps; ++step)
			{
				const Vector2i point(nearest.x + toCenter.x * step / steps, nearest.y + toCenter.y * step / steps);
				const int distanceSq = distanceSqTo(point);
				if (distanceSq >= best.distanceSq)
				{
					break;
				}
				if (child->hitTest(point.x - geometry.x() + child->x(), point.y - geometry.y() + child->y()))
				{
					best = NearTouchTarget{child, point, distanceSq};
					break;
				}
			}
		}
		else if (child->passesNearTouches() || child->transparentToMouse())
		{
			child->findNearTouchTargetRecursive(WzRect(left, top, right - left, bottom - top), touch, best);
		}
	}
}

std::shared_ptr<WIDGET> WIDGET::findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	std::shared_ptr<WIDGET> widgProcessedClick = nullptr;

	W_CONTEXT shiftedContext(psContext);
	shiftedContext.mx = psContext->mx - x();
	shiftedContext.my = psContext->my - y();
	shiftedContext.xOffset = psContext->xOffset + x();
	shiftedContext.yOffset = psContext->yOffset + y();

	bool skipProcessingChildren = false;
	if (type == WIDG_FORM && ((W_FORM *)this)->disableChildren)
	{
		skipProcessingChildren = true;
	}

	if (!skipProcessingChildren)
	{
		// Process subwidgets.
		// (Enumerate the child widgets in decreasing z-order (i.e. "top-down"))
		for (auto i = childWidgets.size(); i--;)
		{
			auto const &psCurr = childWidgets[i];
			if (!psCurr->visible() || !psCurr->hitTest(shiftedContext.mx, shiftedContext.my))
			{
				continue;  // Skip any hidden widgets, or widgets the click missed.
			}

			// Process it (recursively).
			widgProcessedClick = psCurr->findMouseTargetRecursive(&shiftedContext, key, wasPressed);
			if (widgProcessedClick)
			{
				*psContext = shiftedContext; // bubble-up the context for the hit
				return widgProcessedClick;
			}
		}
	}

	if (!visible())
	{
		return nullptr;
	}

	if (isTransparentToMouse)
	{
		return nullptr;
	}

	if (isPassingNearTouches && inputLastPointerInputWasTouch())
	{
		const W_CONTEXT screenContext = psContext->convertToScreenContext();
		NearTouchTarget nearest;
		findNearTouchTargetRecursive(screenGeometry(), Vector2i(screenContext.mx, screenContext.my), nearest);
		if (nearest.widget)
		{
			W_CONTEXT targetContext(screenContext);
			targetContext.mx = nearest.point.x;
			targetContext.my = nearest.point.y;
			*psContext = contextForWidget(targetContext, *nearest.widget);
			return nearest.widget;
		}
	}

	return shared_from_this();
}

static void widgProcessMouseOver(const std::shared_ptr<WIDGET>& widget, W_CONTEXT *psContext)
{
	if (!widget->visible())
	{
		// special case for root form
		// since the findMouseTargetRecursive of children is only called if they are visible
		// this should only trigger for the root form of a screen that's been set to invisible
		return;
	}

	if (widget->transparentToMouse())
	{
		return;
	}

	if (psMouseOverWidget.expired())
	{
		psMouseOverWidget = widget;  // Mark that the mouse is over a widget (if we haven't already).
	}

	if (widget->isMouseOverWidget())
	{
		if (auto lockedScreen = widget->screenPointer.lock())
		{
			if (!lockedScreen->isLastHighlight(*widget))
			{
				if (auto lockedLastHighlight = lockedScreen->lastHighlight.lock())
				{
					lockedLastHighlight->highlightLost();
				}
				lockedScreen->lastHighlight = widget;  // Mark that the mouse is over a widget (if we haven't already).
				widget->highlight(psContext);
			}
			auto previousScreen = psMouseOverWidgetScreen.lock();
			if (previousScreen != lockedScreen)
			{
				if (previousScreen)
				{
					// ensure the last mouseOverWidgetScreen receives highlightLost event
					if (auto lockedLastHighlight = previousScreen->lastHighlight.lock())
					{
						lockedLastHighlight->highlightLost();
					}
					previousScreen->lastHighlight.reset();
				}
				// update psMouseOverWidgetScreen
				psMouseOverWidgetScreen = lockedScreen;
			}
		}
		else
		{
			// Note: There are rare exceptions where this can happen, if a WIDGET is doing something funky like drawing widgets it hasn't attached.
			// (e.g. a dropdown forwarding highlight targeting to its displayed selected item)
			// Still deliver highlightLost to the prior highlight, so it is not left stuck highlighted
			if (auto previousScreen = psMouseOverWidgetScreen.lock())
			{
				if (auto lockedLastHighlight = previousScreen->lastHighlight.lock())
				{
					lockedLastHighlight->highlightLost();
				}
				previousScreen->lastHighlight.reset();
			}
			psMouseOverWidgetScreen.reset();
		}
	}
}

/* How far (logical pixels) a touch moves before it's a drag rather than a press */
static const int TOUCH_DRAG_SLOP = 8;

static bool isTouchPress(WIDGET_KEY key)
{
	return key == WKEY_PRIMARY && inputLastPointerInputWasTouch();
}

/* A screen position as a widget's events have it (relative to its parent) */
static W_CONTEXT contextForWidget(const W_CONTEXT &screenContext, const WIDGET &widget)
{
	W_CONTEXT context(screenContext);
	if (auto parent = widget.parent())
	{
		context.xOffset = parent->screenPosX();
		context.yOffset = parent->screenPosY();
		context.mx -= context.xOffset;
		context.my -= context.yOffset;
	}
	return context;
}

bool WIDGET::touchPressMayBeTakenOver(WIDGET_KEY key)
{
	if (!isTouchPress(key))
	{
		return false;
	}
	// (the widget itself counts: a list pressed between its items scrolls too)
	const uint8_t own = static_cast<uint8_t>(capturesMouseDrag(key) ? capturedDragAxes() : WzDragAxes::None);
	for (auto ancestor = shared_from_this(); ancestor != nullptr; ancestor = ancestor->parent())
	{
		if ((static_cast<uint8_t>(ancestor->touchDragAxes()) & ~own) != 0)
		{
			return true;
		}
	}
	return false;
}

/* A touch that has moved past the slop: the nearest widget scrolling its way (the pressed one or an ancestor)
 * takes the drag over */
static void widgDecideTouchDrag(WIDGET_KEYSTATE &state, WIDGET_KEY key, int mx, int my)
{
	auto pressed = state.touchPressedWidget.lock();
	if (pressed == nullptr)
	{
		return;
	}
	const int dx = mx - state.touchPressStart.mx;
	const int dy = my - state.touchPressStart.my;
	if (std::max(std::abs(dx), std::abs(dy)) <= TOUCH_DRAG_SLOP)
	{
		return;
	}
	const WzDragAxes axis = std::abs(dx) > std::abs(dy) ? WzDragAxes::Horizontal : WzDragAxes::Vertical;
	state.touchPressedWidget.reset();
	state.touchDragHeld = false;
	if (state.capturedDragWidget == pressed && hasDragAxis(pressed->capturedDragAxes(), axis))
	{
		return;  // the pressed widget's own drag
	}
	for (auto ancestor = pressed; ancestor != nullptr; ancestor = ancestor->parent())
	{
		if (ancestor->visible() && hasDragAxis(ancestor->touchDragAxes(), axis))
		{
			pressed->pressCancelled(key);
			state.capturedDragWidget = ancestor;
			state.dragStartPos = state.dragLastPos = state.touchPressStart;
			state.touchDragContainer = ancestor;
			lastTouchDragContainer = ancestor;
			return;
		}
	}
}

static void widgProcessMouseClick(const std::shared_ptr<WIDGET>& widget, W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	widgProcessMouseOver(widget, psContext);

	if (widget->isMouseOverWidget())
	{
		if (wasPressed && isTouchPress(key))
		{
			// A widget may take the touch presses inside it (ex. to stop its own scrolling)
			for (auto interceptor = widget; interceptor != nullptr; interceptor = interceptor->parent())
			{
				if (interceptor->interceptsTouchPress())
				{
					const W_CONTEXT screenContext = psContext->convertToScreenContext();
					W_CONTEXT interceptorContext = contextForWidget(screenContext, *interceptor);
					interceptor->clicked(&interceptorContext, key);
					psClickDownWidgetScreen = interceptor->screenPointer.lock();
					auto &state = widgetKeyCurrentState[key];
					state.capturedDragWidget = interceptor;
					state.dragLastPos = state.dragStartPos = screenContext;
					state.touchDragContainer = interceptor;
					lastTouchDragContainer = interceptor;
					return;
				}
			}
		}
		auto psClickedWidget = widget->processClick(psContext, key, wasPressed);
		if (!psClickedWidget)
		{
			return;
		}
		if (wasPressed)
		{
			psClickDownWidgetScreen = psClickedWidget->screenPointer.lock();
			if (psClickedWidget->capturesMouseDrag(key))
			{
				widgetKeyCurrentState[key].capturedDragWidget = psClickedWidget;
				widgetKeyCurrentState[key].dragLastPos = widgetKeyCurrentState[key].dragStartPos = psContext->convertToScreenContext();
			}
			if (psClickedWidget->touchPressMayBeTakenOver(key))
			{
				auto &state = widgetKeyCurrentState[key];
				state.touchPressedWidget = psClickedWidget;
				state.touchPressStart = psContext->convertToScreenContext();
				state.touchDragHeld = state.capturedDragWidget == psClickedWidget;
			}
		}
		else
		{
			psClickDownWidgetScreen.reset();
		}
	}
}

std::shared_ptr<WIDGET> WIDGET::processClick(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	auto psClickedWidget = shared_from_this();
	W_CONTEXT clickedContext(psContext);
	if (isTransparentToClicks)
	{
		do {
			psClickedWidget = psClickedWidget->parent();
			int shiftX = psClickedWidget->x();
			int shiftY = psClickedWidget->y();
			clickedContext.mx += shiftX;
			clickedContext.my += shiftY;
			clickedContext.xOffset -= shiftX;
			clickedContext.yOffset -= shiftY;
		} while (psClickedWidget != nullptr && psClickedWidget->isTransparentToClicks);
		if (psClickedWidget == nullptr)
		{
			return nullptr;
		}
	}
	if (wasPressed)
	{
		psClickedWidget->clicked(&clickedContext, key);
	}
	else
	{
		psClickedWidget->released(&clickedContext, key);
	}
	*psContext = clickedContext;

	return psClickedWidget;
}

void WIDGET::processMouseDragEvent(const W_CONTEXT &sContext, WIDGET_KEY wkey, WIDGET_KEYSTATE* pState, bool alsoTriggerReleased)
{
	bool dragPosChanged = !(pState->dragLastPos == sContext);
	if (!dragPosChanged && !alsoTriggerReleased)
	{
		// no change since last event
		return;
	}

	W_CONTEXT shiftedStartPos(pState->dragStartPos);
	W_CONTEXT shiftedContext(sContext);
	auto capturedWidgetParent = pState->capturedDragWidget->parent();
	if (capturedWidgetParent)
	{
		auto parentScreenX = capturedWidgetParent->screenPosX();
		auto parentScreenY = capturedWidgetParent->screenPosY();
		shiftedStartPos.xOffset = parentScreenX;
		shiftedStartPos.yOffset = parentScreenY;
		shiftedStartPos.mx -= parentScreenX;
		shiftedStartPos.my -= parentScreenY;
		shiftedContext.xOffset = parentScreenX;
		shiftedContext.yOffset = parentScreenY;
		shiftedContext.mx -= parentScreenX;
		shiftedContext.my -= parentScreenY;
	}
	if (dragPosChanged)
	{
		// Trigger a mouseDragged event for the widget
		pState->capturedDragWidget->mouseDragged(wkey, &shiftedStartPos, &shiftedContext);
		pState->dragLastPos = sContext;
	}

	if (alsoTriggerReleased)
	{
		// Trigger a released() call on the widget that captured the drag (to ensure it always gets one, even if the mouse was released off-widget)
		pState->capturedDragWidget->released(&shiftedContext, wkey);
		pState->capturedDragWidget.reset();
	}
}

// The widget at a point (global coordinates) that takes touch transforms: the one under it, or an ancestor
static std::shared_ptr<WIDGET> touchTransformTargetAt(const std::shared_ptr<W_SCREEN> &psScreen, int x, int y)
{
	for (std::shared_ptr<WIDGET> target = widgetUnderPoint(psScreen, x, y); target != nullptr; target = target->parent())
	{
		if (target->visible() && target->acceptsTouchTransform())
		{
			return target;
		}
	}
	return nullptr;
}

// A two-finger transform on the UI, or a trackpad pinch over it, goes to the widget under it that takes transforms
static void widgDeliverTouchTransform(const std::shared_ptr<W_SCREEN> &psScreen)
{
	const auto update = consumeTouchTransform(TouchRoute::Ui);
	if (!update.has_value())
	{
		return;
	}
	const int x = (update->fromTouchscreen) ? static_cast<int>(update->transform.focalX) : mouseX();
	const int y = (update->fromTouchscreen) ? static_cast<int>(update->transform.focalY) : mouseY();
	if (auto target = touchTransformTargetAt(psScreen, x, y))
	{
		target->touchTransform(update.value());
	}
}

// Ends a press without activating anything: the pressed widget, and a widget that captured the drag, get
// pressCancelled() rather than a release
static void widgCancelPress(WIDGET_KEY key)
{
	auto &state = widgetKeyCurrentState[key];
	std::vector<std::shared_ptr<WIDGET>> involved = {state.touchPressedWidget.lock(), state.capturedDragWidget};
	if (auto mouseOverScreen = psMouseOverWidgetScreen.lock())
	{
		involved.push_back(mouseOverScreen->lastHighlight.lock());
		mouseOverScreen->lastHighlight.reset();
	}
	std::vector<std::shared_ptr<WIDGET>> cancelled;
	for (const auto &widget : involved)
	{
		if (widget && std::find(cancelled.begin(), cancelled.end(), widget) == cancelled.end())
		{
			widget->pressCancelled(key);
			cancelled.push_back(widget);
		}
	}
	state.capturedDragWidget.reset();
	psClickDownWidgetScreen.reset();
	state.reset();
}

/* Execute a set of widgets for one cycle.
 * Returns a list of activated widgets.
 */
WidgetTriggers const &widgRunScreen(const std::shared_ptr<W_SCREEN> &psScreen)
{
	static WidgetTriggers assertReturn;
	ASSERT_OR_RETURN(assertReturn, psScreen != nullptr, "Invalid screen pointer");
	psLastRunScreen = psScreen;
	psScreen->retWidgets.clear();
	cleanupDeletedOverlays();

	/* Initialise the context */
	W_CONTEXT sContext = W_CONTEXT::ZeroContext();
	psMouseOverWidget.reset();

#ifdef DEBUG
	psCurrentlyRunningScreen = psScreen;
#endif

	// Note which keys have been pressed
	lastReleasedKey_DEPRECATED = WKEY_NONE;
	if (getWidgetsStatus())
	{
		MousePresses const &clicks = inputGetClicks();
		for (MousePresses::const_iterator c = clicks.begin(); c != clicks.end(); ++c)
		{
			WIDGET_KEY wkey;
			switch (c->key)
			{
			case MOUSE_LMB: wkey = WKEY_PRIMARY; break;
			case MOUSE_RMB: wkey = WKEY_SECONDARY; break;
			default: continue;  // Who cares about other mouse buttons?
			}
			bool pressed;
			switch (c->action)
			{
			case MousePress::Press: pressed = true; break;
			case MousePress::Release: pressed = false; break;
			case MousePress::Cancel: widgCancelPress(wkey); continue;
			default: continue;
			}
			if (wkey == WKEY_PRIMARY && touchPressCancelledUntilRelease)
			{
				touchPressCancelledUntilRelease = false;
				if (!pressed)
				{
					continue;
				}
			}

			sContext = W_CONTEXT::ZeroContext();
			sContext.mx = c->pos.x;
			sContext.my = c->pos.y;
			std::shared_ptr<WIDGET> mouseOverWidget = nullptr;

			if (!pressed)
			{
				widgetKeyCurrentState[wkey].resetTouch();
			}
			if (!pressed || (pressed && widgetKeyCurrentState[wkey].capturedDragWidget != nullptr))
			{
				if (widgetKeyCurrentState[wkey].capturedDragWidget)
				{
					// Deliver a last mouseDragged event for the widget, with the final position sourced from this mousepress event, as well as a released event
					WIDGET::processMouseDragEvent(sContext, wkey, &widgetKeyCurrentState[wkey], true);

					// consume the release event - prevent it from going to another widget on top of which the mouse may have released
					psClickDownWidgetScreen.reset();

					widgetKeyCurrentState[wkey].pressed = pressed;
					lastReleasedKey_DEPRECATED = wkey;
					continue;
				}
			}

			widgetKeyCurrentState[wkey].pressed = pressed;

			if (!mouseOverWidget)
			{
				forEachOverlayScreen([&sContext, &mouseOverWidget, wkey, pressed](const OverlayScreen& overlay) -> bool
				{
					mouseOverWidget = overlay.psScreen->psForm->findMouseTargetRecursive(&sContext, wkey, pressed);
					return !mouseOverWidget;
				});
			}
			if (!mouseOverWidget)
			{
				mouseOverWidget = psScreen->psForm->findMouseTargetRecursive(&sContext, wkey, pressed);
			}

			if (mouseOverWidget)
			{
				widgProcessMouseClick(mouseOverWidget, &sContext, wkey, pressed);
			}

			lastReleasedKey_DEPRECATED = wkey;
		}
	}

	widgDeliverTouchTransform(psScreen);

	sContext = W_CONTEXT::ZeroContext();
	sContext.mx = mouseX();
	sContext.my = mouseY();

	// For each current key state
	for (int key = WKEY_PRIMARY; key <= WKEY_SECONDARY; ++key)
	{
		if (widgetKeyCurrentState[key].pressed)
		{
			widgDecideTouchDrag(widgetKeyCurrentState[key], static_cast<WIDGET_KEY>(key), sContext.mx, sContext.my);
		}
		// If widget_key is captured, and is down at the end of this batch of mouse events
		if (widgetKeyCurrentState[key].pressed && widgetKeyCurrentState[key].capturedDragWidget && !widgetKeyCurrentState[key].touchDragHeld)
		{
			// Trigger a mouseDragged event for the capture widget, with the final position (sourced from mouseX / mouseY)
			WIDGET::processMouseDragEvent(sContext, static_cast<WIDGET_KEY>(key), &widgetKeyCurrentState[key], false);
		}
	}

	// A second finger on the UI ends a touch press without activating anything (ex. for a pinch), unless a list or a
	// swipe has taken the touch over
	auto &primary = widgetKeyCurrentState[WKEY_PRIMARY];
	if (primary.pressed && isTouchPress(WKEY_PRIMARY) && inputTouchFingersDown(TouchRoute::Ui) > 1 && primary.touchDragContainer.expired())
	{
		widgCancelPress(WKEY_PRIMARY);
		touchPressCancelledUntilRelease = true;
	}

	std::shared_ptr<WIDGET> mouseOverWidget = nullptr;
	// While a touch drag is taken over, the pointer is over the widget scrolling (no hover under the moving finger)
	for (int key = WKEY_PRIMARY; key <= WKEY_SECONDARY && mouseOverWidget == nullptr; ++key)
	{
		if (widgetKeyCurrentState[key].pressed)
		{
			mouseOverWidget = widgetKeyCurrentState[key].touchDragContainer.lock();
		}
	}
	if (mouseOverWidget == nullptr)
	{
		auto scrolling = lastTouchDragContainer.lock();
		if (scrolling != nullptr && scrolling->isTouchScrolling())
		{
			mouseOverWidget = scrolling;
		}
	}
	// After a finger lifts, nothing is under the pointer (it stays where the finger was, but nothing hovers there)
	const bool fingerLifted = mouseOverWidget == nullptr && inputLastPointerInputWasTouch()
		&& !widgetKeyCurrentState[WKEY_PRIMARY].pressed && !widgetKeyCurrentState[WKEY_SECONDARY].pressed;
	if (mouseOverWidget != nullptr)
	{
		sContext = contextForWidget(sContext, *mouseOverWidget);
	}
	else if (!fingerLifted)
	{
		forEachOverlayScreen([&sContext, &mouseOverWidget](const OverlayScreen& overlay) -> bool
		{
			mouseOverWidget = overlay.psScreen->psForm->findMouseTargetRecursive(&sContext, WKEY_NONE, true);
			return !mouseOverWidget;
		});
	}
	if (!mouseOverWidget && !fingerLifted)
	{
		mouseOverWidget = psScreen->psForm->findMouseTargetRecursive(&sContext, WKEY_NONE, true);
	}
	if (mouseOverWidget)
	{
		widgProcessMouseOver(mouseOverWidget, &sContext);
	}
	else
	{
		if (auto previousScreen = psMouseOverWidgetScreen.lock())
		{
			// deliver highlightLost before forgetting the screen, so no
			// widget is left stuck in its highlighted state
			if (auto lockedLastHighlight = previousScreen->lastHighlight.lock())
			{
				lockedLastHighlight->highlightLost();
			}
			previousScreen->lastHighlight.reset();
		}
		psMouseOverWidgetScreen.reset();
	}

	bMouseOverWheelScrollConsumer = false;
	for (auto widget = mouseOverWidget; widget != nullptr; widget = widget->parent())
	{
		if (widget->canConsumeWheelScroll())
		{
			bMouseOverWheelScrollConsumer = true;
			break;
		}
	}

	// reset context to screen context
	sContext = W_CONTEXT::ZeroContext();
	sContext.mx = mouseX();
	sContext.my = mouseY();

	/* Process the screen's widgets */
	forEachOverlayScreen([&sContext](const OverlayScreen& overlay) -> bool
	{
		overlay.psScreen->psForm->runRecursive(&sContext);
		overlay.psScreen->psForm->run(&sContext); // ensure run() is called on root form
		return true;
	});
	psScreen->psForm->runRecursive(&sContext);

#ifdef DEBUG
	psCurrentlyRunningScreen = nullptr;
#endif

	runScheduledTasks();
	deleteOldWidgets();  // Delete any widgets that called deleteLater() while being run.
	cleanupDeletedOverlays();

	/* Return the ID of a pressed button or finished edit box if any */
	return psScreen->retWidgets;
}

/* Set the id number for widgRunScreen to return */
void W_SCREEN::setReturn(const std::shared_ptr<WIDGET> &psWidget)
{
	WidgetTrigger trigger;
	trigger.widget = psWidget;
	retWidgets.push_back(trigger);
}

void WIDGET::displayRecursive(WidgetGraphicsContext const &context)
{
	bool widgetIsClipped = context.drawsPartiallyClipped() ? !context.clipIntersects(geometry(), nullptr) : !context.clipContains(geometry());

	if (!widgetIsClipped)
	{
		if (debugBoundingBoxesOnly)
		{
			// Display bounding boxes.
			PIELIGHT col;
			col.byte.r = 128 + iSinSR(realTime, 2000, 127); col.byte.g = 128 + iSinSR(realTime + 667, 2000, 127); col.byte.b = 128 + iSinSR(realTime + 1333, 2000, 127); col.byte.a = 128;
			iV_Box(context.getXOffset() + x(), context.getYOffset() + y(), context.getXOffset() + x() + width() - 1, context.getYOffset() + y() + height() - 1, col);
		}
		else if (displayFunction)
		{
			displayFunction(this, context.getXOffset(), context.getYOffset());
		}
		else
		{
			// Display widget.
			display(context.getXOffset(), context.getYOffset());
		}
	}

	if (widgetIsClipped && !context.allowChildDisplayRecursiveIfSelfClipped())
	{
		return;
	}

	if (type == WIDG_FORM && ((W_FORM *)this)->disableChildren)
	{
		return;
	}

	auto childrenContext = context.translatedBy(x(), y()).setAllowChildDisplayRecursiveIfSelfClipped(false);

	// If this is a clickable form, the widgets on it have to move when it's down.
	if (type == WIDG_FORM && (((W_FORM *)this)->style & WFORM_NOCLICKMOVE) == 0)
	{
		if ((((W_FORM *)this)->style & WFORM_CLICKABLE) != 0 &&
		    (((W_CLICKFORM *)this)->state & (WBUT_DOWN | WBUT_LOCK | WBUT_CLICKLOCK)) != 0)
		{
			childrenContext = childrenContext.translatedBy(1, 1);
		}
	}

	// Display the widgets on this widget.
	// NOTE: Draw them in the opposite order that clicks are processed, so behavior matches the visual.
	// i.e. Since findMouseTargetRecursive handles processing children in decreasing z-order (i.e. "top-down")
	//      we want to draw things in list order (bottom-up) so the "top-most" is drawn last
	for (auto const &child: childWidgets)
	{
		if (child->visible())
		{
			child->displayRecursive(childrenContext);
		}
	}
}

/* Display the screen's widgets in their current state
 * (Call after calling widgRunScreen, this allows the input
 *  processing to be separated from the display of the widgets).
 */
void widgDisplayScreen(const std::shared_ptr<W_SCREEN> &psScreen)
{
	ASSERT_OR_RETURN(, psScreen != nullptr, "Invalid screen pointer");
	// To toggle debug bounding boxes: Press: Left Shift   --  --  --------------
	//                                        Left Ctrl  ------------  --  --  ----
	static const int debugSequence[] = { -1, 0, 1, 3, 1, 3, 1, 3, 2, 3, 2, 3, 2, 3, 1, 0, -1};
	static int const *debugLoc = debugSequence;
	static bool debugBoundingBoxes = false;
	int debugCode = keyDown(KEY_LCTRL) + 2 * keyDown(KEY_LSHIFT);
	debugLoc = debugLoc[1] == -1 ? debugSequence : debugLoc[0] == debugCode ? debugLoc : debugLoc[1] == debugCode ? debugLoc + 1 : debugSequence;
	debugBoundingBoxes = debugBoundingBoxes ^ (debugLoc[1] == -1);

	bool skipDrawing = !gfx_api::context::get().shouldDraw();

	cleanupDeletedOverlays();

	/* Process any user callback functions */
	W_CONTEXT sContext = W_CONTEXT::ZeroContext();
	sContext.mx = mouseX();
	sContext.my = mouseY();
	psScreen->psForm->processCallbacksRecursive(&sContext);

	if (!skipDrawing)
	{
		// Display the widgets.
		psScreen->psForm->displayRecursive();
	}

	// Always overlays on-top (i.e. draw them last)
	forEachOverlayScreenBottomUp([&sContext, skipDrawing](const OverlayScreen& overlay) -> bool
	{
		overlay.psScreen->psForm->processCallbacksRecursive(&sContext);
		if (!skipDrawing)
		{
			overlay.psScreen->psForm->displayRecursive();
		}
		return true;
	}); // <- enumerate in *increasing* z-order for drawing

	deleteOldWidgets();  // Delete any widgets that called deleteLater() while being displayed.

	if (!skipDrawing)
	{
		/* Display the tool tip if there is one */
		tipDisplay();
	}

	if (debugBoundingBoxes && !skipDrawing)
	{
		debugBoundingBoxesOnly = true;
		psScreen->psForm->displayRecursive();
		debugBoundingBoxesOnly = false;
	}
}

void W_SCREEN::setFocus(const std::shared_ptr<WIDGET> &widget)
{
	if (auto locked = psFocus.lock())
	{
		if (locked == widget)
		{
			return; // do nothing - no change
		}
		psFocus = widget;
		if (bWidgetsInitialized) // do not call focusLost if widgets have already shutdown / are not initialized
		{
			locked->focusLost();
		}
	}
	else
	{
		psFocus = widget;
	}
}

void WidgSetAudio(WIDGET_AUDIOCALLBACK Callback, SWORD HilightID, SWORD ClickedID, SWORD ErrorID)
{
	AudioCallback = Callback;
	HilightAudioID = HilightID;
	ClickedAudioID = ClickedID;
	ErrorAudioID = ErrorID;
}

WIDGET_AUDIOCALLBACK WidgGetAudioCallback(void)
{
	return AudioCallback;
}

SWORD WidgGetHilightAudioID(void)
{
	return HilightAudioID;
}

SWORD WidgGetClickedAudioID(void)
{
	return ClickedAudioID;
}

SWORD WidgGetErrorAudioID(void)
{
	return ErrorAudioID;
}

void setWidgetsStatus(bool var)
{
	bWidgetsActive = var;
}

bool getWidgetsStatus()
{
	return bWidgetsActive;
}

bool WidgetGraphicsContext::clipContains(WzRect const& rect) const
{
	return !clipped || clipRect.contains({offset.x + rect.x(), offset.y + rect.y(), rect.width(), rect.height()});
}

bool WidgetGraphicsContext::clipIntersects(WzRect const& rect, WzRect* output_intersection) const
{
	if (!clipped)
	{
		if (output_intersection != nullptr)
		{
			*output_intersection = WzRect{offset.x + rect.x(), offset.y + rect.y(), rect.width(), rect.height()};
		}
		return true;
	}
	WzRect comparisonRect {offset.x + rect.x(), offset.y + rect.y(), rect.width(), rect.height()};
	if (clipRect.intersects(comparisonRect))
	{
		if (output_intersection != nullptr)
		{
			*output_intersection = clipRect.intersectionWith(comparisonRect);
		}
		return true;
	}
	return false;
}

WidgetGraphicsContext WidgetGraphicsContext::translatedBy(int32_t x, int32_t y) const
{
	WidgetGraphicsContext newContext(*this);
	newContext.offset.x += x;
	newContext.offset.y += y;
	return newContext;
}

WidgetGraphicsContext WidgetGraphicsContext::clippedBy(WzRect const &newRect) const
{
	WidgetGraphicsContext newContext(*this);
	newContext.clipRect = {
		offset.x + newRect.x(),
		offset.y + newRect.y(),
		newRect.width(),
		newRect.height()
	};

	if (clipped) {
		newContext.clipRect = newContext.clipRect.intersectionWith(clipRect);
	}

	newContext.clipped = true;

	return newContext;
}

WidgetGraphicsContext WidgetGraphicsContext::setAllowChildDisplayRecursiveIfSelfClipped(bool val) const
{
	WidgetGraphicsContext newContext(*this);

	newContext.allowChildDisplayIfSelfClipped = val;
	return newContext;
}

WidgetGraphicsContext WidgetGraphicsContext::setDrawPartiallyClipped(bool val) const
{
	WidgetGraphicsContext newContext(*this);
	newContext.drawPartiallyClipped = val;
	return newContext;
}

std::weak_ptr<WIDGET> getMouseOverWidget()
{
	return psMouseOverWidget;
}

std::chrono::milliseconds widgGetClickHoldMS()
{
	return std::chrono::milliseconds(2000); // TODO: Make this configurable?
}

static std::function<std::chrono::milliseconds ()> touchLongPressDelay;
static std::function<bool (WIDGET &)> touchLongPressHandler;

bool widgTouchPressedLookWaits(bool pressMayBeTakenOver, const optional<std::chrono::steady_clock::time_point> &pressStart)
{
	static constexpr std::chrono::milliseconds TOUCH_PRESSED_LOOK_DELAY(100);
	return pressMayBeTakenOver && pressStart.has_value() && std::chrono::steady_clock::now() - *pressStart < TOUCH_PRESSED_LOOK_DELAY;
}

void widgSetTouchLongPress(std::function<std::chrono::milliseconds ()> delay, std::function<bool (WIDGET &)> handler)
{
	touchLongPressDelay = std::move(delay);
	touchLongPressHandler = std::move(handler);
}

WzTouchLongPress widgOfferTouchLongPress(WIDGET &widget, std::chrono::steady_clock::time_point since)
{
	if (!touchLongPressHandler || !touchLongPressDelay)
	{
		return WzTouchLongPress::Declined;
	}
	if (std::chrono::steady_clock::now() - since < touchLongPressDelay())
	{
		return WzTouchLongPress::NotYet;
	}
	if (!touchLongPressHandler(widget))
	{
		return WzTouchLongPress::Declined;
	}
	// The press is over: no list takes it over now
	auto &state = widgetKeyCurrentState[WKEY_PRIMARY];
	if (state.touchPressedWidget.lock().get() == &widget)
	{
		state.resetTouch();
	}
	return WzTouchLongPress::Taken;
}
