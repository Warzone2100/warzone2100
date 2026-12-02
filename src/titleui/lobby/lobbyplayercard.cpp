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

#include "lobbyplayercard.h"
#include "lobbymenus.h"
#include "lobbywidgets.h"

#include "lib/framework/wzapp.h"

#include "src/identitymarks.h"
#include "src/knownplayers.h"
#include "src/multistat.h"
#include "src/titleui/menu/menulayout.h"
#include "src/titleui/profile/knownplayersdialog.h"
#include "src/titleui/profile/profilewidgets.h"

#include <algorithm>
#include <chrono>

static int scaled(int value)
{
	return profileScaled(currentMenuSkin(), value);
}

static WzString text(const std::string &utf8)
{
	return WzString::fromUtf8(utf8);
}

static WzRect localRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}
// MARK: - The header

/// Where the player ID is drawn: the whole ID as its tip, when it's cut to fit
class PlayerCardIdTip : public WIDGET
{
public:
	std::string getTip() override { return tip; }
	std::string tip;
};

/// The mark beside the name and its badge (or your alias for them, then their name), the fingerprint, and the player
/// ID (with a check when this client verified it) and its copy button
class PlayerCardHeader : public WIDGET
{
public:
	explicit PlayerCardHeader(const LobbySlotView &row)
		: markId(row.markId), verified(row.you || !row.markId.empty()), id(row.markId.empty() ? std::string() : identityIdText(row.markId))
		, aliased(!row.alias.isEmpty())
	{
		name.setText(aliased ? row.alias : row.name);
		if (aliased)
		{
			// TRANSLATORS: under your alias for a player, on their card, before the name they chose
			playsAs.setText(text(_("Plays as")));
			playsAsName.setText(row.name);
		}
		if (row.host)
		{
			badge.setText(text(row.spectator ? _("Spectator host") : _("Host")));
		}
		else if (row.admin)
		{
			badge.setText(text(_("Admin")));
			tone = MenuTone::Gold;
		}
		// TRANSLATORS: before a player's fingerprint ("JVLW BBYM DJXQ") on their card
		fingerprintLabel.setText(text(_("Fingerprint:")));
		// TRANSLATORS: before a player's ID on their card
		idLabel.setText(text(_("ID:")));
		idValue.setText(text(id));
		if (markId.empty())
		{
			notVerified.setText(text(_("Identity not verified by your game yet")));
		}
	}

	void initialize()
	{
		if (id.empty())
		{
			return;
		}
		idTip = std::make_shared<PlayerCardIdTip>();
		attach(idTip);
		copy = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Copy);
		copy->setTip(_("Copy player ID"));
		const std::string copied = id;
		copy->setOnClick([copied](MenuControl &button) {
			wzSetClipboardText(copied.c_str());
			static_cast<MenuButton &>(button).setIcon(MenuIcon::Check);
		});
		attach(copy);
	}

	/// Wide enough for the whole ID
	int32_t idealWidth() override
	{
		if (id.empty())
		{
			return 0;
		}
		MenuSkin &skin = currentMenuSkin();
		return idValueX() + idValue.naturalWidth(skin) + skin.metrics().gap / 2 + copySize();
	}

	int32_t idealHeight() override
	{
		// The copy button is taller than the ID line, so leave room for it above and below the text
		return std::max(markSize(), textHeight() + 2 * std::max(0, (copySize() - idLineHeight()) / 2));
	}

	void geometryChanged() override
	{
		if (!copy)
		{
			return;
		}
		MenuSkin &skin = currentMenuSkin();
		const int s = copySize();
		const int idTop = idLineTop();
		copy->setGeometry(width() - s, idTop + (idLineHeight() - s) / 2, s, s);
		const int valueX = idValueX();
		const int valueW = std::max(0, copy->x() - skin.metrics().gap / 2 - valueX);
		idTip->setGeometry(valueX, idTop, valueW, idLineHeight());
		idTip->tip = idValue.naturalWidth(skin) > valueW ? id : std::string();
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const int size = markSize();
		drawIdentityMark(markId.empty() ? nullptr : &markId, rect.x(), rect.y() + (rect.height() - size) / 2, size, false);
		if (fingerprint.empty() && !markId.empty())
		{
			if (auto value = identityMarkFingerprint(markId, false))
			{
				fingerprint.setText(text(value.value()));
			}
		}
		const int x = rect.x() + textLeft();
		const int w = std::max(0, rect.right() - x);
		const int nameH = name.lineSize(skin);
		int y = rect.y() + textTop();
		// Your alias, after its tag
		int nameX = x;
		if (aliased)
		{
			const int iconSize = m.smallIconSize;
			skin.drawIcon(MenuIcon::Tag, WzRect(nameX, y + (nameH - iconSize) / 2, iconSize, iconSize), c.gold);
			nameX += iconSize + m.gap / 3;
		}
		const int nameW = std::min(name.naturalWidth(skin), std::max(0, rect.right() - nameX));
		name.drawLeft(skin, WzRect(nameX, y, nameW, nameH), c.text);
		if (!badge.empty())
		{
			const WzSize badgeSize = MenuBadge::sizeFor(badge, skin);
			if (nameX + nameW + m.gap / 2 + badgeSize.width() <= rect.right())
			{
				MenuBadge::draw(badge, tone, WzRect(nameX + nameW + m.gap / 2, y + (nameH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
			}
		}
		y += nameH + lineGap();
		if (aliased)
		{
			const int playsAsH = playsAs.lineSize(skin);
			const int labelW = std::min(playsAs.naturalWidth(skin), w);
			playsAs.drawLeft(skin, WzRect(x, y, labelW, playsAsH), c.text2);
			const int playsAsX = x + labelW + scaled(4);
			playsAsName.drawLeft(skin, WzRect(playsAsX, y, std::max(0, rect.right() - playsAsX), playsAsH), c.text);
			y += playsAsH + lineGap();
		}
		if (markId.empty())
		{
			notVerified.drawLeft(skin, WzRect(x, y, w, notVerified.lineSize(skin)), c.label);
			return;
		}
		const int lineH = fingerprintLabel.lineSize(skin);
		const int labelW = fingerprintLabel.naturalWidth(skin);
		fingerprintLabel.drawLeft(skin, WzRect(x, y, labelW, lineH), c.label);
		fingerprint.drawLeft(skin, WzRect(x + labelW + scaled(5), y, std::max(0, w - labelW - scaled(5)), lineH), c.text2);
		y = rect.y() + idLineTop();
		const int idH = idLineHeight();
		idLabel.drawLeft(skin, WzRect(x, y, idLabel.naturalWidth(skin), idH), c.label);
		if (verified)
		{
			const int icon = m.smallIconSize * 3 / 4;
			skin.drawIcon(MenuIcon::Check, WzRect(x + idLabel.naturalWidth(skin) + scaled(4), y + (idH - icon) / 2, icon, icon), c.good);
		}
		const int valueX = rect.x() + idValueX();
		const int right = copy ? rect.x() + copy->x() - m.gap / 2 : rect.right();
		idValue.drawLeft(skin, WzRect(valueX, y, std::max(0, right - valueX), idH), c.text2);
	}

private:
	int markSize() const { return scaled(56); }
	int lineGap() const { return scaled(3); }
	int copySize() const { return copy ? currentMenuSkin().metrics().minTouchHeight : 0; }
	int textLeft() const { return markSize() + scaled(12); }
	int idLineHeight() { return idValue.lineSize(currentMenuSkin()); }
	/// The name (and with an alias, their name), then the fingerprint and the ID (or the note that the identity isn't
	/// verified)
	int textHeight()
	{
		MenuSkin &skin = currentMenuSkin();
		const int nameH = name.lineSize(skin) + lineGap() + (aliased ? playsAs.lineSize(skin) + lineGap() : 0);
		if (markId.empty())
		{
			return nameH + notVerified.lineSize(skin);
		}
		return nameH + fingerprintLabel.lineSize(skin) + lineGap() + idLineHeight();
	}
	int textTop() { return std::max(0, (height() - textHeight()) / 2); }
	int idLineTop() { return textTop() + textHeight() - idLineHeight(); }
	int idValueX()
	{
		MenuSkin &skin = currentMenuSkin();
		const int icon = verified ? skin.metrics().smallIconSize * 3 / 4 + scaled(4) : 0;
		return textLeft() + idLabel.naturalWidth(skin) + icon + scaled(5);
	}

	IdentityId markId;
	bool verified = false;
	std::string id;
	bool aliased = false;
	MenuText name{MenuFont::RowValue};
	MenuText playsAs{MenuFont::Small};
	MenuText playsAsName{MenuFont::SmallBold};
	MenuText badge{MenuFont::Badge};
	MenuTone tone = MenuTone::Accent;
	MenuText notVerified{MenuFont::Small};
	MenuText fingerprintLabel{MenuFont::Small};
	MenuText fingerprint{MenuFont::Mono};
	MenuText idLabel{MenuFont::Small};
	MenuText idValue{MenuFont::Mono};
	std::shared_ptr<PlayerCardIdTip> idTip;
	std::shared_ptr<MenuButton> copy;
};

/// Room between the card's parts, as the sections have above their labels
class PlayerCardGap : public WIDGET
{
public:
	explicit PlayerCardGap(int regular) : regularHeight(regular)
	{
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override { return scaled(regularHeight); }
	void display(int, int) override {}

private:
	int regularHeight = 12;
};

/// A link-like action: an icon and a label in the accent's text color, no frame (ex. "Edit")
class PlayerCardLink : public MenuControl
{
public:
	static std::shared_ptr<PlayerCardLink> make(const WzString &labelText, nonstd::optional<MenuIcon> linkIcon)
	{
		auto link = std::make_shared<PlayerCardLink>();
		link->label.setText(labelText);
		link->icon = linkIcon;
		return link;
	}
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		return (icon.has_value() ? iconSize() + scaled(5) : 0) + label.naturalWidth(skin) + 2 * scaled(4);
	}
	int32_t idealHeight() override
	{
		return label.lineSize(currentMenuSkin()) + scaled(6);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const MenuState state = menuState();
		const PIELIGHT colour = (state.hover || state.pressed) ? c.text : c.accentText;
		int x = rect.x() + scaled(4);
		if (icon.has_value())
		{
			const int size = iconSize();
			skin.drawIcon(icon.value(), WzRect(x, rect.y() + (rect.height() - size) / 2, size, size), colour);
			x += size + scaled(5);
		}
		label.drawLeft(skin, WzRect(x, rect.y(), std::max(0, rect.right() - x), rect.height()), colour);
		drawFocus(rect);
	}

private:
	int iconSize() const { return currentMenuSkin().metrics().smallIconSize * 3 / 4; }
	MenuText label{MenuFont::SmallBold};
	nonstd::optional<MenuIcon> icon;
};

/// A section's start: a divider with room above and below it, then its label (and a check, and an action at the
/// right). Without a divider, only the label, a little below what's above it (ex. the note's label under the alias)
class PlayerCardSection : public WIDGET
{
public:
	explicit PlayerCardSection(const WzString &labelText, bool checked = false, bool withDivider = true) : check(checked), divider(withDivider)
	{
		label.setText(labelText);
	}
	/// An action at the right, in line with the label (ex. Edit)
	void setAction(const std::shared_ptr<WIDGET> &widget)
	{
		action = widget;
		attach(action);
	}
	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return labelTop() + (label.empty() ? 0 : label.lineSize(skin) + scaled(6));
	}
	void geometryChanged() override
	{
		if (!action)
		{
			return;
		}
		const int lineH = label.lineSize(currentMenuSkin());
		const int h = action->idealHeight();
		const int w = action->idealWidth();
		action->setGeometry(std::max(0, width() - w + scaled(4)), std::max(0, labelTop() + (lineH - h) / 2), w, h);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		if (divider)
		{
			skin.drawDivider(rect.x(), rect.right(), rect.y() + scaled(12));
		}
		if (label.empty())
		{
			return;
		}
		const int lineH = label.lineSize(skin);
		const int top = rect.y() + labelTop();
		const int right = action ? rect.x() + action->x() : rect.right();
		const int labelW = std::min(label.naturalWidth(skin), std::max(0, right - rect.x()));
		label.drawLeft(skin, WzRect(rect.x(), top, labelW, lineH), skin.colors().label);
		if (check)
		{
			const int icon = skin.metrics().smallIconSize * 3 / 4;
			skin.drawIcon(MenuIcon::Check, WzRect(rect.x() + labelW + scaled(5), top + (lineH - icon) / 2, icon, icon), skin.colors().good);
		}
	}

private:
	/// Below the divider and its room, or a little below what's above
	int labelTop() const { return divider ? scaled(12) + 1 + scaled(10) : scaled(10); }

	bool check = false;
	bool divider = true;
	MenuText label{MenuFont::Eyebrow};
	std::shared_ptr<WIDGET> action;
};

/// Wrapped text in a color of the skin's (ex. "Only you see these...", "Noted 30 Nov 2026"), some room above it
class PlayerCardText : public WIDGET
{
public:
	enum class Tone { Text, Secondary, Label };
	PlayerCardText(const WzString &value, MenuFont textRole, Tone textTone, int roomAbove) : role(textRole), tone(textTone), above(roomAbove)
	{
		content = value;
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override
	{
		layOut(width());
		return scaled(above) + static_cast<int>(lineTexts.size()) * lineHeight();
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		layOut(rect.width());
		const PIELIGHT colour = tone == Tone::Text ? c.text : tone == Tone::Secondary ? c.text2 : c.label;
		int y = rect.y() + scaled(above);
		for (auto &line : lineTexts)
		{
			line->drawLeft(skin, WzRect(rect.x(), y, rect.width(), lineHeight()), colour);
			y += lineHeight();
		}
	}

private:
	int lineHeight() const { return iV_GetTextLineSize(currentMenuSkin().font(role)) + scaled(2); }
	void layOut(int w)
	{
		MenuSkin &skin = currentMenuSkin();
		if (w <= 0 || (w == laidOutWidth && skin.generation() == laidOutGeneration))
		{
			return;
		}
		laidOutWidth = w;
		laidOutGeneration = skin.generation();
		lineTexts.clear();
		const iV_fonts font = skin.font(role);
		for (const auto &paragraph : content.split(WzString::fromUtf8("\n")))
		{
			WzString line;
			for (const auto &word : paragraph.split(WzString::fromUtf8(" ")))
			{
				const WzString candidate = line.isEmpty() ? word : line + " " + word;
				if (!line.isEmpty() && iV_GetTextWidth(candidate, font) > static_cast<unsigned>(w))
				{
					lineTexts.push_back(makeLine(line));
					line = word;
				}
				else
				{
					line = candidate;
				}
			}
			lineTexts.push_back(makeLine(line));
		}
	}
	std::unique_ptr<MenuText> makeLine(const WzString &value)
	{
		auto line = std::make_unique<MenuText>(role);
		line->setText(value);
		return line;
	}

	WzString content;
	MenuFont role = MenuFont::Small;
	Tone tone = Tone::Label;
	int above = 0;
	std::vector<std::unique_ptr<MenuText>> lineTexts;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

/// Your note, in a sunken box
class PlayerCardNoteBox : public WIDGET
{
public:
	explicit PlayerCardNoteBox(const WzString &note)
	{
		text = std::make_shared<PlayerCardText>(note, MenuFont::Body, PlayerCardText::Tone::Text, 0);
		setTransparentToMouse(true);
	}
	void initialize()
	{
		attach(text);
	}
	int32_t idealHeight() override
	{
		text->setGeometry(padX(), padY(), std::max(0, width() - 2 * padX()), text->height());
		return text->idealHeight() + 2 * padY();
	}
	void geometryChanged() override
	{
		const int w = std::max(0, width() - 2 * padX());
		text->setGeometry(padX(), padY(), w, text->height());
		text->setGeometry(padX(), padY(), w, text->idealHeight());
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		skin.drawCard(localRect(*this, xOffset, yOffset), skin.colors().well, skin.colors().divider);
	}

private:
	int padX() const { return scaled(10); }
	int padY() const { return scaled(8); }
	std::shared_ptr<PlayerCardText> text;
};

/// A small button: its label in the small bold font (ex. the editor's Cancel and Save)
class PlayerCardSmallButton : public MenuControl
{
public:
	static std::shared_ptr<PlayerCardSmallButton> make(const WzString &labelText, MenuButtonKind buttonKind)
	{
		auto button = std::make_shared<PlayerCardSmallButton>();
		button->label.setText(labelText);
		button->kind = buttonKind;
		return button;
	}
	int32_t idealWidth() override { return label.naturalWidth(currentMenuSkin()) + 2 * scaled(12); }
	int32_t idealHeight() override { return label.lineSize(currentMenuSkin()) + 2 * scaled(6); }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Button; }
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const MenuState state = menuState();
		skin.drawButton(rect, kind, state);
		label.drawCentered(skin, rect, kind == MenuButtonKind::Primary ? skin.colors().accentText : skin.colors().text);
		drawFocus(rect);
	}

private:
	MenuText label{MenuFont::SmallBold};
	MenuButtonKind kind = MenuButtonKind::Secondary;
};

/// "＋ Add an alias": a dashed outline and its label in the accent's text color
class PlayerCardAddChip : public MenuControl
{
public:
	static std::shared_ptr<PlayerCardAddChip> make(const WzString &labelText)
	{
		auto chip = std::make_shared<PlayerCardAddChip>();
		chip->label.setText(labelText);
		return chip;
	}
	int32_t idealWidth() override { return 2 * scaled(10) + iconSize() + scaled(6) + label.naturalWidth(currentMenuSkin()); }
	int32_t idealHeight() override { return label.lineSize(currentMenuSkin()) + 2 * scaled(6); }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Button; }
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const MenuState state = menuState();
		// A dashed outline (with slightly rounded corners in Modern), and a fill under the pointer
		const bool lit = state.hover || state.pressed;
		UiBoxStyle boxStyle;
		boxStyle.shape = UiBoxShape::Rounded;
		boxStyle.corners = glm::vec4(static_cast<float>(skin.id() == MenuSkinId::Modern ? scaled(5) : 0));
		boxStyle.fill = lit ? c.hover : menuWithAlpha(c.hover, 0);
		boxStyle.border = lit ? c.accentText : menuWithAlpha(c.text2, 120);
		boxStyle.borderWidth = 1.f;
		boxStyle.dashLength = static_cast<float>(scaled(4));
		boxStyle.dashGap = static_cast<float>(scaled(3));
		pie_DrawRoundedBox(static_cast<float>(rect.x()), static_cast<float>(rect.y()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), boxStyle);
		int x = rect.x() + scaled(10);
		const int size = iconSize();
		skin.drawIcon(MenuIcon::Plus, WzRect(x, rect.y() + (rect.height() - size) / 2, size, size), c.accentText);
		x += size + scaled(6);
		label.drawLeft(skin, WzRect(x, rect.y(), std::max(0, rect.right() - x), rect.height()), c.accentText);
		drawFocus(rect);
	}

private:
	int iconSize() const { return currentMenuSkin().metrics().smallIconSize * 3 / 4; }
	MenuText label{MenuFont::SmallBold};
};

/// Controls in a line, at the left (or the right), some room above them
class PlayerCardButtons : public WIDGET
{
public:
	explicit PlayerCardButtons(bool alignRight = false, int roomAbove = 0) : right(alignRight), above(roomAbove) {}
	void add(const std::shared_ptr<WIDGET> &button)
	{
		buttons.push_back(button);
		attach(button);
	}
	int32_t idealHeight() override
	{
		int h = 0;
		for (auto &button : buttons)
		{
			h = std::max(h, button->idealHeight());
		}
		return scaled(above) + h;
	}
	void geometryChanged() override
	{
		const int gap = scaled(8);
		int total = 0;
		for (auto &button : buttons)
		{
			total += button->idealWidth() + (total > 0 ? gap : 0);
		}
		int x = right ? std::max(0, width() - total) : 0;
		for (auto &button : buttons)
		{
			const int w = std::min(button->idealWidth(), std::max(0, width() - x));
			button->setGeometry(x, scaled(above), w, std::max(0, height() - scaled(above)));
			x += w + gap;
		}
	}
	void display(int, int) override {}

private:
	bool right = false;
	int above = 0;
	std::vector<std::shared_ptr<WIDGET>> buttons;
};

/// A count of a field's characters at the right (ex. "73 / 280"), and a note at the left (ex. "Noted 30 Nov 2026")
class PlayerCardCount : public WIDGET
{
public:
	PlayerCardCount(const std::shared_ptr<LobbyTextArea> &countedField, int countLimit, const WzString &leftText = WzString())
		: field(countedField), limit(countLimit)
	{
		left.setText(leftText);
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override
	{
		return count.lineSize(currentMenuSkin()) + scaled(3);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		auto counted = field.lock();
		if (!counted)
		{
			return;
		}
		const int length = static_cast<int>(counted->getText().length());
		if (length != shownLength)
		{
			shownLength = length;
			count.setText(text(astringf("%d / %d", length, limit)));
		}
		const int w = count.naturalWidth(skin);
		const WzRect line(rect.x(), rect.y() + scaled(3), rect.width(), std::max(0, rect.height() - scaled(3)));
		count.drawLeft(skin, WzRect(line.right() - w, line.y(), w, line.height()), length >= limit ? skin.colors().gold : skin.colors().label);
		left.drawLeft(skin, WzRect(line.x(), line.y(), std::max(0, line.width() - w - scaled(10)), line.height()), skin.colors().label);
	}

private:
	std::weak_ptr<LobbyTextArea> field;
	int limit = 0;
	int shownLength = -1;
	MenuText count{MenuFont::Small};
	MenuText left{MenuFont::Small};
};

// MARK: - A changed mark

/// A warning that this computer first saw the player's old ID carried on by another ID, with that ID's mark
class PlayerCardLinkNote : public WIDGET
{
public:
	explicit PlayerCardLinkNote(const IdentityId &firstId) : markId(firstId)
	{
		label.setText(text(_("Their old ID was first seen with another mark:")));
		setTransparentToMouse(true);
	}

	int32_t idealHeight() override
	{
		return scaled(36);
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		skin.drawCard(rect, menuWithAlpha(c.gold, 28), menuWithAlpha(c.gold, 90));
		const int icon = m.smallIconSize * 7 / 8;
		int x = rect.x() + m.rowPadX;
		skin.drawIcon(MenuIcon::Warning, WzRect(x, rect.y() + (rect.height() - icon) / 2, icon, icon), c.gold);
		x += icon + m.gap;
		const int labelW = std::min(label.naturalWidth(skin), std::max(0, rect.right() - x - scaled(30)));
		label.drawLeft(skin, WzRect(x, rect.y(), labelW, rect.height()), c.text2);
		const int mark = scaled(22);
		drawIdentityMark(&markId, x + labelW + scaled(8), rect.y() + (rect.height() - mark) / 2, mark, false);
	}

private:
	IdentityId markId;
	MenuText label{MenuFont::Small};
};

// MARK: - What this computer saw

/// Labeled rows: a label, a bold value and a note after it
class PlayerCardFacts : public WIDGET
{
public:
	void addRow(const std::string &label, const std::string &value, const std::string &note)
	{
		rows.emplace_back();
		rows.back().label.setText(text(label));
		rows.back().value.setText(text(value));
		rows.back().note.setText(text(note));
	}
	bool empty() const { return rows.empty(); }

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return static_cast<int>(rows.size()) * (rows.empty() ? 0 : rows.front().value.lineSize(skin) + scaled(2));
	}

	void display(int xOffset, int yOffset) override
	{
		if (rows.empty())
		{
			return;
		}
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		int labelW = 0;
		int valueW = 0;
		for (auto &row : rows)
		{
			labelW = std::max(labelW, row.label.naturalWidth(skin));
			valueW = std::max(valueW, row.value.naturalWidth(skin));
		}
		labelW = std::min(labelW, rect.width() / 3);
		const int h = rows.front().value.lineSize(skin) + scaled(2);
		int y = rect.y();
		for (auto &row : rows)
		{
			row.label.drawLeft(skin, WzRect(rect.x(), y, labelW, h), c.text2);
			const int valueX = rect.x() + labelW + scaled(10);
			const int w = std::min(row.value.naturalWidth(skin), std::max(0, rect.right() - valueX));
			row.value.drawLeft(skin, WzRect(valueX, y, w, h), c.text);
			const int noteX = valueX + w + m.gap * 2 / 3;
			row.note.drawLeft(skin, WzRect(noteX, y, std::max(0, rect.right() - noteX), h), c.text2);
			y += h;
		}
	}

private:
	struct Row
	{
		MenuText label{MenuFont::Small};
		MenuText value{MenuFont::SmallBold};
		MenuText note{MenuFont::Small};
	};
	std::vector<Row> rows;
};

static std::string gamesText(uint32_t games)
{
	// TRANSLATORS: a number of games, on the player card
	return astringf(npgettext("player card", "%u game", "%u games", games), games);
}

/// "you won 2, lost 1": from your side, so in games against them their losses are your wins
static std::string recordText(uint32_t won, uint32_t lost)
{
	if (won + lost == 0)
	{
		return std::string();
	}
	// TRANSLATORS: your results in games with or against a player, on their card
	return astringf(_("you won %u, lost %u"), won, lost);
}

/// A note in a well, ex. for a player your game hasn't seen before
class PlayerCardEmpty : public WIDGET
{
public:
	explicit PlayerCardEmpty(const WzString &message)
	{
		note.setText(message);
		setTransparentToMouse(true);
	}
	int32_t idealHeight() override
	{
		return note.lineSize(currentMenuSkin()) + scaled(18);
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		skin.drawCard(rect, skin.colors().well, skin.colors().well);
		note.drawCentered(skin, WzRect(rect.x() + scaled(6), rect.y(), std::max(0, rect.width() - scaled(12)), rect.height()), skin.colors().text2);
	}

private:
	MenuText note{MenuFont::Small};
};

// MARK: - What they report

static const char *tierName(uint8_t tier)
{
	switch (tier)
	{
	case 1: return _("Gold");
	case 2: return _("Silver");
	case 3: return _("Bronze");
	default: break;
	}
	return _("None yet");
}

/// Their games, wins and losses on one line (not kills), then the ranks they earned as chips
class PlayerCardReported : public WIDGET
{
public:
	explicit PlayerCardReported(const PLAYERSTATS &stats)
	{
		// TRANSLATORS: numbers a player's game reports, on their card
		const std::string wins = astringf(npgettext("player card", "%u win", "%u wins", stats.wins), stats.wins);
		const std::string losses = astringf(npgettext("player card", "%u loss", "%u losses", stats.losses), stats.losses);
		line.setText(text(gamesText(stats.played) + " · " + wins + " · " + losses));
		const PlayerStatsRank rank = getPlayerStatsRank(stats);
		const char *const names[] = {N_("Kills"), N_("Games"), N_("Wins")};
		// (only the ranks earned)
		for (size_t i = 0; i < 3; ++i)
		{
			if (rank.stars[i] != 0)
			{
				addChip(gettext(names[i]), rank.stars[i], false);
			}
		}
		if (rank.medal != 0)
		{
			addChip(_("Medal"), rank.medal, true);
		}
		setTransparentToMouse(true);
	}

	int32_t idealHeight() override
	{
		MenuSkin &skin = currentMenuSkin();
		return line.lineSize(skin) + (chips.empty() ? 0 : scaled(4) + chipRows() * (chipHeight() + scaled(4)) - scaled(4));
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = localRect(*this, xOffset, yOffset);
		const int lineH = line.lineSize(skin);
		line.drawLeft(skin, WzRect(rect.x(), rect.y(), rect.width(), lineH), c.text2);
		const int h = chipHeight();
		const int icon = std::max(8, skin.metrics().smallIconSize * 3 / 4);
		int x = rect.x();
		int y = rect.y() + lineH + scaled(4);
		for (auto &chip : chips)
		{
			const int w = chipWidth(chip);
			if (x > rect.x() && x + w > rect.right())
			{
				x = rect.x();
				y += h + scaled(4);
			}
			const WzRect chipRect(x, y, w, h);
			skin.drawCard(chipRect, menuWithAlpha(c.well, 120), c.divider);
			int cx = x + scaled(7);
			const WzRect iconRect(cx, y + (h - icon) / 2, icon, icon);
			if (chip.medal)
			{
				profileDrawRankMedal(skin, iconRect, chip.tier);
			}
			else
			{
				profileDrawRankStar(skin, iconRect, chip.tier);
			}
			cx += icon + scaled(4);
			const int nameW = chip.name.naturalWidth(skin);
			chip.name.drawLeft(skin, WzRect(cx, y, nameW, h), c.text2);
			cx += nameW + scaled(4);
			chip.tierText.drawLeft(skin, WzRect(cx, y, chip.tierText.naturalWidth(skin), h), c.text);
			x += w + scaled(4);
		}
	}

private:
	struct Chip
	{
		uint8_t tier = 0;
		bool medal = false;
		MenuText name{MenuFont::Small};
		MenuText tierText{MenuFont::SmallBold};
	};

	void addChip(const char *name, uint8_t tier, bool medal)
	{
		chips.emplace_back();
		chips.back().tier = tier;
		chips.back().medal = medal;
		chips.back().name.setText(text(name));
		chips.back().tierText.setText(text(tierName(tier)));
	}

	int chipHeight()
	{
		return chips.empty() ? 0 : chips.front().name.lineSize(currentMenuSkin()) + scaled(6);
	}

	int chipWidth(Chip &chip)
	{
		MenuSkin &skin = currentMenuSkin();
		const int icon = std::max(8, skin.metrics().smallIconSize * 3 / 4);
		return scaled(7) + icon + scaled(4) + chip.name.naturalWidth(skin) + scaled(4) + chip.tierText.naturalWidth(skin) + scaled(7);
	}

	int chipRows()
	{
		if (chips.empty())
		{
			return 0;
		}
		const int available = width() > 0 ? width() : INT32_MAX;
		int rows = 1;
		int x = 0;
		for (auto &chip : chips)
		{
			const int w = chipWidth(chip);
			if (x > 0 && x + w > available)
			{
				++rows;
				x = 0;
			}
			x += w + scaled(4);
		}
		return rows;
	}

	MenuText line{MenuFont::Small};
	std::vector<Chip> chips;
};

/// "You and <name>": what this computer saw of them (met, with you, against you, other names), or why there's nothing
void lobbyAddPlayerCardHistory(const std::function<void (const std::shared_ptr<WIDGET> &)> &add, const IdentityId &id, const IdentityId &me, const WzString &name, const WzString &alias)
{
	// TRANSLATORS: a section of a player's card, ex. "YOU AND KESTREL"
	const WzString title = text(astringf(_("You and %s"), (alias.isEmpty() ? name : alias).toUtf8().c_str())).toUpper();
	auto facts = std::make_shared<PlayerCardFacts>();
	nonstd::optional<KnownPlayerHistory> history;
	if (!id.empty() && !me.empty())
	{
		history = getKnownPlayerHistory(id, me);
	}
	if (history.has_value())
	{
		if (history->timesMet > 0)
		{
			std::string since;
			if (history->firstSeen.has_value())
			{
				const int64_t first = std::chrono::duration_cast<std::chrono::seconds>(history->firstSeen.value().time_since_epoch()).count();
				// TRANSLATORS: when this computer first saw the player, ex. "since 3 Feb 2025"
				since = astringf(_("since %s"), profileFormatDate(first).c_str());
			}
			// TRANSLATORS: how often this computer met the player, ex. "12 times"
			facts->addRow(_("Met"), astringf(npgettext("player card", "%u time", "%u times", history->timesMet), history->timesMet), since);
		}
		if (history->withMe.played > 0)
		{
			// (on your team, so their results are yours)
			facts->addRow(_("With you"), gamesText(history->withMe.played), recordText(history->withMe.won, history->withMe.lost));
		}
		if (history->againstMe.played > 0)
		{
			facts->addRow(_("Against you"), gamesText(history->againstMe.played), recordText(history->againstMe.lost, history->againstMe.won));
		}
		std::string others;
		for (const auto &other : history->names)
		{
			if (WzString::fromUtf8(other) == name)
			{
				continue;
			}
			others += (others.empty() ? "" : ", ") + other;
		}
		if (!others.empty())
		{
			facts->addRow(_("Also seen as"), others, std::string());
		}
	}
	add(std::make_shared<PlayerCardSection>(title, !facts->empty()));
	if (!facts->empty())
	{
		add(facts);
	}
	else
	{
		add(std::make_shared<PlayerCardEmpty>(text(id.empty()
			? _("Your game can't recognize them until it verifies their identity.")
			: _("First time your game has seen them."))));
	}
}

std::shared_ptr<WIDGET> lobbyMakePlayerCardSection(const WzString &label, bool divider)
{
	return std::make_shared<PlayerCardSection>(label, false, divider);
}

std::shared_ptr<WIDGET> lobbyMakePlayerCardCount(const std::shared_ptr<LobbyTextArea> &field, int limit, const WzString &left)
{
	return std::make_shared<PlayerCardCount>(field, limit, left);
}

std::shared_ptr<WIDGET> lobbyMakePlayerCardHeader(const LobbySlotView &row)
{
	auto header = std::make_shared<PlayerCardHeader>(row);
	header->initialize();
	return header;
}

// MARK: - Your alias and note

#define PLAYERCARD_ALIAS_CHARACTERS	24
#define PLAYERCARD_NOTE_CHARACTERS	280

enum class PlayerCardMode
{
	View,
	Edit,
};

enum class PlayerCardFocus
{
	Alias,
	Note,
};

static void openPlayerCard(const LobbySlotView &row, const std::weak_ptr<WIDGET> &anchor, PlayerCardMode mode, PlayerCardFocus focus);

/// Opens the card again (after the button or field that asks has finished with its click or key)
static void reopenPlayerCard(const LobbySlotView &row, const std::weak_ptr<WIDGET> &anchor, PlayerCardMode mode, PlayerCardFocus focus = PlayerCardFocus::Alias)
{
	widgScheduleTask([row, anchor, mode, focus]() {
		if (!anchor.expired())
		{
			openPlayerCard(row, anchor, mode, focus);
		}
	});
}

static std::string trimmed(const WzString &value)
{
	return value.trimmed().toUtf8();
}

/// Your alias and note for them: chips to add them, what you wrote with an Edit link, or the fields.
/// Returns what starts editing the focused field, once the card is open (nothing if it isn't editing).
static std::function<void ()> addLabelSection(LobbyMenu &menu, const LobbySlotView &row, const std::weak_ptr<WIDGET> &anchor, PlayerCardMode mode, PlayerCardFocus focus)
{
	const nonstd::optional<IdentityLabel> label = getIdentityLabel(row.markId);
	const std::string alias = label.has_value() ? label->alias : std::string();
	const std::string note = label.has_value() ? label->note : std::string();
	if (mode == PlayerCardMode::Edit)
	{
		menu.addWidget(std::make_shared<PlayerCardSection>(text(_("Your alias")).toUpper()));
		// TRANSLATORS: the placeholder of the alias field on a player's card, ex. "An alias for Kestrel"
		auto aliasField = LobbyTextField::make(text(astringf(_("An alias for %s"), row.name.toUtf8().c_str())), MenuIcon::Tag, PLAYERCARD_ALIAS_CHARACTERS);
		aliasField->setText(text(alias));
		menu.addWidget(aliasField);
		menu.addWidget(std::make_shared<PlayerCardSection>(text(_("Your note")).toUpper(), false, false));
		auto noteField = LobbyTextArea::make(text(_("A note only you see")), PLAYERCARD_NOTE_CHARACTERS, 3);
		noteField->setText(text(note));
		menu.addWidget(noteField);
		menu.addWidget(std::make_shared<PlayerCardCount>(noteField, PLAYERCARD_NOTE_CHARACTERS));

		std::weak_ptr<LobbyTextField> weakAlias = aliasField;
		std::weak_ptr<LobbyTextArea> weakNote = noteField;
		const IdentityId id = row.markId;
		auto save = [row, anchor, weakAlias, weakNote, id, alias, note]() {
			auto aliasNow = weakAlias.lock();
			auto noteNow = weakNote.lock();
			if (!aliasNow || !noteNow)
			{
				return;
			}
			const std::string newAlias = trimmed(aliasNow->getText());
			const std::string newNote = trimmed(noteNow->getText());
			if (newAlias != alias)
			{
				setIdentityAlias(id, newAlias);
			}
			if (newNote != note)
			{
				setIdentityNote(id, newNote);
			}
			if (newAlias != alias || newNote != note)
			{
				identityMarkKeep(id);
			}
			LobbySlotView updated = row;
			updated.alias = text(newAlias);
			reopenPlayerCard(updated, anchor, PlayerCardMode::View);
		};
		auto cancel = [row, anchor]() {
			reopenPlayerCard(row, anchor, PlayerCardMode::View);
		};
		// Enter in the alias, Ctrl+Enter in the note
		aliasField->setOnCommit([save](LobbyTextField &, const WzString &) { save(); });
		aliasField->setOnEscape(cancel);
		noteField->setOnCommit([save](LobbyTextArea &, const WzString &) { save(); });
		noteField->setOnEscape(cancel);
		auto buttons = std::make_shared<PlayerCardButtons>(true, 8);
		auto cancelButton = PlayerCardSmallButton::make(text(_("Cancel")), MenuButtonKind::Secondary);
		cancelButton->setOnClick([cancel](MenuControl &) { cancel(); });
		buttons->add(cancelButton);
		auto saveButton = PlayerCardSmallButton::make(text(_("Save")), MenuButtonKind::Primary);
		saveButton->setOnClick([save](MenuControl &) { save(); });
		buttons->add(saveButton);
		menu.addWidget(buttons);

		const bool noteFirst = focus == PlayerCardFocus::Note;
		return [weakAlias, weakNote, noteFirst]() {
			if (noteFirst)
			{
				if (auto field = weakNote.lock())
				{
					field->startEditing();
				}
			}
			else if (auto field = weakAlias.lock())
			{
				field->startEditing();
			}
		};
	}

	auto edit = [row, anchor](PlayerCardFocus where) {
		return [row, anchor, where](MenuControl &) {
			reopenPlayerCard(row, anchor, PlayerCardMode::Edit, where);
		};
	};
	if (alias.empty() && note.empty())
	{
		menu.addWidget(std::make_shared<PlayerCardSection>(WzString()));
		auto chips = std::make_shared<PlayerCardButtons>();
		auto addAlias = PlayerCardAddChip::make(text(_("Add an alias")));
		addAlias->setOnClick(edit(PlayerCardFocus::Alias));
		chips->add(addAlias);
		auto addNote = PlayerCardAddChip::make(text(_("Add a note")));
		addNote->setOnClick(edit(PlayerCardFocus::Note));
		chips->add(addNote);
		menu.addWidget(chips);
		// TRANSLATORS: under the buttons that add an alias and a note on a player's card
		menu.addWidget(std::make_shared<PlayerCardText>(text(_("Stored locally. Only you see this. It stays with this identity, even if the name changes.")), MenuFont::Small, PlayerCardText::Tone::Label, 4));
		return nullptr;
	}
	auto section = std::make_shared<PlayerCardSection>(text(_("Your note")).toUpper());
	auto editLink = PlayerCardLink::make(text(_("Edit")), MenuIcon::Edit);
	editLink->setOnClick(edit(note.empty() ? PlayerCardFocus::Note : PlayerCardFocus::Alias));
	section->setAction(editLink);
	menu.addWidget(section);
	if (note.empty())
	{
		auto chips = std::make_shared<PlayerCardButtons>();
		auto addNote = PlayerCardAddChip::make(text(_("Add a note")));
		addNote->setOnClick(edit(PlayerCardFocus::Note));
		chips->add(addNote);
		menu.addWidget(chips);
		return nullptr;
	}
	auto box = std::make_shared<PlayerCardNoteBox>(text(note));
	box->initialize();
	menu.addWidget(box);
	if (label->noteUpdated.has_value())
	{
		// TRANSLATORS: when you last changed your note on a player, ex. "Noted 30 Nov 2026"
		menu.addWidget(std::make_shared<PlayerCardText>(text(astringf(_("Noted %s"), profileFormatDate(label->noteUpdated.value()).c_str())), MenuFont::Small, PlayerCardText::Tone::Label, 4));
	}
	return nullptr;
}

// MARK: - The card

static void openPlayerCard(const LobbySlotView &row, const std::weak_ptr<WIDGET> &anchor, PlayerCardMode mode, PlayerCardFocus focus)
{
	auto anchorWidget = anchor.lock();
	if (!anchorWidget)
	{
		return;
	}
	// (in Compact, wider than the menus)
	const bool compact = MenuLayout::current().compact();
	auto menu = LobbyMenu::make(compact ? 520 : 392);
	auto header = std::make_shared<PlayerCardHeader>(row);
	header->initialize();
	menu->fitContentWidth(header->idealWidth());
	menu->addWidget(header);
	// (two IDs for one old ID: a profile imported twice, or someone passing as them)
	if (!row.you && !row.markId.empty())
	{
		const IdentityId oldId = getMultiStats(row.slot).identity.continuedOldId();
		const auto firstId = oldId.empty() ? nonstd::nullopt : getKnownContinuingId(oldId);
		if (firstId.has_value() && firstId.value() != row.markId)
		{
			menu->addWidget(std::make_shared<PlayerCardGap>(10));
			menu->addWidget(std::make_shared<PlayerCardLinkNote>(firstId.value()));
		}
	}

	// Yours, for a verified identity (the model gives no ID for an unverified one, or in a blind game)
	const bool labels = !row.you && !row.markId.empty();
	if (labels)
	{
		auto startEditing = addLabelSection(*menu, row, anchor, mode, focus);
		if (mode == PlayerCardMode::Edit)
		{
			menu->addWidget(std::make_shared<PlayerCardGap>(2));
			menu->open(*anchorWidget, false);
			// (after the popover's own task, which puts the card on the screen, where the field can take the focus)
			widgScheduleTask(startEditing);
			return;
		}
	}

	// What your game saw of them, which can be trusted
	const PLAYERSTATS &mine = getMultiStats(selectedPlayer);
	if (!row.you)
	{
		lobbyAddPlayerCardHistory([&menu](const std::shared_ptr<WIDGET> &widget) { menu->addWidget(widget); }, row.markId,
			mine.identity.empty() ? IdentityId() : mine.identity.id(), row.name, row.alias);
	}

	// What their game reports, which can't be checked
	if (row.showsStars)
	{
		const PLAYERSTATS &stats = getMultiStats(row.slot);
		menu->addWidget(std::make_shared<PlayerCardSection>(text(row.you ? _("Your stats") : _("They report · not checked")).toUpper()));
		menu->addWidget(std::make_shared<PlayerCardReported>(stats));
	}
	if (labels)
	{
		menu->addWidget(std::make_shared<PlayerCardSection>(WzString()));
		auto links = std::make_shared<PlayerCardButtons>();
		auto manage = PlayerCardLink::make(text(_("Manage known players")), MenuIcon::Users);
		const IdentityId id = row.markId;
		manage->setOnClick([id](MenuControl &) {
			widgScheduleTask([id]() {
				lobbyCloseMenu();
				knownPlayersOpen(id, {text(_("Multiplayer"))});
			});
		});
		links->add(manage);
		menu->addWidget(links);
	}
	menu->addWidget(std::make_shared<PlayerCardGap>(2));
	menu->open(*anchorWidget, false);
}

void lobbyOpenPlayerCard(const LobbySlotView &row, WIDGET &anchor, bool editing)
{
	openPlayerCard(row, anchor.shared_from_this(), editing ? PlayerCardMode::Edit : PlayerCardMode::View, PlayerCardFocus::Alias);
}
