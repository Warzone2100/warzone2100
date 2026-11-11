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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYCARDS_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYCARDS_H__

/**
 * The lobby's map card (the map's picture with each start in its player's color, its name and size, and Change map)
 * and its rules cards: the host's setup (game name, password, and before hosting starts the Advanced hosting choices)
 * and the game's options (scavengers, bases, power, technology, alliances, structure limits).
 *
 * The host changes options with segments and chips. Everyone else sees the values.
 */

#include "lobbymodel.h"

#include "src/titleui/menu/menuwidgets.h"

#include <functional>
#include <memory>
#include <vector>

namespace gfx_api { struct texture; }
class MenuFadeScrollList;
class MenuRow;
class LobbyTextField;

/// What the cards' buttons do that the screen handles
struct LobbyCardActions
{
	std::function<void ()> changeMap;
	std::function<void ()> openLimits;
	std::function<void ()> openHostOptions;
	std::function<void (bool spectator)> setHostRole;
	std::function<void (BLIND_MODE mode)> setBlindMode;
};

class LobbyMapCard : public WIDGET
{
public:
	enum class Form : uint8_t
	{
		Large,     ///< the picture above the name
		Thumbnail, ///< a small picture beside the name (the chat beside the players)
	};
	static std::shared_ptr<LobbyMapCard> make(const LobbyCardActions &actions);
	~LobbyMapCard() override;

	void setForm(Form value);
	Form form() const { return currentForm; }
	void update(const LobbyView &view);

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

	/// The picture's rectangle and the button's, for tests (screen coordinates)
	std::vector<std::pair<std::string, WzRect>> parts() const;

private:
	void initialize(const LobbyCardActions &actions);
	void layOut();
	void refreshTexture();
	WzRect pictureArea() const;
	WzRect pictureRect(const WzRect &area) const;

	LobbyCardActions actions;
	std::shared_ptr<MenuButton> changeButton;
	MenuText nameText{MenuFont::Primary};
	MenuText detailText{MenuFont::RowSub};
	MenuText unknownText{MenuFont::Title};
	MenuText numberText{MenuFont::Badge};
	Form currentForm = Form::Large;
	bool buttonBeside = false; ///< (Thumbnail) the button at the card's right, when the card is too short for it under the name
	std::unique_ptr<gfx_api::texture> texture;
	unsigned textureWidth = 0;
	unsigned textureHeight = 0;
	uint32_t textureGeneration = UINT32_MAX;
	/// Each start's marker: its color, or -1 for an empty slot (-2: no player has the start)
	std::array<int, MAX_PLAYERS> markers;
	bool canChangeMap = false;
	WzString shownName;
	WzString shownDetail;
	uint32_t skinGeneration = UINT32_MAX;
};

/// A value at the right of a row, with a lock before it if the host has fixed it
class LobbyValueLabel : public WIDGET
{
public:
	static std::shared_ptr<LobbyValueLabel> make();
	void setText(const WzString &text);
	void setLocked(bool value) { locked = value; }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	MenuText text{MenuFont::BodyBold};
	bool locked = false;
};

class LobbyRulesCard : public WIDGET
{
public:
	enum class Part : uint8_t
	{
		Setup,   ///< the host's game name, password and Advanced hosting
		Options, ///< the game's options
		Both,    ///< one after the other (the Compact layout's tab)
	};
	static std::shared_ptr<LobbyRulesCard> make(Part part, const LobbyCardActions &actions);

	/// Shows the view (lays out its rows again only when which rows show changes)
	void update(const LobbyView &view);
	/// Whether the part has anything to show for the view (ex. the setup is the host's only)
	static bool shows(Part part, const LobbyView &view);

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

	const std::shared_ptr<MenuFadeScrollList> &rows() const { return list; }
	/// Opens the Advanced hosting popover under its Edit, if the card shows it
	bool openAdvancedHosting();

private:
	void initialize(Part part, const LobbyCardActions &actions);
	void rebuild(const LobbyView &view);
	void refresh(const LobbyView &view);
	void fitControls();
	void chooseBlindMode(size_t index);
	void openAdvancedHosting(WIDGET &anchor);
	std::shared_ptr<MenuRow> addRow(const WzString &label, const std::shared_ptr<WIDGET> &control);
	void addOption(int kind, const WzString &label, const std::vector<int> &values, const LobbyView &view, bool asMenu);
	void addLimits(const LobbyView &view);
	void addMatchOptions(const LobbyView &view);
	void openValues(size_t index, WIDGET &anchor);
	void openMatchOptions(WIDGET &anchor);
	std::weak_ptr<LobbyRulesCard> weakSelf();
	/// The title over the card, with the gear for the match options at its right (not over the setup's card)
	int headerHeight() const;
	/// The title's line in the header
	int titleHeight() const;

	Part part = Part::Options;
	LobbyCardActions actions;
	std::shared_ptr<MenuFadeScrollList> list;
	std::string builtFor;           ///< which rows show (rebuilt when it changes)
	LobbyView shown;

	std::shared_ptr<LobbyTextField> nameField;
	std::shared_ptr<LobbyTextField> passwordField;
	std::shared_ptr<MenuRow> advancedRow;                ///< the host role and blind mode, with Edit
	std::shared_ptr<MenuChip> advancedEdit;
	std::weak_ptr<MenuChoiceBar> advancedRoleBar;        ///< in the Advanced hosting popover, while it's open
	std::weak_ptr<MenuChoiceBar> advancedBlindBar;

	struct OptionRow
	{
		int kind = 0;                           ///< which option (LobbyOptionKind)
		std::vector<int> values;
		std::shared_ptr<MenuRow> row;
		std::shared_ptr<MenuChoiceBar> bar;     ///< the host's segments
		std::shared_ptr<MenuChip> chip;         ///< the host's menu (an option with long names, or segments that don't fit)
		bool barShown = true;                   ///< whether the row shows the segments rather than the menu
		std::shared_ptr<LobbyValueLabel> value; ///< everyone else's
	};
	std::vector<OptionRow> options;
	std::shared_ptr<MenuChip> limitsChip;
	std::shared_ptr<LobbyValueLabel> limitsValue;
	MenuText headerTitle{MenuFont::Eyebrow};
	bool tightTitle = false; ///< the title just over the card (before hosting starts)
	int laidOutHeader = -1;
	std::shared_ptr<MenuControl> gearButton; ///< opens the match options (randomize, stars), for who may use them
};

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYCARDS_H__
