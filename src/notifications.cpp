/*
	This file is part of Warzone 2100.
	Copyright (C) 2020  Warzone 2100 Project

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
/**
 * @file init.c
 *
 * Game initialisation routines.
 *
 */

#include <nlohmann/json.hpp> // Must come before WZ includes
using json = nlohmann::json;

#include "lib/framework/frame.h"
#include "notifications.h"
#include "lib/gamelib/gtime.h"
#include "lib/widget/form.h"
#include "lib/widget/button.h"
#include "lib/widget/label.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/ivis_opengl/pietypes.h"
#include "init.h"
#include "frend.h"
#include <algorithm>
#include <limits>

// MARK: - Notification Ignore List

#include <typeinfo>
#include <physfs.h>
#include "lib/framework/file.h"
#include <sstream>
#include <string_view>

class WZ_Notification_Preferences
{
public:
	WZ_Notification_Preferences(const std::string &fileName);

	void incrementNotificationRuns(const std::string& uniqueNotificationIdentifier);
	uint32_t getNotificationRuns(const std::string& uniqueNotificationIdentifier) const;

	void doNotShowNotificationAgain(const std::string& uniqueNotificationIdentifier);
	bool getDoNotShowNotificationValue(const std::string& uniqueNotificationIdentifier) const;
	bool canShowNotification(const WZ_Notification& notification) const;

	void clearAllNotificationPreferences();
	bool removeNotificationPreferencesIf(const std::function<bool (const std::string& uniqueNotificationIdentifier)>& matchIdentifierFunc);

	bool savePreferences();

private:
	void storeValueForNotification(const std::string& uniqueNotificationIdentifier, const std::string& key, const json& value);
	json getJSONValueForNotification(const std::string& uniqueNotificationIdentifier, const std::string& key, const json& defaultValue = json()) const;

	template<typename T>
	T getValueForNotification(const std::string& uniqueNotificationIdentifier, const std::string& key, T defaultValue) const
	{
		T result = defaultValue;
		try {
			result = getJSONValueForNotification(uniqueNotificationIdentifier, key, json(defaultValue)).get<T>();
		}
		catch (const std::exception &e) {
			debug(LOG_WARNING, "Failed to convert json_variant to %s because of error: %s", typeid(T).name(), e.what());
			result = defaultValue;
		}
		catch (...) {
			debug(LOG_FATAL, "Unexpected exception encountered: json_variant::toType<%s>", typeid(T).name());
		}
		return result;
	}

private:
	json mRoot;
	std::string mFilename;
};

WZ_Notification_Preferences::WZ_Notification_Preferences(const std::string &fileName)
: mFilename(fileName)
{
	if (PHYSFS_exists(fileName.c_str()))
	{
		UDWORD size;
		char *data;
		if (loadFile(fileName.c_str(), &data, &size))
		{
			try {
				mRoot = json::parse(data, data + size);
			}
			catch (const std::exception &e) {
				ASSERT(false, "JSON document from %s is invalid: %s", fileName.c_str(), e.what());
			}
			catch (...) {
				debug(LOG_ERROR, "Unexpected exception parsing JSON %s", fileName.c_str());
			}
			ASSERT(!mRoot.is_null(), "JSON document from %s is null", fileName.c_str());
			ASSERT(mRoot.is_object(), "JSON document from %s is not an object. Read: \n%s", fileName.c_str(), data);
			if (!mRoot.is_object())
			{
				// treat as if no preferences exist yet
				mRoot = json::object();
			}
			free(data);
		}
		else
		{
			debug(LOG_ERROR, "Could not open \"%s\"", fileName.c_str());
			// treat as if no preferences exist yet
			mRoot = json::object();
		}
	}
	else
	{
		// no preferences exist yet
		mRoot = json::object();
	}

	// always ensure there's a "notifications" dictionary in the root object
	auto notificationsObject = mRoot.find("notifications");
	if (notificationsObject == mRoot.end() || !notificationsObject->is_object())
	{
		// create a dictionary object
		mRoot["notifications"] = json::object();
	}
}

void WZ_Notification_Preferences::storeValueForNotification(const std::string& uniqueNotificationIdentifier, const std::string& key, const json& value)
{
	json& notificationsObj = mRoot["notifications"];
	auto notificationData = notificationsObj.find(uniqueNotificationIdentifier);
	if (notificationData == notificationsObj.end() || !notificationData->is_object())
	{
		notificationsObj[uniqueNotificationIdentifier] = json::object();
		notificationData = notificationsObj.find(uniqueNotificationIdentifier);
	}
	(*notificationData)[key] = value;
}

json WZ_Notification_Preferences::getJSONValueForNotification(const std::string& uniqueNotificationIdentifier, const std::string& key, const json& defaultValue /*= json()*/) const
{
	try {
		return mRoot.at("notifications").at(uniqueNotificationIdentifier).at(key);
	}
	catch (json::out_of_range&)
	{
		// some part of the path doesn't exist yet - return the default value
		return defaultValue;
	}
}

void WZ_Notification_Preferences::incrementNotificationRuns(const std::string& uniqueNotificationIdentifier)
{
	uint32_t seenCount = getNotificationRuns(uniqueNotificationIdentifier);
	storeValueForNotification(uniqueNotificationIdentifier, "seen", ++seenCount);
}

uint32_t WZ_Notification_Preferences::getNotificationRuns(const std::string& uniqueNotificationIdentifier) const
{
	return getValueForNotification(uniqueNotificationIdentifier, "seen", 0);
}

void WZ_Notification_Preferences::doNotShowNotificationAgain(const std::string& uniqueNotificationIdentifier)
{
	storeValueForNotification(uniqueNotificationIdentifier, "skip", true);
}

bool WZ_Notification_Preferences::getDoNotShowNotificationValue(const std::string& uniqueNotificationIdentifier) const
{
	return getValueForNotification(uniqueNotificationIdentifier, "skip", false);
}

void WZ_Notification_Preferences::clearAllNotificationPreferences()
{
	mRoot["notifications"] = json::object();
}

bool WZ_Notification_Preferences::removeNotificationPreferencesIf(const std::function<bool (const std::string& uniqueNotificationIdentifier)>& matchIdentifierFunc)
{
	ASSERT_OR_RETURN(false, mRoot.contains("notifications"), "root missing notifications object");
	json notificationsObjCopy = mRoot.at("notifications");
	std::vector<std::string> identifiersToRemove;
	for (auto it : notificationsObjCopy.items())
	{
		const auto& uniqueNotificationIdentifier = it.key();
		if (matchIdentifierFunc(uniqueNotificationIdentifier))
		{
			identifiersToRemove.push_back(uniqueNotificationIdentifier);
		}
	}
	if (identifiersToRemove.empty())
	{
		return false;
	}
	for (const auto& uniqueNotificationIdentifier : identifiersToRemove)
	{
		notificationsObjCopy.erase(uniqueNotificationIdentifier);
	}
	mRoot["notifications"] = notificationsObjCopy;
	return true;
}

bool WZ_Notification_Preferences::savePreferences()
{
	std::string jsonString;
	try {
		jsonString = mRoot.dump(4);
	}
	catch (const std::exception &e) {
		ASSERT(false, "Failed to save JSON to %s with error: %s", mFilename.c_str(), e.what());
		return false;
	}
	saveFile(mFilename.c_str(), jsonString.c_str(), jsonString.size());
	return true;
}

bool WZ_Notification_Preferences::canShowNotification(const WZ_Notification& notification) const
{
	if (notification.displayOptions.uniqueNotificationIdentifier().empty())
	{
		return true;
	}

	bool suppressNotification = false;
	if (notification.displayOptions.isOneTimeNotification())
	{
		suppressNotification = (getNotificationRuns(notification.displayOptions.uniqueNotificationIdentifier()) > 0);
	}
	else
	{
		suppressNotification = getDoNotShowNotificationValue(notification.displayOptions.uniqueNotificationIdentifier());
	}

	return !suppressNotification;
}

static WZ_Notification_Preferences* notificationPrefs = nullptr;

// MARK: - In-Game Notification System Types

class WZ_Notification_Status
{
public:
	WZ_Notification_Status(uint32_t queuedTime)
	: queuedTime(queuedTime)
	{ }
	enum NotificationState
	{
		waiting,
		opening,
		shown,
		closing,
		closed
	};
	NotificationState state = NotificationState::waiting;
	uint32_t stateStartTime = 0;
	uint32_t queuedTime = 0;
	float animationSpeed = 1.0f;
public:
	// normal speed is 1.0
	void setAnimationSpeed(float newSpeed)
	{
		animationSpeed = newSpeed;
	}
};

class WZ_Queued_Notification
{
public:
	WZ_Queued_Notification(const WZ_Notification& notification, const WZ_Notification_Status& status, const WZ_Notification_Trigger& trigger)
	: notification(notification)
	, status(status)
	, trigger(trigger)
	{ }

public:
	void setState(WZ_Notification_Status::NotificationState newState);
	bool wasProgrammaticallyDismissed() const { return dismissalCause == WZ_Notification_Dismissal_Reason::ACTION_BUTTON_CLICK || dismissalCause == WZ_Notification_Dismissal_Reason::PROGRAMMATIC; }
	WZ_Notification_Dismissal_Reason dismissReason() const { return dismissalCause; }

protected:
	void setWasProgrammaticallyDismissed() { dismissalCause = WZ_Notification_Dismissal_Reason::PROGRAMMATIC; }
	void setWasDismissedByActionButton() { dismissalCause = WZ_Notification_Dismissal_Reason::ACTION_BUTTON_CLICK; }

public:
	WZ_Notification notification;
	WZ_Notification_Status status;
	WZ_Notification_Trigger trigger;
private:
	bool bWasInitiallyShown = false;
	bool bWasFullyShown = false;
	WZ_Notification_Dismissal_Reason dismissalCause = WZ_Notification_Dismissal_Reason::USER_DISMISSED;
	friend class W_NOTIFICATION;
};

void WZ_Queued_Notification::setState(WZ_Notification_Status::NotificationState newState)
{
	status.state = newState;
	status.stateStartTime = realTime;

	if (newState == WZ_Notification_Status::NotificationState::closed)
	{
		if (notification.isIgnorable() && !bWasFullyShown && (dismissalCause != WZ_Notification_Dismissal_Reason::PROGRAMMATIC))
		{
			notificationPrefs->incrementNotificationRuns(notification.displayOptions.uniqueNotificationIdentifier());
		}
		bWasFullyShown = true;
	}
	else if (newState == WZ_Notification_Status::NotificationState::shown)
	{
		if (!bWasInitiallyShown)
		{
			bWasInitiallyShown = true;
			if (notification.onDisplay)
			{
				notification.onDisplay(notification);
			}
		}
	}
}

// MARK: - In-Game Notification Widgets

// Forward-declarations
void notificationsDidStartDragOnNotification(const Vector2i& dragStartPos);
void notificationDidStopDragOnNotification();
void finishedProcessingNotificationRequest(WZ_Queued_Notification* request, bool doNotShowAgain);
void removeInGameNotificationForm(WZ_Queued_Notification* request);

#include "lib/framework/input.h"

#define WZ_NOTIFICATION_WIDTH 500
#define WZ_NOTIFICATION_PADDING	15
#define WZ_NOTIFICATION_IMAGE_SIZE	36
#define WZ_NOTIFICATION_CONTENTS_LINE_SPACING	0
#define WZ_NOTIFICATION_CONTENTS_TOP_PADDING	5
#define WZ_NOTIFICATION_BUTTON_HEIGHT 20
#define WZ_NOTIFICATION_MODAL_BUTTON_HEIGHT 25
#define WZ_NOTIFICATION_BETWEEN_BUTTON_PADDING	10
#define WZ_NOTIFICATION_OPEN_DURATION (GAME_TICKS_PER_SEC*1) // Time duration for notification open animation, in game ticks
#define WZ_NOTIFICATION_CLOSE_DURATION (WZ_NOTIFICATION_OPEN_DURATION / 2)
#define WZ_NOTIFICATION_TOP_PADDING 5
#define WZ_NOTIFICATION_TOP_MODAL_PADDING 20

#define WZ_NOTIFY_DONOTSHOWAGAINCB_ID 5

#include "hci.h"
#include "intfac.h"
#include "intdisplay.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/checkbox.h"
#include "titleui/menu/menulayout.h"
#include "titleui/menu/menuskin.h"
#include "titleui/menu/menuwidgets.h"
#include "wrappers.h"

/// The notification's "Do not show again" box in the menu skin: a small well, with a check when it's on, and its label
class NotificationCheckBox : public MenuControl
{
public:
	static std::shared_ptr<NotificationCheckBox> make(const WzString &labelText)
	{
		auto box = std::make_shared<NotificationCheckBox>();
		box->label.setText(labelText);
		return box;
	}
	bool isChecked() const { return checked; }
	void setChecked(bool value) { checked = value; }
	void activate() override
	{
		if (disabled)
		{
			return;
		}
		checked = !checked;
		MenuControl::activate();
	}
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		return boxSize(skin) + skin.metrics().gap * 3 / 4 + label.naturalWidth(skin);
	}
	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return std::max(skin.metrics().minTouchHeight, label.lineSize(skin));
	}
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const int size = boxSize(skin);
		const WzRect boxRect(rect.x(), rect.y() + (rect.height() - size) / 2, size, size);
		skin.drawField(boxRect, menuState());
		if (checked)
		{
			const int inset = std::max(1, size / 8);
			skin.drawIcon(MenuIcon::Check, WzRect(boxRect.x() + inset, boxRect.y() + inset, size - 2 * inset, size - 2 * inset), skin.colors().accentText);
		}
		const int textX = boxRect.right() + skin.metrics().gap * 3 / 4;
		label.drawLeft(skin, WzRect(textX, rect.y(), std::max(0, rect.right() - textX), rect.height()), hover ? skin.colors().text2 : skin.colors().label);
		drawFocus(rect);
	}

private:
	static int boxSize(const MenuSkin &skin)
	{
		return std::max(12, static_cast<int>(std::lround(16.f * skin.metrics().scale)));
	}
	MenuText label{MenuFont::Small};
	bool checked = false;
};

static W_FORMINIT MakeNotificationFormInit()
{
	W_FORMINIT sFormInit;
	sFormInit.formID = 0;
	sFormInit.id = 0;
	sFormInit.x = 0; // always base of 0
	sFormInit.y = 0; // always base of 0
	sFormInit.width = WZ_NOTIFICATION_WIDTH; // fixed width
	sFormInit.height = 100; // starting height - real height is calculated later based on layout of contents
	return sFormInit;
}

class W_NOTIFICATION : public W_FORM
{
protected:
	W_NOTIFICATION(WZ_Queued_Notification* request, W_FORMINIT init = MakeNotificationFormInit());
public:
	~W_NOTIFICATION();
	static std::shared_ptr<W_NOTIFICATION> make(WZ_Queued_Notification* request, W_FORMINIT init = MakeNotificationFormInit());
	void run(W_CONTEXT *psContext) override;
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void display(int xOffset, int yOffset) override;
	void screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight) override;
	bool capturesMouseDrag(WIDGET_KEY) override;
	void mouseDragged(WIDGET_KEY, W_CONTEXT *start, W_CONTEXT *current) override;
public:
	Vector2i getDragOffset() const { return dragOffset; }
	bool isActivelyBeingDragged() const { return isInDragMode; }
	uint32_t getLastDragStartTime() const { return dragStartedTime; }
	uint32_t getLastDragEndTime() const { return dragEndedTime; }
	uint32_t getLastDragDuration() const { return dragEndedTime - dragStartedTime; }
	const std::string& notificationTag() const { return request->notification.tag; }
public:
	// to be called from the larger In-Game Notifications System
	bool dismissNotification(float animationSpeed = 1.0f);
	void deleteThisNotificationWidget();
private:
	bool calculateNotificationWidgetPos();
	gfx_api::texture* loadImage(const WZ_Notification_Image& image);
	void internalDismissNotification(float animationSpeed = 1.0f);
	/// Builds its parts in the menu skin (the card, or for a modal one the dialog): the skins other than Classic.
	/// Called again when the screen size changes (with it, the menus' sizes).
	void buildInMenuSkin(bool canOfferDoNotShowAgain);
	void displayInMenuSkin(int xOffset, int yOffset);
	/// Where it rests: its top, once open
	int restingY() const;
	bool doNotShowAgainChecked() const;
public:
	std::shared_ptr<WzCheckboxButton> pOnDoNotShowAgainCheckbox = nullptr;
private:
	// (in the menu skin)
	bool inMenuSkin = false;
	int imageTileSize = 0;
	int imageTileY = 0;
	MenuText eyebrow{MenuFont::Eyebrow};
	std::shared_ptr<NotificationCheckBox> menuDoNotShowAgain;
	bool offersDoNotShowAgain = false;
	MenuText waitingCount{MenuFont::Badge};
	size_t waitingShown = 0;
private:
	WZ_Queued_Notification* request;
	bool isModal = false;
	bool isInDragMode = false;
	Vector2i dragOffset = {0, 0};
	Vector2i dragOffsetEnded = {0, 0};
	uint32_t dragStartedTime = 0;
	uint32_t dragEndedTime = 0;
	gfx_api::texture* pImageTexture = nullptr;
	std::weak_ptr<W_FORM> psModalParent;
};

struct DisplayNotificationButtonCache
{
	WzText wzText;
};

// MARK: - In-game Notification Display

static std::list<std::unique_ptr<WZ_Queued_Notification>> notificationQueue;
static std::shared_ptr<W_SCREEN> psNotificationOverlayScreen = nullptr;
static std::unique_ptr<WZ_Queued_Notification> currentNotification;
static std::shared_ptr<W_NOTIFICATION> currentInGameNotification = nullptr;
static uint32_t lastNotificationClosed = 0;
static Vector2i lastDragOnNotificationStartPos(-1,-1);

/// How many queued notifications wait to show (their time has come)
static size_t readyQueuedNotificationCount()
{
	if (!notificationPrefs)
	{
		return 0;
	}
	return static_cast<size_t>(std::count_if(notificationQueue.begin(), notificationQueue.end(), [](const std::unique_ptr<WZ_Queued_Notification> &request) {
		return notificationPrefs->canShowNotification(request->notification) && (realTime - request->status.queuedTime) >= request->trigger.timeInterval;
	}));
}

std::unique_ptr<WZ_Queued_Notification> popNextQueuedNotification()
{
	ASSERT(notificationPrefs, "Notification preferences not loaded!");
	auto it = notificationQueue.begin();
	while (it != notificationQueue.end())
	{
		auto & request = *it;

		if (!notificationPrefs->canShowNotification(request->notification))
		{
			// ignore this notification - remove from the list
			debug(LOG_GUI, "Ignoring notification: %s", request->notification.displayOptions.uniqueNotificationIdentifier().c_str());
			if (request->notification.onIgnored)
			{
				request->notification.onIgnored(request->notification);
			}
			it = notificationQueue.erase(it);
			continue;
		}

		uint32_t num = std::min<uint32_t>(realTime - request->status.queuedTime, request->trigger.timeInterval);
		if (num == request->trigger.timeInterval)
		{
			std::unique_ptr<WZ_Queued_Notification> retVal(std::move(request));
			it = notificationQueue.erase(it);
			return retVal;
		}

		++it;
	}
	return nullptr;
}

// MARK: - W_NOTIFICATION

// ////////////////////////////////////////////////////////////////////////////
// display a notification action button
void displayNotificationAction(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	SDWORD			fx, fy, fw;
	W_BUTTON		*psBut = (W_BUTTON *)psWidget;
	bool			hilight = false;
	bool			greyOut = /*psWidget->UserData ||*/ (psBut->getState() & WBUT_DISABLE); // if option is unavailable.
	bool			isActionButton = (psBut->UserData == 1);

	// Any widget using displayTextOption must have its pUserData initialized to a (DisplayTextOptionCache*)
	assert(psWidget->pUserData != nullptr);
	DisplayNotificationButtonCache& cache = *static_cast<DisplayNotificationButtonCache*>(psWidget->pUserData);

	cache.wzText.setText(psBut->pText, psBut->FontID);

	if (psBut->isHighlighted())					// if mouse is over text then hilight.
	{
		hilight = true;
	}

	PIELIGHT colour;

	if (greyOut)								// unavailable
	{
		colour = WZCOL_TEXT_DARK;
	}
	else										// available
	{
		if (hilight || isActionButton)			// hilight
		{
			colour = WZCOL_TEXT_BRIGHT;
		}
		else									// don't highlight
		{
			colour = WZCOL_TEXT_MEDIUM;
		}
	}

	if (isActionButton)
	{
		// "Action" buttons have a bordering box
		int x0 = psBut->x() + xOffset;
		int y0 = psBut->y() + yOffset;
		int x1 = x0 + psBut->width();
		int y1 = y0 + psBut->height();
		if (hilight)
		{
			PIELIGHT fillClr = pal_RGBA(255, 255, 255, 30);
			pie_UniTransBoxFill(x0, y0, x1, y1, fillClr);
		}
		iV_Box(x0, y0, x1, y1, colour);
	}

	fw = cache.wzText.width();
	fy = yOffset + psWidget->y() + (psWidget->height() - cache.wzText.lineSize()) / 2 - cache.wzText.aboveBase();

	if (psWidget->style & WBUT_TXTCENTRE)							//check for centering, calculate offset.
	{
		fx = xOffset + psWidget->x() + ((psWidget->width() - fw) / 2);
	}
	else
	{
		fx = xOffset + psWidget->x();
	}

	if (!greyOut)
	{
		cache.wzText.render(fx + 1, fy + 1, pal_RGBA(0, 0, 0, 80));
	}
	cache.wzText.render(fx, fy, colour);

	return;
}

bool W_NOTIFICATION::dismissNotification(float animationSpeed /*= 1.0f*/)
{
	switch (request->status.state)
	{
		case WZ_Notification_Status::NotificationState::closing:
		case WZ_Notification_Status::NotificationState::closed:
			// do nothing
			break;
		default:
			request->setWasProgrammaticallyDismissed();
			request->status.setAnimationSpeed(animationSpeed);
			request->setState(WZ_Notification_Status::NotificationState::closing);
			return true;
			break;
	}

	return false;
}

void W_NOTIFICATION::deleteThisNotificationWidget()
{
	if (auto psStrongModalParent = psModalParent.lock())
	{
		// if modal and has a modal parent, actually submit the *parent* for removal
		psStrongModalParent->deleteLater();
	}
	else
	{
		deleteLater();
	}
}

void W_NOTIFICATION::internalDismissNotification(float animationSpeed /*= 1.0f*/)
{
	// if notification is the one being displayed, animate it away by setting its state to closing
	switch (request->status.state)
	{
		case WZ_Notification_Status::NotificationState::waiting:
			// should not happen
			break;
////		case WZ_Notification_Status::NotificationState::opening:
//			request->setState(WZ_Notification_Status::NotificationState::shown);
//			break;
		case WZ_Notification_Status::NotificationState::shown:
			request->status.setAnimationSpeed(animationSpeed);
			request->setState(WZ_Notification_Status::NotificationState::closing);
			break;
		default:
			// do nothing
			break;
	}
}

W_NOTIFICATION::W_NOTIFICATION(WZ_Queued_Notification* request, W_FORMINIT init /*= MakeNotificationFormInit()*/)
: W_FORM(&init)
, request(request)
{
	if (request)
	{
		isModal = request->notification.isModal;
	}
}

std::shared_ptr<W_NOTIFICATION> W_NOTIFICATION::make(WZ_Queued_Notification* request, W_FORMINIT init /*= MakeNotificationFormInit()*/)
{
	ASSERT(request != nullptr, "Request is null");

	class make_shared_enabler : public W_NOTIFICATION {
	public:
		make_shared_enabler(WZ_Queued_Notification* request, W_FORMINIT init): W_NOTIFICATION(request, init) {}
	};
	auto psNewNotificationForm = std::make_shared<make_shared_enabler>(request, init);

	bool isModal = request->notification.isModal;
	std::shared_ptr<W_FORM> psRootFrm = psNotificationOverlayScreen->psForm;
	if (isModal)
	{
		auto modalRootFrm = W_FULLSCREENOVERLAY_CLICKFORM::make();
		psRootFrm->attach(modalRootFrm);
		psRootFrm = modalRootFrm;
		psNewNotificationForm->psModalParent = modalRootFrm;
	}

	psRootFrm->attach(psNewNotificationForm);

	// Load the image, if specified
	if (!request->notification.largeIcon.empty())
	{
		psNewNotificationForm->pImageTexture = psNewNotificationForm->loadImage(request->notification.largeIcon);
	}

	// Whether to offer "Do not show again"
	bool canOfferDoNotShowAgain = false;
	if (request->notification.isIgnorable() && !request->notification.displayOptions.isOneTimeNotification())
	{
		ASSERT(notificationPrefs, "Notification preferences not loaded!");
		auto numTimesShown = notificationPrefs->getNotificationRuns(request->notification.displayOptions.uniqueNotificationIdentifier());
		canOfferDoNotShowAgain = numTimesShown >= request->notification.displayOptions.numTimesSeenBeforeDoNotShowAgainOption();
	}

	// (headless, nobody sees it: the Classic one is the least work)
	if (currentMenuSkin().id() != MenuSkinId::Classic && !headlessGameMode())
	{
		if (auto modalRootFrm = std::dynamic_pointer_cast<W_FULLSCREENOVERLAY_CLICKFORM>(psNewNotificationForm->psModalParent.lock()))
		{
			// A modal one is a dialog over the menus' scrim, and Esc dismisses it
			modalRootFrm->backgroundColor = currentMenuSkin().colors().scrim;
			std::weak_ptr<W_NOTIFICATION> weakForm = psNewNotificationForm;
			modalRootFrm->onCancelPressed = [weakForm]() {
				if (auto form = weakForm.lock())
				{
					form->internalDismissNotification();
				}
			};
		}
		psNewNotificationForm->buildInMenuSkin(canOfferDoNotShowAgain);
		return psNewNotificationForm;
	}

	const int notificationWidth = psNewNotificationForm->width();

//		/* Add the close button */
//		W_BUTINIT sCloseButInit;
//		sCloseButInit.formID = 0;
//		sCloseButInit.id = 1;
//		sCloseButInit.pTip = _("Close");
//		sCloseButInit.pDisplay = intDisplayImageHilight;
//		sCloseButInit.UserData = PACKDWORD_TRI(0, IMAGE_CLOSEHILIGHT , IMAGE_CLOSE);
//		W_BUTTON* psCloseButton = new W_BUTTON(&sCloseButInit);
//		psCloseButton->addOnClickHandler([psNewNotificationForm](W_BUTTON& button) {
//			psNewNotificationForm->internalDismissNotification();
//		});
//		attach(psCloseButton);
//		psCloseButton->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
//			int parentWidth = psWidget->parent()->width();
//			psWidget->setGeometry(parentWidth - CLOSE_WIDTH, 0, CLOSE_WIDTH, CLOSE_HEIGHT);
//		}));

	// Calculate dimensions for text area
	const int imageSize = (psNewNotificationForm->pImageTexture) ? WZ_NOTIFICATION_IMAGE_SIZE : 0;
	int maxTextWidth = notificationWidth - (WZ_NOTIFICATION_PADDING * 2) - imageSize - ((imageSize > 0) ? WZ_NOTIFICATION_PADDING : 0);
	int maxTitleWidth = maxTextWidth;
	int maxContentsWidth = maxTextWidth;
	if (isModal)
	{
		maxContentsWidth = notificationWidth - (WZ_NOTIFICATION_PADDING * 2);
	}

	// Add title
	auto label_title = std::make_shared<W_LABEL>();
	psNewNotificationForm->attach(label_title);
	int titleStartXPos = WZ_NOTIFICATION_PADDING;
	int titleStartYPos = WZ_NOTIFICATION_PADDING;
	if (isModal)
	{
		titleStartXPos = WZ_NOTIFICATION_PADDING + imageSize + ((imageSize > 0) ? WZ_NOTIFICATION_PADDING : 0);
	}
	label_title->setGeometry(titleStartXPos, titleStartYPos, maxTitleWidth, 12);
	label_title->setFontColour(WZCOL_TEXT_BRIGHT);
	int heightOfTitleLabel = label_title->setFormattedString(WzString::fromUtf8(request->notification.contentTitle), maxTitleWidth, (isModal) ? font_medium_bold : font_regular_bold, WZ_NOTIFICATION_CONTENTS_LINE_SPACING);
	if (isModal && (heightOfTitleLabel < imageSize))
	{
		// vertically center title text in available space
		titleStartYPos += ((imageSize - heightOfTitleLabel) / 2);
	}
	label_title->setGeometry(titleStartXPos, titleStartYPos, maxTitleWidth, heightOfTitleLabel);
	label_title->setTextAlignment(WLAB_ALIGNTOPLEFT);
	label_title->setTransparentToMouse(true);
	int titleBottom = label_title->y() + label_title->height();
	if (isModal)
	{
		titleBottom = label_title->y() + std::max<int>(label_title->height(), imageSize);
	}

	// Add contents
	auto label_contents = std::make_shared<W_LABEL>();
	psNewNotificationForm->attach(label_contents);
//	debug(LOG_GUI, "label_title.height=%d", label_title->height());
	int contentsStartYPos = titleBottom + WZ_NOTIFICATION_CONTENTS_TOP_PADDING;
	if (isModal)
	{
		contentsStartYPos = titleBottom + ((imageSize > 0) ? WZ_NOTIFICATION_PADDING : (WZ_NOTIFICATION_CONTENTS_TOP_PADDING + 3));
	}
	label_contents->setGeometry(WZ_NOTIFICATION_PADDING, contentsStartYPos, maxContentsWidth, 12);
	label_contents->setFontColour(WZCOL_TEXT_BRIGHT);
	int heightOfContentsLabel = label_contents->setFormattedString(WzString::fromUtf8(request->notification.contentText), maxContentsWidth, font_regular, WZ_NOTIFICATION_CONTENTS_LINE_SPACING);
	label_contents->setGeometry(label_contents->x(), label_contents->y(), maxContentsWidth, heightOfContentsLabel);
	label_contents->setTextAlignment(WLAB_ALIGNTOPLEFT);
	label_contents->setTransparentToMouse(true);

	// Add action buttons
	std::string dismissLabel = _("Dismiss");
	std::string actionLabel = request->notification.action.title;

	std::shared_ptr<W_BUTTON> psActionButton = nullptr;
	std::shared_ptr<W_BUTTON> psDismissButton = nullptr;

	// Position the buttons below the text contents area
	int buttonsTop = label_contents->y() + label_contents->height() + WZ_NOTIFICATION_PADDING;
	if (isModal)
	{
		buttonsTop += (WZ_NOTIFICATION_PADDING / 2);
	}

	W_BUTINIT sButInit;
	sButInit.formID = 0;
	sButInit.height = (isModal) ? WZ_NOTIFICATION_MODAL_BUTTON_HEIGHT : WZ_NOTIFICATION_BUTTON_HEIGHT;
	sButInit.y = buttonsTop;
	sButInit.style |= WBUT_TXTCENTRE;
	sButInit.UserData = 0; // store whether "Action" button or not
	sButInit.initPUserDataFunc = []() -> void * { return new DisplayNotificationButtonCache(); };
	sButInit.onDelete = [](WIDGET *psWidget) {
		assert(psWidget->pUserData != nullptr);
		delete static_cast<DisplayNotificationButtonCache *>(psWidget->pUserData);
		psWidget->pUserData = nullptr;
	};
	sButInit.pDisplay = displayNotificationAction;

	if (!actionLabel.empty())
	{
		// Display both an "Action" button and a "Dismiss" button

		// 1.) "Action" button
		sButInit.id = 2;
		sButInit.width = iV_GetTextWidth(actionLabel.c_str(), font_regular_bold) + 18;
		sButInit.x = (short)(psNewNotificationForm->width() - WZ_NOTIFICATION_PADDING - sButInit.width);
		sButInit.UserData = 1; // store "Action" state
		sButInit.FontID = font_regular_bold;
		sButInit.pText = actionLabel.c_str();
		psActionButton = std::make_shared<W_BUTTON>(&sButInit);
		psNewNotificationForm->attach(psActionButton);
		psActionButton->addOnClickHandler([](W_BUTTON& button) {
			auto psNewNotificationForm = std::dynamic_pointer_cast<W_NOTIFICATION>(button.parent());
			ASSERT_OR_RETURN(, psNewNotificationForm != nullptr, "null parent");
			if (psNewNotificationForm->request->notification.action.onAction)
			{
				psNewNotificationForm->request->notification.action.onAction(psNewNotificationForm->request->notification);
			}
			else
			{
				debug(LOG_ERROR, "Action defined (\"%s\"), but no action handler!", psNewNotificationForm->request->notification.action.title.c_str());
			}
			psNewNotificationForm->request->setWasDismissedByActionButton();
			psNewNotificationForm->internalDismissNotification();
		});
	}

	if (psActionButton != nullptr || request->notification.duration == 0)
	{
		static constexpr std::u8string_view DISMISS_LABEL_PREFIX = u8"▴ ";
		// 2.) "Dismiss" button
		dismissLabel = std::string(DISMISS_LABEL_PREFIX.begin(), DISMISS_LABEL_PREFIX.end()) + dismissLabel;
		sButInit.id = 3;
		sButInit.FontID = font_regular;
		sButInit.width = iV_GetTextWidth(dismissLabel.c_str(), font_regular) + 18;
		sButInit.x = (short)(((psActionButton) ? (psActionButton->x()) - WZ_NOTIFICATION_BETWEEN_BUTTON_PADDING : psNewNotificationForm->width() - WZ_NOTIFICATION_PADDING) - sButInit.width);
		sButInit.pText = dismissLabel.c_str();
		sButInit.UserData = 0; // store regular state
		psDismissButton = std::make_shared<W_BUTTON>(&sButInit);
		psDismissButton->addOnClickHandler([](W_BUTTON& button) {
			auto psNewNotificationForm = std::dynamic_pointer_cast<W_NOTIFICATION>(button.parent());
			ASSERT_OR_RETURN(, psNewNotificationForm != nullptr, "null parent");
			psNewNotificationForm->internalDismissNotification();
		});
		psNewNotificationForm->attach(psDismissButton);
	}

	if (canOfferDoNotShowAgain)
	{
		// Display "do not show again" button with checkbox
		auto pDoNotShowAgainButton = std::make_shared<WzCheckboxButton>();
		psNewNotificationForm->attach(pDoNotShowAgainButton);
		pDoNotShowAgainButton->id = WZ_NOTIFY_DONOTSHOWAGAINCB_ID;
		pDoNotShowAgainButton->pText = _("Do not show again");
		pDoNotShowAgainButton->FontID = font_small;
		Vector2i minimumDimensions = pDoNotShowAgainButton->calculateDesiredDimensions();
		pDoNotShowAgainButton->setGeometry(WZ_NOTIFICATION_PADDING, buttonsTop, minimumDimensions.x, std::max(minimumDimensions.y, (isModal) ? WZ_NOTIFICATION_MODAL_BUTTON_HEIGHT : WZ_NOTIFICATION_BUTTON_HEIGHT));
		psNewNotificationForm->pOnDoNotShowAgainCheckbox = pDoNotShowAgainButton;
	}

	// calculate the required height for the notification
	int bottom_labelContents = label_contents->y() + label_contents->height();
	uint16_t calculatedHeight = bottom_labelContents + WZ_NOTIFICATION_PADDING;
	if (psActionButton || psDismissButton)
	{
		int maxButtonBottom = std::max<int>((psActionButton) ? (psActionButton->y() + psActionButton->height()) : 0, (psDismissButton) ? (psDismissButton->y() + psDismissButton->height()) : 0);
		calculatedHeight = std::max<int>(calculatedHeight, maxButtonBottom + WZ_NOTIFICATION_PADDING);
	}
	// Also factor in the image, if one is present
	if (imageSize > 0)
	{
		calculatedHeight = std::max<int>(calculatedHeight, imageSize + (WZ_NOTIFICATION_PADDING * 2));
	}
	psNewNotificationForm->setGeometry(psNewNotificationForm->x(), psNewNotificationForm->y(), psNewNotificationForm->width(), calculatedHeight);

	return psNewNotificationForm;
}

namespace
{

int menuScaled(const MenuMetrics &m, int value)
{
	return static_cast<int>(std::lround(static_cast<float>(value) * m.scale));
}

// (the card's padding, and its parts' sizes, in UI pixels before the skin's scale)
constexpr int MENU_NOTIFICATION_WIDTH = 480;
constexpr int MENU_NOTIFICATION_PAD_Y = 16;
constexpr int MENU_NOTIFICATION_TILE = 38;
constexpr int MENU_NOTIFICATION_TILE_GAP = 14;
constexpr int MENU_NOTIFICATION_TOP = 12;
constexpr int MENU_NOTIFICATION_TIME_LINE = 2;

// (a modal one's)
constexpr int MENU_NOTIFICATION_MODAL_PAD_TOP = 22;
constexpr int MENU_NOTIFICATION_MODAL_PAD_X = 24;
constexpr int MENU_NOTIFICATION_MODAL_PAD_BOTTOM = 18;
constexpr int MENU_NOTIFICATION_MODAL_GAP = 12; ///< between the eyebrow, the title and the text
constexpr int MENU_NOTIFICATION_MODAL_FOOT_GAP = 20; ///< above the buttons
constexpr int MENU_NOTIFICATION_MODAL_BUTTON = 36;

int menuNotificationPadTop(const MenuMetrics &m, bool modal)
{
	return menuScaled(m, modal ? MENU_NOTIFICATION_MODAL_PAD_TOP : MENU_NOTIFICATION_PAD_Y);
}

int menuNotificationPadX(const MenuMetrics &m, bool modal)
{
	return modal ? menuScaled(m, MENU_NOTIFICATION_MODAL_PAD_X) : m.panelPadX;
}

}

void W_NOTIFICATION::buildInMenuSkin(bool canOfferDoNotShowAgain)
{
	const bool doNotShowAgain = doNotShowAgainChecked();
	removeAllChildren();
	menuDoNotShowAgain.reset();
	inMenuSkin = true;
	offersDoNotShowAgain = canOfferDoNotShowAgain;
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	// (as the menus' dialogs: a little wider in the compact size)
	const int w = std::max(1, std::min(layout.area().width(), menuScaled(m, MENU_NOTIFICATION_WIDTH) + (skin.size() == MenuSize::Compact ? 80 : 0)));
	const int padX = menuNotificationPadX(m, isModal);
	const int padTop = menuNotificationPadTop(m, isModal);
	const int padBottom = menuScaled(m, isModal ? MENU_NOTIFICATION_MODAL_PAD_BOTTOM : MENU_NOTIFICATION_PAD_Y);
	imageTileSize = pImageTexture ? menuScaled(m, MENU_NOTIFICATION_TILE) : 0;
	const int tileGap = (imageTileSize > 0) ? menuScaled(m, MENU_NOTIFICATION_TILE_GAP) : 0;

	// The count of the ones waiting goes at the top right of a card: its text keeps clear of the widest count
	int countRoom = 0;
	if (!isModal)
	{
		MenuText widest(MenuFont::Badge);
		widest.setText(WzString::fromUtf8(astringf(ngettext("%u more", "%u more", 99), 99u)));
		countRoom = MenuBadge::sizeFor(widest, skin).width() + m.gap;
	}

	auto title = MenuParagraph::make(WzString::fromUtf8(request->notification.contentTitle), isModal ? MenuFont::Title : MenuFont::BodyBold, false);
	auto body = MenuParagraph::make(WzString::fromUtf8(request->notification.contentText), MenuFont::Body, true);
	body->setRunningText(true);
	attach(title);
	attach(body);
	title->setTransparentToMouse(true);
	body->setTransparentToMouse(true);
	int contentBottom = 0;
	if (isModal)
	{
		// The eyebrow, the image and the title on a line, then the text across the dialog
		eyebrow.setText(WzString::fromUtf8(_("Notification")).toUpper());
		const int gap = menuScaled(m, MENU_NOTIFICATION_MODAL_GAP);
		const int headY = padTop + eyebrow.lineSize(skin) + gap;
		imageTileY = headY;
		const int titleX = padX + imageTileSize + tileGap;
		const int titleW = std::max(1, w - titleX - padX);
		title->setGeometry(titleX, headY, titleW, 1);
		const int titleH = title->idealHeight();
		const int headH = std::max(titleH, imageTileSize);
		title->setGeometry(titleX, headY + (headH - titleH) / 2, titleW, titleH);
		const int bodyY = headY + headH + gap;
		body->setGeometry(padX, bodyY, std::max(1, w - 2 * padX), 1);
		body->setGeometry(padX, bodyY, body->width(), body->idealHeight());
		contentBottom = body->y() + body->height();
	}
	else
	{
		// The image, then the title over the text
		const int textX = padX + imageTileSize + tileGap;
		const int textW = std::max(1, w - textX - padX - countRoom);
		title->setGeometry(textX, padTop, textW, 1);
		title->setGeometry(textX, padTop, textW, title->idealHeight());
		const int bodyY = title->y() + title->height() + menuScaled(m, 4);
		body->setGeometry(textX, bodyY, textW, 1);
		body->setGeometry(textX, bodyY, textW, body->idealHeight());
		contentBottom = std::max(body->y() + body->height(), padTop + imageTileSize);
		imageTileY = padTop;
	}

	// The buttons at the right of the foot, and "Do not show again" at its left
	std::weak_ptr<W_NOTIFICATION> weakSelf = std::static_pointer_cast<W_NOTIFICATION>(shared_from_this());
	std::vector<std::shared_ptr<MenuButton>> buttons; // (right to left)
	if (!request->notification.action.title.empty())
	{
		auto actionButton = MenuButton::make(WzString::fromUtf8(request->notification.action.title), MenuButtonKind::Primary);
		actionButton->setOnClick([weakSelf](MenuControl &) {
			auto self = weakSelf.lock();
			if (!self || !self->request)
			{
				return;
			}
			if (self->request->notification.action.onAction)
			{
				self->request->notification.action.onAction(self->request->notification);
			}
			else
			{
				debug(LOG_ERROR, "Action defined (\"%s\"), but no action handler!", self->request->notification.action.title.c_str());
			}
			self->request->setWasDismissedByActionButton();
			self->internalDismissNotification();
		});
		buttons.push_back(actionButton);
	}
	if (!buttons.empty() || request->notification.duration == 0)
	{
		auto dismissButton = MenuButton::make(WzString::fromUtf8(_("Dismiss")), MenuButtonKind::Secondary);
		dismissButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->internalDismissNotification();
			}
		});
		buttons.push_back(dismissButton);
	}
	if (canOfferDoNotShowAgain)
	{
		menuDoNotShowAgain = NotificationCheckBox::make(WzString::fromUtf8(_("Do not show again")));
		menuDoNotShowAgain->setChecked(doNotShowAgain);
		attach(menuDoNotShowAgain);
	}

	int bottom = contentBottom;
	const int innerW = std::max(1, w - 2 * padX);
	const int buttonH = std::max(m.minTouchHeight, menuScaled(m, isModal ? MENU_NOTIFICATION_MODAL_BUTTON : 32));
	if (!buttons.empty() || menuDoNotShowAgain)
	{
		int buttonsW = 0;
		std::vector<int> widths;
		for (const auto &button : buttons)
		{
			widths.push_back(std::min(button->idealWidth(), innerW));
			buttonsW += widths.back() + (buttonsW > 0 ? m.gap : 0);
		}
		int footY = bottom + menuScaled(m, isModal ? MENU_NOTIFICATION_MODAL_FOOT_GAP : 14);
		if (menuDoNotShowAgain)
		{
			const int checkW = std::min(menuDoNotShowAgain->idealWidth(), innerW);
			const int checkH = menuDoNotShowAgain->idealHeight();
			if (!buttons.empty() && checkW + m.gap + buttonsW > innerW)
			{
				// (no room beside the buttons: on a line of its own, over them)
				menuDoNotShowAgain->setGeometry(padX, footY, checkW, checkH);
				footY += checkH + m.gap / 2;
			}
			else
			{
				menuDoNotShowAgain->setGeometry(padX, footY + (std::max(buttonH, checkH) - checkH) / 2, checkW, checkH);
			}
			bottom = std::max(bottom, menuDoNotShowAgain->y() + menuDoNotShowAgain->height());
		}
		int right = w - padX;
		for (size_t i = 0; i < buttons.size(); ++i)
		{
			const int bw = std::min(widths[i], std::max(1, right - padX));
			attach(buttons[i]);
			buttons[i]->setGeometry(right - bw, footY, bw, buttonH);
			right -= bw + m.gap;
			bottom = std::max(bottom, footY + buttonH);
		}
	}
	// (the time line runs along the foot, under the padding)
	setGeometry(x(), y(), w, bottom + padBottom);
}

int W_NOTIFICATION::restingY() const
{
	const WzScreenInsets safe = wzGetSafeAreaInsets();
	if (!inMenuSkin)
	{
		return safe.top + (isModal ? WZ_NOTIFICATION_TOP_MODAL_PADDING : WZ_NOTIFICATION_TOP_PADDING);
	}
	if (isModal)
	{
		// (a dialog: in the middle of the safe area)
		return std::max(safe.top, MenuLayout::current().dialogY(height()));
	}
	return safe.top + menuScaled(currentMenuSkin().metrics(), MENU_NOTIFICATION_TOP);
}

bool W_NOTIFICATION::doNotShowAgainChecked() const
{
	if (menuDoNotShowAgain)
	{
		return menuDoNotShowAgain->isChecked();
	}
	return pOnDoNotShowAgainCheckbox && pOnDoNotShowAgainCheckbox->getIsChecked();
}

void W_NOTIFICATION::displayInMenuSkin(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(x() + xOffset, y() + yOffset, width(), height());
	if (isModal)
	{
		// A modal one lifts further off the scrim than a card off the screen: a larger, darker shadow under the card's
		UiBoxStyle shadow = skin.shape(MenuShapeKind::Card, static_cast<float>(rect.width()), static_cast<float>(rect.height()));
		shadow.fill = pal_RGBA(0, 0, 0, 160);
		shadow.edgeSoftness = 40.f * m.scale;
		const float spread = 10.f * m.scale;
		pie_DrawRoundedBox(static_cast<float>(rect.left()) - spread, static_cast<float>(rect.top()) + 8.f * m.scale, static_cast<float>(rect.right()) + spread, static_cast<float>(rect.bottom()) + 28.f * m.scale, shadow);
	}
	// (the card's frame and corners for a modal one too, with the panels' plain border)
	skin.drawDialogFrame(rect, MenuShapeKind::Card, false);

	const int padX = menuNotificationPadX(m, isModal);
	const int padTop = menuNotificationPadTop(m, isModal);
	if (isModal)
	{
		eyebrow.drawLeft(skin, WzRect(rect.x() + padX, rect.y() + padTop, rect.width() - 2 * padX, eyebrow.lineSize(skin)), skin.colors().accentText);
	}
	if (pImageTexture && imageTileSize > 0)
	{
		const WzRect tile(rect.x() + padX, rect.y() + imageTileY, imageTileSize, imageTileSize);
		skin.drawField(tile, MenuState());
		const int inset = std::max(2, imageTileSize / 8);
		const int imageSize = imageTileSize - 2 * inset;
		iV_DrawImageAnisotropic(*pImageTexture, Vector2i(tile.x() + inset, tile.y() + inset), Vector2f(0, 0), Vector2f(imageSize, imageSize), 0.f, WZCOL_WHITE);
	}

	if (!isModal && waitingShown > 0)
	{
		const WzSize size = MenuBadge::sizeFor(waitingCount, skin);
		MenuBadge::draw(waitingCount, MenuTone::Muted, WzRect(rect.right() - padX - size.width(), rect.y() + padTop, size.width(), size.height()), skin);
	}

	// The time left, for one that dismisses itself: a line along the foot that runs down
	const uint32_t duration = request ? request->notification.duration : 0;
	if (duration > 0)
	{
		float left = 1.f;
		switch (request->status.state)
		{
			case WZ_Notification_Status::NotificationState::shown:
				left = 1.f - std::min(1.f, static_cast<float>(realTime - request->status.stateStartTime) / static_cast<float>(duration));
				break;
			case WZ_Notification_Status::NotificationState::closing:
			case WZ_Notification_Status::NotificationState::closed:
				left = 0.f;
				break;
			default:
				break;
		}
		const float lineH = static_cast<float>(std::max(1, menuScaled(m, MENU_NOTIFICATION_TIME_LINE)));
		const float x0 = static_cast<float>(rect.x() + padX / 2);
		const float x1 = static_cast<float>(rect.right() - padX / 2);
		const float y1 = static_cast<float>(rect.bottom()) - m.borderWidth;
		pie_UniTransBoxFill(x0, y1 - lineH, x1, y1, skin.colors().divider);
		if (left > 0.f)
		{
			pie_UniTransBoxFill(x0, y1 - lineH, x0 + (x1 - x0) * left, y1, skin.colors().accent);
		}
	}
}

W_NOTIFICATION::~W_NOTIFICATION()
{
	if (pImageTexture)
	{
		delete pImageTexture;
		pImageTexture = nullptr;
	}
}

#include "lib/ivis_opengl/piestate.h"

gfx_api::texture* W_NOTIFICATION::loadImage(const WZ_Notification_Image& image)
{
	return image.loadImageToTexture();
}

gfx_api::texture* WZ_Notification_Image::loadImageToTexture() const
{
	const WZ_Notification_Image& image = *this;

	gfx_api::texture* pTexture = nullptr;
	if (!image.imagePath().empty())
	{
		pTexture = gfx_api::context::get().loadTextureFromFile(image.imagePath().c_str(), gfx_api::texture_type::user_interface);
	}
	else if (!image.memoryBuffer().empty())
	{
		iV_Image ivImage;
		auto result = iV_loadImage_PNG(image.memoryBuffer(), &ivImage);
		if (!result.noError())
		{
			debug(LOG_ERROR, "Failed to load image from memory buffer: %s", result.text.c_str());
			return nullptr;
		}
		pTexture = gfx_api::context::get().loadTextureFromUncompressedImage(std::move(ivImage), gfx_api::texture_type::user_interface, "mem::notify_image");
	}
	else
	{
		// empty or unhandled case
		return nullptr;
	}
	return pTexture;
}

#ifndef M_PI_2
# define M_PI_2		1.57079632679489661923132169163975144	/* pi/2 */
#endif

float EaseOutElastic(float p)
{
	return static_cast<float>(sin(-13 * M_PI_2 * (p + 1)) * pow(2, -10 * p) + 1);
}

float EaseOutQuint(float p)
{
	float f = (p - 1);
	return f * f * f * f * f + 1;
}

float EaseInCubic(float p)
{
	return p * p * p;
}

#define WZ_NOTIFICATION_MIN_DELAY_BETWEEN (GAME_TICKS_PER_SEC*1) // Minimum delay between display of notifications, in game ticks

bool W_NOTIFICATION::calculateNotificationWidgetPos()
{
	if (request == nullptr)
	{
		return false;
	}

	// center horizontally in the safe area
	const WzScreenInsets safe = wzGetSafeAreaInsets();
	int x = std::max<int>(safe.left + (static_cast<int>(screenWidth) - safe.left - safe.right - width()) / 2, safe.left);
	int y = 0; // set below
	const int endingYPosition = restingY();

	// calculate positioning based on state and time
	switch (request->status.state)
	{
		case WZ_Notification_Status::NotificationState::waiting:
			// first chance to display
			request->setState(WZ_Notification_Status::NotificationState::opening);
			// fallthrough
		case WZ_Notification_Status::NotificationState::opening:
		{
			// calculate opening progress based on the stateStartTime
			const uint32_t startTime = request->status.stateStartTime;
			float openAnimationDuration = float(WZ_NOTIFICATION_OPEN_DURATION) * request->status.animationSpeed;
			uint32_t endTime = startTime + uint32_t(openAnimationDuration);
			if (realTime < endTime)
			{
				y = static_cast<int>((-height()) + (EaseOutQuint((float(realTime) - float(startTime)) / float(openAnimationDuration)) * (endingYPosition + height())) + 1);
				if (!(y + getDragOffset().y >= endingYPosition))
				{
					break;
				}
				else
				{
					// factoring in the drag, the notification is already at (or past) fully open
					// so fall through to immediately transition to the "shown" state
				}
			}
			request->setState(WZ_Notification_Status::NotificationState::shown);
		} // fallthrough
		case WZ_Notification_Status::NotificationState::shown:
		{
			const auto& duration = request->notification.duration;
			if (duration > 0 && !isActivelyBeingDragged())
			{
				if (getDragOffset().y > 0)
				{
					// when dragging a notification more *open* (/down),
					// ensure that the notification remains displayed for at least one additional second
					// beyond the bounce-back from the drag release
					request->status.stateStartTime = std::max<uint32_t>(request->status.stateStartTime, realTime - duration + GAME_TICKS_PER_SEC);
				}
			}
			if (duration == 0 || (realTime < (request->status.stateStartTime + duration)) || isActivelyBeingDragged())
			{
				y = endingYPosition;
				if ((y + getDragOffset().y) > ((-height() / 3) * 2))
				{
					break;
				}
			}
			request->setState(WZ_Notification_Status::NotificationState::closing);
		} // fallthrough
		case WZ_Notification_Status::NotificationState::closing:
		{
			// calculate closing progress based on the stateStartTime
			const uint32_t startTime = request->status.stateStartTime;
			float closeAnimationDuration = float(WZ_NOTIFICATION_CLOSE_DURATION) * request->status.animationSpeed;
			uint32_t endTime = startTime + uint32_t(closeAnimationDuration);
			if (realTime < endTime)
			{
				float percentComplete = (float(realTime) - float(startTime)) / float(closeAnimationDuration);
				if (getDragOffset().y >= 0)
				{
					percentComplete = EaseInCubic(percentComplete);
				}
				y = static_cast<int>(endingYPosition - (percentComplete * (endingYPosition + height())));
				if ((y + getDragOffset().y) > -height())
				{
					break;
				}
				else
				{
					// closed early (because of drag offset)
					// drop through and signal "closed" state
				}
			}
			request->setState(WZ_Notification_Status::NotificationState::closed);

		} // fallthrough
		case WZ_Notification_Status::NotificationState::closed:
			// widget is now off-screen - get checkbox state (if present)
			bool bDoNotShowAgain = doNotShowAgainChecked();
			// then destroy the widget, and finalize the notification request
			removeInGameNotificationForm(request);
			finishedProcessingNotificationRequest(request, bDoNotShowAgain); // after this, request is invalid!
			request = nullptr; // TEMP
			return true; // processed notification
	}

	x += getDragOffset().x;
	y += getDragOffset().y;

	move(x, y);

	return false;
}

bool W_NOTIFICATION::capturesMouseDrag(WIDGET_KEY)
{
	return true;
}

void W_NOTIFICATION::mouseDragged(WIDGET_KEY, W_CONTEXT *psStartContext, W_CONTEXT *psContext)
{
	int dragStartY = psStartContext->my;
	int currMouseY = psContext->my;

	// calculate how much to respond to the drag by comparing the start to the current position
	if (dragStartY > currMouseY)
	{
		// dragging up (to close) - respond 1 to 1
		int distanceY = dragStartY - currMouseY;
		dragOffset.y = (distanceY > 0) ? -(distanceY) : 0;
//		debug(LOG_GUI, "dragging up, dragOffset.y: (%d) - dragStartY: %d, currMouseY: %d, distanceY: %d", dragOffset.y, dragStartY, currMouseY, distanceY);
	}
	else if (currMouseY > dragStartY)
	{
		// dragging down
		const int verticalLimit = 10;
		int distanceY = currMouseY - dragStartY;
		dragOffset.y = static_cast<int>(verticalLimit * (1 + log10(float(distanceY) / float(verticalLimit))));
//		debug(LOG_GUI, "dragging down, dragOffset.y: (%d) - dragStartY: %d, currMouseY: %d, distanceY: %d", dragOffset.y, dragStartY, currMouseY, distanceY);
	}
	else
	{
		dragOffset.y = 0;
	}
}


/* Run a notification widget */
void W_NOTIFICATION::run(W_CONTEXT *psContext)
{
	if (!isInDragMode)
	{
		if (request && (request->status.state != WZ_Notification_Status::NotificationState::closing))
		{
			// decay drag offset
			const uint32_t dragDecayDuration = GAME_TICKS_PER_SEC * 1;
			if (dragOffset.y != 0)
			{
				dragOffset.y = dragOffsetEnded.y - (int)(float(dragOffsetEnded.y) * EaseOutElastic((float(realTime) - float(dragEndedTime)) / float(dragDecayDuration)));
			}
		}
	}

	if (inMenuSkin && !isModal)
	{
		const size_t waiting = readyQueuedNotificationCount();
		if (waiting != waitingShown)
		{
			waitingShown = waiting;
			if (waiting > 0)
			{
				waitingCount.setText(WzString::fromUtf8(astringf(ngettext("%u more", "%u more", static_cast<unsigned long>(waiting)), static_cast<unsigned>(waiting))));
			}
		}
	}

	calculateNotificationWidgetPos();
}

void W_NOTIFICATION::screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight)
{
	if (inMenuSkin)
	{
		buildInMenuSkin(offersDoNotShowAgain);
	}
	W_FORM::screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

void W_NOTIFICATION::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	ASSERT_OR_RETURN(, request != nullptr, "request is null");

	if (request->status.state == WZ_Notification_Status::NotificationState::closing)
	{
		// if clicked while closing, set state to shown
//		debug(LOG_GUI, "Click while closing - set to shown");
		request->status.state = WZ_Notification_Status::NotificationState::shown;
		request->status.stateStartTime = realTime;
	}

	if (geometry().contains(psContext->mx, psContext->my))
	{
//		debug(LOG_GUI, "Enabling drag mode");
		isInDragMode = true;
		Vector2i dragStartMousePos;
		dragStartMousePos.x = psContext->mx;
		dragStartMousePos.y = psContext->my;
//		debug(LOG_GUI, "dragStartMousePos: (%d x %d)", dragStartMousePos.x, dragStartMousePos.y);
		dragStartedTime = realTime;
		notificationsDidStartDragOnNotification(dragStartMousePos);
	}
}

#define WZ_NOTIFICATION_DOWN_DRAG_DISCARD_CLICK_THRESHOLD	5

void W_NOTIFICATION::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
//	debug(LOG_GUI, "released");

	bool wasInDragMode = isInDragMode;
	if (isInDragMode)
	{
//		debug(LOG_GUI, "No longer in drag mode");
		isInDragMode = false;
		dragEndedTime = realTime;
		dragOffsetEnded = dragOffset;
		notificationDidStopDragOnNotification();
	}

	if (request)
	{
		if (wasInDragMode && dragOffset.y < WZ_NOTIFICATION_DOWN_DRAG_DISCARD_CLICK_THRESHOLD)
		{
			internalDismissNotification();
		}
	}
}

void W_NOTIFICATION::display(int xOffset, int yOffset)
{
	if (inMenuSkin)
	{
		displayInMenuSkin(xOffset, yOffset);
		return;
	}
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int x1 = x0 + width();
	int y1 = y0 + height();
	// Need to do a little trick here - ensure the bounds are always positive, adjust the height
	if (y() < 0)
	{
		y0 += -y();
	}

	auto videoBuffWidth = pie_GetVideoBufferWidth();
	auto videoBuffHeight = pie_GetVideoBufferHeight();
	if (videoBuffWidth == 0 || videoBuffHeight == 0 || screenWidth == 0 || screenHeight == 0)
	{
		return;
	}

	pie_UniTransBoxFill(x0, y0, x1, y1, pal_RGBA(255, 255, 255, 50));
	pie_UniTransBoxFill(x0, y0, x1, y1, pal_RGBA(0, 0, 0, 50));

	pie_UniTransBoxFill(x0, y0, x1, y1, WZCOL_NOTIFICATION_BOX);
	iV_Box2(x0, y0, x1, y1, WZCOL_FORM_DARK, WZCOL_FORM_DARK);
	iV_Box2(x0 - 1, y0 - 1, x1 + 1, y1 + 1, pal_RGBA(255, 255, 255, 50), pal_RGBA(255, 255, 255, 50));

	// Display the image, if present
	int imageLeft = x1 - WZ_NOTIFICATION_PADDING - WZ_NOTIFICATION_IMAGE_SIZE;
	int imageTop = (y() + yOffset) + WZ_NOTIFICATION_PADDING;
	if (isModal)
	{
		// Place the icon on the left side, before the title
		imageLeft = x0 + WZ_NOTIFICATION_PADDING;
	}

	if (pImageTexture)
	{
		int image_x0 = imageLeft;
		int image_y0 = imageTop;

		iV_DrawImageAnisotropic(*pImageTexture, Vector2i(image_x0, image_y0), Vector2f(0,0), Vector2f(WZ_NOTIFICATION_IMAGE_SIZE, WZ_NOTIFICATION_IMAGE_SIZE), 0.f, WZCOL_WHITE);
	}
}

// MARK: - In-Game Notification System Functions

void notificationsDidStartDragOnNotification(const Vector2i& dragStartPos)
{
	lastDragOnNotificationStartPos = dragStartPos;
}

void notificationDidStopDragOnNotification()
{
	lastDragOnNotificationStartPos = Vector2i(-1, -1);
}

bool notificationsInitialize()
{
	notificationPrefs = new WZ_Notification_Preferences("notifications.json");

	// Initialize the notifications overlay screen
	psNotificationOverlayScreen = W_SCREEN::make();
	psNotificationOverlayScreen->psForm->hide(); // hiding the root form does not stop display of children, but *does* prevent it from accepting mouse over itself - i.e. basically makes it transparent
	widgRegisterOverlayScreen(psNotificationOverlayScreen, std::numeric_limits<uint16_t>::max());

	return true;
}

void notificationsSavePreferences()
{
	if (notificationPrefs)
	{
		notificationPrefs->savePreferences();
	}
}

void notificationsShutDown()
{
	if (notificationPrefs)
	{
		notificationPrefs->savePreferences();
		delete notificationPrefs;
		notificationPrefs = nullptr;
	}

	if (currentInGameNotification)
	{
		widgDelete(currentInGameNotification.get());
		currentInGameNotification = nullptr;
	}

	if (psNotificationOverlayScreen)
	{
		widgRemoveOverlayScreen(psNotificationOverlayScreen);
		psNotificationOverlayScreen = nullptr;
	}
}

std::vector<std::pair<std::string, WzRect>> notificationsDescribe()
{
	std::vector<std::pair<std::string, WzRect>> parts;
	if (!currentInGameNotification)
	{
		return parts;
	}
	parts.emplace_back("notification", currentInGameNotification->screenGeometry());
	for (const auto &child : currentInGameNotification->children())
	{
		if (!child->visible())
		{
			continue;
		}
		const char *kind = "notification:text";
		if (std::dynamic_pointer_cast<NotificationCheckBox>(child) || std::dynamic_pointer_cast<WzCheckboxButton>(child))
		{
			kind = "notification:check";
		}
		else if (std::dynamic_pointer_cast<MenuButton>(child) || std::dynamic_pointer_cast<W_BUTTON>(child))
		{
			kind = "notification:button";
		}
		parts.emplace_back(kind, child->screenGeometry());
	}
	return parts;
}

bool isDraggingInGameNotification()
{
	// right now we only support a single concurrent notification
	if (currentInGameNotification)
	{
		if (currentInGameNotification->isActivelyBeingDragged())
		{
			return true;
		}
	}

	// also handle the case where a drag starts, the notification dismisses itself, but the user has not released the mouse button
	// in this case, we want to consider it an in-game notification drag *until* the mouse button is released

	return (lastDragOnNotificationStartPos.x >= 0 && lastDragOnNotificationStartPos.y >= 0);
}

std::shared_ptr<W_NOTIFICATION> getOrCreateInGameNotificationForm(WZ_Queued_Notification* request)
{
	if (!request) return nullptr;

	// right now we only support a single concurrent notification
	if (!currentInGameNotification)
	{
		currentInGameNotification = W_NOTIFICATION::make(request);
	}
	return currentInGameNotification;
}


void displayNotificationInGame(WZ_Queued_Notification* request)
{
	ASSERT(request, "request is null");
	getOrCreateInGameNotificationForm(request);
	// NOTE: Can ignore the result of the above, because it automatically attaches it to the root notification overlay screen
}

void displayNotification(WZ_Queued_Notification* request)
{
	ASSERT(request, "request is null");

	// By default, display the notification using the in-game notification system
	displayNotificationInGame(request);
}

// run in-game notifications queue
void runNotifications()
{
	// at the moment, we only support displaying a single notification at a time

	if (!currentNotification)
	{
		if ((realTime - lastNotificationClosed) < WZ_NOTIFICATION_MIN_DELAY_BETWEEN)
		{
			// wait to fetch a new notification till a future cycle
			return;
		}
		// check for a new notification to display
		currentNotification = popNextQueuedNotification();
		if (currentNotification)
		{
			// display the new notification
			displayNotification(currentNotification.get());
		}
	}
}

void removeInGameNotificationForm(WZ_Queued_Notification* request)
{
	if (!request) return;

	// right now we only support a single concurrent notification
	currentInGameNotification->deleteThisNotificationWidget();
	currentInGameNotification = nullptr;
}

void finishedProcessingNotificationRequest(WZ_Queued_Notification* request, bool doNotShowAgain)
{
	// at the moment, we only support processing a single notification at a time

	if (doNotShowAgain && !request->wasProgrammaticallyDismissed())
	{
		ASSERT(!request->notification.displayOptions.uniqueNotificationIdentifier().empty(), "Do Not Show Again was selected, but notification has no ignore key");
		debug(LOG_GUI, "Do Not Show Notification Again: %s", request->notification.displayOptions.uniqueNotificationIdentifier().c_str());
		notificationPrefs->doNotShowNotificationAgain(request->notification.displayOptions.uniqueNotificationIdentifier());
	}

	if (request->notification.onDismissed)
	{
		request->notification.onDismissed(request->notification, request->dismissReason());
	}

	// finished with this notification
	currentNotification.reset(); // at this point request is no longer valid!
	lastNotificationClosed = realTime;
}

// MARK: - Base functions for handling Notifications

void addNotification(const WZ_Notification& notification, const WZ_Notification_Trigger& trigger)
{
	// Verify notification properties
	if (notification.contentTitle.empty())
	{
		debug(LOG_ERROR, "addNotification called with empty notification.contentTitle");
		return;
	}
	if (notification.contentText.empty())
	{
		debug(LOG_ERROR, "addNotification called with empty notification.contentText");
		return;
	}

	// Add the notification to the notification system's queue
	notificationQueue.push_back(std::make_unique<WZ_Queued_Notification>(notification, WZ_Notification_Status(realTime), trigger));
}

bool removeNotificationPreferencesIf(const std::function<bool (const std::string& uniqueNotificationIdentifier)>& matchIdentifierFunc)
{
	ASSERT_OR_RETURN(false, notificationPrefs, "notificationPrefs is null");
	return notificationPrefs->removeNotificationPreferencesIf(matchIdentifierFunc);
}

// Whether one or more notifications with the specified tag (exact match) are currently-displayed or queued
// If `scope` is `DISPLAYED_ONLY`, only currently-displayed notifications will be processed
// If `scope` is `QUEUED_ONLY`, only queued notifications will be processed
bool hasNotificationsWithTag(const std::string& tag, NotificationScope scope /*= NotificationScope::DISPLAYED_AND_QUEUED*/)
{
	if ((scope == NotificationScope::DISPLAYED_AND_QUEUED || scope == NotificationScope::DISPLAYED_ONLY) && currentInGameNotification)
	{
		if (currentInGameNotification->notificationTag() == tag)
		{
			return true;
		}
	}

	if ((scope == NotificationScope::DISPLAYED_AND_QUEUED || scope == NotificationScope::QUEUED_ONLY))
	{
		for (auto& queuedNotification : notificationQueue)
		{
			if (queuedNotification->notification.tag == tag)
			{
				return true;
			}
		}
	}
	return false;
}

// Cancel or dismiss existing notifications by tag (exact match)
// If `scope` is `DISPLAYED_ONLY`, only currently-displayed notifications will be processed
// If `scope` is `QUEUED_ONLY`, only queued notifications will be processed
//
// Returns: `true` if one or more notifications were cancelled or dismissed
bool cancelOrDismissNotificationsWithTag(const std::string& desiredTag, NotificationScope scope /*= NotificationScope::DISPLAYED_AND_QUEUED*/)
{
	return cancelOrDismissNotificationIfTag([desiredTag](const std::string& tag) {
		return desiredTag == tag;
	}, scope);
}

// Cancel or dismiss existing notifications by tag
// Accepts a `matchTagFunc` that receives each (queued / currently-displayed) notification's tag,
// and returns "true" if it should be cancelled or dismissed (if queued / currently-displayed)
// If `scope` is `DISPLAYED_ONLY`, only currently-displayed notifications will be processed
// If `scope` is `QUEUED_ONLY`, only queued notifications will be processed
//
// Returns: `true` if one or more notifications were cancelled or dismissed
bool cancelOrDismissNotificationIfTag(const std::function<bool (const std::string& tag)>& matchTagFunc, NotificationScope scope /*= NotificationScope::DISPLAYED_AND_QUEUED*/)
{
	size_t numCancelledNotifications = 0;

	if ((scope == NotificationScope::DISPLAYED_AND_QUEUED || scope == NotificationScope::DISPLAYED_ONLY) && currentInGameNotification)
	{
		if (matchTagFunc(currentInGameNotification->notificationTag()))
		{
			if (currentInGameNotification->dismissNotification())
			{
				debug(LOG_GUI, "Dismissing currently-displayed notification with tag: [%s]", currentInGameNotification->notificationTag().c_str());
				++numCancelledNotifications;
			}
		}
	}

	if ((scope == NotificationScope::DISPLAYED_AND_QUEUED || scope == NotificationScope::QUEUED_ONLY))
	{
		auto it = notificationQueue.begin();
		while (it != notificationQueue.end())
		{
			auto & request = *it;

			if (matchTagFunc(request->notification.tag))
			{
				// cancel this notification - remove from the queue
				debug(LOG_GUI, "Cancelling queued notification: [%s]; with tag: [%s]", request->notification.contentTitle.c_str(), request->notification.tag.c_str());
				it = notificationQueue.erase(it);
				++numCancelledNotifications;
				continue;
			}

			++it;
		}
	}

	return numCancelledNotifications > 0;
}
