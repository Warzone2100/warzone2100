/*
	This file is part of Warzone 2100.
	Copyright (C) 2024  Warzone 2100 Project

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

#include "lib/framework/frame.h"
#include "lib/framework/math_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/visitor_helper.h"
#include "lib/framework/legalnotices.h"
#include "joiningscreen.h"
#include "lib/widget/widgint.h"
#include "lib/widget/label.h"
#include "lib/widget/button.h"
#include "lib/widget/editbox.h"
#include "lib/widget/virtualkeyboard.h"
#include "lib/widget/scrollablelist.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/netplay/byteorder_funcs_wrapper.h"
#include "lib/netplay/netplay.h"
#include "lib/netplay/client_connection.h"
#include "lib/netplay/connection_poll_group.h"
#include "lib/netplay/open_connection_result.h"
#include "lib/netplay/connection_provider_registry.h"
#include "lib/netplay/error_categories.h"
#include "lib/netplay/netlobby.h"
#include "lib/netplay/netsessions.h"

#include "../hci.h"
#include "../activity.h"
#include "../multistat.h"
#include "../profiles.h"
#include "../modding.h"
#include "../warzoneconfig.h"
#include "../titleui/titleui.h"
#include "../titleui/multiplayer.h"
#include "../multiint.h"
#include "../multivote.h"

#include <chrono>
#include <algorithm>

class WzJoiningGameScreen_HandlerRoot;
struct WzJoiningGameScreen;

// MARK: - Globals

static std::weak_ptr<WzJoiningGameScreen> psCurrentJoiningAttemptScreen;
static size_t currentNumRedirectAttempts = 0;
static std::shared_ptr<JoinAttemptPresenter> lastStartedAttemptPresenter;

void shutdownJoiningAttemptInternal(std::shared_ptr<W_SCREEN> expectedScreen);

constexpr std::chrono::milliseconds NET_READ_TIMEOUT{ 0 };
constexpr uint32_t HOST_RESPONSE_TIMEOUT = 10000;

// MARK: - WzJoiningStatusForm

class WzJoiningActionButton : public W_BUTTON
{
protected:
	WzJoiningActionButton() {}
	void initialize(const WzString& text);
public:
	static std::shared_ptr<WzJoiningActionButton> make(const WzString& text)
	{
		class make_shared_enabler: public WzJoiningActionButton {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->initialize(text);
		return widget;
	}

	int32_t idealHeight() override;
protected:
	void display(int xOffset, int yOffset) override;
private:
	WzText wzText;
	const int InternalPadding = 12;
};

void WzJoiningActionButton::initialize(const WzString& text)
{
	setString(text);
	FontID = font_regular_bold;
	int minButtonWidthForText = iV_GetTextWidth(pText, FontID);
	setGeometry(0, 0, minButtonWidthForText + InternalPadding, iV_GetTextLineSize(FontID) + InternalPadding);
}

int32_t WzJoiningActionButton::idealHeight()
{
	return iV_GetTextLineSize(FontID) + InternalPadding;
}

void WzJoiningActionButton::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int x1 = x0 + width();
	int y1 = y0 + height();

	bool haveText = !pText.isEmpty();

	bool isDown = (getState() & (WBUT_DOWN | WBUT_LOCK | WBUT_CLICKLOCK)) != 0;
	bool isDisabled = (getState() & WBUT_DISABLE) != 0;
	bool isHighlight = !isDisabled && ((getState() & WBUT_HIGHLIGHT) != 0);

	PIELIGHT colour;
	if (isDisabled)								// unavailable
	{
		colour = WZCOL_TEXT_DARK;
	}
	else										// available
	{
		if (isHighlight)						// hilight
		{
			colour = WZCOL_TEXT_BRIGHT;
		}
		else									// don't highlight
		{
			colour = WZCOL_TEXT_MEDIUM;
		}
	}

	if (isHighlight || isDown)
	{
		PIELIGHT fillClr = pal_RGBA(255, 255, 255, 30);
		pie_UniTransBoxFill(x0, y0, x1, y1, fillClr);
	}
	iV_Box(x0, y0, x1, y1, colour);

	if (haveText)
	{
		wzText.setText(pText, FontID);
		int fw = wzText.width();
		int fx = x0 + (width() - fw) / 2;
		int fy = y0 + (height() - wzText.lineSize()) / 2 - wzText.aboveBase();
		wzText.render(fx, fy, colour);
	}
}

class WzJoiningPasswordPrompt : public WIDGET
{
public:
	typedef std::function<void (WzString)> OnSubmitFunc;
protected:
	WzJoiningPasswordPrompt() { }
	void initialize(const OnSubmitFunc& onSubmit);
public:
	static std::shared_ptr<WzJoiningPasswordPrompt> make(const OnSubmitFunc& onSubmit);
	void setOnSubmit(const OnSubmitFunc& _onSubmit)
	{
		onSubmit = _onSubmit;
	}
	virtual int32_t idealHeight() override;
	void givePasswordBoxFocus();
	void clearAndSetCurrentEntryAsInvalid();
	void setDisabled(bool disabled);
protected:
	void geometryChanged() override
	{
		recalcLayout();
	}
private:
	void recalcLayout();
	void submitPassword(const WzString& str);
private:
	std::shared_ptr<W_EDITBOX> passwordBox;
	std::shared_ptr<WzJoiningActionButton> okayButton;
	OnSubmitFunc onSubmit;
	bool invalidPasswordPlaceholder = false;
	const int32_t minPasswordBoxHeight = 20;
};

int32_t WzJoiningPasswordPrompt::idealHeight()
{
	return std::max<int32_t>(minPasswordBoxHeight, okayButton->idealHeight());
}

void WzJoiningPasswordPrompt::givePasswordBoxFocus()
{
	// give the password box the focus
	W_CONTEXT context = W_CONTEXT::ZeroContext();
	passwordBox->simulateClick(&context, true);
}

void WzJoiningPasswordPrompt::clearAndSetCurrentEntryAsInvalid()
{
	auto oldPass = passwordBox->getString();
	if (oldPass.isEmpty())
	{
		return;
	}

	passwordBox->setString("");
	passwordBox->setPlaceholder(oldPass);
	passwordBox->setPlaceholderTextColor(pal_RGBA(255,0,0,170));
	invalidPasswordPlaceholder = true;
}

std::shared_ptr<WzJoiningPasswordPrompt> WzJoiningPasswordPrompt::make(const OnSubmitFunc& onSubmit)
{
	class make_shared_enabler: public WzJoiningPasswordPrompt {};
	auto result = std::make_shared<make_shared_enabler>();
	result->initialize(onSubmit);
	return result;
}

void WzJoiningPasswordPrompt::submitPassword(const WzString& str)
{
	if (str.isEmpty())
	{
		// don't send empty password
		auto weakSelf = std::weak_ptr<WzJoiningPasswordPrompt>(std::dynamic_pointer_cast<WzJoiningPasswordPrompt>(shared_from_this()));
		widgScheduleTask([weakSelf]() {
			// give it back focus
			auto strongParent = weakSelf.lock();
			ASSERT_OR_RETURN(, strongParent != nullptr, "No parent?");
			strongParent->givePasswordBoxFocus();
		});
		return;
	}

	if (onSubmit)
	{
		onSubmit(str);
	}
}

void WzJoiningPasswordPrompt::setDisabled(bool disabled)
{
	if (disabled)
	{
		// ensure passwordBox does not have focus
		if (auto lockedScreen = screenPointer.lock())
		{
			if (lockedScreen->hasFocus(*passwordBox))
			{
				lockedScreen->setFocus(nullptr);
			}
		}
	}
	passwordBox->setState((disabled) ? WEDBS_DISABLE : 0);
	okayButton->setState((disabled) ? WBUT_DISABLE : 0);
}

void WzJoiningPasswordPrompt::initialize(const OnSubmitFunc& _onSubmit)
{
	onSubmit = _onSubmit;

	auto weakSelf = std::weak_ptr<WzJoiningPasswordPrompt>(std::dynamic_pointer_cast<WzJoiningPasswordPrompt>(shared_from_this()));

	passwordBox = std::make_shared<W_EDITBOX>();
	attach(passwordBox);
	passwordBox->setGeometry(0, 0, 280, minPasswordBoxHeight);
	passwordBox->setBoxColours(WZCOL_MENU_BORDER, WZCOL_MENU_BORDER, WZCOL_MENU_BACKGROUND);
	passwordBox->setMaxStringSize(password_string_size);
	passwordBox->setPlaceholder(_("Enter password"));

	passwordBox->setOnReturnHandler([weakSelf](W_EDITBOX& widg) {
		WzString str = widg.getString();
		auto strongParent = weakSelf.lock();
		ASSERT_OR_RETURN(, strongParent != nullptr, "No parent?");
		strongParent->submitPassword(str);
	});
	passwordBox->setOnEditingStoppedHandler([weakSelf](W_EDITBOX&){
		auto strongParent = weakSelf.lock();
		ASSERT_OR_RETURN(, strongParent != nullptr, "No parent?");
		if (strongParent->invalidPasswordPlaceholder)
		{
			strongParent->passwordBox->setPlaceholder(_("Enter password"));
			strongParent->passwordBox->setPlaceholderTextColor(nullopt);
			strongParent->invalidPasswordPlaceholder = false;
		}
	});

	okayButton = WzJoiningActionButton::make(_("OK"));
	attach(okayButton);
	okayButton->addOnClickHandler([weakSelf](W_BUTTON&) {
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "No parent?");
		strongSelf->submitPassword(strongSelf->passwordBox->getString());
	});
}

void WzJoiningPasswordPrompt::recalcLayout()
{
	int w = width();
	int h = height();

	const int contentsIdealHeight = std::max<int>(okayButton->idealHeight(), minPasswordBoxHeight);
	const int contentsActualHeight = std::min<int>(h, contentsIdealHeight);

	int buttonX0 = w - okayButton->width();
	int buttonY0 = std::max<int>((h - contentsActualHeight) / 2, 0);
	okayButton->setGeometry(buttonX0, buttonY0, okayButton->width(), contentsActualHeight);

	int passwordBoxWidth = std::max<int>(buttonX0 - 5, 0);
	int passwordBoxY0 = std::max<int>((h - contentsActualHeight) / 2, 0);
	passwordBox->setGeometry(0, passwordBoxY0, passwordBoxWidth, contentsActualHeight);
}

class WzJoiningIndeterminateIndicatorWidget : public WIDGET
{
public:
	WzJoiningIndeterminateIndicatorWidget(iV_fonts fontID)
	: WIDGET()
	{
		periodText.setText(".", fontID);
	}

	void display(int xOffset, int yOffset) override;

	int32_t idealWidth() override
	{
		return (periodText.width() * InstanceCount) + (PaddingBetween * (InstanceCount - 1));
	}

	int32_t idealHeight() override
	{
		return periodText.lineSize();
	}
private:
	WzText periodText;
	static constexpr int PaddingBetween = 2;
	static constexpr int InstanceCount = 3;
	static constexpr int AnimTimePerInstance = 750;
	static constexpr uint32_t TotalAnimTime = AnimTimePerInstance * InstanceCount;
};

void WzJoiningIndeterminateIndicatorWidget::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;

	int timeFactor = static_cast<int>(realTime % TotalAnimTime);
	const int perInstanceAnim = AnimTimePerInstance;

	int textY0 = y0 + (height() - periodText.lineSize()) / 2 - periodText.aboveBase();

	int periodTextWidth = periodText.width();
	for (int i = 0; i < InstanceCount; i++)
	{
		int offsetX0 = i * (periodTextWidth + PaddingBetween);
		PIELIGHT bckColor = WZCOL_TEXT_MEDIUM;
		int a = 100 + (155 * clip<int>(timeFactor - (i * perInstanceAnim), 0, perInstanceAnim) / perInstanceAnim);
		bckColor.byte.a = static_cast<UBYTE>(a);
		periodText.render(x0 + offsetX0, textY0, bckColor);
	}
}

class WzJoiningStatusForm : public W_FORM
{
protected:
	WzJoiningStatusForm() { }
	void initialize();
public:
	static std::shared_ptr<WzJoiningStatusForm> make();

	void displayProgressStatus(const WzString& statusDescription);
	void displaySuccessStatus(const WzString& statusDescription);
	void displayUnableToJoinError(const WzString& errorDetails);
	void displayNetLobbyError(const WzString& errorDetails);
	void displayRejectionMessage(const WzString& rejectionMessageFromHost);

	typedef std::function<void (WzString)> PasswordSubmitFunc;
	void displayPasswordPrompt(const PasswordSubmitFunc& submitFunc);

	void displayResolvableJoinErrorWidget(const std::shared_ptr<WIDGET>& resolvableJoinErrorWidget);
	void clearResolvableJoinErrorWidget();

	int32_t idealWidth() override;
	int32_t idealHeight() override;
	int32_t maximumHeight();
protected:
	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override
	{
		recalcLayout();
	}
	void display(int xOffset, int yOffset) override;
private:
	void recalcLayout();
	int32_t calculateNeededHeight(bool withDetailsParagraph);
	void updateTitle(const WzString& title);
	void updateStatusTitle(const WzString& title);
	void displayStatus(const WzString& statusDescription);
	void displayDetailsParagraph(const WzString& messageContents);
private:
	std::shared_ptr<W_LABEL> titleLabel;
	std::shared_ptr<WzJoiningIndeterminateIndicatorWidget> progressIndicator;
	std::shared_ptr<W_LABEL> statusTitle;
	std::shared_ptr<W_LABEL> statusDetails;

	// details paragraph
	std::shared_ptr<Paragraph> detailsParagraph;
	std::shared_ptr<ScrollableListWidget> scrollableParagraphContainer;

	std::shared_ptr<WIDGET> resolvableJoinErrorWidget;
	std::shared_ptr<WzJoiningActionButton> actionButton;
	std::chrono::steady_clock::time_point startTime;
	static constexpr int TitleContentsPadding = 20;
	static constexpr int32_t InternalPadding = 20;
	static constexpr int32_t DetailsLabelParagraphPadding = 5;
	static constexpr int32_t MaxParagraphHeight = 185;
};

int32_t WzJoiningStatusForm::idealWidth()
{
	return 540;
}

int32_t WzJoiningStatusForm::idealHeight()
{
	return calculateNeededHeight((detailsParagraph != nullptr));
}

int32_t WzJoiningStatusForm::maximumHeight()
{
	return calculateNeededHeight(true);
}

int32_t WzJoiningStatusForm::calculateNeededHeight(bool withDetailsParagraph)
{
	int32_t result = (InternalPadding * 2);
	result += titleLabel->height();
	result += TitleContentsPadding;
	result += statusTitle->height();
	result += DetailsLabelParagraphPadding;
	if (withDetailsParagraph)
	{
		result += MaxParagraphHeight;
	}
	else
	{
		result += statusDetails->idealHeight();
	}
	result += InternalPadding;
	if (resolvableJoinErrorWidget && resolvableJoinErrorWidget->visible())
	{
		result += resolvableJoinErrorWidget->idealHeight() + InternalPadding;
	}
	result += actionButton->height();
	return result;
}

std::shared_ptr<WzJoiningStatusForm> WzJoiningStatusForm::make()
{
	class make_shared_enabler: public WzJoiningStatusForm {};
	auto result = std::make_shared<make_shared_enabler>();
	result->initialize();
	return result;
}

void WzJoiningStatusForm::initialize()
{
	startTime = std::chrono::steady_clock::now();

	titleLabel = std::make_shared<W_LABEL>();
	attach(titleLabel);
	titleLabel->setFont(font_medium_bold, WZCOL_TEXT_BRIGHT);
	titleLabel->setString(_("Connecting to Game"));
	titleLabel->setGeometry(0, 0, titleLabel->getMaxLineWidth(), iV_GetTextLineSize(font_medium_bold));
	titleLabel->setCanTruncate(true);

	progressIndicator = std::make_shared<WzJoiningIndeterminateIndicatorWidget>(font_medium_bold);
	attach(progressIndicator);
	progressIndicator->setGeometry(0, 0, progressIndicator->idealWidth(), progressIndicator->idealHeight());

	statusTitle = std::make_shared<W_LABEL>();
	attach(statusTitle);
	statusTitle->setFont(font_regular_bold, WZCOL_TEXT_MEDIUM);
	statusTitle->setString(_("Status:"));
	statusTitle->setGeometry(0, 0, statusTitle->getMaxLineWidth(), iV_GetTextLineSize(font_regular_bold));
	statusTitle->setCanTruncate(true);

	statusDetails = std::make_shared<W_LABEL>();
	attach(statusDetails);
	statusDetails->setFont(font_regular, WZCOL_TEXT_BRIGHT);
	statusDetails->setString("");
	statusDetails->setGeometry(0, 0, statusDetails->getMaxLineWidth(), iV_GetTextLineSize(font_regular));
	statusDetails->setCanTruncate(true);

	actionButton = WzJoiningActionButton::make(_("Cancel"));
	attach(actionButton);
	actionButton->addOnClickHandler([](W_BUTTON& but) {
		shutdownJoiningAttemptInternal(but.screenPointer.lock());
	});

	scrollableParagraphContainer = ScrollableListWidget::make();
	scrollableParagraphContainer->setGeometry(0, 0, 400, 45);
	attach(scrollableParagraphContainer);
}

void WzJoiningStatusForm::recalcLayout()
{
	int w = width();
	int h = height();

	if (w <= 0 && h <= 0)
	{
		return;
	}

	int usableWidth = w - (InternalPadding * 2);
	int usableHeight = h - (InternalPadding * 2);

	int indicatorWidth = progressIndicator->idealWidth();
	int indicatorX0 = (w - InternalPadding - indicatorWidth);
	progressIndicator->setGeometry(indicatorX0, InternalPadding, indicatorWidth, progressIndicator->idealHeight());

	int titleUsableWidth = usableWidth - indicatorWidth - InternalPadding;
	titleLabel->setGeometry(InternalPadding, InternalPadding, titleUsableWidth, iV_GetTextLineSize(font_medium_bold));
	int lastLineY1 = titleLabel->y() + titleLabel->height();
	usableHeight -= titleLabel->height();

	statusTitle->setGeometry(InternalPadding, lastLineY1 + TitleContentsPadding, usableWidth, statusTitle->height());
	lastLineY1 = statusTitle->y() + statusTitle->height();
	usableHeight -= TitleContentsPadding + statusTitle->height();

	// position button at bottom
	int actionButtonX0 = (width() - actionButton->width()) / 2;
	int actionButtonY0 = height() - InternalPadding - actionButton->height();
	actionButton->setGeometry(actionButtonX0, actionButtonY0, actionButton->width(), actionButton->height());
	usableHeight -= actionButton->height() + InternalPadding;

	if (resolvableJoinErrorWidget && resolvableJoinErrorWidget->visible())
	{
		// determine available height for resolvableJoinErrorWidget
		const int availableResolveErrorWidgetHeight = usableHeight - (DetailsLabelParagraphPadding + statusDetails->idealHeight() + InternalPadding);
		const int resolveErrorWidgetHeight = std::min<int>(availableResolveErrorWidgetHeight, resolvableJoinErrorWidget->idealHeight());

		int passwordPromptY0 = actionButton->y() - (InternalPadding + resolveErrorWidgetHeight);
		resolvableJoinErrorWidget->setGeometry(InternalPadding, passwordPromptY0, usableWidth, resolveErrorWidgetHeight);
		usableHeight -= resolvableJoinErrorWidget->height() + InternalPadding;
	}

	// both of these start at the same place, taking up the remaining vertical space, but only one is displayed at a time

	int statusDetailsX0 = InternalPadding;
	int statusDetailsWidth = usableWidth;
	statusDetails->setGeometry(statusDetailsX0, lastLineY1 + DetailsLabelParagraphPadding, statusDetailsWidth, statusDetails->idealHeight());

	int paragraphHeight = usableHeight - DetailsLabelParagraphPadding;
	scrollableParagraphContainer->setGeometry(InternalPadding, lastLineY1 + DetailsLabelParagraphPadding, usableWidth, paragraphHeight);
}

void WzJoiningStatusForm::updateTitle(const WzString& title)
{
	titleLabel->setString(title);
}

void WzJoiningStatusForm::updateStatusTitle(const WzString& title)
{
	statusTitle->setString(title);
}

void WzJoiningStatusForm::displayStatus(const WzString &statusDescription)
{
	if (detailsParagraph)
	{
		scrollableParagraphContainer->clear();
		detailsParagraph.reset();
	}
	scrollableParagraphContainer->hide();

	statusDetails->setFormattedString(statusDescription, std::numeric_limits<uint32_t>::max(), font_regular);
	statusDetails->show();
}

void WzJoiningStatusForm::displayDetailsParagraph(const WzString& messageContents)
{
	if (detailsParagraph)
	{
		scrollableParagraphContainer->clear();
	}
	detailsParagraph = std::make_shared<Paragraph>();
	int usableWidth = width() - (InternalPadding * 2);
	detailsParagraph->setGeometry(InternalPadding, InternalPadding, usableWidth, MaxParagraphHeight);
	detailsParagraph->setFontColour(WZCOL_TEXT_BRIGHT);
	detailsParagraph->setLineSpacing(5);
	detailsParagraph->setFont(font_regular);

	std::string messageContentsStr = messageContents.toUtf8();
	size_t maxLinePos = nthOccurrenceOfChar(messageContentsStr, '\n', 10);
	if (maxLinePos != std::string::npos)
	{
		messageContentsStr = messageContentsStr.substr(0, maxLinePos);
	}
	detailsParagraph->addText(WzString::fromUtf8(messageContentsStr));

	scrollableParagraphContainer->addItem(detailsParagraph);

	scrollableParagraphContainer->show();
	statusDetails->hide();
}

void WzJoiningStatusForm::displayProgressStatus(const WzString &statusDescription)
{
	displayStatus(statusDescription);
	progressIndicator->show();
}

void WzJoiningStatusForm::displaySuccessStatus(const WzString& statusDescription)
{
	displayStatus(statusDescription);
	actionButton->setState(WBUT_DISABLE);
	actionButton->hide();
}

void WzJoiningStatusForm::displayPasswordPrompt(const PasswordSubmitFunc& submitFunc)
{
	auto weakSelf = std::weak_ptr<WzJoiningStatusForm>(std::dynamic_pointer_cast<WzJoiningStatusForm>(shared_from_this()));
	auto wrappedSubmitFunc = [weakSelf, submitFunc](WzString str) {
		submitFunc(str);
		auto strongSelf = weakSelf.lock();
		if (strongSelf)
		{
			auto passwordPrompt = std::dynamic_pointer_cast<WzJoiningPasswordPrompt>(strongSelf->resolvableJoinErrorWidget);
			if (passwordPrompt)
			{
				passwordPrompt->setDisabled(true);
			}
		}
	};

	displayStatus(_("Game requires a password to join"));

	auto passwordPrompt = std::dynamic_pointer_cast<WzJoiningPasswordPrompt>(resolvableJoinErrorWidget);
	if (!passwordPrompt)
	{
		passwordPrompt = WzJoiningPasswordPrompt::make(wrappedSubmitFunc);
		displayResolvableJoinErrorWidget(passwordPrompt);
	}
	else
	{
		passwordPrompt->setOnSubmit(wrappedSubmitFunc);
		passwordPrompt->clearAndSetCurrentEntryAsInvalid();
		passwordPrompt->show();
		recalcLayout();
	}
	passwordPrompt->setDisabled(false);
	virtualKeyboardRequestForNextTextEntry();
	passwordPrompt->givePasswordBoxFocus();
}

void WzJoiningStatusForm::displayResolvableJoinErrorWidget(const std::shared_ptr<WIDGET>& newResolvableJoinErrorWidget)
{
	if (newResolvableJoinErrorWidget != resolvableJoinErrorWidget)
	{
		if (resolvableJoinErrorWidget)
		{
			detach(resolvableJoinErrorWidget);
			resolvableJoinErrorWidget = nullptr;
		}
		resolvableJoinErrorWidget = newResolvableJoinErrorWidget;
		attach(resolvableJoinErrorWidget);
	}

	resolvableJoinErrorWidget->show();
	recalcLayout();
}

void WzJoiningStatusForm::displayUnableToJoinError(const WzString& errorDetails)
{
	if (resolvableJoinErrorWidget)
	{
		resolvableJoinErrorWidget->hide();
	}
	progressIndicator->hide();
	titleLabel->setString(_("Unable to Join Game"));
	statusTitle->setString(_("Error:"));
	displayStatus(errorDetails);
	actionButton->setString(_("Close"));
}

void WzJoiningStatusForm::displayNetLobbyError(const WzString& errorDetails)
{
	if (resolvableJoinErrorWidget)
	{
		resolvableJoinErrorWidget->hide();
	}
	progressIndicator->hide();
	titleLabel->setString(_("Unable to Join Game"));
	statusTitle->setString(_("Message from Lobby:"));
	displayDetailsParagraph(errorDetails);
	actionButton->setString(_("Close"));
}

void WzJoiningStatusForm::displayRejectionMessage(const WzString& rejectionMessageFromHost)
{
	if (resolvableJoinErrorWidget)
	{
		resolvableJoinErrorWidget->hide();
	}
	progressIndicator->hide();
	titleLabel->setString(_("Join Attempt Rejected"));
	statusTitle->setString(_("Message from Host:"));
	displayDetailsParagraph(rejectionMessageFromHost);
	actionButton->setString(_("Close"));
}

void WzJoiningStatusForm::run(W_CONTEXT *)
{
	// currently, no-op
}

void WzJoiningStatusForm::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int x1 = x0 + width();
	int y1 = y0 + height();

	// draw "drop-shadow"
	int dropShadowX0 = std::max<int>(x0 - 6, 0);
	int dropShadowY0 = std::max<int>(y0 - 6, 0);
	int dropShadowX1 = std::min<int>(x1 + 6, pie_GetVideoBufferWidth());
	int dropShadowY1 = std::min<int>(y1 + 6, pie_GetVideoBufferHeight());
	pie_UniTransBoxFill((float)dropShadowX0, (float)dropShadowY0, (float)dropShadowX1, (float)dropShadowY1, pal_RGBA(0, 0, 0, 40));

	pie_UniTransBoxFill(x0, y0, x1, y1, pal_RGBA(255, 255, 255, 50));
	pie_UniTransBoxFill(x0, y0, x1, y1, pal_RGBA(0, 0, 0, 70));

	pie_UniTransBoxFill(x0, y0, x1, y1, WZCOL_NOTIFICATION_BOX);
	iV_Box2(x0, y0, x1, y1, WZCOL_FORM_DARK, WZCOL_FORM_DARK);
	iV_Box2(x0 - 1, y0 - 1, x1 + 1, y1 + 1, pal_RGBA(255, 255, 255, 50), pal_RGBA(255, 255, 255, 50));
}

// MARK: - WzJoiningStatusPresenter

PIELIGHT JoinAttemptPresenter::backdropColor() const
{
	return pal_RGBA(0, 0, 0, 80);
}

/// Shows a join attempt in WzJoiningStatusForm
class WzJoiningStatusPresenter : public JoinAttemptPresenter
{
public:
	void attach(WIDGET &root) override;
	void relayout() override;
	void joinStepReached(JoinStep step, const WzString &status) override;
	void joinNeedsPassword(bool rejected, const std::function<void (const WzString &password)> &submit) override;
	void joinNeedsLobbyErrorResolve(const std::shared_ptr<WIDGET> &resolveWidget) override;
	void joinFailed(const JoinFailure &failure) override;

private:
	std::shared_ptr<WzJoiningStatusForm> form;
};

void WzJoiningStatusPresenter::attach(WIDGET &root)
{
	form = WzJoiningStatusForm::make();
	root.attach(form);
	form->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		auto psProgressForm = dynamic_cast<WzJoiningStatusForm*>(psWidget);
		auto psParent = psProgressForm->parent();
		ASSERT_OR_RETURN(, psParent != nullptr, "No parent?");
		int desiredWidth = psProgressForm->idealWidth();
		int desiredHeight = std::min<int>(psProgressForm->idealHeight(), psParent->height());
		int x0 = (psParent->width() - desiredWidth) / 2;
		int y0 = (psParent->height() - psProgressForm->maximumHeight()) / 2;
		psWidget->setGeometry(x0, std::max<int>(y0, 0), desiredWidth, desiredHeight);
	}));
}

void WzJoiningStatusPresenter::relayout()
{
	form->callCalcLayout();
}

void WzJoiningStatusPresenter::joinStepReached(JoinStep step, const WzString &status)
{
	if (status.isEmpty())
	{
		return;
	}
	if (step == JoinStep::Synchronizing)
	{
		form->displaySuccessStatus(status);
	}
	else
	{
		form->displayProgressStatus(status);
	}
}

void WzJoiningStatusPresenter::joinNeedsPassword(bool, const std::function<void (const WzString &password)> &submit)
{
	form->displayPasswordPrompt([submit](WzString password) { submit(password); });
	form->callCalcLayout();
}

void WzJoiningStatusPresenter::joinNeedsLobbyErrorResolve(const std::shared_ptr<WIDGET> &resolveWidget)
{
	form->displayProgressStatus(_("The host has requested additional verification"));
	form->displayResolvableJoinErrorWidget(resolveWidget);
	form->callCalcLayout();
}

void WzJoiningStatusPresenter::joinFailed(const JoinFailure &failure)
{
	switch (failure.kind)
	{
		case JoinFailureKind::LobbyMessage:
			form->displayNetLobbyError(failure.message);
			break;
		case JoinFailureKind::HostMessage:
			form->displayRejectionMessage(failure.message);
			break;
		case JoinFailureKind::Kicked:
			if (!failure.hostMessage.isEmpty())
			{
				form->displayRejectionMessage(failure.hostMessage);
				break;
			}
			form->displayUnableToJoinError(failure.message);
			break;
		default:
			form->displayUnableToJoinError(failure.message);
			break;
	}
	form->callCalcLayout();
}

// MARK: - WzJoiningGameScreen definition

typedef std::function<void (const JoinConnectionDescription& connection)> JoinSuccessHandler;
typedef std::function<void ()> JoinFailureHandler;

struct WzJoiningGameScreen: public W_SCREEN
{
protected:
	WzJoiningGameScreen(): W_SCREEN() {}
	~WzJoiningGameScreen()
	{
		setFocus(nullptr);
	}

public:
	static std::shared_ptr<WzJoiningGameScreen> makeWithLobbyGame(const std::string& lobbyAddress, const std::string& gameId, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc);

	static std::shared_ptr<WzJoiningGameScreen> make(const std::vector<JoinConnectionDescription>& connectionList, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc);

public:
	void closeScreen();

private:
	WzJoiningGameScreen(WzJoiningGameScreen const &) = delete;
	WzJoiningGameScreen &operator =(WzJoiningGameScreen const &) = delete;
};

// MARK: - WzJoiningGameScreen_HandlerRoot

class WzJoiningGameScreen_HandlerRoot : public W_CLICKFORM
{
protected:
	static constexpr int32_t INTERNAL_PADDING = 15;
protected:
	WzJoiningGameScreen_HandlerRoot(const W_FORMINIT *init);
	~WzJoiningGameScreen_HandlerRoot();
	void initialize();
	void recalcLayout();
public:
	// Make with lobby gameId
	static std::shared_ptr<WzJoiningGameScreen_HandlerRoot> makeWithLobbyGame(const std::string& lobbyAddress, const std::string& gameId, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc);

	// Make with connectionList
	static std::shared_ptr<WzJoiningGameScreen_HandlerRoot> make(const std::vector<JoinConnectionDescription>& connectionList, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc);
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void display(int xOffset, int yOffset) override;
	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override
	{
		recalcLayout();
	}

private:
	static std::shared_ptr<WzJoiningGameScreen_HandlerRoot> makeInternal(const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc);

	void handleLobbyErrorResolve(const std::shared_ptr<WIDGET>& lobbyErrorResolveWidget);

	void requestLobbyJoin(std::string lobbyAddress, std::string gameId, optional<netlobby::IPVersion> specificIpVersion = nullopt, std::shared_ptr<netlobby::LobbyErrorResolutionData> lobbyErrorResolutionData = nullptr);
	void handleLobbyRequestJoinResult(const std::string& lobbyAddress, const std::string& gameId, optional<netlobby::IPVersion> specificIpVersion, netlobby::JoinResult result);

	void applyExpectedHostProps();
	void startAttemptingConnections();

	void attemptToOpenConnection(size_t connectionIdx);

	// Process a connection result (to be called from non-main threads)
	// NOTE: Must not lock weakSelf, as the last reference must be released on the main thread
	static void processOpenConnectionResultOnMainThread(const std::weak_ptr<WzJoiningGameScreen_HandlerRoot>& weakSelf, size_t connectionIdx, OpenConnectionResult&& result);

	// Process a connection result - **Only to be called on the main thread**
	void processOpenConnectionResult(size_t connectionIdx, OpenConnectionResult&& result);

	optional<NoiseTransportKeys> readJoinReply(const std::vector<uint8_t>& joinReply, const std::vector<uint8_t>* signature);

	// called from run()
	void processJoining();

	// internal helpers
	void closeConnectionAttempt();
	bool joiningSocketNETsend();
	void handleSuccess();
	void tryNextConnectionOption(size_t connectionIdx, std::error_code ec, const std::string& errorString);

	// displaying status info / state
	void promptForPassword();
	void updateJoiningStatus(JoinStep step, const WzString& statusDescription);
	void handleJoinTimeoutError();

	struct FailureDetails
	{
	protected:
		FailureDetails() {}
	public:
		enum class Source {
			NetLobby,
			Host,
			Other
		};

		static FailureDetails makeFromNetLobbyError(optional<netlobby::IPVersion>, const netlobby::LobbyError& error);
		static FailureDetails makeFromLobbyError(LOBBY_ERROR_TYPES resultCode);
		/// The host refused the password the join started with
		static FailureDetails makeFromRejectedPassword();
		static FailureDetails makeFromInternalError(const WzString& details);
		static FailureDetails makeFromHostRejectionMessage(const WzString& message, LOBBY_ERROR_TYPES resultCode);
		static FailureDetails makeFromMultipleFailureDetails(Source source, const std::vector<FailureDetails>& details);

		WzString getResultMessage() const;
		Source getSource() const;
		JoinFailure toJoinFailure() const;
	private:
		WzString context;
		WzString resultMessage;
		Source source = Source::Other;
		LOBBY_ERROR_TYPES resultCode = ERROR_NOERROR;
	};
	void handleFailure(const FailureDetails& failureDetails);

	struct InternalConnectionInfo
	{
		JoinConnectionDescription conn;
		std::string joinToken;
	};
	std::vector<InternalConnectionInfo> convertLobbyGameDetailsToInternalConnectionList(const netlobby::GameJoinDetails& joinDetails);
	std::vector<InternalConnectionInfo> convertConnectionDescriptionsToInternalConnectionList(const std::vector<JoinConnectionDescription>& connectionList);
	void setConnectionList(std::vector<InternalConnectionInfo> list);

public:
	PIELIGHT backgroundColor = pal_RGBA(0, 0, 0, 80);
	std::function<void ()> onClickedFunc;
	std::function<void ()> onCancelPressed;
private:
	std::vector<InternalConnectionInfo> connectionList;
	WzString playerName;
	PLAYERSTATS playerStats;
	ExpectedHostProperties expectedHostProps;
	optional<RoomCertificate> hostCertificate;
	std::unique_ptr<NoiseKKHandshake> joinHandshake;
	bool asSpectator = false;
	char gamePassword[password_string_size] = {};
	size_t currentConnectionIdx = 0;
	size_t numJoinRedirects = 0;

	JoinSuccessHandler onSuccessFunc;
	JoinFailureHandler onFailureFunc;

	enum class JoiningState
	{
		NeedsLobbyErrorResolve,						// Waiting for user to resolve the error
		FetchingLobbyJoinInfo,						// Waiting for lobby to return join info
		NeedsPassword,								// Waiting for user to enter a password
		AwaitingConnection,							// Waiting for background thread to (hopefully) yield an open connection (socket)
		AwaitingInitialNetcodeHandshakeAck,			// Waiting for response to initial netcode version handshake
		ProcessingJoinMessages,						// Waiting for initial join-related net messages, and responding as needed
		Failure,									// Join attempt failed
		SuccessPendingClose,						// Join attempt was successful - handed off to onSuccessFunc, but still waiting to close display
		Success										// Success
	};
	JoiningState currentJoiningState = JoiningState::AwaitingConnection;

	const char* to_string(JoiningState s);
	const char* to_display_str(JoiningState s);
	const char* to_localized_state_fail_desc(JoiningState s);
	static optional<JoinStep> to_join_step(JoiningState s);

	// state when handling initial connection join
	uint32_t startTime = 0;
	IClientConnection* client_transient_socket = nullptr;
	IConnectionPollGroup* tmp_joining_socket_set = nullptr;
	NETQUEUE tmpJoiningQUEUE = {};
	NetQueuePair *tmpJoiningQueuePair = nullptr;
	char initialAckBuffer[10] = {'\0'};
	size_t usedInitialAckBuffer = 0;
	const size_t expectedInitialAckSize = sizeof(uint32_t);

	std::chrono::steady_clock::time_point timeStarted;
	const std::chrono::milliseconds minimumTimeBeforeAutoClose = std::chrono::milliseconds(300);

	std::shared_ptr<JoinAttemptPresenter> presenter;
	bool passwordSubmitted = false;
};

WzJoiningGameScreen_HandlerRoot::FailureDetails WzJoiningGameScreen_HandlerRoot::FailureDetails::makeFromNetLobbyError(optional<netlobby::IPVersion> ipVer, const netlobby::LobbyError& error)
{
	auto localizedLobbyErrorDescription = netlobby::GetLocalizedLobbyErrorMessage(error);

	auto result = FailureDetails();

	if (ipVer.has_value())
	{
		result.context = netlobby::to_string(ipVer.value());
	}
	result.resultMessage = WzString::format("%s: ", error.errCode.c_str());
	if (localizedLobbyErrorDescription.has_value())
	{
		result.resultMessage += localizedLobbyErrorDescription.value();
	}
	else
	{
		result.resultMessage += WzString::fromUtf8(error.errMessage);
	}

	result.source = Source::NetLobby;
	return result;
}

WzJoiningGameScreen_HandlerRoot::FailureDetails WzJoiningGameScreen_HandlerRoot::FailureDetails::makeFromLobbyError(LOBBY_ERROR_TYPES resultCode)
{
	const char* txt = nullptr;
	switch (resultCode)
	{
	case ERROR_NOERROR:
		break;
	case ERROR_FULL:
		txt = _("Game is full");
		break;
	case ERROR_KICKED:
		txt = _("You were kicked!");
		break;
	case ERROR_WRONGVERSION:
		txt = _("Your game version does not match the host");
		break;
	case ERROR_WRONGDATA:
		txt = _("The host rejected your connection due to invalid data");
		break;
	case ERROR_HOSTDROPPED:
		txt = _("Host has dropped connection!");
		break;
	// error codes not currently used by the host on join:
	case ERROR_UNKNOWNFILEISSUE:
	case ERROR_WRONGPASSWORD:
		ASSERT(false, "Unexpected lobby error from host join: %d", (int)resultCode);
		// fall-through
	case ERROR_CONNECTION:
	default:
		txt = _("Connection Error");
		break;
	}
	auto result = FailureDetails();
	result.resultMessage = txt;
	result.source = Source::Other;
	result.resultCode = resultCode;
	return result;
}

WzJoiningGameScreen_HandlerRoot::FailureDetails WzJoiningGameScreen_HandlerRoot::FailureDetails::makeFromRejectedPassword()
{
	auto result = makeFromLobbyError(ERROR_WRONGDATA);
	result.resultCode = ERROR_WRONGPASSWORD;
	return result;
}

WzJoiningGameScreen_HandlerRoot::FailureDetails WzJoiningGameScreen_HandlerRoot::FailureDetails::makeFromInternalError(const WzString &details)
{
	auto result = FailureDetails();
	result.resultMessage = details;
	result.source = Source::Other;
	return result;
}

WzJoiningGameScreen_HandlerRoot::FailureDetails WzJoiningGameScreen_HandlerRoot::FailureDetails::makeFromHostRejectionMessage(const WzString &message, LOBBY_ERROR_TYPES resultCode)
{
	auto result = FailureDetails();
	result.resultMessage = message;
	result.source = Source::Host;
	result.resultCode = resultCode;
	return result;
}

WzJoiningGameScreen_HandlerRoot::FailureDetails WzJoiningGameScreen_HandlerRoot::FailureDetails::makeFromMultipleFailureDetails(Source source, const std::vector<FailureDetails>& details)
{
	if (details.size() == 1)
	{
		auto result = details.front();
		result.source = source;
		return result;
	}

	// filter duplicates (ignoring context)
	auto filteredDetails = [&]() -> std::vector<FailureDetails> {
		std::vector<FailureDetails> result;
		std::unordered_map<WzString, size_t> seenResultMessageIdxMap;
		for (const auto& item : details)
		{
			auto it = seenResultMessageIdxMap.find(item.resultMessage);
			if (it != seenResultMessageIdxMap.end())
			{
				// already seen - clear the context of the first instance, and skip adding this one
				result[it->second].context.clear();
				continue;
			}
			seenResultMessageIdxMap[item.resultMessage] = result.size();
			result.push_back(item);
		}
		return result;
	}();

	auto result = FailureDetails();
	for (const auto& item : filteredDetails)
	{
		if (!result.resultMessage.isEmpty())
		{
			result.resultMessage.append("\n");
		}
		result.resultMessage.append(item.getResultMessage());
	}
	result.source = source;
	return result;
}

WzString WzJoiningGameScreen_HandlerRoot::FailureDetails::getResultMessage() const
{
	if (context.isEmpty())
	{
		return resultMessage;
	}
	return WzString::format("[%s] ", context.toUtf8().c_str()) + resultMessage;
}

WzJoiningGameScreen_HandlerRoot::FailureDetails::Source WzJoiningGameScreen_HandlerRoot::FailureDetails::getSource() const
{
	return source;
}

JoinFailure WzJoiningGameScreen_HandlerRoot::FailureDetails::toJoinFailure() const
{
	JoinFailure failure;
	failure.message = getResultMessage();
	switch (source)
	{
		case Source::NetLobby:
			failure.kind = JoinFailureKind::LobbyMessage;
			return failure;
		case Source::Host:
			if (resultCode == ERROR_KICKED)
			{
				failure.kind = JoinFailureKind::Kicked;
				failure.hostMessage = resultMessage;
				failure.message = _("You were kicked!");
				return failure;
			}
			failure.kind = JoinFailureKind::HostMessage;
			failure.hostMessage = resultMessage;
			return failure;
		case Source::Other:
			break;
	}
	switch (resultCode)
	{
		case ERROR_FULL:
			failure.kind = JoinFailureKind::GameFull;
			break;
		case ERROR_KICKED:
			failure.kind = JoinFailureKind::Kicked;
			break;
		case ERROR_WRONGVERSION:
			failure.kind = JoinFailureKind::WrongVersion;
			break;
		case ERROR_WRONGPASSWORD:
			failure.kind = JoinFailureKind::WrongPassword;
			break;
		default:
			failure.kind = JoinFailureKind::Other;
			break;
	}
	return failure;
}

WzJoiningGameScreen_HandlerRoot::WzJoiningGameScreen_HandlerRoot(W_FORMINIT const *init)
: W_CLICKFORM(init)
{ }

WzJoiningGameScreen_HandlerRoot::~WzJoiningGameScreen_HandlerRoot()
{
	// close any in-progress connection attempt
	closeConnectionAttempt();
	if (currentJoiningState != JoiningState::SuccessPendingClose && currentJoiningState != JoiningState::Success)
	{
		NETsessionsEndRoom();
	}
	currentJoiningState = JoiningState::Failure;
}

static optional<netlobby::IPVersion> knownAvailableConnectionTypesToIPVersion(const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes)
{
	if (!pKnownAvailableConnectionTypes)
	{
		if (war_getLobbyDisableIPv6())
		{
			// IPv6 disabled, so just return IPv4
			return netlobby::IPVersion::IPv4;
		}
		return nullopt;
	}

	bool hasIPv4 = false;
	bool hasIPv6 = false;
	bool hasIPUnspecified = false;
	for (const auto& ct : *pKnownAvailableConnectionTypes)
	{
		if (!ct.ipVersion.has_value())
		{
			hasIPUnspecified = true;
		}
		else
		{
			switch (ct.ipVersion.value())
			{
				case netlobby::IPVersion::IPv4:
					hasIPv4 = true;
					break;
				case netlobby::IPVersion::IPv6:
					hasIPv6 = true;
					break;
			}
		}
	}

	if (hasIPUnspecified)
	{
		if (war_getLobbyDisableIPv6())
		{
			// IPv6 disabled, so just return IPv4
			return netlobby::IPVersion::IPv4;
		}
		return nullopt;
	}
	if (hasIPv4 && !hasIPv6)
	{
		return netlobby::IPVersion::IPv4;
	}
	if (!hasIPv4 && hasIPv6)
	{
		return netlobby::IPVersion::IPv6;
	}

	// in case both IPv4 and IPv6 are available...
	if (war_getLobbyDisableIPv6())
	{
		// IPv6 disabled, so just return IPv4
		return netlobby::IPVersion::IPv4;
	}
	return nullopt;
}

std::shared_ptr<WzJoiningGameScreen_HandlerRoot> WzJoiningGameScreen_HandlerRoot::makeWithLobbyGame(const std::string& lobbyAddress, const std::string& gameId, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc)
{
	auto widget = makeInternal(playerName, playerStats, asSpectator, expectedHostProps, presenter, onSuccessFunc, onFailureFunc);
	widget->requestLobbyJoin(lobbyAddress, gameId, knownAvailableConnectionTypesToIPVersion(pKnownAvailableConnectionTypes));

	return widget;
}

void WzJoiningGameScreen_HandlerRoot::requestLobbyJoin(std::string lobbyAddress, std::string gameId, optional<netlobby::IPVersion> specificIpVersion, std::shared_ptr<netlobby::LobbyErrorResolutionData> lobbyErrorResolutionData)
{
	currentJoiningState = JoiningState::FetchingLobbyJoinInfo;

	// Kick off fetching lobby join info & update progress display
	updateJoiningStatus(JoinStep::GatheringDetails, _("Gathering connection details"));

	auto debugStr = astringf("Gathering connection details (lobby gameId: %s)", gameId.c_str());
	if (specificIpVersion.has_value())
	{
		debugStr += astringf(" (%s)", netlobby::to_string(specificIpVersion.value()));
	}
	else
	{
		debugStr += " (ip4 + ip6)";
	}
	debug(LOG_INFO, "%s", debugStr.c_str());

	auto weakSelf = std::weak_ptr<WzJoiningGameScreen_HandlerRoot>(std::dynamic_pointer_cast<WzJoiningGameScreen_HandlerRoot>(shared_from_this()));
	netlobby::RequestJoinDetails(lobbyAddress, gameId, playerName, playerStats.identity, asSpectator,
	[weakSelf, lobbyAddress, gameId, specificIpVersion](netlobby::JoinResult result) {
		// Handle request join result
		auto strongSelf = weakSelf.lock();
		if (!strongSelf)
		{
			// background thread ultimately returned after the requester has gone away (join was cancelled?) - just return
			return;
		}
		strongSelf->handleLobbyRequestJoinResult(lobbyAddress, gameId, specificIpVersion, result);
	}, specificIpVersion, lobbyErrorResolutionData);
}

static const char* to_display_string(netlobby::RequestJoinDetailsResults::ConnectivityFailureType failureType)
{
	switch (failureType)
	{
		case netlobby::RequestJoinDetailsResults::ConnectivityFailureType::ERR_COULD_NOT_CONNECT:
			return _("Could Not Connect");
		case netlobby::RequestJoinDetailsResults::ConnectivityFailureType::ERR_TIMEOUT:
			return _("Timeout");
		case netlobby::RequestJoinDetailsResults::ConnectivityFailureType::ERR_OTHER:
			return _("Error");
	}
	return "Unknown error";
}

static optional<JoinConnectionDescription::JoinConnectionType> lobby_connection_method_to_join_connection_type(netlobby::ConnectionMethod method)
{
	switch (method)
	{
		case netlobby::ConnectionMethod::TCP_DIRECT:
			return JoinConnectionDescription::JoinConnectionType::TCP_DIRECT;
		case netlobby::ConnectionMethod::GNS_DIRECT:
#ifdef WZ_GNS_NETWORK_BACKEND_ENABLED
			return JoinConnectionDescription::JoinConnectionType::GNS_DIRECT;
#else
			return nullopt;
#endif
	}
	return nullopt; // silence compiler warning
}

static optional<JoinConnectionDescription> ConvertToJoinConnectionDescription(const netlobby::ConnectionInfo& conn)
{
	ASSERT_OR_RETURN(nullopt, !conn.host.empty(), "Missing host");

	auto tOpt = lobby_connection_method_to_join_connection_type(conn.type.method);
	if (!tOpt.has_value())
	{
		// Unsupported connection type
		return nullopt;
	}
	return JoinConnectionDescription(tOpt.value(), conn.host, conn.port);
}

std::vector<WzJoiningGameScreen_HandlerRoot::InternalConnectionInfo> WzJoiningGameScreen_HandlerRoot::convertLobbyGameDetailsToInternalConnectionList(const netlobby::GameJoinDetails& joinDetails)
{
	ASSERT_OR_RETURN({}, joinDetails.connections.size() == joinDetails.joinTokens.size(), "Not the same number of connections (%zu) and join info (%zu)", joinDetails.connections.size(), joinDetails.joinTokens.size());

	std::vector<WzJoiningGameScreen_HandlerRoot::InternalConnectionInfo> result;
	for (size_t i = 0; i < joinDetails.connections.size(); ++i)
	{
		auto optConvertedJoinConnDesc = ConvertToJoinConnectionDescription(joinDetails.connections[i]);
		if (!optConvertedJoinConnDesc.has_value())
		{
			continue;
		}
		result.push_back({optConvertedJoinConnDesc.value(), joinDetails.joinTokens[i]});
	}

	return result;
}

std::vector<WzJoiningGameScreen_HandlerRoot::InternalConnectionInfo> WzJoiningGameScreen_HandlerRoot::convertConnectionDescriptionsToInternalConnectionList(const std::vector<JoinConnectionDescription>& newConnectionList)
{
	std::vector<WzJoiningGameScreen_HandlerRoot::InternalConnectionInfo> result;
	for (size_t i = 0; i < newConnectionList.size(); ++i)
	{
		result.push_back({newConnectionList[i], ""});
	}

	return result;
}

void WzJoiningGameScreen_HandlerRoot::setConnectionList(std::vector<InternalConnectionInfo> newConnectionList)
{
	// sort the connection list by user prefs
	if (newConnectionList.size() > 1)
	{
		// sort the list, based on NETgetJoinPreferenceIPv6
		// preserve the original relative order amongst each class of IPv4/IPv6 addresses
		bool bSortIPv6First = NETgetJoinPreferenceIPv6();
		std::stable_sort(newConnectionList.begin(), newConnectionList.end(), [bSortIPv6First](const InternalConnectionInfo& a, const InternalConnectionInfo& b) -> bool {
			bool a_isIPv6 = a.conn.host.find(":") != std::string::npos; // this is a very simplistic test - if the host contains ":" we treat it as IPv6
			bool b_isIPv6 = b.conn.host.find(":") != std::string::npos;
			return (bSortIPv6First) ? (a_isIPv6 && !b_isIPv6) : (!a_isIPv6 && b_isIPv6);
		});
	}

	connectionList = newConnectionList;
}

void WzJoiningGameScreen_HandlerRoot::handleLobbyErrorResolve(const std::shared_ptr<WIDGET>& lobbyErrorResolveWidget)
{
	ASSERT(lobbyErrorResolveWidget != nullptr, "Null lobbyErrorResolveWidget");

	// Transition to NeedsLobbyErrorResolve state
	currentJoiningState = JoiningState::NeedsLobbyErrorResolve;

	debug(LOG_NET, "The host has requested additional verification");
	presenter->joinNeedsLobbyErrorResolve(lobbyErrorResolveWidget);
}

void WzJoiningGameScreen_HandlerRoot::handleLobbyRequestJoinResult(const std::string& lobbyAddress, const std::string& gameId, optional<netlobby::IPVersion> specificIpVersion, netlobby::JoinResult result)
{
	if (!result.has_value())
	{
		handleFailure(FailureDetails::makeFromNetLobbyError(nullopt, result.error()));
		return;
	}

	const auto& results = result.value();

	auto convertedJoinDetails = convertLobbyGameDetailsToInternalConnectionList(results.joinDetails);

	std::vector<FailureDetails> failureDetails;
	bool hasResolvableLobbyError = false;
	for (const auto& err : results.errors)
	{
		std::visit(overloaded{
			[&](const netlobby::RequestJoinDetailsResults::ConnectivityFailure& arg) {
				// TODO: Handle connectivityErrors (if no IPv6, but there *is* IPv4, for example, can avoid trying to request IPv6 for future joins this session?)
				if (err.first == netlobby::IPVersion::IPv6)
				{
					if (results.errors.count(netlobby::IPVersion::IPv4) == 0 && !results.joinDetails.connections.empty())
					{
						// There was an IPv6 connectivity issue, but IPv4 was fine
						// TODO: Suppress future lookups of IPv6 connectivity to avoid future delays
					}
				}
				auto errStr = WzString::format("[%s] %s: %s", netlobby::to_string(err.first), to_display_string(arg.type), arg.details.c_str());
				failureDetails.push_back(FailureDetails::makeFromInternalError(errStr));
			},
			[&](const netlobby::LobbyError& arg) {
				debug(LOG_NET, "%s: %s", arg.errCode.c_str(), arg.errMessage.c_str());
				// Check for resolvable lobby errors
				hasResolvableLobbyError = hasResolvableLobbyError || arg.isResolvableLobbyError();
				failureDetails.push_back(FailureDetails::makeFromNetLobbyError(err.first, arg));
			}
		}, err.second);
	}

	if (hasResolvableLobbyError)
	{
		// If there are *any* resolvable lobby error(s), prefer resolving that / those before attempting to join
		// (since they might be preventing full retrieval of join details)

		// Find first resolvable lobby error for which a resolve widget can be generated
		auto weakSelf = std::weak_ptr<WzJoiningGameScreen_HandlerRoot>(std::dynamic_pointer_cast<WzJoiningGameScreen_HandlerRoot>(shared_from_this()));
		std::shared_ptr<WIDGET> lobbyErrorResolveWidget;
		for (const auto& err : results.errors)
		{
			try
			{
				const auto& arg = std::get<netlobby::LobbyError>(err.second);
				if (!lobbyErrorResolveWidget)
				{
					std::string lobbyAddressCopy = lobbyAddress;
					std::string gameIdCopy = gameId;
					lobbyErrorResolveWidget = netlobby::GetLobbyErrorResolveWidget(arg, [weakSelf, lobbyAddressCopy, gameIdCopy, specificIpVersion](std::shared_ptr<netlobby::LobbyErrorResolutionData> resolutionData) {
						auto strongSelf = weakSelf.lock();
						ASSERT_OR_RETURN(, strongSelf != nullptr, "No parent form?");
						strongSelf->requestLobbyJoin(lobbyAddressCopy, gameIdCopy, specificIpVersion, resolutionData);
					});
				}
			}
			catch (const std::bad_variant_access&)
			{
				continue;
			}
		}

		if (lobbyErrorResolveWidget)
		{
			handleLobbyErrorResolve(lobbyErrorResolveWidget);
			return;
		}
		else
		{
			debug(LOG_LOBBY, "Have resolvable lobby error, but unable to create widget to resolve it - skipping");
		}
	}

	if (convertedJoinDetails.empty())
	{
		// If no connections returned, presumably there were errors?
		if (!results.errors.empty())
		{
			// No connections, but there were error(s) - just display those
			handleFailure(FailureDetails::makeFromMultipleFailureDetails(FailureDetails::Source::NetLobby, failureDetails));
		}
		else
		{
			// No connections, but no errors fetching connections
			//
			// Game may have disappeared from lobby, or stopped hosting,
			// or this copy of WZ might not be compiled with support for all connection types.
			//
			// In any case, treat as "Can't connect" state
			handleFailure(FailureDetails::makeFromInternalError(_("No supported connection details")));
		}
		return;
	}

	setConnectionList(convertedJoinDetails);
	startAttemptingConnections();
}

std::shared_ptr<WzJoiningGameScreen_HandlerRoot> WzJoiningGameScreen_HandlerRoot::make(const std::vector<JoinConnectionDescription>& connectionList, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc)
{
	auto widget = makeInternal(playerName, playerStats, asSpectator, expectedHostProps, presenter, onSuccessFunc, onFailureFunc);
	widget->setConnectionList(widget->convertConnectionDescriptionsToInternalConnectionList(connectionList));

	widget->startAttemptingConnections();
	return widget;
}

std::shared_ptr<WzJoiningGameScreen_HandlerRoot> WzJoiningGameScreen_HandlerRoot::makeInternal(const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc)
{
	W_FORMINIT sInit;
	sInit.id = 0;
	sInit.style = WFORM_PLAIN | WFORM_CLICKABLE;
	sInit.x = 0;
	sInit.y = 0;
	sInit.width = screenWidth - 1;
	sInit.height = screenHeight - 1;
	sInit.calcLayout = LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(0, 0, screenWidth, screenHeight);
	});

	class make_shared_enabler: public WzJoiningGameScreen_HandlerRoot
	{
	public:
		make_shared_enabler(const W_FORMINIT *init) : WzJoiningGameScreen_HandlerRoot(init) {}
	};
	auto widget = std::make_shared<make_shared_enabler>(&sInit);
	widget->playerName = playerName;
	widget->playerStats = playerStats;
	widget->asSpectator = asSpectator;
	widget->expectedHostProps = expectedHostProps;
	widget->onSuccessFunc = onSuccessFunc;
	widget->onFailureFunc = onFailureFunc;
	widget->presenter = presenter ? presenter : std::make_shared<WzJoiningStatusPresenter>();

	widget->initialize();
	return widget;
}

void WzJoiningGameScreen_HandlerRoot::applyExpectedHostProps()
{
	if (expectedHostProps.gamePassword.has_value())
	{
		sstrcpy(gamePassword, expectedHostProps.gamePassword.value().c_str());
	}
}

void WzJoiningGameScreen_HandlerRoot::initialize()
{
	timeStarted = std::chrono::steady_clock::now();

	applyExpectedHostProps();

	backgroundColor = presenter->backdropColor();
	presenter->attach(*this);

	recalcLayout();
}

void WzJoiningGameScreen_HandlerRoot::startAttemptingConnections()
{
	// Kick-off the initial connection attempt
	if (connectionList.empty())
	{
		debug(LOG_ERROR, "No connections to try");
		handleFailure(FailureDetails::makeFromInternalError(_("No connections available")));
		return;
	}

	ASSERT_OR_RETURN(, currentJoiningState == JoiningState::AwaitingConnection || currentJoiningState == JoiningState::NeedsPassword || currentJoiningState == JoiningState::FetchingLobbyJoinInfo, "Unexpected joining state: %d", (int)currentJoiningState);
	currentJoiningState = JoiningState::AwaitingConnection;

	attemptToOpenConnection(0);
}

void WzJoiningGameScreen_HandlerRoot::handleSuccess()
{
	currentJoiningState = JoiningState::SuccessPendingClose;
	updateJoiningStatus(JoinStep::Synchronizing, _("Synchronizing data with host ..."));
	ASSERT_OR_RETURN(, onSuccessFunc != nullptr, "Missing success handler!");
	const auto& connDesc = connectionList[currentConnectionIdx];
	onSuccessFunc(connDesc.conn);
}

void WzJoiningGameScreen_HandlerRoot::promptForPassword()
{
	currentJoiningState = JoiningState::NeedsPassword;

	auto weakSelf = std::weak_ptr<WzJoiningGameScreen_HandlerRoot>(std::dynamic_pointer_cast<WzJoiningGameScreen_HandlerRoot>(shared_from_this()));
	presenter->joinNeedsPassword(passwordSubmitted, [weakSelf](const WzString &newPassword) {
		widgScheduleTask([weakSelf, newPassword]() {
			auto strongSelf = weakSelf.lock();
			ASSERT_OR_RETURN(, strongSelf != nullptr, "No parent form?");
			ASSERT_OR_RETURN(, strongSelf->currentJoiningState == JoiningState::NeedsPassword, "Unexpected state");
			sstrcpy(strongSelf->gamePassword, newPassword.toUtf8().c_str());
			strongSelf->passwordSubmitted = true;
			// re-attempt join with last used connection
			strongSelf->attemptToOpenConnection(strongSelf->currentConnectionIdx);
		});
	});
}

void WzJoiningGameScreen_HandlerRoot::updateJoiningStatus(JoinStep step, const WzString& statusDescription)
{
	if (!statusDescription.isEmpty())
	{
		debug(LOG_NET, "%s", statusDescription.toUtf8().c_str());
	}
	presenter->joinStepReached(step, statusDescription);
}

const char* WzJoiningGameScreen_HandlerRoot::to_string(JoiningState s)
{
	switch (s) {
		case JoiningState::NeedsLobbyErrorResolve: return "NeedsLobbyErrorResolve";
		case JoiningState::FetchingLobbyJoinInfo: return "FetchingJoinInfo";
		case JoiningState::NeedsPassword: return "NeedsPassword";
		case JoiningState::AwaitingConnection: return "AwaitingConnection";
		case JoiningState::AwaitingInitialNetcodeHandshakeAck: return "AwaitingInitialNetcodeHandshakeAck";
		case JoiningState::ProcessingJoinMessages: return "ProcessingJoinMessages";
		case JoiningState::Failure: return "Failure";
		case JoiningState::SuccessPendingClose: return "SuccessPendingClose";
		case JoiningState::Success: return "Success";
	}
	return ""; // silence compiler warning
}

const char* WzJoiningGameScreen_HandlerRoot::to_display_str(JoiningState s)
{
	switch (s) {
		case JoiningState::NeedsLobbyErrorResolve: return "NeedsLobbyErrorResolve";
		case JoiningState::FetchingLobbyJoinInfo: return "FetchingJoinInfo";
		case JoiningState::NeedsPassword: return "NeedsPassword";
		case JoiningState::AwaitingConnection: return "PendingConnect";
		case JoiningState::AwaitingInitialNetcodeHandshakeAck: return "NetcodeHandshake";
		case JoiningState::ProcessingJoinMessages: return "ProcessingJoin";
		case JoiningState::Failure: return "Failure";
		case JoiningState::SuccessPendingClose: return "SuccessPendingClose";
		case JoiningState::Success: return "Success";
	}
	return ""; // silence compiler warning
}

const char* WzJoiningGameScreen_HandlerRoot::to_localized_state_fail_desc(JoiningState s)
{
	switch (s) {
		case JoiningState::NeedsLobbyErrorResolve:
			return _("Waiting for lobby error resolution");
		case JoiningState::FetchingLobbyJoinInfo:
			return _("Waiting for join info");
		case JoiningState::NeedsPassword:
			return _("Waiting for correct join password");
		case JoiningState::AwaitingConnection:
			return _("Attempting to connect");
		case JoiningState::AwaitingInitialNetcodeHandshakeAck:
			return _("Establishing connection handshake");
		case JoiningState::ProcessingJoinMessages:
			return _("Coordinating join with host");
		case JoiningState::Failure:
			return _("Join attempt failed");
		case JoiningState::SuccessPendingClose:
		case JoiningState::Success:
			return "";
	}
	return ""; // silence compiler warning
}

optional<JoinStep> WzJoiningGameScreen_HandlerRoot::to_join_step(JoiningState s)
{
	switch (s) {
		case JoiningState::NeedsLobbyErrorResolve:
		case JoiningState::FetchingLobbyJoinInfo:
			return JoinStep::GatheringDetails;
		case JoiningState::AwaitingConnection:
			return JoinStep::Connecting;
		case JoiningState::AwaitingInitialNetcodeHandshakeAck:
			return JoinStep::Handshake;
		case JoiningState::NeedsPassword:
		case JoiningState::ProcessingJoinMessages:
			return JoinStep::RequestingJoin;
		case JoiningState::SuccessPendingClose:
		case JoiningState::Success:
			return JoinStep::Synchronizing;
		case JoiningState::Failure:
			return nullopt;
	}
	return nullopt; // silence compiler warning
}

void WzJoiningGameScreen_HandlerRoot::handleJoinTimeoutError()
{
	debug(LOG_INFO, "Failed to join with timeout, state: %s", to_string(currentJoiningState));

	WzString timeoutErrorDetails = _("Host did not respond before timeout");
	timeoutErrorDetails += "\n";
	WzString localizedJoinStateDesc = to_localized_state_fail_desc(currentJoiningState);
	if (!localizedJoinStateDesc.isEmpty())
	{
		timeoutErrorDetails += WzString::format(_("Failed at: [%s] - %s"), to_display_str(currentJoiningState), localizedJoinStateDesc.toUtf8().c_str());
	}
	else
	{
		timeoutErrorDetails += WzString::format(_("Failed at: [%s]"), to_display_str(currentJoiningState));
	}

	JoinFailure failure;
	failure.kind = JoinFailureKind::Timeout;
	failure.message = timeoutErrorDetails;
	failure.failedAt = to_join_step(currentJoiningState);
	failure.failedAtDescription = localizedJoinStateDesc;

	currentJoiningState = JoiningState::Failure;
	NETsessionsEndRoom();

	presenter->joinFailed(failure);

	if (onFailureFunc)
	{
		onFailureFunc();
	}

	ActivityManager::instance().joinGameFailed();
}

void WzJoiningGameScreen_HandlerRoot::handleFailure(const FailureDetails& failureDetails)
{
	currentJoiningState = JoiningState::Failure;
	NETsessionsEndRoom();

	WzString failureResultMessage = failureDetails.getResultMessage();
	debug(LOG_INFO, "Failed to join with error: %s", failureResultMessage.toUtf8().c_str());

	presenter->joinFailed(failureDetails.toJoinFailure());

	if (onFailureFunc)
	{
		onFailureFunc();
	}

	ActivityManager::instance().joinGameFailed();
}

void WzJoiningGameScreen_HandlerRoot::recalcLayout()
{
	presenter->relayout();
}

void WzJoiningGameScreen_HandlerRoot::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	if (onClickedFunc)
	{
		onClickedFunc();
	}
}

void WzJoiningGameScreen_HandlerRoot::display(int xOffset, int yOffset)
{
	if (!visible())
	{
		return; // skip if hidden
	}

	if (backgroundColor.isTransparent())
	{
		return;
	}

	int x0 = x() + xOffset;
	int y0 = y() + yOffset;

	// draw background over everything
	pie_UniTransBoxFill(x0, y0, x0 + width(), y0 + height(), backgroundColor);
}

void WzJoiningGameScreen_HandlerRoot::run(W_CONTEXT *psContext)
{
	if (keyPressed(KEY_ESC))
	{
		// while this is displayed, clear the input buffer
		// (ensuring that subsequent screens / the main screen do not get the input to handle)
		inputLoseFocus();

		if (onCancelPressed)
		{
			onCancelPressed();
		}
		return;
	}

	// while this is displayed, clear the input buffer
	// (ensuring that subsequent screens / the main screen do not get the input to handle)
	inputLoseFocus();

	processJoining();
}

void WzJoiningGameScreen_HandlerRoot::processOpenConnectionResultOnMainThread(const std::weak_ptr<WzJoiningGameScreen_HandlerRoot>& weakSelf, size_t connectionIdx, OpenConnectionResult&& result)
{
	// Work around the fact that we need to copy a move-only type into the lambda (which is stored as a std::function)
	auto pResult = std::make_unique<OpenConnectionResult>(std::move(result));
	auto ppResult = std::make_shared<std::unique_ptr<OpenConnectionResult>>(std::move(pResult));

	wzAsyncExecOnMainThread([weakSelf, connectionIdx, ppResult]() mutable {
		auto strongSelf = weakSelf.lock();
		if (!strongSelf)
		{
			// background thread ultimately returned after the requester has gone away - just return
			return;
		}
		strongSelf->processOpenConnectionResult(connectionIdx, std::move(**ppResult));
	});
}

static ConnectionProviderType toConnectionProviderType(JoinConnectionDescription::JoinConnectionType ct)
{
	switch (ct)
	{
	case JoinConnectionDescription::JoinConnectionType::TCP_DIRECT:
		return ConnectionProviderType::TCP_DIRECT;
#ifdef WZ_GNS_NETWORK_BACKEND_ENABLED
	case JoinConnectionDescription::JoinConnectionType::GNS_DIRECT:
		return ConnectionProviderType::GNS_DIRECT;
#endif
	}
	throw std::runtime_error(astringf("Invalid join connection type: %d", static_cast<int>(ct))); // prevent GCC warning
}

void WzJoiningGameScreen_HandlerRoot::tryNextConnectionOption(size_t connectionIdx, std::error_code ec, const std::string& errorString)
{
	if ((connectionIdx + 1) < connectionList.size())
	{
		// try the next connection
		closeConnectionAttempt();
		currentJoiningState = JoiningState::AwaitingConnection;
		attemptToOpenConnection(++connectionIdx);
	}
	else if (ec == std::errc::timed_out)
	{
		handleJoinTimeoutError();
	}
	else
	{
		debug(LOG_ERROR, "%s", errorString.c_str());
		// Done trying connections - all failed
		const auto sockErrorMsg = ec.message();
		auto localizedError = astringf(_("Failed to open connection: [%d] %s"), ec.value(), sockErrorMsg.c_str());
		handleFailure(FailureDetails::makeFromInternalError(WzString::fromUtf8(localizedError)));
	}
}

void WzJoiningGameScreen_HandlerRoot::processOpenConnectionResult(size_t connectionIdx, OpenConnectionResult&& result)
{
	ASSERT_OR_RETURN(, currentJoiningState == JoiningState::AwaitingConnection, "Not awaiting connection? (Ignoring)");
	ASSERT_OR_RETURN(, connectionIdx == currentConnectionIdx, "Received result for connection %zu, but should be processing: %zu", connectionIdx, currentConnectionIdx);

	if (result.hasError())
	{
		tryNextConnectionOption(connectionIdx, result.errorCode.value(), result.errorString);
		return;
	}

	// take ownership of the socket
	client_transient_socket = result.open_socket.release();

	if (NETgetEnableTCPNoDelay())
	{
		// Disable use of Nagle Algorithm for the TCP socket (i.e. enable TCP_NODELAY option in case of TCP transport)
		client_transient_socket->useNagleAlgorithm(false);
	}

	// Send initial connection data: NETCODE_VERSION_MAJOR and NETCODE_VERSION_MINOR
	char buffer[sizeof(int32_t) * 2] = { 0 };
	char *p_buffer = buffer;
	auto pushu32 = [&](uint32_t value) {
		uint32_t swapped = wz_htonl(value);
		memcpy(p_buffer, &swapped, sizeof(swapped));
		p_buffer += sizeof(swapped);
	};
	pushu32(NETGetMajorVersion());
	pushu32(NETGetMinorVersion());

	const auto writeResult = client_transient_socket->writeAll(buffer, sizeof(buffer), nullptr);
	if (!writeResult.has_value())
	{
		const auto writeErrMsg = writeResult.error().message();
		debug(LOG_ERROR, "Couldn't send my version: %s", writeErrMsg.c_str());
		closeConnectionAttempt();
		tryNextConnectionOption(connectionIdx, writeResult.error(), "Couldn't send the netcode version to the host");
		return;
	}

	auto connProvider = ConnectionProviderRegistry::Instance().Get(toConnectionProviderType(connectionList[connectionIdx].conn.type));
	tmp_joining_socket_set = connProvider->newConnectionPollGroup();
	if (tmp_joining_socket_set == nullptr)
	{
		debug(LOG_ERROR, "Cannot create socket set - out of memory?");
		closeConnectionAttempt();
		tryNextConnectionOption(connectionIdx, std::make_error_code(std::errc::not_enough_memory), "Cannot create socket set");
		return;
	}
	debug(LOG_NET, "Created socket_set %p", static_cast<void *>(tmp_joining_socket_set));

	// `client_transient_socket` is used to talk to host machine
	tmp_joining_socket_set->add(client_transient_socket);

	// Create temporary NETQUEUE
	auto NETnetJoinTmpQueue = [&]()
	{
		NETQUEUE ret;
		NetQueuePair **queue = &tmpJoiningQueuePair;
		ret.queue = queue;
		ret.isPair = true;
		ret.index = NET_HOST_ONLY;
		ret.queueType = QUEUE_TRANSIENT_JOIN;
		ret.exclude = NET_NO_EXCLUDE;
		return ret;
	};
	tmpJoiningQUEUE = NETnetJoinTmpQueue();
	NETinitQueue(tmpJoiningQUEUE);

	// transition to next internal state, handling responses in processJoining()
	currentJoiningState = JoiningState::AwaitingInitialNetcodeHandshakeAck;
	startTime = wzGetTicks();
	updateJoiningStatus(JoinStep::Handshake, WzString());
}

void WzJoiningGameScreen_HandlerRoot::attemptToOpenConnection(size_t connectionIdx)
{
	ASSERT_OR_RETURN(, connectionIdx < connectionList.size(), "Invalid connectionIdx: %zu", connectionIdx);
	ASSERT_OR_RETURN(, currentJoiningState == JoiningState::AwaitingConnection || currentJoiningState == JoiningState::NeedsPassword, "Unexpected joining state: %d", (int)currentJoiningState);
	currentJoiningState = JoiningState::AwaitingConnection;
	currentConnectionIdx = connectionIdx;
	JoinConnectionDescription& description = connectionList[connectionIdx].conn;
	if (description.port == 0)
	{
		description.port = NETgetGameserverPort(); // use default configured port
	}
	auto weakSelf = std::weak_ptr<WzJoiningGameScreen_HandlerRoot>(std::dynamic_pointer_cast<WzJoiningGameScreen_HandlerRoot>(shared_from_this()));

	constexpr std::chrono::milliseconds CLIENT_OPEN_ASYNC_TIMEOUT{ 15000 }; // Default timeout of 15s

	// Reset any prior networking state before trying to connect
	NETshutdown();

	const auto ct = toConnectionProviderType(description.type);
	NETinit(ct);
	auto connProvider = ConnectionProviderRegistry::Instance().Get(ct);
	connProvider->openClientConnectionAsync(description.host, description.port, CLIENT_OPEN_ASYNC_TIMEOUT,
		[weakSelf, connectionIdx](OpenConnectionResult&& result) {
		processOpenConnectionResultOnMainThread(weakSelf, connectionIdx, std::move(result));
	});
	updateJoiningStatus(JoinStep::Connecting, _("Establishing connection with host"));
}

bool WzJoiningGameScreen_HandlerRoot::joiningSocketNETsend()
{
	NetQueue *queue = &tmpJoiningQueuePair->send;
	const NetMessage& message = queue->getMessageForNet();
	const auto& rawData = message.rawData();
	ssize_t rawLen = rawData.size();
	uint8_t msgType = message.type();

	size_t compressedRawLen = 0;
	const auto writeResult = client_transient_socket->writeAll(rawData.data(), rawLen, &compressedRawLen);
	queue->popMessageForNet();
	if (writeResult.has_value())
	{
		// success writing to socket
		debug(LOG_NET, "Wrote initial message to socket to host");
	}
	else
	{
		const auto writeErrMsg = writeResult.error().message();
		// Write error, most likely host disconnect.
		debug(LOG_ERROR, "Failed to send message (type: %" PRIu8 ", rawLen: %zu, compressedRawLen: %zu) to host: %s", msgType, rawLen, compressedRawLen, writeErrMsg.c_str());
		return false;
	}
	ASSERT(queue->numMessagesForNet() == 0, "Queue not empty (%u messages remaining).", queue->numMessagesForNet());
	// Make sure the message was completely sent.
	if (!client_transient_socket->flush(nullptr).has_value())
	{
		return false;
	}
	return true;
}

void WzJoiningGameScreen_HandlerRoot::closeConnectionAttempt()
{
	if (client_transient_socket)
	{
		if (tmp_joining_socket_set)
		{
			tmp_joining_socket_set->remove(client_transient_socket);
		}
		client_transient_socket->close();
		client_transient_socket = nullptr;
	}
	if (tmp_joining_socket_set)
	{
		delete tmp_joining_socket_set;
		tmp_joining_socket_set = nullptr;
	}
	if (tmpJoiningQueuePair)
	{
		delete tmpJoiningQueuePair;
		tmpJoiningQueuePair = nullptr;
	}
	initialAckBuffer[0] = '\0';
	usedInitialAckBuffer = 0;
}

optional<NoiseTransportKeys> WzJoiningGameScreen_HandlerRoot::readJoinReply(const std::vector<uint8_t>& joinReply, const std::vector<uint8_t>* signature)
{
	if (!joinHandshake || !hostCertificate.has_value())
	{
		debug(LOG_ERROR, "Unexpected join reply!");
		return nullopt;
	}

	// The reply proves the host holds the room key of its certificate, and \p signature that its identity signed
	// the handshake
	auto payload = joinHandshake->readMessage(joinReply);
	if (!payload.has_value() || !payload->empty() || !joinHandshake->complete()
		|| (signature && !checkRoomSignature(hostCertificate->identity, roomSessionJoinReplyMessage(joinHandshake->handshakeHash()), *signature)))
	{
		debug(LOG_ERROR, "Unable to verify the host's join reply!");
		joinHandshake.reset();
		return nullopt;
	}
	NoiseTransportKeys keys = joinHandshake->split();
	joinHandshake.reset();
	return keys;
}

void WzJoiningGameScreen_HandlerRoot::processJoining()
{
	if (currentJoiningState == JoiningState::Success)
	{
		return;
	}
	if (currentJoiningState == JoiningState::SuccessPendingClose)
	{
		// close the joining screen after a minimum duration has passed from when it opened (to prevent a "flickering" effect)
		auto timePassed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - timeStarted);
		if (timePassed >= minimumTimeBeforeAutoClose)
		{
			currentJoiningState = JoiningState::Success;
			shutdownJoiningAttemptInternal(screenPointer.lock());
		}
		return;
	}
	if (currentJoiningState == JoiningState::NeedsLobbyErrorResolve)
	{
		// waiting for user to resolve the error
		return;
	}
	if (currentJoiningState == JoiningState::FetchingLobbyJoinInfo)
	{
		// waiting for lobby to return join info
		return;
	}
	if (currentJoiningState == JoiningState::NeedsPassword)
	{
		// waiting for user to enter + submit password
		return;
	}
	if (currentJoiningState == JoiningState::AwaitingConnection || currentJoiningState == JoiningState::Failure)
	{
		// nothing much to do until background thread hands over a connection
		return;
	}

	if (client_transient_socket == nullptr)
	{
		// internal error - client_transient_socket should be valid
		closeConnectionAttempt();
		handleFailure(FailureDetails::makeFromInternalError(_("An internal error occurred"))); // internal error
		return;
	}

	if ((unsigned)wzGetTicks() - startTime > HOST_RESPONSE_TIMEOUT)
	{
		// exceeded timeout
		closeConnectionAttempt();
		tryNextConnectionOption(currentConnectionIdx, make_network_error_code(ETIMEDOUT), "Timeout while waiting for host to respond");
		return;
	}

	// Handling JoiningStatus::AwaitingInitialNetcodeHandshakeAck
	if (currentJoiningState == JoiningState::AwaitingInitialNetcodeHandshakeAck)
	{
		// read in data, if we have it
		if (tmp_joining_socket_set->checkConnectionsReadable(NET_READ_TIMEOUT).value_or(0) > 0)
		{
			if (!client_transient_socket->readReady())
			{
				return; // wait for next check
			}

			char *p_buffer = initialAckBuffer;
			const auto readResult = client_transient_socket->readNoInt(p_buffer + usedInitialAckBuffer,
				expectedInitialAckSize - usedInitialAckBuffer,
				nullptr);
			if (readResult.has_value())
			{
				usedInitialAckBuffer += static_cast<size_t>(readResult.value());
			}

			if (usedInitialAckBuffer >= expectedInitialAckSize)
			{
				uint32_t result = ERROR_CONNECTION;
				memcpy(&result, initialAckBuffer, sizeof(result));
				result = wz_ntohl(result);
				if (result != ERROR_NOERROR)
				{
					debug(LOG_ERROR, "Received error %d", result);

					closeConnectionAttempt();

					if (result == ERROR_WRONGPASSWORD)
					{
						// We didn't send a password yet, so this is an invalid response - just treat as a generic failure
						result = ERROR_CONNECTION;
					}
					if (result == ERROR_INVALID)
					{
						// Not expected to be sent by hosts on join, map to generic failure
						result = ERROR_CONNECTION;
					}
					handleFailure(FailureDetails::makeFromLobbyError((LOBBY_ERROR_TYPES)result));
					return;
				}

				// transition to net message mode (enable compression, wait for messages)
				client_transient_socket->enableCompression();
				currentJoiningState = JoiningState::ProcessingJoinMessages;
				// permit fall-through to currentJoiningState == JoiningState::ProcessingJoinMessage case below
			}
		}
	}

	// Handling JoiningStatus::ProcessingJoinMessages
	if (currentJoiningState == JoiningState::ProcessingJoinMessages)
	{
		// read in data, if we have it
		if (tmp_joining_socket_set->checkConnectionsReadable(NET_READ_TIMEOUT).value_or(0) > 0)
		{
			if (!client_transient_socket->readReady())
			{
				return; // wait for next check
			}

			uint8_t readBuffer[MaxMsgSize];
			const auto readResult = client_transient_socket->readNoInt(readBuffer, sizeof(readBuffer), nullptr);
			if (!readResult.has_value())
			{
				// disconnect or programmer error
				if (readResult.error() == std::errc::timed_out || readResult.error() == std::errc::connection_reset)
				{
					debug(LOG_NET, "Client socket disconnected.");
				}
				else
				{
					const auto readErrMsg = readResult.error().message();
					debug(LOG_NET, "Client socket encountered error: %s", readErrMsg.c_str());
				}
				NETlogEntry("Client socket disconnected (allowJoining)", SYNC_FLAG, startTime);
				debug(LOG_NET, "freeing temp socket %p (%d)", static_cast<void *>(client_transient_socket), __LINE__);
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host - disconnected")));
				return;
			}
			else
			{
				NETinsertRawData(tmpJoiningQUEUE, readBuffer, static_cast<size_t>(readResult.value()));
			}
		}

		if (!NETisMessageReady(tmpJoiningQUEUE))
		{
			// need to wait for a full and complete join message
			// sanity check
			if (NETincompleteMessageDataBuffered(tmpJoiningQUEUE) > (MaxMsgSize * 8))	// something definitely big enough to encompass the expected message(s) at this point
			{
				// host is sending data that doesn't appear to be a properly formatted message - cut it off
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
				return;
			}
			return; // nothing to do until more data comes in
		}

		uint8_t msgType = NETgetMessage(tmpJoiningQUEUE)->type();

		if (msgType == NET_ACCEPTED)
		{
			// :)
			uint8_t index;
			uint32_t hostPlayer = MAX_CONNECTED_PLAYERS + 1; // invalid host index
			uint8_t blindModeVal = 0;
			std::vector<uint8_t> joinReply;
			std::vector<uint8_t> joinReplySignature;
			std::vector<uint8_t> noticesAnswer;

			auto r = NETbeginDecode(tmpJoiningQUEUE, NET_ACCEPTED);
			// Retrieve the player ID the game host arranged for us
			NETuint8_t(r, index);
			NETuint32_t(r, hostPlayer); // and the host player idx
			NETuint8_t(r, blindModeVal);
			NETbytes(r, joinReply, 1024);
			NETbytes(r, joinReplySignature, ROOM_SIGNATURE_MAX_BYTES);
			NETbytes(r, noticesAnswer, LEGAL_NOTICES_ANSWER_BYTES);
			NETend(r);
			NETpop(tmpJoiningQUEUE);

			if (hostPlayer >= MAX_CONNECTED_PLAYERS)
			{
				debug(LOG_ERROR, "Bad host player number (%" PRIu32 ") received from host!", hostPlayer);
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
				return;
			}

			if (index >= MAX_CONNECTED_PLAYERS || index == hostPlayer)
			{
				debug(LOG_ERROR, "Bad player number (%u) received from host!", index);
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
				return;
			}

			auto joinKeys = readJoinReply(joinReply, &joinReplySignature);
			if (!joinKeys.has_value() || !hostCertificate.has_value())
			{
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
				return;
			}

			if (!checkLegalNoticesAnswer(LegalNoticesPurpose::JoinReply, joinKeys->handshakeHash, noticesAnswer))
			{
				debug(LOG_INFO, "The host has different or missing license texts");
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromLobbyError(ERROR_WRONGVERSION));
				return;
			}

			if (blindModeVal > static_cast<uint8_t>(BLIND_MODE_MAX))
			{
				debug(LOG_ERROR, "Bad blind mode (%u) received from host!", blindModeVal);
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
				return;
			}

			game.blindMode = static_cast<BLIND_MODE>(blindModeVal);
			if (game.blindMode != BLIND_MODE::NONE)
			{
				// currently permitted only if hostPlayer is a spectator
				if (hostPlayer < MAX_PLAYER_SLOTS)
				{
					debug(LOG_ERROR, "Bad blind mode (%u) received from host!", blindModeVal);
					closeConnectionAttempt();
					handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
					return;
				}
			}

			// On success, promote the temporary socket / socketset / queuepair to their permanent (stable) locations, owned by netplay
			// (Function consumes the socket-related inputs)
			if (!NETpromoteJoinAttemptToEstablishedConnectionToHost(hostPlayer, index, playerName.toUtf8().c_str(), tmpJoiningQUEUE, &client_transient_socket, &tmp_joining_socket_set))
			{
				debug(LOG_ERROR, "Failed to promote to established host connection");
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("An internal error occurred")));
				return;
			}
			// tmpJoiningQueuePair is now "owned" by NetPlay.hostPlayer's netQueue - do not delete it here!
			tmpJoiningQueuePair = nullptr;

			multiStatsSetVerifiedHostIdentityFromJoin(hostCertificate.value());
			NETsessionsInstall(static_cast<uint8_t>(hostPlayer), joinKeys.value(), false);
			NETsessionsStartHandshakes();
			confirmActiveProfile();

			handleSuccess();
			return;
		}
		else if (msgType == NET_REJECTED)
		{
			uint8_t rejection = 0;
			char reason[MAX_JOIN_REJECT_REASON] = {};
			std::vector<uint8_t> joinReply;

			auto r = NETbeginDecode(tmpJoiningQUEUE, NET_REJECTED);
			NETuint8_t(r, rejection);
			NETstring(r, reason, MAX_JOIN_REJECT_REASON);
			if (rejection == ERROR_REDIRECT)
			{
				NETbytes(r, joinReply, 1024);
			}
			NETend(r);
			NETpop(tmpJoiningQUEUE);

			debug(LOG_NET, "NET_REJECTED received. Error code: %u", (unsigned int) rejection);

			closeConnectionAttempt();

			if (rejection == ERROR_REDIRECT && numJoinRedirects == 0)
			{
				numJoinRedirects++;

				// Only the host may redirect
				if (!readJoinReply(joinReply, nullptr).has_value() || !hostCertificate.has_value())
				{
					closeConnectionAttempt();
					handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
					return;
				}

				auto redirectInfo = parseKickRedirectInfo(reason, connectionList[currentConnectionIdx].conn.host);
				if (!redirectInfo.has_value())
				{
					closeConnectionAttempt();
					handleFailure(FailureDetails::makeFromInternalError(_("Unable to process redirect")));
					return;
				}
				if (redirectInfo->connList.empty())
				{
					// No valid connection descriptions!
					debug(LOG_ERROR, "No valid connection descriptions in redirect: %s", reason);
					closeConnectionAttempt();
					handleFailure(FailureDetails::makeFromInternalError(_("Unable to process redirect")));
					return;
				}

				// Update expected host properties
				expectedHostProps.hostId = hostCertificate->identity.id(); // new join must match the current host
				expectedHostProps.gamePassword = redirectInfo->gamePassword;

				closeConnectionAttempt();

				// Attempt to join using the redirect connection details
				setConnectionList(convertConnectionDescriptionsToInternalConnectionList(redirectInfo->connList));
				asSpectator = redirectInfo->asSpectator;
				applyExpectedHostProps();
				currentJoiningState = JoiningState::AwaitingConnection;
				attemptToOpenConnection(0);
				return;
			}
			else if (rejection == ERROR_WRONGPASSWORD)
			{
				if (!expectedHostProps.gamePassword.has_value())
				{
					currentJoiningState = JoiningState::NeedsPassword;
					promptForPassword();
				}
				else
				{
					// started join with expected game password, but the host rejected the password - treat as a failure
					handleFailure(FailureDetails::makeFromRejectedPassword());
				}
			}
			else
			{
				size_t reasonStrLength = strnlen(reason, MAX_JOIN_REJECT_REASON);
				if (reasonStrLength > 0)
				{
					handleFailure(FailureDetails::makeFromHostRejectionMessage(reason, (LOBBY_ERROR_TYPES)rejection));
				}
				else
				{
					handleFailure(FailureDetails::makeFromLobbyError((LOBBY_ERROR_TYPES)rejection));
				}
			}
			return;
		}
		else if (msgType == NET_PING)
		{
			updateJoiningStatus(JoinStep::RequestingJoin, _("Requesting to join game"));

			std::vector<uint8_t> challengeFromHost(NETgetJoinConnectionNETPINGChallengeFromHostSize(), 0);
			std::vector<uint8_t> hostCertificateBytes;
			auto r = NETbeginDecode(tmpJoiningQUEUE, NET_PING);
			NETbytes(r, challengeFromHost, NETgetJoinConnectionNETPINGChallengeFromHostSize() * 4);
			NETbytes(r, hostCertificateBytes, ROOM_CERT_MAX_BYTES);
			NETend(r);
			NETpop(tmpJoiningQUEUE);

			if (challengeFromHost.size() != NETgetJoinConnectionNETPINGChallengeFromHostSize())
			{
				// Invalid challenge sent by host
				debug(LOG_ERROR, "Invalid host challenge");
				// Disconnect and treat as a failure
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host establishing data")));
				return;
			}

			hostCertificate = readRoomCertificate(hostCertificateBytes);
			if (!hostCertificate.has_value() || !roomCertificateIsHosts(hostCertificate.value()))
			{
				debug(LOG_ERROR, "Invalid host identity");
				// Disconnect and treat as a failure
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Invalid host identity")));
				return;
			}
			const Identity& hostIdentity = hostCertificate->identity;

			if (expectedHostProps.hostId.has_value())
			{
				// Verify that the host is the one expected (a lobby listing may name its old ID)
				// (the join handshake proves the host holds the certificate's room key)
				const IdentityId& expectedHostId = expectedHostProps.hostId.value();
				if (expectedHostId != hostIdentity.id() && expectedHostId != hostIdentity.oldId())
				{
					debug(LOG_ERROR, "Unexpected host identity");
					// Disconnect and treat as a failure
					closeConnectionAttempt();
					handleFailure(FailureDetails::makeFromInternalError(_("Invalid host identity")));
					return;
				}
			}

			// A fresh room key and certificate for this room
			if (!multiStatsBeginRoom(playerStats, playerName.toUtf8().c_str(), hostCertificateBytes))
			{
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Failure to generate valid response")));
				return;
			}

			// The first join handshake message carries the salt of this client's blind commitments, which only the host
			// learns. The host's challenge in the prologue makes the message good for this connection only.
			joinHandshake = std::make_unique<NoiseKKHandshake>(true, NETsessionsLocalRoomKey(), hostCertificate->roomKey,
				roomSessionPrologue(NETsessionsLocalId(), hostIdentity.id(), hostIdentity.id(), ROOM_SESSION_NO_SLOT, ROOM_SESSION_NO_SLOT, challengeFromHost));
			const BlindSalt& blindSalt = NETsessionsLocalBlindSalt();
			auto joinMessage = joinHandshake->writeMessage(std::vector<uint8_t>(blindSalt.begin(), blindSalt.end()));
			// and this client's identity signs its handshake hash
			std::vector<uint8_t> joinSignature;
			if (joinMessage.has_value())
			{
				joinSignature = NETsessionsSign(roomSessionJoinMessage(joinHandshake->handshakeHash()));
			}
			if (!joinMessage.has_value() || joinSignature.empty())
			{
				debug(LOG_ERROR, "Failed to write or sign the join handshake message");
				// Disconnect and treat as a failure
				closeConnectionAttempt();
				handleFailure(FailureDetails::makeFromInternalError(_("Failure to generate valid response")));
				return;
			}
			std::vector<uint8_t> certificate = NETsessionsLocalCertificate();
			uint8_t playerType = (!asSpectator) ? NET_JOIN_PLAYER : NET_JOIN_SPECTATOR;
			const auto& modListStr = getModList();

			auto w = NETbeginEncode(tmpJoiningQUEUE, NET_JOIN);
			NETstring(w, modListStr.c_str(), std::min<uint16_t>(modlist_string_size, modListStr.size() + 1));
			NETstring(w, gamePassword, static_cast<uint16_t>(sizeof(gamePassword)));
			NETuint8_t(w, playerType);
			NETbytes(w, certificate, ROOM_CERT_MAX_BYTES);
			NETbytes(w, joinMessage.value());
			NETbytes(w, joinSignature, ROOM_SIGNATURE_MAX_BYTES);
			std::string joinToken;
			if (currentConnectionIdx < connectionList.size())
			{
				joinToken = connectionList[currentConnectionIdx].joinToken;
			}
			NETstring(w, joinToken);
			NETbytes(w, legalNoticesAnswer(LegalNoticesPurpose::Join, joinHandshake->handshakeHash()), LEGAL_NOTICES_ANSWER_BYTES);
			NETend(w); // because of QUEUE_TRANSIENT_JOIN type, this won't trigger a NETsend() - we must write ourselves
			joiningSocketNETsend();
			// and now we wait for the host to respond with a further message
			return;
		}
		else
		{
			debug(LOG_ERROR, "Unexpected %s.", messageTypeToString(msgType));
			NETpop(tmpJoiningQUEUE);
			// Disconnect and treat as a failure
			closeConnectionAttempt();
			handleFailure(FailureDetails::makeFromInternalError(_("Invalid host response")));
			return;
		}
	}
}

// MARK: - WzJoiningGameScreen

std::shared_ptr<WzJoiningGameScreen> WzJoiningGameScreen::makeWithLobbyGame(const std::string& lobbyAddress, const std::string& gameId, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc)
{
	class make_shared_enabler: public WzJoiningGameScreen {};
	auto newRootFrm = WzJoiningGameScreen_HandlerRoot::makeWithLobbyGame(lobbyAddress, gameId, playerName, playerStats, asSpectator, expectedHostProps, pKnownAvailableConnectionTypes, presenter, onSuccessFunc, onFailureFunc);
	auto screen = std::make_shared<make_shared_enabler>();
	screen->initialize(newRootFrm);
	std::weak_ptr<WzJoiningGameScreen> psWeakHelpOverlayScreen(screen);
	newRootFrm->onCancelPressed = [psWeakHelpOverlayScreen]() {
		auto psOverlayScreen = psWeakHelpOverlayScreen.lock();
		if (psOverlayScreen)
		{
			psOverlayScreen->closeScreen();
		}
	};

	return screen;
}

std::shared_ptr<WzJoiningGameScreen> WzJoiningGameScreen::make(const std::vector<JoinConnectionDescription>& connectionList, const WzString& playerName, const PLAYERSTATS& playerStats, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter, const JoinSuccessHandler& onSuccessFunc, const JoinFailureHandler& onFailureFunc)
{
	class make_shared_enabler: public WzJoiningGameScreen {};
	auto newRootFrm = WzJoiningGameScreen_HandlerRoot::make(connectionList, playerName, playerStats, asSpectator, expectedHostProps, presenter, onSuccessFunc, onFailureFunc);
	auto screen = std::make_shared<make_shared_enabler>();
	screen->initialize(newRootFrm);
	std::weak_ptr<WzJoiningGameScreen> psWeakHelpOverlayScreen(screen);
	newRootFrm->onCancelPressed = [psWeakHelpOverlayScreen]() {
		auto psOverlayScreen = psWeakHelpOverlayScreen.lock();
		if (psOverlayScreen)
		{
			psOverlayScreen->closeScreen();
		}
	};

	return screen;
}

void WzJoiningGameScreen::closeScreen()
{
	shutdownJoiningAttemptInternal(shared_from_this());
}

// Internal helpers

static void handleJoinSuccess(const JoinConnectionDescription& connection, const PLAYERSTATS& playerStats)
{
	ingame.side = InGameSide::MULTIPLAYER_CLIENT;

	ingame.localJoiningInProgress = true;

	// send initial messages of player data (stats, color request, etc)
	setMultiStats(selectedPlayer, playerStats);

	loadMultiOptionPrefValues(sPlayer, selectedPlayer);
	sendPlayerMultiOptPreferencesBuiltin();

	if (selectedPlayer < MAX_PLAYERS && war_getMPcolour() >= 0)
	{
		SendColourRequest(selectedPlayer, war_getMPcolour());
	}

	widgScheduleTask([]() {
		// switch the TitleUI to the multiplayer options (lobby), which will take over handling messages from the host
		changeTitleUI(std::make_shared<WzMultiplayerOptionsTitleUI>(wzTitleUICurrent));
	});

	// NOTE: Do *NOT* close the overlay screen here - this will be handled automatically after a minimum duration has passed
}

static void handleJoinFailure()
{
	// NOTE: Do *NOT* close the overlay screen here - let the user dismiss it when they are done reading the failure message
}

void shutdownJoiningAttemptInternal(std::shared_ptr<W_SCREEN> expectedScreen)
{
	widgRemoveOverlayScreen(expectedScreen);
	if (auto strongJoiningAttemptScreen = psCurrentJoiningAttemptScreen.lock())
	{
		ASSERT_OR_RETURN(, strongJoiningAttemptScreen == expectedScreen, "Current joining attempt screen does not match - ignoring");
		strongJoiningAttemptScreen.reset();
		psCurrentJoiningAttemptScreen.reset();
	}
}

static bool prepareForJoiningAttemptInternal()
{
	const auto currentGameMode = ActivityManager::instance().getCurrentGameMode();
	if (currentGameMode != ActivitySink::GameMode::MENUS)
	{
		// Can't join a game while already in a game
		debug(LOG_ERROR, "Can't join a game while already in a game / lobby. (Current mode: %s)", to_string(currentGameMode).c_str());
		return false;
	}

	if (ingame.localJoiningInProgress)
	{
		// Can't join a game while already in a game
		debug(LOG_ERROR, "Can't join a game while already in a game / lobby.");
		return false;
	}

	shutdownJoiningAttempt();

	// network communication preparation
	NetPlay.bComms = true; // use network = true

	return true;
}

static bool startJoiningAttemptInternal(char* playerName, std::vector<JoinConnectionDescription> connection_list, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::shared_ptr<JoinAttemptPresenter>& presenter)
{
	ASSERT_OR_RETURN(false, !connection_list.empty(), "Empty connection_list?");

	if (!prepareForJoiningAttemptInternal())
	{
		return false;
	}

	PLAYERSTATS	playerStats;
	loadMultiStats(playerName, &playerStats);

	auto screen = WzJoiningGameScreen::make(connection_list, playerName, playerStats, asSpectator, expectedHostProps, presenter,
		// onSuccessFunc
		[playerStats](const JoinConnectionDescription& connection) {
			handleJoinSuccess(connection, playerStats);
			ActivityManager::instance().joinGameSucceeded(connection.host.c_str(), connection.port);
		},
		// onFailureFunc
		[]() {
			handleJoinFailure();
		}
	);
	// Use widgScheduleTask to ensure we never modify the registered overlays while they are being enumerated
	widgScheduleTask([screen]() {
		widgRegisterOverlayScreenOnTopOfScreen(screen, psWScreen);
	});
	psCurrentJoiningAttemptScreen = screen;
	return true;
}

static bool startLobbyJoiningAttemptInternal(char* playerName, const std::string& lobbyAddress, const std::string& gameId, bool asSpectator, const ExpectedHostProperties& expectedHostProps, const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes, const std::shared_ptr<JoinAttemptPresenter>& presenter)
{
	ASSERT_OR_RETURN(false, !gameId.empty(), "Empty gameId?");

	if (!prepareForJoiningAttemptInternal())
	{
		return false;
	}

	PLAYERSTATS	playerStats;
	loadMultiStats(playerName, &playerStats);

	auto lobbyAddressCopy = lobbyAddress;
	auto gameIdCopy = gameId;
	auto screen = WzJoiningGameScreen::makeWithLobbyGame(lobbyAddress, gameId, playerName, playerStats, asSpectator, expectedHostProps, pKnownAvailableConnectionTypes, presenter,
		// onSuccessFunc
		[lobbyAddressCopy, gameIdCopy, playerStats](const JoinConnectionDescription& connection) {
			handleJoinSuccess(connection, playerStats);
			ActivityManager::instance().joinLobbyGameSucceeded(lobbyAddressCopy, gameIdCopy, connection.host.c_str(), connection.port);

			// used to schedule this after handleJoinSuccess's scheduled change of the TitleUI, to ensure that WzMultiplayerOptionsTitleUI::start() has been called first
			widgScheduleTask([gameIdCopy]() {
				std::string gameIdMsg = _("Lobby GameId");
				gameIdMsg += ": "; // build this manually to ensure that the format always separates the prefix text from the gameId with ": ",  without relying on the translation
				gameIdMsg += gameIdCopy;
				addConsoleMessage(gameIdMsg.c_str(), DEFAULT_JUSTIFY, NOTIFY_MESSAGE);
			});
		},
		// onFailureFunc
		[]() {
			handleJoinFailure();
		}
	);
	// Use widgScheduleTask to ensure we never modify the registered overlays while they are being enumerated
	widgScheduleTask([screen]() {
		widgRegisterOverlayScreenOnTopOfScreen(screen, psWScreen);
	});
	psCurrentJoiningAttemptScreen = screen;
	return true;
}

// MARK: - Public API

bool startLobbyJoiningAttempt(char* playerName, const std::string& lobbyAddress, const std::string& gameId, bool asSpectator /*= false*/, const ExpectedHostProperties& expectedHostProps /*= ExpectedHostProperties()*/, const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes /*= nullptr*/, const std::shared_ptr<JoinAttemptPresenter>& presenter /*= nullptr*/)
{
	resetJoinRedirectTracking();
	lastStartedAttemptPresenter = presenter;
	return startLobbyJoiningAttemptInternal(playerName, lobbyAddress, gameId, asSpectator, expectedHostProps, pKnownAvailableConnectionTypes, presenter);
}

bool startJoiningAttempt(char* playerName, std::vector<JoinConnectionDescription> connection_list, bool asSpectator /*= false*/, const ExpectedHostProperties& expectedHostProps /*= ExpectedHostProperties()*/, const std::shared_ptr<JoinAttemptPresenter>& presenter /*= nullptr*/)
{
	resetJoinRedirectTracking();
	lastStartedAttemptPresenter = presenter;
	return startJoiningAttemptInternal(playerName, connection_list, asSpectator, expectedHostProps, presenter);
}

void shutdownJoiningAttempt()
{
	// Closes the overlay screen, cancelling whatever join attempt is in progress (if one is in progress)
	if (auto strongJoiningAttemptScreen = psCurrentJoiningAttemptScreen.lock())
	{
		widgRemoveOverlayScreen(strongJoiningAttemptScreen);
		strongJoiningAttemptScreen.reset();
		psCurrentJoiningAttemptScreen.reset();
	}
}

bool startJoinRedirectAttempt(char* playerName, std::vector<JoinConnectionDescription> connection_list, bool asSpectator /*= false*/, const ExpectedHostProperties& expectedHostProps /*= ExpectedHostProperties()*/, const WzString& redirectingHostName /*= WzString()*/)
{
	if (currentNumRedirectAttempts < std::numeric_limits<size_t>::max())
	{
		++currentNumRedirectAttempts;
	}
	// The intent is that this allows a host match-making lobby (joined by a client) to pair players and redirect them to another hosted instance
	// We do not want to allow repeated redirects
	if (currentNumRedirectAttempts > 1)
	{
		// POSSIBLE FUTURE TODO: Could prompt before additional redirects (if we wanted to support such a thing)
		// For now, deny it
		return false;
	}
	else
	{
		if (lastStartedAttemptPresenter)
		{
			lastStartedAttemptPresenter->joinRedirected(redirectingHostName);
		}
		return startJoiningAttemptInternal(playerName, connection_list, asSpectator, expectedHostProps, lastStartedAttemptPresenter);
	}
}

void resetJoinRedirectTracking()
{
	// Reset the internal counter that track redirects
	currentNumRedirectAttempts = 0;
}

std::shared_ptr<WIDGET> createJoiningIndeterminateProgressWidget(iV_fonts fontID)
{
	auto progressIndicator = std::make_shared<WzJoiningIndeterminateIndicatorWidget>(fontID);
	progressIndicator->setGeometry(0, 0, progressIndicator->idealWidth(), progressIndicator->idealHeight());
	return progressIndicator;
}
