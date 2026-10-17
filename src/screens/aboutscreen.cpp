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
/** @file
 *  The About popover: the version, the copyright notices and the license, in the menu skin
 */

#include "aboutscreen.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/widget/widget.h"
#include "lib/widget/form.h"
#include "lib/ivis_opengl/textdraw.h"
#include "lib/ivis_opengl/screen.h"
#include "../hci.h"
#include "../titleui/menu/menulayout.h"
#include "../titleui/menu/menuskin.h"
#include "../titleui/menu/menuwidgets.h"
#include "../urlhelpers.h"
#include "../version.h"

#include <algorithm>
#include <cmath>

static std::shared_ptr<W_SCREEN> aboutScreen;

static std::string licenseOverviewURL()
{
	return "https://github.com/Warzone2100/warzone2100/blob/" + version_getUpstreamSourceRef() + "/README-LICENSING.md";
}

static void scheduleCloseAboutScreen()
{
	widgScheduleTask([]() {
		closeAboutScreen();
	});
}

namespace
{

/// The popover's card: it opens over the control that opened it, or in the middle of the screen
class AboutCard : public WIDGET
{
public:
	static std::shared_ptr<AboutCard> make(const std::function<WzRect ()> &anchor)
	{
		auto card = std::make_shared<AboutCard>();
		card->initialize(anchor);
		return card;
	}

	void run(W_CONTEXT *) override;
	void display(int xOffset, int yOffset) override;

private:
	void initialize(const std::function<WzRect ()> &anchor);
	void layOut();
	void place();
	void moveFocus(int direction);

	std::function<WzRect ()> anchor;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText title{MenuFont::Title};
	std::shared_ptr<MenuParagraph> version;
	std::shared_ptr<MenuButton> site;
	std::shared_ptr<MenuParagraph> notices;
	std::shared_ptr<MenuParagraph> terms;
	std::shared_ptr<MenuButton> license;
	std::shared_ptr<MenuButton> close;
	std::vector<std::shared_ptr<MenuButton>> focusOrder;
	int padX = 0;
	int eyebrowY = 0;
	int titleY = 0;
	int dividerY = 0;
	uint32_t skinGeneration = UINT32_MAX;
	int laidOutScreenWidth = -1;
	int laidOutScreenHeight = -1;
};

void AboutCard::initialize(const std::function<WzRect ()> &anchorRect)
{
	anchor = anchorRect;
	eyebrow.setText(WzString::fromUtf8(_("About")).toUpper());
	title.setText(WzString::fromUtf8("Warzone 2100"));
	// (a build's version is long: it wraps)
	version = MenuParagraph::make(WzString::fromUtf8(version_getFormattedVersionString()), MenuFont::Small, true);
	attach(version);
	site = MenuButton::make(WzString::fromUtf8("wz2100.net"), MenuButtonKind::Ghost, MenuIcon::ExternalLink);
	site->setOnClick([](MenuControl &) { openURLInBrowser("https://wz2100.net/"); });
	attach(site);
	// The copyright notices are not translated
	notices = MenuParagraph::make(WzString::fromUtf8(version_getProjectCopyrightNotice()) + ", " + WzString::fromUtf8(version_getOriginalReleaseCopyrightNotice()), MenuFont::Body, false);
	attach(notices);
	WzString warranty = WzString::fromUtf8(_("This program comes with ABSOLUTELY NO WARRANTY."));
	warranty += " ";
	warranty += WzString::fromUtf8(_("This is free software, and you are welcome to redistribute it under certain conditions:"));
	terms = MenuParagraph::make(warranty, MenuFont::Small, true);
	attach(terms);
	license = MenuButton::make(WzString::fromUtf8(_("View License")), MenuButtonKind::Secondary, MenuIcon::ExternalLink);
	license->setOnClick([](MenuControl &) { openURLInBrowser(licenseOverviewURL().c_str()); });
	attach(license);
	close = MenuButton::make(WzString::fromUtf8(_("Close")), MenuButtonKind::Primary);
	close->setOnClick([](MenuControl &) { scheduleCloseAboutScreen(); });
	attach(close);
	focusOrder = {site, license, close};
	close->setFocused(true);
	layOut();
	place();
}

void AboutCard::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	const bool compact = layout.compact();
	auto scaled = [&m](int value) { return static_cast<int>(std::lround(static_cast<float>(value) * m.scale)); };
	padX = compact ? 12 : scaled(18);
	const int padTop = compact ? 10 : scaled(16);
	const int padBottom = compact ? 10 : scaled(16);
	const int gap = compact ? 6 : scaled(10);
	const int buttonGap = compact ? 6 : m.gap;
	const int maxW = std::max(0, layout.screenWidth() - 2 * layout.margin());
	const int buttonsW = license->idealWidth() + buttonGap + std::max(close->idealWidth(), scaled(96));
	const int w = std::min(maxW, std::max(compact ? 300 : scaled(400), buttonsW + 2 * padX));
	const int innerW = std::max(0, w - 2 * padX);

	int y = padTop;
	eyebrowY = y;
	y += eyebrow.lineSize(skin);
	titleY = y;
	y += title.lineSize(skin);
	version->setGeometry(padX, y, innerW, 10);
	version->setGeometry(padX, y, innerW, version->idealHeight());
	y += version->height() + gap / 2;
	const int linkH = std::min(m.buttonHeight, site->idealHeight());
	site->setGeometry(padX - scaled(8), y, std::min(innerW, site->idealWidth()), linkH);
	y += linkH + gap;
	dividerY = y;
	y += gap;
	notices->setGeometry(padX, y, innerW, 10);
	notices->setGeometry(padX, y, innerW, notices->idealHeight());
	y += notices->height() + gap;
	terms->setGeometry(padX, y, innerW, 10);
	terms->setGeometry(padX, y, innerW, terms->idealHeight());
	y += terms->height() + gap + gap / 2;
	const int buttonH = m.buttonHeight;
	int bx = w - padX;
	const int closeW = std::max(close->idealWidth(), scaled(96));
	close->setGeometry(bx - closeW, y, closeW, buttonH);
	bx -= closeW + buttonGap;
	const int licenseW = std::min(license->idealWidth(), std::max(0, bx - padX));
	license->setGeometry(bx - licenseW, y, licenseW, buttonH);
	y += buttonH + padBottom;

	setGeometry(x(), this->y(), w, y);
	skinGeneration = skin.generation();
	laidOutScreenWidth = layout.screenWidth();
	laidOutScreenHeight = layout.screenHeight();
}

void AboutCard::place()
{
	const MenuLayout &layout = MenuLayout::current();
	const int margin = layout.margin();
	const WzRect at = anchor ? anchor() : WzRect();
	int px = (layout.screenWidth() - width()) / 2;
	int py = (layout.screenHeight() - height()) / 2;
	if (at.width() > 0 && at.height() > 0)
	{
		// Over the control, centered on it, or under it where there's no room above
		const int gap = currentMenuSkin().size() == MenuSize::Compact ? 4 : 8;
		px = at.x() + (at.width() - width()) / 2;
		py = (at.top() - gap - height() >= margin) ? at.top() - gap - height() : at.bottom() + gap;
	}
	px = std::max(margin, std::min(px, layout.screenWidth() - margin - width()));
	py = std::max(margin, std::min(py, layout.screenHeight() - margin - height()));
	if (px != x() || py != y())
	{
		move(px, py);
	}
}

void AboutCard::moveFocus(int direction)
{
	const int count = static_cast<int>(focusOrder.size());
	int index = -1;
	for (int i = 0; i < count; ++i)
	{
		if (focusOrder[static_cast<size_t>(i)]->isFocused())
		{
			index = i;
		}
	}
	const int next = (index < 0) ? (direction > 0 ? 0 : count - 1) : (index + direction + count) % count;
	for (int i = 0; i < count; ++i)
	{
		focusOrder[static_cast<size_t>(i)]->setFocused(i == next);
	}
}

void AboutCard::run(W_CONTEXT *)
{
	const MenuLayout &layout = MenuLayout::current();
	if (currentMenuSkin().generation() != skinGeneration || layout.screenWidth() != laidOutScreenWidth || layout.screenHeight() != laidOutScreenHeight)
	{
		layOut();
	}
	place();
	const bool shift = keyDown(KEY_LSHIFT) || keyDown(KEY_RSHIFT);
	if (keyPressed(KEY_ESC))
	{
		scheduleCloseAboutScreen();
	}
	else if (keyPressed(KEY_RIGHTARROW) || keyPressed(KEY_DOWNARROW) || (keyPressed(KEY_TAB) && !shift))
	{
		moveFocus(1);
	}
	else if (keyPressed(KEY_LEFTARROW) || keyPressed(KEY_UPARROW) || (keyPressed(KEY_TAB) && shift))
	{
		moveFocus(-1);
	}
	else if (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE))
	{
		for (const auto &button : focusOrder)
		{
			if (button->isFocused())
			{
				button->activate();
			}
		}
	}
	// (the keys stop here, not at the screen under the popover)
	inputLoseFocus();
}

void AboutCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	skin.drawDialogFrame(rect, MenuShapeKind::Card);
	const int innerW = std::max(0, rect.width() - 2 * padX);
	eyebrow.drawLeft(skin, WzRect(rect.x() + padX, rect.y() + eyebrowY, innerW, eyebrow.lineSize(skin)), c.accentText);
	title.drawLeft(skin, WzRect(rect.x() + padX, rect.y() + titleY, innerW, title.lineSize(skin)), c.text);
	skin.drawDivider(rect.x() + padX, rect.right() - padX, rect.y() + dividerY);
}

}

void showAboutScreen(const std::function<WzRect ()> &anchor)
{
	if (aboutScreen)
	{
		return; // already showing
	}

	auto screen = W_SCREEN::make();
	// (no scrim: a click anywhere outside the card closes it)
	auto rootForm = W_FULLSCREENOVERLAY_CLICKFORM::make();
	rootForm->backgroundColor = pal_RGBA(0, 0, 0, 0);
	rootForm->swallowsInput = false;
	rootForm->onClickedFunc = scheduleCloseAboutScreen;
	rootForm->onCancelPressed = scheduleCloseAboutScreen;
	rootForm->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	screen->psForm->attach(rootForm);

	auto card = AboutCard::make(anchor);
	rootForm->attach(card);

	widgRegisterOverlayScreenOnTopOfScreen(screen, psWScreen);
	aboutScreen = screen;
}

void closeAboutScreen()
{
	if (aboutScreen)
	{
		widgRemoveOverlayScreen(aboutScreen);
		aboutScreen = nullptr;
	}
}
