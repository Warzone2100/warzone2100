// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025  Warzone 2100 Project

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
/** \file
 *  Widgets for displaying a list of changeable options
 */

#include "optionsforms.h"
#include "../menuscene/menuscene.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/label.h"
#include "lib/framework/input.h"
#include "../../warzoneconfig.h"
#include "../../urlhelpers.h"
#include "lib/framework/wzapp.h"
#include "../menu/menulayout.h"
#include "../menu/menuwidgets.h"
#include "../menu/menuframe.h"
#include "../widgets/optionsbrowserparts.h"
#include "../../hud/hudwindow.h"

#include <algorithm>
#include <cmath>
#include <functional>

// MARK: -

// Note: Currently does not support W_BUTTON's:
// - setImages functions
// - progressBorder functionality
class WzClippableButton : public W_BUTTON
{
public:
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void displayRecursive(WidgetGraphicsContext const &context) override;
	void setString(WzString string) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	void setFont(iV_fonts font);
	void setPadding(int32_t horizontalPadding, int32_t verticalPadding);
	/// Draw as a tab of the menu skin
	void setMenuStyled(bool value) { menuStyled = value; }
private:
	void displayImpl(int xOffset, int yOffset, optional<WzRect> clipRectScreenCoords = nullopt);
	void displayMenuStyled(int xOffset, int yOffset, optional<WzRect> clipRectScreenCoords);
private:
	WzCachedText wzText;
	MenuText menuText{MenuFont::SmallBold};
	bool menuStyled = false;
	int32_t horizontalPadding = 15;
	int32_t verticalPadding = 10;
};

void WzClippableButton::setFont(iV_fonts font)
{
	FontID = font;
	wzText.setText(pText, FontID);
}

void WzClippableButton::setPadding(int32_t horizontalPadding_, int32_t verticalPadding_)
{
	horizontalPadding = horizontalPadding_;
	verticalPadding = verticalPadding_;
}

void WzClippableButton::setString(WzString string)
{
	W_BUTTON::setString(string);
	wzText.setText(string, FontID);
	menuText.setText(string);
}

void WzClippableButton::run(W_CONTEXT *psContext)
{
	wzText.tick();
}

void WzClippableButton::display(int xOffset, int yOffset)
{
	displayImpl(xOffset, yOffset);
}

void WzClippableButton::displayMenuStyled(int xOffset, int yOffset, optional<WzRect> clipRectScreenCoords)
{
	MenuSkin& skin = currentMenuSkin();
	const WzRect rect(x() + xOffset, y() + yOffset, width(), height());
	MenuState menuState;
	menuState.selected = (state & (WBUT_LOCK | WBUT_CLICKLOCK)) != 0;
	menuState.hover = (state & WBUT_HIGHLIGHT) != 0;
	menuState.pressed = (state & WBUT_DOWN) != 0;
	menuState.disabled = (state & WBUT_DISABLE) != 0;
	if (clipRectScreenCoords.has_value())
	{
		pie_PushUIClip(clipRectScreenCoords.value());
	}
	skin.drawTab(rect, menuState);
	PIELIGHT colour = menuState.selected || menuState.hover ? skin.colors().text : skin.colors().text2;
	if (skin.id() == MenuSkinId::Classic)
	{
		colour = skin.rowTextColor(menuState);
	}
	const int padX = skin.metrics().tabPadX / 2;
	menuText.drawCentered(skin, WzRect(rect.x() + padX, rect.y(), rect.width() - 2 * padX, rect.height()), colour);
	if (clipRectScreenCoords.has_value())
	{
		pie_PopUIClip();
	}
}

void WzClippableButton::displayImpl(int xOffset, int yOffset, optional<WzRect> clipRectScreenCoords)
{
	if (menuStyled)
	{
		displayMenuStyled(xOffset, yOffset, clipRectScreenCoords);
		return;
	}
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int w = width();
	int h = height();

	bool isDown = (state & WBUT_DOWN) != 0;
	bool isLocked = (state & (WBUT_LOCK | WBUT_CLICKLOCK)) != 0;
	bool isDisabled = (state & WBUT_DISABLE) != 0;
	bool isHighlight = (state & WBUT_HIGHLIGHT) != 0;

	// Draw the background (clipped if needed)
	if (isDown || isLocked || isHighlight)
	{
		PIELIGHT backgroundColor;
		if (isLocked)
		{
			backgroundColor = WZCOL_MENU_SCORE_BUILT;
		}
		else if (isDown)
		{
			backgroundColor = WZCOL_FORM_DARK;
		}
		else
		{
			backgroundColor = WZCOL_MENU_SCORE_BUILT;
			backgroundColor.byte.a = backgroundColor.byte.a / 2;
		}
		int backX0 = std::max<int>(x0, clipRectScreenCoords.has_value() ? clipRectScreenCoords.value().x() : 0);
		int backY0 = std::max<int>(y0, clipRectScreenCoords.has_value() ? clipRectScreenCoords.value().y() : 0);
		int backX1 = std::min<int>(x0 + w, clipRectScreenCoords.has_value() ? clipRectScreenCoords.value().right() : x0 + w);
		int backY1 = std::min<int>(y0 + h, clipRectScreenCoords.has_value() ? clipRectScreenCoords.value().bottom() : y0 + h);
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, backgroundColor);
	}

	// Draw the main text
	PIELIGHT textColor = (!isDisabled && (isLocked || isHighlight)) ? WZCOL_TEXT_BRIGHT : WZCOL_TEXT_MEDIUM;
	if (isDisabled)
	{
		textColor.byte.a = (textColor.byte.a / 2);
	}

	int textWidth = wzText->width();
	int textX0 = x0 + (w - textWidth) / 2;
	int textY0 = y0 + (h - wzText->lineSize()) / 2 - wzText->aboveBase();

	if (clipRectScreenCoords.has_value())
	{
		wzText->renderClipped(Vector2f(textX0, textY0), textColor, clipRectScreenCoords.value());
	}
	else
	{
		wzText->render(Vector2f(textX0, textY0), textColor);
	}
}

void WzClippableButton::displayRecursive(WidgetGraphicsContext const &context)
{
	WzRect clipRectScreenCoords;
	if (context.clipIntersects(geometry(), &clipRectScreenCoords))
	{
		displayImpl(context.getXOffset(), context.getYOffset(), clipRectScreenCoords);
	}
	else
	{
		if (!context.allowChildDisplayRecursiveIfSelfClipped())
		{
			return;
		}
	}

	auto childrenContext = context.translatedBy(x(), y()).setAllowChildDisplayRecursiveIfSelfClipped(false);

	for (auto child : children())
	{
		if (child->visible())
		{
			child->displayRecursive(childrenContext);
		}
	}
}

int32_t WzClippableButton::idealWidth()
{
	if (menuStyled)
	{
		MenuSkin& skin = currentMenuSkin();
		return menuText.centeredWidth(skin, skin.metrics().tabPadX) + skin.metrics().tabPadX;
	}
	return (horizontalPadding * 2) + wzText.getTextWidth();
}

int32_t WzClippableButton::idealHeight()
{
	if (menuStyled)
	{
		return currentMenuSkin().metrics().tabHeight - currentMenuSkin().metrics().gap / 2;
	}
	return (verticalPadding * 2) + wzText.getTextLineSize();
}

// MARK: - HorizontalScrollButton

class HorizontalScrollButton : public W_BUTTON
{
protected:
	HorizontalScrollButton() { }
	void initialize(const WzString& c, iV_fonts buttonFontID);

public:
	static std::shared_ptr<HorizontalScrollButton> make(const WzString& c, iV_fonts buttonFontID);

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	/// Draw as a small button of the menu skin with this icon
	void setMenuIcon(optional<MenuIcon> icon) { menuIcon = icon; }

private:
	WzText wzText;
	optional<MenuIcon> menuIcon;
	int32_t horizontalPadding = 5;
	int32_t verticalPadding = 5;
};

std::shared_ptr<HorizontalScrollButton> HorizontalScrollButton::make(const WzString& c, iV_fonts buttonFontID)
{
	class make_shared_enabler: public HorizontalScrollButton {};
	auto widget = std::make_shared<make_shared_enabler>();
	widget->initialize(c, buttonFontID);
	return widget;
}

void HorizontalScrollButton::initialize(const WzString& c, iV_fonts buttonFontID)
{
	wzText.setText(c, buttonFontID);
}

int32_t HorizontalScrollButton::idealWidth()
{
	return (horizontalPadding * 2) + wzText.width();
}

int32_t HorizontalScrollButton::idealHeight()
{
	return (verticalPadding * 2) + wzText.lineSize();
}

void HorizontalScrollButton::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int w = width();
	int h = height();

	if (menuIcon.has_value())
	{
		MenuSkin& skin = currentMenuSkin();
		MenuState menuState;
		menuState.hover = (state & WBUT_HIGHLIGHT) != 0;
		menuState.pressed = (state & WBUT_DOWN) != 0;
		menuState.disabled = (state & WBUT_DISABLE) != 0;
		const int size = std::min(w, h);
		const WzRect rect(x0 + (w - size) / 2, y0 + (h - size) / 2, size, size);
		skin.drawButton(rect, MenuButtonKind::Secondary, menuState);
		const int iconSize = skin.metrics().smallIconSize;
		skin.drawIcon(menuIcon.value(), WzRect(rect.x() + (size - iconSize) / 2, rect.y() + (size - iconSize) / 2, iconSize, iconSize), skin.iconColor(menuState));
		return;
	}

	bool isDown = (state & (WBUT_DOWN | WBUT_LOCK | WBUT_CLICKLOCK)) != 0;
	bool isDisabled = (state & WBUT_DISABLE) != 0;
	bool isHighlight = (state & WBUT_HIGHLIGHT) != 0;

	int backX0 = x0;
	int backY0 = y0;
	int backX1 = x0 + w;
	int backY1 = y0 + h;

	// Draw the background
	if (isDisabled)
	{
		// no background
	}
	else if (isDown)
	{
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, pal_RGBA(255, 255, 255, 200));
		pie_UniTransBoxFill(backX0 + 1, backY0 + 1, backX1 - 1, backY1 - 1, WZCOL_FORM_DARK);
	}
	else if (isHighlight)
	{
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, WZCOL_MENU_SCORE_BUILT);
	}
	else
	{
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, WZCOL_TRANSPARENT_BOX);
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, WZCOL_TRANSPARENT_BOX);
	}

	// Draw the main text
	PIELIGHT textColor = (!isDisabled && isHighlight) ? WZCOL_TEXT_BRIGHT : WZCOL_TEXT_MEDIUM;
	if (isDisabled)
	{
		textColor.byte.a = (textColor.byte.a / 3);
	}

	int textWidth = wzText.width();
	int textX0 = x0 + (w - textWidth) / 2;
	int textY0 = y0 + (h - wzText.lineSize()) / 2 - wzText.aboveBase();
	wzText.render(Vector2f(textX0, textY0), textColor);
}

// MARK: - HorizontalButtonsWidget

class HorizontalButtonsWidget : public WIDGET
{
public:
	typedef std::function<void(const WzString& untranslatedTitle)> OnSelectForm;
protected:
	HorizontalButtonsWidget() { }
	void initialize(const OnSelectForm& onSelectForm, iV_fonts buttonFontID, bool clickLock, int32_t horizontalButtonPadding, int32_t verticalButtonPadding);
public:
	static std::shared_ptr<HorizontalButtonsWidget> make(const OnSelectForm& onSelectForm, iV_fonts buttonFontID, bool clickLock = true, int32_t horizontalButtonPadding = 15, int32_t verticalButtonPadding = 10);
	void addButton(WzString untranslatedTitle);
	void selectItem(size_t buttonIdx);
	void clear();
	void setItemSpacing(int32_t itemSpacing);
	void setVerticalOuterPadding(int32_t padding);
	void setBackgroundColor(optional<PIELIGHT> bckColor);
	void informLanguageDidChange();
	/// Draw the buttons as the menu skin's tabs, left-aligned, with arrow buttons at the ends when they scroll
	void setMenuStyled(bool value);
	/// Shows a button as the current one and scrolls to it, without selecting it
	void markItem(const WzString& untranslatedTitle);
	size_t numItems() const { return optionsTitles.size(); }
protected:
	virtual std::shared_ptr<WIDGET> findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed) override;
	virtual bool canConsumeWheelScroll() override;
	virtual void geometryChanged() override;
	virtual void display(int xOffset, int yOffset) override;
	virtual void displayRecursive(WidgetGraphicsContext const &context) override;
	virtual void highlightLost() override;
	virtual int32_t idealWidth() override;
	virtual int32_t idealHeight() override;

	bool capturesMouseDrag(WIDGET_KEY) override;
	void mouseDragged(WIDGET_KEY, W_CONTEXT *start, W_CONTEXT *current) override;
	void released(W_CONTEXT *context, WIDGET_KEY key) override;
private:
	void updateLayout();
	void resizeChildren();
	void setCurrentXScrollPos(int32_t val);
	void scrollEnsureButtonVisible(size_t buttonIdx);
	size_t currentLeftMostFullyVisibleButtonIdx() const;
	size_t currentRightMostFullyVisibleButtonIdx() const;
	std::shared_ptr<WIDGET> processInternalButtonOver(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed);
	void updateScrollButtonsState();
	/// The width the buttons scroll in
	int32_t viewWidth() const;
private:
	OnSelectForm onSelectForm;
	bool menuStyled = false;
	uint32_t skinGeneration = UINT32_MAX;
	iV_fonts buttonFontID;
	bool clickLock = false;
	int32_t horizontalButtonPadding = 15;
	int32_t verticalButtonPadding = 10;
	int32_t verticalOuterPadding = 0;
	optional<PIELIGHT> backgroundColor = nullopt;
	std::vector<WzString> optionsFormUntranslatedTitles;
	std::shared_ptr<ClipRectWidget> clipContainer;
	std::vector<std::shared_ptr<WzClippableButton>> optionsTitles;
	optional<size_t> currentButtonIdx = nullopt;
	std::shared_ptr<WIDGET> lastMouseOverInternalWidget;
	std::shared_ptr<HorizontalScrollButton> scrollLeftButton;
	std::shared_ptr<HorizontalScrollButton> scrollRightButton;
	int32_t scrollableWidth = 0;
	int32_t maxItemHeight = 0;
	int32_t itemSpacing = 0;
	int32_t clipContainerInnerPaddingX = 28;
	int32_t currentXScrollPos = 0;
	optional<int32_t> dragStartXScrollPos = nullopt;
	bool isHandlingDrag = false;
	bool layoutDirty = true;
};

std::shared_ptr<HorizontalButtonsWidget> HorizontalButtonsWidget::make(const OnSelectForm& onSelectForm, iV_fonts buttonFontID, bool clickLock, int32_t horizontalButtonPadding, int32_t verticalButtonPadding)
{
	ASSERT_OR_RETURN(nullptr, onSelectForm != nullptr, "Missing expected onSelectForm function");
	class make_shared_enabler: public HorizontalButtonsWidget {};
	auto widget = std::make_shared<make_shared_enabler>();
	widget->initialize(onSelectForm, buttonFontID, clickLock, horizontalButtonPadding, verticalButtonPadding);
	return widget;
}

void HorizontalButtonsWidget::initialize(const OnSelectForm& onSelectForm_, iV_fonts buttonFontID_, bool clickLock_, int32_t horizontalButtonPadding_, int32_t verticalButtonPadding_)
{
	onSelectForm = onSelectForm_;
	buttonFontID = buttonFontID_;
	clickLock = clickLock_;
	horizontalButtonPadding = horizontalButtonPadding_;
	verticalButtonPadding = verticalButtonPadding_;

	clipContainer = std::make_shared<ClipRectWidget>();
	attach(clipContainer);

	scrollLeftButton = HorizontalScrollButton::make("«", font_medium_bold);
	attach(scrollLeftButton, ChildZPos::Front);
	scrollLeftButton->hide();

	scrollRightButton = HorizontalScrollButton::make("»", font_medium_bold);
	attach(scrollRightButton, ChildZPos::Front);
	scrollRightButton->hide();

	auto weakSelf = std::weak_ptr<HorizontalButtonsWidget>(std::static_pointer_cast<HorizontalButtonsWidget>(shared_from_this()));
	scrollLeftButton->addOnClickHandler([weakSelf](W_BUTTON&){
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "Null pointer");
		size_t currLeftMostFullButtonIdx = strongSelf->currentLeftMostFullyVisibleButtonIdx();
		if (currLeftMostFullButtonIdx > 0)
		{
			strongSelf->scrollEnsureButtonVisible(currLeftMostFullButtonIdx - 1);
		}
	});
	scrollRightButton->addOnClickHandler([weakSelf](W_BUTTON&){
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "Null pointer");
		size_t currRightMostFullButtonIdx = strongSelf->currentRightMostFullyVisibleButtonIdx();
		if (currRightMostFullButtonIdx + 1 < strongSelf->optionsTitles.size())
		{
			strongSelf->scrollEnsureButtonVisible(currRightMostFullButtonIdx + 1);
		}
	});
}

size_t HorizontalButtonsWidget::currentLeftMostFullyVisibleButtonIdx() const
{
	for (size_t i = 0; i < optionsTitles.size(); ++i)
	{
		int32_t buttonXPos = optionsTitles[i]->x();
		int32_t minRequiredVisibleXPos = buttonXPos - clipContainerInnerPaddingX;
		if (currentXScrollPos <= minRequiredVisibleXPos)
		{
			return i;
		}
	}
	return optionsTitles.size();
}

size_t HorizontalButtonsWidget::currentRightMostFullyVisibleButtonIdx() const
{
	if (optionsTitles.empty())
	{
		return 0;
	}
	for (size_t i = optionsTitles.size() - 1; i > 0; --i)
	{
		int32_t buttonXPos = optionsTitles[i]->x();
		int32_t buttonWidth = optionsTitles[i]->width();
		int32_t maxXPosVisible = currentXScrollPos + viewWidth();
		int32_t maxDesiredXPosVisible = (buttonXPos + buttonWidth + clipContainerInnerPaddingX);
		if (maxXPosVisible >= maxDesiredXPosVisible)
		{
			return i;
		}
	}
	return 0;
}

void HorizontalButtonsWidget::addButton(WzString untranslatedTitle)
{
	size_t newButtonIdx = optionsFormUntranslatedTitles.size();

	optionsFormUntranslatedTitles.push_back(untranslatedTitle);

	auto but = std::make_shared<WzClippableButton>();
	but->setMenuStyled(menuStyled);
	but->setPadding(horizontalButtonPadding, verticalButtonPadding);
	but->setFont(buttonFontID);
	but->setString(gettext(untranslatedTitle.toUtf8().c_str()));

	auto weakSelf = std::weak_ptr<HorizontalButtonsWidget>(std::static_pointer_cast<HorizontalButtonsWidget>(shared_from_this()));
	but->addOnClickHandler([weakSelf, newButtonIdx](W_BUTTON& but) {
		widgScheduleTask([weakSelf, newButtonIdx]() {
			auto strongSelf = weakSelf.lock();
			ASSERT_OR_RETURN(, strongSelf != nullptr, "Null pointer?");
			strongSelf->selectItem(newButtonIdx);
		});
	});

	clipContainer->attach(but);
	optionsTitles.emplace_back(but);
	layoutDirty = true;
}

void HorizontalButtonsWidget::informLanguageDidChange()
{
	// Must re-set all of the button text strings, and recalculate layout
	for (size_t i = 0; i < optionsFormUntranslatedTitles.size(); ++i)
	{
		optionsTitles[i]->setString(gettext(optionsFormUntranslatedTitles[i].toUtf8().c_str()));
	}
	layoutDirty = true;
}

void HorizontalButtonsWidget::selectItem(size_t buttonIdx)
{
	ASSERT_OR_RETURN(, buttonIdx < optionsFormUntranslatedTitles.size(), "Invalid buttonIdx: %zu", buttonIdx);
	currentButtonIdx = buttonIdx;

	onSelectForm(optionsFormUntranslatedTitles[buttonIdx]);

	if (clickLock)
	{
		for (size_t i = 0; i < optionsTitles.size(); ++i)
		{
			optionsTitles[i]->setState((i == buttonIdx) ? WBUT_CLICKLOCK : 0);
		}
	}

	scrollEnsureButtonVisible(buttonIdx);
}

void HorizontalButtonsWidget::setMenuStyled(bool value)
{
	menuStyled = value;
	for (auto& button : optionsTitles)
	{
		button->setMenuStyled(value);
	}
	scrollLeftButton->setMenuIcon(value ? optional<MenuIcon>(MenuIcon::ChevronLeft) : nullopt);
	scrollRightButton->setMenuIcon(value ? optional<MenuIcon>(MenuIcon::ChevronRight) : nullopt);
	clipContainerInnerPaddingX = value ? 0 : 28;
	layoutDirty = true;
}

void HorizontalButtonsWidget::markItem(const WzString& untranslatedTitle)
{
	for (size_t i = 0; i < optionsFormUntranslatedTitles.size(); ++i)
	{
		const bool marked = optionsFormUntranslatedTitles[i] == untranslatedTitle;
		optionsTitles[i]->setState(marked ? WBUT_CLICKLOCK : 0);
		if (marked)
		{
			currentButtonIdx = i;
			updateLayout();
			scrollEnsureButtonVisible(i);
		}
	}
}

int32_t HorizontalButtonsWidget::viewWidth() const
{
	return menuStyled ? clipContainer->width() : width();
}

void HorizontalButtonsWidget::clear()
{
	optionsFormUntranslatedTitles.clear();
	clipContainer->removeAllChildren();
	optionsTitles.clear();
	currentButtonIdx.reset();
	lastMouseOverInternalWidget.reset();
	currentXScrollPos = 0;
	layoutDirty = true;
}

void HorizontalButtonsWidget::setItemSpacing(int32_t spacing)
{
	itemSpacing = spacing;
	layoutDirty = true;
}

void HorizontalButtonsWidget::setVerticalOuterPadding(int32_t padding)
{
	verticalOuterPadding = padding;
	layoutDirty = true;
}

void HorizontalButtonsWidget::setBackgroundColor(optional<PIELIGHT> color)
{
	backgroundColor = color;
}

void HorizontalButtonsWidget::scrollEnsureButtonVisible(size_t buttonIdx)
{
	// scroll if needed to ensure that the full button is visible
	int32_t buttonXPos = optionsTitles[buttonIdx]->x();
	int32_t buttonWidth = optionsTitles[buttonIdx]->width();
	int32_t minRequiredVisibleXPos = buttonXPos - clipContainerInnerPaddingX;
	if (currentXScrollPos > minRequiredVisibleXPos)
	{
		setCurrentXScrollPos(minRequiredVisibleXPos);
	}
	else
	{
		int w = viewWidth();
		int32_t maxXPosVisible = currentXScrollPos + w - clipContainerInnerPaddingX;
		int32_t maxDesiredXPosVisible = (buttonXPos + buttonWidth + clipContainerInnerPaddingX);
		if (maxXPosVisible < maxDesiredXPosVisible)
		{
			setCurrentXScrollPos(currentXScrollPos + (maxDesiredXPosVisible - maxXPosVisible - clipContainerInnerPaddingX));
		}
	}
}

void HorizontalButtonsWidget::resizeChildren()
{
	scrollableWidth = 0;
	maxItemHeight = 0;
	int32_t nextXOffset = clipContainerInnerPaddingX;
	int32_t itemHeight = height() - (verticalOuterPadding * 2);
	for (auto& child : clipContainer->children())
	{
		if (!clipContainer->visible())
		{
			continue;
		}
		child->setGeometry(nextXOffset, 0, child->idealWidth(), itemHeight);
		scrollableWidth = nextXOffset + child->idealWidth();
		maxItemHeight = std::max(maxItemHeight, child->idealHeight());
		nextXOffset = scrollableWidth + itemSpacing;
	}
	scrollableWidth += clipContainerInnerPaddingX;
}

void HorizontalButtonsWidget::displayRecursive(WidgetGraphicsContext const &context)
{
	if (menuStyled && skinGeneration != currentMenuSkin().generation())
	{
		skinGeneration = currentMenuSkin().generation();
		layoutDirty = true;
	}
	updateLayout();
	WIDGET::displayRecursive(context);
}

void HorizontalButtonsWidget::updateLayout()
{
	if (!layoutDirty) {
		return;
	}
	layoutDirty = false;
	resizeChildren();

	int h = height();
	int w = width();

	if (menuStyled)
	{
		// Left-aligned. When they don't fit, the arrow buttons take the ends
		const MenuMetrics& m = currentMenuSkin().metrics();
		const int arrowW = std::min(h, m.tabHeight - m.gap / 2);
		const bool scrolls = scrollableWidth > w;
		const int inset = scrolls ? arrowW + m.gap / 2 : 0;
		clipContainer->setGeometry(inset, verticalOuterPadding, scrolls ? w - 2 * inset : scrollableWidth, h - (verticalOuterPadding * 2));
		scrollLeftButton->setGeometry(0, 0, arrowW, h);
		scrollRightButton->setGeometry(w - arrowW, 0, arrowW, h);
		if (currentButtonIdx.has_value())
		{
			scrollEnsureButtonVisible(currentButtonIdx.value());
		}
		setCurrentXScrollPos(currentXScrollPos);
		return;
	}

	int clipContainerWidth = std::min<int>(w, scrollableWidth);
	int clipContainerX0 = (w - clipContainerWidth) / 2;
	int clipContainerX1 = clipContainerX0 + clipContainerWidth;
	int clipContainerHeight = h - (verticalOuterPadding * 2);
	clipContainer->setGeometry(clipContainerX0, verticalOuterPadding, clipContainerWidth, clipContainerHeight);

	scrollLeftButton->setGeometry(clipContainerX0, 0, clipContainerInnerPaddingX, h);
	scrollRightButton->setGeometry(clipContainerX1 - clipContainerInnerPaddingX, 0, clipContainerInnerPaddingX, h);

	if (currentButtonIdx.has_value())
	{
		scrollEnsureButtonVisible(currentButtonIdx.value());
	}

	updateScrollButtonsState();
}

void HorizontalButtonsWidget::geometryChanged()
{
	layoutDirty = true;
}

void HorizontalButtonsWidget::display(int xOffset, int yOffset)
{
	if (backgroundColor.has_value())
	{
		int x0 = x() + xOffset;
		int y0 = y() + yOffset;

		pie_UniTransBoxFill(x0, y0, x0 + width(), y0 + height(), backgroundColor.value());
	}
}

bool HorizontalButtonsWidget::capturesMouseDrag(WIDGET_KEY)
{
	return true;
}

/* How far the mouse has to move to start a drag */
constexpr int HorizontalButtonsWidgetDragThreshold = 5;

void HorizontalButtonsWidget::mouseDragged(WIDGET_KEY wkey, W_CONTEXT *psStartContext, W_CONTEXT *psContext)
{
	if (wkey != WKEY_PRIMARY)
	{
		return;
	}

	if (!isHandlingDrag)
	{
		if (ABSDIF(psStartContext->mx, psContext->mx) > HorizontalButtonsWidgetDragThreshold ||
			ABSDIF(psStartContext->my, psContext->my) > HorizontalButtonsWidgetDragThreshold)
		{
			// start processing as drag
			isHandlingDrag = true;
			dragStartXScrollPos = currentXScrollPos;
		}
	}

	if (isHandlingDrag)
	{
		int32_t deltaDragX = psContext->mx - psStartContext->mx;
		setCurrentXScrollPos(dragStartXScrollPos.value() - deltaDragX);
	}
}

void HorizontalButtonsWidget::released(W_CONTEXT *context, WIDGET_KEY key)
{
	if (!isHandlingDrag)
	{
		// Must forward this event to child buttons, as we aren't processing a drag (yet)
		// but widgRunScreen has custom handling when a widget captures mouse drag
		// (which this does) and won't ultimately call findMouseTargetRecursive, but instead
		// just mouseDragged() and released() on the capture widget.
		lastMouseOverInternalWidget = processInternalButtonOver(context, key, false);
	}
	isHandlingDrag = false;
	dragStartXScrollPos.reset();
}

void HorizontalButtonsWidget::setCurrentXScrollPos(int32_t val)
{
	int maxScrollXPos = (scrollableWidth > viewWidth()) ? scrollableWidth - viewWidth() : 0;
	if (maxScrollXPos > 0)
	{
		currentXScrollPos = std::clamp<int32_t>(val, 0, maxScrollXPos);
	}
	else
	{
		currentXScrollPos = 0;
	}
	clipContainer->setLeftOffset(currentXScrollPos);

	// Update scroll side buttons state
	updateScrollButtonsState();
}

void HorizontalButtonsWidget::updateScrollButtonsState()
{
	int maxScrollXPos = (scrollableWidth > viewWidth()) ? scrollableWidth - viewWidth() : 0;

	bool leftScrollButtonDisabled = (currentXScrollPos <= 0);
	bool rightScrollButtonDisabled = (currentXScrollPos >= maxScrollXPos);

	if (leftScrollButtonDisabled)
	{
		scrollLeftButton->setState(WBUT_DISABLE);
	}
	else if (scrollLeftButton->getState() & WBUT_DISABLE)
	{
		scrollLeftButton->setState(0);
	}

	if (rightScrollButtonDisabled)
	{
		scrollRightButton->setState(WBUT_DISABLE);
	}
	else if (scrollRightButton->getState() & WBUT_DISABLE)
	{
		scrollRightButton->setState(0);
	}

	bool buttonsVisible = (!leftScrollButtonDisabled || !rightScrollButtonDisabled) || (menuStyled && scrollableWidth > width());
	scrollLeftButton->show(buttonsVisible);
	scrollRightButton->show(buttonsVisible);
}

bool HorizontalButtonsWidget::canConsumeWheelScroll()
{
	updateLayout();
	return scrollableWidth > width();
}

std::shared_ptr<WIDGET> HorizontalButtonsWidget::findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	setCurrentXScrollPos(currentXScrollPos + (getMouseWheelSpeed().x * 10));

	// skip processing of children - just process clicks for ourself

	if (!visible() || transparentToMouse())
	{
		return nullptr;
	}

	// however, forward certain events (highlight, click) to buttons if not dragging
	if (!isHandlingDrag)
	{
		lastMouseOverInternalWidget = processInternalButtonOver(psContext, key, wasPressed);
	}
	else
	{
		if (lastMouseOverInternalWidget)
		{
			lastMouseOverInternalWidget->highlightLost();
		}
		lastMouseOverInternalWidget = nullptr;
	}

	return shared_from_this();
}

void HorizontalButtonsWidget::highlightLost()
{
	if (lastMouseOverInternalWidget)
	{
		if (lastMouseOverInternalWidget != shared_from_this())
		{
			lastMouseOverInternalWidget->highlightLost();
		}
		lastMouseOverInternalWidget = nullptr;
	}
}

std::shared_ptr<WIDGET> HorizontalButtonsWidget::processInternalButtonOver(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	ASSERT_OR_RETURN(nullptr, psContext != nullptr, "Null context?");

	W_CONTEXT mouseOverWidgetCtx(psContext);
	auto mouseOverWidget = WIDGET::findMouseTargetRecursive(&mouseOverWidgetCtx, key, wasPressed);

	if (!mouseOverWidget || mouseOverWidget == shared_from_this())
	{
		if (lastMouseOverInternalWidget && (lastMouseOverInternalWidget != mouseOverWidget))
		{
			lastMouseOverInternalWidget->highlightLost();
		}
		return nullptr;
	}

	if (mouseOverWidget != lastMouseOverInternalWidget)
	{
		if (lastMouseOverInternalWidget)
		{
			lastMouseOverInternalWidget->highlightLost();
		}
		mouseOverWidget->highlight(&mouseOverWidgetCtx);
	}

	if (key != WKEY_NONE)
	{
		if (wasPressed)
		{
			mouseOverWidget->clicked(&mouseOverWidgetCtx, key);
		}
		else
		{
			mouseOverWidget->released(&mouseOverWidgetCtx, key);
		}
	}
	return mouseOverWidget;
}

int32_t HorizontalButtonsWidget::idealWidth()
{
	updateLayout();
	return scrollableWidth;
}

int32_t HorizontalButtonsWidget::idealHeight()
{
	updateLayout();
	return maxItemHeight + (verticalOuterPadding * 2);
}

// MARK: - OptionsHeaderBar

/// The section jump bar and Search settings, side by side
class OptionsHeaderBar : public WIDGET
{
public:
	static std::shared_ptr<OptionsHeaderBar> make(const std::shared_ptr<HorizontalButtonsWidget>& jumpBar, const std::shared_ptr<MenuSearchField>& search)
	{
		auto bar = std::make_shared<OptionsHeaderBar>();
		bar->jumpBar = jumpBar;
		bar->search = search;
		bar->attach(jumpBar);
		bar->attach(search);
		return bar;
	}

	void geometryChanged() override
	{
		const MenuMetrics& m = currentMenuSkin().metrics();
		const int w = width();
		const int h = height();
		// Search settings keeps its width while there's room for a few sections beside it
		const int searchW = std::min(search->idealWidth() * 4 / 5, w - std::min(w, 200));
		const int searchH = std::min(h, search->idealHeight());
		const int searchX = jumpBar->visible() ? w - std::max(searchW, w / 3) : 0;
		search->setGeometry(searchX, (h - searchH) / 2, w - searchX, searchH);
		const int barH = std::min(h, jumpBar->idealHeight());
		jumpBar->setGeometry(0, (h - barH) / 2, std::max(0, searchX - m.gap), barH);
		laidOutGeneration = currentMenuSkin().generation();
	}

	void run(W_CONTEXT *) override
	{
		if (laidOutGeneration != currentMenuSkin().generation() || jumpBarShown != jumpBar->visible())
		{
			jumpBarShown = jumpBar->visible();
			geometryChanged();
		}
	}

	int32_t idealWidth() override
	{
		return jumpBar->idealWidth() + currentMenuSkin().metrics().gap + search->idealWidth();
	}

	int32_t idealHeight() override
	{
		return std::max(search->idealHeight(), jumpBar->idealHeight());
	}

private:
	std::shared_ptr<WIDGET> jumpBar;
	std::shared_ptr<WIDGET> search;
	uint32_t laidOutGeneration = UINT32_MAX;
	bool jumpBarShown = true;
};

// MARK: - OptionsBrowserForm

OptionsBrowserForm::OptionsBrowserForm()
{ }

void OptionsBrowserForm::initialize()
{
	auto weakSelf = std::weak_ptr<OptionsBrowserForm>(std::static_pointer_cast<OptionsBrowserForm>(shared_from_this()));

	auto sectionSwitcher = HorizontalButtonsWidget::make([weakSelf](const WzString& sectionId) {
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "No self?");
		strongSelf->displayOptionsFormSection(sectionId);
	}, font_regular, false, 9, 5);
	sectionSwitcher->setMenuStyled(true);
	sectionSwitcher->setItemSpacing(2);
	optionsFormSectionSwitcher = sectionSwitcher;

	search = MenuSearchField::make(_("Search settings"));
	search->setOnChange([weakSelf](MenuSearchField&, const WzString& text) {
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "No self?");
		strongSelf->applySearch(text);
	});

	headerBar = OptionsHeaderBar::make(sectionSwitcher, search);
	attach(headerBar);

	helpCard = OptionsHelpCard::make();
	helpCard->hide();
	attach(helpCard);
}

static void openConfigurationDirectory()
{
	widgScheduleTask([]() {
		if (!openFolderInDefaultFileManager(PHYSFS_getWriteDir()))
		{
			// Failed to open write dir in default filesystem browser
			std::string configErrorMessage = _("Failed to open configuration directory in system default file browser.");
			configErrorMessage += "\n\n";
			configErrorMessage += _("Configuration directory is reported as:");
			configErrorMessage += "\n";
			configErrorMessage += PHYSFS_getWriteDir();
			configErrorMessage += "\n\n";
			configErrorMessage += _("If running inside a container / isolated environment, this may differ from the actual path on disk.");
			configErrorMessage += "\n";
			configErrorMessage += _("Please see the documentation for more information on how to locate it manually.");
			wzDisplayDialog(Dialog_Warning, _("Failed to open configuration directory"), configErrorMessage.c_str());
		}
	});
}

std::shared_ptr<MenuButton> OptionsBrowserForm::makeOpenConfigDirButton()
{
	auto button = MenuButton::make(_("Open Configuration Directory"), MenuButtonKind::Ghost, MenuIcon::ExternalLink);
	button->setOnClick([](MenuControl&) {
		openConfigurationDirectory();
	});
	return button;
}

std::shared_ptr<OptionsBrowserForm> OptionsBrowserForm::make()
{
	class make_shared_enabler: public OptionsBrowserForm {};
	auto widget = std::make_shared<make_shared_enabler>();
	widget->initialize();
	return widget;
}

void OptionsBrowserForm::setHeaderBarExternal(bool external)
{
	if (external == headerBarExternal)
	{
		return;
	}
	headerBarExternal = external;
	if (external)
	{
		detach(headerBar);
	}
	else
	{
		attach(headerBar);
	}
	geometryChanged();
}

void OptionsBrowserForm::addOptionsForm(OptionsBrowserForm::Modes mode, const CreateOptionsFormFunc& createFormFunc, const WzString& untranslatedTitle, MenuIcon icon, const char* untranslatedTag)
{
	const size_t idx = optionsForms.size();
	auto railItem = OptionsRailItem::make(icon, gettext(untranslatedTitle.toUtf8().c_str()), untranslatedTag ? WzString::fromUtf8(gettext(untranslatedTag)) : WzString());
	auto weakSelf = std::weak_ptr<OptionsBrowserForm>(std::static_pointer_cast<OptionsBrowserForm>(shared_from_this()));
	railItem->setOnClick([weakSelf, idx](MenuControl&) {
		widgScheduleTask([weakSelf, idx]() {
			auto strongSelf = weakSelf.lock();
			ASSERT_OR_RETURN(, strongSelf != nullptr, "No self?");
			strongSelf->displayOptionsForm(idx);
		});
	});
	attach(railItem);
	railItemWidgets.push_back(railItem);
	optionsForms.push_back({ mode, untranslatedTitle, createFormFunc, nullptr, railItem });
	if (!currentOptionsForm.has_value())
	{
		displayOptionsForm(0);
	}
}

void OptionsBrowserForm::ensureFormCreated(size_t idx)
{
	if (optionsForms[idx].optionsForm)
	{
		return;
	}
	optionsForms[idx].optionsForm = optionsForms[idx].createFormFunc();
	// (the help card shows the descriptions)
	optionsForms[idx].optionsForm->setMenuHelpOutside(true);
	optionsForms[idx].optionsForm->setMenuStyled(true);
}

void OptionsBrowserForm::displayOptionsForm(size_t idx)
{
	ASSERT_OR_RETURN(, idx < optionsForms.size(), "Invalid index: %zu", idx);
	if (currentOptionsForm.has_value())
	{
		const auto& oldForm = optionsForms[currentOptionsForm.value()].optionsForm;
		if (oldForm)
		{
			oldForm->closeHelpPopover();
			detach(oldForm);
		}
	}

	currentOptionsForm = idx;
	bool alreadyHadForm = optionsForms[idx].optionsForm != nullptr;
	ensureFormCreated(idx);
	attach(optionsForms[idx].optionsForm);
	if (alreadyHadForm)
	{
		// since the display scale may have changed (due to edits on the one option screen *or* various other conditions)
		// and non-attached options forms would not have received the screenSizeDidChange event, trigger it manually now
		optionsForms[idx].optionsForm->screenSizeDidChange(screenWidth, screenHeight, screenWidth, screenHeight);

		// trigger a refresh + row layout recalc
		optionsForms[idx].optionsForm->refreshOptions(true);
	}
	optionsForms[idx].optionsForm->setSearchFilter(searchFilter);

	for (size_t i = 0; i < optionsForms.size(); ++i)
	{
		std::static_pointer_cast<OptionsRailItem>(optionsForms[i].railItem)->setSelected(i == idx);
	}

	updateSectionSwitcher();

	positionCurrentOptionsForm();
}

void OptionsBrowserForm::updateSectionSwitcher()
{
	auto sectionSwitcher = std::static_pointer_cast<HorizontalButtonsWidget>(optionsFormSectionSwitcher);
	sectionSwitcher->clear();
	markedSectionId.clear();
	jumpedSectionId.clear();

	if (!currentOptionsForm.has_value())
	{
		sectionSwitcher->hide();
		return;
	}

	auto optionsFormSections = optionsForms[currentOptionsForm.value()].optionsForm->getSectionInfos();
	for (const auto& section : optionsFormSections)
	{
		sectionSwitcher->addButton(section.sectionId());
	}
	// (while searching, the list shows only the matches)
	sectionSwitcher->show(optionsFormSections.size() > 1 && searchFilter.isEmpty());
}

bool OptionsBrowserForm::displayOptionsForm(const WzString& untranslatedTitle)
{
	auto it = std::find_if(optionsForms.begin(), optionsForms.end(), [untranslatedTitle](const auto& a){
		return a.untranslatedTitle == untranslatedTitle;
	});
	if (it == optionsForms.end())
	{
		return false;
	}
	size_t index = std::distance(optionsForms.begin(), it);
	displayOptionsForm(index);
	return true;
}

bool OptionsBrowserForm::displayOptionsFormSection(const WzString& sectionId)
{
	if (!currentOptionsForm.has_value())
	{
		return false;
	}
	const auto& form = optionsForms[currentOptionsForm.value()].optionsForm;
	if (!form->jumpToSectionId(sectionId))
	{
		return false;
	}
	jumpedSectionId = sectionId;
	jumpedScrollPos = form->getOptionsList()->getScrollPosition();
	return true;
}

void OptionsBrowserForm::applySearch(const WzString& filter)
{
	if (filter == searchFilter)
	{
		return;
	}
	searchFilter = filter;
	const bool searching = !filter.trimmed().isEmpty();
	optional<size_t> firstWithMatches;
	size_t currentMatches = 0;
	for (size_t i = 0; i < optionsForms.size(); ++i)
	{
		auto railItem = std::static_pointer_cast<OptionsRailItem>(optionsForms[i].railItem);
		if (!searching)
		{
			railItem->setCount(nullopt);
			continue;
		}
		// Searching covers every page
		ensureFormCreated(i);
		const size_t count = optionsForms[i].optionsForm->countSearchMatches(filter);
		railItem->setCount(count);
		if (count > 0 && !firstWithMatches.has_value())
		{
			firstWithMatches = i;
		}
		if (currentOptionsForm.has_value() && i == currentOptionsForm.value())
		{
			currentMatches = count;
		}
	}
	if (searching && currentMatches == 0 && firstWithMatches.has_value())
	{
		// Show a page that has matches
		displayOptionsForm(firstWithMatches.value());
		return;
	}
	if (currentOptionsForm.has_value())
	{
		optionsForms[currentOptionsForm.value()].optionsForm->setSearchFilter(searching ? filter : WzString());
	}
	updateSectionSwitcher();
}

int32_t OptionsBrowserForm::railWidth()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	int32_t widest = 0;
	for (const auto& item : railItemWidgets)
	{
		widest = std::max(widest, item->idealWidth());
	}
	if (OptionsRailItem::iconOnly())
	{
		return widest;
	}
	const int32_t minimum = static_cast<int32_t>(std::lround(150.f * m.scale));
	const int32_t maximum = std::max(minimum, std::min(static_cast<int32_t>(std::lround(200.f * m.scale)), width() / 3));
	return std::clamp(widest, minimum, maximum);
}

int32_t OptionsBrowserForm::headerBarInset()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	// (the rows' hover boxes reach rowPadX to the left of it, and stay clear of the rail)
	return railWidth() + (OptionsRailItem::iconOnly() ? std::max(m.gap, m.rowPadX + m.gap / 2) : 2 * m.gap);
}

void OptionsBrowserForm::positionCurrentOptionsForm()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	const int inset = headerBarExternal ? 0 : m.panelPadX;
	const int top = headerBarExternal ? 0 : m.panelPadTop;
	const int w = width() - 2 * inset;
	const int h = height() - top - (headerBarExternal ? 0 : m.panelPadBottom);
	const int contentX = inset + headerBarInset();
	int formY0 = top;
	if (!headerBarExternal)
	{
		const int barH = headerBar->idealHeight();
		headerBar->setGeometry(contentX, top, std::max(0, inset + w - contentX), barH);
		formY0 += barH + m.headerGap;
	}

	// (the rows' text lines up with the header bar, and their hover boxes reach past it)
	const int formX0 = contentX - m.rowPadX;
	int formBottom = top + h;
	if (helpStrip)
	{
		// The help strip, under the list and as wide as its rows
		const int stripH = helpStripHeight();
		helpCard->setGeometry(formX0, formBottom - stripH, std::max(0, inset + w - formX0), stripH);
		formBottom -= stripH + m.gap;
	}

	if (currentOptionsForm.has_value())
	{
		const auto& current = optionsForms[currentOptionsForm.value()].optionsForm;
		ASSERT_OR_RETURN(, current != nullptr, "Options form not instantiated?");
		current->setGeometry(formX0, formY0, std::max(0, inset + w - formX0), std::max(0, formBottom - formY0));
	}
}

int32_t OptionsBrowserForm::helpStripHeight()
{
	// Four lines of description (ex. a description and the current choice's), but at most a third of the browser
	const int32_t full = OptionsHelpCard::stripHeight(4);
	return std::max(std::min(full, height() / 3), OptionsHelpCard::stripHeight(1));
}

std::shared_ptr<WIDGET> OptionsBrowserForm::helpWidget() const
{
	return helpCard;
}

void OptionsBrowserForm::updateHelp()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	const MenuLayout& layout = MenuLayout::current();
	const WzRect anchor = helpAnchor ? helpAnchor() : WzRect(screenPosX(), screenPosY(), width(), height());
	const int gap = static_cast<int>(std::lround(12.f * m.scale));
	const int roomRight = layout.screenWidth() - layout.margin() - (anchor.right() + gap);
	const int roomLeft = anchor.left() - gap - layout.margin();
	const int minRoom = static_cast<int>(std::lround(200.f * m.scale));
	// (beside the panel where there's room, at its right first)
	const bool atRight = roomRight >= minRoom;
	const bool strip = !atRight && roomLeft < minRoom;
	if (strip != helpStrip)
	{
		helpStrip = strip;
		helpCard->setLook(strip ? OptionsHelpCard::Look::Strip : OptionsHelpCard::Look::Card);
		positionCurrentOptionsForm();
	}

	optional<OptionsHelpTarget> target;
	if (currentOptionsForm.has_value())
	{
		const auto& form = optionsForms[currentOptionsForm.value()].optionsForm;
		target = form->menuHelpTarget();
		if (target.has_value() && !target->rowShown)
		{
			target.reset();
		}
	}
	helpCard->setTarget(target);
	if (helpStrip)
	{
		helpCard->show();
		return;
	}
	if (!target.has_value() || !helpCard->hasContent())
	{
		helpCard->hide();
		return;
	}

	// A card level with the row, as tall as its text, on the screen
	const int room = atRight ? roomRight : roomLeft;
	const int cardW = std::min(helpCard->idealWidth(), room);
	const int screenTop = layout.margin();
	const int screenBottom = layout.screenHeight() - layout.margin();
	const int cardH = helpCard->heightForWidth(cardW, screenBottom - screenTop);
	// (kept within the panel's height when it fits there)
	const int lowest = (cardH <= anchor.height() ? std::min(anchor.bottom(), screenBottom) : screenBottom) - cardH;
	const int cardY = std::max(screenTop, std::min(target->rowRect.top(), lowest));
	const int cardX = atRight ? anchor.right() + gap : anchor.left() - gap - cardW;
	helpCard->setGeometry(cardX - screenPosX(), cardY - screenPosY(), cardW, cardH);
	helpCard->show();
}

void OptionsBrowserForm::geometryChanged()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	const int inset = headerBarExternal ? 0 : m.panelPadX;
	const int top = headerBarExternal ? 0 : m.panelPadTop;
	const int railW = railWidth();
	int y = top;
	for (const auto& item : railItemWidgets)
	{
		const int itemH = item->idealHeight();
		item->setGeometry(inset, y, railW, itemH);
		y += itemH + std::max(2, m.gap / 3);
	}
	positionCurrentOptionsForm();
}

void OptionsBrowserForm::run(W_CONTEXT *)
{
	if (laidOutSkinGeneration != currentMenuSkin().generation())
	{
		laidOutSkinGeneration = currentMenuSkin().generation();
		geometryChanged();
	}
	updateHelp();
	if (!currentOptionsForm.has_value() || !searchFilter.isEmpty())
	{
		return;
	}
	// The jump bar marks the section being read
	const auto& form = optionsForms[currentOptionsForm.value()].optionsForm;
	const uint32_t scrollPos = form->getOptionsList()->getScrollPosition();
	if (!jumpedSectionId.isEmpty() && scrollPos != jumpedScrollPos)
	{
		jumpedSectionId.clear();
	}
	const WzString sectionId = jumpedSectionId.isEmpty() ? form->currentSectionId() : jumpedSectionId;
	if (sectionId != markedSectionId)
	{
		markedSectionId = sectionId;
		std::static_pointer_cast<HorizontalButtonsWidget>(optionsFormSectionSwitcher)->markItem(sectionId);
	}
}

void OptionsBrowserForm::display(int xOffset, int yOffset)
{
	MenuSkin& skin = currentMenuSkin();
	// (with a screen frame, or in the HUD skin's window over the game, the frame draws the panel)
	if (!headerBarExternal && !(hudFramed && hudWindowSkinned()))
	{
		skin.drawPanel(WzRect(x() + xOffset, y() + yOffset, width(), height()), true);
	}
	if (!menuSkinSettings().listBackdrop || !currentOptionsForm.has_value())
	{
		return;
	}
	// The list backdrop: the panel's color behind the list, out to the right edge, so the panel's nearly opaque there
	const auto& form = optionsForms[currentOptionsForm.value()].optionsForm;
	if (!form)
	{
		return;
	}
	const MenuMetrics& m = skin.metrics();
	const PIELIGHT panel = skin.colors().panel;
	const float panelAlpha = static_cast<float>(panel.byte.a) / 255.f;
	constexpr float listAlpha = 0.97f;
	if (panelAlpha >= listAlpha)
	{
		return;
	}
	const float added = (listAlpha - panelAlpha) / (1.f - panelAlpha);
	const int left = xOffset + x() + form->x() - m.rowPadX / 2;
	const int right = xOffset + x() + width() - (headerBarExternal ? 0 : m.panelPadX);
	const int top = yOffset + y() + form->y() - m.gap;
	// (above the action bar's divider)
	const int bottom = std::min(yOffset + y() + form->y() + form->height() + m.gap, yOffset + y() + height() - (headerBarExternal ? 0 : m.panelPadBottom));
	pie_UniTransBoxFill(static_cast<float>(left), static_cast<float>(top), static_cast<float>(right), static_cast<float>(bottom), menuWithAlpha(skin.colors().panelSolid, static_cast<uint8_t>(std::lround(added * 255.f))));
}

int32_t OptionsBrowserForm::idealWidth()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	return static_cast<int32_t>(std::lround(820.f * m.scale));
}

int32_t OptionsBrowserForm::idealHeight()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	return static_cast<int32_t>(std::lround(640.f * m.scale));
}

bool OptionsBrowserForm::switchToOptionsForm(OptionsBrowserForm::Modes mode)
{
	auto it = std::find_if(optionsForms.begin(), optionsForms.end(), [mode](const OptionsFormDetails& details) { return details.mode == mode; });
	if (it == optionsForms.end())
	{
		return false;
	}
	displayOptionsForm(static_cast<size_t>(std::distance(optionsForms.begin(), it)));
	return true;
}

void OptionsBrowserForm::setSearchText(const WzString& text)
{
	search->setText(text);
	applySearch(text);
}

std::shared_ptr<OptionsForm> OptionsBrowserForm::currentForm() const
{
	return currentOptionsForm.has_value() ? optionsForms[currentOptionsForm.value()].optionsForm : nullptr;
}

/// The page's first control the keyboard can focus, in list order: the first that shows in the list, else the first
static std::shared_ptr<MenuControl> firstFocusableControl(const std::shared_ptr<OptionsForm>& page)
{
	if (!page)
	{
		return nullptr;
	}
	const auto& list = page->getOptionsList();
	std::function<std::shared_ptr<MenuControl> (const std::shared_ptr<WIDGET>&)> find = [&](const std::shared_ptr<WIDGET>& widget) -> std::shared_ptr<MenuControl> {
		if (!widget->visible())
		{
			return nullptr;
		}
		if (auto control = std::dynamic_pointer_cast<MenuControl>(widget))
		{
			if (control->focusable())
			{
				return control;
			}
		}
		for (const auto& child : widget->children())
		{
			if (auto found = find(child))
			{
				return found;
			}
		}
		return nullptr;
	};
	std::shared_ptr<MenuControl> first;
	const int listTop = list->screenGeometry().top();
	for (const auto& item : list->getItems())
	{
		auto found = find(item);
		if (!found)
		{
			continue;
		}
		if (!first)
		{
			first = found;
		}
		if (found->screenGeometry().top() >= listTop)
		{
			return found;
		}
	}
	return first;
}

static bool isInside(const std::shared_ptr<WIDGET>& widget, const std::shared_ptr<WIDGET>& container)
{
	for (auto at = widget; at != nullptr; at = at->parent())
	{
		if (at == container)
		{
			return true;
		}
	}
	return false;
}

std::shared_ptr<MenuControl> OptionsBrowserForm::routeFocus(const std::shared_ptr<MenuControl>& focused, MenuFocusKey key)
{
	if (!currentOptionsForm.has_value() || !focused)
	{
		return nullptr;
	}
	const auto& page = optionsForms[currentOptionsForm.value()];
	if (focused == page.railItem)
	{
		return (key == MenuFocusKey::Right) ? firstFocusableControl(page.optionsForm) : nullptr;
	}
	if (key == MenuFocusKey::Right || !page.optionsForm || !isInside(focused, page.optionsForm))
	{
		return nullptr;
	}
	return std::static_pointer_cast<OptionsRailItem>(page.railItem);
}

bool OptionsBrowserForm::openPageForFocus(const std::shared_ptr<MenuControl>& railItem, const std::function<void (const std::shared_ptr<MenuControl>&)>& then)
{
	auto it = std::find(railItemWidgets.begin(), railItemWidgets.end(), railItem);
	if (it == railItemWidgets.end())
	{
		return false;
	}
	const size_t idx = static_cast<size_t>(it - railItemWidgets.begin());
	auto weakSelf = std::weak_ptr<OptionsBrowserForm>(std::static_pointer_cast<OptionsBrowserForm>(shared_from_this()));
	widgScheduleTask([weakSelf, idx, then]() {
		auto strongSelf = weakSelf.lock();
		if (!strongSelf || idx >= strongSelf->optionsForms.size())
		{
			return;
		}
		strongSelf->displayOptionsForm(idx);
		if (auto control = firstFocusableControl(strongSelf->optionsForms[idx].optionsForm))
		{
			then(control);
		}
	});
	return true;
}

WzString OptionsBrowserForm::currentPageTitle() const
{
	return currentOptionsForm.has_value() ? optionsForms[currentOptionsForm.value()].untranslatedTitle : WzString();
}

std::shared_ptr<WIDGET> OptionsBrowserForm::searchField() const
{
	return search;
}

void OptionsBrowserForm::informLanguageDidChange()
{
	for (auto& details : optionsForms)
	{
		std::static_pointer_cast<OptionsRailItem>(details.railItem)->setLabel(gettext(details.untranslatedTitle.toUtf8().c_str()));
	}
	auto sectionSwitcher = std::static_pointer_cast<HorizontalButtonsWidget>(optionsFormSectionSwitcher);
	sectionSwitcher->informLanguageDidChange();

	// Trigger layout recalc
	geometryChanged();
}

// MARK: -

std::shared_ptr<OptionsBrowserForm> createOptionsBrowser(bool inGame)
{
	auto result = OptionsBrowserForm::make();
	if (inGame)
	{
		result->setHudFramed();
	}

	auto weakOptionsBrowserForm = std::weak_ptr<OptionsBrowserForm>(result);
	auto informOnLanguageChangeHandler = [weakOptionsBrowserForm]() {
		auto strongOptionsBrowserForm = weakOptionsBrowserForm.lock();
		ASSERT_OR_RETURN(, strongOptionsBrowserForm != nullptr, "No parent?");
		strongOptionsBrowserForm->informLanguageDidChange();
	};

	result->addOptionsForm(
		OptionsBrowserForm::Modes::Interface,
		[inGame, informOnLanguageChangeHandler]() { return makeInterfaceOptionsForm(inGame, informOnLanguageChangeHandler); },
		N_("Interface"), MenuIcon::Layout
	);
	if (!inGame)
	{
		result->addOptionsForm(OptionsBrowserForm::Modes::Defaults, makeDefaultsOptionsForm, N_("Defaults"), MenuIcon::Flag);
	}
	result->addOptionsForm(OptionsBrowserForm::Modes::Multiplayer, [inGame]() { return makeMultiplayerOptionsForm(inGame); }, N_("Multiplayer"), MenuIcon::Globe);
	result->addOptionsForm(OptionsBrowserForm::Modes::Graphics, makeGraphicsOptionsForm, N_("Graphics"), MenuIcon::Eye);
	result->addOptionsForm(OptionsBrowserForm::Modes::Audio, makeAudioOptionsForm, N_("Audio"), MenuIcon::Volume);
	result->addOptionsForm(OptionsBrowserForm::Modes::Controls, makeControlsOptionsForm, N_("Controls"), MenuIcon::Keyboard);
	result->addOptionsForm(OptionsBrowserForm::Modes::Gamepad, makeGamepadOptionsForm, N_("Gamepad"), MenuIcon::Gamepad);

#if !defined(__EMSCRIPTEN__) // For now, Emscripten always uses soft-fullscreen mode
	result->addOptionsForm(OptionsBrowserForm::Modes::Window, makeWindowOptionsForm, N_("Window"), MenuIcon::Desktop);
#endif

	return result;
}
