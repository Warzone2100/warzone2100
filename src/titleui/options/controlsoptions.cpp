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
 *  Controls Options form
 */

#include "optionsforms.h"
#include "../widgets/optionspickers.h"
#include "../widgets/optionsbrowserparts.h"
#include "../menu/menuwidgets.h"

#include <cmath>

#include "../../warzoneconfig.h"
#include "../../keybind.h"
#include "../../display.h"
#include "../../screens/gamepadlayoutscreen.h"
#include "../../vectorimageloader.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/gamepad_input.h"
#include "lib/widget/virtualkeyboard.h"
#include "lib/sound/audio.h"
#include "lib/ivis_opengl/pieblitfunc.h"

#include <algorithm>

static inline WzString keyFunctionInfoToOptionId(const KeyFunctionInfo& info)
{
	return WzString::fromUtf8("keybinding.") + WzString::fromUtf8(info.name);
}

// MARK: - KeyOptionsForm

class KeyOptionsForm : public OptionsForm
{
protected:
	KeyOptionsForm()
	: OptionsForm()
	{ }
public:
	static std::shared_ptr<KeyOptionsForm> make();

	~KeyOptionsForm();

	void run(W_CONTEXT *psContext) override;
	void runRecursive(W_CONTEXT *psContext) override;

	void informDidEditKeybinding();

	// re-evaluates row availability whenever a controller connects or disconnects
	void setRefreshOnGamepadConnectionChanges(bool enabled);
private:
	/// When keys are pressed, jumps to the row of the action they're bound to. If they're bound to several (in different
	/// contexts), pressing them again jumps to the next
	void jumpToPressedKeys();

	std::vector<WzString> jumpRows; ///< The rows the last keys pressed are bound to, in priority order
	size_t jumpIndex = 0;
	bool keysHeld = false;
	bool didEditKeybinding = false;
	bool refreshOnGamepadConnectionChanges = false;
	bool lastGamepadConnected = false;
};

std::shared_ptr<KeyOptionsForm> KeyOptionsForm::make()
{
	class make_shared_enabler : public KeyOptionsForm { };
	auto result = std::make_shared<make_shared_enabler>();
	result->initialize();
	return result;
}

KeyOptionsForm::~KeyOptionsForm()
{
	if (didEditKeybinding)
	{
		gInputManager.saveMappings();
	}
}

void KeyOptionsForm::runRecursive(W_CONTEXT *psContext)
{
	inputRestoreMetaKeyState(); // HACK: to ensure meta keys are set to down if physically down (regardless of prior calls to clear logical input state)
	OptionsForm::runRecursive(psContext);
}

void KeyOptionsForm::setRefreshOnGamepadConnectionChanges(bool enabled)
{
	refreshOnGamepadConnectionChanges = enabled;
	lastGamepadConnected = gamepadIsConnected();
}

void KeyOptionsForm::run(W_CONTEXT *psContext)
{
	if (refreshOnGamepadConnectionChanges)
	{
		const bool connected = gamepadIsConnected();
		if (connected != lastGamepadConnected)
		{
			lastGamepadConnected = connected;
			refreshOptions(true);
		}
	}

	jumpToPressedKeys();

	OptionsForm::run(psContext);
}

void KeyOptionsForm::jumpToPressedKeys()
{
	const auto mappings = gInputManager.findCurrentMappings(false, true);
	const bool wereHeld = keysHeld;
	keysHeld = !mappings.empty();
	if (mappings.empty() || wereHeld)
	{
		return; // (keys held down jump once)
	}

	std::vector<WzString> rows;
	for (const KeyMapping& mapping : mappings)
	{
		const WzString optionId = keyFunctionInfoToOptionId(mapping.info);
		if (hasOption(optionId) && std::find(rows.begin(), rows.end(), optionId) == rows.end())
		{
			rows.push_back(optionId);
		}
	}
	if (rows.empty())
	{
		return;
	}

	jumpIndex = (rows == jumpRows) ? (jumpIndex + 1) % rows.size() : 0;
	jumpRows = rows;
	jumpToOptionId(jumpRows[jumpIndex]);
}

void KeyOptionsForm::informDidEditKeybinding()
{
	didEditKeybinding = true;
}

// MARK: -

class OptionsKeyBindingsEdit;

class OptionsKeyBindingWidget : public W_BUTTON
{
protected:
	OptionsKeyBindingWidget()
	{
		highlightBackgroundColor = WZCOL_MENU_SCORE_BUILT;
	}
public:
	static std::shared_ptr<OptionsKeyBindingWidget> make(const std::shared_ptr<OptionsKeyBindingsEdit>& parent, KeyMappingSlot slot);
	static std::shared_ptr<OptionsKeyBindingWidget> makeFixed(const WzString& text);

	void display(int xOffset, int yOffset) override;
	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	std::string getTip() override;

	void setIsEditingMode(bool val);
	/// Draws a field with the binding's keys as keycaps, in the menu skin
	void setMenuStyled(bool value);
	/// Whether it can be changed now (the menu style draws it dimmed when not)
	void setAvailable(bool value) { available = value; }
	/// The field's usual width in the menu skin
	static int32_t menuFieldWidth();
	/// The width its keycaps need in the menu skin (with the field's padding and the lock)
	int32_t menuContentWidth();

	void update(const std::shared_ptr<OptionsKeyBindingsEdit>& parent, KeyMappingSlot slot);
	void updateFixed(const WzString& newText);

protected:
	void highlight(W_CONTEXT *psContext) override;
	void highlightLost() override;

private:
	void displayMenuStyled(int x0, int y0);

	WzString text;
	WzCachedText wzText;
	iV_fonts FontID = font_regular;
	PIELIGHT bindingColor = WZCOL_FORM_TEXT;
	int32_t cachedIdealTextWidth = 0;
	bool bEditable = false;

	bool isSelected = false;
	bool isEditingMode = false;
	bool isTruncated = false;
	int32_t lastWidgetWidth = 0;

	bool menuStyled = false;
	bool available = true;
	MenuText menuMeta{MenuFont::SmallBold};
	MenuText menuInput{MenuFont::SmallBold};
	MenuText menuPlus{MenuFont::Small};
	MenuText menuPressKey{MenuFont::SmallBold};

	PIELIGHT highlightBackgroundColor;
	const int32_t horizontalPadding = 5;
	const int32_t verticalPadding = 8;
};

class OptionsKeyBindingsEdit : public WIDGET, public OptionValueChangerInterface
{
protected:
	OptionsKeyBindingsEdit(const std::shared_ptr<KeyOptionsForm>& parentForm, InputManager& inputManager, const KeyFunctionInfo& info, const std::vector<KeyMappingSlot>& displayedSlots);
	void initialize();
public:
	static std::shared_ptr<OptionsKeyBindingsEdit> make(const std::shared_ptr<KeyOptionsForm>& parentForm, InputManager& inputManager, const KeyFunctionInfo& info, const std::vector<KeyMappingSlot>& displayedSlots = {KeyMappingSlot::PRIMARY, KeyMappingSlot::SECONDARY});

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

	void update(bool force) override;
	void informAvailable(bool isAvailable) override;
	void addOnChangeHandler(std::function<void(WIDGET&)> handler) override;
	void addStartingCapturedEditingHandler(std::function<void(WIDGET&)> handler) override;
	void addEndingCapturedEditingHandler(std::function<void(WIDGET&)> handler) override;
	void setMenuStyled(bool value) override;
	bool handleMenuKey(MenuKey key) override;
	WzString searchableText() override;

private:
	void updateData();
	void updateButton(KeyMappingSlot slot);
	void updateButtons();
	bool triggerEditModeForSlot(KeyMappingSlot slot);
	void closeEditModeOverlay();
	bool onPushedKeyCombo(KeyMappingSlot slot, const KeyMappingInput input, const KeyMappingMeta meta);
	void updateLayout();

private:
	friend class OptionsKeyBindingWidget;

	std::weak_ptr<KeyOptionsForm> parentOptionsForm;
	InputManager& inputManager;
	const KeyFunctionInfo& info;
	// Which mapping slots this widget shows - the arrays below stay sized and indexed by slot, with unused entries null
	const std::vector<KeyMappingSlot> displayedSlots;
	std::array<nonstd::optional<std::reference_wrapper<KeyMapping>>, static_cast<size_t>(KeyMappingSlot::LAST)> mappings;

	std::array<std::shared_ptr<OptionsKeyBindingWidget>, static_cast<size_t>(KeyMappingSlot::LAST)> keyMappingSlotButtons;
	std::shared_ptr<W_SCREEN> overlayScreen;

	std::vector<std::function<void(WIDGET&)>> onChangeHandlers;
	std::function<void(WIDGET&)> onStartEditingHandler;
	std::function<void(WIDGET&)> onEndEditingHandler;

	int32_t cachedIdealWidth = 0;
	int32_t cachedIdealHeight = 0;
	const int32_t minimumWidth = 10;
	int32_t buttonWidth = 110;
	int32_t buttonSpacing = 5;
	bool menuStyled = false;
	uint32_t laidOutSkinGeneration = 0;
};

// MARK: - OptionsKeyBindingWidget

std::shared_ptr<OptionsKeyBindingWidget> OptionsKeyBindingWidget::make(const std::shared_ptr<OptionsKeyBindingsEdit>& parent, KeyMappingSlot slot)
{
	class make_shared_enabler : public OptionsKeyBindingWidget { };
	auto result = std::make_shared<make_shared_enabler>();
	result->update(parent, slot);
	return result;
}

std::shared_ptr<OptionsKeyBindingWidget> OptionsKeyBindingWidget::makeFixed(const WzString& text)
{
	class make_shared_enabler : public OptionsKeyBindingWidget { };
	auto result = std::make_shared<make_shared_enabler>();
	result->updateFixed(text);
	return result;
}

void OptionsKeyBindingWidget::updateFixed(const WzString& newText)
{
	bEditable = false;
	setState(WBUT_DISABLE);
	bindingColor = WZCOL_TEXT_BRIGHT;
	text = newText;
	cachedIdealTextWidth = iV_GetTextWidth(text, FontID);
	menuMeta.setText(WzString());
	menuInput.setText(text);
}

void OptionsKeyBindingWidget::setIsEditingMode(bool val)
{
	isEditingMode = val;
	optional<ProgressBorder> newProgressBorder;
	if (isEditingMode)
	{
		newProgressBorder = ProgressBorder::indeterminate(ProgressBorder::BorderInset(1,1,1,1));
	}
	if (!menuStyled)
	{
		setProgressBorder(newProgressBorder, pal_RGBA(255,255,255,200));
	}
}

void OptionsKeyBindingWidget::setMenuStyled(bool value)
{
	menuStyled = value;
	if (menuStyled)
	{
		setProgressBorder(nullopt);
		menuPlus.setText("+");
		menuPressKey.setText(_("Press a key…"));
	}
}

int32_t OptionsKeyBindingWidget::menuFieldWidth()
{
	return static_cast<int32_t>(std::lround(132.f * currentMenuSkin().metrics().scale));
}

void OptionsKeyBindingWidget::update(const std::shared_ptr<OptionsKeyBindingsEdit>& parent, KeyMappingSlot slot)
{
	bEditable = (parent->info.type == KeyMappingType::ASSIGNABLE);
	if (!bEditable)
	{
		setState(WBUT_DISABLE);
	}
	else if (getState() & WBUT_DISABLE)
	{
		setState(0);
	}
	bindingColor = WZCOL_TEXT_BRIGHT;

	WzString newStringValue;
	const nonstd::optional<KeyMapping> mapping = parent->mappings[static_cast<unsigned int>(slot)];
	if (mapping && !mapping->keys.input.isCleared())
	{
		// Check to see if key is on the numpad, if so tell user and change color
		const bool isBoundToNumpad = mapping->keys.input.source == KeyMappingInputSource::KEY_CODE && mapping->keys.input.value.keyCode >= KEY_KP_0 && mapping->keys.input.value.keyCode <= KEY_KPENTER;
		if (isBoundToNumpad)
		{
			bindingColor = WZCOL_YELLOW;
		}
		newStringValue = WzString::fromUtf8(mapping->toString());
	}
	text = newStringValue;
	cachedIdealTextWidth = iV_GetTextWidth(text, FontID);

	// The keycaps: the modifier (if any) and the key
	WzString metaPart;
	WzString inputPart = newStringValue;
	if (mapping && !mapping->keys.input.isCleared() && mapping->hasMeta())
	{
		KeyMapping inputOnly = mapping.value();
		inputOnly.keys.meta = KeyMappingMeta();
		const std::string inputString = inputOnly.toString();
		const std::string full = mapping->toString();
		if (full.size() > inputString.size() + 1)
		{
			metaPart = WzString::fromUtf8(full.substr(0, full.size() - inputString.size() - 1));
			inputPart = WzString::fromUtf8(inputString);
		}
	}
	menuMeta.setText(metaPart);
	menuInput.setText(inputPart);
}

int32_t OptionsKeyBindingWidget::menuContentWidth()
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	const int padX = m.fieldPadX / 2;
	int w = 2 * padX;
	if (!bEditable)
	{
		w += 2 * (std::max(8, m.smallIconSize * 3 / 4) + padX);
	}
	if (!menuInput.empty())
	{
		w += menuKeycapWidth(skin, menuInput);
	}
	if (!menuMeta.empty())
	{
		w += menuKeycapWidth(skin, menuMeta) + menuPlus.naturalWidth(skin) + 2 * std::max(2, m.gap / 3);
	}
	return w;
}

void OptionsKeyBindingWidget::displayMenuStyled(int x0, int y0)
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	const MenuColors& colors = skin.colors();
	const WzRect rect(x0, y0, width(), height());
	MenuState fieldState;
	fieldState.hover = bEditable && available && isSelected;
	fieldState.focused = isEditingMode;
	fieldState.disabled = !bEditable || !available;
	skin.drawField(rect, fieldState);

	const int padX = m.fieldPadX / 2;
	int right = rect.right() - padX;
	if (!bEditable)
	{
		// Fixed: a lock at the end
		const int lockSize = std::max(8, m.smallIconSize * 3 / 4);
		skin.drawIcon(MenuIcon::Lock, WzRect(right - lockSize, rect.y() + (rect.height() - lockSize) / 2, lockSize, lockSize), colors.label);
		right -= lockSize + padX;
	}
	const int left = rect.x() + padX + (bEditable ? 0 : std::max(8, m.smallIconSize * 3 / 4) + padX);
	const WzRect inner(left, rect.y(), std::max(0, right - left), rect.height());

	if (isEditingMode)
	{
		menuPressKey.drawCentered(skin, inner, colors.accentText);
		isTruncated = false;
		return;
	}
	if (menuInput.empty())
	{
		isTruncated = false;
		return;
	}

	const int gap = std::max(2, m.gap / 3);
	const int inputW = menuKeycapWidth(skin, menuInput);
	int total = inputW;
	int metaW = 0;
	int plusW = 0;
	if (!menuMeta.empty())
	{
		metaW = menuKeycapWidth(skin, menuMeta);
		plusW = menuPlus.naturalWidth(skin);
		total += metaW + plusW + 2 * gap;
	}
	isTruncated = total > inner.width();
	int cx = inner.x() + std::max(0, (inner.width() - total) / 2);
	const bool dimmed = !bEditable || !available;
	if (!menuMeta.empty())
	{
		const int w = std::min(metaW, std::max(0, inner.right() - cx));
		menuDrawKeycap(skin, menuMeta, WzRect(cx, rect.y(), w, rect.height()), dimmed, true);
		cx += metaW + gap;
		menuPlus.drawLeft(skin, WzRect(cx, rect.y(), plusW, rect.height()), colors.label);
		cx += plusW + gap;
	}
	const int w = std::min(inputW, std::max(0, inner.right() - cx));
	if (w > 0)
	{
		menuDrawKeycap(skin, menuInput, WzRect(cx, rect.y(), w, rect.height()), dimmed, true);
	}
}

void OptionsKeyBindingWidget::display(int xOffset, int yOffset)
{
	int x0 = x() + xOffset;
	int y0 = y() + yOffset;
	if (menuStyled)
	{
		displayMenuStyled(x0, y0);
		return;
	}
	int w = width();
	int h = height();

	bool isHighlight = bEditable && isSelected;

	iV_fonts fontID = wzText.getFontID();
	if (fontID == font_count || lastWidgetWidth != width() || wzText.getText() != text)
	{
		fontID = FontID;
		wzText.setText(text, fontID);
	}

	int availableButtonTextWidth = w - (horizontalPadding * 2);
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

	// Draw background
	PIELIGHT backgroundColor = WZCOL_FORM_DARK;
	backgroundColor.byte.a = static_cast<uint8_t>(backgroundColor.byte.a / ((bEditable) ? 2 : 3));
	int backX0 = x0;
	int backY0 = y0;
	int backX1 = x0 + w - 1;
	int backY1 = y0 + h - 1;
	bool drawHighlightBorder = (isHighlight && !isEditingMode);
	if (drawHighlightBorder)
	{
		pie_UniTransBoxFill(backX0, backY0, backX1, backY1, pal_RGBA(255,255,255,100));
		backX0 += 1;
		backY0 += 1;
		backX1 -= 1;
		backY1 -= 1;
	}
	if ((isHighlight || isEditingMode) && !highlightBackgroundColor.isTransparent())
	{
		backgroundColor = highlightBackgroundColor;
	}
	pie_UniTransBoxFill(backX0, backY0, backX1, backY1, backgroundColor);

	// Draw the main text
	PIELIGHT textColor = bindingColor;
	if (!bEditable)
	{
		textColor = WZCOL_TEXT_MEDIUM;
	}

	int maxDisplayableMainTextWidth = availableButtonTextWidth;

	int textX0 = x0 + horizontalPadding + (availableButtonTextWidth - std::min(maxDisplayableMainTextWidth, wzText->width())) / 2;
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

void OptionsKeyBindingWidget::run(W_CONTEXT *psContext)
{
	wzText.tick();
}

void OptionsKeyBindingWidget::geometryChanged()
{
	// currently no-op
}

int32_t OptionsKeyBindingWidget::idealWidth()
{
	if (menuStyled)
	{
		return std::max(menuFieldWidth(), menuContentWidth());
	}
	return (horizontalPadding * 2) + cachedIdealTextWidth;
}

int32_t OptionsKeyBindingWidget::idealHeight()
{
	if (menuStyled)
	{
		const MenuMetrics& m = currentMenuSkin().metrics();
		return std::max(m.stepperHeight, menuKeycapHeight(currentMenuSkin()) + 6);
	}
	return (verticalPadding * 2) + iV_GetTextLineSize(FontID);
}

std::string OptionsKeyBindingWidget::getTip()
{
	if (!isTruncated) { return std::string(); }
	return text.toUtf8();
}

void OptionsKeyBindingWidget::highlight(W_CONTEXT *psContext)
{
	isSelected = true;
}

void OptionsKeyBindingWidget::highlightLost()
{
	isSelected = false;
}

// MARK: - OptionsKeyBindingsEdit

std::shared_ptr<OptionsKeyBindingsEdit> OptionsKeyBindingsEdit::make(const std::shared_ptr<KeyOptionsForm>& parentForm, InputManager& inputManager, const KeyFunctionInfo& info, const std::vector<KeyMappingSlot>& displayedSlots)
{
	class make_shared_enabler : public OptionsKeyBindingsEdit {
	public:
		make_shared_enabler(const std::shared_ptr<KeyOptionsForm>& parentForm, InputManager& inputManager, const KeyFunctionInfo& info, const std::vector<KeyMappingSlot>& displayedSlots)
		: OptionsKeyBindingsEdit(parentForm, inputManager, info, displayedSlots)
		{ }
	};
	auto result = std::make_shared<make_shared_enabler>(parentForm, inputManager, info, displayedSlots);
	result->initialize();
	return result;
}

OptionsKeyBindingsEdit::OptionsKeyBindingsEdit(const std::shared_ptr<KeyOptionsForm>& parentForm, InputManager& inputManager, const KeyFunctionInfo& info, const std::vector<KeyMappingSlot>& displayedSlots)
: parentOptionsForm(parentForm), inputManager(inputManager), info(info), displayedSlots(displayedSlots)
{ }

void OptionsKeyBindingsEdit::initialize()
{
	updateData();

	auto weakSelf = std::weak_ptr<OptionsKeyBindingsEdit>(std::dynamic_pointer_cast<OptionsKeyBindingsEdit>(shared_from_this()));

	for (const auto slot : displayedSlots)
	{
		const auto slotIndex = static_cast<size_t>(slot);
		auto button = OptionsKeyBindingWidget::make(std::static_pointer_cast<OptionsKeyBindingsEdit>(shared_from_this()), slot);
		attach(button);
		keyMappingSlotButtons[slotIndex] = button;

		button->addOnClickHandler([weakSelf, slot](W_BUTTON&) {
			auto strongBindingsEdit = weakSelf.lock();
			ASSERT_OR_RETURN(, strongBindingsEdit != nullptr, "Null parent?");
			strongBindingsEdit->triggerEditModeForSlot(slot);
		});
	}

	updateLayout();
}

void OptionsKeyBindingsEdit::updateData()
{
	const unsigned int numSlots = static_cast<unsigned int>(KeyMappingSlot::LAST);
	for (unsigned int slotIndex = 0; slotIndex < numSlots; ++slotIndex)
	{
		const auto slot = static_cast<KeyMappingSlot>(slotIndex);
		mappings[slotIndex] = inputManager.mappings().get(info, slot);
	}
}

void OptionsKeyBindingsEdit::updateButton(KeyMappingSlot slot)
{
	auto slotIndex = static_cast<size_t>(slot);
	if (!keyMappingSlotButtons[slotIndex])
	{
		return;
	}
	keyMappingSlotButtons[slotIndex]->update(std::static_pointer_cast<OptionsKeyBindingsEdit>(shared_from_this()), slot);
}

void OptionsKeyBindingsEdit::updateButtons()
{
	for (const auto slot : displayedSlots)
	{
		updateButton(slot);
	}
}

void OptionsKeyBindingsEdit::display(int xOffset, int yOffset)
{
	// no-op
}

void OptionsKeyBindingsEdit::geometryChanged()
{
	// reposition the mapping slot buttons
	if (width() == 0 || height() == 0)
	{
		return;
	}
	updateLayout();
}

void OptionsKeyBindingsEdit::updateLayout()
{
	int w = width();
	int h = height();

	cachedIdealWidth = 0;
	cachedIdealHeight = 0;
	if (menuStyled)
	{
		// As wide as the usual field, or the widest binding
		laidOutSkinGeneration = currentMenuSkin().generation();
		buttonWidth = OptionsKeyBindingWidget::menuFieldWidth();
		for (const auto slot : displayedSlots)
		{
			const auto& button = keyMappingSlotButtons[static_cast<size_t>(slot)];
			if (button)
			{
				buttonWidth = std::max(buttonWidth, button->idealWidth());
			}
		}
		buttonSpacing = std::max(4, currentMenuSkin().metrics().gap * 2 / 3);
	}

	auto hasDefaultMapping = [&](size_t slotIndex) -> bool {
		const auto slot = static_cast<KeyMappingSlot>(slotIndex);
		return std::any_of(info.defaultMappings.begin(), info.defaultMappings.end(), [slot](const std::pair<KeyMappingSlot, KeyCombination>& mapping) {
			return mapping.first == slot && !mapping.second.input.isCleared();
		});
	};

	int availableWidth = w;
	int nextPosX0 = availableWidth - buttonWidth;

	// The first displayed slot's button is always shown, even with nothing bound to it
	const size_t alwaysShownSlotIndex = displayedSlots.empty() ? mappings.size() : static_cast<size_t>(displayedSlots.front());

	int numButtonsShown = 0;
	for (size_t i = 0; i < mappings.size(); ++i)
	{
		if (!keyMappingSlotButtons[i])
		{
			continue;
		}
		const bool slotHasMapping = mappings[i] && !mappings[i]->get().keys.input.isCleared();
		const bool slotHasDefaultMapping = hasDefaultMapping(i);
		if (slotHasMapping || slotHasDefaultMapping || i == alwaysShownSlotIndex)
		{
			++numButtonsShown;
		}
	}

	int32_t actualButtonWidth = std::min<int32_t>((numButtonsShown > 0) ? availableWidth / numButtonsShown : 0, buttonWidth);
	for (size_t i = 0; i < mappings.size(); ++i)
	{
		if (!keyMappingSlotButtons[i])
		{
			continue;
		}
		const bool slotHasMapping = mappings[i] && !mappings[i]->get().keys.input.isCleared();
		const bool slotHasDefaultMapping = hasDefaultMapping(i);
		const auto buttonIdealHeight = keyMappingSlotButtons[i]->idealHeight();
		if (slotHasMapping || slotHasDefaultMapping || i == alwaysShownSlotIndex)
		{
			int buttonY0 = (h - buttonIdealHeight) / 2;
			keyMappingSlotButtons[i]->setGeometry(nextPosX0, buttonY0, actualButtonWidth, buttonIdealHeight);
			keyMappingSlotButtons[i]->show();
			cachedIdealWidth += buttonWidth + buttonSpacing;
			nextPosX0 -= actualButtonWidth + buttonSpacing;
		}
		else
		{
			keyMappingSlotButtons[i]->hide();
		}
		cachedIdealHeight = std::max(cachedIdealHeight, buttonIdealHeight);
	}

	if (numButtonsShown > 0)
	{
		// spacing goes between buttons only, so the widget hugs its content
		cachedIdealWidth -= buttonSpacing;
	}
	cachedIdealWidth = std::max(cachedIdealWidth, minimumWidth);
}

int32_t OptionsKeyBindingsEdit::idealWidth()
{
	if (menuStyled && laidOutSkinGeneration != currentMenuSkin().generation())
	{
		// The skin changed
		updateLayout();
	}
	return cachedIdealWidth;
}

int32_t OptionsKeyBindingsEdit::idealHeight()
{
	if (menuStyled && laidOutSkinGeneration != currentMenuSkin().generation())
	{
		updateLayout();
	}
	return cachedIdealHeight;
}

void OptionsKeyBindingsEdit::update(bool force)
{
	updateData();
	updateButtons();
	updateLayout();
}

void OptionsKeyBindingsEdit::informAvailable(bool isAvailable)
{
	for (const auto& b : keyMappingSlotButtons)
	{
		if (b)
		{
			b->setAvailable(isAvailable);
		}
	}
}

void OptionsKeyBindingsEdit::setMenuStyled(bool value)
{
	menuStyled = value;
	for (const auto& b : keyMappingSlotButtons)
	{
		if (b)
		{
			b->setMenuStyled(value);
		}
	}
	updateLayout();
}

bool OptionsKeyBindingsEdit::handleMenuKey(MenuKey key)
{
	// Enter edits the first shown slot
	if (key != MenuKey::Activate || info.type != KeyMappingType::ASSIGNABLE || displayedSlots.empty())
	{
		return false;
	}
	return triggerEditModeForSlot(displayedSlots.front());
}

WzString OptionsKeyBindingsEdit::searchableText()
{
	WzString result;
	for (const auto slot : displayedSlots)
	{
		const auto& mapping = mappings[static_cast<size_t>(slot)];
		if (mapping && !mapping->get().keys.input.isCleared())
		{
			result.append(WzString::fromUtf8(mapping->get().toString()));
			result.append(" ");
		}
	}
	return result;
}

void OptionsKeyBindingsEdit::addOnChangeHandler(std::function<void(WIDGET&)> handler)
{
	onChangeHandlers.push_back(handler);
}

void OptionsKeyBindingsEdit::addStartingCapturedEditingHandler(std::function<void(WIDGET&)> handler)
{
	onStartEditingHandler = handler;
}

void OptionsKeyBindingsEdit::addEndingCapturedEditingHandler(std::function<void(WIDGET&)> handler)
{
	onEndEditingHandler = handler;
}

static nonstd::optional<KEY_CODE> scanKeyBoardForPressedBindableKey()
{
	for (unsigned int i = 0; i < KEY_MAXSCAN; i++)
	{
		if (keyPressed((KEY_CODE)i))
		{
			if (i !=	KEY_RALT			// exceptions
				&& i !=	KEY_LALT
				&& i != KEY_RCTRL
				&& i != KEY_LCTRL
				&& i != KEY_RSHIFT
				&& i != KEY_LSHIFT
				&& i != KEY_LMETA
				&& i != KEY_RMETA
			   )
			{
				return (KEY_CODE)i;             // top row key pressed
			}
		}
	}
	return nonstd::nullopt;
}

static nonstd::optional<MOUSE_KEY_CODE> scanMouseForPressedBindableKey()
{
	for (unsigned int i = 0; i < MOUSE_KEY_CODE::MOUSE_END; i++)
	{
		const MOUSE_KEY_CODE mouseKeyCode = (MOUSE_KEY_CODE)i;
		if (mousePressed(mouseKeyCode))
		{
			if (   mouseKeyCode != MOUSE_KEY_CODE::MOUSE_LMB // exceptions
				&& mouseKeyCode != MOUSE_KEY_CODE::MOUSE_RMB
				&& mouseKeyCode != MOUSE_KEY_CODE::MOUSE_MMB)
			{
				return mouseKeyCode; // Bindable mouse key pressed
			}
		}
	}
	return nonstd::nullopt;
}

static optional<GAMEPAD_INPUT> scanGamepadForPressedBindableButton()
{
	// the shoulders act as modifiers, start cancels the capture, and the
	// buttons consumed by the cursor, groups, zoom, and info screen are not
	// bindable
	static const GAMEPAD_INPUT bindableButtons[] = { GPAD_BTN_SOUTH, GPAD_BTN_EAST, GPAD_BTN_WEST, GPAD_BTN_NORTH, GPAD_BTN_RIGHT_STICK };
	for (GAMEPAD_INPUT button : bindableButtons)
	{
		if (gamepadButtonPressed(button))
		{
			return button;
		}
	}
	return nonstd::nullopt;
}

static KeyMappingMeta scanForPressedGamepadMeta()
{
	if (gamepadButtonDown(GPAD_BTN_LEFT_SHOULDER))
	{
		return GPAD_BTN_LEFT_SHOULDER;
	}
	if (gamepadButtonDown(GPAD_BTN_RIGHT_SHOULDER))
	{
		return GPAD_BTN_RIGHT_SHOULDER;
	}
	return KeyMappingMeta();
}

static optional<KEY_CODE> scanForPressedMetaKey()
{
	optional<KEY_CODE> metakey;

	if (keyDown(KEY_RALT) || keyDown(KEY_LALT))
	{
		metakey = KEY_LALT;
	}
	else if (keyDown(KEY_RCTRL) || keyDown(KEY_LCTRL))
	{
		metakey = KEY_LCTRL;
	}
	else if (keyDown(KEY_RSHIFT) || keyDown(KEY_LSHIFT))
	{
		metakey = KEY_LSHIFT;
	}
	else if (keyDown(KEY_RMETA) || keyDown(KEY_LMETA))
	{
		metakey = KEY_LMETA;
	}

	return metakey;
}

class WzFullscreenKeyBindingEditingOverlay : public W_FULLSCREENOVERLAY_CLICKFORM
{
protected:
	WzFullscreenKeyBindingEditingOverlay(W_FORMINIT const *init)
	: W_FULLSCREENOVERLAY_CLICKFORM(init)
	{ }
public:
	typedef std::function<void(const KeyMappingInput input, const KeyMappingMeta meta)> OnPushedKeyComboFunc;

	static std::shared_ptr<WzFullscreenKeyBindingEditingOverlay> make()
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

		class make_shared_enabler: public WzFullscreenKeyBindingEditingOverlay
		{
		public:
			make_shared_enabler(W_FORMINIT const *init): WzFullscreenKeyBindingEditingOverlay(init) {}
		};
		return std::make_shared<make_shared_enabler>(&sInit);
	}

	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override
	{
		if (key != WKEY_PRIMARY)
		{
			return;
		}

		if (auto strongCutout = cutoutWidget.lock())
		{
			auto screenContext = psContext->convertToScreenContext();
			if (strongCutout->screenGeometry().contains(screenContext.mx, screenContext.my))
			{
				// ignore click inside the cutout widget
				return;
			}
		}

		mouseDownOutsideTargetWidget = true;
	}

	void released(W_CONTEXT *, WIDGET_KEY key) override
	{
		if (!mouseDownOutsideTargetWidget)
		{
			return;
		}

		mouseDownOutsideTargetWidget = false;

		if (onClickedFunc)
		{
			onClickedFunc();
		}
	}

	void highlightLost() override
	{
		mouseDownOutsideTargetWidget = false;
	}

	void run(W_CONTEXT *psContext) override
	{
		inputRestoreMetaKeyState(); // HACK: to ensure meta keys are set to down if physically down (regardless of prior calls to clear logical input state)

		if (captureGamepadButtons)
		{
			// start doubles as cancel, matching its menu-back role
			if (keyPressed(KEY_ESC) || gamepadButtonPressed(GPAD_BTN_START))
			{
				inputLoseFocus();	// clear the input buffer.
				if (onCancelPressed) { onCancelPressed(); }
				return;
			}
			if (const optional<GAMEPAD_INPUT> button = scanGamepadForPressedBindableButton())
			{
				onPushedKeyCombo(KeyMappingInput(button.value()), scanForPressedGamepadMeta());
			}
			inputLoseFocus();	// clear the input buffer.
			return;
		}

		auto metaKey = scanForPressedMetaKey();

		if (const optional<KEY_CODE> kc = scanKeyBoardForPressedBindableKey())
		{
			if (kc.value() == KEY_ESC)
			{
				// Special-handling for ESC - unhighlight the selection
				inputLoseFocus();	// clear the input buffer.
				if (onCancelPressed) { onCancelPressed(); }
				return;
			}
			onPushedKeyCombo(*kc, metaKey.value_or(KEY_CODE::KEY_IGNORE));
		}

		if (const optional<MOUSE_KEY_CODE> mkc = scanMouseForPressedBindableKey())
		{
			onPushedKeyCombo(*mkc, metaKey.value_or(KEY_CODE::KEY_IGNORE));
		}

		inputLoseFocus();	// clear the input buffer.
	}

public:
	OnPushedKeyComboFunc onPushedKeyCombo;
	bool captureGamepadButtons = false;

private:
	void updateSavedMetaKeyState(KEY_CODE key, bool& s)
	{
		if (keyDown(key))
		{
			s = true;
		}
		else if (keyReleased(key))
		{
			s = false;
		}
	}

	void updateSavedMetaKeyStates()
	{
		updateSavedMetaKeyState(KEY_RALT, metakeyDown_RALT);
		updateSavedMetaKeyState(KEY_LALT, metakeyDown_LALT);

		updateSavedMetaKeyState(KEY_RCTRL, metakeyDown_RCTRL);
		updateSavedMetaKeyState(KEY_LCTRL, metakeyDown_LCTRL);

		updateSavedMetaKeyState(KEY_RSHIFT, metakeyDown_RSHIFT);
		updateSavedMetaKeyState(KEY_LSHIFT, metakeyDown_LSHIFT);

		updateSavedMetaKeyState(KEY_RMETA, metakeyDown_RMETA);
		updateSavedMetaKeyState(KEY_LMETA, metakeyDown_LMETA);
	}

private:
	bool metakeyDown_RALT = false;
	bool metakeyDown_LALT = false;

	bool metakeyDown_RCTRL = false;
	bool metakeyDown_LCTRL = false;

	bool metakeyDown_RSHIFT = false;
	bool metakeyDown_LSHIFT = false;

	bool metakeyDown_RMETA = false;
	bool metakeyDown_LMETA = false;

	bool mouseDownOutsideTargetWidget = false;
};

bool OptionsKeyBindingsEdit::triggerEditModeForSlot(KeyMappingSlot slot)
{
	if (info.type != KeyMappingType::ASSIGNABLE)
	{
		return false;
	}

	auto weakSelf = std::weak_ptr<OptionsKeyBindingsEdit>(std::dynamic_pointer_cast<OptionsKeyBindingsEdit>(shared_from_this()));
	auto targetSlotButton = keyMappingSlotButtons[static_cast<size_t>(slot)];

	auto lockedScreen = screenPointer.lock();
	ASSERT_OR_RETURN(false, lockedScreen != nullptr, "The CampaignStartOptionsForm does not have an associated screen pointer?");

	if (onStartEditingHandler)
	{
		onStartEditingHandler(*this);
	}

	// Initialize the editing overlay screen
	overlayScreen = W_SCREEN::make();
	auto newRootFrm = WzFullscreenKeyBindingEditingOverlay::make();
	std::weak_ptr<W_SCREEN> psWeakOverlayScreen(overlayScreen);
	newRootFrm->captureGamepadButtons = (slot == KeyMappingSlot::GAMEPAD);
	if (newRootFrm->captureGamepadButtons)
	{
		gamepadSetCaptureMode(true);
	}
	newRootFrm->onPushedKeyCombo = [weakSelf, slot](const KeyMappingInput input, const KeyMappingMeta meta) {
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "Widget already gone");
		if (strongSelf->onPushedKeyCombo(slot, input, meta))
		{
			if (auto strongParentOptionsForm = strongSelf->parentOptionsForm.lock())
			{
				strongParentOptionsForm->informDidEditKeybinding();
			}
			else
			{
				ASSERT(false, "Unable to inform parent options form?");
			}
		}
		strongSelf->closeEditModeOverlay();
	};
	newRootFrm->onCancelPressed = [weakSelf]() {
		auto strongSelf = weakSelf.lock();
		ASSERT_OR_RETURN(, strongSelf != nullptr, "Widget already gone");
		strongSelf->closeEditModeOverlay();
	};
	newRootFrm->onClickedFunc = newRootFrm->onCancelPressed;
	overlayScreen->psForm->attach(newRootFrm);

	targetSlotButton->setIsEditingMode(true);
	newRootFrm->setCutoutWidget(targetSlotButton);

	widgRegisterOverlayScreenOnTopOfScreen(overlayScreen, lockedScreen);

	return true;
}

void OptionsKeyBindingsEdit::closeEditModeOverlay()
{
	gamepadSetCaptureMode(false);
	if (overlayScreen)
	{
		if (onEndEditingHandler)
		{
			onEndEditingHandler(*this);
		}

		widgRemoveOverlayScreen(overlayScreen);
		overlayScreen.reset();
	}

	for (const auto& b : keyMappingSlotButtons)
	{
		if (b)
		{
			b->setIsEditingMode(false);
		}
	}
}

bool OptionsKeyBindingsEdit::onPushedKeyCombo(KeyMappingSlot slot, const KeyMappingInput input, const KeyMappingMeta meta)
{
	const auto selectedInfo = &info;
	/* Disallow modifying non-assignable mappings. (Null-check the `info` in case assertions are disabled) */
	if (!selectedInfo || selectedInfo->type != KeyMappingType::ASSIGNABLE)
	{
		return false;
	}

	/* The gamepad slot holds only gamepad inputs and the other slots only keyboard or mouse */
	const bool bIsGamepadInput = input.source == KeyMappingInputSource::GAMEPAD;
	if ((slot == KeyMappingSlot::GAMEPAD) != bIsGamepadInput)
	{
		return false;
	}

	/* Disallow conflicts with ALWAYS_ACTIVE keybinds, as that context always has max priority, preventing
	   any conflicting keys from triggering. */
	for (const KeyMapping& mapping : inputManager.mappings().findConflicting(meta, input, selectedInfo->context, inputManager.contexts()))
	{
		const InputContext context = inputManager.contexts().get(mapping.info.context);
		if (context.isAlwaysActive())
		{
			audio_PlayBuildFailedOnce();
			return false;
		}
	}

	/* Clear conflicting mappings using these keys */
	inputManager.mappings().removeConflicting(meta, input, selectedInfo->context, inputManager.contexts());

	/* Try and see if the mapping already exists. Remove the old mapping if one does exist */
	const auto maybeOld = inputManager.mappings().get(*selectedInfo, slot);
	if (maybeOld.has_value())
	{
		inputManager.mappings().remove(*maybeOld);
	}

	/* Figure out which `KeyAction` the mapping should use */
	const auto foundPrimary = std::find_if(selectedInfo->defaultMappings.cbegin(), selectedInfo->defaultMappings.cend(), [](const std::pair<KeyMappingSlot, KeyCombination>& defaultMapping) {
		return defaultMapping.first == KeyMappingSlot::PRIMARY;
	});

	const auto foundMatch = std::find_if(selectedInfo->defaultMappings.cbegin(), selectedInfo->defaultMappings.cend(), [&input](const std::pair<KeyMappingSlot, KeyCombination>& defaultMapping) {
		const KeyCombination combination = defaultMapping.second;
		return combination.input == input;
	});

	KeyAction action = KeyAction::PRESSED;
	if (foundMatch != selectedInfo->defaultMappings.cend())
	{
		action = foundMatch->second.action;
	}
	else if (foundPrimary != selectedInfo->defaultMappings.cend())
	{
		action = foundPrimary->second.action;
	}


	/* Finally, create the new mapping */
	KeyMapping& newMapping = inputManager.mappings().add({ meta, input, action }, *selectedInfo, slot);

	auto slotIndex = static_cast<size_t>(slot);
	mappings[slotIndex] = newMapping;
	updateButton(slot);

	for (const auto& onChangeFunc : onChangeHandlers)
	{
		onChangeFunc(*this);
	}

	return true;
}

// MARK: -

KeyFunctionEntries getVisibleKeyFunctionEntries(const KeyFunctionConfiguration& keyFuncConfig)
{
	KeyFunctionEntries visible;
	for (const KeyFunctionInfo& info : keyFuncConfig.allKeyFunctionEntries())
	{
		if (info.type != KeyMappingType::HIDDEN)
		{
			visible.push_back(info);
		}
	}

	return visible;
}

static bool entryHasBindingInSlots(InputManager& inputManager, const KeyFunctionInfo& info, const std::vector<KeyMappingSlot>& slots)
{
	return std::any_of(slots.begin(), slots.end(), [&](KeyMappingSlot slot) {
		return inputManager.mappings().get(info, slot).has_value();
	});
}

static OptionInfo::AvailabilityResult GamepadIsConnectedAvailability(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = gamepadIsConnected();
	return result;
}

size_t addKeyBindingsToOptionsForm(const std::shared_ptr<KeyOptionsForm>& result, InputManager& inputManager, const KeyFunctionConfiguration& keyFuncConfig, const std::vector<KeyMappingSlot>& displayedSlots = {KeyMappingSlot::PRIMARY, KeyMappingSlot::SECONDARY})
{
	const bool displaysGamepadSlot = std::find(displayedSlots.begin(), displayedSlots.end(), KeyMappingSlot::GAMEPAD) != displayedSlots.end();
	auto infos = getVisibleKeyFunctionEntries(keyFuncConfig);
	std::sort(infos.begin(), infos.end(), [&](const KeyFunctionInfo& a, const KeyFunctionInfo& b) {
		const bool bContextsAreSame = a.context == b.context;
		const InputContext& contextA = inputManager.contexts().get(a.context);
		const InputContext& contextB = inputManager.contexts().get(b.context);
		return bContextsAreSame
			? a.displayName < b.displayName
			: contextA.getDisplayName() < contextB.getDisplayName();
	});

	for (KeyFunctionEntries::const_iterator i = infos.begin(); i != infos.end(); ++i)
	{
		const KeyFunctionInfo& info = *i;

		/* Rows for non-assignable entries only appear on pages displaying one of their bound slots */
		if (info.type != KeyMappingType::ASSIGNABLE && !entryHasBindingInSlots(inputManager, info, displayedSlots))
		{
			continue;
		}

		/* Add separator if changing categories */
		const bool bShouldAddSeparator = i == infos.begin() || std::prev(i)->get().context != info.context;
		if (bShouldAddSeparator)
		{
			result->addSection(OptionsSection(WzString::fromUtf8(inputManager.contexts().get(info.context).getDisplayName()), ""), true);
		}

		// Under its group's header, "Research Tree: Close" reads as "Close"
		WzString displayName = WzString::fromUtf8(info.displayName);
		const std::string contextName = gettext(inputManager.contexts().get(info.context).getDisplayName().c_str());
		const std::string translatedName = gettext(info.displayName.c_str());
		const size_t colon = translatedName.find(": ");
		if (colon != std::string::npos && colon > 0 && contextName.compare(0, colon, translatedName, 0, colon) == 0)
		{
			displayName = WzString::fromUtf8(translatedName.substr(colon + 2));
		}
		auto optionInfo = OptionInfo(keyFunctionInfoToOptionId(info), displayName, "");
		if (displaysGamepadSlot)
		{
			// editing gamepad bindings requires a connected controller
			optionInfo.addAvailabilityCondition(GamepadIsConnectedAvailability);
		}
		auto valueChanger = OptionsKeyBindingsEdit::make(result, inputManager, info, displayedSlots);
		result->addOption(optionInfo, valueChanger, true);
	}

	return infos.size();
}

static WzString mouseKeyCodeToWzString(MOUSE_KEY_CODE code)
{
	char asciiSub[20] = "\0";
	mouseKeyCodeToString(code, (char*)&asciiSub, 20);
	return WzString(asciiSub);
}

OptionInfo::AvailabilityResult MouseDragToRotateIsBound(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = getRotateMouseKey().has_value();
	return result;
}

// MARK: -

std::shared_ptr<OptionsForm> makeControlsOptionsForm()
{
	auto result = KeyOptionsForm::make();

	// Mouse:
	result->addSection(OptionsSection(N_("Mouse"), ""), true);
	{
		auto optionInfo = OptionInfo("controls.mouse.rightClickOrders", N_("Right-Click Orders"), N_("Classic Warzone 2100 configuration uses left-click for both selection and ordering / targeting.\n\nIf you prefer modern RTS mouse input, set this to On. If you are using a trackpad or touch input, you may want to set this to Off."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), _("Use left-click for both selection and ordering / targeting. (The classic Warzone 2100 default.)"), false },
					{ _("On"), _("Order units to move or target with right-click. Select units with left-click. (Matches other common RTS game defaults.)"), true },
				};
				result.setCurrentIdxForValue(getRightClickOrders());
				return result;
			},
			[](const auto& newValue) -> bool {
				setRightClickOrders(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.mouse.trapCursor", N_("Trap Cursor"), N_("Confine the cursor to the game window during gameplay (when the window has focus)."));
		auto valueChanger = OptionsPicker<TrapCursorMode>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<TrapCursorMode> result;
				result.choices = {
					{ _("Off"), "", TrapCursorMode::Disabled },
					{ _("On"), "", TrapCursorMode::Enabled },
					{ _("Auto"), _("If in fullscreen mode or maximized, trap the cursor during gameplay."), TrapCursorMode::Automatic },
				};
				result.setCurrentIdxForValue(war_GetTrapCursor());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_SetTrapCursor(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.mouse.coloredCursors", N_("Colored Cursors"), "");
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_GetColouredCursor());
				return result;
			},
			[](const auto& newValue) -> bool {
				war_SetColouredCursor(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.mouse.cursorSize", N_("Cursor Size"), N_("Adjust the in-game cursor size."));
		auto valueChanger = OptionsPicker<unsigned int>::make(OptionsPickerWidget::Style::Stepper,
			[]() {
				OptionChoices<unsigned int> result;
				result.choices = {
					{ "100%", "", 100 },
					{ "125%", "", 125 },
					{ "150%", "", 150 },
					{ "200%", "", 200 },
				};
				auto currValue = war_getCursorScale();
				if (!result.setCurrentIdxForValue(currValue))
				{
					// add "Custom" item
					result.choices.push_back({WzString::format("(%u%%)", currValue), "", currValue});
					result.currentIdx = result.choices.size() - 1;
				}
				return result;
			},
			[](const auto& newValue) -> bool {
				return wzChangeCursorScale(newValue);
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Touch:
	result->addSection(OptionsSection(N_("Touch"), ""), true);
	{
		auto optionInfo = OptionInfo("controls.touch.pinchToZoomGesture", N_("Pinch to Zoom"), N_("Enable pinch-to-zoom for the camera (if two-finger / multi-touch input is supported)."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getPinchToZoomTouchGesture());
				return result;
			},
			[](const auto& newValue) -> bool {
				setPinchToZoomTouchGesture(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.touch.twoFingerPan", N_("Two-Finger Pan"), N_("Enable panning the camera by dragging two fingers (if two-finger / multi-touch input is supported)."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getPanTouchGesture());
				return result;
			},
			[](const auto& newValue) -> bool {
				setPanTouchGesture(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	{
		auto optionInfo = OptionInfo("controls.touch.twistToRotate", N_("Twist to Rotate"), N_("Turn the camera by twisting two fingers (if two-finger / multi-touch input is supported)."));
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getTwistToRotateTouchGesture());
				return result;
			},
			[](const auto& newValue) -> bool {
				setTwistToRotateTouchGesture(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	// Camera:
	result->addSection(OptionsSection(N_("Camera"), ""), true);
	{
		auto optionInfo = OptionInfo("controls.camMoveSpeed", N_("Camera Speed"), "");
		auto valueChanger = OptionsSlider::make(CAMERASPEED_MIN, CAMERASPEED_MAX, CAMERASPEED_STEP,
			[]() { return war_GetCameraSpeed(); },
			[](int32_t newValue) {
				war_SetCameraSpeed(newValue);
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.camStartZoom", N_("Camera Starting Zoom"), "");
		auto valueChanger = OptionsSlider::make(MINDISTANCE_CONFIG, MAXDISTANCE, MAP_ZOOM_CONFIG_STEP,
			[]() { return war_GetMapZoom(); },
			[](int32_t newValue) {
				war_SetMapZoom(newValue);
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.camZomRate", N_("Camera Zoom Rate"), "");
		auto valueChanger = OptionsSlider::make(MAP_ZOOM_RATE_MIN, MAP_ZOOM_RATE_MAX, MAP_ZOOM_RATE_STEP,
			[]() { return war_GetMapZoomRate(); },
			[](int32_t newValue) {
				war_SetMapZoomRate(newValue);
			}, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.mouse.rotateCamera", N_("Mouse Rotate"), "");
		auto valueChanger = OptionsDropdown<optional<MOUSE_KEY_CODE>>::make(
			[]() {
				OptionChoices<optional<MOUSE_KEY_CODE>> result;
				result.choices = {
					{ _("Disabled"), "", nullopt },
					{ mouseKeyCodeToWzString(MOUSE_MMB), "", MOUSE_MMB },
					{ mouseKeyCodeToWzString(MOUSE_RMB), "", MOUSE_RMB, getRightClickOrders() },
				};
				result.setCurrentIdxForValue(getRotateMouseKey());
				return result;
			},
			[](const auto& newValue) -> bool {
				return setRotateMouseKey(newValue);
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("controls.mouse.reverseRotation", N_("Reverse Rotation"), "");
		optionInfo.addAvailabilityCondition(MouseDragToRotateIsBound);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(getInvertMouseStatus());
				return result;
			},
			[](const auto& newValue) -> bool {
				setInvertMouseStatus(newValue);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true, 1);
	}
	{
		auto optionInfo = OptionInfo("controls.mouse.panCamera", N_("Mouse Pan"), "");
		auto valueChanger = OptionsDropdown<optional<MOUSE_KEY_CODE>>::make(
			[]() {
				OptionChoices<optional<MOUSE_KEY_CODE>> result;
				result.choices = {
					{ _("Edge Scrolling"), "", nullopt },
					{ mouseKeyCodeToWzString(MOUSE_MMB), "", MOUSE_MMB },
					{ mouseKeyCodeToWzString(MOUSE_RMB), "", MOUSE_RMB, getRightClickOrders() },
				};
				result.setCurrentIdxForValue(getPanMouseKey());
				return result;
			},
			[](const auto& newValue) -> bool {
				return setPanMouseKey(newValue);
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	addKeyBindingsToOptionsForm(result, gInputManager, gKeyFuncConfig);

	result->addSection(OptionsSection(N_("Reset"), ""), true);
	{
		auto optionInfo = OptionInfo("controls.keys.resetKeymappings", N_("Reset Keys to:"), "");
		auto valueChanger = OptionsDropdown<WzString>::make(
			[]() {
				OptionChoices<WzString> result;
				result.choices = {
					{ _("(Select Profile)"), "", "" },
					{ _("Reset Keys to: Defaults"), "", "BUILTIN::DEFAULTS" }
				};
				result.currentIdx = 0;
				return result;
			},
			[/*, weakOptionForm*/](const auto& newValue) mutable -> bool {
				if (newValue.isEmpty())
				{
					return true;
				}
				// FUTURE TODO: Prompt before resetting?
				if (newValue == "BUILTIN::DEFAULTS")
				{
					// reinitialise default key mappings
					gInputManager.resetMappings(true, gKeyFuncConfig);
					return true;
				}
				return false;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	return result;
}

// MARK: - Gamepad options form

// A fixed-control row value - a read-only binding button, right-aligned like
// the editable binding rows
class OptionsFixedControlBinding : public WIDGET, public OptionValueChangerInterface
{
public:
	typedef std::function<WzString()> ValueFunc;

	static std::shared_ptr<OptionsFixedControlBinding> make(const ValueFunc& valueFunc)
	{
		class make_shared_enabler : public OptionsFixedControlBinding { };
		auto result = std::make_shared<make_shared_enabler>();
		result->valueFunc = valueFunc;
		result->lastValue = valueFunc();
		result->button = OptionsKeyBindingWidget::makeFixed(result->lastValue);
		result->attach(result->button);
		return result;
	}

	void geometryChanged() override
	{
		if (width() == 0 || height() == 0)
		{
			return;
		}
		const int32_t buttonW = std::min<int32_t>(width(), idealWidth());
		const int32_t buttonH = button->idealHeight();
		button->setGeometry(width() - buttonW, (height() - buttonH) / 2, buttonW, buttonH);
	}

	int32_t idealWidth() override
	{
		return menuStyled ? button->idealWidth() : buttonWidth;
	}

	int32_t idealHeight() override
	{
		return button->idealHeight();
	}

	// re-polls the value so rows tracking settings or the connected device stay current
	void update(bool force) override
	{
		WzString newValue = valueFunc();
		if (force || newValue != lastValue)
		{
			lastValue = newValue;
			button->updateFixed(newValue);
		}
	}
	void informAvailable(bool isAvailable) override { }
	void addOnChangeHandler(std::function<void(WIDGET&)> handler) override { }
	void setMenuStyled(bool value) override
	{
		menuStyled = value;
		button->setMenuStyled(value);
		geometryChanged();
	}
	WzString searchableText() override { return lastValue; }

private:
	ValueFunc valueFunc;
	WzString lastValue;
	std::shared_ptr<OptionsKeyBindingWidget> button;
	const int32_t buttonWidth = 110;
	bool menuStyled = false;
};

static OptionInfo::AvailabilityResult GamepadModeNotDisabled(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = war_GetGamepadMode() != GamepadMode::Disabled;
	return result;
}

// The setting stays editable with no controller present - it only greys out
// when the connected controller reports no rumble support
static OptionInfo::AvailabilityResult GamepadSupportsRumble(const OptionInfo&)
{
	OptionInfo::AvailabilityResult result;
	result.available = !gamepadIsConnected() || gamepadHasRumble();
	result.localizedUnavailabilityReason = _("The connected controller does not support vibration");
	return result;
}

// MARK: - The controller card

/// The Gamepad page's card: the connected controller, its battery and vibration, and a button that shows its layout
class GamepadControllerCard : public WIDGET
{
public:
	static std::shared_ptr<GamepadControllerCard> make();

	int32_t idealWidth() override;
	int32_t idealHeight() override;
protected:
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
private:
	void refresh();
	/// A size from the design, in UI pixels
	static int32_t design(float px);
	static WzSize iconSize();
	int32_t textHeight();

	MenuText name{MenuFont::RowValue};
	MenuText status{MenuFont::Small};
	std::shared_ptr<MenuButton> layoutButton;
	bool connected = false;
	uint32_t lastRefresh = 0;
};

std::shared_ptr<GamepadControllerCard> GamepadControllerCard::make()
{
	auto card = std::make_shared<GamepadControllerCard>();
	card->layoutButton = MenuButton::make(_("Controller Layout"), MenuButtonKind::Secondary, MenuIcon::Grid);
	card->layoutButton->setOnClick([](MenuControl&) {
		showGamepadLayoutScreen();
	});
	card->attach(card->layoutButton);
	card->refresh();
	return card;
}

void GamepadControllerCard::refresh()
{
	lastRefresh = wzGetTicks();
	connected = gamepadIsConnected();
	layoutButton->setDisabled(!connected);
	if (!connected)
	{
		name.setText(_("No controller connected"));
		status.setText(_("Plug in or pair a controller to use it."));
		return;
	}
	const char* deviceName = gamepadDeviceName();
	name.setText((deviceName != nullptr && *deviceName != '\0') ? WzString::fromUtf8(deviceName) : WzString::fromUtf8(_("Controller")));
	std::vector<std::string> parts = {_("Connected")};
	const GamepadPowerInfo power = gamepadPowerInfo();
	switch (power.state)
	{
	case GamepadPowerState::OnBattery:
		if (power.percent >= 0)
		{
			parts.push_back(astringf(_("battery %d%%"), power.percent));
		}
		break;
	case GamepadPowerState::Charging:
		parts.push_back((power.percent >= 0) ? astringf(_("charging %d%%"), power.percent) : std::string(_("charging")));
		break;
	case GamepadPowerState::Charged:
		parts.push_back(_("charged"));
		break;
	case GamepadPowerState::Wired:
		parts.push_back(_("wired"));
		break;
	case GamepadPowerState::Unknown:
		break;
	}
	if (gamepadHasRumble())
	{
		parts.push_back(_("vibration supported"));
	}
	std::string line;
	for (const auto& part : parts)
	{
		line += line.empty() ? part : " \xC2\xB7 " + part;
	}
	status.setText(WzString::fromUtf8(line));
}

int32_t GamepadControllerCard::design(float px)
{
	return std::max(1, static_cast<int32_t>(std::lround(px * currentMenuSkin().metrics().scale)));
}

WzSize GamepadControllerCard::iconSize()
{
	// (the controller is drawn 3:2, as wide as two of the rows' icons and more)
	return WzSize(design(48.f), design(32.f));
}

int32_t GamepadControllerCard::textHeight()
{
	MenuSkin& skin = currentMenuSkin();
	return name.lineSize(skin) + design(2.f) + status.lineSize(skin);
}

void GamepadControllerCard::run(W_CONTEXT *)
{
	// (the battery changes slowly, and a connection change shows within a second)
	if (wzGetTicks() - lastRefresh >= 1000 || connected != gamepadIsConnected())
	{
		refresh();
	}
}

int32_t GamepadControllerCard::idealWidth()
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	return 2 * m.rowPadX + iconSize().width() + m.rowGap + std::max(name.naturalWidth(skin), status.naturalWidth(skin)) + m.rowGap + layoutButton->idealWidth();
}

int32_t GamepadControllerCard::idealHeight()
{
	// (as the design: 10 above and below the tallest of the icon, the text and the button)
	return 2 * design(10.f) + std::max({textHeight(), iconSize().height(), layoutButton->idealHeight()});
}

void GamepadControllerCard::geometryChanged()
{
	const int h = std::min(layoutButton->idealHeight(), height());
	const int w = layoutButton->idealWidth();
	layoutButton->setGeometry(width() - currentMenuSkin().metrics().rowPadX - w, (height() - h) / 2, w, h);
}

void GamepadControllerCard::display(int xOffset, int yOffset)
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	const MenuColors& c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawCard(rect, MenuState());
	}
	else
	{
		// A touch lighter than the panel, so it stands apart from the rows under it
		skin.drawCard(rect, pal_RGBA(255, 255, 255, 8), c.divider);
	}
	const WzSize icon = iconSize();
	const int iconX = rect.x() + m.rowPadX;
	const int iconY = rect.y() + (rect.height() - icon.height()) / 2;
	if (!drawGameVectorImage("images/menu/controller.svg", static_cast<float>(iconX), static_cast<float>(iconY), static_cast<float>(icon.width()), static_cast<float>(icon.height()), connected ? c.accent : c.label, 0.f, true))
	{
		const int side = icon.height();
		skin.drawIcon(MenuIcon::Gamepad, WzRect(iconX + (icon.width() - side) / 2, iconY, side, side), connected ? c.accent : c.label);
	}
	const int textX = iconX + icon.width() + m.rowGap;
	const int textRight = xOffset + layoutButton->x() - m.rowGap;
	const int nameH = name.lineSize(skin);
	const int statusH = status.lineSize(skin);
	const int top = rect.y() + (rect.height() - textHeight()) / 2;
	name.drawLeft(skin, WzRect(textX, top, std::max(0, textRight - textX), nameH), connected ? c.text : c.text2);
	// A dot, green while connected
	const int statusY = top + nameH + design(2.f);
	const int dot = design(7.f);
	const int dotY = statusY + (statusH - dot) / 2;
	UiBoxStyle dotStyle;
	dotStyle.shape = UiBoxShape::Rounded;
	dotStyle.corners = glm::vec4(dot / 2.f);
	dotStyle.soften = 0.f;
	dotStyle.fill = connected ? c.good : c.label;
	pie_DrawRoundedBox(static_cast<float>(textX), static_cast<float>(dotY), static_cast<float>(textX + dot), static_cast<float>(dotY + dot), dotStyle);
	const int statusX = textX + dot + design(6.f);
	status.drawLeft(skin, WzRect(statusX, statusY, std::max(0, textRight - statusX), statusH), c.text2);
}

std::shared_ptr<OptionsForm> makeGamepadOptionsForm()
{
	auto result = KeyOptionsForm::make();
	result->setRefreshOnGamepadConnectionChanges(true);

	result->addCard(GamepadControllerCard::make());
	result->addSection(OptionsSection(N_("Gamepad"), ""), true);
	{
		auto optionInfo = OptionInfo("gamepad.mode", N_("Gamepad Support"), "");
		auto valueChanger = OptionsPicker<GamepadMode>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<GamepadMode> result;
				result.choices = {
					{ _("Off"), _("Gamepad support is never initialized"), GamepadMode::Disabled },
					{ _("On"), _("Gamepad support is always active"), GamepadMode::Enabled },
					{ _("Auto"), _("Gamepad features engage while a controller is connected"), GamepadMode::Automatic },
				};
				result.setCurrentIdxForValue(war_GetGamepadMode());
				return result;
			},
			[](const auto& newMode) -> bool {
				war_SetGamepadMode(newMode);
				wzGamepadApplyMode();
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.cursorSpeed", N_("Cursor Speed"), "");
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsSlider::make(GAMEPAD_CURSOR_SPEED_MIN, GAMEPAD_CURSOR_SPEED_MAX, GAMEPAD_CURSOR_SPEED_STEP,
			[]() { return war_GetGamepadCursorSpeed(); },
			[](int32_t newValue) { war_SetGamepadCursorSpeed(newValue); }, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.cursorMagnetism", N_("Cursor Magnetism"), N_("Pulls the cursor toward nearby objects while aiming slowly. 0 disables"));
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsSlider::make(0, GAMEPAD_MAGNETISM_MAX, 5,
			[]() { return war_GetGamepadCursorMagnetism(); },
			[](int32_t newValue) { war_SetGamepadCursorMagnetism(newValue); }, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.stickDeadzone", N_("Stick Dead Zone"), "");
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsSlider::make(GAMEPAD_DEADZONE_MIN, GAMEPAD_DEADZONE_MAX, 1,
			[]() { return war_GetGamepadStickDeadzone(); },
			[](int32_t newValue) { war_SetGamepadStickDeadzone(newValue); }, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.triggerThreshold", N_("Trigger Press Threshold"), "");
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsSlider::make(GAMEPAD_TRIGGER_THRESHOLD_MIN, GAMEPAD_TRIGGER_THRESHOLD_MAX, 5,
			[]() { return war_GetGamepadTriggerThreshold(); },
			[](int32_t newValue) { war_SetGamepadTriggerThreshold(newValue); }, false
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.invertRightStick", N_("Invert Right Stick Vertical"), "");
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_GetGamepadInvertRightStick());
				return result;
			},
			[](const auto& newValue) -> bool { war_SetGamepadInvertRightStick(newValue); return true; }, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.swapSticks", N_("Swap Sticks"), N_("Moves the cursor with the right stick and the camera with the left stick"));
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_GetGamepadSwapSticks());
				return result;
			},
			[](const auto& newValue) -> bool { war_SetGamepadSwapSticks(newValue); return true; }, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.rumble", N_("Vibration"), N_("Rumble the controller when your forces come under attack or are destroyed"));
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		optionInfo.addAvailabilityCondition(GamepadSupportsRumble);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_GetGamepadRumble());
				return result;
			},
			[](const auto& newValue) -> bool { war_SetGamepadRumble(newValue); return true; }, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("gamepad.showLayoutOnConnect", N_("Show Layout On Connect"), N_("Show the controller layout overlay the first time a controller model is connected"));
		optionInfo.addAvailabilityCondition(GamepadModeNotDisabled);
		auto valueChanger = OptionsToggleSwitch::make(
			[]() {
				OptionChoices<bool> result;
				result.choices = {
					{ _("Off"), "", false },
					{ _("On"), "", true },
				};
				result.setCurrentIdxForValue(war_GetGamepadShowLayoutOnConnect());
				return result;
			},
			[](const auto& newValue) -> bool { war_SetGamepadShowLayoutOnConnect(newValue); return true; }, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	result->addSection(OptionsSection(N_("On-Screen Keyboard"), N_("A keyboard for entering text with a gamepad or touch")), true);
	{
		auto optionInfo = OptionInfo("onScreenKeyboard.mode", N_("On-Screen Keyboard"), N_("When to show a keyboard on screen while editing text"));
		auto valueChanger = OptionsPicker<VirtualKeyboardMode>::make(OptionsPickerWidget::Style::Segments,
			[]() {
				OptionChoices<VirtualKeyboardMode> result;
				result.choices = {
					{ _("Auto"), _("Shown while typing with a gamepad or touch, unless the system shows its own"), VirtualKeyboardMode::Automatic },
					{ _("Built-in"), _("The game's keyboard is always shown while editing text, instead of the system's"), VirtualKeyboardMode::BuiltIn },
					{ _("System"), _("Only the system's on-screen keyboard, where there is one"), VirtualKeyboardMode::System },
					{ _("Off"), _("No on-screen keyboard"), VirtualKeyboardMode::Disabled },
				};
				result.setCurrentIdxForValue(virtualKeyboardGetMode());
				return result;
			},
			[](const auto& newMode) -> bool {
				virtualKeyboardSetMode(newMode);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}
	{
		auto optionInfo = OptionInfo("onScreenKeyboard.layout", N_("Keyboard Layout"), N_("Automatic matches your keyboard's layout when one is connected, and the game language otherwise"));
		optionInfo.addAvailabilityCondition([](const OptionInfo&) -> OptionInfo::AvailabilityResult {
			const auto mode = virtualKeyboardGetMode();
			OptionInfo::AvailabilityResult result;
			result.available = (mode == VirtualKeyboardMode::Automatic || mode == VirtualKeyboardMode::BuiltIn);
			result.localizedUnavailabilityReason = _("The built-in on-screen keyboard is not in use");
			return result;
		});
		auto valueChanger = OptionsDropdown<std::string>::make(
			[]() {
				OptionChoices<std::string> result;
				for (const auto& choice : virtualKeyboardLayoutChoices())
				{
					result.choices.push_back({ choice.second, "", choice.first });
				}
				result.setCurrentIdxForValue(virtualKeyboardGetLayoutPreference());
				return result;
			},
			[](const auto& newLayout) -> bool {
				virtualKeyboardSetLayoutPreference(newLayout);
				return true;
			}, true
		);
		result->addOption(optionInfo, valueChanger, true);
	}

	result->addSection(OptionsSection(N_("Core Controls"), N_("Fixed controls that make cursor, camera, and menu interaction work everywhere")), true);
	auto addFixedRow = [&result](const char* id, const char* displayName, const OptionsFixedControlBinding::ValueFunc& valueFunc, const char* help = "") {
		auto optionInfo = OptionInfo(id, displayName, help);
		result->addOption(optionInfo, OptionsFixedControlBinding::make(valueFunc), true);
	};
	const auto buttonName = [](GAMEPAD_INPUT button) -> OptionsFixedControlBinding::ValueFunc {
		return [button]() -> WzString { return gamepadButtonName(button); };
	};
	const auto chord = [](GAMEPAD_INPUT metaButton, GAMEPAD_INPUT button) -> OptionsFixedControlBinding::ValueFunc {
		return [metaButton, button]() -> WzString {
			return WzString::fromUtf8(astringf("%s %s", gamepadButtonName(metaButton), gamepadButtonName(button)));
		};
	};
	const auto cursorStickName = []() -> WzString { return war_GetGamepadSwapSticks() ? _("Right Stick") : _("Left Stick"); };
	const auto cameraStickName = []() -> WzString { return war_GetGamepadSwapSticks() ? _("Left Stick") : _("Right Stick"); };
	addFixedRow("gamepadCore.moveCursor", N_("Move Cursor"), cursorStickName, N_("Click the stick in for slower, precise movement"));
	addFixedRow("gamepadCore.resetCursor", N_("Reset Cursor To Center"), []() -> WzString {
		return WzString::fromUtf8(astringf("%s %s", gamepadButtonName(GPAD_BTN_RIGHT_SHOULDER), war_GetGamepadSwapSticks() ? "R3" : "L3"));
	});
	addFixedRow("gamepadCore.primaryClick", N_("Left Click / Select"), buttonName(GPAD_BTN_SOUTH));
	addFixedRow("gamepadCore.secondaryClick", N_("Right Click / Order"), buttonName(GPAD_BTN_EAST));
	addFixedRow("gamepadCore.addToSelection", N_("Add to Selection"), chord(GPAD_BTN_LEFT_SHOULDER, GPAD_BTN_SOUTH));
	addFixedRow("gamepadCore.queueOrder", N_("Queue Move / Order"), chord(GPAD_BTN_LEFT_SHOULDER, GPAD_BTN_EAST));
	addFixedRow("gamepadCore.menu", N_("Menu / Back"), buttonName(GPAD_BTN_START));
	addFixedRow("gamepadCore.confirm", N_("Confirm / Chat"), buttonName(GPAD_BTN_WEST));
	addFixedRow("gamepadCore.stopHold", N_("Stop / Hold Position"), buttonName(GPAD_BTN_NORTH), N_("Tap to stop the selected units and hold to have them hold position"));
	addFixedRow("gamepadCore.panCamera", N_("Pan Camera / Scroll"), cameraStickName, N_("Scrolls instead when the cursor is over a scrollable list"));
	addFixedRow("gamepadCore.rotateCamera", N_("Rotate / Pitch Camera"), [cameraStickName]() -> WzString {
		return WzString::fromUtf8(astringf("%s + %s", gamepadButtonName(GPAD_BTN_RIGHT_SHOULDER), cameraStickName().toUtf8().c_str()));
	});
	addFixedRow("gamepadCore.zoom", N_("Zoom"), []() -> WzString { return "LT / RT"; });
	addFixedRow("gamepadCore.resetCamera", N_("Reset Camera"), []() -> WzString {
		return WzString::fromUtf8(astringf("%s %s", gamepadButtonName(GPAD_BTN_RIGHT_SHOULDER), war_GetGamepadSwapSticks() ? "L3" : "R3"));
	});
	addFixedRow("gamepadCore.unitGroups", N_("Unit Groups 1-4"), []() -> WzString { return _("D-Pad"); }, N_("Tap to recall a group and hold to assign. Hold LB for groups 5-8"));
	addFixedRow("gamepadCore.infoScreen", N_("Objectives / Alliances"), buttonName(GPAD_BTN_BACK));

	addKeyBindingsToOptionsForm(result, gInputManager, gKeyFuncConfig, {KeyMappingSlot::GAMEPAD});

	return result;
}
