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

#include "background_tasks.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <thread>
#include <vector>

namespace wz
{

// MARK: - BackgroundTask

BackgroundTask::BackgroundTask(std::function<void()> work)
	: m_work(std::move(work))
{ }

bool BackgroundTask::done() const noexcept
{
	return m_state.load(std::memory_order_acquire) == State::Done;
}

bool BackgroundTask::tryStart() noexcept
{
	State expected = State::Queued;
	return m_state.compare_exchange_strong(expected, State::Running, std::memory_order_acq_rel);
}

void BackgroundTask::runStarted() noexcept
{
	try
	{
		m_work();
	}
	catch (...)
	{
		m_exception = std::current_exception();
	}
	m_work = nullptr; // release what the work captured, on the thread that ran it
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_state.store(State::Done, std::memory_order_release);
	}
	m_doneCondition.notify_all();
}

bool BackgroundTask::runHereIfNotStarted()
{
	if (!tryStart())
	{
		return false;
	}
	runStarted();
	return true;
}

void BackgroundTask::wait()
{
	if (done() || runHereIfNotStarted())
	{
		return;
	}
	// A worker runs it: help with the other queued work meanwhile
	while (!done() && runOneQueuedBackgroundTask())
	{
	}
	std::unique_lock<std::mutex> lock(m_mutex);
	m_doneCondition.wait(lock, [this] { return done(); });
}

bool BackgroundTask::waitUntil(std::chrono::steady_clock::time_point deadline)
{
	if (done())
	{
		return true;
	}
	std::unique_lock<std::mutex> lock(m_mutex);
	return m_doneCondition.wait_until(lock, deadline, [this] { return done(); });
}

void BackgroundTask::rethrowIfFailed() const
{
	ASSERT(done(), "rethrowIfFailed before the task is done");
	if (m_exception)
	{
		std::rethrow_exception(m_exception);
	}
}

// MARK: - Workers

static thread_local bool tlsIsBackgroundWorker = false;

class BackgroundWorkers
{
public:
	static BackgroundWorkers& instance()
	{
		// Never destroyed, so exit() without shutdownBackgroundWorkers() (ex. after a fatal error)
		// doesn't destroy the condition variables idle workers wait on
		static BackgroundWorkers* workers = new BackgroundWorkers();
		return *workers;
	}

	size_t workerCount()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		startIfNeeded();
		return m_threads.size();
	}

	/// The worker count, without starting the workers if they haven't started (they start with the first task)
	size_t expectedWorkerCount()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return (m_started) ? m_threads.size() : desiredWorkerCountLocked();
	}

	void submit(std::shared_ptr<BackgroundTask> task)
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			startIfNeeded();
			if (m_threads.empty())
			{
				return; // runs where it is waited for
			}
			m_queue.push_back(std::move(task));
		}
		m_queueCondition.notify_one();
	}

	/// Runs the next queued task that no one has started, on this thread. False if there is none.
	bool runOneQueued()
	{
		for (;;)
		{
			std::shared_ptr<BackgroundTask> task;
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (m_queue.empty())
				{
					return false;
				}
				task = std::move(m_queue.front());
				m_queue.pop_front();
			}
			if (task->tryStart())
			{
				task->runStarted();
				return true;
			}
		}
	}

	/// Runs the queued tasks here, and waits for the running ones, until none is queued or running
	void finish()
	{
		for (;;)
		{
			while (runOneQueued())
			{
			}
			std::unique_lock<std::mutex> lock(m_mutex);
			m_idleCondition.wait(lock, [this] { return m_active == 0 || !m_queue.empty(); });
			if (m_active == 0 && m_queue.empty())
			{
				return;
			}
		}
	}

	void shutdown()
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_stopping = true;
		}
		m_queueCondition.notify_all();
		for (WZ_THREAD *thread : m_threads)
		{
			wzThreadJoin(thread);
		}
		m_threads.clear();
	}

private:
	/// One fewer than the number of cores, so the main thread keeps one.
	static size_t desiredWorkerCount()
	{
#if defined(__EMSCRIPTEN__)
		// Threads come from a fixed-size pool of web workers shared with the rest of the game (PTHREAD_POOL_SIZE)
		constexpr size_t maxWorkers = 2;
#else
		constexpr size_t maxWorkers = 8;
#endif
		if (const char* overrideCount = getenv("WZ_BACKGROUND_WORKERS"))
		{
			// For testing and troubleshooting: 0 runs all background work on the threads that wait for it
			char* end = nullptr;
			const unsigned long count = strtoul(overrideCount, &end, 10);
			if (end != overrideCount && *end == '\0')
			{
				debug(LOG_INFO, "WZ_BACKGROUND_WORKERS: using %lu background workers", std::min<unsigned long>(count, maxWorkers));
				return std::min<size_t>(count, maxWorkers);
			}
			debug(LOG_INFO, "Unrecognized WZ_BACKGROUND_WORKERS value \"%s\" (expected a number) - ignoring", overrideCount);
		}
		const unsigned cores = std::thread::hardware_concurrency(); // 0 when it can't tell
		return std::min<size_t>((cores > 1) ? cores - 1 : 0, maxWorkers);
	}

	/// With m_mutex held. Worked out once.
	size_t desiredWorkerCountLocked()
	{
		if (!m_desiredWorkerCount.has_value())
		{
			m_desiredWorkerCount = desiredWorkerCount();
		}
		return m_desiredWorkerCount.value();
	}

	/// With m_mutex held.
	void startIfNeeded()
	{
		if (m_started || m_stopping)
		{
			return;
		}
		m_started = true;
		const size_t count = desiredWorkerCountLocked();
		for (size_t i = 0; i < count; ++i)
		{
			WZ_THREAD *thread = wzThreadCreate(workerMain, this, "wzBackground");
			if (thread == nullptr)
			{
				break;
			}
			m_threads.push_back(thread);
			wzThreadStart(thread);
		}
		debug(LOG_WZ, "Started %zu background worker threads", m_threads.size());
	}

	static int workerMain(void *data)
	{
		tlsIsBackgroundWorker = true;
		static_cast<BackgroundWorkers *>(data)->run();
		return 0;
	}

	void run()
	{
		for (;;)
		{
			std::shared_ptr<BackgroundTask> task;
			{
				std::unique_lock<std::mutex> lock(m_mutex);
				m_queueCondition.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
				if (m_queue.empty())
				{
					return; // stopping, and nothing left to do
				}
				task = std::move(m_queue.front());
				m_queue.pop_front();
				// A waiting thread may have run it already. Claimed under the lock, so finish() sees it as active.
				if (!task->tryStart())
				{
					continue;
				}
				++m_active;
			}
			task->runStarted();
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				--m_active;
			}
			m_idleCondition.notify_all();
		}
	}

	std::mutex m_mutex;
	std::condition_variable m_queueCondition;
	std::condition_variable m_idleCondition;
	size_t m_active = 0; // tasks the workers run
	std::deque<std::shared_ptr<BackgroundTask>> m_queue;
	std::vector<WZ_THREAD *> m_threads;
	std::optional<size_t> m_desiredWorkerCount;
	bool m_started = false;
	bool m_stopping = false;
};

std::shared_ptr<BackgroundTask> deferToBackground(std::function<void()> work)
{
	auto task = std::make_shared<BackgroundTask>(std::move(work));
	BackgroundWorkers::instance().submit(task);
	return task;
}

size_t backgroundWorkerCount()
{
	return BackgroundWorkers::instance().workerCount();
}

bool runOneQueuedBackgroundTask()
{
	return BackgroundWorkers::instance().runOneQueued();
}

BackgroundPrefetchLimits defaultBackgroundPrefetchLimits()
{
	BackgroundPrefetchLimits limits;
	const size_t workers = BackgroundWorkers::instance().expectedWorkerCount();
	limits.maxRunning = (workers > 0) ? workers + 2 : 0;
#if defined(__EMSCRIPTEN__)
	limits.maxReadyBytes = size_t(32) << 20;
#else
	limits.maxReadyBytes = size_t(64) << 20;
#endif
	return limits;
}

void finishBackgroundTasks()
{
	BackgroundWorkers::instance().finish();
}

bool isBackgroundWorkerThread() noexcept
{
	return tlsIsBackgroundWorker;
}

void shutdownBackgroundWorkers()
{
	BackgroundWorkers::instance().shutdown();
}

} // namespace wz
