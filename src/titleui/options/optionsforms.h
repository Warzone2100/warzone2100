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

#pragma once

#include "../widgets/optionsform.h"
#include "../menu/menuskin.h"
#include <vector>
#include <functional>

std::shared_ptr<OptionsForm> makeInterfaceOptionsForm(bool inGame, const std::function<void()> languageDidChangeHandler = nullptr);
std::shared_ptr<OptionsForm> makeDefaultsOptionsForm();
std::shared_ptr<OptionsForm> makeMultiplayerOptionsForm(bool inGame);
std::shared_ptr<OptionsForm> makeGraphicsOptionsForm();
std::shared_ptr<OptionsForm> makeAudioOptionsForm();
std::shared_ptr<OptionsForm> makeControlsOptionsForm();
std::shared_ptr<OptionsForm> makeGamepadOptionsForm();
std::shared_ptr<OptionsForm> makeWindowOptionsForm();

OptionsDropdown<uint32_t>::PopulateFunc makeInactivityTimeoutOptionsDropdownPopulateFunc();
OptionsDropdown<int>::PopulateFunc makeLagKickOptionsDropdownPopulateFunc();
OptionsDropdown<uint32_t>::PopulateFunc makeGameTimeLimitOptionsDropdownPopulateFunc();

class MenuSearchField;
class MenuButton;
class OptionsHelpCard;

/// The Options pages: a rail of pages at the left, and the current page's options with a bar above them that jumps
/// to its sections (its highlight follows the scrolling) and Search settings, which searches every page
enum class MenuFocusKey : uint8_t;

class OptionsBrowserForm : public WIDGET
{
protected:
	OptionsBrowserForm();
	void initialize();
public:
	static std::shared_ptr<OptionsBrowserForm> make();

	enum class Modes
	{
		Interface,
		Defaults,
		Multiplayer,
		Graphics,
		Audio,
		Controls,
		Gamepad,
		Window
	};

	typedef std::function<std::shared_ptr<OptionsForm>(void)> CreateOptionsFormFunc;
	/// untranslatedTag: shown beside the page's name in the rail (ex. New)
	void addOptionsForm(Modes mode, const CreateOptionsFormFunc& createFormFunc, const WzString& untranslatedTitle, MenuIcon icon, const char* untranslatedTag = nullptr);
	bool switchToOptionsForm(Modes mode);
	/// Searches as if the text were typed in Search settings
	void setSearchText(const WzString& text);
	/// Scrolls the page to a section, as the jump bar does
	bool jumpToSection(const WzString& sectionId) { return displayOptionsFormSection(sectionId); }
	void informLanguageDidChange();

	/// The section jump bar and Search settings. A screen frame can show it in its header (MenuScreenFrame::
	/// setHeaderAccessory with headerBarInset()): the browser then lays out only the rail and the page
	void setHeaderBarExternal(bool external);
	/// Over the game, in a window the HUD skin frames (outside the Classic skin), which draws the panel
	void setHudFramed() { hudFramed = true; }
	const std::shared_ptr<WIDGET>& getHeaderBar() const { return headerBar; }
	/// How far right of the browser's left edge the header bar starts (past the rail)
	int32_t headerBarInset();
	/// Where the options' help goes beside: the screen's panel, on the screen (default: the browser itself). The help
	/// is a card beside it, level with the row, where there's room on the screen, else a strip under the list
	void setHelpAnchor(const std::function<WzRect()>& anchor) { helpAnchor = anchor; }
	/// The help card or strip, and whether it's a strip (for tests)
	std::shared_ptr<WIDGET> helpWidget() const;
	bool helpInStrip() const { return helpStrip; }
	/// A button that opens the configuration directory, for an action bar
	std::shared_ptr<MenuButton> makeOpenConfigDirButton();
	/// The page being shown, for tests
	std::shared_ptr<OptionsForm> currentForm() const;
	WzString currentPageTitle() const;
	const std::vector<std::shared_ptr<WIDGET>>& railItems() const { return railItemWidgets; }
	/// Where Left, Right and Esc move the keyboard focus between the page rail and the page (MenuScreenFrame's
	/// FocusRouter): Right from a rail item into its page (opening it first if it isn't showing), Esc or a Left the
	/// control doesn't take from the page back to its rail item. None elsewhere
	std::shared_ptr<MenuControl> routeFocus(const std::shared_ptr<MenuControl>& focused, MenuFocusKey key);
	/// Opens a rail item's page, then calls `then` with the page's first control the keyboard can focus. False if it
	/// isn't a rail item
	bool openPageForFocus(const std::shared_ptr<MenuControl>& railItem, const std::function<void (const std::shared_ptr<MenuControl>&)>& then);
	std::shared_ptr<WIDGET> jumpBar() const { return optionsFormSectionSwitcher; }
	std::shared_ptr<WIDGET> searchField() const;

protected:
	virtual void geometryChanged() override;
	virtual void display(int xOffset, int yOffset) override;
	virtual void run(W_CONTEXT *psContext) override;
	virtual int32_t idealWidth() override;
	virtual int32_t idealHeight() override;
private:
	void displayOptionsForm(size_t idx);
	bool displayOptionsForm(const WzString& untranslatedTitle);
	bool displayOptionsFormSection(const WzString& sectionId);
	void positionCurrentOptionsForm();
	void updateSectionSwitcher();
	void ensureFormCreated(size_t idx);
	void applySearch(const WzString& filter);
	int32_t railWidth();
	/// Moves the help to the option pointed at or focused, and between a card and a strip as the room beside the
	/// anchor changes
	void updateHelp();
	int32_t helpStripHeight();
private:
	struct OptionsFormDetails
	{
		Modes mode;
		WzString untranslatedTitle;
		CreateOptionsFormFunc createFormFunc;
		std::shared_ptr<OptionsForm> optionsForm;
		std::shared_ptr<WIDGET> railItem;
	};
	std::vector<OptionsFormDetails> optionsForms;
	std::vector<std::shared_ptr<WIDGET>> railItemWidgets;
	optional<size_t> currentOptionsForm = nullopt;
	std::shared_ptr<WIDGET> headerBar;
	std::shared_ptr<WIDGET> optionsFormSectionSwitcher;
	std::shared_ptr<MenuSearchField> search;
	WzString searchFilter;
	WzString markedSectionId;
	/// The section a jump went to, kept marked until the list scrolls (the last sections may not reach the top)
	WzString jumpedSectionId;
	uint32_t jumpedScrollPos = 0;
	uint32_t laidOutSkinGeneration = UINT32_MAX;
	bool headerBarExternal = false;
	bool hudFramed = false;
	std::shared_ptr<OptionsHelpCard> helpCard;
	std::function<WzRect()> helpAnchor;
	bool helpStrip = false;
};

std::shared_ptr<OptionsBrowserForm> createOptionsBrowser(bool inGame);
