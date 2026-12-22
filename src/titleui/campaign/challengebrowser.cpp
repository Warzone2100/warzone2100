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

#include "challengebrowser.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/wzpaths.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/editbox.h"

#include "../multiplayer.h"
#include "../menu/menuframe.h"
#include "../menu/menulist.h"
#include "../../frontend.h"
#include "../../multiint.h"
#include "../../multiplay.h"

#include <algorithm>
#include <cctype>
#include <cmath>

/// Two clicks on a row this close together (milliseconds) start the challenge
static constexpr uint32_t DOUBLE_CLICK_MS = 400;

static WzRect widgetRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

static std::string toLowerAscii(std::string text)
{
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return text;
}

static WzString joinDot(const std::vector<WzString> &parts)
{
	WzString result;
	for (const auto &part : parts)
	{
		if (part.isEmpty())
		{
			continue;
		}
		if (!result.isEmpty())
		{
			result += WzString::fromUtf8(" \xC2\xB7 ");
		}
		result += part;
	}
	return result;
}

// MARK: - What a challenge says about itself

/// The map's name without the skirmish prefix (ex. "HighGround" for "Sk-HighGround")
static WzString mapDisplayName(const WzString &map)
{
	if (map.startsWith("Sk-"))
	{
		return map.substr(3);
	}
	return map;
}

static WzString playersText(const ChallengeEntry &entry)
{
	return playFromUtf8(astringf(ngettext("%d player", "%d players", entry.maxPlayers), entry.maxPlayers));
}

/// The best result: what it was, and its color
struct ChallengeResult
{
	WzString text;
	MenuTone tone = MenuTone::Muted;
	bool won = false;
};

static ChallengeResult challengeResult(const ChallengeEntry &entry, bool sentence)
{
	ChallengeResult result;
	if (!entry.hasHighScore)
	{
		result.text = _("Not tried");
		return result;
	}
	const std::string time = playFormatDuration(entry.highScore.seconds);
	result.won = entry.highScore.victory;
	result.tone = result.won ? MenuTone::Good : MenuTone::Gold;
	if (sentence)
	{
		// TRANSLATORS: a challenge's best result, ex. "Won in 24:10" or "Survived for 41:12"
		result.text = playFromUtf8(result.won ? astringf(_("Won in %s"), time.c_str()) : astringf(_("Survived for %s"), time.c_str()));
	}
	else
	{
		// TRANSLATORS: a challenge's best result in its row, ex. "Won · 24:10"
		result.text = joinDot({result.won ? WzString(_("Won")) : WzString(_("Survived")), playFromUtf8(time)});
	}
	return result;
}

static WzString aiName(const WzString &script)
{
	const std::string fileName = WzPathInfo::fromPlatformIndependentPath(script.toUtf8()).fileName();
	for (const auto &ai : getAIData())
	{
		if (fileName == ai.js || script.toUtf8() == ai.js)
		{
			return WzString::fromUtf8(ai.name);
		}
	}
	return WzString::fromUtf8(fileName);
}

static WzString playersSentence(const ChallengeEntry &entry)
{
	const int ais = static_cast<int>(entry.aiSlots.size());
	const int allies = static_cast<int>(std::count_if(entry.aiSlots.begin(), entry.aiSlots.end(), [](const ChallengeAISlot &slot) { return slot.allied; }));
	if (ais == 0)
	{
		return playersText(entry);
	}
	if (allies == 0)
	{
		// TRANSLATORS: a challenge's players, ex. "You and 7 AI (all against you)"
		return playFromUtf8(astringf(ngettext("You and %d AI (against you)", "You and %d AI (all against you)", ais), ais));
	}
	// TRANSLATORS: a challenge's players, ex. "You and 2 allies against 5 AI"
	return playFromUtf8(astringf(ngettext("You and %d ally against %d AI", "You and %d allies against %d AI", allies), allies, ais - allies));
}

/// The enemy AIs, ex. "Nexus · Hard" or "Nexus · Hard, BoneCrusher · Insane"
static WzString aiSentence(const ChallengeEntry &entry)
{
	std::vector<WzString> seen;
	for (const auto &slot : entry.aiSlots)
	{
		if (slot.allied || slot.ai.isEmpty())
		{
			continue;
		}
		const WzString text = joinDot({aiName(slot.ai), slot.difficulty});
		if (std::find(seen.begin(), seen.end(), text) == seen.end())
		{
			seen.push_back(text);
		}
	}
	WzString result;
	for (const auto &text : seen)
	{
		result += (result.isEmpty() ? WzString() : WzString(", ")) + text;
	}
	return result;
}

static WzString basesText(int bases)
{
	switch (bases)
	{
		case CAMP_CLEAN: return _("No bases");
		case CAMP_BASE: return _("Bases");
		case CAMP_WALLS: return _("Advanced bases");
		default: return WzString();
	}
}

static WzString scavengersText(int scavengers)
{
	switch (scavengers)
	{
		case NO_SCAVENGERS: return _("Off");
		case SCAVENGERS: return _("On");
		case ULTIMATE_SCAVENGERS: return _("Ultimate");
		default: return WzString();
	}
}

static WzString powerText(int power)
{
	switch (power)
	{
		case LEV_LOW: return _("Low");
		case LEV_MED: return _("Medium");
		case LEV_HI: return _("High");
		default: return WzString();
	}
}

static const char *groupName(ChallengeSource source)
{
	switch (source)
	{
		case ChallengeSource::BuiltIn: return _("Built-in");
		case ChallengeSource::Folder: return _("Your challenges");
		case ChallengeSource::Mod: return _("From mods");
	}
	return "";
}

// MARK: - A row

/// A challenge: its map's thumbnail, its name, its map, players and difficulty, and its best result at the right
class ChallengeRow : public MenuControl
{
public:
	ChallengeRow(const std::shared_ptr<const ChallengeEntry> &rowEntry, const std::weak_ptr<PlayMapThumbnails> &loader);

	const std::shared_ptr<const ChallengeEntry> &getEntry() const { return entry; }
	const WzString &getTitle() const { return title.getText(); }
	void setDivider(bool value) { divider = value; }
	void setOnStart(const std::function<void ()> &handler) { onStart = handler; }

	bool handleKey(MenuKey key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 320; }
	int32_t idealHeight() override;

private:
	void start();

	std::shared_ptr<const ChallengeEntry> entry;
	std::weak_ptr<PlayMapThumbnails> thumbnails;
	MenuText title{MenuFont::RowValue};
	MenuText subtitle{MenuFont::RowSub};
	MenuText result{MenuFont::Small};
	ChallengeResult best;
	std::function<void ()> onStart;
	uint32_t lastRelease = 0;
	bool divider = false;
};

ChallengeRow::ChallengeRow(const std::shared_ptr<const ChallengeEntry> &rowEntry, const std::weak_ptr<PlayMapThumbnails> &loader)
	: entry(rowEntry)
	, thumbnails(loader)
{
	title.setText(entry->name);
	subtitle.setText(joinDot({mapDisplayName(entry->map), playersText(*entry), entry->difficulty}));
	best = challengeResult(*entry, false);
	result.setText(best.text);
}

void ChallengeRow::start()
{
	if (onStart && !disabled)
	{
		auto handler = onStart;
		handler();
	}
}

bool ChallengeRow::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		start();
		return true;
	}
	return MenuControl::handleKey(key);
}

void ChallengeRow::released(W_CONTEXT *psContext, WIDGET_KEY key)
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
		start();
		return;
	}
	lastRelease = now;
}

std::string ChallengeRow::getTip()
{
	return (title.truncated() || subtitle.truncated()) ? title.getText().toUtf8() + "\n" + subtitle.getText().toUtf8() : std::string();
}

int32_t ChallengeRow::idealHeight()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	return m.rowHeight + m.rowHeight / 13;
}

void ChallengeRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	skin.drawRow(rect, state, divider);

	// (only the rows in view ask for their thumbnails)
	const auto clip = pie_CurrentUIClip();
	const bool inView = !clip.has_value() || (rect.bottom() > clip->top() && rect.top() < clip->bottom());
	auto loader = thumbnails.lock();
	const PlayImage *thumbnail = loader ? loader->thumbnail(entry->map.toUtf8(), inView) : nullptr;
	const int inset = std::max(4, m.rowPadX / 2);
	const int thumbH = std::max(0, rect.height() - 2 * inset);
	const int thumbW = thumbH * 8 / 5;
	int x0 = rect.x() + inset;
	int x1 = rect.right() - m.rowPadX;
	playDrawImageCover(thumbnail, WzRect(x0, rect.y() + inset, thumbW, thumbH), skin, MenuIcon::Map);
	x0 += thumbW + m.rowGap;

	const int resultW = std::min(result.naturalWidth(skin), std::max(0, (x1 - x0) / 3));
	const PIELIGHT resultColour = entry->hasHighScore ? skin.toneColor(best.tone) : skin.colors().label;
	result.drawRight(skin, WzRect(x1 - resultW, rect.y(), resultW, rect.height()), resultColour);
	x1 -= resultW;
	if (best.won)
	{
		const int icon = m.smallIconSize;
		skin.drawIcon(MenuIcon::Check, WzRect(x1 - icon - m.gap / 3, rect.y() + (rect.height() - icon) / 2, icon, icon), resultColour);
		x1 -= icon + m.gap / 3;
	}
	x1 -= m.rowGap;
	const int titleH = title.lineSize(skin);
	const int subH = subtitle.lineSize(skin);
	const int top = rect.y() + (rect.height() - titleH - subH) / 2;
	title.drawLeft(skin, WzRect(x0, top, std::max(0, x1 - x0), titleH), skin.rowTextColor(state));
	subtitle.drawLeft(skin, WzRect(x0, top + titleH, std::max(0, x1 - x0), subH), skin.colors().text2);

	const int ring = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
	drawFocus(WzRect(rect.x() + ring, rect.y() + ring, rect.width() - 2 * ring, rect.height() - 2 * ring));
}

// MARK: - The details

/// The map's thumbnail, as wide as the details
class ChallengePreview : public WIDGET
{
public:
	ChallengePreview(const WzString &levelName, const std::weak_ptr<PlayMapThumbnails> &loader) : level(levelName.toUtf8()), thumbnails(loader) {}
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 320; }
	int32_t idealHeight() override { return width() * 5 / 8; }

private:
	std::string level;
	std::weak_ptr<PlayMapThumbnails> thumbnails;
};

void ChallengePreview::display(int xOffset, int yOffset)
{
	auto loader = thumbnails.lock();
	playDrawImageCover(loader ? loader->thumbnail(level) : nullptr, widgetRect(*this, xOffset, yOffset), currentMenuSkin(), MenuIcon::Map);
}

/// Lines of text, each in its role and color (the name and the line under it)
class ChallengeLines : public WIDGET
{
public:
	void addLine(const WzString &text, MenuFont role, bool secondary);
	const WzString &firstLine() const;

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 320; }
	int32_t idealHeight() override;

private:
	struct Line
	{
		MenuText text;
		bool secondary = false;
	};
	std::vector<std::unique_ptr<Line>> lines;
};

void ChallengeLines::addLine(const WzString &text, MenuFont role, bool secondary)
{
	auto line = std::make_unique<Line>();
	line->text.setRole(role);
	line->text.setText(text);
	line->secondary = secondary;
	lines.push_back(std::move(line));
}

const WzString &ChallengeLines::firstLine() const
{
	static const WzString none;
	return lines.empty() ? none : lines.front()->text.getText();
}

int32_t ChallengeLines::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	int h = 0;
	for (const auto &line : lines)
	{
		h += line->text.lineSize(skin);
	}
	return h;
}

void ChallengeLines::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	int y = rect.y();
	for (const auto &line : lines)
	{
		const int h = line->text.lineSize(skin);
		line->text.drawLeft(skin, WzRect(rect.x(), y, rect.width(), h), line->secondary ? skin.colors().text2 : skin.colors().text);
		y += h;
	}
}

/// "Your best": the best result, and what beats it
class ChallengeBest : public WIDGET
{
public:
	explicit ChallengeBest(const ChallengeEntry &entry);
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 320; }
	int32_t idealHeight() override;

private:
	int padding() const;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText result{MenuFont::BodyBold};
	MenuText note{MenuFont::Small};
	MenuTone tone = MenuTone::Good;
};

ChallengeBest::ChallengeBest(const ChallengeEntry &entry)
{
	eyebrow.setText(WzString(_("Your best")).toUpper());
	const ChallengeResult best = challengeResult(entry, true);
	result.setText(best.text);
	tone = best.tone;
	WzString beat = best.won ? WzString(_("win it faster to beat this")) : WzString(_("win it to beat this, or survive longer"));
	if (!entry.highScore.player.empty())
	{
		beat = joinDot({WzString::fromUtf8(entry.highScore.player), beat});
	}
	note.setText(beat);
}

int ChallengeBest::padding() const
{
	return std::max(6, currentMenuSkin().metrics().rowPadX);
}

int32_t ChallengeBest::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	return eyebrow.lineSize(skin) + result.lineSize(skin) + note.lineSize(skin) + padding() * 3 / 2;
}

void ChallengeBest::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	skin.drawCard(rect, MenuState());
	const int pad = padding();
	const int x = rect.x() + pad;
	const int w = std::max(0, rect.width() - 2 * pad);
	int y = rect.y() + pad * 3 / 4;
	const int eyebrowH = eyebrow.lineSize(skin);
	eyebrow.drawLeft(skin, WzRect(x, y, w, eyebrowH), skin.colors().label);
	y += eyebrowH;
	const int resultH = result.lineSize(skin);
	result.drawLeft(skin, WzRect(x, y, w, resultH), skin.toneColor(tone));
	y += resultH;
	note.drawLeft(skin, WzRect(x, y, w, note.lineSize(skin)), skin.colors().text2);
}

/// The settings the challenge fixes: a label at the left, the value at the right
class ChallengeFacts : public WIDGET
{
public:
	void addFact(const WzString &label, const WzString &value);
	bool empty() const { return facts.empty(); }

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 320; }
	int32_t idealHeight() override;

private:
	int lineHeight();
	struct Fact
	{
		MenuText label{MenuFont::Small};
		MenuText value{MenuFont::Small};
	};
	std::vector<std::unique_ptr<Fact>> facts;
};

void ChallengeFacts::addFact(const WzString &label, const WzString &value)
{
	if (value.isEmpty())
	{
		return;
	}
	auto fact = std::make_unique<Fact>();
	fact->label.setText(label);
	fact->value.setText(value);
	facts.push_back(std::move(fact));
}

int ChallengeFacts::lineHeight()
{
	MenuSkin &skin = currentMenuSkin();
	return iV_GetTextLineSize(skin.font(MenuFont::Small)) + std::max(3, skin.metrics().gap / 3);
}

int32_t ChallengeFacts::idealHeight()
{
	return static_cast<int32_t>(facts.size()) * lineHeight();
}

void ChallengeFacts::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const int lineH = lineHeight();
	int y = rect.y();
	for (const auto &fact : facts)
	{
		const int labelW = std::min(fact->label.naturalWidth(skin), rect.width() / 2);
		fact->label.drawLeft(skin, WzRect(rect.x(), y, labelW, lineH), skin.colors().label);
		const int valueW = std::max(0, rect.width() - labelW - m.rowGap);
		fact->value.drawRight(skin, WzRect(rect.right() - valueW, y, valueW, lineH), skin.colors().text);
		y += lineH;
	}
}

/// The details pane: a card with the selected challenge's parts in a scrolling list
class ChallengeDetail : public WIDGET
{
public:
	void initialize(const std::weak_ptr<PlayMapThumbnails> &loader);
	void setChallenge(const std::shared_ptr<const ChallengeEntry> &entry);
	const std::shared_ptr<const ChallengeEntry> &getChallenge() const { return challenge; }
	const std::shared_ptr<MenuFadeScrollList> &getBody() const { return body; }
	WzRect previewScreenRect() const { return preview ? preview->screenGeometry() : WzRect(); }
	WzString getTitle() const { return heading ? heading->firstLine() : WzString(); }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

private:
	std::weak_ptr<PlayMapThumbnails> thumbnails;
	std::shared_ptr<const ChallengeEntry> challenge;
	std::shared_ptr<MenuFadeScrollList> body;
	std::shared_ptr<ChallengePreview> preview;
	std::shared_ptr<ChallengeLines> heading;
};

void ChallengeDetail::initialize(const std::weak_ptr<PlayMapThumbnails> &loader)
{
	thumbnails = loader;
	body = MenuFadeScrollList::make();
	body->setItemSpacing(8);
	attach(body);
}

void ChallengeDetail::setChallenge(const std::shared_ptr<const ChallengeEntry> &entry)
{
	challenge = entry;
	body->clear();
	preview.reset();
	heading.reset();
	if (!entry)
	{
		return;
	}
	preview = std::make_shared<ChallengePreview>(entry->map, thumbnails);
	body->addItem(preview);
	heading = std::make_shared<ChallengeLines>();
	heading->addLine(entry->name, MenuFont::Primary, false);
	heading->addLine(joinDot({mapDisplayName(entry->map), entry->difficulty}), MenuFont::RowSub, true);
	body->addItem(heading);
	if (!entry->description.isEmpty())
	{
		body->addItem(MenuParagraph::make(entry->description, MenuFont::Body, false));
	}
	if (entry->hasHighScore)
	{
		body->addItem(std::make_shared<ChallengeBest>(*entry));
	}
	auto facts = std::make_shared<ChallengeFacts>();
	facts->addFact(_("Players"), playersSentence(*entry));
	facts->addFact(_("AI"), aiSentence(*entry));
	facts->addFact(_("Bases"), basesText(entry->bases));
	facts->addFact(_("Scavengers"), scavengersText(entry->scavengers));
	facts->addFact(_("Power"), powerText(entry->powerLevel));
	// TRANSLATORS: a technology level, ex. "T1"
	facts->addFact(_("Technology"), entry->techLevel > 0 ? playFromUtf8(astringf(_("T%d"), entry->techLevel)) : WzString());
	// TRANSLATORS: the unit limit, ex. "250 per player"
	facts->addFact(_("Unit limit"), entry->unitLimit > 0 ? playFromUtf8(astringf(_("%u per player"), static_cast<unsigned>(entry->unitLimit))) : WzString());
	facts->addFact(_("Positions"), entry->positionsLocked ? WzString(_("Locked")) : WzString(_("Free")));
	body->addItem(facts);
	body->addItem(MenuParagraph::make(_("Settings and structure limits are fixed by the challenge."), MenuFont::Small));
	body->scrollToItem(0);
}

void ChallengeDetail::geometryChanged()
{
	const int pad = std::max(6, currentMenuSkin().metrics().rowPadX);
	body->setGeometry(pad, pad, std::max(0, width() - 2 * pad), std::max(0, height() - 2 * pad));
}

void ChallengeDetail::display(int xOffset, int yOffset)
{
	currentMenuSkin().drawCard(widgetRect(*this, xOffset, yOffset), MenuState());
}

// MARK: - The browser

std::shared_ptr<MenuScreenFrame> ChallengeBrowser::makeScreen(const std::function<void ()> &onBack, const OnStart &onStart)
{
	auto frame = MenuScreenFrame::make(_("Challenges"), MenuPanelWidth::Wide);
	frame->setActionBarDivider(false);
	frame->setBreadcrumb({WzString(_("Play"))});
	if (onBack)
	{
		frame->setOnBack(onBack);
	}
	auto browser = std::make_shared<ChallengeBrowser>();
	browser->frame = frame;
	browser->onStart = onStart;
	browser->build();
	frame->setContent(browser);
	browser->buildActions();
	return frame;
}

std::shared_ptr<ChallengeBrowser> ChallengeBrowser::fromScreen(const std::shared_ptr<MenuScreenFrame> &frame)
{
	return frame ? std::dynamic_pointer_cast<ChallengeBrowser>(frame->content()) : nullptr;
}

void ChallengeBrowser::build()
{
	std::weak_ptr<ChallengeBrowser> weakSelf = std::static_pointer_cast<ChallengeBrowser>(shared_from_this());
	thumbnails = PlayMapThumbnails::make([weakSelf](const std::string &levelName) {
		if (auto self = weakSelf.lock())
		{
			self->thumbnailArrived(levelName);
		}
	});

	// Built in, then the challenges folder, then mods (by name in each)
	for (auto &entry : enumerateChallenges())
	{
		challenges.push_back(std::make_shared<const ChallengeEntry>(std::move(entry)));
	}
	std::stable_sort(challenges.begin(), challenges.end(), [](const std::shared_ptr<const ChallengeEntry> &a, const std::shared_ptr<const ChallengeEntry> &b) {
		return static_cast<int>(a->source) < static_cast<int>(b->source);
	});

	searchField = MenuSearchField::make(_("Search challenges"));
	searchField->setOnChange([weakSelf](MenuSearchField &, const WzString &text) {
		if (auto self = weakSelf.lock())
		{
			self->search = toLowerAscii(text.toUtf8());
			self->rebuildList();
		}
	});

	tabs = MenuChoiceBar::makeTabs({WzString(), WzString(), WzString()});
	tabs->setOnChange([weakSelf](MenuChoiceBar &, size_t index) {
		if (auto self = weakSelf.lock())
		{
			self->tab = index;
			self->rebuildList();
		}
	});
	attach(tabs);
	updateTabLabels();

	list = MenuFadeScrollList::make();
	attach(list);
	detail = std::make_shared<ChallengeDetail>();
	detail->initialize(thumbnails);
	attach(detail);
	rebuildList();
}

void ChallengeBrowser::buildActions()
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
	searchField->show(!actionsCompact);
	std::weak_ptr<ChallengeBrowser> weakSelf = std::static_pointer_cast<ChallengeBrowser>(shared_from_this());
	if (!actionsCompact)
	{
		keyHints = MenuKeyHints::make();
		keyHints->addHint("Esc", _("Back"));
		keyHints->addHint(_("Enter"), _("Start"));
		screenFrame->addAction(keyHints, true);
	}
	startButton = MenuButton::make(_("Start challenge"), MenuButtonKind::Primary, MenuIcon::Play);
	startButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->startSelected();
		}
	});
	startButton->setDisabled(selectedRow() == nullptr);
	screenFrame->addAction(startButton);
}

bool ChallengeBrowser::inTab(const ChallengeEntry &entry, size_t index) const
{
	switch (index)
	{
		case 1: return !entry.won();
		case 2: return entry.won();
		default: return true;
	}
}

bool ChallengeBrowser::matchesSearch(const ChallengeEntry &entry) const
{
	if (search.empty())
	{
		return true;
	}
	for (const WzString *text : {&entry.name, &entry.map, &entry.description})
	{
		if (toLowerAscii(text->toUtf8()).find(search) != std::string::npos)
		{
			return true;
		}
	}
	return false;
}

void ChallengeBrowser::updateTabLabels()
{
	size_t counts[3] = {0, 0, 0};
	for (const auto &entry : challenges)
	{
		for (size_t index = 0; index < 3; ++index)
		{
			counts[index] += inTab(*entry, index) ? 1 : 0;
		}
	}
	const char *names[3] = {_("All"), _("Not won"), _("Won")};
	std::vector<WzString> labels;
	for (size_t index = 0; index < 3; ++index)
	{
		// TRANSLATORS: a tab and how many challenges it has, ex. "Not won 5"
		labels.push_back(playFromUtf8(astringf(_("%s %zu"), names[index], counts[index])));
	}
	tabs->setLabels(labels);
}

void ChallengeBrowser::rebuildList()
{
	list->clear();
	rows.clear();
	groupLabels.clear();
	emptyNote.reset();
	std::weak_ptr<ChallengeBrowser> weakSelf = std::static_pointer_cast<ChallengeBrowser>(shared_from_this());
	bool firstGroup = true;
	ChallengeSource lastSource = ChallengeSource::BuiltIn;
	std::shared_ptr<ChallengeRow> previous;
	for (const auto &entry : challenges)
	{
		if (!inTab(*entry, tab) || !matchesSearch(*entry))
		{
			continue;
		}
		if (firstGroup || entry->source != lastSource)
		{
			auto label = MenuSectionLabel::make(WzString(groupName(entry->source)).toUpper());
			label->setMuted(true);
			list->addItem(label);
			groupLabels.push_back(label);
			lastSource = entry->source;
			firstGroup = false;
			previous.reset();
		}
		auto row = std::make_shared<ChallengeRow>(entry, thumbnails);
		std::weak_ptr<ChallengeRow> weakRow = row;
		row->setOnClick([weakSelf, weakRow](MenuControl &) {
			auto self = weakSelf.lock();
			auto clicked = weakRow.lock();
			if (self && clicked)
			{
				self->select(clicked);
			}
		});
		row->setOnStart([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->startSelected();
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
		const char *text = !search.empty() ? _("No challenges match the search.") : (tab == 2 ? _("No challenges won yet.") : _("Every challenge is won."));
		emptyNote = MenuParagraph::make(text);
		list->addItem(emptyNote);
	}

	// Keep the selection where it can (else the first)
	std::shared_ptr<ChallengeRow> keep;
	for (const auto &row : rows)
	{
		if (row->getEntry()->filePath.toUtf8() == selectedPath)
		{
			keep = row;
			break;
		}
	}
	if (!keep && !rows.empty())
	{
		keep = rows.front();
	}
	select(keep);
}

void ChallengeBrowser::select(const std::shared_ptr<ChallengeRow> &row)
{
	for (const auto &other : rows)
	{
		other->setSelected(other == row);
	}
	if (row)
	{
		selectedPath = row->getEntry()->filePath.toUtf8();
	}
	if (detail->getChallenge() != (row ? row->getEntry() : nullptr))
	{
		detail->setChallenge(row ? row->getEntry() : nullptr);
	}
	if (startButton)
	{
		startButton->setDisabled(row == nullptr);
	}
}

std::shared_ptr<ChallengeRow> ChallengeBrowser::selectedRow() const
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

void ChallengeBrowser::thumbnailArrived(const std::string &)
{
	// (rows and the preview draw the thumbnails when they have them)
}

void ChallengeBrowser::startSelected()
{
	auto row = selectedRow();
	if (!row || !onStart)
	{
		return;
	}
	auto handler = onStart;
	const ChallengeEntry entry = *row->getEntry();
	// (after the widgets have run: starting replaces the screen)
	widgScheduleTask([handler, entry]() { handler(entry); });
}

void ChallengeBrowser::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	// Compact: the tabs go in the header, in place of the search
	const bool tabsUp = MenuLayout::current().compact();
	if ((tabsUp ? 1 : 0) != tabsInHeader)
	{
		tabsInHeader = tabsUp ? 1 : 0;
		placeHeader(tabsUp);
	}
	int top = 0;
	if (!tabsUp)
	{
		const int tabsH = tabs->idealHeight();
		tabs->setGeometry(0, 0, std::min(width(), tabs->idealWidth()), tabsH);
		top = tabsH + m.gap;
	}
	const int gap = m.gap + m.gap / 2;
	const int listW = static_cast<int>(std::lround(static_cast<float>(width() - gap) * (skin.size() == MenuSize::Compact ? 0.62f : 0.58f)));
	list->setGeometry(0, top, listW, std::max(0, height() - top));
	detail->setGeometry(listW + gap, top, std::max(0, width() - listW - gap), std::max(0, height() - top));
}

void ChallengeBrowser::placeHeader(bool tabsUp)
{
	auto screenFrame = frame.lock();
	if (screenFrame == nullptr)
	{
		return;
	}
	if (headerBar == nullptr)
	{
		headerBar = std::make_shared<MenuHeaderBar>();
		headerBar->left = {tabs};
	}
	if (tabsUp)
	{
		screenFrame->setHeaderAccessoryInset(0);
		screenFrame->setHeaderAccessory(headerBar);
		detach(tabs);
		headerBar->attach(tabs);
		return;
	}
	if (tabs->parent() == headerBar)
	{
		headerBar->detach(tabs);
		attach(tabs);
	}
	screenFrame->setHeaderAccessoryInset(-1);
	screenFrame->setHeaderAccessory(searchField);
}

void ChallengeBrowser::geometryChanged()
{
	if (detail)
	{
		layOut();
	}
}

void ChallengeBrowser::run(W_CONTEXT *)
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
		std::weak_ptr<ChallengeBrowser> weakSelf = std::static_pointer_cast<ChallengeBrowser>(shared_from_this());
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->actionsRebuildScheduled = false;
				self->buildActions();
			}
		});
	}
	if (W_EDITBOX::currentEditBox() != nullptr || menuOverlayOpen())
	{
		return;
	}
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	// The keyboard's focus selects the row it's on
	auto focused = screenFrame->focusedControl();
	if (auto row = std::dynamic_pointer_cast<ChallengeRow>(focused))
	{
		if (!row->isSelected())
		{
			select(row);
		}
	}
	// Enter with nothing focused starts the selected challenge
	if (!focused && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)))
	{
		inputLoseFocus();
		startSelected();
	}
}

// MARK: - For tests

size_t ChallengeBrowser::tabCount() const
{
	return tabs->count();
}

void ChallengeBrowser::selectTab(size_t index)
{
	if (index < tabs->count())
	{
		tabs->setSelectedIndex(index, true);
	}
}

void ChallengeBrowser::selectRow(size_t index)
{
	if (index < rows.size())
	{
		select(rows[index]);
		menuEnsureVisible(*rows[index]);
	}
}

void ChallengeBrowser::setSearch(const std::string &text)
{
	searchField->setText(playFromUtf8(text));
	search = toLowerAscii(text);
	rebuildList();
}

std::vector<PlayPart> ChallengeBrowser::describe() const
{
	std::vector<PlayPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	auto add = [&parts](const std::string &name, const WzRect &rect, bool shown, bool selected, int minHeight, const std::string &text) {
		parts.push_back(PlayPart{name, rect, shown, selected, minHeight, text});
	};
	auto screenFrame = frame.lock();
	if (screenFrame)
	{
		add("panel", screenFrame->panelRect(), true, false, 0, "");
		add("content", screenFrame->contentRect(), true, false, 0, "");
	}
	add("search", searchField->screenGeometry(), playShownOnScreen(searchField), false, 0, searchField->getText().toUtf8());
	const WzRect bar = tabs->screenGeometry();
	auto rects = const_cast<MenuChoiceBar &>(*tabs).itemRects();
	for (size_t i = 0; i < rects.size(); ++i)
	{
		const WzRect rect(bar.x() + rects[i].x(), bar.y() + rects[i].y(), rects[i].width(), rects[i].height());
		add("tab:" + std::to_string(i), rect, playShownOnScreen(tabs), i == tab, 0, "");
	}
	const WzRect listRect = list->screenGeometry();
	add("list", listRect, playShownOnScreen(list), false, 0, "");
	auto inList = [&listRect](const WzRect &rect) { return rect.bottom() > listRect.top() && rect.top() < listRect.bottom(); };
	for (size_t i = 0; i < groupLabels.size(); ++i)
	{
		const WzRect rect = groupLabels[i]->screenGeometry();
		add("group:" + std::to_string(i), rect, playShownOnScreen(groupLabels[i]) && inList(rect), false, 0, "");
	}
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const WzRect rect = rows[i]->screenGeometry();
		add("row:" + std::to_string(i), rect, playShownOnScreen(rows[i]) && inList(rect), rows[i]->isSelected(), m.minTouchHeight, rows[i]->getTitle().toUtf8());
	}
	add("detail", detail->screenGeometry(), playShownOnScreen(detail), false, 0, detail->getTitle().toUtf8());
	if (detail->getChallenge())
	{
		const WzRect bodyRect = detail->getBody()->screenGeometry();
		const WzRect preview = detail->previewScreenRect();
		add("preview", preview, playShownOnScreen(detail) && preview.bottom() > bodyRect.top() && preview.top() < bodyRect.bottom(), false, 0, "");
	}
	if (keyHints)
	{
		add("hints", keyHints->screenGeometry(), playShownOnScreen(keyHints), false, 0, "");
	}
	if (startButton)
	{
		add("button:start", startButton->screenGeometry(), playShownOnScreen(startButton), false, m.minTouchHeight, "");
	}
	return parts;
}

// MARK: - The title UI

std::shared_ptr<MenuScreenFrame> WzChallengesTitleUI::makeFrame()
{
	std::weak_ptr<WzChallengesTitleUI> weakSelf = std::static_pointer_cast<WzChallengesTitleUI>(shared_from_this());
	return ChallengeBrowser::makeScreen([weakSelf]() {
		challengeActive = false;
		challengeFileName = "";
		if (auto self = weakSelf.lock())
		{
			self->goBack();
		}
	}, [](const ChallengeEntry &entry) {
		// The players as a game played earlier left them have no positions, which a save of this game needs
		SPinit(LEVEL_TYPE::SKIRMISH);
		challenge_setActive(entry.name.toStdString(), entry.filePath);
		ingame.side = InGameSide::HOST_OR_SINGLEPLAYER;
		changeTitleUI(std::make_shared<WzMultiplayerOptionsTitleUI>(wzTitleUICurrent));
	});
}
