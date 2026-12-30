/*
	This file is part of Warzone 2100.
	Copyright (C) 2011-2021  Warzone 2100 Project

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

#ifndef TEMPLATE_H
#define TEMPLATE_H

#include "lib/framework/wzconfig.h"
#include "droiddef.h"
#include <memory>
#include <functional>

extern bool allowDesign;
extern bool includeRedundantDesigns;
extern bool playerBuiltHQ;

bool designableTemplate(const DROID_TEMPLATE *psTempl, int player, bool quiet = false);

/// True if both templates have the same droid type, parts and weapons (the name is not compared)
bool templatesHaveSameComponents(const DROID_TEMPLATE &a, const DROID_TEMPLATE &b);

/// Maximum length of a template name, in UTF-8 bytes
constexpr size_t MAX_TEMPLATE_NAME_LENGTH = MAX_STR_LENGTH - 1;

/// Shortens a name to at most MAX_TEMPLATE_NAME_LENGTH bytes, without splitting a character. Returns true if it was shortened.
bool truncateTemplateName(WzString &name);

bool initTemplates();
/// Load the local player's template store without adding its designs to the game: for a GameState load, whose
/// templates are the saved game's. Designs made afterwards are still stored.
bool initTemplateStore();

/// Refill the UI template list (localTemplates) from droidTemplates[player]
/// NOTE: this invalidates every pointer into localTemplates, so it is only safe before any UI or pending production order exists
void rebuildLocalTemplates(unsigned player);

/// Take ownership of template given by pointer.
/// Returns a new usable DROID_TEMPLATE *
DROID_TEMPLATE* addTemplate(int player, std::unique_ptr<DROID_TEMPLATE> psTemplate);

/// Make a duplicate of template given by pointer and store it. Then return pointer to copy.
DROID_TEMPLATE *copyTemplate(int player, DROID_TEMPLATE *psTemplate);

void enumerateTemplates(int player, const std::function<bool (DROID_TEMPLATE* psTemplate)>& func);
DROID_TEMPLATE* findPlayerTemplateById(int player, UDWORD templateId);

/// Keep a template that is no longer in the player's template list alive (like the template addTemplate() replaces),
/// for factories and production runs that still refer to it. Used when restoring a saved game.
DROID_TEMPLATE *addReplacedTemplate(int player, std::unique_ptr<DROID_TEMPLATE> psTemplate);
size_t templateCount(int player);

void clearTemplates(int player);
bool shutdownTemplates();
bool storeTemplates();

/// Add or replace a design in the cross-match design store
void templateStoreUpsert(const DROID_TEMPLATE &psTemplate);
/// Remove a design, given the entry saveTemplateCommon produced for it before it was edited or deleted
void templateStoreRemove(const nlohmann::json &entry);
/// True if the entry describes the same design as the template (an in-place edit changes this)
bool templateStoreEntryMatches(const nlohmann::json &entry, const DROID_TEMPLATE &psTemplate);

bool loadDroidTemplates(const char *filename);

/// return whether a template is for an IDF droid
bool templateIsIDF(const DROID_TEMPLATE *psTemplate);

/// Fills the list with Templates that can be manufactured in the Factory - based on size
std::vector<DROID_TEMPLATE *> fillTemplateList(STRUCTURE *psFactory);

/* gets a template from its name - relies on the name being unique */
const DROID_TEMPLATE *getTemplateFromTranslatedNameNoPlayer(char const *pName);

/*getTemplateFromMultiPlayerID gets template for unique ID  searching all lists */
DROID_TEMPLATE *getTemplateFromMultiPlayerID(UDWORD multiPlayerID);

/// Have we researched the components of this template?
bool researchedTemplate(const DROID_TEMPLATE *psCurr, int player, bool allowRedundant = false, bool verbose = false);

void listTemplates();

nlohmann::json saveTemplateCommon(const DROID_TEMPLATE *psCurr);
/// saveTemplateCommon(), plus the non-turret repair, ECM and sensor parts that it leaves out
nlohmann::json saveTemplateWithDefaultParts(const DROID_TEMPLATE *psCurr);
bool loadTemplateCommon(WzConfig &ini, DROID_TEMPLATE &outputTemplate);
bool loadTemplateCommon(const nlohmann::json& obj, DROID_TEMPLATE &outputTemplate);

void checkPlayerBuiltHQ(const STRUCTURE *psStruct);

#endif // TEMPLATE_H
