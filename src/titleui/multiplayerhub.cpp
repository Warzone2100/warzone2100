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


#include "multiplayerhub.h"
#include "gamebrowsermodel.h"
#include "hubgamepopovers.h"
#include "hubmappreviews.h"
#include "joindialogs.h"
#include "menu/menuframe.h"
#include "menu/menukeyhints.h"
#include "menu/menulayout.h"
#include "menu/menulist.h"
#include "menu/menuwidgets.h"
#include "mainmenu.h"
#include "profile/profilescreen.h"
#include "profile/profilewidgets.h"

#include "lib/framework/gamepad_input.h"
#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/netplay/netplay.h"
#include "lib/widget/editbox.h"
#include "lib/widget/form.h"
#include "lib/widget/popover.h"

#include "../activity.h"
#include "../frontend.h"
#include "../hci.h"
#include "../identitymarks.h"
#include "../multiint.h"
#include "../multijoin_helpers.h"
#include "../multistat.h"
#include "../profiles.h"
#include "../warzoneconfig.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <sstream>
#include <unordered_map>

/// How long a waiting matchmaking room's pulse takes to spread and fade
constexpr uint32_t MATCHMAKING_PULSE_MS = 1600;
/// How long the pointer rests on a game's map or limits before their popover opens
constexpr uint32_t CELL_POPOVER_DELAY_MS = 400;

static int scaled(int regular)
{
	return static_cast<int>(std::lround(regular * currentMenuSkin().metrics().scale));
}

static const WzString &dotSeparator()
{
	static const WzString separator = WzString::fromUtf8(" · ");
	return separator;
}

// MARK: - The table's columns

/// Where each column of the game table goes, for a row's width (in the row's coordinates). Compact: no map or
/// limits columns (a second line under the game's name says them)
struct HubColumns
{
	bool compact = false;
	int lockX = 0;
	int lockW = 0;
	int playersX = 0;
	int playersW = 0;
	int gameX = 0;
	int gameW = 0;
	int mapX = 0;
	int mapW = 0;
	int limitsX = 0;
	int limitsW = 0;
	int actionsX = 0;
	int actionsW = 0;
};

static int rowButtonHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return std::max(m.minTouchHeight, m.chipHeight + scaled(4));
}

/// The rows' Join button's width: the lock and "Join", or "Full"
static int rowJoinWidth()
{
	static int width = 0;
	static uint32_t generation = UINT32_MAX;
	const MenuSkin &skin = currentMenuSkin();
	if (generation != skin.generation())
	{
		const MenuMetrics &m = skin.metrics();
		const iV_fonts font = skin.font(MenuFont::BodyBold);
		const int join = static_cast<int>(iV_GetTextWidth(WzString::fromUtf8(_("Join")), font)) + m.smallIconSize + m.gap * 3 / 4;
		const int full = static_cast<int>(iV_GetTextWidth(WzString::fromUtf8(_("Full")), font));
		width = 2 * m.buttonPadX + std::max(join, full);
		generation = skin.generation();
	}
	return width;
}

static HubColumns hubColumns(int width)
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	HubColumns c;
	c.compact = skin.size() == MenuSize::Compact;
	const int gap = m.rowGap;
	const int pad = m.rowPadX;
	const int buttonH = rowButtonHeight();
	c.lockX = pad;
	c.lockW = m.smallIconSize;
	c.playersX = c.lockX + c.lockW + gap;
	c.playersW = c.compact ? 44 : scaled(60);
	c.actionsW = rowJoinWidth() + m.gap / 2 + buttonH;
	c.actionsX = width - pad - c.actionsW;
	c.gameX = c.playersX + c.playersW + gap;
	const int rest = std::max(0, c.actionsX - gap - c.gameX);
	if (c.compact)
	{
		c.gameW = rest;
		return c;
	}
	// Game 1.5, map 1.4, limits 1.3 of what's left
	const int shared = std::max(0, rest - 2 * gap);
	c.gameW = shared * 150 / 420;
	c.mapW = shared * 140 / 420;
	c.limitsW = std::max(0, shared - c.gameW - c.mapW);
	c.mapX = c.gameX + c.gameW + gap;
	c.limitsX = c.mapX + c.mapW + gap;
	return c;
}

static bool rectInView(const WzRect &rect)
{
	const auto clip = pie_CurrentUIClip();
	return !clip.has_value() || (rect.bottom() > clip->top() && rect.top() < clip->bottom());
}

// MARK: - The header's line: games open now, and the lobby's counts over a recent period

/// A count with its digits grouped, ex. "6,931"
static WzString hubGroupedCount(uint64_t count)
{
	// TRANSLATORS: the separator between groups of three digits in a large number, ex. the comma in "6,931"
	const std::string separator = P_("digit group separator", ",");
	const std::string digits = std::to_string(count);
	std::string grouped;
	for (size_t i = 0; i < digits.size(); ++i)
	{
		if (i > 0 && (digits.size() - i) % 3 == 0)
		{
			grouped += separator;
		}
		grouped += digits[i];
	}
	return WzString::fromUtf8(grouped);
}

/// The lobby's period, ex. "Last 24 h" or "Last 7 days": whole days from 2 days, else whole hours,
/// else minutes under 2 hours, else rounded hours under 2 days and rounded days from there
static WzString hubStatsPeriodLabel(uint64_t seconds)
{
	const uint64_t hour = 3600;
	const uint64_t day = 24 * hour;
	const auto rounded = [seconds](uint64_t unit) { return std::max<uint64_t>(1, (seconds + unit / 2) / unit); };
	unsigned long amount = 0;
	enum class Unit { Minutes, Hours, Days } unit = Unit::Days;
	if (seconds >= 2 * day && seconds % day == 0)
	{
		amount = static_cast<unsigned long>(seconds / day);
	}
	else if (seconds % hour == 0)
	{
		unit = Unit::Hours;
		amount = static_cast<unsigned long>(seconds / hour);
	}
	else if (seconds < 2 * hour)
	{
		unit = Unit::Minutes;
		amount = static_cast<unsigned long>(rounded(60));
	}
	else if (seconds < 2 * day)
	{
		unit = Unit::Hours;
		amount = static_cast<unsigned long>(rounded(hour));
	}
	else
	{
		amount = static_cast<unsigned long>(rounded(day));
	}
	switch (unit)
	{
	// TRANSLATORS: the lobby's counts are over this period, ex. "Last 45 min"
	case Unit::Minutes: return WzString::fromUtf8(astringf(_("Last %lu min"), amount));
	// TRANSLATORS: the lobby's counts are over this period, ex. "Last 24 h"
	case Unit::Hours: return WzString::fromUtf8(astringf(_("Last %lu h"), amount));
	case Unit::Days: break;
	}
	// TRANSLATORS: the lobby's counts are over this period, ex. "Last 7 days"
	return WzString::fromUtf8(astringf(ngettext("Last %lu day", "Last %lu days", amount), amount));
}

class HubStatsLine : public WIDGET
{
public:
	enum class State : uint8_t
	{
		Loading,
		Open,
		Failed,
	};

	void set(State newState, size_t open)
	{
		state = newState;
		count.setText(WzString::fromUtf8(std::to_string(open)));
		switch (state)
		{
		case State::Loading: label.setText(WzString::fromUtf8(_("Loading games…"))); break;
		// TRANSLATORS: after the number of games open on the lobby server now, ex. "37 open now"
		case State::Open: label.setText(WzString::fromUtf8(_("open now"))); break;
		case State::Failed: label.setText(WzString::fromUtf8(_("Lobby server unreachable"))); break;
		}
	}

	/// The lobby's counts over a recent period, shown after the games open now when they fit
	void setLobbyStats(const std::optional<netlobby::LobbyStats> &lobbyStats)
	{
		games.shown = false;
		joins.shown = false;
		if (!lobbyStats)
		{
			return;
		}
		periodLabel = hubStatsPeriodLabel(lobbyStats->period);
		period.setText(periodLabel.toUpper());
		if (lobbyStats->games)
		{
			const uint64_t n = *lobbyStats->games;
			// TRANSLATORS: after the number of games hosted on the lobby server over a period, ex. "1,284 games"
			games.set(n, ngettext("game", "games", static_cast<unsigned long>(std::min<uint64_t>(n, ULONG_MAX))));
		}
		if (lobbyStats->joins)
		{
			const uint64_t n = *lobbyStats->joins;
			// TRANSLATORS: after the number of times players joined games on the lobby server over a period, ex. "6,931 joins"
			joins.set(n, ngettext("join", "joins", static_cast<unsigned long>(std::min<uint64_t>(n, ULONG_MAX))));
		}
	}

	std::string text() const
	{
		std::string result = (state == State::Open ? count.getText().toUtf8() + " " : std::string()) + label.getText().toUtf8();
		if (statsDrawn)
		{
			result += " | " + period.getText().toUtf8();
			for (const Count *counted : {&games, &joins})
			{
				if (counted->shown)
				{
					result += " " + counted->number.getText().toUtf8() + " " + counted->word.getText().toUtf8();
				}
			}
		}
		return result;
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		// The lobby's counts only when the whole line fits
		statsDrawn = hasStats() && contentWidth(true) <= rect.width();
		const int dot = std::max(6, scaled(8));
		int x0 = rect.right() - contentWidth(statsDrawn);
		PIELIGHT dotColour = state == State::Open ? c.good : (state == State::Failed ? c.bad : c.label);
		skin.drawBadge(WzRect(x0, rect.y() + (rect.height() - dot) / 2, dot, dot), state == State::Open ? MenuTone::Good : (state == State::Failed ? MenuTone::Bad : MenuTone::Muted));
		pie_UniTransBoxFill(static_cast<float>(x0 + 2), static_cast<float>(rect.y() + (rect.height() - dot) / 2 + 2), static_cast<float>(x0 + dot - 2), static_cast<float>(rect.y() + (rect.height() + dot) / 2 - 2), dotColour);
		x0 += dot + skin.metrics().gap;
		if (state == State::Open)
		{
			const int w = count.naturalWidth(skin);
			count.drawLeft(skin, WzRect(x0, rect.y(), w, rect.height()), c.text);
			x0 += w + scaled(5);
		}
		const int labelW = statsDrawn ? label.naturalWidth(skin) : rect.right() - x0;
		label.drawLeft(skin, WzRect(x0, rect.y(), labelW, rect.height()), state == State::Failed ? c.bad : c.text2);
		if (!statsDrawn)
		{
			return;
		}
		// A divider, the period, then each count
		x0 += labelW + scaled(14);
		pie_UniTransBoxFill(static_cast<float>(x0), static_cast<float>(rect.y() + scaled(3)), static_cast<float>(x0 + 1), static_cast<float>(rect.bottom() - scaled(3)), c.divider);
		x0 += 1 + scaled(14);
		const int periodW = period.naturalWidth(skin);
		period.drawLeft(skin, WzRect(x0, rect.y(), periodW, rect.height()), c.label);
		x0 += periodW;
		for (Count *counted : {&games, &joins})
		{
			if (!counted->shown)
			{
				continue;
			}
			x0 += scaled(10);
			const int numberW = counted->number.naturalWidth(skin);
			counted->number.drawLeft(skin, WzRect(x0, rect.y(), numberW, rect.height()), c.text);
			x0 += numberW + scaled(5);
			const int wordW = counted->word.naturalWidth(skin);
			counted->word.drawLeft(skin, WzRect(x0, rect.y(), wordW, rect.height()), c.text2);
			x0 += wordW;
		}
	}

	/// The lobby's counts, when the line has no room for them
	std::string getTip() override
	{
		if (!hasStats() || statsDrawn)
		{
			return std::string();
		}
		std::string tip = periodLabel.toUtf8() + ":";
		const char *separator = " ";
		for (const Count *counted : {&games, &joins})
		{
			if (counted->shown)
			{
				tip += separator + counted->number.getText().toUtf8() + " " + counted->word.getText().toUtf8();
				separator = ", ";
			}
		}
		return tip;
	}

	int32_t idealWidth() override { return contentWidth(hasStats()); }
	int32_t idealHeight() override { return label.lineSize(currentMenuSkin()) + scaled(4); }

private:
	struct Count
	{
		MenuText number{MenuFont::BodyBold};
		MenuText word{MenuFont::Body};
		bool shown = false;

		void set(uint64_t n, const char *noun)
		{
			number.setText(hubGroupedCount(n));
			word.setText(WzString::fromUtf8(noun));
			shown = true;
		}
	};

	bool hasStats() const
	{
		return state == State::Open && (games.shown || joins.shown);
	}

	int contentWidth(bool withStats)
	{
		MenuSkin &skin = currentMenuSkin();
		int w = std::max(6, scaled(8)) + skin.metrics().gap + label.naturalWidth(skin);
		if (state == State::Open)
		{
			w += count.naturalWidth(skin) + scaled(5);
		}
		if (withStats)
		{
			w += scaled(14) + 1 + scaled(14) + period.naturalWidth(skin);
			for (Count *counted : {&games, &joins})
			{
				if (counted->shown)
				{
					w += scaled(10) + counted->number.naturalWidth(skin) + scaled(5) + counted->word.naturalWidth(skin);
				}
			}
		}
		return w;
	}

	State state = State::Loading;
	MenuText count{MenuFont::BodyBold};
	MenuText label{MenuFont::Body};
	WzString periodLabel;
	MenuText period{MenuFont::Eyebrow};
	Count games;
	Count joins;
	bool statsDrawn = false; ///< whether the last frame had room for the lobby's counts
};

// MARK: - The player's name and stars

/// The player's card: a click opens Your profile
class HubProfileChip : public MenuControl
{
public:
	void refresh()
	{
		name.setText(WzString::fromUtf8(sPlayer));
		PLAYERSTATS stats;
		loadMultiStats(sPlayer, &stats);
		rank = getPlayerStatsRank(stats);
		setTip(astringf(_("Games played: %u, won: %u, kills: %u"), stats.played, stats.wins, stats.totalKills));
		const Profile *profile = activeProfile();
		markId = profile ? profile->id() : IdentityId();
	}

	/// (the edit button beside it opens Your profile from the keys)
	bool focusable() const override { return false; }

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const WzRect whole(xOffset + x(), yOffset + y(), width(), height());
		// "Playing as:" before the chip, when there's room
		const int captionW = captionWidth();
		if (captionW > 0)
		{
			const int captionH = caption.lineSize(skin);
			caption.drawLeft(skin, WzRect(whole.x(), whole.y() + (whole.height() - captionH) / 2, captionW, captionH), c.label);
		}
		const WzRect rect(whole.x() + captionW, whole.y(), std::max(0, whole.width() - captionW), whole.height());
		// (its border lit under the pointer)
		MenuState shown;
		shown.hover = hover || pressed;
		shown.selected = shown.hover;
		skin.drawCard(rect, shown);
		const int padX = m.rowPadX;
		// the player's mark, then the name over the stars
		const int markSize = markWidth();
		if (!markId.empty())
		{
			drawIdentityMark(&markId, rect.x() + padX * 2 / 3, rect.y() + (rect.height() - markSize) / 2, markSize);
		}
		const int textX = rect.x() + padX + (markId.empty() ? 0 : markSize + padX * 2 / 3);
		const int nameH = name.lineSize(skin);
		const int starSize = std::max(8, m.smallIconSize * 3 / 4);
		const int top = rect.y() + (rect.height() - nameH - starSize - scaled(2)) / 2;
		name.drawLeft(skin, WzRect(textX, top, std::max(0, rect.right() - padX - textX), nameH), c.text);
		profileDrawRank(skin, rank, textX, top + nameH + scaled(2), starSize);
	}

	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int mark = markId.empty() ? 0 : markWidth() + m.rowPadX * 2 / 3;
		return captionWidth() + std::min(2 * m.rowPadX + mark + std::max(name.naturalWidth(skin), scaled(80)), scaled(300));
	}

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return std::max(skin.metrics().buttonHeight, name.lineSize(skin) + skin.metrics().smallIconSize + scaled(10));
	}

	std::string text() const { return name.getText().toUtf8(); }

private:
	int markWidth()
	{
		return std::max(16, idealHeight() - scaled(10));
	}

	int captionWidth()
	{
		if (MenuLayout::current().compact())
		{
			return 0;
		}
		if (caption.empty())
		{
			caption.setText(WzString::fromUtf8(_("Playing as:")));
		}
		return caption.naturalWidth(currentMenuSkin()) + currentMenuSkin().metrics().gap;
	}

	MenuText name{MenuFont::BodyBold};
	MenuText caption{MenuFont::Small};
	PlayerStatsRank rank;
	IdentityId markId;
};

// MARK: - The Filters button

/// A button with the filter icon, its label, and how many filters are on
class HubFiltersButton : public MenuControl
{
public:
	HubFiltersButton()
	{
		label.setText(WzString::fromUtf8(_("Filters")));
	}

	void setCount(int value)
	{
		count = value;
		countText.setText(WzString::fromUtf8(std::to_string(value)));
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const MenuState state = menuState();
		skin.drawButton(rect, MenuButtonKind::Secondary, state);
		const int icon = m.smallIconSize;
		int x0 = rect.x() + m.buttonPadX;
		const PIELIGHT colour = skin.buttonTextColor(MenuButtonKind::Secondary, state);
		skin.drawIcon(MenuIcon::Filter, WzRect(x0, rect.y() + (rect.height() - icon) / 2, icon, icon), colour);
		x0 += icon + m.gap * 3 / 4;
		const int w = label.naturalWidth(skin);
		label.drawLeft(skin, WzRect(x0, rect.y(), w, rect.height()), colour);
		x0 += w + m.gap * 3 / 4;
		if (count > 0)
		{
			const WzSize size = MenuBadge::sizeFor(countText, skin);
			const int bw = std::max(size.width(), size.height());
			MenuBadge::draw(countText, MenuTone::Accent, WzRect(x0, rect.y() + (rect.height() - size.height()) / 2, bw, size.height()), skin);
		}
		drawFocus(rect);
	}

	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		int w = 2 * m.buttonPadX + m.smallIconSize + m.gap * 3 / 4 + label.naturalWidth(skin);
		if (count > 0)
		{
			const WzSize size = MenuBadge::sizeFor(countText, skin);
			w += m.gap * 3 / 4 + std::max(size.width(), size.height());
		}
		return w;
	}

	int32_t idealHeight() override { return currentMenuSkin().metrics().buttonHeight; }

private:
	MenuText label{MenuFont::BodyBold};
	MenuText countText{MenuFont::Badge};
	int count = 0;
};

// MARK: - The lobby's notices

/// The lobby's notices: the second text color, with a lead-in up to a colon in bold
class HubNoticeText : public WIDGET
{
public:
	void setText(const WzString &newText)
	{
		text = newText;
		laidOutWidth = -1;
		layOut();
	}

	void geometryChanged() override
	{
		layOut();
	}

	int32_t idealHeight() override
	{
		layOut();
		return static_cast<int32_t>(std::max<size_t>(1, lineCount)) * lineHeight;
	}

	void display(int xOffset, int yOffset) override
	{
		layOut();
		const MenuColors &c = currentMenuSkin().colors();
		for (auto &run : runs)
		{
			const PIELIGHT colour = run.style == Style::Lead ? c.text : c.text2;
			const int top = yOffset + y() + run.line * lineHeight;
			run.text->render(static_cast<float>(xOffset + x() + run.x), static_cast<float>(top - run.text->aboveBase()), colour);
		}
	}

private:
	enum class Style : uint8_t
	{
		Plain,
		Lead,
	};

	struct Token
	{
		WzString text;
		Style style = Style::Plain;
	};

	struct Run
	{
		std::unique_ptr<WzText> text;
		Style style = Style::Plain;
		int line = 0;
		int x = 0;
	};

	/// One paragraph's words, with their styles
	static std::vector<Token> tokenize(const std::string &paragraph)
	{
		std::vector<Token> tokens;
		std::istringstream stream(paragraph);
		for (std::string word; stream >> word;)
		{
			tokens.push_back({WzString::fromUtf8(word), Style::Plain});
		}
		// A lead-in: a few words that end in a colon (ex. "Weekend tournament:")
		for (size_t i = 0; i < tokens.size() && i < 4; ++i)
		{
			const std::string word = tokens[i].text.toUtf8();
			if (word.size() > 1 && word.back() == ':')
			{
				for (size_t j = 0; j <= i; ++j)
				{
					tokens[j].style = Style::Lead;
				}
				break;
			}
		}
		return tokens;
	}

	void layOut()
	{
		MenuSkin &skin = currentMenuSkin();
		if (laidOutWidth == width() && laidOutGeneration == skin.generation())
		{
			return;
		}
		laidOutWidth = width();
		laidOutGeneration = skin.generation();
		runs.clear();
		lineCount = 0;
		const iV_fonts plainFont = skin.font(MenuFont::Body);
		const iV_fonts boldFont = skin.font(MenuFont::BodyBold);
		auto fontFor = [&](Style partStyle) { return partStyle == Style::Plain ? plainFont : boldFont; };
		lineHeight = iV_GetTextLineSize(plainFont);
		if (width() <= 0)
		{
			return;
		}
		// Words fill each line. A line's words in one style make one run (one WzText)
		struct Pending
		{
			WzString text;
			Style style = Style::Plain;
		};
		std::vector<Pending> pending;
		int line = 0;
		int lineX = 0;
		auto flush = [&]() {
			// (each run starts where the one before it ends, measured whole, as the words' widths don't quite add up)
			int x = 0;
			for (auto &part : pending)
			{
				Run run;
				run.text = std::make_unique<WzText>(part.text, fontFor(part.style));
				run.style = part.style;
				run.line = line;
				run.x = x;
				x += static_cast<int>(iV_GetTextWidth(part.text, fontFor(part.style)));
				runs.push_back(std::move(run));
			}
			pending.clear();
		};
		const std::string all = text.toUtf8();
		std::istringstream paragraphs(all);
		for (std::string paragraph; std::getline(paragraphs, paragraph);)
		{
			const auto tokens = tokenize(paragraph);
			if (tokens.empty())
			{
				continue;
			}
			lineX = 0;
			for (const Token &token : tokens)
			{
				// (the space between words is in the earlier word's style)
				const bool spaced = lineX > 0 && !pending.empty();
				const int space = spaced ? static_cast<int>(iV_GetTextWidth(WzString::fromUtf8(" "), fontFor(pending.back().style))) : 0;
				const int w = static_cast<int>(iV_GetTextWidth(token.text, fontFor(token.style)));
				if (lineX > 0 && lineX + space + w > width())
				{
					flush();
					++line;
					lineX = 0;
				}
				else if (spaced)
				{
					pending.back().text.append(WzString::fromUtf8(" "));
					lineX += space;
				}
				if (!pending.empty() && pending.back().style == token.style)
				{
					pending.back().text.append(token.text);
				}
				else
				{
					pending.push_back({token.text, token.style});
				}
				lineX += w;
			}
			flush();
			++line;
		}
		lineCount = static_cast<size_t>(line);
	}

	WzString text;
	std::vector<Run> runs;
	size_t lineCount = 0;
	int lineHeight = 0;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

class HubNotices : public WIDGET
{
public:
	void initialize()
	{
		list = MenuFadeScrollList::make();
		// (it shows whole lines)
		list->setFadesEdges(false);
		paragraph = std::make_shared<HubNoticeText>();
		list->addItem(paragraph);
		attach(list);
	}

	void setText(const WzString &newText)
	{
		if (newText == text)
		{
			return;
		}
		text = newText;
		paragraph->setText(text);
		geometryChanged();
	}

	const WzString &getText() const { return text; }

	/// Its height for a width: the text's lines, at most a few (the rest scrolls)
	int heightFor(int forWidth)
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int textW = std::max(0, forWidth - 2 * m.rowPadX - m.iconSize - m.gap);
		paragraph->setGeometry(0, 0, textW, paragraph->height());
		const int lineH = iV_GetTextLineSize(skin.font(MenuFont::Body));
		const int lines = std::max(1, paragraph->idealHeight() / std::max(1, lineH));
		// (Compact: in the action bar)
		const int shown = std::min(lines, skin.size() == MenuSize::Compact ? 2 : 3);
		return shown * lineH + 2 * padY();
	}

	int32_t idealHeight() override
	{
		return heightFor(std::max(1, width()));
	}

	void geometryChanged() override
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		const int x0 = m.rowPadX + m.iconSize + m.gap;
		// (centered if there's height to spare)
		textTop = padY() + std::max(0, height() - heightFor(width())) / 2;
		list->setGeometry(x0, textTop, std::max(0, width() - x0 - m.rowPadX), std::max(0, height() - 2 * textTop));
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		// Tinted with the accent
		const MenuColors &c = skin.colors();
		skin.drawCard(rect, menuMixColors(pal_RGBA(8, 11, 16, 204), c.accent, 0.09f), menuMixColors(c.divider, c.accent, 0.35f));
		const int icon = m.iconSize;
		skin.drawIcon(MenuIcon::Speakerphone, WzRect(rect.x() + m.rowPadX, rect.y() + textTop + (iV_GetTextLineSize(skin.font(MenuFont::Body)) - icon) / 2, icon, icon), skin.colors().accentText);
	}

private:
	int padY() const { return scaled(currentMenuSkin().size() == MenuSize::Compact ? 5 : 9); }

	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<HubNoticeText> paragraph;
	WzString text;
	int textTop = 0;
};

// MARK: - A game's row

class GameRow : public MenuControl
{
public:
	typedef std::function<void (GameRow &, bool asSpectator)> OnJoin;

	static std::shared_ptr<GameRow> make(const OnJoin &onJoin);
	~GameRow() override;
	void setListing(const netlobby::GameListing &newListing, const GameBrowserListingInfo &newInfo);
	const netlobby::GameListing &getListing() const { return listing; }
	const GameBrowserListingInfo &getInfo() const { return info; }
	void setChosen(bool value);

	bool handleKey(MenuKey key) override;
	void activate() override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;

	std::vector<MultiplayerHubPart> describe() const;

private:
	void initialize(const OnJoin &onJoin);
	void layOutButtons();
	void updateButtons();
	void drawPlayers(MenuSkin &skin, const WzRect &rect, const HubColumns &c, bool dim);
	void drawBadges(MenuSkin &skin, int x0, int x1, int y, int h);
	/// The host's name, then the shield for a host the lobby verified
	int hostWidth(MenuSkin &skin);
	void drawHost(MenuSkin &skin, const WzRect &rect, PIELIGHT colour, bool right);
	/// The cells with a popover
	enum class Cell { None, Game, Map, Limits };
	Cell cellUnderPointer();
	WzRect cellRect(Cell cell, const WzRect &rect, const HubColumns &c) const;
	void openCellPopover(Cell cell);
	void closeCellPopover();

	netlobby::GameListing listing;
	GameBrowserListingInfo info;
	MenuText players{MenuFont::BodyBold};
	MenuText seats{MenuFont::BodyBold};
	MenuText playersAndSeats{MenuFont::BodyBold}; ///< (only measured, to place the seats)
	MenuText spectators{MenuFont::Small};
	MenuText name{MenuFont::BodyBold};
	MenuText host{MenuFont::RowSub};
	MenuText subline{MenuFont::RowSub};
	MenuText map{MenuFont::Body};
	MenuText mode{MenuFont::RowSub};
	MenuText none{MenuFont::Body};
	struct Badge
	{
		MenuText text{MenuFont::Badge};
		MenuTone tone = MenuTone::Muted;
	};
	std::vector<Badge> badges;
	std::shared_ptr<MenuButton> joinButton;
	std::shared_ptr<MenuButton> spectateButton;
	OnJoin onJoin;
	/// Which button Enter presses while the row has the focus: 0 Join, 1 Spectate
	int part = 0;
	bool shownFocused = false;
	int shownPart = -1;
	uint32_t skinGeneration = UINT32_MAX;
	/// The cell under the pointer, since when, and the one whose popover is open
	Cell hoveredCell = Cell::None;
	uint32_t hoveredSince = 0;
	Cell openCell = Cell::None;
	std::shared_ptr<PopoverWidget> cellPopover;
};

std::shared_ptr<GameRow> GameRow::make(const OnJoin &onJoin)
{
	auto row = std::make_shared<GameRow>();
	row->initialize(onJoin);
	return row;
}

GameRow::~GameRow()
{
	closeCellPopover();
}

void GameRow::initialize(const OnJoin &joinHandler)
{
	onJoin = joinHandler;
	none.setText(WzString::fromUtf8("—"));
	std::weak_ptr<GameRow> weakSelf = std::static_pointer_cast<GameRow>(shared_from_this());
	joinButton = MenuButton::make(WzString::fromUtf8(_("Join")));
	joinButton->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->onJoin)
		{
			self->onJoin(*self, false);
		}
	});
	attach(joinButton);
	spectateButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Eye);
	spectateButton->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->onJoin)
		{
			self->onJoin(*self, true);
		}
	});
	attach(spectateButton);
}

void GameRow::setListing(const netlobby::GameListing &newListing, const GameBrowserListingInfo &newInfo)
{
	listing = newListing;
	info = newInfo;
	const netlobby::GameDetails &details = listing.details;
	players.setText(WzString::fromUtf8(std::to_string(details.players.current)));
	seats.setText(WzString::fromUtf8(astringf("/%u", details.players.max)));
	playersAndSeats.setText(players.getText() + seats.getText());
	spectators.setText(details.spectators.max > 0 ? WzString::fromUtf8(astringf("%u/%u", details.spectators.current, details.spectators.max)) : WzString());
	name.setText(details.name);
	// A host the lobby verified shows its verified name, bold from level 1
	const std::optional<netlobby::HostVerification> &verification = details.host.verification;
	host.setText(verification ? verification->name : details.host.name);
	host.setRole((verification && verification->level > 0) ? MenuFont::SmallBold : MenuFont::RowSub);
	map.setText(gameBrowserMapLabel(listing, info));
	map.setRole(info.matchmaking ? MenuFont::BodyBold : MenuFont::Body);
	// The alliances, then the blind mode (ex. "FFA, Blind lobby")
	WzString modeText = gameBrowserAlliancesLabel(info.alliances);
	const WzString blind = gameBrowserBlindLabel(info.blindMode);
	if (!blind.isEmpty())
	{
		modeText += (modeText.isEmpty() ? WzString() : WzString::fromUtf8(", ")) + blind;
	}
	mode.setText(modeText);

	badges.clear();
	for (const auto &mod : details.mods)
	{
		badges.emplace_back();
		badges.back().text.setText(mod.name);
		badges.back().tone = MenuTone::Accent;
	}
	for (const auto &limit : gameBrowserLimitLabels(details))
	{
		badges.emplace_back();
		badges.back().text.setText(limit);
	}

	// The Compact layout's second line: map, alliances, limits and mods
	WzString line = map.getText();
	if (!mode.empty())
	{
		line += dotSeparator() + mode.getText();
	}
	for (const auto &badge : badges)
	{
		line += dotSeparator() + badge.text.getText();
	}
	subline.setText(line);
	updateButtons();
}

void GameRow::updateButtons()
{
	const bool privateGame = listing.details.isPrivate;
	joinButton->setLabel(info.full ? WzString::fromUtf8(_("Full")) : WzString::fromUtf8(_("Join")));
	joinButton->setIcon(privateGame && !info.full ? nonstd::optional<MenuIcon>(MenuIcon::Lock) : nonstd::nullopt);
	joinButton->setDisabled(info.full || info.ipv6Disabled || !info.compatible);
	joinButton->setKind(selected && !joinButton->isDisabled() ? MenuButtonKind::Primary : MenuButtonKind::Secondary);
	// (why the game can't be joined, on both buttons)
	std::string unavailable;
	if (info.ipv6Disabled)
	{
		unavailable = _("This game is IPv6-only, and you have the \"Enable IPv6\" option disabled in Options > Defaults.");
	}
	else if (!info.compatible)
	{
		unavailable = astringf(_("Host Version: %s"), listing.details.versionStr.toUtf8().c_str());
	}
	if (!unavailable.empty())
	{
		joinButton->setTip(unavailable);
	}
	else
	{
		joinButton->setTip(privateGame ? _("Join (the host has set a password)") : std::string());
	}
	spectateButton->setDisabled(!info.spectatorSeats || info.ipv6Disabled || !info.compatible);
	if (!unavailable.empty())
	{
		spectateButton->setTip(unavailable);
	}
	else
	{
		spectateButton->setTip(info.spectatorSeats ? _("Spectate") : _("No spectator seats free"));
	}
	if (part == 1 && spectateButton->isDisabled())
	{
		part = 0;
	}
}

void GameRow::setChosen(bool value)
{
	if (value == selected)
	{
		return;
	}
	setSelected(value);
	updateButtons();
}

bool GameRow::handleKey(MenuKey key)
{
	if (key == MenuKey::Right && part == 0 && !spectateButton->isDisabled())
	{
		part = 1;
		return true;
	}
	if (key == MenuKey::Left && part == 1 && !joinButton->isDisabled())
	{
		part = 0;
		return true;
	}
	return MenuControl::handleKey(key);
}

void GameRow::activate()
{
	auto &button = part == 1 ? spectateButton : joinButton;
	if (!button->isDisabled())
	{
		button->activate();
	}
}

void GameRow::released(W_CONTEXT *, WIDGET_KEY key)
{
	if (!pressed || key != WKEY_PRIMARY)
	{
		return;
	}
	pressed = false;
	// A click joins, except in the column of the Join and Spectate buttons (where only the buttons do)
	if (mouseX() - screenPosX() < hubColumns(width()).actionsX)
	{
		joinButton->activate();
	}
}

std::string GameRow::getTip()
{
	// (the map and the limits have their popover)
	if (hoveredCell != Cell::None)
	{
		return std::string();
	}
	const netlobby::GameDetails &details = listing.details;
	std::string text = astringf(_("Host: %s"), details.host.name.toUtf8().c_str());
	if (details.host.verification)
	{
		text += "\n" + astringf(_("Verified by the lobby as: %s"), details.host.verification->name.toUtf8().c_str());
	}
	if (!details.host.publicIdentity.empty())
	{
		text += "\n" + astringf(_("ID: %s"), details.host.publicIdentity.c_str());
	}
	if (info.matchmaking)
	{
		text += "\n" + (details.players.current > 0 ? astringf(_("%d players queued"), static_cast<int>(details.players.current)) : std::string(_("Matchmaking Room: Open")));
	}
	if (!info.compatible)
	{
		text += "\n" + std::string(_("Your version of Warzone is incompatible with this game.")) + "\n";
		text += astringf(_("Host Version: %s"), details.versionStr.toUtf8().c_str());
	}
	return text;
}

void GameRow::layOutButtons()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	const HubColumns c = hubColumns(width());
	const int h = rowButtonHeight();
	const int y = (height() - h) / 2;
	spectateButton->setGeometry(c.actionsX + c.actionsW - h, y, h, h);
	const int joinW = std::min(joinButton->idealWidth(), c.actionsW - h - m.gap / 2);
	joinButton->setGeometry(spectateButton->x() - m.gap / 2 - joinW, y, joinW, h);
	skinGeneration = currentMenuSkin().generation();
}

void GameRow::geometryChanged()
{
	layOutButtons();
}

void GameRow::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOutButtons();
	}
	// The focused row shows which button Enter presses
	const bool showFocus = focused && !disabled;
	if (showFocus != shownFocused || part != shownPart)
	{
		shownFocused = showFocus;
		shownPart = part;
		joinButton->setFocused(showFocus && part == 0);
		spectateButton->setFocused(showFocus && part == 1);
	}
	// A pointer that rests on the map or the limits opens their popover
	const Cell cell = cellUnderPointer();
	if (cell != hoveredCell)
	{
		hoveredCell = cell;
		hoveredSince = wzGetTicks();
		closeCellPopover();
	}
	else if (cell != Cell::None && openCell == Cell::None && wzGetTicks() - hoveredSince >= CELL_POPOVER_DELAY_MS)
	{
		openCellPopover(cell);
	}
}

GameRow::Cell GameRow::cellUnderPointer()
{
	const HubColumns c = hubColumns(width());
	if (c.compact || !isMouseOverWidget() || joinButton->isMouseOverWidget() || spectateButton->isMouseOverWidget())
	{
		return Cell::None;
	}
	const int px = mouseX() - screenPosX();
	if (px >= c.gameX && px < c.gameX + c.gameW)
	{
		return Cell::Game;
	}
	if (!info.matchmaking && !listing.details.map.name.isEmpty() && px >= c.mapX && px < c.mapX + c.mapW)
	{
		return Cell::Map;
	}
	if (!badges.empty() && px >= c.limitsX && px < c.limitsX + c.limitsW)
	{
		return Cell::Limits;
	}
	return Cell::None;
}

WzRect GameRow::cellRect(Cell cell, const WzRect &rect, const HubColumns &c) const
{
	const int inset = scaled(4);
	const int pad = scaled(6);
	const int cellX = cell == Cell::Game ? c.gameX : (cell == Cell::Map ? c.mapX : c.limitsX);
	const int cellW = cell == Cell::Game ? c.gameW : (cell == Cell::Map ? c.mapW : c.limitsW);
	return WzRect(rect.x() + cellX - pad, rect.y() + inset, cellW + pad, rect.height() - 2 * inset);
}

void GameRow::openCellPopover(Cell cell)
{
	closeCellPopover();
	std::shared_ptr<WIDGET> card;
	if (cell == Cell::Game)
	{
		card = hubMakeHostCard(listing.details);
	}
	else if (cell == Cell::Map)
	{
		card = hubMakeMapCard(listing.details, mode.getText());
	}
	else
	{
		card = hubMakeLimitsModsCard(listing.details, gameBrowserLimitLabels(listing.details));
	}
	const WzRect lit = cellRect(cell, WzRect(0, 0, width(), height()), hubColumns(width()));
	cellPopover = PopoverWidget::makePopover(shared_from_this(), card, PopoverWidget::Style::NonInteractive, PopoverWidget::Alignment::LeftOfParent, Vector2i(lit.x(), scaled(2) - lit.y()));
	// (the card draws its shadow)
	cellPopover->setDrawsDropShadow(false);
	openCell = cell;
}

void GameRow::closeCellPopover()
{
	if (cellPopover)
	{
		cellPopover->close();
		cellPopover.reset();
	}
	openCell = Cell::None;
}

int32_t GameRow::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int twoLines = name.lineSize(skin) + host.lineSize(skin) + scaled(10);
	return std::max({m.rowHeight, twoLines, rowButtonHeight() + scaled(8)});
}

void GameRow::drawBadges(MenuSkin &skin, int x0, int x1, int y, int h)
{
	const int gap = std::max(3, scaled(5));
	// The badges fill a line, and a second line if they don't fit on one
	std::vector<size_t> lineStarts = {0};
	int x = x0;
	for (size_t i = 0; i < badges.size(); ++i)
	{
		const int w = MenuBadge::sizeFor(badges[i].text, skin).width();
		if (x > x0 && x + w > x1 && lineStarts.size() < 2)
		{
			lineStarts.push_back(i);
			x = x0;
		}
		x += w + gap;
	}
	lineStarts.push_back(badges.size());
	const size_t lines = lineStarts.size() - 1;
	const int badgeH = badges.empty() ? 0 : MenuBadge::sizeFor(badges.front().text, skin).height();
	const int lineGap = std::max(2, scaled(3));
	int top = y + (h - static_cast<int>(lines) * (badgeH + lineGap) + lineGap) / 2;
	for (size_t line = 0; line < lines; ++line)
	{
		x = x0;
		for (size_t i = lineStarts[line]; i < lineStarts[line + 1] && x < x1; ++i)
		{
			const int w = std::min(MenuBadge::sizeFor(badges[i].text, skin).width(), x1 - x);
			MenuBadge::draw(badges[i].text, badges[i].tone, WzRect(x, top, w, badgeH), skin);
			x += w + gap;
		}
		top += badgeH + lineGap;
	}
}

void GameRow::drawPlayers(MenuSkin &skin, const WzRect &rect, const HubColumns &c, bool dimmed)
{
	const MenuMetrics &m = skin.metrics();
	const MenuColors &col = skin.colors();
	const int x0 = rect.x() + c.playersX;
	if (info.matchmaking)
	{
		// A matchmaking room: a person, filled with a pulse behind it while players wait in it
		const int icon = m.iconSize;
		const WzRect iconRect(x0, rect.y() + (rect.height() - icon) / 2, icon, icon);
		const bool waiting = listing.details.players.current > 0;
		if (waiting && !dimmed)
		{
			float phase = 0.5f;
			if (!menuReduceMotion())
			{
				phase = static_cast<float>(wzGetTicks() % MATCHMAKING_PULSE_MS) / static_cast<float>(MATCHMAKING_PULSE_MS);
			}
			const float radius = icon * (0.55f + 0.35f * phase);
			const float cx = iconRect.x() + icon / 2.f;
			const float cy = iconRect.y() + icon / 2.f;
			const PIELIGHT pulse = menuWithAlpha(col.accent, static_cast<uint8_t>(110.f * (1.f - phase)));
			pie_DrawSoftRoundedBox(cx - radius, cy - radius, cx + radius, cy + radius, pulse, radius, radius * 0.4f);
		}
		skin.drawIcon(waiting ? MenuIcon::UserFilled : MenuIcon::User, iconRect, dimmed ? col.label : col.text);
		return;
	}
	// The players over the seats (the seats fainter, and an empty room's 0 fainter still), and spectators under them
	const int playersH = players.lineSize(skin);
	const int specH = spectators.empty() ? 0 : spectators.lineSize(skin);
	const int top = rect.y() + (rect.height() - playersH - specH) / 2;
	const int playersW = std::min(std::max(0, playersAndSeats.naturalWidth(skin) - seats.naturalWidth(skin)), c.playersW);
	PIELIGHT countColour = dimmed ? col.label : col.text;
	if (listing.details.players.current == 0)
	{
		countColour = menuMixColors(col.label, col.panelSolid, 0.45f);
	}
	players.drawLeft(skin, WzRect(x0, top, playersW, playersH), countColour);
	seats.drawLeft(skin, WzRect(x0 + playersW, top, std::max(0, c.playersW - playersW), playersH), dimmed ? col.label : col.text2);
	if (!spectators.empty())
	{
		const int icon = std::max(8, m.smallIconSize * 3 / 4);
		skin.drawIcon(MenuIcon::Eye, WzRect(x0, top + playersH + (specH - icon) / 2, icon, icon), col.label);
		spectators.drawLeft(skin, WzRect(x0 + icon + scaled(3), top + playersH, c.playersW - icon - scaled(3), specH), col.label);
	}
}

static int hostShieldSize(MenuSkin &skin, int lineH)
{
	return std::min(skin.metrics().smallIconSize, lineH);
}

int GameRow::hostWidth(MenuSkin &skin)
{
	const int textW = host.naturalWidth(skin);
	if (!listing.details.host.verification)
	{
		return textW;
	}
	return textW + scaled(2) + hostShieldSize(skin, host.lineSize(skin));
}

void GameRow::drawHost(MenuSkin &skin, const WzRect &rect, PIELIGHT colour, bool right)
{
	if (!listing.details.host.verification)
	{
		if (right)
		{
			host.drawRight(skin, rect, colour);
		}
		else
		{
			host.drawLeft(skin, rect, colour);
		}
		return;
	}
	// The name (truncated to leave room for the shield), then the shield
	const int icon = hostShieldSize(skin, host.lineSize(skin));
	const int gap = scaled(2);
	const int textW = std::max(0, std::min(host.naturalWidth(skin), rect.width() - gap - icon));
	const int textX = right ? rect.x() + rect.width() - icon - gap - textW : rect.x();
	host.drawLeft(skin, WzRect(textX, rect.y(), textW, rect.height()), colour);
	skin.drawIcon(MenuIcon::ShieldCheck, WzRect(textX + textW + gap, rect.y() + (rect.height() - icon) / 2, icon, icon), colour);
}

void GameRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &col = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	MenuState state = menuState();
	state.hover = state.hover || joinButton->menuState().hover || spectateButton->menuState().hover;
	// (the focus shows on the row's button, and the chosen row is lit)
	state.focused = false;
	skin.drawRow(rect, state, true);
	if (!rectInView(rect))
	{
		return;
	}
	const HubColumns c = hubColumns(rect.width());
	const bool dimmed = !info.compatible || info.ipv6Disabled;
	const netlobby::HostDetails &hostDetails = listing.details.host;
	const bool trusted = hostDetails.verification && hostDetails.verification->level > 0;
	const PIELIGHT text = dimmed ? col.label : ((state.hover || state.selected || trusted) ? col.text : col.textRegular);
	const PIELIGHT text2 = dimmed ? col.label : col.text2;
	const int x0 = rect.x();
	// A host the lobby verified at level 1 or more is in the accent
	const auto hostColour = [&](PIELIGHT normal) {
		return (!dimmed && trusted) ? col.accentText : normal;
	};

	if (listing.details.isPrivate)
	{
		const int size = m.smallIconSize;
		skin.drawIcon(MenuIcon::Lock, WzRect(x0 + c.lockX, rect.y() + (rect.height() - size) / 2, size, size), col.text2);
	}

	drawPlayers(skin, rect, c, dimmed);

	// The game and its host (Compact: the host at the right of the name, and the map, alliances and limits under it)
	MenuText &second = c.compact ? subline : host;
	const int nameH = name.lineSize(skin);
	const int secondH = second.lineSize(skin);
	int top = rect.y() + (rect.height() - nameH - secondH) / 2;
	const int gameW = c.compact ? std::max(0, joinButton->x() - m.rowGap - c.gameX) : c.gameW;
	if (c.compact)
	{
		// The host at the right of the name, in what the name leaves or at most half the line
		const int hostRoom = std::max(gameW / 2, gameW - name.naturalWidth(skin) - m.rowGap);
		const int hostW = host.empty() ? 0 : std::min(hostWidth(skin), hostRoom);
		const int nameW = (hostW > 0) ? std::max(0, gameW - hostW - m.rowGap) : gameW;
		name.drawLeft(skin, WzRect(x0 + c.gameX, top, nameW, nameH), text);
		if (hostW > 0)
		{
			drawHost(skin, WzRect(x0 + c.gameX + gameW - hostW, top, hostW, nameH), hostColour(col.label), true);
		}
		second.drawLeft(skin, WzRect(x0 + c.gameX, top + nameH, gameW, secondH), text2);
		return;
	}
	name.drawLeft(skin, WzRect(x0 + c.gameX, top, gameW, nameH), text);
	drawHost(skin, WzRect(x0 + c.gameX, top + nameH, gameW, secondH), hostColour(text2), false);

	// The cell whose popover is open, lit
	if (openCell != Cell::None)
	{
		skin.drawCard(cellRect(openCell, rect, c), pal_RGBA(0, 0, 0, 0), col.litBorder);
	}

	// The map: its whole picture in a square place (a map that isn't square leaves a margin), its name, and
	// the alliances and blind mode under it
	const int thumbH = std::min(rect.height() - scaled(12), scaled(30));
	const int thumbW = thumbH;
	const WzRect thumb(x0 + c.mapX, rect.y() + (rect.height() - thumbH) / 2, thumbW, thumbH);
	const netlobby::MapDetails &mapDetails = listing.details.map;
	skin.drawCard(thumb, col.wellSolid, col.panelBorder);
	bool pictured = false;
	if (!info.matchmaking)
	{
		hubRequestMapPreview(mapDetails.name, mapDetails.hash);
		pictured = hubDrawMapPreview(mapDetails.name, mapDetails.hash, thumb, HubPreviewFit::Fit);
		const HubMapInfo *mapInfo = hubMapInfo(mapDetails.name, mapDetails.hash);
		map.setRole((mapInfo != nullptr && mapInfo->source != HubMapSource::Unknown) ? MenuFont::BodyBold : MenuFont::Body);
	}
	const bool tinted = info.matchmaking && !dimmed;
	const PIELIGHT mapColour = tinted ? col.accentText : text;
	if (pictured)
	{
		skin.drawCard(thumb, pal_RGBA(0, 0, 0, 0), col.panelBorder);
	}
	else
	{
		const int icon = m.smallIconSize;
		skin.drawIcon(info.matchmaking ? MenuIcon::Users : MenuIcon::Map, WzRect(thumb.x() + (thumbW - icon) / 2, thumb.y() + (thumbH - icon) / 2, icon, icon), tinted ? col.accentText : col.label);
	}
	const int mapTextX = thumb.right() + m.rowGap;
	const int mapTextW = std::max(0, x0 + c.mapX + c.mapW - mapTextX);
	if (mode.empty())
	{
		map.drawLeft(skin, WzRect(mapTextX, rect.y(), mapTextW, rect.height()), mapColour);
	}
	else
	{
		const int mapH = map.lineSize(skin);
		const int modeH = mode.lineSize(skin);
		top = rect.y() + (rect.height() - mapH - modeH) / 2;
		map.drawLeft(skin, WzRect(mapTextX, top, mapTextW, mapH), mapColour);
		mode.drawLeft(skin, WzRect(mapTextX, top + mapH, mapTextW, modeH), text2);
	}

	// Limits and mods
	if (badges.empty())
	{
		none.drawLeft(skin, WzRect(x0 + c.limitsX, rect.y(), c.limitsW, rect.height()), col.label);
	}
	else
	{
		drawBadges(skin, x0 + c.limitsX, x0 + c.limitsX + c.limitsW, rect.y(), rect.height());
	}
}

std::vector<MultiplayerHubPart> GameRow::describe() const
{
	std::vector<MultiplayerHubPart> parts;
	const std::string rowId = listing.gameId;
	const int minHeight = currentMenuSkin().metrics().minTouchHeight;
	parts.push_back({"row:" + rowId, screenGeometry(), true, selected, minHeight, listing.details.name.toUtf8()});
	parts.push_back({"row-join:" + rowId, joinButton->screenGeometry(), true, false, minHeight, std::string()});
	parts.push_back({"row-spectate:" + rowId, spectateButton->screenGeometry(), true, false, minHeight, std::string()});
	// The cells with a popover
	const HubColumns c = hubColumns(width());
	if (!c.compact)
	{
		const WzRect rect = screenGeometry();
		parts.push_back({"cell-game:" + rowId, cellRect(Cell::Game, rect, c), true, false, 0, openCell == Cell::Game ? "open" : ""});
		parts.push_back({"cell-map:" + rowId, cellRect(Cell::Map, rect, c), true, false, 0, openCell == Cell::Map ? "open" : ""});
		parts.push_back({"cell-limits:" + rowId, cellRect(Cell::Limits, rect, c), true, false, 0, openCell == Cell::Limits ? "open" : ""});
	}
	return parts;
}

// MARK: - Popovers

/// A popover's panel: the dialog frame, and keys that move the focus between its controls
class HubPopoverPanel : public WIDGET
{
public:
	void display(int xOffset, int yOffset) override
	{
		currentMenuSkin().drawDialogFrame(WzRect(xOffset + x(), yOffset + y(), width(), height()), MenuShapeKind::Card);
	}

	void run(W_CONTEXT *) override
	{
		if (currentMenuSkin().generation() != skinGeneration)
		{
			skinGeneration = currentMenuSkin().generation();
			layOut();
		}
		if (W_EDITBOX::currentEditBox() != nullptr)
		{
			return;
		}
		auto control = focusIndex >= 0 && focusIndex < static_cast<int>(focusOrder.size()) ? focusOrder[static_cast<size_t>(focusIndex)] : nullptr;
		const bool shift = keyDown(KEY_LSHIFT) || keyDown(KEY_RSHIFT);
		if (keyPressed(KEY_DOWNARROW) || (keyPressed(KEY_TAB) && !shift))
		{
			moveFocus(1);
		}
		else if (keyPressed(KEY_UPARROW) || (keyPressed(KEY_TAB) && shift))
		{
			moveFocus(-1);
		}
		else if (keyPressed(KEY_LEFTARROW))
		{
			if (!control || !control->handleKey(MenuKey::Left))
			{
				moveFocus(-1);
			}
		}
		else if (keyPressed(KEY_RIGHTARROW))
		{
			if (!control || !control->handleKey(MenuKey::Right))
			{
				moveFocus(1);
			}
		}
		else if (control && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE)))
		{
			inputLoseFocus();
			control->handleKey(MenuKey::Activate);
		}
	}

	void focusFirst()
	{
		moveFocus(1);
	}

	// (the popover opens at the size the panel laid itself out at)
	int32_t idealWidth() override { return width(); }
	int32_t idealHeight() override { return height(); }

	virtual void layOut() = 0;

protected:
	void moveFocus(int direction)
	{
		std::vector<size_t> usable;
		for (size_t i = 0; i < focusOrder.size(); ++i)
		{
			if (focusOrder[i]->visible() && focusOrder[i]->focusable())
			{
				usable.push_back(i);
			}
		}
		if (usable.empty())
		{
			return;
		}
		if (focusIndex >= 0 && focusIndex < static_cast<int>(focusOrder.size()))
		{
			focusOrder[static_cast<size_t>(focusIndex)]->setFocused(false);
		}
		auto it = std::find(usable.begin(), usable.end(), static_cast<size_t>(std::max(focusIndex, 0)));
		size_t at = 0;
		if (focusIndex < 0 || it == usable.end())
		{
			at = direction > 0 ? 0 : usable.size() - 1;
		}
		else
		{
			const size_t current = static_cast<size_t>(it - usable.begin());
			at = direction > 0 ? std::min(current + 1, usable.size() - 1) : (current > 0 ? current - 1 : 0);
		}
		focusIndex = static_cast<int>(usable[at]);
		focusOrder[usable[at]]->setFocused(true);
	}

	std::vector<std::shared_ptr<MenuControl>> focusOrder;
	int focusIndex = -1;
	uint32_t skinGeneration = UINT32_MAX;
};

class HubFiltersPanel : public HubPopoverPanel
{
public:
	typedef std::function<void (const GameBrowserFilters &)> OnChange;

	static std::shared_ptr<HubFiltersPanel> make(const OnChange &onChange)
	{
		auto panel = std::make_shared<HubFiltersPanel>();
		panel->initialize(onChange);
		return panel;
	}

	void display(int xOffset, int yOffset) override
	{
		HubPopoverPanel::display(xOffset, yOffset);
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int x0 = xOffset + x();
		const int y0 = yOffset + y();
		title.drawLeft(skin, WzRect(x0 + m.panelPadX, y0 + resetButton->y(), resetButton->x() - m.panelPadX, resetButton->height()), skin.colors().text);
		for (size_t i = 0; i < toggles.size(); ++i)
		{
			const auto &toggle = toggles[i];
			labels[i].drawLeft(skin, WzRect(x0 + m.panelPadX, y0 + toggle->y() - (rowH - toggle->height()) / 2, toggle->x() - m.panelPadX - m.gap, rowH), skin.colors().text);
		}
		section.drawLeft(skin, WzRect(x0 + m.panelPadX, y0 + sectionY, width() - 2 * m.panelPadX, section.lineSize(skin)), skin.colors().label);
	}

	void layOut() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuLayout &layout = MenuLayout::current();
		const bool compact = layout.compact();
		const int w = std::min(layout.area().width(), compact ? 280 : scaled(340));
		const int pad = m.panelPadX;
		rowH = compact ? std::max(m.toggleHeight + 4, 24) : m.toggleHeight + scaled(16);
		int y = compact ? m.panelPadBottom : m.panelPadTop - scaled(4);
		const int resetH = m.chipHeight + scaled(4);
		const int resetW = resetButton->idealWidth();
		resetButton->setGeometry(w - pad - resetW, y, resetW, resetH);
		y += resetH + (compact ? 2 : m.gap / 2);
		for (auto &toggle : toggles)
		{
			const int tw = toggle->idealWidth();
			const int th = toggle->idealHeight();
			toggle->setGeometry(w - pad - tw, y + (rowH - th) / 2, tw, th);
			y += rowH;
		}
		y += compact ? m.gap / 2 : m.sectionGap;
		sectionY = y;
		y += section.lineSize(skin) + m.gap / 2;
		chips->setGeometry(pad, y, w - 2 * pad, chips->height());
		chips->setGeometry(pad, y, w - 2 * pad, chips->idealHeight());
		y += chips->height() + m.panelPadBottom;
		setGeometry(x(), this->y(), w, std::min(y, layout.area().height()));
	}

	/// Shows the filters (after a reset)
	void showFilters(const GameBrowserFilters &filters)
	{
		const bool values[] = {filters.hideFull, filters.hideLocked, filters.hideEmpty, filters.hideModded, filters.hideIPv6Only, filters.hideIncompatible};
		for (size_t i = 0; i < toggles.size(); ++i)
		{
			toggles[i]->setOn(values[i], false);
		}
		for (size_t i = 0; i < allianceChips.size(); ++i)
		{
			allianceChips[i]->setSelected(filters.showsAlliances(static_cast<AllianceType>(i)));
		}
		if (chips)
		{
			chips->relayOut();
		}
	}

private:
	void initialize(const OnChange &handler)
	{
		onChange = handler;
		title.setText(WzString::fromUtf8(_("Filters")));
		section.setText(WzString::fromUtf8(_("Alliances")).toUpper());
		std::weak_ptr<HubFiltersPanel> weakSelf = std::static_pointer_cast<HubFiltersPanel>(shared_from_this());
		resetButton = MenuButton::make(WzString::fromUtf8(_("Reset")));
		resetButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				const GameBrowserFilters defaults = gameBrowserDefaultFilters();
				self->showFilters(defaults);
				self->onChange(defaults);
			}
		});
		attach(resetButton);
		focusOrder.push_back(resetButton);
		const char *const names[] = {
			N_("Hide full games"), N_("Hide locked games"), N_("Hide empty games"), N_("Hide modded games"),
			N_("Hide IPv6-only games"), N_("Hide incompatible games"),
		};
		labels.resize(sizeof(names) / sizeof(names[0]));
		for (size_t i = 0; i < labels.size(); ++i)
		{
			labels[i].setRole(MenuFont::Body);
			labels[i].setText(WzString::fromUtf8(gettext(names[i])));
			auto toggle = MenuToggle::make(false);
			toggle->setOnChange([weakSelf](MenuToggle &, bool) {
				if (auto self = weakSelf.lock())
				{
					self->changed();
				}
			});
			attach(toggle);
			toggles.push_back(toggle);
			focusOrder.push_back(toggle);
		}
		chips = MenuFlowRow::make();
		for (size_t i = 0; i < GAME_BROWSER_ALLIANCE_TYPES; ++i)
		{
			auto chip = MenuChip::make(gameBrowserAlliancesLabel(static_cast<AllianceType>(i)));
			chip->setShowsCheck(true);
			chip->setOnClick([weakSelf](MenuControl &) {
				if (auto self = weakSelf.lock())
				{
					self->changed();
				}
			});
			chips->addWidget(chip);
			allianceChips.push_back(chip);
			focusOrder.push_back(chip);
		}
		attach(chips);
		showFilters(gameBrowserFilters());
		layOut();
	}

	void changed()
	{
		GameBrowserFilters filters = gameBrowserFilters();
		bool *const values[] = {&filters.hideFull, &filters.hideLocked, &filters.hideEmpty, &filters.hideModded, &filters.hideIPv6Only, &filters.hideIncompatible};
		for (size_t i = 0; i < toggles.size(); ++i)
		{
			*values[i] = toggles[i]->isOn();
		}
		for (size_t i = 0; i < allianceChips.size(); ++i)
		{
			filters.setShowsAlliances(static_cast<AllianceType>(i), allianceChips[i]->isSelected());
		}
		// (a chip's check changes its width)
		chips->relayOut();
		layOut();
		onChange(filters);
	}

	OnChange onChange;
	MenuText title{MenuFont::BodyBold};
	MenuText section{MenuFont::Eyebrow};
	std::vector<MenuText> labels;
	std::shared_ptr<MenuButton> resetButton;
	std::vector<std::shared_ptr<MenuToggle>> toggles;
	std::shared_ptr<MenuFlowRow> chips;
	std::vector<std::shared_ptr<MenuChip>> allianceChips;
	int rowH = 30;
	int sectionY = 0;
};

/// Takes out a lobby game's ID from what's pasted: the game shows it as "<label>: <id>" (in its language). A colon
/// and a space is the sign (an address with a port has no space after its colon)
static WzString pastedAddress(const WzString &pasted)
{
	WzString result = pasted;
	result.replace(WzUniCodepoint::fromASCII('\r'), " ");
	result.replace(WzUniCodepoint::fromASCII('\n'), " ");
	result = result.trimmed();
	const std::string text = result.toUtf8();
	const size_t colon = text.find(':');
	if (colon == std::string::npos || colon == 0 || colon + 1 >= text.size() || !std::isspace(static_cast<unsigned char>(text[colon + 1])))
	{
		return result;
	}
	const WzString after = WzString::fromUtf8(text.substr(colon + 1)).trimmed();
	return after.isEmpty() ? result : after;
}

class HubAddressPanel : public HubPopoverPanel
{
public:
	typedef std::function<void (const WzString &address, bool asSpectator)> OnJoin;

	static std::shared_ptr<HubAddressPanel> make(const OnJoin &onJoin)
	{
		auto panel = std::make_shared<HubAddressPanel>();
		panel->initialize(onJoin);
		return panel;
	}

	void startEditing()
	{
		field->activate();
	}

	void display(int xOffset, int yOffset) override
	{
		HubPopoverPanel::display(xOffset, yOffset);
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const int x0 = xOffset + x();
		const int y0 = yOffset + y();
		const int pad = field->x();
		const int innerW = width() - 2 * pad;
		title.drawLeft(skin, WzRect(x0 + pad, y0 + titleY, innerW, title.lineSize(skin)), c.text);
		hint.drawLeft(skin, WzRect(x0 + pad, y0 + hintY, innerW, hint.lineSize(skin)), c.label);
		if (lastJoinButton->visible())
		{
			skin.drawDivider(x0 + pad, x0 + width() - pad, y0 + dividerY);
			section.drawLeft(skin, WzRect(x0 + pad, y0 + sectionY, innerW, section.lineSize(skin)), c.label);
			lastAddress.drawLeft(skin, WzRect(x0 + pad, y0 + lastJoinButton->y(), lastJoinButton->x() - pad - m.gap, lastJoinButton->height()), c.text);
		}
	}

	void layOut() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuLayout &layout = MenuLayout::current();
		const bool compact = layout.compact();
		const int pad = compact ? 10 : scaled(14);
		const int padY = compact ? 8 : scaled(12);
		const int gap = compact ? 4 : scaled(7);
		const int buttonGap = compact ? 6 : scaled(8);
		// (the buttons share the width evenly)
		const int buttonsW = 2 * std::max(joinButton->idealWidth(), spectateButton->idealWidth()) + buttonGap;
		const int w = std::min(layout.area().width(), std::max(compact ? 320 : scaled(380), buttonsW + 2 * pad));
		const int innerW = w - 2 * pad;
		int y = padY;
		titleY = y;
		y += title.lineSize(skin) + gap;
		hintY = y;
		y += hint.lineSize(skin) + gap;
		const int fieldH = m.fieldHeight + scaled(4);
		field->setGeometry(pad, y, innerW, fieldH);
		y += fieldH + gap;
		const int buttonH = m.buttonHeight;
		const int half = std::max(0, innerW - buttonGap) / 2;
		joinButton->setGeometry(pad, y, half, buttonH);
		spectateButton->setGeometry(w - pad - half, y, half, buttonH);
		y += buttonH;
		const std::string last = war_getLastIpServerConnect();
		const bool hasLast = !last.empty();
		lastAddress.setText(WzString::fromUtf8(last));
		lastJoinButton->show(hasLast);
		forgetButton->show(hasLast);
		if (hasLast)
		{
			y += gap + scaled(2);
			dividerY = y;
			y += gap + scaled(6);
			sectionY = y;
			y += section.lineSize(skin) + gap;
			const int rowButtonH = rowButtonHeight();
			forgetButton->setGeometry(w - pad - rowButtonH, y, rowButtonH, rowButtonH);
			const int jw = lastJoinButton->idealWidth();
			lastJoinButton->setGeometry(forgetButton->x() - m.gap / 2 - jw, y, jw, rowButtonH);
			y += rowButtonH;
		}
		y += padY;
		setGeometry(x(), this->y(), w, y);
	}

private:
	void initialize(const OnJoin &handler)
	{
		onJoin = handler;
		title.setText(WzString::fromUtf8(_("Join by address")));
		hint.setText(WzString::fromUtf8(_("A Game ID, or an IP address and port.")));
		section.setText(WzString::fromUtf8(_("Last address")).toUpper());
		std::weak_ptr<HubAddressPanel> weakSelf = std::static_pointer_cast<HubAddressPanel>(shared_from_this());
		field = MenuSearchField::make(WzString::fromUtf8(_("GameID or IP:port")));
		field->setIcon(MenuIcon::Link);
		field->setOnPaste(pastedAddress);
		field->setOnReturn([weakSelf](MenuSearchField &) {
			if (auto self = weakSelf.lock())
			{
				self->submit(false);
			}
		});
		attach(field);
		joinButton = MenuButton::make(WzString::fromUtf8(_("Join as player")), MenuButtonKind::Primary, MenuIcon::Link);
		joinButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->submit(false);
			}
		});
		attach(joinButton);
		spectateButton = MenuButton::make(WzString::fromUtf8(_("Join as spectator")), MenuButtonKind::Secondary, MenuIcon::Eye);
		spectateButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->submit(true);
			}
		});
		attach(spectateButton);
		lastJoinButton = MenuButton::make(WzString::fromUtf8(_("Join")));
		lastJoinButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->onJoin(WzString::fromUtf8(war_getLastIpServerConnect()), false);
			}
		});
		attach(lastJoinButton);
		forgetButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Close);
		forgetButton->setTip(_("Forget this address"));
		forgetButton->setOnClick([weakSelf](MenuControl &) {
			war_setLastIpServerConnect("");
			if (auto self = weakSelf.lock())
			{
				self->layOut();
			}
		});
		attach(forgetButton);
		focusOrder = {field, joinButton, spectateButton, lastJoinButton, forgetButton};
		layOut();
	}

	void submit(bool asSpectator)
	{
		const WzString address = field->getText().trimmed();
		if (address.isEmpty())
		{
			startEditing();
			return;
		}
		onJoin(address, asSpectator);
	}

	OnJoin onJoin;
	MenuText title{MenuFont::BodyBold};
	MenuText hint{MenuFont::Small};
	MenuText section{MenuFont::Eyebrow};
	MenuText lastAddress{MenuFont::Body};
	std::shared_ptr<MenuSearchField> field;
	std::shared_ptr<MenuButton> joinButton;
	std::shared_ptr<MenuButton> spectateButton;
	std::shared_ptr<MenuButton> lastJoinButton;
	std::shared_ptr<MenuButton> forgetButton;
	int titleY = 0;
	int hintY = 0;
	int dividerY = 0;
	int sectionY = 0;
};

// MARK: - The screen's content

class MultiplayerHubForm : public WIDGET
{
public:
	static std::shared_ptr<MultiplayerHubForm> make(const std::shared_ptr<MenuScreenFrame> &frame);
	~MultiplayerHubForm() override;

	/// What Back and Esc do (the main menu if not set)
	void setOnLeave(const std::function<void ()> &handler) { onLeave = handler; }
	/// Each time the screen shows: the player's name and stars, and the list again
	void opened();
	void refresh();
	void showListings(const netlobby::ListResponse &response);
	void setSearch(const WzString &text);
	void showFilters(bool show, bool fromKeys = false);
	void showJoinByAddress(bool show);
	void chooseRow(int index);
	void showLeftLobbyNotice(LobbyLeftReason reason, const WzString &message);
	std::vector<MultiplayerHubPart> describe() const;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

private:
	void initialize(const std::shared_ptr<MenuScreenFrame> &frame);
	void layOut();
	void placeBars(bool compact);
	void applyResponse(const netlobby::ListResponse &response);
	void processResults(netlobby::ListResult &&results);
	void applyFilters();
	void updateStatus();
	void choose(const std::string &gameId);
	void join(const netlobby::GameListing &listing, bool asSpectator);
	void joinAddress(const WzString &address, bool asSpectator);
	void host();
	void closePopovers();
	HubColumns headerColumns() const;
	JoinDialogGame dialogGame(const netlobby::GameListing &listing, const GameBrowserListingInfo &info) const;

	std::weak_ptr<MenuScreenFrame> frame;
	std::shared_ptr<HubStatsLine> stats;
	std::shared_ptr<MenuHeaderBar> headerBar; ///< Compact: holds the toolbar
	std::shared_ptr<MenuKeyHints> keyHints;
	std::shared_ptr<HubProfileChip> profile;
	std::shared_ptr<MenuButton> editProfile;
	std::shared_ptr<MenuSearchField> search;
	std::shared_ptr<HubFiltersButton> filtersButton;
	std::shared_ptr<MenuButton> refreshButton;
	std::shared_ptr<MenuButton> addressButton;
	std::shared_ptr<MenuButton> hostButton;
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<HubNotices> notices;
	std::shared_ptr<MenuButton> statusButton;
	std::function<void ()> statusAction;
	std::function<void ()> onLeave;
	MenuText shownNote{MenuFont::Small};
	MenuText statusText{MenuFont::Body};
	MenuText headerLabels[4];
	WzRect shownRect;
	WzRect headerRect;
	std::unordered_map<std::string, std::shared_ptr<GameRow>> rows;
	std::vector<std::shared_ptr<GameRow>> order;
	std::string chosenId;
	std::string focusedId;
	int lastMouseX = -1;
	int lastMouseY = -1;
	std::weak_ptr<PopoverWidget> filtersPopover;
	std::weak_ptr<PopoverWidget> addressPopover;
	JoinDialogGame lastJoined;
	bool fetching = false;
	bool failed = false;
	bool lobbyDisabled = false;
	bool newerVersionSeen = false;
	bool fixedListings = false;
	WzString failureText;
	uint32_t skinGeneration = UINT32_MAX;
	int laidOutCompact = -1;
};

std::shared_ptr<MultiplayerHubForm> MultiplayerHubForm::make(const std::shared_ptr<MenuScreenFrame> &frame)
{
	auto form = std::make_shared<MultiplayerHubForm>();
	form->initialize(frame);
	return form;
}

void MultiplayerHubForm::initialize(const std::shared_ptr<MenuScreenFrame> &screenFrame)
{
	frame = screenFrame;
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());

	stats = std::make_shared<HubStatsLine>();
	stats->set(HubStatsLine::State::Loading, 0);
	keyHints = MenuKeyHints::make({
		{"Esc", _("Back")},
		{"Enter", _("Join")},
		{"F5", _("Refresh")},
		{"H", _("Host")},
	});
	auto openProfile = [weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->closePopovers();
		}
		widgScheduleTask([]() { profileOpenYourProfile({WzString::fromUtf8(_("Multiplayer"))}); });
	};
	profile = std::make_shared<HubProfileChip>();
	profile->setOnClick(openProfile);
	editProfile = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Edit);
	editProfile->setTip(_("Your profile"));
	editProfile->setOnClick(openProfile);

	search = MenuSearchField::make(WzString::fromUtf8(_("Search games, hosts, maps")));
	search->setOnChange([weakSelf](MenuSearchField &, const WzString &) {
		if (auto self = weakSelf.lock())
		{
			self->applyFilters();
		}
	});
	attach(search);
	filtersButton = std::make_shared<HubFiltersButton>();
	filtersButton->setOnClick([weakSelf](MenuControl &control) {
		if (auto self = weakSelf.lock())
		{
			self->showFilters(true, control.isFocused());
		}
	});
	attach(filtersButton);
	refreshButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Refresh);
	refreshButton->setTip(_("Refresh"));
	refreshButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->refresh();
		}
	});
	attach(refreshButton);
	addressButton = MenuButton::make(WzString::fromUtf8(_("Join by address")), MenuButtonKind::Secondary, MenuIcon::Link);
	addressButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->showJoinByAddress(true);
		}
	});
	attach(addressButton);
	hostButton = MenuButton::make(WzString::fromUtf8(_("Host game")), MenuButtonKind::Primary, MenuIcon::Server);
	hostButton->setTip(astringf(_("TCP port %d must be opened in your firewall or router to host games!"), NETgetGameserverPort()));
	hostButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->host();
		}
	});
	attach(hostButton);

	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);
	notices = std::make_shared<HubNotices>();
	notices->initialize();
	attach(notices);
	notices->hide();
	statusButton = MenuButton::make(WzString());
	statusButton->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (self && self->statusAction)
		{
			auto action = self->statusAction;
			widgScheduleTask(action);
		}
	});
	attach(statusButton);
	statusButton->hide();
	headerBar = std::make_shared<MenuHeaderBar>();
	headerBar->left = {filtersButton};
	headerBar->right = {hostButton, addressButton, refreshButton};
	headerBar->ifRoom = stats;

	const char *const headers[] = {N_("Players"), N_("Game"), N_("Map"), N_("Limits and mods")};
	for (size_t i = 0; i < 4; ++i)
	{
		headerLabels[i].setRole(MenuFont::Eyebrow);
		headerLabels[i].setText(WzString::fromUtf8(gettext(headers[i])).toUpper());
	}

	screenFrame->setBreadcrumb({WzString::fromUtf8(_("Play"))});
	screenFrame->setMaxPanelWidth(1200);
	// (the notices and the space around them set the bar apart)
	screenFrame->setActionBarDivider(false);
	screenFrame->setOnBack([weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->closePopovers();
			if (self->onLeave)
			{
				self->onLeave();
				return;
			}
		}
		changeTitleMode(TITLE);
	});
	screenFrame->setHeaderAccessory(stats);
	screenFrame->addAction(keyHints, true);
	screenFrame->addAction(editProfile);
	screenFrame->addAction(profile);
	screenFrame->setContent(shared_from_this());
	applyFilters();
}

void MultiplayerHubForm::opened()
{
	// Each time the screen shows, games of other versions are hidden again
	if (!gameBrowserFilters().hideIncompatible)
	{
		GameBrowserFilters filters = gameBrowserFilters();
		filters.hideIncompatible = true;
		gameBrowserSetFilters(filters);
		applyFilters();
	}
	profile->refresh();
	if (auto screenFrame = frame.lock())
	{
		// (the chip's width follows the name)
		screenFrame->geometryChanged();
	}
	refresh();
}

void MultiplayerHubForm::refresh()
{
	if (fixedListings || fetching)
	{
		return;
	}
#if defined(__EMSCRIPTEN__)
	failed = true;
	failureText = WzString::fromUtf8("Multiplayer requires the native version.");
	hostButton->setDisabled(true);
	addressButton->setDisabled(true);
	applyFilters();
	return;
#endif
	if (NET_getLobbyDisabled())
	{
		lobbyDisabled = true;
		applyFilters();
		return;
	}
	fetching = true;
	refreshButton->setDisabled(true);
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
	const bool dispatched = netlobby::EnumerateGames(NETgetLobbyserverAddress(), [weakSelf](netlobby::ListResult results) {
		wzAsyncExecOnMainThread([weakSelf, results = std::move(results)]() mutable {
			if (auto self = weakSelf.lock())
			{
				self->processResults(std::move(results));
			}
		});
	}, 200);
	if (!dispatched)
	{
		fetching = false;
		refreshButton->setDisabled(false);
		debug(LOG_INFO, "Failed to dispatch lobby list request");
		failed = true;
		failureText = WzString::fromUtf8(_("Error dispatching request"));
	}
	applyFilters();
}

void MultiplayerHubForm::processResults(netlobby::ListResult &&results)
{
	fetching = false;
	refreshButton->setDisabled(false);
	if (fixedListings)
	{
		return;
	}
	if (!results.has_value())
	{
		if (results.error().errCode == "RATE_LIMITED" && !order.empty())
		{
			// (the list there is stays)
			applyFilters();
			return;
		}
		failed = true;
		failureText = WzString::fromUtf8(_("Failed to connect to lobby server"));
		applyResponse(netlobby::ListResponse());
		return;
	}
	failed = false;
	applyResponse(results.value());
}

void MultiplayerHubForm::showListings(const netlobby::ListResponse &response)
{
	fixedListings = true;
	fetching = false;
	failed = false;
	refreshButton->setDisabled(false);
	applyResponse(response);
}

void MultiplayerHubForm::applyResponse(const netlobby::ListResponse &response)
{
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
	const GameRow::OnJoin onJoin = [weakSelf](GameRow &row, bool asSpectator) {
		if (auto self = weakSelf.lock())
		{
			self->join(row.getListing(), asSpectator);
		}
	};
	// Rows stay for the games still listed (updated in place), so only what changed is laid out again
	std::unordered_map<std::string, std::shared_ptr<GameRow>> next;
	order.clear();
	newerVersionSeen = false;
	for (const auto &listing : response.games)
	{
		if (next.count(listing.gameId) != 0)
		{
			continue;
		}
		auto it = rows.find(listing.gameId);
		auto row = it != rows.end() ? it->second : GameRow::make(onJoin);
		const GameBrowserListingInfo info = gameBrowserListingInfo(listing);
		newerVersionSeen = newerVersionSeen || info.newerVersion;
		row->setListing(listing, info);
		row->setChosen(listing.gameId == chosenId);
		next.emplace(listing.gameId, row);
		order.push_back(row);
	}
	rows.swap(next);
	notices->setText(WzString::fromUtf8(response.lobbyMOTD).trimmed());
	stats->setLobbyStats(response.stats);
	applyFilters();
	layOut();
	auto screenFrame = frame.lock();
	if (screenFrame && laidOutCompact == 1)
	{
		// (the notices are in the action bar)
		screenFrame->updateLayout();
	}
}

void MultiplayerHubForm::applyFilters()
{
	const GameBrowserFilters &filters = gameBrowserFilters();
	const WzString searchLower = search->getText().trimmed().toLower();
	list->clear();
	size_t shown = 0;
	bool chosenShown = false;
	for (const auto &row : order)
	{
		if (gameBrowserShows(row->getListing(), row->getInfo(), filters, searchLower))
		{
			list->addItem(row);
			++shown;
			chosenShown = chosenShown || row->getListing().gameId == chosenId;
		}
	}
	if (!chosenShown && !chosenId.empty())
	{
		choose(std::string());
	}
	// TRANSLATORS: how many of the lobby's games the filters and search show, ex. "10 of 37 games shown"
	shownNote.setText(WzString::fromUtf8(astringf(_("%u of %u games shown"), static_cast<unsigned>(shown), static_cast<unsigned>(order.size()))));
	filtersButton->setCount(filters.activeCount());
	if (failed)
	{
		stats->set(HubStatsLine::State::Failed, 0);
	}
	else if (fetching && order.empty())
	{
		stats->set(HubStatsLine::State::Loading, 0);
	}
	else
	{
		stats->set(HubStatsLine::State::Open, order.size());
	}
	updateStatus();
	if (auto screenFrame = frame.lock())
	{
		// (the header's line and the Filters button change width)
		screenFrame->geometryChanged();
	}
	layOut();
}

void MultiplayerHubForm::updateStatus()
{
	WzString text;
	WzString action;
	statusAction = nullptr;
	if (list->numItems() == 0)
	{
		if (lobbyDisabled)
		{
			text = WzString::fromUtf8(_("There appears to be a game update available!"));
		}
		else if (fetching && order.empty())
		{
			text = WzString::fromUtf8(_("Loading games…"));
		}
		else if (failed)
		{
			text = failureText;
			if (NETgetLobbyserverAddress() != netlobby::GetDefaultLobbyAddress())
			{
				action = WzString::fromUtf8(_("Use the default lobby server"));
				std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
				statusAction = [weakSelf]() {
					NETsetLobbyserverAddress(netlobby::GetDefaultLobbyAddress());
					if (auto self = weakSelf.lock())
					{
						self->refresh();
					}
				};
			}
			else
			{
				action = WzString::fromUtf8(_("Try again"));
				std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
				statusAction = [weakSelf]() {
					if (auto self = weakSelf.lock())
					{
						self->refresh();
					}
				};
			}
		}
		else if (order.empty())
		{
			text = newerVersionSeen ? WzString::fromUtf8(_("There appears to be a game update available!")) : WzString::fromUtf8(_("No games are open right now. Host one!"));
		}
		else
		{
			text = WzString::fromUtf8(_("No games match the filters and search."));
			action = WzString::fromUtf8(_("Show all games"));
			std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
			statusAction = [weakSelf]() {
				GameBrowserFilters filters = gameBrowserDefaultFilters();
				filters.hideIncompatible = false;
				filters.hideIPv6Only = false;
				gameBrowserSetFilters(filters);
				if (auto self = weakSelf.lock())
				{
					self->search->setText(WzString());
					self->applyFilters();
				}
			};
		}
	}
	statusText.setText(text);
	statusButton->setLabel(action);
	statusButton->show(!action.isEmpty());
}

HubColumns MultiplayerHubForm::headerColumns() const
{
	int rowWidth = list->width();
	if (list->numItems() > 0)
	{
		rowWidth = list->getItemAtIdx(0)->width();
	}
	return hubColumns(rowWidth);
}

void MultiplayerHubForm::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	const bool compact = skin.size() == MenuSize::Compact;
	const int w = width();
	const int h = height();
	if (w <= 0 || h <= 0)
	{
		return;
	}
	if (laidOutCompact != (compact ? 1 : 0))
	{
		laidOutCompact = compact ? 1 : 0;
		addressButton->setLabel(compact ? WzString() : WzString::fromUtf8(_("Join by address")));
		addressButton->setTip(compact ? _("Join by address") : std::string());
		keyHints->show(!compact);
		placeBars(compact);
	}

	// The toolbar (Compact: in the header): search, filters and how many show at the left, and refresh, Join by
	// address and Host at the right
	search->show(!compact);
	shownRect = WzRect();
	const int barH = m.buttonHeight;
	int y = 0;
	if (!compact)
	{
		int right = w;
		const int hostW = std::min(hostButton->idealWidth(), w / 3);
		hostButton->setGeometry(right - hostW, 0, hostW, barH);
		right -= hostW + m.gap;
		const int addressW = addressButton->idealWidth();
		addressButton->setGeometry(right - addressW, 0, addressW, barH);
		right -= addressW + m.gap;
		refreshButton->setGeometry(right - barH, 0, barH, barH);
		right -= barH + m.gap;
		const int filtersW = filtersButton->idealWidth();
		const int searchW = std::max(0, std::min(scaled(240), right - filtersW - 2 * m.gap));
		search->setGeometry(0, 0, searchW, barH);
		int left = searchW + m.gap;
		filtersButton->setGeometry(left, 0, std::min(filtersW, std::max(0, right - left)), barH);
		left += filtersButton->width() + m.gap;
		const int noteW = shownNote.naturalWidth(skin);
		shownRect = (left + noteW <= right) ? WzRect(left, 0, noteW, barH) : WzRect();
		y = barH + m.gap;
	}
	else
	{
		headerBar->layOut();
	}

	// The table's header, the list, and the notices under them (Compact: in the action bar)
	headerRect = WzRect();
	if (!compact)
	{
		const int headerH = iV_GetTextLineSize(skin.font(MenuFont::Eyebrow)) + scaled(8);
		headerRect = WzRect(0, y, w, headerH);
		y += headerH;
	}
	int bottom = h;
	notices->show(!notices->getText().isEmpty());
	if (notices->visible() && !compact)
	{
		const int noticesH = notices->heightFor(w);
		notices->setGeometry(0, h - noticesH, w, noticesH);
		bottom = h - noticesH - (compact ? scaled(8) : scaled(16));
	}
	list->setGeometry(0, y, w, std::max(0, bottom - y));
	if (statusButton->visible())
	{
		const int bw = statusButton->idealWidth();
		const int lineH = statusText.lineSize(skin);
		const int top = y + (list->height() - lineH - m.gap - barH) / 2;
		statusButton->setGeometry((w - bw) / 2, top + lineH + m.gap, bw, barH);
	}
}

void MultiplayerHubForm::geometryChanged()
{
	layOut();
}

void MultiplayerHubForm::placeBars(bool compact)
{
	auto screenFrame = frame.lock();
	if (screenFrame == nullptr)
	{
		return;
	}
	auto moveTo = [](WIDGET &to, const std::shared_ptr<WIDGET> &widget) {
		auto from = widget->parent();
		if (from.get() == &to)
		{
			return;
		}
		if (from)
		{
			from->detach(widget);
		}
		to.attach(widget);
	};
	WIDGET &toolbar = compact ? static_cast<WIDGET &>(*headerBar) : *this;
	for (const std::shared_ptr<WIDGET> &widget : std::initializer_list<std::shared_ptr<WIDGET>>{filtersButton, refreshButton, addressButton, hostButton})
	{
		moveTo(toolbar, widget);
	}
	if (compact)
	{
		screenFrame->setHeaderAccessoryInset(0);
		screenFrame->setHeaderAccessory(headerBar);
		moveTo(*headerBar, stats);
		detach(notices);
		screenFrame->setActionBarFill(notices);
	}
	else
	{
		if (stats->parent() == headerBar)
		{
			headerBar->detach(stats);
		}
		stats->show();
		screenFrame->setHeaderAccessoryInset(-1);
		screenFrame->setHeaderAccessory(stats);
		screenFrame->setActionBarFill(nullptr);
		moveTo(*this, notices);
	}
}

void MultiplayerHubForm::choose(const std::string &gameId)
{
	chosenId = gameId;
	for (const auto &row : order)
	{
		row->setChosen(!gameId.empty() && row->getListing().gameId == gameId);
	}
}

void MultiplayerHubForm::chooseRow(int index)
{
	auto screenFrame = frame.lock();
	focusedId.clear();
	if (index < 0 || static_cast<size_t>(index) >= list->numItems())
	{
		choose(std::string());
		if (screenFrame)
		{
			screenFrame->setFocusedControl(nullptr);
		}
		return;
	}
	auto row = std::static_pointer_cast<GameRow>(list->getItemAtIdx(static_cast<size_t>(index)));
	choose(row->getListing().gameId);
	if (screenFrame)
	{
		screenFrame->setFocusedControl(nullptr);
	}
}

JoinDialogGame MultiplayerHubForm::dialogGame(const netlobby::GameListing &listing, const GameBrowserListingInfo &info) const
{
	JoinDialogGame card;
	card.name = listing.details.name;
	card.line = gameBrowserCardLine(listing.details);
	card.hostVersion = listing.details.versionStr;
	card.spectatorSeats = info.spectatorSeats;
	card.viaLobby = true;
	if (!info.matchmaking)
	{
		card.mapName = listing.details.map.name;
		card.mapHash = listing.details.map.hash;
	}
	return card;
}

void MultiplayerHubForm::join(const netlobby::GameListing &listing, bool asSpectator)
{
	closePopovers();
	const GameBrowserListingInfo info = gameBrowserListingInfo(listing);
	const JoinDialogGame card = dialogGame(listing, info);
	lastJoined = card;
	if (!info.compatible)
	{
		showJoinNotice(card, JoinNoticeKind::WrongVersion);
		return;
	}
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
	auto presenter = std::make_shared<MenuJoinPresenter>(card, asSpectator, [weakSelf, listing](bool spectator) {
		if (auto self = weakSelf.lock())
		{
			self->join(listing, spectator);
		}
	});
	joinLobbyGameListing(listing, asSpectator, presenter);
}

void MultiplayerHubForm::joinAddress(const WzString &address, bool asSpectator)
{
	closePopovers();
	JoinDialogGame card;
	card.name = address;
	card.line = WzString::fromUtf8(_("Joining by address"));
	// (a lobby game's ID has no dots or colons, an address has them)
	card.viaLobby = !address.contains(WzUniCodepoint::fromASCII('.')) && !address.contains(WzUniCodepoint::fromASCII(':'));
	lastJoined = card;
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
	auto presenter = std::make_shared<MenuJoinPresenter>(card, asSpectator, [weakSelf, address](bool spectator) {
		if (auto self = weakSelf.lock())
		{
			self->joinAddress(address, spectator);
		}
	});
	const auto outcome = joinGameFromConnectionStr(address.toUtf8(), asSpectator, presenter);
	if (outcome.has_value() && outcome.value() == JoinGameFromConnectionStrOutcome::Attempting_IP_Join)
	{
		war_setLastIpServerConnect(address.toUtf8());
	}
}

void MultiplayerHubForm::host()
{
	closePopovers();
	widgScheduleTask([]() { frontendHostMultiplayerGame(); });
}

MultiplayerHubForm::~MultiplayerHubForm()
{
	// (what was found stays for the next visit)
	hubCancelMapPreviews();
}

void MultiplayerHubForm::closePopovers()
{
	if (auto popover = filtersPopover.lock())
	{
		popover->close();
	}
	if (auto popover = addressPopover.lock())
	{
		popover->close();
	}
	filtersPopover.reset();
	addressPopover.reset();
}

void MultiplayerHubForm::showFilters(bool show, bool fromKeys)
{
	closePopovers();
	if (!show)
	{
		return;
	}
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
	auto panel = HubFiltersPanel::make([weakSelf](const GameBrowserFilters &filters) {
		gameBrowserSetFilters(filters);
		if (auto self = weakSelf.lock())
		{
			self->applyFilters();
		}
	});
	filtersButton->setSelected(true);
	const int gap = currentMenuSkin().metrics().gap / 2;
	auto popover = PopoverWidget::makePopover(filtersButton, panel, PopoverWidget::Style::Interactive, PopoverWidget::Alignment::LeftOfParent, Vector2i(0, gap), [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->filtersButton->setSelected(false);
		}
	});
	// (the panel draws its own chamfered frame)
	popover->setDrawsDropShadow(false);
	filtersPopover = popover;
	if (fromKeys)
	{
		panel->focusFirst();
	}
}

void MultiplayerHubForm::showJoinByAddress(bool show)
{
	closePopovers();
	if (!show)
	{
		return;
	}
	std::weak_ptr<MultiplayerHubForm> weakSelf = std::static_pointer_cast<MultiplayerHubForm>(shared_from_this());
	auto panel = HubAddressPanel::make([weakSelf](const WzString &address, bool asSpectator) {
		widgScheduleTask([weakSelf, address, asSpectator]() {
			if (auto self = weakSelf.lock())
			{
				self->joinAddress(address, asSpectator);
			}
		});
	});
	addressButton->setSelected(true);
	const int gap = currentMenuSkin().metrics().gap / 2;
	auto popover = PopoverWidget::makePopover(addressButton, panel, PopoverWidget::Style::Interactive, PopoverWidget::Alignment::RightOfParent, Vector2i(0, gap), [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->addressButton->setSelected(false);
		}
	});
	// (the panel draws its own chamfered frame)
	popover->setDrawsDropShadow(false);
	addressPopover = popover;
	// (the popover's screen takes the field once the widgets have run)
	std::weak_ptr<HubAddressPanel> weakPanel = panel;
	widgScheduleTask([weakPanel]() {
		if (auto addressPanel = weakPanel.lock())
		{
			addressPanel->startEditing();
		}
	});
}

void MultiplayerHubForm::setSearch(const WzString &text)
{
	search->setText(text);
	applyFilters();
}

void MultiplayerHubForm::showLeftLobbyNotice(LobbyLeftReason reason, const WzString &message)
{
	JoinDialogGame card = lastJoined;
	if (card.name.isEmpty())
	{
		card.name = WzString::fromUtf8(game.name);
	}
	showJoinNotice(card, reason == LobbyLeftReason::Kicked ? JoinNoticeKind::Kicked : JoinNoticeKind::HostQuit, message);
}

void MultiplayerHubForm::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	auto screenFrame = frame.lock();
	// The keyboard's (or a gamepad's) focus on a row chooses it, and moving the pointer (or clicking) takes it away,
	// so the pointer only lights the row under it
	const bool pointerMoved = mouseX() != lastMouseX || mouseY() != lastMouseY || mousePressed(MOUSE_LMB);
	lastMouseX = mouseX();
	lastMouseY = mouseY();
	if (screenFrame)
	{
		auto focused = std::dynamic_pointer_cast<GameRow>(screenFrame->focusedControl());
		if (focused && pointerMoved && !isGamepadActiveInput())
		{
			screenFrame->setFocusedControl(nullptr);
			focused.reset();
		}
		const std::string listingId = focused ? focused->getListing().gameId : std::string();
		if (listingId != focusedId)
		{
			focusedId = listingId;
			choose(listingId);
		}
	}
	if (menuOverlayOpen() || W_EDITBOX::currentEditBox() != nullptr)
	{
		return;
	}
	if (keyPressed(KEY_F5))
	{
		inputLoseFocus();
		refresh();
	}
	else if (keyPressed(KEY_H))
	{
		inputLoseFocus();
		host();
	}
	else if ((keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)) && !chosenId.empty())
	{
		auto it = rows.find(chosenId);
		if (it != rows.end())
		{
			inputLoseFocus();
			it->second->activate();
		}
	}
}

void MultiplayerHubForm::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	if (shownRect.width() > 0)
	{
		shownNote.drawLeft(skin, WzRect(x0 + shownRect.x(), y0 + shownRect.y(), shownRect.width(), shownRect.height()), c.text2);
	}
	if (headerRect.width() > 0)
	{
		const HubColumns col = headerColumns();
		const int xs[] = {col.playersX, col.gameX, col.mapX, col.limitsX};
		const int ws[] = {col.playersW, col.gameW, col.mapW, col.limitsW};
		const WzRect header(x0 + headerRect.x() + list->x(), y0 + headerRect.y(), headerRect.width(), headerRect.height());
		for (size_t i = 0; i < 4; ++i)
		{
			headerLabels[i].drawLeft(skin, WzRect(header.x() + xs[i], header.y(), ws[i], header.height()), c.label);
		}
	}
	if (!statusText.empty())
	{
		const int lineH = statusText.lineSize(skin);
		const int buttonSpace = statusButton->visible() ? skin.metrics().gap + skin.metrics().buttonHeight : 0;
		const WzRect area(x0 + list->x(), y0 + list->y(), list->width(), list->height());
		statusText.drawCentered(skin, WzRect(area.x(), area.y() + (area.height() - lineH - buttonSpace) / 2, area.width(), lineH), c.text2);
	}
}

std::vector<MultiplayerHubPart> MultiplayerHubForm::describe() const
{
	std::vector<MultiplayerHubPart> parts;
	const int minHeight = currentMenuSkin().metrics().minTouchHeight;
	const WzRect origin = screenGeometry();
	auto local = [&origin](const WzRect &rect) {
		return WzRect(origin.x() + rect.x(), origin.y() + rect.y(), rect.width(), rect.height());
	};
	if (auto screenFrame = frame.lock())
	{
		parts.push_back({"panel", screenFrame->panelRect(), true, false, 0, std::string()});
		parts.push_back({"content", screenFrame->contentRect(), true, false, 0, std::string()});
	}
	parts.push_back({"header:stats", stats->screenGeometry(), stats->visible(), false, 0, stats->text()});
	parts.push_back({"toolbar:search", search->screenGeometry(), search->visible(), false, minHeight, search->getText().toUtf8()});
	parts.push_back({"toolbar:filters", filtersButton->screenGeometry(), true, false, minHeight, std::to_string(gameBrowserFilters().activeCount())});
	parts.push_back({"toolbar:shown", local(shownRect), shownRect.width() > 0, false, 0, shownNote.getText().toUtf8()});
	parts.push_back({"toolbar:refresh", refreshButton->screenGeometry(), true, false, minHeight, std::string()});
	parts.push_back({"toolbar:address", addressButton->screenGeometry(), true, false, minHeight, std::string()});
	parts.push_back({"toolbar:host", hostButton->screenGeometry(), true, false, minHeight, std::string()});
	parts.push_back({"table-header", local(headerRect), headerRect.width() > 0, false, 0, std::string()});
	parts.push_back({"list", list->screenGeometry(), true, false, 0, std::to_string(list->numItems())});
	for (size_t i = 0; i < list->numItems(); ++i)
	{
		auto row = std::static_pointer_cast<GameRow>(list->getItemAtIdx(i));
		for (auto &part : row->describe())
		{
			parts.push_back(part);
		}
	}
	parts.push_back({"status", list->screenGeometry(), !statusText.empty(), false, 0, statusText.getText().toUtf8()});
	if (statusButton->visible())
	{
		parts.push_back({"status:button", statusButton->screenGeometry(), true, false, minHeight, std::string()});
	}
	parts.push_back({"notices", notices->screenGeometry(), notices->visible(), false, 0, notices->getText().toUtf8()});
	parts.push_back({"keys", keyHints->screenGeometry(), keyHints->visible(), false, 0, std::string()});
	parts.push_back({"profile", profile->screenGeometry(), true, false, 0, profile->text()});
	parts.push_back({"button:profile", editProfile->screenGeometry(), true, false, minHeight, std::string()});
	if (auto popover = filtersPopover.lock())
	{
		parts.push_back({"popover:filters", popover->screenGeometry(), true, false, 0, std::string()});
	}
	if (auto popover = addressPopover.lock())
	{
		parts.push_back({"popover:address", popover->screenGeometry(), true, false, 0, std::string()});
	}
	for (const auto &part : describeJoinDialog())
	{
		parts.push_back({part.name, part.rect, true, false, part.minHeight, part.text});
	}
	return parts;
}

// MARK: - The title screen

WzMultiplayerHubTitleUI::WzMultiplayerHubTitleUI(const std::shared_ptr<WzTitleUI> &parent)
{
	screen = W_SCREEN::make();
	// (back to the same main menu, with its highlight still on Multiplayer)
	mainMenu = std::dynamic_pointer_cast<WzMainMenuTitleUI>(parent);
}

void WzMultiplayerHubTitleUI::start()
{
	intRemoveReticule();
	closeMissingVideosNotification();
	ActivityManager::instance().navigateToMenu("Multiplayer");
	if (!form)
	{
		auto frame = MenuScreenFrame::make(WzString::fromUtf8(_("Multiplayer")), MenuPanelWidth::Full);
		form = MultiplayerHubForm::make(frame);
		screen->psForm->attach(frame);
		if (mainMenu)
		{
			auto menu = mainMenu;
			form->setOnLeave([menu]() { changeTitleUI(menu); });
		}
	}
	form->opened();
	if (hasPendingNotice)
	{
		hasPendingNotice = false;
		form->showLeftLobbyNotice(pendingReason, pendingMessage);
	}
}

TITLECODE WzMultiplayerHubTitleUI::run()
{
	screen_disableMapPreview();
	widgRunScreen(screen);
	return TITLECODE_CONTINUE;
}

void WzMultiplayerHubTitleUI::render()
{
	widgDisplayScreen(screen);
}

void WzMultiplayerHubTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	screen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

void WzMultiplayerHubTitleUI::noteLeftLobby(LobbyLeftReason reason, const WzString &message)
{
	hasPendingNotice = true;
	pendingReason = reason;
	pendingMessage = message;
}

std::vector<MultiplayerHubPart> WzMultiplayerHubTitleUI::describe() const
{
	return form ? form->describe() : std::vector<MultiplayerHubPart>();
}

void WzMultiplayerHubTitleUI::showListings(const netlobby::ListResponse &response)
{
	if (form)
	{
		form->showListings(response);
	}
}

void WzMultiplayerHubTitleUI::setSearch(const WzString &text)
{
	if (form)
	{
		form->setSearch(text);
	}
}

void WzMultiplayerHubTitleUI::showFilters(bool show)
{
	if (form)
	{
		form->showFilters(show);
	}
}

void WzMultiplayerHubTitleUI::showJoinByAddress(bool show)
{
	if (form)
	{
		form->showJoinByAddress(show);
	}
}

void WzMultiplayerHubTitleUI::chooseRow(int index)
{
	if (form)
	{
		form->chooseRow(index);
	}
}

std::shared_ptr<WzTitleUI> makeLobbyLeftTitleUI(const std::shared_ptr<WzTitleUI> &parent, LobbyLeftReason reason, const WzString &title, const WzString &message)
{
	if (auto hub = std::dynamic_pointer_cast<WzMultiplayerHubTitleUI>(parent))
	{
		hub->noteLeftLobby(reason, message);
		return hub;
	}
	return std::make_shared<WzMsgBoxTitleUI>(title, message, parent);
}
