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

#include "lobbychat.h"
#include "lobbymenus.h"
#include "lobbywidgets.h"

#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/netplay/netplay.h"
#include "lib/widget/editbox.h"
#include "lib/widget/form.h"
#include "lib/widget/paragraph.h"
#include "lib/widget/scrollablelist.h"

#include "src/hci/quickchat.h"
#include "src/hud/hudquickchat.h"
#include "src/hud/hudskin.h"
#include "src/hud/intel/intelkit.h"
#include "src/multilobbyactions.h"
#include "src/multilobbycommands.h"
#include "src/knownplayers.h"
#include "src/multiplay.h"
#include "src/multistat.h"
#include "src/titleui/menu/menulist.h"
#include "src/warzoneconfig.h"

#include <algorithm>

namespace
{

enum class HiddenKind : uint8_t
{
	None,
	Muted,          ///< you hid their chat
	Unconfirmed,    ///< their identity isn't verified to you, past the grace period
	QuickChatOnly,  ///< the host set them to Quick Chat only
	YourSetting,    ///< your Options hide all typed chat
};

struct ChatEntry
{
	nonstd::optional<RoomMessage> message;
	std::string alias;   ///< your alias for the sender, as it was when the message came
	HiddenKind hidden = HiddenKind::None;
	int hiddenCount = 0;
};

std::vector<ChatEntry> history;
LobbyChatMode lastMode = LobbyChatMode::FreeChat;
const size_t MAX_HISTORY = 500;

HiddenKind hiddenKindFor(uint32_t sender)
{
	if (isLocalQuickChatOnlyMode())
	{
		return HiddenKind::YourSetting;
	}
	if (sender < MAX_CONNECTED_PLAYERS && ingame.muteChat[sender])
	{
		return HiddenKind::Muted;
	}
	if (sender < MAX_CONNECTED_PLAYERS && isUnconfirmedSender(sender))
	{
		return HiddenKind::Unconfirmed;
	}
	return HiddenKind::QuickChatOnly;
}

WzString hiddenText(HiddenKind kind, int count)
{
	switch (kind)
	{
	case HiddenKind::Muted:
		return WzString::fromUtf8(astringf(ngettext("%d message from a player you muted hidden", "%d messages from players you muted hidden", count), count));
	case HiddenKind::Unconfirmed:
		return WzString::fromUtf8(astringf(ngettext("%d message from a player whose identity isn't confirmed hidden", "%d messages from players whose identities aren't confirmed hidden", count), count));
	case HiddenKind::QuickChatOnly:
		return WzString::fromUtf8(astringf(ngettext("%d message from a player on Quick Chat only hidden", "%d messages from players on Quick Chat only hidden", count), count));
	case HiddenKind::YourSetting:
		return WzString::fromUtf8(astringf(ngettext("%d typed message hidden by your Quick Chat only setting", "%d typed messages hidden by your Quick Chat only setting", count), count));
	case HiddenKind::None:
		break;
	}
	return WzString();
}

/// Its children drawn and run by the Modern HUD skin, as in a game (the chat bar and quick chat, on a title screen)
class ModernHudScope : public WIDGET
{
public:
	void runRecursive(W_CONTEXT *psContext) override
	{
		HudSkinScope scope(modernHudSkin());
		WIDGET::runRecursive(psContext);
	}

	void displayRecursive(WidgetGraphicsContext const &context) override
	{
		HudSkinScope scope(modernHudSkin());
		WIDGET::displayRecursive(context);
	}
};

void displayNothing(WIDGET *, UDWORD, UDWORD) {}

/// Below this width the chat bar's Quick chat button is an icon, without the Tab hint
constexpr int BAR_COMPACT_WIDTH = 480;
/// Below this width (the room left of the bar's right edge) the quick chat's sections are a narrower rail
constexpr int BAR_QUICK_CHAT_WIDTH = 640;

}

/// The Modern skin's chat bar, as the in-game one (src/hud/hudchatbar.cpp) draws it: a chat icon and the field, with
/// the Tab hint while typing and the Quick chat button at the right. No Team / All: the lobby's chat goes to everyone
class LobbyChatBar : public ModernHudScope
{
public:
	static constexpr int HEIGHT = 38;
	static constexpr int HEIGHT_COMPACT = 36;

	std::function<void (const WzString &)> onCommit;
	std::function<void ()> onQuickChat;
	std::function<void ()> onEscape; ///< Esc ended the editing

	static std::shared_ptr<LobbyChatBar> make()
	{
		auto bar = std::make_shared<LobbyChatBar>();
		bar->initialize();
		return bar;
	}

	void setCompact(bool value)
	{
		if (compact == value)
		{
			return;
		}
		compact = value;
		quickButton->setLabel(compact ? std::string() : std::string(_("Quick chat")));
		geometryChanged();
	}

	void setPlaceholder(const WzString &text, bool lockedIcon)
	{
		placeholder = text;
		fitPlaceholder();
		lockIcon = lockedIcon;
	}

	void setLocked(bool value)
	{
		locked = value;
		if (locked && box->isEditing())
		{
			box->stopEditing();
		}
		box->setState(locked ? WEDBS_DISABLE : 0);
		quickButton->setState(locked ? WBUT_DISABLE : 0);
	}

	bool editing() const
	{
		return box->isEditing();
	}

	void setText(const WzString &text)
	{
		box->setString(text);
	}

	void stopEditing()
	{
		if (box->isEditing())
		{
			box->stopEditing();
		}
	}

	void startEditing()
	{
		if (locked || box->isEditing())
		{
			return;
		}
		W_CONTEXT context = W_CONTEXT::ZeroContext();
		context.mx = box->screenPosX() + box->width();
		context.my = box->screenPosY();
		box->simulateClick(&context, true);
	}

	std::shared_ptr<WIDGET> fieldWidget() const { return box; }
	std::shared_ptr<WIDGET> quickChatWidget() const { return quickButton; }

	void geometryChanged() override
	{
		const int h = height();
		const int x0 = PAD;
		int x1 = width() - PAD;
		const int bh = quickButton->idealHeight();
		const int bw = compact ? bh + 8 : quickButton->idealWidth();
		quickButton->setGeometry(x1 - bw, (h - bh) / 2, bw, bh);
		x1 -= bw + 8;
		if (!compact)
		{
			hintText.setText(WzString::fromUtf8(_("quick chat")), font_small);
			x1 -= intelkit::keyCapWidth(hintKey, _("Tab")) + 5 + hintText.width() + 10;
		}
		// (The icon, then the box)
		const int iconSpace = ICON + 14;
		box->setGeometry(x0 + iconSpace, 4, std::max(40, x1 - x0) - iconSpace - 6, h - 8);
		fitPlaceholder();
	}

	void display(int xOffset, int yOffset) override
	{
		const HudColors &colors = intelkit::skin().colors();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const bool typing = editing();
		pie_DrawRoundedBox(static_cast<float>(rect.x()), static_cast<float>(rect.y()), static_cast<float>(rect.right()), static_cast<float>(rect.bottom()),
		                   intelkit::alpha(colors.panelBackground, 245), 6.f, typing ? intelkit::alpha(colors.accent, 190) : pal_RGBA(120, 150, 190, 64), 1.f);
		const WzRect iconRect(rect.x() + PAD + 8, rect.y() + (rect.height() - ICON) / 2, ICON, ICON);
		const PIELIGHT iconColor = typing ? colors.accent : colors.textSecondary;
		if (lockIcon)
		{
			currentMenuSkin().drawIcon(MenuIcon::Lock, iconRect, iconColor);
		}
		else
		{
			intelkit::skin().drawNamedIcon("chat", iconRect, iconColor);
		}
		box->setTextColor(locked ? colors.textSecondary : colors.textPrimary);
		box->setCursorColor(colors.accent);
		if (!compact && typing)
		{
			const int textRight = rect.x() + quickButton->x() - 10;
			const float baseline = std::round(rect.y() + rect.height() / 2.f - hintText.lineSize() / 2.f - hintText.aboveBase());
			const int textX = textRight - hintText.width();
			hintText.render(static_cast<float>(textX), baseline, colors.textSecondary);
			const int keyX = textX - 5 - intelkit::keyCapWidth(hintKey, _("Tab"));
			intelkit::drawKeyCap(hintKey, _("Tab"), keyX, rect.y() + rect.height() / 2);
		}
		if (box->getString().isEmpty() && !placeholderText.getText().isEmpty())
		{
			// (drawn here, as the edit box draws a disabled box's placeholder in the original menus' dark lavender)
			PIELIGHT muted = colors.textSecondary;
			muted.byte.a = 170;
			const int boxY = rect.y() + box->y();
			const float baseline = std::round(boxY + box->height() / 2.f - placeholderText.lineSize() / 2.f - placeholderText.aboveBase());
			placeholderText.render(static_cast<float>(rect.x() + box->x() + 4), baseline, muted);
		}
	}

private:
	static constexpr int PAD = 6;
	static constexpr int ICON = 15;

	/// The placeholder, cut to the box with an ellipsis
	void fitPlaceholder()
	{
		const int room = box->width() - 12;
		WzString text = placeholder;
		if (room > 0 && static_cast<int>(iV_GetTextWidth(text, font_regular)) > room)
		{
			const WzString ellipsis = WzString::fromUtf8("\u2026");
			while (!text.isEmpty() && static_cast<int>(iV_GetTextWidth(text + ellipsis, font_regular)) > room)
			{
				text.truncate(text.length() - 1);
			}
			text = text.trimmed() + ellipsis;
		}
		placeholderText.setText(text, font_regular);
	}

	WzString placeholder;
	WzText placeholderText;

	void initialize()
	{
		std::weak_ptr<LobbyChatBar> weakSelf = std::static_pointer_cast<LobbyChatBar>(shared_from_this());
		W_EDBINIT init;
		init.FontID = font_regular;
		init.pBoxDisplay = displayNothing;
		box = std::make_shared<W_EDITBOX>(&init);
		box->setMaxStringSize(MAX_CONSOLE_STRING_LENGTH - 1);
		// Swallow the Enter or Esc that ends editing, as the screen runs after the bar and would act on it too
		// (ex. Esc would leave the lobby)
		box->setOnReturnHandler([weakSelf](W_EDITBOX &widg) {
			inputLoseFocus();
			auto self = weakSelf.lock();
			if (!self || self->locked)
			{
				return;
			}
			const WzString text = widg.getString();
			widg.setString(WzString());
			if (self->onCommit)
			{
				self->onCommit(text);
			}
		});
		box->setOnEscapeHandler([weakSelf](W_EDITBOX &widg) {
			inputLoseFocus();
			widg.stopEditing();
			auto self = weakSelf.lock();
			if (self && self->onEscape)
			{
				self->onEscape();
			}
		});
		box->setOnTabHandler([weakSelf](W_EDITBOX &) -> bool {
			widgScheduleTask([weakSelf]() {
				auto self = weakSelf.lock();
				if (self && self->onQuickChat)
				{
					self->onQuickChat();
				}
			});
			return true;
		});
		attach(box);

		quickButton = intelkit::IntelButton::make(_("Quick chat"), "quick-chat", false, HEIGHT - 2 * PAD);
		quickButton->setTip(_("Quick Chat (Tab)"));
		quickButton->addOnClickHandler([weakSelf](W_BUTTON &) {
			widgScheduleTask([weakSelf]() {
				auto self = weakSelf.lock();
				if (self && self->onQuickChat)
				{
					self->onQuickChat();
				}
			});
		});
		attach(quickButton);
	}

	std::shared_ptr<W_EDITBOX> box;
	std::shared_ptr<intelkit::IntelButton> quickButton;
	WzText hintKey;
	WzText hintText;
	bool compact = false;
	bool locked = false;
	bool lockIcon = false;
};

namespace
{

/// A message in the list: a paragraph that wraps to the list's width
class ChatLine : public WIDGET
{
public:
	std::shared_ptr<Paragraph> paragraph;

	void geometryChanged() override
	{
		if (paragraph && paragraph->width() != width())
		{
			paragraph->setGeometry(0, 0, width(), 0);
		}
	}

	int32_t idealHeight() override
	{
		if (!paragraph)
		{
			return 0;
		}
		if (paragraph->width() != width())
		{
			paragraph->setGeometry(0, 0, width(), 0);
		}
		return paragraph->height() + std::max(1, currentMenuSkin().metrics().gap / 4);
	}
};

}

std::shared_ptr<LobbyChat> LobbyChat::make()
{
	auto chat = std::make_shared<LobbyChat>();
	chat->initialize();
	return chat;
}

LobbyChat::~LobbyChat()
{
	consoleRemoveMessageListener(consoleListener);
	if (quickChatScreen)
	{
		widgRemoveOverlayScreen(quickChatScreen);
	}
}

void LobbyChat::clearHistory()
{
	history.clear();
	lastMode = LobbyChatMode::FreeChat;
}

void LobbyChat::initialize()
{
	std::weak_ptr<LobbyChat> weak = std::static_pointer_cast<LobbyChat>(shared_from_this());
	titleText.setText(_("Chat"));
	closedText.setText(_("Chat opens when you start hosting."));
	closedNote.setText(_("Chat opens when you start hosting"));

	list = MenuFadeScrollList::make();
	list->setItemSpacing(0);
	list->list()->setStickToBottom(true);
	attach(list);

	field = LobbyTextField::make(_("Say something to everyone in the lobby"), MenuIcon::Chat, MAX_CONSOLE_STRING_LENGTH - 1);
	field->setClearsOnCommit(true);
	field->setOnCommit([weak](LobbyTextField &, const WzString &text) {
		if (auto self = weak.lock())
		{
			self->commit(text);
		}
	});
	field->setOnEscape([weak]() {
		if (auto self = weak.lock())
		{
			self->dismissed = true;
		}
	});
	field->setOnTab([weak]() {
		if (auto self = weak.lock())
		{
			self->openQuickChat();
		}
	});
	attach(field);

	quickChatButton = MenuButton::make(_("Quick Chat"), MenuButtonKind::Secondary, MenuIcon::Chat);
	quickChatButton->setTip(_("Quick Chat (Tab)"));
	quickChatButton->setOnClick([weak](MenuControl &) {
		if (auto self = weak.lock())
		{
			widgScheduleTask([weak]() {
				if (auto chat = weak.lock())
				{
					chat->openQuickChat();
				}
			});
		}
	});
	attach(quickChatButton);

	bar = LobbyChatBar::make();
	bar->onCommit = [weak](const WzString &text) {
		if (auto self = weak.lock())
		{
			self->commit(text);
		}
	};
	bar->onEscape = [weak]() {
		if (auto self = weak.lock())
		{
			self->dismissed = true;
		}
	};
	bar->onQuickChat = [weak]() {
		if (auto self = weak.lock())
		{
			self->openQuickChat();
		}
	};
	bar->setPlaceholder(field->placeholder(), false);
	attach(bar);

	optionsChip = MenuChip::make(_("Chat options"), false);
	optionsChip->setOnClick([weak](MenuControl &anchor) {
		if (auto self = weak.lock())
		{
			self->openOptions(anchor);
		}
	});
	attach(optionsChip);

	consoleListener = std::make_shared<CONSOLE_MESSAGE_LISTENER>([weak](ConsoleMessage const &message) {
		if (auto self = weak.lock())
		{
			self->addMessage(buildMessage(message.sender, message.text));
		}
	});
	consoleAddMessageListener(consoleListener);

	// The mode the chat had (ex. back from the structure limits), with its field and buttons, without announcing it
	setMode(lastMode, false);
	rebuildLines();
}

bool LobbyChat::modernBar()
{
	return currentMenuSkin().id() == MenuSkinId::Modern;
}

bool LobbyChat::typing() const
{
	return field->editing() || bar->editing();
}

bool LobbyChat::canType() const
{
	return mode != LobbyChatMode::Closed;
}

void LobbyChat::commit(const WzString &text)
{
	// (the field cleared the key state as it ended: Ctrl is read again)
	inputRestoreMetaKeyState();
	if (!(keyDown(KEY_LCTRL) || keyDown(KEY_RCTRL)))
	{
		send(text);
		return;
	}
	// Ctrl+Enter: Ready, and the text stays for later (put back once the field has ended its editing)
	std::weak_ptr<LobbyChat> weak = std::static_pointer_cast<LobbyChat>(shared_from_this());
	widgScheduleTask([weak, text]() {
		if (auto self = weak.lock())
		{
			if (modernBar())
			{
				self->bar->setText(text);
			}
			else
			{
				self->field->setText(text);
			}
			if (self->onReady)
			{
				self->onReady();
			}
		}
	});
}

void LobbyChat::startTyping()
{
	if (mode == LobbyChatMode::Closed)
	{
		return;
	}
	if (modernBar())
	{
		bar->startEditing();
	}
	else
	{
		field->startEditing();
	}
}

/// Your alias for a message's sender: a verified identity, outside a blind lobby
static std::string senderAlias(const RoomMessage &message)
{
	if (message.type != RoomMessagePlayer || !message.sender || message.sender->isDetached() || game.blindMode != BLIND_MODE::NONE)
	{
		return std::string();
	}
	const uint32_t sender = message.sender->originalIndex();
	if (sender == selectedPlayer || sender >= MAX_CONNECTED_PLAYERS || !ingame.VerifiedIdentity[sender])
	{
		return std::string();
	}
	const PLAYERSTATS &stats = getMultiStats(sender);
	if (stats.identity.empty())
	{
		return std::string();
	}
	const auto label = getIdentityLabel(stats.identity.id());
	return label.has_value() ? label->alias : std::string();
}

void LobbyChat::addMessage(const RoomMessage &message)
{
	ChatEntry entry;
	entry.message = message;
	entry.alias = senderAlias(message);
	history.push_back(entry);
	if (history.size() > MAX_HISTORY)
	{
		history.erase(history.begin());
		rebuildLines();
		return;
	}
	showLine(history.size() - 1);
}

void LobbyChat::noteHidden(uint32_t sender)
{
	const HiddenKind kind = hiddenKindFor(sender);
	if (!history.empty() && history.back().hidden == kind)
	{
		// The last line counts one more
		++history.back().hiddenCount;
		rebuildLines();
		return;
	}
	ChatEntry entry;
	entry.hidden = kind;
	entry.hiddenCount = 1;
	history.push_back(entry);
	showLine(history.size() - 1);
}

void LobbyChat::showLine(size_t index)
{
	if (index >= history.size())
	{
		return;
	}
	const ChatEntry &entry = history[index];
	MenuSkin &skin = currentMenuSkin();
	const MenuColors &c = skin.colors();
	auto paragraph = std::make_shared<Paragraph>();
	paragraph->setShadeColour(pal_RGBA(0, 0, 0, 0));
	paragraph->setFont(skin.font(MenuFont::Body));
	if (entry.hidden != HiddenKind::None)
	{
		paragraph->setFontColour(c.label);
		paragraph->addText(hiddenText(entry.hidden, entry.hiddenCount));
	}
	else if (entry.message.has_value())
	{
		const RoomMessage &message = entry.message.value();
		switch (message.type)
		{
		case RoomMessagePlayer:
		{
			if (!message.sender)
			{
				break;
			}
			const PLAYER &sender = *(*message.sender).operator->();
			const bool spectator = sender.isSpectator && !message.sender->isHost();
			paragraph->setFont(skin.font(MenuFont::BodyBold));
			const PIELIGHT nameColour = spectator ? c.text2 : pal_GetTeamColour(sender.colour);
			paragraph->setFontColour(nameColour);
			if (!entry.alias.empty() && entry.alias != sender.name)
			{
				// Their name, then your alias for them, dimmed
				paragraph->addText(WzString::fromUtf8(sender.name));
				paragraph->setFont(skin.font(MenuFont::Body));
				paragraph->setFontColour(c.label);
				paragraph->addText(WzString::fromUtf8(astringf(" (%s)", entry.alias.c_str())));
				paragraph->setFont(skin.font(MenuFont::BodyBold));
				paragraph->setFontColour(nameColour);
				paragraph->addText(WzString::fromUtf8(spectator ? std::string(" ") + _("(spectator):") : std::string(":")));
			}
			else
			{
				const std::string name = spectator ? astringf(_("%s (spectator):"), sender.name) : astringf("%s:", sender.name);
				paragraph->addText(WzString::fromUtf8(name));
			}
			paragraph->setFont(skin.font(MenuFont::Body));
			paragraph->setFontColour(spectator ? c.text2 : c.text);
			paragraph->addText(WzString::fromUtf8(" " + message.text));
			break;
		}
		case RoomMessageSystem:
			paragraph->setFontColour(c.text2);
			paragraph->addText(WzString::fromUtf8(message.text));
			break;
		case RoomMessageNotify:
		default:
			paragraph->setFontColour(c.gold);
			paragraph->addText(WzString::fromUtf8(message.text));
			break;
		}
	}
	std::weak_ptr<LobbyChat> weak = std::static_pointer_cast<LobbyChat>(shared_from_this());
	paragraph->addOnClickHandler([weak, index](Paragraph &clicked, WIDGET_KEY) {
		if (auto self = weak.lock())
		{
			self->openLineMenu(index, clicked);
		}
	});
	auto line = std::make_shared<ChatLine>();
	line->paragraph = paragraph;
	line->attach(paragraph);
	list->addItem(line);
}

void LobbyChat::rebuildLines()
{
	list->clear();
	for (size_t i = 0; i < history.size(); ++i)
	{
		showLine(i);
	}
}

void LobbyChat::send(const WzString &text)
{
	if (text.isEmpty())
	{
		return;
	}
	WzString message = text;
	switch (mode)
	{
	case LobbyChatMode::Closed:
		return;
	case LobbyChatMode::HostOnly:
	case LobbyChatMode::LocalQuickChatOnly:
		// Typed chat goes to the host alone
		if (!message.startsWith(LOBBY_COMMAND_PREFIX "hostmsg"))
		{
			message = WzString::fromUtf8(LOBBY_COMMAND_PREFIX "hostmsg ") + message;
		}
		break;
	case LobbyChatMode::FreeChat:
		break;
	}
	sendRoomChatMessage(message.toUtf8().c_str(), mode != LobbyChatMode::FreeChat);
}

void LobbyChat::setMode(LobbyChatMode newMode, bool announce)
{
	if (newMode == mode)
	{
		return;
	}
	const LobbyChatMode prior = mode;
	mode = newMode;
	lastMode = newMode;
	switch (mode)
	{
	case LobbyChatMode::Closed:
		field->setPlaceholder(_("Chat opens when you start hosting"));
		field->setIcon(MenuIcon::Chat);
		break;
	case LobbyChatMode::FreeChat:
		field->setPlaceholder(_("Say something to everyone in the lobby"));
		field->setIcon(MenuIcon::Chat);
		break;
	case LobbyChatMode::HostOnly:
		field->setPlaceholder(_("Quick Chat only, set by the host. Typed messages go to the host"));
		field->setIcon(MenuIcon::Lock);
		break;
	case LobbyChatMode::LocalQuickChatOnly:
		field->setPlaceholder(_("Quick Chat only, set in your Options. Typed messages go to the host"));
		field->setIcon(MenuIcon::Lock);
		break;
	}
	field->setLocked(mode == LobbyChatMode::Closed);
	quickChatButton->setDisabled(mode == LobbyChatMode::Closed);
	bar->setPlaceholder(field->placeholder(), mode == LobbyChatMode::HostOnly || mode == LobbyChatMode::LocalQuickChatOnly);
	bar->setLocked(mode == LobbyChatMode::Closed);
	geometryChanged();
	if (!announce)
	{
		return;
	}
	switch (mode)
	{
	case LobbyChatMode::Closed:
		break;
	case LobbyChatMode::HostOnly:
		displayRoomSystemMessage(_("The host has disabled free chat. Please use Quick Chat or /hostmsg commands."));
		break;
	case LobbyChatMode::LocalQuickChatOnly:
		displayRoomSystemMessage(_("Free chat is set to \"Quick Chat Only\" in your Options. Incoming free chat is hidden. Please use Quick Chat or /hostmsg commands."));
		break;
	case LobbyChatMode::FreeChat:
		if (prior == LobbyChatMode::LocalQuickChatOnly)
		{
			displayRoomSystemMessage(_("Free chat is enabled."));
		}
		else if (prior == LobbyChatMode::HostOnly)
		{
			displayRoomSystemMessage(_("The host has enabled free chat for you."));
		}
		break;
	}
}

void LobbyChat::update(const LobbyView &view)
{
	LobbyChatMode newMode = LobbyChatMode::FreeChat;
	if (view.mode == LobbyMode::Setup)
	{
		newMode = LobbyChatMode::Closed;
	}
	else if (!view.canSendFreeChat)
	{
		newMode = LobbyChatMode::HostOnly;
	}
	else if (isLocalQuickChatOnlyMode())
	{
		newMode = LobbyChatMode::LocalQuickChatOnly;
	}
	setMode(newMode, newMode != LobbyChatMode::Closed);

	int muted = 0;
	for (const auto *rows : {&view.players, &view.spectators})
	{
		for (const LobbySlotView &row : *rows)
		{
			if (row.mutedForYou)
			{
				++muted;
			}
		}
	}
	const bool host = view.canSetEveryonesFreeChat;
	optionsChip->setLabel(host ? WzString::fromUtf8(_("Chat options")) : WzString::fromUtf8(_("Mute")));
	optionsChip->setCount(muted > 0 ? nonstd::optional<int>(muted) : nonstd::nullopt);
	optionsChip->show(view.mode == LobbyMode::Host || view.mode == LobbyMode::Client);
	const bool relayout = !hasView || shown.canSetEveryonesFreeChat != host || shown.mode != view.mode
		|| optionsChip->idealWidth() != optionsChip->width();
	shown = view;
	hasView = true;
	if (relayout)
	{
		geometryChanged();
	}
}

int LobbyChat::headerHeight() const
{
	const MenuSkin &skin = currentMenuSkin();
	return std::max(skin.metrics().chipHeight, const_cast<MenuText &>(titleText).lineSize(skin)) + skin.metrics().rowPadX;
}

int LobbyChat::footerHeight() const
{
	const MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	if (modernBar())
	{
		return (skin.size() == MenuSize::Compact ? LobbyChatBar::HEIGHT_COMPACT : LobbyChatBar::HEIGHT) + m.rowPadX;
	}
	return m.fieldHeight + m.rowPadX;
}

static int chatLineHeight(MenuSkin &skin)
{
	return iV_GetTextLineSize(skin.font(MenuFont::Body));
}

bool LobbyChat::footerShown() const
{
	if (mode != LobbyChatMode::Closed)
	{
		return true;
	}
	MenuSkin &skin = currentMenuSkin();
	return height() - headerHeight() - footerHeight() - skin.metrics().gap / 2 >= 3 * chatLineHeight(skin);
}

int LobbyChat::closedMinHeight() const
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	return headerHeight() + 2 * chatLineHeight(skin) + m.gap / 2 + m.rowPadX / 2;
}

void LobbyChat::geometryChanged()
{
	const MenuSkin &skin = currentMenuSkin();
	skinGeneration = skin.generation();
	const MenuMetrics &m = skin.metrics();
	const int pad = m.rowPadX;
	const int header = headerHeight();
	const int footer = footerHeight();

	const int chipW = optionsChip->idealWidth();
	optionsChip->setGeometry(width() - pad - chipW, pad / 2 + (header - pad / 2 - m.chipHeight) / 2, chipW, m.chipHeight);

	const bool footerOn = footerShown();
	const int fieldY = footerOn ? height() - footer : height() - pad / 2 + m.gap / 2;
	const bool modern = modernBar();
	bar->show(footerOn && modern);
	field->show(footerOn && !modern);
	quickChatButton->show(footerOn && !modern);
	if (modern)
	{
		const int barW = std::max(0, width() - pad * 2);
		bar->setCompact(skin.size() == MenuSize::Compact || barW < BAR_COMPACT_WIDTH);
		bar->setGeometry(pad, fieldY, barW, footer - pad);
	}
	else
	{
		const bool compactButton = mode == LobbyChatMode::FreeChat || mode == LobbyChatMode::Closed;
		quickChatButton->setLabel(compactButton ? WzString() : WzString::fromUtf8(_("Quick Chat")));
		const int buttonW = quickChatButton->idealWidth();
		const int buttonH = m.fieldHeight;
		quickChatButton->setGeometry(width() - pad - buttonW, fieldY, buttonW, buttonH);
		field->setGeometry(pad, fieldY, std::max(0, width() - pad * 2 - buttonW - m.gap / 2), m.fieldHeight);
	}

	list->setGeometry(pad, header, std::max(0, width() - pad * 2), std::max(0, fieldY - header - m.gap / 2));
	if (list->width() != shownWidth)
	{
		shownWidth = list->width();
		rebuildLines();
	}
}

void LobbyChat::run(W_CONTEXT *)
{
	if (typing())
	{
		dismissed = false;
	}
	if (currentMenuSkin().generation() != skinGeneration)
	{
		closeQuickChat();
		geometryChanged();
		rebuildLines();
	}
}

void LobbyChat::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuColors &c = skin.colors();
	const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
	skin.drawCard(rect, MenuState());
	const int header = headerHeight();
	titleText.drawLeft(skin, WzRect(rect.x() + m.rowPadX, rect.y() + m.rowPadX / 2, rect.width() / 2, header - m.rowPadX / 2), c.label);
	if (!footerShown())
	{
		const int noteW = std::max(0, rect.width() - m.rowPadX * 2 - titleText.naturalWidth(skin) - m.gap);
		closedNote.drawRight(skin, WzRect(rect.right() - m.rowPadX - noteW, rect.y() + m.rowPadX / 2, noteW, header - m.rowPadX / 2), c.text2);
	}
	else if (mode == LobbyChatMode::Closed && history.empty())
	{
		const int h = closedText.lineSize(skin);
		closedText.drawLeft(skin, WzRect(rect.x() + list->x(), rect.y() + list->y() + list->height() - h, list->width(), h), c.text2);
	}
}

void LobbyChat::openLineMenu(size_t index, WIDGET &anchor)
{
	if (index >= history.size() || !history[index].message.has_value())
	{
		return;
	}
	const RoomMessage &message = history[index].message.value();
	const std::string text = message.text;
	auto menu = LobbyMenu::make(300);
	menu->addAction(MenuIcon::Copy, WzString::fromUtf8(_("Copy text")), WzString(), [text]() {
		wzSetClipboardText(text.c_str());
	});
	if (message.type == RoomMessagePlayer && message.sender && !message.sender->isDetached())
	{
		const uint32_t sender = message.sender->originalIndex();
		if (sender != selectedPlayer && sender < MAX_CONNECTED_PLAYERS)
		{
			menu->addToggle(WzString::fromUtf8(_("Mute")), WzString::fromUtf8(_("just for you")), ingame.muteChat[sender], [sender](bool on) {
				setPlayerMuted(sender, on);
			});
		}
	}
	menu->open(anchor, false);
}

void LobbyChat::openOptions(WIDGET &anchor)
{
	if (hasView)
	{
		lobbyOpenChatOptions(anchor, shown);
	}
}

void LobbyChat::openQuickChat()
{
	if (mode == LobbyChatMode::Closed)
	{
		return;
	}
	std::weak_ptr<LobbyChat> weak = std::static_pointer_cast<LobbyChat>(shared_from_this());
	const auto close = [weak]() {
		widgScheduleTask([weak]() {
			if (auto self = weak.lock())
			{
				self->closeQuickChat();
			}
		});
	};
	const bool modern = modernBar();
	// (The Modern quick chat is made each time, as in a game: it closes itself after sending)
	if (quickChatScreen && (quickChatModern != modern || modern))
	{
		closeQuickChat();
		quickChatScreen.reset();
		quickChatForm.reset();
	}
	if (!quickChatScreen)
	{
		quickChatModern = modern;
		quickChatScreen = W_SCREEN::make();
		auto root = W_FULLSCREENOVERLAY_CLICKFORM::make();
		root->onClickedFunc = close;
		root->onCancelPressed = close;
		quickChatScreen->psForm->attach(root);
		if (modern)
		{
			// The in-game quick chat, with the lobby's messages, over the bar at its right
			auto scope = std::make_shared<ModernHudScope>();
			std::shared_ptr<HudQuickChat> panel;
			{
				HudSkinScope skinScope(modernHudSkin());
				panel = HudQuickChat::makeLobby(screenPosX() + bar->x() + bar->width() - 8 < BAR_QUICK_CHAT_WIDTH);
			}
			panel->onSent = close;
			panel->onTypeRequested = [weak]() {
				widgScheduleTask([weak]() {
					if (auto self = weak.lock())
					{
						self->closeQuickChat();
						self->startTyping();
					}
				});
			};
			scope->attach(panel);
			root->attach(scope);
			scope->setCalcLayout([weak, panel](WIDGET *widget) {
				auto self = weak.lock();
				if (!self)
				{
					return;
				}
				HudSkinScope skinScope(modernHudSkin());
				const int barX = self->screenPosX() + self->bar->x();
				const int barY = self->screenPosY() + self->bar->y();
				// (Wider than a narrow bar, to its left, as far as the screen allows)
				const int barRight = barX + self->bar->width();
				const int w = std::max(std::min(panel->idealWidth(), barRight - 8), std::min(self->bar->width(), barRight));
				const int h = panel->idealHeight();
				widget->setGeometry(barRight - w, std::max(8, barY - 6 - h), w, h);
				panel->setGeometry(0, 0, w, h);
			});
			quickChatForm = scope;
		}
		else
		{
			auto form = createQuickChatForm(WzQuickChatContext::Lobby, close);
			root->attach(form);
			form->setCalcLayout([weak](WIDGET *widget) {
				auto self = weak.lock();
				if (!self)
				{
					return;
				}
				const int h = widget->idealHeight();
				widget->setGeometry(self->screenPosX(), std::max(0, self->screenPosY() + self->field->y() - h), self->width(), h);
			});
			quickChatForm = form;
		}
	}
	if (modern)
	{
		bar->stopEditing();
	}
	quickChatScreen->screenSizeDidChange(screenWidth, screenHeight, screenWidth, screenHeight);
	widgRegisterOverlayScreen(quickChatScreen, 1);
	if (modern)
	{
		if (auto panel = std::dynamic_pointer_cast<HudQuickChat>(quickChatForm->children().front()))
		{
			panel->takeFocus();
		}
		return;
	}
	W_CONTEXT context = W_CONTEXT::ZeroContext();
	context.mx = quickChatForm->screenPosX();
	context.my = quickChatForm->screenPosY();
	quickChatForm->clicked(&context, WKEY_PRIMARY);
	quickChatForm->released(&context, WKEY_PRIMARY);
}

void LobbyChat::closeQuickChat()
{
	if (quickChatScreen)
	{
		widgRemoveOverlayScreen(quickChatScreen);
	}
}

std::vector<std::pair<std::string, WzRect>> LobbyChat::parts() const
{
	std::vector<std::pair<std::string, WzRect>> result;
	auto add = [&](const char *name, const std::shared_ptr<WIDGET> &widget) {
		if (widget && widget->visible())
		{
			result.emplace_back(name, WzRect(widget->screenPosX(), widget->screenPosY(), widget->width(), widget->height()));
		}
	};
	add("options", optionsChip);
	add("messages", list);
	if (bar->visible())
	{
		add("field", bar);
		add("quickChat", bar->quickChatWidget());
	}
	else
	{
		add("field", field);
		add("quickChat", quickChatButton);
	}
	return result;
}

// MARK: - Chat options

namespace
{

/// Mute in Chat options: an icon button, lit while the player is muted
class ChatMuteButton : public MenuControl
{
public:
	void setMuted(bool muted)
	{
		setSelected(muted);
		setTip(muted ? _("Unmute") : _("Mute, just for you"));
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		const MenuState state = menuState();
		skin.drawChip(rect, state);
		const int size = skin.metrics().smallIconSize;
		const PIELIGHT colour = state.disabled ? c.label : (selected ? c.bad : (state.hover ? c.text : c.text2));
		skin.drawIcon(selected ? MenuIcon::ChatOff : MenuIcon::Chat, WzRect(rect.x() + (rect.width() - size) / 2, rect.y() + (rect.height() - size) / 2, size, size), colour);
		drawFocus(rect);
	}

	int32_t idealWidth() override { return currentMenuSkin().metrics().chipHeight * 3 / 2; }
	int32_t idealHeight() override { return currentMenuSkin().metrics().chipHeight; }
	MenuShapeKind focusShape() const override { return MenuShapeKind::Pill; }
};

/// A player's row in Chat options: name and badge, then the can type switch (the host's) and the mute button
class ChatPermissionRow : public WIDGET
{
public:
	MenuText name{MenuFont::BodyBold};
	MenuText badge{MenuFont::Badge};
	MenuTone tone = MenuTone::Accent;
	PIELIGHT colour = WZCOL_WHITE;
	std::shared_ptr<MenuToggle> canType;
	std::shared_ptr<ChatMuteButton> mute;

	static int columnWidth()
	{
		return lobbyScaled(currentMenuSkin(), 72);
	}

	void geometryChanged() override
	{
		const MenuMetrics &m = currentMenuSkin().metrics();
		const int col = columnWidth();
		if (mute)
		{
			const int w = mute->idealWidth();
			const int h = mute->idealHeight();
			mute->setGeometry(width() - col + (col - w) / 2, (height() - h) / 2, w, h);
		}
		if (canType)
		{
			canType->setGeometry(width() - 2 * col + (col - m.toggleWidth) / 2, (height() - m.toggleHeight) / 2, m.toggleWidth, m.toggleHeight);
		}
	}

	int32_t idealHeight() override
	{
		return currentMenuSkin().metrics().rowHeightOneLine;
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuMetrics &m = skin.metrics();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		skin.drawDivider(rect.x(), rect.right(), rect.y());
		const int flag = m.smallIconSize;
		const WzRect flagRect(rect.x(), rect.y() + (rect.height() - flag) / 2, flag, flag);
		if (skin.id() == MenuSkinId::Classic)
		{
			skin.drawIcon(MenuIcon::Flag, flagRect, colour);
		}
		else
		{
			lobbyDrawColourFlag(flagRect, colour);
		}
		const int left = rect.x() + flag + m.gap / 2;
		const int right = rect.right() - columnWidth() * (canType ? 2 : 1) - m.gap / 2;
		const WzSize badgeSize = badge.empty() ? WzSize(0, 0) : MenuBadge::sizeFor(badge, skin);
		const int nameW = std::min(name.naturalWidth(skin), std::max(0, right - left - (badgeSize.width() > 0 ? badgeSize.width() + m.gap / 2 : 0)));
		name.drawLeft(skin, WzRect(left, rect.y(), nameW, rect.height()), skin.colors().text);
		if (badgeSize.width() > 0)
		{
			MenuBadge::draw(badge, tone, WzRect(left + nameW + m.gap / 2, rect.y() + (rect.height() - badgeSize.height()) / 2, badgeSize.width(), badgeSize.height()), skin);
		}
	}
};

/// The list's column labels, over the switches and the mute buttons
class ChatPermissionHeader : public WIDGET
{
public:
	MenuText label{MenuFont::Eyebrow};
	MenuText canType{MenuFont::Eyebrow};
	MenuText mute{MenuFont::Eyebrow};
	bool showsCanType = true;

	int32_t idealHeight() override
	{
		const MenuSkin &skin = currentMenuSkin();
		return label.lineSize(skin) + skin.metrics().gap;
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const MenuColors &c = skin.colors();
		const WzRect rect = lobbyScreenRect(*this, xOffset, yOffset);
		const int col = ChatPermissionRow::columnWidth();
		const int columns = showsCanType ? 2 : 1;
		const int h = label.lineSize(skin);
		const int y = rect.bottom() - h;
		label.drawLeft(skin, WzRect(rect.x(), y, std::max(0, rect.width() - col * columns), h), c.label);
		mute.drawCentered(skin, WzRect(rect.right() - col, y, col, h), c.label);
		if (showsCanType)
		{
			canType.drawCentered(skin, WzRect(rect.right() - col * 2, y, col, h), c.label);
		}
	}
};

}

void lobbyOpenChatOptions(WIDGET &anchor, const LobbyView &view)
{
	const bool host = view.canSetEveryonesFreeChat;
	auto menu = LobbyMenu::make(host ? 540 : 480);
	menu->setNotesBelowLabels(true);
	std::weak_ptr<WIDGET> weakAnchor = anchor.shared_from_this();
	auto reopen = [weakAnchor]() {
		widgScheduleTask([weakAnchor]() {
			if (auto strongAnchor = weakAnchor.lock())
			{
				lobbyOpenChatOptions(*strongAnchor, lobbyCurrentView(false));
			}
		});
	};

	menu->addHeader(WzString::fromUtf8(_("Chat options")));
	menu->addSection(WzString::fromUtf8(_("What you see")));
	menu->addChoices(WzString::fromUtf8(_("Typed messages")), WzString::fromUtf8(_("Quick Chat always shows (also in Options)")),
		{WzString::fromUtf8(_("Show")), WzString::fromUtf8(_("Hide"))}, war_getMPChatMode() == MP_CHAT_MODE::QUICK_CHAT_ONLY ? 1 : 0,
		[](size_t index) {
			war_setMPChatMode(index == 1 ? MP_CHAT_MODE::QUICK_CHAT_ONLY : MP_CHAT_MODE::ON);
		});

	if (host)
	{
		menu->addSection(WzString::fromUtf8(_("Who can type")));
		menu->addToggle(WzString::fromUtf8(_("New players can type")), WzString::fromUtf8(_("Off: Quick Chat only until you allow them")),
			NETgetDefaultMPHostFreeChatPreference(), [](bool on) {
				lobbySetNewPlayersFreeChat(on);
			});
		auto buttons = MenuFlowRow::make();
		auto allow = MenuChip::make(_("Let all type"), false);
		allow->setOnClick([reopen](MenuControl &) {
			lobbySetEveryonesFreeChat(true);
			reopen();
		});
		auto quickOnly = MenuChip::make(_("Quick Chat only"), false);
		quickOnly->setOnClick([reopen](MenuControl &) {
			lobbySetEveryonesFreeChat(false);
			reopen();
		});
		buttons->addWidget(allow);
		buttons->addWidget(quickOnly);
		menu->addRow(WzString::fromUtf8(_("Everyone here now")), WzString(), buttons);
	}

	auto header = std::make_shared<ChatPermissionHeader>();
	header->label.setText(WzString::fromUtf8(_("Players and spectators")).toUpper());
	header->canType.setText(WzString::fromUtf8(_("Can type")).toUpper());
	header->mute.setText(WzString::fromUtf8(_("Mute")).toUpper());
	header->showsCanType = host;
	auto people = LobbyMenuList::make();
	for (const auto *list : {&view.players, &view.spectators})
	{
		for (const LobbySlotView &slot : *list)
		{
			if (slot.kind != LobbySlotKind::Human || slot.you)
			{
				continue;
			}
			auto row = std::make_shared<ChatPermissionRow>();
			row->name.setText(slot.name);
			row->colour = (slot.colour >= 0) ? pal_GetTeamColour(slot.colour) : currentMenuSkin().colors().text2;
			if (slot.host)
			{
				row->badge.setText(_("Host"));
			}
			else if (slot.admin)
			{
				row->badge.setText(_("Admin"));
				row->tone = MenuTone::Gold;
			}
			else if (slot.spectator)
			{
				row->badge.setText(_("Spectator"));
				row->tone = MenuTone::Muted;
			}
			const uint32_t index = slot.slot;
			if (host)
			{
				row->canType = MenuToggle::make(!slot.quickChatOnly);
				row->canType->setDisabled(!slot.canSetFreeChat);
				row->canType->setOnChange([index](MenuToggle &toggle, bool on) {
					if (!lobbySetFreeChat(index, on))
					{
						toggle.setOn(!on);
					}
				});
				row->attach(row->canType);
			}
			row->mute = std::make_shared<ChatMuteButton>();
			row->mute->setMuted(slot.mutedForYou);
			row->mute->setDisabled(!slot.canMute);
			row->mute->setOnClick([index](MenuControl &button) {
				const bool muted = !button.isSelected();
				setPlayerMuted(index, muted);
				static_cast<ChatMuteButton &>(button).setMuted(muted);
			});
			row->attach(row->mute);
			people->addRow(row);
		}
	}
	if (!people->empty())
	{
		menu->addWidget(header);
		menu->addList(people);
		menu->addSpace();
	}
	menu->addParagraph(host
		? WzString::fromUtf8(_("Can type applies to everyone in the room, and the player sees it on their row. Mute hides a player's typed messages from you alone, here and in game. They aren't told."))
		: WzString::fromUtf8(_("Mute hides a player's typed messages from you alone, here and in game. Quick Chat still shows, and they aren't told.")));
	menu->open(anchor);
}
