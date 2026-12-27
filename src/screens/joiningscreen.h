/*
	This file is part of Warzone 2100.
	Copyright (C) 2024  Warzone 2100 Project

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

#pragma once

#include "lib/widget/widget.h"
#include "lib/widget/form.h"

#include <functional>

#include "lib/netplay/netjoin.h"	// for JoinConnectionDescription
#include "lib/framework/identity.h"

struct ExpectedHostProperties
{
	optional<IdentityId> hostId;	///< the host's ID, or its old ID
	optional<std::string> gamePassword;
};

namespace netlobby
{
	struct ConnectionType;
}

/// The steps of a join attempt, in the order they happen
enum class JoinStep : uint8_t
{
	GatheringDetails, ///< asking the lobby server how to reach the host
	Connecting,       ///< opening a connection to the host
	Handshake,        ///< the netcode version handshake
	RequestingJoin,   ///< the join messages with the host
	Synchronizing,    ///< joined (the lobby takes over)
};

/// Why a join attempt failed
enum class JoinFailureKind : uint8_t
{
	GameFull,
	Kicked,           ///< the host refused us as kicked (ex. banned), maybe with a message
	WrongVersion,
	WrongPassword,    ///< a password given with the attempt didn't work
	HostMessage,      ///< the host refused us with a message
	LobbyMessage,     ///< the lobby server refused the attempt
	Timeout,
	Other,
};

struct JoinFailure
{
	JoinFailureKind kind = JoinFailureKind::Other;
	WzString message;            ///< what went wrong, as the join screen words it
	WzString hostMessage;        ///< the host's own words, if it sent any
	optional<JoinStep> failedAt; ///< for a timeout
	WzString failedAtDescription;
};

/// Shows a join attempt: the join state machine tells it how the attempt goes. The attempt runs on an overlay screen
/// whose root (a click form over the whole screen) the presenter adds its widgets to.
/// NOTE: A redirected attempt reuses the presenter, so it must not own the widgets it adds (the root does)
class JoinAttemptPresenter
{
public:
	virtual ~JoinAttemptPresenter() = default;

	/// Adds its widgets to the overlay's root
	virtual void attach(WIDGET &root) = 0;
	/// The host (`hostName`) redirected the player from its lobby: the next attach() is for the redirected attempt
	virtual void joinRedirected(const WzString &hostName) {}
	/// The root's fill over the screen behind
	virtual PIELIGHT backdropColor() const;
	virtual void relayout() {}

	/// `status` is the join screen's wording for the step, empty where it has none
	virtual void joinStepReached(JoinStep step, const WzString &status) = 0;
	/// `submit` takes the password to try (on the main thread). `rejected` is true after a password didn't work
	virtual void joinNeedsPassword(bool rejected, const std::function<void (const WzString &password)> &submit) = 0;
	/// The lobby server asks for more before it gives out the host's details (ex. a captcha)
	virtual void joinNeedsLobbyErrorResolve(const std::shared_ptr<WIDGET> &resolveWidget) = 0;
	virtual void joinFailed(const JoinFailure &failure) = 0;
};

bool startLobbyJoiningAttempt(char* playerName, const std::string& lobbyAddress, const std::string& gameId, bool asSpectator = false, const ExpectedHostProperties& expectedHostProps = ExpectedHostProperties(), const std::vector<netlobby::ConnectionType>* pKnownAvailableConnectionTypes = nullptr, const std::shared_ptr<JoinAttemptPresenter>& presenter = nullptr);

bool startJoiningAttempt(char* playerName, std::vector<JoinConnectionDescription> connection_list, bool asSpectator = false, const ExpectedHostProperties& expectedHostProps = ExpectedHostProperties(), const std::shared_ptr<JoinAttemptPresenter>& presenter = nullptr);
bool startJoinRedirectAttempt(char* playerName, std::vector<JoinConnectionDescription> connection_list, bool asSpectator = false, const ExpectedHostProperties& expectedHostProps = ExpectedHostProperties(), const WzString& redirectingHostName = WzString());
void resetJoinRedirectTracking();
void shutdownJoiningAttempt();

std::shared_ptr<WIDGET> createJoiningIndeterminateProgressWidget(iV_fonts fontID);
