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


#include "joindialogs.h"
#include "hubmappreviews.h"
#include "menu/menulayout.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/widget/form.h"

#include "../version.h"

#include <algorithm>
#include <cmath>

// MARK: - The dialog's contents

struct JoinDialogButton
{
	WzString label;
	nonstd::optional<MenuIcon> icon;
	bool primary = false;
	std::function<void ()> action;
};

enum class JoinDialogBody : uint8_t
{
	Steps,
	Message,
	Password,
	Resolve,
};

struct JoinDialogView
{
	std::string state; ///< a name for tests
	WzString title;
	nonstd::optional<MenuIcon> titleIcon;
	bool titleWarning = false; ///< the icon in the warning color (else the accent's)
	JoinDialogBody body = JoinDialogBody::Message;
	// Steps
	JoinStep step = JoinStep::GatheringDetails;
	bool viaLobby = true;
	// Message
	WzString eyebrow;
	WzString headline;
	WzString detail;
	// Password, Resolve
	bool passwordRejected = false;
	std::function<void (const WzString &password)> submitPassword;
	std::shared_ptr<WIDGET> resolveWidget;
	/// Left to right: the main one last
	std::vector<JoinDialogButton> buttons;
};

static const JoinStep JOIN_STEPS[] = {
	JoinStep::GatheringDetails,
	JoinStep::Connecting,
	JoinStep::Handshake,
	JoinStep::RequestingJoin,
	JoinStep::Synchronizing,
};
constexpr size_t JOIN_STEP_COUNT = sizeof(JOIN_STEPS) / sizeof(JOIN_STEPS[0]);

static WzString joinStepLabel(JoinStep step)
{
	switch (step)
	{
	case JoinStep::GatheringDetails: return WzString::fromUtf8(_("Gathering connection details"));
	case JoinStep::Connecting: return WzString::fromUtf8(_("Attempting to connect"));
	case JoinStep::Handshake: return WzString::fromUtf8(_("Establishing connection handshake"));
	case JoinStep::RequestingJoin: return WzString::fromUtf8(_("Requesting to join game"));
	case JoinStep::Synchronizing: return WzString::fromUtf8(_("Synchronizing data with host"));
	}
	return WzString();
}

/// Runs a dialog's action after the widgets have run (it may close the dialog's screen)
static std::function<void ()> later(const std::function<void ()> &action)
{
	return [action]() { widgScheduleTask(action); };
}

static int scaled(int regular)
{
	return static_cast<int>(std::lround(regular * currentMenuSkin().metrics().scale));
}

// MARK: - JoinDialogPanel

class JoinDialogPanel : public WIDGET
{
public:
	static std::shared_ptr<JoinDialogPanel> make(const JoinDialogGame &game);
	void show(const JoinDialogView &newView);
	/// Moves the steps on (without building the dialog again)
	void setStep(JoinStep step);
	const JoinDialogView &currentView() const { return view; }
	std::vector<JoinDialogPart> describe() const;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;

private:
	void layOut();
	int stepHeight() const;
	size_t firstStep() const { return view.viaLobby ? 0 : 1; }
	void moveFocus(int direction);
	void submitPassword();
	void drawSpinner(int cx, int cy, int radius, PIELIGHT colour) const;
	void drawRing(int cx, int cy, int radius, PIELIGHT colour) const;

	JoinDialogGame game;
	JoinDialogView view;
	MenuText title{MenuFont::Title};
	MenuText cardName{MenuFont::BodyBold};
	MenuText cardLine{MenuFont::RowSub};
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText errorText{MenuFont::Small};
	MenuText stepTexts[JOIN_STEP_COUNT];
	std::shared_ptr<MenuParagraph> headline;
	std::shared_ptr<MenuParagraph> detail;
	std::shared_ptr<MenuSearchField> passwordField;
	std::shared_ptr<MenuButton> revealButton;
	std::shared_ptr<WIDGET> resolveWidget;
	std::vector<std::shared_ptr<MenuButton>> buttons;
	int focusIndex = -1;
	bool focusShown = false;
	bool revealed = false;
	uint32_t skinGeneration = UINT32_MAX;
	// Where the drawn parts go (in its own coordinates)
	WzRect titleRect;
	WzRect cardRect;
	WzRect eyebrowRect;
	WzRect stepsRect;
	WzRect errorRect;
};

static std::weak_ptr<JoinDialogPanel> openPanel;

std::shared_ptr<JoinDialogPanel> JoinDialogPanel::make(const JoinDialogGame &game)
{
	auto panel = std::make_shared<JoinDialogPanel>();
	panel->game = game;
	panel->cardName.setText(game.name);
	panel->cardLine.setText(game.line);
	for (size_t i = 0; i < JOIN_STEP_COUNT; ++i)
	{
		panel->stepTexts[i].setText(joinStepLabel(JOIN_STEPS[i]));
	}
	panel->headline = MenuParagraph::make(WzString(), MenuFont::BodyBold, false);
	panel->detail = MenuParagraph::make(WzString(), MenuFont::Body, true);
	panel->attach(panel->headline);
	panel->attach(panel->detail);
	panel->setCalcLayout([](WIDGET *psWidget) {
		static_cast<JoinDialogPanel *>(psWidget)->layOut();
	});
	openPanel = panel;
	return panel;
}

void JoinDialogPanel::show(const JoinDialogView &newView)
{
	view = newView;
	title.setText(view.title);
	eyebrow.setText(view.eyebrow.toUpper());
	errorText.setText(WzString::fromUtf8(_("That password didn't work. Try again.")));
	const bool message = view.body == JoinDialogBody::Message;
	if (message)
	{
		headline->setText(view.headline);
		detail->setText(view.detail);
	}
	else if (view.body == JoinDialogBody::Password)
	{
		headline->setText(WzString());
		detail->setText(WzString::fromUtf8(_("The host has set a password for this game.")));
	}
	else if (view.body == JoinDialogBody::Resolve)
	{
		headline->setText(WzString());
		detail->setText(WzString::fromUtf8(_("The host has requested additional verification")));
	}
	headline->show(message && !view.headline.isEmpty());
	detail->show(view.body != JoinDialogBody::Steps && !(message && view.detail.isEmpty()));

	// The password field stays while the password is asked again (keeping what was typed)
	if (view.body == JoinDialogBody::Password && !passwordField)
	{
		passwordField = MenuSearchField::make(WzString::fromUtf8(_("Password")));
		passwordField->setIcon(MenuIcon::Lock);
		passwordField->setMasked(true);
		std::weak_ptr<JoinDialogPanel> weakSelf = std::static_pointer_cast<JoinDialogPanel>(shared_from_this());
		passwordField->setOnReturn([weakSelf](MenuSearchField &) {
			if (auto self = weakSelf.lock())
			{
				self->submitPassword();
			}
		});
		attach(passwordField);
		revealButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Eye);
		revealButton->setTip(_("Show password"));
		revealButton->setOnClick([weakSelf](MenuControl &) {
			auto self = weakSelf.lock();
			if (!self)
			{
				return;
			}
			self->revealed = !self->revealed;
			self->passwordField->setMasked(!self->revealed);
			self->revealButton->setIcon(self->revealed ? MenuIcon::EyeOff : MenuIcon::Eye);
			self->revealButton->setTip(self->revealed ? _("Hide password") : _("Show password"));
		});
		attach(revealButton);
	}
	else if (view.body != JoinDialogBody::Password && passwordField)
	{
		detach(passwordField);
		detach(revealButton);
		passwordField.reset();
		revealButton.reset();
	}
	if (resolveWidget && resolveWidget != view.resolveWidget)
	{
		detach(resolveWidget);
		resolveWidget.reset();
	}
	if (view.body == JoinDialogBody::Resolve && view.resolveWidget && !resolveWidget)
	{
		resolveWidget = view.resolveWidget;
		attach(resolveWidget);
	}

	for (auto &button : buttons)
	{
		detach(button);
	}
	buttons.clear();
	for (const auto &spec : view.buttons)
	{
		auto button = MenuButton::make(spec.label, spec.primary ? MenuButtonKind::Primary : MenuButtonKind::Secondary, spec.icon);
		const auto action = spec.action;
		button->setOnClick([action](MenuControl &) {
			if (action)
			{
				action();
			}
		});
		attach(button);
		buttons.push_back(button);
	}
	// The main action takes Enter (but not over a field being typed in). Its ring shows once a key moves the focus
	focusIndex = -1;
	focusShown = false;
	if (view.body != JoinDialogBody::Password && !buttons.empty())
	{
		focusIndex = static_cast<int>(buttons.size()) - 1;
	}
	layOut();
	if (passwordField && !passwordField->editing())
	{
		passwordField->activate();
	}
}

void JoinDialogPanel::setStep(JoinStep step)
{
	view.step = step;
}

int JoinDialogPanel::stepHeight() const
{
	const MenuSkin &skin = currentMenuSkin();
	return iV_GetTextLineSize(skin.font(MenuFont::BodyBold)) + scaled(7);
}

void JoinDialogPanel::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	skinGeneration = skin.generation();
	const bool compact = layout.compact();
	const int maxW = layout.area().width();
	const int w = std::max(0, std::min(maxW, compact ? 300 : scaled(480)));
	const int pad = m.panelPadX;
	const int innerW = std::max(0, w - 2 * pad);
	const int gap = compact ? m.gap / 2 : m.gap;

	int y = m.panelPadTop;
	const int titleH = title.lineSize(skin);
	titleRect = WzRect(pad, y, innerW, titleH);
	y += titleH + gap;

	const int cardPad = scaled(compact ? 6 : 8);
	const int thumbH = scaled(compact ? 28 : 34);
	const int cardH = 2 * cardPad + std::max(thumbH, cardName.lineSize(skin) + cardLine.lineSize(skin));
	cardRect = WzRect(pad, y, innerW, cardH);
	y += cardH + gap + gap / 2;

	eyebrowRect = WzRect();
	stepsRect = WzRect();
	errorRect = WzRect();
	switch (view.body)
	{
	case JoinDialogBody::Steps:
	{
		const int count = static_cast<int>(JOIN_STEP_COUNT - firstStep());
		stepsRect = WzRect(pad, y, innerW, count * stepHeight());
		y += stepsRect.height();
		break;
	}
	case JoinDialogBody::Message:
	{
		if (!eyebrow.empty())
		{
			eyebrowRect = WzRect(pad, y, innerW, eyebrow.lineSize(skin));
			y += eyebrowRect.height() + scaled(2);
		}
		if (headline->visible())
		{
			headline->setGeometry(pad, y, innerW, headline->height());
			headline->setGeometry(pad, y, innerW, headline->idealHeight());
			y += headline->height() + scaled(2);
		}
		if (detail->visible())
		{
			detail->setGeometry(pad, y, innerW, detail->height());
			detail->setGeometry(pad, y, innerW, detail->idealHeight());
			y += detail->height();
		}
		break;
	}
	case JoinDialogBody::Password:
	{
		detail->setGeometry(pad, y, innerW, detail->height());
		detail->setGeometry(pad, y, innerW, detail->idealHeight());
		y += detail->height() + gap;
		const int fieldH = std::max(m.fieldHeight + scaled(4), m.minTouchHeight);
		passwordField->setGeometry(pad, y, std::max(0, innerW - fieldH - m.gap), fieldH);
		revealButton->setGeometry(pad + innerW - fieldH, y, fieldH, fieldH);
		y += fieldH;
		if (view.passwordRejected)
		{
			y += gap;
			errorRect = WzRect(pad, y, innerW, errorText.lineSize(skin));
			y += errorRect.height();
		}
		break;
	}
	case JoinDialogBody::Resolve:
	{
		detail->setGeometry(pad, y, innerW, detail->height());
		detail->setGeometry(pad, y, innerW, detail->idealHeight());
		y += detail->height() + gap;
		if (resolveWidget)
		{
			const int rw = std::min(innerW, resolveWidget->idealWidth());
			const int rh = resolveWidget->idealHeight();
			resolveWidget->setGeometry(pad + (innerW - rw) / 2, y, rw, rh);
			y += rh;
		}
		break;
	}
	}

	const int buttonH = m.buttonHeight;
	y += compact ? m.gap : m.barGap + m.gap / 2;
	const int buttonsTop = y;
	y += buttonH + m.panelPadBottom;
	const int maxH = layout.area().height();
	const int h = std::min(maxH, y);
	const int shift = std::max(0, y - h);
	int x = w - pad;
	const int count = static_cast<int>(buttons.size());
	int wanted = (count - 1) * m.gap;
	for (auto &button : buttons)
	{
		wanted += std::max(button->idealWidth(), scaled(84));
	}
	// (equal shares only when they don't all fit)
	const int most = (count > 0 && wanted > innerW) ? (innerW - (count - 1) * m.gap) / count : innerW;
	for (int i = count - 1; i >= 0; --i)
	{
		auto &button = buttons[static_cast<size_t>(i)];
		const int bw = std::min(std::max(button->idealWidth(), scaled(84)), most);
		button->setGeometry(x - bw, buttonsTop - shift, bw, buttonH);
		x -= bw + m.gap;
	}
	setGeometry(layout.dialogX(w), layout.dialogY(h), w, h);
}

void JoinDialogPanel::moveFocus(int direction)
{
	if (buttons.empty())
	{
		return;
	}
	const int count = static_cast<int>(buttons.size());
	if (!focusShown && focusIndex >= 0 && focusIndex < count)
	{
		// (the first key shows where the focus is)
		focusShown = true;
		buttons[static_cast<size_t>(focusIndex)]->setFocused(true);
		return;
	}
	focusShown = true;
	if (focusIndex >= 0 && focusIndex < count)
	{
		buttons[static_cast<size_t>(focusIndex)]->setFocused(false);
	}
	focusIndex = focusIndex < 0 ? (direction > 0 ? 0 : count - 1) : (focusIndex + direction + count) % count;
	buttons[static_cast<size_t>(focusIndex)]->setFocused(true);
}

void JoinDialogPanel::submitPassword()
{
	if (!passwordField || !view.submitPassword)
	{
		return;
	}
	const auto submit = view.submitPassword;
	// (the field keeps the password if it's asked for again)
	submit(passwordField->getText());
}

void JoinDialogPanel::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	if (passwordField && passwordField->editing())
	{
		return;
	}
	if (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE))
	{
		inputLoseFocus();
		if (focusIndex >= 0 && focusIndex < static_cast<int>(buttons.size()))
		{
			buttons[static_cast<size_t>(focusIndex)]->activate();
		}
		else if (view.body == JoinDialogBody::Password && !buttons.empty())
		{
			buttons.back()->activate();
		}
	}
	else if (keyPressed(KEY_ESC))
	{
		// (the first button is Close or Cancel)
		inputLoseFocus();
		if (!buttons.empty())
		{
			buttons.front()->activate();
		}
	}
	else if (keyPressed(KEY_RIGHTARROW) || keyPressed(KEY_TAB))
	{
		moveFocus(1);
	}
	else if (keyPressed(KEY_LEFTARROW))
	{
		moveFocus(-1);
	}
}

void JoinDialogPanel::drawRing(int cx, int cy, int radius, PIELIGHT colour) const
{
	const float r = static_cast<float>(radius);
	const float width = std::max(1.5f, 2.f * currentMenuSkin().metrics().scale);
	pie_DrawRoundedBox(cx - r, cy - r, cx + r, cy + r, pal_RGBA(0, 0, 0, 0), r, colour, width);
}

void JoinDialogPanel::drawSpinner(int cx, int cy, int radius, PIELIGHT colour) const
{
	// A dot going round the ring, once a second (still with Reduce Motion), as the map browser's
	const float r = static_cast<float>(radius);
	const float dot = std::max(2.f, r / 2.5f);
	const float angle = menuReduceMotion() ? -1.5707963f : static_cast<float>(wzGetTicks() % 1000) / 1000.f * 6.2831853f;
	const float dx = cx + std::cos(angle) * (r - dot / 2.f);
	const float dy = cy + std::sin(angle) * (r - dot / 2.f);
	pie_DrawRoundedBox(dx - dot, dy - dot, dx + dot, dy + dot, colour, dot);
}

void JoinDialogPanel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	skin.drawDialogFrame(WzRect(x0, y0, width(), height()), MenuShapeKind::Card);

	// Title, with its icon
	int titleX = x0 + titleRect.x();
	if (view.titleIcon.has_value())
	{
		const int size = m.iconSize;
		skin.drawIcon(view.titleIcon.value(), WzRect(titleX, y0 + titleRect.y() + (titleRect.height() - size) / 2, size, size), view.titleWarning ? skin.toneColor(MenuTone::Gold) : c.accentText);
		titleX += size + m.gap;
	}
	title.drawLeft(skin, WzRect(titleX, y0 + titleRect.y(), x0 + titleRect.right() - titleX, titleRect.height()), c.text);

	// The game's card: a map's place, the name, and the host, map and players
	const WzRect card(x0 + cardRect.x(), y0 + cardRect.y(), cardRect.width(), cardRect.height());
	// (a faint lift off the dialog, or Classic's blue box)
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawCard(card, MenuState());
	}
	else
	{
		skin.drawCard(card, pal_RGBA(255, 255, 255, 8), c.divider);
	}
	const int cardPad = (card.height() - std::max(cardName.lineSize(skin) + cardLine.lineSize(skin), 0)) / 2;
	const int thumbH = card.height() - 2 * std::max(4, std::min(cardPad, scaled(8)));
	const WzRect thumb(card.x() + (card.height() - thumbH) / 2, card.y() + (card.height() - thumbH) / 2, thumbH, thumbH);
	// The map's whole picture (if the Multiplayer screen found it) in a square place, as in the game list
	skin.drawCard(thumb, c.wellSolid, c.panelBorder);
	if (hubDrawMapPreview(game.mapName, game.mapHash, thumb, HubPreviewFit::Fit))
	{
		skin.drawCard(thumb, pal_RGBA(0, 0, 0, 0), c.panelBorder);
	}
	else
	{
		const int mapIcon = m.smallIconSize;
		skin.drawIcon(MenuIcon::Map, WzRect(thumb.x() + (thumb.width() - mapIcon) / 2, thumb.y() + (thumb.height() - mapIcon) / 2, mapIcon, mapIcon), c.label);
	}
	const int textX = thumb.right() + m.gap + m.gap / 2;
	const int textW = std::max(0, card.right() - m.gap - textX);
	const int nameH = cardName.lineSize(skin);
	const int lineH = cardLine.lineSize(skin);
	const int textTop = card.y() + (card.height() - nameH - (cardLine.empty() ? 0 : lineH)) / 2;
	cardName.drawLeft(skin, WzRect(textX, textTop, textW, nameH), c.text);
	cardLine.drawLeft(skin, WzRect(textX, textTop + nameH, textW, lineH), c.label);

	if (eyebrowRect.width() > 0)
	{
		eyebrow.drawLeft(skin, WzRect(x0 + eyebrowRect.x(), y0 + eyebrowRect.y(), eyebrowRect.width(), eyebrowRect.height()), c.label);
	}

	if (view.body == JoinDialogBody::Steps)
	{
		const int stepH = stepHeight();
		const int iconSize = m.smallIconSize;
		const int ringRadius = iconSize * 3 / 8;
		size_t current = 0;
		for (size_t i = 0; i < JOIN_STEP_COUNT; ++i)
		{
			if (JOIN_STEPS[i] == view.step)
			{
				current = i;
			}
		}
		int y = y0 + stepsRect.y();
		for (size_t i = firstStep(); i < JOIN_STEP_COUNT; ++i, y += stepH)
		{
			const WzRect iconRect(x0 + stepsRect.x(), y + (stepH - iconSize) / 2, iconSize, iconSize);
			const int cx = iconRect.x() + iconSize / 2;
			const int cy = iconRect.y() + iconSize / 2;
			PIELIGHT colour = c.label;
			if (i < current)
			{
				skin.drawIcon(MenuIcon::Check, iconRect, c.good);
				colour = c.text2;
				stepTexts[i].setRole(MenuFont::Body);
			}
			else if (i == current)
			{
				drawRing(cx, cy, ringRadius, menuWithAlpha(c.accentText, 70));
				drawSpinner(cx, cy, ringRadius, c.accentText);
				colour = c.text;
				stepTexts[i].setRole(MenuFont::BodyBold);
			}
			else
			{
				drawRing(cx, cy, ringRadius, menuWithAlpha(c.label, 90));
				stepTexts[i].setRole(MenuFont::Body);
			}
			const int textLeft = iconRect.right() + m.gap;
			stepTexts[i].drawLeft(skin, WzRect(textLeft, y, x0 + stepsRect.right() - textLeft, stepH), colour);
		}
	}

	if (errorRect.width() > 0)
	{
		const int size = m.smallIconSize;
		const WzRect rect(x0 + errorRect.x(), y0 + errorRect.y(), errorRect.width(), errorRect.height());
		skin.drawIcon(MenuIcon::Warning, WzRect(rect.x(), rect.y() + (rect.height() - size) / 2, size, size), c.bad);
		const int errorX = rect.x() + size + m.gap / 2;
		errorText.drawLeft(skin, WzRect(errorX, rect.y(), rect.right() - errorX, rect.height()), c.bad);
	}
}

std::vector<JoinDialogPart> JoinDialogPanel::describe() const
{
	std::vector<JoinDialogPart> parts;
	const WzRect panel = screenGeometry();
	auto local = [&panel](const WzRect &rect) {
		return WzRect(panel.x() + rect.x(), panel.y() + rect.y(), rect.width(), rect.height());
	};
	parts.push_back({"dialog", panel, view.title.toUtf8(), 0});
	parts.push_back({"dialog:title", local(titleRect), view.title.toUtf8(), 0});
	parts.push_back({"dialog:card", local(cardRect), game.name.toUtf8(), 0});
	if (stepsRect.width() > 0)
	{
		parts.push_back({"dialog:steps", local(stepsRect), joinStepLabel(view.step).toUtf8(), 0});
	}
	if (headline->visible())
	{
		parts.push_back({"dialog:headline", headline->screenGeometry(), view.headline.toUtf8(), 0});
	}
	if (detail->visible())
	{
		parts.push_back({"dialog:detail", detail->screenGeometry(), view.detail.toUtf8(), 0});
	}
	if (passwordField)
	{
		parts.push_back({"dialog:field", passwordField->screenGeometry(), std::string(), 0});
		parts.push_back({"dialog:reveal", revealButton->screenGeometry(), std::string(), currentMenuSkin().metrics().minTouchHeight});
	}
	if (errorRect.width() > 0)
	{
		parts.push_back({"dialog:error", local(errorRect), std::string(), 0});
	}
	for (size_t i = 0; i < buttons.size() && i < view.buttons.size(); ++i)
	{
		parts.push_back({"dialog:button", buttons[i]->screenGeometry(), view.buttons[i].label.toUtf8(), currentMenuSkin().metrics().minTouchHeight});
	}
	return parts;
}

// MARK: - What each dialog says

static JoinDialogButton closeButton(const WzString &label, const std::function<void ()> &onClose)
{
	JoinDialogButton button;
	button.label = label;
	button.action = onClose;
	return button;
}

static JoinDialogView stepsView(const JoinDialogGame &game, JoinStep step, const std::function<void ()> &onCancel)
{
	JoinDialogView view;
	view.state = "connecting";
	view.title = WzString::fromUtf8(_("Connecting to game"));
	view.body = JoinDialogBody::Steps;
	view.step = step;
	view.viaLobby = game.viaLobby;
	view.buttons.push_back(closeButton(WzString::fromUtf8(_("Cancel")), onCancel));
	return view;
}

static JoinDialogView passwordView(bool rejected, const std::function<void (const WzString &)> &submit, const std::function<void ()> &onCancel)
{
	JoinDialogView view;
	view.state = rejected ? "password-wrong" : "password";
	view.title = WzString::fromUtf8(_("Password required"));
	view.titleIcon = MenuIcon::Lock;
	view.body = JoinDialogBody::Password;
	view.passwordRejected = rejected;
	view.submitPassword = submit;
	view.buttons.push_back(closeButton(WzString::fromUtf8(_("Cancel")), onCancel));
	JoinDialogButton join;
	join.label = WzString::fromUtf8(_("Join"));
	join.icon = MenuIcon::Check;
	join.primary = true;
	view.buttons.push_back(join);
	return view;
}

static JoinDialogView messageView(const std::string &state, const WzString &title, const WzString &eyebrow, const WzString &headline, const WzString &detail, const std::function<void ()> &onClose)
{
	JoinDialogView view;
	view.state = state;
	view.title = title;
	view.titleIcon = MenuIcon::Warning;
	view.titleWarning = true;
	view.eyebrow = eyebrow;
	view.headline = headline;
	view.detail = detail;
	view.buttons.push_back(closeButton(WzString::fromUtf8(_("Close")), onClose));
	return view;
}

static WzString quoted(const WzString &text)
{
	// TRANSLATORS: a message from a game's host, in quotes
	return WzString::fromUtf8(astringf(_("\"%s\""), text.toUtf8().c_str()));
}

static JoinDialogView versionView(const JoinDialogGame &game, const std::function<void ()> &onClose)
{
	WzString versions;
	if (!game.hostVersion.isEmpty() && game.hostVersion != WzString::fromUtf8(version_getVersionString()))
	{
		// TRANSLATORS: the host's game version and ours, ex. "Host: 4.6.3 · You: 4.6.2"
		versions = WzString::fromUtf8(astringf(_("Host: %s · You: %s"), game.hostVersion.toUtf8().c_str(), version_getVersionString()));
	}
	return messageView("version", WzString::fromUtf8(_("Unable to join game")), WzString::fromUtf8(_("Error")), WzString::fromUtf8(_("Your game version does not match the host")), versions, onClose);
}

static JoinDialogView failureView(const JoinDialogGame &game, const JoinFailure &failure, const std::function<void ()> &onClose, const JoinRetry &retry, bool asSpectator)
{
	const WzString unable = WzString::fromUtf8(_("Unable to join game"));
	const WzString error = WzString::fromUtf8(_("Error"));
	const WzString fromHost = WzString::fromUtf8(_("Message from host"));
	auto retryAs = [onClose, retry](bool spectator) {
		return later([onClose, retry, spectator]() {
			shutdownJoiningAttempt();
			if (retry)
			{
				retry(spectator);
			}
		});
	};
	switch (failure.kind)
	{
	case JoinFailureKind::GameFull:
	{
		const bool canSpectate = game.spectatorSeats && !asSpectator && retry;
		auto view = messageView("full", unable, error, WzString::fromUtf8(_("Game is full")),
			canSpectate ? WzString::fromUtf8(_("It filled up before you got in. Spectator seats are still open.")) : WzString::fromUtf8(_("It filled up before you got in.")), onClose);
		if (canSpectate)
		{
			JoinDialogButton spectate;
			spectate.label = WzString::fromUtf8(_("Join as spectator"));
			spectate.icon = MenuIcon::Eye;
			spectate.primary = true;
			spectate.action = retryAs(true);
			view.buttons.push_back(spectate);
		}
		return view;
	}
	case JoinFailureKind::WrongVersion:
	{
		auto view = versionView(game, onClose);
		if (game.hostVersion.isEmpty() && failure.message != view.headline)
		{
			view.detail = failure.message;
		}
		return view;
	}
	case JoinFailureKind::Timeout:
	{
		WzString failedAt = failure.failedAt.has_value() ? joinStepLabel(failure.failedAt.value()) : failure.failedAtDescription;
		WzString detailText;
		if (!failedAt.isEmpty())
		{
			// TRANSLATORS: the step of joining a game that took too long, ex. "Failed at: Attempting to connect"
			detailText = WzString::fromUtf8(astringf(_("Failed at: %s"), failedAt.toUtf8().c_str()));
		}
		auto view = messageView("timeout", unable, error, WzString::fromUtf8(_("Host did not respond before timeout")), detailText, onClose);
		if (retry)
		{
			JoinDialogButton again;
			again.label = WzString::fromUtf8(_("Try again"));
			again.icon = MenuIcon::Refresh;
			again.primary = true;
			again.action = retryAs(asSpectator);
			view.buttons.push_back(again);
		}
		return view;
	}
	case JoinFailureKind::Kicked:
		if (!failure.hostMessage.isEmpty())
		{
			return messageView("refused", unable, fromHost, quoted(failure.hostMessage), WzString::fromUtf8(_("The host has kicked you from this game.")), onClose);
		}
		return messageView("refused", unable, error, WzString::fromUtf8(_("The host has kicked you from this game.")), WzString(), onClose);
	case JoinFailureKind::HostMessage:
		return messageView("refused", unable, fromHost, quoted(failure.hostMessage), WzString(), onClose);
	case JoinFailureKind::LobbyMessage:
		return messageView("lobby", unable, WzString::fromUtf8(_("Lobby server")), WzString(), failure.message, onClose);
	case JoinFailureKind::WrongPassword:
		return messageView("password-failed", unable, error, WzString::fromUtf8(_("That password didn't work.")), WzString(), onClose);
	case JoinFailureKind::Other:
		break;
	}
	return messageView("failed", unable, error, WzString(), failure.message, onClose);
}

static JoinDialogView noticeView(const JoinDialogGame &game, JoinNoticeKind kind, const WzString &message, const std::function<void ()> &onClose)
{
	switch (kind)
	{
	case JoinNoticeKind::Kicked:
		if (message.isEmpty())
		{
			return messageView("kicked", WzString::fromUtf8(_("You were kicked")), WzString::fromUtf8(_("Status")), WzString::fromUtf8(_("The host removed you from the game.")), WzString(), onClose);
		}
		return messageView("kicked", WzString::fromUtf8(_("You were kicked")), WzString::fromUtf8(_("Message from host")), quoted(message), WzString::fromUtf8(_("The host removed you from the game.")), onClose);
	case JoinNoticeKind::HostQuit:
		return messageView("hostquit", WzString::fromUtf8(_("Connection lost")), WzString::fromUtf8(_("Status")), WzString::fromUtf8(_("The host has quit.")), WzString::fromUtf8(_("The game closed before it started.")), onClose);
	case JoinNoticeKind::WrongVersion:
		return versionView(game, onClose);
	}
	return messageView("notice", WzString(), WzString(), message, WzString(), onClose);
}

// MARK: - MenuJoinPresenter

MenuJoinPresenter::MenuJoinPresenter(const JoinDialogGame &game, bool asSpectator, const JoinRetry &retry)
	: game(game)
	, asSpectator(asSpectator)
	, retry(retry)
{ }

static const std::function<void ()> &closeJoinAttempt()
{
	static const std::function<void ()> close = later([]() { shutdownJoiningAttempt(); });
	return close;
}

void MenuJoinPresenter::attach(WIDGET &root)
{
	auto panel = JoinDialogPanel::make(game);
	root.attach(panel);
	panel->show(stepsView(game, game.viaLobby ? JoinStep::GatheringDetails : JoinStep::Connecting, closeJoinAttempt()));
	dialog = panel;
}

void MenuJoinPresenter::joinRedirected(const WzString &hostName)
{
	// The redirect may lead to a game with another map or settings, so the card keeps nothing of the first one
	JoinDialogGame redirected;
	redirected.name = hostName;
	redirected.line = WzString::fromUtf8(_("Redirected by the host"));
	redirected.viaLobby = false; // (a redirected attempt doesn't ask the lobby server)
	game = redirected;
}

PIELIGHT MenuJoinPresenter::backdropColor() const
{
	return currentMenuSkin().colors().scrim;
}

void MenuJoinPresenter::relayout()
{
	if (auto panel = dialog.lock())
	{
		panel->callCalcLayout();
	}
}

void MenuJoinPresenter::joinStepReached(JoinStep step, const WzString &)
{
	auto panel = dialog.lock();
	if (!panel)
	{
		return;
	}
	if (panel->currentView().body == JoinDialogBody::Steps)
	{
		panel->setStep(step);
		return;
	}
	panel->show(stepsView(game, step, closeJoinAttempt()));
}

void MenuJoinPresenter::joinNeedsPassword(bool rejected, const std::function<void (const WzString &password)> &submit)
{
	if (auto panel = dialog.lock())
	{
		panel->show(passwordView(rejected, submit, closeJoinAttempt()));
	}
}

void MenuJoinPresenter::joinNeedsLobbyErrorResolve(const std::shared_ptr<WIDGET> &resolveWidget)
{
	auto panel = dialog.lock();
	if (!panel)
	{
		return;
	}
	JoinDialogView view = stepsView(game, JoinStep::GatheringDetails, closeJoinAttempt());
	view.state = "verify";
	view.body = JoinDialogBody::Resolve;
	view.resolveWidget = resolveWidget;
	panel->show(view);
}

void MenuJoinPresenter::joinFailed(const JoinFailure &failure)
{
	if (auto panel = dialog.lock())
	{
		panel->show(failureView(game, failure, closeJoinAttempt(), retry, asSpectator));
	}
}

// MARK: - Notices

static std::shared_ptr<W_SCREEN> showPanelScreen(const JoinDialogGame &game, const std::function<JoinDialogView (const std::function<void ()> &onClose)> &makeView)
{
	auto screen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	// (the dialog handles its own keys)
	scrim->swallowsInput = false;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	screen->psForm->attach(scrim);
	std::weak_ptr<W_SCREEN> weakScreen = screen;
	const auto onClose = later([weakScreen]() {
		if (auto strongScreen = weakScreen.lock())
		{
			widgRemoveOverlayScreen(strongScreen);
		}
	});
	scrim->onCancelPressed = [onClose]() {
		inputLoseFocus();
		onClose();
	};
	auto panel = JoinDialogPanel::make(game);
	scrim->attach(panel);
	panel->show(makeView(onClose));
	widgRegisterOverlayScreen(screen, 1000);
	return screen;
}

std::shared_ptr<W_SCREEN> showJoinNotice(const JoinDialogGame &game, JoinNoticeKind kind, const WzString &message)
{
	return showPanelScreen(game, [&game, kind, &message](const std::function<void ()> &onClose) {
		return noticeView(game, kind, message, onClose);
	});
}

std::vector<JoinDialogPart> describeJoinDialog()
{
	auto panel = openPanel.lock();
	if (!panel || !panel->parent())
	{
		return {};
	}
	return panel->describe();
}

static std::weak_ptr<W_SCREEN> testScreen;

bool showJoinDialogForTest(const JoinDialogGame &game, const std::string &state)
{
	if (auto screen = testScreen.lock())
	{
		widgRemoveOverlayScreen(screen);
		testScreen.reset();
	}
	if (state.empty())
	{
		return true;
	}
	std::function<JoinDialogView (const std::function<void ()> &)> makeView;
	JoinFailure failure;
	if (state == "connecting")
	{
		makeView = [&game](const std::function<void ()> &onClose) { return stepsView(game, JoinStep::Handshake, onClose); };
	}
	else if (state == "password" || state == "password-wrong")
	{
		const bool rejected = state == "password-wrong";
		makeView = [rejected](const std::function<void ()> &onClose) { return passwordView(rejected, nullptr, onClose); };
	}
	else if (state == "kicked" || state == "hostquit")
	{
		const JoinNoticeKind kind = state == "kicked" ? JoinNoticeKind::Kicked : JoinNoticeKind::HostQuit;
		makeView = [&game, kind](const std::function<void ()> &onClose) {
			return noticeView(game, kind, WzString::fromUtf8("Lobby is for 1800+ only, sorry"), onClose);
		};
	}
	else
	{
		if (state == "full")
		{
			failure.kind = JoinFailureKind::GameFull;
		}
		else if (state == "version")
		{
			failure.kind = JoinFailureKind::WrongVersion;
		}
		else if (state == "timeout")
		{
			failure.kind = JoinFailureKind::Timeout;
			failure.failedAt = JoinStep::Handshake;
		}
		else if (state == "refused")
		{
			failure.kind = JoinFailureKind::HostMessage;
			failure.hostMessage = WzString::fromUtf8("Ranked players only tonight");
		}
		else
		{
			return false;
		}
		const JoinRetry retry = [](bool) {};
		makeView = [&game, &failure, retry](const std::function<void ()> &onClose) { return failureView(game, failure, onClose, retry, false); };
	}
	testScreen = showPanelScreen(game, makeView);
	return true;
}
