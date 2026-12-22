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

#include "librarybrowser.h"
#include "librarypreviews.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/wztime.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/textdraw.h"
#include "lib/widget/editbox.h"

#include "../menu/menudialog.h"
#include "../menu/menuframe.h"
#include "../menu/menukeyhints.h"
#include "../menu/menulist.h"
#include "../../identitymarks.h"
#include "../../knownplayers.h"
#include "../../urlhelpers.h"
#include "../../version.h"

#include <physfs.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>

/// Two clicks on a row this close together (milliseconds) open it
static constexpr uint32_t DOUBLE_CLICK_MS = 400;

static WzRect widgetRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

static WzString fromUtf8(const std::string &text)
{
	return WzString::fromUtf8(text);
}

static std::string toLowerAscii(std::string text)
{
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return text;
}

// MARK: - Formatting

/// Whole days from the local day of `epoch` to today (0 today, 1 yesterday)
static int daysAgo(int64_t epoch)
{
	const std::time_t now = std::time(nullptr);
	std::tm then = getLocalTime(static_cast<std::time_t>(epoch), true);
	std::tm today = getLocalTime(now, true);
	then.tm_hour = today.tm_hour = 12;
	then.tm_min = today.tm_min = 0;
	then.tm_sec = today.tm_sec = 0;
	then.tm_isdst = today.tm_isdst = -1;
	const double seconds = std::difftime(std::mktime(&today), std::mktime(&then));
	return static_cast<int>(std::lround(seconds / 86400.0));
}

std::string libraryFormatWhen(int64_t epoch, bool sentence)
{
	if (epoch <= 0)
	{
		return std::string();
	}
	const std::tm then = getLocalTime(static_cast<std::time_t>(epoch), true);
	char clock[16] = {};
	std::strftime(clock, sizeof(clock), "%H:%M", &then);
	const int days = daysAgo(epoch);
	if (days <= 0)
	{
		// TRANSLATORS: when a save or replay was made, ex. "today at 21:14"
		return sentence ? astringf(_("today at %s"), clock) : std::string(clock);
	}
	if (days == 1 && sentence)
	{
		return astringf(_("yesterday at %s"), clock);
	}
	if (days < 7)
	{
		char day[32] = {};
		std::strftime(day, sizeof(day), "%a", &then);
		// TRANSLATORS: a weekday and a time, ex. "Thu 22:47" (sentence: "Thu at 22:47")
		return sentence ? astringf(_("%s at %s"), day, clock) : astringf("%s %s", day, clock);
	}
	char date[32] = {};
	std::strftime(date, sizeof(date), "%Y-%m-%d", &then);
	return date;
}

std::string libraryFormatPlayed(uint32_t gameTime)
{
	const uint32_t minutes = gameTime / 60000;
	if (minutes < 60)
	{
		// TRANSLATORS: game time played, ex. "38 min"
		return astringf(_("%u min"), minutes);
	}
	// TRANSLATORS: game time played, ex. "6 h 41 min"
	return astringf(_("%u h %02u min"), minutes / 60, minutes % 60);
}

/// 0 today, 1 this week, 2 older
static int whenGroup(int64_t epoch)
{
	const int days = daysAgo(epoch);
	return days <= 0 ? 0 : (days < 7 ? 1 : 2);
}

static WzString groupLabel(int group)
{
	switch (group)
	{
		case 0: return fromUtf8(_("Today")).toUpper();
		case 1: return fromUtf8(_("This week")).toUpper();
		default: return fromUtf8(_("Older")).toUpper();
	}
}

// MARK: - Items

struct LibraryItem
{
	bool isReplay = false;
	bool multiplayer = false; ///< replays: from the multiplayer folder
	SavedGameEntry save;
	ReplayEntry replay;
	std::string key;          ///< the save's folder or the replay's file
	int64_t when = 0;

	LibraryItemRef ref() const { return LibraryItemRef{isReplay ? LibraryItemKind::Replay : LibraryItemKind::Save, key}; }
	const std::string &name() const { return isReplay ? replay.name : save.name; }
};

/// "2 v 2", "free for all" or "5 players", from the players' teams
static std::string matchup(const std::vector<LibraryPlayer> &players)
{
	if (players.empty())
	{
		return std::string();
	}
	std::vector<int> teams;
	std::vector<size_t> sizes;
	for (const auto &player : players)
	{
		auto it = std::find(teams.begin(), teams.end(), player.team);
		if (it == teams.end())
		{
			teams.push_back(player.team);
			sizes.push_back(1);
		}
		else
		{
			sizes[static_cast<size_t>(it - teams.begin())] += 1;
		}
	}
	const bool solo = std::all_of(sizes.begin(), sizes.end(), [](size_t size) { return size == 1; });
	if (solo && players.size() > 2)
	{
		return _("free for all");
	}
	if (sizes.size() < 2 || sizes.size() > 4)
	{
		return astringf(ngettext("%zu player", "%zu players", players.size()), players.size());
	}
	std::string result;
	for (size_t size : sizes)
	{
		result += (result.empty() ? "" : " v ") + std::to_string(size);
	}
	return result;
}

/// A replay's player's name, or your alias for them
static std::string playerName(const LibraryPlayer &player)
{
	if (!player.identity.empty())
	{
		auto label = getIdentityLabel(player.identity);
		if (label.has_value() && !label->alias.empty())
		{
			return label->alias;
		}
	}
	return player.name;
}

/// "you, Nexus vs Bonecrusher, Cobra" for two sides, else empty
static std::string sides(const std::vector<LibraryPlayer> &players)
{
	std::vector<int> teams;
	for (const auto &player : players)
	{
		if (std::find(teams.begin(), teams.end(), player.team) == teams.end())
		{
			teams.push_back(player.team);
		}
	}
	if (teams.size() != 2 || players.size() > 6)
	{
		return std::string();
	}
	// The side with the recording player first
	auto you = std::find_if(players.begin(), players.end(), [](const LibraryPlayer &player) { return player.you; });
	if (you != players.end() && you->team != teams[0])
	{
		std::swap(teams[0], teams[1]);
	}
	std::string result;
	for (size_t side = 0; side < 2; ++side)
	{
		if (side == 1)
		{
			result += " vs ";
		}
		bool first = true;
		for (const auto &player : players)
		{
			if (player.team != teams[side])
			{
				continue;
			}
			result += (first ? "" : ", ") + (player.you ? std::string(_("you")) : playerName(player));
			first = false;
		}
	}
	return result;
}

static const char *saveKindName(const SavedGameEntry &save)
{
	return save.isChallenge ? _("Challenge") : (save.isSkirmish() ? _("Skirmish") : _("Campaign"));
}

static void joinInto(std::string &text, const std::string &part)
{
	if (!part.empty())
	{
		text += (text.empty() ? "" : " \xC2\xB7 ") + part;
	}
}

// MARK: - The preview image

/// Draws the item's preview to fill `rect` (cut at its edges), or a placeholder until it has one
static void drawPreview(LibraryPreviews *previews, const LibraryItemRef &ref, const WzRect &rect, MenuSkin &skin, bool ask)
{
	LibraryPreviewImage image;
	if (previews)
	{
		image = previews->preview(ref, ask);
	}
	if (!image.texture || image.width <= 0 || image.height <= 0)
	{
		pie_UniTransBoxFill(static_cast<float>(rect.left()), static_cast<float>(rect.top()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), skin.colors().well);
		const int size = std::min(rect.height() / 2, skin.metrics().iconSize);
		const MenuIcon icon = ref.kind == LibraryItemKind::Replay ? MenuIcon::Replay : MenuIcon::Map;
		skin.drawIcon(icon, WzRect(rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, size), skin.colors().label);
		return;
	}
	const float scale = std::max(static_cast<float>(rect.width()) / static_cast<float>(image.width), static_cast<float>(rect.height()) / static_cast<float>(image.height));
	const float w = static_cast<float>(image.width) * scale;
	const float h = static_cast<float>(image.height) * scale;
	const Vector2i position(rect.x() + static_cast<int>(std::floor((static_cast<float>(rect.width()) - w) / 2.f)), rect.y() + static_cast<int>(std::floor((static_cast<float>(rect.height()) - h) / 2.f)));
	pie_PushUIClip(rect);
	iV_DrawImageAnisotropic(*image.texture, position, Vector2f(0.f, 0.f), Vector2f(w, h), 0.f, pal_RGBA(255, 255, 255, 255));
	pie_PopUIClip();
}

// MARK: - A row

/// A save or replay in the list: its preview, its name and a line about it, any badges, and when it was made
class LibraryRow : public MenuControl
{
public:
	typedef std::function<void (LibraryRow &)> Handler;

	LibraryRow(const std::shared_ptr<const LibraryItem> &rowItem, const std::weak_ptr<LibraryPreviews> &loader) : item(rowItem), previews(loader) {}

	const std::shared_ptr<const LibraryItem> &getItem() const { return item; }
	void setTexts(const WzString &newTitle, const WzString &newSubtitle, const WzString &newWhen);
	const WzString &getTitle() const { return title.getText(); }
	void setBadges(const std::vector<std::pair<WzString, MenuTone>> &newBadges);
	/// Shown in place of when it was made while the row is selected (ex. "Overwrite")
	void setSelectedNote(const WzString &text) { selectedNote.setText(text); }
	void setDivider(bool value) { divider = value; }
	void setOnOpen(const Handler &handler) { onOpen = handler; }

	bool handleKey(MenuKey key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	void openRow();

	std::shared_ptr<const LibraryItem> item;
	std::weak_ptr<LibraryPreviews> previews;
	MenuText title{MenuFont::RowValue};
	MenuText subtitle{MenuFont::RowSub};
	MenuText when{MenuFont::Small};
	MenuText selectedNote{MenuFont::Small};
	std::vector<std::pair<std::unique_ptr<MenuText>, MenuTone>> badges;
	Handler onOpen;
	uint32_t lastRelease = 0;
	bool divider = false;
};

void LibraryRow::setTexts(const WzString &newTitle, const WzString &newSubtitle, const WzString &newWhen)
{
	title.setText(newTitle);
	subtitle.setText(newSubtitle);
	when.setText(newWhen);
}

void LibraryRow::setBadges(const std::vector<std::pair<WzString, MenuTone>> &newBadges)
{
	badges.clear();
	for (const auto &badge : newBadges)
	{
		auto text = std::make_unique<MenuText>(MenuFont::Badge);
		text->setText(badge.first);
		badges.emplace_back(std::move(text), badge.second);
	}
}

void LibraryRow::openRow()
{
	if (onOpen && !disabled)
	{
		// (opening may replace the list this row is in)
		auto handler = onOpen;
		auto self = std::static_pointer_cast<LibraryRow>(shared_from_this());
		handler(*self);
	}
}

bool LibraryRow::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		openRow();
		return true;
	}
	return MenuControl::handleKey(key);
}

void LibraryRow::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
	const bool click = pressed && key == WKEY_PRIMARY;
	MenuControl::released(psContext, key);
	if (!click)
	{
		return;
	}
	const uint32_t now = wzGetTicks();
	if (lastRelease != 0 && now - lastRelease <= DOUBLE_CLICK_MS)
	{
		lastRelease = 0;
		openRow();
		return;
	}
	lastRelease = now;
}

std::string LibraryRow::getTip()
{
	return (title.truncated() || subtitle.truncated()) ? title.getText().toUtf8() + "\n" + subtitle.getText().toUtf8() : std::string();
}

void LibraryRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	skin.drawRow(rect, state, divider);

	// (only the rows in view ask for their details and preview)
	const auto clip = pie_CurrentUIClip();
	const bool inView = !clip.has_value() || (rect.bottom() > clip->top() && rect.top() < clip->bottom());
	auto loader = previews.lock();
	if (loader && inView)
	{
		loader->details(item->ref(), true);
	}

	const int inset = std::max(4, m.rowPadX / 2);
	const int thumbH = std::max(0, rect.height() - 2 * inset);
	const int thumbW = thumbH * 8 / 5;
	int x0 = rect.x() + inset;
	int x1 = rect.right() - m.rowPadX;
	drawPreview(loader.get(), item->ref(), WzRect(x0, rect.y() + inset, thumbW, thumbH), skin, inView);
	x0 += thumbW + m.rowGap;

	MenuText &right = (state.selected && !selectedNote.empty()) ? selectedNote : when;
	if (!right.empty())
	{
		const int w = std::min(right.naturalWidth(skin), std::max(0, (x1 - x0) / 3));
		right.drawRight(skin, WzRect(x1 - w, rect.y(), w, rect.height()), skin.colors().text2);
		x1 -= w + m.rowGap;
	}
	for (auto it = badges.rbegin(); it != badges.rend(); ++it)
	{
		const WzSize size = MenuBadge::sizeFor(*it->first, skin);
		const int w = std::min(size.width(), std::max(0, (x1 - x0) / 3));
		if (w <= 0)
		{
			break;
		}
		MenuBadge::draw(*it->first, it->second, WzRect(x1 - w, rect.y() + (rect.height() - size.height()) / 2, w, size.height()), skin);
		x1 -= w + m.rowGap / 2;
	}
	const int titleH = title.lineSize(skin);
	const int subH = subtitle.lineSize(skin);
	const int top = rect.y() + (rect.height() - titleH - subH) / 2;
	title.drawLeft(skin, WzRect(x0, top, x1 - x0, titleH), skin.rowTextColor(state));
	subtitle.drawLeft(skin, WzRect(x0, top + titleH, x1 - x0, subH), skin.colors().text2);

	const int ring = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
	drawFocus(WzRect(rect.x() + ring, rect.y() + ring, rect.width() - 2 * ring, rect.height() - 2 * ring));
}

int32_t LibraryRow::idealWidth()
{
	return 320;
}

int32_t LibraryRow::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return m.rowHeight + m.rowHeight / 13;
}

// MARK: - The details

/// The selected save's or replay's preview, name and details, with its actions at the foot
class LibraryDetail : public WIDGET
{
public:
	LibraryDetail(LibraryMode screenMode, const std::weak_ptr<LibraryPreviews> &loader) : mode(screenMode), previews(loader) {}
	void initialize();

	void setItem(const std::shared_ptr<const LibraryItem> &newItem, const WzString &newTitle);
	const std::shared_ptr<const LibraryItem> &getItem() const { return item; }
	/// Fills in the details again (they arrived)
	void refresh();
	void setEmptyText(const WzString &text) { emptyText.setText(text); }
	const std::shared_ptr<MenuButton> &primaryButton() const { return primary; }
	const std::shared_ptr<MenuButton> &deleteButton() const { return remove; }
	WzRect previewScreenRect() const;
	const WzString &getTitle() const { return title.getText(); }

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }

private:
	struct Line
	{
		MenuText label{MenuFont::Small};
		MenuText value{MenuFont::Small};
		bool player = false;
		PIELIGHT flag = {};
		bool mark = false;     ///< draws the identity's mark, or the placeholder of an unchecked identity
		IdentityId markId;
	};
	void addLine(const std::string &label, const std::string &value);
	void layOut();
	int lineHeight();

	LibraryMode mode;
	std::weak_ptr<LibraryPreviews> previews;
	std::shared_ptr<const LibraryItem> item;
	MenuText title{MenuFont::Primary};
	MenuText subtitle{MenuFont::RowSub};
	MenuText emptyText{MenuFont::Body};
	std::vector<std::unique_ptr<Line>> lines;
	std::shared_ptr<MenuParagraph> note;
	std::string noteText;
	std::shared_ptr<MenuButton> primary;
	std::shared_ptr<MenuButton> remove;
	WzRect previewArea;
	int textTop = 0;
	int linesBottom = 0;
	uint32_t skinGeneration = UINT32_MAX;
};

void LibraryDetail::initialize()
{
	switch (mode)
	{
		case LibraryMode::Load: primary = MenuButton::make(fromUtf8(_("Load")), MenuButtonKind::Primary, MenuIcon::Play); break;
		case LibraryMode::Save: primary = MenuButton::make(fromUtf8(_("Overwrite")), MenuButtonKind::Primary, MenuIcon::Save); break;
		case LibraryMode::Replays: primary = MenuButton::make(fromUtf8(_("Watch")), MenuButtonKind::Primary, MenuIcon::Eye); break;
	}
	remove = MenuButton::make(WzString(), MenuButtonKind::Danger, MenuIcon::Trash);
	remove->setTip(_("Delete"));
	note = MenuParagraph::make(WzString(), MenuFont::Small);
	attach(primary);
	attach(remove);
	attach(note);
	setItem(nullptr, WzString());
}

void LibraryDetail::addLine(const std::string &label, const std::string &value)
{
	if (value.empty())
	{
		return;
	}
	auto line = std::make_unique<Line>();
	line->label.setText(fromUtf8(label));
	line->value.setText(fromUtf8(value));
	lines.push_back(std::move(line));
}

void LibraryDetail::setItem(const std::shared_ptr<const LibraryItem> &newItem, const WzString &newTitle)
{
	item = newItem;
	title.setText(newTitle);
	primary->show(item != nullptr);
	remove->show(item != nullptr);
	refresh();
}

void LibraryDetail::refresh()
{
	lines.clear();
	subtitle.setText(WzString());
	noteText.clear();
	note->setText(WzString());
	if (!item)
	{
		layOut();
		return;
	}
	static const LibraryItemDetails none;
	auto loader = previews.lock();
	const LibraryItemDetails &details = loader ? loader->details(item->ref(), true) : none;
	if (!item->isReplay)
	{
		const SavedGameEntry &save = item->save;
		std::string line;
		if (mode == LibraryMode::Save)
		{
			line = _("Will be replaced");
		}
		else
		{
			line = save.isAutosave() ? std::string(_("Autosave")) : details.campaign.empty() ? saveKindName(save) : details.campaign;
			joinInto(line, libraryFormatWhen(save.epoch, true));
		}
		subtitle.setText(fromUtf8(line));
		addLine(save.isSkirmish() ? _("Map") : _("Level"), details.levelName);
		addLine(_("Played"), details.gameTime > 0 ? libraryFormatPlayed(details.gameTime) : std::string());
		addLine(_("Version"), details.version);
		std::string campaign = details.campaign;
		if (!campaign.empty() && !details.campaignVersion.empty())
		{
			// TRANSLATORS: an add-on campaign's name and version, ex. "Reclamation 1.4.0"
			campaign = astringf(_("%s %s"), campaign.c_str(), details.campaignVersion.c_str());
		}
		if (!campaign.empty() && !details.campaignAuthor.empty())
		{
			// TRANSLATORS: an add-on campaign and its author, ex. "Reclamation 1.4.0, by DARwins"
			campaign = astringf(_("%s, by %s"), campaign.c_str(), details.campaignAuthor.c_str());
		}
		addLine(_("Campaign"), campaign);
		const auto list = [](const std::vector<std::string> &names) {
			std::string text;
			for (const auto &name : names)
			{
				text += (text.empty() ? "" : ", ") + name;
			}
			return text;
		};
		// TRANSLATORS: the campaign balance mods a save was made with, ex. "Classic Balance"
		addLine(_("Balance"), list(details.balanceMods));
		addLine(_("Mods"), list(details.mods));
	}
	else
	{
		std::string line = item->multiplayer ? _("Multiplayer") : _("Skirmish");
		joinInto(line, matchup(details.players));
		joinInto(line, libraryFormatWhen(item->when, true));
		subtitle.setText(fromUtf8(line));
		for (const auto &player : details.players)
		{
			auto entry = std::make_unique<Line>();
			const int team = 'A' + std::min(std::max(player.team, 0), 25);
			// TRANSLATORS: a player's team in a replay, ex. "Team A"
			entry->label.setText(fromUtf8(astringf(_("Team %c"), team)));
			std::string name = player.you ? std::string(_("You")) : playerName(player);
			if (player.ai)
			{
				joinInto(name, _("AI"));
			}
			if (player.won.has_value())
			{
				// TRANSLATORS: a player's result in a replay, after their name
				joinInto(name, player.won.value() ? _("Won") : _("Lost"));
			}
			entry->value.setText(fromUtf8(name));
			entry->player = true;
			entry->flag = pal_GetTeamColour(player.colour);
			entry->mark = details.logged && !player.ai;
			entry->markId = player.identity;
			lines.push_back(std::move(entry));
		}
		const std::string &version = item->replay.versionString.empty() ? details.version : item->replay.versionString;
		if (!version.empty())
		{
			// TRANSLATORS: the game version a replay was recorded with
			std::string text = astringf(_("Recorded with %s."), version.c_str());
			if (version != version_getVersionString())
			{
				text += std::string(" ") + _("Replays from other versions may not play back.");
			}
			noteText = text;
			note->setText(fromUtf8(text));
		}
	}
	layOut();
}

int LibraryDetail::lineHeight()
{
	MenuSkin &skin = currentMenuSkin();
	return iV_GetTextLineSize(skin.font(MenuFont::Small)) + std::max(3, skin.metrics().gap / 3);
}

void LibraryDetail::layOut()
{
	if (!primary)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX;
	const int innerW = std::max(0, width() - 2 * pad);
	const int buttonH = m.buttonHeight;
	const int buttonsTop = height() - pad - buttonH;
	remove->setGeometry(width() - pad - buttonH, buttonsTop, buttonH, buttonH);
	primary->setGeometry(pad, buttonsTop, std::max(0, innerW - buttonH - m.gap), buttonH);

	const int room = std::max(0, buttonsTop - m.gap - pad);
	const int previewH = std::min(innerW * 9 / 16, room * 9 / 20);
	previewArea = WzRect(pad, pad, innerW, previewH);
	textTop = pad + previewH + m.gap;
	const int titleH = iV_GetTextLineSize(skin.font(MenuFont::Primary));
	const int subH = iV_GetTextLineSize(skin.font(MenuFont::RowSub));
	const int linesTop = textTop + titleH + subH + m.gap / 2;
	const int lineH = lineHeight();
	const int fitting = std::max(0, (buttonsTop - m.gap - linesTop) / std::max(1, lineH));
	linesBottom = linesTop + std::min(static_cast<int>(lines.size()), fitting) * lineH;

	note->setGeometry(pad, linesBottom + m.gap / 2, innerW, 0);
	const int noteH = note->idealHeight();
	note->setGeometry(pad, linesBottom + m.gap / 2, innerW, noteH);
	note->show(!noteText.empty() && note->y() + noteH <= buttonsTop - m.gap);
}

WzRect LibraryDetail::previewScreenRect() const
{
	const WzRect self = screenGeometry();
	return WzRect(self.x() + previewArea.x(), self.y() + previewArea.y(), previewArea.width(), previewArea.height());
}

void LibraryDetail::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut();
	}
}

void LibraryDetail::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	if (!item)
	{
		emptyText.drawCentered(skin, rect, skin.colors().label);
		return;
	}
	auto loader = previews.lock();
	if (previewArea.height() > 0)
	{
		drawPreview(loader.get(), item->ref(), WzRect(rect.x() + previewArea.x(), rect.y() + previewArea.y(), previewArea.width(), previewArea.height()), skin, true);
	}
	const int x = rect.x() + m.rowPadX;
	const int w = std::max(0, rect.width() - 2 * m.rowPadX);
	int y = rect.y() + textTop;
	const int titleH = title.lineSize(skin);
	title.drawLeft(skin, WzRect(x, y, w, titleH), skin.colors().text);
	y += titleH;
	const int subH = subtitle.lineSize(skin);
	subtitle.drawLeft(skin, WzRect(x, y, w, subH), skin.colors().text2);
	y += subH + m.gap / 2;
	const int lineH = lineHeight();
	const int bottom = rect.y() + linesBottom;
	int teamWidth = 0;
	bool marks = false;
	for (const auto &line : lines)
	{
		if (line->player)
		{
			teamWidth = std::max(teamWidth, line->label.naturalWidth(skin));
			marks = marks || line->mark;
		}
	}
	for (const auto &line : lines)
	{
		if (y + lineH > bottom)
		{
			break;
		}
		const WzRect lineRect(x, y, w, lineH);
		if (line->player)
		{
			const int icon = std::min(m.smallIconSize, lineH);
			skin.drawIcon(MenuIcon::Flag, WzRect(x, y + (lineH - icon) / 2, icon, icon), line->flag);
			const int labelX = x + icon + m.rowGap / 2;
			line->label.drawLeft(skin, WzRect(labelX, y, teamWidth, lineH), skin.colors().label);
			int valueX = labelX + teamWidth + m.rowGap;
			if (marks)
			{
				if (line->mark)
				{
					drawIdentityMark(line->markId.empty() ? nullptr : &line->markId, valueX, y + (lineH - icon) / 2, icon);
				}
				valueX += icon + m.rowGap / 2;
			}
			line->value.drawLeft(skin, WzRect(valueX, y, std::max(0, x + w - valueX), lineH), skin.colors().text);
		}
		else
		{
			const int labelW = std::min(line->label.naturalWidth(skin), w / 2);
			line->label.drawLeft(skin, WzRect(x, y, labelW, lineH), skin.colors().label);
			const int valueW = std::max(0, w - labelW - m.rowGap);
			line->value.drawRight(skin, WzRect(x + w - valueW, y, valueW, lineH), skin.colors().text);
		}
		y += lineH;
	}
}

// MARK: - The small parts

/// Over the Save game list: where the save goes ("Saving with your Campaign saves")
class LibrarySaveNote : public WIDGET
{
public:
	explicit LibrarySaveNote(const std::string &text) { label.setText(fromUtf8(text)); }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	MenuText label{MenuFont::Small};
};

void LibrarySaveNote::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const int icon = m.smallIconSize;
	skin.drawIcon(MenuIcon::Flag, WzRect(rect.x(), rect.y() + (rect.height() - icon) / 2, icon, icon), skin.colors().label);
	const int x = rect.x() + icon + m.rowGap / 2;
	label.drawLeft(skin, WzRect(x, rect.y(), std::max(0, rect.right() - x), rect.height()), skin.colors().text2);
}

int32_t LibrarySaveNote::idealWidth()
{
	MenuSkin &skin = currentMenuSkin();
	return skin.metrics().smallIconSize + skin.metrics().rowGap / 2 + label.naturalWidth(skin);
}

int32_t LibrarySaveNote::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	return std::max(label.lineSize(skin), skin.metrics().smallIconSize) + 4;
}

/// The list's pane: any fixed parts at its top (Save game's name field), then the scrolling list under them
class LibraryListPane : public WIDGET
{
public:
	void setParts(const std::vector<std::shared_ptr<WIDGET>> &top, const std::shared_ptr<WIDGET> &list);
	void run(W_CONTEXT *psContext) override;
	void geometryChanged() override { layOut(); }

private:
	void layOut();
	std::vector<std::shared_ptr<WIDGET>> topParts;
	std::shared_ptr<WIDGET> listPart;
	uint32_t skinGeneration = UINT32_MAX;
};

void LibraryListPane::setParts(const std::vector<std::shared_ptr<WIDGET>> &top, const std::shared_ptr<WIDGET> &list)
{
	topParts = top;
	listPart = list;
	for (const auto &part : topParts)
	{
		attach(part);
	}
	attach(listPart);
	layOut();
}

void LibraryListPane::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut();
	}
}

void LibraryListPane::layOut()
{
	int y = 0;
	for (const auto &part : topParts)
	{
		const int h = part->idealHeight();
		part->setGeometry(0, y, width(), h);
		y += h;
	}
	if (listPart)
	{
		listPart->setGeometry(0, y, width(), std::max(0, height() - y));
	}
}

/// Save game's field for a new save's name, and its Save button
class LibraryNameRow : public WIDGET
{
public:
	void setParts(const std::shared_ptr<MenuSearchField> &newField, const std::shared_ptr<MenuButton> &newButton);
	void geometryChanged() override;
	int32_t idealWidth() override { return 320; }
	int32_t idealHeight() override;

private:
	std::shared_ptr<MenuSearchField> field;
	std::shared_ptr<MenuButton> button;
};

void LibraryNameRow::setParts(const std::shared_ptr<MenuSearchField> &newField, const std::shared_ptr<MenuButton> &newButton)
{
	field = newField;
	button = newButton;
	attach(field);
	attach(button);
}

void LibraryNameRow::geometryChanged()
{
	if (!field || !button)
	{
		return;
	}
	const MenuMetrics &m = currentMenuSkin().metrics();
	// (a gap under it, before the list)
	const int rowH = std::max(m.fieldHeight, m.buttonHeight);
	const int buttonW = std::min(button->idealWidth(), width() / 3);
	button->setGeometry(width() - buttonW, (rowH - m.buttonHeight) / 2, buttonW, m.buttonHeight);
	field->setGeometry(0, (rowH - m.fieldHeight) / 2, std::max(0, width() - buttonW - m.gap), m.fieldHeight);
}

int32_t LibraryNameRow::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return std::max(m.fieldHeight, m.buttonHeight) + m.gap / 2;
}

// MARK: - The browser

static const char *screenTitle(LibraryMode mode)
{
	switch (mode)
	{
		case LibraryMode::Load: return _("Load game");
		case LibraryMode::Save: return _("Save game");
		case LibraryMode::Replays: return _("Replays");
	}
	return "";
}

std::shared_ptr<MenuScreenFrame> LibraryBrowser::makeScreen(const LibraryBrowserSpec &spec)
{
	auto frame = MenuScreenFrame::make(fromUtf8(screenTitle(spec.mode)), MenuPanelWidth::Wide);
	frame->setBreadcrumb(spec.breadcrumb);
	if (spec.onBack)
	{
		frame->setOnBack(spec.onBack);
	}
	if (spec.inGame)
	{
		frame->setPublishesHints(false);
	}
	auto browser = std::make_shared<LibraryBrowser>();
	browser->spec = spec;
	browser->frame = frame;
	browser->build();
	frame->setContent(browser);
	frame->setListDetail(browser->listDetail);
	browser->buildActions();
	return frame;
}

std::shared_ptr<LibraryBrowser> LibraryBrowser::fromScreen(const std::shared_ptr<MenuScreenFrame> &frame)
{
	return frame ? std::dynamic_pointer_cast<LibraryBrowser>(frame->content()) : nullptr;
}

void LibraryBrowser::build()
{
	std::weak_ptr<LibraryBrowser> weakSelf = std::static_pointer_cast<LibraryBrowser>(shared_from_this());
	previews = LibraryPreviews::make([weakSelf](const std::string &path) {
		if (auto self = weakSelf.lock())
		{
			self->itemChanged(path);
		}
	});

	searchField = MenuSearchField::make(fromUtf8(spec.mode == LibraryMode::Replays ? _("Search replays") : _("Search saves")));
	searchField->setOnChange([weakSelf](MenuSearchField &, const WzString &text) {
		if (auto self = weakSelf.lock())
		{
			self->search = toLowerAscii(text.toUtf8());
			self->rebuildList();
		}
	});

	if (spec.mode == LibraryMode::Save)
	{
		const bool skirmish = currentGameSaveLocation() == SAVEGAME_LOC_SKI;
		saveNote = std::make_shared<LibrarySaveNote>(skirmish ? _("Saving with your Skirmish saves") : _("Saving with your Campaign saves"));
		attach(saveNote);
	}
	else
	{
		tabs = MenuChoiceBar::makeTabs({WzString(), WzString(), WzString()});
		tab = std::min<size_t>(spec.initialTab, 2);
		tabs->setSelectedIndex(tab);
		tabs->setOnChange([weakSelf](MenuChoiceBar &, size_t index) {
			if (auto self = weakSelf.lock())
			{
				self->tab = index;
				self->selectedKey.clear();
				self->rebuildList();
			}
		});
		attach(tabs);
	}

	list = MenuFadeScrollList::make();
	std::vector<std::shared_ptr<WIDGET>> topParts;
	if (spec.mode == LibraryMode::Save)
	{
		nameField = MenuSearchField::make(fromUtf8(_("Name this save")));
		nameField->setIcon(MenuIcon::Edit);
		nameField->setMaxLength(MAX_SAVE_NAME - 1);
		nameField->setText(fromUtf8(suggestCurrentGameSaveName()));
		nameField->setOnSubmit([weakSelf](MenuSearchField &) {
			if (auto self = weakSelf.lock())
			{
				self->saveNew();
			}
		});
		nameField->setOnChange([weakSelf](MenuSearchField &, const WzString &text) {
			if (auto self = weakSelf.lock())
			{
				self->saveButton->setDisabled(cleanSaveName(text.toUtf8()).empty());
			}
		});
		saveButton = MenuButton::make(fromUtf8(_("Save")), MenuButtonKind::Primary, MenuIcon::Save);
		saveButton->setDisabled(cleanSaveName(nameField->getText().toUtf8()).empty());
		saveButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->saveNew();
			}
		});
		auto nameRow = std::make_shared<LibraryNameRow>();
		nameRow->setParts(nameField, saveButton);
		topParts.push_back(nameRow);
		auto overwriteLabel = MenuSectionLabel::make(fromUtf8(_("Or overwrite")).toUpper());
		overwriteLabel->setMuted(true);
		topParts.push_back(overwriteLabel);
	}
	listPane = std::make_shared<LibraryListPane>();
	listPane->setParts(topParts, list);

	detail = std::make_shared<LibraryDetail>(spec.mode, previews);
	detail->initialize();
	detail->primaryButton()->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->open(self->detail->getItem());
		}
	});
	detail->deleteButton()->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->confirmDelete();
		}
	});

	listDetail = MenuListDetail::make(listPane, detail);
	listDetail->setListFraction(0.6f);
	attach(listDetail);

	loadItems();
	rebuildList();
}

void LibraryBrowser::buildActions()
{
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	actionsCompact = MenuLayout::current().compact();
	actionsBuilt = true;
	screenFrame->clearActions();
	keyHints.reset();
	folderButton.reset();
	if (actionsCompact)
	{
		// (no room: the keys need no hints, and the folder is a desktop's)
		return;
	}
	keyHints = MenuKeyHints::make();
	keyHints->addHint("Esc", _("Back"));
	switch (spec.mode)
	{
		case LibraryMode::Load: keyHints->addHint("Enter", _("Load")); break;
		case LibraryMode::Save: keyHints->addHint("Enter", _("Overwrite")); break;
		case LibraryMode::Replays: keyHints->addHint("Enter", _("Watch")); break;
	}
	keyHints->addHint("Del", _("Delete"));
	screenFrame->addAction(keyHints, true);
#if !defined(__EMSCRIPTEN__)
	const bool replays = spec.mode == LibraryMode::Replays;
	folderButton = MenuButton::make(fromUtf8(replays ? _("Open replays folder") : _("Open saves folder")), MenuButtonKind::Secondary, MenuIcon::Folder);
	std::weak_ptr<LibraryBrowser> weakSelf = std::static_pointer_cast<LibraryBrowser>(shared_from_this());
	folderButton->setOnClick([weakSelf](MenuControl &) {
		auto self = weakSelf.lock();
		if (!self)
		{
			return;
		}
		// The folder of the selected item's kind, else of the tab's
		std::string folder;
		auto row = self->selectedRow();
		if (self->spec.mode == LibraryMode::Replays)
		{
			folder = replaysFolder(row ? row->getItem()->multiplayer : self->tab == 2);
		}
		else if (self->spec.mode == LibraryMode::Save)
		{
			folder = savedGamesFolder(currentGameSaveLocation() == SAVEGAME_LOC_SKI);
		}
		else
		{
			folder = savedGamesFolder(row ? row->getItem()->save.isSkirmish() : self->tab != 0);
		}
		std::string path = std::string(PHYSFS_getWriteDir()) + PHYSFS_getDirSeparator() + folder;
		std::replace(path.begin() + static_cast<std::ptrdiff_t>(path.size() - folder.size()), path.end(), '/', PHYSFS_getDirSeparator()[0]);
		openFolderInDefaultFileManager(path.c_str());
	});
	screenFrame->addAction(folderButton);
#endif
}

void LibraryBrowser::loadItems()
{
	items.clear();
	auto addSaves = [this](const std::vector<SavedGameEntry> &saves) {
		for (const auto &save : saves)
		{
			auto item = std::make_shared<LibraryItem>();
			item->save = save;
			item->key = save.folderPath();
			item->when = save.epoch;
			items.push_back(item);
		}
	};
	switch (spec.mode)
	{
		case LibraryMode::Load:
			addSaves(enumerateSavedGames(false, true));
			addSaves(enumerateSavedGames(true, true));
			break;
		case LibraryMode::Save:
			addSaves(enumerateSavedGames(currentGameSaveLocation()));
			break;
		case LibraryMode::Replays:
			for (bool multiplayer : {false, true})
			{
				for (const auto &replay : enumerateReplays(multiplayer, false))
				{
					auto item = std::make_shared<LibraryItem>();
					item->isReplay = true;
					item->multiplayer = multiplayer;
					item->replay = replay;
					item->key = replay.path;
					item->when = replay.modTime;
					items.push_back(item);
				}
			}
			break;
	}
	std::stable_sort(items.begin(), items.end(), [](const std::shared_ptr<const LibraryItem> &a, const std::shared_ptr<const LibraryItem> &b) {
		return a->when > b->when;
	});
	updateTabLabels();
}

void LibraryBrowser::reload()
{
	loadItems();
	rebuildList();
}

bool LibraryBrowser::inTab(const LibraryItem &item, size_t index) const
{
	switch (spec.mode)
	{
		case LibraryMode::Load:
			if (index == 0) { return !item.save.isSkirmish(); }
			if (index == 1) { return item.save.isSkirmish() && !item.save.isChallenge; }
			return item.save.isChallenge;
		case LibraryMode::Save:
			return true;
		case LibraryMode::Replays:
			return index == 0 || (index == 2) == item.multiplayer;
	}
	return true;
}

bool LibraryBrowser::matchesSearch(const LibraryItem &item) const
{
	if (search.empty())
	{
		return true;
	}
	if (toLowerAscii(item.name()).find(search) != std::string::npos)
	{
		return true;
	}
	const LibraryItemDetails &details = previews->details(item.ref(), false);
	if (toLowerAscii(details.levelName).find(search) != std::string::npos
		|| toLowerAscii(details.campaign).find(search) != std::string::npos)
	{
		return true;
	}
	return std::any_of(details.players.begin(), details.players.end(), [this](const LibraryPlayer &player) {
		return toLowerAscii(player.name).find(search) != std::string::npos
			|| toLowerAscii(playerName(player)).find(search) != std::string::npos;
	});
}

void LibraryBrowser::updateTabLabels()
{
	if (!tabs)
	{
		return;
	}
	size_t counts[3] = {0, 0, 0};
	for (const auto &item : items)
	{
		for (size_t index = 0; index < 3; ++index)
		{
			counts[index] += inTab(*item, index) ? 1 : 0;
		}
	}
	const char *names[3] = {};
	if (spec.mode == LibraryMode::Load)
	{
		names[0] = _("Campaign");
		names[1] = _("Skirmish");
		names[2] = _("Challenges");
	}
	else
	{
		names[0] = _("All");
		names[1] = _("Skirmish");
		names[2] = _("Multiplayer");
	}
	std::vector<WzString> labels;
	std::vector<WzString> countLabels;
	for (size_t index = 0; index < 3; ++index)
	{
		labels.push_back(fromUtf8(names[index]));
		countLabels.push_back(WzString::number(static_cast<unsigned long long>(counts[index])));
	}
	tabs->setLabels(labels);
	tabs->setCounts(countLabels);
	if (tabsInHeader == 1)
	{
		headerBar->layOut();
	}
}

WzString LibraryBrowser::rowTitle(const LibraryItem &item) const
{
	if (!item.isReplay)
	{
		return fromUtf8(item.save.name);
	}
	const LibraryItemDetails &details = previews->details(item.ref(), false);
	if (details.levelName.empty())
	{
		return fromUtf8(item.replay.name);
	}
	std::string title = details.levelName;
	joinInto(title, matchup(details.players));
	return fromUtf8(title);
}

void LibraryBrowser::refreshRow(LibraryRow &row)
{
	const LibraryItem &item = *row.getItem();
	const LibraryItemDetails &details = previews->details(item.ref(), false);
	std::string subtitle;
	std::vector<std::pair<WzString, MenuTone>> badges;
	if (!item.isReplay)
	{
		const SavedGameEntry &save = item.save;
		const std::string played = details.gameTime > 0 ? libraryFormatPlayed(details.gameTime) : std::string();
		if (save.isChallenge || save.isSkirmish())
		{
			subtitle = save.isChallenge ? _("Challenge") : std::string();
			joinInto(subtitle, details.levelName);
			joinInto(subtitle, played);
			if (subtitle.empty())
			{
				subtitle = saveKindName(save);
			}
		}
		else
		{
			subtitle = details.campaign.empty() ? std::string(_("Campaign")) : details.campaign;
			for (const auto &balance : details.balanceMods)
			{
				joinInto(subtitle, balance);
			}
			// TRANSLATORS: game time played, in a saved game's row, ex. "6 h 41 min played"
			joinInto(subtitle, played.empty() ? std::string() : astringf(_("%s played"), played.c_str()));
		}
		if (save.isAutosave())
		{
			badges.emplace_back(fromUtf8(_("Autosave")), MenuTone::Muted);
		}
		if (!details.mods.empty())
		{
			badges.emplace_back(fromUtf8(_("Modded")), MenuTone::Gold);
		}
	}
	else
	{
		subtitle = item.multiplayer ? _("Multiplayer") : _("Skirmish");
		const std::string who = sides(details.players);
		if (!who.empty())
		{
			joinInto(subtitle, who);
		}
		else if (!details.players.empty())
		{
			joinInto(subtitle, astringf(ngettext("%zu player", "%zu players", details.players.size()), details.players.size()));
		}
		const std::string &version = item.replay.versionString.empty() ? details.version : item.replay.versionString;
		if (!version.empty() && version != version_getVersionString())
		{
			badges.emplace_back(fromUtf8(version), MenuTone::Gold);
		}
	}
	row.setTexts(rowTitle(item), fromUtf8(subtitle), fromUtf8(libraryFormatWhen(item.when)));
	row.setBadges(badges);
}

void LibraryBrowser::rebuildList()
{
	list->clear();
	rows.clear();
	groupLabels.clear();
	std::weak_ptr<LibraryBrowser> weakSelf = std::static_pointer_cast<LibraryBrowser>(shared_from_this());
	int lastGroup = -1;
	std::shared_ptr<LibraryRow> previous;
	for (const auto &item : items)
	{
		if (!inTab(*item, tab) || !matchesSearch(*item))
		{
			continue;
		}
		const int group = whenGroup(item->when);
		if (group != lastGroup)
		{
			auto label = MenuSectionLabel::make(groupLabel(group));
			label->setMuted(true);
			list->addItem(label);
			groupLabels.push_back(label);
			lastGroup = group;
			previous.reset();
		}
		auto row = std::make_shared<LibraryRow>(item, previews);
		refreshRow(*row);
		if (spec.mode == LibraryMode::Save)
		{
			row->setSelectedNote(fromUtf8(_("Overwrite")));
		}
		std::weak_ptr<LibraryRow> weakRow = row;
		row->setOnClick([weakSelf, weakRow](MenuControl &) {
			auto self = weakSelf.lock();
			auto clicked = weakRow.lock();
			if (self && clicked)
			{
				self->select(clicked, true);
			}
		});
		row->setOnOpen([weakSelf](LibraryRow &opened) {
			if (auto self = weakSelf.lock())
			{
				self->open(opened.getItem());
			}
		});
		if (previous)
		{
			previous->setDivider(true);
		}
		list->addItem(row);
		rows.push_back(row);
		previous = row;
	}
	if (rows.empty())
	{
		std::string empty;
		if (!search.empty())
		{
			empty = spec.mode == LibraryMode::Replays ? _("No replays match the search.") : _("No saves match the search.");
		}
		else if (spec.mode == LibraryMode::Replays)
		{
			empty = _("No replays yet. Skirmish and multiplayer games are recorded as you play them.");
		}
		else if (spec.mode == LibraryMode::Save)
		{
			empty = _("No saves to overwrite yet.");
		}
		else
		{
			empty = _("No saves of this kind yet.");
		}
		list->addItem(MenuParagraph::make(fromUtf8(empty)));
	}
	detail->setEmptyText(fromUtf8(rows.empty() ? "" : (spec.mode == LibraryMode::Save ? _("Pick a save to overwrite") : _("Pick one to see its details"))));

	// Keep the selection where it can (else the newest)
	std::shared_ptr<LibraryRow> keep;
	for (const auto &row : rows)
	{
		if (row->getItem()->key == selectedKey)
		{
			keep = row;
			break;
		}
	}
	if (!keep && !rows.empty() && spec.mode != LibraryMode::Save)
	{
		keep = rows.front();
	}
	select(keep, false);
}

void LibraryBrowser::select(const std::shared_ptr<LibraryRow> &row, bool showDetailPane)
{
	for (const auto &other : rows)
	{
		other->setSelected(other == row);
	}
	selectedKey = row ? row->getItem()->key : std::string();
	detail->setItem(row ? row->getItem() : nullptr, row ? rowTitle(*row->getItem()) : WzString());
	if (row && showDetailPane && listDetail->singlePane())
	{
		listDetail->showDetail(true);
	}
}

std::shared_ptr<LibraryRow> LibraryBrowser::selectedRow() const
{
	for (const auto &row : rows)
	{
		if (row->isSelected())
		{
			return row;
		}
	}
	return nullptr;
}

void LibraryBrowser::itemChanged(const std::string &path)
{
	for (const auto &row : rows)
	{
		if (row->getItem()->key == path)
		{
			refreshRow(*row);
			if (row->isSelected())
			{
				detail->setItem(row->getItem(), rowTitle(*row->getItem()));
			}
			break;
		}
	}
}

void LibraryBrowser::open(const std::shared_ptr<const LibraryItem> &item)
{
	if (!item)
	{
		return;
	}
	// (after the widgets have run: loading replaces the screen)
	switch (spec.mode)
	{
		case LibraryMode::Load:
			if (spec.onLoad)
			{
				auto handler = spec.onLoad;
				const SavedGameEntry entry = item->save;
				widgScheduleTask([handler, entry]() { handler(entry); });
			}
			break;
		case LibraryMode::Save:
			if (spec.onSave)
			{
				auto handler = spec.onSave;
				const SavedGameEntry entry = item->save;
				widgScheduleTask([handler, entry]() { handler(entry.name, {entry}); });
			}
			break;
		case LibraryMode::Replays:
			if (spec.onWatch)
			{
				auto handler = spec.onWatch;
				const ReplayEntry entry = item->replay;
				widgScheduleTask([handler, entry]() { handler(entry); });
			}
			break;
	}
}

void LibraryBrowser::saveNew()
{
	if (!nameField || !spec.onSave)
	{
		return;
	}
	const std::string name = cleanSaveName(nameField->getText().toUtf8());
	if (name.empty())
	{
		return;
	}
	std::vector<SavedGameEntry> replacing;
	for (const auto &item : items)
	{
		if (toLowerAscii(item->save.name) == toLowerAscii(name))
		{
			replacing.push_back(item->save);
		}
	}
	auto handler = spec.onSave;
	if (replacing.empty())
	{
		widgScheduleTask([handler, name]() { handler(name, {}); });
		return;
	}
	MenuConfirmDialog confirm;
	confirm.title = fromUtf8(_("Replace this save?"));
	// TRANSLATORS: %s is a save's name
	confirm.message = fromUtf8(astringf(_("There's already a save named \"%s\". Saving replaces it."), name.c_str()));
	confirm.confirmLabel = fromUtf8(_("Replace"));
	confirm.cancelLabel = fromUtf8(_("Cancel"));
	confirm.destructive = true;
	confirm.onConfirm = [handler, name, replacing]() { handler(name, replacing); };
	dialog = menuShowConfirmDialog(confirm, screenPointer.lock());
}

void LibraryBrowser::confirmDelete()
{
	auto row = selectedRow();
	if (!row)
	{
		return;
	}
	auto item = row->getItem();
	MenuConfirmDialog confirm;
	confirm.title = fromUtf8(item->isReplay ? _("Delete this replay?") : _("Delete this save?"));
	// TRANSLATORS: %s is a save's or replay's name
	confirm.message = fromUtf8(astringf(_("\"%s\" will be deleted. This can't be undone."), item->name().c_str()));
	confirm.confirmLabel = fromUtf8(_("Delete"));
	confirm.cancelLabel = fromUtf8(_("Cancel"));
	confirm.destructive = true;
	std::weak_ptr<LibraryBrowser> weakSelf = std::static_pointer_cast<LibraryBrowser>(shared_from_this());
	confirm.onConfirm = [weakSelf, item]() {
		if (auto self = weakSelf.lock())
		{
			self->deleteItem(item);
		}
	};
	dialog = menuShowConfirmDialog(confirm, screenPointer.lock());
}

void LibraryBrowser::deleteItem(const std::shared_ptr<const LibraryItem> &item)
{
	if (item->isReplay)
	{
		deleteReplay(item->replay);
	}
	else
	{
		deleteSavedGame(item->save);
	}
	previews->forget(item->key);
	// The next row takes the selection (else the one before)
	auto it = std::find_if(rows.begin(), rows.end(), [&item](const std::shared_ptr<LibraryRow> &row) { return row->getItem() == item; });
	selectedKey.clear();
	if (it != rows.end())
	{
		if (it + 1 != rows.end())
		{
			selectedKey = (*(it + 1))->getItem()->key;
		}
		else if (it != rows.begin())
		{
			selectedKey = (*(it - 1))->getItem()->key;
		}
	}
	items.erase(std::remove(items.begin(), items.end(), item), items.end());
	updateTabLabels();
	rebuildList();
}

void LibraryBrowser::layOut()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	// Compact: the tabs go in the header, before the search
	const bool tabsUp = tabs && MenuLayout::current().compact();
	if ((tabsUp ? 1 : 0) != tabsInHeader)
	{
		tabsInHeader = tabsUp ? 1 : 0;
		placeHeader(tabsUp);
	}
	int top = 0;
	if (tabs && !tabsUp)
	{
		const int h = tabs->idealHeight();
		tabs->setGeometry(0, 0, std::min(width(), tabs->idealWidth()), h);
		top = h + m.gap;
	}
	if (saveNote)
	{
		const int h = saveNote->idealHeight();
		saveNote->setGeometry(0, 0, width(), h);
		top = h + m.gap;
	}
	listDetail->setGeometry(0, top, width(), std::max(0, height() - top));
}

void LibraryBrowser::placeHeader(bool tabsUp)
{
	auto screenFrame = frame.lock();
	if (screenFrame == nullptr)
	{
		return;
	}
	if (headerBar == nullptr)
	{
		headerBar = std::make_shared<MenuHeaderBar>();
	}
	if (tabsUp)
	{
		headerBar->left = {tabs};
		headerBar->right = {searchField};
		screenFrame->setHeaderAccessoryInset(0);
		screenFrame->setHeaderAccessory(headerBar);
		detach(tabs);
		headerBar->attach(tabs);
		headerBar->attach(searchField);
		return;
	}
	if (tabs && tabs->parent() == headerBar)
	{
		headerBar->detach(tabs);
		attach(tabs);
	}
	if (searchField->parent() == headerBar)
	{
		headerBar->detach(searchField);
	}
	screenFrame->setHeaderAccessoryInset(-1);
	screenFrame->setHeaderAccessory(searchField);
}

void LibraryBrowser::geometryChanged()
{
	if (listDetail)
	{
		layOut();
	}
}

void LibraryBrowser::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut();
	}
	if (actionsBuilt && !actionsRebuildScheduled && MenuLayout::current().compact() != actionsCompact)
	{
		// Not now: the actions are the frame's own children, and the frame is running through them
		actionsRebuildScheduled = true;
		std::weak_ptr<LibraryBrowser> weakSelf = std::static_pointer_cast<LibraryBrowser>(shared_from_this());
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->actionsRebuildScheduled = false;
				self->buildActions();
			}
		});
	}
	if (W_EDITBOX::currentEditBox() != nullptr || menuOverlayOpen(screenPointer.lock()))
	{
		return;
	}
	auto screenFrame = frame.lock();
	// The keyboard's focus selects the row it's on
	if (screenFrame)
	{
		if (auto row = std::dynamic_pointer_cast<LibraryRow>(screenFrame->focusedControl()))
		{
			if (!row->isSelected())
			{
				select(row, false);
			}
		}
	}
	if (keyPressed(KEY_DELETE))
	{
		confirmDelete();
	}
}

// MARK: - For tests

size_t LibraryBrowser::tabCount() const
{
	return tabs ? tabs->count() : 0;
}

void LibraryBrowser::selectTab(size_t index)
{
	if (tabs && index < tabs->count())
	{
		tabs->setSelectedIndex(index, true);
	}
}

void LibraryBrowser::selectRow(size_t index)
{
	if (index < rows.size())
	{
		select(rows[index], true);
		menuEnsureVisible(*rows[index]);
	}
}

void LibraryBrowser::setSearch(const std::string &text)
{
	searchField->setText(fromUtf8(text));
	search = toLowerAscii(text);
	rebuildList();
}

void LibraryBrowser::showDetails(bool value)
{
	listDetail->showDetail(value);
}

std::vector<LibraryPart> LibraryBrowser::describe() const
{
	std::vector<LibraryPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	auto add = [&parts](const std::string &name, const WzRect &rect, bool shown, bool selected, int minHeight, const std::string &text) {
		parts.push_back(LibraryPart{name, rect, shown, selected, minHeight, text});
	};
	auto shownOnScreen = [](const std::shared_ptr<WIDGET> &widget) {
		for (WIDGET *at = widget.get(); at != nullptr; at = at->parent().get())
		{
			if (!at->visible())
			{
				return false;
			}
		}
		return true;
	};
	auto screenFrame = frame.lock();
	if (screenFrame)
	{
		add("panel", screenFrame->panelRect(), true, false, 0, "");
		add("content", screenFrame->contentRect(), true, false, 0, "");
	}
	add("search", searchField->screenGeometry(), shownOnScreen(searchField), false, 0, searchField->getText().toUtf8());
	if (tabs)
	{
		const WzRect bar = tabs->screenGeometry();
		auto rects = const_cast<MenuChoiceBar &>(*tabs).itemRects();
		for (size_t i = 0; i < rects.size(); ++i)
		{
			const WzRect rect(bar.x() + rects[i].x(), bar.y() + rects[i].y(), rects[i].width(), rects[i].height());
			add("tab:" + std::to_string(i), rect, shownOnScreen(tabs), i == tab, 0, "");
		}
	}
	if (saveNote)
	{
		add("save-note", saveNote->screenGeometry(), shownOnScreen(saveNote), false, 0, "");
	}
	if (nameField)
	{
		add("name-field", nameField->screenGeometry(), shownOnScreen(nameField), false, 0, nameField->getText().toUtf8());
		add("button:save", saveButton->screenGeometry(), shownOnScreen(saveButton), false, m.minTouchHeight, "");
	}
	const WzRect listRect = list->screenGeometry();
	add("list", listRect, shownOnScreen(list), false, 0, "");
	auto inList = [&listRect](const WzRect &rect) { return rect.bottom() > listRect.top() && rect.top() < listRect.bottom(); };
	for (size_t i = 0; i < groupLabels.size(); ++i)
	{
		const WzRect rect = groupLabels[i]->screenGeometry();
		add("group:" + std::to_string(i), rect, shownOnScreen(groupLabels[i]) && inList(rect), false, 0, "");
	}
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const WzRect rect = rows[i]->screenGeometry();
		add("row:" + std::to_string(i), rect, shownOnScreen(rows[i]) && inList(rect), rows[i]->isSelected(), m.minTouchHeight, rows[i]->getTitle().toUtf8());
	}
	add("detail", detail->screenGeometry(), shownOnScreen(detail), false, 0, detail->getTitle().toUtf8());
	add("preview", detail->previewScreenRect(), shownOnScreen(detail) && detail->getItem() != nullptr, false, 0, "");
	add("button:primary", detail->primaryButton()->screenGeometry(), shownOnScreen(detail->primaryButton()), false, m.minTouchHeight, "");
	add("button:delete", detail->deleteButton()->screenGeometry(), shownOnScreen(detail->deleteButton()), false, m.minTouchHeight, "");
	if (keyHints)
	{
		add("hints", keyHints->screenGeometry(), shownOnScreen(keyHints), false, 0, "");
	}
	if (folderButton)
	{
		add("button:folder", folderButton->screenGeometry(), shownOnScreen(folderButton), false, m.minTouchHeight, "");
	}
	return parts;
}
