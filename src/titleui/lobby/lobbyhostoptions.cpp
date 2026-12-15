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

#include "lobbyhostoptions.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/widget/form.h"

#include "src/titleui/menu/menulayout.h"
#include "src/titleui/menu/menuskin.h"
#include "src/titleui/menu/menuwidgets.h"
#include "src/titleui/widgets/lobbyhostoptionsform.h"
#include "src/titleui/widgets/optionsform.h"

#include <algorithm>

namespace
{

std::weak_ptr<W_SCREEN> openDialog;
std::weak_ptr<WIDGET> openPanel;

class LobbyHostOptionsPanel : public WIDGET
{
public:
	void initialize(const std::weak_ptr<WzMultiplayerOptionsTitleUI> &titleUI, const std::weak_ptr<W_SCREEN> &screen);
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void layOut();
	void close();

private:
	MenuText title{MenuFont::Title};
	MenuText subtitle{MenuFont::Small};
	std::shared_ptr<OptionsForm> form;
	std::shared_ptr<MenuButton> done;
	std::weak_ptr<W_SCREEN> screen;
	uint32_t skinGeneration = UINT32_MAX;
	int laidOutWidth = -1;
	int laidOutHeight = -1;
	WzRect laidOutSafeArea;
	bool closing = false;
};

void LobbyHostOptionsPanel::initialize(const std::weak_ptr<WzMultiplayerOptionsTitleUI> &titleUI, const std::weak_ptr<W_SCREEN> &dialogScreen)
{
	screen = dialogScreen;
	title.setText(WzString::fromUtf8(_("Lobby options")));
	subtitle.setText(WzString::fromUtf8(_("Who may join, and what players may change")));
	form = makeLobbyHostOptionsForm(titleUI);
	form->setMenuStyled(true);
	attach(form);
	done = MenuButton::make(WzString::fromUtf8(_("Done")), MenuButtonKind::Primary, MenuIcon::Check);
	std::weak_ptr<LobbyHostOptionsPanel> weakSelf = std::static_pointer_cast<LobbyHostOptionsPanel>(shared_from_this());
	done->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->close();
		}
	});
	attach(done);
	layOut();
}

void LobbyHostOptionsPanel::close()
{
	if (closing)
	{
		return;
	}
	closing = true;
	form->closeHelpPopover();
	auto dialogScreen = screen;
	widgScheduleTask([dialogScreen]() {
		if (auto strongScreen = dialogScreen.lock())
		{
			widgRemoveOverlayScreen(strongScreen);
		}
	});
}

void LobbyHostOptionsPanel::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	const int w = std::min(layout.area().width(), static_cast<int>(560 * m.scale));
	const int innerW = w - 2 * m.panelPadX;
	const int titleH = iV_GetTextLineSize(skin.font(MenuFont::Title));
	const int subtitleH = subtitle.lineSize(skin);
	const int top = m.panelPadTop + titleH + subtitleH + m.headerGap / 2;
	const int bottom = m.barGap + m.buttonHeight + m.panelPadBottom;
	form->setGeometry(m.panelPadX, top, innerW, std::max(1, form->height()));
	const int h = std::min(layout.area().height(), top + form->idealHeight() + bottom);
	setGeometry(layout.dialogX(w), layout.dialogY(h), w, h);
	form->setGeometry(m.panelPadX, top, innerW, std::max(0, h - top - bottom));
	const int bw = std::max(done->idealWidth(), static_cast<int>(96 * m.scale));
	done->setGeometry(w - m.panelPadX - bw, h - m.panelPadBottom - m.buttonHeight, bw, m.buttonHeight);
	skinGeneration = skin.generation();
	laidOutWidth = layout.screenWidth();
	laidOutHeight = layout.screenHeight();
	laidOutSafeArea = layout.safeArea();
}

void LobbyHostOptionsPanel::run(W_CONTEXT *)
{
	const MenuLayout &layout = MenuLayout::current();
	if (currentMenuSkin().generation() != skinGeneration || layout.screenWidth() != laidOutWidth || layout.screenHeight() != laidOutHeight || !(layout.safeArea() == laidOutSafeArea))
	{
		layOut();
	}
}

void LobbyHostOptionsPanel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	skin.drawDialogFrame(rect);
	const int titleH = iV_GetTextLineSize(skin.font(MenuFont::Title));
	const int innerW = rect.width() - 2 * m.panelPadX;
	title.drawLeft(skin, WzRect(rect.x() + m.panelPadX, rect.y() + m.panelPadTop, innerW, titleH), skin.colors().text);
	subtitle.drawLeft(skin, WzRect(rect.x() + m.panelPadX, rect.y() + m.panelPadTop + titleH, innerW, subtitle.lineSize(skin)), skin.colors().text2);
}

}

void lobbyShowHostOptions(const std::weak_ptr<WzMultiplayerOptionsTitleUI> &titleUI, const std::shared_ptr<W_SCREEN> &over)
{
	lobbyCloseHostOptions();
	auto dialogScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	dialogScreen->psForm->attach(scrim);
	auto panel = std::make_shared<LobbyHostOptionsPanel>();
	scrim->attach(panel);
	panel->initialize(titleUI, dialogScreen);
	std::weak_ptr<LobbyHostOptionsPanel> weakPanel = panel;
	auto closePanel = [weakPanel]() {
		inputLoseFocus();
		if (auto strongPanel = weakPanel.lock())
		{
			strongPanel->close();
		}
	};
	scrim->onClickedFunc = closePanel;
	scrim->onCancelPressed = closePanel;
	if (over)
	{
		widgRegisterOverlayScreenOnTopOfScreen(dialogScreen, over);
	}
	else
	{
		widgRegisterOverlayScreen(dialogScreen, 1000);
	}
	openDialog = dialogScreen;
	openPanel = panel;
}

void lobbyCloseHostOptions()
{
	if (auto dialogScreen = openDialog.lock())
	{
		widgRemoveOverlayScreen(dialogScreen);
	}
	openDialog.reset();
	openPanel.reset();
}

nonstd::optional<WzRect> lobbyHostOptionsRect()
{
	auto panel = openPanel.lock();
	if (!panel || !openDialog.lock())
	{
		return nonstd::nullopt;
	}
	return WzRect(panel->screenPosX(), panel->screenPosY(), panel->width(), panel->height());
}
