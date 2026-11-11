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

#include "lobbycards.h"
#include "lobbymenus.h"
#include "lobbywidgets.h"

#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/netplay/netplay.h"
#include "wzmaplib/terrain_type.h"

#include "src/multiint.h"
#include "src/multilobbyactions.h"
#include "src/multiplay.h"
#include "src/multivote.h"
#include "src/titleui/menu/menulist.h"
#include "src/titleui/menu/menurow.h"

#include <algorithm>
#include <cmath>

// MARK: - The map card

static WzString tilesetName(int tileset)
{
	switch (static_cast<MAP_TILESET>(tileset))
	{
	case MAP_TILESET::ARIZONA: return WzString::fromUtf8(_("Arizona"));
	case MAP_TILESET::URBAN: return WzString::fromUtf8(_("Urban"));
	case MAP_TILESET::ROCKIES: return WzString::fromUtf8(_("Rockies"));
	}
	return WzString();
}

std::shared_ptr<LobbyMapCard> LobbyMapCard::make(const LobbyCardActions &actions)
{
	auto card = std::make_shared<LobbyMapCard>();
	card->initialize(actions);
	return card;
}

LobbyMapCard::~LobbyMapCard() = default;

void LobbyMapCard::initialize(const LobbyCardActions &newActions)
{
	actions = newActions;
	markers.fill(-2);
	unknownText.setText("?");
	changeButton = MenuButton::make(_("Change map"), MenuButtonKind::Secondary, MenuIcon::Map);
	changeButton->setOnClick([this](MenuControl &) {
		if (actions.changeMap)
		{
			widgScheduleTask(actions.changeMap);
		}
	});
	attach(changeButton);
}

void LobbyMapCard::setForm(Form value)
{
	if (currentForm != value)
	{
		currentForm = value;
		nameText.setRole(value == Form::Large ? MenuFont::Primary : MenuFont::RowValue);
		layOut();
	}
}

void LobbyMapCard::update(const LobbyView &view)
{
	std::array<int, MAX_PLAYERS> newMarkers;
	newMarkers.fill(-2);
	for (const LobbySlotView &row : view.players)
	{
		if (row.number == 0 || row.number > MAX_PLAYERS)
		{
			continue;
		}
		const bool taken = row.kind == LobbySlotKind::Human || row.kind == LobbySlotKind::AI;
		newMarkers[row.number - 1] = (taken && row.colour >= 0) ? row.colour : -1;
	}
	markers = newMarkers;

	const MultiLobbyMapPreview &preview = multiLobbyMapPreview();
	WzString detail = WzString::fromUtf8(astringf(ngettext("%d player", "%d players", view.mapPlayers), view.mapPlayers));
	if (preview.mapSize.x > 0 && preview.mapSize.y > 0)
	{
		detail += WzString::fromUtf8(astringf(" · %d × %d", preview.mapSize.x, preview.mapSize.y));
	}
	const WzString tileset = tilesetName(preview.tileset);
	if (!tileset.isEmpty())
	{
		detail += WzString::fromUtf8(" · ") + tileset;
	}
	const bool changed = shownName != view.mapName || shownDetail != detail || canChangeMap != view.canChangeMap;
	shownName = view.mapName;
	shownDetail = detail;
	canChangeMap = view.canChangeMap;
	if (changed)
	{
		nameText.setText(shownName);
		detailText.setText(shownDetail);
		layOut();
	}
}

void LobbyMapCard::refreshTexture()
{
	const MultiLobbyMapPreview &preview = multiLobbyMapPreview();
	textureGeneration = preview.generation;
	texture.reset();
	textureWidth = 0;
	textureHeight = 0;
	if (preview.image.width() == 0 || preview.image.height() == 0)
	{
		return;
	}
	iV_Image copy;
	if (!copy.duplicate(preview.image) || !copy.convert_to_rgba())
	{
		return;
	}
	textureWidth = copy.width();
	textureHeight = copy.height();
	texture.reset(gfx_api::context::get().loadTextureFromUncompressedImage(std::move(copy), gfx_api::texture_type::user_interface, "mem::lobby_map_preview"));
}

void LobbyMapCard::run(W_CONTEXT *)
{
	if (multiLobbyMapPreview().generation != textureGeneration)
	{
		refreshTexture();
	}
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
}

WzRect LobbyMapCard::pictureArea() const
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX;
	if (currentForm == Form::Thumbnail)
	{
		const int size = std::max(0, height() - pad * 2);
		return WzRect(pad, pad, size, size);
	}
	const int textHeight = changeButton->idealHeight() + pad;
	return WzRect(pad, pad, std::max(0, width() - pad * 2), std::max(0, height() - pad * 2 - textHeight));
}

WzRect LobbyMapCard::pictureRect(const WzRect &area) const
{
	const float w = static_cast<float>(textureWidth > 0 ? textureWidth : 1);
	const float h = static_cast<float>(textureHeight > 0 ? textureHeight : 1);
	const float scale = std::min(static_cast<float>(area.width()) / w, static_cast<float>(area.height()) / h);
	const int dw = static_cast<int>(w * scale);
	const int dh = static_cast<int>(h * scale);
	return WzRect(area.x() + (area.width() - dw) / 2, area.y() + (area.height() - dh) / 2, dw, dh);
}

void LobbyMapCard::layOut()
{
	const MenuSkin &skin = currentMenuSkin();
	skinGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX;
	changeButton->show(canChangeMap);

	// The button shows just its icon where its label would leave the map's name a letter or two (or doesn't fit)
	const WzRect area = pictureArea();
	const int left = area.right() + pad;
	changeButton->setLabel(WzString::fromUtf8(_("Change map")));
	changeButton->setTip(std::string());
	const int labelledW = changeButton->idealWidth();
	const int bh = changeButton->idealHeight();
	// (a thumbnail too short for the name, its details and the button under them: the button goes beside them)
	buttonBeside = currentForm == Form::Thumbnail
		&& nameText.lineSize(skin) + detailText.lineSize(skin) + m.gap / 2 + bh > area.height();
	const int nameKept = std::min(nameText.naturalWidth(skin), lobbyScaled(skin, 140));
	bool iconOnly = false;
	if (currentForm == Form::Large)
	{
		iconOnly = width() - pad * 2 - labelledW - m.gap < nameKept;
	}
	else if (buttonBeside)
	{
		iconOnly = width() - left - pad - labelledW - m.gap < nameKept;
	}
	else
	{
		iconOnly = labelledW > width() - left - pad;
	}
	if (iconOnly)
	{
		changeButton->setLabel(WzString());
		changeButton->setTip(_("Change map"));
	}
	const int bw = std::min(changeButton->idealWidth(), std::max(0, width() - pad * 2));
	if (buttonBeside)
	{
		changeButton->setGeometry(std::max(left, width() - pad - bw), (height() - bh) / 2, bw, bh);
		return;
	}
	if (currentForm == Form::Thumbnail)
	{
		changeButton->setGeometry(left, area.bottom() - bh, std::min(bw, std::max(0, width() - left - pad)), bh);
		return;
	}
	changeButton->setGeometry(width() - pad - bw, height() - pad - bh, bw, bh);
}

void LobbyMapCard::geometryChanged()
{
	layOut();
}

int32_t LobbyMapCard::idealHeight()
{
	const MenuSkin &skin = currentMenuSkin();
	if (currentForm == Form::Thumbnail)
	{
		return lobbyScaled(skin, 130) + skin.metrics().rowPadX * 2;
	}
	return lobbyScaled(skin, 420);
}

void LobbyMapCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	skin.drawCard(rect, MenuState());

	WzRect area = pictureArea();
	area = WzRect(rect.x() + area.x(), rect.y() + area.y(), area.width(), area.height());
	const WzRect picture = pictureRect(area);
	if (texture && picture.width() > 0 && picture.height() > 0)
	{
		iV_DrawTextureTinted(*texture, Vector2f(static_cast<float>(picture.x()), static_cast<float>(picture.y())), Vector2f(static_cast<float>(picture.width()), static_cast<float>(picture.height())), WZCOL_WHITE);
		const MultiLobbyMapPreview &preview = multiLobbyMapPreview();
		const int radius = std::max(lobbyScaled(skin, 4), std::min(picture.width() / 28, lobbyScaled(skin, 13)));
		for (size_t i = 0; i < MAX_PLAYERS; ++i)
		{
			const Vector2i start = preview.starts[i];
			if (markers[i] == -2 || start.x < 0 || start.y < 0)
			{
				continue;
			}
			const float cx = static_cast<float>(picture.x()) + static_cast<float>(start.x) * static_cast<float>(picture.width()) / static_cast<float>(textureWidth);
			const float cy = static_cast<float>(picture.y()) + static_cast<float>(start.y) * static_cast<float>(picture.height()) / static_cast<float>(textureHeight);
			UiBoxStyle dot;
			dot.corners = glm::vec4(static_cast<float>(radius));
			dot.fill = (markers[i] >= 0) ? pal_GetTeamColour(markers[i]) : c.wellSolid;
			dot.border = pal_RGBA(10, 12, 16, 255);
			dot.borderWidth = std::max(1.f, static_cast<float>(radius) / 4.f);
			const float r = static_cast<float>(radius);
			pie_DrawRoundedBox(cx - r, cy - r, cx + r, cy + r, dot);
		}
	}
	else
	{
		pie_UniTransBoxFill(area.left(), area.top(), area.right(), area.bottom(), c.wellSolid);
		unknownText.drawCentered(skin, area, c.label);
	}

	const int pad = m.rowPadX;
	const int nameHeight = nameText.lineSize(skin);
	const int detailHeight = detailText.lineSize(skin);
	if (currentForm == Form::Thumbnail)
	{
		const int left = area.right() + pad;
		const int right = (buttonBeside && canChangeMap) ? rect.x() + changeButton->x() - m.gap : rect.right() - pad;
		const int textWidth = std::max(0, right - left);
		// (beside the button: centered on the picture)
		const int top = buttonBeside ? area.y() + (area.height() - nameHeight - detailHeight) / 2 : area.y();
		nameText.drawLeft(skin, WzRect(left, top, textWidth, nameHeight), c.text);
		detailText.drawLeft(skin, WzRect(left, top + nameHeight, textWidth, detailHeight), c.text2);
		return;
	}
	const int textRight = canChangeMap ? rect.x() + changeButton->x() - m.gap : rect.right() - pad;
	const int textLeft = rect.x() + pad;
	const int bottom = rect.bottom() - pad;
	const int textWidth = std::max(0, textRight - textLeft);
	detailText.drawLeft(skin, WzRect(textLeft, bottom - detailHeight, textWidth, detailHeight), c.text2);
	nameText.drawLeft(skin, WzRect(textLeft, bottom - detailHeight - nameHeight, textWidth, nameHeight), c.text);
}

std::vector<std::pair<std::string, WzRect>> LobbyMapCard::parts() const
{
	std::vector<std::pair<std::string, WzRect>> result;
	const int sx = screenPosX();
	const int sy = screenPosY();
	const WzRect area = pictureArea();
	result.emplace_back("picture", WzRect(sx + area.x(), sy + area.y(), area.width(), area.height()));
	if (canChangeMap)
	{
		result.emplace_back("changeMap", WzRect(sx + changeButton->x(), sy + changeButton->y(), changeButton->width(), changeButton->height()));
	}
	return result;
}

// MARK: - LobbyValueLabel

std::shared_ptr<LobbyValueLabel> LobbyValueLabel::make()
{
	return std::make_shared<LobbyValueLabel>();
}

void LobbyValueLabel::setText(const WzString &value)
{
	text.setText(value);
}

int32_t LobbyValueLabel::idealWidth()
{
	const MenuSkin &skin = currentMenuSkin();
	return text.naturalWidth(skin) + (locked ? skin.metrics().smallIconSize + skin.metrics().gap / 2 : 0);
}

int32_t LobbyValueLabel::idealHeight()
{
	return text.lineSize(currentMenuSkin());
}

void LobbyValueLabel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	const int textWidth = std::min(text.naturalWidth(skin), rect.width());
	text.drawRight(skin, rect, c.text);
	if (locked)
	{
		const int size = skin.metrics().smallIconSize * 3 / 4;
		const int x = rect.right() - textWidth - skin.metrics().gap / 2 - size;
		skin.drawIcon(MenuIcon::Lock, WzRect(x, rect.y() + (rect.height() - size) / 2, size, size), c.text2);
	}
}

// MARK: - The rules cards

namespace
{

enum LobbyOptionKind
{
	OptionScavengers,
	OptionAlliances,
	OptionPower,
	OptionBases,
	OptionTechLevel,
};

WzString optionName(int kind, int value)
{
	switch (kind)
	{
	case OptionScavengers: return lobbyScavengersName(value);
	case OptionAlliances: return lobbyAlliancesName(value);
	case OptionPower: return lobbyPowerName(value);
	case OptionBases: return lobbyBasesName(value);
	case OptionTechLevel: return lobbyTechLevelName(value);
	}
	return WzString();
}

const LobbyOptionView &optionView(int kind, const LobbyView &view)
{
	switch (kind)
	{
	case OptionScavengers: return view.scavengers;
	case OptionAlliances: return view.alliances;
	case OptionPower: return view.power;
	case OptionBases: return view.bases;
	default: return view.techLevel;
	}
}

bool setOption(int kind, int value)
{
	switch (kind)
	{
	case OptionScavengers: return lobbySetScavengers(static_cast<uint8_t>(value));
	case OptionAlliances: return lobbySetAlliances(static_cast<uint8_t>(value));
	case OptionPower: return lobbySetPower(static_cast<uint32_t>(value));
	case OptionBases: return lobbySetBases(static_cast<uint8_t>(value));
	case OptionTechLevel: return lobbySetTechLevel(static_cast<uint32_t>(value));
	}
	return false;
}

WzString allianceHint(int value)
{
	switch (value)
	{
	case NO_ALLIANCES: return WzString::fromUtf8(_("Everyone for themselves."));
	case ALLIANCES: return WzString::fromUtf8(_("Players may make and break alliances during the game."));
	case ALLIANCES_TEAMS: return WzString::fromUtf8(_("Fixed teams at start. Allies share research."));
	case ALLIANCES_UNSHARED: return WzString::fromUtf8(_("Fixed teams at start. Each player researches alone."));
	}
	return WzString();
}

/// A section's label
class LobbySectionRow : public WIDGET
{
public:
	MenuText label{MenuFont::Eyebrow};
	int32_t idealHeight() override
	{
		const MenuSkin &skin = currentMenuSkin();
		return label.lineSize(skin) + skin.metrics().sectionGap;
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		const int h = label.lineSize(skin);
		label.drawLeft(skin, WzRect(rect.x() + m.rowPadX, rect.bottom() - h - m.sectionGap / 4, rect.width() - m.rowPadX * 2, h), skin.colors().label);
	}
};

}

namespace
{

/// A chip with just a gear (ex. the match options' menu)
class LobbyGearButton : public MenuControl
{
public:
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		const MenuState state = menuState();
		skin.drawChip(rect, state);
		const int size = skin.metrics().smallIconSize;
		const PIELIGHT colour = state.disabled ? skin.colors().label : (state.hover ? skin.colors().text : skin.colors().text2);
		skin.drawIcon(MenuIcon::Settings, WzRect(rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, size), colour);
		drawFocus(rect);
	}
	int32_t idealWidth() override { return currentMenuSkin().metrics().chipHeight; }
	int32_t idealHeight() override { return currentMenuSkin().metrics().chipHeight; }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }
};

}

std::shared_ptr<LobbyRulesCard> LobbyRulesCard::make(Part part, const LobbyCardActions &actions)
{
	auto card = std::make_shared<LobbyRulesCard>();
	card->initialize(part, actions);
	return card;
}

std::weak_ptr<LobbyRulesCard> LobbyRulesCard::weakSelf()
{
	return std::static_pointer_cast<LobbyRulesCard>(shared_from_this());
}

void LobbyRulesCard::initialize(Part newPart, const LobbyCardActions &newActions)
{
	part = newPart;
	actions = newActions;
	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);
	if (part != Part::Setup)
	{
		headerTitle.setText(_("Match options"));
		gearButton = std::make_shared<LobbyGearButton>();
		gearButton->setTip(_("Match options"));
		auto weak = weakSelf();
		gearButton->setOnClick([weak](MenuControl &anchor) {
			if (auto self = weak.lock())
			{
				self->openMatchOptions(anchor);
			}
		});
		gearButton->hide();
		attach(gearButton);
	}
}

int LobbyRulesCard::headerHeight() const
{
	if (part == Part::Setup)
	{
		return 0;
	}
	const MenuSkin &skin = currentMenuSkin();
	return titleHeight() + (tightTitle ? lobbyScaled(skin, 6) : lobbyScaled(skin, 18) / 2);
}

int LobbyRulesCard::titleHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	if (tightTitle)
	{
		// (before hosting there are no tabs to line up with: the title sits just over the card)
		const int gear = (gearButton && gearButton->visible()) ? gearButton->idealHeight() : 0;
		return std::max(iV_GetTextLineSize(skin.font(MenuFont::Eyebrow)), gear);
	}
	// (as tall as the label over the players, so the card starts level with their list)
	return std::max(skin.metrics().tabHeight, skin.metrics().chipHeight);
}

bool LobbyRulesCard::shows(Part part, const LobbyView &view)
{
	if (part == Part::Setup)
	{
		return view.mode == LobbyMode::Setup || view.mode == LobbyMode::Host;
	}
	return true;
}

void LobbyRulesCard::geometryChanged()
{
	const MenuSkin &skin = currentMenuSkin();
	const int pad = skin.metrics().rowPadX / 3;
	const int header = headerHeight();
	list->setGeometry(0, header + pad, width(), std::max(0, height() - header - pad * 2));
	if (gearButton)
	{
		const int size = gearButton->idealHeight();
		gearButton->setGeometry(width() - size, (titleHeight() - size) / 2, size, size);
	}
	laidOutHeader = header;
	fitControls();
}

void LobbyRulesCard::chooseBlindMode(size_t index)
{
	if (!actions.setBlindMode)
	{
		return;
	}
	// (A simple lobby is set only by an autohost config: switching modes keeps it)
	const bool simple = isBlindSimpleLobby(shown.blindMode);
	const BLIND_MODE modes[] = {BLIND_MODE::NONE, simple ? BLIND_MODE::BLIND_LOBBY_SIMPLE_LOBBY : BLIND_MODE::BLIND_LOBBY, simple ? BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY : BLIND_MODE::BLIND_GAME};
	actions.setBlindMode(modes[std::min<size_t>(index, 2)]);
}

static size_t blindModeIndex(BLIND_MODE mode)
{
	if (mode == BLIND_MODE::NONE)
	{
		return 0;
	}
	return (mode == BLIND_MODE::BLIND_GAME || mode == BLIND_MODE::BLIND_GAME_SIMPLE_LOBBY) ? 2 : 1;
}

/// The host role and blind mode in a line (ex. "Spectator host, blind game")
static WzString advancedHostingSummary(const LobbyView &view)
{
	static const char *const player[] = {N_("Player host, no blind mode"), N_("Player host, blind lobby"), N_("Player host, blind game")};
	static const char *const spectator[] = {N_("Spectator host, no blind mode"), N_("Spectator host, blind lobby"), N_("Spectator host, blind game")};
	const size_t index = blindModeIndex(view.blindMode);
	return WzString::fromUtf8(_(view.spectatorHost ? spectator[index] : player[index]));
}

bool LobbyRulesCard::openAdvancedHosting()
{
	if (!advancedEdit || !visible())
	{
		return false;
	}
	openAdvancedHosting(*advancedEdit);
	return true;
}

void LobbyRulesCard::openAdvancedHosting(WIDGET &anchor)
{
	auto menu = LobbyMenu::make(420);
	menu->addHeader(WzString::fromUtf8(_("Advanced hosting")), WzString(), MenuTone::Accent, WzString::fromUtf8(_("Fixed once hosting starts")));
	auto weak = weakSelf();
	advancedRoleBar = menu->addChoices(WzString::fromUtf8(_("Host role")), WzString(), {WzString::fromUtf8(_("Player")), WzString::fromUtf8(_("Spectator"))}, shown.spectatorHost ? 1 : 0, [weak](size_t index) {
		auto self = weak.lock();
		if (self && self->actions.setHostRole)
		{
			self->actions.setHostRole(index == 1);
		}
	});
	advancedBlindBar = menu->addChoices(WzString::fromUtf8(_("Blind mode")), WzString(), {lobbyBlindModeName(BLIND_MODE::NONE), lobbyBlindModeName(BLIND_MODE::BLIND_LOBBY), lobbyBlindModeName(BLIND_MODE::BLIND_GAME)}, blindModeIndex(shown.blindMode), [weak](size_t index) {
		if (auto self = weak.lock())
		{
			self->chooseBlindMode(index);
		}
	}, shown.canChangeBlindMode);
	menu->addParagraph(WzString::fromUtf8(_("Blind lobby hides player names from everyone but you until the game starts, and Blind game until it ends. Players get codenames (Alpha, Beta...). Blind mode needs you to host as a spectator.")));
	menu->open(anchor);
}

void LobbyRulesCard::fitControls()
{
	// Segments that would be cut short give way to their menu
	for (OptionRow &entry : options)
	{
		if (!entry.bar || !entry.chip)
		{
			continue;
		}
		const bool barFits = entry.bar->idealWidth() <= entry.row->width() / 2;
		if (barFits != entry.barShown)
		{
			entry.barShown = barFits;
			entry.row->setAccessory(barFits ? std::static_pointer_cast<WIDGET>(entry.bar) : std::static_pointer_cast<WIDGET>(entry.chip));
		}
	}
}

int32_t LobbyRulesCard::idealHeight()
{
	return headerHeight() + list->idealHeight() + currentMenuSkin().metrics().rowPadX * 2 / 3;
}

void LobbyRulesCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	const int header = headerHeight();
	if (header > 0)
	{
		// The title over the card, drawn like the players' label
		const int titleH = titleHeight();
		const int titleW = std::max(0, rect.width() - skin.metrics().rowPadX / 2 - (gearButton && gearButton->visible() ? gearButton->width() + skin.metrics().gap : 0));
		headerTitle.drawLeft(skin, WzRect(rect.x() + skin.metrics().rowPadX / 2, rect.y(), titleW, titleH), skin.colors().label);
	}
	skin.drawCard(WzRect(rect.x(), rect.y() + header, rect.width(), std::max(0, rect.height() - header)), MenuState());
}

std::shared_ptr<MenuRow> LobbyRulesCard::addRow(const WzString &label, const std::shared_ptr<WIDGET> &control)
{
	auto row = MenuRow::make(label);
	// A label in the body font and second text color, beside its value in the bold text color
	row->setTitleFont(MenuFont::Body);
	row->setTitleMuted(true);
	if (control)
	{
		row->setAccessory(control);
	}
	row->setDivider(true);
	list->addItem(row);
	return row;
}

static std::string rowsKey(LobbyRulesCard::Part part, const LobbyView &view)
{
	std::string key;
	auto add = [&key](bool value) { key.push_back(value ? '1' : '0'); };
	key.push_back(static_cast<char>('0' + static_cast<int>(part)));
	key.push_back(static_cast<char>('0' + static_cast<int>(view.mode)));
	add(view.canEditGameName);
	add(view.canEditPassword);
	add(view.canChangeHostRole);
	for (const LobbyOptionView *option : {&view.scavengers, &view.alliances, &view.power, &view.bases, &view.techLevel})
	{
		add(option->canChange);
		add(option->shown);
	}
	add(view.canChangeLimits);
	add(view.canChangeHostOptions);
	return key;
}

void LobbyRulesCard::update(const LobbyView &view)
{
	tightTitle = view.mode == LobbyMode::Setup && view.players.empty();
	const std::string key = rowsKey(part, view);
	if (key != builtFor)
	{
		builtFor = key;
		rebuild(view);
		fitControls();
	}
	refresh(view);
	if (headerHeight() != laidOutHeader)
	{
		geometryChanged();
	}
}

void LobbyRulesCard::rebuild(const LobbyView &view)
{
	list->clear();
	nameField.reset();
	passwordField.reset();
	advancedRow.reset();
	advancedEdit.reset();
	options.clear();
	limitsChip.reset();
	limitsValue.reset();
	auto weak = weakSelf();

	if ((part == Part::Setup || part == Part::Both) && shows(Part::Setup, view))
	{
		nameField = LobbyTextField::make(_("Game name"), nonstd::nullopt, static_cast<int>(sizeof(game.name)) - 1);
		nameField->setLocked(!view.canEditGameName);
		nameField->setOnCommit([weak](LobbyTextField &field, const WzString &text) {
			if (!lobbySetGameName(text.toUtf8().c_str()))
			{
				field.setText(WzString::fromUtf8(game.name));
			}
		}, true);
		addRow(_("Game name"), nameField);

		passwordField = LobbyTextField::make(_("None"), MenuIcon::Lock, static_cast<int>(sizeof(NetPlay.gamePassword)) - 1);
		passwordField->setLocked(!view.canEditPassword);
		passwordField->setOnCommit([](LobbyTextField &, const WzString &text) {
			lobbySetPassword(text.toUtf8().c_str());
		}, true);
		addRow(_("Password"), passwordField);

		if (view.canChangeHostOptions)
		{
			auto chip = MenuChip::make(WzString::fromUtf8(_("Edit")), false);
			chip->setOnClick([weak](MenuControl &) {
				auto self = weak.lock();
				if (self && self->actions.openHostOptions)
				{
					widgScheduleTask(self->actions.openHostOptions);
				}
			});
			auto row = addRow(_("Lobby options"), chip);
			row->setSubtitle(_("Who may join, locks and timeouts"));
		}

		// The host role and blind mode in one row, with their popover (fixed once hosting starts)
		if (view.canChangeHostRole)
		{
			advancedEdit = MenuChip::make(WzString::fromUtf8(_("Edit")), false);
			advancedEdit->setOnClick([weak](MenuControl &anchor) {
				if (auto self = weak.lock())
				{
					self->openAdvancedHosting(anchor);
				}
			});
			advancedRow = addRow(_("Advanced hosting"), advancedEdit);
			advancedRow->setSubtitle(advancedHostingSummary(view));
		}
	}

	if (part == Part::Options || part == Part::Both)
	{
		if (part == Part::Both && shows(Part::Setup, view))
		{
			auto section = std::make_shared<LobbySectionRow>();
			section->label.setText(_("Rules"));
			list->addItem(section);
		}
		addOption(OptionScavengers, _("Scavengers"), {NO_SCAVENGERS, SCAVENGERS, ULTIMATE_SCAVENGERS}, view, false);
		addOption(OptionBases, _("Bases"), {CAMP_CLEAN, CAMP_BASE, CAMP_WALLS}, view, false);
		addOption(OptionPower, _("Power"), {LEV_LOW, LEV_MED, LEV_HI}, view, false);
		addOption(OptionTechLevel, _("Technology"), {TECH_1, TECH_2, TECH_3, TECH_4}, view, false);
		addOption(OptionAlliances, _("Alliances"), {NO_ALLIANCES, ALLIANCES, ALLIANCES_TEAMS, ALLIANCES_UNSHARED}, view, true);
		addLimits(view);
		addMatchOptions(view);
		// (the title over the card names the setup too when it shows first)
		headerTitle.setText((part == Part::Both && shows(Part::Setup, view)) ? _("Game and rules") : _("Match options"));
	}
	if (list->numItems() > 0)
	{
		if (auto last = std::dynamic_pointer_cast<MenuRow>(list->getItemAtIdx(list->numItems() - 1)))
		{
			last->setDivider(false);
		}
	}
}

void LobbyRulesCard::addOption(int kind, const WzString &label, const std::vector<int> &values, const LobbyView &view, bool asMenu)
{
	const LobbyOptionView &option = optionView(kind, view);
	if (!option.shown)
	{
		return;
	}
	OptionRow entry;
	entry.kind = kind;
	entry.values = values;
	const size_t index = options.size();
	auto weak = weakSelf();
	std::shared_ptr<WIDGET> control;
	if (option.canChange)
	{
		entry.chip = MenuChip::make(WzString(), false);
		entry.chip->setOpensMenu(true);
		entry.chip->setOnClick([weak, index](MenuControl &chip) {
			if (auto self = weak.lock())
			{
				self->openValues(index, chip);
			}
		});
		control = entry.chip;
	}
	if (option.canChange && !asMenu)
	{
		std::vector<WzString> labels;
		for (int value : values)
		{
			labels.push_back(optionName(kind, value));
		}
		entry.bar = MenuChoiceBar::makeSegments(labels);
		entry.bar->setOnChange([kind, values](MenuChoiceBar &, size_t chosen) {
			if (chosen < values.size())
			{
				setOption(kind, values[chosen]);
			}
		});
		control = entry.bar;
	}
	else if (!option.canChange)
	{
		entry.value = LobbyValueLabel::make();
		control = entry.value;
	}
	entry.row = addRow(label, control);
	options.push_back(entry);
}

void LobbyRulesCard::addLimits(const LobbyView &view)
{
	std::shared_ptr<WIDGET> control;
	if (view.canChangeLimits)
	{
		limitsChip = MenuChip::make(WzString(), false);
		limitsChip->setOpensMenu(true);
		auto weak = weakSelf();
		limitsChip->setOnClick([weak](MenuControl &) {
			auto self = weak.lock();
			if (self && self->actions.openLimits)
			{
				widgScheduleTask(self->actions.openLimits);
			}
		});
		control = limitsChip;
	}
	else
	{
		limitsValue = LobbyValueLabel::make();
		control = limitsValue;
	}
	auto row = addRow(_("Limits"), control);
	if (!view.canChangeLimits)
	{
		// Others see the changed limits listed in the chat
		auto weak = weakSelf();
		row->setOnClick([weak](MenuControl &) {
			auto self = weak.lock();
			if (self && self->actions.openLimits)
			{
				widgScheduleTask(self->actions.openLimits);
			}
		});
	}
}

void LobbyRulesCard::addMatchOptions(const LobbyView &view)
{
	const bool randomize = static_cast<bool>(LobbyRules::canChangeOption(currentLobbyRulesState(), LobbyRules::Option::Randomize)) && lobbyTestView() == nullptr;
	if (gearButton)
	{
		gearButton->show(randomize);
	}
}

void LobbyRulesCard::openValues(size_t index, WIDGET &anchor)
{
	if (index >= options.size())
	{
		return;
	}
	const OptionRow &entry = options[index];
	const LobbyOptionView &option = optionView(entry.kind, shown);
	const bool described = entry.kind == OptionAlliances;
	auto menu = LobbyMenu::make(described ? 400 : 340);
	menu->addHeader(entry.row->getTip().empty() ? optionName(entry.kind, option.value) : WzString::fromUtf8(entry.row->getTip()));
	for (int value : entry.values)
	{
		const int kind = entry.kind;
		auto choose = [kind, value]() {
			setOption(kind, value);
		};
		if (described)
		{
			menu->addChoice(optionName(kind, value), allianceHint(value), value == option.value, choose);
		}
		else
		{
			menu->addPick(optionName(kind, value), WzString(), value == option.value, choose);
		}
	}
	menu->open(anchor);
}

void LobbyRulesCard::openMatchOptions(WIDGET &anchor)
{
	auto menu = LobbyMenu::make(320);
	menu->addHeader(WzString::fromUtf8(_("Match options")));
	if (LobbyRules::canChangeOption(currentLobbyRulesState(), LobbyRules::Option::Randomize))
	{
		menu->addAction(MenuIcon::Shuffle, WzString::fromUtf8(_("Randomize options")), WzString(), []() {
			multiLobbyRandomizeOptions();
		});
	}
	menu->open(anchor);
}

void LobbyRulesCard::refresh(const LobbyView &view)
{
	shown = view;
	if (nameField)
	{
		nameField->setText(view.gameName);
	}
	if (passwordField)
	{
		passwordField->setText((view.passwordSet && lobbyTestView() == nullptr) ? WzString::fromUtf8(NetPlay.gamePassword) : WzString());
	}
	if (advancedRow)
	{
		advancedRow->setSubtitle(advancedHostingSummary(view));
	}
	if (auto bar = advancedRoleBar.lock())
	{
		bar->setSelectedIndex(view.spectatorHost ? 1 : 0);
	}
	if (auto bar = advancedBlindBar.lock())
	{
		bar->setSelectedIndex(blindModeIndex(view.blindMode));
		bar->setDisabled(!view.canChangeBlindMode);
	}

	for (OptionRow &entry : options)
	{
		const LobbyOptionView &option = optionView(entry.kind, view);
		const WzString name = optionName(entry.kind, option.value);
		if (entry.bar)
		{
			const auto it = std::find(entry.values.begin(), entry.values.end(), option.value);
			if (it != entry.values.end())
			{
				entry.bar->setSelectedIndex(static_cast<size_t>(it - entry.values.begin()));
			}
		}
		if (entry.chip)
		{
			entry.chip->setLabel(name);
		}
		if (entry.value)
		{
			entry.value->setText(name);
		}
	}

	const WzString limits = (view.customLimits == 0) ? WzString::fromUtf8(_("Default"))
		: WzString::fromUtf8(astringf(ngettext("%d changed", "%d changed", view.customLimits), view.customLimits));
	if (limitsChip)
	{
		limitsChip->setLabel(limits);
	}
	if (limitsValue)
	{
		limitsValue->setText(limits);
	}
}
