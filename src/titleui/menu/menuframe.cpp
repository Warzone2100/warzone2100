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

#include "menuframe.h"
#include "menulist.h"

#include "lib/framework/input.h"
#include "lib/widget/editbox.h"

#include <algorithm>

int32_t MenuHeaderBar::idealHeight()
{
	return currentMenuSkin().metrics().buttonHeight;
}

void MenuHeaderBar::layOut()
{
	const int gap = currentMenuSkin().metrics().gap;
	auto place = [this](WIDGET &widget, int x, int w) {
		const int h = std::min(widget.idealHeight(), height());
		widget.setGeometry(x, (height() - h) / 2, w, h);
	};
	int rightEdge = width();
	for (const auto &widget : right)
	{
		const int w = std::min(widget->idealWidth(), std::max(0, rightEdge));
		place(*widget, rightEdge - w, w);
		rightEdge -= w + gap;
	}
	int x = 0;
	for (const auto &widget : left)
	{
		const int w = std::min(widget->idealWidth(), std::max(0, rightEdge - x));
		place(*widget, x, w);
		x += w + gap;
	}
	if (ifRoom)
	{
		const int w = ifRoom->idealWidth();
		ifRoom->show(rightEdge - w >= x);
		if (ifRoom->visible())
		{
			place(*ifRoom, rightEdge - w, w);
		}
	}
}

std::shared_ptr<MenuScreenFrame> MenuScreenFrame::make(const WzString &titleText, MenuPanelWidth width)
{
	auto frame = std::make_shared<MenuScreenFrame>();
	frame->initialize(titleText, width);
	return frame;
}

void MenuScreenFrame::initialize(const WzString &titleText, MenuPanelWidth width)
{
	title.setText(titleText);
	widthChoice = width;
	setPassesNearTouches(true);
	setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
}

void MenuScreenFrame::setTitle(const WzString &titleText)
{
	title.setText(titleText);
}

void MenuScreenFrame::setBreadcrumb(const std::vector<WzString> &crumbs)
{
	WzString joined;
	for (size_t i = 0; i < crumbs.size(); ++i)
	{
		if (i > 0)
		{
			joined.append(WzString::fromUtf8("  /  "));
		}
		joined.append(crumbs[i]);
	}
	breadcrumb.setText(joined.toUpper());
	layOut();
}

void MenuScreenFrame::setPanelWidth(MenuPanelWidth width)
{
	widthChoice = width;
}

void MenuScreenFrame::setOnBack(const OnBack &handler)
{
	onBack = handler;
	if (onBack && !backButton)
	{
		backButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Back);
		backButton->setTip(_("Back"));
		std::weak_ptr<MenuScreenFrame> weakSelf = std::static_pointer_cast<MenuScreenFrame>(shared_from_this());
		backButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->goBack();
			}
		});
		attach(backButton);
	}
	if (backButton)
	{
		backButton->show(static_cast<bool>(onBack));
	}
	layOut();
}

void MenuScreenFrame::setContent(const std::shared_ptr<WIDGET> &content)
{
	if (contentWidget)
	{
		detach(contentWidget);
	}
	contentWidget = content;
	if (contentWidget)
	{
		attach(contentWidget, ChildZPos::Back);
	}
	layOut();
}

void MenuScreenFrame::setHeaderAccessory(const std::shared_ptr<WIDGET> &widget)
{
	if (headerAccessory)
	{
		detach(headerAccessory);
	}
	headerAccessory = widget;
	if (headerAccessory)
	{
		attach(headerAccessory);
	}
	layOut();
}

void MenuScreenFrame::setTitleAccessory(const std::shared_ptr<WIDGET> &widget)
{
	if (titleAccessory)
	{
		detach(titleAccessory);
	}
	titleAccessory = widget;
	if (titleAccessory)
	{
		attach(titleAccessory);
	}
	layOut();
}

void MenuScreenFrame::addAction(const std::shared_ptr<WIDGET> &widget, bool atLeft)
{
	(atLeft ? leftActions : rightActions).push_back(widget);
	attach(widget);
	layOut();
}

void MenuScreenFrame::setActionBarFill(const std::shared_ptr<WIDGET> &widget)
{
	if (actionBarFill)
	{
		detach(actionBarFill);
	}
	actionBarFill = widget;
	if (actionBarFill)
	{
		attach(actionBarFill);
	}
	layOut();
}

void MenuScreenFrame::clearActions()
{
	for (auto &widget : rightActions)
	{
		detach(widget);
	}
	for (auto &widget : leftActions)
	{
		detach(widget);
	}
	rightActions.clear();
	leftActions.clear();
	layOut();
}

void MenuScreenFrame::setListDetail(const std::shared_ptr<MenuListDetail> &newListDetail)
{
	listDetail = newListDetail;
}

MenuHeaderLines MenuHeaderLines::make(const MenuSkin &skin, bool withCrumb)
{
	const MenuMetrics &m = skin.metrics();
	MenuHeaderLines lines;
	lines.titleHeight = iV_GetTextLineSize(skin.font(MenuFont::Title));
	int block = lines.titleHeight;
	int gap = 0;
	if (withCrumb && skin.size() != MenuSize::Compact)
	{
		lines.crumbHeight = iV_GetTextLineSize(skin.font(MenuFont::Eyebrow));
		// (with the fonts' own line spacing, this leaves a small space between the two lines' ink)
		gap = static_cast<int>(std::lround(2.f * m.scale));
		block += lines.crumbHeight + gap;
	}
	lines.height = std::max(block, m.buttonHeight);
	lines.crumbTop = (lines.height - block) / 2;
	lines.titleTop = lines.crumbTop + lines.crumbHeight + gap;
	return lines;
}

MenuHeaderLines MenuScreenFrame::headerLines() const
{
	return MenuHeaderLines::make(currentMenuSkin(), !breadcrumb.empty());
}

int MenuScreenFrame::actionBarHeight() const
{
	if (rightActions.empty() && leftActions.empty() && !actionBarFill)
	{
		return 0;
	}
	const MenuMetrics &m = currentMenuSkin().metrics();
	int height = m.buttonHeight;
	for (const auto &widget : rightActions)
	{
		height = std::max(height, widget->idealHeight());
	}
	if (actionBarFill && actionBarFill->visible())
	{
		height = std::max(height, actionBarFill->idealHeight());
	}
	return height;
}

WzRect MenuScreenFrame::contentRect() const
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	const int top = currentPanel.top() + m.panelPadTop + headerLines().height + m.headerGap;
	const int bar = actionBarHeight();
	const int bottom = currentPanel.bottom() - m.panelPadBottom - (bar > 0 ? bar + m.barGap : 0);
	return WzRect(currentPanel.left() + m.panelPadX, top, std::max(0, currentPanel.width() - 2 * m.panelPadX), std::max(0, bottom - top));
}

void MenuScreenFrame::layOut()
{
	if (currentPanel.width() <= 0)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int left = currentPanel.left() + m.panelPadX;
	const int right = currentPanel.right() - m.panelPadX;
	const int top = currentPanel.top() + m.panelPadTop;
	const MenuHeaderLines lines = headerLines();
	// Header: Back at the left and the accessory at the right, centered on the title and the line over it
	if (backButton && backButton->visible())
	{
		const int size = m.buttonHeight;
		backButton->setGeometry(left, top + (lines.height - size) / 2, size, size);
	}
	if (headerAccessory)
	{
		int w = std::min(headerAccessory->idealWidth(), (right - left) / 2);
		if (headerAccessoryInset >= 0)
		{
			int titleEnd = left;
			if (backButton && backButton->visible())
			{
				titleEnd = backButton->x() + backButton->width() + m.headerGap;
			}
			titleEnd += std::max(title.naturalWidth(skin), skin.size() != MenuSize::Compact ? breadcrumb.naturalWidth(skin) : 0) + m.gap;
			w = std::max(0, right - std::max(left + headerAccessoryInset, titleEnd));
		}
		const int h = std::min(headerAccessory->idealHeight(), lines.height);
		headerAccessory->setGeometry(right - w, top + (lines.height - h) / 2, w, h);
	}
	if (titleAccessory && titleAccessory->visible())
	{
		int titleLeft = left;
		if (backButton && backButton->visible())
		{
			titleLeft = backButton->x() + backButton->width() + m.headerGap;
		}
		const int titleRight = (headerAccessory && headerAccessory->visible()) ? headerAccessory->x() - m.gap : right;
		const int w = titleAccessory->idealWidth();
		const int h = std::min(titleAccessory->idealHeight(), std::max(lines.titleHeight, m.chipHeight));
		const int x = std::min(titleLeft + title.naturalWidth(skin) + m.gap / 2, titleRight - w);
		titleAccessory->setGeometry(x, top + lines.titleTop + (lines.titleHeight - h) / 2, w, h);
	}
	if (contentWidget)
	{
		const WzRect content = contentRect();
		contentWidget->setGeometry(content.x(), content.y(), content.width(), content.height());
	}
	// Action bar: right to left from the right edge, then left to right from the left edge
	const int bar = actionBarHeight();
	if (bar > 0)
	{
		const int barTop = currentPanel.bottom() - m.panelPadBottom - bar;
		int x = right;
		int leftEdge = left;
		int fillLeft = left;
		for (const auto &widget : leftActions)
		{
			const int w = std::min(widget->idealWidth(), (right - left) / 2);
			const int h = std::min(widget->idealHeight(), bar);
			widget->setGeometry(leftEdge, barTop + (bar - h) / 2, w, h);
			leftEdge += w + m.gap;
			if (widget->visible())
			{
				fillLeft = leftEdge;
			}
		}
		for (const auto &widget : rightActions)
		{
			auto button = std::dynamic_pointer_cast<MenuButton>(widget);
			// The main call to action takes the space that's left
			int w = (button && button->isCallToAction()) ? std::max(widget->idealWidth(), (x - leftEdge) * 3 / 5) : widget->idealWidth();
			w = std::min(w, std::max(0, x - leftEdge));
			const int h = std::min(widget->idealHeight(), bar);
			widget->setGeometry(x - w, barTop + (bar - h) / 2, w, h);
			x -= w + m.gap;
		}
		if (actionBarFill)
		{
			actionBarFill->setGeometry(fillLeft, barTop, std::max(0, x - fillLeft), bar);
		}
	}
}

void MenuScreenFrame::geometryChanged()
{
	layOut();
}

void MenuScreenFrame::screenSizeDidChange(int oldWidth, int oldHeight, int newWidth, int newHeight)
{
	WIDGET::screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
	slide.reset();
}

void MenuScreenFrame::goBack()
{
	if (auto details = listDetail.lock())
	{
		if (details->back())
		{
			return;
		}
	}
	if (onBack)
	{
		auto handler = onBack;
		widgScheduleTask([handler]() { handler(); });
	}
}

void MenuScreenFrame::setFocusedControl(const std::shared_ptr<MenuControl> &control)
{
	if (auto previous = focus.lock())
	{
		previous->setFocused(false);
	}
	focus = control;
	if (control)
	{
		control->setFocused(true);
	}
}

std::vector<std::shared_ptr<MenuControl>> MenuScreenFrame::focusableControls()
{
	// In reading order within each container (by lines, then left to right), containers in the order they show: the
	// header, the content (a scrolling list's items in list order, wherever it's scrolled), then the action bar
	auto readingOrder = [](const std::shared_ptr<WIDGET> &a, const std::shared_ptr<WIDGET> &b) {
		const int ca = a->y() + a->height() / 2;
		const int cb = b->y() + b->height() / 2;
		if (ca < b->y() || cb > a->y() + a->height())
		{
			return ca < cb;
		}
		return a->x() < b->x();
	};
	std::vector<std::shared_ptr<MenuControl>> controls;
	std::function<void (const std::shared_ptr<WIDGET> &)> collect = [&](const std::shared_ptr<WIDGET> &widget) {
		if (!widget->visible())
		{
			return;
		}
		if (auto control = std::dynamic_pointer_cast<MenuControl>(widget))
		{
			if (control->focusable())
			{
				controls.push_back(control);
				// (a row's own control is reached through the row)
				return;
			}
		}
		std::vector<std::shared_ptr<WIDGET>> children(widget->children().begin(), widget->children().end());
		std::stable_sort(children.begin(), children.end(), readingOrder);
		for (const auto &child : children)
		{
			collect(child);
		}
	};
	collect(shared_from_this());
	return controls;
}

void MenuScreenFrame::moveFocus(int direction)
{
	const auto controls = focusableControls();
	if (controls.empty())
	{
		return;
	}
	const auto current = focus.lock();
	auto it = std::find(controls.begin(), controls.end(), current);
	size_t index = 0;
	if (it == controls.end())
	{
		// The first (or last) control in the content, else the first
		index = direction > 0 ? 0 : controls.size() - 1;
		if (direction > 0 && contentWidget)
		{
			const WzRect content = contentRect();
			for (size_t i = 0; i < controls.size(); ++i)
			{
				if (controls[i]->screenGeometry().top() >= content.top())
				{
					index = i;
					break;
				}
			}
		}
	}
	else
	{
		const size_t at = static_cast<size_t>(it - controls.begin());
		index = direction > 0 ? std::min(at + 1, controls.size() - 1) : (at > 0 ? at - 1 : 0);
	}
	setFocusedControl(controls[index]);
}

void MenuScreenFrame::handleKeys()
{
	if (W_EDITBOX::currentEditBox() != nullptr)
	{
		return;
	}
	if (menuOverlayOpen(screenPointer.lock()))
	{
		return;
	}
	auto control = focus.lock();
	if (control && (!control->visible() || !control->focusable()))
	{
		setFocusedControl(nullptr);
		control.reset();
	}
	auto route = [this, &control](MenuFocusKey key) {
		auto to = (focusRouter && control) ? focusRouter(control, key) : nullptr;
		if (to)
		{
			setFocusedControl(to);
		}
		return to != nullptr;
	};
	if (keyPressed(KEY_ESC))
	{
		inputLoseFocus();
		if (!route(MenuFocusKey::Esc))
		{
			goBack();
		}
		return;
	}
	auto offer = [&control](MenuKey key) { return control && control->handleKey(key); };
	const bool shift = keyDown(KEY_LSHIFT) || keyDown(KEY_RSHIFT);
	if (keyPressed(KEY_DOWNARROW) || (keyPressed(KEY_TAB) && !shift))
	{
		if (!keyPressed(KEY_DOWNARROW) || !offer(MenuKey::Down))
		{
			moveFocus(1);
		}
	}
	else if (keyPressed(KEY_UPARROW) || (keyPressed(KEY_TAB) && shift))
	{
		if (!keyPressed(KEY_UPARROW) || !offer(MenuKey::Up))
		{
			moveFocus(-1);
		}
	}
	else if (keyPressed(KEY_LEFTARROW))
	{
		if (!offer(MenuKey::Left) && !route(MenuFocusKey::Left))
		{
			moveFocus(-1);
		}
	}
	else if (keyPressed(KEY_RIGHTARROW))
	{
		if (!offer(MenuKey::Right) && !route(MenuFocusKey::Right))
		{
			moveFocus(1);
		}
	}
	else if (control && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE)))
	{
		inputLoseFocus();
		control->handleKey(MenuKey::Activate);
	}
	// A click hides the focus (the pointer took over)
	if (focus.lock() && (mousePressed(MOUSE_LMB) || mousePressed(MOUSE_RMB)))
	{
		setFocusedControl(nullptr);
	}
}

WzRect MenuScreenFrame::targetPanelRect() const
{
	const MenuLayout &layout = MenuLayout::current();
	WzRect panel = layout.panelRect(widthChoice);
	if (preferredPanelWidth > 0 && widthChoice == MenuPanelWidth::Wide && !layout.wideAtLeft())
	{
		// (still centered, and inside the screen's margins)
		const int preferred = static_cast<int>(preferredPanelWidth * currentMenuSkin().metrics().scale);
		const WzRect safe = layout.safeArea();
		const int wanted = std::min(preferred, layout.area().width());
		if (wanted > panel.width())
		{
			panel = WzRect(safe.x() + (safe.width() - wanted) / 2, panel.y(), wanted, panel.height());
		}
	}
	if (maxPanelHeight > 0)
	{
		const int limit = static_cast<int>(maxPanelHeight * currentMenuSkin().metrics().scale);
		if (panel.height() > limit)
		{
			panel = WzRect(panel.x(), panel.y() + (panel.height() - limit) / 2, panel.width(), limit);
		}
	}
	if (maxPanelWidth <= 0)
	{
		return panel;
	}
	const int limit = static_cast<int>(maxPanelWidth * currentMenuSkin().metrics().scale);
	if (panel.width() <= limit)
	{
		return panel;
	}
	// (centered, as Wide is, unless Wide screens go at the left. A dialog is always centered)
	const bool atLeft = layout.wideAtLeft() && widthChoice != MenuPanelWidth::Dialog;
	const int x = atLeft ? panel.x() : panel.x() + (panel.width() - limit) / 2;
	return WzRect(x, panel.y(), limit, panel.height());
}

void MenuScreenFrame::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuLayout &layout = MenuLayout::current();
	const WzRect target = targetPanelRect();
	const WzRect panel = slide.update(target);
	const bool moved = panel.left() != currentPanel.left() || panel.top() != currentPanel.top() || panel.right() != currentPanel.right() || panel.bottom() != currentPanel.bottom();
	currentPanel = panel;
	if (moved || skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut();
	}
	if (publishesHints && visible())
	{
		layout.publishHints(currentPanel, widthChoice);
	}
	handleKeys();
}

void MenuScreenFrame::display(int xOffset, int yOffset)
{
	if (currentPanel.width() <= 0)
	{
		// (before the first run)
		currentPanel = targetPanelRect();
		layOut();
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect panel(xOffset + currentPanel.x(), yOffset + currentPanel.y(), currentPanel.width(), currentPanel.height());
	if (widthChoice == MenuPanelWidth::Dialog)
	{
		skin.drawDialogFrame(panel);
	}
	else
	{
		skin.drawPanel(panel, true);
	}

	int left = panel.left() + m.panelPadX;
	int right = panel.right() - m.panelPadX;
	const int top = panel.top() + m.panelPadTop;
	const MenuHeaderLines lines = headerLines();
	if (backButton && backButton->visible())
	{
		left = xOffset + backButton->x() + backButton->width() + m.headerGap;
	}
	if (headerAccessory && headerAccessory->visible())
	{
		right = xOffset + headerAccessory->x() - m.gap;
	}
	if (lines.crumbHeight > 0)
	{
		breadcrumb.drawLeft(skin, WzRect(left, top + lines.crumbTop, right - left, lines.crumbHeight), skin.colors().accentText);
	}
	const int titleRight = (titleAccessory && titleAccessory->visible()) ? xOffset + titleAccessory->x() - m.gap / 2 : right;
	title.drawLeft(skin, WzRect(left, top + lines.titleTop, std::max(0, titleRight - left), lines.titleHeight), skin.colors().text);
	if (actionBarDivider && actionBarHeight() > 0 && skin.id() == MenuSkinId::Modern)
	{
		const int barTop = panel.bottom() - m.panelPadBottom - actionBarHeight() - m.barGap / 2;
		skin.drawDivider(panel.left() + m.panelPadX, panel.right() - m.panelPadX, barTop);
	}
}
