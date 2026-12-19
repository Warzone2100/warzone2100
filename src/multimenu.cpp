/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
/*
 *  MultiMenu.c
 *  Handles the In Game MultiPlayer Screen, alliances etc...
 *  Also the selection of disk files..
 */
#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/strres.h"
#include "lib/framework/physfs_ext.h"
#include "lib/widget/gridlayout.h"
#include "lib/widget/alignment.h"
#include "lib/widget/resize.h"
#include "lib/widget/margin.h"
#include "lib/widget/button.h"
#include "lib/widget/label.h"
#include "lib/widget/widget.h"
#include "lib/widget/multibutform.h"
#include "lib/widget/paneltabbutton.h"

#include "display3d.h"
#include "intdisplay.h"
// FIXME Direct iVis implementation include!
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/pietypes.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/bitimage.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/piematrix.h"
#include "levels.h"
#include "objmem.h"		 	//for droid lists.
#include "component.h"		// for disaplycomponentobj.
#include "hci.h"			// for wFont def.& intmode.
#include "init.h"
#include "power.h"
#include "loadsave.h"		// for drawbluebox
#include "console.h"
#include "ai.h"
#include "frend.h"
#include "lib/netplay/netplay.h"
#include "multiplay.h"
#include "multistat.h"
#include "multimenu.h"
#include "multiint.h"
#include "multigifts.h"
#include "multijoin.h"
#include "mission.h"
#include "scores.h"
#include "keybind.h"
#include "loop.h"
#include "frontend.h"
#include "hci/teamstrategy.h"
#include "multivote.h"

// ////////////////////////////////////////////////////////////////////////////
// defines

std::shared_ptr<W_SCREEN> psRScreen = nullptr; // requester stuff.

bool	MultiMenuUp			= false;
static UDWORD	current_context = 0;
UDWORD	current_numplayers = 4;

#define MULTIMENU_FORM_Y		25

#define MULTIMENU_CLOSE			(MULTIMENU+1)
#define MULTIMENU_PLAYER		(MULTIMENU+2)

#define	MULTIMENU_ALLIANCE_BASE (MULTIMENU_PLAYER        +MAX_PLAYERS)
#define	MULTIMENU_GIFT_RAD		(MULTIMENU_ALLIANCE_BASE +MAX_PLAYERS)
#define	MULTIMENU_GIFT_RES		(MULTIMENU_GIFT_RAD		 +MAX_PLAYERS)
#define	MULTIMENU_GIFT_DRO		(MULTIMENU_GIFT_RES		 +MAX_PLAYERS)
#define	MULTIMENU_GIFT_POW		(MULTIMENU_GIFT_DRO		 +MAX_PLAYERS)
#define MULTIMENU_CHANNEL		(MULTIMENU_GIFT_POW		 +MAX_PLAYERS)

/// requester stuff.
#define M_REQUEST_CLOSE (MULTIMENU+49)
#define M_REQUEST		(MULTIMENU+50)

#define M_REQUEST_BUT	(MULTIMENU+100)		// allow loads of buttons.
#define M_REQUEST_BUTM	(MULTIMENU+1100)

#define MULTIMENU_PLAYER_MUTE_START M_REQUEST_BUTM + 1

#define M_REQUEST_X		MULTIOP_PLAYERSX
#define M_REQUEST_Y		MULTIOP_PLAYERSY
#define M_REQUEST_W		MULTIOP_PLAYERSW
#define M_REQUEST_H		MULTIOP_PLAYERSH

#define	R_BUT_W			120//105
#define R_BUT_H			30

bool			multiRequestUp = false;				//multimenu is up.
static bool		giftsUp[MAX_PLAYERS] = {true};		//gift buttons for player are up.

// ////////////////////////////////////////////////////////////////////////////
// Map / force / name load save stuff.

/* Sets the player's text color depending on if alliance formed, or if dead.
 * \param mode  the specified alliance
 * \param player the specified player
 */
bool multiMenuPlayerIsDead(uint32_t player)
{
	return player >= MAX_PLAYERS || (gameWorld.objects.droids[player].empty() && gameWorld.objects.structures[player].empty());
}

static PIELIGHT GetPlayerTextColor(int mode, UDWORD player)
{
	// override color if they are dead...
	if (multiMenuPlayerIsDead(player))
	{
		return WZCOL_GREY;			// dead text color
	}
	// the colors were chosen to match the FRIEND/FOE radar map colors.
	else if (mode == ALLIANCE_FORMED)
	{
		return WZCOL_YELLOW;		// Human alliance text color
	}
	else if (isHumanPlayer(player))		// Human player, no alliance
	{
		return WZCOL_TEXT_BRIGHT;	// Normal text color
	}
	else
	{
		return WZCOL_RED;			// Enemy color
	}
}

// ////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////

struct DisplayRequestOptionCache {
private:
	WzText wzText;
	std::string _fullButString;
	int _widgetWidth = 0;

public:
	// For utilizing the cached (main) display text
	bool canUseCachedText(const std::string &fullButString, int widgetWidth)
	{
		return (_widgetWidth == widgetWidth) && (_fullButString == fullButString);
	}
	void setCachedText(const std::string &text, iV_fonts fontID, const std::string &fullButString, int widgetWidth)
	{
		wzText.setText(WzString::fromUtf8(text), fontID);
		_fullButString = fullButString;
		_widgetWidth = widgetWidth;
	}
	void renderCachedText(Vector2f position, PIELIGHT colour, float rotation = 0.0f)
	{
		wzText.render(position, colour, rotation);
	}
	void renderCachedText(int x, int y, PIELIGHT colour, float rotation = 0.0f)
	{
		renderCachedText(Vector2f{x,y}, colour, rotation);
	}
};

struct DisplayRequestOptionData {
	DisplayRequestOptionCache	cache;
};

void displayRequestOption(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	// Any widget using displayRequestOption must have its pUserData initialized to a (DisplayRequestOptionData*)
	assert(psWidget->pUserData != nullptr);
	DisplayRequestOptionData& data = *static_cast<DisplayRequestOptionData *>(psWidget->pUserData);

	int x = xOffset + psWidget->x();
	int y = yOffset + psWidget->y();
	char  butString[255];

	sstrcpy(butString, ((W_BUTTON *)psWidget)->pTip.c_str());

	drawBlueBox(x, y, psWidget->width(), psWidget->height());

	if (!data.cache.canUseCachedText(butString, psWidget->width()))
	{
		std::string fullButString = butString;
		while ((int)iV_GetTextWidth(butString, font_regular) > psWidget->width() - 10)
		{
			butString[strlen(butString) - 1] = '\0';
		}
		data.cache.setCachedText(butString, font_regular, fullButString, psWidget->width());
	}

	data.cache.renderCachedText(x + 6, y + 12, WZCOL_TEXT_BRIGHT);	//draw text
}

// ////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////

void multiMenuScreenSizeDidChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	if (psRScreen == nullptr) return;
	psRScreen->screenSizeDidChange(oldWidth, oldHeight, newWidth, newHeight);
}

/** Searches in the given search directory for files ending with the
 *  given extension. Then will create a window with buttons for each
 *  found file.
 *  \param searchDir the directory to search in
 *  \param fileExtension the extension files should end with, if the
 *         extension has a dot (.) then this dot _must_ be present as
 *         the first char in this parameter
 *  \param mode (purpose unknown)
 */
void addMultiRequest(const char *searchDir, const char *fileExtension, UDWORD mode)
{
	const size_t extensionLength = strlen(fileExtension);
	const unsigned int buttonsX = 17;

	current_context = mode;

	psRScreen = W_SCREEN::make(); ///< move this to intinit or somewhere like that.. (close too.)

	auto backdrop = addBackdrop(psRScreen);
	backdrop->setCalcLayout(calcBackdropLayoutForMultiplayerOptionsTitleUI);

	/* add a form to place the tabbed form on */
	auto requestForm = std::make_shared<IntFormAnimated>();
	backdrop->attach(requestForm);
	requestForm->id = M_REQUEST;
	requestForm->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
		psWidget->setGeometry(M_REQUEST_X, M_REQUEST_Y, M_REQUEST_W, M_REQUEST_H);
	}));

	// Add the close button.
	W_BUTINIT sButInit;
	sButInit.formID = M_REQUEST;
	sButInit.id = M_REQUEST_CLOSE;
	sButInit.x = M_REQUEST_W - CLOSE_WIDTH - 3;
	sButInit.y = 0;
	sButInit.width = CLOSE_WIDTH;
	sButInit.height = CLOSE_HEIGHT;
	sButInit.pTip = _("Close");
	sButInit.pDisplay = intDisplayImageHilight;
	sButInit.UserData = PACKDWORD_TRI(0, IMAGE_CLOSEHILIGHT , IMAGE_CLOSE);
	widgAddButton(psRScreen, &sButInit);

	// Add the button list.
	auto requestList = IntListTabWidget::make();
	requestForm->attach(requestList);
	requestList->setChildSize(R_BUT_W, R_BUT_H);
	requestList->setChildSpacing(4, 4);
	requestList->setGeometry(2 + buttonsX, 2, sButInit.x - buttonsX - 8, M_REQUEST_H - 4);

	// Put the buttons on it.
	int nextButtonId = M_REQUEST_BUT;
	WZ_PHYSFS_enumerateFiles(searchDir, [&](const char *currFile) -> bool {
		const size_t fileNameLength = strlen(currFile);

		// Check to see if this file matches the given extension
		if (fileNameLength <= extensionLength
		    || strcmp(&(currFile)[fileNameLength - extensionLength], fileExtension) != 0)
		{
			return true; //continue
		}

		char *withoutExtension = strdup(currFile);
		withoutExtension[fileNameLength - extensionLength] = '\0';
		std::string withoutTechlevel = mapNameWithoutTechlevel(withoutExtension);
		free(withoutExtension);

		// Set the tip and add the button
		auto button = std::make_shared<W_BUTTON>();
		requestList->attach(button);
		button->id = nextButtonId;
		button->setTip(withoutTechlevel);
		button->setString(WzString::fromUtf8(withoutTechlevel));
		button->displayFunction = displayRequestOption;
		button->pUserData = new DisplayRequestOptionData();
		button->setOnDelete([](WIDGET *psWidget) {
			assert(psWidget->pUserData != nullptr);
			delete static_cast<DisplayRequestOptionData *>(psWidget->pUserData);
			psWidget->pUserData = nullptr;
		});
		requestList->addWidgetToLayout(button);

		/* Update the init struct for the next button */
		++nextButtonId;
		return true; // continue
	});

	multiRequestUp = true;
}

void closeMultiRequester()
{
	multiRequestUp = false;
	resetReadyStatus(false);
	psRScreen = nullptr;
	return;
}

bool runMultiRequester(UDWORD id, UDWORD *mode, WzString *chosen)
{
	if ((id == M_REQUEST_CLOSE) || CancelPressed())			// user hit close box || hit the cancel key
	{
		closeMultiRequester();
		*mode = 0;
		return true;
	}

	if (id >= M_REQUEST_BUT && id <= M_REQUEST_BUTM)  // chose a file.
	{
		*chosen = ((W_BUTTON *)widgGetFromID(psRScreen, id))->pText;
		*mode = current_context;
		closeMultiRequester();
		return true;
	}

	return false;
}


// ////////////////////////////////////////////////////////////////////////////
// Multiplayer in game menu stuff

// ////////////////////////////////////////////////////////////////////////////
// alliance display funcs

static void displayAllianceState(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	if (selectedPlayer >= MAX_PLAYERS) { return; }

	UDWORD a, b, c, player = psWidget->UserData;
	switch (alliances[selectedPlayer][player])
	{
	case ALLIANCE_BROKEN:
		a = 0;
		b = IMAGE_MULTI_NOAL_HI;
		c = IMAGE_MULTI_NOAL;					// replace with real gfx
		break;
	case ALLIANCE_FORMED:
		a = 0;
		b = IMAGE_MULTI_AL_HI;
		c = IMAGE_MULTI_AL;						// replace with real gfx
		break;
	case ALLIANCE_REQUESTED:
	case ALLIANCE_INVITATION:
		a = 0;
		b = IMAGE_MULTI_OFFAL_HI;
		c = IMAGE_MULTI_OFFAL;						// replace with real gfx
		break;
	default:
		a = 0;
		b = IMAGE_MULTI_NOAL_HI;
		c = IMAGE_MULTI_NOAL;
		break;
	}

	psWidget->UserData = PACKDWORD_TRI(a, b, c);
	intDisplayImageHilight(psWidget,  xOffset,  yOffset);
	psWidget->UserData = player;
}

static void displayChannelState(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	UDWORD player = psWidget->UserData;
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "invalid player: %" PRIu32 "", player);

	if (openchannels[player])
	{
		psWidget->UserData = PACKDWORD_TRI(0, IMAGE_MULTI_CHAN, IMAGE_MULTI_CHAN);
	}
	else
	{
		psWidget->UserData = PACKDWORD_TRI(0, IMAGE_MULTI_NOCHAN, IMAGE_MULTI_NOCHAN);
	}
	intDisplayImageHilight(psWidget, xOffset, yOffset);
	psWidget->UserData = player;
}

static void displayMuteState(WIDGET *psWidget, UDWORD xOffset, UDWORD yOffset)
{
	UDWORD player = psWidget->UserData;
	ASSERT_OR_RETURN(, player < MAX_CONNECTED_PLAYERS, "invalid player: %" PRIu32 "", player);

	UWORD ImageID = IMAGE_INTFAC_VOLUME_UP;
	if (!ingame.muteChat[player])
	{
		ImageID = IMAGE_INTFAC_VOLUME_UP;
	}
	else
	{
		ImageID = IMAGE_INTFAC_VOLUME_MUTE;
	}
	int x = xOffset + psWidget->x();
	int y = yOffset + psWidget->y();
	bool isHighlighted = (psWidget->getState() & WBUT_HIGHLIGHT) != 0;
	bool isDown = (psWidget->getState() & WBUT_DOWN) != 0;
	if (isHighlighted || isDown)
	{
		pie_UniTransBoxFill(x-2, y-2, x + 16 + 4, y + 16 + 4, (isDown) ? WZCOL_TRANSPARENT_BOX : pal_RGBA(255, 255, 255, 65));
	}
	iV_DrawImageFileAnisotropic(IntImages, ImageID, x + 1, y + 1, Vector2f{16,16});
}


// ////////////////////////////////////////////////////////////////////////////
// The menu's rules (shared with the HUD's players view)

bool multiMenuListsPlayer(uint32_t player)
{
	return isHumanPlayer(player) || (game.type == LEVEL_TYPE::SKIRMISH && player < game.maxPlayers && NetPlay.players[player].difficulty != AIDifficulty::DISABLED);
}

static bool multiMenuIsAlly(uint32_t player)
{
	return (selectedPlayer < MAX_PLAYERS && player < MAX_PLAYERS) && aiCheckAlliances(selectedPlayer, player);
}

MultiMenuLastColumn multiMenuLastColumn()
{
	/* Display player power instead of number of played games
	 * and number of units instead of ping when in debug mode
	 */
	if (gInputManager.debugManager().debugMappingsAllowed())  //Won't pass this when in both release and multiplayer modes
	{
		return MultiMenuLastColumn::Power;
	}
	return runningMultiplayer() ? MultiMenuLastColumn::Ping : MultiMenuLastColumn::Structures;
}

std::string multiMenuScoreText(uint32_t player)
{
	ASSERT_OR_RETURN("", player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
	// Let's use the real score for MP games
	if (Cheated && NetPlay.bComms)
	{
		return "(cheated)";
	}
	return astringf("%d", getMultiStats(player).recentScore);
}

std::string multiMenuKillsText(uint32_t player)
{
	ASSERT_OR_RETURN("", player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
	return astringf("%d", getMultiStats(player).recentKills);
}

std::string multiMenuUnitsText(uint32_t player)
{
	ASSERT_OR_RETURN("", player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
	//only show player's and allies' unit counts, and nobody elses.
	if (multiMenuIsAlly(player) || gInputManager.debugManager().debugMappingsAllowed())
	{
		return astringf("%d", getNumDroids(player) + getNumTransporterDroids(player));
	}
	return std::string();
}

std::string multiMenuLastColumnText(uint32_t player)
{
	ASSERT_OR_RETURN("", player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
	switch (multiMenuLastColumn())
	{
	case MultiMenuLastColumn::Power:
		// Player power
		return astringf("%u", (int)getPower(player));
	case MultiMenuLastColumn::Ping:
		// ping
		if (player != selectedPlayer && isHumanPlayer(player))
		{
			if (ingame.PingTimes[player] < PING_LIMIT)
			{
				return astringf("%d", ingame.PingTimes[player]);
			}
			return "∞";
		}
		return std::string();
	case MultiMenuLastColumn::Structures:
		// Structures
		if (multiMenuIsAlly(player) || gInputManager.debugManager().debugMappingsAllowed())
		{
			// NOTE, This tallys up *all* the structures you have. Test out via 'start with no base'.
			return astringf("%d", static_cast<int>(gameWorld.objects.structures[player].size()));
		}
		return std::string();
	}
	return std::string();
}

bool multiMenuHasChannel(uint32_t player)
{
	// - not configurable for self (obviously)
	// - players shouldn't configure channel to spectators
	const bool selectedPlayerIsSpectator = NetPlay.players[selectedPlayer].isSpectator;
	return (player != selectedPlayer) && (selectedPlayerIsSpectator || !NetPlay.players[player].isSpectator);
}

bool multiMenuHasAllianceControls(uint32_t player)
{
	return alliancesCanGiveAnything(game.alliance) && player != selectedPlayer && player < MAX_PLAYERS && !NetPlay.players[player].isSpectator;
}

bool multiMenuCanChangeAlliance(uint32_t player)
{
	//can't break alliances in 'Locked Teams' mode
	return multiMenuHasAllianceControls(player) && !alliancesFixed(game.alliance);
}

void multiMenuToggleAlliance(uint32_t player)
{
	ASSERT_OR_RETURN(, selectedPlayer < MAX_PLAYERS && player < MAX_PLAYERS, "Invalid player: %" PRIu32, player);
	UBYTE i = (UBYTE)(player);

	switch (alliances[selectedPlayer][i])
	{
	case ALLIANCE_BROKEN:
		requestAlliance((UBYTE)selectedPlayer, i, true, true);			// request an alliance
		break;
	case ALLIANCE_INVITATION:
		formAlliance((UBYTE)selectedPlayer, i, true, true, true);			// form an alliance
		break;
	case ALLIANCE_REQUESTED:
		breakAlliance((UBYTE)selectedPlayer, i, true, true);		// break an alliance
		break;
	case ALLIANCE_FORMED:
		breakAlliance((UBYTE)selectedPlayer, i, true, true);		// break an alliance
		break;
	default:
		break;
	}
}

bool multiMenuShowsGifts(uint32_t player)
{
	return multiMenuHasAllianceControls(player) && multiMenuIsAlly(player);
}

bool multiMenuCanGiveResearchAndRadar()
{
	return alliancesCanGiveResearchAndRadar(game.alliance);
}

bool multiMenuCanStartKickVote(uint32_t player)
{
	if (!NetPlay.isHost || player >= MAX_CONNECTED_PLAYERS)
	{
		return false;
	}
	// Allow the host to kick the AI only in a MP game, or if they activated cheats in a skirmish game
	return (NetPlay.bComms || Cheated) && (NetPlay.players[player].allocated || (NetPlay.players[player].allocated == false && NetPlay.players[player].ai != AI_OPEN));
}

bool multiMenuHasMute(uint32_t player)
{
	return player != selectedPlayer;
}

// ////////////////////////////////////////////////////////////////////////////

class MultiMenuDroidView: public WIDGET
{
public:
	MultiMenuDroidView(uint32_t player): player(player)
	{
		setGeometry(0, 0, 60, 32);
	}

	void display(int xOffset, int yOffset) override
	{
		// a droid of theirs.
		DroidList* displayDroidList = (player < MAX_PLAYERS) ? &gameWorld.objects.droids[player] : nullptr;
		if (!displayDroidList)
		{
			return;
		}
		auto displayDroidIt = std::find_if(displayDroidList->begin(), displayDroidList->end(), [](DROID* d)
		{
			return d->visibleForLocalDisplay();
		});

		auto centerX = xOffset + x() + width() / 2;
		auto y0 = yOffset + y();
		if (displayDroidIt != displayDroidList->end())
		{
			DROID* displayDroid = *displayDroidIt;
			pie_SetGeometricOffset(centerX, y0 + height() * 3 / 4);
			Vector3i rotation(-15, 45, 0);
			Position position(0, 0, BUTTON_DEPTH);  // Scale them.
			if (displayDroid->droidType == DROID_SUPERTRANSPORTER)
			{
				position.z = 7850;
			}
			else if (displayDroid->droidType == DROID_TRANSPORTER)
			{
				position.z = 4100;
			}

			displayComponentButtonObject(displayDroid, &rotation, &position, 100);
		}
		else if ((player < MAX_PLAYERS) && !gameWorld.objects.droids[player].empty())
		{
			// Show that they have droids, but not which droids, since we can't see them.
			iV_DrawImageTc(
				IntImages,
				IMAGE_GENERIC_TANK,
				IMAGE_GENERIC_TANK_TC,
				centerX - iV_GetImageWidth(IntImages, IMAGE_GENERIC_TANK) / 2,
				y0 + height() / 2 - iV_GetImageHeight(IntImages, IMAGE_GENERIC_TANK) / 2,
				pal_GetTeamColour(getPlayerColour(player))
			);
		}
	}

private:
	uint32_t player;
};

class MultiMenuGrid: public GridLayout
{
protected:
	MultiMenuGrid(): GridLayout() {}

public:
	static std::shared_ptr<MultiMenuGrid> make()
	{
		class make_shared_enabler: public MultiMenuGrid {};
		auto widget = std::make_shared<make_shared_enabler>();
		widget->initialize();
		return widget;
	}

private:
	const int32_t CELL_HORIZONTAL_PADDING = 8;

	struct PlayerWidgets
	{
		uint32_t player;
		std::shared_ptr<W_LABEL> name;
		std::shared_ptr<W_LABEL> score;
		std::shared_ptr<W_LABEL> kills;
		std::shared_ptr<W_LABEL> units;
		std::shared_ptr<W_LABEL> lastColumn;
	};

	void initialize()
	{
		auto margin = Margin(10, CELL_HORIZONTAL_PADDING);
		auto lastMargin = margin;
		lastMargin.right = CLOSE_WIDTH + 5;
		timerLabel = makeLabel("");
		timerLabel->setCanTruncate(false);
		powerLabel = makeLabel(_("Power"));
		pingLabel = makeLabel(_("Ping"));
		structsLabel = makeLabel(_("Structs"));
		place({0}, {0}, margin.wrap(Alignment::center().wrap(timerLabel)));
		place({1}, {0}, margin.wrap(makeLabel(_("Alliances"))));
		place({2}, {0}, Resize::width(100).wrap(margin.wrap(makeLabel(_("Score")))));
		place({3}, {0}, Resize::width(50).wrap(margin.wrap(makeLabel(_("Kills")))));
		place({4}, {0}, Resize::width(50).wrap(margin.wrap(makeLabel(_("Units")))));
		place({5}, {0}, Resize::width(50).wrap(lastMargin.wrap(powerLabel)));
		place({5}, {0}, Resize::width(50).wrap(lastMargin.wrap(pingLabel)));
		place({5}, {0}, Resize::width(50).wrap(lastMargin.wrap(structsLabel)));
		place({6}, {0}, Resize::width(16).wrap(lastMargin.wrap(makeLabel(""))));

		for (auto player = 0; player < MAX_CONNECTED_PLAYERS; player++)
		{
			if (multiMenuListsPlayer(player))
			{
				addPlayerWidgets(player, 1 + NetPlay.players[player].position);
			}
		}
	}

	std::shared_ptr<W_LABEL> makeLabel(const char *text)
	{
		auto label = std::make_shared<W_LABEL>();
		label->setString(text);
		label->setCanTruncate(true);
		label->setFontColour(WZCOL_TEXT_BRIGHT);
		return label;
	}

	std::shared_ptr<WIDGET> wrapGift(std::shared_ptr<WIDGET> gift)
	{
		auto alignment = Alignment(Alignment::Vertical::Center, Alignment::Horizontal::Center);
		return alignment.wrap(Margin(0, 1, 0, 0).wrap(gift));
	}

	void addPlayerWidgets(uint32_t player, uint32_t row)
	{
		auto nameGrid = std::make_shared<GridLayout>();
		char name[128];
		ssprintf(name, "%d: %s", NetPlay.players[player].position, getPlayerName(player));
		nameGrid->place({0, 1, false}, {0}, std::make_shared<MultiMenuDroidView>(player));
		auto nameLabel = makeLabel(name);
		nameGrid->place({1}, {0}, nameLabel);

		auto alliancesGrid = std::make_shared<GridLayout>();

		// add channel opener.
		if (multiMenuHasChannel(player))
		{
			W_BUTINIT sButInit;
			sButInit.width	= 35;
			sButInit.height = 24;
			sButInit.id		= MULTIMENU_CHANNEL + player;
			sButInit.pTip	= _("Channel");
			sButInit.pDisplay = displayChannelState;
			sButInit.UserData = player;

			auto channelButton = std::make_shared<W_BUTTON>(&sButInit);
			channelButton->addOnClickHandler([player](W_BUTTON&) {
				UBYTE i = (UBYTE)player;
				openchannels[i] = !openchannels[i];

				if (mouseDown(MOUSE_RMB)) // both buttons....
				{
					if (multiMenuCanStartKickVote(i))
					{
						inputLoseFocus();
						startKickVote(static_cast<uint32_t>(i));
						return;
					}
				}
			});
			alliancesGrid->place({0}, {0}, Margin(0, 1, 0, 0).wrap(channelButton));
		}

		if (multiMenuHasAllianceControls(player))
		{
			W_BUTINIT sButInit;
			//alliance
			sButInit.id		= MULTIMENU_ALLIANCE_BASE + player;
			sButInit.pTip	= _("Toggle Alliance State");
			sButInit.pDisplay = displayAllianceState;
			sButInit.UserData = player;
			sButInit.width	= 35;
			sButInit.height = 24;

			//can't break alliances in 'Locked Teams' mode
			if (multiMenuCanChangeAlliance(player))
			{
				auto allianceButton = std::make_shared<W_BUTTON>(&sButInit);
				allianceButton->addOnClickHandler([player](W_BUTTON& widg){
					multiMenuToggleAlliance(player);
				});
				alliancesGrid->place({1}, {0}, Margin(0, 1, 0, 0).wrap(allianceButton));
			}

			sButInit.pDisplay = intDisplayImageHilight;

			// add the gift buttons.
			sButInit.width	= 31;
			sButInit.height = 21;

			if (multiMenuCanGiveResearchAndRadar())
			{
				sButInit.id		= MULTIMENU_GIFT_RAD + player;
				sButInit.pTip	= _("Give Visibility Report");
				sButInit.UserData = PACKDWORD_TRI(0, IMAGE_MULTI_VIS_HI, IMAGE_MULTI_VIS);
				auto visGiftButton = std::make_shared<W_BUTTON>(&sButInit);
				visGiftButton->addOnClickHandler([player](W_BUTTON&) {
					sendGift(RADAR_GIFT, static_cast<uint8_t>(player));
				});
				alliancesGrid->place({2}, {0}, wrapGift(visGiftButton));

				sButInit.id		= MULTIMENU_GIFT_RES + player;
				sButInit.pTip	= _("Leak Technology Documents");
				sButInit.UserData = PACKDWORD_TRI(0, IMAGE_MULTI_TEK_HI , IMAGE_MULTI_TEK);
				auto resGiftButton = std::make_shared<W_BUTTON>(&sButInit);
				resGiftButton->addOnClickHandler([player](W_BUTTON&) {
					sendGift(RESEARCH_GIFT, static_cast<uint8_t>(player));
				});
				alliancesGrid->place({3}, {0}, wrapGift(resGiftButton));
			}

			sButInit.id		= MULTIMENU_GIFT_DRO + player;
			sButInit.pTip	= _("Hand Over Selected Units");
			sButInit.UserData = PACKDWORD_TRI(0, IMAGE_MULTI_DRO_HI , IMAGE_MULTI_DRO);
			auto droidGiftButton = std::make_shared<W_BUTTON>(&sButInit);
			droidGiftButton->addOnClickHandler([player](W_BUTTON&) {
				sendGift(DROID_GIFT, static_cast<uint8_t>(player));
			});
			alliancesGrid->place({4}, {0}, wrapGift(droidGiftButton));

			sButInit.id		= MULTIMENU_GIFT_POW + player;
			sButInit.pTip	= _("Give Power To Player");
			sButInit.UserData = PACKDWORD_TRI(0, IMAGE_MULTI_POW_HI , IMAGE_MULTI_POW);
			auto pwrGiftButton = std::make_shared<W_BUTTON>(&sButInit);
			pwrGiftButton->addOnClickHandler([player](W_BUTTON&) {
				sendGift(POWER_GIFT, static_cast<uint8_t>(player));
			});
			alliancesGrid->place({5}, {0}, wrapGift(pwrGiftButton));

			giftsUp[player] = true;				// note buttons are up!
		}

		auto scoreLabel = makeLabel("");
		scoreLabel->setTextAlignment(WzTextAlignment::WLAB_ALIGNRIGHT);
		auto killsLabel = makeLabel("");
		killsLabel->setTextAlignment(WzTextAlignment::WLAB_ALIGNRIGHT);
		auto unitsLabel = makeLabel("");
		unitsLabel->setTextAlignment(WzTextAlignment::WLAB_ALIGNRIGHT);
		auto lastColumnLabel = makeLabel("");
		lastColumnLabel->setTextAlignment(WzTextAlignment::WLAB_ALIGNRIGHT);
		playersWidgets.push_back({
			player,
			nameLabel,
			scoreLabel,
			killsLabel,
			unitsLabel,
			lastColumnLabel,
		});

		// chat mute button
		std::shared_ptr<WIDGET> muteWidget;
		if (multiMenuHasMute(player))
		{
			W_BUTINIT sButInit;
			sButInit.id		= MULTIMENU_PLAYER_MUTE_START + player;
			sButInit.pTip	= _("Toggle Chat Mute");
			sButInit.pDisplay = displayMuteState;
			sButInit.UserData = player;
			sButInit.width	= 18;
			sButInit.height = 18;
			auto muteButton = std::make_shared<W_BUTTON>(&sButInit);
			muteButton->addOnClickHandler([](W_BUTTON& button) {
				auto playerIdx = button.UserData;
				ASSERT_OR_RETURN(, playerIdx < MAX_CONNECTED_PLAYERS, "Invalid playerIdx: %" PRIu32, playerIdx);
				setPlayerMuted(playerIdx, !ingame.muteChat[playerIdx]);
			});
			muteWidget = muteButton;
		}
		else
		{
			muteWidget = std::make_shared<WIDGET>();
			muteWidget->setGeometry(0, 0, 0, 0);
		}

		Margin margin(0, CELL_HORIZONTAL_PADDING);
		place({0}, {row}, Margin(0, CELL_HORIZONTAL_PADDING, 0, 0).wrap(nameGrid));
		place({1}, {row}, margin.wrap(Alignment::center().wrap(alliancesGrid)));
		place({2}, {row}, margin.wrap(scoreLabel));
		place({3}, {row}, margin.wrap(killsLabel));
		place({4}, {row}, margin.wrap(unitsLabel));
		place({5}, {row}, margin.wrap(lastColumnLabel));
		place({6}, {row}, margin.wrap(Alignment::center().wrap(muteWidget)));
	}

	void updatePlayersWidgets()
	{
		for (auto &playerWidget: playersWidgets)
		{
			const auto color = GetPlayerTextColor((selectedPlayer < MAX_PLAYERS && playerWidget.player < MAX_PLAYERS) ? alliances[selectedPlayer][playerWidget.player] : 0, playerWidget.player);
			const bool isHuman = isHumanPlayer(playerWidget.player);
			const bool isAlly = multiMenuIsAlly(playerWidget.player);
			const bool isSelectedPlayer = playerWidget.player == selectedPlayer;

			playerWidget.name->setFontColour(color);
			playerWidget.score->setFontColour(color);
			playerWidget.kills->setFontColour(color);
			playerWidget.units->setFontColour(color);
			playerWidget.lastColumn->setFontColour(color);

			if (playerWidget.player >= MAX_PLAYERS)
			{
				continue;
			}

			playerWidget.score->setString(WzString::fromUtf8(multiMenuScoreText(playerWidget.player)));
			playerWidget.kills->setString(WzString::fromUtf8(multiMenuKillsText(playerWidget.player)));
			playerWidget.units->setString(WzString::fromUtf8(multiMenuUnitsText(playerWidget.player)));
			playerWidget.lastColumn->setString(WzString::fromUtf8(multiMenuLastColumnText(playerWidget.player)));

			auto lockedScreen = screenPointer.lock();

			if (isHuman || (game.type == LEVEL_TYPE::SKIRMISH && playerWidget.player < game.maxPlayers))
			{
				// alliance
				// manage buttons by showing or hiding them. gifts only in campaign,
				if (alliancesCanGiveAnything(game.alliance))
				{
					if (isAlly && !isSelectedPlayer && !giftsUp[playerWidget.player])
					{
						if (alliancesCanGiveResearchAndRadar(game.alliance))
						{
							widgReveal(lockedScreen, MULTIMENU_GIFT_RAD + playerWidget.player);
							widgReveal(lockedScreen, MULTIMENU_GIFT_RES + playerWidget.player);
						}
						widgReveal(lockedScreen, MULTIMENU_GIFT_DRO + playerWidget.player);
						widgReveal(lockedScreen, MULTIMENU_GIFT_POW + playerWidget.player);
						giftsUp[playerWidget.player] = true;
					}
					else if (!isAlly && !isSelectedPlayer && giftsUp[playerWidget.player])
					{
						if (alliancesCanGiveResearchAndRadar(game.alliance))
						{
							widgHide(lockedScreen, MULTIMENU_GIFT_RAD + playerWidget.player);
							widgHide(lockedScreen, MULTIMENU_GIFT_RES + playerWidget.player);
						}
						widgHide(lockedScreen, MULTIMENU_GIFT_DRO + playerWidget.player);
						widgHide(lockedScreen, MULTIMENU_GIFT_POW + playerWidget.player);
						giftsUp[playerWidget.player] = false;
					}
				}
			}

			// clean up widgets if player leaves while menu is up.
			if (!isHuman && !(game.type == LEVEL_TYPE::SKIRMISH && playerWidget.player < game.maxPlayers))
			{
				if (widgGetFromID(lockedScreen, MULTIMENU_CHANNEL + playerWidget.player) != nullptr)
				{
					widgDelete(lockedScreen, MULTIMENU_CHANNEL + playerWidget.player);
				}

				if (widgGetFromID(lockedScreen, MULTIMENU_ALLIANCE_BASE + playerWidget.player) != nullptr)
				{
					widgDelete(lockedScreen, MULTIMENU_ALLIANCE_BASE + playerWidget.player);
					widgDelete(lockedScreen, MULTIMENU_GIFT_RAD + playerWidget.player);
					widgDelete(lockedScreen, MULTIMENU_GIFT_RES + playerWidget.player);
					widgDelete(lockedScreen, MULTIMENU_GIFT_DRO + playerWidget.player);
					widgDelete(lockedScreen, MULTIMENU_GIFT_POW + playerWidget.player);
					giftsUp[playerWidget.player] = false;
				}
			}
		}
	}

public:
	void display(int xOffset, int yOffset) override
	{
		auto x0 = xOffset + x();
		auto y0 = yOffset + y();

		auto columns = getColumnOffsets();
		auto rows = getRowOffsets();
		const std::vector<glm::ivec4> lines = {
			glm::ivec4(x0, y0 + rows[1], x0 + width(), y0 + rows[1]),
			glm::ivec4(x0 + columns[1], y0, x0 + columns[1], y0 + height()),
			glm::ivec4(x0 + columns[2], y0, x0 + columns[2], y0 + height()),
			glm::ivec4(x0 + columns[3], y0, x0 + columns[3], y0 + height()),
			glm::ivec4(x0 + columns[4], y0, x0 + columns[4], y0 + height()),
			glm::ivec4(x0 + columns[5], y0, x0 + columns[5], y0 + height()),
			glm::ivec4(x0 + columns[6], y0, x0 + columns[6], y0 + height()),
		};

		iV_Lines(lines, WZCOL_BLACK);

#ifdef DEBUG
		char str[128];

		for (unsigned q = 0; q < 2; ++q)
		{
			unsigned xPos = 0;
			unsigned yPos = q * 12;
			bool isTotal = q != 0;

			char const *srText[2] = {_("Sent/Received per sec —"), _("Total Sent/Received —")};
			ssprintf(str, "%s", srText[q]);
			iV_DrawText(str, x0 + xPos, y0 + height() + yPos, font_small);
			xPos += iV_GetTextWidth(str, font_small) + 20;

			ssprintf(str, _("Traf: %lu/%lu"), NETgetStatistic(NetStatisticRawBytes, true, isTotal), NETgetStatistic(NetStatisticRawBytes, false, isTotal));
			iV_DrawText(str, x0 + xPos, y0 + height() + yPos, font_small);
			xPos += iV_GetTextWidth(str, font_small) + 20;

			ssprintf(str, _("Uncompressed: %lu/%lu"), NETgetStatistic(NetStatisticUncompressedBytes, true, isTotal), NETgetStatistic(NetStatisticUncompressedBytes, false, isTotal));
			iV_DrawText(str, x0 + xPos, y0 + height() + yPos, font_small);
			xPos += iV_GetTextWidth(str, font_small) + 20;

			ssprintf(str, _("Pack: %lu/%lu"), NETgetStatistic(NetStatisticPackets, true, isTotal), NETgetStatistic(NetStatisticPackets, false, isTotal));
			iV_DrawText(str, x0 + xPos, y0 + height() + yPos, font_small);
	}
#endif
	}

	void run(W_CONTEXT *context) override
	{
		char timerStr[128];
		getAsciiTime(timerStr, gameTime);
		timerLabel->setString(timerStr);
		updatePlayersWidgets();

		powerLabel->hide();
		pingLabel->hide();
		structsLabel->hide();
		switch (multiMenuLastColumn())
		{
		case MultiMenuLastColumn::Power:
			powerLabel->show();
			break;
		case MultiMenuLastColumn::Ping:
			pingLabel->show();
			break;
		case MultiMenuLastColumn::Structures:
			structsLabel->show();
			break;
		}
	}

private:
	std::shared_ptr<W_LABEL> timerLabel;
	std::shared_ptr<W_LABEL> powerLabel;
	std::shared_ptr<W_LABEL> pingLabel;
	std::shared_ptr<W_LABEL> structsLabel;
	std::vector<PlayerWidgets> playersWidgets;
};

constexpr int MULTIMENUFORM_INTERNAL_PADDING = 10;
constexpr int MULTIMENUFORM_PANEL_TABS_HEIGHT = 20;

class WzMultiWidget : public IntFormAnimated
{
public:
	WzMultiWidget(bool openAnimate = true)
	: IntFormAnimated(openAnimate)
	{ }
public:
	static std::shared_ptr<WzMultiWidget> make(bool openAnimate, std::function<void ()> closeButtonHandler);
protected:
	virtual void geometryChanged() override;
	virtual int32_t idealWidth() override;
	virtual int32_t idealHeight() override;
private:
	void initialize(std::function<void ()> closeButtonHandler);
	void switchAttachedPanel(const std::shared_ptr<WIDGET> newPanel);
private:
	std::shared_ptr<W_BUTTON> closeButton;
	std::shared_ptr<WzMultiMenuTabs> panelSwitcher;
	std::shared_ptr<MultiMenuGrid> multiMenuGrid;
	std::shared_ptr<WIDGET> teamStrategyViewWrapped;
	std::vector<std::shared_ptr<WIDGET>> panels;
	std::shared_ptr<WIDGET> currentlyAttachedPanel;
};

std::shared_ptr<WzMultiWidget> WzMultiWidget::make(bool openAnimate, std::function<void ()> closeButtonHandler)
{
	auto result = std::make_shared<WzMultiWidget>(openAnimate);
	result->initialize(closeButtonHandler);
	return result;
}

void WzMultiWidget::geometryChanged()
{
	if (closeButton)
	{
		closeButton->callCalcLayout();
	}
	if (panelSwitcher)
	{
		panelSwitcher->callCalcLayout();
	}
	for (auto& panel : panels)
	{
		int panelY0 = 0;
		if (panelSwitcher)
		{
			panelY0 += panelSwitcher->y() + panelSwitcher->height() + MULTIMENUFORM_INTERNAL_PADDING;
		}
		int panelHeight = std::min(panel->idealHeight(), height() - panelY0);
		panel->setGeometry(0, panelY0, width(), panelHeight);
	}
}

int32_t WzMultiWidget::idealWidth()
{
	int32_t maxPanelIdealWidth = 0;
	for (auto& panel : panels)
	{
		maxPanelIdealWidth = std::max(maxPanelIdealWidth, panel->idealWidth());
	}
	return maxPanelIdealWidth;
}

int32_t WzMultiWidget::idealHeight()
{
	int32_t result = 0;
	if (panelSwitcher)
	{
		result += MULTIMENUFORM_INTERNAL_PADDING + panelSwitcher->idealHeight() + MULTIMENUFORM_INTERNAL_PADDING;
	}
	int32_t maxPanelIdealHeight = 0;
	for (auto& panel : panels)
	{
		maxPanelIdealHeight = std::max(maxPanelIdealHeight, panel->idealHeight());
	}
	result += maxPanelIdealHeight + MULTIMENUFORM_INTERNAL_PADDING;
	return result;
}

void WzMultiWidget::switchAttachedPanel(const std::shared_ptr<WIDGET> newPanel)
{
	if (currentlyAttachedPanel)
	{
		detach(currentlyAttachedPanel);
	}
	currentlyAttachedPanel = newPanel;
	attach(newPanel, ChildZPos::Back);
}

void WzMultiWidget::initialize(std::function<void ()> closeButtonHandler)
{
	if (closeButtonHandler)
	{
		// Add the close button.
		W_BUTINIT sButInit;
		sButInit.id = MULTIMENU_CLOSE;
		sButInit.pTip = _("Close");
		sButInit.pDisplay = intDisplayImageHilight;
		sButInit.UserData = PACKDWORD_TRI(0, IMAGE_CLOSEHILIGHT , IMAGE_CLOSE);
		closeButton = std::make_shared<W_BUTTON>(&sButInit);
		closeButton->addOnClickHandler([closeButtonHandler](W_BUTTON&) {
			closeButtonHandler();
		});
		attach(closeButton);
		closeButton->setCalcLayout([](WIDGET *psButton) {
			auto psParent = psButton->parent();
			ASSERT_OR_RETURN(, psParent != nullptr, "No parent");
			psButton->setGeometry(psParent->width() - CLOSE_WIDTH, 0, CLOSE_WIDTH, CLOSE_HEIGHT);
		});
	}

	multiMenuGrid = MultiMenuGrid::make();
	panels.push_back(multiMenuGrid);

	bool allowAIsForTeamStrategy = !NetPlay.bComms;
	if (gameHasTeamStrategyView(allowAIsForTeamStrategy))
	{
		auto teamStrategyView = createTeamStrategyView(allowAIsForTeamStrategy);
		if (teamStrategyView)
		{
			transformTeamStrategyViewMode(teamStrategyView, true);
			teamStrategyViewSetBackgroundColor(teamStrategyView, pal_RGBA(25, 0, 110, 180));
			teamStrategyViewWrapped = Margin(0, 10).wrap(teamStrategyView);
			panels.push_back(teamStrategyViewWrapped);
		}
	}

	if (teamStrategyViewWrapped)
	{
		// add tabs
		panelSwitcher = std::make_shared<WzMultiMenuTabs>(0);
		attach(panelSwitcher);
		panelSwitcher->setButtonAlignment(MultibuttonWidget::ButtonAlignment::CENTER_ALIGN);
		panelSwitcher->addButton(0, WzPanelTabButton::make(_("Players View")));
		panelSwitcher->addButton(1, WzPanelTabButton::make(_("Team Strategy")));
		panelSwitcher->choose(0);
		panelSwitcher->addOnChooseHandler([](MultibuttonWidget& widget, int newValue){
			// Switch actively-displayed panel
			auto weakParent = std::weak_ptr<WIDGET>(widget.parent());
			widgScheduleTask([newValue, weakParent](){
				auto strongParent = std::dynamic_pointer_cast<WzMultiWidget>(weakParent.lock());
				ASSERT_OR_RETURN(, strongParent != nullptr, "Parent doesn't exist?");
				strongParent->switchAttachedPanel(strongParent->panels[newValue]);
			});
		});
		panelSwitcher->setCalcLayout(LAMBDA_CALCLAYOUT_SIMPLE({
			auto psParent = std::dynamic_pointer_cast<WzMultiWidget>(psWidget->parent());
			ASSERT_OR_RETURN(, psParent != nullptr, "No parent");
			int panelSwitcherWidth = psWidget->idealWidth();
			int panelSwitcherX0 = (psParent->width() - panelSwitcherWidth) / 2;
			psWidget->setGeometry(panelSwitcherX0, MULTIMENUFORM_INTERNAL_PADDING, panelSwitcherWidth, MULTIMENUFORM_PANEL_TABS_HEIGHT);
		}));
	}

	switchAttachedPanel(multiMenuGrid);
}

std::shared_ptr<IntFormAnimated> intCreateMultiMenuForm(std::function<void ()> closeButtonHandler)
{
	auto form = WzMultiWidget::make(true, closeButtonHandler);
	return form;
}

bool intAddMultiMenu()
{
	//check for already open.
	if (widgGetFromID(psWScreen, MULTIMENU_FORM))
	{
		intCloseMultiMenu();
		return true;
	}

	if (intMode != INT_INTELMAP)
	{
		intResetScreen(false);
	}

	auto form = intCreateMultiMenuForm([]() {
		widgScheduleTask([]() {
			intCloseMultiMenu();
		});
	});
	form->id = MULTIMENU_FORM;
	form->setCalcLayout([](WIDGET *form) {
		auto width = std::min((int32_t)screenWidth - 20, form->idealWidth());
		auto height = form->idealHeight();
		form->setGeometry((screenWidth - width) / 2, MULTIMENU_FORM_Y, width, height);
	});

	psWScreen->psForm->attach(form);

	intShowPowerBar();						// add power bar

	if (intMode != INT_INTELMAP)
	{
		intMode		= INT_MULTIMENU;			// change interface mode.
	}
	MultiMenuUp = true;
	return true;
}

// ////////////////////////////////////////////////////////////////////////////
void intCloseMultiMenuNoAnim()
{
	widgDelete(psWScreen, MULTIMENU_FORM);
	if (!MultiMenuUp)
	{
		return;
	}
	MultiMenuUp = false;
	if (intMode != INT_INTELMAP)
	{
		intMode		= INT_NORMAL;
	}
}


// ////////////////////////////////////////////////////////////////////////////
bool intCloseMultiMenu()
{
	if (!MultiMenuUp)
	{
		return true;
	}

	// Start the window close animation.
	IntFormAnimated *form = (IntFormAnimated *)widgGetFromID(psWScreen, MULTIMENU_FORM);
	if (form != nullptr)
	{
		form->closeAnimateDelete();
		MultiMenuUp  = false;
	}

	if (intMode != INT_INTELMAP)
	{
		intMode		= INT_NORMAL;
	}
	return true;
}
