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

#include "tutorialscreen.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"

#include "../menu/menuframe.h"
#include "../menu/menulayout.h"
#include "../menu/menulist.h"
#include "../../frontend.h"

#include <algorithm>
#include <cmath>

/// Two clicks on a row this close together (milliseconds) start it
static constexpr uint32_t DOUBLE_CLICK_MS = 400;

static WzRect widgetRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

/// The level each choice starts (its map is the row's picture)
static const char *choiceLevel(TutorialChoice choice)
{
	return choice == TutorialChoice::Tutorial ? "TUTORIAL3" : "FASTPLAY";
}

// MARK: - A row

/// A choice: its map, then its icon and name, a line about it and (not in Compact) what it is
class TutorialRow : public MenuControl
{
public:
	TutorialRow(TutorialChoice rowChoice, const std::weak_ptr<PlayMapThumbnails> &loader) : choice(rowChoice), thumbnails(loader) {}
	void initialize(MenuIcon rowIcon, const WzString &name, const WzString &line, const WzString &about);

	TutorialChoice getChoice() const { return choice; }
	const WzString &getTitle() const { return title.getText(); }
	void setDivider(bool value) { divider = value; }
	void setOnStart(const std::function<void ()> &handler) { onStart = handler; }
	/// The map's rectangle in screen coordinates
	WzRect artScreenRect() const;

	bool handleKey(MenuKey key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override;

private:
	void layOut();
	void start();

	TutorialChoice choice;
	std::weak_ptr<PlayMapThumbnails> thumbnails;
	MenuIcon icon = MenuIcon::Tutorial;
	MenuText title{MenuFont::RowValue};
	MenuText subtitle{MenuFont::RowSub};
	std::shared_ptr<MenuParagraph> body;
	std::function<void ()> onStart;
	WzRect art;
	int textX = 0;
	int textTop = 0;
	int laidOutHeight = 0;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
	uint32_t lastRelease = 0;
	bool divider = false;
};

void TutorialRow::initialize(MenuIcon rowIcon, const WzString &name, const WzString &line, const WzString &about)
{
	icon = rowIcon;
	title.setText(name);
	subtitle.setText(line);
	body = MenuParagraph::make(about, MenuFont::Body, true);
	attach(body);
	body->setTransparentToMouse(true);
}

void TutorialRow::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const bool compact = skin.size() == MenuSize::Compact;
	const int inset = std::max(4, m.rowPadX / 2);
	const int artW = compact ? m.rowHeight * 8 / 5 : std::min(width() / 4, m.rowHeight * 3);
	const int artH = artW * 5 / 8;
	textX = inset + artW + m.rowGap;
	const int textW = std::max(0, width() - textX - m.rowPadX);
	const int titleH = std::max(title.lineSize(skin), m.smallIconSize);
	const int subH = subtitle.lineSize(skin);
	body->show(!compact);
	int bodyH = 0;
	if (!compact)
	{
		body->setGeometry(textX, 0, textW, body->height());
		bodyH = body->idealHeight();
	}
	const int textH = titleH + subH + (bodyH > 0 ? m.gap / 2 + bodyH : 0);
	laidOutHeight = std::max(artH + 2 * inset, textH + 2 * m.gap);
	art = WzRect(inset, (laidOutHeight - artH) / 2, artW, artH);
	textTop = (laidOutHeight - textH) / 2;
	if (!compact)
	{
		body->setGeometry(textX, textTop + titleH + subH + m.gap / 2, textW, bodyH);
	}
}

int32_t TutorialRow::idealHeight()
{
	layOut();
	return laidOutHeight;
}

WzRect TutorialRow::artScreenRect() const
{
	const WzRect self = screenGeometry();
	return WzRect(self.x() + art.x(), self.y() + art.y(), art.width(), art.height());
}

void TutorialRow::start()
{
	if (onStart)
	{
		auto handler = onStart;
		handler();
	}
}

bool TutorialRow::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		start();
		return true;
	}
	return MenuControl::handleKey(key);
}

void TutorialRow::released(W_CONTEXT *psContext, WIDGET_KEY key)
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

void TutorialRow::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	skin.drawRow(rect, state, divider);
	auto loader = thumbnails.lock();
	const PlayImage *thumbnail = loader ? loader->thumbnail(choiceLevel(choice)) : nullptr;
	playDrawImageCover(thumbnail, WzRect(rect.x() + art.x(), rect.y() + art.y(), art.width(), art.height()), skin, icon);

	const int x = rect.x() + textX;
	const int w = std::max(0, rect.right() - m.rowPadX - x);
	const int titleH = std::max(title.lineSize(skin), m.smallIconSize);
	int y = rect.y() + textTop;
	skin.drawIcon(icon, WzRect(x, y + (titleH - m.smallIconSize) / 2, m.smallIconSize, m.smallIconSize), skin.colors().accentText);
	const int titleX = x + m.smallIconSize + m.gap / 2;
	title.drawLeft(skin, WzRect(titleX, y, std::max(0, x + w - titleX), titleH), skin.rowTextColor(state));
	y += titleH;
	subtitle.drawLeft(skin, WzRect(x, y, w, subtitle.lineSize(skin)), skin.colors().text2);

	const int ring = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
	drawFocus(WzRect(rect.x() + ring, rect.y() + ring, rect.width() - 2 * ring, rect.height() - 2 * ring));
}

// MARK: - The screen

std::shared_ptr<MenuScreenFrame> TutorialScreen::makeScreen(const std::function<void ()> &onBack, const OnStart &onStart)
{
	auto frame = MenuScreenFrame::make(_("Tutorial"), MenuPanelWidth::Wide);
	frame->setActionBarDivider(false);
	frame->setBreadcrumb({WzString(_("Play"))});
	if (onBack)
	{
		frame->setOnBack(onBack);
	}
	auto screen = std::make_shared<TutorialScreen>();
	screen->frame = frame;
	screen->onStart = onStart;
	screen->build();
	frame->setContent(screen);
	screen->buildActions();
	return frame;
}

std::shared_ptr<TutorialScreen> TutorialScreen::fromScreen(const std::shared_ptr<MenuScreenFrame> &frame)
{
	return frame ? std::dynamic_pointer_cast<TutorialScreen>(frame->content()) : nullptr;
}

void TutorialScreen::build()
{
	thumbnails = PlayMapThumbnails::make(nullptr);
	list = MenuFadeScrollList::make();
	attach(list);
	std::weak_ptr<TutorialScreen> weakSelf = std::static_pointer_cast<TutorialScreen>(shared_from_this());
	auto tutorial = std::make_shared<TutorialRow>(TutorialChoice::Tutorial, thumbnails);
	tutorial->initialize(MenuIcon::Tutorial, _("Basics Tutorial"), _("An introduction to the basics and the interface"),
		_("A guided introduction to the basics of building a base, researching, designing a unit, and the interface."));
	auto fastPlay = std::make_shared<TutorialRow>(TutorialChoice::FastPlay, thumbnails);
	fastPlay->initialize(MenuIcon::Bolt, _("Fast Play"), _("Jump right into a match to practice"),
		_("A single campaign-style mission with an already-built base, and enemies to defeat - ready for practice."));
	for (const auto &row : {tutorial, fastPlay})
	{
		std::weak_ptr<TutorialRow> weakRow = row;
		row->setOnClick([weakSelf, weakRow](MenuControl &) {
			auto self = weakSelf.lock();
			auto clicked = weakRow.lock();
			if (self && clicked)
			{
				self->choose(clicked->getChoice());
			}
		});
		row->setOnStart([weakSelf, weakRow]() {
			auto self = weakSelf.lock();
			auto started = weakRow.lock();
			if (self && started)
			{
				self->choose(started->getChoice());
				self->start();
			}
		});
		rows.push_back(row);
	}
	for (size_t i = 0; i < rows.size(); ++i)
	{
		rows[i]->setDivider(i + 1 < rows.size());
		list->addItem(rows[i]);
	}
	choose(TutorialChoice::Tutorial);
}

void TutorialScreen::buildActions()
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
	if (!actionsCompact)
	{
		keyHints = MenuKeyHints::make();
		keyHints->addHint("Esc", _("Back"));
		keyHints->addHint("\xE2\x86\x91\xE2\x86\x93", _("Choose"));
		keyHints->addHint(_("Enter"), _("Start"));
		screenFrame->addAction(keyHints, true);
	}
	startButton = MenuButton::make(WzString(), MenuButtonKind::Primary, MenuIcon::Play);
	std::weak_ptr<TutorialScreen> weakSelf = std::static_pointer_cast<TutorialScreen>(shared_from_this());
	startButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->start();
		}
	});
	screenFrame->addAction(startButton);
	choose(choice);
}

void TutorialScreen::choose(TutorialChoice newChoice)
{
	choice = newChoice;
	for (size_t i = 0; i < rows.size(); ++i)
	{
		rows[i]->setSelected(rows[i]->getChoice() == choice);
		if (rows[i]->getChoice() == choice && list)
		{
			list->scrollEnsureItemVisible(i);
		}
	}
	if (startButton)
	{
		startButton->setLabel(choice == TutorialChoice::Tutorial ? _("Start Tutorial") : _("Start Fast Play"));
		// Keeps its right edge where the action bar put it
		const int right = startButton->x() + startButton->width();
		const int w = startButton->idealWidth();
		startButton->setGeometry(right - w, startButton->y(), w, startButton->height());
	}
}

void TutorialScreen::start()
{
	if (!onStart)
	{
		return;
	}
	auto handler = onStart;
	const TutorialChoice chosenChoice = choice;
	// (after the widgets have run: starting replaces the screen)
	widgScheduleTask([handler, chosenChoice]() { handler(chosenChoice); });
}

void TutorialScreen::geometryChanged()
{
	if (list)
	{
		list->setGeometry(0, 0, width(), height());
	}
}

void TutorialScreen::run(W_CONTEXT *)
{
	if (actionsBuilt && !actionsRebuildScheduled && MenuLayout::current().compact() != actionsCompact)
	{
		// Not now: the actions are the frame's own children, and the frame is running through them
		actionsRebuildScheduled = true;
		std::weak_ptr<TutorialScreen> weakSelf = std::static_pointer_cast<TutorialScreen>(shared_from_this());
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->actionsRebuildScheduled = false;
				self->buildActions();
			}
		});
	}
	if (menuOverlayOpen())
	{
		return;
	}
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	// The keyboard's focus chooses the row it's on
	auto focused = screenFrame->focusedControl();
	if (auto row = std::dynamic_pointer_cast<TutorialRow>(focused))
	{
		if (row->getChoice() != choice)
		{
			choose(row->getChoice());
		}
	}
	// Enter with nothing focused starts the chosen one
	if (!focused && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)))
	{
		inputLoseFocus();
		start();
	}
}

std::vector<PlayPart> TutorialScreen::describe() const
{
	std::vector<PlayPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	auto screenFrame = frame.lock();
	if (screenFrame)
	{
		parts.push_back(PlayPart{"panel", screenFrame->panelRect(), true, false, 0, ""});
		parts.push_back(PlayPart{"content", screenFrame->contentRect(), true, false, 0, ""});
	}
	if (list)
	{
		parts.push_back(PlayPart{"list", list->screenGeometry(), playShownOnScreen(list), false, 0, ""});
	}
	for (size_t i = 0; i < rows.size(); ++i)
	{
		parts.push_back(PlayPart{"row:" + std::to_string(i), rows[i]->screenGeometry(), playShownOnScreen(rows[i]), rows[i]->isSelected(), m.minTouchHeight, rows[i]->getTitle().toUtf8()});
		parts.push_back(PlayPart{"art:" + std::to_string(i), rows[i]->artScreenRect(), playShownOnScreen(rows[i]), false, 0, ""});
	}
	if (keyHints)
	{
		parts.push_back(PlayPart{"hints", keyHints->screenGeometry(), playShownOnScreen(keyHints), false, 0, ""});
	}
	if (startButton)
	{
		parts.push_back(PlayPart{"button:start", startButton->screenGeometry(), playShownOnScreen(startButton), false, m.minTouchHeight, ""});
	}
	return parts;
}

// MARK: - The title UI

std::shared_ptr<MenuScreenFrame> WzTutorialTitleUI::makeFrame()
{
	std::weak_ptr<WzTutorialTitleUI> weakSelf = std::static_pointer_cast<WzTutorialTitleUI>(shared_from_this());
	return TutorialScreen::makeScreen([weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->goBack();
		}
	}, [](TutorialChoice choice) {
		if (choice == TutorialChoice::Tutorial)
		{
			frontendStartTutorial();
		}
		else
		{
			frontendStartFastPlay();
		}
	});
}
