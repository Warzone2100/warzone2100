// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
 *  Widgets for displaying a list of changeable options
 */

#include "optionsform.h"
#include "src/frend.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/widget/form.h"
#include "lib/widget/label.h"
#include "lib/widget/scrollablelist.h"
#include "lib/widget/paragraph.h"
#include "lib/widget/dropdown.h"
#include "lib/widget/gridlayout.h"
#include "lib/widget/margin.h"
#include "lib/widget/popover.h"
#include "lib/netplay/netplay.h"
#include "src/multiplay.h"
#include "src/main.h"
#include "src/intimage.h"
#include "../menu/menupopups.h"
#include "../menu/menulayout.h"
#include "optionspickers.h"

#include <algorithm>

// MARK: OptionsSlider

static void displayBigSlider(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	W_SLIDER *Slider = (W_SLIDER *)psWidget;
	int x = xOffset + psWidget->x();
	int y = yOffset + psWidget->y();

	iV_DrawImage(IntImages, IMAGE_SLIDER_BIG, x, y);			// draw bdrop

	int sx = (Slider->width() - 3 - Slider->barSize) * Slider->pos / std::max<int>(Slider->numStops, 1);  // determine pos.
	iV_DrawImage(IntImages, IMAGE_SLIDER_BIGBUT, x + 3 + sx, y + 3);								//draw amount
}

OptionsSlider::OptionsSlider()
{ }

std::shared_ptr<OptionsSlider> OptionsSlider::make(int32_t minValue, int32_t maxValue, int32_t stepValue, CurrentValueFunc currentValFunc, OnChangeValueFunc onChange, bool needsStateUpdates)
{
	ASSERT_OR_RETURN(nullptr, minValue < maxValue, "minValue is not < maxValue");
	ASSERT_OR_RETURN(nullptr, stepValue > 0, "stepValue is not positive");

	std::vector<int32_t> values;
	for (int32_t value = minValue; value <= maxValue; value += stepValue)
	{
		values.push_back(value);
	}
	return make(values, currentValFunc, onChange, needsStateUpdates);
}

std::shared_ptr<OptionsSlider> OptionsSlider::make(const std::vector<int32_t>& values, CurrentValueFunc currentValFunc, OnChangeValueFunc onChange, bool needsStateUpdates)
{
	ASSERT_OR_RETURN(nullptr, values.size() >= 2, "Needs at least two values");
	ASSERT_OR_RETURN(nullptr, std::is_sorted(values.begin(), values.end()), "The values are not in ascending order");
	ASSERT_OR_RETURN(nullptr, currentValFunc != nullptr, "Invalid currentVal func");
	ASSERT_OR_RETURN(nullptr, IntImages != nullptr, "IntImages not loaded?");

	class make_shared_enabler : public OptionsSlider { };
	auto result = std::make_shared<make_shared_enabler>();
	result->values = values;

	const int32_t currentVal = currentValFunc();
	UWORD numStops = static_cast<UWORD>(values.size() - 1);
	UWORD currPos = result->posForValue(currentVal);

	W_SLDINIT sSldInit;
	sSldInit.formID		= 0;
	sSldInit.id			= 0;
	sSldInit.width		= iV_GetImageWidth(IntImages, IMAGE_SLIDER_BIG);
	sSldInit.height		= iV_GetImageHeight(IntImages, IMAGE_SLIDER_BIG);
	sSldInit.numStops	= numStops;
	sSldInit.barSize	= iV_GetImageHeight(IntImages, IMAGE_SLIDER_BIG);
	sSldInit.pos		= currPos;
	sSldInit.pDisplay	= displayBigSlider;

	result->sliderWidget = std::make_shared<W_SLIDER>(&sSldInit);
	result->currentValFunc = currentValFunc;
	result->onChangeValueFunc = onChange;
	result->needsStateUpdates = needsStateUpdates;

	auto weakParent = std::weak_ptr<OptionsSlider>(result);
	result->sliderWidget->addOnChange([weakParent](W_SLIDER& s) {
		auto strongParent = weakParent.lock();
		ASSERT_OR_RETURN(, strongParent != nullptr, "Null parent");
		strongParent->handleSliderPosChanged();
	});
	result->attach(result->sliderWidget);

	result->cachedIdealSliderWidth = iV_GetImageWidth(IntImages, IMAGE_SLIDER_BIG);
	result->updateSliderValueText(currentVal);

	return result;
}

int32_t OptionsSlider::currentValue() const
{
	return values[std::min<size_t>(sliderWidget->pos, values.size() - 1)];
}

UWORD OptionsSlider::posForValue(int32_t value) const
{
	// The last value at or below it (or the first)
	auto it = std::upper_bound(values.begin(), values.end(), value);
	if (it == values.begin())
	{
		return 0;
	}
	return static_cast<UWORD>(std::distance(values.begin(), it) - 1);
}

void OptionsSlider::setMarkValue(int32_t value)
{
	markValue = value;
	if (menuSlider)
	{
		menuSlider->setMark(static_cast<int>(posForValue(value)));
	}
}

void OptionsSlider::handleSliderPosChanged()
{
	auto newValue = currentValue();
	if (onChangeValueFunc)
	{
		onChangeValueFunc(newValue);
	}
	updateSliderValueText(newValue);
}

void OptionsSlider::updateSliderValueText(int32_t value)
{
	text = WzString::number(value);
	cacheIdealTextSize();
}

size_t OptionsSlider::maxNumValueCharacters()
{
	WzString minValueStr = WzString::number(values.front());
	WzString maxValueStr = WzString::number(values.back());
	return std::max<size_t>(minValueStr.length(), maxValueStr.length());
}

void OptionsSlider::cacheIdealTextSize()
{
	auto tmpStr = WzString("444444");
	tmpStr.truncate(maxNumValueCharacters());
	cachedIdealTextWidth = iV_GetTextWidth(tmpStr.toUtf8().c_str(), FontID) + 2;
	cachedIdealTextLineSize = iV_GetTextLineSize(FontID);
}

void OptionsSlider::setMenuStyled(bool value)
{
	if (value == (menuSlider != nullptr))
	{
		return;
	}
	if (!value)
	{
		detach(menuSlider);
		menuSlider.reset();
		sliderWidget->show();
		return;
	}
	sliderWidget->hide();
	menuSlider = MenuSlider::make(sliderWidget->pos, static_cast<int>(sliderWidget->numStops) + 1);
	auto weakSelf = std::weak_ptr<OptionsSlider>(std::static_pointer_cast<OptionsSlider>(shared_from_this()));
	menuSlider->setOnChange([weakSelf](MenuSlider &, int value) {
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "Null parent");
		strongSelf->sliderWidget->pos = static_cast<UWORD>(value);
		strongSelf->handleSliderPosChanged();
		for (const auto& handler : strongSelf->onChangeHandlers)
		{
			handler(*strongSelf);
		}
	});
	menuSlider->setDisabled(isDisabled);
	if (markValue.has_value())
	{
		menuSlider->setMark(static_cast<int>(posForValue(markValue.value())));
	}
	attach(menuSlider);
	geometryChanged();
}

bool OptionsSlider::handleMenuKey(MenuKey key)
{
	return menuSlider && menuSlider->handleKey(key);
}

void OptionsSlider::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int w = width();
	int h = height();

	if (menuSlider)
	{
		// The value at the right of the slider
		MenuSkin &skin = currentMenuSkin();
		menuValueText.setText(text);
		const int textW = std::max(cachedIdealTextWidth, menuValueText.naturalWidth(skin));
		menuValueText.drawRight(skin, WzRect(x0 + w - textW, y0, textW, h), isDisabled ? skin.colors().label : skin.colors().text);
		return;
	}

	bool isHighlight = false;

	iV_fonts fontID = wzText.getFontID();
	if (fontID == font_count || lastWidgetWidth != width() || wzText.getText() != text)
	{
		fontID = FontID;
		wzText.setText(text, fontID);
	}

	const int maxTextDisplayableWidth  = w - cachedIdealSliderWidth - (horizontalPadding * 3);
	if (wzText->width() > maxTextDisplayableWidth)
	{
		// text would exceed the bounds of the button area
		// try to shrink font so it fits
		do {
			if (fontID == font_small || fontID == font_bar)
			{
				break;
			}
			auto result = iV_ShrinkFont(fontID);
			if (!result.has_value())
			{
				break;
			}
			fontID = result.value();
			wzText.setText(text, fontID);
		} while (wzText->width() > maxTextDisplayableWidth);
	}
	lastWidgetWidth = width();

	// Draw the main text
	PIELIGHT textColor = (isHighlight) ? WZCOL_TEXT_BRIGHT : WZCOL_TEXT_MEDIUM;
	if (isDisabled)
	{
		textColor.byte.a = (textColor.byte.a / 2);
	}

	int maxDisplayableMainTextWidth = maxTextDisplayableWidth;

	int textX0 = x0 + w - horizontalPadding - std::min(maxDisplayableMainTextWidth, wzText->width());
	int textY0 = y0 + (h - wzText->lineSize()) / 2 - wzText->aboveBase();

	isTruncated = maxDisplayableMainTextWidth < wzText->width();
	if (isTruncated)
	{
		maxDisplayableMainTextWidth -= (iV_GetEllipsisWidth(wzText.getFontID()) + 2);
	}
	wzText->render(textX0, textY0, textColor, 0.0f, maxDisplayableMainTextWidth);
	if (isTruncated)
	{
		// Render ellipsis
		iV_DrawEllipsis(wzText.getFontID(), Vector2f(textX0 + maxDisplayableMainTextWidth + 2, textY0), textColor);
	}
}

void OptionsSlider::geometryChanged()
{
	int w = width();
	int h = height();

	if (w == 0 || h == 0)
	{
		return;
	}

	if (menuSlider)
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int textW = std::max(cachedIdealTextWidth, menuValueText.naturalWidth(skin));
		const int sliderW = std::max(0, w - textW - m.gap);
		const int sliderH = std::min(h, std::max(m.sliderKnob + 4, menuSlider->idealHeight()));
		menuSlider->setGeometry(0, (h - sliderH) / 2, sliderW, sliderH);
		return;
	}

	int sliderX0 = horizontalPadding;
	int sliderY0 = (h - sliderWidget->height()) / 2;
	int maxSliderWidth = w - (horizontalPadding * 2);
	int sliderWidth = std::min<int>(maxSliderWidth, cachedIdealSliderWidth);
	sliderWidget->setGeometry(sliderX0, sliderY0, sliderWidth, sliderWidget->height());
}

int32_t OptionsSlider::idealWidth()
{
	if (menuSlider)
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		menuValueText.setText(text);
		return m.sliderWidth + m.gap + std::max(cachedIdealTextWidth, menuValueText.naturalWidth(skin));
	}
	return horizontalPadding + cachedIdealSliderWidth + horizontalPadding + cachedIdealTextWidth + horizontalPadding;
}

int32_t OptionsSlider::idealHeight()
{
	if (menuSlider)
	{
		return currentMenuSkin().metrics().stepperHeight;
	}
	return (outerPaddingY * 2) + iV_GetTextLineSize(font_regular);
}

void OptionsSlider::update(bool force)
{
	if (!force && !needsStateUpdates)
	{
		return;
	}

	const int32_t value = currentValFunc();
	sliderWidget->pos = posForValue(value);
	if (menuSlider)
	{
		menuSlider->setValue(sliderWidget->pos);
	}
	updateSliderValueText(value);
}

void OptionsSlider::informAvailable(bool isAvailable)
{
	isDisabled = !isAvailable;
	if (menuSlider)
	{
		menuSlider->setDisabled(isDisabled);
	}
}

void OptionsSlider::addOnChangeHandler(std::function<void(WIDGET&)> handler)
{
	sliderWidget->addOnChange(handler);
	onChangeHandlers.push_back(handler);
}

// MARK: -

WzOptionsDropdownWidget::WzOptionsDropdownWidget()
{
	if (FrontImages != nullptr)
	{
		setDropdownCaretImage(AtlasImage(FrontImages, IMAGE_CARET_DOWN_FILL), WzSize(12, 12), Padding{0, 8, 0, 0});
	}
	else if (IntImages != nullptr && IMAGE_INTFAC_CARET_DOWN_FILL < IntImages->numImages())
	{
		// In game, where the frontend's images have been released. A mod carrying
		// an older intfac.img has no caret in it, hence the count check.
		setDropdownCaretImage(AtlasImage(IntImages, IMAGE_INTFAC_CARET_DOWN_FILL), WzSize(12, 12), Padding{0, 8, 0, 0});
	}
	else
	{
		// Neither set of images is loaded, so no caret
	}
	setStyle(DropdownWidget::DropdownMenuStyle::Separate);
	setListBackgroundColor(pal_RGBA(20,20,20,255));
}

void WzOptionsDropdownWidget::setTextAlignment(WzTextAlignment align)
{
	style &= ~(WLAB_ALIGNLEFT | WLAB_ALIGNCENTRE | WLAB_ALIGNRIGHT);
	style |= align;
}

std::shared_ptr<WIDGET> WzOptionsDropdownWidget::findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	// deliberately skip the default DropdownWidget::findMouseTargetRecursive behavior (which forwards highlighting events to the selected item)
	return WIDGET::findMouseTargetRecursive(psContext, key, wasPressed);
}

void WzOptionsDropdownWidget::setDropdownMenuStyled(bool value)
{
	menuStyled = value;
	if (menuStyled)
	{
		menuStyleDropdown(*this);
		const MenuMetrics &m = currentMenuSkin().metrics();
		currentChoicePaddingX = m.fieldPadX;
		currentChoicePaddingY = 0;
	}
	if (currentOptionChoiceDisplayWidg)
	{
		currentOptionChoiceDisplayWidg->setMenuStyled(menuStyled, MenuFont::SmallBold);
		currentOptionChoiceDisplayWidg->setPadding(currentChoicePaddingX, currentChoicePaddingY);
		updateCurrentChoiceDisplayWidgetGeometry();
	}
}

void WzOptionsDropdownWidget::display(int xOffset, int yOffset)
{
	if (menuStyled)
	{
		// The skin's field around the current choice, and its chevron
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		int x0 = xOffset + x();
		int fieldW = width();
		if ((style & WLAB_ALIGNRIGHT) && currentOptionChoiceDisplayWidg)
		{
			fieldW = std::min(width(), calculateCurrentUsedWidth());
			x0 += width() - fieldW;
		}
		const int fieldH = std::min(height(), m.fieldHeight);
		const WzRect rect(x0, yOffset + y() + (height() - fieldH) / 2, fieldW, fieldH);
		MenuState state;
		state.hover = isHighlighted && !getIsDisabled();
		state.selected = isOpen();
		state.disabled = getIsDisabled();
		skin.drawField(rect, state);
		const int size = m.chevronSize;
		skin.drawIcon(isOpen() ? MenuIcon::ChevronUp : MenuIcon::ChevronDown, WzRect(rect.right() - m.fieldPadX - size, rect.y() + (rect.height() - size) / 2, size, size), getIsDisabled() ? skin.colors().label : skin.colors().text2);
		return;
	}

	if (isOpen() || isHighlighted)
	{
		drawOpenedHighlight(xOffset, yOffset);
	}

	if (!getIsDisabled())
	{
		drawDropdownCaretImage(xOffset, yOffset, WZCOL_TEXT_MEDIUM);
	}
}

void WzOptionsDropdownWidget::geometryChanged()
{
	updateCurrentChoiceDisplayWidgetGeometry();
	DropdownWidget::geometryChanged();
}

void WzOptionsDropdownWidget::drawOpenedHighlight(int xOffset, int yOffset)
{
	int x0 = xOffset + x();
	int y0 = yOffset + y();
	int w = width();
	int h = height();

	if (currentOptionChoiceDisplayWidg)
	{
		PIELIGHT backgroundColor;
		if (isHighlighted)
		{
			backgroundColor = WZCOL_MENU_SCORE_BUILT;
		}
		else
		{
			backgroundColor = WZCOL_FORM_DARK;
			backgroundColor.byte.a = std::min<uint8_t>(backgroundColor.byte.a, 60);
		}
		int backX0 = x0;
		int backX1 = backX0 + w;
		if (style & WLAB_ALIGNRIGHT)
		{
			int highlightWidth = currentOptionChoiceDisplayWidg->width() + paddingLeft;
			int itemWidth = getItemDisplayWidth();
			backX0 = (x0 + itemWidth) - highlightWidth;
		}
		int backY0 = y0;
		int backY1 = backY0 + h;
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, backgroundColor);
	}
}

void WzOptionsDropdownWidget::drawSelectedItem(const std::shared_ptr<WIDGET>& item, const WzRect& displayArea)
{
	// no-op because we handle this with the currentOptionChoiceDisplayWidg
}

void WzOptionsDropdownWidget::highlight(W_CONTEXT *psContext)
{
	isHighlighted = true;
	if (currentOptionChoiceDisplayWidg)
	{
		currentOptionChoiceDisplayWidg->setDisplayHighlighted(true);
	}
}

void WzOptionsDropdownWidget::highlightLost()
{
	isHighlighted = false;
	if (currentOptionChoiceDisplayWidg)
	{
		currentOptionChoiceDisplayWidg->setDisplayHighlighted(false);
	}
}

int WzOptionsDropdownWidget::calculateDropdownListScreenPosX() const
{
	// align with left side of current displayed text label (if possible)
	int xPos = currentOptionChoiceDisplayWidg->screenPosX();
	int displayWidth = calculateDropdownListDisplayWidth();
	if (xPos + displayWidth > screenWidth)
	{
		xPos = std::max<int>(screenWidth - displayWidth, 0);
	}
	return xPos;
}

int WzOptionsDropdownWidget::calculateDropdownListDisplayWidth() const
{
	return std::max<int>(calculateCurrentUsedWidth(), DropdownWidget::calculateDropdownListDisplayWidth());
}

int WzOptionsDropdownWidget::calculateCurrentUsedWidth() const
{
	int result = getCaretImageUsedWidth();
	if (currentOptionChoiceDisplayWidg)
	{
		result += currentOptionChoiceDisplayWidg->idealWidth();
	}
	return result;
}

void WzOptionsDropdownWidget::onSelectedItemChanged()
{
	auto item = getSelectedItem();
	if (!currentOptionChoiceDisplayWidg)
	{
		currentOptionChoiceDisplayWidg = WzOptionsChoiceWidget::make(font_regular_bold);
		if (menuStyled)
		{
			currentOptionChoiceDisplayWidg->setMenuStyled(true, MenuFont::SmallBold);
		}
		currentOptionChoiceDisplayWidg->setPadding(currentChoicePaddingX, currentChoicePaddingY);
		currentOptionChoiceDisplayWidg->setTransparentToMouse(true);
		currentOptionChoiceDisplayWidg->setHighlightBackgroundColor(pal_RGBA(0,0,0,0));
		attach(currentOptionChoiceDisplayWidg);
	}
	currentOptionChoiceDisplayWidg->setString(item->getString());
	updateCurrentChoiceDisplayWidgetGeometry();

	DropdownWidget::onSelectedItemChanged();
}

void WzOptionsDropdownWidget::setCurrentChoicePadding(int horizontal, int vertical)
{
	currentChoicePaddingX = horizontal;
	currentChoicePaddingY = vertical;
	if (currentOptionChoiceDisplayWidg)
	{
		currentOptionChoiceDisplayWidg->setPadding(currentChoicePaddingX, currentChoicePaddingY);
		updateCurrentChoiceDisplayWidgetGeometry();
	}
}

void WzOptionsDropdownWidget::updateCurrentChoiceDisplayWidgetGeometry()
{
	if (currentOptionChoiceDisplayWidg)
	{
		int maxItemWidth = getItemDisplayWidth();
		int itemWidth = std::min<int>(maxItemWidth, currentOptionChoiceDisplayWidg->idealWidth());
		int itemHeight = currentOptionChoiceDisplayWidg->idealHeight();
		int itemX0 = 0;
		if (style & WLAB_ALIGNRIGHT)
		{
			itemX0 = maxItemWidth - itemWidth;
		}
		else
		{
			itemX0 = 0;
		}
		int itemY0 = (height() - itemHeight) / 2;
		if (menuStyled)
		{
			itemHeight = std::min(height(), itemHeight);
			itemY0 = (height() - itemHeight) / 2;
		}
		currentOptionChoiceDisplayWidg->setGeometry(itemX0, itemY0, itemWidth, itemHeight);
	}
}

int32_t WzOptionsDropdownWidget::idealWidth()
{
	return calculateCurrentUsedWidth() + paddingLeft;
}

int32_t WzOptionsDropdownWidget::idealHeight()
{
	if (menuStyled)
	{
		// (as tall as a chip, to sit with the segments and switches in the rows)
		return currentMenuSkin().metrics().chipHeight;
	}
	return std::max<int32_t>((currentOptionChoiceDisplayWidg) ? currentOptionChoiceDisplayWidg->idealHeight() : 0, DropdownWidget::idealHeight());
}

// MARK: - WzOptionsChoiceWidget

WzOptionsChoiceWidget::WzOptionsChoiceWidget(iV_fonts desiredFontID)
: FontID(desiredFontID)
{
	highlightBackgroundColor = WZCOL_MENU_SCORE_BUILT;
}

std::shared_ptr<WzOptionsChoiceWidget> WzOptionsChoiceWidget::make(iV_fonts desiredFontID)
{
	class make_shared_enabler: public WzOptionsChoiceWidget {
	public:
		make_shared_enabler(iV_fonts desiredFontID)
		: WzOptionsChoiceWidget(desiredFontID)
		{ }
	};
	auto widget = std::make_shared<make_shared_enabler>(desiredFontID);
	return widget;
}

void WzOptionsChoiceWidget::recalcIconDrawSize()
{
	auto scaledIconSize = scaleIconSizeFor(width(), height());
	iconDrawWidth = scaledIconSize.width();
	iconDrawHeight = scaledIconSize.height();
}

WzSize WzOptionsChoiceWidget::scaleIconSizeFor(optional<int> width, optional<int> height)
{
	WzSize result;
	if (!icon)
	{
		return result;
	}

	int iconMaxWidth = width.value_or(INT_MAX) - (horizontalPadding * 2);
	int iconMaxHeight = height.value_or(INT_MAX) - (verticalPadding * 2);

	result.setWidth(icon->Width);
	result.setHeight(icon->Height);
	if (result.width() <= iconMaxWidth && result.height() <= iconMaxHeight)
	{
		return result;
	}

	float widthScale = 1.f;
	float heightScale = 1.f;
	if (result.width() > iconMaxWidth)
	{
		widthScale = float(iconMaxWidth) / result.width();
	}
	if (result.height() > iconMaxHeight)
	{
		heightScale = float(iconMaxHeight) / result.height();
	}
	float scale = std::min<float>(widthScale, heightScale);
	result.setWidth(static_cast<int>(result.width() * scale));
	result.setHeight(static_cast<int>(result.height() * scale));
	return result;
}

void WzOptionsChoiceWidget::setMenuStyled(bool value, MenuFont role)
{
	menuStyled = value;
	menuText.setRole(role);
	menuText.setText(text);
	if (menuStyled)
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		horizontalPadding = m.fieldPadX;
		verticalPadding = 0;
	}
}

int32_t WzOptionsChoiceWidget::idealWidth()
{
	if (menuStyled)
	{
		MenuSkin &skin = currentMenuSkin();
		int result = (horizontalPadding * 2) + menuText.naturalWidth(skin);
		if (icon)
		{
			result += skin.metrics().smallIconSize + iconPaddingAfter;
		}
		return result;
	}
	int result = (horizontalPadding * 2) + wzText.getTextWidth();
	if (icon)
	{
		result += (scaleIconSizeFor(nullopt, idealHeight()).width() + iconPaddingAfter);
	}
	return result;
}

int32_t WzOptionsChoiceWidget::idealHeight()
{
	if (menuStyled)
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		return std::max(m.fieldHeight, m.minTouchHeight) + (verticalPadding * 2);
	}
	return (verticalPadding * 2) + wzText.getTextLineSize();
}

void WzOptionsChoiceWidget::setString(WzString string)
{
	text = string;
	menuText.setText(string);
	wzText.setText(string, FontID); // any time the string is changed, set wzText to the desired string & FontID, so we can calculate the ideal width + height
}

void WzOptionsChoiceWidget::setIcon(const AtlasImageDef *icon_)
{
	icon = icon_;
}

void WzOptionsChoiceWidget::setDisabled(bool value)
{
	isDisabled = value;
}

bool WzOptionsChoiceWidget::getIsDisabled() const
{
	return isDisabled;
}

void WzOptionsChoiceWidget::setDisplayHighlighted(bool highlighted)
{
	forceDisplayHighlight = highlighted;
}

void WzOptionsChoiceWidget::setPadding(int horizontal, int vertical)
{
	horizontalPadding = horizontal;
	verticalPadding = vertical;
}

void WzOptionsChoiceWidget::setTextAlignment(WzTextAlignment align)
{
	style &= ~(WLAB_ALIGNLEFT | WLAB_ALIGNCENTRE | WLAB_ALIGNRIGHT);
	style |= align;
}

void WzOptionsChoiceWidget::setHighlightBackgroundColor(PIELIGHT color)
{
	highlightBackgroundColor = color;
}

std::string WzOptionsChoiceWidget::getTip()
{
	if (menuStyled)
	{
		return menuText.truncated() ? text.toUtf8() : std::string();
	}
	if (!isTruncated) {
		return "";
	}
	return text.toUtf8();
}

WzString WzOptionsChoiceWidget::getString() const
{
	return text;
}

void WzOptionsChoiceWidget::highlight(W_CONTEXT *psContext)
{
	isHighlighted = true;
}

void WzOptionsChoiceWidget::highlightLost()
{
	isHighlighted = false;
}

void WzOptionsChoiceWidget::geometryChanged()
{
	recalcIconDrawSize();
}

void WzOptionsChoiceWidget::run(W_CONTEXT *)
{
	wzText.tick();
}

void WzOptionsChoiceWidget::screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight)
{
	// use as a signal that we should re-check any font scaling or layout calculations (as display scaling setting may have changed)
	if (wzText.getFontID() != FontID)
	{
		wzText.setText(text, FontID);
	}
	wzText.resetCachedDimensions();
}

void WzOptionsChoiceWidget::displayMenuStyled(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(x() + xOffset, y() + yOffset, width(), height());
	MenuState state;
	state.hover = !isDisabled && (isHighlighted || forceDisplayHighlight);
	state.disabled = isDisabled;
	// (a dropdown's look draws the item's hover and selection)
	int textX0 = rect.x() + horizontalPadding;
	int textW = rect.width() - horizontalPadding * 2;
	if (icon)
	{
		const int size = m.smallIconSize;
		const int iconW = std::max(1, static_cast<int>(icon->Width) * size / std::max(1, static_cast<int>(icon->Height)));
		int iconX0 = textX0;
		if (style & WLAB_ALIGNRIGHT)
		{
			iconX0 = rect.right() - horizontalPadding - std::min(textW, menuText.naturalWidth(skin)) - iconW - iconPaddingAfter;
		}
		else
		{
			textX0 += iconW + iconPaddingAfter;
		}
		textW -= iconW + iconPaddingAfter;
		iV_DrawImage2(icon, iconX0, rect.y() + (rect.height() - size) / 2, iconW, size);
	}
	const PIELIGHT colour = isDisabled ? skin.colors().label : skin.rowTextColor(state);
	const WzRect textRect(textX0, rect.y(), std::max(0, textW), rect.height());
	if (style & WLAB_ALIGNRIGHT)
	{
		menuText.drawRight(skin, textRect, colour);
	}
	else
	{
		menuText.drawLeft(skin, textRect, colour);
	}
}

void WzOptionsChoiceWidget::display(int xOffset, int yOffset)
{
	if (menuStyled)
	{
		displayMenuStyled(xOffset, yOffset);
		return;
	}
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int w = width();
	int h = height();

	bool isHighlight = !isDisabled && (isHighlighted || forceDisplayHighlight);

	iV_fonts fontID = wzText.getFontID();
	if (fontID == font_count || lastWidgetWidth != width() || wzText.getText() != text)
	{
		fontID = FontID;
		wzText.setText(text, fontID);
	}

	int availableButtonTextWidth = w - (horizontalPadding * 2);
	if (iconDrawWidth > 0)
	{
		availableButtonTextWidth -= (iconDrawWidth + iconPaddingAfter);
	}
	if (wzText->width() > availableButtonTextWidth)
	{
		// text would exceed the bounds of the button area
		// try to shrink font so it fits
		do {
			if (fontID == font_small || fontID == font_bar)
			{
				break;
			}
			auto result = iV_ShrinkFont(fontID);
			if (!result.has_value())
			{
				break;
			}
			fontID = result.value();
			wzText.setText(text, fontID);
		} while (wzText->width() > availableButtonTextWidth);
	}
	lastWidgetWidth = width();

	// Draw background (if highlighted)
	if (isHighlight && !highlightBackgroundColor.isTransparent())
	{
		pie_UniTransBoxFill(x0, y0, x0 + w, y0 + h, highlightBackgroundColor);
	}

	// Draw the main text
	PIELIGHT textColor = WZCOL_TEXT_BRIGHT;
	if (isDisabled)
	{
		textColor.byte.a = (textColor.byte.a / 2);
	}

	int maxDisplayableMainTextWidth = availableButtonTextWidth;

	int textX0 = 0;
	if (style & WLAB_ALIGNRIGHT)
	{
		textX0 = x0 + w - horizontalPadding - std::min(maxDisplayableMainTextWidth, wzText->width());
	}
	else
	{
		textX0 = x0 + horizontalPadding;
		if (iconDrawWidth > 0)
		{
			textX0 += (iconDrawWidth + iconPaddingAfter);
		}
	}
	int textY0 = y0 + (h - wzText->lineSize()) / 2 - wzText->aboveBase();

	isTruncated = maxDisplayableMainTextWidth < wzText->width();
	if (isTruncated)
	{
		maxDisplayableMainTextWidth -= (iV_GetEllipsisWidth(wzText.getFontID()) + 2);
	}
	wzText->render(textX0, textY0, textColor, 0.0f, maxDisplayableMainTextWidth);
	if (isTruncated)
	{
		// Render ellipsis
		iV_DrawEllipsis(wzText.getFontID(), Vector2f(textX0 + maxDisplayableMainTextWidth + 2, textY0), textColor);
	}

	if (icon)
	{
		int iconX0 = x0 + horizontalPadding;
		if (style & WLAB_ALIGNRIGHT)
		{
			iconX0 = x0 + w - horizontalPadding - std::min(availableButtonTextWidth, wzText->width()) - (iconDrawWidth + iconPaddingAfter);
		}
		int iconY0 = y0 + (h - iconDrawHeight) / 2;
		iV_DrawImage2(icon, iconX0, iconY0, iconDrawWidth, iconDrawHeight);
	}
}

typedef WzOptionsChoiceWidget WzOptionsLabelWidget;

// MARK: - WzClickableOptionsChoiceWidget

WzClickableOptionsChoiceWidget::WzClickableOptionsChoiceWidget(iV_fonts desiredFontID)
: WzOptionsChoiceWidget(desiredFontID)
{ }

std::shared_ptr<WzClickableOptionsChoiceWidget> WzClickableOptionsChoiceWidget::make(iV_fonts desiredFontID)
{
	class make_shared_enabler: public WzClickableOptionsChoiceWidget {
	public:
		make_shared_enabler(iV_fonts desiredFontID)
		: WzClickableOptionsChoiceWidget(desiredFontID)
		{ }
	};
	auto widget = std::make_shared<make_shared_enabler>(desiredFontID);
	return widget;
}

void WzClickableOptionsChoiceWidget::addOnClickHandler(const OnClickHandler& onClickFunc)
{
	onClickHandlers.push_back(onClickFunc);
}

void WzClickableOptionsChoiceWidget::clicked(W_CONTEXT *, WIDGET_KEY key)
{
	if (getIsDisabled())
	{
		return;
	}

	if (key == WKEY_PRIMARY || key == WKEY_SECONDARY)
	{
		mouseDownOnWidget = true;
	}
}

/* Respond to a mouse button up */
void WzClickableOptionsChoiceWidget::released(W_CONTEXT *, WIDGET_KEY key)
{
	if (getIsDisabled())
	{
		mouseDownOnWidget = false;
		return;
	}

	if (key == WKEY_PRIMARY || key == WKEY_SECONDARY)
	{
		if (mouseDownOnWidget)
		{
			/* Call all onClick event handlers */
			for (auto it = onClickHandlers.begin(); it != onClickHandlers.end(); it++)
			{
				auto onClickHandler = *it;
				if (onClickHandler)
				{
					onClickHandler(*this, key);
				}
			}
			mouseDownOnWidget = false;
		}
	}
}

/* Respond to a mouse moving over a button */
void WzClickableOptionsChoiceWidget::highlight(W_CONTEXT *psContext)
{
	WzOptionsChoiceWidget::highlight(psContext);
}

/* Respond to the mouse moving off a button */
void WzClickableOptionsChoiceWidget::highlightLost()
{
	mouseDownOnWidget = false;
	WzOptionsChoiceWidget::highlightLost();
}

// MARK: - OptionValueChangerInterface

OptionValueChangerInterface::~OptionValueChangerInterface()
{ }

// MARK: - OptionInfo

OptionInfo::OptionInfo(const WzString& optionId, const WzString& displayName, const WzString& helpDescription)
: optionId(optionId)
, displayName(displayName)
, helpDescription(helpDescription)
{ }

OptionInfo& OptionInfo::addAvailabilityCondition(const OptionAvailabilityCondition& condition)
{
	availabilityConditions.push_back(condition);
	return *this;
}

OptionInfo& OptionInfo::setRequiresRestart(bool val)
{
	bRequiresRestart = val;
	return *this;
}

OptionInfo& OptionInfo::addTag(const WzString& untranslatedLabel, MenuTone tone)
{
	tags.push_back({untranslatedLabel, tone});
	return *this;
}

OptionInfo& OptionInfo::setIsPreset(bool val)
{
	bIsPreset = val;
	return *this;
}

WzString OptionInfo::getTranslatedDisplayName() const
{
	if (displayName.isEmpty()) { return {}; }
	return gettext(displayName.toUtf8().c_str());
}

WzString OptionInfo::getTranslatedHelpDescription() const
{
	if (helpDescription.isEmpty()) { return {}; }
	return gettext(helpDescription.toUtf8().c_str());
}

bool OptionInfo::isAvailable() const
{
	return std::all_of(availabilityConditions.begin(), availabilityConditions.end(), [&](const OptionAvailabilityCondition& condition) -> bool {
		return condition(*this).available;
	});
}

std::vector<OptionInfo::AvailabilityResult> OptionInfo::getAvailabilityResults() const
{
	std::vector<AvailabilityResult> result;
	result.reserve(availabilityConditions.size());
	for (const auto& condition : availabilityConditions)
	{
		result.push_back(condition(*this));
	}
	return result;
}

bool OptionInfo::requiresRestart() const
{
	return bRequiresRestart;
}

bool OptionInfo::isPreset() const
{
	return bIsPreset;
}

// MARK: - OptionAvailabilityConditions

OptionInfo::AvailabilityResult IsNotInGame(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = GetGameMode() != GS_NORMAL;
	result.localizedUnavailabilityReason = _("Not editable while in a game.");
	return result;
}

OptionInfo::AvailabilityResult IsNotMultiplayer(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	const bool bIsTrueMultiplayerGame = bMultiPlayer && NetPlay.bComms;
	result.available = !bIsTrueMultiplayerGame;
	result.localizedUnavailabilityReason = _("Not editable while in a multiplayer game.");
	return result;
}

// MARK: - OptionsSection

OptionsSection::OptionsSection(const WzString& displayName, const WzString& helpDescription)
: displayName(displayName)
, helpDescription(helpDescription)
{ }

const WzString& OptionsSection::sectionId() const
{
	// just use the original (base language) displayName as the sectionId
	return displayName;
}

WzString OptionsSection::getTranslatedDisplayName() const
{
	if (displayName.isEmpty()) { return {}; }
	return gettext(displayName.toUtf8().c_str());
}

WzString OptionsSection::getTranslatedHelpDescription() const
{
	if (helpDescription.isEmpty()) { return {}; }
	return gettext(helpDescription.toUtf8().c_str());
}

// MARK: - OptionsValueChangerWidgetWrapper

class OptionsValueChangerWidgetWrapper : public W_FORM
{
public:
	static std::shared_ptr<OptionsValueChangerWidgetWrapper> wrap(const std::shared_ptr<WIDGET>& optionValueChangerWidget);

	int32_t idealWidth() override;
	int32_t idealHeight() override;

	void enable(bool value = true);
	void disable();
	/// In the menu style, a disabled changer draws its own disabled look (no overlay)
	void setMenuStyled(bool value) { menuStyled = value; }

	std::shared_ptr<WIDGET> getOptionValueChangerWidget() const { return optionValueChangerWidget; };

protected:
	void display(int xOffset, int yOffset) override;
	void displayRecursive(WidgetGraphicsContext const &context) override; // for handling disabled overlay
	void geometryChanged() override;
private:
	std::shared_ptr<WIDGET> optionValueChangerWidget;
	bool menuStyled = false;
};

std::shared_ptr<OptionsValueChangerWidgetWrapper> OptionsValueChangerWidgetWrapper::wrap(const std::shared_ptr<WIDGET>& optionValueChangerWidget)
{
	auto result = std::make_shared<OptionsValueChangerWidgetWrapper>();
	result->optionValueChangerWidget = optionValueChangerWidget;
	result->attach(optionValueChangerWidget);
	return result;
}

int32_t OptionsValueChangerWidgetWrapper::idealWidth()
{
	return optionValueChangerWidget->idealWidth();
}

int32_t OptionsValueChangerWidgetWrapper::idealHeight()
{
	return optionValueChangerWidget->idealHeight();
}

void OptionsValueChangerWidgetWrapper::geometryChanged()
{
	// The optionValueChangerWidget should be right-aligned inside the wrapper, and a maximum width of its idealWidth()
	auto w = width();
	auto h = height();
	auto idealWidgetWidth = optionValueChangerWidget->idealWidth();

	int widgX0 = (idealWidgetWidth < w) ? (w - idealWidgetWidth) : 0;
	int widgY0 = 0;
	int widgWidth = std::min(idealWidgetWidth, w);
	int widgHeight = h;
	optionValueChangerWidget->setGeometry(widgX0, widgY0, widgWidth, widgHeight);
}

void OptionsValueChangerWidgetWrapper::display(int xOffset, int yOffset)
{
	// no-op
}

void OptionsValueChangerWidgetWrapper::displayRecursive(WidgetGraphicsContext const &context)
{
	// call parent displayRecursive
	W_FORM::displayRecursive(context);

	if (disableChildren)
	{
		// when children are disabled on a W_FORM or subclass, WIDGET::displayRecursive does not actually draw children - but in this case we actually want to
		auto childrenContext = context.translatedBy(x(), y()).setAllowChildDisplayRecursiveIfSelfClipped(false);
		// Display the widgets on this widget.
		// NOTE: Draw them in the opposite order that clicks are processed, so behavior matches the visual.
		// i.e. Since findMouseTargetRecursive handles processing children in decreasing z-order (i.e. "top-down")
		//      we want to draw things in list order (bottom-up) so the "top-most" is drawn last
		for (auto const &child: children())
		{
			if (child->visible())
			{
				child->displayRecursive(childrenContext);
			}
		}

		bool widgetIsClipped = !context.clipContains(geometry());
		if (!widgetIsClipped && !menuStyled)
		{
			// "over-draw" with the disabled color over the contained changer widget
			int x0 = context.getXOffset() + x();
			int y0 = context.getYOffset() + y();
			int widgX0 = x0 + optionValueChangerWidget->x();
			int widgY0 = y0 + optionValueChangerWidget->y();
			int widgX1 = widgX0 + optionValueChangerWidget->width();
			int widgY1 = widgY0 + optionValueChangerWidget->height();
			pie_UniTransBoxFill(widgX0, widgY0, widgX1, widgY1, WZCOL_TRANSPARENT_BOX);
		}
	}
}

void OptionsValueChangerWidgetWrapper::enable(bool enableValue)
{
	disableChildren = !enableValue;
}

void OptionsValueChangerWidgetWrapper::disable()
{
	disableChildren = true; // skips processing clicks / mouse for all children
}

// MARK: - Options Row Widgets

class OptionsRowWidgetBase: public MenuControl
{
public:
	virtual void setIsHighlighted(bool val) = 0;
	/// The row's height at a width, in the menu style
	virtual int32_t menuHeightForWidth(int32_t w) { return idealHeight(); }
	virtual void setMenuStyled(bool value) { menuStyled = value; }
	/// In the menu style: the row shows only its name and control, and its help shows outside the list
	/// (OptionsForm::setMenuHelpOutside)
	void setMenuHelpOutside(bool value) { menuHelpOutside = value; }
	bool focusable() const override { return false; }
	// (only an option row's control takes clicks, so the gamepad's cursor snaps to it rather than to the row)
	bool isGamepadCursorMagnetTarget() const override { return false; }
	void clicked(W_CONTEXT *, WIDGET_KEY) override { }
	void released(W_CONTEXT *, WIDGET_KEY) override { }
	void highlight(W_CONTEXT *) override { }
	void highlightLost() override { }
protected:
	bool menuStyled = false;
	bool menuHelpOutside = false;
};

class OptionsPaddingRow: public OptionsRowWidgetBase
{
public:
	static std::shared_ptr<OptionsPaddingRow> make(int paddingHeight);

	void setIsHighlighted(bool val) override;

	int32_t idealWidth() override;
	int32_t idealHeight() override;
	int32_t menuHeightForWidth(int32_t) override { return 0; }
protected:
	void display(int xOffset, int yOffset) override;
private:
	int32_t paddingHeight = 0;
};

std::shared_ptr<OptionsPaddingRow> OptionsPaddingRow::make(int paddingHeight)
{
	class make_shared_enabler: public OptionsPaddingRow {};
	auto result = std::make_shared<make_shared_enabler>();
	result->paddingHeight = paddingHeight;
	result->setGeometry(0, 0, result->idealWidth(), result->idealHeight());
	return result;
}

void OptionsPaddingRow::setIsHighlighted(bool)
{
	// no-op
}

int32_t OptionsPaddingRow::idealWidth()
{
	return 100;
}

int32_t OptionsPaddingRow::idealHeight()
{
	return paddingHeight;
}

void OptionsPaddingRow::display(int xOffset, int yOffset)
{
	// no-op
}

/// A card row's room at its left and right: its card lines up with the rows' dividers
static int32_t optionsCardInsetX()
{
	return currentMenuSkin().metrics().rowPadX;
}

// MARK: OptionsWidgetRow

/// A widget of its own as a row (OptionsForm::addWidgetRow)
class OptionsWidgetRow: public OptionsRowWidgetBase
{
public:
	static std::shared_ptr<OptionsWidgetRow> make(const std::shared_ptr<WIDGET>& content)
	{
		class make_shared_enabler: public OptionsWidgetRow {};
		auto result = std::make_shared<make_shared_enabler>();
		result->content = content;
		result->attach(content);
		result->setGeometry(0, 0, result->idealWidth(), result->idealHeight());
		return result;
	}

	void setIsHighlighted(bool) override { }
	int32_t idealWidth() override { return content->idealWidth() + 2 * optionsCardInsetX(); }
	int32_t idealHeight() override { return content->idealHeight(); }
	int32_t menuHeightForWidth(int32_t w) override
	{
		content->setGeometry(optionsCardInsetX(), 0, std::max(0, w - 2 * optionsCardInsetX()), content->height());
		return content->idealHeight();
	}
	void geometryChanged() override { content->setGeometry(optionsCardInsetX(), 0, std::max(0, width() - 2 * optionsCardInsetX()), height()); }
protected:
	void display(int, int) override { }
private:
	std::shared_ptr<WIDGET> content;
};

// MARK: OptionsCardRow

/// A widget across the list, between the rows (see OptionsForm::addCard())
class OptionsCardRow: public OptionsRowWidgetBase
{
public:
	static std::shared_ptr<OptionsCardRow> make(const std::shared_ptr<WIDGET>& card);

	void setIsHighlighted(bool) override { }
	int32_t idealWidth() override { return card->idealWidth() + 2 * optionsCardInsetX(); }
	int32_t idealHeight() override { return card->idealHeight() + bottomGap(); }
	int32_t menuHeightForWidth(int32_t) override { return idealHeight(); }
protected:
	void geometryChanged() override;
	void display(int, int) override { }
private:
	static int32_t bottomGap() { return currentMenuSkin().metrics().gap; }
	std::shared_ptr<WIDGET> card;
};

std::shared_ptr<OptionsCardRow> OptionsCardRow::make(const std::shared_ptr<WIDGET>& card)
{
	class make_shared_enabler: public OptionsCardRow {};
	auto result = std::make_shared<make_shared_enabler>();
	result->card = card;
	result->attach(card);
	result->setGeometry(0, 0, result->idealWidth(), result->idealHeight());
	return result;
}

void OptionsCardRow::geometryChanged()
{
	card->setGeometry(optionsCardInsetX(), 0, std::max(0, width() - 2 * optionsCardInsetX()), std::max(0, height() - bottomGap()));
}

// MARK: OptionsSectionRow

class OptionsSectionRow: public OptionsRowWidgetBase
{
public:
	static std::shared_ptr<OptionsSectionRow> make(const WzString& sectionName, const WzString& sectionDescription = WzString());

	void setIsHighlighted(bool val) override;
	void setShowBottomBorder(bool show) { showBottomBorder = show; }
	/// The line under the title (in the menu style)
	void setShowDivider(bool show) { showDivider = show; }
	void setSectionName(const WzString& sectionName, const WzString& sectionDescription = WzString());
	/// No space above it (the first row in the list)
	void setIsFirst(bool value) { isFirst = value; }

	int32_t idealWidth() override;
	int32_t idealHeight() override;
	int32_t menuHeightForWidth(int32_t w) override;
	void geometryChanged() override;

	void flashHighlight();
protected:
	void display(int xOffset, int yOffset) override;
private:
	void displayMenuStyled(int xOffset, int yOffset);
	int32_t menuTopGap() const;
	std::shared_ptr<W_LABEL> m_labelWidget;
	MenuText menuLabel{MenuFont::Eyebrow};
	MenuText menuDescription{MenuFont::RowSub};
	bool showBottomBorder = false;
	bool showDivider = true;
	bool isFirst = false;
	optional<uint32_t> flashHighlightStart = nullopt;
	const int32_t outerPaddingX = 1;
	const int32_t outerPaddingY = 8;
	const int32_t innerPaddingX = 4;
};

std::shared_ptr<OptionsSectionRow> OptionsSectionRow::make(const WzString& sectionName, const WzString& sectionDescription)
{
	class make_shared_enabler: public OptionsSectionRow {};
	auto result = std::make_shared<make_shared_enabler>();

	result->m_labelWidget = std::make_shared<W_LABEL>();
	result->m_labelWidget->setFont(font_regular_bold, WZCOL_TEXT_MEDIUM);
	result->m_labelWidget->setTextAlignment(WLAB_ALIGNLEFT);
	result->attach(result->m_labelWidget);
	result->setSectionName(sectionName, sectionDescription);
	result->m_labelWidget->setGeometry(0, 0, result->m_labelWidget->idealWidth(), result->m_labelWidget->idealHeight());

	result->setGeometry(0, 0, result->idealWidth(), result->idealHeight());

	return result;
}

void OptionsSectionRow::setIsHighlighted(bool)
{
	// no-op
}

void OptionsSectionRow::setSectionName(const WzString& sectionName, const WzString& sectionDescription)
{
	m_labelWidget->setString(sectionName);
	menuLabel.setText(sectionName.toUpper());
	menuDescription.setText(sectionDescription);
}

int32_t OptionsSectionRow::idealWidth()
{
	return (outerPaddingX * 2) + (innerPaddingX * 2) + m_labelWidget->idealWidth();
}

int32_t OptionsSectionRow::idealHeight()
{
	return (outerPaddingY * 2) + m_labelWidget->idealHeight();
}

int32_t OptionsSectionRow::menuTopGap() const
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return isFirst ? m.sectionGap / 2 : m.sectionGap + m.gap;
}

int32_t OptionsSectionRow::menuHeightForWidth(int32_t)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	int32_t h = menuTopGap() + menuLabel.lineSize(skin) + m.gap / 2;
	if (!menuDescription.empty() && skin.size() != MenuSize::Compact && !menuHelpOutside)
	{
		h += menuDescription.lineSize(skin);
	}
	return h + m.gap / 2;
}

void OptionsSectionRow::geometryChanged()
{
	m_labelWidget->setGeometry(outerPaddingX + innerPaddingX, outerPaddingY, width() - (outerPaddingX * 2) - (innerPaddingX * 2), height() - (outerPaddingY * 2));
	m_labelWidget->show(!menuStyled);
}

void OptionsSectionRow::displayMenuStyled(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	if (flashHighlightStart.has_value())
	{
		auto delta = realTime - flashHighlightStart.value();
		if (delta < 500)
		{
			PIELIGHT flashColor = skin.colors().accent;
			flashColor.byte.a = static_cast<uint8_t>(90 - static_cast<int>((float(delta) / 500.f) * 90));
			pie_UniTransBoxFill(x0, y0 + menuTopGap() / 2, x0 + width(), y0 + height(), flashColor);
		}
		else
		{
			flashHighlightStart.reset();
		}
	}
	const int textX0 = x0 + m.rowPadX;
	const int textW = width() - 2 * m.rowPadX;
	int lineY = y0 + menuTopGap();
	const int labelH = menuLabel.lineSize(skin);
	menuLabel.drawLeft(skin, WzRect(textX0, lineY, textW, labelH), skin.colors().label);
	lineY += labelH + m.gap / 2;
	if (!menuDescription.empty() && skin.size() != MenuSize::Compact && !menuHelpOutside)
	{
		menuDescription.drawLeft(skin, WzRect(textX0, lineY, textW, menuDescription.lineSize(skin)), skin.colors().text2);
	}
	// The line under the title, at the top of the section's first row, as the lines between the rows
	if (showDivider)
	{
		skin.drawDivider(x0 + m.rowPadX, x0 + width() - m.rowPadX, y0 + height() - 1);
	}
}

void OptionsSectionRow::display(int xOffset, int yOffset)
{
	if (menuStyled)
	{
		displayMenuStyled(xOffset, yOffset);
		return;
	}

	int x0 = xOffset + x();
	int y0 = yOffset + y();
	int x1 = x0 + width();
	int y1 = y0 + height();

	if (flashHighlightStart.has_value())
	{
		auto delta = realTime - flashHighlightStart.value();
		if (delta < 500)
		{
			PIELIGHT flashColor = WZCOL_MENU_SCORE_BUILT;
			uint8_t alphaValue = 180 - static_cast<uint8_t>((float(delta) / 500.f) * 180);
			flashColor.byte.a = alphaValue;
			pie_UniTransBoxFill(x0, y0, x1 - 1, y1 - ((showBottomBorder) ? 1 : 0), flashColor);
		}
		else
		{
			flashHighlightStart.reset();
		}
	}

	if (showBottomBorder)
	{
		int bottomBorderX0 = x0 + outerPaddingX;
		int bottomBorderX1 = x1 - outerPaddingX;
		int bottomBorderY0 = y1 - 1;
		int bottomBorderY1 = bottomBorderY0 + 1;
		PIELIGHT lineColor = WZCOL_TEXT_MEDIUM;
		lineColor.byte.a = (lineColor.byte.a / 2);
		pie_UniTransBoxFill(bottomBorderX0, bottomBorderY0, bottomBorderX1, bottomBorderY1, lineColor);
	}
}

void OptionsSectionRow::flashHighlight()
{
	flashHighlightStart = realTime;
}

// MARK: OptionRow

class OptionRow: public OptionsRowWidgetBase
{
protected:
	OptionRow() { }
public:
	static std::shared_ptr<OptionRow> make(const OptionInfo& optionInfo, const std::shared_ptr<WzOptionsLabelWidget>& labelWidget, const std::shared_ptr<OptionsValueChangerWidgetWrapper>& wrappedOptionValueChangerWidget, int16_t indentLevel = 0);

	void setParentOptionsForm(const std::shared_ptr<OptionsForm>& parentOptionsForm);
	void setIsHighlighted(bool val) override;
	void setMenuStyled(bool value) override
	{
		OptionsRowWidgetBase::setMenuStyled(value);
		m_wrappedOptionValueChangerWidget->setMenuStyled(value);
	}
	void setShowBottomBorder(bool show) { showBottomBorder = show; }
	void setPresetStyle(bool preset) { presetStyle = preset; }
	void flashHighlight();
	/// Updates the name, tags, description and locked reason from the option (after a language change, or a change
	/// of its availability)
	void updateMenuTexts(const OptionInfo& optionInfo);
	/// Whether the description was cut to fit (the help popover then shows it whole)
	bool menuDescriptionTruncated() const { return descriptionTruncated; }

	int32_t idealWidth() override;
	int32_t idealHeight() override;
	int32_t menuHeightForWidth(int32_t w) override;
	void geometryChanged() override;

	bool focusable() const override { return menuStyled && (style & WIDG_HIDDEN) == 0; }
	bool handleKey(MenuKey key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;

	const WzString& optionId() const { return m_optionId; }
	const WzString& menuTitleText() const { return menuTitle.getText(); }
	bool isMenuStacked() { return menuStacked(width()); }
	bool isAvailable() const { return available; }
	std::shared_ptr<WzOptionsLabelWidget> getLabelWidget() const { return m_labelWidget; }
	std::shared_ptr<OptionsValueChangerWidgetWrapper> getWrappedOptionValueChangerWidget() const { return m_wrappedOptionValueChangerWidget; }

protected:
	void display(int xOffset, int yOffset) override;
private:
	inline int32_t leftIndent() { return static_cast<int32_t>(m_indentLevel) * indentPaddingPerLevel; }
	void displayMenuStyled(int xOffset, int yOffset);
	void layOutMenuStyled();
	/// Lays out the description for a text width (cached by width and skin)
	void layOutDescription(int32_t textWidth);
	int32_t menuTextBlockHeight();
	int32_t menuTagsWidth();
	bool menuStacked(int32_t w);
	int32_t menuPadY() const;
private:
	WzString m_optionId;
	std::shared_ptr<WzOptionsLabelWidget> m_labelWidget;
	std::shared_ptr<OptionsValueChangerWidgetWrapper> m_wrappedOptionValueChangerWidget;
	std::weak_ptr<OptionsForm> m_weakParentForm;
	int16_t m_indentLevel = 0;
	optional<uint32_t> flashHighlightStart = nullopt;
	bool presetStyle = false;
	bool showBottomBorder = false;
	bool isHighlighted = false;
	const int32_t outerPaddingX = 1;
	const int32_t outerPaddingY = 0;
	const int32_t innerPaddingX = 6;
	const int32_t indentPaddingPerLevel = 10;
	const int32_t minimumLabelWidth = 100;

	// Menu style
	MenuText menuTitle{MenuFont::BodyBold};
	std::vector<std::pair<MenuText, MenuTone>> menuTags;
	WzString description;
	WzString lockedReason;
	bool available = true;
	std::vector<std::unique_ptr<WzText>> descriptionLines;
	int32_t descriptionWidth = -1;
	uint32_t descriptionGeneration = UINT32_MAX;
	bool descriptionTruncated = false;
};

std::shared_ptr<OptionRow> OptionRow::make(const OptionInfo& optionInfo, const std::shared_ptr<WzOptionsLabelWidget>& labelWidget, const std::shared_ptr<OptionsValueChangerWidgetWrapper>& wrappedOptionValueChangerWidget, int16_t indentLevel)
{
	class make_shared_enabler: public OptionRow {};
	auto result = std::make_shared<make_shared_enabler>();
	result->m_optionId = optionInfo.optionId;
	result->m_indentLevel = indentLevel;

	result->m_labelWidget = labelWidget;
	result->attach(result->m_labelWidget);

	result->m_wrappedOptionValueChangerWidget = wrappedOptionValueChangerWidget;
	result->attach(result->m_wrappedOptionValueChangerWidget);

	result->updateMenuTexts(optionInfo);

	return result;
}

void OptionRow::updateMenuTexts(const OptionInfo& optionInfo)
{
	menuTitle.setText(optionInfo.getTranslatedDisplayName());
	menuTags.clear();
	if (optionInfo.requiresRestart())
	{
		menuTags.push_back({MenuText(MenuFont::Badge), MenuTone::Muted});
		menuTags.back().first.setText(_("Restart"));
	}
	for (const auto& tag : optionInfo.getTags())
	{
		menuTags.push_back({MenuText(MenuFont::Badge), tag.second});
		menuTags.back().first.setText(gettext(tag.first.toUtf8().c_str()));
	}
	const WzString newDescription = optionInfo.getTranslatedHelpDescription();
	WzString newLockedReason;
	available = true;
	for (const auto& result : optionInfo.getAvailabilityResults())
	{
		if (!result.available)
		{
			available = false;
			if (newLockedReason.isEmpty())
			{
				newLockedReason = result.localizedUnavailabilityReason;
			}
		}
	}
	if (newDescription != description || newLockedReason != lockedReason)
	{
		description = newDescription;
		lockedReason = newLockedReason;
		descriptionWidth = -1;
	}
}

int32_t OptionRow::idealWidth()
{
	return (outerPaddingX * 2) + leftIndent() + std::max<int>(m_labelWidget->idealWidth(), minimumLabelWidth) + innerPaddingX + m_wrappedOptionValueChangerWidget->idealWidth();
}

int32_t OptionRow::idealHeight()
{
	return (outerPaddingY * 2) + std::max<int32_t>(m_labelWidget->idealHeight(), m_wrappedOptionValueChangerWidget->idealHeight()) + (showBottomBorder ? 1 : 0);
}

int32_t OptionRow::menuPadY() const
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return std::max(4, m.segmentPadY + 2);
}

int32_t OptionRow::menuTagsWidth()
{
	MenuSkin &skin = currentMenuSkin();
	int32_t result = 0;
	for (auto& tag : menuTags)
	{
		result += skin.metrics().gap / 2 + MenuBadge::sizeFor(tag.first, skin).width();
	}
	if (!available && menuHelpOutside)
	{
		result += skin.metrics().gap / 2 + skin.metrics().smallIconSize * 3 / 4;
	}
	return result;
}

bool OptionRow::menuStacked(int32_t w)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int32_t textRoom = w - 2 * m.rowPadX - leftIndent() - m.rowGap - m_wrappedOptionValueChangerWidget->idealWidth();
	int32_t wanted = std::min(menuTitle.naturalWidth(skin) + menuTagsWidth(), static_cast<int32_t>(150 * m.scale));
	if (!description.isEmpty() && available && skin.size() != MenuSize::Compact && !menuHelpOutside)
	{
		// Room for the description to read in its two lines
		const int32_t naturalDescriptionWidth = static_cast<int32_t>(iV_GetTextWidth(description, skin.font(MenuFont::RowSub)));
		wanted = std::max(wanted, std::min(naturalDescriptionWidth, static_cast<int32_t>(220 * m.scale)));
	}
	return textRoom < wanted;
}

void OptionRow::layOutDescription(int32_t textWidth)
{
	MenuSkin &skin = currentMenuSkin();
	if (textWidth == descriptionWidth && skin.generation() == descriptionGeneration)
	{
		return;
	}
	descriptionWidth = textWidth;
	descriptionGeneration = skin.generation();
	descriptionLines.clear();
	descriptionTruncated = false;
	const bool compact = skin.size() == MenuSize::Compact;
	// Locked: the game's reason, in place of the description (one line in the Compact layout)
	const WzString& text = !available && !lockedReason.isEmpty() ? lockedReason : description;
	if (menuHelpOutside || text.isEmpty() || textWidth <= 0 || (compact && available))
	{
		descriptionTruncated = !text.isEmpty() && available && !menuHelpOutside;
		return;
	}
	const iV_fonts font = skin.font(MenuFont::RowSub);
	const size_t maxLines = compact ? 1 : 2;
	int32_t lineWidth = textWidth;
	if (!available)
	{
		// (room for the lock icon)
		lineWidth -= skin.metrics().smallIconSize * 3 / 4 + skin.metrics().gap / 2;
	}
	auto laidOut = wzLayoutTextLines(text, font, static_cast<unsigned int>(std::max(1, lineWidth)));
	for (size_t i = 0; i < laidOut.size() && i < maxLines; ++i)
	{
		const bool last = (i + 1 == maxLines) && laidOut.size() > maxLines;
		WzString joined;
		// The last line takes the rest of the text, cut with an ellipsis (the help popover shows it whole)
		for (size_t j = i; j < (last ? laidOut.size() : i + 1); ++j)
		{
			if (j > i)
			{
				// (the layout drops the space where it breaks a line)
				joined.append(" ");
			}
			for (const auto& fragment : laidOut[j])
			{
				joined.append(fragment.text);
			}
		}
		auto line = std::make_unique<WzText>();
		line->setText(joined, font, static_cast<int>(lineWidth));
		descriptionTruncated = descriptionTruncated || last;
		descriptionLines.push_back(std::move(line));
	}
}

int32_t OptionRow::menuTextBlockHeight()
{
	MenuSkin &skin = currentMenuSkin();
	int32_t h = menuTitle.lineSize(skin);
	if (!descriptionLines.empty())
	{
		h += 2 + static_cast<int32_t>(descriptionLines.size()) * iV_GetTextLineSize(skin.font(MenuFont::RowSub));
	}
	return h;
}

int32_t OptionRow::menuHeightForWidth(int32_t w)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const bool stacked = menuStacked(w);
	const int32_t textW = w - 2 * m.rowPadX - leftIndent() - (stacked ? 0 : m.rowGap + m_wrappedOptionValueChangerWidget->idealWidth());
	layOutDescription(textW);
	const int32_t padY = menuPadY();
	const int32_t controlH = m_wrappedOptionValueChangerWidget->idealHeight();
	int32_t h = stacked ? padY + menuTextBlockHeight() + m.gap / 2 + controlH + padY : std::max(menuTextBlockHeight(), controlH) + 2 * padY;
	int32_t minimum = std::max(m.rowHeight, static_cast<int32_t>(std::lround(56.f * m.scale)));
	if (skin.size() == MenuSize::Compact)
	{
		minimum = std::max(m.minTouchHeight, m.rowHeightOneLine);
	}
	else if (menuHelpOutside || descriptionLines.empty())
	{
		// (one line: the name and the control)
		minimum = std::max(m.minTouchHeight, static_cast<int32_t>(std::lround(42.f * m.scale)));
	}
	return std::max(h, minimum);
}

void OptionRow::layOutMenuStyled()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int32_t w = width();
	const int32_t h = height();
	m_labelWidget->hide();
	const bool stacked = menuStacked(w);
	const int32_t textW = w - 2 * m.rowPadX - leftIndent() - (stacked ? 0 : m.rowGap + m_wrappedOptionValueChangerWidget->idealWidth());
	layOutDescription(textW);
	const int32_t controlW = std::min(m_wrappedOptionValueChangerWidget->idealWidth(), w - 2 * m.rowPadX);
	const int32_t controlH = std::min(m_wrappedOptionValueChangerWidget->idealHeight(), h);
	const int32_t controlX0 = w - m.rowPadX - controlW;
	const int32_t controlY0 = stacked ? h - menuPadY() - controlH : (h - controlH) / 2;
	m_wrappedOptionValueChangerWidget->setGeometry(controlX0, controlY0, controlW, controlH);
}

void OptionRow::geometryChanged()
{
	int32_t w = width();
	int32_t h = height();

	if (w == 0 || h == 0)
	{
		return;
	}

	if (menuStyled)
	{
		layOutMenuStyled();
		return;
	}
	m_labelWidget->show();

	int32_t leftIndentWidth = leftIndent();
	int32_t availableWidthForWidgets = w - (outerPaddingX * 2) - leftIndentWidth - innerPaddingX;
	int32_t availableWidgetHeight = h - (outerPaddingY * 2) - (showBottomBorder ? 1 : 0);

	int32_t labelWidth = m_labelWidget->idealWidth();
	int32_t valueChangerWidth = m_wrappedOptionValueChangerWidget->idealWidth();

	if (labelWidth + valueChangerWidth > availableWidthForWidgets)
	{
		// Must shrink label widget below its ideal width
		int32_t shrinkByTotalWidth = (labelWidth + valueChangerWidth) - availableWidthForWidgets;
		int32_t shrinkLabelByWidth = std::min<int32_t>(shrinkByTotalWidth, (labelWidth > minimumLabelWidth) ? labelWidth - minimumLabelWidth : 0);
		labelWidth -= shrinkLabelByWidth;
		shrinkByTotalWidth -= shrinkLabelByWidth;
		if (shrinkByTotalWidth > 0)
		{
			// Must also shrink the valueChangerWidget?
			valueChangerWidth -= shrinkByTotalWidth;
			if (valueChangerWidth < minimumLabelWidth)
			{
				valueChangerWidth = minimumLabelWidth;
				debug(LOG_WZ, "Dimensions too small");
			}
		}
	}

	// label is left-aligned, with left padding based on indentLevel
	int32_t labelX0 = outerPaddingX + leftIndentWidth;
	int32_t labelHeight = std::min<int32_t>(m_labelWidget->idealHeight(), availableWidgetHeight);
	int32_t labelY0 = outerPaddingY + ((availableWidgetHeight - labelHeight) / 2);
	m_labelWidget->setGeometry(labelX0, labelY0, labelWidth, labelHeight);

	// valueChanger is right-aligned
	int32_t valueChangerX0 = w - outerPaddingX - valueChangerWidth;
	int32_t valueChangerHeight = std::min<int32_t>(m_wrappedOptionValueChangerWidget->idealHeight(), availableWidgetHeight);
	int32_t valueChangerY0 = outerPaddingY + ((availableWidgetHeight - valueChangerHeight) / 2);
	m_wrappedOptionValueChangerWidget->setGeometry(valueChangerX0, valueChangerY0, valueChangerWidth, valueChangerHeight);
}

void OptionRow::displayMenuStyled(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	MenuState state;
	state.hover = isHighlighted && !focused;
	state.selected = focused;
	// (the line under the row stays while the pointer is over it, so the rows keep their edges)
	skin.drawRow(rect, state, !focused);

	if (flashHighlightStart.has_value())
	{
		auto delta = realTime - flashHighlightStart.value();
		if (delta < 500)
		{
			PIELIGHT flashColor = skin.colors().accent;
			flashColor.byte.a = static_cast<uint8_t>(90 - static_cast<int>((float(delta) / 500.f) * 90));
			pie_UniTransBoxFill(rect.left(), rect.top(), rect.right(), rect.bottom(), flashColor);
		}
		else
		{
			flashHighlightStart.reset();
		}
	}

	const bool stacked = menuStacked(rect.width());
	const int32_t textX0 = rect.x() + m.rowPadX + leftIndent();
	const int32_t textW = rect.width() - 2 * m.rowPadX - leftIndent() - (stacked ? 0 : m.rowGap + m_wrappedOptionValueChangerWidget->idealWidth());
	layOutDescription(textW);
	const int32_t blockH = menuTextBlockHeight();
	const int32_t padY = menuPadY();
	int32_t lineY = stacked ? rect.y() + padY : rect.y() + (rect.height() - blockH) / 2;

	// Name, then its tags
	const int32_t titleH = menuTitle.lineSize(skin);
	const int32_t tagsW = menuTagsWidth();
	const int32_t titleW = std::min(menuTitle.naturalWidth(skin), std::max(0, textW - tagsW));
	MenuState titleState;
	titleState.hover = state.hover;
	PIELIGHT titleColour = available ? skin.rowTextColor(titleState) : skin.colors().text2;
	menuTitle.drawLeft(skin, WzRect(textX0, lineY, titleW, titleH), titleColour);
	int32_t tagX = textX0 + titleW;
	for (auto& tag : menuTags)
	{
		tagX += m.gap / 2;
		const WzSize size = MenuBadge::sizeFor(tag.first, skin);
		if (tagX + size.width() > textX0 + textW)
		{
			break;
		}
		MenuBadge::draw(tag.first, tag.second, WzRect(tagX, lineY + (titleH - size.height()) / 2, size.width(), size.height()), skin);
		tagX += size.width();
	}
	if (!available && menuHelpOutside)
	{
		// Locked: a lock after the name (the help card says why)
		const int32_t size = m.smallIconSize * 3 / 4;
		tagX += m.gap / 2;
		skin.drawIcon(MenuIcon::Lock, WzRect(tagX, lineY + (titleH - size) / 2, size, size), skin.colors().label);
	}
	lineY += titleH + 2;

	// The description, or the reason it's locked
	if (!descriptionLines.empty())
	{
		const int32_t lineH = iV_GetTextLineSize(skin.font(MenuFont::RowSub));
		int32_t lineX0 = textX0;
		if (!available)
		{
			const int32_t size = m.smallIconSize * 3 / 4;
			skin.drawIcon(MenuIcon::Lock, WzRect(textX0, lineY + (lineH - size) / 2, size, size), skin.colors().label);
			lineX0 += size + m.gap / 2;
		}
		const PIELIGHT colour = available ? skin.colors().text2 : skin.colors().label;
		for (auto& line : descriptionLines)
		{
			line->render(static_cast<float>(lineX0), static_cast<float>(lineY - line->aboveBase()), colour);
			lineY += lineH;
		}
	}
}

void OptionRow::display(int xOffset, int yOffset)
{
	if (menuStyled)
	{
		displayMenuStyled(xOffset, yOffset);
		return;
	}

	int x0 = xOffset + x();
	int y0 = yOffset + y();
	int x1 = x0 + width();
	int y1 = y0 + height();

	if (presetStyle)
	{
		pie_UniTransBoxFill(x0, y0, x1 - 1, y1 - ((showBottomBorder) ? 1 : 0), pal_RGBA(0, 0, 0, 60));
	}

	if (isHighlighted)
	{
		PIELIGHT highlightColor = WZCOL_MENU_SCORE_BUILT;
		highlightColor.byte.a = highlightColor.byte.a / 2;
		pie_UniTransBoxFill(x0, y0, x1 - 1, y1 - ((showBottomBorder) ? 1 : 0), highlightColor);
	}

	if (flashHighlightStart.has_value())
	{
		auto delta = realTime - flashHighlightStart.value();
		if (delta < 500)
		{
			PIELIGHT flashColor = pal_RGBA(16, 150, 2, 255);
			uint8_t alphaValue = 180 - static_cast<uint8_t>((float(delta) / 500.f) * 180);
			flashColor.byte.a = alphaValue;
			pie_UniTransBoxFill(x0, y0, x1 - 1, y1 - ((showBottomBorder) ? 1 : 0), flashColor);
		}
		else
		{
			flashHighlightStart.reset();
		}
	}

	if (showBottomBorder)
	{
		int bottomBorderX0 = x0 + outerPaddingX;
		int bottomBorderX1 = x1 - outerPaddingX;
		int bottomBorderY0 = y1 - 1;
		int bottomBorderY1 = bottomBorderY0 + 1;
		PIELIGHT lineColor = WZCOL_TEXT_MEDIUM;
		lineColor.byte.a = (lineColor.byte.a / 2);
		pie_UniTransBoxFill(bottomBorderX0, bottomBorderY0, bottomBorderX1, bottomBorderY1, lineColor);
	}
}

bool OptionRow::handleKey(MenuKey key)
{
	if (!available)
	{
		return false;
	}
	auto changer = std::dynamic_pointer_cast<OptionValueChangerInterface>(m_wrappedOptionValueChangerWidget->getOptionValueChangerWidget());
	if (changer && changer->handleMenuKey(key))
	{
		return true;
	}
	return false;
}

void OptionRow::released(W_CONTEXT *, WIDGET_KEY key)
{
	// A click beside a toggle flips it, as a click on it would
	if (key != WKEY_PRIMARY || !available)
	{
		return;
	}
	auto toggle = std::dynamic_pointer_cast<OptionsToggleSwitch>(m_wrappedOptionValueChangerWidget->getOptionValueChangerWidget());
	if (toggle)
	{
		toggle->handleMenuKey(MenuKey::Activate);
	}
}

std::string OptionRow::getTip()
{
	if (menuStyled && menuTitle.truncated())
	{
		return menuTitle.getText().toUtf8();
	}
	return std::string();
}

void OptionRow::setParentOptionsForm(const std::shared_ptr<OptionsForm>& parentOptionsForm)
{
	m_weakParentForm = parentOptionsForm;
}

void OptionRow::setIsHighlighted(bool newValue)
{
	isHighlighted = newValue;
	m_labelWidget->setDisplayHighlighted(isHighlighted);
}

void OptionRow::flashHighlight()
{
	flashHighlightStart = realTime;
}

// MARK: - OptionsForm

std::shared_ptr<OptionsForm> OptionsForm::make()
{
	class make_shared_enabler : public OptionsForm { };
	auto result = std::make_shared<make_shared_enabler>();
	result->initialize();
	return result;
}

OptionsForm::OptionsForm()
{ }

OptionsForm::~OptionsForm()
{
	if (currentHelpPopoverWidget)
	{
		currentHelpPopoverWidget->close();
		currentHelpPopoverWidget.reset();
	}
}

void OptionsForm::initialize()
{
	optionsList = ScrollableListWidget::make();
	optionsList->setPadding({1, 0, 1, 0});
	optionsList->setItemSpacing(0);
	attach(optionsList);
}

int32_t OptionsForm::idealWidth()
{
	return optionsList->idealWidth();
}

int32_t OptionsForm::idealHeight()
{
	return optionsList->idealHeight();
}

// MARK: WzHelpPopoverWidget

std::shared_ptr<WzHelpPopoverWidget> WzHelpPopoverWidget::make(const OptionInfo& optionInfo, const std::vector<OptionChoiceHelpDescription>& choiceHelpDescriptions, int32_t paragraphWidth, iV_fonts baseFontId, bool menuStyled)
{
	class make_shared_enabler : public WzHelpPopoverWidget { };
	auto result = std::make_shared<make_shared_enabler>();
	if (!result->initialize(optionInfo, choiceHelpDescriptions, paragraphWidth, baseFontId, menuStyled))
	{
		return nullptr;
	}
	result->setGeometry(0, 0, result->idealWidth(), result->idealHeight());
	return result;
}

WzHelpPopoverWidget::WzHelpPopoverWidget()
{ }

bool WzHelpPopoverWidget::initialize(const OptionInfo& optionInfo, const std::vector<OptionChoiceHelpDescription>& choiceHelpDescriptions, int32_t paragraphWidth, iV_fonts baseFontId, bool menuStyled_)
{
	menuStyled = menuStyled_;
	auto baseFont = iV_FontModifyBold(baseFontId, false).value_or(baseFontId);
	auto baseFontBold = iV_FontModifyBold(baseFontId, true).value_or(baseFontId);
	PIELIGHT textColor = WZCOL_TEXT_BRIGHT;
	if (menuStyled)
	{
		const MenuSkin& skin = currentMenuSkin();
		baseFont = skin.font(MenuFont::Body);
		baseFontBold = skin.font(MenuFont::BodyBold);
		textColor = skin.colors().text;
		// (a popover's padding and line spacing)
		outerPadding = static_cast<int32_t>(std::lround(13.f * skin.metrics().scale));
	}

	auto availabilityResults = optionInfo.getAvailabilityResults();
	bool optionIsAvailable = std::all_of(availabilityResults.begin(), availabilityResults.end(), [](const OptionInfo::AvailabilityResult& result) -> bool {
		return result.available;
	});

	// Build description paragraph
	paragraph = std::make_shared<Paragraph>();
	bool wroteALine = false;
	paragraph->setLineSpacing(menuStyled ? static_cast<uint32_t>(menuLineSpacing(baseFont)) : 1);

	// Add general option info text description
	paragraph->setFont(baseFont);
	paragraph->setFontColour(textColor);
	WzString optionHelpDescription = optionInfo.getTranslatedHelpDescription();
	if (!optionHelpDescription.isEmpty())
	{
		paragraph->addText(optionHelpDescription);
		wroteALine = true;
	}

	if (optionIsAvailable)
	{
		for (const auto& choiceHelpDesc : choiceHelpDescriptions)
		{
			if (choiceHelpDesc.helpDescription.isEmpty())
			{
				continue;
			}

			if (wroteALine)
			{
				paragraph->addText("\n \n");
			}

			// Add a bold string with the displayName and then append the choice help description
			if (!choiceHelpDesc.displayName.isEmpty())
			{
				paragraph->setFont(baseFontBold);
				paragraph->addText(choiceHelpDesc.displayName + ": ");
			}
			paragraph->setFont(baseFont);
			paragraph->addText(choiceHelpDesc.helpDescription);

			wroteALine = true;
		}

		if (optionInfo.requiresRestart())
		{
			if (wroteALine)
			{
				paragraph->addText("\n \n");
			}

			paragraph->setFont(baseFontBold);
			paragraph->addText(WzString("* ") + _("Takes effect on game restart"));
			wroteALine = true;

			paragraph->setFont(baseFont);
		}
	}
	else
	{
		for (const auto& result : availabilityResults)
		{
			if (result.available)
			{
				continue;
			}

			if (wroteALine)
			{
				paragraph->addText("\n \n");
			}

			// Add a bold string with the
			if (!result.localizedUnavailabilityReason.isEmpty())
			{
				paragraph->setFont(baseFontBold);
				paragraph->addText(result.localizedUnavailabilityReason);
				wroteALine = true;
			}
		}
	}

	if (!wroteALine)
	{
		return false;
	}

	attach(paragraph);
	paragraph->setGeometry(0, 0, paragraphWidth, 100); // paragraph calculates actual height based on width

	return true;
}

int32_t WzHelpPopoverWidget::idealWidth()
{
	return (outerPadding * 2) + paragraph->width();
}

int32_t WzHelpPopoverWidget::idealHeight()
{
	return (outerPadding * 2) + paragraph->height();
}

void WzHelpPopoverWidget::display(int xOffset, int yOffset)
{
	int x0 = xOffset + x();
	int y0 = yOffset + y();
	if (menuStyled)
	{
		currentMenuSkin().drawDialogFrame(WzRect(x0, y0, width(), height()), MenuShapeKind::Card);
		return;
	}
	// display background
	pie_UniTransBoxFill(x0, y0, x0 + width(), y0 + height(), pal_RGBA(20, 20, 20, 200));
}

void WzHelpPopoverWidget::geometryChanged()
{
	int w = width();
	int h = height();

	int desiredParagraphWidth = w - (outerPadding * 2);
	int maxParagraphHeight = h - (outerPadding * 2);
	paragraph->setGeometry(outerPadding, outerPadding, desiredParagraphWidth, maxParagraphHeight);
}

void OptionsForm::openHelpPopover(const OptionInfo& optionInfo, const std::vector<OptionChoiceHelpDescription>& choiceHelpDescriptions, const std::shared_ptr<WIDGET>& parent)
{
	closeHelpPopover();

	int32_t paragraphWidth = std::min<int32_t>(240, std::max<int32_t>(width() - 100, 240));
	if (menuStyled)
	{
		paragraphWidth = static_cast<int32_t>(std::lround(300.f * currentMenuSkin().metrics().scale));
	}
	auto helpWidget = WzHelpPopoverWidget::make(optionInfo, choiceHelpDescriptions, paragraphWidth, font_small, menuStyled);
	if (!helpWidget)
	{
		// nothing to display
		return;
	}
	if (menuStyled)
	{
		// On a short screen, wider and so shorter, to fit under the control
		const WzRect area = MenuLayout::current().area();
		const int32_t roomBelow = area.bottom() - (parent->screenPosY() + parent->height());
		const int32_t widest = area.width();
		while (helpWidget->height() > roomBelow && paragraphWidth < widest)
		{
			paragraphWidth = std::min(widest, paragraphWidth * 3 / 2);
			auto wider = WzHelpPopoverWidget::make(optionInfo, choiceHelpDescriptions, paragraphWidth, font_small, menuStyled);
			if (!wider)
			{
				break;
			}
			helpWidget = wider;
		}
	}

	// Then open a popover with the paragraph as the widget
	currentHelpPopoverWidget = PopoverWidget::makePopover(parent, helpWidget, PopoverWidget::Style::NonInteractive, PopoverWidget::Alignment::RightOfParent, Vector2i(0, menuStyled ? 0 : 10));
	// (the menu skin's card draws its shadow)
	currentHelpPopoverWidget->setDrawsDropShadow(!menuStyled);
}

void OptionsForm::closeHelpPopover()
{
	if (!currentHelpPopoverWidget)
	{
		return;
	}
	currentHelpPopoverWidget->close();
	currentHelpPopoverWidget.reset();
}

void OptionsForm::handleStartedRowEditing(const WzString& optionId)
{
	closeHelpPopover();

	auto it = optionDetailsMap.find(optionId);
	ASSERT_OR_RETURN(, it != optionDetailsMap.end(), "Could not find OptionRow for: %s", optionId.toUtf8().c_str());
	auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(it->second.idxInOptionsList));
	ASSERT_OR_RETURN(, row != nullptr, "Could not find OptionRow for: %s", optionId.toUtf8().c_str());

	capturedEditingRowWidget = row;
}

void OptionsForm::handleEndedRowEditing(const WzString& optionId)
{
	auto it = optionDetailsMap.find(optionId);
	ASSERT_OR_RETURN(, it != optionDetailsMap.end(), "Could not find OptionRow for: %s", optionId.toUtf8().c_str());
	auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(it->second.idxInOptionsList));
	ASSERT_OR_RETURN(, row != nullptr, "Could not find OptionRow for: %s", optionId.toUtf8().c_str());

	if (row != capturedEditingRowWidget)
	{
		debug(LOG_INFO, "Ignorning call for non-current captured editing row widget: %s", optionId.toUtf8().c_str());
	}

	capturedEditingRowWidget = nullptr;
}

void OptionsForm::display(int xOffset, int yOffset)
{
	// no-op
}

bool OptionsForm::hasOptionsThatRequireRestart() const
{
	for (auto& i : optionDetailsMap)
	{
		if (i.second.info.requiresRestart())
		{
			return true;
		}
	}
	return false;
}

bool OptionsForm::jumpToSectionId(const WzString& sectionId)
{
	auto it = sectionDetailsMap.find(sectionId);
	if (it == sectionDetailsMap.end())
	{
		return false;
	}
	auto idx = it->second.idxInOptionsList;
	optionsList->scrollToItem(idx);
	if (auto sectionRow = std::dynamic_pointer_cast<OptionsSectionRow>(optionsList->getItemAtIdx(idx)))
	{
		sectionRow->flashHighlight();
	}
	return true;
}

bool OptionsForm::jumpToOptionId(const WzString& optionId)
{
	auto it = optionDetailsMap.find(optionId);
	if (it == optionDetailsMap.end())
	{
		return false;
	}
	jumpToItemIdx(it->second.idxInOptionsList, true);
	return true;
}

std::shared_ptr<MenuControl> OptionsForm::revealOptionRow(const WzString& optionId)
{
	auto it = optionDetailsMap.find(optionId);
	if (it == optionDetailsMap.end())
	{
		return nullptr;
	}
	jumpToItemIdx(it->second.idxInOptionsList, false);
	return std::dynamic_pointer_cast<MenuControl>(optionsList->getItemAtIdx(it->second.idxInOptionsList));
}

size_t OptionsForm::numSections() const
{
	return optionDetailsMap.size();
}

std::vector<OptionsSection> OptionsForm::getSectionInfos() const
{
	std::vector<OptionsSection> result;
	for (const auto& sectionId : orderedSectionIds)
	{
		auto it = sectionDetailsMap.find(sectionId);
		if (it == sectionDetailsMap.end())
		{
			continue;
		}
		result.push_back(it->second.info);
	}
	return result;
}

void OptionsForm::setMaxListWidth(int32_t maxListWidth_)
{
	maxListWidth = maxListWidth_;
	geometryChanged();
}

void OptionsForm::setRefreshOptionsOnScreenSizeChange(bool enabled)
{
	refreshOptionsOnScreenSizeChange = enabled;
}

bool OptionsForm::jumpToItemIdx(size_t idx, bool flash)
{
	if (flash)
	{
		// A jump puts the row a third of the way down the list, clear of its faded edges
		optionsList->scrollToItem(idx);
		const uint32_t position = optionsList->getScrollPosition();
		const uint32_t third = static_cast<uint32_t>(std::max(0, optionsList->height() / 3));
		optionsList->setScrollPosition(position > third ? position - third : 0);

		if (auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(idx)))
		{
			row->flashHighlight();
		}
	}
	else
	{
		optionsList->scrollEnsureItemVisible(idx);
	}
	return true;
}

void OptionsForm::addSection(const OptionsSection& optionsSection, bool bottomBorder /*= false*/)
{
	if (optionsList->numItems() > 0)
	{
		// Add "padding" row above the section row
		auto paddingRow = OptionsPaddingRow::make(20);
		paddingRow->show(!menuStyled);
		optionsList->addItem(paddingRow);
	}

	auto optionsSectionWidget = OptionsSectionRow::make(optionsSection.getTranslatedDisplayName(), optionsSection.getTranslatedHelpDescription());
	optionsSectionWidget->setShowBottomBorder(bottomBorder);
	optionsSectionWidget->setMenuStyled(menuStyled);
	optionsSectionWidget->setMenuHelpOutside(menuHelpOutside);
	optionsSectionWidget->setIsFirst(sectionDetailsMap.empty());
	measuredRowsWidth = -1;

	// Store mapping
	auto insertResult = sectionDetailsMap.insert({optionsSection.sectionId(), {optionsSection, optionsSectionWidget, 0}});
	ASSERT_OR_RETURN(, insertResult.second, "Option section already added to OptionsForm: %s", optionsSection.sectionId().toUtf8().c_str());
	orderedSectionIds.push_back(optionsSection.sectionId());

	// Add options section widget to list
	size_t itemListIdx = optionsList->addItem(optionsSectionWidget);
	insertResult.first->second.idxInOptionsList = itemListIdx;
}

void OptionsForm::addWidgetRow(const std::shared_ptr<WIDGET>& widget)
{
	// A section's title right above it has no line under it: the widget draws its own card
	if (!orderedSectionIds.empty())
	{
		const SectionDetails &section = sectionDetailsMap.at(orderedSectionIds.back());
		if (section.idxInOptionsList + 1 == optionsList->numItems())
		{
			if (auto sectionRow = std::dynamic_pointer_cast<OptionsSectionRow>(section.optionSectionWidget))
			{
				sectionRow->setShowDivider(false);
			}
		}
	}
	auto row = OptionsWidgetRow::make(widget);
	row->setMenuStyled(menuStyled);
	row->show(menuStyled && searchFilter.isEmpty());
	measuredRowsWidth = -1;
	optionsList->addItem(row);
}

void OptionsForm::addCard(const std::shared_ptr<WIDGET>& card)
{
	optionsList->addItem(OptionsCardRow::make(card));
	measuredRowsWidth = -1;
}

static WzString getOptionInfoTranslatedDisplayName(const OptionInfo& optionInfo)
{
	WzString result = optionInfo.getTranslatedDisplayName();
	if (optionInfo.requiresRestart())
	{
		result.append("*");
	}
	return result;
}

void OptionsForm::addOptionInternal(const OptionInfo& optionInfo, const std::shared_ptr<WIDGET>& optionValueChangerWidget, bool bottomBorder /*= false*/, int16_t indentLevel /*= 0*/)
{
	auto pWeakOptionsForm = std::weak_ptr<OptionsForm>(std::dynamic_pointer_cast<OptionsForm>(shared_from_this()));

	// Create left side widget for displaying the Option label / display name
	auto optionLabelWidget = WzOptionsLabelWidget::make(optionInfo.isPreset() ? font_regular_bold : font_regular);
	optionLabelWidget->setString(getOptionInfoTranslatedDisplayName(optionInfo));
	optionLabelWidget->setPadding(4, 8);
	optionLabelWidget->setTextAlignment(WLAB_ALIGNLEFT);
	optionLabelWidget->setGeometry(0, 0, optionLabelWidget->idealWidth(), optionLabelWidget->idealHeight());
	optionLabelWidget->setHighlightBackgroundColor(pal_RGBA(0,0,0,0));

	// Add an onChangeHandler to the optionValueChangerWidget
	auto pOptionValueChangerInterface = std::dynamic_pointer_cast<OptionValueChangerInterface>(optionValueChangerWidget);
	ASSERT_OR_RETURN(, pOptionValueChangerInterface != nullptr, "optionValueChangerWidget does not implement appropriate interface");
	WzString optionIdCopy = optionInfo.optionId;
	pOptionValueChangerInterface->addOnChangeHandler([pWeakOptionsForm, optionIdCopy](WIDGET&) {
		auto strongOptionsForm = pWeakOptionsForm.lock();
		ASSERT_OR_RETURN(, strongOptionsForm != nullptr, "Invalid pointer");
		strongOptionsForm->handleOptionValueChanged(optionIdCopy);
	});
	pOptionValueChangerInterface->addStartingCapturedEditingHandler([pWeakOptionsForm, optionIdCopy](WIDGET&) {
		auto strongOptionsForm = pWeakOptionsForm.lock();
		ASSERT_OR_RETURN(, strongOptionsForm != nullptr, "Invalid pointer");
		strongOptionsForm->handleStartedRowEditing(optionIdCopy);
	});
	pOptionValueChangerInterface->addEndingCapturedEditingHandler([pWeakOptionsForm, optionIdCopy](WIDGET&) {
		auto strongOptionsForm = pWeakOptionsForm.lock();
		ASSERT_OR_RETURN(, strongOptionsForm != nullptr, "Invalid pointer");
		strongOptionsForm->handleEndedRowEditing(optionIdCopy);
	});

	// Wrap the optionValueChangerWidget in an OptionsValueChangerWidgetWrapper
	auto wrappedOptionValueChangerWidget = OptionsValueChangerWidgetWrapper::wrap(optionValueChangerWidget);
	bool isAvailable = optionInfo.isAvailable();
	if (!isAvailable)
	{
		wrappedOptionValueChangerWidget->disable();
	}
	pOptionValueChangerInterface->informAvailable(isAvailable);

	// Store mapping
	auto insertResult = optionDetailsMap.insert({optionInfo.optionId, {optionInfo, optionLabelWidget, wrappedOptionValueChangerWidget, 0}});
	ASSERT_OR_RETURN(, insertResult.second, "Option id already added to OptionsForm: %s", optionInfo.optionId.toUtf8().c_str());

	// Add both widgets to an OptionRow, insert into list
	auto row = OptionRow::make(optionInfo, optionLabelWidget, wrappedOptionValueChangerWidget, indentLevel);
	row->setParentOptionsForm(std::dynamic_pointer_cast<OptionsForm>(shared_from_this()));
	if (menuStyled)
	{
		pOptionValueChangerInterface->setMenuStyled(true);
		row->setMenuStyled(true);
	}
	row->setMenuHelpOutside(menuHelpOutside);
	row->setGeometry(0, 0, row->idealWidth(), row->idealHeight());
	measuredRowsWidth = -1;
	if (bottomBorder)
	{
		row->setShowBottomBorder(true);
	}
	row->setPresetStyle(optionInfo.isPreset());
	size_t itemListIdx = optionsList->addItem(row);
	insertResult.first->second.idxInOptionsList = itemListIdx;
}

std::shared_ptr<WIDGET> OptionsForm::findMouseTargetRecursive(W_CONTEXT *psContext, WIDGET_KEY key, bool wasPressed)
{
	if (key == WKEY_NONE) // called this way for highlight processing by WIDGET::findMouseTargetRecursive, only if the mouse is actually over this widget (i.e. if hit-testing passes)
	{
		// mouse is over the options form this frame
		W_CONTEXT shiftedContext(psContext);
		shiftedContext.mx = psContext->mx - x();
		shiftedContext.my = psContext->my - y();
		shiftedContext.xOffset = psContext->xOffset + x();
		shiftedContext.yOffset = psContext->yOffset + y();
		mouseOverFormPosThisFrame = Vector2i(shiftedContext.mx, shiftedContext.my); // consumed by run()
	}

	// forward to parent
	return W_FORM::findMouseTargetRecursive(psContext, key, wasPressed);
}

void OptionsForm::run(W_CONTEXT *psContext)
{
	measureRows(false);

	std::shared_ptr<WIDGET> currentHoverWidget = nullptr;
	if (capturedEditingRowWidget)
	{
		currentHoverWidget = capturedEditingRowWidget;
	}
	else if (mouseOverFormPosThisFrame.has_value())
	{
		const auto& listPadding = optionsList->getPadding();
		if ((mouseOverFormPosThisFrame.value().x >= listPadding.left)
			&& (mouseOverFormPosThisFrame.value().x <= (optionsList->width() - listPadding.right)))
		{
			// determine which row the mouse is currently over
			currentHoverWidget = std::dynamic_pointer_cast<OptionsRowWidgetBase>(optionsList->getItemAtYPos(mouseOverFormPosThisFrame.value().y));
		}
		else
		{
			currentHoverWidget = nullptr;
		}
		mouseOverFormPosThisFrame.reset(); // consume it
	}

	if (currentHoverWidget)
	{
		handleMouseIsOverRow(currentHoverWidget);
	}
	else if (priorMouseOverRowWidget)
	{
		handleMouseIsOverRow(nullptr);
	}
}

void OptionsForm::geometryChanged()
{
	int32_t w = width();
	int32_t h = height();

	uint32_t listPaddingX = (maxListWidth > 0 && maxListWidth < w) ? static_cast<uint32_t>((w - maxListWidth) / 2) : 0;
	optionsList->setPadding(Padding{0, listPaddingX, 0, listPaddingX});
	if (menuStyled)
	{
		// The rows' heights depend on the width, so they're measured before the list lays them out
		optionsList->setGeometry(0, 0, w, h);
		measureRows(false);
		return;
	}
	int32_t listHeight = std::min<int32_t>(optionsList->idealHeight(), h);
	optionsList->setGeometry(0, 0, w, listHeight);
}

void OptionsForm::setMenuHelpOutside(bool value)
{
	if (menuHelpOutside == value)
	{
		return;
	}
	menuHelpOutside = value;
	closeHelpPopover();
	for (const auto& item : optionsList->getItems())
	{
		if (auto row = std::dynamic_pointer_cast<OptionsRowWidgetBase>(item))
		{
			row->setMenuHelpOutside(menuHelpOutside);
		}
	}
	measuredRowsWidth = -1;
}

optional<OptionsHelpTarget> OptionsForm::menuHelpTarget()
{
	// The row under the pointer or the one with the keyboard focus, whichever moved last
	std::shared_ptr<OptionRow> hovered = std::dynamic_pointer_cast<OptionRow>(priorMouseOverRowWidget);
	if (hovered && !hovered->visible())
	{
		hovered.reset();
	}
	std::shared_ptr<OptionRow> focused;
	for (const auto& item : optionsList->getItems())
	{
		auto candidate = std::dynamic_pointer_cast<OptionRow>(item);
		if (candidate && candidate->isFocused() && candidate->visible())
		{
			focused = candidate;
			break;
		}
	}
	if (hovered.get() != helpHoveredRow)
	{
		helpHoveredRow = hovered.get();
		helpFollowsFocus = false;
	}
	if (focused.get() != helpFocusedRow)
	{
		helpFocusedRow = focused.get();
		helpFollowsFocus = focused != nullptr;
	}
	std::shared_ptr<OptionRow> row = (helpFollowsFocus || !hovered) ? focused : hovered;
	if (!row)
	{
		return nullopt;
	}
	auto it = optionDetailsMap.find(row->optionId());
	if (it == optionDetailsMap.end())
	{
		return nullopt;
	}
	OptionsHelpTarget result;
	result.info = &it->second.info;
	result.changer = std::dynamic_pointer_cast<OptionValueChangerInterface>(row->getWrappedOptionValueChangerWidget()->getOptionValueChangerWidget());
	result.rowRect = WzRect(row->screenPosX(), row->screenPosY(), row->width(), row->height());
	const WzRect listRect(optionsList->screenPosX(), optionsList->screenPosY(), optionsList->width(), optionsList->height());
	result.rowShown = result.rowRect.bottom() > listRect.top() && result.rowRect.top() < listRect.bottom();
	return result;
}

void OptionsForm::setMenuStyled(bool value)
{
	if (menuStyled == value)
	{
		return;
	}
	menuStyled = value;
	bool first = true;
	for (const auto& item : optionsList->getItems())
	{
		if (auto paddingRow = std::dynamic_pointer_cast<OptionsPaddingRow>(item))
		{
			paddingRow->show(!menuStyled);
			continue;
		}
		if (auto widgetRow = std::dynamic_pointer_cast<OptionsWidgetRow>(item))
		{
			widgetRow->setMenuStyled(menuStyled);
			widgetRow->show(menuStyled && searchFilter.isEmpty());
			continue;
		}
		if (auto row = std::dynamic_pointer_cast<OptionsRowWidgetBase>(item))
		{
			row->setMenuStyled(menuStyled);
		}
		if (auto sectionRow = std::dynamic_pointer_cast<OptionsSectionRow>(item))
		{
			sectionRow->setIsFirst(first);
		}
		first = false;
	}
	for (auto& i : optionDetailsMap)
	{
		auto wrapper = std::static_pointer_cast<OptionsValueChangerWidgetWrapper>(i.second.optionValueChangerWidgetWrapper);
		if (auto changer = std::dynamic_pointer_cast<OptionValueChangerInterface>(wrapper->getOptionValueChangerWidget()))
		{
			changer->setMenuStyled(menuStyled);
		}
		if (auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList)))
		{
			row->updateMenuTexts(i.second.info);
			row->geometryChanged();
		}
	}
	measuredRowsWidth = -1;
	measuredSkinGeneration = UINT32_MAX;
	geometryChanged();
}

void OptionsForm::measureRows(bool force)
{
	if (!menuStyled)
	{
		return;
	}
	MenuSkin& skin = currentMenuSkin();
	if (skin.generation() != measuredSkinGeneration)
	{
		// The list scrolls in the skin's way (see MenuFadeScrollList)
		const MenuMetrics& m = skin.metrics();
		const ScrollBarStyle barStyle = skin.scrollbarStyle();
		optionsList->setScrollbarStyle(barStyle);
		if (barStyle == ScrollBarStyle::Overlay)
		{
			optionsList->setScrollbarOverlayLook(skin.scrollbarOverlayLook());
			optionsList->setScrollbarWidth(m.scrollbarHitWidth);
		}
		else
		{
			optionsList->setScrollbarWidth(std::max(8, static_cast<int>(std::lround(12.f * m.scale))));
		}
		if (skin.fadesListEdges())
		{
			optionsList->setEdgeFades(static_cast<float>(m.fadeTop), static_cast<float>(m.fadeBottom));
		}
		else
		{
			optionsList->setEdgeFades(0.f, 0.f);
		}
		optionsList->setBackgroundColor(pal_RGBA(0, 0, 0, 0));
		force = true;
	}
	const Padding& padding = optionsList->getPadding();
	int32_t rowWidth = optionsList->width() - static_cast<int32_t>(padding.left + padding.right);
	if (skin.scrollbarStyle() != ScrollBarStyle::Overlay)
	{
		rowWidth -= optionsList->getScrollbarWidth();
	}
	rowWidth = std::max<int32_t>(rowWidth, 0);
	if (!force && rowWidth == measuredRowsWidth)
	{
		return;
	}
	measuredRowsWidth = rowWidth;
	measuredSkinGeneration = skin.generation();
	for (const auto& item : optionsList->getItems())
	{
		auto row = std::dynamic_pointer_cast<OptionsRowWidgetBase>(item);
		if (!row)
		{
			continue;
		}
		// (set the width first: a row lays out its control for its width)
		row->setGeometry(row->x(), row->y(), rowWidth, row->height());
		row->setGeometry(row->x(), row->y(), rowWidth, row->menuHeightForWidth(rowWidth));
	}
	optionsList->setLayoutDirty();
}

WzString OptionsForm::currentSectionId()
{
	const int32_t top = static_cast<int32_t>(optionsList->getScrollPosition());
	WzString result;
	for (const auto& sectionId : orderedSectionIds)
	{
		auto it = sectionDetailsMap.find(sectionId);
		if (it == sectionDetailsMap.end() || !it->second.optionSectionWidget->visible())
		{
			continue;
		}
		if (result.isEmpty() || it->second.optionSectionWidget->y() <= top + 1)
		{
			result = sectionId;
		}
		else
		{
			break;
		}
	}
	// At the end of the list, the last section is the one being read
	const int32_t listViewHeight = static_cast<int32_t>(optionsList->calculateListViewHeight());
	if (!orderedSectionIds.empty() && optionsList->idealHeight() > listViewHeight
		&& top >= optionsList->idealHeight() - listViewHeight - 1)
	{
		for (auto it = orderedSectionIds.rbegin(); it != orderedSectionIds.rend(); ++it)
		{
			auto details = sectionDetailsMap.find(*it);
			if (details != sectionDetailsMap.end() && details->second.optionSectionWidget->visible())
			{
				return *it;
			}
		}
	}
	return result;
}

static std::vector<WzString> searchWords(const WzString& filter)
{
	std::vector<WzString> words;
	for (const auto& word : filter.toLower().split(" "))
	{
		WzString trimmed = word.trimmed();
		if (!trimmed.isEmpty())
		{
			words.push_back(trimmed);
		}
	}
	return words;
}

static bool textMatchesAllWords(const WzString& text, const std::vector<WzString>& words)
{
	const WzString lower = text.toLower();
	return std::all_of(words.begin(), words.end(), [&lower](const WzString& word) { return lower.contains(word); });
}

bool OptionsForm::optionMatches(const OptionDetails& details, const std::vector<WzString>& words)
{
	WzString text = details.info.getTranslatedDisplayName();
	text.append(" ");
	text.append(details.info.getTranslatedHelpDescription());
	for (const auto& tag : details.info.getTags())
	{
		text.append(" ");
		text.append(gettext(tag.first.toUtf8().c_str()));
	}
	auto wrapper = std::static_pointer_cast<OptionsValueChangerWidgetWrapper>(details.optionValueChangerWidgetWrapper);
	if (auto changer = std::dynamic_pointer_cast<OptionValueChangerInterface>(wrapper->getOptionValueChangerWidget()))
	{
		text.append(" ");
		text.append(changer->searchableText());
	}
	return textMatchesAllWords(text, words);
}

/// Calls onOption for each option row with whether it matches (all of a section's rows match when the section's
/// name does), and onSection for each section row with whether any of its rows match
template <typename SectionNameFunc, typename MatchFunc, typename OptionFunc, typename SectionFunc>
static void forEachSearchResult(const std::vector<std::shared_ptr<WIDGET>>& items, bool emptyFilter, SectionNameFunc&& sectionNameMatches, MatchFunc&& optionMatches, OptionFunc&& onOption, SectionFunc&& onSection)
{
	std::shared_ptr<WIDGET> sectionRow;
	bool sectionMatches = false;
	bool anyInSection = false;
	for (const auto& item : items)
	{
		if (std::dynamic_pointer_cast<OptionsSectionRow>(item))
		{
			if (sectionRow)
			{
				onSection(sectionRow, anyInSection);
			}
			sectionRow = item;
			sectionMatches = !emptyFilter && sectionNameMatches(item);
			anyInSection = false;
			continue;
		}
		if (std::dynamic_pointer_cast<OptionsWidgetRow>(item))
		{
			// (shown only when not searching)
			anyInSection = anyInSection || emptyFilter;
			continue;
		}
		auto optionRow = std::dynamic_pointer_cast<OptionRow>(item);
		if (!optionRow)
		{
			continue;
		}
		const bool match = emptyFilter || sectionMatches || optionMatches(*optionRow);
		anyInSection = anyInSection || match;
		onOption(*optionRow, match);
	}
	if (sectionRow)
	{
		onSection(sectionRow, anyInSection);
	}
}

size_t OptionsForm::countSearchMatches(const WzString& filter)
{
	const auto words = searchWords(filter);
	size_t count = 0;
	forEachSearchResult(optionsList->getItems(), words.empty(),
		[&](const std::shared_ptr<WIDGET>& sectionRow) { return sectionNameMatches(sectionRow, words); },
		[&](OptionRow& row) {
			auto it = optionDetailsMap.find(row.optionId());
			return it != optionDetailsMap.end() && optionMatches(it->second, words);
		},
		[&](OptionRow&, bool match) { count += match ? 1 : 0; },
		[](const std::shared_ptr<WIDGET>&, bool) { });
	return count;
}

size_t OptionsForm::setSearchFilter(const WzString& filter)
{
	searchFilter = filter;
	const auto words = searchWords(filter);
	size_t count = 0;
	bool first = true;
	forEachSearchResult(optionsList->getItems(), words.empty(),
		[&](const std::shared_ptr<WIDGET>& sectionRow) { return sectionNameMatches(sectionRow, words); },
		[&](OptionRow& row) {
			auto it = optionDetailsMap.find(row.optionId());
			return it != optionDetailsMap.end() && optionMatches(it->second, words);
		},
		[&](OptionRow& row, bool match) {
			row.show(match);
			count += match ? 1 : 0;
		},
		[&](const std::shared_ptr<WIDGET>& sectionRow, bool anyMatch) {
			sectionRow->show(anyMatch);
			if (anyMatch)
			{
				std::static_pointer_cast<OptionsSectionRow>(sectionRow)->setIsFirst(first);
				first = false;
			}
		});
	for (const auto& item : optionsList->getItems())
	{
		if (auto widgetRow = std::dynamic_pointer_cast<OptionsWidgetRow>(item))
		{
			widgetRow->show(menuStyled && words.empty());
		}
		else if (std::dynamic_pointer_cast<OptionsCardRow>(item))
		{
			item->show(words.empty());
		}
	}
	optionsList->setLayoutDirty();
	optionsList->setScrollPosition(0);
	return count;
}

bool OptionsForm::sectionNameMatches(const std::shared_ptr<WIDGET>& sectionRow, const std::vector<WzString>& words)
{
	for (const auto& i : sectionDetailsMap)
	{
		if (i.second.optionSectionWidget == sectionRow)
		{
			return textMatchesAllWords(i.second.info.getTranslatedDisplayName(), words);
		}
	}
	return false;
}

std::vector<OptionsFormRowGeometry> OptionsForm::describeRows()
{
	std::vector<OptionsFormRowGeometry> rows;
	for (const auto& item : optionsList->getItems())
	{
		OptionsFormRowGeometry row;
		row.rect = item->screenGeometry();
		row.shown = item->visible();
		if (auto optionRow = std::dynamic_pointer_cast<OptionRow>(item))
		{
			row.kind = "option";
			row.id = optionRow->optionId().toUtf8();
			row.text = optionRow->menuTitleText().toUtf8();
			const auto& control = optionRow->getWrappedOptionValueChangerWidget();
			row.controlRect = control->screenGeometry();
			row.controlIdealWidth = control->idealWidth();
			row.locked = !optionRow->isAvailable();
			row.stacked = optionRow->isMenuStacked();
		}
		else if (std::dynamic_pointer_cast<OptionsCardRow>(item))
		{
			row.kind = "card";
		}
		else if (std::dynamic_pointer_cast<OptionsSectionRow>(item))
		{
			row.kind = "section";
			for (const auto& i : sectionDetailsMap)
			{
				if (i.second.optionSectionWidget == item)
				{
					row.id = i.first.toUtf8();
					row.text = i.second.info.getTranslatedDisplayName().toUtf8();
				}
			}
		}
		else
		{
			continue;
		}
		rows.push_back(row);
	}
	return rows;
}

void OptionsForm::screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight)
{
	if (refreshOptionsOnScreenSizeChange)
	{
		refreshOptions(true);
	}
	W_FORM::screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

void OptionsForm::handleMouseIsOverRow(const std::shared_ptr<WIDGET>& rowWidget)
{
	if (!rowWidget)
	{
		if (priorMouseOverRowWidget)
		{
			std::dynamic_pointer_cast<OptionsRowWidgetBase>(priorMouseOverRowWidget)->setIsHighlighted(false);
			priorMouseOverRowWidget.reset();
		}
		closeHelpPopover();
		return;
	}

	if (rowWidget != priorMouseOverRowWidget)
	{
		if (priorMouseOverRowWidget)
		{
			std::dynamic_pointer_cast<OptionsRowWidgetBase>(priorMouseOverRowWidget)->setIsHighlighted(false);
		}
		std::dynamic_pointer_cast<OptionsRowWidgetBase>(rowWidget)->setIsHighlighted(true);
		auto psOptionRowWidget = std::dynamic_pointer_cast<OptionRow>(rowWidget);
		bool rowIsInCapturedEditMode = capturedEditingRowWidget != nullptr;
		if (psOptionRowWidget && !rowIsInCapturedEditMode)
		{
			// it's an option row - display the help popover (as long as not in captured editing mode)
			auto it = optionDetailsMap.find(psOptionRowWidget->optionId());
			if (it != optionDetailsMap.end())
			{
				const auto& wrappedOptionValueChangerWidget = psOptionRowWidget->getWrappedOptionValueChangerWidget();
				auto pOptionValueChangerInterface = std::dynamic_pointer_cast<OptionValueChangerInterface>(wrappedOptionValueChangerWidget->getOptionValueChangerWidget());
				std::vector<OptionChoiceHelpDescription> choiceHelpDescriptions;
				if (pOptionValueChangerInterface)
				{
					auto optHelpDescriptions = pOptionValueChangerInterface->getHelpDescriptions();
					if (optHelpDescriptions.has_value())
					{
						choiceHelpDescriptions = std::move(optHelpDescriptions.value());
					}
				}
				// In the menu style the row shows the description, the restart badge and the locked reason, so the
				// popover is only for what doesn't fit: the choices' descriptions, or a cut description
				bool hasChoiceHelp = std::any_of(choiceHelpDescriptions.begin(), choiceHelpDescriptions.end(), [](const OptionChoiceHelpDescription& desc) {
					return !desc.helpDescription.isEmpty();
				});
				if (menuHelpOutside)
				{
					// (the screen shows the help)
					closeHelpPopover();
				}
				else if (!menuStyled || hasChoiceHelp || psOptionRowWidget->menuDescriptionTruncated())
				{
					openHelpPopover(it->second.info, choiceHelpDescriptions, wrappedOptionValueChangerWidget);
				}
				else
				{
					closeHelpPopover();
				}
			}
			else
			{
				closeHelpPopover();
			}
		}
		else
		{
			closeHelpPopover();
		}
		priorMouseOverRowWidget = rowWidget;
	}
}

void OptionsForm::handleOptionValueChanged(const WzString& optionId)
{
	// Call update on all other options
	refreshOptionsInternal({optionId});

	// Update row layout (if needed)
	auto it = optionDetailsMap.find(optionId);
	if (it != optionDetailsMap.end())
	{
		auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(it->second.idxInOptionsList));
		if (row)
		{
			row->geometryChanged();
		}
	}
}

void OptionsForm::refreshOptionsInternal(const std::unordered_set<WzString>& except)
{
	if (isInRefreshOptionsInternal)
	{
		return;
	}
	isInRefreshOptionsInternal = true;
	const char* currentTranslationLocale = getLanguage();
	bool changedTranslationLocale = lastConfiguredTranslationLocale.compare(currentTranslationLocale) != 0;
	if (changedTranslationLocale)
	{
		lastConfiguredTranslationLocale = currentTranslationLocale;

		for (auto& i : sectionDetailsMap)
		{
			// Update the section row text
			auto pSectionRow = std::dynamic_pointer_cast<OptionsSectionRow>(i.second.optionSectionWidget);
			if (pSectionRow)
			{
				pSectionRow->setSectionName(i.second.info.getTranslatedDisplayName(), i.second.info.getTranslatedHelpDescription());
			}
		}
		if (menuStyled)
		{
			for (auto& i : optionDetailsMap)
			{
				if (auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList)))
				{
					row->updateMenuTexts(i.second.info);
				}
			}
		}
	}
	bool forceUpdate = changedTranslationLocale;
	for (auto& i : optionDetailsMap)
	{
		auto pOptionLabel = std::dynamic_pointer_cast<WzOptionsLabelWidget>(i.second.optionLabelWidget);
		if (pOptionLabel && forceUpdate)
		{
			pOptionLabel->setString(getOptionInfoTranslatedDisplayName(i.second.info));
		}
		if (except.count(i.first))
		{
			continue;
		}
		bool isAvailable = i.second.info.isAvailable();
		auto wrappedOptionValueChangerWidget = std::static_pointer_cast<OptionsValueChangerWidgetWrapper>(i.second.optionValueChangerWidgetWrapper);
		auto pOptionValueChangerInterface = std::dynamic_pointer_cast<OptionValueChangerInterface>(wrappedOptionValueChangerWidget->getOptionValueChangerWidget());
		// (an update may change the control's width, ex. a choice added or removed: its row is laid out again)
		const int32_t priorControlWidth = wrappedOptionValueChangerWidget->idealWidth();
		if (pOptionValueChangerInterface)
		{
			pOptionValueChangerInterface->update(forceUpdate);
			pOptionValueChangerInterface->informAvailable(isAvailable);
		}
		wrappedOptionValueChangerWidget->enable(isAvailable);
		const bool controlWidthChanged = wrappedOptionValueChangerWidget->idealWidth() != priorControlWidth;
		if (menuStyled)
		{
			// (the locked reason shows in the row)
			if (auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList)))
			{
				row->updateMenuTexts(i.second.info);
			}
		}
		if (changedTranslationLocale || controlWidthChanged)
		{
			auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList));
			if (row)
			{
				row->geometryChanged();
			}
		}
	}
	isInRefreshOptionsInternal = false;
	measuredRowsWidth = -1;
}

void OptionsForm::refreshOptions(bool forceRowLayoutUpdates /*= false*/)
{
	refreshOptionsInternal({});
	if (forceRowLayoutUpdates)
	{
		for (auto& i : optionDetailsMap)
		{
			auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList));
			if (row)
			{
				row->geometryChanged();
			}
		}
	}
}

void OptionsForm::refreshOptionsLayoutCalc()
{
	// trigger screenSizeDidChange to ensure all widgets have a chance to respond to display scale changes that occurred while not part of the active widget hierarchy
	WIDGET::screenSizeDidChange(screenWidth, screenHeight, screenWidth, screenHeight);

	// call geometryChanged() on rows to recalculate layout based on child widget ideal width (etc)
	for (auto& i : optionDetailsMap)
	{
		auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList));
		if (row)
		{
			row->geometryChanged();
		}
	}
	for (auto& i : sectionDetailsMap)
	{
		auto row = std::dynamic_pointer_cast<OptionsSectionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList));
		if (row)
		{
			row->geometryChanged();
		}
	}
}

void OptionsForm::refreshOptionAvailability()
{
	for (auto& i : optionDetailsMap)
	{
		bool isAvailable = i.second.info.isAvailable();
		auto wrappedOptionValueChangerWidget = std::static_pointer_cast<OptionsValueChangerWidgetWrapper>(i.second.optionValueChangerWidgetWrapper);
		wrappedOptionValueChangerWidget->enable(isAvailable);
		auto pOptionValueChangerInterface = std::dynamic_pointer_cast<OptionValueChangerInterface>(wrappedOptionValueChangerWidget->getOptionValueChangerWidget());
		if (pOptionValueChangerInterface)
		{
			pOptionValueChangerInterface->informAvailable(isAvailable);
		}
		if (menuStyled)
		{
			if (auto row = std::dynamic_pointer_cast<OptionRow>(optionsList->getItemAtIdx(i.second.idxInOptionsList)))
			{
				row->updateMenuTexts(i.second.info);
			}
		}
	}
	measuredRowsWidth = -1;
}

// MARK: - OptionsButton

OptionsButton::OptionsButton()
{
	highlightBackgroundColor = WZCOL_MENU_SCORE_BUILT;
}

std::shared_ptr<OptionsButton> OptionsButton::make(UpdateButtonFunc updateButtonFunc, bool needsStateUpdates)
{
	ASSERT_OR_RETURN(nullptr, updateButtonFunc != nullptr, "Missing required updateButtonFunc");

	class make_shared_enabler : public OptionsButton { };
	auto result = std::make_shared<make_shared_enabler>();
	result->updateButtonFunc = updateButtonFunc;
	result->needsStateUpdates = needsStateUpdates;

	updateButtonFunc(*result);

	return result;
}

void OptionsButton::setString(WzString string)
{
	W_BUTTON::setString(string);
	cachedIdealTextWidth = iV_GetTextWidth(pText, FontID);
}

void OptionsButton::setFont(iV_fonts font)
{
	if (font == FontID) { return; }
	FontID = font;
	cachedIdealTextWidth = iV_GetTextWidth(pText, FontID);
}

void OptionsButton::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	int w = width();
	int h = height();

	if (menuStyled)
	{
		MenuSkin &skin = currentMenuSkin();
		const int buttonH = std::min(h, skin.metrics().buttonHeight);
		const WzRect rect(x0, y0 + (h - buttonH) / 2, w, buttonH);
		MenuState buttonState;
		buttonState.hover = (getState() & WBUT_HIGHLIGHT) != 0;
		buttonState.pressed = (getState() & (WBUT_DOWN | WBUT_LOCK | WBUT_CLICKLOCK)) != 0;
		buttonState.disabled = (getState() & WBUT_DISABLE) != 0;
		skin.drawButton(rect, MenuButtonKind::Secondary, buttonState);
		menuLabel.setText(pText);
		const int padX = skin.metrics().buttonPadX;
		menuLabel.drawCentered(skin, WzRect(rect.x() + padX, rect.y(), rect.width() - 2 * padX, rect.height()), skin.buttonTextColor(MenuButtonKind::Secondary, buttonState));
		return;
	}

	bool isDown = (getState() & (WBUT_DOWN | WBUT_LOCK | WBUT_CLICKLOCK)) != 0;
	bool isDisabled = (getState() & WBUT_DISABLE) != 0;
	bool isHighlight = (getState() & WBUT_HIGHLIGHT) != 0;

	iV_fonts fontID = wzText.getFontID();
	if (fontID == font_count || lastWidgetWidth != width() || wzText.getText() != pText)
	{
		fontID = FontID;
		wzText.setText(pText, fontID);
	}

	const int maxTextDisplayableWidth  = w - (horizontalPadding * 2);
	if (wzText->width() > maxTextDisplayableWidth)
	{
		// text would exceed the bounds of the button area
		// try to shrink font so it fits
		do {
			if (fontID == font_small || fontID == font_bar)
			{
				break;
			}
			auto result = iV_ShrinkFont(fontID);
			if (!result.has_value())
			{
				break;
			}
			fontID = result.value();
			wzText.setText(pText, fontID);
		} while (wzText->width() > maxTextDisplayableWidth);
	}
	lastWidgetWidth = width();

	// Draw background
	int backX0 = x0;
	int backY0 = y0;
	int backX1 = x0 + w - 1;
	int backY1 = y0 + h - 1;
	const bool drawHighlightBorder = isHighlight;
	if (drawHighlightBorder)
	{
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, pal_RGBA(255,255,255,225));
	}
	backX0 += 1;
	backY0 += 1;
	backX1 -= 1;
	backY1 -= 1;
	PIELIGHT backgroundColor;
	if (isDown)
	{
		backgroundColor = WZCOL_FORM_DARK;
	}
	else if (isHighlight && !highlightBackgroundColor.isTransparent())
	{
		backgroundColor = highlightBackgroundColor;
	}
	else
	{
		backgroundColor = WZCOL_FORM_DARK;
		backgroundColor.byte.a = static_cast<uint8_t>(backgroundColor.byte.a / 3);
	}
	pie_UniTransBoxFill(backX0, backY0, backX1, backY1, backgroundColor);

	// Draw the main text
	PIELIGHT textColor = (!isDisabled) ? WZCOL_TEXT_BRIGHT : WZCOL_TEXT_MEDIUM;
	if (isDisabled)
	{
		textColor.byte.a = (textColor.byte.a / 2);
	}

	int maxDisplayableMainTextWidth = maxTextDisplayableWidth;
	isTruncated = maxDisplayableMainTextWidth < wzText->width();
	if (isTruncated)
	{
		maxDisplayableMainTextWidth -= (iV_GetEllipsisWidth(wzText.getFontID()) + 2);
	}
	int textX0 = x0 + (w - std::min(maxDisplayableMainTextWidth, wzText->width())) / 2;
	int textY0 = y0 + (h - wzText->lineSize()) / 2 - wzText->aboveBase();
	wzText->render(textX0, textY0, textColor, 0.0f, maxDisplayableMainTextWidth);
	if (isTruncated)
	{
		// Render ellipsis
		iV_DrawEllipsis(wzText.getFontID(), Vector2f(textX0 + maxDisplayableMainTextWidth + 2, textY0), textColor);
	}
}

void OptionsButton::geometryChanged()
{
	// currently no-op
}

int32_t OptionsButton::idealWidth()
{
	if (menuStyled)
	{
		MenuSkin &skin = currentMenuSkin();
		menuLabel.setText(pText);
		return menuLabel.centeredWidth(skin) + 2 * skin.metrics().buttonPadX;
	}
	return (horizontalPadding * 2) + cachedIdealTextWidth;
}

int32_t OptionsButton::idealHeight()
{
	if (menuStyled)
	{
		return currentMenuSkin().metrics().buttonHeight;
	}
	return (verticalPadding * 2) + iV_GetTextLineSize(FontID);
}

bool OptionsButton::handleMenuKey(MenuKey key)
{
	if (key == MenuKey::Activate && (getState() & WBUT_DISABLE) == 0)
	{
		clicked(nullptr, WKEY_PRIMARY);
		released(nullptr, WKEY_PRIMARY);
		return true;
	}
	return false;
}

void OptionsButton::update(bool force)
{
	if (!force && !needsStateUpdates)
	{
		return;
	}

	updateButtonFunc(*this);
}

void OptionsButton::informAvailable(bool isAvailable)
{
	setState((!isAvailable) ? WBUT_DISABLE : 0);
}

void OptionsButton::addOnChangeHandler(std::function<void(WIDGET&)> handler)
{
	// no-op for buttons - expectation is that an onclick-handler will be added
}
