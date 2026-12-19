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

#ifndef __INCLUDED_SRC_TITLEUI_PROFILE_PROFILEWIDGETS_H__
#define __INCLUDED_SRC_TITLEUI_PROFILE_PROFILEWIDGETS_H__

/**
 * The parts of the profile screens and the player card: a player's mark (drawn once it's derived, a dashed
 * placeholder until then), the mark tiles to pick from, the profile's summary card, stat tiles, the star rows,
 * recent games, notices, the backup drop zone and the chosen file's row.
 */

#include "lib/framework/identity.h"

#include "src/multistat.h"
#include "src/profiles.h"
#include "src/titleui/menu/menuwidgets.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class MenuButton;

/// A length at the Regular size, scaled for the skin's size
int profileScaled(const MenuSkin &skin, int value);
/// The colors of the stars' and the medal's tiers (1 gold, 2 silver, 3 bronze)
PIELIGHT profileTierColor(uint8_t tier);
PlayerStatsRank profileRank(const ProfileStats &stats);
/// A star of tier 1 to 3 in \p rect (a dot for 0). The Classic skin draws the original images, the Modern skin an icon
void profileDrawRankStar(MenuSkin &skin, const WzRect &rect, uint8_t tier);
/// The medal of tier 1 to 3 in \p rect (a dot for 0), as the skin draws it
void profileDrawRankMedal(MenuSkin &skin, const WzRect &rect, uint8_t tier);
/// The mark of a new player in \p rect, as the skin draws it
void profileDrawNewPlayer(MenuSkin &skin, const WzRect &rect);
/// Stars for kills, games played and wins (a dot where none is earned), then the medal, or a sprout for a new
/// player, \p size high from (x, y). Returns the width drawn
int profileDrawRank(MenuSkin &skin, const PlayerStatsRank &rank, int x, int y, int size);
/// "14 Mar 2025", or without the year "21 Nov"
std::string profileFormatDate(int64_t epoch, bool withYear = true);
WzString profileText(const std::string &utf8);

/// A player's mark, square and centered, or the placeholder until it's derived (or with no ID)
class ProfileMarkView : public WIDGET
{
public:
	static std::shared_ptr<ProfileMarkView> make();
	void setMark(const IdentityId &id, bool keep = true);
	void clearMark();
	void display(int xOffset, int yOffset) override;

private:
	IdentityId id;
	bool keep = true;
};

/// A mark to pick: its mark over a caption (the ID's fingerprint, or a name), a pin at the top right and
/// a check at the top left when it's the chosen one
class ProfileMarkTile : public MenuControl
{
public:
	static std::shared_ptr<ProfileMarkTile> make(const IdentityId &id);
	const IdentityId &id() const { return markId; }
	/// The caption: a name, or empty for the ID's fingerprint (once derived)
	void setCaption(const WzString &caption);
	void setPinned(bool value) { pinned = value; }
	bool isPinned() const { return pinned; }
	void setOnPin(const std::function<void (ProfileMarkTile &)> &handler) { onPin = handler; }
	/// The pin's rectangle, in screen coordinates
	WzRect pinScreenRect() const;
	std::string captionText() const;

	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Card; }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	WzRect pinRect() const;
	IdentityId markId;
	MenuText caption{MenuFont::Mono};
	bool fingerprintCaption = true;
	bool pinned = false;
	std::function<void (ProfileMarkTile &)> onPin;
};

/// Mark tiles in columns (two to four, as the width allows)
class ProfileMarkGrid : public WIDGET
{
public:
	static std::shared_ptr<ProfileMarkGrid> make();
	void setTiles(const std::vector<std::shared_ptr<ProfileMarkTile>> &tiles);
	const std::vector<std::shared_ptr<ProfileMarkTile>> &tiles() const { return items; }
	int columns() const;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	void layOut();
	std::vector<std::shared_ptr<ProfileMarkTile>> items;
};

/// A pane's heading: a title and a line under it, and at the right a note and a button
class ProfilePaneHeader : public WIDGET
{
public:
	static std::shared_ptr<ProfilePaneHeader> make(const WzString &title, const WzString &subtitle);
	void setTitle(const WzString &title) { titleText.setText(title); }
	void setNote(const WzString &note) { noteText.setText(note); }
	void setButton(const std::shared_ptr<MenuButton> &button);
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	MenuText titleText{MenuFont::RowValue};
	MenuText subtitleText{MenuFont::Small};
	MenuText noteText{MenuFont::Body};
	std::shared_ptr<MenuButton> button;
};

/// "Your profile": the mark, the name and up to two lines under it, the stars, and under a divider either how the
/// name shows in a lobby or a note with a button
class ProfileSummaryCard : public WIDGET
{
public:
	static std::shared_ptr<ProfileSummaryCard> make();
	void setMark(const IdentityId &id, bool keep = true);
	void setName(const WzString &name);
	/// "Fingerprint" and the fingerprint (once derived), on the first line
	void setShowsFingerprint(bool value) { showsFingerprint = value; }
	void setLine(const WzString &line) { lineText.setText(line); }
	void setRank(const nonstd::optional<PlayerStatsRank> &value) { rank = value; }
	void setShowsLobbyPreview(bool value) { showsLobbyPreview = value; }
	void setFooter(const WzString &text, const std::shared_ptr<MenuButton> &button);
	std::string fingerprintText() const;

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	int markSize() const;
	int textHeight() const;
	int headHeight() const;
	IdentityId id;
	bool keep = true;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText nameText{MenuFont::Title};
	int nameFitWidth = -1; ///< the width nameText's face was chosen for
	MenuText fingerprintLabel{MenuFont::Small};
	MenuText fingerprintValue{MenuFont::Mono};
	MenuText lineText{MenuFont::Small};
	MenuText previewName{MenuFont::BodyBold};
	MenuText previewNote{MenuFont::Small};
	nonstd::optional<PlayerStatsRank> rank;
	bool showsFingerprint = true;
	bool showsLobbyPreview = false;
	std::shared_ptr<MenuParagraph> footerText;
	std::shared_ptr<MenuButton> footerButton;
};

/// Numbers over their labels, each in a well (games, wins, losses, kills, won)
class ProfileStatTiles : public WIDGET
{
public:
	static std::shared_ptr<ProfileStatTiles> make();
	void setStats(uint32_t played, uint32_t wins, uint32_t losses, uint32_t kills, bool withRate);
	std::vector<std::string> values() const;
	void display(int xOffset, int yOffset) override;
	int32_t idealHeight() override;

private:
	struct Tile
	{
		MenuText value{MenuFont::Title};
		MenuText label{MenuFont::Small};
	};
	std::vector<Tile> tiles;
};

/// What each star and the medal is for, and the tier earned
class ProfileRankRows : public WIDGET
{
public:
	static std::shared_ptr<ProfileRankRows> make();
	void setStats(uint32_t played, uint32_t wins, uint32_t losses, uint32_t kills);
	void display(int xOffset, int yOffset) override;
	int32_t idealHeight() override;

private:
	struct Row
	{
		uint8_t tier = 0;
		bool medal = false;
		MenuText name{MenuFont::Body};
		MenuText value{MenuFont::BodyBold};
		MenuText note{MenuFont::Small};
	};
	int rowHeight() const;
	std::vector<Row> rows;
};

/// The player's newest games: the date, the map, the teams and the result
class ProfileRecentGames : public WIDGET
{
public:
	static std::shared_ptr<ProfileRecentGames> make();
	void setGames(const IdentityId &me, size_t limit);
	size_t count() const { return rows.size(); }
	void display(int xOffset, int yOffset) override;
	int32_t idealHeight() override;

private:
	struct Row
	{
		MenuText date{MenuFont::Body};
		MenuText map{MenuFont::BodyBold};
		MenuText teams{MenuFont::Body};
		MenuText result{MenuFont::BodyBold};
		PIELIGHT resultColour;
	};
	int rowHeight() const;
	MenuText label{MenuFont::Eyebrow};
	MenuText none{MenuFont::Small};
	std::vector<Row> rows;
};

/// A notice in a tinted card: an icon, a bold lead and the rest of the text after it (on the same line where it
/// fits), or under it when \p stacked
class ProfileNotice : public WIDGET
{
public:
	static std::shared_ptr<ProfileNotice> make(MenuTone tone, MenuIcon icon, const WzString &lead, const WzString &text, bool stacked);
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	void layOut();
	MenuTone tone = MenuTone::Accent;
	MenuIcon icon = MenuIcon::Info;
	bool stacked = false;
	bool inline_ = false;
	MenuText lead{MenuFont::BodyBold};
	std::shared_ptr<MenuParagraph> body;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

/// Short points with an icon each (ex. about backups)
class ProfileBullets : public WIDGET
{
public:
	static std::shared_ptr<ProfileBullets> make();
	void addBullet(MenuIcon icon, const WzString &text);
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	void layOut();
	std::vector<MenuIcon> icons;
	std::vector<std::shared_ptr<MenuParagraph>> paragraphs;
};

/// Where to drop a backup, with Choose a file... (a dashed frame that fills the pane)
class ProfileDropZone : public WIDGET
{
public:
	static std::shared_ptr<ProfileDropZone> make(const std::function<void ()> &onChoose);
	const std::shared_ptr<MenuButton> &chooseButton() const { return button; }
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	int contentHeight() const;
	MenuText title{MenuFont::RowValue};
	MenuText orText{MenuFont::Small};
	std::shared_ptr<MenuButton> button;
};

/// The chosen backup: its file name, when it was saved and where, and Choose another...
class ProfileFileRow : public WIDGET
{
public:
	static std::shared_ptr<ProfileFileRow> make(const WzString &fileName, const WzString &detail, const std::function<void ()> &onChoose);
	const std::shared_ptr<MenuButton> &chooseButton() const { return button; }
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	MenuText name{MenuFont::BodyBold};
	MenuText detail{MenuFont::Small};
	std::shared_ptr<MenuButton> button;
};

/// A mark beside a name and lines under it, large (the welcome screen, a backup's preview)
class ProfileHero : public WIDGET
{
public:
	static std::shared_ptr<ProfileHero> make();
	void setMark(const IdentityId &id, bool keep = true);
	void setName(const WzString &name) { nameText.setText(name); }
	void setLines(const std::vector<WzString> &lines);
	void setRank(const nonstd::optional<PlayerStatsRank> &value) { rank = value; }
	/// Buttons under the text
	void setButtons(const std::vector<std::shared_ptr<MenuButton>> &buttons);
	WzRect markScreenRect() const;

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

private:
	int markSize() const;
	int textHeight();
	IdentityId id;
	bool keep = true;
	MenuText nameText{MenuFont::Title};
	std::vector<std::unique_ptr<MenuText>> lines;
	nonstd::optional<PlayerStatsRank> rank;
	std::vector<std::shared_ptr<MenuButton>> buttons;
};

/// Your profile at the top of the Multiplayer options: your mark, name, fingerprint and stars, and a button that opens
/// Your profile (or the setup, when there's no profile yet). It follows the profile as it changes
class ProfileOptionsCard : public WIDGET
{
public:
	static std::shared_ptr<ProfileOptionsCard> make(const std::function<void ()> &onEdit);

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	void initialize(const std::function<void ()> &onEdit);
	/// Takes the profile's name, mark and rank, if they changed
	void follow();
	int markSize() const;
	int pad() const;
	bool followed = false; ///< whether the texts show the profile (or that there's none) yet
	bool hasProfile = false;
	std::string shownName;
	IdentityId id;
	nonstd::optional<PlayerStatsRank> rank;
	MenuText nameText{MenuFont::RowValue};
	MenuText fingerprintLabel{MenuFont::Small};
	MenuText fingerprintValue{MenuFont::Mono};
	MenuText separator{MenuFont::Small};
	MenuText noteText{MenuFont::Small};
	std::shared_ptr<MenuButton> button;
};

#endif // __INCLUDED_SRC_TITLEUI_PROFILE_PROFILEWIDGETS_H__
