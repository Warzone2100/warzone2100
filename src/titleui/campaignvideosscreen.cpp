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


#include "campaignvideosscreen.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/screen.h"

#include "menu/menudialog.h"
#include "menu/menuframe.h"
#include "menu/menukeyhints.h"
#include "menu/menulayout.h"
#include "../campaignvideos.h"
#include "../frontend.h"
#include "../hud/hudwindow.h"
#include "../main.h"
#include "../screens/ingameopscreen.h"

#include <algorithm>
#include <array>
#include <cmath>

static WzRect widgetRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

/// A size from the design, in UI pixels
static int design(float px)
{
	return std::max(1, static_cast<int>(std::lround(px * currentMenuSkin().metrics().scale)));
}

static WzString fromUtf8(const std::string &text)
{
	return WzString::fromUtf8(text);
}

/// A card tinted with a tone's color (the Classic skin: its plain card)
static void drawToneCard(MenuSkin &skin, const WzRect &rect, nonstd::optional<MenuTone> tone)
{
	const MenuColors &c = skin.colors();
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawCard(rect, MenuState());
		return;
	}
	if (!tone.has_value())
	{
		skin.drawCard(rect, pal_RGBA(255, 255, 255, 8), c.divider);
		return;
	}
	const PIELIGHT colour = skin.toneColor(tone.value());
	skin.drawCard(rect, menuWithAlpha(colour, 20), menuMixColors(c.divider, colour, 0.45f));
}

static void fillRoundedBox(const WzRect &rect, PIELIGHT colour)
{
	UiBoxStyle style;
	style.shape = UiBoxShape::Rounded;
	style.corners = glm::vec4(std::min(rect.width(), rect.height()) / 2.f);
	style.soften = 0.f;
	style.fill = colour;
	pie_DrawRoundedBox(static_cast<float>(rect.x()), static_cast<float>(rect.y()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()), style);
}

/// ex. "about 2 min left" (`sentence`: "About 2 min left.")
static std::string timeLeftText(uint64_t bytesLeft, uint64_t bytesPerSecond, bool sentence = false)
{
	if (bytesPerSecond == 0 || bytesLeft == 0)
	{
		return std::string();
	}
	const uint64_t seconds = bytesLeft / bytesPerSecond;
	if (seconds > 90)
	{
		const unsigned minutes = static_cast<unsigned>((seconds + 30) / 60);
		return (sentence) ? astringf(ngettext("About %u min left.", "About %u min left.", minutes), minutes)
			: astringf(ngettext("about %u min left", "about %u min left", minutes), minutes);
	}
	const unsigned shown = static_cast<unsigned>(std::max<uint64_t>(seconds, 1));
	return (sentence) ? astringf(ngettext("About %u s left.", "About %u s left.", shown), shown)
		: astringf(ngettext("about %u s left", "about %u s left", shown), shown);
}

static unsigned percentOf(const WzDownloadStatus &status)
{
	if (status.bytesTotal == 0)
	{
		return 0;
	}
	return static_cast<unsigned>(std::min<uint64_t>(100, status.bytesDone * 100 / status.bytesTotal));
}

/// What a quality's card says under its description
enum class QualityBadge
{
	None,
	Recommended,
	Metered, ///< Compact, selected at first on a metered network
};

static const char *qualityDescription(CampaignVideoQuality quality)
{
	switch (quality)
	{
		case CampaignVideoQuality::Compact: return _("Smaller and quicker to get. Fine for small screens and slow connections.");
		case CampaignVideoQuality::Enhanced: return _("A sharper picture, for large screens.");
	}
	return "";
}

std::string campaignVideoSizesText()
{
	const auto &packages = campaignVideoPackages();
	if (packages.size() == 1)
	{
		return formatDownloadSize(packages.front().size);
	}
	if (packages.size() >= 2)
	{
		std::vector<uint64_t> sizes;
		for (const auto &package : packages)
		{
			sizes.push_back(package.size);
		}
		std::sort(sizes.begin(), sizes.end());
		// TRANSLATORS: the sizes of the campaign videos' downloads, ex. "167 MB or 520 MB"
		return astringf(_("%s or %s"), formatDownloadSize(sizes.front()).c_str(), formatDownloadSize(sizes.back()).c_str());
	}
	return std::string();
}

static std::string qualityTitle(CampaignVideoQuality quality)
{
	return astringf(_("%s quality"), campaignVideoQualityName(quality));
}

// MARK: - The hero

/// What the videos are: an icon, a line over the title, the title and a paragraph
class CampaignVideosHero : public WIDGET
{
public:
	static std::shared_ptr<CampaignVideosHero> make();
	/// Without the paragraph (where there's little room)
	void setShort(bool value);
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return design(600.f); }
	int32_t idealHeight() override;

private:
	int textX() const;
	void layOut();

	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText title{MenuFont::RowValue};
	std::shared_ptr<MenuParagraph> body;
	bool shortened = false;
};

std::shared_ptr<CampaignVideosHero> CampaignVideosHero::make()
{
	auto hero = std::make_shared<CampaignVideosHero>();
	hero->eyebrow.setText(WzString(_("Alpha \xC2\xB7 Beta \xC2\xB7 Gamma")).toUpper());
	hero->title.setText(_("The briefings and cutscenes of the campaign"));
	hero->body = MenuParagraph::make(_("Provide critical context and briefings when playing the Original Campaign. Download them once here, if they aren't installed yet."), MenuFont::Body, true);
	hero->attach(hero->body);
	return hero;
}

void CampaignVideosHero::setShort(bool value)
{
	shortened = value;
	body->show(!shortened);
	layOut();
}

int CampaignVideosHero::textX() const
{
	return design(22.f) + design(56.f) + design(20.f);
}

void CampaignVideosHero::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const int x = textX();
	const int w = std::max(0, std::min(width() - x - design(22.f), design(620.f)));
	const int top = design(16.f) + eyebrow.lineSize(skin) + design(4.f) + title.lineSize(skin) + design(6.f);
	body->setGeometry(x, top, w, body->height());
	body->setGeometry(x, top, w, body->idealHeight());
}

int32_t CampaignVideosHero::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int iconH = design(56.f) + 2 * design(16.f);
	int textH = 2 * design(16.f) + eyebrow.lineSize(skin) + design(4.f) + title.lineSize(skin);
	if (!shortened)
	{
		layOut();
		textH += design(6.f) + body->height();
	}
	return std::max(iconH, textH);
}

void CampaignVideosHero::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	drawToneCard(skin, rect, nonstd::nullopt);
	const int side = design(56.f);
	const WzRect iconBox(rect.x() + design(22.f), rect.y() + (rect.height() - side) / 2, side, side);
	skin.drawCard(iconBox, c.well, c.panelBorder);
	const int glyph = design(28.f);
	skin.drawIcon(MenuIcon::Intro, WzRect(iconBox.x() + (side - glyph) / 2, iconBox.y() + (side - glyph) / 2, glyph, glyph), c.accentText);

	const int x = rect.x() + textX();
	const int w = std::max(0, rect.right() - design(22.f) - x);
	const int eyebrowH = eyebrow.lineSize(skin);
	const int titleH = title.lineSize(skin);
	int y = rect.y() + design(16.f);
	if (shortened)
	{
		y = rect.y() + (rect.height() - (eyebrowH + design(4.f) + titleH)) / 2;
	}
	eyebrow.drawLeft(skin, WzRect(x, y, w, eyebrowH), c.label);
	y += eyebrowH + design(4.f);
	title.drawLeft(skin, WzRect(x, y, w, titleH), c.text);
}

// MARK: - A quality to choose

/// One of the packages: a radio, its name and size, what it's for, and why it's selected at first (if it is)
class CampaignVideosQualityCard : public MenuControl
{
public:
	static std::shared_ptr<CampaignVideosQualityCard> make(const CampaignVideoPackage &package, QualityBadge badge);
	CampaignVideoQuality getQuality() const { return quality; }
	const WzString &getName() const { return name.getText(); }
	/// Left and Right: the other card. Enter: download it
	void setOnKey(const std::function<bool (MenuKey)> &handler) { onKey = handler; }

	bool handleKey(MenuKey key) override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Card; }
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return design(300.f); }
	int32_t idealHeight() override;

private:
	void layOut();
	int textX() const { return design(16.f) + design(18.f) + design(10.f); }

	CampaignVideoQuality quality = CampaignVideoQuality::Enhanced;
	MenuText name{MenuFont::RowValue};
	MenuText size{MenuFont::RowValue};
	MenuText recommendation{MenuFont::Badge};
	MenuTone recommendationTone = MenuTone::Accent;
	std::shared_ptr<MenuParagraph> description;
	std::function<bool (MenuKey)> onKey;
};

std::shared_ptr<CampaignVideosQualityCard> CampaignVideosQualityCard::make(const CampaignVideoPackage &package, QualityBadge badge)
{
	auto card = std::make_shared<CampaignVideosQualityCard>();
	card->quality = package.quality;
	card->name.setText(campaignVideoQualityName(package.quality));
	card->size.setText(fromUtf8(formatDownloadSize(package.size)));
	switch (badge)
	{
		case QualityBadge::None:
			break;
		case QualityBadge::Recommended:
			card->recommendation.setText(_("Recommended for your system"));
			break;
		case QualityBadge::Metered:
			card->recommendation.setText(_("Smaller download for your metered connection"));
			card->recommendationTone = MenuTone::Muted;
			break;
	}
	card->description = MenuParagraph::make(qualityDescription(package.quality), MenuFont::Small, true);
	card->description->setTransparentToMouse(true);
	card->attach(card->description);
	return card;
}

void CampaignVideosQualityCard::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const int x = textX();
	const int w = std::max(0, width() - x - design(16.f));
	const int top = design(14.f) + std::max(name.lineSize(skin), size.lineSize(skin)) + design(6.f);
	description->setGeometry(x, top, w, description->height());
	description->setGeometry(x, top, w, description->idealHeight());
}

int32_t CampaignVideosQualityCard::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	layOut();
	int h = description->y() + description->height() + design(14.f);
	if (!recommendation.empty())
	{
		h += MenuBadge::sizeFor(recommendation, skin).height() + design(8.f);
	}
	return h;
}

bool CampaignVideosQualityCard::handleKey(MenuKey key)
{
	if (onKey && onKey(key))
	{
		return true;
	}
	return MenuControl::handleKey(key);
}

void CampaignVideosQualityCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	const MenuState state = menuState();
	if (skin.id() == MenuSkinId::Classic)
	{
		skin.drawCard(rect, state);
	}
	else if (state.selected)
	{
		skin.drawCard(rect, menuWithAlpha(c.accent, 22), c.accent);
	}
	else
	{
		skin.drawCard(rect, (state.hover) ? c.hover : c.well, c.panelBorder);
	}

	// The radio
	const int lineH = std::max(name.lineSize(skin), size.lineSize(skin));
	const int top = rect.y() + design(14.f);
	const int radio = design(18.f);
	const WzRect radioRect(rect.x() + design(16.f), top + (lineH - radio) / 2, radio, radio);
	const PIELIGHT ring = state.selected ? c.accent : c.label;
	UiBoxStyle ringStyle;
	ringStyle.shape = UiBoxShape::Rounded;
	ringStyle.corners = glm::vec4(radio / 2.f);
	ringStyle.soften = 0.f;
	ringStyle.fill = pal_RGBA(0, 0, 0, 0);
	ringStyle.border = ring;
	ringStyle.borderWidth = static_cast<float>(design(2.f));
	pie_DrawRoundedBox(static_cast<float>(radioRect.x()), static_cast<float>(radioRect.y()), static_cast<float>(radioRect.right()), static_cast<float>(radioRect.bottom()), ringStyle);
	if (state.selected)
	{
		const int dot = design(8.f);
		fillRoundedBox(WzRect(radioRect.x() + (radio - dot) / 2, radioRect.y() + (radio - dot) / 2, dot, dot), c.accent);
	}

	const int x = rect.x() + textX();
	const int right = rect.right() - design(16.f);
	const int sizeW = size.naturalWidth(skin);
	size.drawRight(skin, WzRect(right - sizeW, top, sizeW, lineH), c.text2);
	name.drawLeft(skin, WzRect(x, top, std::max(0, right - sizeW - design(10.f) - x), lineH), skin.rowTextColor(state));

	if (!recommendation.empty())
	{
		const WzSize badge = MenuBadge::sizeFor(recommendation, skin);
		const int badgeY = rect.y() + description->y() + description->height() + design(8.f);
		MenuBadge::draw(recommendation, recommendationTone, WzRect(x, badgeY, std::min(badge.width(), std::max(0, right - x)), badge.height()), skin);
	}
	drawFocus(rect);
}

// MARK: - The download's progress

/// The download: its quality and percent, a bar, what it's doing (and the steps), a notice, and Pause and Cancel
class CampaignVideosProgressCard : public WIDGET
{
public:
	static std::shared_ptr<CampaignVideosProgressCard> make();
	/// Brings it up to date with the download (each frame)
	void update(const WzDownloadStatus &status, nonstd::optional<CampaignVideoQuality> quality);
	const std::shared_ptr<MenuButton> &getPauseButton() const { return pauseButton; }
	const std::shared_ptr<MenuButton> &getCancelButton() const { return cancelButton; }
	bool hasNotice() const { return notice->visible(); }
	WzRect barScreenRect() const;

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return design(600.f); }
	int32_t idealHeight() override;

private:
	void layOut();
	int pad() const { return design(18.f); }
	int barTop() const;
	int lineTop() const;
	int noticeTop() const;

	MenuText title{MenuFont::RowValue};
	MenuText percent{MenuFont::Title};
	MenuText line{MenuFont::Small};
	std::array<MenuText, 3> steps = {MenuText(MenuFont::Badge), MenuText(MenuFont::Badge), MenuText(MenuFont::Badge)};
	std::shared_ptr<MenuParagraph> notice;
	nonstd::optional<MenuTone> noticeTone;
	std::shared_ptr<MenuButton> pauseButton;
	std::shared_ptr<MenuButton> cancelButton;
	WzDownloadState state = WzDownloadState::None;
	float fraction = 0.f;
	int currentStep = 0;
	int laidOutNoticeH = -1;
};

std::shared_ptr<CampaignVideosProgressCard> CampaignVideosProgressCard::make()
{
	auto card = std::make_shared<CampaignVideosProgressCard>();
	card->steps[0].setText(_("Download"));
	card->steps[1].setText(_("Check"));
	card->steps[2].setText(_("Install"));
	card->notice = MenuParagraph::make(WzString(), MenuFont::Small, false);
	card->notice->setTransparentToMouse(true);
	card->attach(card->notice);
	card->pauseButton = MenuButton::make(_("Pause"), MenuButtonKind::Secondary, MenuIcon::Pause);
	card->attach(card->pauseButton);
	card->cancelButton = MenuButton::make(_("Cancel download"), MenuButtonKind::Ghost);
	card->attach(card->cancelButton);
	return card;
}

void CampaignVideosProgressCard::update(const WzDownloadStatus &status, nonstd::optional<CampaignVideoQuality> quality)
{
	state = status.state;
	title.setText(quality.has_value() ? fromUtf8(qualityTitle(quality.value())) : WzString(_("Campaign videos")));
	const unsigned pct = (state == WzDownloadState::Verifying) ? 100 : percentOf(status);
	percent.setText(fromUtf8(astringf("%u%%", pct)));
	fraction = static_cast<float>(pct) / 100.f;
	currentStep = (state == WzDownloadState::Verifying) ? 1 : 0;

	const std::string done = formatDownloadSize(status.bytesDone);
	const std::string total = formatDownloadSize(status.bytesTotal);
	std::string text;
	std::string noticeText;
	noticeTone = MenuTone::Gold;
	switch (state)
	{
		case WzDownloadState::Downloading:
		{
			text = astringf(_("%s of %s"), done.c_str(), total.c_str());
			if (status.bytesPerSecond > 0)
			{
				text += " \xC2\xB7 " + astringf(_("%s/s"), formatDownloadSize(status.bytesPerSecond).c_str());
				const std::string left = timeLeftText(status.bytesTotal - std::min(status.bytesTotal, status.bytesDone), status.bytesPerSecond);
				if (!left.empty())
				{
					text += " \xC2\xB7 " + left;
				}
			}
			break;
		}
		case WzDownloadState::WaitingForNetwork:
			if (status.heldOnMeteredNetwork)
			{
				text = astringf(_("Waiting at %s of %s"), done.c_str(), total.c_str());
				noticeText = _("You're on a metered connection, so the download waits. It continues by itself on an unmetered network, or you can download anyway.");
				noticeTone = nonstd::nullopt;
			}
			else
			{
				text = astringf(_("%s of %s \xC2\xB7 waiting for a network connection"), done.c_str(), total.c_str());
			}
			break;
		case WzDownloadState::Retrying:
		{
			text = astringf(_("%s of %s \xC2\xB7 waiting to retry"), done.c_str(), total.c_str());
			const auto wait = std::chrono::duration_cast<std::chrono::seconds>(status.retryAt - std::chrono::steady_clock::now()).count();
			const unsigned seconds = static_cast<unsigned>(std::max<int64_t>(wait, 0) + 1);
			noticeText = astringf(_("The connection was lost at %s. Retrying in %u s (attempt %u of %u). What was already downloaded is kept."), done.c_str(), seconds, status.retryAttempt, WzDownloadManager::maxRetries);
			break;
		}
		case WzDownloadState::Paused:
			text = astringf(_("Paused at %s of %s"), done.c_str(), total.c_str());
			break;
		case WzDownloadState::Verifying:
			text = _("Checking the download\xE2\x80\xA6");
			break;
		case WzDownloadState::Failed:
			text = astringf(_("Stopped at %s of %s"), done.c_str(), total.c_str());
			noticeTone = MenuTone::Bad;
			switch (status.failure)
			{
				case WzDownloadFailure::Network:
				case WzDownloadFailure::None:
					noticeText = _("The connection was lost too many times. What was already downloaded is kept, so retry once you're back online.");
					break;
				case WzDownloadFailure::Server:
					noticeText = _("The download server didn't answer as expected. Try again later.");
					break;
				case WzDownloadFailure::Verification:
					noticeText = _("The downloaded file was damaged, even after downloading it again. Try again later.");
					break;
				case WzDownloadFailure::Storage:
					noticeText = _("The videos couldn't be saved. Make sure there's enough free space, and try again.");
					break;
				case WzDownloadFailure::Backend:
					noticeText = _("The download couldn't start. Try again later.");
					break;
			}
			break;
		case WzDownloadState::None:
		case WzDownloadState::Installed:
			break;
	}
	line.setText(fromUtf8(text));

	const auto installedQuality = campaignVideosInstalledQuality();
	if (noticeText.empty() && installedQuality.has_value() && quality.has_value() && installedQuality.value() != quality.value())
	{
		noticeText = astringf(_("%s stays installed until this download is ready."), qualityTitle(installedQuality.value()).c_str());
		noticeTone = nonstd::nullopt;
	}
	else if (noticeText.empty() && campaignVideosSource() == CampaignVideosSource::Older)
	{
		noticeText = _("The older version stays installed until this download is ready.");
		noticeTone = nonstd::nullopt;
	}
	const WzString newNotice = fromUtf8(noticeText);
	notice->show(!noticeText.empty());
	notice->setText(newNotice);

	pauseButton->show(state == WzDownloadState::Downloading || state == WzDownloadState::Retrying || state == WzDownloadState::WaitingForNetwork);
	cancelButton->setDisabled(state == WzDownloadState::Verifying);
	if (laidOutNoticeH != (notice->visible() ? notice->idealHeight() : 0))
	{
		layOut();
	}
}

int CampaignVideosProgressCard::barTop() const
{
	MenuSkin &skin = currentMenuSkin();
	return pad() + std::max(title.getText().isEmpty() ? 0 : const_cast<MenuText &>(title).lineSize(skin), const_cast<MenuText &>(percent).lineSize(skin)) + design(10.f);
}

int CampaignVideosProgressCard::lineTop() const
{
	return barTop() + design(10.f) + design(12.f);
}

int CampaignVideosProgressCard::noticeTop() const
{
	MenuSkin &skin = currentMenuSkin();
	const int stepH = MenuBadge::sizeFor(const_cast<MenuText &>(steps.front()), skin).height();
	return lineTop() + std::max(const_cast<MenuText &>(line).lineSize(skin), stepH) + design(12.f);
}

void CampaignVideosProgressCard::layOut()
{
	const int w = std::max(0, width() - 2 * pad());
	int y = noticeTop();
	laidOutNoticeH = 0;
	if (notice->visible())
	{
		const int inner = design(12.f) + design(16.f) + design(10.f);
		notice->setGeometry(pad() + inner, y + design(10.f), std::max(0, w - inner - design(12.f)), notice->height());
		laidOutNoticeH = notice->idealHeight();
		notice->setGeometry(pad() + inner, y + design(10.f), std::max(0, w - inner - design(12.f)), laidOutNoticeH);
		y += laidOutNoticeH + 2 * design(10.f) + design(12.f);
	}
	const int buttonH = pauseButton->idealHeight();
	int x = pad();
	if (pauseButton->visible())
	{
		pauseButton->setGeometry(x, y, pauseButton->idealWidth(), buttonH);
		x += pauseButton->width() + currentMenuSkin().metrics().gap;
	}
	cancelButton->setGeometry(x, y, cancelButton->idealWidth(), buttonH);
}

int32_t CampaignVideosProgressCard::idealHeight()
{
	layOut();
	return cancelButton->y() + cancelButton->height() + pad();
}

WzRect CampaignVideosProgressCard::barScreenRect() const
{
	const WzRect self = screenGeometry();
	return WzRect(self.x() + pad(), self.y() + barTop(), std::max(0, self.width() - 2 * pad()), design(10.f));
}

void CampaignVideosProgressCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	drawToneCard(skin, rect, nonstd::nullopt);

	const PIELIGHT accent = (state == WzDownloadState::Paused) ? c.text2
		: (state == WzDownloadState::Retrying || state == WzDownloadState::WaitingForNetwork) ? c.gold
		: (state == WzDownloadState::Failed) ? c.bad : c.accent;
	const int x = rect.x() + pad();
	const int w = std::max(0, rect.width() - 2 * pad());
	const int headH = barTop() - pad() - design(10.f);
	const int pctW = percent.naturalWidth(skin);
	percent.drawRight(skin, WzRect(rect.right() - pad() - pctW, rect.y() + pad(), pctW, headH), accent);
	title.drawLeft(skin, WzRect(x, rect.y() + pad(), std::max(0, w - pctW - design(12.f)), headH), c.text);

	// The bar
	const int barH = design(10.f);
	const WzRect bar(x, rect.y() + barTop(), w, barH);
	fillRoundedBox(bar, c.well);
	const int filled = static_cast<int>(std::lround(fraction * static_cast<float>(w)));
	if (filled > 0)
	{
		fillRoundedBox(WzRect(x, bar.y(), std::max(filled, barH), barH), accent);
	}

	// What it's doing, and the steps at the right
	const int y = rect.y() + lineTop();
	int stepsX = rect.right() - pad();
	int stepH = 0;
	for (size_t i = steps.size(); i-- > 0; )
	{
		const WzSize size = MenuBadge::sizeFor(steps[i], skin);
		stepH = size.height();
		stepsX -= size.width();
		const MenuTone tone = (static_cast<int>(i) < currentStep) ? MenuTone::Good : (static_cast<int>(i) == currentStep) ? MenuTone::Accent : MenuTone::Muted;
		MenuBadge::draw(steps[i], tone, WzRect(stepsX, y, size.width(), size.height()), skin);
		stepsX -= design(6.f);
	}
	line.drawLeft(skin, WzRect(x, y, std::max(0, stepsX - design(6.f) - x), std::max(line.lineSize(skin), stepH)), c.text2);

	if (notice->visible())
	{
		const WzRect box(x, rect.y() + noticeTop(), w, notice->height() + 2 * design(10.f));
		drawToneCard(skin, box, noticeTone);
		const int iconSize = design(16.f);
		const PIELIGHT iconColour = noticeTone.has_value() ? skin.toneColor(noticeTone.value()) : c.label;
		skin.drawIcon(noticeTone.has_value() ? MenuIcon::Warning : MenuIcon::Info, WzRect(x + design(12.f), box.y() + design(10.f), iconSize, iconSize), iconColour);
	}
}

// MARK: - The installed videos

/// The installed videos: a check, which ones, and Switch and Remove (for the videos the game downloaded)
class CampaignVideosInstalledCard : public WIDGET
{
public:
	static std::shared_ptr<CampaignVideosInstalledCard> make(bool ingame);
	void update();
	const std::shared_ptr<MenuButton> &getSwitchButton() const { return switchButton; }
	const std::shared_ptr<MenuButton> &getRemoveButton() const { return removeButton; }
	nonstd::optional<CampaignVideoQuality> otherQuality() const { return other; }

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return design(600.f); }
	int32_t idealHeight() override;

private:
	void layOut();
	int circle() const { return design(44.f); }

	MenuText title{MenuFont::RowValue};
	MenuText subtitle{MenuFont::Small};
	std::shared_ptr<MenuButton> switchButton;
	std::shared_ptr<MenuButton> removeButton;
	nonstd::optional<CampaignVideoQuality> other;
	bool ingame = false;
};

std::shared_ptr<CampaignVideosInstalledCard> CampaignVideosInstalledCard::make(bool ingame)
{
	auto card = std::make_shared<CampaignVideosInstalledCard>();
	card->ingame = ingame;
	card->switchButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Swap);
	card->attach(card->switchButton);
	card->removeButton = MenuButton::make(_("Remove videos"), MenuButtonKind::Danger, MenuIcon::Trash);
	card->attach(card->removeButton);
	card->update();
	return card;
}

void CampaignVideosInstalledCard::update()
{
	const CampaignVideosSource source = campaignVideosSource();
	const auto quality = campaignVideosInstalledQuality();
	other = nonstd::nullopt;
	if (source == CampaignVideosSource::Downloaded)
	{
		title.setText(fromUtf8(quality.has_value() ? astringf(_("%s is installed"), qualityTitle(quality.value()).c_str()) : std::string(_("The videos are installed"))));
		const auto package = quality.has_value() ? campaignVideoPackage(quality.value()) : nonstd::nullopt;
		subtitle.setText(fromUtf8(package.has_value() ? formatDownloadSize(package->size) : std::string(_("In your configuration folder"))));
		for (const auto &candidate : campaignVideoPackages())
		{
			if (!quality.has_value() || candidate.quality != quality.value())
			{
				other = candidate.quality;
				switchButton->setLabel(fromUtf8(astringf(_("Switch to %s \xC2\xB7 %s"), campaignVideoQualityName(candidate.quality), formatDownloadSize(candidate.size).c_str())));
				break;
			}
		}
	}
	else
	{
		title.setText(_("The videos are installed"));
		subtitle.setText(_("They came with the game, or were added by hand."));
	}
	switchButton->show(other.has_value() && campaignVideoDownloadsAvailable());
	// (removing them waits for the title screens, where no game is using them)
	removeButton->show(source == CampaignVideosSource::Downloaded && !ingame);
	layOut();
}

void CampaignVideosInstalledCard::layOut()
{
	const int h = removeButton->idealHeight();
	const int y = std::max(0, (height() - h) / 2);
	int right = width() - design(18.f);
	if (removeButton->visible())
	{
		const int w = removeButton->idealWidth();
		removeButton->setGeometry(right - w, y, w, h);
		right -= w + currentMenuSkin().metrics().gap;
	}
	if (switchButton->visible())
	{
		const int w = switchButton->idealWidth();
		switchButton->setGeometry(right - w, y, w, h);
	}
}

int32_t CampaignVideosInstalledCard::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int textH = title.lineSize(skin) + design(3.f) + subtitle.lineSize(skin);
	return 2 * design(16.f) + std::max({textH, circle(), removeButton->idealHeight()});
}

void CampaignVideosInstalledCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	drawToneCard(skin, rect, MenuTone::Good);
	const int side = circle();
	const WzRect circleRect(rect.x() + design(18.f), rect.y() + (rect.height() - side) / 2, side, side);
	fillRoundedBox(circleRect, menuWithAlpha(c.good, 40));
	const int glyph = design(22.f);
	skin.drawIcon(MenuIcon::Check, WzRect(circleRect.x() + (side - glyph) / 2, circleRect.y() + (side - glyph) / 2, glyph, glyph), c.good);

	const int textX = circleRect.right() + design(16.f);
	int right = rect.right() - design(18.f);
	for (const auto &button : {switchButton, removeButton})
	{
		if (button->visible())
		{
			right = std::min(right, rect.x() + button->x() - design(12.f));
		}
	}
	const int titleH = title.lineSize(skin);
	const int subH = subtitle.lineSize(skin);
	const int top = rect.y() + (rect.height() - (titleH + design(3.f) + subH)) / 2;
	title.drawLeft(skin, WzRect(textX, top, std::max(0, right - textX), titleH), c.text);
	subtitle.drawLeft(skin, WzRect(textX, top + titleH + design(3.f), std::max(0, right - textX), subH), c.text2);
}

// MARK: - The form

class CampaignVideosForm : public WIDGET
{
public:
	enum class View : uint8_t
	{
		Choose,    ///< not installed, or an older version: a quality to download
		Active,    ///< downloading (or paused, checking, failed)
		Installed, ///< installed (by the game, or some other way)
	};

	static std::shared_ptr<CampaignVideosForm> make(bool ingame);
	~CampaignVideosForm() override;

	/// On the title screens: the status in the frame's header, and the key hints and main button in its action bar
	void attachToFrame(const std::shared_ptr<MenuScreenFrame> &frame);

	std::vector<PlayPart> describe() const;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }
	int32_t idealWidth() override { return design(820.f); }
	int32_t idealHeight() override { return design(620.f); }

private:
	void initialize();
	View currentView() const;
	void applyView(View newView);
	void updateStatus();
	void updatePrimary();
	void buildKeyHints();
	void layOut();
	/// Lays out from `top`: where it ends
	int layOutBody(int left, int top, int w);
	void choose(CampaignVideoQuality quality);
	void startDownload(CampaignVideoQuality quality);
	void primaryAction();
	void confirmCancel();
	void confirmRemove();
	std::shared_ptr<CampaignVideosForm> self() { return std::static_pointer_cast<CampaignVideosForm>(shared_from_this()); }

	bool ingame = false;
	View view = View::Choose;
	bool viewApplied = false;
	/// In the Active view: the download runs, or waits to run again, without the player
	bool goesOn = false;
	bool changed = true;   ///< the download or the installed videos changed
	size_t observerHandle = 0;
	CampaignVideoQuality chosen = CampaignVideoQuality::Enhanced;
	bool unmeteredOnly = false;

	std::shared_ptr<CampaignVideosHero> hero;
	MenuText sectionLabel{MenuFont::Eyebrow};
	WzRect sectionRect;
	std::shared_ptr<MenuBadge> badge;
	WzString lastBadgeLabel;
	std::vector<std::shared_ptr<CampaignVideosQualityCard>> qualityCards;
	std::shared_ptr<CampaignVideosProgressCard> progressCard;
	std::shared_ptr<CampaignVideosInstalledCard> installedCard;
	std::shared_ptr<MenuParagraph> info;
	MenuText wifiLabel{MenuFont::BodyBold};
	std::shared_ptr<MenuToggle> wifiToggle;
	WzRect wifiRect;
	std::shared_ptr<MenuButton> primaryButton;
	std::shared_ptr<MenuKeyHints> keyHints;
	std::weak_ptr<MenuScreenFrame> frame;
	uint32_t skinGeneration = UINT32_MAX;
};

std::shared_ptr<CampaignVideosForm> CampaignVideosForm::make(bool ingame)
{
	auto form = std::make_shared<CampaignVideosForm>();
	form->ingame = ingame;
	form->initialize();
	return form;
}

CampaignVideosForm::~CampaignVideosForm()
{
	removeCampaignVideosObserver(observerHandle);
}

void CampaignVideosForm::initialize()
{
	std::weak_ptr<CampaignVideosForm> weakSelf = self();
	observerHandle = addCampaignVideosObserver([weakSelf]() {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->changed = true;
		}
	});

	hero = CampaignVideosHero::make();
	attach(hero);
	badge = MenuBadge::make(WzString(), MenuTone::Muted);
	if (ingame)
	{
		attach(badge);
	}

	const auto downloading = campaignVideosDownloadQuality();
	// Enhanced, unless the network is metered (as far as the backend knows)
	const bool metered = WzDownloadManager::instance().networkCost() == WzNetworkCost::Metered;
	const CampaignVideoQuality suggested = (metered) ? CampaignVideoQuality::Compact : CampaignVideoQuality::Enhanced;
	chosen = downloading.value_or(suggested);
	for (CampaignVideoQuality quality : {CampaignVideoQuality::Compact, CampaignVideoQuality::Enhanced})
	{
		auto package = campaignVideoPackage(quality);
		if (!package.has_value())
		{
			continue;
		}
		const QualityBadge cardBadge = (quality != suggested) ? QualityBadge::None : (metered) ? QualityBadge::Metered : QualityBadge::Recommended;
		auto card = CampaignVideosQualityCard::make(package.value(), cardBadge);
		card->setOnClick([weakSelf, quality](MenuControl &) {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->choose(quality);
			}
		});
		card->setOnKey([weakSelf, quality](MenuKey key) -> bool {
			auto strongSelf = weakSelf.lock();
			if (!strongSelf)
			{
				return false;
			}
			if (key == MenuKey::Activate)
			{
				strongSelf->choose(quality);
				strongSelf->startDownload(quality);
				return true;
			}
			if (key != MenuKey::Left && key != MenuKey::Right)
			{
				return false;
			}
			// To the card beside it
			const auto &cards = strongSelf->qualityCards;
			for (size_t i = 0; i < cards.size(); ++i)
			{
				if (cards[i]->getQuality() != quality)
				{
					continue;
				}
				const size_t next = (key == MenuKey::Left) ? i - 1 : i + 1;
				if (i == 0 && key == MenuKey::Left)
				{
					return false;
				}
				if (next >= cards.size())
				{
					return false;
				}
				strongSelf->choose(cards[next]->getQuality());
				if (auto screenFrame = strongSelf->frame.lock())
				{
					screenFrame->setFocusedControl(cards[next]);
				}
				return true;
			}
			return false;
		});
		attach(card);
		qualityCards.push_back(card);
	}
	choose(chosen);

	progressCard = CampaignVideosProgressCard::make();
	progressCard->getPauseButton()->setOnClick([](MenuControl &) {
		pauseCampaignVideosDownload();
	});
	progressCard->getCancelButton()->setOnClick([weakSelf](MenuControl &) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->confirmCancel();
		}
	});
	attach(progressCard);

	installedCard = CampaignVideosInstalledCard::make(ingame);
	installedCard->getSwitchButton()->setOnClick([weakSelf](MenuControl &) {
		auto strongSelf = weakSelf.lock();
		if (strongSelf && strongSelf->installedCard->otherQuality().has_value())
		{
			strongSelf->startDownload(strongSelf->installedCard->otherQuality().value());
		}
	});
	installedCard->getRemoveButton()->setOnClick([weakSelf](MenuControl &) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->confirmRemove();
		}
	});
	attach(installedCard);

	info = MenuParagraph::make(_("You can leave this screen and keep playing. The download continues in the background, and resumes from where it stopped if you quit."), MenuFont::Small, true);
	info->setTransparentToMouse(true);
	attach(info);

	wifiLabel.setText(_("Only over Wi-Fi"));
	wifiToggle = MenuToggle::make(unmeteredOnly);
	wifiToggle->setOnChange([weakSelf](MenuToggle &, bool on) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->unmeteredOnly = on;
		}
	});
	wifiToggle->show(WzDownloadManager::instance().capabilities().networkPolicy);
	attach(wifiToggle);

	primaryButton = MenuButton::make(WzString(), MenuButtonKind::Primary, MenuIcon::Download);
	primaryButton->setOnClick([weakSelf](MenuControl &) {
		if (auto strongSelf = weakSelf.lock())
		{
			strongSelf->primaryAction();
		}
	});
	if (ingame)
	{
		attach(primaryButton);
	}
	applyView(currentView());
}

void CampaignVideosForm::attachToFrame(const std::shared_ptr<MenuScreenFrame> &screenFrame)
{
	frame = screenFrame;
	screenFrame->setHeaderAccessory(badge);
	buildKeyHints();
}

void CampaignVideosForm::buildKeyHints()
{
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	screenFrame->clearActions();
	keyHints.reset();
	if (!MenuLayout::current().compact())
	{
		keyHints = MenuKeyHints::make();
		if (view == View::Choose)
		{
			keyHints->addHint("Esc", _("Back"));
			keyHints->addHint("\xE2\x86\x90\xE2\x86\x92", _("Quality"));
			keyHints->addHint(_("Enter"), _("Download"));
		}
		else if (view == View::Active && goesOn)
		{
			keyHints->addHint("Esc", _("Back (the download continues)"));
		}
		else
		{
			keyHints->addHint("Esc", _("Back"));
		}
		screenFrame->addAction(keyHints, true);
	}
	screenFrame->addAction(primaryButton);
	updatePrimary();
}

CampaignVideosForm::View CampaignVideosForm::currentView() const
{
	if (campaignVideosDownloadStatus().state != WzDownloadState::None)
	{
		return View::Active;
	}
	const CampaignVideosSource source = campaignVideosSource();
	if (source == CampaignVideosSource::None || (source == CampaignVideosSource::Older && campaignVideoDownloadsAvailable()))
	{
		return View::Choose;
	}
	return View::Installed;
}

void CampaignVideosForm::applyView(View newView)
{
	const WzDownloadState state = campaignVideosDownloadStatus().state;
	const bool newGoesOn = newView == View::Active && state != WzDownloadState::Paused && state != WzDownloadState::Failed;
	const bool rebuildHints = !viewApplied || view != newView || goesOn != newGoesOn;
	view = newView;
	goesOn = newGoesOn;
	viewApplied = true;
	for (const auto &card : qualityCards)
	{
		card->show(view == View::Choose);
	}
	progressCard->show(view == View::Active);
	installedCard->show(view == View::Installed);
	installedCard->update();
	const bool available = campaignVideoDownloadsAvailable();
	const bool older = view == View::Choose && campaignVideosSource() == CampaignVideosSource::Older;
	info->show(goesOn || (view == View::Choose && (!available || older)));
	if (view == View::Choose && !available)
	{
		info->setText(_("The videos can't be downloaded in this version of the game."));
	}
	else if (older && campaignVideosDownloadReplacesOthers())
	{
		info->setText(_("An older version of the videos is installed. The remastered videos are in higher quality, and replace it once downloaded."));
	}
	else if (older)
	{
		info->setText(_("An older version of the videos is installed. The remastered videos are in higher quality, and play in its place once downloaded."));
	}
	else
	{
		info->setText(_("You can leave this screen and keep playing. The download continues in the background, and resumes from where it stopped if you quit."));
	}
	switch (view)
	{
		case View::Choose: sectionLabel.setText(WzString(_("Quality")).toUpper()); break;
		case View::Active: sectionLabel.setText(WzString(_("Download")).toUpper()); break;
		case View::Installed: sectionLabel.setText(WzString(_("Installed")).toUpper()); break;
	}
	updateStatus();
	if (rebuildHints && !frame.expired())
	{
		// Not now: the actions are the frame's own children, and the frame may be running through them
		std::weak_ptr<CampaignVideosForm> weakSelf = self();
		widgScheduleTask([weakSelf]() {
			if (auto strongSelf = weakSelf.lock())
			{
				strongSelf->buildKeyHints();
			}
		});
	}
	updatePrimary();
	layOut();
}

void CampaignVideosForm::updateStatus()
{
	const WzDownloadStatus status = campaignVideosDownloadStatus();
	if (view == View::Active)
	{
		progressCard->update(status, campaignVideosDownloadQuality());
	}
	WzString label;
	MenuTone tone = MenuTone::Muted;
	const unsigned pct = percentOf(status);
	switch (view)
	{
		case View::Choose:
			if (campaignVideosSource() == CampaignVideosSource::Older)
			{
				label = _("Older version");
				tone = MenuTone::Gold;
			}
			else
			{
				label = _("Not installed");
			}
			break;
		case View::Installed:
			label = _("Installed");
			tone = MenuTone::Good;
			break;
		case View::Active:
			switch (status.state)
			{
				case WzDownloadState::Downloading:
					label = fromUtf8(astringf(_("Downloading \xC2\xB7 %u%%"), pct));
					tone = MenuTone::Accent;
					break;
				case WzDownloadState::WaitingForNetwork:
					label = fromUtf8(astringf(_("Waiting \xC2\xB7 %u%%"), pct));
					break;
				case WzDownloadState::Retrying:
					label = _("Connection lost");
					tone = MenuTone::Gold;
					break;
				case WzDownloadState::Paused:
					label = fromUtf8(astringf(_("Paused \xC2\xB7 %u%%"), pct));
					break;
				case WzDownloadState::Verifying:
					label = _("Checking");
					tone = MenuTone::Accent;
					break;
				case WzDownloadState::Failed:
					label = _("Download failed");
					tone = MenuTone::Bad;
					break;
				case WzDownloadState::None:
				case WzDownloadState::Installed:
					break;
			}
			break;
	}
	badge->setTone(tone);
	if (label != lastBadgeLabel)
	{
		lastBadgeLabel = label;
		badge->setLabel(label);
		// Keeps its right edge where it was put
		const int right = badge->x() + badge->width();
		const int w = badge->idealWidth();
		badge->setGeometry(std::max(0, right - w), badge->y(), w, badge->idealHeight());
	}
}

void CampaignVideosForm::updatePrimary()
{
	const WzDownloadStatus status = campaignVideosDownloadStatus();
	WzString label;
	MenuIcon icon = MenuIcon::Download;
	switch (view)
	{
		case View::Choose:
		{
			auto package = campaignVideoPackage(chosen);
			if (package.has_value())
			{
				label = fromUtf8(astringf(_("Download %s"), formatDownloadSize(package->size).c_str()));
			}
			break;
		}
		case View::Active:
			switch (status.state)
			{
				case WzDownloadState::Paused:
					label = _("Resume");
					icon = MenuIcon::Play;
					break;
				case WzDownloadState::Retrying:
					label = _("Retry now");
					icon = MenuIcon::Refresh;
					break;
				case WzDownloadState::Failed:
					label = _("Retry");
					icon = MenuIcon::Refresh;
					break;
				case WzDownloadState::WaitingForNetwork:
					if (status.heldOnMeteredNetwork)
					{
						label = _("Download anyway");
					}
					break;
				default:
					break;
			}
			break;
		case View::Installed:
			if (!ingame)
			{
				label = _("Watch intro");
				icon = MenuIcon::Intro;
			}
			break;
	}
	primaryButton->show(!label.isEmpty());
	primaryButton->setDisabled(view == View::Choose && !campaignVideoDownloadsAvailable());
	if (label.isEmpty())
	{
		return;
	}
	primaryButton->setIcon(icon);
	primaryButton->setLabel(label);
	// Keeps its right edge where it was put
	const int right = primaryButton->x() + primaryButton->width();
	const int w = primaryButton->idealWidth();
	primaryButton->setGeometry(std::max(0, right - w), primaryButton->y(), w, primaryButton->idealHeight());
}

void CampaignVideosForm::choose(CampaignVideoQuality quality)
{
	chosen = quality;
	for (const auto &card : qualityCards)
	{
		card->setSelected(card->getQuality() == quality);
	}
	if (primaryButton)
	{
		updatePrimary();
	}
}

void CampaignVideosForm::startDownload(CampaignVideoQuality quality)
{
	if (!startCampaignVideosDownload(quality, unmeteredOnly))
	{
		debug(LOG_WZ, "Campaign videos: the download didn't start");
	}
	changed = true;
}

void CampaignVideosForm::primaryAction()
{
	const WzDownloadStatus status = campaignVideosDownloadStatus();
	switch (view)
	{
		case View::Choose:
			startDownload(chosen);
			break;
		case View::Active:
			switch (status.state)
			{
				case WzDownloadState::Paused:
					resumeCampaignVideosDownload();
					break;
				case WzDownloadState::Retrying:
					pauseCampaignVideosDownload();
					resumeCampaignVideosDownload();
					break;
				case WzDownloadState::Failed:
					retryCampaignVideosDownload();
					break;
				case WzDownloadState::WaitingForNetwork:
					startCampaignVideosDownloadOnMeteredNetwork();
					break;
				default:
					break;
			}
			break;
		case View::Installed:
			if (!ingame)
			{
				widgScheduleTask([]() { frontendPlayIntro(); });
			}
			break;
	}
	changed = true;
}

void CampaignVideosForm::confirmCancel()
{
	MenuConfirmDialog dialog;
	dialog.title = _("Cancel the download?");
	dialog.message = _("What was downloaded so far is deleted.");
	dialog.confirmLabel = _("Cancel download");
	dialog.cancelLabel = _("Keep downloading");
	dialog.destructive = true;
	dialog.onConfirm = []() {
		cancelCampaignVideosDownload();
	};
	menuShowConfirmDialog(dialog, screenPointer.lock());
}

void CampaignVideosForm::confirmRemove()
{
	MenuConfirmDialog dialog;
	dialog.title = _("Remove the campaign videos?");
	dialog.message = _("The campaign plays without its briefings and cutscenes until they're downloaded again.");
	dialog.confirmLabel = _("Remove videos");
	dialog.cancelLabel = _("Keep them");
	dialog.destructive = true;
	dialog.onConfirm = []() {
		if (canChangeCampaignVideosNow())
		{
			removeDownloadedCampaignVideos();
		}
	};
	menuShowConfirmDialog(dialog, screenPointer.lock());
}

int CampaignVideosForm::layOutBody(int left, int top, int w)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	int y = top;
	hero->setGeometry(left, y, w, hero->height());
	hero->setGeometry(left, y, w, hero->idealHeight());
	y += hero->height() + m.sectionGap + m.gap / 2;

	const int labelH = sectionLabel.lineSize(skin);
	int rowH = labelH;
	if (ingame)
	{
		const int badgeW = badge->idealWidth();
		const int badgeH = badge->idealHeight();
		rowH = std::max(rowH, badgeH);
		badge->setGeometry(left + w - badgeW, y + (rowH - badgeH) / 2, badgeW, badgeH);
	}
	sectionRect = WzRect(left, y + (rowH - labelH) / 2, w, labelH);
	y += rowH + m.gap;

	switch (view)
	{
		case View::Choose:
		{
			if (qualityCards.empty())
			{
				break;
			}
			const int gap = design(16.f);
			const int count = static_cast<int>(qualityCards.size());
			const int cardW = std::max(0, (w - gap * (count - 1)) / count);
			int cardH = 0;
			for (const auto &card : qualityCards)
			{
				card->setGeometry(card->x(), card->y(), cardW, card->height());
				cardH = std::max(cardH, card->idealHeight());
			}
			for (int i = 0; i < count; ++i)
			{
				qualityCards[i]->setGeometry(left + i * (cardW + gap), y, cardW, cardH);
			}
			y += cardH;
			break;
		}
		case View::Active:
			progressCard->setGeometry(left, y, w, progressCard->height());
			progressCard->setGeometry(left, y, w, progressCard->idealHeight());
			y += progressCard->height();
			break;
		case View::Installed:
			installedCard->setGeometry(left, y, w, installedCard->idealHeight());
			y += installedCard->height();
			break;
	}
	if (info->visible())
	{
		y += m.gap;
		const int iconInset = design(16.f) + design(10.f);
		info->setGeometry(left + design(4.f) + iconInset, y, std::max(0, w - iconInset - design(8.f)), info->height());
		info->setGeometry(info->x(), y, info->width(), info->idealHeight());
		y += info->height();
	}

	if (wifiToggle->visible())
	{
		y += m.sectionGap;
		wifiRect = WzRect(left, y, w, m.rowHeightOneLine);
		const int toggleW = wifiToggle->idealWidth();
		const int toggleH = wifiToggle->idealHeight();
		wifiToggle->setGeometry(left + w - toggleW, y + (wifiRect.height() - toggleH) / 2, toggleW, toggleH);
		y += wifiRect.height();
	}
	return y;
}

void CampaignVideosForm::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	skinGeneration = skin.generation();
	int left = 0;
	int top = 0;
	int right = width();
	int bottom = height();
	if (ingame)
	{
		// (in the window over the game, inside the panel's padding)
		left += m.panelPadX;
		right -= m.panelPadX;
		top += m.panelPadTop;
		bottom -= m.panelPadBottom;
		if (primaryButton->visible())
		{
			const int w = primaryButton->idealWidth();
			const int h = primaryButton->idealHeight();
			primaryButton->setGeometry(right - w, bottom - h, w, h);
			bottom -= h + m.barGap;
		}
	}
	const int w = std::max(0, right - left);
	hero->setShort(false);
	if (layOutBody(left, top, w) > bottom)
	{
		// Without the hero's paragraph where there's little room
		hero->setShort(true);
		layOutBody(left, top, w);
	}
}

void CampaignVideosForm::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	const View newView = currentView();
	if (changed || newView != view)
	{
		changed = false;
		applyView(newView);
		return;
	}
	if (view == View::Active)
	{
		updateStatus();
		updatePrimary();
		if (progressCard->height() != progressCard->idealHeight())
		{
			layOut();
		}
	}
	if (menuOverlayOpen() || ingame)
	{
		return;
	}
	// Enter with nothing focused does the main action
	auto screenFrame = frame.lock();
	if (screenFrame && !screenFrame->focusedControl() && primaryButton->visible() && !primaryButton->isDisabled() && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)))
	{
		inputLoseFocus();
		primaryAction();
	}
}

void CampaignVideosForm::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	if (ingame && !hudWindowSkinned())
	{
		// (in the Classic HUD's window, as the in-game Options' page)
		skin.drawPanel(rect, true);
	}
	const int x0 = rect.x();
	const int y0 = rect.y();
	sectionLabel.drawLeft(skin, WzRect(x0 + sectionRect.x(), y0 + sectionRect.y(), sectionRect.width(), sectionRect.height()), c.label);

	if (info->visible())
	{
		const int iconSize = design(16.f);
		skin.drawIcon(MenuIcon::Info, WzRect(x0 + info->x() - design(10.f) - iconSize, y0 + info->y() + design(1.f), iconSize, iconSize), c.label);
	}

	if (wifiToggle->visible())
	{
		const int labelW = design(180.f);
		skin.drawDivider(x0 + wifiRect.x(), x0 + wifiRect.right(), y0 + wifiRect.y());
		wifiLabel.drawLeft(skin, WzRect(x0 + wifiRect.x(), y0 + wifiRect.y(), labelW, wifiRect.height()), c.textRegular);
	}
}

std::vector<PlayPart> CampaignVideosForm::describe() const
{
	std::vector<PlayPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	const WzRect self = screenGeometry();
	auto offset = [&self](const WzRect &rect) {
		return WzRect(self.x() + rect.x(), self.y() + rect.y(), rect.width(), rect.height());
	};
	if (auto screenFrame = frame.lock())
	{
		parts.push_back(PlayPart{"panel", screenFrame->panelRect(), true, false, 0, ""});
		parts.push_back(PlayPart{"content", screenFrame->contentRect(), true, false, 0, ""});
	}
	parts.push_back(PlayPart{"form", self, true, false, 0, ""});
	parts.push_back(PlayPart{"hero", hero->screenGeometry(), playShownOnScreen(hero), false, 0, ""});
	parts.push_back(PlayPart{"section", offset(sectionRect), true, false, 0, const_cast<MenuText &>(sectionLabel).getText().toUtf8()});
	parts.push_back(PlayPart{"badge", badge->screenGeometry(), playShownOnScreen(badge), false, 0, lastBadgeLabel.toUtf8()});
	for (const auto &card : qualityCards)
	{
		const std::string name = (card->getQuality() == CampaignVideoQuality::Compact) ? "compact" : "enhanced";
		parts.push_back(PlayPart{"quality:" + name, card->screenGeometry(), playShownOnScreen(card), card->isSelected(), m.minTouchHeight, card->getName().toUtf8()});
	}
	parts.push_back(PlayPart{"progress", progressCard->screenGeometry(), playShownOnScreen(progressCard), false, 0, ""});
	parts.push_back(PlayPart{"progress:bar", progressCard->barScreenRect(), playShownOnScreen(progressCard), false, 0, ""});
	parts.push_back(PlayPart{"button:pause", progressCard->getPauseButton()->screenGeometry(), playShownOnScreen(progressCard->getPauseButton()), false, m.minTouchHeight, ""});
	parts.push_back(PlayPart{"button:cancel", progressCard->getCancelButton()->screenGeometry(), playShownOnScreen(progressCard->getCancelButton()), false, m.minTouchHeight, ""});
	parts.push_back(PlayPart{"installed", installedCard->screenGeometry(), playShownOnScreen(installedCard), false, 0, ""});
	parts.push_back(PlayPart{"button:switch", installedCard->getSwitchButton()->screenGeometry(), playShownOnScreen(installedCard->getSwitchButton()), false, m.minTouchHeight, ""});
	parts.push_back(PlayPart{"button:remove", installedCard->getRemoveButton()->screenGeometry(), playShownOnScreen(installedCard->getRemoveButton()), false, m.minTouchHeight, ""});
	parts.push_back(PlayPart{"info", info->screenGeometry(), playShownOnScreen(info), false, 0, ""});
	if (wifiToggle->visible())
	{
		parts.push_back(PlayPart{"row:wifi", offset(wifiRect), true, false, 0, ""});
	}
	if (keyHints)
	{
		parts.push_back(PlayPart{"hints", keyHints->screenGeometry(), playShownOnScreen(keyHints), false, 0, ""});
	}
	parts.push_back(PlayPart{"button:primary", primaryButton->screenGeometry(), playShownOnScreen(primaryButton), false, m.minTouchHeight, ""});
	return parts;
}

// MARK: -

std::shared_ptr<WIDGET> makeCampaignVideosForm(bool ingame)
{
	return CampaignVideosForm::make(ingame);
}

std::vector<PlayPart> campaignVideosDescribe(const std::shared_ptr<WIDGET> &form)
{
	auto campaignVideos = std::dynamic_pointer_cast<CampaignVideosForm>(form);
	return campaignVideos ? campaignVideos->describe() : std::vector<PlayPart>();
}

std::shared_ptr<MenuScreenFrame> WzCampaignVideosTitleUI::makeFrame()
{
	auto screenFrame = MenuScreenFrame::make(_("Campaign videos"), MenuPanelWidth::Wide);
	screenFrame->setActionBarDivider(false);
	if (!breadcrumb.empty())
	{
		screenFrame->setBreadcrumb(breadcrumb);
	}
	screenFrame->setPreferredPanelWidth(880);
	std::weak_ptr<WzCampaignVideosTitleUI> weakSelf = std::static_pointer_cast<WzCampaignVideosTitleUI>(shared_from_this());
	screenFrame->setOnBack([weakSelf]() {
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->goBack();
			}
		});
	});
	auto form = CampaignVideosForm::make(false);
	screenFrame->setContent(form);
	form->attachToFrame(screenFrame);
	return screenFrame;
}

void showCampaignVideosScreen(const std::shared_ptr<W_SCREEN> &currentScreen)
{
	switch (GetGameMode())
	{
		case GS_NORMAL:
			showInGameOptionsScreen(currentScreen, makeCampaignVideosForm(true), _("Campaign videos"), []() {});
			break;
		case GS_TITLE_SCREEN:
			changeTitleUI(std::make_shared<WzCampaignVideosTitleUI>(wzTitleUICurrent, std::vector<WzString>{_("Options"), _("Interface")}));
			break;
		default:
			break;
	}
}

// MARK: - The Options card

/// The videos in Options (Interface, at the top of Video Playback): their state, a button for what's next, and the
/// download's progress
class CampaignVideosOptionsCard : public WIDGET
{
public:
	static std::shared_ptr<CampaignVideosOptionsCard> make();

	int32_t idealWidth() override;
	int32_t idealHeight() override;

protected:
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }

private:
	void refresh();
	void layOut();
	int pad() const { return design(14.f); }
	int iconBox() const { return design(44.f); }
	int barSpace() const { return design(10.f) + design(6.f); }
	int contentHeight();

	MenuText name{MenuFont::RowValue};
	MenuText status{MenuFont::Small};
	std::shared_ptr<MenuButton> pauseButton;
	std::shared_ptr<MenuButton> actionButton;
	nonstd::optional<float> barFraction;
	bool installed = false;
	bool paused = false;
};

std::shared_ptr<CampaignVideosOptionsCard> CampaignVideosOptionsCard::make()
{
	auto card = std::make_shared<CampaignVideosOptionsCard>();
	card->name.setText(_("Campaign videos"));
	std::weak_ptr<CampaignVideosOptionsCard> weakCard = card;
	card->pauseButton = MenuButton::make(WzString(), MenuButtonKind::Secondary, MenuIcon::Pause);
	card->pauseButton->setTip(_("Pause"));
	card->pauseButton->setOnClick([](MenuControl &) {
		pauseCampaignVideosDownload();
	});
	card->attach(card->pauseButton);
	card->actionButton = MenuButton::make(WzString());
	card->actionButton->setOnClick([weakCard](MenuControl &) {
		auto strongCard = weakCard.lock();
		if (!strongCard)
		{
			return;
		}
		if (strongCard->paused)
		{
			resumeCampaignVideosDownload();
			return;
		}
		auto screen = strongCard->screenPointer.lock();
		widgScheduleTask([screen]() {
			showCampaignVideosScreen(screen);
		});
	});
	card->attach(card->actionButton);
	card->refresh();
	return card;
}

void CampaignVideosOptionsCard::refresh()
{
	const WzDownloadStatus download = campaignVideosDownloadStatus();
	const CampaignVideosSource source = campaignVideosSource();
	const bool available = campaignVideoDownloadsAvailable();
	const std::string done = formatDownloadSize(download.bytesDone);
	const std::string total = formatDownloadSize(download.bytesTotal);
	std::string text;
	WzString action;
	MenuButtonKind kind = MenuButtonKind::Secondary;
	installed = false;
	paused = false;
	barFraction = nonstd::nullopt;
	switch (download.state)
	{
		case WzDownloadState::Downloading:
		{
			const auto quality = campaignVideosDownloadQuality();
			text = quality.has_value() ? astringf(_("Downloading %s"), qualityTitle(quality.value()).c_str()) : std::string(_("Downloading"));
			text += " \xC2\xB7 " + astringf(_("%s of %s"), done.c_str(), total.c_str());
			const std::string left = timeLeftText(download.bytesTotal - std::min(download.bytesTotal, download.bytesDone), download.bytesPerSecond);
			if (!left.empty())
			{
				text += " \xC2\xB7 " + left;
			}
			action = _("Details");
			break;
		}
		case WzDownloadState::WaitingForNetwork:
			text = (download.heldOnMeteredNetwork) ? _("Waiting for an unmetered network") : _("Waiting for a network connection");
			action = _("Details");
			break;
		case WzDownloadState::Retrying:
			text = astringf(_("Connection lost at %s \xC2\xB7 retrying"), done.c_str());
			action = _("Details");
			break;
		case WzDownloadState::Paused:
			text = astringf(_("Paused at %s of %s"), done.c_str(), total.c_str());
			action = _("Resume");
			paused = true;
			break;
		case WzDownloadState::Verifying:
			text = _("Checking the download\xE2\x80\xA6");
			action = _("Details");
			break;
		case WzDownloadState::Failed:
			text = _("The download failed");
			action = _("Details");
			break;
		case WzDownloadState::None:
		case WzDownloadState::Installed:
			if (source == CampaignVideosSource::Downloaded)
			{
				installed = true;
				const auto quality = campaignVideosInstalledQuality();
				const auto package = quality.has_value() ? campaignVideoPackage(quality.value()) : nonstd::nullopt;
				text = _("Installed");
				if (quality.has_value())
				{
					text += " \xC2\xB7 " + qualityTitle(quality.value());
				}
				if (package.has_value())
				{
					text += " \xC2\xB7 " + formatDownloadSize(package->size);
				}
				action = _("Manage");
			}
			else if (source == CampaignVideosSource::Older && available)
			{
				text = _("An older version is installed");
				action = _("Upgrade");
				kind = MenuButtonKind::Primary;
			}
			else if (source == CampaignVideosSource::Other || source == CampaignVideosSource::Older)
			{
				installed = true;
#if defined(__EMSCRIPTEN__)
				text = _("Streamed while you play");
				installed = false;
#else
				text = _("Installed with the game");
#endif
			}
			else if (available)
			{
				const std::string sizes = campaignVideoSizesText();
				text = _("Not installed");
				if (!sizes.empty())
				{
					text += " \xC2\xB7 " + sizes;
				}
				action = _("Get videos");
				kind = MenuButtonKind::Primary;
			}
			else
			{
				text = _("Not installed");
			}
			break;
	}
	switch (download.state)
	{
		case WzDownloadState::Downloading:
		case WzDownloadState::WaitingForNetwork:
		case WzDownloadState::Retrying:
		case WzDownloadState::Paused:
		case WzDownloadState::Verifying:
			barFraction = static_cast<float>((download.state == WzDownloadState::Verifying) ? 100 : percentOf(download)) / 100.f;
			break;
		default:
			break;
	}
	status.setText(fromUtf8(text));
	const bool layoutChanged = actionButton->visible() != !action.isEmpty() || pauseButton->visible() != (download.state == WzDownloadState::Downloading) || actionButton->getKind() != kind;
	actionButton->show(!action.isEmpty());
	actionButton->setKind(kind);
	if (!action.isEmpty())
	{
		const int before = actionButton->idealWidth();
		actionButton->setLabel(action);
		if (before != actionButton->idealWidth())
		{
			layOut();
		}
	}
	pauseButton->show(download.state == WzDownloadState::Downloading);
	if (layoutChanged)
	{
		layOut();
	}
}

int CampaignVideosOptionsCard::contentHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int textH = name.lineSize(skin) + design(2.f) + status.lineSize(skin);
	return std::max({iconBox(), textH, actionButton->idealHeight()});
}

int32_t CampaignVideosOptionsCard::idealWidth()
{
	return design(560.f);
}

int32_t CampaignVideosOptionsCard::idealHeight()
{
	// (the room for the progress bar is kept in every state: the options list doesn't resize its cards)
	return 2 * pad() + contentHeight() + barSpace();
}

void CampaignVideosOptionsCard::layOut()
{
	const int contentTop = (barFraction.has_value()) ? pad() : (height() - contentHeight()) / 2;
	const int h = actionButton->idealHeight();
	const int y = contentTop + (contentHeight() - h) / 2;
	int right = width() - design(16.f);
	if (actionButton->visible())
	{
		const int w = actionButton->idealWidth();
		actionButton->setGeometry(right - w, y, w, h);
		right -= w + currentMenuSkin().metrics().gap;
	}
	if (pauseButton->visible())
	{
		pauseButton->setGeometry(right - h, y, h, h);
	}
}

void CampaignVideosOptionsCard::run(W_CONTEXT *)
{
	const bool hadBar = barFraction.has_value();
	refresh();
	if (hadBar != barFraction.has_value())
	{
		layOut();
	}
}

void CampaignVideosOptionsCard::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect rect = widgetRect(*this, xOffset, yOffset);
	drawToneCard(skin, rect, barFraction.has_value() ? nonstd::optional<MenuTone>(MenuTone::Accent) : nonstd::nullopt);
	const int contentTop = rect.y() + ((barFraction.has_value()) ? pad() : (rect.height() - contentHeight()) / 2);
	const int side = iconBox();
	const WzRect iconRect(rect.x() + design(16.f), contentTop + (contentHeight() - side) / 2, side, side);
	skin.drawCard(iconRect, c.well, c.panelBorder);
	const int glyph = design(22.f);
	skin.drawIcon(MenuIcon::Intro, WzRect(iconRect.x() + (side - glyph) / 2, iconRect.y() + (side - glyph) / 2, glyph, glyph), c.accentText);

	const int textX = iconRect.right() + design(14.f);
	int right = rect.right() - design(16.f);
	for (const auto &button : {pauseButton, actionButton})
	{
		if (button->visible())
		{
			right = std::min(right, rect.x() + button->x() - design(12.f));
		}
	}
	const int nameH = name.lineSize(skin);
	const int statusH = status.lineSize(skin);
	const int top = contentTop + (contentHeight() - (nameH + design(2.f) + statusH)) / 2;
	name.drawLeft(skin, WzRect(textX, top, std::max(0, right - textX), nameH), c.text);
	status.drawLeft(skin, WzRect(textX, top + nameH + design(2.f), std::max(0, right - textX), statusH), installed ? c.good : c.text2);

	if (barFraction.has_value())
	{
		const int barH = design(6.f);
		const WzRect bar(textX, contentTop + contentHeight() + design(10.f), std::max(0, rect.right() - design(16.f) - textX), barH);
		fillRoundedBox(bar, c.well);
		const int filled = static_cast<int>(std::lround(barFraction.value() * static_cast<float>(bar.width())));
		if (filled > 0)
		{
			fillRoundedBox(WzRect(bar.x(), bar.y(), std::max(filled, barH), barH), paused ? c.text2 : c.accent);
		}
	}
}

std::shared_ptr<WIDGET> makeCampaignVideosOptionsCard()
{
	return CampaignVideosOptionsCard::make();
}

// MARK: - The Campaign screen's strip

/// On the Campaign screen, for the Original Campaign: that the videos are missing (or downloading), and a button to
/// the Campaign videos screen
class CampaignVideosStrip : public WIDGET
{
public:
	static std::shared_ptr<CampaignVideosStrip> make();

	int32_t idealWidth() override { return design(400.f); }
	int32_t idealHeight() override;

protected:
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override { layOut(); }

private:
	void refresh();
	void layOut();
	int margin() const { return design(12.f); }
	WzRect cardRect() const { return WzRect(margin(), margin(), std::max(0, width() - 2 * margin()), std::max(0, height() - 2 * margin())); }

	MenuText title{MenuFont::BodyBold};
	MenuText line{MenuFont::Small};
	std::shared_ptr<MenuButton> button;
	bool installed = false;
};

std::shared_ptr<CampaignVideosStrip> CampaignVideosStrip::make()
{
	auto strip = std::make_shared<CampaignVideosStrip>();
	strip->button = MenuButton::make(WzString());
	strip->button->setOnClick([](MenuControl &) {
		widgScheduleTask([]() {
			frontendOpenCampaignVideos();
		});
	});
	strip->attach(strip->button);
	strip->refresh();
	strip->setGeometry(0, 0, strip->idealWidth(), strip->idealHeight());
	return strip;
}

void CampaignVideosStrip::refresh()
{
	const WzDownloadStatus status = campaignVideosDownloadStatus();
	const unsigned pct = (status.state == WzDownloadState::Verifying) ? 100 : percentOf(status);
	WzString action = _("Details");
	MenuButtonKind kind = MenuButtonKind::Secondary;
	installed = false;
	switch (status.state)
	{
		case WzDownloadState::None:
		case WzDownloadState::Installed:
			if (campaignVideosSource() != CampaignVideosSource::None)
			{
				installed = true;
				title.setText(_("Campaign videos installed"));
				line.setText(_("They'll play in the campaign from now on."));
				action = WzString();
			}
			else
			{
				title.setText(_("Campaign videos aren't installed"));
				line.setText(_("The briefings and cutscenes are a separate download."));
				action = _("Get videos");
				kind = MenuButtonKind::Primary;
			}
			break;
		case WzDownloadState::Failed:
			title.setText(_("The campaign videos' download failed"));
			line.setText(_("Retry it in Details."));
			break;
		default:
		{
			const char *what = (status.state == WzDownloadState::Paused) ? _("Campaign videos paused \xC2\xB7 %u%%")
				: (status.state == WzDownloadState::Verifying) ? _("Checking the campaign videos")
				: _("Downloading campaign videos \xC2\xB7 %u%%");
			title.setText(fromUtf8(astringf(what, pct)));
			const std::string left = (status.state == WzDownloadState::Downloading) ? timeLeftText(status.bytesTotal - std::min(status.bytesTotal, status.bytesDone), status.bytesPerSecond, true) : std::string();
			line.setText(fromUtf8(left.empty() ? std::string(_("Start whenever you like.")) : left + " " + _("Start whenever you like.")));
			break;
		}
	}
	const bool changed = button->visible() == action.isEmpty() || button->getKind() != kind;
	button->show(!action.isEmpty());
	button->setKind(kind);
	const int before = button->idealWidth();
	button->setLabel(action);
	if (changed || before != button->idealWidth())
	{
		layOut();
	}
}

int32_t CampaignVideosStrip::idealHeight()
{
	MenuSkin &skin = currentMenuSkin();
	const int textH = title.lineSize(skin) + design(2.f) + line.lineSize(skin);
	return 2 * margin() + 2 * design(10.f) + std::max({textH, design(34.f), button->idealHeight()});
}

void CampaignVideosStrip::layOut()
{
	const WzRect card = cardRect();
	const int h = button->idealHeight();
	const int w = button->idealWidth();
	button->setGeometry(card.right() - design(12.f) - w, card.y() + (card.height() - h) / 2, w, h);
}

void CampaignVideosStrip::run(W_CONTEXT *)
{
	refresh();
}

void CampaignVideosStrip::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	const WzRect local = cardRect();
	const WzRect rect(xOffset + x() + local.x(), yOffset + y() + local.y(), local.width(), local.height());
	drawToneCard(skin, rect, installed ? MenuTone::Good : MenuTone::Accent);
	const int side = design(34.f);
	const WzRect iconRect(rect.x() + design(12.f), rect.y() + (rect.height() - side) / 2, side, side);
	skin.drawCard(iconRect, c.well, c.panelBorder);
	const int glyph = design(18.f);
	skin.drawIcon(installed ? MenuIcon::Check : MenuIcon::Intro, WzRect(iconRect.x() + (side - glyph) / 2, iconRect.y() + (side - glyph) / 2, glyph, glyph), installed ? c.good : c.accentText);

	const int textX = iconRect.right() + design(12.f);
	const int right = button->visible() ? xOffset + x() + button->x() - design(12.f) : rect.right() - design(12.f);
	const int titleH = title.lineSize(skin);
	const int lineH = line.lineSize(skin);
	const int top = rect.y() + (rect.height() - (titleH + design(2.f) + lineH)) / 2;
	title.drawLeft(skin, WzRect(textX, top, std::max(0, right - textX), titleH), c.text);
	line.drawLeft(skin, WzRect(textX, top + titleH + design(2.f), std::max(0, right - textX), lineH), c.text2);
}

bool campaignVideosStripWanted()
{
	return campaignVideoDownloadsAvailable() && campaignVideosSource() == CampaignVideosSource::None;
}

std::shared_ptr<WIDGET> makeCampaignVideosStrip()
{
	return CampaignVideosStrip::make();
}
