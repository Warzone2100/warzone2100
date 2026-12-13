/*
	This file is part of Warzone 2100.
	Copyright (C) 2021-2023  Warzone 2100 Project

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

#include "lib/ivis_opengl/bitimage.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "../ordersource.h"
#include "lib/sound/audio_id.h"
#include "lib/sound/audio.h"
#include "lib/widget/button.h"
#include "lib/widget/bar.h"
#include "lib/widget/label.h"
#include "research.h"
#include "../qtscript.h"
#include "../component.h"
#include "../mission.h"
#include "../screens/researchtreescreen.h"
#include "../hud/hudbadges.h"
#include "../hud/huddetailcontents.h"
#include "../hud/hudlayout.h"
#include "../hud/hudpanelextension.h"
#include "../hud/hudskin.h"
#include "../intfac.h"

#include <algorithm>

STRUCTURE *ResearchController::highlightedFacility = nullptr;

void ResearchController::visitUiObjectRefs(const UiObjectRefVisitor &visit)
{
	visitUiObjectRef(highlightedFacility, visit);
}

void ResearchController::updateData()
{
	updateFacilitiesList();
	updateHighlighted();
	updateResearchOptionsList();
}

void ResearchController::updateFacilitiesList()
{
	facilities.clear();

	auto* intStrList = interfaceStructList();
	if (intStrList)
	{
		for (auto psStruct : *intStrList)
		{
			if (psStruct->pStructureType->type == REF_RESEARCH && psStruct->status == SS_BUILT && psStruct->died == 0)
			{
				facilities.push_back(psStruct);
			}
		}
	}

	std::reverse(facilities.begin(), facilities.end());
}

nonstd::optional<size_t> ResearchController::getHighlightedFacilityIndex()
{
	if (!getHighlightedObject())
	{
		return nonstd::nullopt;
	}

	auto found = std::find(facilities.begin(), facilities.end(), getHighlightedObject());

	return found == facilities.end() ? nonstd::nullopt : nonstd::optional<size_t>(found - facilities.begin());
}

void ResearchController::updateResearchOptionsList()
{
	stats.clear();

	auto highlightedIndex = getHighlightedFacilityIndex();
	auto research = highlightedIndex.has_value() ? (RESEARCH *)getObjectStatsAt(highlightedIndex.value()) : nullptr;
	auto researchIndex = research != nullptr ? nonstd::optional<UWORD>(research->index) : nonstd::nullopt;

	for (auto researchOption: fillResearchList(selectedPlayer, researchIndex, MAXRESEARCH))
	{
		stats.push_back(&asResearch[researchOption]);
	}

	std::sort(stats.begin(), stats.end(), [](const RESEARCH *a, const RESEARCH *b) {
		auto iconIdA = mapIconToRID(a->iconID);
		auto iconIdB = mapIconToRID(b->iconID);

		if (iconIdA != iconIdB)
		{
			return iconIdA < iconIdB;
		}

		return a->id < b->id;
	});
	statsChanged();
}

RESEARCH *ResearchController::getObjectStatsAt(size_t objectIndex) const
{
	auto facility = getObjectAt(objectIndex);
	if (facility == nullptr)
	{
		return nullptr;
	}
	if (facility->pFunctionality == nullptr)
	{
		return nullptr;
	}

	RESEARCH_FACILITY *psResearchFacility = &facility->pFunctionality->researchFacility;
	if (psResearchFacility == nullptr)
	{
		return nullptr;
	}

	if (psResearchFacility->psSubjectPending != nullptr && !IsResearchCompleted(&asPlayerResList[facility->player][psResearchFacility->psSubjectPending->index]))
	{
		return psResearchFacility->psSubjectPending;
	}

	return psResearchFacility->psSubject;
}

void ResearchController::refresh()
{
	updateData();

	if (objectsSize() == 0)
	{
		closeInterface();
	}
}

void ResearchController::clearData()
{
	facilities.clear();
	setHighlightedObject(nullptr, false);
	stats.clear();
	statsChanged();
}

bool startResearchAt(STRUCTURE *facility, RESEARCH &research, uint32_t player)
{
	ASSERT_OR_RETURN(false, player < MAX_PLAYERS, "invalid player: %" PRIu32 "", player);
	ASSERT_NOT_NULLPTR_OR_RETURN(false, facility);
	ASSERT_OR_RETURN(false, facility->pStructureType->type == REF_RESEARCH, "Not a research facility");
	auto psResFacilty = &facility->pFunctionality->researchFacility;

	if (psResFacilty->psSubject)
	{
		::cancelResearch(facility, ModeQueue);
	}
	else if (psResFacilty->psSubjectPending != nullptr)
	{
		// Displacing work that has not started yet. There is nothing to cancel,
		// since the order that would have started it is still queued and the one
		// sent below displaces it there, but the topic is still *marked* as pending
		// and now nothing is going to take care of it.
		ResetPendingResearchStatus(&asPlayerResList[player][psResFacilty->psSubjectPending->index]);
	}

	STRUCTURE *psLab = findResearchingFacilityByResearchIndex(player, research.ref - STAT_RESEARCH);
	if (psLab != nullptr)
	{
		::cancelResearch(psLab, ModeQueue); //Clear it out of this lab as we are now researching it in another.
	}

	// Say that we want to do research [sic].
	sendResearchStatus(facility, research.ref - STAT_RESEARCH, player, true, currentOrderSource());
	setStatusPendingStart(*psResFacilty, &research);  // Tell UI that we are going to research.

	//stop the button from flashing once a topic has been chosen
	stopReticuleButtonFlash(IDRET_RESEARCH);

	triggerEvent(TRIGGER_MENU_RESEARCH_SELECTED);
	return true;
}

void ResearchController::startResearch(RESEARCH &research)
{
	startResearchAt(getHighlightedObject(), research, selectedPlayer);
}

void ResearchController::setHighlightedObject(BASE_OBJECT *object, bool jumpToHighlightedStatsObject)
{
	if (object == nullptr)
	{
		highlightedFacility = nullptr;
		return;
	}

	auto facility = castStructure(object);
	ASSERT_NOT_NULLPTR_OR_RETURN(, facility);
	ASSERT_OR_RETURN(, facility->pStructureType->type == REF_RESEARCH, "Invalid facility pointer");
	queuedJumpToHighlightedStatsObject = queuedJumpToHighlightedStatsObject || jumpToHighlightedStatsObject;
	highlightedFacility = facility;
}

static nonstd::optional<HudIcon> researchHudIcon(UWORD imageId)
{
	switch (imageId)
	{
	case IMAGE_RES_DROIDTECH: return HudIcon::ResearchDroid;
	case IMAGE_RES_WEAPONTECH: return HudIcon::ResearchWeapon;
	case IMAGE_RES_CYBORGTECH: return HudIcon::ResearchCyborg;
	case IMAGE_RES_SYSTEMTECH: return HudIcon::ResearchSensor;
	case IMAGE_RES_COMPUTERTECH: return HudIcon::ResearchComputer;
	case IMAGE_RES_POWERTECH: return HudIcon::ResearchPower;
	case IMAGE_RES_DEFENCE: return HudIcon::ResearchDefense;
	case IMAGE_RES_STRUCTURETECH: return HudIcon::ResearchStructure;
	case IMAGE_RES_GRPUPG: return HudIcon::Upgrade;
	case IMAGE_RES_GRPDAM: return HudIcon::Damage;
	case IMAGE_RES_GRPACC: return HudIcon::Accuracy;
	case IMAGE_RES_GRPROF: return HudIcon::RateOfFire;
	case IMAGE_RES_GRPREP: return HudIcon::Repair;
	default: return nonstd::nullopt;
	}
}

class AllyResearchsIcons
{
private:
	static const size_t MAX_ALLY_ICONS = 4;
	std::shared_ptr<W_LABEL> allyIcons[MAX_ALLY_ICONS];

public:
	void initialize(WIDGET &parent)
	{
		for (auto i = 0; i < MAX_ALLY_ICONS; i++)
		{
			auto init = W_LABINIT();
			init.width = iV_GetImageWidth(IntImages, IMAGE_ALLY_RESEARCH);
			init.height = iV_GetImageHeight(IntImages, IMAGE_ALLY_RESEARCH);
			init.x = STAT_BUTWIDTH  - (init.width + 2) * i - init.width - 2;
			init.y = STAT_BUTHEIGHT - init.height - 3 - STAT_PROGBARHEIGHT;
			init.pDisplay = AllyResearchsIcons::displayAllyIcon;
			parent.attach(allyIcons[i] = std::make_shared<W_LABEL>(&init));
		}
	}

	static void displayAllyIcon(WIDGET *widget, UDWORD xOffset, UDWORD yOffset)
	{
		auto *label = (W_LABEL *)widget;
		auto x = label->x() + xOffset;
		auto y = label->y() + yOffset;

		const PIELIGHT teamColor = pal_GetTeamColour(label->UserData);
		if (!currentHudSkin().drawHudIcon(HudIcon::AllyResearch, WzRect(x, y, label->width(), label->height()), teamColor))
		{
			iV_DrawImageTc(IntImages, IMAGE_ALLY_RESEARCH, IMAGE_ALLY_RESEARCH_TC, x, y, teamColor);
		}
	}

	void hide()
	{
		for (const auto &icon: allyIcons)
		{
			icon->hide();
		}
	}

	void update(const std::vector<AllyResearch> &allyResearches)
	{
		for (auto i = 0; i < MAX_ALLY_ICONS && i < allyResearches.size(); i++)
		{
			allyIcons[i]->UserData = getPlayerColour(allyResearches[i].player);
			allyIcons[i]->setTip(getPlayerName(allyResearches[i].player));
			allyIcons[i]->show();
		}
	}

	void setTop(int y)
	{
		for (auto icon: allyIcons)
		{
			icon->move(icon->x(), y);
		}
	}
};

class ResearchObjectButton : public ObjectButton
{
private:
	typedef ObjectButton BaseWidget;

protected:
	ResearchObjectButton (): BaseWidget() {}

public:
	static std::shared_ptr<ResearchObjectButton> make(const std::shared_ptr<ResearchController> &controller, size_t objectIndex)
	{
		class make_shared_enabler: public ResearchObjectButton {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->initialize();
		widget->controller = controller;
		widget->objectIndex = objectIndex;
		return widget;
	}

private:
	void initialize()
	{
		if (bMultiPlayer)
		{
			allyResearchIcons.initialize(*this);
			allyResearchIcons.setTop(10);
		}
	}

protected:
	void jump() override
	{
		if (!offWorldKeepLists)
		{
			BaseWidget::jump();
		}
	}

	void clickPrimary() override
	{
		controller->clearStructureSelection();
		controller->selectObject(controller->getObjectAt(objectIndex), false);
		jump();
		BaseStatsController::scheduleDisplayStatsForm(controller);
	}

	void display(int xOffset, int yOffset) override
	{
		updateLayout();
		auto facility = controller->getObjectAt(objectIndex);
		ASSERT_NOT_NULLPTR_OR_RETURN(, facility);
		if (isDead(facility))
		{
			ASSERT_FAILURE(!isDead(facility), "!isDead(facility)", AT_MACRO, __FUNCTION__, "Facility is dead");
			// ensure the backing information is refreshed before the next draw
			intRefreshScreen();
			return;
		}
		displayIMD(AtlasImage(), ImdObject::Structure(facility), xOffset, yOffset);
		displayIfHighlight(xOffset, yOffset);
	}

	void updateLayout() override
	{
		BaseWidget::updateLayout();

		if (bMultiPlayer)
		{
			updateAllyStatus();
		}
	}

	void updateAllyStatus()
	{
		allyResearchIcons.hide();

		auto research = controller->getObjectStatsAt(objectIndex);
		if (research == nullptr)
		{
			return;
		}

		const std::vector<AllyResearch> &allyResearches = listAllyResearch(research->ref);
		if (allyResearches.empty())
		{
			return;
		}

		allyResearchIcons.update(allyResearches);
	}

	std::string getTip() override
	{
		auto facility = controller->getObjectAt(objectIndex);
		ASSERT_NOT_NULLPTR_OR_RETURN("", facility);
		return getLocalizedStatsName(facility->pStructureType);
	}

	ResearchController &getController() const override
	{
		return *controller.get();
	}

private:
	std::shared_ptr<ResearchController> controller;
	AllyResearchsIcons allyResearchIcons;
};

class ResearchStatsButton: public StatsButton
{
private:
	typedef	StatsButton BaseWidget;
	using BaseWidget::BaseWidget;

public:
	static std::shared_ptr<ResearchStatsButton> make(const std::shared_ptr<ResearchController> &controller, size_t objectIndex)
	{
		class make_shared_enabler: public ResearchStatsButton {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->controller = controller;
		widget->objectIndex = objectIndex;
		widget->initialize();
		return widget;
	}

protected:
	void display(int xOffset, int yOffset) override
	{
		updateLayout();

		auto facility = controller->getObjectAt(objectIndex);
		auto research = controller->getObjectStatsAt(objectIndex);
		auto researchPending = facility && structureIsResearchingPending(facility);
		auto objectImage = researchPending && research ? getResearchObjectImage(research) : ImdObject::Component(nullptr);

		displayIMD(AtlasImage(), objectImage, xOffset, yOffset);

		if (researchPending && StructureIsOnHoldPending(facility))
		{
			currentHudSkin().drawFancyButtonOnHold(hudLook(xOffset, yOffset));
		}
		else
		{
			displayIfHighlight(xOffset, yOffset);
		}
		hudDrawJobBadges(facility, xOffset + x(), yOffset + y(), height());
	}

	void updateLayout() override
	{
		BaseWidget::updateLayout();
		updateProgressBar();
	}

private:
	RESEARCH *getStats() override
	{
		return controller->getObjectStatsAt(objectIndex);
	}

	void initialize()
	{
		addProgressBar();
	}

	void updateProgressBar()
	{
		progressBar->hide();
		auto facility = controller->getObjectAt(objectIndex);
		ASSERT_NOT_NULLPTR_OR_RETURN(, facility);

		auto research = StructureGetResearch(facility);
		if (research == nullptr)
		{
			return;
		}
		if (research->psSubject == nullptr)
		{
			return;
		}

		ASSERT_OR_RETURN(, selectedPlayer < MAX_PLAYERS, "invalid player: %" PRIu32 "", selectedPlayer);
		auto& playerResList = asPlayerResList[selectedPlayer];
		ASSERT_OR_RETURN(, research->psSubject->index < playerResList.size(), "Invalid index");
		auto currentPoints = playerResList[research->psSubject->index].currentPoints;
		if (currentPoints != 0)
		{
			int researchRate = research->timeStartHold == 0 ? getBuildingResearchPoints(facility) : 0;
			formatTime(progressBar.get(), currentPoints, research->psSubject->researchPoints, researchRate, _("Research Progress"));
		}
		else
		{
			// Not yet started production.
			int neededPower = checkPowerRequest(facility);
			int powerToBuild = research->psSubject != nullptr ? research->psSubject->researchPower : 0;
			formatPower(progressBar.get(), neededPower, powerToBuild);
		}
	}

	bool isHighlighted() const override
	{
		auto facility = controller->getObjectAt(objectIndex);
		return facility && (facility->selected || facility == controller->getHighlightedObject());
	}

	void clickPrimary() override
	{
		auto facility = controller->getObjectAt(objectIndex);
		ASSERT_NOT_NULLPTR_OR_RETURN(, facility);

		//might need to cancel the hold on research facility
		releaseResearch(facility, ModeQueue);
		controller->clearStructureSelection();
		controller->selectObject(facility, true);
		BaseStatsController::scheduleDisplayStatsForm(controller);
		controller->refresh();
	}

	std::vector<HudDetailAction> hudSecondaryActions() override
	{
		auto facility = controller->getObjectAt(objectIndex);
		if (facility == nullptr || !structureIsResearchingPending(facility))
		{
			return {};
		}
		// (as the right-click: a first one puts it on hold, the next cancels it)
		if (StructureIsOnHoldPending(facility))
		{
			return {secondaryAction(_("Cancel research"), "never", true)};
		}
		return {secondaryAction(_("Pause research"), "replay-pause")};
	}

	void clickSecondary(bool synthesizedFromHold) override
	{
		auto facility = controller->getObjectAt(objectIndex);
		ASSERT_NOT_NULLPTR_OR_RETURN(, facility);
		controller->clearStructureSelection();
		controller->requestResearchCancellation(facility);
		controller->setHighlightedObject(facility, true);
		BaseStatsController::scheduleDisplayStatsForm(controller);
		controller->refresh();
	}

	std::shared_ptr<ResearchController> controller;
	size_t objectIndex;
};

class ResearchOptionButton: public StatsFormButton
{
private:
	typedef StatsFormButton BaseWidget;
	using BaseWidget::BaseWidget;
	static const size_t MAX_ALLY_ICONS = 4;

public:
	static std::shared_ptr<ResearchOptionButton> make(const std::shared_ptr<ResearchController> &controller, size_t researchOptionIndex)
	{
		class make_shared_enabler: public ResearchOptionButton {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->controller = controller;
		widget->researchOptionIndex = researchOptionIndex;
		widget->initialize();
		return widget;
	}

private:
	RESEARCH *getStats() override
	{
		return controller->getStatsAt(researchOptionIndex);
	}

	std::shared_ptr<WIDGET> makeHudDetail() override
	{
		return hudResearchDetail(getStats());
	}

	void initialize()
	{
		addCostBar();

		if (bMultiPlayer)
		{
			addProgressBar();
			allyResearchIcons.initialize(*this);
			progressBar->move(STAT_TIMEBARX, STAT_TIMEBARY);
			progressBar->setTip(_("Ally progress"));
		}
	}

	void display(int xOffset, int yOffset) override
	{
		updateLayout();

		auto research = getStats();
		ASSERT_NOT_NULLPTR_OR_RETURN(, research);

		auto &skin = currentHudSkin();
		auto object = getResearchObjectImage(research);
		// The skin's icons go over the model, so a button without one keeps its image
		auto categoryIcon = skin.drawsIcons() && !object.empty() ? researchHudIcon(research->iconID) : nonstd::nullopt;
		auto researchIcon = research->iconID != NO_RESEARCH_ICON && !categoryIcon ? AtlasImage(IntImages, research->iconID) : AtlasImage();
		displayIMD(researchIcon, object, xOffset, yOffset);

		const int buttonX = xOffset + x();
		const int buttonY = yOffset + y();
		if (categoryIcon && !skin.drawHudIcon(*categoryIcon, WzRect(buttonX + 4, buttonY + 4, 14, 14)))
		{
			iV_DrawImage(IntImages, research->iconID, buttonX, buttonY);
		}
		if (research->subGroup != NO_RESEARCH_ICON)
		{
			auto subgroupIcon = skin.drawsIcons() ? researchHudIcon(research->subGroup) : nonstd::nullopt;
			if (!subgroupIcon || !skin.drawHudIcon(*subgroupIcon, WzRect(buttonX + width() - 16, buttonY + 4, 12, 12)))
			{
				iV_DrawImage(IntImages, research->subGroup, buttonX + STAT_BUTWIDTH - 16, buttonY + 3);
			}
		}

		displayIfHighlight(xOffset, yOffset);
	}

	bool isHighlighted() const override
	{
		return controller->isHighlightedObjectStats(researchOptionIndex);
	}

	void updateLayout() override
	{
		BaseWidget::updateLayout();
		auto research = getStats();

		updateCostBar(research);

		if (bMultiPlayer)
		{
			updateAllyStatus(research);
		}

		if (isMouseOverWidget())
		{
			intSetShadowPower(getCost());
		}
	}

	void updateCostBar(RESEARCH *stat)
	{
		costBar->majorSize = std::min(100, (int32_t)(getCost() / POWERPOINTS_DROIDDIV));
		tintCostBar();
	}

	void updateAllyStatus(RESEARCH *research)
	{
		costBar->move(STAT_TIMEBARX, STAT_TIMEBARY);
		progressBar->hide();
		allyResearchIcons.hide();

		if (research == nullptr)
		{
			return;
		}

		const std::vector<AllyResearch> &allyResearches = listAllyResearch(research->ref);
		if (allyResearches.empty())
		{
			return;
		}

		intDisplayUpdateAllyBar(progressBar.get(), *research, allyResearches);

		allyResearchIcons.update(allyResearches);

		costBar->move(STAT_TIMEBARX, STAT_TIMEBARY - STAT_PROGBARHEIGHT - 2);
		progressBar->show();
	}

	uint32_t getCost() override
	{
		auto research = getStats();
		return research ? research->researchPower : 0;
	}

	void clickPrimary() override
	{
		auto clickedStats = controller->getStatsAt(researchOptionIndex);
		ASSERT_NOT_NULLPTR_OR_RETURN(, clickedStats);
		if (controller->isHighlightedObjectStats(researchOptionIndex))
		{
			controller->cancelResearch(controller->getHighlightedObject());
		}
		else
		{
			controller->startResearch(*clickedStats);
		}
		widgScheduleTask([]() {
			intRemoveStats();
		});
	}

	std::string getTip() override
	{
		WzString costString = WzString::format(_("Cost: %u"), getCost());
		auto stats = getStats();
		WzString tipString = (stats == nullptr) ? "" : getLocalizedStatsName(stats);
		if (stats && !stats->category.isEmpty())
		{
			tipString.append(astringf("\n(%s %u/%u)", stats->category.toUtf8().c_str(), static_cast<unsigned>(stats->categoryProgress), static_cast<unsigned>(stats->categoryMax)).c_str());
		}
		tipString.append("\n");
		tipString.append(costString);

		auto facility = controller->getHighlightedObject();
		if (stats && facility && selectedPlayer < MAX_PLAYERS)
		{
			auto& playerResList = asPlayerResList[selectedPlayer];
			if (stats->index < playerResList.size())
			{
				uint32_t currentPoints = playerResList[stats->index].currentPoints;
				uint32_t totalPoints = stats->researchPoints;
				int researchRate = getBuildingResearchPoints(facility);
				if (researchRate > 0)
				{
					uint32_t timeToBuild = (totalPoints - currentPoints) / static_cast<uint32_t>(researchRate);
					char timeText[20];
					ssprintf(timeText, "%u:%02u", timeToBuild / 60, timeToBuild % 60);
					tipString.append(" (");
					tipString.append(timeText);
					tipString.append(")");
				}
			}
		}

		return tipString.toUtf8();
	}

	std::shared_ptr<ResearchController> controller;
	size_t researchOptionIndex;
	AllyResearchsIcons allyResearchIcons;
};

// The stats form already leaves STAT_TABFORMY clear above its list, which is where
// its close button sits, so the button below shares that row.
static constexpr int32_t RESEARCH_HEADER_PAD = 3;
static constexpr int32_t RESEARCH_HEADER_BUTTON_HEIGHT = 14;
static constexpr int32_t RESEARCH_COMPACT_VIEW_TREE_WIDTH = 70;
static constexpr int32_t RESEARCH_HEADER_ROW_X = 4;
/// View Tree's width when it shows the research tree's icon
static constexpr int32_t RESEARCH_VIEW_TREE_ICON_WIDTH = 32;
static const char *const RESEARCH_VIEW_TREE_ICON = "research-tree";
static constexpr int32_t RESEARCH_COMPACT_HEADER_HEIGHT = 13;
static const PIELIGHT RESEARCH_HEADER_FILL = pal_RGBA(47, 51, 87, 255);
static const PIELIGHT RESEARCH_HEADER_FILL_OVER = pal_RGBA(72, 78, 125, 255);
static const PIELIGHT RESEARCH_HEADER_BORDER = pal_RGBA(89, 90, 144, 255);

class WzResearchHeaderButton: public W_BUTTON
{
public:
	static std::shared_ptr<WzResearchHeaderButton> make(const WzString& text, const std::string& tip)
	{
		class make_shared_enabler: public WzResearchHeaderButton {};
		auto button = std::make_shared<make_shared_enabler>();
		button->m_string = text;
		button->m_text.setText(text, FONT);
		button->setTip(tip);
		return button;
	}

	/// Shown instead of the text, in every skin, when there's such an icon (empty: the text)
	void setIcon(const std::string &iconName)
	{
		m_icon = iconName;
	}

	void display(int xOffset, int yOffset) override
	{
		const float x0 = static_cast<float>(xOffset + x());
		const float y0 = static_cast<float>(yOffset + y());
		const bool down = (getState() & (WBUT_DOWN | WBUT_CLICKLOCK)) != 0;
		const bool over = (getState() & WBUT_HIGHLIGHT) != 0;

		PIELIGHT ink = (down || over) ? WZCOL_TEXT_BRIGHT : WZCOL_FORM_TEXT;
		if (auto skinned = currentHudSkin().drawHeaderButton(WzRect(xOffset + x(), yOffset + y(), width(), height()), over, down))
		{
			ink = *skinned;
		}
		else
		{
			const PIELIGHT fill = down ? WZCOL_MENU_SCORE_BUILT
				: (over ? RESEARCH_HEADER_FILL_OVER : RESEARCH_HEADER_FILL);
			const PIELIGHT border = (down || over) ? WZCOL_TEXT_BRIGHT : RESEARCH_HEADER_BORDER;
			pie_DrawRoundedBox(x0, y0, x0 + static_cast<float>(width()), y0 + static_cast<float>(height()),
			                   fill, 2.f, border, 1.f);
		}

		if (!m_icon.empty())
		{
			const int size = std::max(8, height() - 2);
			const WzRect iconRect(xOffset + x() + (width() - size) / 2, yOffset + y() + (height() - size) / 2, size, size);
			if (currentHudSkin().drawNamedIcon(m_icon, iconRect, ink) || hudDrawIconFile(m_icon, iconRect, ink))
			{
				return;
			}
		}
		fitTo(width() - PAD_X * 2);
		const float baseline = y0 + (static_cast<float>(height()) - m_text.lineSize()) / 2.f - m_text.aboveBase();
		if (!m_cut && centeredOnInk)
		{
			m_text.renderCenteredOnInk(WzRect(xOffset + x(), yOffset + y(), width(), height()), ink, &m_text);
			return;
		}
		if (!m_cut)
		{
			// Centered when it fits
			m_text.render(x0 + (static_cast<float>(width()) - static_cast<float>(m_text.width())) / 2.f, baseline, ink);
			return;
		}
		m_text.render(x0 + PAD_X, baseline, ink);
	}

private:
	// Smaller until it fits, then cut
	void fitTo(int room)
	{
		if (m_fittedTo == room)
		{
			return;
		}
		m_fittedTo = room;
		iV_fonts font = FONT;
		m_text.setText(m_string, font, room);
		while (m_text.fit().truncated)
		{
			const auto smaller = iV_ShrinkFont(font);
			if (!smaller.has_value())
			{
				break;
			}
			font = smaller.value();
			m_text.setText(m_string, font, room);
		}
		m_cut = m_text.fit().truncated;
	}

public:
	/// Its text centered on its drawn pixels (in a compact header, as tall as the buttons beside it)
	bool centeredOnInk = false;

private:
	static constexpr iV_fonts FONT = font_small;
	static constexpr int PAD_X = 4;

	WzString m_string;
	WzText m_text;
	std::string m_icon;
	int m_fittedTo = -1;
	bool m_cut = false;
};

class ResearchObjectsForm: public ObjectsForm
{
private:
	typedef ObjectsForm BaseWidget;
	using BaseWidget::BaseWidget;

public:
	static std::shared_ptr<ResearchObjectsForm> make(const std::shared_ptr<ResearchController> &controller)
	{
		class make_shared_enabler: public ResearchObjectsForm {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->controller = controller;
		widget->initialize();
		return widget;
	}

	std::shared_ptr<StatsButton> makeStatsButton(size_t buttonIndex) const override
	{
		return ResearchStatsButton::make(controller, buttonIndex);
	}

	std::shared_ptr<ObjectButton> makeObjectButton(size_t buttonIndex) const override
	{
		return ResearchObjectButton::make(controller, buttonIndex);
	}

protected:
	ResearchController &getController() const override
	{
		return *controller.get();
	}

private:
	std::shared_ptr<ResearchController> controller;
};

class ResearchStatsForm: public ObjectStatsForm
{
private:
	typedef ObjectStatsForm BaseWidget;
	using BaseWidget::BaseWidget;

public:
	static std::shared_ptr<ResearchStatsForm> make(const std::shared_ptr<ResearchController> &controller)
	{
		class make_shared_enabler: public ResearchStatsForm {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->controller = controller;
		widget->initialize();
		return widget;
	}

	std::shared_ptr<StatsFormButton> makeOptionButton(size_t buttonIndex) const override
	{
		return ResearchOptionButton::make(controller, buttonIndex);
	}

protected:
	ResearchController &getController() const override
	{
		return *controller.get();
	}

	void initialize() override
	{
		BaseWidget::initialize();
		addViewTreeButton();
	}

	WzRect layoutCompactHeader(int drop, int grow, bool besidePages) override
	{
		// The icon when sharing the row with the page control or the panel filters' button
		const bool filtersInRow = headerFiltersLeft().has_value();
		const bool icon = (besidePages || filtersInRow) && hudHasIconFile(RESEARCH_VIEW_TREE_ICON);
		viewTreeButton->setIcon(icon ? RESEARCH_VIEW_TREE_ICON : std::string());
		if (!besidePages && !hudCompactLayout())
		{
			// On its own row, across the top
			const int right = STAT_WIDTH - CLOSE_WIDTH - grow - RESEARCH_HEADER_PAD;
			const int width = icon ? RESEARCH_VIEW_TREE_ICON_WIDTH + grow : right - RESEARCH_HEADER_PAD;
			viewTreeButton->setGeometry(RESEARCH_HEADER_PAD, (STAT_TABFORMY - RESEARCH_HEADER_BUTTON_HEIGHT) / 2 - grow,
			                            std::max(10, width), RESEARCH_HEADER_BUTTON_HEIGHT + grow);
			hudSetMovedPanelControl(viewTreeButton);
			return viewTreeButton->geometry();
		}
		// As tall as the other panels' header buttons
		const int width = icon ? RESEARCH_VIEW_TREE_ICON_WIDTH + grow : RESEARCH_COMPACT_VIEW_TREE_WIDTH;
		viewTreeButton->setGeometry(RESEARCH_HEADER_ROW_X, STAT_SLDY + drop - grow, width, RESEARCH_COMPACT_HEADER_HEIGHT + grow);
		viewTreeButton->centeredOnInk = true;
		hudSetMovedPanelControl(viewTreeButton);
		return viewTreeButton->geometry();
	}

	std::vector<HudHeaderMenuEntry> headerMenuEntries() override
	{
		HudHeaderMenuEntry viewTree;
		viewTree.button = viewTreeButton;
		viewTree.label = WzString::fromUtf8(_("View Tree"));
		viewTree.noIcon = true;
		viewTree.closesMenu = true;
		return {viewTree};
	}

private:
	// Across the top, up to the close button in the corner
	void addViewTreeButton()
	{
		auto button = WzResearchHeaderButton::make(WzString::fromUtf8(_("View Tree")),
		                                           _("Open the research tree"));
		attach(button);
		viewTreeButton = button;
		const int right = STAT_WIDTH - CLOSE_WIDTH - RESEARCH_HEADER_PAD;
		button->setGeometry(RESEARCH_HEADER_PAD, (STAT_TABFORMY - RESEARCH_HEADER_BUTTON_HEIGHT) / 2,
		                    std::max(10, right - RESEARCH_HEADER_PAD), RESEARCH_HEADER_BUTTON_HEIGHT);
		button->addOnClickHandler([](W_BUTTON&) {
			widgScheduleTask([]() {
				toggleResearchTreeScreen();
			});
		});
	}

	std::shared_ptr<ResearchController> controller;
	std::shared_ptr<WzResearchHeaderButton> viewTreeButton;
};

bool ResearchController::showInterface()
{
	updateData();
	if (facilities.empty())
	{
		return false;
	}

	auto objectsForm = ResearchObjectsForm::make(shared_from_this());
	objectsForm->addHudExtension();
	psWScreen->psForm->attach(objectsForm);
	displayStatsForm();
	triggerEvent(TRIGGER_MENU_RESEARCH_UP);
	return true;
}

std::shared_ptr<StatsForm> ResearchController::makeStatsForm()
{
	return ResearchStatsForm::make(shared_from_this());
}

void ResearchController::cancelResearch(STRUCTURE *facility)
{
	::cancelResearch(facility, ModeQueue);
}

void ResearchController::requestResearchCancellation(STRUCTURE *facility)
{
	if (!structureIsResearchingPending(facility))
	{
		return;
	}

	if (!StructureIsOnHoldPending(facility))
	{
		holdResearch(facility, ModeQueue);
		return;
	}

	cancelResearch(facility);
	audio_PlayTrack(ID_SOUND_WINDOWCLOSE);
}

ImdObject getResearchObjectImage(RESEARCH *research)
{
	BASE_STATS *psResGraphic = research->psStat;

	if (!psResGraphic)
	{
		// no Stat for this research topic so just use the graphic provided
		// if Object != NULL the there must be a IMD so set the object to
		// equal the Research stat
		if (research->pIMD != nullptr)
		{
			return ImdObject::Research(research);
		}

		return ImdObject();
	}

	// we have a Stat associated with this research topic
	if (StatIsStructure(psResGraphic))
	{
		// overwrite the Object pointer
		return ImdObject::StructureStat(psResGraphic);
	}

	auto compID = StatIsComponent(psResGraphic);
	if (compID != COMP_NUMCOMPONENTS)
	{
		return ImdObject::Component(psResGraphic);
	}

	ASSERT(false, "Invalid Stat for research button");
	return ImdObject::Research(nullptr);
}
