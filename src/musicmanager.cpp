// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2020-2026  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/*
 * musicmanager.cpp
 *
 * This is the Music Manager screen.
 */

#include "musicmanager.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/sound/cdaudio.h"
#include "lib/sound/mixer.h"
#include "lib/sound/playlist.h"
#include "lib/widget/paragraph.h"
#include "lib/widget/scrollablelist.h"

#include "hud/hudwindow.h"
#include "titleui/campaign/playwidgets.h"
#include "titleui/menu/menulist.h"
#include "titleui/menu/menuwidgets.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

// MARK: - Sizes

/// A design size (in UI pixels at the Regular size) at the skin's size
static int musicPx(const MenuSkin &skin, int value)
{
	return static_cast<int>(std::lround(static_cast<float>(value) * skin.metrics().scale));
}

/// The mode columns' width, each
static int musicModeColumnWidth(const MenuSkin &skin)
{
	return musicPx(skin, 48);
}

/// Inside the left and right edges of the column header, the album banners and the track rows
static int musicRowPad(const MenuSkin &skin)
{
	return musicPx(skin, 10);
}

/// A mode column's rectangle in a row `rowWidth` wide (in the row's coordinates): the columns end at the row's right
/// padding, so they line up from the column header down
static WzRect musicModeColumnRect(const MenuSkin &skin, int rowWidth, int rowHeight, size_t mode)
{
	const int columnW = musicModeColumnWidth(skin);
	const int right = rowWidth - musicRowPad(skin);
	return WzRect(right - static_cast<int>(NUM_MUSICGAMEMODES - mode) * columnW, 0, columnW, rowHeight);
}

static int musicCheckboxSize(const MenuSkin &skin)
{
	return musicPx(skin, skin.id() == MenuSkinId::Classic ? 17 : 18);
}

static void musicPlayClickSound()
{
	if (auto callback = WidgGetAudioCallback())
	{
		callback(WidgGetClickedAudioID());
	}
}

static const MenuIcon MUSIC_MODE_ICONS[NUM_MUSICGAMEMODES] = {
	MenuIcon::Campaign, MenuIcon::Challenges, MenuIcon::Skirmish, MenuIcon::Multiplayer,
};

static WzString musicJoin(const std::vector<WzString> &parts)
{
	WzString result;
	for (const auto &part : parts)
	{
		if (part.isEmpty())
		{
			continue;
		}
		if (!result.isEmpty())
		{
			result.append(WzString::fromUtf8(" \xC2\xB7 "));
		}
		result.append(part);
	}
	return result;
}

// MARK: - The screen's shared state

/// What the rows, the column header and the player bar share: the game's mode, the keyboard's column, the covers
struct MusicManagerState
{
	bool ingame = false;
	MusicGameMode mode = MusicGameMode::MENUS; ///< over a game, the game's mode (only its column can change)
	size_t focusColumn = 0;                     ///< 0 the row itself, 1 to 4 a mode's checkbox
	std::shared_ptr<const WZ_TRACK> current;    ///< the track playing (or paused), if any
	bool paused = false;
	std::map<std::string, PlayImage> covers;    ///< by file name

	/// Whether a mode's checkboxes are locked (over a game, every mode but the game's)
	bool locked(size_t column) const
	{
		return ingame && mode != MusicGameMode::MENUS && static_cast<int>(column) != static_cast<int>(mode);
	}
	/// An album's cover, loaded the first time it's asked for (nullptr if it has none, or it can't be read)
	const PlayImage *cover(const std::shared_ptr<const WZ_ALBUM> &album)
	{
		if (!album || album->album_cover_filename.empty())
		{
			return nullptr;
		}
		auto it = covers.find(album->album_cover_filename);
		if (it == covers.end())
		{
			it = covers.emplace(album->album_cover_filename, playLoadImageFile(album->album_cover_filename.c_str())).first;
		}
		return it->second.valid() ? &it->second : nullptr;
	}
	/// The column the keyboard moves to from `column`, `direction` 1 right or -1 left (the same if there's none)
	size_t nextColumn(size_t column, int direction) const
	{
		for (int next = static_cast<int>(column) + direction; next >= 0 && next <= static_cast<int>(NUM_MUSICGAMEMODES); next += direction)
		{
			if (next == 0 || !locked(static_cast<size_t>(next - 1)))
			{
				return static_cast<size_t>(next);
			}
		}
		return column;
	}
};

/// A mode's checkbox: off (0), on (1) or partly on (2, an album with some of its tracks on). The Classic skin draws the
/// original tick box
static void musicDrawCheckbox(MenuSkin &skin, const WzRect &cell, int value, const MenuState &state)
{
	const int size = musicCheckboxSize(skin);
	const WzRect box(cell.x() + (cell.width() - size) / 2, cell.y() + (cell.height() - size) / 2, size, size);
	const MenuColors &c = skin.colors();
	const int inset = std::max(2, size / 5);
	const WzRect mark(box.x() + inset, box.y() + inset, size - 2 * inset, size - 2 * inset);
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawToggle(box, value == 1 ? 1.f : 0.f, state);
		if (value == 2)
		{
			skin.drawIcon(MenuIcon::Minus, mark, state.disabled ? c.label : c.text);
		}
		return;
	}
	UiBoxStyle style = skin.shape(MenuShapeKind::Card, static_cast<float>(size), static_cast<float>(size));
	style.borderWidth = skin.metrics().borderWidth;
	PIELIGHT markColour = c.onAccent;
	if (value == 1)
	{
		style.fill = c.accent;
		style.border = c.accent;
	}
	else if (value == 2)
	{
		style.fill = c.lit;
		style.border = c.litBorder;
		markColour = c.accentText;
	}
	else
	{
		style.fill = c.wellSolid;
		style.border = state.hover ? c.text2 : c.panelBorder;
	}
	if (state.disabled)
	{
		style.fill = menuWithAlpha(style.fill, static_cast<uint8_t>(style.fill.byte.a * 3 / 10));
		style.border = menuWithAlpha(style.border, static_cast<uint8_t>(style.border.byte.a * 3 / 10));
		markColour = menuWithAlpha(markColour, static_cast<uint8_t>(markColour.byte.a * 3 / 10));
	}
	pie_DrawRoundedBox(static_cast<float>(box.left()), static_cast<float>(box.top()), static_cast<float>(box.right()), static_cast<float>(box.bottom()), style);
	if (value != 0)
	{
		skin.drawIcon(value == 1 ? MenuIcon::Check : MenuIcon::Minus, mark, markColour);
	}
}

// MARK: - A row with mode columns

/// A list item with a checkbox in each mode's column at its right, and its own action at the left (column 0). Left and
/// Right move the keyboard between its columns (the column is shared by every row, so Up and Down keep it)
class MusicColumnsRow : public MenuControl
{
public:
	explicit MusicColumnsRow(const std::shared_ptr<MusicManagerState> &sharedState) : state(sharedState) {}

	bool handleKey(MenuKey key) override;
	void activate() override;
	void clicked(W_CONTEXT *psContext, WIDGET_KEY key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	/// The checkboxes' rectangles on the screen
	std::vector<WzRect> screenCells();

protected:
	/// The column (0 the row's own action, 1 to 4 a mode) at a point in its own coordinates
	size_t columnAt(int localX, int localY);
	/// The column under the pointer while it's over the row, else none
	nonstd::optional<size_t> hoverColumn();
	/// The rectangle the row's columns sit in (its own height, less any space over it)
	virtual WzRect columnsArea() { return WzRect(0, 0, width(), height()); }
	virtual void activateRow() = 0;
	virtual void toggleMode(size_t mode) = 0;
	/// The checkbox's state, for musicDrawCheckbox
	virtual int modeValue(size_t mode) = 0;
	/// Draws the checkboxes, and the focus ring on the focused column
	void drawColumns(MenuSkin &skin, const WzRect &area, const WzRect &rowArea);
	void activateColumn(size_t column);

	std::shared_ptr<MusicManagerState> state;
	nonstd::optional<size_t> pressedColumn;
};

size_t MusicColumnsRow::columnAt(int localX, int localY)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect area = columnsArea();
	for (size_t mode = 0; mode < NUM_MUSICGAMEMODES; ++mode)
	{
		const WzRect cell = musicModeColumnRect(skin, area.width(), area.height(), mode);
		if (localX >= area.x() + cell.left() && localX < area.x() + cell.right() && localY >= area.top() && localY < area.bottom())
		{
			return mode + 1;
		}
	}
	return 0;
}

std::vector<WzRect> MusicColumnsRow::screenCells()
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect area = columnsArea();
	const int size = musicCheckboxSize(skin);
	std::vector<WzRect> result;
	for (size_t mode = 0; mode < NUM_MUSICGAMEMODES; ++mode)
	{
		const WzRect cell = musicModeColumnRect(skin, area.width(), area.height(), mode);
		result.emplace_back(screenPosX() + area.x() + cell.x() + (cell.width() - size) / 2, screenPosY() + area.y() + cell.y() + (cell.height() - size) / 2, size, size);
	}
	return result;
}

nonstd::optional<size_t> MusicColumnsRow::hoverColumn()
{
	if (!hover)
	{
		return nonstd::nullopt;
	}
	return columnAt(mouseX() - screenPosX(), mouseY() - screenPosY());
}

bool MusicColumnsRow::handleKey(MenuKey key)
{
	if (key == MenuKey::Left || key == MenuKey::Right)
	{
		state->focusColumn = state->nextColumn(state->focusColumn, key == MenuKey::Right ? 1 : -1);
		return true;
	}
	return MenuControl::handleKey(key);
}

void MusicColumnsRow::activate()
{
	size_t column = state->focusColumn;
	if (column > 0 && state->locked(column - 1))
	{
		column = 0;
	}
	activateColumn(column);
}

void MusicColumnsRow::activateColumn(size_t column)
{
	if (disabled)
	{
		return;
	}
	auto self = shared_from_this();
	if (column == 0)
	{
		activateRow();
		return;
	}
	if (state->locked(column - 1))
	{
		return;
	}
	musicPlayClickSound();
	toggleMode(column - 1);
}

void MusicColumnsRow::clicked(W_CONTEXT *psContext, WIDGET_KEY key)
{
	MenuControl::clicked(psContext, key);
	pressedColumn = pressed ? nonstd::optional<size_t>(columnAt(mouseX() - screenPosX(), mouseY() - screenPosY())) : nonstd::nullopt;
}

void MusicColumnsRow::released(W_CONTEXT *, WIDGET_KEY key)
{
	if (!pressed || key != WKEY_PRIMARY)
	{
		return;
	}
	pressed = false;
	const size_t column = columnAt(mouseX() - screenPosX(), mouseY() - screenPosY());
	if (pressedColumn.has_value() && pressedColumn.value() == column)
	{
		activateColumn(column);
	}
	pressedColumn.reset();
}

void MusicColumnsRow::drawColumns(MenuSkin &skin, const WzRect &area, const WzRect &rowArea)
{
	const auto hovered = hoverColumn();
	for (size_t mode = 0; mode < NUM_MUSICGAMEMODES; ++mode)
	{
		const WzRect cell = musicModeColumnRect(skin, area.width(), area.height(), mode);
		const WzRect screenCell(area.x() + cell.x(), area.y() + cell.y(), cell.width(), cell.height());
		MenuState boxState;
		boxState.disabled = state->locked(mode);
		boxState.hover = hovered.has_value() && hovered.value() == mode + 1;
		musicDrawCheckbox(skin, screenCell, modeValue(mode), boxState);
		if (focused && state->focusColumn == mode + 1 && !boxState.disabled)
		{
			const int size = musicCheckboxSize(skin) + musicPx(skin, 8);
			skin.drawFocusRing(WzRect(screenCell.x() + (screenCell.width() - size) / 2, screenCell.y() + (screenCell.height() - size) / 2, size, size), MenuShapeKind::Card);
		}
	}
	if (focused && (state->focusColumn == 0 || state->locked(state->focusColumn - 1)))
	{
		const MenuMetrics &m = skin.metrics();
		const int inset = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
		skin.drawFocusRing(WzRect(rowArea.x() + inset, rowArea.y() + inset, rowArea.width() - 2 * inset, rowArea.height() - 2 * inset), MenuShapeKind::Row);
	}
}

// MARK: - A track

class MusicTrackRow : public MusicColumnsRow
{
public:
	MusicTrackRow(const std::shared_ptr<MusicManagerState> &sharedState, const std::shared_ptr<const WZ_TRACK> &rowTrack, size_t number)
		: MusicColumnsRow(sharedState)
		, track(rowTrack)
	{
		numberText.setText(WzString::number(static_cast<int>(number)));
		title.setText(WzString::fromUtf8(rowTrack->title));
	}

	void display(int xOffset, int yOffset) override;
	int32_t idealHeight() override { return currentMenuSkin().metrics().rowHeightOneLine; }
	std::string getTip() override;
	const WzString &getTitle() const { return title.getText(); }

protected:
	void activateRow() override;
	void toggleMode(size_t mode) override;
	int modeValue(size_t mode) override;

private:
	std::shared_ptr<const WZ_TRACK> track;
	MenuText numberText{MenuFont::Small};
	MenuText title{MenuFont::BodyBold};
};

void MusicTrackRow::activateRow()
{
	if (state->current == track)
	{
		return;
	}
	musicPlayClickSound();
	cdAudio_PlaySpecificTrack(track);
}

void MusicTrackRow::toggleMode(size_t mode)
{
	const MusicGameMode musicMode = static_cast<MusicGameMode>(mode);
	PlayList_SetTrackMusicMode(track, musicMode, !PlayList_IsTrackEnabledForMusicMode(track, musicMode));
}

int MusicTrackRow::modeValue(size_t mode)
{
	return PlayList_IsTrackEnabledForMusicMode(track, static_cast<MusicGameMode>(mode)) ? 1 : 0;
}

std::string MusicTrackRow::getTip()
{
	const auto column = hoverColumn();
	if (column.has_value() && column.value() > 0)
	{
		return to_string(static_cast<MusicGameMode>(column.value() - 1));
	}
	return title.truncated() ? title.getText().toUtf8() : std::string();
}

void MusicTrackRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	const bool playing = state->current == track;
	const auto hovered = hoverColumn();

	const int pad = musicRowPad(skin);
	const WzRect firstCell = musicModeColumnRect(skin, rect.width(), rect.height(), 0);
	// The row's own part (up to the mode columns) lights under the pointer, and while its track plays
	const WzRect rowArea(rect.x(), rect.y(), firstCell.left(), rect.height());
	MenuState rowState;
	rowState.hover = hovered.has_value() && hovered.value() == 0;
	rowState.pressed = pressed && rowState.hover;
	rowState.selected = playing;
	skin.drawRow(playing ? rect : rowArea, rowState, false);

	const int numberW = musicPx(skin, 22);
	const WzRect numberRect(rect.x() + pad, rect.y(), numberW, rect.height());
	if (playing)
	{
		const int size = m.smallIconSize;
		skin.drawIcon(MenuIcon::Equalizer, WzRect(numberRect.x() + (numberW - size) / 2, rect.y() + (rect.height() - size) / 2, size, size), state->paused ? c.label : c.accentText);
	}
	else
	{
		numberText.drawCentered(skin, numberRect, c.label);
	}
	const int titleX = numberRect.right() + musicPx(skin, 10);
	const int titleRight = rect.x() + firstCell.left() - m.rowGap;
	title.drawLeft(skin, WzRect(titleX, rect.y(), std::max(0, titleRight - titleX), rect.height()), playing ? c.text : skin.rowTextColor(rowState));

	drawColumns(skin, rect, rowArea);
}

// MARK: - An album

class MusicAlbumBanner : public MusicColumnsRow
{
public:
	typedef std::function<void (MusicAlbumBanner &, bool open)> OnFold;

	MusicAlbumBanner(const std::shared_ptr<MusicManagerState> &sharedState, const std::shared_ptr<const WZ_ALBUM> &bannerAlbum, const std::vector<std::shared_ptr<const WZ_TRACK>> &albumTracks);

	void setOnFold(const OnFold &handler) { onFold = handler; }
	bool isOpen() const { return open; }
	/// Shows or hides its tracks
	void setOpen(bool value);
	const WzString &getTitle() const { return title.getText(); }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealHeight() override;
	std::string getTip() override;

protected:
	WzRect columnsArea() override;
	void activateRow() override;
	void toggleMode(size_t mode) override;
	int modeValue(size_t mode) override;

private:
	int topGap(const MenuSkin &skin) const { return musicPx(skin, 10); }
	int coverSize(const MenuSkin &skin) const { return musicPx(skin, 56); }
	/// Where the text starts, from the row's left edge
	int textLeft(const MenuSkin &skin) const;
	/// Lays the description out in two lines for the text's width (the second cut with an ellipsis)
	void layOutDescription();

	std::shared_ptr<const WZ_ALBUM> album;
	std::vector<std::shared_ptr<const WZ_TRACK>> tracks;
	MenuText title{MenuFont::RowValue};
	MenuText meta{MenuFont::RowSub};
	MenuText descriptionLines[2] = {MenuText(MenuFont::Small), MenuText(MenuFont::Small)};
	WzString description;
	bool descriptionCut = false;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
	bool open = true;
	OnFold onFold;
};

MusicAlbumBanner::MusicAlbumBanner(const std::shared_ptr<MusicManagerState> &sharedState, const std::shared_ptr<const WZ_ALBUM> &bannerAlbum, const std::vector<std::shared_ptr<const WZ_TRACK>> &albumTracks)
	: MusicColumnsRow(sharedState)
	, album(bannerAlbum)
	, tracks(albumTracks)
{
	title.setText(WzString::fromUtf8(album->title));
	const WzString count = WzString::fromUtf8(astringf(ngettext("%u track", "%u tracks", static_cast<unsigned long>(tracks.size())), static_cast<unsigned int>(tracks.size())));
	meta.setText(musicJoin({WzString::fromUtf8(album->date), count, WzString::fromUtf8(album->author)}));
	description = WzString::fromUtf8(album->description).trimmed();
}

int MusicAlbumBanner::textLeft(const MenuSkin &skin) const
{
	const int pad = musicRowPad(skin);
	const int gap = musicPx(skin, 12);
	return pad + skin.metrics().chevronSize + gap + coverSize(skin) + gap;
}

WzRect MusicAlbumBanner::columnsArea()
{
	const int gap = topGap(currentMenuSkin());
	return WzRect(0, gap, width(), std::max(0, height() - gap));
}

void MusicAlbumBanner::layOutDescription()
{
	MenuSkin &skin = currentMenuSkin();
	const int textW = musicModeColumnRect(skin, width(), height(), 0).left() - skin.metrics().rowGap - textLeft(skin);
	if (laidOutWidth == textW && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = textW;
	laidOutGeneration = skin.generation();
	descriptionLines[0].setText(WzString());
	descriptionLines[1].setText(WzString());
	descriptionCut = false;
	if (textW <= 0 || description.isEmpty())
	{
		return;
	}
	const auto lines = wzLayoutTextLines(description, skin.font(MenuFont::Small), static_cast<unsigned int>(textW));
	for (size_t i = 0; i < lines.size(); ++i)
	{
		WzString joined;
		for (const auto &fragment : lines[i])
		{
			joined.append(fragment.text);
		}
		if (i < 2)
		{
			descriptionLines[i].setText(joined.trimmed());
		}
		else
		{
			// (the rest goes on the second line, which is cut to fit)
			descriptionLines[1].setText(descriptionLines[1].getText() + " " + joined.trimmed());
			descriptionCut = true;
		}
	}
}

void MusicAlbumBanner::geometryChanged()
{
	layOutDescription();
}

int32_t MusicAlbumBanner::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int pad = musicRowPad(skin);
	const int text = title.lineSize(skin) + musicPx(skin, 2) + meta.lineSize(skin) + musicPx(skin, 4) + 2 * descriptionLines[0].lineSize(skin);
	return topGap(skin) + 2 * pad + std::max(coverSize(skin), text);
}

void MusicAlbumBanner::setOpen(bool value)
{
	open = value;
	if (onFold)
	{
		auto self = shared_from_this();
		onFold(*this, open);
	}
}

void MusicAlbumBanner::activateRow()
{
	musicPlayClickSound();
	setOpen(!open);
}

void MusicAlbumBanner::toggleMode(size_t mode)
{
	const MusicGameMode musicMode = static_cast<MusicGameMode>(mode);
	// (all on turns them all off, else all on)
	const bool enable = modeValue(mode) != 1;
	for (const auto &track : tracks)
	{
		PlayList_SetTrackMusicMode(track, musicMode, enable);
	}
}

int MusicAlbumBanner::modeValue(size_t mode)
{
	size_t on = 0;
	for (const auto &track : tracks)
	{
		on += PlayList_IsTrackEnabledForMusicMode(track, static_cast<MusicGameMode>(mode)) ? 1 : 0;
	}
	return on == 0 ? 0 : (on == tracks.size() ? 1 : 2);
}

std::string MusicAlbumBanner::getTip()
{
	const auto column = hoverColumn();
	if (column.has_value() && column.value() > 0)
	{
		return astringf(_("Every track on this album in %s"), to_string(static_cast<MusicGameMode>(column.value() - 1)).c_str());
	}
	if (column.has_value() && mouseX() - screenPosX() >= textLeft(currentMenuSkin()) && descriptionCut)
	{
		return description.toUtf8();
	}
	return std::string();
}

void MusicAlbumBanner::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	layOutDescription();
	const int gap = topGap(skin);
	const WzRect rect(xOffset + x(), yOffset + y() + gap, width(), std::max(0, height() - gap));
	const auto hovered = hoverColumn();
	MenuState cardState;
	cardState.hover = hovered.has_value() && hovered.value() == 0;
	skin.drawCard(rect, cardState);

	const int pad = musicRowPad(skin);
	const int chevron = m.chevronSize;
	skin.drawIcon(open ? MenuIcon::ChevronDown : MenuIcon::ChevronRight, WzRect(rect.x() + pad, rect.y() + (rect.height() - chevron) / 2, chevron, chevron), cardState.hover ? c.text : c.label);

	const int cover = coverSize(skin);
	const int coverX = rect.x() + pad + chevron + musicPx(skin, 12);
	const WzRect coverRect(coverX, rect.y() + (rect.height() - cover) / 2, cover, cover);
	playDrawImageCover(state->cover(album), coverRect, skin, MenuIcon::Music);
	iV_Box2(coverRect.left(), coverRect.top(), coverRect.right() - 1, coverRect.bottom() - 1, c.divider, c.divider);

	const int textX = rect.x() + textLeft(skin);
	const int textW = std::max(0, rect.x() + musicModeColumnRect(skin, rect.width(), rect.height(), 0).left() - m.rowGap - textX);
	const int titleH = title.lineSize(skin);
	const int metaH = meta.lineSize(skin);
	const int lineH = descriptionLines[0].lineSize(skin);
	const int lines = descriptionLines[1].empty() ? (descriptionLines[0].empty() ? 0 : 1) : 2;
	const int blockH = titleH + musicPx(skin, 2) + metaH + (lines > 0 ? musicPx(skin, 4) + lines * lineH : 0);
	int y0 = rect.y() + (rect.height() - blockH) / 2;
	title.drawLeft(skin, WzRect(textX, y0, textW, titleH), c.text);
	y0 += titleH + musicPx(skin, 2);
	meta.drawLeft(skin, WzRect(textX, y0, textW, metaH), c.text2);
	y0 += metaH + musicPx(skin, 4);
	for (int i = 0; i < lines; ++i)
	{
		descriptionLines[i].drawLeft(skin, WzRect(textX, y0 + i * lineH, textW, lineH), c.label);
	}

	drawColumns(skin, rect, rect);
}

// MARK: - The column header

/// A mode's column head: its icon, and how many tracks it plays. Over a game the game's mode is lit and the others dim
class MusicModeHead : public WIDGET
{
public:
	MusicModeHead(const std::shared_ptr<MusicManagerState> &sharedState, size_t headMode) : state(sharedState), mode(headMode) {}
	/// How many tracks the mode plays, of how many (only the first where the heads have no room for both)
	void setCount(unsigned int on, unsigned int total)
	{
		count.setText(WzString::fromUtf8(astringf("%u/%u", on, total)));
		shortCount.setText(WzString::number(static_cast<int>(on)));
		tip = astringf(_("%s: %u of %u tracks"), to_string(static_cast<MusicGameMode>(mode)).c_str(), on, total);
	}
	void setShort(bool value) { shortText = value; }
	void display(int xOffset, int yOffset) override;
	std::string getTip() override { return tip; }

private:
	std::shared_ptr<MusicManagerState> state;
	size_t mode;
	MenuText count{MenuFont::Badge};
	MenuText shortCount{MenuFont::Badge};
	std::string tip;
	bool shortText = false;
};

void MusicModeHead::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	const bool current = state->ingame && static_cast<int>(state->mode) == static_cast<int>(mode);
	PIELIGHT colour = c.text2;
	if (current)
	{
		skin.drawCard(rect, c.lit, c.litBorder);
		colour = c.text;
	}
	else if (state->locked(mode))
	{
		colour = menuWithAlpha(colour, static_cast<uint8_t>(colour.byte.a * 35 / 100));
	}
	const int icon = skin.metrics().smallIconSize;
	const int countH = count.lineSize(skin);
	const int gap = musicPx(skin, 2);
	const int top = rect.y() + (rect.height() - icon - gap - countH) / 2;
	skin.drawIcon(MUSIC_MODE_ICONS[mode], WzRect(rect.x() + (rect.width() - icon) / 2, top, icon, icon), colour);
	MenuText &text = shortText ? shortCount : count;
	text.drawCentered(skin, WzRect(rect.x(), top + icon + gap, rect.width(), countH), colour);
}

/// Over the list: what it holds (and over a game, the game's mode) at the left, and the mode columns' heads
class MusicColumnHeader : public WIDGET
{
public:
	MusicColumnHeader(const std::shared_ptr<MusicManagerState> &sharedState, const std::vector<std::shared_ptr<const WZ_TRACK>> &allTracks, size_t albums);
	void initialize();
	/// The rows' width (the list's, less any scroll bar), for the columns to line up with them
	void setRowWidth(int width) { rowWidth = width; layOut(); }
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealHeight() override { return musicPx(currentMenuSkin(), 46); }
	const std::vector<std::shared_ptr<MusicModeHead>> &getHeads() const { return heads; }

private:
	void layOut();
	std::shared_ptr<MusicManagerState> state;
	std::vector<std::shared_ptr<const WZ_TRACK>> tracks;
	std::vector<std::shared_ptr<MusicModeHead>> heads;
	MenuText summary{MenuFont::Eyebrow};
	MenuText widestCount{MenuFont::Badge}; ///< every track on, to see whether the heads have room for the totals
	int rowWidth = -1;
	uint32_t skinGeneration = UINT32_MAX;
};

MusicColumnHeader::MusicColumnHeader(const std::shared_ptr<MusicManagerState> &sharedState, const std::vector<std::shared_ptr<const WZ_TRACK>> &allTracks, size_t albums)
	: state(sharedState)
	, tracks(allTracks)
{
	std::vector<WzString> parts;
	if (state->ingame && state->mode != MusicGameMode::MENUS)
	{
		parts.push_back(WzString::fromUtf8(astringf(_("%s game"), to_string(state->mode).c_str())));
	}
	parts.push_back(WzString::fromUtf8(astringf(ngettext("%u album", "%u albums", static_cast<unsigned long>(albums)), static_cast<unsigned int>(albums))));
	parts.push_back(WzString::fromUtf8(astringf(ngettext("%u track", "%u tracks", static_cast<unsigned long>(tracks.size())), static_cast<unsigned int>(tracks.size()))));
	summary.setText(musicJoin(parts).toUpper());
	const unsigned int total = static_cast<unsigned int>(tracks.size());
	widestCount.setText(WzString::fromUtf8(astringf("%u/%u", total, total)));
}

void MusicColumnHeader::initialize()
{
	for (size_t mode = 0; mode < NUM_MUSICGAMEMODES; ++mode)
	{
		auto head = std::make_shared<MusicModeHead>(state, mode);
		attach(head);
		heads.push_back(head);
	}
}

void MusicColumnHeader::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	skinGeneration = skin.generation();
	const int w = rowWidth >= 0 ? std::min(rowWidth, width()) : width();
	const int headH = std::min(height() - musicPx(skin, 6), musicPx(skin, 38));
	for (size_t mode = 0; mode < heads.size(); ++mode)
	{
		const WzRect cell = musicModeColumnRect(skin, w, height(), mode);
		const int inset = musicPx(skin, 1);
		heads[mode]->setGeometry(cell.x() + inset, (height() - headH) / 2, cell.width() - 2 * inset, headH);
	}
}

void MusicColumnHeader::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	const unsigned int total = static_cast<unsigned int>(tracks.size());
	const bool shortCounts = !heads.empty() && widestCount.naturalWidth(currentMenuSkin()) > heads.front()->width();
	for (size_t mode = 0; mode < heads.size(); ++mode)
	{
		unsigned int on = 0;
		for (const auto &track : tracks)
		{
			on += PlayList_IsTrackEnabledForMusicMode(track, static_cast<MusicGameMode>(mode)) ? 1 : 0;
		}
		heads[mode]->setCount(on, total);
		heads[mode]->setShort(shortCounts);
	}
}

void MusicColumnHeader::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	const int pad = musicRowPad(skin);
	const int w = rowWidth >= 0 ? std::min(rowWidth, width()) : width();
	const int right = rect.x() + musicModeColumnRect(skin, w, rect.height(), 0).left() - skin.metrics().rowGap;
	summary.drawLeft(skin, WzRect(rect.x() + pad, rect.y(), std::max(0, right - rect.x() - pad), rect.height()), skin.colors().label);
	skin.drawDivider(rect.left(), rect.right(), rect.bottom() - 1);
}

// MARK: - The player bar

/// A round button with an icon (the player's Pause and Next). The Classic skin draws its usual button
class MusicRoundButton : public MenuControl
{
public:
	MusicRoundButton(MenuIcon buttonIcon, bool isPrimary) : icon(buttonIcon), primary(isPrimary) {}
	void setIcon(MenuIcon newIcon) { icon = newIcon; }
	void display(int xOffset, int yOffset) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }

private:
	MenuIcon icon;
	bool primary;
};

void MusicRoundButton::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	const MenuState st = menuState();
	PIELIGHT iconColour = c.text;
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawButton(rect, MenuButtonKind::Secondary, st);
		iconColour = skin.buttonTextColor(MenuButtonKind::Secondary, st);
	}
	else
	{
		const float size = static_cast<float>(std::min(rect.width(), rect.height()));
		UiBoxStyle boxStyle;
		boxStyle.shape = UiBoxShape::Rounded;
		boxStyle.corners = glm::vec4(size / 2.f);
		boxStyle.soften = 0.f;
		if (primary)
		{
			boxStyle.fill = (st.hover || st.pressed) ? menuMixColors(c.lit, c.accent, 0.25f) : c.lit;
			boxStyle.border = c.accent;
			boxStyle.borderWidth = 2.f * skin.metrics().borderWidth;
		}
		else
		{
			boxStyle.fill = st.hover ? c.hover : c.well;
			boxStyle.border = st.hover ? c.text2 : c.panelBorder;
			boxStyle.borderWidth = skin.metrics().borderWidth;
			iconColour = st.hover ? c.text : c.text2;
		}
		if (st.disabled)
		{
			boxStyle.fill = menuWithAlpha(boxStyle.fill, static_cast<uint8_t>(boxStyle.fill.byte.a * 35 / 100));
			boxStyle.border = menuWithAlpha(boxStyle.border, static_cast<uint8_t>(boxStyle.border.byte.a * 35 / 100));
			iconColour = menuWithAlpha(iconColour, static_cast<uint8_t>(iconColour.byte.a * 35 / 100));
		}
		const float x0 = static_cast<float>(rect.x()) + (static_cast<float>(rect.width()) - size) / 2.f;
		const float y0 = static_cast<float>(rect.y()) + (static_cast<float>(rect.height()) - size) / 2.f;
		pie_DrawRoundedBox(x0, y0, x0 + size, y0 + size, boxStyle);
	}
	const int iconSize = skin.metrics().smallIconSize;
	skin.drawIcon(icon, WzRect(rect.x() + (rect.width() - iconSize) / 2, rect.y() + (rect.height() - iconSize) / 2, iconSize, iconSize), iconColour);
	drawFocus(rect);
}

/// What's playing (its album's cover, whether it's the menus' music, a preview or the game's, its title, its author and
/// album), Pause, Next, and the music's volume
class MusicPlayerBar : public WIDGET
{
public:
	MusicPlayerBar(const std::shared_ptr<MusicManagerState> &sharedState, const std::vector<std::shared_ptr<const WZ_TRACK>> &allTracks)
		: state(sharedState), tracks(allTracks) {}
	void initialize();
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealHeight() override { return musicPx(currentMenuSkin(), 64); }

private:
	void layOut();
	void playNext();
	bool menuMusic() const;
	std::shared_ptr<MusicManagerState> state;
	std::vector<std::shared_ptr<const WZ_TRACK>> tracks;
	std::shared_ptr<MusicRoundButton> pauseButton;
	std::shared_ptr<MusicRoundButton> nextButton;
	std::shared_ptr<MenuSlider> volume;
	MenuText status{MenuFont::Eyebrow};
	MenuText title{MenuFont::RowValue};
	MenuText subtitle{MenuFont::RowSub};
	MenuText volumeLabel{MenuFont::Small};
	MenuText volumeValue{MenuFont::BodyBold};
	WzRect textArea;
	WzRect volumeArea;
	uint32_t skinGeneration = UINT32_MAX;
};

void MusicPlayerBar::initialize()
{
	std::weak_ptr<MusicPlayerBar> weakSelf(std::static_pointer_cast<MusicPlayerBar>(shared_from_this()));
	pauseButton = std::make_shared<MusicRoundButton>(MenuIcon::Pause, true);
	pauseButton->setOnClick([](MenuControl &) {
		if (cdAudio_IsPaused())
		{
			cdAudio_Resume();
		}
		else
		{
			cdAudio_Pause();
		}
	});
	attach(pauseButton);
	nextButton = std::make_shared<MusicRoundButton>(MenuIcon::SkipForward, false);
	nextButton->setTip(_("Next track"));
	nextButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->playNext();
		}
	});
	attach(nextButton);
	volume = MenuSlider::make(static_cast<int>(std::lround(sound_GetMusicVolume() * 100.f)), 101);
	volume->setTip(_("Music Volume"));
	volume->setOnChange([](MenuSlider &, int value) {
		sound_SetMusicVolume(static_cast<float>(value) / 100.f);
	});
	attach(volume);
	volumeLabel.setText(_("Music"));
}

bool MusicPlayerBar::menuMusic() const
{
	// (the menus' track is on no album)
	return state->current != nullptr && state->current->album.expired();
}

void MusicPlayerBar::playNext()
{
	if (state->ingame)
	{
		cdAudio_NextTrack();
		return;
	}
	// A preview goes on to the track after it in the list
	auto it = std::find(tracks.begin(), tracks.end(), state->current);
	if (it == tracks.end() || tracks.empty())
	{
		return;
	}
	++it;
	cdAudio_PlaySpecificTrack(it == tracks.end() ? tracks.front() : *it);
}

void MusicPlayerBar::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	const int w = width();
	const int h = height();
	const int cover = std::min(h - musicPx(skin, 12), musicPx(skin, 48));
	const int pauseSize = musicPx(skin, 40);
	const int nextSize = musicPx(skin, 34);
	const int gap = m.gap;

	// From the right: the volume's value, its slider and its label
	MenuText widest(MenuFont::BodyBold);
	widest.setText("100%");
	const int valueWidth = widest.naturalWidth(skin);
	const int sliderW = std::min(musicPx(skin, 110), std::max(0, w / 6));
	const int labelW = volumeLabel.naturalWidth(skin);
	const int icon = m.smallIconSize;
	const int volumeW = icon + gap / 2 + labelW + gap + sliderW + gap + valueWidth;
	volumeArea = WzRect(w - volumeW, 0, volumeW, h);
	volume->setGeometry(volumeArea.x() + icon + gap / 2 + labelW + gap, (h - m.sliderKnob * 2) / 2, sliderW, m.sliderKnob * 2);

	// From the left: the cover, the text, Pause and Next
	const int textX = cover + musicPx(skin, 12);
	const int buttonsW = pauseSize + gap + nextSize;
	const int textW = std::max(0, std::min(musicPx(skin, 260), volumeArea.x() - 2 * gap - buttonsW - textX));
	textArea = WzRect(textX, 0, textW, h);
	const int buttonsX = textX + textW + gap;
	pauseButton->setGeometry(buttonsX, (h - pauseSize) / 2, pauseSize, pauseSize);
	nextButton->setGeometry(buttonsX + pauseSize + gap, (h - nextSize) / 2, nextSize, nextSize);
}

void MusicPlayerBar::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	const auto &track = state->current;
	std::shared_ptr<const WZ_ALBUM> album = track ? track->album.lock() : nullptr;
	WzString label;
	if (!track)
	{
		label = _("Not playing");
	}
	else if (state->ingame)
	{
		label = _("Now playing");
	}
	else
	{
		label = menuMusic() ? _("Menu Music") : _("Preview");
	}
	if (state->paused)
	{
		label = musicJoin({label, _("Paused")});
	}
	status.setText(label.toUpper());
	title.setText(track ? WzString::fromUtf8(track->title) : WzString());
	subtitle.setText(track ? musicJoin({WzString::fromUtf8(track->author), album ? WzString::fromUtf8(album->title) : WzString()}) : WzString());

	pauseButton->setDisabled(!track);
	pauseButton->setIcon(state->paused ? MenuIcon::Play : MenuIcon::Pause);
	pauseButton->setTip(state->paused ? _("Resume") : _("Pause"));
	// (the menus' own music has no next track: leaving the screen brings it back after a preview)
	nextButton->setDisabled(state->ingame ? false : (!track || menuMusic()));

	const int percent = static_cast<int>(std::lround(sound_GetMusicVolume() * 100.f));
	if (!volume->isFocused() && !volume->menuState().pressed)
	{
		volume->setValue(percent);
	}
	volumeValue.setText(WzString::fromUtf8(astringf("%d%%", volume->getValue())));
}

void MusicPlayerBar::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());

	const int cover = std::min(rect.height() - musicPx(skin, 12), musicPx(skin, 48));
	const WzRect coverRect(rect.x(), rect.y() + (rect.height() - cover) / 2, cover, cover);
	const auto album = state->current ? state->current->album.lock() : nullptr;
	playDrawImageCover(state->cover(album), coverRect, skin, MenuIcon::Music);
	iV_Box2(coverRect.left(), coverRect.top(), coverRect.right() - 1, coverRect.bottom() - 1, c.divider, c.divider);

	const WzRect text(rect.x() + textArea.x(), rect.y(), textArea.width(), rect.height());
	const int statusH = status.lineSize(skin);
	const int titleH = title.lineSize(skin);
	const int subH = subtitle.lineSize(skin);
	const int gap = musicPx(skin, 2);
	int y0 = text.y() + (text.height() - statusH - titleH - subH - 2 * gap) / 2;
	const bool lit = state->current && (state->ingame || !menuMusic());
	status.drawLeft(skin, WzRect(text.x(), y0, text.width(), statusH), lit ? c.accentText : c.label);
	y0 += statusH + gap;
	title.drawLeft(skin, WzRect(text.x(), y0, text.width(), titleH), c.text);
	y0 += titleH + gap;
	subtitle.drawLeft(skin, WzRect(text.x(), y0, text.width(), subH), c.text2);

	const WzRect vol(rect.x() + volumeArea.x(), rect.y(), volumeArea.width(), rect.height());
	const int icon = m.smallIconSize;
	skin.drawIcon(MenuIcon::Volume, WzRect(vol.x(), vol.y() + (vol.height() - icon) / 2, icon, icon), c.text2);
	const int labelX = vol.x() + icon + m.gap / 2;
	const int labelW = volumeLabel.naturalWidth(skin);
	volumeLabel.drawLeft(skin, WzRect(labelX, vol.y(), labelW, vol.height()), c.text2);
	const int valueX = rect.x() + volume->x() + volume->width() + m.gap;
	volumeValue.drawLeft(skin, WzRect(valueX, vol.y(), std::max(0, vol.right() - valueX), vol.height()), c.text);
}

// MARK: - MusicManagerForm

class MusicManagerForm : public WIDGET
{
protected:
	explicit MusicManagerForm(bool ingame);
	void initialize();

public:
	static std::shared_ptr<MusicManagerForm> make(bool ingame)
	{
		class make_shared_enabler: public MusicManagerForm
		{
		public:
			explicit make_shared_enabler(bool ingame): MusicManagerForm(ingame) {}
		};
		auto widget = std::make_shared<make_shared_enabler>(ingame);
		widget->initialize();
		return widget;
	}
	~MusicManagerForm() override;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

	std::vector<MusicManagerPart> describe();
	void setAlbumOpen(size_t album, bool open);

private:
	void layOut();
	/// The list's rows' width (less a scroll bar that takes room), for the column header
	int rowWidth() const;

	std::shared_ptr<MusicManagerState> state;
	std::vector<std::shared_ptr<const WZ_TRACK>> trackList;
	std::shared_ptr<MusicColumnHeader> header;
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<MusicPlayerBar> playerBar;
	std::vector<std::shared_ptr<MusicAlbumBanner>> banners;
	std::vector<std::shared_ptr<MusicTrackRow>> rows;
	uint32_t skinGeneration = UINT32_MAX;
};

MusicManagerForm::MusicManagerForm(bool ingame)
	: state(std::make_shared<MusicManagerState>())
{
	state->ingame = ingame;
	if (ingame)
	{
		state->mode = PlayList_GetCurrentMusicMode();
	}
}

void MusicManagerForm::initialize()
{
	trackList = PlayList_GetFullTrackList();
	state->current = cdAudio_GetCurrentTrack();
	state->paused = cdAudio_IsPaused();

	// The tracks by album, the albums in the order their first tracks come
	std::vector<std::pair<std::shared_ptr<const WZ_ALBUM>, std::vector<std::shared_ptr<const WZ_TRACK>>>> albums;
	for (const auto &track : trackList)
	{
		std::shared_ptr<const WZ_ALBUM> album = track->album.lock();
		auto it = std::find_if(albums.begin(), albums.end(), [&album](const decltype(albums)::value_type &entry) { return entry.first == album; });
		if (it == albums.end())
		{
			albums.emplace_back(album, std::vector<std::shared_ptr<const WZ_TRACK>>());
			it = albums.end() - 1;
		}
		it->second.push_back(track);
	}
	// (the list holds the tracks album by album)
	trackList.clear();
	for (const auto &entry : albums)
	{
		trackList.insert(trackList.end(), entry.second.begin(), entry.second.end());
	}

	header = std::make_shared<MusicColumnHeader>(state, trackList, albums.size());
	header->initialize();
	attach(header);

	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	list->setPadding(0, musicPx(currentMenuSkin(), 10));
	attach(list);
	std::weak_ptr<MenuFadeScrollList> weakList = list;
	for (const auto &entry : albums)
	{
		if (!entry.first)
		{
			continue;
		}
		auto banner = std::make_shared<MusicAlbumBanner>(state, entry.first, entry.second);
		list->addItem(banner);
		banners.push_back(banner);
		std::vector<std::weak_ptr<MusicTrackRow>> albumRows;
		size_t number = 1;
		for (const auto &track : entry.second)
		{
			auto row = std::make_shared<MusicTrackRow>(state, track, number++);
			list->addItem(row);
			rows.push_back(row);
			albumRows.push_back(row);
		}
		banner->setOnFold([albumRows, weakList](MusicAlbumBanner &, bool open) {
			for (const auto &weakRow : albumRows)
			{
				if (auto row = weakRow.lock())
				{
					row->show(open);
				}
			}
			if (auto strongList = weakList.lock())
			{
				strongList->list()->setLayoutDirty();
			}
		});
	}

	playerBar = std::make_shared<MusicPlayerBar>(state, trackList);
	playerBar->initialize();
	attach(playerBar);
}

MusicManagerForm::~MusicManagerForm()
{
	if (state->ingame)
	{
		return;
	}
	// Leaving brings the menus' music back (unless it's playing)
	const auto track = cdAudio_GetCurrentTrack();
	if (!track || !track->album.expired() || cdAudio_IsPaused())
	{
		cdAudio_PlayTrack(cdAudio_CurrentSongContext());
	}
}

int MusicManagerForm::rowWidth() const
{
	for (const auto &item : list->list()->getItems())
	{
		if (item->visible())
		{
			return item->width();
		}
	}
	return list->width();
}

void MusicManagerForm::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	int left = 0;
	int top = 0;
	int right = width();
	int bottom = height();
	if (state->ingame)
	{
		// (in the window over the game, inside the panel's padding)
		left += m.panelPadX;
		right -= m.panelPadX;
		top += m.panelPadTop;
		bottom -= m.panelPadBottom;
	}
	const int w = std::max(0, right - left);
	const int headerH = header->idealHeight();
	const int barH = playerBar->idealHeight();
	header->setGeometry(left, top, w, headerH);
	const int barTop = bottom - barH;
	playerBar->setGeometry(left, barTop, w, barH);
	const int listTop = top + headerH;
	list->setGeometry(left, listTop, w, std::max(0, barTop - m.barGap - listTop));
	header->setRowWidth(rowWidth());
}

void MusicManagerForm::geometryChanged()
{
	layOut();
}

void MusicManagerForm::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	state->current = cdAudio_GetCurrentTrack();
	state->paused = cdAudio_IsPaused();
	header->setRowWidth(rowWidth());
}

void MusicManagerForm::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	if (state->ingame && !hudWindowSkinned())
	{
		// (in the Classic HUD's window, as the in-game Options' page)
		skin.drawPanel(rect, true);
	}
	// The divider over the player bar
	const int barGap = skin.metrics().barGap;
	const int left = rect.x() + playerBar->x();
	skin.drawDivider(left, left + playerBar->width(), rect.y() + playerBar->y() - barGap / 2);
}

int32_t MusicManagerForm::idealWidth()
{
	return static_cast<int32_t>(std::lround(820.f * currentMenuSkin().metrics().scale));
}

int32_t MusicManagerForm::idealHeight()
{
	return static_cast<int32_t>(std::lround(660.f * currentMenuSkin().metrics().scale));
}

std::vector<MusicManagerPart> MusicManagerForm::describe()
{
	std::vector<MusicManagerPart> parts;
	MusicManagerPart headerPart{"header", "", header, {}};
	for (const auto &head : header->getHeads())
	{
		headerPart.cells.push_back(head->screenGeometry());
	}
	parts.push_back(headerPart);
	parts.push_back({"list", "", list, {}});
	for (const auto &item : list->list()->getItems())
	{
		if (auto banner = std::dynamic_pointer_cast<MusicAlbumBanner>(item))
		{
			parts.push_back({"album", banner->getTitle().toUtf8(), banner, banner->screenCells()});
		}
		else if (auto row = std::dynamic_pointer_cast<MusicTrackRow>(item))
		{
			parts.push_back({"track", row->getTitle().toUtf8(), row, row->screenCells()});
		}
	}
	parts.push_back({"player", "", playerBar, {}});
	return parts;
}

void MusicManagerForm::setAlbumOpen(size_t album, bool open)
{
	if (album < banners.size())
	{
		banners[album]->setOpen(open);
	}
}

std::shared_ptr<WIDGET> makeMusicManagerForm(bool ingame)
{
	return MusicManagerForm::make(ingame);
}

std::vector<MusicManagerPart> musicManagerDescribe(const std::shared_ptr<WIDGET> &form)
{
	auto musicManager = std::dynamic_pointer_cast<MusicManagerForm>(form);
	return musicManager ? musicManager->describe() : std::vector<MusicManagerPart>();
}

void musicManagerSetAlbumOpen(const std::shared_ptr<WIDGET> &form, size_t album, bool open)
{
	if (auto musicManager = std::dynamic_pointer_cast<MusicManagerForm>(form))
	{
		musicManager->setAlbumOpen(album, open);
	}
}
