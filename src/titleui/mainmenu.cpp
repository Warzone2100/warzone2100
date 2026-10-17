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

#include "mainmenu.h"
#include "legacyrequester.h"
#include "menu/menulayout.h"
#include "menu/menulist.h"
#include "menu/menupopups.h"
#include "menu/menurow.h"
#include "menu/menuwidgets.h"
#include "menuscene/menuscene.h"

#include "lib/framework/input.h"
#include "lib/framework/gamepad_input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/widget/editbox.h"
#include "lib/widget/form.h"
#include "lib/widget/popover.h"

#include "../activity.h"
#include "../challenge.h"
#include "../frontend.h"
#include "../hci.h"
#include "../loadsave.h"
#include "../modding.h"
#include "../seqdisp.h"
#include "../updatemanager.h"
#include "../vectorimageloader.h"
#include "../version.h"
#include "../wrappers.h"
#include "../screens/aboutscreen.h"

#if defined(__EMSCRIPTEN__)
# include "../emscripten_helpers.h"
#endif

#include <algorithm>
#include <cinttypes>
#include <ctime>

namespace
{

constexpr const char *LOGO_PATH = "images/menu/logo.svg";
constexpr const char *CLASSIC_LOGO_IMAGE = "image_fe_logo.png";
constexpr float LOGO_ASPECT = 812.f / 375.f;
constexpr float CLASSIC_LOGO_ASPECT = 483.f / 228.f;

MainMenuSettings currentSettings;

/// The main menu's own sizes, for each size set. The rest come from the skin's metrics
struct MainMenuMetrics
{
	int margin = 20;
	int panelWidth = 360;         ///< the column's width, where the screen has room for it
	int panelMaxWidth = 400;      ///< the widest the column gets for parts that need it (long translations)
	int padX = 18;
	int padTop = 22;
	int padBottom = 16;
	int rowHeight = 40;           ///< a row without its second line
	int rowHeightTwoLines = 52;   ///< with it (Subtitles: Always)
	int sectionHeight = 32;       ///< a section label, with the space above it
	int sectionBottom = 4;        ///< under a section label's text
	int logoInset = 6;            ///< the logo's sides, in from the column's
	int headerGap = 14;           ///< under the logo
	int continueHeight = 38;
	int hintHeight = 15;
	int stripHeight = 38;
	int linksHeight = 20;
	int gapAboveFoot = 12;
	int gapContinueHint = 12;
	int gapHintStrip = 8;
	int gapStripLinks = 12;
	int stripGap = 8;
	int linkGap = 12;
	int infoPadX = 11;
	int infoPadY = 8;
	int infoLineGap = 5;
	int infoRendererMax = 150;    ///< the renderer's name is cut to this
	int legalBottom = 10;         ///< the copyright line's bottom, up from the screen's
	// Compact only
	int compactHeader = 52;
	int compactLogoWidth = 104;
	int compactLogoHeight = 48;
	int compactButton = 30;
};

MainMenuMetrics metricsFor(MenuSize size)
{
	MainMenuMetrics m;
	switch (size)
	{
	case MenuSize::Large:
		m.margin = 32;
		m.panelWidth = 540;
		m.panelMaxWidth = 540;
		m.padX = 24;
		m.padTop = 30;
		m.padBottom = 22;
		m.rowHeight = 50;
		m.rowHeightTwoLines = 64;
		m.sectionHeight = 44;
		m.sectionBottom = 6;
		m.logoInset = 6;
		m.headerGap = 22;
		m.continueHeight = 44;
		m.hintHeight = 18;
		m.stripHeight = 44;
		m.linksHeight = 15;
		m.gapAboveFoot = 18;
		m.gapContinueHint = 16;
		m.gapHintStrip = 12;
		m.gapStripLinks = 16;
		m.stripGap = 8;
		m.linkGap = 18;
		m.infoPadX = 14;
		m.infoPadY = 10;
		m.infoLineGap = 6;
		m.infoRendererMax = 220;
		m.legalBottom = 14;
		break;
	case MenuSize::Regular:
	case MenuSize::Small:
	{
		// (the design sizes, scaled)
		const MainMenuMetrics r;
		const float k = menuSizeScale(size);
		auto scaled = [k](int value) { return static_cast<int>(std::lround(static_cast<float>(value) * k)); };
		m.margin = scaled(r.margin);
		m.panelWidth = scaled(r.panelWidth);
		m.panelMaxWidth = scaled(r.panelMaxWidth);
		m.padX = scaled(r.padX);
		m.padTop = scaled(r.padTop);
		m.padBottom = scaled(r.padBottom);
		m.rowHeight = scaled(r.rowHeight);
		m.rowHeightTwoLines = scaled(r.rowHeightTwoLines);
		m.sectionHeight = scaled(r.sectionHeight);
		m.sectionBottom = scaled(r.sectionBottom);
		m.logoInset = scaled(r.logoInset);
		m.headerGap = scaled(r.headerGap);
		m.continueHeight = scaled(r.continueHeight);
		m.hintHeight = scaled(r.hintHeight);
		m.stripHeight = scaled(r.stripHeight);
		m.linksHeight = scaled(r.linksHeight);
		m.gapAboveFoot = scaled(r.gapAboveFoot);
		m.gapContinueHint = scaled(r.gapContinueHint);
		m.gapHintStrip = scaled(r.gapHintStrip);
		m.gapStripLinks = scaled(r.gapStripLinks);
		m.stripGap = scaled(r.stripGap);
		m.linkGap = scaled(r.linkGap);
		m.infoPadX = scaled(r.infoPadX);
		m.infoPadY = scaled(r.infoPadY);
		m.infoLineGap = scaled(r.infoLineGap);
		m.infoRendererMax = scaled(r.infoRendererMax);
		m.legalBottom = scaled(r.legalBottom);
		break;
	}
	case MenuSize::Compact:
		m.margin = 10;
		m.panelWidth = 262;
		m.panelMaxWidth = 262;
		m.padX = 10;
		m.padTop = 10;
		m.padBottom = 8;
		m.rowHeight = 34;
		m.rowHeightTwoLines = 34;
		m.sectionHeight = 21;
		m.sectionBottom = 1;
		m.logoInset = 0;
		m.headerGap = 6;
		m.continueHeight = 30;
		m.hintHeight = 0;
		m.stripHeight = 0;
		m.linksHeight = 0;
		m.gapAboveFoot = 6;
		m.gapContinueHint = 0;
		m.gapHintStrip = 0;
		m.gapStripLinks = 0;
		m.stripGap = 4;
		m.linkGap = 0;
		m.infoPadX = 7;
		m.infoPadY = 4;
		m.infoLineGap = 3;
		m.infoRendererMax = 80;
		m.legalBottom = 5;
		break;
	}
	return m;
}

const MainMenuMetrics &currentMetrics()
{
	static MainMenuMetrics metrics;
	static MenuSize size = MenuSize::Regular;
	static bool computed = false;
	const MenuSize now = menuLayoutSize();
	if (!computed || now != size)
	{
		metrics = metricsFor(now);
		size = now;
		computed = true;
	}
	return metrics;
}

/// Whether the rows carry their second line
bool rowsShowSubtitles()
{
	return currentSettings.subtitles == MainMenuSubtitles::Always && menuLayoutSize() != MenuSize::Compact;
}

/// Whether the foot has the hint line
bool showsHintLine()
{
	return currentSettings.subtitles == MainMenuSubtitles::HintLine && menuLayoutSize() != MenuSize::Compact;
}

bool usesClassicLogo()
{
	switch (currentSettings.logo)
	{
	case MenuLogoChoice::Modern: return false;
	case MenuLogoChoice::Classic: return true;
	case MenuLogoChoice::Auto: break;
	}
	return menuSkinSettings().skin == MenuSkinId::Classic;
}

WzRect widgetScreenRect(const WIDGET &widget)
{
	return widget.screenGeometry();
}

/// Runs a menu action after the widgets have run (an action may replace the screen)
void schedule(const std::function<void ()> &action)
{
	widgScheduleTask(action);
}

/// "today 21:14", "yesterday 21:14", or the date ("12 Nov 2026"), for when a save was made
std::string formatWhen(int64_t epoch, bool sentence)
{
	if (epoch <= 0)
	{
		return std::string();
	}
	const std::time_t then = static_cast<std::time_t>(epoch);
	const std::time_t now = std::time(nullptr);
	std::tm thenTm = *std::localtime(&then);
	std::tm nowTm = *std::localtime(&now);
	char clock[16] = {};
	std::strftime(clock, sizeof(clock), "%H:%M", &thenTm);
	std::tm yesterdayTm = nowTm;
	yesterdayTm.tm_mday -= 1;
	std::mktime(&yesterdayTm);
	if (thenTm.tm_year == nowTm.tm_year && thenTm.tm_yday == nowTm.tm_yday)
	{
		// TRANSLATORS: when a save was made, ex. "saved today at 21:14" (sentence) or "today 21:14" (short)
		return sentence ? astringf(_("saved today at %s"), clock) : astringf(_("today %s"), clock);
	}
	if (thenTm.tm_year == yesterdayTm.tm_year && thenTm.tm_yday == yesterdayTm.tm_yday)
	{
		return sentence ? astringf(_("saved yesterday at %s"), clock) : astringf(_("yesterday %s"), clock);
	}
	char date[32] = {};
	std::strftime(date, sizeof(date), "%Y-%m-%d", &thenTm);
	return sentence ? astringf(_("saved %s"), date) : std::string(date);
}

// MARK: - The menu's data

struct MainMenuData
{
	bool hasContinue = false;
	std::string continueName;
	std::string continueMode;
	std::string continueWhen;      ///< short, at the card's right
	std::string continueWhenLong;  ///< in the hint line
	size_t campaignSaves = 0;
	size_t skirmishSaves = 0;
	size_t challengeSaves = 0;
	size_t skirmishReplays = 0;
	size_t multiplayerReplays = 0;
	size_t challenges = 0;
	size_t challengesWon = 0;
	bool hasVideos = false;
};

MainMenuData loadData()
{
	MainMenuData data;
	data.hasVideos = seq_hasVideos();
	if (findLastSave())
	{
		if (auto newest = findNewestSavedGame())
		{
			data.hasContinue = true;
			data.continueName = newest->name;
			data.continueMode = newest->isChallenge ? _("Challenge") : (newest->isSkirmish() ? _("Skirmish") : _("Campaign"));
			data.continueWhen = formatWhen(newest->epoch, false);
			data.continueWhenLong = formatWhen(newest->epoch, true);
		}
	}
	const auto campaign = enumerateSavedGames(false, true);
	const auto skirmish = enumerateSavedGames(true, true);
	data.campaignSaves = campaign.size();
	for (const auto &entry : skirmish)
	{
		(entry.isChallenge ? data.challengeSaves : data.skirmishSaves) += 1;
	}
	data.skirmishReplays = enumerateReplays(false, false).size();
	data.multiplayerReplays = enumerateReplays(true, false).size();
	for (const auto &challenge : enumerateChallenges())
	{
		++data.challenges;
		if (challenge.won())
		{
			++data.challengesWon;
		}
	}
	return data;
}

// MARK: - Highlightable parts

/// A part the highlight can be on (rows, the Continue card, the buttons)
class MainMenuNav
{
public:
	virtual ~MainMenuNav() = default;
	virtual void setLit(bool value) = 0;
	virtual bool pointerOver() const = 0;
	virtual MenuControl &control() = 0;
	WzString hint;
	std::string name;
	MenuSceneCue cue = MenuSceneCue::None;
};

/// A list row at the main menu's heights
class MainMenuRow : public MenuRow, public MainMenuNav
{
public:
	void setLit(bool lit) override { setSelected(lit); }
	bool pointerOver() const override { return over; }
	MenuControl &control() override { return *this; }
	void highlight(W_CONTEXT *psContext) override
	{
		MenuRow::highlight(psContext);
		over = true;
	}
	void highlightLost() override
	{
		MenuRow::highlightLost();
		over = false;
	}
	int32_t idealHeight() override
	{
		const MainMenuMetrics &m = currentMetrics();
		return showsSubtitle() ? m.rowHeightTwoLines : m.rowHeight;
	}

private:
	bool over = false;
};

/// A button the highlight lights as the pointer would
class MainMenuButton : public MenuButton, public MainMenuNav
{
public:
	void setLit(bool value) override
	{
		lit = value;
		hover = lit || over;
		// (lit as the Continue card is: the accent, so the keyboard's highlight shows on a button too)
		setKind(lit && !isDisabled() ? MenuButtonKind::Primary : MenuButtonKind::Secondary);
	}
	bool pointerOver() const override { return over; }
	MenuControl &control() override { return *this; }
	void highlight(W_CONTEXT *psContext) override
	{
		MenuButton::highlight(psContext);
		over = true;
	}
	void highlightLost() override
	{
		MenuButton::highlightLost();
		over = false;
		hover = lit;
	}

private:
	bool lit = false;
	bool over = false;
};

std::shared_ptr<MainMenuButton> makeButton(const WzString &label, MenuIcon icon)
{
	auto button = std::make_shared<MainMenuButton>();
	button->setNavText(true);
	button->setLabel(label);
	button->setIcon(icon);
	button->setGeometry(0, 0, button->idealWidth(), button->idealHeight());
	return button;
}

/// The Continue card: drawn as the utility buttons until lit, then as the primary action
class MainMenuContinueCard : public MenuControl, public MainMenuNav
{
public:
	void setLit(bool value) override { lit = value; }
	bool pointerOver() const override { return hover; }
	MenuControl &control() override { return *this; }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Button; }

	void setSave(const WzString &saveName, const WzString &when)
	{
		saveNameText.setText(saveName);
		whenText.setText(when);
		setTip(saveName.toUtf8());
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const bool on = (lit || hover) && !disabled;
		MenuState state = menuState();
		state.hover = on;
		if (on)
		{
			skin.drawPrimary(rect, state);
		}
		else
		{
			skin.drawButton(rect, MenuButtonKind::Secondary, state);
		}
		const bool compact = skin.size() == MenuSize::Compact;
		const PIELIGHT strong = skin.navTextColor(state);
		const PIELIGHT soft = on ? skin.colors().text : skin.colors().text2;
		const int padX = compact ? 9 : m.buttonPadX + (skin.size() == MenuSize::Large ? 0 : -1);
		const int gap = compact ? 6 : (skin.size() == MenuSize::Large ? 12 : 9);
		int x0 = rect.x() + padX;
		int x1 = rect.right() - padX;
		const int iconSize = compact ? 12 : m.smallIconSize;
		skin.drawIcon(MenuIcon::Play, WzRect(x0, rect.y() + (rect.height() - iconSize) / 2, iconSize, iconSize), soft);
		x0 += iconSize + gap;
		const int chevron = m.chevronSize;
		skin.drawIcon(MenuIcon::ChevronRight, WzRect(x1 - chevron, rect.y() + (rect.height() - chevron) / 2, chevron, chevron), soft);
		x1 -= chevron + gap;
		if (!compact)
		{
			const int labelW = label.naturalWidth(skin);
			label.drawLeft(skin, WzRect(x0, rect.y(), labelW, rect.height()), on ? skin.colors().accentText : skin.colors().label);
			x0 += labelW + gap;
			if (!whenText.empty())
			{
				const int whenW = std::min(whenText.naturalWidth(skin), std::max(0, (x1 - x0) / 2));
				whenText.drawRight(skin, WzRect(x1 - whenW, rect.y(), whenW, rect.height()), soft);
				x1 -= whenW + gap;
			}
		}
		saveNameText.drawLeft(skin, WzRect(x0, rect.y(), std::max(0, x1 - x0), rect.height()), strong);
		drawFocus(rect);
	}

	/// Room for the label and the start of the save's name (the rest is cut)
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const int padX = m.buttonPadX + (skin.size() == MenuSize::Large ? 0 : -1);
		const int gap = skin.size() == MenuSize::Large ? 12 : 9;
		const int nameRoom = static_cast<int>(80.f * m.scale);
		return 2 * padX + m.smallIconSize + gap + label.naturalWidth(skin) + gap + nameRoom + gap + m.chevronSize;
	}

private:
	MenuText label{MenuFont::Eyebrow};
	MenuText saveNameText{MenuFont::BodyBold};
	MenuText whenText{MenuFont::Small};
	bool lit = false;

public:
	MainMenuContinueCard()
	{
		label.setText(WzString::fromUtf8(_("Continue")).toUpper());
	}
};

/// A link at the foot: an icon and a short label
class MainMenuLink : public MenuControl
{
public:
	MainMenuLink(const WzString &labelText, MenuIcon icon) : icon(icon)
	{
		label.setText(labelText);
	}
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		return iconSize(skin) + gap(skin) + label.naturalWidth(skin);
	}
	int32_t idealHeight() override
	{
		return label.lineSize(currentMenuSkin());
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		// (in Classic, the color of the menu's rows)
		const PIELIGHT rest = skin.id() == MenuSkinId::Classic ? skin.rowTextColor(MenuState()) : skin.colors().text2;
		const PIELIGHT colour = (hover || focused) ? skin.colors().text : rest;
		const int size = iconSize(skin);
		skin.drawIcon(icon, WzRect(rect.x(), rect.y() + (rect.height() - size) / 2, size, size), colour);
		label.drawLeft(skin, WzRect(rect.x() + size + gap(skin), rect.y(), std::max(0, rect.width() - size - gap(skin)), rect.height()), colour);
	}

private:
	static int iconSize(const MenuSkin &skin) { return skin.size() == MenuSize::Large ? 15 : 13; }
	static int gap(const MenuSkin &skin) { return skin.size() == MenuSize::Large ? 6 : 5; }
	MenuText label{MenuFont::Small};
	MenuIcon icon;
};

/// The logo: the steel one (its washes in the accent) or the original
class MainMenuLogo : public WIDGET
{
public:
	void display(int xOffset, int yOffset) override
	{
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const bool classic = usesClassicLogo();
		const float aspect = classic ? CLASSIC_LOGO_ASPECT : LOGO_ASPECT;
		// Fitted in the rectangle, centered
		float w = static_cast<float>(rect.width());
		float h = w / aspect;
		if (h > rect.height())
		{
			h = static_cast<float>(rect.height());
			w = h * aspect;
		}
		const float lx = rect.x() + (rect.width() - w) / 2.f;
		const float ly = rect.y() + (rect.height() - h) / 2.f;
		if (!classic && drawTintedTrustedGameVectorImage(LOGO_PATH, currentMenuSkin().colors().accent, lx, ly, w, h, WZCOL_WHITE))
		{
			return;
		}
		iV_DrawImage2(WzString::fromUtf8(CLASSIC_LOGO_IMAGE), lx, ly, w, h);
	}
};

/// A section label (PLAY, LIBRARY) at the main menu's heights
class MainMenuSection : public WIDGET
{
public:
	static std::shared_ptr<MainMenuSection> make(const WzString &text)
	{
		auto section = std::make_shared<MainMenuSection>();
		section->label = MenuSectionLabel::make(text);
		section->label->setMuted(true);
		section->attach(section->label);
		section->setGeometry(0, 0, section->idealWidth(), section->idealHeight());
		return section;
	}
	int32_t idealHeight() override { return currentMetrics().sectionHeight; }
	int32_t idealWidth() override { return label->idealWidth(); }
	void geometryChanged() override
	{
		const int h = std::min(height(), label->idealHeight());
		label->setGeometry(0, height() - currentMetrics().sectionBottom - h, width(), h);
	}

private:
	std::shared_ptr<MenuSectionLabel> label;
};

/// The build and renderer card, at the top right. A click copies the system information (for bug reports). The
/// update chip opens the version check page
class MainMenuInfoCard : public MenuControl
{
	struct Piece
	{
		MenuText text{MenuFont::Small};
		bool chip = false;
		MenuTone tone = MenuTone::Accent;
		bool update = false;
		int maxWidth = 0; ///< cut to this (0: not cut)
	};

public:
	MainMenuInfoCard()
	{
		setTip(_("Click to copy system information"));
		const std::string environment = version_getBuildIdentifierReleaseEnvironment();
		if (environment == "development")
		{
			addPiece(line1, WzString::fromUtf8(_("Dev build")), true, MenuTone::Gold);
		}
		else if (environment == "preview")
		{
			addPiece(line1, WzString::fromUtf8(_("Preview")), true, MenuTone::Accent);
		}
		else
		{
			addPiece(line1, WzString::fromUtf8("Warzone 2100")); // (the product's name: not translated)
		}
		addPiece(line1, WzString::fromUtf8(version_getBuildIdentifier()));
		if (environment == "development" && strlen(version_getShortCommitHash()) > 0)
		{
			addPiece(line1, WzString::fromUtf8(version_getShortCommitHash()));
		}
		const auto backend = gfx_api::getBackendInfoForDisplay();
		std::string backendText = backend.backend;
		if (!backend.version.empty())
		{
			backendText += " " + backend.version;
		}
		addPiece(line2, WzString::fromUtf8(backendText));
		if (!backend.renderer.empty())
		{
			addPiece(line2, WzString::fromUtf8(backend.renderer)).maxWidth = -1;
		}
#if defined(__EMSCRIPTEN__)
		addPiece(line2, WzString::fromUtf8(astringf("%u MiB", WZ_EmscriptenGetMaximumMemoryMiB())));
#else
		if (backend.estimatedVRAMinMiB > 0)
		{
			addPiece(line2, WzString::fromUtf8(astringf("%" PRIu64 " MiB", backend.estimatedVRAMinMiB)));
		}
#endif
		dot.setText(WzString::fromUtf8("\xC2\xB7"));
		copied.setText(WzString::fromUtf8(_("Copied to the clipboard")));
	}

	/// Shows the update chip once the version check says there is a newer version
	void refreshUpdate()
	{
		const bool available = getVersionCheckNewVersionAvailable().value_or(false);
		if (available == showsUpdate)
		{
			return;
		}
		showsUpdate = available;
		if (available)
		{
			Piece &chip = addPiece(line1, WzString::fromUtf8(_("Update available")), true, MenuTone::Accent);
			chip.update = true;
		}
		else
		{
			line1.erase(std::remove_if(line1.begin(), line1.end(), [](const Piece &piece) { return piece.update; }), line1.end());
		}
	}

	WzSize contentSize()
	{
		MenuSkin &skin = currentMenuSkin();
		const MainMenuMetrics &mm = currentMetrics();
		const int w = std::max(lineWidth(line1, skin), lineWidth(line2, skin));
		return WzSize(w + 2 * mm.infoPadX, lineHeight(line1, skin) + mm.infoLineGap + lineHeight(line2, skin) + 2 * mm.infoPadY);
	}

	void released(W_CONTEXT *psContext, WIDGET_KEY key) override
	{
		if (!pressed || key != WKEY_PRIMARY)
		{
			return;
		}
		pressed = false;
		const int localX = psContext->mx - screenGeometry().x();
		const int localY = psContext->my - screenGeometry().y();
		if (showsUpdate && updateRect.contains(localX, localY))
		{
			schedule([]() { frontendOpenVersionCheck(); });
			return;
		}
		copySystemInfo();
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MainMenuMetrics &mm = currentMetrics();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		UiBoxStyle boxStyle = skin.shape(MenuShapeKind::Card, static_cast<float>(rect.width()), static_cast<float>(rect.height()));
		if (skin.id() == MenuSkinId::Modern)
		{
			// Frosted, borderless and quiet: background information, not content
			const bool frost = menuBackdrop_DrawFrostedShape(static_cast<float>(rect.left()), static_cast<float>(rect.top()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), skin.colors().panelSolid, 0.f, boxStyle);
			boxStyle.fill = pal_RGBA(6, 8, 12, static_cast<uint8_t>((frost ? 107 : 170) + (hover ? 40 : 0)));
			boxStyle.borderWidth = 0.f;
			pie_DrawRoundedBox(static_cast<float>(rect.left()), static_cast<float>(rect.top()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), boxStyle);
		}
		else
		{
			MenuState state;
			state.hover = hover;
			skin.drawCard(rect, state);
		}
		const int right = rect.right() - mm.infoPadX;
		const int top = rect.y() + mm.infoPadY;
		const int h1 = lineHeight(line1, skin);
		drawLine(line1, skin, right, top, h1, skin.colors().label, rect);
		const int top2 = top + h1 + mm.infoLineGap;
		if (showsCopied())
		{
			// (for a moment, in place of the renderer line)
			copied.drawRight(skin, WzRect(rect.x() + mm.infoPadX, top2, std::max(0, right - rect.x() - mm.infoPadX), lineHeight(line2, skin)), skin.colors().accentText);
			return;
		}
		drawLine(line2, skin, right, top2, lineHeight(line2, skin), skin.colors().label, rect);
	}

private:
	Piece &addPiece(std::vector<Piece> &line, const WzString &text, bool chip = false, MenuTone tone = MenuTone::Accent)
	{
		line.emplace_back();
		Piece &piece = line.back();
		piece.text.setRole(chip ? MenuFont::Badge : MenuFont::Small);
		piece.text.setText(text);
		piece.chip = chip;
		piece.tone = tone;
		return piece;
	}

	int pieceWidth(Piece &piece, MenuSkin &skin)
	{
		if (piece.chip)
		{
			return MenuBadge::sizeFor(piece.text, skin).width();
		}
		const int natural = piece.text.naturalWidth(skin);
		return piece.maxWidth < 0 ? std::min(natural, currentMetrics().infoRendererMax) : natural;
	}

	int dotGap(MenuSkin &skin) { return skin.size() == MenuSize::Compact ? 3 : 7; }

	int lineWidth(std::vector<Piece> &line, MenuSkin &skin)
	{
		int w = 0;
		for (size_t i = 0; i < line.size(); ++i)
		{
			if (i > 0)
			{
				w += 2 * dotGap(skin) + dot.naturalWidth(skin);
			}
			w += pieceWidth(line[i], skin);
		}
		return w;
	}

	int lineHeight(std::vector<Piece> &line, MenuSkin &skin)
	{
		int h = dot.lineSize(skin);
		for (auto &piece : line)
		{
			if (piece.chip)
			{
				h = std::max(h, MenuBadge::sizeFor(piece.text, skin).height());
			}
		}
		return h;
	}

	/// Right-aligned at `right`
	void drawLine(std::vector<Piece> &line, MenuSkin &skin, int right, int top, int h, PIELIGHT colour, const WzRect &card)
	{
		int x1 = right;
		for (size_t n = line.size(); n-- > 0;)
		{
			Piece &piece = line[n];
			const int w = pieceWidth(piece, skin);
			if (piece.chip)
			{
				const WzSize size = MenuBadge::sizeFor(piece.text, skin);
				const WzRect chipRect(x1 - w, top + (h - size.height()) / 2, w, size.height());
				MenuBadge::draw(piece.text, piece.tone, chipRect, skin);
				if (piece.update)
				{
					updateRect = WzRect(chipRect.x() - card.x(), chipRect.y() - card.y(), chipRect.width(), chipRect.height());
				}
			}
			else
			{
				piece.text.drawRight(skin, WzRect(x1 - w, top, w, h), colour);
			}
			x1 -= w;
			if (n > 0)
			{
				const int dw = dot.naturalWidth(skin);
				dot.drawLeft(skin, WzRect(x1 - dotGap(skin) - dw, top, dw, h), colour);
				x1 -= 2 * dotGap(skin) + dw;
			}
		}
	}

	void copySystemInfo()
	{
		// (not translated: for pasting into bug reports)
		std::string info = "Warzone 2100 (https://wz2100.net)\n";
		info += version_getFormattedVersionString();
		info += "\n";
		info += astringf("OS: %s; CPU Cores: %" PRIu32 "; RAM: %" PRIu64 " MiB", wzGetPlatform().toUtf8().c_str(), wzGetLogicalCPUCount(), wzGetCurrentSystemRAM());
		info += "\n";
#if defined(__EMSCRIPTEN__)
		info += std::string("Graphics: ") + WZ_EmscriptenGetBottomRendererSysInfoString().toUtf8();
#else
		info += std::string("Graphics: ") + gfx_api::context::get().getFormattedRendererInfoString();
#endif
		const auto backend = gfx_api::getBackendInfoForDisplay();
		if (backend.estimatedVRAMinMiB > 0)
		{
			info += "\n" + astringf("Estimated VRAM: %" PRIu64 " MiB", backend.estimatedVRAMinMiB);
		}
		if (!getModList().empty())
		{
			info += "\nMods: " + getModList();
		}
		wzSetClipboardText(info.c_str());
		copiedAt = wzGetTicks();
	}

	bool showsCopied() const
	{
		return copiedAt != 0 && wzGetTicks() - copiedAt < 1500;
	}

	std::vector<Piece> line1;
	std::vector<Piece> line2;
	MenuText dot{MenuFont::Small};
	MenuText copied{MenuFont::Small};
	WzRect updateRect;
	bool showsUpdate = false;
	uint32_t copiedAt = 0;
};

/// The copyright line: opens the About popover
class MainMenuLegalLine : public MenuControl
{
public:
	MainMenuLegalLine()
	{
		text.setText(WzString::fromUtf8(version_getProjectCopyrightNotice())); // (not translated)
		setTip(_("About Warzone 2100 and its license"));
	}
	int32_t idealWidth() override
	{
		MenuSkin &skin = currentMenuSkin();
		return text.naturalWidth(skin) + gap(skin) + text.lineSize(skin);
	}
	int32_t idealHeight() override
	{
		return text.lineSize(currentMenuSkin());
	}
	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const PIELIGHT colour = hover ? skin.colors().text2 : skin.colors().label;
		// (the icon's box is the text's line, so its circle is about as tall as the capitals)
		const int iconSize = text.lineSize(skin);
		const int textW = std::max(0, rect.width() - gap(skin) - iconSize);
		text.drawLeft(skin, WzRect(rect.x(), rect.y(), textW, rect.height()), colour);
		skin.drawIcon(MenuIcon::Info, WzRect(rect.x() + textW + gap(skin), rect.y() + (rect.height() - iconSize) / 2, iconSize, iconSize), colour);
	}

private:
	static int gap(const MenuSkin &skin) { return skin.size() == MenuSize::Compact ? 2 : 4; }
	MenuText text{MenuFont::Small};
};

/// The width the main menu's column needs for its parts, as last laid out, and the size it was measured at
struct ColumnNeed
{
	MenuSize size = MenuSize::Regular;
	int width = 0;
};
ColumnNeed columnNeed;

/// The most of the screen's width the column takes (on a tight screen, down to what its parts need)
constexpr float COLUMN_SCREEN_SHARE = 0.3f;

} // namespace

// MARK: - The menu

class MainMenuForm : public WIDGET
{
public:
	static std::shared_ptr<MainMenuForm> make()
	{
		auto form = std::make_shared<MainMenuForm>();
		form->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
		form->setTransparentToMouse(true); // (a press between its parts reaches the Design Bay)
		form->setCalcLayout([](WIDGET *psWidget) {
			psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
		});
		return form;
	}

	/// (Re)builds the parts for the current data and settings, keeping the highlight where it was
	void build();

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }

	std::vector<MainMenuPart> describe() const;
	void resetHighlight()
	{
		setLit(-1, false);
		litName.clear();
		keysOwnHighlight = false;
	}
	void moveHighlight(int direction, bool fromKeys);
	bool highlightNamed(const std::string &name);
	/// The keys for the chooser popover, if it is open. (Before the screen runs: the popover's overlay takes the
	/// input buffer when it runs)
	void handleChooserKeys();

private:
	std::shared_ptr<MainMenuRow> addRow(const std::string &name, const WzString &title, MenuIcon icon, const WzString &hint, const std::function<void ()> &action);
	std::shared_ptr<MainMenuButton> addButton(const std::string &name, const WzString &label, MenuIcon icon, const WzString &hint, const std::function<void ()> &action, bool iconOnly = false);
	void addNav(MainMenuNav *nav);
	void layOut();
	int columnPartsNeed();
	void setLit(int index, bool fromKeys);
	void updateDividers();
	void handleInput();
	void openLoadMenu(const std::shared_ptr<WIDGET> &anchor);
	void openReplayMenu(const std::shared_ptr<WIDGET> &anchor);
	struct ChooserItem
	{
		WzString label;
		MenuIcon icon;
		LegacyRequester requester;
	};
	void openChooser(const std::shared_ptr<WIDGET> &anchor, const std::vector<ChooserItem> &choices);
	void publishHints();
	WzRect panelRect() const { return panel; }

	MainMenuData data;
	MenuSize builtSize = MenuSize::Regular;
	MainMenuSubtitles builtSubtitles = MainMenuSubtitles::HintLine;
	unsigned int builtDisplayScale = 0;
	bool rebuildScheduled = false;

	WzRect panel;
	WzRect hintRect;
	MenuText hintText{MenuFont::RowSub};

	std::shared_ptr<MainMenuLogo> logo;
	std::shared_ptr<MenuFadeScrollList> list;
	std::vector<std::shared_ptr<MainMenuRow>> rows;
	std::vector<std::shared_ptr<MainMenuSection>> sections;
	std::vector<std::shared_ptr<MainMenuButton>> headerButtons; ///< compact: Options and Quit beside the logo
	std::shared_ptr<MainMenuContinueCard> continueCard;
	std::vector<std::shared_ptr<MainMenuButton>> stripButtons;   ///< Options, Intro (left), Quit (right)
	std::vector<std::shared_ptr<MainMenuLink>> links;
	std::shared_ptr<MainMenuInfoCard> info;
	std::shared_ptr<MainMenuLegalLine> legal;

	/// The parts the highlight moves through, in order (the arrow keys go down this list)
	std::vector<MainMenuNav *> navs;
	int lit = -1;
	std::string litName;           ///< kept over a rebuild
	bool keysOwnHighlight = false; ///< the keyboard or a gamepad moved it last (else the pointer)
	int lastMouseX = -1;
	int lastMouseY = -1;
	MenuSceneCue lastCue = MenuSceneCue::None;
	uint32_t skinGeneration = UINT32_MAX;
	int laidOutWidth = -1;
	int laidOutHeight = -1;
	uint32_t updateCheckedAt = 0;

	bool activatingByKeys = false; ///< (while Enter or Space opens the highlighted part)
	/// The popover that asks which kind of save or replay (Load game, Replays), and its items: it has no keys of its own
	std::weak_ptr<PopoverWidget> chooser;
	std::shared_ptr<PopoverMenuWidget> chooserMenu;
	std::vector<std::shared_ptr<MenuPopupItem>> chooserItems;
};

void MainMenuForm::addNav(MainMenuNav *nav)
{
	navs.push_back(nav);
}

std::shared_ptr<MainMenuRow> MainMenuForm::addRow(const std::string &name, const WzString &title, MenuIcon icon, const WzString &hint, const std::function<void ()> &action)
{
	auto row = std::make_shared<MainMenuRow>();
	row->setNavText(true);
	row->setTitle(title);
	row->setIcon(icon);
	row->setChevron(true);
	row->name = name;
	row->hint = hint;
	if (rowsShowSubtitles())
	{
		row->setSubtitle(hint);
	}
	row->setOnClick([action](MenuControl &) { schedule(action); });
	row->setGeometry(0, 0, row->idealWidth(), row->idealHeight());
	rows.push_back(row);
	list->addItem(row);
	addNav(row.get());
	return row;
}

std::shared_ptr<MainMenuButton> MainMenuForm::addButton(const std::string &name, const WzString &label, MenuIcon icon, const WzString &hint, const std::function<void ()> &action, bool iconOnly)
{
	auto button = makeButton(iconOnly ? WzString() : label, icon);
	button->name = name;
	button->hint = hint;
	if (iconOnly)
	{
		button->setTip(label.toUtf8());
	}
	button->setOnClick([action](MenuControl &) { schedule(action); });
	attach(button);
	return button;
}

void MainMenuForm::build()
{
	// Keep the highlight's place over the rebuild
	if (lit >= 0 && lit < static_cast<int>(navs.size()))
	{
		litName = navs[static_cast<size_t>(lit)]->name;
	}
	for (const auto &child : std::vector<std::shared_ptr<WIDGET>>(children().begin(), children().end()))
	{
		detach(child);
	}
	navs.clear();
	rows.clear();
	sections.clear();
	headerButtons.clear();
	stripButtons.clear();
	links.clear();
	continueCard.reset();
	setLit(-1, false);

	data = loadData();
	builtSize = menuLayoutSize();
	builtSubtitles = currentSettings.subtitles;
	builtDisplayScale = wzGetCurrentDisplayScale();
	const bool compact = builtSize == MenuSize::Compact;

	logo = std::make_shared<MainMenuLogo>();
	attach(logo);

	const WzString optionsHint = WzString::fromUtf8(_("Graphics, sound, controls and gameplay"));
	const WzString quitHint = WzString::fromUtf8(_("Close Warzone 2100"));
	const WzString introHint = data.hasVideos ? WzString::fromUtf8(_("Watch the opening video again")) : WzString::fromUtf8(_("Videos are missing, download them from http://wz2100.net"));
	if (compact)
	{
		headerButtons.push_back(addButton("button:options", WzString::fromUtf8(_("Options")), MenuIcon::Options, optionsHint, []() { frontendOpenOptions(); }, true));
		headerButtons.push_back(addButton("button:quit", WzString::fromUtf8(_("Quit")), MenuIcon::Quit, quitHint, []() { frontendQuit(); }, true));
		for (const auto &button : headerButtons)
		{
			addNav(button.get());
		}
	}

	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	attach(list);

	auto addSection = [this](const WzString &text) {
		auto section = MainMenuSection::make(text);
		sections.push_back(section);
		list->addItem(section);
	};

	// Play
	addSection(WzString::fromUtf8(_("Play")).toUpper());
	addRow("row:campaign", WzString::fromUtf8(_("Campaign")), MenuIcon::Campaign, WzString::fromUtf8(_("Alpha, Beta, Gamma and community campaigns")), []() { frontendOpenCampaign(); })->cue = MenuSceneCue::Campaign;
	addRow("row:skirmish", WzString::fromUtf8(_("Skirmish")), MenuIcon::Skirmish, WzString::fromUtf8(_("You against AI on any map")), []() { frontendOpenSkirmish(); })->cue = MenuSceneCue::Multiplayer;
	addRow("row:multiplayer", WzString::fromUtf8(_("Multiplayer")), MenuIcon::Multiplayer, WzString::fromUtf8(_("Host, join or browse online games")), []() { frontendOpenMultiplayer(); })->cue = MenuSceneCue::Multiplayer;
	const WzString challengesHint = data.challenges > 0
		// TRANSLATORS: how many challenges the player has won, ex. "2 of 7 won"
		? WzString::fromUtf8(astringf(_("%zu of %zu won"), data.challengesWon, data.challenges))
		: WzString::fromUtf8(_("Set battles with a score to beat"));
	addRow("row:challenges", WzString::fromUtf8(_("Challenges")), MenuIcon::Challenges, challengesHint, []() {
		changeTitleUI(std::make_shared<WzLegacyRequesterTitleUI>(wzTitleUICurrent, LegacyRequester::Challenges));
	});

	// Library
	addSection(WzString::fromUtf8(_("Library")).toUpper());
	{
		const size_t saves = data.campaignSaves + data.skirmishSaves + data.challengeSaves;
		std::vector<std::string> kinds;
		if (data.campaignSaves > 0) { kinds.push_back(_("Campaign")); }
		if (data.skirmishSaves > 0) { kinds.push_back(_("Skirmish")); }
		if (data.challengeSaves > 0) { kinds.push_back(_("Challenges")); }
		std::string hint = saves == 0 ? std::string(_("No saved games yet"))
			// TRANSLATORS: the number of saved games, ex. "38 saves"
			: astringf(ngettext("%zu save", "%zu saves", saves), saves);
		for (size_t i = 0; i < kinds.size(); ++i)
		{
			hint += (i == 0 ? " \xC2\xB7 " : ", ") + kinds[i];
		}
		std::weak_ptr<MainMenuForm> weakSelf = std::static_pointer_cast<MainMenuForm>(shared_from_this());
		auto row = addRow("row:load", WzString::fromUtf8(_("Load game")), MenuIcon::Load, WzString::fromUtf8(hint), nullptr);
		std::weak_ptr<MainMenuRow> weakRow = row;
		row->setOnClick([weakSelf, weakRow](MenuControl &) {
			auto self = weakSelf.lock();
			auto anchor = weakRow.lock();
			if (self && anchor)
			{
				self->openLoadMenu(anchor);
			}
		});
	}
	{
		const size_t replays = data.skirmishReplays + data.multiplayerReplays;
		std::string hint = replays == 0 ? std::string(_("No replays yet"))
			// TRANSLATORS: the number of recorded replays, ex. "6 replays"
			: astringf(ngettext("%zu replay", "%zu replays", replays), replays);
		if (data.skirmishReplays > 0 && data.multiplayerReplays > 0)
		{
			hint += std::string(" \xC2\xB7 ") + _("Skirmish and multiplayer");
		}
		else if (replays > 0)
		{
			hint += std::string(" \xC2\xB7 ") + (data.skirmishReplays > 0 ? _("Skirmish") : _("Multiplayer"));
		}
		std::weak_ptr<MainMenuForm> weakSelf = std::static_pointer_cast<MainMenuForm>(shared_from_this());
		auto row = addRow("row:replays", WzString::fromUtf8(_("Replays")), MenuIcon::Replay, WzString::fromUtf8(hint), nullptr);
		std::weak_ptr<MainMenuRow> weakRow = row;
		row->setOnClick([weakSelf, weakRow](MenuControl &) {
			auto self = weakSelf.lock();
			auto anchor = weakRow.lock();
			if (self && anchor)
			{
				self->openReplayMenu(anchor);
			}
		});
	}
	addRow("row:tutorial", WzString::fromUtf8(_("Tutorial")), MenuIcon::Tutorial, WzString::fromUtf8(_("Learn to build, research and fight")), []() { changeTitleMode(TUTORIAL); });
	if (compact)
	{
		auto intro = addRow("row:intro", WzString::fromUtf8(_("View intro")), MenuIcon::Intro, introHint, []() { frontendPlayIntro(); });
		intro->setDisabled(!data.hasVideos);
		if (!data.hasVideos)
		{
			intro->setTip(introHint.toUtf8());
		}
	}

	// The foot
	if (data.hasContinue)
	{
		continueCard = std::make_shared<MainMenuContinueCard>();
		continueCard->name = "continue";
		continueCard->setSave(WzString::fromUtf8(data.continueName), WzString::fromUtf8(data.continueWhen));
		std::string hint = std::string(_("Continue")) + " \xC2\xB7 " + data.continueName + " \xC2\xB7 " + data.continueMode;
		if (!data.continueWhenLong.empty())
		{
			hint += " \xC2\xB7 " + data.continueWhenLong;
		}
		continueCard->hint = WzString::fromUtf8(hint);
		continueCard->setOnClick([](MenuControl &) { schedule([]() { frontendContinueLastSave(); }); });
		attach(continueCard);
		addNav(continueCard.get());
	}
	if (!compact)
	{
		stripButtons.push_back(addButton("button:options", WzString::fromUtf8(_("Options")), MenuIcon::Options, optionsHint, []() { frontendOpenOptions(); }));
		auto intro = addButton("button:intro", WzString::fromUtf8(_("Intro")), MenuIcon::Intro, introHint, []() { frontendPlayIntro(); });
		intro->setDisabled(!data.hasVideos);
		if (!data.hasVideos)
		{
			intro->setTip(introHint.toUtf8());
		}
		stripButtons.push_back(intro);
		stripButtons.push_back(addButton("button:quit", WzString::fromUtf8(_("Quit")), MenuIcon::Quit, quitHint, []() { frontendQuit(); }));
		for (const auto &button : stripButtons)
		{
			addNav(button.get());
		}
		stripButtons[0]->cue = MenuSceneCue::Options;

		auto addLink = [this](const WzString &label, MenuIcon icon, const char *tip, const std::function<void ()> &action) {
			auto link = std::make_shared<MainMenuLink>(label, icon);
			link->setTip(tip);
			link->setOnClick([action](MenuControl &) { schedule(action); });
			attach(link);
			links.push_back(link);
		};
		addLink(WzString::fromUtf8(_("Community")), MenuIcon::Chat, _("Chat with players on Discord or IRC"), []() { frontendOpenCommunity(); });
		addLink(WzString::fromUtf8(_("Donate")), MenuIcon::Heart, _("Help support the project with our server costs"), []() { frontendOpenDonate(); });
		addLink(WzString::fromUtf8("wz2100.net"), MenuIcon::ExternalLink, _("News, forums and downloads"), []() { frontendOpenWebsite(); });
	}
	else
	{
		headerButtons[0]->cue = MenuSceneCue::Options;
	}

	info = std::make_shared<MainMenuInfoCard>();
	info->refreshUpdate();
	attach(info);
	legal = std::make_shared<MainMenuLegalLine>();
	std::weak_ptr<MainMenuForm> weakSelf = std::static_pointer_cast<MainMenuForm>(shared_from_this());
	legal->setOnClick([weakSelf](MenuControl &) {
		schedule([weakSelf]() {
			// (over the line: the menu's, as a rebuild for another size makes a new one)
			showAboutScreen([weakSelf]() {
				auto self = weakSelf.lock();
				return (self && self->legal) ? self->legal->screenGeometry() : WzRect();
			});
		});
	});
	attach(legal);

	// The highlight stays where it was only while the keys or a gamepad own it
	int restored = -1;
	for (size_t i = 0; i < navs.size() && (keysOwnHighlight || isGamepadActiveInput()); ++i)
	{
		if (!litName.empty() && navs[i]->name == litName && navs[i]->control().focusable())
		{
			restored = static_cast<int>(i);
		}
	}
	laidOutWidth = -1;
	layOut();
	if (restored >= 0)
	{
		setLit(restored, true);
	}
}

static WzRect mainMenuPanelRectFor(const MenuLayout &layout)
{
	const MainMenuMetrics m = metricsFor(layout.size());
	int width = m.panelWidth;
	if (layout.size() != MenuSize::Compact)
	{
		const int need = (columnNeed.width > 0 && columnNeed.size == layout.size()) ? columnNeed.width : m.panelWidth;
		width = std::min(width, static_cast<int>(static_cast<float>(layout.screenWidth()) * COLUMN_SCREEN_SHARE));
		width = std::min(std::max(width, need), m.panelMaxWidth);
	}
	width = std::max(0, std::min(width, layout.screenWidth() - 2 * m.margin));
	return WzRect(m.margin, m.margin, width, std::max(0, layout.screenHeight() - 2 * m.margin));
}

void MainMenuForm::layOut()
{
	const MenuLayout &layout = MenuLayout::current();
	MenuSkin &skin = currentMenuSkin();
	const MainMenuMetrics &mm = currentMetrics();
	laidOutWidth = layout.screenWidth();
	laidOutHeight = layout.screenHeight();
	skinGeneration = skin.generation();
	if (list && layout.size() != MenuSize::Compact)
	{
		columnNeed.size = layout.size();
		columnNeed.width = columnPartsNeed();
	}
	panel = mainMenuPanelRectFor(layout);
	if (!list)
	{
		return;
	}
	const bool compact = layout.compact();
	const int x0 = panel.x() + mm.padX;
	const int w = std::max(0, panel.width() - 2 * mm.padX);
	const int top = panel.y() + mm.padTop;
	const int bottom = panel.bottom() - mm.padBottom;

	// The header
	int listTop = top;
	if (compact)
	{
		logo->setGeometry(x0, top - 2, mm.compactLogoWidth, mm.compactLogoHeight);
		const int size = mm.compactButton;
		const int buttonsY = top - 2 + (mm.compactLogoHeight - size) / 2;
		int bx = x0 + w - 2;
		for (auto it = headerButtons.rbegin(); it != headerButtons.rend(); ++it)
		{
			bx -= size;
			(*it)->setGeometry(bx, buttonsY, size, size);
			bx -= mm.stripGap;
		}
		listTop = top + mm.compactHeader + mm.headerGap;
	}
	else
	{
		const int logoW = std::max(0, w - 2 * mm.logoInset);
		const int logoH = static_cast<int>(static_cast<float>(logoW) / LOGO_ASPECT + 0.5f);
		logo->setGeometry(x0 + mm.logoInset, top, logoW, logoH);
		listTop = top + logoH + mm.headerGap;
	}

	// The foot, from the bottom up
	int y = bottom;
	if (!links.empty())
	{
		const int h = mm.linksHeight;
		int lx = x0 + 4;
		for (size_t i = 0; i < links.size(); ++i)
		{
			auto &link = links[i];
			// (the website link only where there's room for it)
			const int lw = link->idealWidth();
			const bool shown = i < 2 || lx + lw <= x0 + w;
			link->show(shown);
			if (!shown)
			{
				continue;
			}
			link->setGeometry(lx, y - h, lw, h);
			lx += lw + mm.linkGap;
		}
		y -= h + mm.gapStripLinks;
	}
	if (!stripButtons.empty())
	{
		const int h = mm.stripHeight;
		int bx = x0;
		for (size_t i = 0; i + 1 < stripButtons.size(); ++i)
		{
			const int bw = stripButtons[i]->idealWidth();
			stripButtons[i]->setGeometry(bx, y - h, bw, h);
			bx += bw + mm.stripGap;
		}
		auto &quit = stripButtons.back();
		const int qw = quit->idealWidth();
		quit->setGeometry(x0 + w - qw, y - h, qw, h);
		y -= h + mm.gapHintStrip;
	}
	if (showsHintLine())
	{
		hintRect = WzRect(x0 + 6, y - mm.hintHeight, std::max(0, w - 12), mm.hintHeight);
		y -= mm.hintHeight + mm.gapContinueHint;
	}
	else
	{
		hintRect = WzRect();
		if (!stripButtons.empty())
		{
			y += mm.gapHintStrip - mm.gapContinueHint;
		}
	}
	if (continueCard)
	{
		continueCard->setGeometry(x0, y - mm.continueHeight, w, mm.continueHeight);
		y -= mm.continueHeight + mm.gapAboveFoot;
	}
	else
	{
		y -= mm.gapAboveFoot;
	}
	int listNeed = 0;
	for (const auto &section : sections)
	{
		listNeed += section->idealHeight();
	}
	for (const auto &row : rows)
	{
		listNeed += row->idealHeight();
	}
	if (compact)
	{
		// The logo grows into the height the rows leave, as wide as the room left of the header buttons allows
		const int spare = (y - listTop) - listNeed;
		const int buttonsLeft = headerButtons.empty() ? x0 + w : headerButtons.front()->x();
		const int widest = buttonsLeft - 2 * mm.stripGap - x0;
		const int tallest = static_cast<int>(static_cast<float>(widest) / LOGO_ASPECT);
		const int logoH = std::min(mm.compactLogoHeight + std::max(0, spare), tallest);
		if (logoH > mm.compactLogoHeight)
		{
			const int logoW = static_cast<int>(static_cast<float>(logoH) * LOGO_ASPECT + 0.5f);
			logo->setGeometry(x0, top - 2, std::min(logoW, widest), logoH);
			const int buttonsY = top - 2 + (logoH - mm.compactButton) / 2;
			for (const auto &button : headerButtons)
			{
				button->setGeometry(button->x(), buttonsY, button->width(), button->height());
			}
			listTop += logoH - mm.compactLogoHeight;
		}
	}
	else
	{
		// The logo gives up some of its height (to 60%) so the rows fit without scrolling
		const int shortBy = listNeed - (y - listTop);
		if (shortBy > 0)
		{
			const int logoH = logo->height();
			const int newH = std::max(logoH * 3 / 5, logoH - shortBy);
			logo->setGeometry(logo->x(), logo->y(), logo->width(), newH);
			listTop -= logoH - newH;
		}
	}
	list->setGeometry(x0, listTop, w, std::max(0, y - listTop));

	// The info card, top right (only where it doesn't run into the panel)
	if (info)
	{
		const WzSize size = info->contentSize();
		const int room = layout.screenWidth() - panel.right() - 2 * mm.margin;
		const int iw = std::min(size.width(), std::max(0, room));
		info->setGeometry(layout.screenWidth() - mm.margin - iw, mm.margin, iw, size.height());
		info->show(room >= size.width() / 2);
	}
	// The copyright line: centered on the screen, or on the space right of the panel when that would overlap it
	if (legal)
	{
		const int lw = legal->idealWidth();
		const int lh = legal->idealHeight();
		int lx = (layout.screenWidth() - lw) / 2;
		if (lx < panel.right() + mm.margin)
		{
			lx = panel.right() + (layout.screenWidth() - panel.right() - lw) / 2;
		}
		legal->setGeometry(std::max(panel.right() + 4, lx), layout.screenHeight() - mm.legalBottom - lh, std::min(lw, std::max(0, layout.screenWidth() - panel.right() - 8)), lh);
	}
	updateDividers();
}

int MainMenuForm::columnPartsNeed()
{
	const MainMenuMetrics &mm = currentMetrics();
	const MenuMetrics &m = currentMenuSkin().metrics();
	int need = 0;
	for (const auto &row : rows)
	{
		need = std::max(need, row->idealWidth() + m.rowGap + m.chevronSize);
	}
	if (continueCard)
	{
		need = std::max(need, continueCard->idealWidth());
	}
	// Options and Intro at the left, and Quit at the right with a gap of two
	int strip = stripButtons.empty() ? 0 : static_cast<int>(stripButtons.size()) * mm.stripGap;
	for (const auto &button : stripButtons)
	{
		strip += button->idealWidth();
	}
	need = std::max(need, strip);
	// The links but the website link (it shows only where there's room)
	int linksWidth = 4;
	for (size_t i = 0; i < links.size() && i < 2; ++i)
	{
		linksWidth += links[i]->idealWidth() + (i > 0 ? mm.linkGap : 0);
	}
	need = std::max(need, linksWidth);
	return need + 2 * mm.padX;
}

void MainMenuForm::updateDividers()
{
	// A line between rows, but not after a section's last row,
	// and the lit or hovered row has a line above and below it
	auto standsOut = [](const std::shared_ptr<MainMenuRow> &row) {
		return row && (row->isSelected() || row->pointerOver());
	};
	for (size_t i = 0; i < list->numItems(); ++i)
	{
		auto row = std::dynamic_pointer_cast<MainMenuRow>(list->getItemAtIdx(i));
		if (!row)
		{
			continue;
		}
		auto next = (i + 1 < list->numItems()) ? std::dynamic_pointer_cast<MainMenuRow>(list->getItemAtIdx(i + 1)) : nullptr;
		row->setDivider(next != nullptr && !standsOut(row) && !standsOut(next));
	}
}

void MainMenuForm::setLit(int index, bool fromKeys)
{
	if (index == lit)
	{
		return;
	}
	if (lit >= 0 && lit < static_cast<int>(navs.size()))
	{
		navs[static_cast<size_t>(lit)]->setLit(false);
	}
	lit = index;
	if (lit < 0 || lit >= static_cast<int>(navs.size()))
	{
		lit = -1;
		hintText.setText(WzString());
		if (lastCue != MenuSceneCue::None)
		{
			lastCue = MenuSceneCue::None;
			menuScene_OnMenuHover(MenuSceneCue::None);
		}
		return;
	}
	MainMenuNav *nav = navs[static_cast<size_t>(lit)];
	nav->setLit(true);
	litName = nav->name;
	hintText.setText(nav->hint);
	if (fromKeys)
	{
		keysOwnHighlight = true;
		menuEnsureVisible(nav->control());
		if (isGamepadActiveInput())
		{
			// (the gamepad's cursor goes where the highlight went)
			const WzRect rect = widgetScreenRect(nav->control());
			gamepadCursorHopTo(rect.x() + rect.width() / 2, rect.y() + rect.height() / 2);
		}
	}
	if (nav->cue != lastCue)
	{
		lastCue = nav->cue;
		menuScene_OnMenuHover(nav->cue);
	}
}

void MainMenuForm::moveHighlight(int direction, bool fromKeys)
{
	if (navs.empty())
	{
		return;
	}
	int index = lit;
	if (index < 0)
	{
		// From nothing: the first row going down, the last part going up
		index = direction > 0 ? -1 : static_cast<int>(navs.size());
		if (direction > 0)
		{
			for (size_t i = 0; i < navs.size(); ++i)
			{
				if (dynamic_cast<MainMenuRow *>(navs[i]) != nullptr)
				{
					index = static_cast<int>(i) - 1;
					break;
				}
			}
		}
	}
	for (int next = index + direction; next >= 0 && next < static_cast<int>(navs.size()); next += direction)
	{
		if (navs[static_cast<size_t>(next)]->control().focusable() && navs[static_cast<size_t>(next)]->control().visible())
		{
			setLit(next, fromKeys);
			return;
		}
	}
}

bool MainMenuForm::highlightNamed(const std::string &name)
{
	for (size_t i = 0; i < navs.size(); ++i)
	{
		if (navs[i]->name == name)
		{
			setLit(static_cast<int>(i), true);
			return true;
		}
	}
	return false;
}

static void openLegacyRequester(LegacyRequester requester)
{
	schedule([requester]() {
		changeTitleUI(std::make_shared<WzLegacyRequesterTitleUI>(wzTitleUICurrent, requester));
	});
}

void MainMenuForm::openLoadMenu(const std::shared_ptr<WIDGET> &anchor)
{
	const size_t campaign = data.campaignSaves;
	const size_t skirmish = data.skirmishSaves + data.challengeSaves;
	if (campaign == 0 || skirmish == 0)
	{
		openLegacyRequester(skirmish > 0 ? LegacyRequester::LoadSkirmish : LegacyRequester::LoadCampaign);
		return;
	}
	openChooser(anchor, {
		{WzString::fromUtf8(astringf("%s (%zu)", _("Campaign"), campaign)), MenuIcon::Campaign, LegacyRequester::LoadCampaign},
		{WzString::fromUtf8(astringf("%s (%zu)", _("Skirmish"), skirmish)), MenuIcon::Skirmish, LegacyRequester::LoadSkirmish},
	});
}

void MainMenuForm::openReplayMenu(const std::shared_ptr<WIDGET> &anchor)
{
	if (data.skirmishReplays == 0 || data.multiplayerReplays == 0)
	{
		openLegacyRequester(data.multiplayerReplays > 0 ? LegacyRequester::MultiplayerReplay : LegacyRequester::SkirmishReplay);
		return;
	}
	openChooser(anchor, {
		{WzString::fromUtf8(astringf("%s (%zu)", _("Skirmish"), data.skirmishReplays)), MenuIcon::Skirmish, LegacyRequester::SkirmishReplay},
		{WzString::fromUtf8(astringf("%s (%zu)", _("Multiplayer"), data.multiplayerReplays)), MenuIcon::Multiplayer, LegacyRequester::MultiplayerReplay},
	});
}

void MainMenuForm::openChooser(const std::shared_ptr<WIDGET> &anchor, const std::vector<ChooserItem> &choices)
{
	chooserMenu = menuMakePopoverMenu();
	chooserItems.clear();
	for (const auto &choice : choices)
	{
		auto item = MenuPopupItem::make(choice.label, choice.icon);
		const LegacyRequester requester = choice.requester;
		item->setOnClick([requester]() { openLegacyRequester(requester); });
		menuAddPopoverItem(*chooserMenu, item);
		chooserItems.push_back(item);
	}
	// (opened with the keys: the first item is the keys' choice. With the pointer, none until a key is pressed)
	if (activatingByKeys && !chooserItems.empty())
	{
		chooserItems.front()->setKeyLit(true);
	}
	chooser = chooserMenu->openMenu(anchor, PopoverWidget::Alignment::RightOfParent, Vector2i(0, 2));
}

/// Up and Down (Tab, the D-pad) move the chooser's highlight, Enter or Space picks. (Esc, and a click outside, close
/// it: the popover does that)
void MainMenuForm::handleChooserKeys()
{
	auto popover = chooser.lock();
	if (!popover || !chooserMenu || chooserItems.empty() || W_EDITBOX::currentEditBox() != nullptr)
	{
		if (!popover)
		{
			chooserMenu.reset();
			chooserItems.clear();
		}
		return;
	}
	int current = -1;
	for (size_t i = 0; i < chooserItems.size(); ++i)
	{
		if (chooserItems[i]->isKeyLit())
		{
			current = static_cast<int>(i);
		}
	}
	const int count = static_cast<int>(chooserItems.size());
	const bool up = keyPressed(KEY_UPARROW) || gamepadButtonPressed(GPAD_BTN_DPAD_UP) || (keyPressed(KEY_TAB) && (keyDown(KEY_LSHIFT) || keyDown(KEY_RSHIFT)));
	const bool down = keyPressed(KEY_DOWNARROW) || gamepadButtonPressed(GPAD_BTN_DPAD_DOWN) || (keyPressed(KEY_TAB) && !keyDown(KEY_LSHIFT) && !keyDown(KEY_RSHIFT));
	if (up || down)
	{
		const int next = (current < 0) ? (down ? 0 : count - 1) : (current + (down ? 1 : -1) + count) % count;
		for (int i = 0; i < count; ++i)
		{
			chooserItems[static_cast<size_t>(i)]->setKeyLit(i == next);
		}
	}
	else if (current >= 0 && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE)))
	{
		inputLoseFocus();
		auto item = chooserItems[static_cast<size_t>(current)];
		chooserMenu->closeMenu();
		item->activate();
	}
}

void MainMenuForm::handleInput()
{
	// The pointer: moving it (or clicking) hands the highlight back to it, and the highlight then follows it
	// (none when it is over no row or button)
	const bool pointerMoved = mouseX() != lastMouseX || mouseY() != lastMouseY || mousePressed(MOUSE_LMB);
	lastMouseX = mouseX();
	lastMouseY = mouseY();
	if (pointerMoved && !isGamepadActiveInput())
	{
		keysOwnHighlight = false;
	}
	if (!keysOwnHighlight || isGamepadActiveInput())
	{
		int hovered = -1;
		for (size_t i = 0; i < navs.size(); ++i)
		{
			if (navs[i]->pointerOver() && navs[i]->control().focusable())
			{
				hovered = static_cast<int>(i);
				break;
			}
		}
		if (hovered >= 0 || (!keysOwnHighlight && !isGamepadActiveInput()))
		{
			setLit(hovered, false);
		}
	}

	if (W_EDITBOX::currentEditBox() != nullptr)
	{
		return;
	}
	if (!chooser.expired() || menuOverlayOpen())
	{
		return;
	}
	// The keyboard and a gamepad's directions
	const bool up = keyPressed(KEY_UPARROW) || gamepadButtonPressed(GPAD_BTN_DPAD_UP);
	const bool down = keyPressed(KEY_DOWNARROW) || gamepadButtonPressed(GPAD_BTN_DPAD_DOWN) || (keyPressed(KEY_TAB) && !keyDown(KEY_LSHIFT) && !keyDown(KEY_RSHIFT));
	const bool left = keyPressed(KEY_LEFTARROW) || gamepadButtonPressed(GPAD_BTN_DPAD_LEFT);
	const bool right = keyPressed(KEY_RIGHTARROW) || gamepadButtonPressed(GPAD_BTN_DPAD_RIGHT);
	const bool backTab = keyPressed(KEY_TAB) && (keyDown(KEY_LSHIFT) || keyDown(KEY_RSHIFT));
	auto onButtons = [this]() {
		return lit >= 0 && dynamic_cast<MainMenuButton *>(navs[static_cast<size_t>(lit)]) != nullptr;
	};
	if (up || down || backTab || ((left || right) && onButtons()))
	{
		keysOwnHighlight = true;
		moveHighlight((down || right) ? 1 : -1, true);
	}
	else if (keyPressed(KEY_ESC))
	{
		// Esc doesn't quit from here: it takes the highlight to Quit
		inputLoseFocus();
		keysOwnHighlight = true;
		highlightNamed("button:quit");
	}
	else if (lit >= 0 && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE)))
	{
		inputLoseFocus();
		activatingByKeys = true;
		navs[static_cast<size_t>(lit)]->control().activate();
		activatingByKeys = false;
	}
}

void MainMenuForm::publishHints()
{
	const MenuLayout &layout = MenuLayout::current();
	const MainMenuMetrics &mm = currentMetrics();
	MenuSceneLayoutHints hints;
	hints.valid = true;
	const int sceneLeft = std::min(panel.right() + mm.margin, layout.screenWidth());
	if (layout.screenWidth() - sceneLeft >= layout.screenWidth() / 3)
	{
		// The bay at the right of the column
		hints.sceneRect = WzRect(sceneLeft, 0, layout.screenWidth() - sceneLeft, layout.screenHeight());
		hints.focus = MenuSceneLayoutHints::Focus::Showcase;
	}
	else
	{
		hints.sceneRect = WzRect(0, 0, layout.screenWidth(), layout.screenHeight());
		hints.focus = MenuSceneLayoutHints::Focus::Background;
	}
	hints.occluders.push_back(panel);
	if (info && info->visible())
	{
		hints.occluders.push_back(info->screenGeometry());
	}
	menuScene_SetLayoutHints(hints);
}

void MainMenuForm::run(W_CONTEXT *)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuLayout &layout = MenuLayout::current();
	if (layout.size() != builtSize || currentSettings.subtitles != builtSubtitles || wzGetCurrentDisplayScale() != builtDisplayScale)
	{
		// Different parts (the compact layout's, or the rows' second lines, or text for another display scale), made
		// after the widgets have run, as widgets can't be added or removed while they run
		if (!rebuildScheduled)
		{
			rebuildScheduled = true;
			auto weakSelf = std::weak_ptr<MainMenuForm>(std::static_pointer_cast<MainMenuForm>(shared_from_this()));
			widgScheduleTask([weakSelf]() {
				if (auto self = weakSelf.lock())
				{
					self->rebuildScheduled = false;
					self->build();
				}
			});
		}
	}
	else if (skin.generation() != skinGeneration || layout.screenWidth() != laidOutWidth || layout.screenHeight() != laidOutHeight)
	{
		layOut();
	}
	if (info && wzGetTicks() - updateCheckedAt > 1000)
	{
		updateCheckedAt = wzGetTicks();
		info->refreshUpdate();
	}
	handleInput();
	updateDividers();
	publishHints();
}

void MainMenuForm::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	if (panel.width() <= 0)
	{
		layOut();
	}
	skin.drawPanel(WzRect(xOffset + panel.x(), yOffset + panel.y(), panel.width(), panel.height()), true);
	if (hintRect.width() > 0 && !hintText.empty())
	{
		hintText.drawLeft(skin, WzRect(xOffset + hintRect.x(), yOffset + hintRect.y(), hintRect.width(), hintRect.height()), skin.colors().text2);
	}
}

std::vector<MainMenuPart> MainMenuForm::describe() const
{
	std::vector<MainMenuPart> parts;
	auto add = [&parts](const std::string &name, const WzRect &rect, bool shown, bool isLit, int minHeight, const std::string &text) {
		MainMenuPart part;
		part.name = name;
		part.rect = rect;
		part.shown = shown;
		part.lit = isLit;
		part.minHeight = minHeight;
		part.text = text;
		parts.push_back(part);
	};
	const MenuMetrics &m = currentMenuSkin().metrics();
	add("panel", panel, true, false, 0, std::string());
	add("logo", logo->screenGeometry(), true, false, 0, usesClassicLogo() ? "classic" : "steel");
	add("list", list->screenGeometry(), true, false, 0, std::string());
	const WzRect listRect = list->screenGeometry();
	for (size_t i = 0; i < navs.size(); ++i)
	{
		MenuControl &control = const_cast<MainMenuNav *>(navs[i])->control();
		WzRect rect = control.screenGeometry();
		bool shown = control.visible();
		if (dynamic_cast<MainMenuRow *>(navs[i]) != nullptr)
		{
			// (a row scrolled out of the list doesn't show)
			shown = shown && rect.top() < listRect.bottom() && rect.bottom() > listRect.top();
		}
		add(navs[i]->name, rect, shown, static_cast<int>(i) == lit, m.minTouchHeight, std::string());
	}
	for (const auto &section : sections)
	{
		const WzRect rect = section->screenGeometry();
		add("section", rect, rect.top() < listRect.bottom() && rect.bottom() > listRect.top(), false, 0, std::string());
	}
	add("hint", hintRect, hintRect.width() > 0, false, 0, hintText.getText().toUtf8());
	for (size_t i = 0; i < links.size(); ++i)
	{
		add(std::string("link:") + std::to_string(i), links[i]->screenGeometry(), links[i]->visible(), false, 0, std::string());
	}
	add("info", info->screenGeometry(), info->visible(), false, 0, std::string());
	add("legal", legal->screenGeometry(), legal->visible(), false, 0, std::string());
	return parts;
}

// MARK: - Settings

const MainMenuSettings &mainMenuSettings()
{
	return currentSettings;
}

void mainMenuSetSettings(const MainMenuSettings &settings)
{
	currentSettings = settings;
}

void mainMenuLoadSettings(const std::function<nonstd::optional<int> (const std::string &key)> &getInteger)
{
	MainMenuSettings settings;
	if (auto value = getInteger("mainMenuSubtitles"))
	{
		settings.subtitles = static_cast<MainMenuSubtitles>(std::max(0, std::min(value.value(), static_cast<int>(MainMenuSubtitles::Off))));
	}
	if (auto value = getInteger("menuLogo"))
	{
		settings.logo = static_cast<MenuLogoChoice>(std::max(0, std::min(value.value(), static_cast<int>(MenuLogoChoice::Classic))));
	}
	currentSettings = settings;
}

void mainMenuSaveSettings(const std::function<void (const std::string &key, int value)> &setInteger)
{
	setInteger("mainMenuSubtitles", static_cast<int>(currentSettings.subtitles));
	setInteger("menuLogo", static_cast<int>(currentSettings.logo));
}

WzRect mainMenuPanelRect(const MenuLayout &layout)
{
	return mainMenuPanelRectFor(layout);
}

// MARK: - The title screen

WzMainMenuTitleUI::WzMainMenuTitleUI()
{
	screen = W_SCREEN::make();
}

void WzMainMenuTitleUI::start()
{
	intRemoveReticule();
	ActivityManager::instance().navigateToMenu("Main");
	if (headlessGameMode())
	{
		return; // (nobody would see it: here, it's only where a hosted game goes back to)
	}
	if (!form)
	{
		form = MainMenuForm::make();
		screen->psForm->attach(form);
	}
	else
	{
		// The window may have been resized while another screen was showing
		const unsigned int width = static_cast<unsigned int>(pie_GetVideoBufferWidth());
		const unsigned int height = static_cast<unsigned int>(pie_GetVideoBufferHeight());
		screenSizeDidChange(width, height, width, height);
	}
	// (again on each return here: the saves, the challenges won and the settings may have changed)
	form->build();
}

TITLECODE WzMainMenuTitleUI::run()
{
	screen_disableMapPreview();
	if (form)
	{
		form->handleChooserKeys();
	}
	widgRunScreen(screen);
	return TITLECODE_CONTINUE;
}

void WzMainMenuTitleUI::render()
{
	widgDisplayScreen(screen);
}

void WzMainMenuTitleUI::screenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	screen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

std::vector<MainMenuPart> WzMainMenuTitleUI::describe() const
{
	return form ? form->describe() : std::vector<MainMenuPart>();
}

void WzMainMenuTitleUI::moveHighlight(int direction)
{
	if (form)
	{
		form->moveHighlight(direction, true);
	}
}

bool WzMainMenuTitleUI::highlightPart(const std::string &name)
{
	return form && form->highlightNamed(name);
}

void WzMainMenuTitleUI::rebuild(bool resetHighlight)
{
	if (!form)
	{
		return;
	}
	if (resetHighlight)
	{
		form->resetHighlight();
	}
	form->build();
}
