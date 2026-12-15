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

#include "ingamemenu.h"
#include "menu/menudialog.h"
#include "menu/menulayout.h"
#include "menu/menuwidgets.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/widget/editbox.h"
#include "lib/widget/form.h"

#include "../hci.h"

class InGameMenuPanel : public WIDGET
{
public:
	void initialize(const InGameMenuSpec &menuSpec);
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	void layOut();
	std::vector<InGameMenuPart> describe() const;
	void moveFocus(int direction);
	void confirmQuit();
	void closeDialog();

private:
	std::shared_ptr<MenuButton> addRow(const std::string &name, const char *label, MenuIcon icon, MenuButtonKind kind, const std::function<void ()> &action);
	int contentHeight();

	InGameMenuSpec spec;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText title{MenuFont::Title};
	std::vector<std::pair<std::string, std::shared_ptr<MenuButton>>> rows;
	size_t quitRow = 0;
	int focus = -1;
	int dividerY = 0;
	std::shared_ptr<W_SCREEN> dialog;
	uint32_t skinGeneration = UINT32_MAX;
	int laidOutX = -1;
	int laidOutY = -1;
	int laidOutWidth = -1;
	int laidOutHeight = -1;
};

/// The menu's buttons: full width, a row tall, stacked with a small gap
static int buttonHeight(const MenuMetrics &m)
{
	return m.rowHeightOneLine;
}

static int buttonGap(const MenuMetrics &m)
{
	return m.gap / 2;
}

static std::shared_ptr<W_SCREEN> menuScreen;
static std::weak_ptr<InGameMenuPanel> menuPanel;

/// Shows the menu from the frame after the one it was asked in, so the frame drawn then doesn't have it (ex. for a
/// save's screenshot). Until then the scrim is clear and the panel hidden, though the scrim already takes the input.
class InGameMenuReveal : public WIDGET
{
public:
	InGameMenuReveal(const std::shared_ptr<W_FULLSCREENOVERLAY_CLICKFORM> &scrim, const std::shared_ptr<InGameMenuPanel> &panel, PIELIGHT scrimColour)
		: scrim(scrim), panel(panel), scrimColour(scrimColour), askedInFrame(frameGetFrameNumber())
	{
	}

	void run(W_CONTEXT *) override
	{
		if (shown || frameGetFrameNumber() == askedInFrame)
		{
			return;
		}
		shown = true;
		if (auto form = scrim.lock())
		{
			form->backgroundColor = scrimColour;
		}
		if (auto menu = panel.lock())
		{
			menu->show();
		}
	}

	void display(int, int) override
	{
	}

private:
	std::weak_ptr<W_FULLSCREENOVERLAY_CLICKFORM> scrim;
	std::weak_ptr<InGameMenuPanel> panel;
	PIELIGHT scrimColour;
	UDWORD askedInFrame;
	bool shown = false;
};

/// Runs an action after the widgets have run (it closes the menu)
static std::function<void ()> later(const std::function<void ()> &action)
{
	return [action]() {
		if (action)
		{
			widgScheduleTask(action);
		}
	};
}

std::shared_ptr<MenuButton> InGameMenuPanel::addRow(const std::string &name, const char *label, MenuIcon icon, MenuButtonKind kind, const std::function<void ()> &action)
{
	auto row = MenuButton::make(WzString::fromUtf8(label), kind, icon);
	auto run = later(action);
	row->setOnClick([run](MenuControl &) { run(); });
	attach(row);
	rows.emplace_back(name, row);
	return row;
}

void InGameMenuPanel::initialize(const InGameMenuSpec &menuSpec)
{
	spec = menuSpec;
	eyebrow.setText(spec.eyebrow.toUpper());
	title.setText(spec.title);
	addRow("row:resume", _("Resume"), MenuIcon::Play, MenuButtonKind::Primary, spec.onResume);
	if (spec.guide)
	{
		addRow("row:guide", _("View guide"), MenuIcon::Tutorial, MenuButtonKind::Secondary, spec.onGuide);
	}
	if (spec.save)
	{
		addRow("row:save", _("Save game"), MenuIcon::Save, MenuButtonKind::Secondary, spec.onSave);
	}
	if (spec.load)
	{
		addRow("row:load", _("Load game"), MenuIcon::Load, MenuButtonKind::Secondary, spec.onLoad);
	}
	addRow("row:options", _("Options"), MenuIcon::Options, MenuButtonKind::Secondary, spec.onOptions);
	quitRow = rows.size();
	std::weak_ptr<InGameMenuPanel> weakSelf = std::static_pointer_cast<InGameMenuPanel>(shared_from_this());
	addRow("row:quit", spec.hostQuit ? _("Host quit") : _("Quit to main menu"), MenuIcon::Quit, MenuButtonKind::Danger, [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->confirmQuit();
		}
	});
}

void InGameMenuPanel::confirmQuit()
{
	if (spec.quitTitle.isEmpty())
	{
		if (spec.onQuit)
		{
			spec.onQuit();
		}
		return;
	}
	MenuConfirmDialog confirm;
	confirm.title = spec.quitTitle;
	confirm.message = spec.quitMessage;
	confirm.confirmLabel = WzString::fromUtf8(spec.hostQuit ? _("Host quit") : _("Quit"));
	confirm.cancelLabel = WzString::fromUtf8(_("Cancel"));
	confirm.destructive = true;
	auto onQuit = spec.onQuit;
	confirm.onConfirm = later(onQuit);
	dialog = menuShowConfirmDialog(confirm, screenPointer.lock());
}

void InGameMenuPanel::closeDialog()
{
	menuCloseDialog(dialog);
	dialog.reset();
}

int InGameMenuPanel::contentHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	int h = m.panelPadTop + eyebrow.lineSize(skin) + title.lineSize(skin) + m.headerGap;
	h += static_cast<int>(rows.size()) * buttonHeight(m) + static_cast<int>(rows.size() - 1) * buttonGap(m);
	return h + m.sectionGap - buttonGap(m) + m.panelPadBottom;
}

void InGameMenuPanel::layOut()
{
	if (rows.empty())
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	int y = m.panelPadTop + eyebrow.lineSize(skin) + title.lineSize(skin) + m.headerGap;
	const int x = m.panelPadX;
	const int w = std::max(0, width() - 2 * x);
	const int h = buttonHeight(m);
	for (size_t i = 0; i < rows.size(); ++i)
	{
		if (i == quitRow)
		{
			// (in place of the gap after the last button)
			y -= buttonGap(m);
			dividerY = y + m.sectionGap / 2;
			y += m.sectionGap;
		}
		rows[i].second->setGeometry(x, y, w, h);
		y += h + buttonGap(m);
	}
}

void InGameMenuPanel::moveFocus(int direction)
{
	const int count = static_cast<int>(rows.size());
	const int next = focus < 0 ? (direction > 0 ? 0 : count - 1) : (focus + direction + count) % count;
	if (focus >= 0)
	{
		rows[static_cast<size_t>(focus)].second->setFocused(false);
	}
	focus = next;
	rows[static_cast<size_t>(focus)].second->setFocused(true);
}

void InGameMenuPanel::run(W_CONTEXT *)
{
	// The panel's place: the menus' column width and as tall as its rows, centered on the screen
	MenuSkin &skin = currentMenuSkin();
	const MenuLayout &layout = MenuLayout::current();
	const WzRect left = layout.panelRect(MenuPanelWidth::Column);
	const WzRect safe = layout.safeArea();
	const WzRect column(safe.x() + (safe.width() - left.width()) / 2, left.y(), left.width(), left.height());
	const int h = std::min(contentHeight(), column.height());
	if (skin.generation() != skinGeneration || column.x() != laidOutX || column.y() != laidOutY || column.width() != laidOutWidth || h != laidOutHeight)
	{
		skinGeneration = skin.generation();
		laidOutX = column.x();
		laidOutY = column.y();
		laidOutWidth = column.width();
		laidOutHeight = h;
		setGeometry(column.x(), column.y() + (column.height() - h) / 2, column.width(), h);
		layOut();
	}

	if (W_EDITBOX::currentEditBox() != nullptr || menuOverlayOpen(screenPointer.lock()))
	{
		return;
	}
	if (keyPressed(KEY_ESC))
	{
		inputLoseFocus();
		later(spec.onResume)();
		return;
	}
	const bool shift = keyDown(KEY_LSHIFT) || keyDown(KEY_RSHIFT);
	if (keyPressed(KEY_DOWNARROW) || (keyPressed(KEY_TAB) && !shift))
	{
		moveFocus(1);
	}
	else if (keyPressed(KEY_UPARROW) || (keyPressed(KEY_TAB) && shift))
	{
		moveFocus(-1);
	}
	else if (focus >= 0 && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE)))
	{
		inputLoseFocus();
		rows[static_cast<size_t>(focus)].second->activate();
		return;
	}
	// A click hides the focus (the pointer took over)
	if (focus >= 0 && (mousePressed(MOUSE_LMB) || mousePressed(MOUSE_RMB)))
	{
		rows[static_cast<size_t>(focus)].second->setFocused(false);
		focus = -1;
	}
}

void InGameMenuPanel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	skin.drawPanel(rect, false);
	int y0 = rect.y() + m.panelPadTop;
	const int w = std::max(0, rect.width() - 2 * m.panelPadX);
	const int eyebrowH = eyebrow.lineSize(skin);
	eyebrow.drawCentered(skin, WzRect(rect.x() + m.panelPadX, y0, w, eyebrowH), skin.colors().accentText);
	y0 += eyebrowH;
	title.drawCentered(skin, WzRect(rect.x() + m.panelPadX, y0, w, title.lineSize(skin)), skin.colors().text);
	if (quitRow < rows.size())
	{
		skin.drawDivider(rect.x() + m.panelPadX, rect.right() - m.panelPadX, rect.y() + dividerY);
	}
}

std::vector<InGameMenuPart> InGameMenuPanel::describe() const
{
	std::vector<InGameMenuPart> parts;
	parts.push_back({"panel", screenGeometry(), false});
	for (size_t i = 0; i < rows.size(); ++i)
	{
		parts.push_back({rows[i].first, rows[i].second->screenGeometry(), static_cast<int>(i) == focus});
	}
	return parts;
}

void inGameMenuShow(const InGameMenuSpec &spec)
{
	inGameMenuClose();
	menuScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	// (lighter than a dialog's: the paused game shows)
	PIELIGHT scrimColour = currentMenuSkin().colors().scrim;
	scrimColour.byte.a = static_cast<uint8_t>(scrimColour.byte.a / 2);
	scrim->backgroundColor = pal_RGBA(0, 0, 0, 0);
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	menuScreen->psForm->attach(scrim);
	auto panel = std::make_shared<InGameMenuPanel>();
	panel->hide();
	scrim->attach(std::make_shared<InGameMenuReveal>(scrim, panel, scrimColour));
	// (the panel runs before the scrim, which then clears the input: the game's keys don't act behind it)
	scrim->attach(panel);
	panel->initialize(spec);
	menuPanel = panel;
	widgRegisterOverlayScreenOnTopOfScreen(menuScreen, psWScreen);
}

void inGameMenuClose()
{
	if (auto panel = menuPanel.lock())
	{
		panel->closeDialog();
	}
	if (menuScreen)
	{
		widgRemoveOverlayScreen(menuScreen);
		menuScreen.reset();
	}
	menuPanel.reset();
}

bool inGameMenuShown()
{
	return menuScreen != nullptr;
}

std::vector<InGameMenuPart> inGameMenuDescribe()
{
	auto panel = menuPanel.lock();
	return panel ? panel->describe() : std::vector<InGameMenuPart>();
}

void inGameMenuMoveHighlight(int steps)
{
	if (auto panel = menuPanel.lock())
	{
		for (int i = 0; i < steps; ++i)
		{
			panel->moveFocus(1);
		}
	}
}

void inGameMenuAskToQuit()
{
	if (auto panel = menuPanel.lock())
	{
		panel->confirmQuit();
	}
}
