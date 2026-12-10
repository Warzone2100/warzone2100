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
/**
 * @file port_mapping_manager.cpp
 * Port Mapping Manager singleton for communicating with port mapping library implementation.
 */

#include "lib/framework/wzapp.h"
#include "lib/framework/debug.h"

#include "port_mapping_manager.h"

#include "port_mapping_manager_impl_libplum.h"
#include "port_mapping_manager_impl_miniupnpc.h"

#define WZ_PORT_MAPPING_ID_INVALID -1

PortMappingImpl::~PortMappingImpl()
{
	// no-op
}

// MARK: - General callback helpers

void PortMappingImpl_MappingCallbackSuccess(PortMappingImpl::Type type, int mappingId, const std::string& externalHost, uint16_t externalPort)
{
	PortMappingManager::instance().queue_result_fromimpl(type, mappingId, PortMappingDiscoveryStatus::SUCCESS, externalHost, externalPort);
}

void PortMappingImpl_MappingCallbackFailure(PortMappingImpl::Type type, int mappingId)
{
	PortMappingManager::instance().queue_result_fromimpl(type, mappingId, PortMappingDiscoveryStatus::FAILURE, std::string(), 0);
}

// MARK: - PortMappingManager

PortMappingAsyncRequestOpaqueBase::PortMappingAsyncRequestOpaqueBase()
{ }

PortMappingAsyncRequestOpaqueBase::~PortMappingAsyncRequestOpaqueBase()
{ }

PortMappingManager::PortMappingAsyncRequest::PortMappingAsyncRequest()
	: mappingId(WZ_PORT_MAPPING_ID_INVALID)
{}

PortMappingDiscoveryStatus PortMappingManager::PortMappingAsyncRequest::status() const
{
	return s;
}

bool PortMappingManager::PortMappingAsyncRequest::in_progress() const
{
	return s == PortMappingDiscoveryStatus::IN_PROGRESS;
}

bool PortMappingManager::PortMappingAsyncRequest::failed() const
{
	return s == PortMappingDiscoveryStatus::FAILURE || s == PortMappingDiscoveryStatus::TIMEOUT;
}

bool PortMappingManager::PortMappingAsyncRequest::succeeded() const
{
	return s == PortMappingDiscoveryStatus::SUCCESS;
}

bool PortMappingManager::PortMappingAsyncRequest::timed_out(TimePoint t) const
{
	return t >= deadline;
}

void PortMappingManager::PortMappingAsyncRequest::set_port_mapping_in_progress(TimePoint deadline_, MappingId mappingId_, const std::shared_ptr<PortMappingImpl>& impl_, uint64_t firstResultSeq_)
{
	ASSERT(s == PortMappingDiscoveryStatus::NOT_STARTED || s == PortMappingDiscoveryStatus::IN_PROGRESS, "Invalid state");
	ASSERT(impl_ != nullptr, "Missing impl?");
	deadline = deadline_;
	s = PortMappingDiscoveryStatus::IN_PROGRESS;
	mappingId = mappingId_;
	impl = impl_;
	firstResultSeq = firstResultSeq_;
}

bool PortMappingManager::PortMappingAsyncRequest::destroy_mapping()
{
	// Destroy the internal mapping.
	if (mappingId != WZ_PORT_MAPPING_ID_INVALID)
	{
		ASSERT_OR_RETURN(false, impl != nullptr, "Missing impl?");
		const auto result = impl->destroy_port_mapping(mappingId);
		mappingId = WZ_PORT_MAPPING_ID_INVALID;
		s = PortMappingDiscoveryStatus::NOT_STARTED;
		return result;
	}
	else
	{
		return false;
	}
}

PortMappingManager& PortMappingManager::instance()
{
	static PortMappingManager inst;
	return inst;
}

constexpr PortMappingImpl::Type nextImplType(PortMappingImpl::Type t)
{
	ASSERT(static_cast<std::underlying_type_t<PortMappingImpl::Type>>(t) < static_cast<std::underlying_type_t<PortMappingImpl::Type>>(PortMappingImpl::Type::End), "Unexpected PortMappingImpl type");
	return static_cast<PortMappingImpl::Type>(static_cast<std::underlying_type_t<PortMappingImpl::Type>>(t) + 1);
}

std::shared_ptr<PortMappingImpl> PortMappingManager::makeImpl(PortMappingImpl::Type t)
{
	switch (t)
	{
		case PortMappingImpl::Type::Libplum:
			return std::make_shared<PortMappingImpl_LibPlum>();
		case PortMappingImpl::Type::Miniupnpc:
			return std::make_shared<PortMappingImpl_Miniupnpc>();
		case PortMappingImpl::Type::End:
			return nullptr;
	}
	return nullptr;
}

bool PortMappingManager::switchToNextWorkingImpl(PortMappingImpl::Type startingTypeIdx)
{
	std::shared_ptr<PortMappingImpl> newImpl;
	while ((newImpl = makeImpl(startingTypeIdx)))
	{
		if (newImpl->init())
		{
			currImplTypeIdx_ = startingTypeIdx;
			currentImpl_ = newImpl;
			loadedImpls_.push_back(newImpl);
			return true;
		}
		startingTypeIdx = nextImplType(startingTypeIdx);
	}
	return false;
}

void PortMappingManager::init()
{
	if (isInit_)
	{
		return;
	}

	if (switchToNextWorkingImpl(currImplTypeIdx_))
	{
		isInit_ = true;
	}
}

void PortMappingManager::shutdown()
{
	if (!isInit_)
	{
		return;
	}

	// NOTE: Until it has exited, the monitoring thread may still switch to another implementation.
	stopRequested_.store(true, std::memory_order_relaxed);
	if (monitoringThread_.joinable())
	{
		monitoringThread_.join();
	}

	std::vector<std::shared_ptr<PortMappingImpl>> implsToShutDown;
	{
		const std::lock_guard<std::mutex> guard {mtx_};
		implsToShutDown.swap(loadedImpls_); // `currentImpl_` is one of these
		currentImpl_ = nullptr;
		activeDiscoveries_.clear();
		successfulRequests_.clear();
		monitoringThreadActive_ = false;
	}
	for (auto& impl : implsToShutDown)
	{
		impl->shutdown();
	}
	{
		const std::lock_guard<std::mutex> guard {resultsMtx_};
		queuedResults_.clear();
	}
	isInit_ = false;
}

PortMappingManager::~PortMappingManager()
{
	try
	{
		shutdown();
	}
	catch(...) // Don't let any exceptions escape the dtor.
	{}
}

PortMappingAsyncRequestHandle PortMappingManager::create_port_mapping(uint16_t port, PortMappingInternetProtocol protocol)
{
	if (!isInit_)
	{
		return nullptr;
	}
	PortMappingAsyncRequestPtr h = nullptr;
	bool startMonitoringThread = false;
	{
		const std::lock_guard<std::mutex> guard {mtx_};
		// First, check if there's a request for a given <port, protocol> pair
		// that has been successfully executed before. If so, just reuse it.
		auto it = successfulRequests_.find({ port, protocol });
		if (it != successfulRequests_.end())
		{
			return it->second;
		}

		const auto firstResultSeq = next_result_seq_internal();
		auto mappingId = currentImpl_->create_port_mapping(port, protocol);
		if (mappingId < 0)
		{
			// TODO: Could try other backends as well
			return nullptr;
		}
		h = std::make_shared<PortMappingAsyncRequest>();
		h->sourcePort = port;
		h->protocol = protocol;
		h->set_port_mapping_in_progress(PortMappingAsyncRequest::ClockType::now() + std::chrono::seconds(currentImpl_->get_discovery_timeout_seconds()), mappingId, currentImpl_, firstResultSeq);

		activeDiscoveries_.emplace(ImplMappingId{h->impl->get_impl_type(), mappingId}, h);
		// An active monitoring thread picks up the new request on its next iteration.
		if (!monitoringThreadActive_)
		{
			monitoringThreadActive_ = true;
			startMonitoringThread = true;
		}
	}
	if (startMonitoringThread)
	{
		// Any previous monitoring thread has already left its loop.
		if (monitoringThread_.joinable())
		{
			monitoringThread_.join();
		}
		stopRequested_.store(false, std::memory_order_relaxed);
		monitoringThread_ = std::thread([this] { thread_monitor_function(); });
	}
	return h;
}

bool PortMappingManager::destroy_port_mapping(const PortMappingAsyncRequestHandle& p)
{
	ASSERT_OR_RETURN(false, isInit_, "PortMappingManager is not initialized");
	auto h = std::dynamic_pointer_cast<PortMappingAsyncRequest>(p);
	ASSERT_OR_RETURN(false, h != nullptr, "Invalid request handle");
	const std::lock_guard<std::mutex> guard {mtx_};
	if (h->mappingId == WZ_PORT_MAPPING_ID_INVALID)
	{
		return true;
	}
	// Remove this request from active/successful requests.
	if (h->in_progress())
	{
		auto it = activeDiscoveries_.find({h->impl->get_impl_type(), h->mappingId});
		if (it != activeDiscoveries_.end())
		{
			activeDiscoveries_.erase(it);
		}
	}
	else if (h->succeeded())
	{
		auto it = successfulRequests_.find(PortWithProtocol{ h->sourcePort, h->protocol });
		if (it != successfulRequests_.end())
		{
			successfulRequests_.erase(it);
		}
	}
	auto wasFailedMapping = h->failed();
	// Destroy the internal mapping.
	auto result = h->destroy_mapping();
	h->mappingId = WZ_PORT_MAPPING_ID_INVALID;
	return (wasFailedMapping) ? true : result;
}

PortMappingDiscoveryStatus PortMappingManager::get_status(const PortMappingAsyncRequestHandle& p) const
{
	auto h = std::dynamic_pointer_cast<PortMappingAsyncRequest>(p);
	ASSERT_OR_RETURN(PortMappingDiscoveryStatus::FAILURE, h != nullptr, "Invalid request handle");
	const std::lock_guard<std::mutex> guard {mtx_};
	return h->status();
}

void PortMappingManager::attach_callback(const PortMappingAsyncRequestHandle& p, SuccessCallback successCb, FailureCallback failureCb)
{
	auto h = std::dynamic_pointer_cast<PortMappingAsyncRequest>(p);
	ASSERT_OR_RETURN(, h != nullptr, "Invalid request handle");
	PortMappingDiscoveryStatus s;
	{
		const std::lock_guard<std::mutex> guard {mtx_};
		s = h->s;
		if (s == PortMappingDiscoveryStatus::IN_PROGRESS)
		{
			h->callbacks.emplace_back(std::move(successCb), std::move(failureCb));
			return;
		}
	}
	// If the discovery has already finished with either success or failure, we can schedule
	// the callback right away, because the monitoring thread may already have finished executing.
	if (s == PortMappingDiscoveryStatus::SUCCESS)
	{
		wzAsyncExecOnMainThread([successCb, ip = h->discoveredIPaddress, port = h->discoveredPort]()
		{
			successCb(ip, port);
		});
		return;
	}
	if (s == PortMappingDiscoveryStatus::FAILURE || s == PortMappingDiscoveryStatus::TIMEOUT)
	{
		wzAsyncExecOnMainThread([failureCb, s]()
		{
			failureCb(s);
		});
		return;
	}
}

void PortMappingManager::scheduleCallbacksOnMainThread(CallbacksPerRequest cbReqMap)
{
	if (cbReqMap.empty())
	{
		return;
	}
	for (auto& cb : cbReqMap)
	{
		if (cb.second.empty())
		{
			continue;
		}
		if (cb.first->succeeded())
		{
			wzAsyncExecOnMainThread([callbacks = cb.second, externalHost = cb.first->discoveredIPaddress, externalPort = cb.first->discoveredPort]()
			{
				for (auto& cb : callbacks)
				{
					cb.first(externalHost, externalPort);
				}
			});
		}
		else if (cb.first->failed()) // Failed for any reason or timed out
		{
			wzAsyncExecOnMainThread([callbacks = cb.second, status = cb.first->s]()
			{
				for (auto& cb : callbacks)
				{
					cb.second(status);
				}
			});
		}
		else if (cb.first->status() == PortMappingDiscoveryStatus::NOT_STARTED)
		{
			// That would probably mean that the request in question has already been cancelled.
			// Just ignore it and don't schedule any callbacks.
		}
		else
		{
			ASSERT(false, "Should be unreachable");
		}
	}
}

void PortMappingManager::thread_monitor_function()
{
	using namespace std::chrono_literals;

	CallbacksPerRequest callbacksPerRequest;
	std::vector<PortMappingAsyncRequestPtr> requestsSwitchingImpl;
	bool exitedWhenIdle = false;
	while (!stopRequested_.load(std::memory_order_relaxed))
	{
		{
			const std::lock_guard<std::mutex> lock {mtx_};
			apply_queued_results_internal();
			// If all inflight requests have already finished, stop monitoring changes.
			if (activeDiscoveries_.empty())
			{
				// Cleared in the same critical section as the emptiness check (see `create_port_mapping()`).
				monitoringThreadActive_ = false;
				exitedWhenIdle = true;
				break;
			}
			// Go through active discovery requests and collect callbacks to be scheduled
			// for execution at the end of the current loop iteration.
			for (auto it = activeDiscoveries_.begin(); it != activeDiscoveries_.end();)
			{
				auto& req = it->second;
				auto takeCallbacksAndRemoveFromActiveList = [this, &callbacksPerRequest, &it](auto& req)
				{
					// Move callbacks out of the finished request and remove from active list.
					callbacksPerRequest[req] = std::move(req->callbacks);
					req->callbacks.clear();
					it = activeDiscoveries_.erase(it);
				};
				if (req->succeeded())
				{
					successfulRequests_.emplace(PortWithProtocol{ req->sourcePort, req->protocol }, req);
					takeCallbacksAndRemoveFromActiveList(req);
				}
				else if (req->timed_out(PortMappingAsyncRequest::ClockType::now()))
				{
					if (resolve_failure_internal(req, PortMappingDiscoveryStatus::TIMEOUT))
					{
						// resolve_failure_internal dispatched to a different implementation and reset timeout - wait to see what it returns
						// queue updating its key in the active list
						requestsSwitchingImpl.push_back(req);
						it = activeDiscoveries_.erase(it);
					}
					else
					{
						// failure is final
						takeCallbacksAndRemoveFromActiveList(req);
					}
				}
				else if (req->failed())
				{
					// Already resolved, but need to move out the callbacks and remove from active list.
					takeCallbacksAndRemoveFromActiveList(req);
				}
				else
				{
					ASSERT(req->in_progress(), "Unexpected request state: %d", static_cast<int>(req->s));
					++it;
				}
			}
			// Move any requestsSwitchingImpl to the appropriate mapping entry in the activeDiscoveriesMap_
			// NOTE: Must be done while holding `mtx_`.
			for (const auto& req : requestsSwitchingImpl)
			{
				activeDiscoveries_.emplace(ImplMappingId{req->impl->get_impl_type(), req->mappingId}, req);
			}
			requestsSwitchingImpl.clear();
			// Schedule execution of registered callbacks for all requests, which have already
			// transitioned to some terminal (either success or failure) state.
			scheduleCallbacksOnMainThread(std::move(callbacksPerRequest));
		}
		callbacksPerRequest.clear();

		// Sleep for another 50ms and re-check the status for all active requests.
		std::this_thread::sleep_for(50ms);
	}
	// After an idle exit the flag may already belong to a new monitoring thread.
	if (!exitedWhenIdle)
	{
		const std::lock_guard<std::mutex> lock {mtx_};
		monitoringThreadActive_ = false;
	}
}

void PortMappingManager::queue_result_fromimpl(PortMappingImpl::Type type, int mappingId, PortMappingDiscoveryStatus status, std::string externalIp, uint16_t externalPort)
{
	ASSERT(status == PortMappingDiscoveryStatus::SUCCESS || status == PortMappingDiscoveryStatus::FAILURE, "Unexpected status: %d", static_cast<int>(status));
	const std::lock_guard<std::mutex> guard {resultsMtx_};
	queuedResults_.push_back(ImplResult{nextResultSeq_++, type, mappingId, status, std::move(externalIp), externalPort});
}

// MARK: - BEGIN: Unsafe functions that must only be called if mtx_ lock is already held!

// Returns the sequence number the next queued result will get.
// Must be called right before asking an implementation to create a mapping.
uint64_t PortMappingManager::next_result_seq_internal()
{
	const std::lock_guard<std::mutex> guard {resultsMtx_};
	return nextResultSeq_;
}

void PortMappingManager::apply_queued_results_internal()
{
	std::vector<ImplResult> results;
	{
		const std::lock_guard<std::mutex> guard {resultsMtx_};
		results.swap(queuedResults_);
	}
	for (auto& result : results)
	{
		apply_result_internal(result);
	}
}

void PortMappingManager::apply_result_internal(ImplResult& result)
{
	const auto req = active_request_for_id_internal(result.implType, result.mappingId);
	if (!req)
	{
		debug(LOG_NET, "Mapping %d: no active request found in PortMappingManager, probably timed out\n", result.mappingId);
		return;
	}
	if (result.seq < req->firstResultSeq)
	{
		debug(LOG_NET, "Mapping %d: ignoring a result for an earlier mapping with the same ID\n", result.mappingId);
		return;
	}
	if (result.status == PortMappingDiscoveryStatus::SUCCESS)
	{
		if (!resolve_success_internal(req, std::move(result.externalIp), result.externalPort))
		{
			if (req->mappingId != WZ_PORT_MAPPING_ID_INVALID)
			{
				req->destroy_mapping();
				req->mappingId = WZ_PORT_MAPPING_ID_INVALID;
			}
		}
		return;
	}
	if (resolve_failure_internal(req, result.status))
	{
		// update its key in the active list
		auto it = activeDiscoveries_.find({result.implType, result.mappingId});
		if (it != activeDiscoveries_.end())
		{
			activeDiscoveries_.erase(it);
		}
		activeDiscoveries_.emplace(ImplMappingId{req->impl->get_impl_type(), req->mappingId}, req);
	}
}

// Must only be called if lock is held!
PortMappingManager::PortMappingAsyncRequestPtr PortMappingManager::active_request_for_id_internal(PortMappingImpl::Type type, PortMappingAsyncRequest::MappingId id) const
{
	auto it = activeDiscoveries_.find({type, id});
	if (it != activeDiscoveries_.end())
	{
		return it->second;
	}
	return nullptr;
}

// Set discovery status to `SUCCESS`.
// The method saves the discovered IP address + port combination inside the
// `PortMappingManager` instance so that subsequent `schedule_callback()`
// invocations can use this data.
//
// The method shall only be called from apply_result_internal().
bool PortMappingManager::resolve_success_internal(PortMappingAsyncRequestPtr req, std::string externalIp, uint16_t externalPort)
{
	if (req->s != PortMappingDiscoveryStatus::IN_PROGRESS)
	{
		// Someone has already gotten ahead of us
		if (req->s == PortMappingDiscoveryStatus::SUCCESS)
		{
			// already resolved to success ?
			return true;
		}
		else
		{
			// failed to resolve to success
			// parent will handle cleanup as needed
			return false;
		}
	}
	req->s = PortMappingDiscoveryStatus::SUCCESS;
	req->deadline = PortMappingAsyncRequest::TimePoint::max();
	req->discoveredIPaddress = std::move(externalIp);
	req->discoveredPort = externalPort;
	return true;
}

// Forcefully set discovery status to `status`.
// The method is called by the monitoring thread, either from apply_result_internal()
// for a failure reported by the implementation, or if the discovery process reaches timeout.
//
// The `status` may only take `FAILURE` or `TIMEOUT` values.
bool PortMappingManager::resolve_failure_internal(PortMappingAsyncRequestPtr req, PortMappingDiscoveryStatus failureStatus)
{
	ASSERT(failureStatus == PortMappingDiscoveryStatus::FAILURE || failureStatus == PortMappingDiscoveryStatus::TIMEOUT,
		"Status should either be failure or timeout");
	if (req->s != PortMappingDiscoveryStatus::IN_PROGRESS)
	{
		// Someone has already gotten ahead of us - nothing to do there.
		return false;
	}

	bool finalFailure = false;

	// Check for another implementation
	if (req->impl != currentImpl_ || switchToNextWorkingImpl(nextImplType(currImplTypeIdx_)))
	{
		// Another implementation is available - fallback to it and try again
		do {
			const auto firstResultSeq = next_result_seq_internal();
			auto newMappingId = currentImpl_->create_port_mapping(req->sourcePort, req->protocol);
			if (newMappingId >= 0)
			{
				// new impl is attempting request
				req->set_port_mapping_in_progress(PortMappingAsyncRequest::ClockType::now() + std::chrono::seconds(currentImpl_->get_discovery_timeout_seconds()), newMappingId, currentImpl_, firstResultSeq);
				return true; // attempting with different implementation
			}
		} while (switchToNextWorkingImpl(nextImplType(currImplTypeIdx_)));

		// new impl(s) failed
		finalFailure = true;
	}
	else
	{
		// no additional impl available - fail out
		finalFailure = true;
	}

	if (finalFailure)
	{
		req->s = failureStatus;
		req->deadline = PortMappingAsyncRequest::TimePoint::max();
		req->discoveredIPaddress.clear();
		req->discoveredPort = 0;
	}
	return false;
}

// MARK: - END: Unsafe functions that must only be called if mtx_ lock is already held!
