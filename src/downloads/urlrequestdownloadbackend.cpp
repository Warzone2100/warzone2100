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
 *  Download backend using urlRequest (cURL)
 */

#include "urlrequestdownloadbackend.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "../urlrequest.h"

#include <atomic>

struct WzURLRequestDownloadBackend::Transfer
{
	uint64_t expectedSize = 0;
	AsyncURLRequestHandle requestHandle;
	std::atomic<int64_t> bytesDone{0};
	bool done = false;
	WzDownloadTransferStatus finalStatus;
};

WzURLRequestDownloadBackend::~WzURLRequestDownloadBackend()
{
	// (Nothing to cancel: urlRequestShutdown stops any transfers, and this may run after it, at exit)
}

WzDownloadBackend::Capabilities WzURLRequestDownloadBackend::capabilities() const
{
	return Capabilities(); // runs only while the game runs, can't tell networks apart, and has no system UI
}

WzNetworkCost WzURLRequestDownloadBackend::networkCost() const
{
	return wzCurrentNetworkCost();
}

optional<std::string> WzURLRequestDownloadBackend::startTransfer(const WzDownloadRequest& request, const std::string& url, const wzdownloads::NativeWriteDir& files, const std::string& partialFile)
{
	// (urlRequest writes the file itself)
	const auto partialPath = files.nativePath(partialFile);
	if (!partialPath.has_value())
	{
		return nullopt;
	}
	const std::string transferId = request.id + "-" + std::to_string(nextTransferNumber++);
	auto transfer = std::make_shared<Transfer>();
	transfer->expectedSize = request.size;
	transfer->bytesDone = static_cast<int64_t>(files.fileSize(partialFile).value_or(0));

	// (The callbacks run on another thread: they only touch the Transfer's atomic, or post to the main thread)
	std::weak_ptr<Transfer> weakTransfer = transfer;
	URLFileDownloadRequest urlRequest;
	urlRequest.url = url;
	urlRequest.outFilePath = partialPath.value();
	urlRequest.resumePartialFile = true; // keep what earlier attempts downloaded
	urlRequest.connectTimeoutMs = 30000;
	urlRequest.progressCallback = [weakTransfer](const std::string&, int64_t, int64_t dlnow) {
		if (auto strongTransfer = weakTransfer.lock())
		{
			strongTransfer->bytesDone = dlnow;
		}
	};
	urlRequest.onResponse = [this, transferId, files, partialFile, expectedSize = request.size](const std::string& url, const HTTPResponseDetails& response, const std::string&) {
		WzDownloadTransferStatus status;
		const long code = response.httpStatusCode();
		const uint64_t sizeOnDisk = files.fileSize(partialFile).value_or(0);
		if (code == 200 || code == 206 || (code == 416 && sizeOnDisk == expectedSize))
		{
			// (416, Range Not Satisfiable: the file was already complete)
			status.state = WzDownloadTransferStatus::State::Succeeded;
			status.bytesDone = sizeOnDisk;
		}
		else
		{
			status.state = WzDownloadTransferStatus::State::Failed;
			status.failure = WzDownloadTransferStatus::Failure::Server;
			status.failureDetails = "HTTP status " + std::to_string(code) + " from " + url;
			if (code == 416)
			{
				// What's on disk can't be the start of this file: start over next time
				files.removeFile(partialFile);
			}
		}
		wzAsyncExecOnMainThread([this, transferId, status]() {
			handleDone(transferId, status);
		});
	};
	urlRequest.onFailure = [this, transferId](const std::string& url, URLRequestFailureType type, std::shared_ptr<HTTPResponseDetails> details) {
		WzDownloadTransferStatus status;
		switch (type)
		{
			case URLRequestFailureType::CANCELLED:
				return; // (cancelTransfer: already forgotten)
			case URLRequestFailureType::CANCELLED_BY_SHUTDOWN:
				status.state = WzDownloadTransferStatus::State::Interrupted;
				break;
			case URLRequestFailureType::INITIALIZE_REQUEST_ERROR:
				status.state = WzDownloadTransferStatus::State::Failed;
				status.failure = WzDownloadTransferStatus::Failure::Storage;
				status.failureDetails = "Couldn't start the download (can the file be written?)";
				break;
			case URLRequestFailureType::OPERATION_TIMEOUT:
			case URLRequestFailureType::COULDNT_CONNECT:
			case URLRequestFailureType::TRANSFER_FAILED:
				status.state = WzDownloadTransferStatus::State::Failed;
				status.failure = WzDownloadTransferStatus::Failure::Network;
				status.failureDetails = std::string(to_string(type)) + ((details) ? ": " + details->getInternalResultDescription() : std::string());
				break;
		}
		wzAsyncExecOnMainThread([this, transferId, status]() {
			handleDone(transferId, status);
		});
	};

	transfers[transferId] = transfer;
	transfer->requestHandle = urlDownloadFile(urlRequest);
	if (!transfer->requestHandle)
	{
		transfers.erase(transferId);
		return nullopt;
	}
	return transferId;
}

bool WzURLRequestDownloadBackend::reattachTransfer(const std::string&, const WzDownloadRequest&, const wzdownloads::NativeWriteDir&, const std::string&)
{
	return false; // transfers don't outlive the game (the manager starts them again from the partial file)
}

void WzURLRequestDownloadBackend::cancelTransfer(const std::string& transferId)
{
	auto it = transfers.find(transferId);
	if (it == transfers.end())
	{
		return;
	}
	if (it->second->requestHandle && !it->second->done)
	{
		urlRequestSetCancelFlag(it->second->requestHandle);
	}
	transfers.erase(it);
}

void WzURLRequestDownloadBackend::finishTransfer(const std::string& transferId)
{
	transfers.erase(transferId);
}

optional<WzDownloadTransferStatus> WzURLRequestDownloadBackend::transferStatus(const std::string& transferId)
{
	auto it = transfers.find(transferId);
	if (it == transfers.end())
	{
		return nullopt;
	}
	const auto& transfer = it->second;
	if (transfer->done)
	{
		return transfer->finalStatus;
	}
	WzDownloadTransferStatus status;
	status.state = WzDownloadTransferStatus::State::Running;
	status.bytesDone = static_cast<uint64_t>(std::max<int64_t>(transfer->bytesDone.load(), 0));
	status.bytesTotal = transfer->expectedSize;
	return status;
}

void WzURLRequestDownloadBackend::handleDone(const std::string& transferId, const WzDownloadTransferStatus& status)
{
	auto it = transfers.find(transferId);
	if (it == transfers.end())
	{
		return; // (canceled)
	}
	it->second->done = true;
	it->second->finalStatus = status;
	reportStatus(transferId, status);
}
