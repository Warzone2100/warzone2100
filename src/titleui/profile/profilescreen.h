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

#ifndef __INCLUDED_SRC_TITLEUI_PROFILE_PROFILESCREEN_H__
#define __INCLUDED_SRC_TITLEUI_PROFILE_PROFILESCREEN_H__

/**
 * The profile screens, each a name and summary column beside a pane:
 *
 * - Setup: a new player's first visit to Skirmish, Challenges or Multiplayer. New identities in batches of twelve,
 *   each shown as its mark (pins keep marks across batches), the player's name, and Restore from a backup.
 * - Welcome: a player whose profile came from an earlier version sees that their player ID changed and the mark of
 *   the new ID, and keeps it or chooses another look (ChooseLook).
 * - ChooseLook: the profile's ML-DSA key made again in batches, each a new ID and mark that carries on from the old
 *   ID. The profile is rewritten under the chosen one, which confirms it.
 * - Your profile: the name, the mark, the stats and recent games, Copy player ID, and Back up and Restore.
 * - Restore: a backup chosen in the system's dialog or dropped on the window is checked and previewed. Nothing
 *   changes until Restore this profile.
 *
 * Identities offered but not chosen are never saved.
 */

#include "src/titleui/campaign/playwidgets.h"

#include "src/profiles.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class LobbyTextField;
class MenuButton;
class MenuFadeScrollList;
class MenuFlowRow;
class MenuScreenFrame;
class ProfileDropZone;
class ProfileHero;
class ProfileMarkGrid;
class ProfileMarkTile;
class ProfilePaneHeader;
class ProfileSummaryCard;

enum class ProfileScreenMode : uint8_t
{
	Setup,
	Welcome,
	ChooseLook,
	YourProfile,
	Restore,
};

class ProfileScreen : public WIDGET
{
public:
	typedef std::function<void ()> OnEvent;
	/// \p onDone runs once the player has a profile they confirmed (Setup, Welcome) or leaves Your profile with Done
	static std::shared_ptr<MenuScreenFrame> makeScreen(ProfileScreenMode mode, const std::vector<WzString> &crumbs, const OnEvent &onBack, const OnEvent &onDone);
	static std::shared_ptr<ProfileScreen> fromScreen(const std::shared_ptr<MenuScreenFrame> &frame);
	~ProfileScreen() override;

	ProfileScreenMode mode() const { return currentMode; }
	void setMode(ProfileScreenMode mode);
	void goBack();

	// The pickers (Setup, ChooseLook)
	void newBatch();
	void selectTile(size_t index);
	void togglePin(size_t index);
	size_t tileCount() const;
	/// Reads a backup and shows its preview (or what's wrong with it) on the Restore screen
	void openBackup(const std::string &path);

	// For tests
	std::vector<PlayPart> describe() const;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void displayRecursive(WidgetGraphicsContext const &context) override;
	void geometryChanged() override;

private:
	struct Candidate
	{
		Identity identity;
		bool pinned = false;
	};

	void build();
	void buildLeft();
	void buildRight();
	void buildActions();
	void layOut();
	void updateSummary();
	void updateHeaderNote();
	void updateNameNote();
	void fillCandidates();
	void chooseBackup();
	void saveName();
	void finishSetup();
	void keepMark();
	void useLook();
	void restoreBackup();
	void backUp();
	void copyPlayerId();
	void finish();
	std::shared_ptr<ProfileMarkTile> makeTile(size_t index);
	IdentityId shownId() const;
	bool picking() const;
	std::string typedName() const;

	std::weak_ptr<MenuScreenFrame> frame;
	std::vector<WzString> crumbs;
	OnEvent onBack;
	OnEvent onDone;
	ProfileScreenMode currentMode = ProfileScreenMode::Setup;
	ProfileScreenMode restoreReturn = ProfileScreenMode::Setup;

	// the identities Setup and ChooseLook offer (ChooseLook's first is the profile's own)
	std::vector<Candidate> candidates;
	size_t chosenCandidate = 0;
	// Restore's backup
	nonstd::optional<Profile> backup;
	bool backupStatsUnreadable = false;
	std::string backupFileName;
	int64_t backupModified = 0;
	std::string backupFolder;
	WzString backupErrorLead;
	WzString backupError;
	std::string typedNameKept;
	std::string summaryName;

	std::shared_ptr<MenuFadeScrollList> leftList;
	std::shared_ptr<MenuFadeScrollList> rightList;
	std::shared_ptr<LobbyTextField> nameField;
	std::shared_ptr<MenuButton> saveNameButton;
	std::shared_ptr<MenuParagraph> nameNote; ///< what a name is for, or why the typed one can't be used
	std::shared_ptr<ProfileSummaryCard> summary;
	std::shared_ptr<MenuFlowRow> profileButtons;
	std::shared_ptr<MenuButton> copyButton;
	std::shared_ptr<MenuButton> backUpButton;
	std::shared_ptr<ProfilePaneHeader> paneHeader;
	std::shared_ptr<MenuButton> newBatchButton;
	std::shared_ptr<ProfileMarkGrid> grid;
	std::shared_ptr<ProfileHero> hero;
	std::shared_ptr<ProfileDropZone> dropZone;
	std::shared_ptr<MenuKeyHints> keyHints;
	std::shared_ptr<MenuButton> primaryButton;
	std::shared_ptr<MenuButton> secondaryButton;
	std::shared_ptr<MenuButton> restoreLink;
	WzRect paneRect;
	uint32_t buttonNoteUntil = 0;
	bool heroFingerprintShown = false;
	bool actionsCompact = false;
	bool actionsBuilt = false;
	bool focusNameOnOpen = false; ///< the name field starts editing once laid out (the setup)
	bool rebuildScheduled = false;
};

/// The profile screens on their own widget screen. Done (or a profile set up) runs \p onDone with the screen that
/// opened them current, so what it opens goes back there
class WzProfileTitleUI : public WzPlayTitleUI
{
public:
	WzProfileTitleUI(std::shared_ptr<WzTitleUI> parent, ProfileScreenMode mode, const std::vector<WzString> &crumbs, const std::function<void ()> &onDone);
	std::shared_ptr<ProfileScreen> getProfileScreen() const { return ProfileScreen::fromScreen(getFrame()); }

protected:
	std::shared_ptr<MenuScreenFrame> makeFrame() override;
	const char *activityName() const override { return "Profile"; }

private:
	std::shared_ptr<WzTitleUI> parentUI;
	ProfileScreenMode startMode;
	std::vector<WzString> startCrumbs;
	std::function<void ()> onDone;
};

/// Runs \p then once the player has a profile: first the setup screen if there's none, or the welcome screen for a
/// profile that isn't confirmed yet
void profileRequireThen(const std::function<void ()> &then);
/// Opens Your profile over the current screen
void profileOpenYourProfile(const std::vector<WzString> &crumbs);

#endif // __INCLUDED_SRC_TITLEUI_PROFILE_PROFILESCREEN_H__
