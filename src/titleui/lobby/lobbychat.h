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

#ifndef __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYCHAT_H__
#define __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYCHAT_H__

/**
 * The lobby's chat: the room's messages, a field to type in, Quick Chat, and a button for Chat options (the host's)
 * or Mute (everyone else's). Typed messages that are hidden (from a muted player, or one on Quick Chat only) fold into
 * one line that counts them. It's one widget whichever layout the screen puts it in, and keeps its messages while the
 * lobby is open.
 */

#include "lobbymodel.h"

#include "src/console.h"
#include "src/multiint.h"
#include "src/titleui/menu/menuwidgets.h"

#include <functional>
#include <memory>
#include <vector>

class MenuFadeScrollList;
class LobbyChatBar;
class LobbyTextField;
struct W_SCREEN;
class W_FORM;

/// What the field may send
enum class LobbyChatMode : uint8_t
{
	Closed,             ///< before hosting starts
	FreeChat,
	HostOnly,           ///< the host set you to Quick Chat only: typing goes to the host alone
	LocalQuickChatOnly, ///< your Options set Quick Chat only
};

class LobbyChat : public WIDGET
{
public:
	static std::shared_ptr<LobbyChat> make();
	~LobbyChat() override;

	void addMessage(const RoomMessage &message);
	/// A typed message from `sender` that wasn't shown
	void noteHidden(uint32_t sender);
	/// Shows the view's send mode, and the header's button
	void update(const LobbyView &view);
	/// Forgets the messages (a new lobby)
	static void clearHistory();

	void startTyping();
	void openQuickChat();
	void closeQuickChat();
	bool typing() const;
	/// A message can be typed (the chat is open)
	bool canType() const;
	/// Esc ended the last typing: the screen leaves the field alone until you choose it again
	bool typingDismissed() const { return dismissed; }
	/// The height of a closed chat with its title and two lines
	int closedMinHeight() const;

	/// Ctrl+Enter in the field: Ready, with the typed text kept
	std::function<void ()> onReady;

	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;

	/// The header button, field and Quick Chat button, for tests (screen coordinates)
	std::vector<std::pair<std::string, WzRect>> parts() const;

private:
	void initialize();
	void setMode(LobbyChatMode mode, bool announce);
	void showLine(size_t index);
	void rebuildLines();
	void send(const WzString &text);
	/// Enter in the field: sends the text, or with Ctrl, Ready
	void commit(const WzString &text);
	void openOptions(WIDGET &anchor);
	void openLineMenu(size_t index, WIDGET &anchor);
	int headerHeight() const;
	int footerHeight() const;
	/// Whether the field (or chat bar) shows: a closed chat too short for three lines leaves it out
	bool footerShown() const;
	/// The Modern skin's chat bar and quick chat (as in a game), or the Classic field and panel
	static bool modernBar();

	std::shared_ptr<MenuFadeScrollList> list;
	std::shared_ptr<LobbyTextField> field;
	std::shared_ptr<MenuButton> quickChatButton;
	std::shared_ptr<LobbyChatBar> bar;
	std::shared_ptr<MenuChip> optionsChip;
	std::shared_ptr<CONSOLE_MESSAGE_LISTENER> consoleListener;
	std::shared_ptr<W_SCREEN> quickChatScreen;
	std::shared_ptr<WIDGET> quickChatForm;
	bool quickChatModern = false;   ///< which quick chat the screen holds
	MenuText titleText{MenuFont::Eyebrow};
	MenuText closedText{MenuFont::Body};
	MenuText closedNote{MenuFont::Small}; ///< in the header, when the footer doesn't show
	LobbyChatMode mode = LobbyChatMode::FreeChat;
	LobbyView shown;
	bool hasView = false;
	bool dismissed = false;
	int shownWidth = -1;
	uint32_t skinGeneration = UINT32_MAX;
};

/// Chat options for the view: how you see typed chat, and the host's free chat for new players, everyone, and each
/// player. Opens under `anchor`
void lobbyOpenChatOptions(WIDGET &anchor, const LobbyView &view);

#endif // __INCLUDED_SRC_TITLEUI_LOBBY_LOBBYCHAT_H__
