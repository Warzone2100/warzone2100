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

#include "campaignscreen.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/form.h"
#include "lib/widget/scrollablelist.h"

#include "../menu/menuframe.h"
#include "../menu/menulist.h"
#include "../campaignvideosscreen.h"
#include "../../difficulty.h"
#include "../../frontend.h"
#include "../../seqdisp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <sstream>

/// Two clicks on a row this close together (milliseconds) start the campaign
static constexpr uint32_t DOUBLE_CLICK_MS = 400;

static WzRect widgetRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

static int scaled(int value, const MenuMetrics &m)
{
	return static_cast<int>(std::lround(static_cast<float>(value) * m.scale));
}

// MARK: - Campaigns

struct CampaignEntry
{
	optional<WzCampaignModInfo> mod; ///< none for the original campaign
	std::string key;                 ///< the mod's file name (empty for the original campaign)
	WzString title;
	WzString author;
	WzString version;                ///< the mod's version (empty for the original campaign)
	WzString description;
	WzCampaignUniverse universe = WzCampaignUniverse::WZ2100;
	std::vector<CAMPAIGN_FILE> files;
	std::vector<DIFFICULTY_LEVEL> difficulties;
	bool compatible = true;

	/// The banner, read the first time it's drawn
	const PlayImage *banner();

private:
	PlayImage bannerImage;
	bool bannerRead = false;
};

const PlayImage *CampaignEntry::banner()
{
	if (!bannerRead)
	{
		bannerRead = true;
		bannerImage = mod.has_value() ? playLoadImage(mod->modBannerPNGData) : playLoadImageFile("images/wz_original_campaign_banner.png");
	}
	return bannerImage.valid() ? &bannerImage : nullptr;
}

/// The campaign mods as last read
static optional<std::vector<WzCampaignModInfo>> lastCampaignMods;

/// The longest the Campaign screen waits for the campaign mods when it opens the first time
static constexpr uint32_t FIRST_MODS_WAIT_MS = 200;

/// The campaign mods being read in the background
struct PendingCampaignMods
{
	std::mutex lock;
	std::condition_variable ready;
	bool done = false;
	std::vector<WzCampaignModInfo> mods;
};

/// Whether two reads of the campaign mods found the same mods
static bool sameCampaignMods(const std::vector<WzCampaignModInfo> &a, const std::vector<WzCampaignModInfo> &b)
{
	return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const WzCampaignModInfo &x, const WzCampaignModInfo &y) {
		return x.modFilename == y.modFilename && x.name == y.name && x.author == y.author && x.version == y.version
			&& x.type == y.type && x.minVersionSupported == y.minVersionSupported && x.maxVersionTested == y.maxVersionTested
			&& x.universe == y.universe && x.campaignFiles.size() == y.campaignFiles.size()
			&& x.camTweakOptions.size() == y.camTweakOptions.size() && x.customTweakOptions.size() == y.customTweakOptions.size()
			&& x.modBannerPNGData == y.modBannerPNGData;
	});
}

static std::shared_ptr<CampaignEntry> makeOriginalCampaign()
{
	auto entry = std::make_shared<CampaignEntry>();
	entry->title = _("Original Campaign");
	entry->author = "Warzone 2100";
	entry->description = _("Command the forces of The Project in a battle to rebuild the world");
	entry->universe = WzCampaignUniverse::WZ2100;
	entry->files = readCampaignFiles();
	entry->difficulties = campaignDifficultyLevels(nullopt);
	return entry;
}

static std::shared_ptr<CampaignEntry> makeModCampaign(const WzCampaignModInfo &mod)
{
	auto entry = std::make_shared<CampaignEntry>();
	entry->mod = mod;
	entry->key = mod.modFilename;
	entry->title = WzString::fromUtf8(mod.name);
	entry->author = WzString::fromUtf8(mod.author);
	entry->version = WzString::fromUtf8(mod.version.value_or(""));
	entry->description = WzString::fromUtf8(mod.description.getLocalizedString());
	entry->universe = mod.universe;
	entry->files = mod.campaignFiles;
	entry->difficulties = campaignDifficultyLevels(entry->mod);
	entry->compatible = mod.getModCompatibility() != WzModCompatibilityResult::NOT_COMPATIBLE;
	return entry;
}

static PIELIGHT universeColour(WzCampaignUniverse universe, const MenuSkin &skin)
{
	switch (universe)
	{
		case WzCampaignUniverse::WZ2100Extended: return pal_RGBA(255, 122, 31, 255);
		case WzCampaignUniverse::Unique: return pal_RGBA(169, 139, 255, 255);
		case WzCampaignUniverse::WZ2100: break;
	}
	return skin.colors().text2;
}

static MenuIcon universeIcon(WzCampaignUniverse universe)
{
	return universe == WzCampaignUniverse::Unique ? MenuIcon::Stars : MenuIcon::Globe;
}

static WzString joinDot(const WzString &a, const WzString &b)
{
	if (a.isEmpty() || b.isEmpty())
	{
		return a.isEmpty() ? b : a;
	}
	return a + WzString::fromUtf8(" \xC2\xB7 ") + b;
}

static void fillCircle(int centerX, int centerY, int radius, PIELIGHT colour)
{
	const float r = static_cast<float>(radius);
	pie_DrawRoundedBox(static_cast<float>(centerX) - r, static_cast<float>(centerY) - r, static_cast<float>(centerX) + r, static_cast<float>(centerY) + r, colour, r);
}

// MARK: - A campaign in the list

/// A campaign: its banner, its name, its author and version, and its universe (in Compact, its name alone)
class CampaignRow : public MenuControl
{
public:
	explicit CampaignRow(const std::shared_ptr<CampaignEntry> &rowEntry);

	const std::shared_ptr<CampaignEntry> &getEntry() const { return entry; }
	const WzString &getTitle() const { return title.getText(); }
	void setOnStart(const std::function<void ()> &handler) { onStart = handler; }

	bool handleKey(MenuKey key) override;
	void released(W_CONTEXT *psContext, WIDGET_KEY key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 240; }
	int32_t idealHeight() override;

private:
	void start();

	std::shared_ptr<CampaignEntry> entry;
	MenuText title{MenuFont::RowValue};
	MenuText byline{MenuFont::RowSub};
	MenuText universe{MenuFont::Small};
	std::function<void ()> onStart;
	uint32_t lastRelease = 0;
};

CampaignRow::CampaignRow(const std::shared_ptr<CampaignEntry> &rowEntry)
	: entry(rowEntry)
{
	title.setText(entry->title);
	byline.setText(joinDot(entry->author, entry->version));
	universe.setText(campaignUniverseName(entry->universe));
}

void CampaignRow::start()
{
	if (onStart)
	{
		auto handler = onStart;
		handler();
	}
}

bool CampaignRow::handleKey(MenuKey key)
{
	if (key == MenuKey::Activate)
	{
		start();
		return true;
	}
	return MenuControl::handleKey(key);
}

void CampaignRow::released(W_CONTEXT *psContext, WIDGET_KEY key)
{
	const bool click = pressed && key == WKEY_PRIMARY;
	MenuControl::released(psContext, key);
	if (!click)
	{
		return;
	}
	const uint32_t now = wzGetTicks();
	if (lastRelease != 0 && now - lastRelease <= DOUBLE_CLICK_MS)
	{
		lastRelease = 0;
		start();
		return;
	}
	lastRelease = now;
}

std::string CampaignRow::getTip()
{
	return title.truncated() ? title.getText().toUtf8() : std::string();
}

int32_t CampaignRow::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (skin.size() == MenuSize::Compact)
	{
		return std::max(m.rowHeightOneLine, m.minTouchHeight);
	}
	const int inset = std::max(4, m.rowPadX / 2);
	const int lines = title.lineSize(skin) + byline.lineSize(skin) + universe.lineSize(skin);
	return std::max(m.rowHeight, lines + 2 * inset);
}

void CampaignRow::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	skin.drawRow(rect, state, false);
	const int ring = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
	if (skin.size() == MenuSize::Compact)
	{
		const int x0 = rect.x() + m.rowPadX;
		title.drawLeft(skin, WzRect(x0, rect.y(), std::max(0, rect.right() - m.rowPadX - x0), rect.height()), skin.rowTextColor(state));
		drawFocus(WzRect(rect.x() + ring, rect.y() + ring, rect.width() - 2 * ring, rect.height() - 2 * ring));
		return;
	}
	const int inset = std::max(4, m.rowPadX / 2);
	const int thumbH = std::max(0, rect.height() - 2 * inset);
	const int thumbW = thumbH * 8 / 5;
	playDrawImageCover(entry->banner(), WzRect(rect.x() + inset, rect.y() + inset, thumbW, thumbH), skin, MenuIcon::Campaign);
	const int x0 = rect.x() + inset + thumbW + m.rowGap;
	const int w = std::max(0, rect.right() - m.rowPadX / 2 - x0);
	const int titleH = title.lineSize(skin);
	const int bylineH = byline.lineSize(skin);
	const int universeH = universe.lineSize(skin);
	int y = rect.y() + (rect.height() - titleH - bylineH - universeH) / 2;
	title.drawLeft(skin, WzRect(x0, y, w, titleH), skin.rowTextColor(state));
	y += titleH;
	byline.drawLeft(skin, WzRect(x0, y, w, bylineH), skin.colors().text2);
	y += bylineH;
	const int dot = std::max(2, universeH / 6);
	fillCircle(x0 + dot, y + universeH / 2, dot, universeColour(entry->universe, skin));
	const int textX = x0 + 2 * dot + m.gap / 2;
	universe.drawLeft(skin, WzRect(textX, y, std::max(0, x0 + w - textX), universeH), skin.colors().label);
	drawFocus(WzRect(rect.x() + ring, rect.y() + ring, rect.width() - 2 * ring, rect.height() - 2 * ring));
}

// MARK: - The details' parts

/// The top of the details: the banner (not in Compact), the name, the author and the description
class CampaignHeader : public WIDGET
{
public:
	explicit CampaignHeader(const std::shared_ptr<CampaignEntry> &headerEntry) : entry(headerEntry) {}
	void initialize();
	const WzString &getTitle() const { return title.getText(); }
	/// The banner's rectangle in screen coordinates (empty without one)
	WzRect bannerScreenRect() const;

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override;

private:
	void layOut();

	std::shared_ptr<CampaignEntry> entry;
	MenuText title{MenuFont::Primary};
	MenuText byline{MenuFont::RowSub};
	std::shared_ptr<MenuParagraph> description;
	int bannerH = 0;
	int titleTop = 0;
	int laidOutHeight = 0;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

void CampaignHeader::initialize()
{
	title.setText(entry->title);
	// TRANSLATORS: who made a campaign, ex. "by Warzone 2100"
	byline.setText(entry->author.isEmpty() ? WzString() : playFromUtf8(astringf(_("by %s"), entry->author.toUtf8().c_str())));
	description = MenuParagraph::make(entry->description, MenuFont::Body, false);
	attach(description);
}

void CampaignHeader::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const bool compact = skin.size() == MenuSize::Compact;
	const int pad = m.panelPadX;
	bannerH = compact ? 0 : std::min(width() / 3, scaled(240, m));
	titleTop = bannerH > 0 ? bannerH + m.gap : pad;
	int y = titleTop + title.lineSize(skin);
	if (!compact && !byline.empty())
	{
		y += byline.lineSize(skin);
	}
	y += m.gap / 2;
	const int innerW = std::max(0, width() - 2 * pad);
	description->setGeometry(pad, y, innerW, description->height());
	const int descriptionH = entry->description.isEmpty() ? 0 : description->idealHeight();
	description->setGeometry(pad, y, innerW, descriptionH);
	description->show(descriptionH > 0);
	laidOutHeight = y + descriptionH + m.gap + m.gap / 2;
}

int32_t CampaignHeader::idealHeight()
{
	layOut();
	return laidOutHeight;
}

WzRect CampaignHeader::bannerScreenRect() const
{
	if (bannerH <= 0)
	{
		return WzRect();
	}
	const WzRect self = screenGeometry();
	return WzRect(self.x(), self.y(), self.width(), bannerH);
}

void CampaignHeader::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	if (bannerH > 0)
	{
		const WzRect banner(rect.x(), rect.y(), rect.width(), bannerH);
		playDrawImageCover(entry->banner(), banner, skin, MenuIcon::Campaign, 0.6f);
		// (the banner fades into the card under it)
		const PIELIGHT card = skin.colors().wellSolid;
		pie_FillGradientBox(static_cast<float>(banner.left()), static_cast<float>(banner.top() + bannerH / 2), static_cast<float>(banner.right()), static_cast<float>(banner.bottom()), menuWithAlpha(card, 0), menuWithAlpha(card, 220));
	}
	const int pad = m.panelPadX;
	const int x = rect.x() + pad;
	const int w = std::max(0, rect.width() - 2 * pad);
	const int titleH = title.lineSize(skin);
	int y = rect.y() + titleTop;
	if (skin.size() == MenuSize::Compact)
	{
		// The author after the name, on its line
		const int titleW = std::min(title.naturalWidth(skin), byline.empty() ? w : w * 2 / 3);
		title.drawLeft(skin, WzRect(x, y, titleW, titleH), skin.colors().text);
		const int bylineX = x + titleW + m.gap;
		byline.drawLeft(skin, WzRect(bylineX, y, std::max(0, x + w - bylineX), titleH), skin.colors().text2);
		return;
	}
	title.drawLeft(skin, WzRect(x, y, w, titleH), skin.colors().text);
	y += titleH;
	byline.drawLeft(skin, WzRect(x, y, w, byline.lineSize(skin)), skin.colors().text2);
}

/// The bar under the description: whether the campaign is built in (or which versions it's for), and its universe at
/// the right (on a line of its own when there's no room)
class CampaignInfoBar : public WIDGET
{
public:
	explicit CampaignInfoBar(const CampaignEntry &entry);

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override;

private:
	struct Item
	{
		MenuIcon icon = MenuIcon::Info;
		PIELIGHT iconColour = {};
		MenuText text{MenuFont::SmallBold};
	};
	int itemWidth(Item &item, const MenuSkin &skin);
	void drawItem(Item &item, const MenuSkin &skin, int x, int y, int lineH, int maxW);
	bool twoLines();

	Item compatibility;
	Item universe;
	nonstd::optional<WzModCompatibilityResult> compatibilityResult;
	WzCampaignUniverse universeKind = WzCampaignUniverse::WZ2100;
};

CampaignInfoBar::CampaignInfoBar(const CampaignEntry &entry)
{
	if (entry.mod.has_value())
	{
		compatibilityResult = entry.mod->getModCompatibility();
		compatibility.text.setText(playFromUtf8(campaignModCompatibilityText(entry.mod.value())));
	}
	else
	{
		compatibility.text.setText(_("Built in"));
	}
	universe.text.setText(campaignUniverseName(entry.universe));
	universeKind = entry.universe;
}

int CampaignInfoBar::itemWidth(Item &item, const MenuSkin &skin)
{
	if (item.text.empty())
	{
		return 0;
	}
	MenuSkin &mutableSkin = const_cast<MenuSkin &>(skin);
	return skin.metrics().smallIconSize + skin.metrics().gap / 2 + item.text.naturalWidth(mutableSkin);
}

bool CampaignInfoBar::twoLines()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int needed = 2 * m.panelPadX + itemWidth(compatibility, skin) + itemWidth(universe, skin) + 2 * m.gap;
	return needed > width();
}

int32_t CampaignInfoBar::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int lineH = std::max(m.smallIconSize, iV_GetTextLineSize(skin.font(MenuFont::SmallBold)));
	const int padY = std::max(4, m.gap * 3 / 4);
	return 2 * padY + lineH * (twoLines() ? 2 : 1) + (twoLines() ? m.gap / 2 : 0);
}

void CampaignInfoBar::drawItem(Item &item, const MenuSkin &skin, int x, int y, int lineH, int maxW)
{
	if (item.text.empty() || maxW <= 0)
	{
		return;
	}
	MenuSkin &mutableSkin = const_cast<MenuSkin &>(skin);
	const MenuMetrics &m = skin.metrics();
	const int icon = m.smallIconSize;
	skin.drawIcon(item.icon, WzRect(x, y + (lineH - icon) / 2, icon, icon), item.iconColour);
	const int textX = x + icon + m.gap / 2;
	item.text.drawLeft(mutableSkin, WzRect(textX, y, std::max(0, x + maxW - textX), lineH), skin.colors().text);
}

void CampaignInfoBar::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	pie_UniTransBoxFill(static_cast<float>(rect.left()), static_cast<float>(rect.top()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), menuWithAlpha(c.accent, 26));
	pie_UniTransBoxFill(static_cast<float>(rect.left()), static_cast<float>(rect.top()), static_cast<float>(rect.right()), static_cast<float>(rect.top() + 1), menuWithAlpha(c.accent, 90));
	pie_UniTransBoxFill(static_cast<float>(rect.left()), static_cast<float>(rect.bottom() - 1), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), menuWithAlpha(c.accent, 90));

	// The icons' colors follow the campaign's state
	if (!compatibilityResult.has_value() || compatibilityResult.value() == WzModCompatibilityResult::OK)
	{
		compatibility.icon = MenuIcon::CircleCheck;
		compatibility.iconColour = c.good;
	}
	else if (compatibilityResult.value() == WzModCompatibilityResult::MAYBE_COMPATIBLE)
	{
		compatibility.icon = MenuIcon::HelpCircle;
		compatibility.iconColour = c.text2;
	}
	else
	{
		compatibility.icon = MenuIcon::Ban;
		compatibility.iconColour = c.bad;
	}
	universe.icon = universeIcon(universeKind);
	universe.iconColour = universeKind == WzCampaignUniverse::WZ2100 ? c.text : universeColour(universeKind, skin);

	const int lineH = std::max(m.smallIconSize, iV_GetTextLineSize(skin.font(MenuFont::SmallBold)));
	const int padY = std::max(4, m.gap * 3 / 4);
	const int left = rect.x() + m.panelPadX;
	const int right = rect.right() - m.panelPadX;
	const int y = rect.y() + padY;
	const int compatibilityW = std::min(itemWidth(compatibility, skin), right - left);
	drawItem(compatibility, skin, left, y, lineH, compatibilityW);
	const int universeW = std::min(itemWidth(universe, skin), right - left);
	const int universeY = twoLines() ? y + lineH + m.gap / 2 : y;
	drawItem(universe, skin, right - universeW, universeY, lineH, universeW);
}

/// One of the start options: its label at the left, the control, and a line about the choice under it
class CampaignOptionRow : public WIDGET
{
public:
	CampaignOptionRow(const WzString &labelText, const std::shared_ptr<WIDGET> &rowControl, bool stretch);
	static std::shared_ptr<CampaignOptionRow> make(const WzString &labelText, const std::shared_ptr<WIDGET> &rowControl, bool stretch);

	void setDescription(const WzString &text) { description.setText(text); }
	const WzString &getDescription() const { return description.getText(); }
	const WzString &getLabel() const { return label.getText(); }
	void setDivider(bool value) { divider = value; }
	void setLabelWidth(int value) { labelWidth = value; laidOutWidth = -1; }
	/// Puts the label above the control, which then takes the full width (returns whether that changed)
	bool setStacked(bool value);
	/// Whether the control fits beside the label in a row this wide
	bool fitsBeside(int rowWidth);
	/// Whether the control fits below the label in a row this wide
	bool fitsStacked(int rowWidth);
	int labelNaturalWidth() { return label.naturalWidth(currentMenuSkin()); }
	const std::shared_ptr<WIDGET> &getControl() const { return control; }
	/// Lays it out again (its control's height changed)
	void invalidate() { laidOutWidth = -1; }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override;

private:
	void layOut();

	MenuText label{MenuFont::BodyBold};
	MenuText description{MenuFont::Small};
	std::shared_ptr<WIDGET> control;
	bool stretchControl = false;
	bool divider = false;
	bool stacked = false;
	int labelWidth = 0;
	int labelTop = 0;
	int descriptionTop = 0;
	int laidOutHeight = 0;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

CampaignOptionRow::CampaignOptionRow(const WzString &labelText, const std::shared_ptr<WIDGET> &rowControl, bool stretch)
	: control(rowControl)
	, stretchControl(stretch)
{
	label.setText(labelText);
}

std::shared_ptr<CampaignOptionRow> CampaignOptionRow::make(const WzString &labelText, const std::shared_ptr<WIDGET> &rowControl, bool stretch)
{
	auto row = std::make_shared<CampaignOptionRow>(labelText, rowControl, stretch);
	row->attach(rowControl);
	return row;
}

static int optionRowPad(const MenuMetrics &m)
{
	return m.rowPadX + m.rowPadX / 3;
}

bool CampaignOptionRow::setStacked(bool value)
{
	if (stacked == value)
	{
		return false;
	}
	stacked = value;
	laidOutWidth = -1;
	return true;
}

bool CampaignOptionRow::fitsBeside(int rowWidth)
{
	if (stretchControl)
	{
		return true;
	}
	const MenuMetrics &m = currentMenuSkin().metrics();
	const int pad = optionRowPad(m);
	return control->idealWidth() <= rowWidth - (pad + labelWidth + m.gap * 3 / 2) - pad;
}

bool CampaignOptionRow::fitsStacked(int rowWidth)
{
	return stretchControl || control->idealWidth() <= rowWidth - 2 * optionRowPad(currentMenuSkin().metrics());
}

void CampaignOptionRow::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const int pad = optionRowPad(m);
	const int padY = m.gap;
	const int labelH = label.lineSize(skin);
	const int controlX = stacked ? pad : pad + labelWidth + m.gap * 3 / 2;
	const int controlY = stacked ? padY + labelH + m.gap / 2 : padY;
	const int available = std::max(0, width() - controlX - pad);
	const int controlW = stretchControl ? available : std::min(control->idealWidth(), available);
	control->setGeometry(controlX, controlY, controlW, control->height());
	const int controlH = control->idealHeight();
	control->setGeometry(controlX, controlY, controlW, controlH);
	labelTop = stacked ? padY : padY + std::max(0, (std::min(controlH, m.buttonHeight) - labelH) / 2);
	descriptionTop = controlY + controlH + m.gap / 2;
	laidOutHeight = (description.empty() ? controlY + controlH : descriptionTop + description.lineSize(skin)) + padY;
}

int32_t CampaignOptionRow::idealHeight()
{
	layOut();
	return laidOutHeight;
}

void CampaignOptionRow::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const int pad = optionRowPad(m);
	const int labelW = stacked ? std::max(0, width() - 2 * pad) : labelWidth;
	label.drawLeft(skin, WzRect(rect.x() + pad, rect.y() + labelTop, labelW, label.lineSize(skin)), skin.colors().text2);
	if (!description.empty())
	{
		const int x = rect.x() + control->x();
		description.drawLeft(skin, WzRect(x, rect.y() + descriptionTop, std::max(0, rect.right() - pad - x), description.lineSize(skin)), skin.colors().label);
	}
	if (divider)
	{
		skin.drawDivider(rect.left() + pad, rect.right() - pad, rect.bottom() - 1);
	}
}

/// A choice from a few: segments when they fit the width, else a stepper through the choices. It can have a help
/// button after them.
class CampaignChoiceControl : public WIDGET
{
public:
	typedef std::function<void (size_t index)> OnChange;
	void initialize(const std::vector<WzString> &labels, size_t selected);
	void setOnChange(const OnChange &handler) { onChange = handler; }
	void setHelpButton(const WzString &tip, const std::function<void ()> &onHelp);
	const std::shared_ptr<MenuChoiceBar> &getSegments() const { return segments; }
	const std::shared_ptr<MenuStepper> &getStepper() const { return stepper; }
	const std::shared_ptr<MenuButton> &getHelpButton() const { return helpButton; }

	void geometryChanged() override;
	int32_t idealWidth() override { return segments->idealWidth() + helpWidth(); }
	int32_t idealHeight() override;

private:
	/// The help button's width and the gap before it (0 without one)
	int helpWidth();

	std::shared_ptr<MenuChoiceBar> segments;
	std::shared_ptr<MenuStepper> stepper;
	std::shared_ptr<MenuButton> helpButton;
	OnChange onChange;
};

void CampaignChoiceControl::initialize(const std::vector<WzString> &labels, size_t selected)
{
	segments = MenuChoiceBar::makeSegments(labels);
	segments->setEvenWidths(false);
	segments->setSelectedIndex(selected);
	const int last = static_cast<int>(std::max<size_t>(labels.size(), 1)) - 1;
	stepper = MenuStepper::make(static_cast<int>(selected), 0, last);
	stepper->setFormat([labels](int value) {
		return (value >= 0 && static_cast<size_t>(value) < labels.size()) ? labels[static_cast<size_t>(value)] : WzString();
	});
	std::weak_ptr<CampaignChoiceControl> weakSelf = std::static_pointer_cast<CampaignChoiceControl>(shared_from_this());
	segments->setOnChange([weakSelf](MenuChoiceBar &, size_t index) {
		if (auto self = weakSelf.lock())
		{
			self->stepper->setValue(static_cast<int>(index));
			if (self->onChange)
			{
				self->onChange(index);
			}
		}
	});
	stepper->setOnChange([weakSelf](MenuStepper &, int value) {
		if (auto self = weakSelf.lock())
		{
			self->segments->setSelectedIndex(static_cast<size_t>(std::max(0, value)));
			if (self->onChange)
			{
				self->onChange(static_cast<size_t>(std::max(0, value)));
			}
		}
	});
	attach(segments);
	attach(stepper);
}

void CampaignChoiceControl::setHelpButton(const WzString &tip, const std::function<void ()> &onHelp)
{
	helpButton = MenuButton::make(WzString(), MenuButtonKind::Ghost, MenuIcon::Info);
	helpButton->setTip(tip.toUtf8());
	helpButton->setOnClick([onHelp](MenuControl &) {
		if (onHelp)
		{
			onHelp();
		}
	});
	attach(helpButton);
}

int CampaignChoiceControl::helpWidth()
{
	if (!helpButton)
	{
		return 0;
	}
	const MenuMetrics &m = currentMenuSkin().metrics();
	return m.gap / 2 + std::max(segments->idealHeight(), m.minTouchHeight);
}

int32_t CampaignChoiceControl::idealHeight()
{
	const int h = std::max(segments->idealHeight(), stepper->idealHeight());
	return helpButton ? std::max(h, currentMenuSkin().metrics().minTouchHeight) : h;
}

void CampaignChoiceControl::geometryChanged()
{
	const int available = std::max(0, width() - helpWidth());
	const bool fits = segments->idealWidth() <= available;
	segments->show(fits);
	stepper->show(!fits);
	const int h = fits ? segments->idealHeight() : stepper->idealHeight();
	const int top = std::max(0, (height() - h) / 2);
	segments->setGeometry(0, top, std::min(available, segments->idealWidth()), h);
	stepper->setGeometry(0, top, std::min(available, std::max(stepper->idealWidth(), available * 2 / 3)), h);
	if (helpButton)
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		const int size = std::max(h, m.minTouchHeight);
		const int shownRight = fits ? segments->width() : stepper->width();
		helpButton->setGeometry(shownRight + m.gap / 2, std::max(0, (height() - size) / 2), size, size);
	}
}

/// The enabled tweaks as chips (not in Compact), and the button that edits them
class CampaignTweaksControl : public WIDGET
{
public:
	void initialize(const std::function<void ()> &onEdit);
	void setChips(const std::vector<WzString> &labels);
	const std::shared_ptr<MenuButton> &getEditButton() const { return editButton; }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(width(), true); }
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override { return layOut(width(), false); }

private:
	/// Lays out the chips and the button for a width: the height they take
	int layOut(int forWidth, bool apply);

	std::vector<std::unique_ptr<MenuText>> chips;
	std::vector<WzRect> chipRects;
	std::shared_ptr<MenuButton> editButton;
};

void CampaignTweaksControl::initialize(const std::function<void ()> &onEdit)
{
	editButton = MenuButton::make(_("Edit tweaks"), MenuButtonKind::Secondary, MenuIcon::Settings);
	editButton->setOnClick([onEdit](MenuControl &) {
		if (onEdit)
		{
			onEdit();
		}
	});
	attach(editButton);
}

void CampaignTweaksControl::setChips(const std::vector<WzString> &labels)
{
	chips.clear();
	for (const auto &label : labels)
	{
		auto text = std::make_unique<MenuText>(MenuFont::Badge);
		text->setText(label);
		chips.push_back(std::move(text));
	}
	layOut(width(), true);
}

int CampaignTweaksControl::layOut(int forWidth, bool apply)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const bool showChips = skin.size() != MenuSize::Compact;
	const int gap = m.gap / 2;
	int x = 0;
	int y = 0;
	int lineH = 0;
	std::vector<WzRect> rects;
	for (const auto &chip : chips)
	{
		if (!showChips)
		{
			break;
		}
		const WzSize size = MenuBadge::sizeFor(*chip, skin);
		const int w = std::min(size.width(), std::max(1, forWidth));
		if (x > 0 && x + w > forWidth)
		{
			x = 0;
			y += lineH + gap;
			lineH = 0;
		}
		rects.emplace_back(x, y, w, size.height());
		x += w + gap;
		lineH = std::max(lineH, size.height());
	}
	// The button goes on a line of its own, under the chips
	if (!rects.empty())
	{
		y += lineH + m.gap;
	}
	const int buttonW = std::min(editButton->idealWidth(), std::max(1, forWidth));
	const int buttonH = editButton->idealHeight();
	if (apply)
	{
		editButton->setGeometry(0, y, buttonW, buttonH);
		chipRects = std::move(rects);
	}
	return y + buttonH;
}

void CampaignTweaksControl::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.size() == MenuSize::Compact)
	{
		return;
	}
	const int x0 = xOffset + x();
	const int y0 = yOffset + y();
	for (size_t i = 0; i < chips.size() && i < chipRects.size(); ++i)
	{
		const WzRect &rect = chipRects[i];
		MenuBadge::draw(*chips[i], MenuTone::Muted, WzRect(x0 + rect.x(), y0 + rect.y(), rect.width(), rect.height()), skin);
	}
}

/// The details pane: a card with the header, the info bar and the options in a scrolling list
class CampaignDetail : public WIDGET
{
public:
	void initialize();
	void setParts(const std::vector<std::shared_ptr<WIDGET>> &parts, const std::vector<std::shared_ptr<CampaignOptionRow>> &optionRows);
	const std::shared_ptr<MenuFadeScrollList> &getBody() const { return body; }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

private:
	/// Stacks every option row when a control that doesn't fit beside its label fits below it
	void stackOptions();

	std::shared_ptr<MenuFadeScrollList> body;
	std::vector<std::shared_ptr<CampaignOptionRow>> options;
};

void CampaignDetail::initialize()
{
	body = MenuFadeScrollList::make();
	body->setItemSpacing(0);
	attach(body);
}

void CampaignDetail::setParts(const std::vector<std::shared_ptr<WIDGET>> &parts, const std::vector<std::shared_ptr<CampaignOptionRow>> &optionRows)
{
	options = optionRows;
	stackOptions();
	body->clear();
	for (const auto &part : parts)
	{
		body->addItem(part);
	}
	body->scrollToItem(0);
}

void CampaignDetail::stackOptions()
{
	// (the rows' width in the list, less its scroll bar when the skin's takes room)
	const bool scrollbarTakesRoom = currentMenuSkin().scrollbarStyle() != ScrollBarStyle::Overlay;
	const int rowWidth = std::max(0, width() - 2 - (scrollbarTakesRoom ? body->list()->getScrollbarWidth() : 0));
	const bool stack = std::any_of(options.begin(), options.end(), [rowWidth](const std::shared_ptr<CampaignOptionRow> &option) {
		return !option->fitsBeside(rowWidth) && option->fitsStacked(rowWidth);
	});
	bool changed = false;
	for (const auto &option : options)
	{
		changed = option->setStacked(stack) || changed;
	}
	if (changed)
	{
		for (const auto &option : options)
		{
			option->setGeometry(option->x(), option->y(), option->width(), option->idealHeight());
		}
		body->list()->setLayoutDirty();
	}
}

void CampaignDetail::geometryChanged()
{
	stackOptions();
	// (inside the card's border)
	body->setGeometry(1, 1, std::max(0, width() - 2), std::max(0, height() - 2));
}

void CampaignDetail::display(int xOffset, int yOffset)
{
	currentMenuSkin().drawCard(widgetRect(*this, xOffset, yOffset), MenuState());
}

// MARK: - The tweaks dialog

/// A tweak option: its name, its description (wrapped to as many lines as it takes) and its switch at the right.
/// Activating the row flips the switch.
class CampaignTweakRow : public MenuControl
{
public:
	static std::shared_ptr<CampaignTweakRow> make(const WzString &name, const WzString &about, const std::shared_ptr<MenuToggle> &rowToggle);

	const WzString &getTitle() const { return title.getText(); }
	const std::shared_ptr<MenuToggle> &getToggle() const { return toggle; }

	void activate() override;
	bool handleKey(MenuKey key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override;

private:
	void layOut();

	MenuText title{MenuFont::BodyBold};
	std::shared_ptr<MenuParagraph> description;
	std::shared_ptr<MenuToggle> toggle;
	bool hasDescription = false;
	int titleTop = 0;
	int laidOutHeight = 0;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

std::shared_ptr<CampaignTweakRow> CampaignTweakRow::make(const WzString &name, const WzString &about, const std::shared_ptr<MenuToggle> &rowToggle)
{
	auto row = std::make_shared<CampaignTweakRow>();
	row->title.setText(name);
	row->hasDescription = !about.isEmpty();
	row->description = MenuParagraph::make(about, MenuFont::RowSub, true);
	row->description->setTransparentToMouse(true);
	row->attach(row->description);
	row->toggle = rowToggle;
	row->attach(rowToggle);
	return row;
}

void CampaignTweakRow::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const int toggleW = toggle->idealWidth();
	const int toggleH = toggle->idealHeight();
	const int textW = std::max(0, width() - 2 * m.rowPadX - toggleW - m.rowGap);
	const int titleH = title.lineSize(skin);
	description->show(hasDescription);
	description->setGeometry(m.rowPadX, 0, textW, description->height());
	const int descriptionH = hasDescription ? description->idealHeight() : 0;
	const int textH = titleH + descriptionH;
	laidOutHeight = std::max(m.rowHeight, textH + 2 * (m.gap * 3 / 4));
	titleTop = (laidOutHeight - textH) / 2;
	description->setGeometry(m.rowPadX, titleTop + titleH, textW, descriptionH);
	toggle->setGeometry(width() - m.rowPadX - toggleW, (laidOutHeight - toggleH) / 2, toggleW, toggleH);
}

int32_t CampaignTweakRow::idealHeight()
{
	layOut();
	return laidOutHeight;
}

void CampaignTweakRow::activate()
{
	toggle->activate();
}

bool CampaignTweakRow::handleKey(MenuKey key)
{
	if ((key == MenuKey::Left || key == MenuKey::Right) && toggle->handleKey(key))
	{
		return true;
	}
	return MenuControl::handleKey(key);
}

void CampaignTweakRow::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	MenuState state = menuState();
	// (pointing at its switch lights the row too)
	state.hover = state.hover || toggle->menuState().hover;
	skin.drawRow(rect, state, true);
	const int x0 = rect.x() + m.rowPadX;
	const int x1 = rect.x() + toggle->x() - m.rowGap;
	// A tweak that's off has dimmer text, a little brighter under the pointer or the focus
	PIELIGHT titleColour = skin.rowTextColor(state);
	nonstd::optional<PIELIGHT> aboutColour;
	if (!toggle->isOn())
	{
		const MenuColors &c = skin.colors();
		const bool lit = state.hover || state.focused;
		if (skin.id() == MenuSkinId::Classic)
		{
			// (the original's darker purples)
			titleColour = lit ? pal_RGBA(0xa0, 0xa0, 0xff, 255) : pal_RGBA(0x80, 0x80, 0xd8, 255);
			aboutColour = lit ? pal_RGBA(0x70, 0x70, 0xc8, 255) : pal_RGBA(0x5c, 0x5c, 0xb0, 255);
		}
		else
		{
			titleColour = lit ? c.text2 : menuMixColors(c.text2, c.panelSolid, 0.35f);
			aboutColour = lit ? c.label : menuMixColors(c.label, c.panelSolid, 0.45f);
		}
	}
	description->setColour(aboutColour);
	title.drawLeft(skin, WzRect(x0, rect.y() + titleTop, std::max(0, x1 - x0), title.lineSize(skin)), titleColour);
	// The ring on the row's own edge (a list would cut it outside)
	const int inset = static_cast<int>(std::ceil(m.focusRingGap + m.focusRingWidth));
	drawFocus(WzRect(rect.x() + inset, rect.y() + inset, rect.width() - 2 * inset, rect.height() - 2 * inset));
}

/// A dialog over the Campaign screen: the campaign's name over its title, a scrolling list, and key hints and
/// buttons at the foot, ending with Done
class CampaignDialog : public WIDGET
{
public:
	typedef std::function<void ()> Handler;
	void close();
	virtual std::vector<PlayPart> describe() const;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;

protected:
	/// Builds the header, the list and Done. The subclass then fills the list and adds its other buttons.
	void initializeDialog(const WzString &campaignName, const WzString &titleText, const Handler &closedHandler);
	/// Adds a button to the foot, left of the ones added before it (the name is for tests)
	void addButton(const std::string &name, const std::shared_ptr<MenuButton> &button);
	/// The controls in the list that take the keyboard's focus, in order
	virtual std::vector<std::shared_ptr<MenuControl>> listFocusables() const { return {}; }
	void layOut();

	MenuText note{MenuFont::Small};  ///< at the header's right, ex. "4 of 12 on"
	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<MenuKeyHints> keyHints;

private:
	std::vector<std::shared_ptr<MenuControl>> focusables() const;
	void moveFocus(int direction);
	void setFocus(const std::shared_ptr<MenuControl> &control);

	Handler onClosed;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText title{MenuFont::Title};
	std::shared_ptr<MenuButton> backButton;
	std::vector<std::pair<std::string, std::shared_ptr<MenuButton>>> buttons;  ///< right to left, Done first
	std::weak_ptr<MenuControl> focus;
	uint32_t skinGeneration = UINT32_MAX;
	int laidOutScreenW = 0;
	int laidOutScreenH = 0;
	WzRect laidOutSafeArea;
	bool closed = false;
};

void CampaignDialog::initializeDialog(const WzString &campaignName, const WzString &titleText, const Handler &closedHandler)
{
	onClosed = closedHandler;
	eyebrow.setText(campaignName.toUpper());
	title.setText(titleText);
	std::weak_ptr<CampaignDialog> weakSelf = std::static_pointer_cast<CampaignDialog>(shared_from_this());
	auto closeHandler = [weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->close();
		}
	};

	backButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Back);
	backButton->setTip(_("Close"));
	backButton->setOnClick(closeHandler);
	attach(backButton);

	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);

	auto doneButton = MenuButton::make(_("Done"), MenuButtonKind::Primary, MenuIcon::Check);
	doneButton->setOnClick(closeHandler);
	addButton("done", doneButton);
	keyHints = MenuKeyHints::make();
	keyHints->addHint("Esc", _("Close"));
	attach(keyHints);
}

void CampaignDialog::addButton(const std::string &name, const std::shared_ptr<MenuButton> &button)
{
	buttons.emplace_back(name, button);
	attach(button);
}

void CampaignDialog::close()
{
	if (closed)
	{
		return;
	}
	closed = true;
	auto handler = onClosed;
	widgScheduleTask([handler]() {
		if (handler)
		{
			handler();
		}
	});
}

void CampaignDialog::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	const bool compact = layout.compact();
	skinGeneration = skin.generation();
	const WzRect safe = layout.safeArea();
	laidOutScreenW = layout.screenWidth();
	laidOutScreenH = layout.screenHeight();
	laidOutSafeArea = safe;
	WzRect rect;
	if (compact)
	{
		rect = WzRect(safe.x() + 8, safe.y() + 8, std::max(0, safe.width() - 16), std::max(0, safe.height() - 16));
	}
	else
	{
		const int w = std::min(layout.area().width(), scaled(640, m));
		const int marginY = std::min(scaled(50, m), safe.height() / 10);
		rect = WzRect(layout.dialogX(w), safe.y() + marginY, w, std::max(0, safe.height() - 2 * marginY));
	}
	const int pad = m.panelPadX;
	const MenuHeaderLines lines = MenuHeaderLines::make(skin, true);
	const int listTop = m.panelPadTop + lines.height + m.headerGap;
	const int barH = m.buttonHeight;
	if (!compact)
	{
		// Only as tall as its list needs
		list->setGeometry(pad, listTop, std::max(0, rect.width() - 2 * pad), std::max(0, rect.height() - listTop));
		const int needed = listTop + list->idealHeight() + m.barGap + barH + m.panelPadBottom;
		if (needed < rect.height())
		{
			rect = WzRect(rect.x(), layout.dialogY(needed), rect.width(), needed);
		}
	}
	setGeometry(rect.x(), rect.y(), rect.width(), rect.height());

	backButton->setGeometry(pad, m.panelPadTop + (lines.height - m.buttonHeight) / 2, m.buttonHeight, m.buttonHeight);
	const int barTop = rect.height() - m.panelPadBottom - barH;
	list->setGeometry(pad, listTop, std::max(0, rect.width() - 2 * pad), std::max(0, barTop - m.barGap - listTop));
	int right = rect.width() - pad;
	for (size_t i = 0; i < buttons.size(); ++i)
	{
		// (Done keeps a width of its own, the others take what's left)
		const auto &button = buttons[i].second;
		const int w = i == 0 ? std::max(button->idealWidth(), scaled(110, m)) : std::min(button->idealWidth(), std::max(0, right - pad));
		button->setGeometry(right - w, barTop, w, barH);
		right -= w + m.gap;
	}
	keyHints->show(!compact);
	keyHints->setGeometry(pad, barTop, std::max(0, std::min(keyHints->idealWidth(), right - pad)), barH);
}

std::vector<std::shared_ptr<MenuControl>> CampaignDialog::focusables() const
{
	std::vector<std::shared_ptr<MenuControl>> controls = listFocusables();
	for (auto it = buttons.rbegin(); it != buttons.rend(); ++it)
	{
		if (it->second->focusable())
		{
			controls.push_back(it->second);
		}
	}
	return controls;
}

void CampaignDialog::setFocus(const std::shared_ptr<MenuControl> &control)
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

void CampaignDialog::moveFocus(int direction)
{
	const auto controls = focusables();
	if (controls.empty())
	{
		return;
	}
	auto it = std::find(controls.begin(), controls.end(), focus.lock());
	size_t index = 0;
	if (it == controls.end())
	{
		index = direction > 0 ? 0 : controls.size() - 1;
	}
	else
	{
		const size_t at = static_cast<size_t>(it - controls.begin());
		index = direction > 0 ? std::min(at + 1, controls.size() - 1) : (at > 0 ? at - 1 : 0);
	}
	setFocus(controls[index]);
}

void CampaignDialog::run(W_CONTEXT *)
{
	const MenuLayout &layout = MenuLayout::current();
	if (currentMenuSkin().generation() != skinGeneration || layout.screenWidth() != laidOutScreenW || layout.screenHeight() != laidOutScreenH || !(layout.safeArea() == laidOutSafeArea))
	{
		layOut();
	}
	if (closed)
	{
		return;
	}
	auto control = focus.lock();
	if (control && !control->focusable())
	{
		setFocus(nullptr);
		control.reset();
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
	else if (keyPressed(KEY_LEFTARROW) || keyPressed(KEY_RIGHTARROW))
	{
		const MenuKey key = keyPressed(KEY_LEFTARROW) ? MenuKey::Left : MenuKey::Right;
		if (!control || !control->handleKey(key))
		{
			moveFocus(key == MenuKey::Left ? -1 : 1);
		}
	}
	else if (keyPressed(KEY_SPACE) || keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER))
	{
		inputLoseFocus();
		if (control)
		{
			control->handleKey(MenuKey::Activate);
		}
		else if (!keyPressed(KEY_SPACE))
		{
			close();
		}
	}
	if (focus.lock() && (mousePressed(MOUSE_LMB) || mousePressed(MOUSE_RMB)))
	{
		setFocus(nullptr);
	}
}

void CampaignDialog::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	skin.drawDialogFrame(rect);
	const MenuHeaderLines lines = MenuHeaderLines::make(skin, true);
	const int top = rect.y() + m.panelPadTop;
	const int left = rect.x() + backButton->x() + backButton->width() + m.headerGap;
	const int right = rect.right() - m.panelPadX;
	const int noteW = std::min(note.naturalWidth(skin), std::max(0, (right - left) / 3));
	note.drawRight(skin, WzRect(right - noteW, top, noteW, lines.height), skin.colors().text2);
	const int titleRight = right - noteW - (noteW > 0 ? m.gap : 0);
	if (lines.crumbHeight > 0)
	{
		eyebrow.drawLeft(skin, WzRect(left, top + lines.crumbTop, std::max(0, titleRight - left), lines.crumbHeight), skin.colors().accentText);
	}
	title.drawLeft(skin, WzRect(left, top + lines.titleTop, std::max(0, titleRight - left), lines.titleHeight), skin.colors().text);
	if (skin.id() == MenuSkinId::Modern)
	{
		const int barTop = rect.bottom() - m.panelPadBottom - m.buttonHeight - m.barGap / 2;
		skin.drawDivider(rect.left() + m.panelPadX, rect.right() - m.panelPadX, barTop);
	}
}

std::vector<PlayPart> CampaignDialog::describe() const
{
	std::vector<PlayPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	parts.push_back(PlayPart{"dialog", screenGeometry(), true, false, 0, title.getText().toUtf8()});
	parts.push_back(PlayPart{"dialog-list", list->screenGeometry(), true, false, 0, ""});
	parts.push_back(PlayPart{"dialog-button:back", backButton->screenGeometry(), true, false, m.minTouchHeight, ""});
	for (auto it = buttons.rbegin(); it != buttons.rend(); ++it)
	{
		parts.push_back(PlayPart{"dialog-button:" + it->first, it->second->screenGeometry(), true, false, m.minTouchHeight, ""});
	}
	parts.push_back(PlayPart{"dialog-hints", keyHints->screenGeometry(), playShownOnScreen(keyHints), false, 0, ""});
	return parts;
}

/// The tweak options: each one with its description and switch, then Reset to defaults and Done
class CampaignTweaksDialog : public CampaignDialog
{
public:
	void initialize(const WzString &campaignName, const std::shared_ptr<std::vector<WzCampaignTweakOptionSetting>> &settings, const Handler &changed, const Handler &closedHandler);
	std::vector<PlayPart> describe() const override;

protected:
	std::vector<std::shared_ptr<MenuControl>> listFocusables() const override;

private:
	void refresh();
	void resetToDefaults();

	std::shared_ptr<std::vector<WzCampaignTweakOptionSetting>> tweaks;
	Handler onChanged;
	std::vector<std::pair<size_t, std::shared_ptr<CampaignTweakRow>>> rows;
	std::shared_ptr<MenuButton> resetButton;
};

static size_t editableTweaks(const std::vector<WzCampaignTweakOptionSetting> &tweaks)
{
	return static_cast<size_t>(std::count_if(tweaks.begin(), tweaks.end(), [](const WzCampaignTweakOptionSetting &option) { return option.editable; }));
}

static size_t enabledTweaks(const std::vector<WzCampaignTweakOptionSetting> &tweaks)
{
	return static_cast<size_t>(std::count_if(tweaks.begin(), tweaks.end(), [](const WzCampaignTweakOptionSetting &option) { return option.editable && option.currentValue; }));
}

static WzString tweaksCountText(const std::vector<WzCampaignTweakOptionSetting> &tweaks)
{
	// TRANSLATORS: how many of a campaign's tweak options are on, ex. "4 of 12 on"
	return playFromUtf8(astringf(_("%zu of %zu on"), enabledTweaks(tweaks), editableTweaks(tweaks)));
}

void CampaignTweaksDialog::initialize(const WzString &campaignName, const std::shared_ptr<std::vector<WzCampaignTweakOptionSetting>> &settings, const Handler &changed, const Handler &closedHandler)
{
	tweaks = settings;
	onChanged = changed;
	initializeDialog(campaignName, _("Tweak options"), closedHandler);
	std::weak_ptr<CampaignTweaksDialog> weakSelf = std::static_pointer_cast<CampaignTweaksDialog>(shared_from_this());
	for (size_t i = 0; i < tweaks->size(); ++i)
	{
		const auto &option = (*tweaks)[i];
		if (!option.editable)
		{
			continue;
		}
		auto toggle = MenuToggle::make(option.currentValue);
		toggle->setOnChange([weakSelf, i](MenuToggle &, bool on) {
			if (auto self = weakSelf.lock())
			{
				(*self->tweaks)[i].currentValue = on;
				self->refresh();
				if (self->onChanged)
				{
					self->onChanged();
				}
			}
		});
		auto row = CampaignTweakRow::make(option.displayName, option.description, toggle);
		list->addItem(row);
		rows.emplace_back(i, row);
	}

	resetButton = MenuButton::make(_("Reset to defaults"), MenuButtonKind::Secondary, MenuIcon::Refresh);
	resetButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->resetToDefaults();
		}
	});
	addButton("reset", resetButton);
	keyHints->addHint(_("Space"), _("Toggle"));
	refresh();
	layOut();
}

std::vector<std::shared_ptr<MenuControl>> CampaignTweaksDialog::listFocusables() const
{
	std::vector<std::shared_ptr<MenuControl>> controls;
	for (const auto &entry : rows)
	{
		controls.push_back(entry.second);
	}
	return controls;
}

void CampaignTweaksDialog::refresh()
{
	note.setText(tweaksCountText(*tweaks));
	resetButton->setDisabled(std::none_of(tweaks->begin(), tweaks->end(), [](const WzCampaignTweakOptionSetting &option) {
		return option.editable && option.currentValue != option.defaultValue;
	}));
}

void CampaignTweaksDialog::resetToDefaults()
{
	for (auto &entry : rows)
	{
		auto &option = (*tweaks)[entry.first];
		option.currentValue = option.defaultValue;
		entry.second->getToggle()->setOn(option.currentValue, true);
	}
	refresh();
	if (onChanged)
	{
		onChanged();
	}
}

std::vector<PlayPart> CampaignTweaksDialog::describe() const
{
	std::vector<PlayPart> parts = CampaignDialog::describe();
	const MenuMetrics &m = currentMenuSkin().metrics();
	const WzRect listRect = list->screenGeometry();
	std::vector<PlayPart> rowParts;
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const WzRect rect = rows[i].second->screenGeometry();
		const bool inList = rect.bottom() > listRect.top() && rect.top() < listRect.bottom();
		rowParts.push_back(PlayPart{"dialog-row:" + std::to_string(i), rect, playShownOnScreen(rows[i].second) && inList, false, m.minTouchHeight, rows[i].second->getTitle().toUtf8()});
	}
	// (after the dialog and its list)
	parts.insert(parts.begin() + 2, rowParts.begin(), rowParts.end());
	return parts;
}

/// One balance in the balance help: its name over what it is
class CampaignBalanceHelpEntry : public WIDGET
{
public:
	static std::shared_ptr<CampaignBalanceHelpEntry> make(const WzString &name, const WzString &about);
	const WzString &getName() const { return name.getText(); }
	/// The first entry, under the intro: more room above it
	void setFirst(bool newFirst) { first = newFirst; laidOutWidth = -1; }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return 400; }
	int32_t idealHeight() override;

private:
	void layOut();

	int topPad(const MenuSkin &skin) const { return skin.metrics().gap * (first ? 2 : 1); }

	MenuText name{MenuFont::BodyBold};
	std::shared_ptr<MenuParagraph> about;
	bool first = false;
	int laidOutHeight = 0;
	int laidOutWidth = -1;
	uint32_t laidOutGeneration = UINT32_MAX;
};

std::shared_ptr<CampaignBalanceHelpEntry> CampaignBalanceHelpEntry::make(const WzString &name, const WzString &about)
{
	auto entry = std::make_shared<CampaignBalanceHelpEntry>();
	entry->name.setText(name);
	entry->about = MenuParagraph::make(about, MenuFont::Body, true);
	entry->about->setTransparentToMouse(true);
	entry->attach(entry->about);
	entry->setTransparentToMouse(true);
	return entry;
}

void CampaignBalanceHelpEntry::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	if (laidOutWidth == width() && laidOutGeneration == skin.generation())
	{
		return;
	}
	laidOutWidth = width();
	laidOutGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const int padY = m.gap;
	const int aboutTop = topPad(skin) + name.lineSize(skin) + m.gap / 2;
	about->setGeometry(0, aboutTop, width(), about->height());
	const int aboutH = about->idealHeight();
	about->setGeometry(0, aboutTop, width(), aboutH);
	laidOutHeight = aboutTop + aboutH + padY;
}

int32_t CampaignBalanceHelpEntry::idealHeight()
{
	layOut();
	return laidOutHeight;
}

void CampaignBalanceHelpEntry::display(int xOffset, int yOffset)
{
	layOut();
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	name.drawLeft(skin, WzRect(rect.x(), rect.y() + topPad(skin), rect.width(), name.lineSize(skin)), skin.colors().text);
}

/// What the original campaign's balances are: the intro, then each balance's name and longer description
class CampaignBalanceHelpDialog : public CampaignDialog
{
public:
	void initialize(const WzString &campaignName, const std::vector<CampaignBalanceChoice> &balances, const Handler &closedHandler);
	std::vector<PlayPart> describe() const override;

private:
	std::vector<std::shared_ptr<CampaignBalanceHelpEntry>> entries;
};

void CampaignBalanceHelpDialog::initialize(const WzString &campaignName, const std::vector<CampaignBalanceChoice> &balances, const Handler &closedHandler)
{
	initializeDialog(campaignName, _("About balance options"), closedHandler);
	auto intro = MenuParagraph::make(campaignBalanceHelpIntro(), MenuFont::Body, false);
	intro->setTransparentToMouse(true);
	list->addItem(intro);
	for (const auto &balance : balances)
	{
		auto entry = CampaignBalanceHelpEntry::make(balance.displayName, balance.helpDescription.isEmpty() ? balance.description : balance.helpDescription);
		entry->setFirst(entries.empty());
		list->addItem(entry);
		entries.push_back(entry);
	}
	layOut();
}

std::vector<PlayPart> CampaignBalanceHelpDialog::describe() const
{
	std::vector<PlayPart> parts = CampaignDialog::describe();
	const WzRect listRect = list->screenGeometry();
	std::vector<PlayPart> entryParts;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		const WzRect rect = entries[i]->screenGeometry();
		const bool inList = rect.bottom() > listRect.top() && rect.top() < listRect.bottom();
		entryParts.push_back(PlayPart{"dialog-entry:" + std::to_string(i), rect, playShownOnScreen(entries[i]) && inList, false, 0, entries[i]->getName().toUtf8()});
	}
	parts.insert(parts.begin() + 2, entryParts.begin(), entryParts.end());
	return parts;
}

// MARK: - The screen

std::shared_ptr<MenuScreenFrame> CampaignScreen::makeScreen(const std::function<void ()> &onBack)
{
	auto frame = MenuScreenFrame::make(_("Campaign"), MenuPanelWidth::Wide);
	frame->setActionBarDivider(false);
	// (room for the options beside their labels)
	frame->setPreferredPanelWidth(900);
	frame->setBreadcrumb({WzString(_("Play"))});
	if (onBack)
	{
		frame->setOnBack(onBack);
	}
	auto screen = std::make_shared<CampaignScreen>();
	screen->frame = frame;
	screen->build();
	frame->setContent(screen);
	screen->buildActions();
	return frame;
}

std::shared_ptr<CampaignScreen> CampaignScreen::fromScreen(const std::shared_ptr<MenuScreenFrame> &frame)
{
	return frame ? std::dynamic_pointer_cast<CampaignScreen>(frame->content()) : nullptr;
}

CampaignScreen::~CampaignScreen()
{
	if (dialogScreen)
	{
		widgRemoveOverlayScreen(dialogScreen);
	}
}

void CampaignScreen::build()
{
	tweaks = std::make_shared<std::vector<WzCampaignTweakOptionSetting>>();
	balances = listCampaignBalanceChoices({});
	balances.erase(std::remove_if(balances.begin(), balances.end(), [](const CampaignBalanceChoice &choice) { return !choice.available; }), balances.end());
	entries.push_back(makeOriginalCampaign());

	list = MenuFadeScrollList::make();
	list->setItemSpacing(4);
	attach(list);
	detail = std::make_shared<CampaignDetail>();
	detail->initialize();
	attach(detail);
	rebuildList();

	// The mods are read again each time, in the background. To open at its final layout, the screen starts with the
	// mods as last read, or the first time waits a moment for them.
	auto pending = std::make_shared<PendingCampaignMods>();
	std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
	loadCampaignModsAsync([weakSelf, pending](std::vector<WzCampaignModInfo> mods) {
		{
			std::lock_guard<std::mutex> guard(pending->lock);
			pending->mods = std::move(mods);
			pending->done = true;
		}
		pending->ready.notify_all();
		wzAsyncExecOnMainThread([weakSelf, pending]() {
			auto self = weakSelf.lock();
			if (self && !(self->modsRead && sameCampaignMods(self->campaignMods, pending->mods)))
			{
				self->setCampaignMods(pending->mods);
			}
		});
	});
	if (lastCampaignMods.has_value())
	{
		setCampaignMods(lastCampaignMods.value());
	}
	else
	{
		std::unique_lock<std::mutex> guard(pending->lock);
		if (pending->ready.wait_for(guard, std::chrono::milliseconds(FIRST_MODS_WAIT_MS), [&pending]() { return pending->done; }))
		{
			std::vector<WzCampaignModInfo> mods = pending->mods;
			guard.unlock();
			setCampaignMods(std::move(mods));
		}
	}
}

void CampaignScreen::buildActions()
{
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	actionsCompact = MenuLayout::current().compact();
	actionsBuilt = true;
	screenFrame->clearActions();
	keyHints.reset();
	if (!actionsCompact)
	{
		keyHints = MenuKeyHints::make();
		keyHints->addHint("Esc", _("Back"));
		keyHints->addHint("\xE2\x86\x91\xE2\x86\x93", _("Campaign"));
		keyHints->addHint(_("Enter"), _("Start"));
		screenFrame->addAction(keyHints, true);
	}
	startButton = MenuButton::make(_("Start game"), MenuButtonKind::Primary, MenuIcon::Play);
	std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
	startButton->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->startGame();
		}
	});
	auto row = selectedRow();
	startButton->setDisabled(!row || !row->getEntry()->compatible || row->getEntry()->files.empty());
	screenFrame->addAction(startButton);
}

void CampaignScreen::setCampaignMods(std::vector<WzCampaignModInfo> mods)
{
	debug(LOG_INFO, "Found %zu campaign mods", mods.size());
	modsRead = true;
	lastCampaignMods = mods;
	campaignMods = std::move(mods);
	const WzString chosenBalance = balanceIndex < balances.size() ? balances[balanceIndex].displayName : WzString();
	balances = listCampaignBalanceChoices(campaignMods);
	balances.erase(std::remove_if(balances.begin(), balances.end(), [](const CampaignBalanceChoice &choice) { return !choice.available; }), balances.end());
	balanceIndex = 0;
	for (size_t i = 0; i < balances.size(); ++i)
	{
		if (balances[i].displayName == chosenBalance)
		{
			balanceIndex = i;
		}
	}
	entries.resize(1);
	for (const auto &mod : campaignMods)
	{
		if (mod.type == WzModType::AlternateCampaign)
		{
			entries.push_back(makeModCampaign(mod));
		}
	}
	rebuildList();
}

void CampaignScreen::rebuildList()
{
	auto previous = selectedRow();
	const std::string selectedKey = previous ? previous->getEntry()->key : std::string();
	list->clear();
	rows.clear();
	modsLabel.reset();
	std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
	std::shared_ptr<CampaignRow> keep;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		if (i == 1)
		{
			modsLabel = MenuSectionLabel::make(WzString(_("Additional campaigns")).toUpper());
			modsLabel->setMuted(true);
			list->addItem(modsLabel);
		}
		auto row = std::make_shared<CampaignRow>(entries[i]);
		std::weak_ptr<CampaignRow> weakRow = row;
		row->setOnClick([weakSelf, weakRow](MenuControl &) {
			auto self = weakSelf.lock();
			auto clicked = weakRow.lock();
			if (self && clicked)
			{
				self->select(clicked);
			}
		});
		row->setOnStart([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->startGame();
			}
		});
		list->addItem(row);
		rows.push_back(row);
		if (entries[i]->key == selectedKey)
		{
			keep = row;
		}
	}
	select(keep ? keep : rows.front());
}

std::shared_ptr<CampaignRow> CampaignScreen::selectedRow() const
{
	for (const auto &row : rows)
	{
		if (row->isSelected())
		{
			return row;
		}
	}
	return nullptr;
}

void CampaignScreen::select(const std::shared_ptr<CampaignRow> &row)
{
	auto previous = selectedRow();
	for (const auto &other : rows)
	{
		other->setSelected(other == row);
	}
	if (!row)
	{
		return;
	}
	if (previous != row || previous == nullptr)
	{
		startIndex = 0;
	}
	showDetail(row->getEntry());
	if (startButton)
	{
		startButton->setDisabled(!row->getEntry()->compatible || row->getEntry()->files.empty());
	}
}

/// The Start at choices: the campaign files' names without a word they all share at the start or the end, ex.
/// "Alpha", "Beta" and "Gamma" for "Alpha Campaign", "Beta Campaign" and "Gamma Campaign"
static std::vector<WzString> startChoiceLabels(const std::vector<CAMPAIGN_FILE> &files)
{
	std::vector<WzString> names;
	std::vector<std::vector<std::string>> words;
	for (const auto &file : files)
	{
		names.push_back(file.name);
		std::vector<std::string> split;
		std::istringstream stream(file.name.toUtf8());
		std::string word;
		while (stream >> word)
		{
			split.push_back(word);
		}
		words.push_back(split);
	}
	if (files.size() < 2 || std::any_of(words.begin(), words.end(), [](const std::vector<std::string> &split) { return split.size() < 2; }))
	{
		return names;
	}
	const bool sameLast = std::all_of(words.begin(), words.end(), [&words](const std::vector<std::string> &split) { return split.back() == words.front().back(); });
	const bool sameFirst = std::all_of(words.begin(), words.end(), [&words](const std::vector<std::string> &split) { return split.front() == words.front().front(); });
	if (!sameLast && !sameFirst)
	{
		return names;
	}
	std::vector<WzString> shortNames;
	for (auto split : words)
	{
		split.erase(sameLast ? split.end() - 1 : split.begin());
		std::string joined;
		for (const auto &word : split)
		{
			joined += (joined.empty() ? "" : " ") + word;
		}
		shortNames.push_back(WzString::fromUtf8(joined));
	}
	// (only when they still tell the files apart)
	for (size_t i = 0; i < shortNames.size(); ++i)
	{
		for (size_t j = i + 1; j < shortNames.size(); ++j)
		{
			if (shortNames[i] == shortNames[j])
			{
				return names;
			}
		}
	}
	return shortNames;
}

void CampaignScreen::showDetail(const std::shared_ptr<CampaignEntry> &entry)
{
	std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
	std::vector<std::shared_ptr<WIDGET>> parts;
	auto header = std::make_shared<CampaignHeader>(entry);
	header->initialize();
	parts.push_back(header);
	parts.push_back(std::make_shared<CampaignInfoBar>(*entry));
	// The videos the Original Campaign's briefings need, if they're missing
	if (!entry->mod.has_value() && campaignVideosStripWanted())
	{
		parts.push_back(makeCampaignVideosStrip());
	}

	std::vector<std::shared_ptr<CampaignOptionRow>> options;
	auto addChoice = [&options](const WzString &label, const std::vector<WzString> &labels, size_t selected) {
		auto control = std::make_shared<CampaignChoiceControl>();
		control->initialize(labels, selected);
		auto row = CampaignOptionRow::make(label, control, false);
		options.push_back(row);
		return std::make_pair(row, control);
	};

	// Difficulty: what's set, else Normal (or the first the campaign has)
	const std::vector<DIFFICULTY_LEVEL> levels = entry->difficulties;
	if (!levels.empty())
	{
		if (std::find(levels.begin(), levels.end(), getDifficultyLevel()) == levels.end())
		{
			const bool hasNormal = std::find(levels.begin(), levels.end(), DL_NORMAL) != levels.end();
			setDifficultyLevel(hasNormal ? DL_NORMAL : levels.front());
		}
		const size_t selected = static_cast<size_t>(std::find(levels.begin(), levels.end(), getDifficultyLevel()) - levels.begin());
		std::vector<WzString> labels;
		for (DIFFICULTY_LEVEL level : levels)
		{
			labels.push_back(WzString::fromUtf8(difficultyLevelToString(level)));
		}
		auto choice = addChoice(_("Difficulty"), labels, selected);
		choice.first->setDescription(WzString::fromUtf8(getCampaignDifficultyDescriptionString(levels[selected])));
		std::weak_ptr<CampaignOptionRow> weakRow = choice.first;
		choice.second->setOnChange([weakRow, levels](size_t index) {
			if (index >= levels.size())
			{
				return;
			}
			setDifficultyLevel(levels[index]);
			if (auto row = weakRow.lock())
			{
				row->setDescription(WzString::fromUtf8(getCampaignDifficultyDescriptionString(levels[index])));
			}
		});
	}

	// Balance: the original campaign's, when there's more than one
	if (!entry->mod.has_value() && balances.size() > 1)
	{
		balanceIndex = std::min(balanceIndex, balances.size() - 1);
		std::vector<WzString> labels;
		for (const auto &balance : balances)
		{
			labels.push_back(balance.displayName);
		}
		auto choice = addChoice(_("Balance"), labels, balanceIndex);
		choice.first->setDescription(balances[balanceIndex].description);
		choice.second->setHelpButton(_("About balance options"), [weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->openBalanceHelp();
			}
		});
		std::weak_ptr<CampaignOptionRow> weakRow = choice.first;
		choice.second->setOnChange([weakSelf, weakRow](size_t index) {
			auto self = weakSelf.lock();
			if (!self || index >= self->balances.size())
			{
				return;
			}
			if (auto row = weakRow.lock())
			{
				row->setDescription(self->balances[index].description);
			}
			self->balanceChanged(index);
		});
	}

	// Start at
	if (!entry->files.empty())
	{
		startIndex = std::min(startIndex, entry->files.size() - 1);
		auto choice = addChoice(_("Start at"), startChoiceLabels(entry->files), startIndex);
		choice.second->setOnChange([weakSelf](size_t index) {
			if (auto self = weakSelf.lock())
			{
				self->startIndex = index;
			}
		});
	}

	// Tweaks: the campaign's (or the balance's)
	const optional<WzCampaignModInfo> balanceMod = (!entry->mod.has_value() && balanceIndex < balances.size()) ? balances[balanceIndex].modInfo : nullopt;
	*tweaks = buildTweakOptionSettings(entry->mod.has_value() ? entry->mod : balanceMod);
	tweaksRow.reset();
	tweaksControl.reset();
	if (editableTweaks(*tweaks) > 0)
	{
		tweaksControl = std::make_shared<CampaignTweaksControl>();
		tweaksControl->initialize([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->openTweaks();
			}
		});
		tweaksRow = CampaignOptionRow::make(_("Tweaks"), tweaksControl, true);
		options.push_back(tweaksRow);
		tweaksChanged();
	}

	int labelWidth = 0;
	for (const auto &option : options)
	{
		labelWidth = std::max(labelWidth, option->labelNaturalWidth());
	}
	for (size_t i = 0; i < options.size(); ++i)
	{
		options[i]->setLabelWidth(labelWidth);
		options[i]->setDivider(i + 1 < options.size());
		parts.push_back(options[i]);
	}
	detail->setParts(parts, options);
}

void CampaignScreen::balanceChanged(size_t index)
{
	balanceIndex = index;
	auto row = selectedRow();
	if (!row || row->getEntry()->mod.has_value())
	{
		return;
	}
	*tweaks = buildTweakOptionSettings(balanceIndex < balances.size() ? balances[balanceIndex].modInfo : nullopt);
	tweaksChanged();
}

void CampaignScreen::tweaksChanged()
{
	if (!tweaksControl || !tweaksRow)
	{
		return;
	}
	std::vector<WzString> chips;
	for (const auto &option : *tweaks)
	{
		if (option.editable && option.currentValue)
		{
			chips.push_back(option.displayName);
		}
	}
	tweaksControl->setChips(chips);
	tweaksRow->setDescription(tweaksCountText(*tweaks));
	// (its height follows the chips)
	tweaksRow->invalidate();
	tweaksRow->setGeometry(tweaksRow->x(), tweaksRow->y(), tweaksRow->width(), tweaksRow->idealHeight());
	detail->getBody()->list()->setLayoutDirty();
}

void CampaignScreen::openTweaks()
{
	auto row = selectedRow();
	if (dialogScreen || !tweaksControl || !row)
	{
		return;
	}
	std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
	auto tweaksDialog = std::make_shared<CampaignTweaksDialog>();
	tweaksDialog->initialize(row->getEntry()->title, tweaks, [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->tweaksChanged();
		}
	}, [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->closeDialog();
		}
	});
	showDialog(tweaksDialog);
}

void CampaignScreen::openBalanceHelp()
{
	auto row = selectedRow();
	if (dialogScreen || !row)
	{
		return;
	}
	std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
	auto helpDialog = std::make_shared<CampaignBalanceHelpDialog>();
	helpDialog->initialize(row->getEntry()->title, balances, [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->closeDialog();
		}
	});
	showDialog(helpDialog);
}

void CampaignScreen::showDialog(const std::shared_ptr<CampaignDialog> &shownDialog)
{
	dialogScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	// (the dialog handles its own keys)
	scrim->swallowsInput = false;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	dialogScreen->psForm->attach(scrim);
	scrim->attach(shownDialog);
	std::weak_ptr<CampaignDialog> weakDialog = shownDialog;
	scrim->onCancelPressed = [weakDialog]() {
		inputLoseFocus();
		if (auto strongDialog = weakDialog.lock())
		{
			strongDialog->close();
		}
	};
	dialog = shownDialog;
	widgRegisterOverlayScreenOnTopOfScreen(dialogScreen, screenPointer.lock());
}

void CampaignScreen::closeDialog()
{
	if (!dialogScreen)
	{
		return;
	}
	widgRemoveOverlayScreen(dialogScreen);
	dialogScreen.reset();
	dialog.reset();
}

bool CampaignScreen::dialogOpen() const
{
	return dialogScreen != nullptr;
}

void CampaignScreen::startGame()
{
	auto row = selectedRow();
	if (!row)
	{
		return;
	}
	const auto &entry = row->getEntry();
	if (!entry->compatible || entry->files.empty())
	{
		return;
	}
	const optional<WzCampaignModInfo> campaignMod = entry->mod;
	const optional<WzCampaignModInfo> balanceMod = (!entry->mod.has_value() && balanceIndex < balances.size()) ? balances[balanceIndex].modInfo : nullopt;
	const CAMPAIGN_FILE file = entry->files[std::min(startIndex, entry->files.size() - 1)];
	const std::vector<WzCampaignTweakOptionSetting> tweakValues = *tweaks;
	// (after the widgets have run: starting replaces the screen)
	widgScheduleTask([campaignMod, balanceMod, file, tweakValues]() {
		startCampaign(campaignMod, balanceMod, file, tweakValues);
	});
}

void CampaignScreen::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const int gap = m.gap + m.gap / 2;
	const int listW = skin.size() == MenuSize::Compact ? std::max(scaled(110, m), width() * 2 / 9) : std::min(width() * 2 / 5, scaled(270, m));
	list->setGeometry(0, 0, listW, height());
	detail->setGeometry(listW + gap, 0, std::max(0, width() - listW - gap), height());
}

void CampaignScreen::geometryChanged()
{
	if (detail)
	{
		layOut();
	}
}

void CampaignScreen::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	if (skin.generation() != skinGeneration)
	{
		skinGeneration = skin.generation();
		layOut();
	}
	if (actionsBuilt && !actionsRebuildScheduled && MenuLayout::current().compact() != actionsCompact)
	{
		// Not now: the actions are the frame's own children, and the frame is running through them
		actionsRebuildScheduled = true;
		std::weak_ptr<CampaignScreen> weakSelf = std::static_pointer_cast<CampaignScreen>(shared_from_this());
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->actionsRebuildScheduled = false;
				self->buildActions();
			}
		});
	}
	if (dialogScreen || menuOverlayOpen())
	{
		return;
	}
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	// The keyboard's focus selects the campaign it's on
	auto focused = screenFrame->focusedControl();
	if (auto row = std::dynamic_pointer_cast<CampaignRow>(focused))
	{
		if (!row->isSelected())
		{
			select(row);
		}
	}
	// Enter with nothing focused starts the game
	if (!focused && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)))
	{
		inputLoseFocus();
		startGame();
	}
}

// MARK: - For tests

void CampaignScreen::selectCampaign(size_t index)
{
	if (index < rows.size())
	{
		select(rows[index]);
		menuEnsureVisible(*rows[index]);
	}
}

std::vector<PlayPart> CampaignScreen::describe() const
{
	std::vector<PlayPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	auto add = [&parts](const std::string &name, const WzRect &rect, bool shown, bool selected, int minHeight, const std::string &text) {
		parts.push_back(PlayPart{name, rect, shown, selected, minHeight, text});
	};
	auto screenFrame = frame.lock();
	if (screenFrame)
	{
		add("panel", screenFrame->panelRect(), true, false, 0, "");
		add("content", screenFrame->contentRect(), true, false, 0, "");
	}
	const WzRect listRect = list->screenGeometry();
	add("list", listRect, playShownOnScreen(list), false, 0, "");
	auto inRect = [](const WzRect &rect, const WzRect &area) { return rect.bottom() > area.top() && rect.top() < area.bottom(); };
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const WzRect rect = rows[i]->screenGeometry();
		add("row:" + std::to_string(i), rect, playShownOnScreen(rows[i]) && inRect(rect, listRect), rows[i]->isSelected(), m.minTouchHeight, rows[i]->getTitle().toUtf8());
	}
	if (modsLabel)
	{
		add("group:mods", modsLabel->screenGeometry(), playShownOnScreen(modsLabel) && inRect(modsLabel->screenGeometry(), listRect), false, 0, "");
	}
	add("detail", detail->screenGeometry(), playShownOnScreen(detail), false, 0, "");
	const auto &body = detail->getBody();
	const WzRect bodyRect = body->screenGeometry();
	for (size_t i = 0; i < body->numItems(); ++i)
	{
		auto item = body->getItemAtIdx(i);
		const WzRect rect = item->screenGeometry();
		const bool shown = playShownOnScreen(item) && inRect(rect, bodyRect);
		if (auto header = std::dynamic_pointer_cast<CampaignHeader>(item))
		{
			add("header", rect, shown, false, 0, header->getTitle().toUtf8());
			const WzRect banner = header->bannerScreenRect();
			if (banner.width() > 0)
			{
				add("banner", banner, shown, false, 0, "");
			}
		}
		else if (std::dynamic_pointer_cast<CampaignInfoBar>(item))
		{
			add("info", rect, shown, false, 0, "");
		}
		else if (auto option = std::dynamic_pointer_cast<CampaignOptionRow>(item))
		{
			const std::string name = "option:" + option->getLabel().toUtf8();
			add(name, rect, shown, false, 0, option->getDescription().toUtf8());
			auto control = option->getControl();
			if (auto choice = std::dynamic_pointer_cast<CampaignChoiceControl>(control))
			{
				const auto &segments = choice->getSegments();
				const auto &stepper = choice->getStepper();
				if (segments->visible())
				{
					add(name + ":segments", segments->screenGeometry(), shown, false, 0, std::to_string(segments->getSelectedIndex()));
				}
				else
				{
					add(name + ":stepper", stepper->screenGeometry(), shown, false, 0, std::to_string(stepper->getValue()));
				}
				if (const auto &help = choice->getHelpButton())
				{
					add(name + ":help", help->screenGeometry(), shown && inRect(help->screenGeometry(), bodyRect), false, m.minTouchHeight, "");
				}
			}
			else if (auto tweaksPart = std::dynamic_pointer_cast<CampaignTweaksControl>(control))
			{
				const auto &button = tweaksPart->getEditButton();
				add("button:tweaks", button->screenGeometry(), shown && inRect(button->screenGeometry(), bodyRect), false, m.minTouchHeight, "");
			}
		}
	}
	if (keyHints)
	{
		add("hints", keyHints->screenGeometry(), playShownOnScreen(keyHints), false, 0, "");
	}
	if (startButton)
	{
		add("button:start", startButton->screenGeometry(), playShownOnScreen(startButton), false, m.minTouchHeight, startButton->isDisabled() ? "disabled" : "");
	}
	if (auto shownDialog = dialog.lock())
	{
		const auto dialogParts = shownDialog->describe();
		parts.insert(parts.end(), dialogParts.begin(), dialogParts.end());
	}
	return parts;
}

// MARK: - The title UI

void WzCampaignScreenTitleUI::start()
{
	WzPlayTitleUI::start();
	if (!seq_hasVideos())
	{
		notifyAboutMissingVideos();
	}
}

std::shared_ptr<MenuScreenFrame> WzCampaignScreenTitleUI::makeFrame()
{
	std::weak_ptr<WzCampaignScreenTitleUI> weakSelf = std::static_pointer_cast<WzCampaignScreenTitleUI>(shared_from_this());
	return CampaignScreen::makeScreen([weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->goBack();
		}
	});
}
