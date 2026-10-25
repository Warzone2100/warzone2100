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

#ifndef __INCLUDED_SRC_TITLEUI_WIDGETS_OPTIONSBROWSERPARTS_H__
#define __INCLUDED_SRC_TITLEUI_WIDGETS_OPTIONSBROWSERPARTS_H__

/**
 * Pieces of the Options screens in the menu skin: the page rail's items, a line of text, and the help card. Keycaps
 * and key hints are in menukeyhints.h.
 */

#include "../menu/menukeyhints.h"
#include "../menu/menuwidgets.h"
#include "optionsform.h"

class Paragraph;

/// One page in the Options rail: an icon, the page's name and an optional tag (ex. New), or a count while searching.
/// In the Compact size, only the icon
class OptionsRailItem : public MenuControl
{
public:
	static std::shared_ptr<OptionsRailItem> make(MenuIcon icon, const WzString& label, const WzString& tag = WzString());
	void setLabel(const WzString& label);
	void setTag(const WzString& tag);
	/// The number of matches while searching (none: not searching)
	void setCount(optional<size_t> count);
	/// Whether it's drawn with only its icon
	static bool iconOnly();

	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;
	MenuShapeKind focusShape() const override { return MenuShapeKind::Row; }
	std::string getTip() override;

private:
	MenuIcon icon = MenuIcon::Options;
	MenuText label{MenuFont::BodyBold};
	MenuText tag{MenuFont::Badge};
	MenuText countText{MenuFont::Badge};
	optional<size_t> count;
};

/// A line of text in a skin font, cut to its width
class MenuTextLine : public WIDGET
{
public:
	static std::shared_ptr<MenuTextLine> make(const WzString& text, MenuFont role = MenuFont::Small);
	void setText(const WzString& text) { line.setText(text); }
	void display(int xOffset, int yOffset) override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	MenuText line;
};

/// The help of the option being pointed at or focused (OptionsForm::menuHelpTarget): its name, its description, its
/// choices' descriptions (the current one marked), whether it needs a restart, or why it's locked. Drawn as a card
/// beside the Options panel, or as a strip under the list where there's no room beside it
class OptionsHelpCard : public WIDGET
{
public:
	enum class Look
	{
		Card,  ///< a card of its own, only as tall as its text
		Strip, ///< a strip in the panel, under the list (only the current choice's description)
	};

	static std::shared_ptr<OptionsHelpCard> make();
	void setLook(Look look);
	Look look() const { return currentLook; }
	/// Shows an option's help, or none (rebuilt only when what it shows changes)
	void setTarget(const optional<OptionsHelpTarget>& target);
	/// Whether there's anything to show past its name (a row with no description and no choice descriptions has none)
	bool hasContent() const;
	/// Its height at a width, as tall as its text (at most maxHeight, if given, dropping the last parts that don't fit)
	int32_t heightForWidth(int32_t w, int32_t maxHeight = 0);
	/// A strip's height: its name and lines of description
	static int32_t stripHeight(int32_t descriptionLines);

	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	int32_t idealWidth() override;
	int32_t idealHeight() override;

private:
	enum class PartKind
	{
		Heading, ///< the option's name
		Text,    ///< its description, a lock reason, the restart note
		Choice,  ///< one of the choices (with a bar at its left)
	};
	struct Part
	{
		std::shared_ptr<Paragraph> paragraph;
		PartKind kind = PartKind::Text;
		bool current = false; ///< the current choice
		int lineSpacing = 0;
	};
	void rebuild(const OptionsHelpTarget* target);
	int32_t layOut(int32_t w, int32_t maxHeight, bool place);

	Look currentLook = Look::Card;
	WzString shownKey;
	uint32_t builtSkinGeneration = UINT32_MAX;
	MenuText hint{MenuFont::Small};
	std::vector<Part> paragraphs;
	int32_t laidOutWidth = -1;
	int32_t laidOutMaxHeight = -1;
	int32_t laidOutHeight = 0;
};

#endif // __INCLUDED_SRC_TITLEUI_WIDGETS_OPTIONSBROWSERPARTS_H__
