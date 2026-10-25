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

#include "optionsbrowserparts.h"

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/paragraph.h"

#include <algorithm>
#include <cmath>

// MARK: - OptionsRailItem

std::shared_ptr<OptionsRailItem> OptionsRailItem::make(MenuIcon icon, const WzString& labelText, const WzString& tagText)
{
	auto item = std::make_shared<OptionsRailItem>();
	item->icon = icon;
	item->label.setText(labelText);
	item->tag.setText(tagText);
	return item;
}

void OptionsRailItem::setLabel(const WzString& labelText)
{
	label.setText(labelText);
}

void OptionsRailItem::setTag(const WzString& tagText)
{
	tag.setText(tagText);
}

void OptionsRailItem::setCount(optional<size_t> newCount)
{
	count = newCount;
	countText.setText(count.has_value() ? WzString::number(static_cast<int>(count.value())) : WzString());
}

bool OptionsRailItem::iconOnly()
{
	return currentMenuSkin().size() == MenuSize::Compact;
}

void OptionsRailItem::display(int xOffset, int yOffset)
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	MenuState state = menuState();
	// (no matches while searching: dimmed, but it can still be opened)
	const bool dimmed = count.has_value() && count.value() == 0;
	skin.drawRow(rect, state, false);
	MenuState textState = state;
	textState.disabled = dimmed;
	// (only the open page is in the bright text color, and a hovered one in the row's hover color)
	PIELIGHT textColor = skin.colors().text2;
	if (state.selected)
	{
		textColor = skin.colors().text;
	}
	else if (dimmed)
	{
		textColor = skin.colors().label;
	}
	else if (state.hover)
	{
		textColor = skin.rowTextColor(textState);
	}
	const int iconSize = iconOnly() ? m.iconSize : m.smallIconSize;
	if (iconOnly())
	{
		skin.drawIcon(icon, WzRect(rect.x() + (rect.width() - iconSize) / 2, rect.y() + (rect.height() - iconSize) / 2, iconSize, iconSize), state.selected ? skin.colors().accentText : textColor);
		if (count.has_value() && count.value() > 0)
		{
			// A dot at the corner says it has matches
			const int dot = std::max(4, m.gap / 2);
			UiBoxStyle boxStyle = skin.shape(MenuShapeKind::Pill, static_cast<float>(dot), static_cast<float>(dot));
			boxStyle.fill = skin.colors().accent;
			boxStyle.fillBottom.reset();
			const float dx = static_cast<float>(rect.right() - dot - 3);
			const float dy = static_cast<float>(rect.top() + 3);
			pie_DrawRoundedBox(dx, dy, dx + static_cast<float>(dot), dy + static_cast<float>(dot), boxStyle);
		}
		drawFocus(rect);
		return;
	}
	const int iconX = rect.x() + m.rowPadX;
	skin.drawIcon(icon, WzRect(iconX, rect.y() + (rect.height() - iconSize) / 2, iconSize, iconSize), state.selected ? skin.colors().accentText : textColor);
	int textX = iconX + iconSize + m.rowGap;
	int right = rect.right() - m.rowPadX / 2;
	MenuText& badge = count.has_value() ? countText : tag;
	if (!badge.empty())
	{
		const WzSize size = MenuBadge::sizeFor(badge, skin);
		const WzRect badgeRect(right - size.width(), rect.y() + (rect.height() - size.height()) / 2, size.width(), size.height());
		MenuBadge::draw(badge, count.has_value() ? (dimmed ? MenuTone::Muted : MenuTone::Accent) : MenuTone::Accent, badgeRect, skin);
		right = badgeRect.left() - m.gap / 2;
	}
	label.drawLeft(skin, WzRect(textX, rect.y(), right - textX, rect.height()), textColor);
	drawFocus(rect);
}

int32_t OptionsRailItem::idealWidth()
{
	MenuSkin& skin = currentMenuSkin();
	const MenuMetrics& m = skin.metrics();
	if (iconOnly())
	{
		return std::max(m.minTouchHeight, m.iconSize + 2 * m.gap);
	}
	int w = m.rowPadX + m.smallIconSize + m.rowGap + label.naturalWidth(skin) + m.rowPadX;
	if (!tag.empty())
	{
		w += MenuBadge::sizeFor(tag, skin).width() + m.gap / 2;
	}
	return w;
}

int32_t OptionsRailItem::idealHeight()
{
	const MenuMetrics& m = currentMenuSkin().metrics();
	return std::max(m.minTouchHeight, m.tabHeight + m.gap / 2);
}

std::string OptionsRailItem::getTip()
{
	if (iconOnly() || label.truncated())
	{
		return label.getText().toUtf8();
	}
	return std::string();
}

// MARK: - MenuTextLine

std::shared_ptr<MenuTextLine> MenuTextLine::make(const WzString& text, MenuFont role)
{
	auto widget = std::make_shared<MenuTextLine>();
	widget->line.setRole(role);
	widget->line.setText(text);
	return widget;
}

void MenuTextLine::display(int xOffset, int yOffset)
{
	MenuSkin& skin = currentMenuSkin();
	line.drawLeft(skin, WzRect(xOffset + x(), yOffset + y(), width(), height()), skin.colors().label);
}

int32_t MenuTextLine::idealWidth()
{
	return line.naturalWidth(currentMenuSkin());
}

int32_t MenuTextLine::idealHeight()
{
	return line.lineSize(currentMenuSkin());
}

// MARK: - OptionsHelpCard

std::shared_ptr<OptionsHelpCard> OptionsHelpCard::make()
{
	auto widget = std::make_shared<OptionsHelpCard>();
	widget->hint.setText(WzString::fromUtf8(_("Point at an option, or select it, to see more about it")));
	return widget;
}

void OptionsHelpCard::setLook(Look look)
{
	if (look == currentLook)
	{
		return;
	}
	currentLook = look;
	// (a strip shows less)
	shownKey = WzString::fromUtf8("-");
}

void OptionsHelpCard::setTarget(const optional<OptionsHelpTarget>& target)
{
	const OptionsHelpTarget* t = (target.has_value() && target->info != nullptr) ? &target.value() : nullptr;
	WzString key;
	if (t)
	{
		key = t->info->optionId;
		key.append(t->info->isAvailable() ? WzString::fromUtf8("|1|") : WzString::fromUtf8("|0|"));
		if (t->changer)
		{
			auto currentChoice = t->changer->getHelpDescriptionForCurrentValue();
			if (currentChoice.has_value())
			{
				key.append(currentChoice->displayName);
			}
		}
	}
	const uint32_t generation = currentMenuSkin().generation();
	if (key == shownKey && generation == builtSkinGeneration)
	{
		return;
	}
	shownKey = key;
	builtSkinGeneration = generation;
	rebuild(t);
}

void OptionsHelpCard::rebuild(const OptionsHelpTarget* target)
{
	for (auto& part : paragraphs)
	{
		detach(part.paragraph);
	}
	paragraphs.clear();
	laidOutWidth = -1;
	if (!target)
	{
		return;
	}

	MenuSkin& skin = currentMenuSkin();
	const MenuColors& colors = skin.colors();
	const OptionInfo& info = *target->info;
	const int smallSpacing = menuLineSpacing(skin.font(MenuFont::Small));
	auto addPart = [&](PartKind kind, bool current) -> std::shared_ptr<Paragraph> {
		auto paragraph = std::make_shared<Paragraph>();
		const int lineSpacing = std::max(1, kind == PartKind::Heading ? smallSpacing / 2 : smallSpacing);
		paragraph->setLineSpacing(static_cast<uint32_t>(lineSpacing));
		paragraph->setFont(skin.font(kind == PartKind::Heading ? MenuFont::BodyBold : MenuFont::Small));
		paragraph->setFontColour(kind == PartKind::Heading ? colors.text : colors.text2);
		attach(paragraph);
		paragraphs.push_back({paragraph, kind, current, lineSpacing});
		return paragraph;
	};

	// Its name (wrapped, not cut, when it's long)
	addPart(PartKind::Heading, false)->addText(info.getTranslatedDisplayName());

	const WzString description = info.getTranslatedHelpDescription();
	if (!description.isEmpty())
	{
		addPart(PartKind::Text, false)->addText(description);
	}

	const auto availabilityResults = info.getAvailabilityResults();
	const bool available = std::all_of(availabilityResults.begin(), availabilityResults.end(), [](const OptionInfo::AvailabilityResult& result) {
		return result.available;
	});
	if (!available)
	{
		// Why it's locked
		for (const auto& result : availabilityResults)
		{
			if (result.available || result.localizedUnavailabilityReason.isEmpty())
			{
				continue;
			}
			auto paragraph = addPart(PartKind::Text, false);
			paragraph->setFontColour(colors.text);
			paragraph->addText(result.localizedUnavailabilityReason);
		}
	}
	else
	{
		// The choices' descriptions (a strip: only the current one's)
		optional<OptionChoiceHelpDescription> currentChoice;
		optional<std::vector<OptionChoiceHelpDescription>> choices;
		if (target->changer)
		{
			currentChoice = target->changer->getHelpDescriptionForCurrentValue();
			if (currentLook == Look::Card)
			{
				choices = target->changer->getHelpDescriptions();
			}
		}
		if (!choices.has_value())
		{
			choices = std::vector<OptionChoiceHelpDescription>();
			if (currentChoice.has_value())
			{
				choices->push_back(currentChoice.value());
			}
		}
		for (const auto& choice : choices.value())
		{
			if (choice.helpDescription.isEmpty())
			{
				continue;
			}
			const bool current = currentChoice.has_value() && currentChoice->displayName == choice.displayName;
			auto paragraph = addPart(PartKind::Choice, current);
			if (!choice.displayName.isEmpty())
			{
				// (the name in bold: the bar marks the current one)
				paragraph->setFont(skin.font(MenuFont::SmallBold));
				paragraph->setFontColour(colors.text);
				paragraph->addText(choice.displayName + WzString::fromUtf8(":"));
				paragraph->setFont(skin.font(MenuFont::Small));
				paragraph->setFontColour(colors.text2);
				paragraph->addText(WzString::fromUtf8(" "));
			}
			paragraph->addText(choice.helpDescription);
		}
		if (info.requiresRestart())
		{
			auto paragraph = addPart(PartKind::Text, false);
			paragraph->setFontColour(colors.label);
			paragraph->addText(WzString::fromUtf8(_("Takes effect on game restart")));
		}
	}
}

bool OptionsHelpCard::hasContent() const
{
	return std::any_of(paragraphs.begin(), paragraphs.end(), [](const Part& part) { return part.kind != PartKind::Heading; });
}

namespace
{

/// The help card's spacing (at Regular)
struct HelpCardSpacing
{
	int padX, padTop, padBottom;
	int afterHeading;  ///< between the name and what follows
	int beforeChoices; ///< between text and the first choice, or the last choice and text
	int betweenChoices;
	int betweenTexts;
	int barWidth;
	int choiceIndent;  ///< the choices' text, right of the bar's left edge
};

HelpCardSpacing helpCardSpacing(const MenuMetrics& m)
{
	auto px = [&m](float v) { return static_cast<int>(std::lround(v * m.scale)); };
	HelpCardSpacing s;
	s.padX = px(14.f);
	s.padTop = px(12.f);
	s.padBottom = px(13.f);
	s.afterHeading = px(8.f);
	s.beforeChoices = px(11.f);
	s.betweenChoices = px(8.f);
	s.betweenTexts = px(8.f);
	s.barWidth = std::max(2, px(2.f));
	s.choiceIndent = s.barWidth + px(10.f);
	return s;
}

}

int32_t OptionsHelpCard::stripHeight(int32_t descriptionLines)
{
	MenuSkin& skin = currentMenuSkin();
	const HelpCardSpacing s = helpCardSpacing(skin.metrics());
	const int lineH = iV_GetTextLineSize(skin.font(MenuFont::Small));
	const int spacing = menuLineSpacing(skin.font(MenuFont::Small));
	return s.padTop + iV_GetTextLineSize(skin.font(MenuFont::BodyBold)) + s.afterHeading + descriptionLines * (lineH + spacing) - spacing + s.padBottom;
}

int32_t OptionsHelpCard::layOut(int32_t w, int32_t maxHeight, bool place)
{
	MenuSkin& skin = currentMenuSkin();
	const HelpCardSpacing s = helpCardSpacing(skin.metrics());
	const int textW = std::max(1, w - 2 * s.padX);
	if (paragraphs.empty())
	{
		// (a strip's hint)
		return s.padTop + hint.lineSize(skin) + s.padBottom;
	}
	int y = s.padTop;
	bool fits = true;
	const Part* previous = nullptr;
	for (auto& part : paragraphs)
	{
		const int indent = part.kind == PartKind::Choice ? s.choiceIndent : 0;
		int gap = 0;
		if (previous)
		{
			if (previous->kind == PartKind::Heading)
			{
				gap = part.kind == PartKind::Choice ? s.beforeChoices : s.afterHeading;
			}
			else if (previous->kind == PartKind::Choice && part.kind == PartKind::Choice)
			{
				gap = s.betweenChoices;
			}
			else
			{
				gap = (previous->kind == PartKind::Choice || part.kind == PartKind::Choice) ? s.beforeChoices : s.betweenTexts;
			}
		}
		// (a Paragraph sets its own height for its width, and keeps it while its width stays)
		part.paragraph->setGeometry(s.padX + indent, y + gap, std::max(1, textW - indent), part.paragraph->height());
		const int bottom = y + gap + part.paragraph->height();
		if (!fits || (maxHeight > 0 && previous && bottom + s.padBottom > maxHeight))
		{
			// (a part that doesn't fit is left out, with those after it)
			fits = false;
			if (place)
			{
				part.paragraph->hide();
			}
			continue;
		}
		if (place)
		{
			part.paragraph->show();
		}
		y = bottom;
		previous = &part;
	}
	return y + s.padBottom;
}

int32_t OptionsHelpCard::heightForWidth(int32_t w, int32_t maxHeight)
{
	const int32_t h = layOut(w, maxHeight, false);
	laidOutWidth = -1;
	return maxHeight > 0 ? std::min(h, maxHeight) : h;
}

void OptionsHelpCard::geometryChanged()
{
	laidOutWidth = -1;
}

void OptionsHelpCard::display(int xOffset, int yOffset)
{
	MenuSkin& skin = currentMenuSkin();
	const MenuColors& colors = skin.colors();
	const HelpCardSpacing s = helpCardSpacing(skin.metrics());
	const int maxHeight = currentLook == Look::Strip ? height() : 0;
	if (laidOutWidth != width() || laidOutMaxHeight != maxHeight)
	{
		// (lays the paragraphs out before they're drawn: the children are drawn after this)
		laidOutHeight = layOut(width(), maxHeight, true);
		laidOutWidth = width();
		laidOutMaxHeight = maxHeight;
	}
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	if (currentLook == Look::Card)
	{
		// (a popover's frame: the small card shape, with a shadow)
		skin.drawDialogFrame(rect, MenuShapeKind::Card);
	}
	else
	{
		skin.drawCard(rect, MenuState());
	}
	if (paragraphs.empty())
	{
		hint.drawLeft(skin, WzRect(rect.x() + s.padX, rect.y() + s.padTop, rect.width() - 2 * s.padX, hint.lineSize(skin)), colors.label);
		return;
	}
	// The choices' bars, as tall as their lines: the current one's in the accent
	for (const auto& part : paragraphs)
	{
		if (part.kind != PartKind::Choice || !part.paragraph->visible())
		{
			continue;
		}
		const int lead = part.lineSpacing / 2;
		const int x0 = rect.x() + s.padX;
		const int y0 = rect.y() + part.paragraph->y() - lead;
		pie_BoxFill(x0, y0, x0 + s.barWidth, y0 + part.paragraph->height() + 2 * lead, part.current ? colors.accent : colors.divider);
	}
}

int32_t OptionsHelpCard::idealWidth()
{
	return static_cast<int32_t>(std::lround(300.f * currentMenuSkin().metrics().scale));
}

int32_t OptionsHelpCard::idealHeight()
{
	return heightForWidth(width() > 0 ? width() : idealWidth());
}
