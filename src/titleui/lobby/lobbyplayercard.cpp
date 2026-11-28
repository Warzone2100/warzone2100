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

#include "lobbyplayercard.h"
#include "lobbymenus.h"

#include "lib/framework/wzapp.h"

#include "src/identitymarks.h"
#include "src/knownplayers.h"
#include "src/multistat.h"
#include "src/titleui/menu/menulayout.h"
#include "src/titleui/profile/profilewidgets.h"

#include <algorithm>
#include <chrono>

static int scaled(int value)
{
	return profileScaled(currentMenuSkin(), value);
}

static WzString text(const std::string &utf8)
{
	return WzString::fromUtf8(utf8);
}

static WzRect localRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}
// MARK: - The header

/// Where the player ID is drawn: the whole ID as its tip, when it's cut to fit
class PlayerCardIdTip : public WIDGET
{
public:
	std::string getTip() override { return tip; }
	std::string tip;
};

/// The mark beside the name and its badge, the fingerprint, and the player ID (with a check when this client verified
/// it) and its copy button
class PlayerCardHeader : public WIDGET
{
public:
	explicit PlayerCardHeader(const LobbySlotView &row)
		: markId(row.markId), verified(row.you || !row.markId.empty()), id(row.markId.empty() ? std::string() : identityIdText(row.markId))
	{
		name.setText(row.name);
		if (row.host)
		{
			badge.setText(text(row.spectator ? _("Spectator host") : _("Host")));
		}
		else if (row.admin)
		{
			badge.setText(text(_("Admin")));
			tone = MenuTone::Gold;
		}
		// TRANSLATORS: before a player's fingerprint ("JVLW BBYM DJXQ") on their card
		fingerprintLabel.setText(text(_("Fingerprint:")));
		// TRANSLATORS: before a player's ID on their card
		idLabel.setText(text(_("ID:")));
		idValue.setText(text(id));
		if (markId.empty())
		{
			notVerified.setText(text(_("Identity not verified by your game yet")));
		}
	}

	void initialize()
	{
		if (id.empty())
		{
			return;
		}
		idTip = std::make_shared<PlayerCardIdTip>();
		attach(idTip);
		copy = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Copy);
		copy->setTip(_("Copy player ID"));
		const std::string copied = id;
		copy->setOnClick([copied](MenuControl &button) {
			wzSetClipboardText(copied.c_str());
			static_cast<MenuButton &>(button).setIcon(MenuIcon::Check);
		});
		attach(copy);
	}

	/// Wide enough for the whole ID
	int32_t idealWidth() override
	{
		if (id.empty())
		{
			return 0;
		}
		MenuSkin &skin = currentMenuSkin();
		return idValueX() + idValue.naturalWidth(skin) + skin.metrics().gap / 2 + copySize();
	}

	int32_t idealHeight() override
	{
		// The copy button is taller than the ID line, so leave room for it above and below the text
		return std::max(markSize(), textHeight() + 2 * std::max(0, (copySize() - idLineHeight()) / 2));
	}

	void geometryChanged() override
	{
		if (!copy)
		{
			return;
		}
		MenuSkin &skin = currentMenuSkin();
		const int s = copySize();
		const int idTop = idLineTop();
		copy->setGeometry(width() - s, idTop + (idLineHeight() - s) / 2, s, s);
		const int valueX = idValueX();
		const int valueW = std::max(0, copy->x() - skin.metrics().gap / 2 - valueX);
		idTip->setGeometry(valueX, idTop, valueW, idLineHeight());
		idTip->tip = idValue.naturalWidth(skin) > valueW ? id : std::string();
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const int size = markSize();
		drawIdentityMark(markId.empty() ? nullptr : &markId, rect.x(), rect.y() + (rect.height() - size) / 2, size, false);
		if (fingerprint.empty() && !markId.empty())
		{
			if (auto value = identityMarkFingerprint(markId, false))
			{
				fingerprint.setText(text(value.value()));
			}
		}
		const int x = rect.x() + textLeft();
		const int w = std::max(0, rect.right() - x);
		const int nameH = name.lineSize(skin);
		int y = rect.y() + textTop();
		const int nameW = std::min(name.naturalWidth(skin), w);
		name.drawLeft(skin, WzRect(x, y, nameW, nameH), c.text);
		if (!badge.empty())
		{
			const WzSize badgeSize = MenuBadge::sizeFor(badge, skin);
			if (x + nameW + m.gap / 2 + badgeSize.width() <= rect.right())
			{
				MenuBadge::draw(badge, tone, WzRect(x + nameW + m.gap / 2, y + (nameH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
			}
		}
		y += nameH + lineGap();
		if (markId.empty())
		{
			notVerified.drawLeft(skin, WzRect(x, y, w, notVerified.lineSize(skin)), c.label);
			return;
		}
		const int lineH = fingerprintLabel.lineSize(skin);
		const int labelW = fingerprintLabel.naturalWidth(skin);
		fingerprintLabel.drawLeft(skin, WzRect(x, y, labelW, lineH), c.label);
		fingerprint.drawLeft(skin, WzRect(x + labelW + scaled(5), y, std::max(0, w - labelW - scaled(5)), lineH), c.text2);
		y = rect.y() + idLineTop();
		const int idH = idLineHeight();
		idLabel.drawLeft(skin, WzRect(x, y, idLabel.naturalWidth(skin), idH), c.label);
		if (verified)
		{
			const int icon = m.smallIconSize * 3 / 4;
			skin.drawIcon(MenuIcon::Check, WzRect(x + idLabel.naturalWidth(skin) + scaled(4), y + (idH - icon) / 2, icon, icon), c.good);
		}
		const int valueX = rect.x() + idValueX();
		const int right = copy ? rect.x() + copy->x() - m.gap / 2 : rect.right();
		idValue.drawLeft(skin, WzRect(valueX, y, std::max(0, right - valueX), idH), c.text2);
	}

private:
	int markSize() const { return scaled(64); }
	int lineGap() const { return scaled(5); }
	int copySize() const { return copy ? currentMenuSkin().metrics().minTouchHeight : 0; }
	int textLeft() const { return markSize() + currentMenuSkin().metrics().gap + scaled(2); }
	int idLineHeight() { return idValue.lineSize(currentMenuSkin()); }
	/// The name, then the fingerprint and the ID (or the note that the identity isn't verified)
	int textHeight()
	{
		MenuSkin &skin = currentMenuSkin();
		const int nameH = name.lineSize(skin) + lineGap();
		if (markId.empty())
		{
			return nameH + notVerified.lineSize(skin);
		}
		return nameH + fingerprintLabel.lineSize(skin) + lineGap() + idLineHeight();
	}
	int textTop() { return std::max(0, (height() - textHeight()) / 2); }
	int idLineTop() { return textTop() + textHeight() - idLineHeight(); }
	int idValueX()
	{
		MenuSkin &skin = currentMenuSkin();
		const int icon = verified ? skin.metrics().smallIconSize * 3 / 4 + scaled(4) : 0;
		return textLeft() + idLabel.naturalWidth(skin) + icon + scaled(5);
	}

	IdentityId markId;
	bool verified = false;
	std::string id;
	MenuText name{MenuFont::RowValue};
	MenuText badge{MenuFont::Badge};
	MenuTone tone = MenuTone::Accent;
	MenuText notVerified{MenuFont::Small};
	MenuText fingerprintLabel{MenuFont::Small};
	MenuText fingerprint{MenuFont::Mono};
	MenuText idLabel{MenuFont::Small};
	MenuText idValue{MenuFont::Mono};
	std::shared_ptr<PlayerCardIdTip> idTip;
	std::shared_ptr<MenuButton> copy;
};

/// Room between the card's parts, as the sections have above their labels
class PlayerCardGap : public WIDGET
{
public:
	explicit PlayerCardGap(int regular) : regularHeight(regular)
	{
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override { return scaled(regularHeight); }
	void display(int, int) override {}

private:
	int regularHeight = 12;
};

/// A section's label, in line with the card's other parts (a menu's section labels sit in by a row's padding)
class PlayerCardSection : public WIDGET
{
public:
	explicit PlayerCardSection(const WzString &labelText, bool checked = false) : check(checked)
	{
		label.setText(labelText);
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return skin.metrics().sectionGap + label.lineSize(skin) + scaled(6);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const int lineH = label.lineSize(skin);
		const int top = rect.bottom() - scaled(6) - lineH;
		const int labelW = std::min(label.naturalWidth(skin), rect.width());
		label.drawLeft(skin, WzRect(rect.x(), top, labelW, lineH), skin.colors().label);
		if (check)
		{
			const int icon = skin.metrics().smallIconSize * 3 / 4;
			skin.drawIcon(MenuIcon::Check, WzRect(rect.x() + labelW + scaled(5), top + (lineH - icon) / 2, icon, icon), skin.colors().good);
		}
	}

private:
	bool check = false;
	MenuText label{MenuFont::Eyebrow};
};

// MARK: - A changed mark

/// A warning that this computer first saw the player's old ID carried on by another ID, with that ID's mark
class PlayerCardLinkNote : public WIDGET
{
public:
	explicit PlayerCardLinkNote(const IdentityId &firstId) : markId(firstId)
	{
		label.setText(text(_("Their old ID was first seen with another mark:")));
		setTransparentToMouse(true);
	}

	int32_t idealHeight() override
	{
		return scaled(36);
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		skin.drawCard(rect, menuWithAlpha(c.gold, 28), menuWithAlpha(c.gold, 90));
		const int icon = m.smallIconSize * 7 / 8;
		int x = rect.x() + m.rowPadX;
		skin.drawIcon(MenuIcon::Warning, WzRect(x, rect.y() + (rect.height() - icon) / 2, icon, icon), c.gold);
		x += icon + m.gap;
		const int labelW = std::min(label.naturalWidth(skin), std::max(0, rect.right() - x - scaled(30)));
		label.drawLeft(skin, WzRect(x, rect.y(), labelW, rect.height()), c.text2);
		const int mark = scaled(22);
		drawIdentityMark(&markId, x + labelW + scaled(8), rect.y() + (rect.height() - mark) / 2, mark, false);
	}

private:
	IdentityId markId;
	MenuText label{MenuFont::Small};
};

// MARK: - What this computer saw

/// Labeled rows: a label, a bold value and a note after it
class PlayerCardFacts : public WIDGET
{
public:
	void addRow(const std::string &label, const std::string &value, const std::string &note)
	{
		rows.emplace_back();
		rows.back().label.setText(text(label));
		rows.back().value.setText(text(value));
		rows.back().note.setText(text(note));
	}
	bool empty() const { return rows.empty(); }

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return static_cast<int>(rows.size()) * (rows.empty() ? 0 : rows.front().value.lineSize(skin) + scaled(2));
	}

	void display(int xOffset, int yOffset) override
	{
		if (rows.empty())
		{
			return;
		}
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		int labelW = 0;
		int valueW = 0;
		for (auto &row : rows)
		{
			labelW = std::max(labelW, row.label.naturalWidth(skin));
			valueW = std::max(valueW, row.value.naturalWidth(skin));
		}
		labelW = std::min(labelW, rect.width() / 3);
		const int h = rows.front().value.lineSize(skin) + scaled(2);
		int y = rect.y();
		for (auto &row : rows)
		{
			row.label.drawLeft(skin, WzRect(rect.x(), y, labelW, h), c.text2);
			const int valueX = rect.x() + labelW + m.gap;
			const int w = std::min(row.value.naturalWidth(skin), std::max(0, rect.right() - valueX));
			row.value.drawLeft(skin, WzRect(valueX, y, w, h), c.text);
			const int noteX = valueX + w + m.gap * 2 / 3;
			row.note.drawLeft(skin, WzRect(noteX, y, std::max(0, rect.right() - noteX), h), c.text2);
			y += h;
		}
	}

private:
	struct Row
	{
		MenuText label{MenuFont::Small};
		MenuText value{MenuFont::SmallBold};
		MenuText note{MenuFont::Small};
	};
	std::vector<Row> rows;
};

static std::string gamesText(uint32_t games)
{
	// TRANSLATORS: a number of games, on the player card
	return astringf(npgettext("player card", "%u game", "%u games", games), games);
}

/// "you won 2, lost 1": from your side, so in games against them their losses are your wins
static std::string recordText(uint32_t won, uint32_t lost)
{
	if (won + lost == 0)
	{
		return std::string();
	}
	// TRANSLATORS: your results in games with or against a player, on their card
	return astringf(_("you won %u, lost %u"), won, lost);
}

/// A note in a well, ex. for a player your game hasn't seen before
class PlayerCardEmpty : public WIDGET
{
public:
	explicit PlayerCardEmpty(const WzString &message)
	{
		note.setText(message);
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override
	{
		return note.lineSize(currentMenuSkin()) + scaled(18);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		skin.drawCard(rect, skin.colors().well, skin.colors().well);
		note.drawCentered(skin, WzRect(rect.x() + scaled(6), rect.y(), std::max(0, rect.width() - scaled(12)), rect.height()), skin.colors().text2);
	}

private:
	MenuText note{MenuFont::Small};
};

// MARK: - What they report

static const char *tierName(uint8_t tier)
{
	switch (tier)
	{
	case 1: return _("Gold");
	case 2: return _("Silver");
	case 3: return _("Bronze");
	default: break;
	}
	return _("None yet");
}

/// Their games, wins and losses on one line (not kills), then the ranks they earned as chips
class PlayerCardReported : public WIDGET
{
public:
	explicit PlayerCardReported(const PLAYERSTATS &stats)
	{
		// TRANSLATORS: numbers a player's game reports, on their card
		const std::string wins = astringf(npgettext("player card", "%u win", "%u wins", stats.wins), stats.wins);
		const std::string losses = astringf(npgettext("player card", "%u loss", "%u losses", stats.losses), stats.losses);
		line.setText(text(gamesText(stats.played) + " · " + wins + " · " + losses));
		const PlayerStatsRank rank = getPlayerStatsRank(stats);
		const char *const names[] = {N_("Kills"), N_("Games"), N_("Wins")};
		// (only the ranks earned)
		for (size_t i = 0; i < 3; ++i)
		{
			if (rank.stars[i] != 0)
			{
				addChip(gettext(names[i]), rank.stars[i], false);
			}
		}
		if (rank.medal != 0)
		{
			addChip(_("Medal"), rank.medal, true);
		}
		setTransparentToMouse(true);
	}

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return line.lineSize(skin) + (chips.empty() ? 0 : scaled(4) + chipRows() * (chipHeight() + scaled(4)) - scaled(4));
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const int lineH = line.lineSize(skin);
		line.drawLeft(skin, WzRect(rect.x(), rect.y(), rect.width(), lineH), c.text2);
		const int h = chipHeight();
		const int icon = std::max(8, skin.metrics().smallIconSize * 3 / 4);
		int x = rect.x();
		int y = rect.y() + lineH + scaled(4);
		for (auto &chip : chips)
		{
			const int w = chipWidth(chip);
			if (x > rect.x() && x + w > rect.right())
			{
				x = rect.x();
				y += h + scaled(4);
			}
			const WzRect chipRect(x, y, w, h);
			skin.drawCard(chipRect, menuWithAlpha(c.well, 120), c.divider);
			int cx = x + scaled(7);
			const WzRect iconRect(cx, y + (h - icon) / 2, icon, icon);
			if (chip.medal)
			{
				profileDrawRankMedal(skin, iconRect, chip.tier);
			}
			else
			{
				profileDrawRankStar(skin, iconRect, chip.tier);
			}
			cx += icon + scaled(4);
			const int nameW = chip.name.naturalWidth(skin);
			chip.name.drawLeft(skin, WzRect(cx, y, nameW, h), c.text2);
			cx += nameW + scaled(4);
			chip.tierText.drawLeft(skin, WzRect(cx, y, chip.tierText.naturalWidth(skin), h), c.text);
			x += w + scaled(4);
		}
	}

private:
	struct Chip
	{
		uint8_t tier = 0;
		bool medal = false;
		MenuText name{MenuFont::Small};
		MenuText tierText{MenuFont::SmallBold};
	};

	void addChip(const char *name, uint8_t tier, bool medal)
	{
		chips.emplace_back();
		chips.back().tier = tier;
		chips.back().medal = medal;
		chips.back().name.setText(text(name));
		chips.back().tierText.setText(text(tierName(tier)));
	}

	int chipHeight()
	{
		return chips.empty() ? 0 : chips.front().name.lineSize(currentMenuSkin()) + scaled(6);
	}

	int chipWidth(Chip &chip)
	{
		MenuSkin &skin = currentMenuSkin();
		const int icon = std::max(8, skin.metrics().smallIconSize * 3 / 4);
		return scaled(7) + icon + scaled(4) + chip.name.naturalWidth(skin) + scaled(4) + chip.tierText.naturalWidth(skin) + scaled(7);
	}

	int chipRows()
	{
		if (chips.empty())
		{
			return 0;
		}
		const int available = width() > 0 ? width() : INT32_MAX;
		int rows = 1;
		int x = 0;
		for (auto &chip : chips)
		{
			const int w = chipWidth(chip);
			if (x > 0 && x + w > available)
			{
				++rows;
				x = 0;
			}
			x += w + scaled(4);
		}
		return rows;
	}

	MenuText line{MenuFont::Small};
	std::vector<Chip> chips;
};

// MARK: - The card

void lobbyOpenPlayerCard(const LobbySlotView &row, WIDGET &anchor)
{
	// (in Compact, wider than the menus)
	const bool compact = MenuLayout::current().compact();
	auto menu = LobbyMenu::make(compact ? 520 : 392);
	auto header = std::make_shared<PlayerCardHeader>(row);
	header->initialize();
	menu->fitContentWidth(header->idealWidth());
	menu->addWidget(header);
	menu->addWidget(std::make_shared<PlayerCardGap>(12));
	// (two IDs for one old ID: a profile imported twice, or someone passing as them)
	if (!row.you && !row.markId.empty())
	{
		const IdentityId oldId = getMultiStats(row.slot).identity.continuedOldId();
		const auto firstId = oldId.empty() ? nonstd::nullopt : getKnownContinuingId(oldId);
		if (firstId.has_value() && firstId.value() != row.markId)
		{
			menu->addWidget(std::make_shared<PlayerCardLinkNote>(firstId.value()));
		}
	}

	// What your game saw of them, which can be trusted
	const PLAYERSTATS &mine = getMultiStats(selectedPlayer);
	if (!row.you)
	{
		// TRANSLATORS: a section of a player's card, ex. "YOU AND KESTREL"
		const WzString title = text(astringf(_("You and %s"), row.name.toUtf8().c_str())).toUpper();
		auto facts = std::make_shared<PlayerCardFacts>();
		nonstd::optional<KnownPlayerHistory> history;
		if (!row.markId.empty() && !mine.identity.empty())
		{
			history = getKnownPlayerHistory(row.markId, mine.identity.id());
		}
		if (history.has_value())
		{
			if (history->timesMet > 0)
			{
				std::string since;
				if (history->firstSeen.has_value())
				{
					const int64_t first = std::chrono::duration_cast<std::chrono::seconds>(history->firstSeen.value().time_since_epoch()).count();
					// TRANSLATORS: when this computer first saw the player, ex. "since 3 Feb 2025"
					since = astringf(_("since %s"), profileFormatDate(first).c_str());
				}
				// TRANSLATORS: how often this computer met the player, ex. "12 times"
				facts->addRow(_("Met"), astringf(npgettext("player card", "%u time", "%u times", history->timesMet), history->timesMet), since);
			}
			if (history->withMe.played > 0)
			{
				// (on your team, so their results are yours)
				facts->addRow(_("With you"), gamesText(history->withMe.played), recordText(history->withMe.won, history->withMe.lost));
			}
			if (history->againstMe.played > 0)
			{
				facts->addRow(_("Against you"), gamesText(history->againstMe.played), recordText(history->againstMe.lost, history->againstMe.won));
			}
			std::string others;
			for (const auto &name : history->names)
			{
				if (WzString::fromUtf8(name) == row.name)
				{
					continue;
				}
				others += (others.empty() ? "" : ", ") + name;
			}
			if (!others.empty())
			{
				facts->addRow(_("Also seen as"), others, std::string());
			}
		}
		menu->addWidget(std::make_shared<PlayerCardSection>(title, !facts->empty()));
		if (!facts->empty())
		{
			menu->addWidget(facts);
		}
		else
		{
			menu->addWidget(std::make_shared<PlayerCardEmpty>(text(row.markId.empty()
				? _("Your game can't recognize them until it verifies their identity.")
				: _("First time your game has seen them."))));
		}
	}

	// What their game reports, which can't be checked
	if (row.showsStars)
	{
		const PLAYERSTATS &stats = getMultiStats(row.slot);
		menu->addWidget(std::make_shared<PlayerCardSection>(text(row.you ? _("Your stats") : _("They report · not checked")).toUpper()));
		menu->addWidget(std::make_shared<PlayerCardReported>(stats));
	}
	menu->addWidget(std::make_shared<PlayerCardGap>(4));
	menu->open(anchor, false);
}
