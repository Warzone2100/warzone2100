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

#include "profilescreen.h"
#include "knownplayersdialog.h"
#include "profilewidgets.h"

#include "lib/framework/gamepad_input.h"
#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/displayname.h"
#include "lib/widget/widget.h"

#include "src/identitymarks.h"
#include "src/knownplayers.h"
#include "src/multiint.h"
#include "src/multistat.h"
#include "src/titleui/lobby/lobbywidgets.h"
#include "src/titleui/mainmenu.h"
#include "src/titleui/menu/menudialog.h"
#include "src/titleui/menu/menuframe.h"
#include "src/titleui/menu/menulayout.h"
#include "src/titleui/menu/menulist.h"
#include "src/wrappers.h"

#include <algorithm>
#include <ctime>

static constexpr size_t BATCH_SIZE = 12;
static constexpr size_t RECENT_GAMES = 8;
static constexpr size_t BACKUP_MAX_SIZE = 1024 * 1024;
static constexpr uint32_t BUTTON_NOTE_MS = 3000;

/// The screen that takes dropped files now
static ProfileScreen *dropOwner = nullptr;

static int scaled(int value)
{
	return profileScaled(currentMenuSkin(), value);
}

static WzString text(const char *utf8)
{
	return WzString::fromUtf8(utf8);
}

/// Makes \p name the player's name: in the menus, in the profile and in the local player's stats
static void setPlayerName(const std::string &name)
{
	const std::string sanitized = sanitizePlayerName(name);
	if (sanitized.empty())
	{
		return;
	}
	sstrcpy(sPlayer, sanitized.c_str());
	PLAYERSTATS stats = getMultiStats(selectedPlayer);
	if (loadMultiStats(sPlayer, &stats))
	{
		setMultiStats(selectedPlayer, stats);
	}
}

// MARK: - The name row

/// The name field, and Save name after it where the name is saved on its own
class ProfileNameRow : public WIDGET
{
public:
	static std::shared_ptr<ProfileNameRow> make(const std::shared_ptr<LobbyTextField> &field, const std::shared_ptr<MenuButton> &button)
	{
		auto row = std::make_shared<ProfileNameRow>();
		row->field = field;
		row->button = button;
		row->attach(field);
		if (button)
		{
			row->attach(button);
		}
		return row;
	}

	void geometryChanged() override
	{
		const int gap = currentMenuSkin().metrics().gap * 3 / 4;
		const int buttonW = button ? button->idealWidth() : 0;
		const int h = height();
		const int fieldH = fieldHeight();
		field->setGeometry(0, (h - fieldH) / 2, std::max(0, width() - (button ? buttonW + gap : 0)), fieldH);
		if (button)
		{
			button->setGeometry(width() - buttonW, (h - button->idealHeight()) / 2, buttonW, button->idealHeight());
		}
	}

	int32_t idealHeight() override
	{
		return std::max(fieldHeight(), button ? button->idealHeight() : 0);
	}

private:
	int fieldHeight() const
	{
		return std::max(field->idealHeight(), currentMenuSkin().metrics().minTouchHeight);
	}

	std::shared_ptr<LobbyTextField> field;
	std::shared_ptr<MenuButton> button;
};

/// Space in a list (between sections)
class ProfileSpacer : public WIDGET
{
public:
	explicit ProfileSpacer(int regularHeight) : regular(regularHeight) {}
	int32_t idealHeight() override { return scaled(regular); }

private:
	int regular = 0;
};

// MARK: - The screen

std::shared_ptr<MenuScreenFrame> ProfileScreen::makeScreen(ProfileScreenMode mode, const std::vector<WzString> &crumbs, const OnEvent &onBack, const OnEvent &onDone)
{
	auto frame = MenuScreenFrame::make(WzString(), MenuPanelWidth::Wide);
	frame->setActionBarDivider(false);
	frame->setPreferredPanelWidth(1000);
	auto screen = std::make_shared<ProfileScreen>();
	screen->frame = frame;
	screen->crumbs = crumbs;
	screen->onBack = onBack;
	screen->onDone = onDone;
	screen->currentMode = mode;
	screen->restoreReturn = mode;
	// (a new player's first step is their name, but not with a gamepad, where a typing prompt would get in the way)
	screen->focusNameOnOpen = mode == ProfileScreenMode::Setup && !isGamepadActiveInput();
	std::weak_ptr<ProfileScreen> weakScreen = screen;
	frame->setOnBack([weakScreen]() {
		if (auto self = weakScreen.lock())
		{
			self->goBack();
		}
	});
	frame->setContent(screen);
	screen->build();
	return frame;
}

std::shared_ptr<ProfileScreen> ProfileScreen::fromScreen(const std::shared_ptr<MenuScreenFrame> &frame)
{
	return frame ? std::dynamic_pointer_cast<ProfileScreen>(frame->content()) : nullptr;
}

ProfileScreen::~ProfileScreen()
{
	if (dropOwner == this)
	{
		dropOwner = nullptr;
		wzSetFileDropHandler(nullptr);
	}
}

bool ProfileScreen::picking() const
{
	return currentMode == ProfileScreenMode::Setup || currentMode == ProfileScreenMode::ChooseLook;
}

IdentityId ProfileScreen::shownId() const
{
	if (picking())
	{
		return chosenCandidate < candidates.size() ? candidates[chosenCandidate].identity.id() : IdentityId();
	}
	const Profile *profile = activeProfile();
	return profile ? profile->id() : IdentityId();
}

std::string ProfileScreen::typedName() const
{
	std::string name = nameField ? nameField->getText().toUtf8() : typedNameKept;
	name.erase(0, name.find_first_not_of(' '));
	name.erase(name.find_last_not_of(' ') + 1);
	return name;
}

void ProfileScreen::setMode(ProfileScreenMode mode)
{
	if (nameField)
	{
		typedNameKept = nameField->getText().toUtf8();
	}
	if (mode == ProfileScreenMode::Restore && currentMode != ProfileScreenMode::Restore)
	{
		restoreReturn = currentMode;
	}
	if (mode == ProfileScreenMode::ChooseLook && mode != currentMode)
	{
		candidates.clear();
		chosenCandidate = 0;
	}
	if (mode != ProfileScreenMode::Restore)
	{
		backup.reset();
		backupError = WzString();
	}
	currentMode = mode;
	build();
}

void ProfileScreen::goBack()
{
	switch (currentMode)
	{
	case ProfileScreenMode::ChooseLook:
		setMode(ProfileScreenMode::Welcome);
		return;
	case ProfileScreenMode::Restore:
		if (restoreReturn != ProfileScreenMode::Restore)
		{
			setMode(restoreReturn);
			return;
		}
		break;
	default:
		break;
	}
	if (onBack)
	{
		auto handler = onBack;
		widgScheduleTask([handler]() { handler(); });
	}
}

void ProfileScreen::finish()
{
	auto handler = onDone ? onDone : onBack;
	if (handler)
	{
		widgScheduleTask([handler]() { handler(); });
	}
}

void ProfileScreen::build()
{
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	const Profile *profile = activeProfile();
	if (currentMode != ProfileScreenMode::Setup && currentMode != ProfileScreenMode::Restore && !profile)
	{
		currentMode = ProfileScreenMode::Setup;
	}
	std::vector<WzString> crumbLine = crumbs;
	WzString title;
	switch (currentMode)
	{
	case ProfileScreenMode::Setup:
		// TRANSLATORS: over the title of a new player's profile setup ("Commander": how the game addresses the player)
		crumbLine = {text(_("Welcome, Commander"))};
		title = text(_("Set up your profile"));
		break;
	case ProfileScreenMode::Welcome:
		crumbLine = {text(_("Welcome back, Commander"))};
		title = text(_("Meet your mark"));
		break;
	case ProfileScreenMode::ChooseLook:
		crumbLine = {text(_("Welcome back, Commander"))};
		title = text(_("Choose your look"));
		break;
	case ProfileScreenMode::YourProfile:
		title = text(_("Your profile"));
		break;
	case ProfileScreenMode::Restore:
		if (restoreReturn == ProfileScreenMode::Setup)
		{
			crumbLine = {text(_("Welcome, Commander"))};
		}
		else if (restoreReturn == ProfileScreenMode::YourProfile)
		{
			crumbLine = {text(_("Your profile"))};
		}
		title = text(_("Restore from a backup"));
		break;
	}
	screenFrame->setTitle(title);
	screenFrame->setBreadcrumb(crumbLine);

	// Dropped backups open on the screens that offer Restore
	const bool takesDrops = currentMode == ProfileScreenMode::Setup || currentMode == ProfileScreenMode::YourProfile || currentMode == ProfileScreenMode::Restore;
	if (takesDrops)
	{
		dropOwner = this;
		std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
		wzSetFileDropHandler([weakSelf](const std::string &path) {
			widgScheduleTask([weakSelf, path]() {
				if (auto self = weakSelf.lock())
				{
					self->openBackup(path);
				}
				else
				{
					wzReleasePickedFile(path);
				}
			});
		});
	}
	else if (dropOwner == this)
	{
		dropOwner = nullptr;
		wzSetFileDropHandler(nullptr);
	}

	if (picking() && candidates.empty())
	{
		fillCandidates();
	}
	buildLeft();
	buildRight();
	buildActions();
	layOut();
	screenFrame->setFocusedControl(nullptr);
}

void ProfileScreen::buildLeft()
{
	if (leftList)
	{
		detach(leftList);
	}
	leftList = MenuFadeScrollList::make();
	leftList->setItemSpacing(6);
	attach(leftList);
	nameField.reset();
	saveNameButton.reset();
	nameNote.reset();
	summary.reset();
	profileButtons.reset();
	copyButton.reset();
	backUpButton.reset();
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	const Profile *profile = activeProfile();

	if (currentMode == ProfileScreenMode::Restore)
	{
		auto label = MenuSectionLabel::make(text(_("About backups")).toUpper());
		label->setMuted(true);
		leftList->addItem(label);
		auto bullets = ProfileBullets::make();
		bullets->addBullet(MenuIcon::File, text(_("A backup is the file you saved with Back up… on Your profile. It holds your name, stats and keys.")));
		bullets->addBullet(MenuIcon::Shield, text(_("Restoring makes it this device's profile: same mark, same fingerprint, and players who've met you still know you.")));
		bullets->addBullet(MenuIcon::Lock, text(_("Only restore your own. Anyone with a backup can play as its owner, so don't share yours.")));
		leftList->addItem(bullets);
		return;
	}

	auto label = MenuSectionLabel::make(text(_("Player name")).toUpper());
	label->setMuted(true);
	leftList->addItem(label);
	nameField = LobbyTextField::make(text(_("Your display name")), MenuIcon::Edit, MAX_PLAYER_NAME_CHARS);
	if (!typedNameKept.empty())
	{
		nameField->setText(text(typedNameKept.c_str()));
	}
	else if (currentMode != ProfileScreenMode::Setup)
	{
		nameField->setText(text(profile ? profile->name.c_str() : sPlayer));
	}
	else if (strcmp(sPlayer, _("Player")) != 0)
	{
		// (a new player starts with an empty field, under the "Player" the summary shows: someone who set a name keeps it)
		nameField->setText(text(sPlayer));
	}
	typedNameKept.clear();
	if (currentMode == ProfileScreenMode::Setup)
	{
		nameField->setCallsForAttention(nameField->getText().isEmpty());
		nameField->setOnCommit([weakSelf](LobbyTextField &, const WzString &) {
			if (auto self = weakSelf.lock())
			{
				self->updateSummary();
			}
		}, true);
	}
	else
	{
		nameField->setOnCommit([weakSelf](LobbyTextField &, const WzString &) {
			if (auto self = weakSelf.lock())
			{
				self->saveName();
			}
		});
		// (in Compact, the check alone: the field needs the room. It lights up once the name is edited, in run())
		saveNameButton = MenuButton::make(MenuLayout::current().compact() ? WzString() : text(_("Save")), MenuButtonKind::Secondary, MenuIcon::Check);
		saveNameButton->setTip(_("Save name"));
		saveNameButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->saveName();
			}
		});
	}
	leftList->addItem(ProfileNameRow::make(nameField, saveNameButton));
	nameNote = MenuParagraph::make(WzString(), MenuFont::Small, true);
	leftList->addItem(nameNote);
	updateNameNote();
	leftList->addItem(std::make_shared<ProfileSpacer>(6));

	summary = ProfileSummaryCard::make();
	summary->setShowsLobbyPreview(currentMode == ProfileScreenMode::Setup || currentMode == ProfileScreenMode::Welcome || currentMode == ProfileScreenMode::ChooseLook);
	if (currentMode == ProfileScreenMode::YourProfile)
	{
		summary->setFooter(text(_("Your mark is drawn from your player ID, so it stays as long as your identity does.")), nullptr);
	}
	leftList->addItem(summary);
	updateSummary();

	if (currentMode == ProfileScreenMode::YourProfile)
	{
		profileButtons = MenuFlowRow::make();
		profileButtons->setSpacing(8);
		copyButton = MenuButton::make(text(_("Copy player ID")), MenuButtonKind::Secondary, MenuIcon::Copy);
		copyButton->setTip(_("Copies your player ID, which others can use to recognize you"));
		copyButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->copyPlayerId();
			}
		});
		backUpButton = MenuButton::make(text(_("Back up…")), MenuButtonKind::Secondary, MenuIcon::Download);
		backUpButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->backUp();
			}
		});
		profileButtons->addWidget(copyButton);
		profileButtons->addWidget(backUpButton);
		auto knownButton = MenuButton::make(text(_("Known players…")), MenuButtonKind::Secondary, MenuIcon::Users);
		knownButton->setTip(_("The players your game has verified, with your aliases, notes and mutes"));
		std::vector<WzString> knownCrumbs = crumbs;
		knownCrumbs.push_back(text(_("Your profile")));
		knownButton->setOnClick([knownCrumbs](MenuControl &) {
			widgScheduleTask([knownCrumbs]() { knownPlayersOpen(IdentityId(), knownCrumbs); });
		});
		profileButtons->addWidget(knownButton);
		leftList->addItem(std::make_shared<ProfileSpacer>(4));
		leftList->addItem(profileButtons);
	}

	WzString note;
	if (currentMode == ProfileScreenMode::Setup)
	{
		note = text(_("Your profile is created and stored on this device. To use it on another device, you can back it up and restore it later from Your profile."));
	}
	else if ((currentMode == ProfileScreenMode::Welcome || currentMode == ProfileScreenMode::ChooseLook) && profile && !profile->identity.continuedOldId().empty())
	{
		note = text(_("Your identity keeps the key already on this computer, so your stats and the players who know your old ID carry over, whichever look you choose."));
	}
	if (!note.isEmpty())
	{
		leftList->addItem(std::make_shared<ProfileSpacer>(6));
		leftList->addItem(MenuParagraph::make(note, MenuFont::Small, true));
	}
}

void ProfileScreen::updateSummary()
{
	if (!summary)
	{
		return;
	}
	const Profile *profile = activeProfile();
	summary->setMark(shownId(), !picking());
	std::string name = sanitizePlayerName(typedName());
	if (name.empty())
	{
		name = profile && currentMode != ProfileScreenMode::Setup ? profile->name : std::string(_("Player"));
	}
	summary->setName(text(name.c_str()));
	switch (currentMode)
	{
	case ProfileScreenMode::Setup:
		summary->setLine(text(_("How others will see you")));
		summary->setRank(nonstd::nullopt);
		break;
	case ProfileScreenMode::ChooseLook:
		summary->setLine(chosenCandidate == 0 ? text(_("Your current look")) : text(_("How others will see you")));
		summary->setRank(nonstd::nullopt);
		break;
	default:
		if (profile)
		{
			// TRANSLATORS: when the player's identity was made, ex. "Since 14 Mar 2025"
			summary->setLine(text(astringf(_("Since %s"), profileFormatDate(profile->created).c_str()).c_str()));
			summary->setRank(profileRank(profile->stats));
		}
		break;
	}
	updateNameNote();
}

void ProfileScreen::updateNameNote()
{
	if (!nameNote)
	{
		return;
	}
	// (a typed name that can't be used says why, in place of the note)
	const std::string typed = typedName();
	const std::string sanitized = sanitizePlayerName(typed);
	const auto problems = typed.empty() ? std::vector<DisplayNameProblem>()
		: sanitized.empty() ? std::vector<DisplayNameProblem>{DisplayNameProblem::TooFewVisible} : checkPlayerName(sanitized);
	if (problems.empty())
	{
		nameNote->setText(text(_("Change your player name at any time: your mark, identity and stats stay.")));
		nameNote->setColour(nonstd::nullopt);
	}
	else
	{
		nameNote->setText(text(displayNameProblemToString(problems.front())));
		nameNote->setColour(currentMenuSkin().colors().bad);
	}
}

void ProfileScreen::updateHeaderNote()
{
	if (!paneHeader)
	{
		return;
	}
	const size_t pinned = std::count_if(candidates.begin(), candidates.end(), [](const Candidate &c) { return c.pinned; });
	// TRANSLATORS: how many marks are pinned on the profile setup screen
	paneHeader->setNote(pinned == 0 ? text(_("Nothing pinned")) : text(astringf(npgettext("marks", "%u pinned", "%u pinned", pinned), static_cast<unsigned>(pinned)).c_str()));
}

std::shared_ptr<ProfileMarkTile> ProfileScreen::makeTile(size_t index)
{
	auto tile = ProfileMarkTile::make(candidates[index].identity.id());
	// (ChooseLook's first is the profile's own, which every batch keeps)
	const bool own = currentMode == ProfileScreenMode::ChooseLook && index == 0;
	tile->setCaption(own ? text(_("Current")) : WzString());
	const bool pinnable = !own;
	tile->setPinned(candidates[index].pinned);
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	tile->setOnClick([weakSelf, index](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->selectTile(index);
		}
	});
	if (pinnable)
	{
		tile->setOnPin([weakSelf, index](ProfileMarkTile &) {
			if (auto self = weakSelf.lock())
			{
				self->togglePin(index);
			}
		});
	}
	return tile;
}

void ProfileScreen::buildRight()
{
	if (rightList)
	{
		detach(rightList);
	}
	rightList = MenuFadeScrollList::make();
	rightList->setItemSpacing(10);
	attach(rightList);
	paneHeader.reset();
	newBatchButton.reset();
	grid.reset();
	hero.reset();
	if (dropZone)
	{
		detach(dropZone);
		dropZone.reset();
	}
	heroFingerprintShown = false;
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	const Profile *profile = activeProfile();

	if (picking())
	{
		const ProfileReadError unreadable = profileConfiguredUnreadable();
		if (currentMode == ProfileScreenMode::Setup && unreadable != ProfileReadError::None)
		{
			// (profilesStartup() left the file as it is)
			const bool newer = unreadable == ProfileReadError::NewerVersion || unreadable == ProfileReadError::NoUsableKey;
			rightList->addItem(ProfileNotice::make(MenuTone::Bad, MenuIcon::Warning,
				newer ? text(_("Your profile needs a newer version.")) : text(_("Your profile can't be read.")),
				newer ? text(_("This version can't use it, so it stays as it is for a version that can. Set up a new profile here, or restore a backup."))
					: text(_("Its file is damaged, so it stays as it is. Set up a new profile here, or restore a backup.")), true));
		}
		if (currentMode == ProfileScreenMode::ChooseLook)
		{
			rightList->addItem(ProfileNotice::make(MenuTone::Accent, MenuIcon::Shield, text(_("Each look is a new player ID for your identity.")),
				text(_("Choose once: after that your mark is fixed, and a different look would mean a new identity.")), false));
			paneHeader = ProfilePaneHeader::make(text(_("Choose your look")), text(_("Pin any you like, then make a new batch: pinned looks stay.")));
		}
		else
		{
			paneHeader = ProfilePaneHeader::make(text(_("Pick your mark")), text(_("Pin any you like, then make a new batch: pinned marks stay.")));
		}
		newBatchButton = MenuButton::make(text(_("New batch")), MenuButtonKind::Secondary, MenuIcon::Refresh);
		newBatchButton->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->newBatch();
			}
		});
		paneHeader->setButton(newBatchButton);
		updateHeaderNote();
		rightList->addItem(paneHeader);
		grid = ProfileMarkGrid::make();
		std::vector<std::shared_ptr<ProfileMarkTile>> tiles;
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			tiles.push_back(makeTile(i));
		}
		grid->setTiles(tiles);
		rightList->addItem(grid);
		selectTile(chosenCandidate);
		return;
	}

	if (currentMode == ProfileScreenMode::Welcome && profile)
	{
		if (!profile->identity.continuedOldId().empty())
		{
			rightList->addItem(ProfileNotice::make(MenuTone::Accent, MenuIcon::Shield, text(_("Your player ID changed.")),
				text(_("This version adds a second key to your identity, so it has a new player ID that carries on from your old one. Back up your profile from Your profile once you've chosen your look.")), false));
			rightList->addItem(ProfileNotice::make(MenuTone::Gold, MenuIcon::Info, text(_("Import once.")),
				text(_("To play on other devices, restore a backup of this profile there. Each import of the old files makes a different player ID.")), false));
		}
		rightList->addItem(ProfilePaneHeader::make(text(_("This is your mark")),
			text(_("Other players see it beside your name. It's drawn from your player ID."))));
		rightList->addItem(std::make_shared<ProfileSpacer>(8));
		hero = ProfileHero::make();
		hero->setMark(profile->id());
		hero->setName(text(profile->name.c_str()));
		const std::string since = profileFormatDate(profile->created);
		hero->setLines({profile->stats.played > 0
			// TRANSLATORS: ex. "38 games played since 14 Mar 2025"
			? text(astringf(npgettext("profile", "%u game played since %s", "%u games played since %s", profile->stats.played), profile->stats.played, since.c_str()).c_str())
			: text(astringf(_("Since %s"), since.c_str()).c_str())});
		hero->setRank(profileRank(profile->stats));
		auto keep = MenuButton::make(text(_("Keep this mark")), MenuButtonKind::Primary, MenuIcon::Check);
		keep->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->keepMark();
			}
		});
		auto other = MenuButton::make(text(_("Choose a different look…")), MenuButtonKind::Secondary, MenuIcon::Refresh);
		other->setOnClick([weakSelf](MenuControl &) {
			widgScheduleTask([weakSelf]() {
				if (auto self = weakSelf.lock())
				{
					self->setMode(ProfileScreenMode::ChooseLook);
				}
			});
		});
		hero->setButtons({keep, other});
		rightList->addItem(hero);
		return;
	}

	if (currentMode == ProfileScreenMode::YourProfile && profile)
	{
		// TRANSLATORS: under Player stats, ex. "Since 14 Mar 2025. Stored on this device."
		rightList->addItem(ProfilePaneHeader::make(text(_("Player stats")), text(astringf(_("Since %s. Stored on this device."), profileFormatDate(profile->created).c_str()).c_str())));
		auto tiles = ProfileStatTiles::make();
		tiles->setStats(profile->stats.played, profile->stats.wins, profile->stats.losses, profile->stats.kills, true);
		rightList->addItem(tiles);
		auto ranks = ProfileRankRows::make();
		ranks->setStats(profile->stats.played, profile->stats.wins, profile->stats.losses, profile->stats.kills);
		rightList->addItem(ranks);
		auto games = ProfileRecentGames::make();
		initKnownPlayers();
		games->setGames(profile->id(), RECENT_GAMES);
		rightList->addItem(games);
		return;
	}

	if (currentMode == ProfileScreenMode::Restore)
	{
		auto choose = [weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->chooseBackup();
			}
		};
		if (backup.has_value())
		{
			rightList->addItem(ProfilePaneHeader::make(text(_("Restore this profile?")), text(_("It will become your profile on this device."))));
			std::string detail;
			if (backupModified > 0)
			{
				// TRANSLATORS: when a backup file was saved, ex. "Backed up 12 Oct 2026"
				detail = astringf(_("Backed up %s"), profileFormatDate(backupModified).c_str());
			}
			if (!backupFolder.empty())
			{
				detail += (detail.empty() ? "" : " · ") + backupFolder;
			}
			rightList->addItem(ProfileFileRow::make(text(backupFileName.c_str()), text(detail.c_str()), choose));
			rightList->addItem(std::make_shared<ProfileSpacer>(4));
			hero = ProfileHero::make();
			hero->setMark(backup->id(), false);
			hero->setName(text(backup->name.c_str()));
			hero->setRank(profileRank(backup->stats));
			rightList->addItem(hero);
			auto tiles = ProfileStatTiles::make();
			tiles->setStats(backup->stats.played, backup->stats.wins, backup->stats.losses, backup->stats.kills, true);
			rightList->addItem(tiles);
			if (backupStatsUnreadable)
			{
				rightList->addItem(ProfileNotice::make(MenuTone::Gold, MenuIcon::Warning, text(_("The stats in this backup are damaged.")),
					text(_("Everything else can be restored, and the stats start again from zero.")), true));
			}
			return;
		}
		rightList->addItem(ProfilePaneHeader::make(text(_("Choose your backup")), text(_("Nothing changes until you've checked it and pressed Restore."))));
		if (!backupError.isEmpty())
		{
			rightList->addItem(ProfileNotice::make(MenuTone::Bad, MenuIcon::Warning, backupErrorLead, backupError, true));
		}
		dropZone = ProfileDropZone::make(choose);
		attach(dropZone);
	}
}

void ProfileScreen::buildActions()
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
	primaryButton.reset();
	secondaryButton.reset();
	restoreLink.reset();
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	auto onClick = [weakSelf](void (ProfileScreen::*method)()) {
		return [weakSelf, method](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				((*self).*method)();
			}
		};
	};

	WzString primaryLabel;
	WzString secondaryLabel;
	void (ProfileScreen::*primaryAction)() = nullptr;
	switch (currentMode)
	{
	case ProfileScreenMode::Setup:
		primaryLabel = text(_("Use this profile"));
		primaryAction = &ProfileScreen::finishSetup;
		break;
	case ProfileScreenMode::Welcome:
		primaryLabel = text(_("Keep this mark"));
		primaryAction = &ProfileScreen::keepMark;
		break;
	case ProfileScreenMode::ChooseLook:
		primaryLabel = text(_("Use this look"));
		primaryAction = &ProfileScreen::useLook;
		secondaryLabel = text(_("Back"));
		break;
	case ProfileScreenMode::YourProfile:
		secondaryLabel = text(_("Done"));
		break;
	case ProfileScreenMode::Restore:
		if (backup.has_value())
		{
			primaryLabel = text(_("Restore this profile"));
			primaryAction = &ProfileScreen::restoreBackup;
		}
		secondaryLabel = text(_("Back"));
		break;
	}

	if (!actionsCompact)
	{
		keyHints = MenuKeyHints::make();
		if (currentMode != ProfileScreenMode::Setup && currentMode != ProfileScreenMode::Welcome)
		{
			keyHints->addHint("Esc", text(_("Back")));
		}
		if (primaryAction)
		{
			keyHints->addHint(text(_("Enter")), currentMode == ProfileScreenMode::Restore ? text(_("Restore")) : primaryLabel);
		}
		if (picking())
		{
			keyHints->addHint("R", text(_("New batch")));
		}
		screenFrame->addAction(keyHints, true);
	}
	if (currentMode == ProfileScreenMode::Setup || currentMode == ProfileScreenMode::YourProfile)
	{
		restoreLink = MenuButton::make(text(_("Restore from a backup…")), MenuButtonKind::Ghost, MenuIcon::Upload);
		restoreLink->setOnClick([weakSelf](MenuControl &) {
			widgScheduleTask([weakSelf]() {
				if (auto self = weakSelf.lock())
				{
					self->setMode(ProfileScreenMode::Restore);
				}
			});
		});
		screenFrame->addAction(restoreLink, true);
	}
	if (primaryAction)
	{
		primaryButton = MenuButton::make(primaryLabel, MenuButtonKind::Primary, MenuIcon::Check);
		primaryButton->setOnClick(onClick(primaryAction));
		screenFrame->addAction(primaryButton);
	}
	if (!secondaryLabel.isEmpty())
	{
		const bool done = currentMode == ProfileScreenMode::YourProfile;
		secondaryButton = MenuButton::make(secondaryLabel, MenuButtonKind::Secondary, done ? nonstd::optional<MenuIcon>(MenuIcon::Check) : nonstd::nullopt);
		secondaryButton->setOnClick(onClick(done ? &ProfileScreen::finish : &ProfileScreen::goBack));
		screenFrame->addAction(secondaryButton);
	}
}

void ProfileScreen::layOut()
{
	if (!leftList || !rightList)
	{
		return;
	}
	MenuSkin &skin = currentMenuSkin();
	const bool compact = skin.size() == MenuSize::Compact;
	const int gap = scaled(compact ? 10 : 14);
	const int leftW = compact ? std::max(scaled(170), width() * 34 / 100) : std::max(scaled(220), std::min(scaled(340), width() * 31 / 100));
	leftList->setGeometry(0, 0, leftW, height());
	paneRect = WzRect(leftW + gap, 0, std::max(0, width() - leftW - gap), height());
	const int pad = skin.metrics().rowPadX;
	const WzRect inner(paneRect.x() + pad, paneRect.y() + pad, std::max(0, paneRect.width() - 2 * pad), std::max(0, paneRect.height() - 2 * pad));
	if (!dropZone)
	{
		rightList->setGeometry(inner.x(), inner.y(), inner.width(), inner.height());
		return;
	}
	// the drop zone fills what the list leaves of the pane
	rightList->setGeometry(inner.x(), inner.y(), inner.width(), inner.height());
	const int listH = std::min(rightList->idealHeight(), inner.height() / 2);
	rightList->setGeometry(inner.x(), inner.y(), inner.width(), listH);
	const int zoneY = inner.y() + listH + scaled(10);
	dropZone->setGeometry(inner.x(), zoneY, inner.width(), std::max(0, inner.bottom() - zoneY));
}

void ProfileScreen::geometryChanged()
{
	layOut();
}

void ProfileScreen::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect(xOffset + x() + paneRect.x(), yOffset + y() + paneRect.y(), paneRect.width(), paneRect.height());
	skin.drawCard(rect, skin.colors().well, skin.colors().divider);
}

void ProfileScreen::displayRecursive(WidgetGraphicsContext const &context)
{
	WIDGET::displayRecursive(context);
	// The name field's rings, over the list that would cut them, while the whole field shows
	if (nameField && leftList && nameField->callsForAttention())
	{
		const WzRect field = nameField->screenGeometry();
		if (field.width() > 0 && leftList->screenGeometry().contains(field))
		{
			nameField->drawAttentionRings(field);
		}
	}
}

// MARK: - The pickers

void ProfileScreen::fillCandidates()
{
	const Profile *profile = activeProfile();
	const bool look = currentMode == ProfileScreenMode::ChooseLook;
	if (look && !profile)
	{
		return;
	}
	const bool chosenKept = chosenCandidate < candidates.size() && (candidates[chosenCandidate].pinned || (look && chosenCandidate == 0));
	const IdentityId chosenId = chosenKept ? candidates[chosenCandidate].identity.id() : IdentityId();
	std::vector<Candidate> kept;
	if (look)
	{
		kept.push_back(Candidate{profile->identity, false});
	}
	for (auto &candidate : candidates)
	{
		if (candidate.pinned)
		{
			kept.push_back(std::move(candidate));
		}
	}
	candidates = std::move(kept);
	while (candidates.size() < BATCH_SIZE)
	{
		Candidate candidate;
		// a look keeps the profile's Ed25519 key, so it still carries on from the old ID
		candidate.identity = look ? profile->identity.withNewKey(IdentityAlgorithm::MlDsa65) : Identity::generate();
		candidates.push_back(std::move(candidate));
	}
	chosenCandidate = 0;
	for (size_t i = 0; i < candidates.size(); ++i)
	{
		if (!chosenId.empty() && candidates[i].identity.id() == chosenId)
		{
			chosenCandidate = i;
		}
	}
}

void ProfileScreen::newBatch()
{
	if (!picking())
	{
		return;
	}
	fillCandidates();
	buildRight();
	layOut();
	updateSummary();
}

size_t ProfileScreen::tileCount() const
{
	return grid ? grid->tiles().size() : 0;
}

void ProfileScreen::selectTile(size_t index)
{
	if (!grid || index >= grid->tiles().size())
	{
		return;
	}
	chosenCandidate = index;
	for (size_t i = 0; i < grid->tiles().size(); ++i)
	{
		grid->tiles()[i]->setSelected(i == index);
	}
	updateSummary();
}

void ProfileScreen::togglePin(size_t index)
{
	if (index >= candidates.size() || (currentMode == ProfileScreenMode::ChooseLook && index == 0))
	{
		return;
	}
	candidates[index].pinned = !candidates[index].pinned;
	if (grid && index < grid->tiles().size())
	{
		grid->tiles()[index]->setPinned(candidates[index].pinned);
	}
	updateHeaderNote();
}

// MARK: - What the buttons do

void ProfileScreen::saveName()
{
	const std::string name = sanitizePlayerName(typedName());
	if (!playerNameIsValid(name))
	{
		return;
	}
	setPlayerName(name);
	if (nameField)
	{
		nameField->setText(text(sPlayer));
	}
	updateSummary();
}

void ProfileScreen::finishSetup()
{
	if (chosenCandidate >= candidates.size())
	{
		return;
	}
	std::string name = sanitizePlayerName(typedName());
	if (name.empty())
	{
		name = playerNameIsValid(sPlayer) ? std::string(sPlayer) : sanitizePlayerName(_("Player"));
	}
	if (!playerNameIsValid(name))
	{
		return;
	}
	const Identity identity = candidates[chosenCandidate].identity;
	Profile profile = makeNewProfile(identity, name);
	profile.confirmed = true;
	if (!setActiveProfile(std::move(profile)))
	{
		debug(LOG_ERROR, "Couldn't save the new profile");
		return;
	}
	identityMarkKeep(identity.id());
	setPlayerName(name);
	finish();
}

void ProfileScreen::keepMark()
{
	Profile *profile = activeProfile();
	if (!profile)
	{
		return;
	}
	const std::string name = sanitizePlayerName(typedName());
	if (!name.empty() && name != profile->name)
	{
		if (!playerNameIsValid(name))
		{
			return;
		}
		setPlayerName(name);
	}
	confirmActiveProfile();
	finish();
}

void ProfileScreen::useLook()
{
	if (chosenCandidate == 0)
	{
		keepMark();
		return;
	}
	if (chosenCandidate >= candidates.size())
	{
		return;
	}
	const Identity identity = candidates[chosenCandidate].identity;
	if (!changeActiveProfileIdentity(identity))
	{
		debug(LOG_ERROR, "Couldn't save the profile with its new look");
		return;
	}
	identityMarkKeep(identity.id());
	// (the local player's stats take the new identity)
	setPlayerName(sPlayer);
	keepMark();
}

void ProfileScreen::copyPlayerId()
{
	const Profile *profile = activeProfile();
	if (!profile)
	{
		return;
	}
	wzSetClipboardText(profile->identity.idText().c_str());
	if (copyButton)
	{
		copyButton->setLabel(text(_("Copied")));
		copyButton->setIcon(MenuIcon::Check);
		buttonNoteUntil = wzGetTicks() + BUTTON_NOTE_MS;
	}
}

void ProfileScreen::backUp()
{
	const Profile *profile = activeProfile();
	if (!profile)
	{
		return;
	}
	std::string contents = profileToText(*profile);
	std::vector<char> data(contents.begin(), contents.end());
	profileWipe(contents);
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	wzSaveFileAs(profileBackupFileName(*profile), {{_("Warzone 2100 profile backups"), PROFILE_FILE_EXTENSION}},
		data, [weakSelf](bool saved) {
		auto self = weakSelf.lock();
		if (self && saved && self->backUpButton)
		{
			self->backUpButton->setLabel(text(_("Backed up")));
			self->backUpButton->setIcon(MenuIcon::Check);
			self->buttonNoteUntil = wzGetTicks() + BUTTON_NOTE_MS;
		}
	});
	profileWipe(data);
}

void ProfileScreen::chooseBackup()
{
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	wzShowOpenFileDialog({{_("Warzone 2100 profile backups"), PROFILE_FILE_EXTENSION}, {_("All files"), "*"}}, [weakSelf](nonstd::optional<std::string> path) {
		if (!path.has_value())
		{
			return;
		}
		widgScheduleTask([weakSelf, path]() {
			if (auto self = weakSelf.lock())
			{
				self->openBackup(path.value());
			}
			else
			{
				wzReleasePickedFile(path.value());
			}
		});
	});
}

void ProfileScreen::openBackup(const std::string &path)
{
	const size_t slash = path.find_last_of("/\\");
	const std::string fileName = slash == std::string::npos ? path : path.substr(slash + 1);
	backup.reset();
	backupStatsUnreadable = false;
	backupErrorLead = WzString();
	backupError = WzString();
	std::vector<char> data;
	int64_t modified = 0;
	const bool read = wzReadSystemFile(path, BACKUP_MAX_SIZE, data, &modified);
	wzReleasePickedFile(path);
	if (!read)
	{
		backupErrorLead = text(_("That file couldn't be read"));
		// TRANSLATORS: %1$s is a file name, %2$s the extension backups end in (wz2100profile)
		backupError = text(astringf(_("\"%1$s\" couldn't be opened, or it's too large to be a backup. Choose the file that Back up… saved: it ends in .%2$s."), fileName.c_str(), PROFILE_FILE_EXTENSION).c_str());
	}
	else
	{
		std::string contents(data.begin(), data.end());
		profileWipe(data);
		ProfileReadResult result = profileFromText(contents);
		profileWipe(contents);
		switch (result.error)
		{
		case ProfileReadError::None:
			backup = std::move(result.profile);
			backupStatsUnreadable = result.statsUnreadable;
			break;
		case ProfileReadError::NewerVersion:
			backupErrorLead = text(_("That backup is from a newer version"));
			backupError = text(astringf(_("\"%s\" was saved by a newer version of Warzone 2100. Update the game to restore it."), fileName.c_str()).c_str());
			break;
		case ProfileReadError::NoUsableKey:
			backupErrorLead = text(_("That backup needs a newer version"));
			backupError = text(astringf(_("\"%s\" holds a kind of key this version can't use. Update the game to restore it."), fileName.c_str()).c_str());
			break;
		case ProfileReadError::BadKey:
			backupErrorLead = text(_("That backup is damaged"));
			backupError = text(astringf(_("The keys in \"%s\" don't match its player ID, so it can't be restored."), fileName.c_str()).c_str());
			break;
		default:
			backupErrorLead = text(_("That file isn't a profile backup"));
			// TRANSLATORS: %1$s is a file name, %2$s the extension backups end in (wz2100profile)
			backupError = text(astringf(_("Choose the file that Back up… saved: it ends in .%s."), PROFILE_FILE_EXTENSION).c_str());
			break;
		}
	}
	backupFileName = fileName;
	backupModified = modified;
	backupFolder.clear();
#if !defined(__EMSCRIPTEN__)
	if (slash != std::string::npos && slash > 0)
	{
		const std::string dir = path.substr(0, slash);
		const size_t parent = dir.find_last_of("/\\");
		backupFolder = parent == std::string::npos ? dir : dir.substr(parent + 1);
	}
#endif
	if (currentMode != ProfileScreenMode::Restore)
	{
		restoreReturn = currentMode;
		if (nameField)
		{
			typedNameKept = nameField->getText().toUtf8();
		}
		currentMode = ProfileScreenMode::Restore;
		build();
		return;
	}
	buildRight();
	buildActions();
	layOut();
}

void ProfileScreen::restoreBackup()
{
	if (!backup.has_value())
	{
		return;
	}
	std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
	auto apply = [weakSelf]() {
		auto self = weakSelf.lock();
		if (!self || !self->backup.has_value())
		{
			return;
		}
		Profile restored = self->backup.value();
		restored.confirmed = true;
		const std::string name = restored.name;
		const IdentityId restoredId = restored.id();
		if (!setActiveProfile(std::move(restored)))
		{
			self->backup.reset();
			self->backupErrorLead = text(_("The profile couldn't be saved"));
			self->backupError = text(_("Nothing was changed. Check that the game can write to its folder, then try again."));
			self->buildRight();
			self->buildActions();
			self->layOut();
			return;
		}
		identityMarkKeep(restoredId);
		setPlayerName(name);
		self->backup.reset();
		if (self->restoreReturn == ProfileScreenMode::YourProfile)
		{
			self->setMode(ProfileScreenMode::YourProfile);
		}
		else
		{
			self->finish();
		}
	};
	const Profile *current = activeProfile();
	if (!current)
	{
		apply();
		return;
	}
	MenuConfirmDialog dialog;
	if (current->id() == backup->id())
	{
		dialog.title = text(_("Replace your profile with this backup?"));
		dialog.message = text(_("It's the same identity. The backup's name and stats replace the ones on this device."));
	}
	else
	{
		dialog.title = text(_("Use the backup's profile on this device?"));
		// TRANSLATORS: %1$s is the backup's player name, %2$s the current one
		dialog.message = text(astringf(_("This device will play as %1$s from now on. Your current profile, %2$s, stays saved in the game's profiles folder, and you can restore it from a backup later."),
			backup->name.c_str(), current->name.c_str()).c_str());
	}
	dialog.confirmLabel = text(_("Restore"));
	dialog.cancelLabel = text(_("Cancel"));
	dialog.onConfirm = [apply]() { widgScheduleTask(apply); };
	menuShowConfirmDialog(dialog);
}

// MARK: - Each frame

void ProfileScreen::run(W_CONTEXT *)
{
	if (focusNameOnOpen && nameField && nameField->width() > 0)
	{
		focusNameOnOpen = false;
		nameField->startEditing();
	}
	if (actionsBuilt && !rebuildScheduled && MenuLayout::current().compact() != actionsCompact)
	{
		rebuildScheduled = true;
		std::weak_ptr<ProfileScreen> weakSelf = std::static_pointer_cast<ProfileScreen>(shared_from_this());
		widgScheduleTask([weakSelf]() {
			if (auto self = weakSelf.lock())
			{
				self->rebuildScheduled = false;
				if (self->nameField)
				{
					self->typedNameKept = self->nameField->getText().toUtf8();
				}
				self->build();
			}
		});
	}
	if (nameField)
	{
		// (a typed name that can't be used holds back the buttons that would use it, as the note says why)
		const std::string typed = typedName();
		const std::string sanitized = sanitizePlayerName(typed);
		const bool usable = playerNameIsValid(sanitized);
		if (saveNameButton)
		{
			saveNameButton->setDisabled(!usable);
			saveNameButton->setKind(usable && sanitized != sPlayer ? MenuButtonKind::Primary : MenuButtonKind::Secondary);
		}
		if (primaryButton && currentMode != ProfileScreenMode::Restore)
		{
			primaryButton->setDisabled(!typed.empty() && !usable);
		}
	}
	if (buttonNoteUntil != 0 && wzGetTicks() >= buttonNoteUntil)
	{
		buttonNoteUntil = 0;
		if (copyButton)
		{
			copyButton->setLabel(text(_("Copy player ID")));
			copyButton->setIcon(MenuIcon::Copy);
		}
		if (backUpButton)
		{
			backUpButton->setLabel(text(_("Back up…")));
			backUpButton->setIcon(MenuIcon::Download);
		}
	}
	// the name shows on the summary as it's typed
	if (summary && nameField)
	{
		const std::string name = typedName();
		if (name != summaryName)
		{
			summaryName = name;
			updateSummary();
		}
	}
	// a backup's fingerprint, once its mark is derived
	if (currentMode == ProfileScreenMode::Restore && hero && backup.has_value() && !heroFingerprintShown)
	{
		if (auto fingerprint = identityMarkFingerprint(backup->id(), false))
		{
			heroFingerprintShown = true;
			std::vector<WzString> lines;
			// TRANSLATORS: a player's fingerprint, ex. "Fingerprint YBGP JQDV PPMC"
			lines.push_back(text(astringf(_("Fingerprint %s"), fingerprint.value().c_str()).c_str()));
			std::string since = astringf(_("Since %s"), profileFormatDate(backup->created).c_str());
			if (!backup->nameHistory.empty())
			{
				// TRANSLATORS: after "Since 14 Mar 2025": another name the backup's player used
				since += " · " + astringf(_("also used the name %s"), backup->nameHistory.front().name.c_str());
			}
			lines.push_back(text(since.c_str()));
			hero->setLines(lines);
		}
	}
	if (menuOverlayOpen())
	{
		return;
	}
	auto screenFrame = frame.lock();
	if (!screenFrame)
	{
		return;
	}
	const bool typing = nameField && nameField->editing();
	if (typing)
	{
		return;
	}
	auto focused = screenFrame->focusedControl();
	if (picking() && keyPressed(KEY_R))
	{
		inputLoseFocus();
		newBatch();
		return;
	}
	if (!focused && primaryButton && (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER)))
	{
		inputLoseFocus();
		primaryButton->activate();
	}
}

std::vector<PlayPart> ProfileScreen::describe() const
{
	std::vector<PlayPart> parts;
	const MenuMetrics &m = currentMenuSkin().metrics();
	auto screenFrame = frame.lock();
	if (screenFrame)
	{
		parts.push_back(PlayPart{"panel", screenFrame->panelRect(), true, false, 0, ""});
		parts.push_back(PlayPart{"content", screenFrame->contentRect(), true, false, 0, ""});
	}
	const WzRect self = screenGeometry();
	parts.push_back(PlayPart{"pane", WzRect(self.x() + paneRect.x(), self.y() + paneRect.y(), paneRect.width(), paneRect.height()), true, false, 0, ""});
	auto add = [&parts](const std::string &name, const std::shared_ptr<WIDGET> &widget, int minHeight = 0, const std::string &label = std::string(), bool selected = false) {
		if (widget)
		{
			parts.push_back(PlayPart{name, widget->screenGeometry(), playShownOnScreen(widget), selected, minHeight, label});
		}
	};
	add("list:left", leftList);
	add("list:right", rightList);
	add("field:name", nameField, m.minTouchHeight, nameField ? nameField->getText().toUtf8() : std::string());
	add("button:savename", saveNameButton, m.minTouchHeight);
	add("summary", summary, 0, summary ? summary->fingerprintText() : std::string());
	add("button:copy", copyButton, m.minTouchHeight);
	add("button:backup", backUpButton, m.minTouchHeight);
	add("header", paneHeader);
	add("button:newbatch", newBatchButton, m.minTouchHeight);
	add("hero", hero);
	add("dropzone", dropZone);
	if (dropZone)
	{
		add("button:choose", dropZone->chooseButton(), m.minTouchHeight);
	}
	if (grid)
	{
		for (size_t i = 0; i < grid->tiles().size(); ++i)
		{
			const auto &tile = grid->tiles()[i];
			add("tile:" + std::to_string(i), tile, m.minTouchHeight, tile->captionText(), tile->isSelected());
			parts.push_back(PlayPart{"pin:" + std::to_string(i), tile->pinScreenRect(), playShownOnScreen(tile), tile->isPinned(), 0, ""});
		}
	}
	add("hints", keyHints);
	add("button:restorelink", restoreLink, m.minTouchHeight);
	add("button:primary", primaryButton, m.minTouchHeight);
	add("button:secondary", secondaryButton, m.minTouchHeight);
	return parts;
}

// MARK: - The title UI

WzProfileTitleUI::WzProfileTitleUI(std::shared_ptr<WzTitleUI> parent, ProfileScreenMode mode, const std::vector<WzString> &crumbs, const std::function<void ()> &onDone)
	: WzPlayTitleUI(parent)
	, parentUI(parent)
	, startMode(mode)
	, startCrumbs(crumbs)
	, onDone(onDone)
{
}

std::shared_ptr<MenuScreenFrame> WzProfileTitleUI::makeFrame()
{
	std::weak_ptr<WzProfileTitleUI> weakSelf = std::static_pointer_cast<WzProfileTitleUI>(shared_from_this());
	auto parentScreen = parentUI;
	auto next = onDone;
	return ProfileScreen::makeScreen(startMode, startCrumbs, [weakSelf]() {
		if (auto self = weakSelf.lock())
		{
			self->goBack();
		}
	}, [weakSelf, parentScreen, next]() {
		if (!next)
		{
			if (auto self = weakSelf.lock())
			{
				self->goBack();
			}
			return;
		}
		// what opens next goes back to the screen this one was opened from
		wzTitleUICurrent = parentScreen ? parentScreen : std::make_shared<WzMainMenuTitleUI>();
		next();
	});
}

void profileRequireThen(const std::function<void ()> &then)
{
	if (headlessGameMode())
	{
		then(); // (nobody would see the screens, and an autohost start made one)
		return;
	}
	if (!activeProfile())
	{
		changeTitleUI(std::make_shared<WzProfileTitleUI>(wzTitleUICurrent, ProfileScreenMode::Setup, std::vector<WzString>(), then));
		return;
	}
	if (profileNeedsWelcome())
	{
		changeTitleUI(std::make_shared<WzProfileTitleUI>(wzTitleUICurrent, ProfileScreenMode::Welcome, std::vector<WzString>(), then));
		return;
	}
	then();
}

void profileOpenYourProfile(const std::vector<WzString> &crumbs)
{
	changeTitleUI(std::make_shared<WzProfileTitleUI>(wzTitleUICurrent, activeProfile() ? ProfileScreenMode::YourProfile : ProfileScreenMode::Setup, crumbs, nullptr));
}
