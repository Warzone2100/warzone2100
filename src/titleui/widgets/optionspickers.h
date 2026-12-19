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

#ifndef __INCLUDED_SRC_TITLEUI_WIDGETS_OPTIONSPICKERS_H__
#define __INCLUDED_SRC_TITLEUI_WIDGETS_OPTIONSPICKERS_H__

/**
 * Option value changers that show their choices at once, in the menu skin: a segmented control, a stepper, an on/off
 * switch, color swatches, and drawn images (a strip of small ones, or large tiles). They take the same populate and
 * select functions as OptionsDropdown, so a page can swap one for the other.
 *
 * Left and Right (with the option's row focused) move to the previous and next choice, and Enter moves to the next
 * one (or flips a switch).
 */

#include "optionsform.h"

class MenuChoiceBar;
class MenuStepper;
class MenuToggle;

class OptionsPickerWidget : public WIDGET, public OptionValueChangerInterface
{
public:
	enum class Style : uint8_t
	{
		Segments,  ///< a segmented control
		Stepper,   ///< the choice's name between previous and next buttons
		Toggle,    ///< an on/off switch
		Swatches,  ///< a row of color dots
		Strip,     ///< small drawn images in a segment track, with the choice's name after it
		Tiles,     ///< large drawn images with the choice's name on them
	};
	/// Draws a choice's image (Strip and Tiles) in its rectangle, in screen space
	typedef std::function<void (const WzRect& rect, size_t index, const MenuState& state)> DrawChoiceFunc;
	/// A swatch's color
	typedef std::function<PIELIGHT (size_t index)> ColorFunc;

	struct Choice
	{
		WzString displayName;
		WzString helpDescription;
		bool disabled = false;
	};

	Style getStyle() const { return style; }
	void setDrawChoice(const DrawChoiceFunc& func) { drawChoice = func; }
	void setSwatchColor(const ColorFunc& func) { swatchColor = func; }
	/// A tile's size (Tiles), or a strip cell's (Strip), in UI pixels at the Regular size
	void setTileSize(int width, int height);
	size_t currentIndex() const { return currentIdx; }

	// OptionValueChangerInterface
	void informAvailable(bool isAvailable) override;
	void addOnChangeHandler(std::function<void(WIDGET&)> handler) override;
	optional<OptionChoiceHelpDescription> getHelpDescriptionForCurrentValue() override;
	optional<std::vector<OptionChoiceHelpDescription>> getHelpDescriptions() override;
	bool handleMenuKey(MenuKey key) override;
	WzString searchableText() override;

	// WIDGET
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	void geometryChanged() override;
	void display(int xOffset, int yOffset) override;
	void run(W_CONTEXT *psContext) override;
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void highlight(W_CONTEXT *psContext) override;
	void highlightLost() override;
	std::string getTip() override;

protected:
	explicit OptionsPickerWidget(Style style);
	void initialize();
	/// Sets the choices and the current one (from the populate function)
	void setChoices(std::vector<Choice> newChoices, size_t newCurrentIdx);
	/// Which choices a switch shows as off and on
	void setToggleIndices(size_t offIndex, size_t onIndex) { offIdx = offIndex; onIdx = onIndex; }
	/// Applies a choice: true if it took (the select function)
	virtual bool trySelect(size_t index) = 0;

private:
	bool select(size_t index);
	/// The next choice that can be picked in a direction, if any
	optional<size_t> neighbor(size_t from, int direction, bool wrap) const;
	/// The choice under a point in its own coordinates (Swatches, Strip, Tiles)
	int choiceAt(int localX, int localY);
	/// Each choice's rectangle in its own coordinates (Swatches, Strip, Tiles)
	std::vector<WzRect> choiceRects();
	int stripWidth();
	void syncControls();
	bool drawnStyle() const { return style == Style::Swatches || style == Style::Strip || style == Style::Tiles; }

	Style style;
	std::vector<Choice> choices;
	size_t currentIdx = 0;
	size_t offIdx = 0;
	size_t onIdx = 1;
	bool available = true;
	std::vector<std::function<void(WIDGET&)>> onChangeHandlers;
	std::shared_ptr<MenuChoiceBar> bar;
	std::shared_ptr<MenuStepper> stepper;
	std::shared_ptr<MenuToggle> toggle;
	DrawChoiceFunc drawChoice;
	ColorFunc swatchColor;
	int tileWidth = 0;
	int tileHeight = 0;
	std::vector<MenuText> tileLabels;
	MenuText valueText{MenuFont::BodyBold};
	int hoverIdx = -1;
	int pressedIdx = -1;
	bool hover = false;
	bool pressed = false;
};

/// A picker for the choices of a populate function (see OptionsDropdown)
template<typename T>
class OptionsPicker : public OptionsPickerWidget
{
protected:
	explicit OptionsPicker(Style style) : OptionsPickerWidget(style) { }
public:
	typedef std::function<OptionChoices<T> (void)> PopulateFunc;
	typedef std::function<bool (const T& newValue)> OnSelectItemFunc; // true if the value was set

	static std::shared_ptr<OptionsPicker<T>> make(Style style, PopulateFunc populate, OnSelectItemFunc onSelect, bool needsStateUpdates)
	{
		ASSERT_OR_RETURN(nullptr, populate != nullptr, "Invalid populate func");
		class make_shared_enabler : public OptionsPicker<T>
		{
		public:
			explicit make_shared_enabler(Style s) : OptionsPicker<T>(s) { }
		};
		auto result = std::make_shared<make_shared_enabler>(style);
		result->setUp(populate, onSelect, needsStateUpdates);
		return result;
	}

	void update(bool force) override
	{
		if (!force && !needsStateUpdates)
		{
			return;
		}
		auto newItems = populateFunc();
		if (newItems.choices != current.choices || newItems.currentIdx != current.currentIdx)
		{
			current = newItems;
			applyCurrent();
		}
	}

	const OptionChoices<T>& currentChoices() const { return current; }

protected:
	void setUp(PopulateFunc populate, OnSelectItemFunc onSelect, bool needsUpdates)
	{
		populateFunc = populate;
		onSelectFunc = onSelect;
		needsStateUpdates = needsUpdates;
		initialize();
		current = populate();
		applyCurrent();
	}

	bool trySelect(size_t index) override
	{
		ASSERT_OR_RETURN(false, index < current.choices.size(), "Invalid index");
		if (current.choices[index].disabled || !onSelectFunc(current.choices[index].value))
		{
			return false;
		}
		current.currentIdx = index;
		return true;
	}

	void applyCurrent()
	{
		std::vector<Choice> list;
		list.reserve(current.choices.size());
		for (const auto& choice : current.choices)
		{
			list.push_back({choice.displayName, choice.helpDescription, choice.disabled});
		}
		if constexpr (std::is_same<T, bool>::value)
		{
			for (size_t i = 0; i < current.choices.size(); ++i)
			{
				if (current.choices[i].value)
				{
					onIndex = i;
				}
				else
				{
					offIndex = i;
				}
			}
			setToggleIndices(offIndex, onIndex);
		}
		setChoices(std::move(list), current.currentIdx);
	}

private:
	OptionChoices<T> current;
	PopulateFunc populateFunc;
	OnSelectItemFunc onSelectFunc;
	bool needsStateUpdates = false;
	size_t offIndex = 1;
	size_t onIndex = 0;
};

/// An on/off switch for a bool option's choices (as for an OptionsDropdown<bool>). A click anywhere on its row flips it
class OptionsToggleSwitch : public OptionsPicker<bool>
{
protected:
	OptionsToggleSwitch() : OptionsPicker<bool>(Style::Toggle) { }
public:
	static std::shared_ptr<OptionsToggleSwitch> make(PopulateFunc populate, OnSelectItemFunc onSelect, bool needsStateUpdates)
	{
		ASSERT_OR_RETURN(nullptr, populate != nullptr, "Invalid populate func");
		class make_shared_enabler : public OptionsToggleSwitch { };
		auto result = std::make_shared<make_shared_enabler>();
		result->setUp(populate, onSelect, needsStateUpdates);
		return result;
	}
};

/// Small pictures of the skins for Tiles pickers: the HUD's panels, or a menu's panel and rows, in each skin's colors
/// (Modern in its accent)
enum class OptionsSkinSketch : uint8_t
{
	HudClassic,
	HudModern,
	MenuClassic,
	MenuModern,
};
void optionsDrawSkinSketch(const WzRect& rect, OptionsSkinSketch sketch, PIELIGHT accent);

#endif // __INCLUDED_SRC_TITLEUI_WIDGETS_OPTIONSPICKERS_H__
