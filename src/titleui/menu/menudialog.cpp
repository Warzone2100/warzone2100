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

#include "menudialog.h"
#include "menulayout.h"

#include "lib/framework/input.h"
#include "lib/widget/form.h"

#include <algorithm>

namespace
{

class MenuDialogPanel : public WIDGET
{
public:
	void initialize(const MenuConfirmDialog &spec, const std::weak_ptr<W_SCREEN> &screen);
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	void layOut();
	void finish(bool confirmed);

private:
	MenuText title{MenuFont::Title};
	std::shared_ptr<MenuParagraph> message;
	std::shared_ptr<MenuButton> confirm;
	std::shared_ptr<MenuButton> cancel;
	std::function<void ()> onConfirm;
	std::function<void ()> onCancel;
	std::weak_ptr<W_SCREEN> screen;
	uint32_t skinGeneration = UINT32_MAX;
	bool done = false;
};

void MenuDialogPanel::initialize(const MenuConfirmDialog &spec, const std::weak_ptr<W_SCREEN> &dialogScreen)
{
	screen = dialogScreen;
	onConfirm = spec.onConfirm;
	onCancel = spec.onCancel;
	title.setText(spec.title);
	message = MenuParagraph::make(spec.message, MenuFont::Body, true);
	attach(message);
	confirm = MenuButton::make(spec.confirmLabel.isEmpty() ? WzString(_("OK")) : spec.confirmLabel, spec.destructive ? MenuButtonKind::Danger : MenuButtonKind::Primary);
	cancel = MenuButton::make(spec.cancelLabel.isEmpty() ? WzString(_("Cancel")) : spec.cancelLabel, MenuButtonKind::Secondary);
	std::weak_ptr<MenuDialogPanel> weakSelf = std::static_pointer_cast<MenuDialogPanel>(shared_from_this());
	confirm->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->finish(true);
		}
	});
	cancel->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->finish(false);
		}
	});
	attach(cancel);
	attach(confirm);
	// (a destructive confirmation starts on Cancel)
	(spec.destructive ? cancel : confirm)->setFocused(true);
	layOut();
}

void MenuDialogPanel::finish(bool confirmed)
{
	if (done)
	{
		return;
	}
	done = true;
	auto handler = confirmed ? onConfirm : onCancel;
	auto dialogScreen = screen;
	widgScheduleTask([handler, dialogScreen]() {
		menuCloseDialog(dialogScreen.lock());
		if (handler)
		{
			handler();
		}
	});
}

void MenuDialogPanel::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	const int maxW = layout.screenWidth() - 2 * layout.margin();
	const int w = std::min(maxW, static_cast<int>(420 * m.scale) + (skin.size() == MenuSize::Compact ? 80 : 0));
	const int innerW = w - 2 * m.panelPadX;
	message->setGeometry(m.panelPadX, 0, innerW, 10);
	const int titleH = iV_GetTextLineSize(skin.font(MenuFont::Title));
	const int messageH = message->idealHeight();
	const int buttonH = m.buttonHeight;
	const int h = std::min(layout.screenHeight() - 2 * layout.margin(), m.panelPadTop + titleH + m.headerGap / 2 + messageH + m.barGap + m.gap + buttonH + m.panelPadBottom);
	setGeometry(layout.dialogX(w), (layout.screenHeight() - h) / 2, w, h);
	message->setGeometry(m.panelPadX, m.panelPadTop + titleH + m.headerGap / 2, innerW, std::max(0, h - m.panelPadTop - titleH - m.headerGap / 2 - buttonH - m.barGap - m.panelPadBottom));
	int x = w - m.panelPadX;
	for (auto &button : {confirm, cancel})
	{
		const int bw = std::min(std::max(button->idealWidth(), static_cast<int>(96 * m.scale)), innerW / 2 - m.gap);
		button->setGeometry(x - bw, h - m.panelPadBottom - buttonH, bw, buttonH);
		x -= bw + m.gap;
	}
	skinGeneration = skin.generation();
}

void MenuDialogPanel::geometryChanged()
{
}

void MenuDialogPanel::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	if (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE))
	{
		inputLoseFocus();
		finish(!cancel->isFocused());
	}
	else if (keyPressed(KEY_LEFTARROW) || keyPressed(KEY_RIGHTARROW) || keyPressed(KEY_TAB))
	{
		const bool toCancel = !cancel->isFocused();
		cancel->setFocused(toCancel);
		confirm->setFocused(!toCancel);
	}
}

void MenuDialogPanel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	skin.drawDialogFrame(rect, MenuShapeKind::Card);
	const int titleH = iV_GetTextLineSize(skin.font(MenuFont::Title));
	title.drawLeft(skin, WzRect(rect.x() + m.panelPadX, rect.y() + m.panelPadTop, rect.width() - 2 * m.panelPadX, titleH), skin.colors().text);
}

}

std::shared_ptr<W_SCREEN> menuShowConfirmDialog(const MenuConfirmDialog &spec, const std::shared_ptr<W_SCREEN> &over)
{
	auto dialogScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	// (the dialog handles its own keys)
	scrim->swallowsInput = false;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	dialogScreen->psForm->attach(scrim);
	auto panel = std::make_shared<MenuDialogPanel>();
	scrim->attach(panel);
	std::weak_ptr<MenuDialogPanel> weakPanel = panel;
	panel->initialize(spec, dialogScreen);
	scrim->onCancelPressed = [weakPanel]() {
		inputLoseFocus();
		if (auto strongPanel = weakPanel.lock())
		{
			strongPanel->finish(false);
		}
	};
	if (over)
	{
		widgRegisterOverlayScreenOnTopOfScreen(dialogScreen, over);
	}
	else
	{
		widgRegisterOverlayScreen(dialogScreen, 1000);
	}
	return dialogScreen;
}

void menuCloseDialog(const std::shared_ptr<W_SCREEN> &dialogScreen)
{
	if (dialogScreen)
	{
		widgRemoveOverlayScreen(dialogScreen);
	}
}
