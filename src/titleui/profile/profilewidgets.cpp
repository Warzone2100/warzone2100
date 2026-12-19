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

#include "profilewidgets.h"

#include "lib/framework/input.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/textdraw.h"

#include "src/frend.h"
#include "src/identitymarks.h"
#include "src/init.h"
#include "src/knownplayers.h"
#include "src/titleui/menu/menuwidgets.h"
#include "src/vectorimageloader.h"

#include <algorithm>
#include <cmath>
#include <ctime>

int profileScaled(const MenuSkin &skin, int value)
{
	return static_cast<int>(std::lround(static_cast<float>(value) * skin.metrics().scale));
}

static int scaled(int value)
{
	return profileScaled(currentMenuSkin(), value);
}

static WzRect localRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

PIELIGHT profileTierColor(uint8_t tier)
{
	switch (tier)
	{
	case 1: return pal_RGBA(0xf0, 0xc2, 0x4a, 255);
	case 2: return pal_RGBA(0xc9, 0xd2, 0xdc, 255);
	case 3: return pal_RGBA(0xcf, 0x8a, 0x4c, 255);
	default: break;
	}
	return currentMenuSkin().colors().label;
}

PlayerStatsRank profileRank(const ProfileStats &stats)
{
	PLAYERSTATS s;
	s.played = stats.played;
	s.wins = stats.wins;
	s.losses = stats.losses;
	s.totalKills = stats.kills;
	return getPlayerStatsRank(s);
}

// The Classic skin's images, at their own size scaled for the skin (smaller only where one would stand well out of
// \p rect: the medals are taller than the stars)
static void drawClassicRankImage(MenuSkin &skin, const WzRect &rect, UWORD id)
{
	const float w = static_cast<float>(iV_GetImageWidth(FrontImages, id));
	const float h = static_cast<float>(iV_GetImageHeight(FrontImages, id));
	const float scale = std::min(skin.metrics().scale, static_cast<float>(rect.height()) * 1.25f / h);
	const Vector2f drawn(std::round(w * scale), std::round(h * scale));
	iV_DrawImageFileAnisotropic(FrontImages, id, rect.x() + static_cast<int>((static_cast<float>(rect.width()) - drawn.x) / 2), rect.y() + static_cast<int>((static_cast<float>(rect.height()) - drawn.y) / 2), drawn);
}

static void drawRankDot(MenuSkin &skin, const WzRect &rect)
{
	const int size = std::min(rect.width(), rect.height());
	const int dot = std::max(2, size / 4);
	const int x = rect.x() + (rect.width() - dot) / 2;
	const int y = rect.y() + (rect.height() - dot) / 2;
	pie_BoxFill(x, y, x + dot, y + dot, skin.colors().label);
}

void profileDrawRankStar(MenuSkin &skin, const WzRect &rect, uint8_t tier)
{
	if (tier < 1 || tier > 3)
	{
		drawRankDot(skin, rect);
		return;
	}
	if (skin.id() == MenuSkinId::Classic)
	{
		constexpr UWORD images[4] = {0, IMAGE_MULTIRANK1, IMAGE_MULTIRANK2, IMAGE_MULTIRANK3};
		drawClassicRankImage(skin, rect, images[tier]);
		return;
	}
	skin.drawIcon(MenuIcon::StarFilled, rect, profileTierColor(tier));
}

void profileDrawRankMedal(MenuSkin &skin, const WzRect &rect, uint8_t tier)
{
	if (tier < 1 || tier > 3)
	{
		drawRankDot(skin, rect);
		return;
	}
	if (skin.id() == MenuSkinId::Classic)
	{
		constexpr UWORD images[4] = {0, IMAGE_MEDAL_GOLD, IMAGE_MEDAL_SILVER, IMAGE_MEDAL_BRONZE};
		drawClassicRankImage(skin, rect, images[tier]);
		return;
	}
	// (drawn after the Classic images, in their own colors)
	static const char *const images[4] = {nullptr, "images/menu/medal-gold.svg", "images/menu/medal-silver.svg", "images/menu/medal-bronze.svg"};
	const float size = static_cast<float>(std::min(rect.width(), rect.height()));
	drawTrustedGameVectorImage(images[tier], static_cast<float>(rect.x()) + (static_cast<float>(rect.width()) - size) / 2.f, static_cast<float>(rect.y()) + (static_cast<float>(rect.height()) - size) / 2.f, size, size, WZCOL_WHITE);
}

void profileDrawNewPlayer(MenuSkin &skin, const WzRect &rect)
{
	if (skin.id() == MenuSkinId::Classic)
	{
		drawClassicRankImage(skin, rect, IMAGE_MEDAL_DUMMY);
		return;
	}
	skin.drawIcon(MenuIcon::Seedling, rect, skin.colors().good);
}

int profileDrawRank(MenuSkin &skin, const PlayerStatsRank &rank, int x, int y, int size)
{
	if (rank.newPlayer)
	{
		profileDrawNewPlayer(skin, WzRect(x, y, size, size));
		return size;
	}
	const int x0 = x;
	for (uint8_t star : rank.stars)
	{
		profileDrawRankStar(skin, WzRect(x, y, size, size), star);
		x += size + scaled(3);
	}
	if (rank.medal != 0)
	{
		profileDrawRankMedal(skin, WzRect(x + scaled(2), y, size, size), rank.medal);
		x += size + scaled(5);
	}
	return x - x0;
}

std::string profileFormatDate(int64_t epoch, bool withYear)
{
	static const char *const months[] = {
		N_("Jan"), N_("Feb"), N_("Mar"), N_("Apr"), N_("May"), N_("Jun"),
		N_("Jul"), N_("Aug"), N_("Sep"), N_("Oct"), N_("Nov"), N_("Dec"),
	};
	if (epoch <= 0)
	{
		return std::string();
	}
	const std::time_t time = static_cast<std::time_t>(epoch);
	std::tm local = {};
#if defined(_WIN32)
	localtime_s(&local, &time);
#else
	localtime_r(&time, &local);
#endif
	const char *month = gettext(months[std::max(0, std::min(11, local.tm_mon))]);
	if (withYear)
	{
		// TRANSLATORS: a date: the day, the month's short name and the year, ex. "14 Mar 2025"
		return astringf(_("%d %s %d"), local.tm_mday, month, local.tm_year + 1900);
	}
	// TRANSLATORS: a date this year: the day and the month's short name, ex. "21 Nov"
	return astringf(_("%d %s"), local.tm_mday, month);
}

WzString profileText(const std::string &utf8)
{
	return WzString::fromUtf8(utf8);
}

/// Draws a mark at its size, centered in the rectangle
static void drawMarkIn(const IdentityId *id, const WzRect &rect, bool keep)
{
	const int size = std::min(rect.width(), rect.height());
	if (size <= 0)
	{
		return;
	}
	drawIdentityMark(id, rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, keep);
}

// MARK: - A mark

std::shared_ptr<ProfileMarkView> ProfileMarkView::make()
{
	auto view = std::make_shared<ProfileMarkView>();
	view->setTransparentToMouse(true);
	return view;
}

void ProfileMarkView::setMark(const IdentityId &newId, bool newKeep)
{
	id = newId;
	keep = newKeep;
}

void ProfileMarkView::clearMark()
{
	id.clear();
}

void ProfileMarkView::display(int xOffset, int yOffset)
{
	drawMarkIn(id.empty() ? nullptr : &id, localRect(*this, xOffset, yOffset), keep);
}

// MARK: - Mark tiles

std::shared_ptr<ProfileMarkTile> ProfileMarkTile::make(const IdentityId &id)
{
	auto tile = std::make_shared<ProfileMarkTile>();
	tile->markId = id;
	return tile;
}

void ProfileMarkTile::setCaption(const WzString &newCaption)
{
	fingerprintCaption = newCaption.isEmpty();
	caption.setRole(fingerprintCaption ? MenuFont::Mono : MenuFont::Small);
	caption.setText(newCaption);
}

std::string ProfileMarkTile::captionText() const
{
	return caption.getText().toUtf8();
}

WzRect ProfileMarkTile::pinRect() const
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	const int size = m.smallIconSize + scaled(8);
	return WzRect(width() - size - scaled(4), scaled(4), size, size);
}

WzRect ProfileMarkTile::pinScreenRect() const
{
	const WzRect self = screenGeometry();
	const WzRect pin = pinRect();
	return WzRect(self.x() + pin.x(), self.y() + pin.y(), pin.width(), pin.height());
}

void ProfileMarkTile::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
	if (pressed && key == WKEY_PRIMARY && onPin && pinScreenRect().contains(mouseX(), mouseY()))
	{
		pressed = false;
		auto handler = onPin;
		handler(*this);
		return;
	}
	MenuControl::released(psContext, key);
}

int32_t ProfileMarkTile::idealWidth()
{
	return scaled(150);
}

int32_t ProfileMarkTile::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const bool compact = skin.size() == MenuSize::Compact;
	return scaled(compact ? 10 : 14) * 2 + scaled(compact ? 68 : 76) + scaled(6) + caption.lineSize(skin);
}

void ProfileMarkTile::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	if (state.selected)
	{
		skin.drawCard(rect, c.lit, c.litBorder);
	}
	else
	{
		skin.drawCard(rect, state);
	}
	const bool compact = skin.size() == MenuSize::Compact;
	const int pad = scaled(compact ? 10 : 14);
	const int captionH = caption.lineSize(skin);
	const int markSize = std::max(0, std::min(rect.width() - 2 * pad, rect.height() - 2 * pad - captionH - scaled(6)));
	const WzRect markRect(rect.x() + (rect.width() - markSize) / 2, rect.y() + pad, markSize, markSize);
	drawMarkIn(&markId, markRect, false);

	if (fingerprintCaption && caption.empty())
	{
		if (auto fingerprint = identityMarkFingerprint(markId, false))
		{
			caption.setText(profileText(fingerprint.value()));
		}
	}
	const WzRect captionRect(rect.x() + scaled(4), markRect.y() + markSize + scaled(6), rect.width() - scaled(8), captionH);
	caption.drawCentered(skin, captionRect, state.selected ? c.accentText : c.text2);

	if (onPin)
	{
		const WzRect pin = pinRect();
		const WzRect pinOnScreen(rect.x() + pin.x(), rect.y() + pin.y(), pin.width(), pin.height());
		if (pinned)
		{
			skin.drawCard(pinOnScreen, menuWithAlpha(c.accent, 60), c.litBorder);
		}
		const int icon = m.smallIconSize * 3 / 4;
		const bool pinHover = state.hover && pinOnScreen.contains(mouseX(), mouseY());
		skin.drawIcon(MenuIcon::Pin, WzRect(pinOnScreen.x() + (pin.width() - icon) / 2, pinOnScreen.y() + (pin.height() - icon) / 2, icon, icon),
			pinned ? c.accentText : (pinHover ? c.text : c.label));
	}
	if (state.selected)
	{
		const int check = m.smallIconSize + scaled(2);
		skin.drawIcon(MenuIcon::CircleCheck, WzRect(rect.x() + scaled(7), rect.y() + scaled(7), check, check), c.accentText);
	}
	drawFocus(rect);
}

std::shared_ptr<ProfileMarkGrid> ProfileMarkGrid::make()
{
	return std::make_shared<ProfileMarkGrid>();
}

void ProfileMarkGrid::setTiles(const std::vector<std::shared_ptr<ProfileMarkTile>> &tiles)
{
	for (const auto &tile : items)
	{
		detach(tile);
	}
	items = tiles;
	for (const auto &tile : items)
	{
		attach(tile);
	}
	layOut();
}

int ProfileMarkGrid::columns() const
{
	const bool compact = currentMenuSkin().size() == MenuSize::Compact;
	const int minimum = scaled(compact ? 104 : 140);
	return std::max(2, std::min(compact ? 3 : 4, (width() + scaled(10)) / (minimum + scaled(10))));
}

void ProfileMarkGrid::layOut()
{
	if (items.empty() || width() <= 0)
	{
		return;
	}
	const int cols = columns();
	const int gap = scaled(10);
	const int tileW = (width() - gap * (cols - 1)) / cols;
	const int tileH = items.front()->idealHeight();
	for (size_t i = 0; i < items.size(); ++i)
	{
		const int col = static_cast<int>(i) % cols;
		const int row = static_cast<int>(i) / cols;
		items[i]->setGeometry(col * (tileW + gap), row * (tileH + gap), tileW, tileH);
	}
}

void ProfileMarkGrid::geometryChanged()
{
	layOut();
}

int32_t ProfileMarkGrid::idealHeight()
{
	if (items.empty())
	{
		return 0;
	}
	const int cols = columns();
	const int rows = (static_cast<int>(items.size()) + cols - 1) / cols;
	return rows * items.front()->idealHeight() + (rows - 1) * scaled(10);
}

// MARK: - A pane's heading

std::shared_ptr<ProfilePaneHeader> ProfilePaneHeader::make(const WzString &title, const WzString &subtitle)
{
	auto header = std::make_shared<ProfilePaneHeader>();
	header->titleText.setText(title);
	header->subtitleText.setText(subtitle);
	return header;
}

void ProfilePaneHeader::setButton(const std::shared_ptr<MenuButton> &newButton)
{
	if (button)
	{
		detach(button);
	}
	button = newButton;
	if (button)
	{
		attach(button);
	}
	geometryChanged();
}

void ProfilePaneHeader::geometryChanged()
{
	if (button)
	{
		const int w = button->idealWidth();
		const int h = button->idealHeight();
		button->setGeometry(width() - w, (height() - h) / 2, w, h);
	}
}

int32_t ProfilePaneHeader::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int text = titleText.lineSize(skin) + (subtitleText.empty() ? 0 : subtitleText.lineSize(skin));
	return std::max(text, button ? button->idealHeight() : 0);
}

void ProfilePaneHeader::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	int right = rect.right();
	if (button)
	{
		right = rect.x() + button->x() - skin.metrics().gap;
	}
	if (!noteText.empty())
	{
		const int noteW = noteText.naturalWidth(skin);
		noteText.drawRight(skin, WzRect(right - noteW, rect.y(), noteW, rect.height()), c.text);
		right -= noteW + skin.metrics().gap;
	}
	const int titleH = titleText.lineSize(skin);
	const int subH = subtitleText.empty() ? 0 : subtitleText.lineSize(skin);
	const int top = rect.y() + (rect.height() - titleH - subH) / 2;
	const int w = std::max(0, right - rect.x());
	titleText.drawLeft(skin, WzRect(rect.x(), top, w, titleH), c.text);
	if (subH > 0)
	{
		subtitleText.drawLeft(skin, WzRect(rect.x(), top + titleH, w, subH), c.text2);
	}
}

// MARK: - The summary card

std::shared_ptr<ProfileSummaryCard> ProfileSummaryCard::make()
{
	auto card = std::make_shared<ProfileSummaryCard>();
	card->eyebrow.setText(profileText(_("Your profile")).toUpper());
	card->fingerprintLabel.setText(profileText(_("Fingerprint")));
	card->previewNote.setText(profileText(_("in a lobby")));
	return card;
}

void ProfileSummaryCard::setMark(const IdentityId &newId, bool newKeep)
{
	if (newId != id)
	{
		fingerprintValue.setText(WzString());
	}
	id = newId;
	keep = newKeep;
}

void ProfileSummaryCard::setName(const WzString &name)
{
	nameText.setText(name);
	previewName.setText(name);
	nameFitWidth = -1;
}

void ProfileSummaryCard::setFooter(const WzString &text, const std::shared_ptr<MenuButton> &button)
{
	if (footerText)
	{
		detach(footerText);
		footerText.reset();
	}
	if (footerButton)
	{
		detach(footerButton);
	}
	footerButton = button;
	if (!text.isEmpty())
	{
		footerText = MenuParagraph::make(text, MenuFont::Small, true);
		attach(footerText);
	}
	if (footerButton)
	{
		attach(footerButton);
	}
	geometryChanged();
}

std::string ProfileSummaryCard::fingerprintText() const
{
	return fingerprintValue.getText().toUtf8();
}

int ProfileSummaryCard::markSize() const
{
	return scaled(currentMenuSkin().size() == MenuSize::Compact ? 56 : 80);
}

/// The name, the lines under it and the stars
int ProfileSummaryCard::textHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	auto &self = const_cast<ProfileSummaryCard &>(*this);
	const int lines = (showsFingerprint ? 1 : 0) + (lineText.empty() ? 0 : 1);
	return iV_GetTextLineSize(skin.font(MenuFont::Title)) + (lines > 0 ? scaled(4) : 0) + lines * self.lineText.lineSize(skin)
		+ (rank ? std::max(8, skin.metrics().smallIconSize * 3 / 4) + scaled(4) : 0);
}

/// The eyebrow, then the mark beside the text
int ProfileSummaryCard::headHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	const int pad = skin.metrics().rowPadX;
	return pad + const_cast<MenuText &>(eyebrow).lineSize(skin) + scaled(8) + std::max(markSize(), textHeight()) + pad;
}

void ProfileSummaryCard::geometryChanged()
{
	MenuSkin &skin = currentMenuSkin();
	const int pad = skin.metrics().rowPadX;
	int y = headHeight() + (showsLobbyPreview ? scaled(46) : 0) + scaled(10);
	const int buttonW = footerButton ? footerButton->idealWidth() : 0;
	const int textW = std::max(0, width() - 2 * pad - (buttonW > 0 ? buttonW + skin.metrics().gap : 0));
	int textH = 0;
	if (footerText)
	{
		footerText->setGeometry(pad, y, textW, footerText->height());
		textH = footerText->idealHeight();
	}
	const int buttonH = footerButton ? footerButton->idealHeight() : 0;
	const int rowH = std::max(textH, buttonH);
	if (footerText)
	{
		footerText->setGeometry(pad, y + (rowH - textH) / 2, textW, textH);
	}
	if (footerButton)
	{
		footerButton->setGeometry(width() - pad - buttonW, y + (rowH - buttonH) / 2, buttonW, buttonH);
	}
}

int32_t ProfileSummaryCard::idealHeight()
{
	int h = headHeight();
	if (showsLobbyPreview)
	{
		h += scaled(46);
	}
	if (footerText || footerButton)
	{
		MenuSkin &skin = currentMenuSkin();
		const int pad = skin.metrics().rowPadX;
		const int buttonW = footerButton ? footerButton->idealWidth() : 0;
		int textH = 0;
		if (footerText)
		{
			footerText->setGeometry(footerText->x(), footerText->y(), std::max(0, width() - 2 * pad - (buttonW > 0 ? buttonW + skin.metrics().gap : 0)), footerText->height());
			textH = footerText->idealHeight();
		}
		h += scaled(10) + std::max(textH, footerButton ? footerButton->idealHeight() : 0) + pad;
	}
	return h;
}

void ProfileSummaryCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	skin.drawCard(rect, MenuState());
	const int pad = m.rowPadX;
	const int eyebrowH = eyebrow.lineSize(skin);
	eyebrow.drawLeft(skin, WzRect(rect.x() + pad, rect.y() + pad, rect.width() - 2 * pad, eyebrowH), c.label);
	const int size = markSize();
	const int blockH = textHeight();
	const int headH = std::max(size, blockH);
	const int top = rect.y() + pad + eyebrowH + scaled(8);
	drawMarkIn(id.empty() ? nullptr : &id, WzRect(rect.x() + pad, top + (headH - size) / 2, size, size), keep);

	if (showsFingerprint && fingerprintValue.empty() && !id.empty())
	{
		if (auto fingerprint = identityMarkFingerprint(id, keep))
		{
			fingerprintValue.setText(profileText(fingerprint.value()));
		}
	}
	const int textX = rect.x() + pad + size + m.gap + scaled(4);
	const int textW = std::max(0, rect.right() - pad - textX);
	// A long name in a smaller face, down to the body's (in the title's line, so the rest stays put)
	if (textW != nameFitWidth)
	{
		nameFitWidth = textW;
		for (MenuFont role : {MenuFont::Title, MenuFont::RowValue, MenuFont::BodyBold})
		{
			nameText.setRole(role);
			if (nameText.naturalWidth(skin) <= textW)
			{
				break;
			}
		}
	}
	const int nameH = iV_GetTextLineSize(skin.font(MenuFont::Title));
	const int lineH = lineText.lineSize(skin);
	const int starSize = std::max(8, m.smallIconSize * 3 / 4);
	int y = top + (headH - blockH) / 2;
	const int fittedH = nameText.lineSize(skin);
	nameText.drawLeft(skin, WzRect(textX, y + (nameH - fittedH) / 2, textW, fittedH), c.text);
	y += nameH + (showsFingerprint || !lineText.empty() ? scaled(4) : 0);
	if (showsFingerprint)
	{
		// (the fingerprint alone, where the label would cut it short)
		const int labelW = fingerprintLabel.naturalWidth(skin);
		const bool labelled = labelW + scaled(5) + fingerprintValue.naturalWidth(skin) <= textW;
		int valueX = textX;
		if (labelled)
		{
			fingerprintLabel.drawLeft(skin, WzRect(textX, y, labelW, lineH), c.text2);
			valueX += labelW + scaled(5);
		}
		fingerprintValue.drawLeft(skin, WzRect(valueX, y, std::max(0, textX + textW - valueX), lineH), c.text);
		y += lineH;
	}
	if (!lineText.empty())
	{
		lineText.drawLeft(skin, WzRect(textX, y, textW, lineH), c.text2);
		y += lineH;
	}
	if (rank)
	{
		profileDrawRank(skin, rank.value(), textX, y + scaled(4), starSize);
	}

	y = rect.y() + headHeight();
	if (showsLobbyPreview || footerText || footerButton)
	{
		skin.drawDivider(rect.x() + pad, rect.right() - pad, y);
	}
	if (showsLobbyPreview)
	{
		const int small = scaled(26);
		const int rowTop = y + (scaled(46) - small) / 2;
		drawMarkIn(id.empty() ? nullptr : &id, WzRect(rect.x() + pad, rowTop, small, small), keep);
		const int x = rect.x() + pad + small + m.gap;
		const int nameRowH = previewName.lineSize(skin);
		const int noteH = previewNote.lineSize(skin);
		const int textTop = y + (scaled(46) - nameRowH - noteH) / 2;
		previewName.drawLeft(skin, WzRect(x, textTop, std::max(0, rect.right() - pad - x), nameRowH), c.text);
		previewNote.drawLeft(skin, WzRect(x, textTop + nameRowH, std::max(0, rect.right() - pad - x), noteH), c.text2);
	}
}

// MARK: - Stats

std::shared_ptr<ProfileStatTiles> ProfileStatTiles::make()
{
	return std::make_shared<ProfileStatTiles>();
}

void ProfileStatTiles::setStats(uint32_t played, uint32_t wins, uint32_t losses, uint32_t kills, bool withRate)
{
	tiles.clear();
	auto add = [this](const std::string &value, const char *label) {
		tiles.emplace_back();
		tiles.back().value.setText(profileText(value));
		tiles.back().label.setText(profileText(label));
	};
	add(std::to_string(played), _("games"));
	add(std::to_string(wins), _("wins"));
	add(std::to_string(losses), _("losses"));
	add(std::to_string(kills), _("kills"));
	if (withRate)
	{
		const uint32_t decided = wins + losses;
		// TRANSLATORS: the share of games won, ex. "47%"
		add(decided > 0 ? astringf(_("%u%%"), static_cast<unsigned>(std::lround(100.0 * wins / decided))) : std::string("-"), _("won"));
	}
}

std::vector<std::string> ProfileStatTiles::values() const
{
	std::vector<std::string> result;
	for (const auto &tile : tiles)
	{
		result.push_back(tile.value.getText().toUtf8());
	}
	return result;
}

int32_t ProfileStatTiles::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	if (tiles.empty())
	{
		return 0;
	}
	return tiles.front().value.lineSize(skin) + tiles.front().label.lineSize(skin) + scaled(12);
}

void ProfileStatTiles::display(int xOffset, int yOffset)
{
	if (tiles.empty())
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	const int gap = scaled(6);
	const int n = static_cast<int>(tiles.size());
	const int tileW = (rect.width() - gap * (n - 1)) / n;
	for (int i = 0; i < n; ++i)
	{
		const WzRect tileRect(rect.x() + i * (tileW + gap), rect.y(), tileW, rect.height());
		skin.drawCard(tileRect, c.well, c.well);
		auto &tile = tiles[static_cast<size_t>(i)];
		const int valueH = tile.value.lineSize(skin);
		const int labelH = tile.label.lineSize(skin);
		const int top = tileRect.y() + (tileRect.height() - valueH - labelH) / 2;
		tile.value.drawCentered(skin, WzRect(tileRect.x(), top, tileW, valueH), c.text);
		tile.label.drawCentered(skin, WzRect(tileRect.x(), top + valueH, tileW, labelH), c.text2);
	}
}

std::shared_ptr<ProfileRankRows> ProfileRankRows::make()
{
	return std::make_shared<ProfileRankRows>();
}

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

void ProfileRankRows::setStats(uint32_t played, uint32_t wins, uint32_t losses, uint32_t kills)
{
	PLAYERSTATS s;
	s.played = played;
	s.wins = wins;
	s.losses = losses;
	s.totalKills = kills;
	const PlayerStatsRank rank = getPlayerStatsRank(s);
	rows.clear();
	rows.resize(4);
	auto set = [this](size_t i, uint8_t tier, bool medal, const char *name, const char *note) {
		rows[i].tier = tier;
		rows[i].medal = medal;
		rows[i].name.setText(profileText(name));
		rows[i].value.setText(profileText(tierName(tier)));
		rows[i].note.setText(profileText(note));
	};
	set(0, rank.stars[0], false, _("Kills"), _("over 150, 300 and 600 kills"));
	set(1, rank.stars[1], false, _("Games"), _("over 50, 100 and 200 games"));
	set(2, rank.stars[2], false, _("Wins"), _("over 10, 40 and 80 wins"));
	set(3, rank.medal, true, _("Medal"), _("for winning far more than losing"));
}

int ProfileRankRows::rowHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	return std::max(skin.metrics().smallIconSize, const_cast<MenuText &>(rows.front().value).lineSize(skin)) + scaled(8);
}

int32_t ProfileRankRows::idealHeight()
{
	return rows.empty() ? 0 : static_cast<int>(rows.size()) * rowHeight();
}

void ProfileRankRows::display(int xOffset, int yOffset)
{
	if (rows.empty())
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	const int h = rowHeight();
	const int icon = std::max(8, m.smallIconSize * 3 / 4);
	int nameW = 0;
	int valueW = 0;
	for (auto &row : rows)
	{
		nameW = std::max(nameW, row.name.naturalWidth(skin));
		valueW = std::max(valueW, row.value.naturalWidth(skin));
	}
	const int nameX = rect.x() + icon + m.gap;
	const int valueX = nameX + nameW + m.gap + scaled(8);
	const int noteX = valueX + valueW + m.gap;
	for (size_t i = 0; i < rows.size(); ++i)
	{
		auto &row = rows[i];
		const int y = rect.y() + static_cast<int>(i) * h;
		const WzRect iconRect(rect.x(), y + (h - icon) / 2, icon, icon);
		if (row.medal)
		{
			profileDrawRankMedal(skin, iconRect, row.tier);
		}
		else
		{
			profileDrawRankStar(skin, iconRect, row.tier);
		}
		row.name.drawLeft(skin, WzRect(nameX, y, nameW, h), c.text2);
		row.value.drawLeft(skin, WzRect(valueX, y, valueW, h), c.text);
		row.note.drawLeft(skin, WzRect(noteX, y, std::max(0, rect.right() - noteX), h), c.text2);
	}
}

// MARK: - Recent games

std::shared_ptr<ProfileRecentGames> ProfileRecentGames::make()
{
	auto games = std::make_shared<ProfileRecentGames>();
	games->label.setText(profileText(_("Recent games")).toUpper());
	games->none.setText(profileText(_("No games yet. Games you play online show here once your game sees them finish.")));
	return games;
}

void ProfileRecentGames::setGames(const IdentityId &me, size_t limit)
{
	rows.clear();
	const MenuColors &c = currentMenuSkin().colors();
	for (const auto &game : getKnownRecentGames(me, limit))
	{
		rows.emplace_back();
		Row &row = rows.back();
		row.date.setText(profileText(profileFormatDate(game.startedAt, false)));
		row.map.setText(profileText(game.mapName));
		std::string teams;
		for (size_t i = 0; i < game.teamSizes.size(); ++i)
		{
			teams += (i > 0 ? "v" : "") + std::to_string(game.teamSizes[i]);
		}
		row.teams.setText(profileText(teams));
		if (game.spectated)
		{
			row.result.setText(profileText(_("Watched")));
			row.resultColour = c.text2;
		}
		else if (game.won.has_value())
		{
			row.result.setText(profileText(game.won.value() ? _("Win") : _("Loss")));
			row.resultColour = game.won.value() ? c.good : c.text2;
		}
		else
		{
			row.result.setText(WzString::fromUtf8("-"));
			row.resultColour = c.label;
		}
	}
}

int ProfileRecentGames::rowHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	return skin.metrics().rowHeightOneLine * 2 / 3;
}

int32_t ProfileRecentGames::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int labelH = label.lineSize(skin) + scaled(6);
	return labelH + (rows.empty() ? none.lineSize(skin) + scaled(6) : static_cast<int>(rows.size()) * rowHeight());
}

void ProfileRecentGames::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	const int labelH = label.lineSize(skin);
	label.drawLeft(skin, WzRect(rect.x(), rect.y(), rect.width(), labelH), c.label);
	int y = rect.y() + labelH + scaled(6);
	if (rows.empty())
	{
		none.drawLeft(skin, WzRect(rect.x(), y, rect.width(), none.lineSize(skin)), c.text2);
		return;
	}
	const int h = rowHeight();
	const int dateW = scaled(62);
	const int resultW = scaled(70);
	const int teamsW = scaled(60);
	for (auto &row : rows)
	{
		skin.drawDivider(rect.x(), rect.right(), y);
		row.date.drawLeft(skin, WzRect(rect.x() + scaled(2), y, dateW, h), c.text2);
		const int mapX = rect.x() + dateW + m.gap;
		const int teamsX = rect.right() - resultW - teamsW;
		row.map.drawLeft(skin, WzRect(mapX, y, std::max(0, teamsX - m.gap - mapX), h), c.text);
		row.teams.drawLeft(skin, WzRect(teamsX, y, teamsW, h), c.text2);
		row.result.drawRight(skin, WzRect(rect.right() - resultW, y, resultW - scaled(2), h), row.resultColour);
		y += h;
	}
}

// MARK: - Notices and bullets

std::shared_ptr<ProfileNotice> ProfileNotice::make(MenuTone tone, MenuIcon icon, const WzString &lead, const WzString &text, bool stacked)
{
	auto notice = std::make_shared<ProfileNotice>();
	notice->tone = tone;
	notice->icon = icon;
	notice->stacked = stacked;
	// (a lead alone wraps as the body does)
	notice->lead.setText(text.isEmpty() ? WzString() : lead);
	notice->body = MenuParagraph::make(text.isEmpty() ? lead : text, text.isEmpty() ? MenuFont::BodyBold : MenuFont::Body, !text.isEmpty());
	notice->attach(notice->body);
	notice->body->setTransparentToMouse(true);
	return notice;
}

void ProfileNotice::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX;
	const int textX = pad + m.smallIconSize + m.gap;
	const int textW = std::max(0, width() - textX - pad);
	const int leadW = lead.empty() ? 0 : lead.naturalWidth(skin);
	const int leadH = lead.empty() ? 0 : lead.lineSize(skin);
	if (lead.empty())
	{
		inline_ = true;
		body->setGeometry(textX, 0, textW, body->height());
		body->setGeometry(textX, scaled(10), textW, body->idealHeight());
		return;
	}
	// the rest beside the lead if it all fits on one line
	body->setGeometry(textX, 0, std::max(0, textW - leadW - scaled(5)), body->height());
	inline_ = !stacked && body->idealHeight() <= leadH + scaled(4);
	if (inline_)
	{
		body->setGeometry(textX + leadW + scaled(5), scaled(10), std::max(0, textW - leadW - scaled(5)), body->idealHeight());
	}
	else
	{
		body->setGeometry(textX, 0, textW, body->height());
		body->setGeometry(textX, scaled(10) + leadH + scaled(2), textW, body->idealHeight());
	}
}

void ProfileNotice::geometryChanged()
{
	laidOutWidth = -1;
	layOut();
}

int32_t ProfileNotice::idealHeight()
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const int leadH = lead.empty() ? 0 : lead.lineSize(skin);
	return inline_ ? 2 * scaled(10) + std::max(leadH, body->height()) : 2 * scaled(10) + leadH + scaled(2) + body->height();
}

void ProfileNotice::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	const PIELIGHT toneColour = skin.toneColor(tone);
	skin.drawCard(rect, menuWithAlpha(toneColour, 28), menuWithAlpha(toneColour, 120));
	const int pad = m.rowPadX;
	const int leadH = lead.lineSize(skin);
	skin.drawIcon(icon, WzRect(rect.x() + pad, rect.y() + scaled(10) + (leadH - m.smallIconSize) / 2, m.smallIconSize, m.smallIconSize), toneColour);
	const int textX = rect.x() + pad + m.smallIconSize + m.gap;
	lead.drawLeft(skin, WzRect(textX, rect.y() + scaled(10), std::max(0, rect.right() - pad - textX), leadH), tone == MenuTone::Accent ? c.accentText : c.text);
}

std::shared_ptr<ProfileBullets> ProfileBullets::make()
{
	return std::make_shared<ProfileBullets>();
}

void ProfileBullets::addBullet(MenuIcon icon, const WzString &text)
{
	icons.push_back(icon);
	paragraphs.push_back(MenuParagraph::make(text, MenuFont::Body, true));
	attach(paragraphs.back());
	layOut();
}

void ProfileBullets::layOut()
{
	const MenuMetrics &m = currentMenuSkin().metrics();
	const int textX = m.smallIconSize + m.gap;
	int y = 0;
	for (const auto &p : paragraphs)
	{
		p->setGeometry(textX, y, std::max(0, width() - textX), p->height());
		p->setGeometry(textX, y, std::max(0, width() - textX), p->idealHeight());
		y += p->height() + scaled(10);
	}
}

void ProfileBullets::geometryChanged()
{
	layOut();
}

int32_t ProfileBullets::idealHeight()
{
	layOut();
	return paragraphs.empty() ? 0 : paragraphs.back()->y() + paragraphs.back()->height();
}

void ProfileBullets::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int icon = m.smallIconSize * 7 / 8;
	for (size_t i = 0; i < paragraphs.size(); ++i)
	{
		const int top = yOffset + y() + paragraphs[i]->y() + scaled(2);
		skin.drawIcon(icons[i], WzRect(xOffset + x(), top, icon, icon), skin.colors().text2);
	}
}

// MARK: - Backups

std::shared_ptr<ProfileDropZone> ProfileDropZone::make(const std::function<void ()> &onChoose)
{
	auto zone = std::make_shared<ProfileDropZone>();
	zone->title.setText(profileText(_("Drop a backup file on this window")));
	zone->orText.setText(profileText(_("or")));
	zone->button = MenuButton::make(profileText(_("Choose a file…")), MenuButtonKind::Primary, MenuIcon::Folder);
	zone->button->setOnClick([onChoose](MenuControl &) {
		if (onChoose)
		{
			onChoose();
		}
	});
	zone->attach(zone->button);
	return zone;
}

int ProfileDropZone::contentHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	auto &self = const_cast<ProfileDropZone &>(*this);
	return scaled(32) + scaled(10) + self.title.lineSize(skin) + scaled(4) + self.orText.lineSize(skin) + scaled(6)
		+ self.button->idealHeight();
}

void ProfileDropZone::geometryChanged()
{
	MenuSkin &skin = currentMenuSkin();
	const int top = (height() - contentHeight()) / 2;
	const int y = top + scaled(32) + scaled(10) + title.lineSize(skin) + scaled(4) + orText.lineSize(skin) + scaled(6);
	const int w = button->idealWidth();
	button->setGeometry((width() - w) / 2, y, w, button->idealHeight());
}

int32_t ProfileDropZone::idealHeight()
{
	return contentHeight() + 2 * scaled(24);
}

void ProfileDropZone::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	// a dashed frame, with rounded corners in Modern
	UiBoxStyle boxStyle;
	boxStyle.shape = UiBoxShape::Rounded;
	boxStyle.corners = glm::vec4(static_cast<float>(skin.id() == MenuSkinId::Modern ? scaled(10) : 0));
	boxStyle.fill = menuWithAlpha(c.text2, 0);
	boxStyle.border = menuWithAlpha(c.text2, 70);
	boxStyle.borderWidth = 1.f;
	boxStyle.dashLength = static_cast<float>(scaled(4));
	boxStyle.dashGap = static_cast<float>(scaled(4));
	pie_DrawRoundedBox(static_cast<float>(rect.x()), static_cast<float>(rect.y()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), boxStyle);
	const int top = rect.y() + (rect.height() - contentHeight()) / 2;
	const int icon = scaled(32);
	skin.drawIcon(MenuIcon::Upload, WzRect(rect.x() + (rect.width() - icon) / 2, top, icon, icon), c.text2);
	int y = top + icon + scaled(10);
	const int titleH = title.lineSize(skin);
	title.drawCentered(skin, WzRect(rect.x(), y, rect.width(), titleH), c.text);
	y += titleH + scaled(4);
	orText.drawCentered(skin, WzRect(rect.x(), y, rect.width(), orText.lineSize(skin)), c.text2);
}

std::shared_ptr<ProfileFileRow> ProfileFileRow::make(const WzString &fileName, const WzString &detailText, const std::function<void ()> &onChoose)
{
	auto row = std::make_shared<ProfileFileRow>();
	row->name.setText(fileName);
	row->detail.setText(detailText);
	row->button = MenuButton::make(profileText(_("Choose another…")));
	row->button->setOnClick([onChoose](MenuControl &) {
		if (onChoose)
		{
			onChoose();
		}
	});
	row->attach(row->button);
	return row;
}

void ProfileFileRow::geometryChanged()
{
	const int pad = currentMenuSkin().metrics().rowPadX;
	const int w = button->idealWidth();
	const int h = button->idealHeight();
	button->setGeometry(width() - pad + scaled(4) - w, (height() - h) / 2, w, h);
}

int32_t ProfileFileRow::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	return std::max(button->idealHeight() + scaled(8), name.lineSize(skin) + detail.lineSize(skin) + scaled(14));
}

void ProfileFileRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	skin.drawCard(rect, MenuState());
	const int pad = m.rowPadX;
	const int icon = m.smallIconSize;
	skin.drawIcon(MenuIcon::File, WzRect(rect.x() + pad, rect.y() + (rect.height() - icon) / 2, icon, icon), c.text2);
	const int x = rect.x() + pad + icon + m.gap;
	const int w = std::max(0, rect.x() + button->x() - m.gap - x);
	const int nameH = name.lineSize(skin);
	const int detailH = detail.lineSize(skin);
	const int top = rect.y() + (rect.height() - nameH - detailH) / 2;
	name.drawLeft(skin, WzRect(x, top, w, nameH), c.text);
	detail.drawLeft(skin, WzRect(x, top + nameH, w, detailH), c.text2);
}

// MARK: - A large mark

std::shared_ptr<ProfileHero> ProfileHero::make()
{
	return std::make_shared<ProfileHero>();
}

void ProfileHero::setMark(const IdentityId &newId, bool newKeep)
{
	id = newId;
	keep = newKeep;
}

void ProfileHero::setLines(const std::vector<WzString> &newLines)
{
	lines.clear();
	for (const auto &line : newLines)
	{
		lines.push_back(std::make_unique<MenuText>(MenuFont::Body));
		lines.back()->setText(line);
	}
}

void ProfileHero::setButtons(const std::vector<std::shared_ptr<MenuButton>> &newButtons)
{
	for (const auto &button : buttons)
	{
		detach(button);
	}
	buttons = newButtons;
	for (const auto &button : buttons)
	{
		attach(button);
	}
	geometryChanged();
}

int ProfileHero::markSize() const
{
	const bool compact = currentMenuSkin().size() == MenuSize::Compact;
	return std::min(scaled(compact ? 96 : 180), std::max(scaled(48), width() / 3));
}

int ProfileHero::textHeight()
{
	MenuSkin &skin = currentMenuSkin();
	int h = nameText.lineSize(skin) + scaled(4);
	for (auto &line : lines)
	{
		h += line->lineSize(skin);
	}
	if (rank)
	{
		h += scaled(6) + std::max(8, skin.metrics().smallIconSize * 3 / 4);
	}
	if (!buttons.empty())
	{
		h += scaled(14) + buttons.front()->idealHeight();
	}
	return h;
}

void ProfileHero::geometryChanged()
{
	if (buttons.empty())
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const int size = markSize();
	const int textX = size + scaled(28);
	const int top = std::max(0, (std::max(size, textHeight()) - textHeight()) / 2);
	int x = textX;
	const int h = buttons.front()->idealHeight();
	const int y = top + textHeight() - h;
	for (const auto &button : buttons)
	{
		const int w = std::min(button->idealWidth(), std::max(0, width() - x));
		button->setGeometry(x, y, w, h);
		x += w + skin.metrics().gap;
	}
}

int32_t ProfileHero::idealHeight()
{
	return std::max(markSize(), textHeight());
}

WzRect ProfileHero::markScreenRect() const
{
	const WzRect self = screenGeometry();
	const int size = markSize();
	return WzRect(self.x(), self.y() + (self.height() - size) / 2, size, size);
}

void ProfileHero::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	const int size = markSize();
	drawMarkIn(id.empty() ? nullptr : &id, WzRect(rect.x(), rect.y() + (rect.height() - size) / 2, size, size), keep);
	const int textX = rect.x() + size + scaled(28);
	const int textW = std::max(0, rect.right() - textX);
	int y = rect.y() + std::max(0, (std::max(size, textHeight()) - textHeight()) / 2);
	const int nameH = nameText.lineSize(skin);
	nameText.drawLeft(skin, WzRect(textX, y, textW, nameH), c.text);
	y += nameH + scaled(4);
	for (auto &line : lines)
	{
		const int h = line->lineSize(skin);
		line->drawLeft(skin, WzRect(textX, y, textW, h), c.text2);
		y += h;
	}
	if (rank)
	{
		profileDrawRank(skin, rank.value(), textX, y + scaled(6), std::max(8, skin.metrics().smallIconSize * 3 / 4));
	}
}

// MARK: - Your profile in the Multiplayer options

std::shared_ptr<ProfileOptionsCard> ProfileOptionsCard::make(const std::function<void ()> &onEdit)
{
	auto card = std::make_shared<ProfileOptionsCard>();
	card->initialize(onEdit);
	return card;
}

void ProfileOptionsCard::initialize(const std::function<void ()> &onEdit)
{
	// TRANSLATORS: before the player's fingerprint ("JVLW BBYM DJXQ")
	fingerprintLabel.setText(profileText(_("Fingerprint")));
	separator.setText(profileText("·"));
	button = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Edit);
	button->setOnClick([onEdit](MenuControl &) {
		if (onEdit)
		{
			widgScheduleTask(onEdit);
		}
	});
	attach(button);
	follow();
}

void ProfileOptionsCard::follow()
{
	const Profile *profile = activeProfile();
	if (followed && (profile != nullptr) == hasProfile && (!profile || (profile->name == shownName && profile->id() == id)))
	{
		if (profile)
		{
			rank = profileRank(profile->stats);
		}
		return;
	}
	followed = true;
	hasProfile = profile != nullptr;
	if (profile)
	{
		shownName = profile->name;
		id = profile->id();
		rank = profileRank(profile->stats);
		nameText.setText(profileText(shownName));
		fingerprintValue.setText(WzString());
		button->setLabel(profileText(_("Edit profile")));
		button->setTip(std::string());
	}
	else
	{
		shownName.clear();
		id.clear();
		rank = nonstd::nullopt;
		nameText.setText(profileText(_("Set up your profile")));
		noteText.setText(profileText(_("Your mark, name and stats, for playing online.")));
		button->setLabel(profileText(_("Set up…")));
	}
	geometryChanged();
}

int ProfileOptionsCard::markSize() const
{
	return scaled(44);
}

int ProfileOptionsCard::pad() const
{
	return currentMenuSkin().metrics().rowPadX;
}

int32_t ProfileOptionsCard::idealWidth()
{
	return scaled(360);
}

int32_t ProfileOptionsCard::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int textH = nameText.lineSize(skin) + scaled(3) + fingerprintLabel.lineSize(skin);
	return std::max({markSize(), textH, button->idealHeight()}) + 2 * pad();
}

void ProfileOptionsCard::geometryChanged()
{
	if (!button)
	{
		return;
	}
	const int h = button->idealHeight();
	const int w = std::min(button->idealWidth(), std::max(0, width() / 2));
	button->setGeometry(width() - pad() - w, (height() - h) / 2, w, h);
}

void ProfileOptionsCard::display(int xOffset, int yOffset)
{
	follow();
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = localRect(*this, xOffset, yOffset);
	// (a faint lift off the panel, or the classic look's navy tile)
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawCard(rect, pal_RGBA(0, 1, 97, 230), pal_RGBA(0, 0x15, 0xf0, 255));
	}
	else
	{
		skin.drawCard(rect, pal_RGBA(255, 255, 255, 8), c.divider);
	}
	// (with no profile yet, the placeholder mark)
	int x = rect.x() + pad();
	drawMarkIn(hasProfile ? &id : nullptr, WzRect(x, rect.y() + (rect.height() - markSize()) / 2, markSize(), markSize()), true);
	x += markSize() + m.gap + scaled(2);
	if (hasProfile)
	{
		if (fingerprintValue.empty())
		{
			if (auto fingerprint = identityMarkFingerprint(id, true))
			{
				fingerprintValue.setText(profileText(fingerprint.value()));
			}
		}
	}
	const int right = rect.x() + button->x() - m.gap;
	const int w = std::max(0, right - x);
	const int nameH = nameText.lineSize(skin);
	const int lineH = fingerprintLabel.lineSize(skin);
	int y = rect.y() + (rect.height() - nameH - scaled(3) - lineH) / 2;
	nameText.drawLeft(skin, WzRect(x, y, w, nameH), c.text);
	y += nameH + scaled(3);
	if (!hasProfile)
	{
		noteText.drawLeft(skin, WzRect(x, y, w, lineH), c.text2);
		return;
	}
	const int labelW = fingerprintLabel.naturalWidth(skin);
	fingerprintLabel.drawLeft(skin, WzRect(x, y, std::min(labelW, w), lineH), c.text2);
	const int valueX = x + labelW + scaled(4);
	const int valueW = std::min(fingerprintValue.naturalWidth(skin), std::max(0, right - valueX));
	fingerprintValue.drawLeft(skin, WzRect(valueX, y, valueW, lineH), c.text);
	// then " · " and the stars, where there's room
	const int starSize = std::max(8, m.smallIconSize * 3 / 4);
	const int separatorX = valueX + valueW + scaled(5);
	const int separatorW = separator.naturalWidth(skin);
	const int starsX = separatorX + separatorW + scaled(5);
	if (rank && starsX + 4 * (starSize + scaled(3)) <= right)
	{
		separator.drawLeft(skin, WzRect(separatorX, y, separatorW, lineH), c.text2);
		profileDrawRank(skin, rank.value(), starsX, y + (lineH - starSize) / 2, starSize);
	}
}
