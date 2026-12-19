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

/** @file
 *  Download backend using urlRequest (cURL): available everywhere, runs while the game runs
 */

#pragma once

#include "downloadbackend.h"

#include <map>
#include <memory>

class WzURLRequestDownloadBackend : public WzDownloadBackend
{
public:
	~WzURLRequestDownloadBackend() override;

	const char* name() const override { return "urlrequest"; }
	Capabilities capabilities() const override;
	WzNetworkCost networkCost() const override;

	optional<std::string> startTransfer(const WzDownloadRequest& request, const std::string& url, const wzdownloads::NativeWriteDir& files, const std::string& partialFile) override;
	bool reattachTransfer(const std::string& transferId, const WzDownloadRequest& request, const wzdownloads::NativeWriteDir& files, const std::string& partialFile) override;
	void cancelTransfer(const std::string& transferId) override;
	void finishTransfer(const std::string& transferId) override;
	optional<WzDownloadTransferStatus> transferStatus(const std::string& transferId) override;

private:
	struct Transfer;
	void handleDone(const std::string& transferId, const WzDownloadTransferStatus& status);

private:
	std::map<std::string, std::shared_ptr<Transfer>> transfers;
	uint64_t nextTransferNumber = 1;
};
