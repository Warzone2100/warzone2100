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

/** \file
 *  A small pool of worker threads for CPU work that loading would otherwise do on the main thread,
 *  such as decoding and compressing textures.
 *
 *  A task runs exactly once: on a worker, or on the thread that waits for it, if no worker has started it yet.
 *  So waiting never sits idle behind a queue, and with no worker threads (a single core, or a build without
 *  threads) the work simply runs where it is waited for, on the same code path.
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>

namespace wz
{

class BackgroundTask
{
public:
	explicit BackgroundTask(std::function<void()> work);
	BackgroundTask(const BackgroundTask&) = delete;
	BackgroundTask& operator=(const BackgroundTask&) = delete;

	/// True once the work has finished (or thrown).
	bool done() const noexcept;

	/// Runs the work on this thread if no worker has started it yet. Returns true if it ran here.
	bool runHereIfNotStarted();

	/// Returns once the work is done, running it on this thread if no worker has started it yet.
	/// While a worker runs it, this thread runs other queued tasks (see runOneQueuedBackgroundTask()).
	void wait();

	/// Returns true once the work is done, or false if the deadline passes first.
	/// Unlike wait(), it never runs the work on this thread.
	bool waitUntil(std::chrono::steady_clock::time_point deadline);

	/// Rethrows an exception the work threw, if any. Call only once done().
	void rethrowIfFailed() const;

private:
	friend class BackgroundWorkers;

	enum class State : int { Queued, Running, Done };

	/// Queued -> Running; false if it was already started.
	bool tryStart() noexcept;
	/// Runs the work of a task this thread has started.
	void runStarted() noexcept;

	std::atomic<State> m_state{State::Queued};
	std::function<void()> m_work;
	std::exception_ptr m_exception;
	std::mutex m_mutex;
	std::condition_variable m_doneCondition;
};

/// Queues work to run on a worker thread.
/// Without workers (see backgroundWorkerCount()), the work runs only when a thread waits for it:
/// work that nothing waits for may never run.
std::shared_ptr<BackgroundTask> runInBackground(std::function<void()> work);

/// The result of work started with runInBackgroundWithResult().
template <typename T>
class BackgroundResult
{
public:
	BackgroundResult() = default;

	bool valid() const noexcept { return m_task != nullptr; }
	bool done() const noexcept { return m_task && m_task->done(); }
	const std::shared_ptr<BackgroundTask>& task() const noexcept { return m_task; }

	/// Waits (see BackgroundTask::wait()) and takes the result. Rethrows what the work threw.
	T take()
	{
		m_task->wait();
		m_task->rethrowIfFailed();
		return std::move(*m_value->result);
	}

private:
	struct Value
	{
		std::optional<T> result;
	};

	template <typename Fn>
	friend auto runInBackgroundWithResult(Fn&& fn) -> BackgroundResult<std::invoke_result_t<Fn>>;

	std::shared_ptr<BackgroundTask> m_task;
	std::shared_ptr<Value> m_value;
};

/// Queues fn to run on a worker thread; take() its result from the BackgroundResult.
template <typename Fn>
auto runInBackgroundWithResult(Fn&& fn) -> BackgroundResult<std::invoke_result_t<Fn>>
{
	using T = std::invoke_result_t<Fn>;
	BackgroundResult<T> result;
	result.m_value = std::make_shared<typename BackgroundResult<T>::Value>();
	result.m_task = runInBackground([value = result.m_value, fn = std::forward<Fn>(fn)]() mutable {
		value->result.emplace(fn());
	});
	return result;
}

/// Runs the next queued task that no worker has started yet, on this thread. False if there is none.
/// For threads that wait for background work.
bool runOneQueuedBackgroundTask();

/// How many worker threads run background tasks.
/// 0 means tasks run on the thread that waits for them.
size_t backgroundWorkerCount();

/// How many jobs to keep started ahead of the consumer: enough to keep every worker busy
/// while the consumer handles one result, and few enough to bound the memory the results hold.
size_t backgroundJobWindow();

/// Runs a sequence of jobs in the background, a window ahead, and hands back their results in order.
/// start(i) is called on the consuming thread, so it can read state that only that thread may touch.
/// The work it queues must capture what it needs by value.
template <typename T>
class OrderedBackgroundJobs
{
public:
	using StartFunc = std::function<BackgroundResult<T>(size_t index)>;

	OrderedBackgroundJobs(size_t count, StartFunc start, size_t window = backgroundJobWindow())
	: m_count(count), m_window(std::max<size_t>(window, 1)), m_start(std::move(start))
	{ }

	/// True once every result has been taken.
	bool finished() const noexcept { return m_nextToTake >= m_count; }

	/// The task the next result waits on (to await it without blocking). Starts jobs up to the window.
	const std::shared_ptr<BackgroundTask>& nextTask()
	{
		fill();
		return m_pending.front().task();
	}

	/// Takes the next result in order, waiting for it if needed, and starts the next job.
	T takeNext()
	{
		fill();
		BackgroundResult<T> next = std::move(m_pending.front());
		m_pending.pop_front();
		++m_nextToTake;
		fill();
		return next.take();
	}

private:
	void fill()
	{
		while (m_nextToStart < m_count && m_pending.size() < m_window)
		{
			m_pending.push_back(m_start(m_nextToStart++));
		}
	}

	size_t m_count;
	size_t m_window;
	StartFunc m_start;
	size_t m_nextToStart = 0;
	size_t m_nextToTake = 0;
	std::deque<BackgroundResult<T>> m_pending;
};

/// True on a background worker thread
bool isBackgroundWorkerThread() noexcept;

/// Finishes the queued tasks and stops the worker threads. Call once, at shutdown.
void shutdownBackgroundWorkers();

} // namespace wz
