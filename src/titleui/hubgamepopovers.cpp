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

#include "hubgamepopovers.h"
#include "hubmappreviews.h"
#include "mapbrowserwidgets.h"
#include "../identitymarks.h"
#include "menu/menuskin.h"
#include "menu/menuwidgets.h"

#include "lib/framework/frame.h"
#include "lib/framework/identity.h"

#include <physfs.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{

int scaled(int regular)
{
	return static_cast<int>(std::lround(regular * currentMenuSkin().metrics().scale));
}

WzRect cardRect(const WIDGET &widget, int xOffset, int yOffset)
{
	return WzRect(xOffset + widget.x(), yOffset + widget.y(), widget.width(), widget.height());
}

/// A section's label, with an optional count after it (ex. "MODS 3")
struct SectionLabel
{
	MenuText label{MenuFont::Eyebrow};
	MenuText count{MenuFont::Badge};

	void set(const char *text, size_t items)
	{
		label.setText(WzString::fromUtf8(_(text)).toUpper());
		count.setText(items > 1 ? WzString::number(static_cast<int>(items)) : WzString());
	}

	void draw(MenuSkin &skin, int x, int y, int w)
	{
		const MenuColors &c = skin.colors();
		const int h = label.lineSize(skin);
		label.drawLeft(skin, WzRect(x, y, w, h), c.label);
		if (!count.empty())
		{
			const int labelW = label.naturalWidth(skin) + scaled(5);
			count.drawLeft(skin, WzRect(x + labelW, y, std::max(0, w - labelW), h), c.label);
		}
	}
};

// MARK: - Limits and mods

class LimitsModsCard : public WIDGET
{
public:
	void set(const netlobby::GameDetails &details, const std::vector<WzString> &limitLabels)
	{
		limitsLabel.set(N_("Limits"), 0);
		for (const auto &text : limitLabels)
		{
			limits.emplace_back(MenuFont::Body);
			limits.back().setText(text);
		}
		modsLabel.set(N_("Mods"), details.mods.size());
		for (const auto &mod : details.mods)
		{
			mods.emplace_back();
			Mod &entry = mods.back();
			entry.name.setText(mod.name);
			entry.hash.setText(mod.hash);
			// (a mod is downloaded under its hash, ex. mods/downloads/0a1b…)
			const std::string path = "mods/downloads/" + mod.hash.toStdString();
			entry.here = !mod.hash.isEmpty() && PHYSFS_exists(path.c_str()) != 0;
			entry.status.setText(WzString::fromUtf8(entry.here ? _("Downloaded") : _("Downloads on join")));
		}
		setGeometry(0, 0, scaled(352), layOut(false, 0, 0));
	}

	void display(int xOffset, int yOffset) override
	{
		const WzRect rect = cardRect(*this, xOffset, yOffset);
		currentMenuSkin().drawDialogFrame(rect, MenuShapeKind::Card);
		layOut(true, rect.x(), rect.y());
	}

private:
	struct Mod
	{
		MenuText name{MenuFont::BodyBold};
		MenuText status{MenuFont::Small};
		MenuText hash{MenuFont::Mono};
		bool here = false;
	};

	/// Its height, drawing it at x, y if `draw`
	int layOut(bool draw, int x0, int y0)
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const int pad = scaled(16);
		const int x = x0 + pad;
		const int w = width() - 2 * pad;
		int y = y0 + pad;
		if (!limits.empty())
		{
			if (draw)
			{
				limitsLabel.draw(skin, x, y, w);
			}
			y += limitsLabel.label.lineSize(skin) + scaled(8);
			for (auto &limit : limits)
			{
				const int lineH = std::max(limit.lineSize(skin), m.smallIconSize);
				if (draw)
				{
					const int icon = m.smallIconSize;
					skin.drawIcon(MenuIcon::Ban, WzRect(x, y + (lineH - icon) / 2, icon, icon), c.text2);
					limit.drawLeft(skin, WzRect(x + icon + m.gap, y, w - icon - m.gap, lineH), c.text);
				}
				y += lineH + scaled(4);
			}
			if (!mods.empty())
			{
				y += scaled(10);
			}
		}
		if (!mods.empty())
		{
			if (draw)
			{
				modsLabel.draw(skin, x, y, w);
			}
			y += modsLabel.label.lineSize(skin) + scaled(8);
			for (size_t i = 0; i < mods.size(); ++i)
			{
				Mod &mod = mods[i];
				const int nameH = mod.name.lineSize(skin);
				if (draw)
				{
					// The status at the right, the name in what's left
					const int icon = m.smallIconSize;
					const int statusW = std::min(mod.status.naturalWidth(skin), w / 2);
					const int statusX = x + w - statusW;
					const PIELIGHT statusColour = mod.here ? c.good : c.text2;
					skin.drawIcon(mod.here ? MenuIcon::Check : MenuIcon::Download, WzRect(statusX - icon - scaled(4), y + (nameH - icon) / 2, icon, icon), statusColour);
					mod.status.drawLeft(skin, WzRect(statusX, y, statusW, nameH), statusColour);
					mod.name.drawLeft(skin, WzRect(x, y, std::max(0, statusX - icon - scaled(4) - m.gap - x), nameH), c.text);
				}
				// The hash on one line, cut at its end where it doesn't fit
				if (!mod.hash.empty())
				{
					y += nameH + scaled(4);
					const int hashH = mod.hash.lineSize(skin);
					const int wellPad = scaled(4);
					if (draw)
					{
						skin.drawCard(WzRect(x, y, w, hashH + 2 * wellPad), c.wellSolid, c.wellSolid);
						mod.hash.drawLeft(skin, WzRect(x + scaled(8), y + wellPad, w - 2 * scaled(8), hashH), c.text2);
					}
					y += hashH + 2 * wellPad;
				}
				else
				{
					y += nameH;
				}
				if (i + 1 < mods.size())
				{
					y += scaled(10);
				}
			}
		}
		return y + pad - y0;
	}

	SectionLabel limitsLabel;
	SectionLabel modsLabel;
	std::vector<MenuText> limits;
	std::vector<Mod> mods;
};

// MARK: - Map

class MapCard : public WIDGET
{
public:
	void set(const netlobby::GameDetails &details, const WzString &modeText)
	{
		mapName = details.map.name;
		mapHash = details.map.hash;
		maxPlayers = details.players.max;
		mode = modeText;
		name.setText(mapName);
		const char *labels[FACTS] = {N_("Size"), N_("Oil"), N_("Tileset"), N_("Start")};
		for (size_t i = 0; i < FACTS; ++i)
		{
			facts[i].label.setText(WzString::fromUtf8(_(labels[i])));
		}
		update();
		MenuSkin &skin = currentMenuSkin();
		const int pad = scaled(16);
		const HubMapInfo *info = hubMapInfo(mapName, mapHash);
		compact = info != nullptr && info->done && !(info->entry.detailsKnown && info->entry.detailsLoaded) && !hubHasMapPreview(mapName, mapHash);
		if (compact)
		{
			const int tile = scaled(40);
			const int textH = name.lineSize(skin) + scaled(2) + line.lineSize(skin);
			const int footerH = 1 + scaled(11) + footerNote.lineSize(skin) + scaled(2) + footerNote.lineSize(skin);
			setGeometry(0, 0, scaled(300), pad + std::max(tile, textH) + pad + footerH + pad);
			return;
		}
		const int picture = scaled(176);
		setGeometry(0, 0, pad + picture + pad + scaled(220) + pad, pad + picture + pad + 1 + scaled(11) + footerNote.lineSize(skin) + pad);
	}

	void displayCompact(MenuSkin &skin, const WzRect &rect)
	{
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const int pad = scaled(16);
		const int tile = scaled(40);
		const WzRect tileRect(rect.x() + pad, rect.y() + pad, tile, tile);
		skin.drawCard(tileRect, c.wellSolid, c.panelBorder);
		const int icon = m.smallIconSize;
		skin.drawIcon(MenuIcon::Map, WzRect(tileRect.x() + (tile - icon) / 2, tileRect.y() + (tile - icon) / 2, icon, icon), c.label);
		const int x = tileRect.right() + scaled(12);
		const int w = rect.right() - pad - x;
		const int nameH = name.lineSize(skin);
		const int lineH = line.lineSize(skin);
		int y = tileRect.y() + (tile - nameH - scaled(2) - lineH) / 2;
		name.drawLeft(skin, WzRect(x, y, w, nameH), c.text);
		y += nameH + scaled(2);
		line.drawLeft(skin, WzRect(x, y, w, lineH), c.text2);
		y = tileRect.bottom() + pad;
		pie_UniTransBoxFill(rect.x() + pad, y, rect.right() - pad, y + 1, c.divider);
		y += 1 + scaled(11);
		const int noteH = footerNote.lineSize(skin);
		int fx = rect.x() + pad;
		if (footerIcon != MenuIcon::Count)
		{
			skin.drawIcon(footerIcon, WzRect(fx, y + (noteH - icon) / 2, icon, icon), footerColour(c));
			fx += icon + scaled(6);
		}
		footerStatus.drawLeft(skin, WzRect(fx, y, rect.right() - pad - fx, noteH), footerColour(c));
		y += noteH + scaled(2);
		footerNote.drawLeft(skin, WzRect(fx, y, rect.right() - pad - fx, noteH), c.label);
	}

	void display(int xOffset, int yOffset) override
	{
		update();
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const WzRect rect = cardRect(*this, xOffset, yOffset);
		skin.drawDialogFrame(rect, MenuShapeKind::Card);
		if (compact)
		{
			displayCompact(skin, rect);
			return;
		}
		const int pad = scaled(16);
		const int side = scaled(176);

		// The whole picture on a well (a map that isn't square leaves a margin), or a place for it
		const WzRect picture(rect.x() + pad, rect.y() + pad, side, side);
		skin.drawCard(picture, c.wellSolid, c.panelBorder);
		if (!hubDrawMapPreview(mapName, mapHash, picture, HubPreviewFit::Fit))
		{
			const int icon = m.iconSize;
			skin.drawIcon(MenuIcon::Map, WzRect(picture.x() + (side - icon) / 2, picture.y() + (side - icon) / 2, icon, icon), c.label);
		}

		// Its name, players and alliances, then its details
		const int x = picture.right() + pad;
		const int w = rect.right() - pad - x;
		int y = picture.y();
		const int nameH = name.lineSize(skin);
		name.drawLeft(skin, WzRect(x, y, w, nameH), c.text);
		y += nameH + scaled(2);
		const int lineH = line.lineSize(skin);
		line.drawLeft(skin, WzRect(x, y, w, lineH), c.text2);
		y += lineH + scaled(12);
		for (auto &fact : facts)
		{
			const int factH = fact.label.lineSize(skin);
			fact.label.drawLeft(skin, WzRect(x, y, w / 2, factH), c.label);
			fact.value.drawRight(skin, WzRect(x + w / 3, y, w - w / 3, factH), c.text);
			y += factH + scaled(4);
		}

		// Whether the player has it
		const int footerY = picture.bottom() + pad;
		pie_UniTransBoxFill(rect.x() + pad, footerY, rect.right() - pad, footerY + 1, c.divider);
		const int noteH = footerNote.lineSize(skin);
		const int fy = footerY + 1 + scaled(11);
		const int icon = m.smallIconSize;
		int fx = rect.x() + pad;
		if (footerIcon != MenuIcon::Count)
		{
			skin.drawIcon(footerIcon, WzRect(fx, fy + (noteH - icon) / 2, icon, icon), footerColour(c));
			fx += icon + scaled(6);
		}
		const int statusW = footerStatus.naturalWidth(skin);
		footerStatus.drawLeft(skin, WzRect(fx, fy, statusW, noteH), footerColour(c));
		if (!footerNote.empty())
		{
			fx += statusW + scaled(8);
			footerNote.drawLeft(skin, WzRect(fx, fy, std::max(0, rect.right() - pad - fx), noteH), c.label);
		}
	}

private:
	static constexpr size_t FACTS = 4;

	struct Fact
	{
		MenuText label{MenuFont::Small};
		MenuText value{MenuFont::Small};
	};

	PIELIGHT footerColour(const MenuColors &c) const
	{
		return haveIt ? c.good : c.text2;
	}

	/// Takes what the lookup has found so far
	void update()
	{
		const HubMapInfo *info = hubMapInfo(mapName, mapHash);
		const bool done = info != nullptr && info->done;
		const bool known = info != nullptr && info->entry.detailsKnown && info->entry.detailsLoaded;
		const int players = (info != nullptr && info->entry.players > 0) ? info->entry.players : static_cast<int>(maxPlayers);
		// TRANSLATORS: a map's players, then its alliances and blind mode (ex. "4 players · Teams")
		WzString text = WzString::fromUtf8(astringf(ngettext("%d player", "%d players", players), players));
		if (!mode.isEmpty())
		{
			text += WzString::fromUtf8(" · ") + mode;
		}
		line.setText(text);

		const WzString unknown = WzString::fromUtf8(done ? _("Unknown") : _("Looking…"));
		if (known)
		{
			const MapBrowserEntry &e = info->entry;
			facts[0].value.setText(WzString::fromUtf8(astringf("%u × %u · %s", e.mapWidth, e.mapHeight, mapBrowserSizeName(mapSizeBucket(e.mapWidth, e.mapHeight)).toUtf8().c_str())));
			facts[1].value.setText(WzString::fromUtf8(astringf(_("%u (%.1f per player)"), e.oilWellsTotal, players > 0 ? static_cast<double>(e.oilWellsTotal) / players : 0.0)));
			facts[2].value.setText(mapBrowserTilesetName(e.tileset));
			facts[3].value.setText(WzString::fromUtf8(e.balancedStart ? _("Balanced") : _("Unbalanced")));
		}
		else
		{
			for (auto &fact : facts)
			{
				fact.value.setText(unknown);
			}
		}

		const HubMapSource source = info != nullptr ? info->source : HubMapSource::Unknown;
		haveIt = done && (source == HubMapSource::BuiltIn || source == HubMapSource::Installed);
		if (!done)
		{
			footerIcon = MenuIcon::Count;
			footerStatus.setText(WzString::fromUtf8(_("Looking for this map…")));
			footerNote.setText(WzString());
		}
		else if (haveIt)
		{
			footerIcon = MenuIcon::CircleCheck;
			footerStatus.setText(WzString::fromUtf8(source == HubMapSource::BuiltIn ? _("Built in") : _("Installed")));
			footerNote.setText(WzString::fromUtf8(_("You have this map")));
		}
		else
		{
			footerIcon = MenuIcon::Download;
			footerStatus.setText(WzString::fromUtf8(_("Not installed")));
			footerNote.setText(WzString::fromUtf8(_("It downloads from the host when you join")));
		}
	}

	WzString mapName;
	std::string mapHash;
	uint32_t maxPlayers = 0;
	WzString mode;
	MenuText name{MenuFont::RowValue};
	MenuText line{MenuFont::Small};
	Fact facts[FACTS];
	MenuIcon footerIcon = MenuIcon::Count;
	MenuText footerStatus{MenuFont::SmallBold};
	MenuText footerNote{MenuFont::Small};
	bool haveIt = false;
	bool compact = false;
};

// MARK: - Host

class HostCard : public WIDGET
{
public:
	void set(const netlobby::GameDetails &details)
	{
		const netlobby::HostDetails &host = details.host;
		verified = host.verification.has_value();
		trusted = verified && host.verification->level > 0;
		if (auto parsed = identityIdFromText(host.publicIdentity))
		{
			markId = parsed.value();
			idValue.setText(WzString::fromUtf8(host.publicIdentity));
		}
		eyebrow.setText(WzString::fromUtf8(_("Host")).toUpper());
		name.setText(verified ? host.verification->name : host.name);
		badge.setText(WzString::fromUtf8(_("Verified")));
		fingerprintLabel.setText(WzString::fromUtf8(_("Fingerprint")));
		idLabel.setText(WzString::fromUtf8(_("ID")));
		noIdentity.setText(WzString::fromUtf8(_("This host didn't list an ID")));
		const int pad = scaled(16);
		setGeometry(0, 0, scaled(340), pad + headerHeight(currentMenuSkin()) + pad);
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const MenuColors &c = skin.colors();
		const WzRect rect = cardRect(*this, xOffset, yOffset);
		skin.drawDialogFrame(rect, MenuShapeKind::Card);
		const int pad = scaled(16);
		const int x0 = rect.x() + pad;
		const int y0 = rect.y() + pad;
		const int headerH = headerHeight(skin);

		const int mark = markSize();
		drawIdentityMark(markId.empty() ? nullptr : &markId, x0, y0 + (headerH - mark) / 2, mark, false);
		if (fingerprint.empty() && !markId.empty())
		{
			if (auto value = identityMarkFingerprint(markId, false))
			{
				fingerprint.setText(WzString::fromUtf8(value.value()));
			}
		}
		const int tx = x0 + mark + scaled(12);
		const int tw = rect.right() - pad - tx;
		int ty = y0 + (headerH - textHeight(skin)) / 2;
		const int eyebrowH = eyebrow.lineSize(skin);
		eyebrow.drawLeft(skin, WzRect(tx, ty, tw, eyebrowH), c.label);
		ty += eyebrowH + scaled(1);

		const int nameH = name.lineSize(skin);
		const int icon = m.smallIconSize;
		const WzSize badgeSize = MenuBadge::sizeFor(badge, skin);
		int extrasW = verified ? scaled(4) + icon : 0;
		if (trusted)
		{
			extrasW += scaled(6) + badgeSize.width();
		}
		const int nameW = std::min(name.naturalWidth(skin), std::max(0, tw - extrasW));
		const PIELIGHT nameColour = trusted ? c.accentText : (verified ? c.textRegular : c.text2);
		name.drawLeft(skin, WzRect(tx, ty, nameW, nameH), nameColour);
		if (verified)
		{
			int ix = tx + nameW + scaled(4);
			skin.drawIcon(MenuIcon::ShieldCheck, WzRect(ix, ty + (nameH - icon) / 2, icon, icon), trusted ? c.accentText : c.text2);
			if (trusted)
			{
				ix += icon + scaled(6);
				MenuBadge::draw(badge, MenuTone::Accent, WzRect(ix, ty + (nameH - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
			}
		}
		ty += nameH + scaled(4);
		const int lineH = fingerprintLabel.lineSize(skin);
		if (markId.empty())
		{
			noIdentity.drawLeft(skin, WzRect(tx, ty, tw, lineH), c.label);
			return;
		}
		const int gap = scaled(6);
		const int fingerprintW = fingerprintLabel.naturalWidth(skin);
		fingerprintLabel.drawLeft(skin, WzRect(tx, ty, fingerprintW, lineH), c.label);
		fingerprint.drawLeft(skin, WzRect(tx + fingerprintW + gap, ty, std::max(0, tw - fingerprintW - gap), lineH), c.text2);
		ty += lineH + scaled(2);
		const int idW = idLabel.naturalWidth(skin);
		idLabel.drawLeft(skin, WzRect(tx, ty, idW, lineH), c.label);
		idValue.drawLeft(skin, WzRect(tx + idW + gap, ty, std::max(0, tw - idW - gap), lineH), c.text2);
	}

private:
	int markSize() const { return scaled(52); }
	int textHeight(MenuSkin &skin)
	{
		const int lineH = fingerprintLabel.lineSize(skin);
		return eyebrow.lineSize(skin) + scaled(1) + name.lineSize(skin) + scaled(4) + (markId.empty() ? lineH : 2 * lineH + scaled(2));
	}
	int headerHeight(MenuSkin &skin) { return std::max(markSize(), textHeight(skin)); }

	IdentityId markId;
	bool verified = false;
	bool trusted = false;
	MenuText eyebrow{MenuFont::Eyebrow};
	MenuText name{MenuFont::RowValue};
	MenuText badge{MenuFont::Badge};
	MenuText fingerprintLabel{MenuFont::Small};
	MenuText fingerprint{MenuFont::Mono};
	MenuText idLabel{MenuFont::Small};
	MenuText idValue{MenuFont::Mono};
	MenuText noIdentity{MenuFont::Small};
};

} // namespace

std::shared_ptr<WIDGET> hubMakeLimitsModsCard(const netlobby::GameDetails &details, const std::vector<WzString> &limits)
{
	auto card = std::make_shared<LimitsModsCard>();
	card->set(details, limits);
	return card;
}

std::shared_ptr<WIDGET> hubMakeHostCard(const netlobby::GameDetails &details)
{
	auto card = std::make_shared<HostCard>();
	card->set(details);
	return card;
}

std::shared_ptr<WIDGET> hubMakeMapCard(const netlobby::GameDetails &details, const WzString &mode)
{
	auto card = std::make_shared<MapCard>();
	card->set(details, mode);
	return card;
}
