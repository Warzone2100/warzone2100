// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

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
/** @file resource_loading_controller.cpp
 * Implementation of `ResourceLoadingController`.
 */

#include "resource_loading_controller.h"
#include "background_tasks.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <new>
#include <ratio>
#include <utility>

static std::string loadingDomainSeparator()
{
	return " / ";
}

struct ResourceLoadingController::ResourceLoadingSubmission
{
	LoadingTaskHandle task;
	FramePolicy policy{};
};

ResourceLoadingController::~ResourceLoadingController()
{
	resetTaskState();
}

ResourceLoadingController& ResourceLoadingController::instance()
{
	static ResourceLoadingController* const instance = new ResourceLoadingController();
	return *instance;
}

ResourceLoadingController::FrameYield ResourceLoadingController::yieldFrame() noexcept
{
	return FrameYield{this};
}

void ResourceLoadingController::FrameYield::await_suspend(std::coroutine_handle<> h) const noexcept
{
	ASSERT(controller != nullptr, "yieldFrame without controller");
	auto& top = controller->topFrame();
	ASSERT(top.handle.address() == h.address(),
	       "yieldFrame must suspend the execution stack top");
	top.state = ExecutionFrameState::Paused;
}

ResourceLoadingController::BackgroundWait ResourceLoadingController::waitFor(std::shared_ptr<wz::BackgroundTask> task) noexcept
{
	return BackgroundWait{this, std::move(task)};
}

bool ResourceLoadingController::BackgroundWait::await_ready() const noexcept
{
	ASSERT(task != nullptr, "waitFor without a task");
	return task == nullptr || task->done();
}

void ResourceLoadingController::BackgroundWait::await_suspend(std::coroutine_handle<> h) const noexcept
{
	ASSERT(controller != nullptr, "waitFor without controller");
	auto& top = controller->topFrame();
	ASSERT(top.handle.address() == h.address(),
	       "waitFor must suspend the execution stack top");
	ASSERT(controller->awaitedTask == nullptr, "already waiting for a background task");
	top.state = ExecutionFrameState::Paused;
	controller->awaitedTask = task;
}

bool ResourceLoadingController::waitForAwaitedTask(std::chrono::steady_clock::time_point deadline)
{
	if (!awaitedTask)
	{
		return true;
	}
	// If no worker has started it yet, it runs here. Otherwise help with other queued work until the deadline,
	// then sleep until it's done, but not past the deadline.
	if (!awaitedTask->done() && !awaitedTask->runHereIfNotStarted())
	{
		while (!awaitedTask->done() && std::chrono::steady_clock::now() < deadline && wz::runOneQueuedBackgroundTask())
		{
		}
		if (!awaitedTask->waitUntil(deadline))
		{
			return false;
		}
	}
	awaitedTask.reset();
	return true;
}

ResourceLoadingController::ExecutionFrame& ResourceLoadingController::topFrame()
{
	ASSERT(hasActiveExecution(), "topFrame without active execution");
	return executionStack.back();
}

const ResourceLoadingController::ExecutionFrame& ResourceLoadingController::topFrame() const
{
	ASSERT(hasActiveExecution(), "topFrame without active execution");
	return executionStack.back();
}

void ResourceLoadingController::pushFrame(std::coroutine_handle<> handle, FramePolicy policy,
                                          LoadingTaskPromiseBase* promiseBase)
{
	ASSERT(handle, "pushFrame with null handle");
	ASSERT(!handle.done(), "pushFrame with already-completed coroutine");
	ASSERT(!sessionFinished, "pushFrame after load session finished");
	ASSERT(promiseBase != nullptr, "pushFrame with null promiseBase");
	noteFrameAlive(promiseBase);
	executionStack.push_back(ExecutionFrame{handle, ExecutionFrameState::Paused, policy, promiseBase});
}

void ResourceLoadingController::popAndDestroyTop() noexcept
{
	if (executionStack.empty())
	{
		return;
	}
	const std::coroutine_handle<> handle = executionStack.back().handle;
	executionStack.pop_back();
	if (handle)
	{
		handle.destroy();
	}
}

void ResourceLoadingController::onFrameFinished(bool succeeded) noexcept
{
	ASSERT(!sessionFinished, "onFrameFinished after load session finished");
	ASSERT(hasActiveExecution(), "onFrameFinished without active execution");
	const std::coroutine_handle<> finished = executionStack.back().handle;
	ASSERT(finished.done(), "onFrameFinished for a coroutine that is not done");
	executionStack.pop_back();
	if (executionStack.empty())
	{
		sessionRootHandle = finished;
		terminalSucceeded = succeeded;
		sessionFinished = true;
		ASSERT(!hasActiveExecution(), "sessionFinished requires empty execution stack");
	}
	// Nested completion: keep `finished` alive until the parent's ChildTaskAwaiter::await_resume.
}

void ResourceLoadingController::start(LoadingTaskHandle task, FramePolicy policy)
{
	ASSERT(!hasActiveExecution(), "ResourceLoadingController.start called while execution is active");
	auto session = task.release();
	ASSERT(session.handle, "ResourceLoadingController.start given an empty task");
	ASSERT(session.promiseBase != nullptr, "ResourceLoadingController.start given null promiseBase");
	session.promiseBase->controller = this;
	sessionFinished = false;
	sessionRootHandle = {};
	terminalSucceeded = true;
	pushFrame(session.handle, policy, session.promiseBase);
	ASSERT(executionStack.size() == 1, "start must leave a single root execution frame");
}

LoadStepStatus ResourceLoadingController::stepOneQuantum()
{
	if (sessionFinished)
	{
		ASSERT(!hasActiveExecution(), "sessionFinished requires empty execution stack");
		return terminalSucceeded ? LoadStepStatus::Completed : LoadStepStatus::Failed;
	}

	ASSERT(hasActiveExecution(), "ResourceLoadingController.stepOneQuantum without active execution");

	ExecutionFrame& top = topFrame();
	ASSERT(top.state == ExecutionFrameState::Paused,
	       "stepOneQuantum must resume a paused execution frame");
	ASSERT(awaitedTask == nullptr, "stepOneQuantum while still waiting for a background task");
	top.state = ExecutionFrameState::Running;
	top.handle.resume();

	if (sessionFinished)
	{
		ASSERT(!hasActiveExecution(), "sessionFinished requires empty execution stack");
		return terminalSucceeded ? LoadStepStatus::Completed : LoadStepStatus::Failed;
	}

	ASSERT(hasActiveExecution() && !sessionFinished,
	       "InProgress requires active execution and an unfinished session");
	return LoadStepStatus::InProgress;
}

void ResourceLoadingController::completeActiveSubmission(LoadStepStatus result)
{
	if (result == LoadStepStatus::InProgress)
	{
		return;
	}

	activeSubmission.reset();
	resetTaskState();
	startNextPendingSubmission();
}

void ResourceLoadingController::resetTaskState() noexcept
{
	while (!executionStack.empty())
	{
		popAndDestroyTop();
	}
	if (sessionRootHandle)
	{
		sessionRootHandle.destroy();
		sessionRootHandle = {};
	}
	sessionFinished = false;
	terminalSucceeded = true;
	awaitedTask.reset(); // the task itself still finishes, on its own
	ASSERT(!hasActiveExecution() && !sessionFinished, "resetTaskState must clear execution state");
	ASSERT(loadingDomains.empty(), "loading domain stack leaked");
	ASSERT(liveFrames.empty(), "live loading frames leaked");
	loadingDomains.clear();
	loadingDomainPathCache.clear();
	liveFrames.clear();
}

void ResourceLoadingController::pushLoadingDomain(LoadingTaskPromiseBase* owner, std::string name)
{
	ASSERT(owner != nullptr, "pushLoadingDomain with null owner");
	ASSERT(!name.empty(), "pushLoadingDomain with empty name");

	std::string next = loadingDomainPathCache;
	if (!loadingDomains.empty())
	{
		next += loadingDomainSeparator();
	}
	next += name;

	loadingDomains.push_back(LoadingDomainSegment{owner, std::move(name)});
	loadingDomainPathCache = std::move(next);
}

void ResourceLoadingController::popLoadingDomain(LoadingTaskPromiseBase* owner) noexcept
{
	ASSERT(owner != nullptr, "popLoadingDomain with null owner");
	if (owner == nullptr)
	{
		return;
	}

	const auto it = std::find_if(loadingDomains.rbegin(), loadingDomains.rend(),
		[owner](const LoadingDomainSegment& segment) { return segment.owner == owner; });
	ASSERT(it != loadingDomains.rend(), "popLoadingDomain owner is not on the domain stack");
	if (it == loadingDomains.rend())
	{
		return;
	}
	ASSERT(it == loadingDomains.rbegin(), "loading domain pop is not LIFO");

	loadingDomains.erase(std::next(it).base());

	try
	{
		const std::string separator = loadingDomainSeparator();
		std::string next;
		for (size_t i = 0; i < loadingDomains.size(); ++i)
		{
			if (i != 0)
			{
				next += separator;
			}
			next += loadingDomains[i].name;
		}
		loadingDomainPathCache = std::move(next);
	}
	catch (const std::bad_alloc&)
	{
		loadingDomainPathCache.clear();
	}
}

std::string_view ResourceLoadingController::loadingDomainPath() const noexcept
{
	return loadingDomainPathCache;
}

void ResourceLoadingController::noteFrameAlive(LoadingTaskPromiseBase* promise)
{
	ASSERT(promise != nullptr, "noteFrameAlive with null promise");
	if (promise == nullptr)
	{
		return;
	}
	const bool alreadyLive = std::any_of(liveFrames.begin(), liveFrames.end(),
		[promise](const LiveFrame& frame) { return frame.promise == promise; });
	ASSERT(!alreadyLive, "noteFrameAlive for a promise that is already live");
	if (alreadyLive)
	{
		return;
	}
	const uint64_t generation = nextFrameGeneration;
	liveFrames.push_back(LiveFrame{promise, generation});
	// Set after the push, so a frame whose push threw keeps generation 0.
	++nextFrameGeneration;
	promise->frameGeneration = generation;
}

void ResourceLoadingController::noteFrameDead(LoadingTaskPromiseBase* promise) noexcept
{
	if (promise == nullptr)
	{
		return;
	}
	const auto it = std::find_if(liveFrames.begin(), liveFrames.end(),
		[promise](const LiveFrame& frame) { return frame.promise == promise; });
	if (it != liveFrames.end())
	{
		liveFrames.erase(it);
	}
}

bool ResourceLoadingController::isLiveFrame(const LoadingTaskPromiseBase* promise,
                                            uint64_t generation) const noexcept
{
	return promise != nullptr && generation != 0
	    && std::any_of(liveFrames.begin(), liveFrames.end(),
	                   [promise, generation](const LiveFrame& frame)
	                   {
	                       return frame.promise == promise && frame.generation == generation;
	                   });
}

bool ResourceLoadingController::isOnExecutionStack(const LoadingTaskPromiseBase* promise) const noexcept
{
	return std::any_of(executionStack.begin(), executionStack.end(),
		[promise](const ExecutionFrame& frame) { return frame.promiseBase == promise; });
}

void ResourceLoadingController::requestImpl(LoadingTaskHandle task, FramePolicy policy)
{
	ASSERT(!task.empty(), "request given empty LoadingTaskHandle");
	auto submission = std::make_unique<ResourceLoadingSubmission>();
	submission->task = std::move(task);
	submission->policy = policy;

	if (activeSubmission)
	{
		pendingSubmissions.push(std::move(submission));
		return;
	}

	begin(std::move(submission));
}

void ResourceLoadingController::begin(std::unique_ptr<ResourceLoadingSubmission> submission)
{
	ASSERT(!activeSubmission, "begin called while another submission is active");
	ASSERT(submission && !submission->task.empty(), "begin given empty LoadingTask");
	const FramePolicy policy = submission->policy;
	activeSubmission = std::move(submission);
	resetTaskState();
	start(std::move(activeSubmission->task), policy);
}

void ResourceLoadingController::startNextPendingSubmission()
{
	if (pendingSubmissions.empty())
	{
		return;
	}
	std::unique_ptr<ResourceLoadingSubmission> nextSubmission = std::move(pendingSubmissions.front());
	pendingSubmissions.pop();
	begin(std::move(nextSubmission));
}

void ResourceLoadingController::cancelAll()
{
	ASSERT_OR_RETURN(, !isExecutingLoadingCoroutine(), "cancelAll called from inside a LoadingTask coroutine");

	pendingSubmissions = {};
	if (!activeSubmission)
	{
		return;
	}
	activeSubmission.reset();
	resetTaskState();
}

bool ResourceLoadingController::active() const
{
	return activeSubmission != nullptr;
}

void ResourceLoadingController::step()
{
	using MinimumStepDuration = std::chrono::duration<int, std::ratio<1, 60>>;

	ASSERT(activeSubmission, "step called without an active submission");
	const auto minDeadline = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(MinimumStepDuration(1));
	do
	{
		if (!waitForAwaitedTask(minDeadline))
		{
			break; // nothing to resume until the background task is done: let the frame go on
		}
		completeActiveSubmission(stepOneQuantum());
	} while (std::chrono::steady_clock::now() < minDeadline && hasActiveExecution());
}

ResourceLoadingController::FrameProcessingMode ResourceLoadingController::currentFrameProcessingMode() const
{
	ASSERT(activeSubmission, "currentFrameProcessingMode without active submission");
	ASSERT(hasActiveExecution(), "currentFrameProcessingMode without active execution");
	return topFrame().policy.frameMode;
}

bool ResourceLoadingController::loadingScreenHandledByController() const
{
	if (!activeSubmission)
	{
		return false;
	}
	if (!hasActiveExecution())
	{
		return activeSubmission->policy.showLoadingScreen;
	}
	return topFrame().policy.showLoadingScreen;
}

bool ResourceLoadingController::isExecutingLoadingCoroutine() const noexcept
{
	return hasActiveExecution()
	    && topFrame().state == ExecutionFrameState::Running;
}
