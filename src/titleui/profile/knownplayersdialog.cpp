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

#include "knownplayersdialog.h"
#include "profilewidgets.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/widget/form.h"

#include "src/identitymarks.h"
#include "src/knownplayers.h"
#include "src/multiplay.h"
#include "src/multistat.h"
#include "src/profiles.h"
#include "src/titleui/lobby/lobbymenus.h"
#include "src/titleui/lobby/lobbyplayercard.h"
#include "src/titleui/lobby/lobbywidgets.h"
#include "src/titleui/menu/menudialog.h"
#include "src/titleui/menu/menuframe.h"
#include "src/titleui/menu/menulayout.h"
#include "src/titleui/menu/menulist.h"
#include "src/titleui/menu/menuskin.h"
#include "src/titleui/menu/menuwidgets.h"

#include <algorithm>
#include <cctype>
#include <ctime>

#define KNOWNPLAYERS_ALIAS_CHARACTERS	24
#define KNOWNPLAYERS_NOTE_CHARACTERS	280

namespace
{

enum class Filter : uint8_t
{
	All,
	Alias,
	Note,
	Muted,
};

enum class Sort : uint8_t
{
	LastMet,
	Name,
	Games,
};

std::weak_ptr<W_SCREEN> openDialog;
std::weak_ptr<WIDGET> openPanel;
std::weak_ptr<MenuScreenFrame> openFrame;

WzString text(const std::string &utf8)
{
	return WzString::fromUtf8(utf8);
}

int scaled(int value)
{
	return profileScaled(currentMenuSkin(), value);
}

WzRect localRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

std::string lowered(std::string value)
{
	for (auto &ch : value)
	{
		ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
	}
	return value;
}

const std::string &shownName(const KnownPlayerEntry &entry)
{
	return entry.alias.empty() ? entry.names.front() : entry.alias;
}

std::tm localTime(int64_t epoch)
{
	const std::time_t time = static_cast<std::time_t>(epoch);
	std::tm local = {};
#if defined(_WIN32)
	localtime_s(&local, &time);
#else
	localtime_r(&time, &local);
#endif
	return local;
}

/// "met today", "met yesterday", "met 28 Nov" (with the year, before this one), or "previously met" for a player
/// known from knownPlayers.db and not met since
std::string metText(int64_t when)
{
	if (when == 0)
	{
		// TRANSLATORS: in the Known players list, for a player an earlier version of the game knew, not met since
		return _("previously met");
	}
	const std::tm then = localTime(when);
	const std::tm now = localTime(static_cast<int64_t>(std::time(nullptr)));
	std::tm yesterday = now;
	yesterday.tm_mday -= 1;
	std::mktime(&yesterday);
	if (then.tm_year == now.tm_year && then.tm_yday == now.tm_yday)
	{
		// TRANSLATORS: when your game last saw a player, in the Known players list
		return _("met today");
	}
	if (then.tm_year == yesterday.tm_year && then.tm_yday == yesterday.tm_yday)
	{
		return _("met yesterday");
	}
	// TRANSLATORS: when your game last saw a player, ex. "met 28 Nov"
	return astringf(_("met %s"), profileFormatDate(when, then.tm_year != now.tm_year).c_str());
}

std::string gamesText(uint32_t games)
{
	// TRANSLATORS: games played with a player, in the Known players list
	return astringf(npgettext("known players", "%u game", "%u games", games), games);
}

/// "as Kestrel · met today · 2 games"
std::string rowDetail(const KnownPlayerEntry &entry)
{
	std::string detail;
	if (!entry.alias.empty() && entry.alias != entry.names.front())
	{
		detail = astringf(_("as %s"), entry.names.front().c_str()) + " · ";
	}
	detail += metText(entry.lastSeen);
	if (entry.games > 0)
	{
		detail += " · " + gamesText(entry.games);
	}
	return detail;
}

// MARK: - A row

/// A player in the list: their mark, your alias (with its tag) or their name, the line under it, and Muted
class KnownPlayerRow : public MenuControl
{
public:
	explicit KnownPlayerRow(const KnownPlayerEntry &rowEntry) : entry(rowEntry)
	{
		title.setText(text(shownName(entry)));
		detail.setText(text(rowDetail(entry)));
	}

	const KnownPlayerEntry &getEntry() const { return entry; }
	void setMuted(bool muted) { entry.muted = muted; }
	void setDivider(bool value) { divider = value; }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override
	{
		return (title.truncated() || detail.truncated()) ? title.getText().toUtf8() + "\n" + detail.getText().toUtf8() : std::string();
	}
	int32_t idealHeight() override
	{
		return currentMenuSkin().metrics().rowHeight;
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		skin.drawRow(rect, menuState(), divider);
		const int inset = std::max(4, m.rowPadX / 2);
		const int mark = std::max(0, rect.height() - 2 * inset);
		int x = rect.x() + inset;
		drawIdentityMark(&entry.id, x, rect.y() + (rect.height() - mark) / 2, mark);
		x += mark + m.rowGap;
		int right = rect.right() - m.rowPadX;
		if (entry.muted)
		{
			const int icon = m.smallIconSize;
			skin.drawIcon(MenuIcon::ChatOff, WzRect(right - icon, rect.y() + (rect.height() - icon) / 2, icon, icon), c.label);
			right -= icon + m.gap / 2;
		}
		const int titleH = title.lineSize(skin);
		const int detailH = detail.lineSize(skin);
		const int top = rect.y() + (rect.height() - titleH - detailH) / 2;
		int titleX = x;
		if (!entry.alias.empty())
		{
			const int icon = m.smallIconSize;
			skin.drawIcon(MenuIcon::Tag, WzRect(titleX, top + (titleH - icon) / 2, icon, icon), c.gold);
			titleX += icon + m.gap / 3;
		}
		title.drawLeft(skin, WzRect(titleX, top, std::max(0, right - titleX), titleH), c.text);
		detail.drawLeft(skin, WzRect(x, top + titleH, std::max(0, right - x), detailH), c.text2);
	}

private:
	KnownPlayerEntry entry;
	MenuText title{MenuFont::RowValue};
	MenuText detail{MenuFont::RowSub};
	bool divider = false;
};

/// A label and a note under it, with a switch at the right
class KnownPlayersSwitchRow : public WIDGET
{
public:
	static std::shared_ptr<KnownPlayersSwitchRow> make(const WzString &labelText, const WzString &noteText, const std::shared_ptr<MenuToggle> &rowToggle)
	{
		auto row = std::make_shared<KnownPlayersSwitchRow>();
		row->label.setText(labelText);
		row->noteText = noteText;
		row->toggle = rowToggle;
		row->attach(rowToggle);
		return row;
	}
	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		layOutNote(textWidth());
		return std::max(toggle->idealHeight(), label.lineSize(skin) + static_cast<int>(noteLines.size()) * noteLineHeight()) + scaled(8);
	}
	void geometryChanged() override
	{
		const int w = toggle->idealWidth();
		const int h = toggle->idealHeight();
		toggle->setGeometry(std::max(0, width() - w), (height() - h) / 2, w, h);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const int w = textWidth();
		layOutNote(w);
		const int labelH = label.lineSize(skin);
		const int noteH = static_cast<int>(noteLines.size()) * noteLineHeight();
		int y = rect.y() + (rect.height() - labelH - noteH) / 2;
		label.drawLeft(skin, WzRect(rect.x(), y, w, labelH), skin.colors().text);
		y += labelH;
		for (auto &line : noteLines)
		{
			line->drawLeft(skin, WzRect(rect.x(), y, w, noteLineHeight()), skin.colors().text2);
			y += noteLineHeight();
		}
	}

private:
	int textWidth() { return std::max(1, width() - toggle->idealWidth() - currentMenuSkin().metrics().gap); }
	int noteLineHeight() const { return iV_GetTextLineSize(currentMenuSkin().font(MenuFont::Small)) + 1; }
	/// The note's words in lines that fit \p w
	void layOutNote(int w)
	{
		MenuSkin &skin = currentMenuSkin();
		if (w == laidOutWidth && skin.generation() == laidOutGeneration)
		{
			return;
		}
		laidOutWidth = w;
		laidOutGeneration = skin.generation();
		noteLines.clear();
		const iV_fonts font = skin.font(MenuFont::Small);
		WzString line;
		auto addLine = [this](const WzString &value) {
			auto text = std::make_unique<MenuText>(MenuFont::Small);
			text->setText(value);
			noteLines.push_back(std::move(text));
		};
		for (const auto &word : noteText.split(WzString::fromUtf8(" ")))
		{
			const WzString candidate = line.isEmpty() ? word : line + " " + word;
			if (!line.isEmpty() && iV_GetTextWidth(candidate, font) > static_cast<unsigned>(w))
			{
				addLine(line);
				line = word;
			}
			else
			{
				line = candidate;
			}
		}
		if (!line.isEmpty())
		{
			addLine(line);
		}
	}

	std::shared_ptr<MenuToggle> toggle;
	MenuText label{MenuFont::BodyBold};
	WzString noteText;
	std::vector<std::unique_ptr<MenuText>> noteLines;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

/// Empty space in the details
class KnownPlayersGap : public WIDGET
{
public:
	explicit KnownPlayersGap(int regular) : regularHeight(regular)
	{
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override { return scaled(regularHeight); }
	void display(int, int) override {}

private:
	int regularHeight = 8;
};

/// Buttons in a line: some at the left, some at the right
class KnownPlayersButtons : public WIDGET
{
public:
	void add(const std::shared_ptr<MenuButton> &button, bool right)
	{
		(right ? rightButtons : leftButtons).push_back(button);
		attach(button);
	}
	int32_t idealHeight() override
	{
		return currentMenuSkin().metrics().buttonHeight;
	}
	void geometryChanged() override
	{
		const int gap = currentMenuSkin().metrics().gap / 2;
		int x = 0;
		for (auto &button : leftButtons)
		{
			const int w = button->idealWidth();
			button->setGeometry(x, 0, w, height());
			x += w + gap;
		}
		x = width();
		for (auto it = rightButtons.rbegin(); it != rightButtons.rend(); ++it)
		{
			const int w = (*it)->idealWidth();
			x -= w;
			(*it)->setGeometry(x, 0, w, height());
			x -= gap;
		}
	}
	void display(int, int) override {}

private:
	std::vector<std::shared_ptr<MenuButton>> leftButtons;
	std::vector<std::shared_ptr<MenuButton>> rightButtons;
};

// MARK: - The panel

class KnownPlayersPanel : public WIDGET
{
public:
	void initialize(const std::weak_ptr<W_SCREEN> &dialogScreen, const IdentityId &select);
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	void close();
	void searchFor(const std::string &typed) { search->setText(WzString::fromUtf8(typed)); }
	const std::vector<KnownPlayerEntry> &listed() const { return entries; }
	/// For the top right of the screen's header
	const std::shared_ptr<MenuSearchField> &searchField() const { return search; }

private:
	void layOut();
	/// Reads the store again, keeping the chosen player (or the one at the same place in the list)
	void reload();
	void fillList();
	void choose(const IdentityId &id);
	void buildDetail();
	void updateChips();
	void openSortMenu();
	void save();
	void setMuted(bool muted);
	void askToForget();
	const KnownPlayerEntry *chosenEntry() const;
	std::shared_ptr<KnownPlayersPanel> self() { return std::static_pointer_cast<KnownPlayersPanel>(shared_from_this()); }

	std::weak_ptr<W_SCREEN> screen;
	IdentityId me;
	std::vector<KnownPlayerEntry> entries;
	IdentityId chosen;
	Filter filter = Filter::All;
	Sort sort = Sort::LastMet;
	WzString searched;

	MenuText subtitle{MenuFont::Small};
	std::shared_ptr<MenuSearchField> search;
	std::shared_ptr<MenuChip> sortChip;
	std::shared_ptr<MenuFlowRow> chipRow;
	std::vector<std::shared_ptr<MenuChip>> chips;
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<MenuParagraph> listEmpty;
	std::shared_ptr<MenuFadeScrollList> detail;
	std::shared_ptr<LobbyTextField> aliasField;
	std::shared_ptr<LobbyTextArea> noteField;
	WzRect detailCard;
	uint32_t skinGeneration = UINT32_MAX;
	bool closing = false;
};

void KnownPlayersPanel::initialize(const std::weak_ptr<W_SCREEN> &dialogScreen, const IdentityId &select)
{
	screen = dialogScreen;
	initKnownPlayers();
	if (const Profile *profile = activeProfile())
	{
		me = profile->id();
	}
	else if (!getMultiStats(selectedPlayer).identity.empty())
	{
		me = getMultiStats(selectedPlayer).identity.id();
	}
	chosen = select;
	subtitle.setText(text(_("Players you've met. Your aliases and notes stay on this device.")));
	std::weak_ptr<KnownPlayersPanel> weakSelf = self();

	search = MenuSearchField::make(text(_("Search names, aliases, notes")));
	search->setMaxLength(64);
	search->setFitsPlaceholder(true);
	sortChip = MenuChip::make(WzString(), false);
	sortChip->setOpensMenu(true);
	sortChip->setOnClick([weakSelf](MenuControl &) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->openSortMenu();
		}
	});
	attach(sortChip);
	chipRow = MenuFlowRow::make();
	chipRow->setSpacing(6);
	const char *const filterNames[] = {N_("All"), N_("With an alias"), N_("With a note"), N_("Muted")};
	for (size_t i = 0; i < 4; ++i)
	{
		auto chip = MenuChip::make(text(gettext(filterNames[i])), false);
		const Filter value = static_cast<Filter>(i);
		chip->setOnClick([weakSelf, value](MenuControl &) {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->filter = value;
				strongSelf->fillList();
			}
		});
		chips.push_back(chip);
		chipRow->addWidget(chip);
	}
	attach(chipRow);
	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);
	listEmpty = MenuParagraph::make(WzString(), MenuFont::Small, true);
	attach(listEmpty);
	detail = MenuFadeScrollList::make();
	detail->setItemSpacing(0);
	attach(detail);
	reload();
}

void KnownPlayersPanel::close()
{
	if (closing)
	{
		return;
	}
	closing = true;
	lobbyCloseMenu();
	auto dialogScreen = screen;
	widgScheduleTask([dialogScreen]() {
		if (auto strongScreen = dialogScreen.lock())
		{
			widgRemoveOverlayScreen(strongScreen);
		}
	});
}

const KnownPlayerEntry *KnownPlayersPanel::chosenEntry() const
{
	auto found = std::find_if(entries.begin(), entries.end(), [this](const KnownPlayerEntry &entry) { return entry.id == chosen; });
	return found == entries.end() ? nullptr : &*found;
}

void KnownPlayersPanel::reload()
{
	std::vector<IdentityId> mine = ownProfileIds();
	if (!me.empty())
	{
		mine.push_back(me);
	}
	entries = getKnownPlayers(mine);
	fillList();
}

void KnownPlayersPanel::updateChips()
{
	size_t counts[4] = {entries.size(), 0, 0, 0};
	for (const auto &entry : entries)
	{
		counts[1] += entry.alias.empty() ? 0 : 1;
		counts[2] += entry.note.empty() ? 0 : 1;
		counts[3] += entry.muted ? 1 : 0;
	}
	for (size_t i = 0; i < chips.size(); ++i)
	{
		chips[i]->setCount(static_cast<int>(counts[i]));
		chips[i]->setSelected(static_cast<size_t>(filter) == i);
	}
	const char *const sortNames[] = {N_("Last met"), N_("Name"), N_("Games")};
	sortChip->setLabel(text(gettext(sortNames[static_cast<size_t>(sort)])));
	chipRow->relayOut();
}

void KnownPlayersPanel::fillList()
{
	updateChips();
	const std::string needle = lowered(searched.trimmed().toUtf8());
	std::vector<const KnownPlayerEntry *> shown;
	for (const auto &entry : entries)
	{
		const bool kept = filter == Filter::All
			|| (filter == Filter::Alias && !entry.alias.empty())
			|| (filter == Filter::Note && !entry.note.empty())
			|| (filter == Filter::Muted && entry.muted);
		if (!kept)
		{
			continue;
		}
		if (!needle.empty())
		{
			bool found = lowered(entry.alias).find(needle) != std::string::npos || lowered(entry.note).find(needle) != std::string::npos;
			for (const auto &name : entry.names)
			{
				found = found || lowered(name).find(needle) != std::string::npos;
			}
			if (!found)
			{
				continue;
			}
		}
		shown.push_back(&entry);
	}
	if (sort == Sort::LastMet)
	{
		// (getKnownPlayers() gives the last met first. Those not met since the import follow, by name.)
		std::stable_sort(shown.begin(), shown.end(), [](const KnownPlayerEntry *a, const KnownPlayerEntry *b) {
			if ((a->lastSeen == 0) != (b->lastSeen == 0))
			{
				return a->lastSeen != 0;
			}
			return a->lastSeen == 0 && lowered(shownName(*a)) < lowered(shownName(*b));
		});
	}
	else if (sort == Sort::Name)
	{
		std::stable_sort(shown.begin(), shown.end(), [](const KnownPlayerEntry *a, const KnownPlayerEntry *b) { return lowered(shownName(*a)) < lowered(shownName(*b)); });
	}
	else if (sort == Sort::Games)
	{
		std::stable_sort(shown.begin(), shown.end(), [](const KnownPlayerEntry *a, const KnownPlayerEntry *b) { return a->games > b->games; });
	}

	list->clear();
	std::weak_ptr<KnownPlayersPanel> weakSelf = self();
	bool chosenShown = false;
	for (size_t i = 0; i < shown.size(); ++i)
	{
		auto row = std::make_shared<KnownPlayerRow>(*shown[i]);
		row->setDivider(i + 1 < shown.size());
		const IdentityId entryId = shown[i]->id;
		row->setSelected(entryId == chosen);
		chosenShown = chosenShown || entryId == chosen;
		row->setOnClick([weakSelf, entryId](MenuControl &) {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->choose(entryId);
			}
		});
		list->addItem(row);
	}
	if (entries.empty())
	{
		listEmpty->setText(text(_("Players show here once your game has verified them in a lobby.")));
	}
	else
	{
		listEmpty->setText(shown.empty() ? text(_("No players match.")) : WzString());
	}
	if (!chosenShown)
	{
		chosen = shown.empty() ? IdentityId() : shown.front()->id;
		for (size_t i = 0; i < list->numItems(); ++i)
		{
			auto row = std::static_pointer_cast<KnownPlayerRow>(list->getItemAtIdx(i));
			row->setSelected(row->getEntry().id == chosen);
		}
	}
	buildDetail();
}

void KnownPlayersPanel::choose(const IdentityId &chosenId)
{
	if (chosenId == chosen)
	{
		return;
	}
	chosen = chosenId;
	for (size_t i = 0; i < list->numItems(); ++i)
	{
		auto row = std::static_pointer_cast<KnownPlayerRow>(list->getItemAtIdx(i));
		row->setSelected(row->getEntry().id == chosen);
	}
	buildDetail();
}

void KnownPlayersPanel::buildDetail()
{
	detail->clear();
	aliasField.reset();
	noteField.reset();
	const KnownPlayerEntry *entry = chosenEntry();
	if (!entry)
	{
		return;
	}
	std::weak_ptr<KnownPlayersPanel> weakSelf = self();
	LobbySlotView view;
	view.kind = LobbySlotKind::Human;
	view.name = text(entry->names.front());
	view.alias = text(entry->alias);
	view.markId = entry->id;
	view.verified = true;
	view.showsMark = true;
	detail->addItem(lobbyMakePlayerCardHeader(view));

	detail->addItem(lobbyMakePlayerCardSection(text(_("Your alias")).toUpper()));
	// TRANSLATORS: the placeholder of the alias field, ex. "An alias for Kestrel"
	aliasField = LobbyTextField::make(text(astringf(_("An alias for %s"), entry->names.front().c_str())), MenuIcon::Tag, KNOWNPLAYERS_ALIAS_CHARACTERS);
	aliasField->setText(text(entry->alias));
	detail->addItem(aliasField);
	detail->addItem(lobbyMakePlayerCardSection(text(_("Your note")).toUpper(), false));
	noteField = LobbyTextArea::make(text(_("A note only you see")), KNOWNPLAYERS_NOTE_CHARACTERS, 3);
	noteField->setText(text(entry->note));
	detail->addItem(noteField);
	std::string noted;
	if (auto label = getIdentityLabel(entry->id))
	{
		if (label->noteUpdated.has_value())
		{
			// TRANSLATORS: when you last changed your note on a player, ex. "Noted 30 Nov 2026"
			noted = astringf(_("Noted %s"), profileFormatDate(label->noteUpdated.value()).c_str());
		}
	}
	detail->addItem(lobbyMakePlayerCardCount(noteField, KNOWNPLAYERS_NOTE_CHARACTERS, text(noted)));
	// (saving makes the details again, so not while a field or button is in its handler)
	auto saveLater = [weakSelf]() {
		widgScheduleTask([weakSelf]() {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->save();
			}
		});
	};
	// Enter in the alias, Ctrl+Enter in the note
	aliasField->setOnCommit([saveLater](LobbyTextField &, const WzString &) { saveLater(); });
	noteField->setOnCommit([saveLater](LobbyTextArea &, const WzString &) { saveLater(); });
	detail->addItem(lobbyMakePlayerCardSection(WzString()));

	auto toggle = MenuToggle::make(entry->muted);
	toggle->setOnChange([weakSelf](MenuToggle &, bool on) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->setMuted(on);
		}
	});
	detail->addItem(KnownPlayersSwitchRow::make(text(_("Mute their chat")), text(_("In every lobby and game, by default. You can change it in the lobby or in a game.")), toggle));

	lobbyAddPlayerCardHistory([this](const std::shared_ptr<WIDGET> &widget) { detail->addItem(widget); }, entry->id, me, view.name, view.alias);
	detail->addItem(std::make_shared<KnownPlayersGap>(8));

	auto buttons = std::make_shared<KnownPlayersButtons>();
	auto forget = MenuButton::make(text(_("Forget this player…")), MenuButtonKind::Danger, MenuIcon::Trash);
	forget->setOnClick([weakSelf](MenuControl &) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->askToForget();
		}
	});
	buttons->add(forget, false);
	auto saveButton = MenuButton::make(text(_("Save")), MenuButtonKind::Primary);
	saveButton->setOnClick([saveLater](MenuControl &) { saveLater(); });
	buttons->add(saveButton, true);
	detail->addItem(buttons);
	detail->addItem(std::make_shared<KnownPlayersGap>(4));
}

void KnownPlayersPanel::save()
{
	const KnownPlayerEntry *entry = chosenEntry();
	if (!entry || !aliasField || !noteField)
	{
		return;
	}
	const std::string alias = aliasField->getText().trimmed().toUtf8();
	const std::string note = noteField->getText().trimmed().toUtf8();
	if (alias != entry->alias)
	{
		setIdentityAlias(entry->id, alias);
	}
	if (note != entry->note)
	{
		setIdentityNote(entry->id, note);
	}
	reload();
}

void KnownPlayersPanel::setMuted(bool muted)
{
	const KnownPlayerEntry *entry = chosenEntry();
	if (!entry)
	{
		return;
	}
	setIdentityMuted(entry->id, muted);
	// Anyone with that ID in the room now, as the lobby's Mute would
	for (uint32_t player = 0; player < MAX_CONNECTED_PLAYERS; ++player)
	{
		const PLAYERSTATS &stats = getMultiStats(player);
		if (player != selectedPlayer && ingame.VerifiedIdentity[player] && !stats.identity.empty() && stats.identity.id() == entry->id)
		{
			ingame.muteChat[player] = muted;
		}
	}
	const IdentityId entryId = entry->id;
	for (auto &item : entries)
	{
		if (item.id == entryId)
		{
			item.muted = muted;
		}
	}
	updateChips();
	for (size_t i = 0; i < list->numItems(); ++i)
	{
		auto row = std::static_pointer_cast<KnownPlayerRow>(list->getItemAtIdx(i));
		if (row->getEntry().id == entryId)
		{
			row->setMuted(muted);
		}
	}
	if (filter == Filter::Muted)
	{
		// (after the switch has finished with its change)
		std::weak_ptr<KnownPlayersPanel> weakSelf = self();
		widgScheduleTask([weakSelf]() {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->fillList();
			}
		});
	}
}

void KnownPlayersPanel::askToForget()
{
	const KnownPlayerEntry *entry = chosenEntry();
	if (!entry)
	{
		return;
	}
	const IdentityId entryId = entry->id;
	std::weak_ptr<KnownPlayersPanel> weakSelf = self();
	MenuConfirmDialog dialog;
	// TRANSLATORS: the title of the dialog that asks before forgetting a player, ex. "Forget Kestrel?"
	dialog.title = text(astringf(_("Forget %s?"), shownName(*entry).c_str()));
	dialog.message = text(_("Your game forgets their names, marks, your alias and note, and Mute. Games already logged keep their rows, without the link to them."));
	dialog.confirmLabel = text(_("Forget"));
	dialog.cancelLabel = text(_("Cancel"));
	dialog.destructive = true;
	dialog.onConfirm = [weakSelf, entryId]() {
		forgetKnownPlayer(entryId);
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->reload();
		}
	};
	menuShowConfirmDialog(dialog, screen.lock());
}

void KnownPlayersPanel::openSortMenu()
{
	auto menu = LobbyMenu::make(220);
	std::weak_ptr<KnownPlayersPanel> weakSelf = self();
	const char *const names[] = {N_("Last met"), N_("Name"), N_("Games together")};
	for (size_t i = 0; i < 3; ++i)
	{
		const Sort value = static_cast<Sort>(i);
		menu->addPick(text(gettext(names[i])), WzString(), sort == value, [weakSelf, value]() {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->sort = value;
				strongSelf->fillList();
			}
		});
	}
	menu->open(*sortChip, true);
}

void KnownPlayersPanel::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	const int w = width();
	const int h = height();
	if (w <= 0 || h <= 0)
	{
		return;
	}
	// The note on what this is, the filters and sort across the width, then the list beside the chosen player
	const int chipsTop = subtitle.lineSize(skin) + m.gap * 3 / 2;
	const int sortW = sortChip->idealWidth();
	const int chipH = sortChip->idealHeight();
	chipRow->setGeometry(0, chipsTop, std::max(0, w - sortW - m.gap), chipRow->height());
	chipRow->setGeometry(0, chipsTop, std::max(0, w - sortW - m.gap), chipRow->idealHeight());
	sortChip->setGeometry(w - sortW, chipsTop, sortW, chipH);
	const int top = chipsTop + std::max(chipRow->height(), chipH) + m.gap * 3 / 4;
	const int leftW = (w - m.gap * 3 / 2) * 9 / 20;
	list->setGeometry(0, top, leftW, std::max(0, h - top));
	listEmpty->setGeometry(m.gap, top + m.gap, std::max(0, leftW - 2 * m.gap), listEmpty->idealHeight());

	// The chosen player, in a card
	const int rightX = leftW + m.gap * 3 / 2;
	detailCard = WzRect(rightX, top, std::max(0, w - rightX), std::max(0, h - top));
	const int padX = scaled(16);
	const int padY = scaled(8);
	detail->setGeometry(detailCard.x() + padX, detailCard.y() + padY, std::max(0, detailCard.width() - 2 * padX), std::max(0, detailCard.height() - 2 * padY));
}

void KnownPlayersPanel::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	// (the search filters as you type)
	const WzString typed = search->getText();
	if (typed != searched)
	{
		searched = typed;
		fillList();
	}
}

void KnownPlayersPanel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	subtitle.drawLeft(skin, WzRect(rect.x(), rect.y(), rect.width(), subtitle.lineSize(skin)), c.text2);
	if (detailCard.width() > 0 && detail->numItems() > 0)
	{
		skin.drawCard(WzRect(rect.x() + detailCard.x(), rect.y() + detailCard.y(), detailCard.width(), detailCard.height()), menuWithAlpha(c.well, 140), c.divider);
	}
}

}

void knownPlayersOpen(const IdentityId &select, const std::vector<WzString> &crumbs)
{
	knownPlayersClose();
	lobbyCloseMenu();
	auto dialogScreen = W_SCREEN::make();
	// (the screen under it stays as it is, ex. the lobby, which mustn't leave the room)
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	// (nearly opaque)
	scrim->backgroundColor = menuWithAlpha(currentMenuSkin().colors().scrim, 235);
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	dialogScreen->psForm->attach(scrim);
	auto frame = MenuScreenFrame::make(text(_("Known players")), MenuPanelWidth::Wide);
	frame->setBreadcrumb(crumbs);
	frame->setPreferredPanelWidth(1000);
	scrim->attach(frame);
	auto panel = std::make_shared<KnownPlayersPanel>();
	panel->initialize(dialogScreen, select);
	frame->setContent(panel);
	frame->setHeaderAccessory(panel->searchField());
	std::weak_ptr<KnownPlayersPanel> weakPanel = panel;
	auto closePanel = [weakPanel]() {
		inputLoseFocus();
		if (auto strongPanel = weakPanel.lock())
		{
			strongPanel->close();
		}
	};
	frame->setOnBack(closePanel);
	auto done = MenuButton::make(text(_("Done")), MenuButtonKind::Primary, MenuIcon::Check);
	done->setOnClick([closePanel](MenuControl &) { closePanel(); });
	frame->addAction(done);
	scrim->onCancelPressed = closePanel;
	widgRegisterOverlayScreen(dialogScreen, 1000);
	openDialog = dialogScreen;
	openPanel = panel;
	openFrame = frame;
}

void knownPlayersClose()
{
	if (auto dialogScreen = openDialog.lock())
	{
		widgRemoveOverlayScreen(dialogScreen);
	}
	openDialog.reset();
	openPanel.reset();
}

void knownPlayersSearchForTest(const std::string &typed)
{
	if (auto panel = std::static_pointer_cast<KnownPlayersPanel>(openPanel.lock()))
	{
		panel->searchFor(typed);
	}
}

std::vector<IdentityId> knownPlayersListedForTest()
{
	std::vector<IdentityId> ids;
	if (auto panel = std::static_pointer_cast<KnownPlayersPanel>(openPanel.lock()))
	{
		for (const auto &entry : panel->listed())
		{
			ids.push_back(entry.id);
		}
	}
	return ids;
}

nonstd::optional<WzRect> knownPlayersRect()
{
	auto frame = openFrame.lock();
	if (!frame || openDialog.expired())
	{
		return nonstd::nullopt;
	}
	return frame->panelRect();
}
