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
#include <cstdint>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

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

/// Queues work to run on a worker thread, or defers it to the thread that waits for it.
/// The work runs exactly once: on a worker, or in BackgroundTask::wait() if no worker has started it yet.
/// Without workers (see backgroundWorkerCount()), nothing is queued: the work runs only when a thread
/// waits for it. So keep the returned task and wait for it, or the work may never run.
[[nodiscard]] std::shared_ptr<BackgroundTask> deferToBackground(std::function<void()> work);

/// The result of work started with deferToBackgroundWithResult().
template <typename T>
class [[nodiscard]] BackgroundResult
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
	friend auto deferToBackgroundWithResult(Fn&& fn) -> BackgroundResult<std::invoke_result_t<Fn>>;

	std::shared_ptr<BackgroundTask> m_task;
	std::shared_ptr<Value> m_value;
};

/// Queues fn to run on a worker thread; take() its result from the BackgroundResult.
template <typename Fn>
auto deferToBackgroundWithResult(Fn&& fn) -> BackgroundResult<std::invoke_result_t<Fn>>
{
	using T = std::invoke_result_t<Fn>;
	BackgroundResult<T> result;
	result.m_value = std::make_shared<typename BackgroundResult<T>::Value>();
	result.m_task = deferToBackground([value = result.m_value, fn = std::forward<Fn>(fn)]() mutable {
		value->result.emplace(fn());
	});
	return result;
}

/// Runs the next queued task that no worker has started yet, on this thread. False if there is none.
/// For threads that wait for background work.
bool runOneQueuedBackgroundTask();

/// How many worker threads run background tasks while there is work: the workers start with the first
/// task, and stop when idle (see stopIdleBackgroundWorkers()). Asking doesn't start them.
/// 0 means tasks run on the thread that waits for them.
size_t backgroundWorkerCount();

/// The worker threads running now (between tasks, they stop once idle)
size_t runningBackgroundWorkerCount();

/// Lets the workers stop once they have nothing to do (the idle ones now), rather than after the idle timeout.
/// The next task starts them again.
void stopIdleBackgroundWorkers();

/// How long a worker waits for a task before it stops (5 s by default). For tuning and tests.
void setBackgroundWorkerIdleTimeout(std::chrono::milliseconds timeout);

/// Limits of a BackgroundPrefetch (see defaultBackgroundPrefetchLimits())
struct BackgroundPrefetchLimits
{
	/// Jobs started and not finished: enough to keep every worker (and a waiting thread) busy.
	/// 0 starts jobs only when their results are asked for.
	size_t maxRunning = 0;
	/// Finished results not taken yet: no job starts while they hold this many bytes or more.
	size_t maxReadyBytes = 0;
};

/// The worker count plus 2 (0 without workers), and 64 MiB of ready results (32 MiB on the web)
BackgroundPrefetchLimits defaultBackgroundPrefetchLimits();

/// Prepares results in the background, ahead of a consumer that takes them by key, in any order.
///
/// Jobs start in the order setPending() gives, within the limits, and a job that finishes starts the next one.
/// Asking for a result whose job hasn't started starts it at once (and waiting for it may run it on the waiting thread).
///
/// A job may run on any thread, so it must capture what it needs by value. The prefetch itself is used from one thread.
/// Destroying it drops the jobs that haven't started and every result (running jobs finish on their own).
template <typename Key, typename T, typename Hash = std::hash<Key>>
class BackgroundPrefetch
{
public:
	using Job = std::function<T()>;
	using SizeFunc = std::function<size_t(const T&)>;

	explicit BackgroundPrefetch(SizeFunc sizeOf, BackgroundPrefetchLimits limits = defaultBackgroundPrefetchLimits())
	: m_state(std::make_shared<State>())
	{
		m_state->sizeOf = std::move(sizeOf);
		m_state->limits = limits;
	}

	~BackgroundPrefetch()
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		m_state->cancelled = true;
		m_state->entries.clear();
		m_state->order.clear();
		m_state->readyBytes = 0;
	}

	BackgroundPrefetch(const BackgroundPrefetch&) = delete;
	BackgroundPrefetch& operator=(const BackgroundPrefetch&) = delete;

	/// The jobs to start, in this order, in place of those that haven't started yet.
	/// A key whose job has started (or finished) keeps it, and its result. If a key is listed twice, the first job counts.
	void setPending(std::vector<std::pair<Key, Job>> jobs)
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		State& s = *m_state;
		for (auto it = s.entries.begin(); it != s.entries.end(); )
		{
			it = it->second.started ? std::next(it) : s.entries.erase(it);
		}
		s.order.clear();
		for (auto& [key, job] : jobs)
		{
			if (s.entries.count(key) == 0)
			{
				Entry entry;
				entry.job = std::move(job);
				s.entries.emplace(key, std::move(entry));
				s.order.push_back(key);
			}
		}
		fillLocked(m_state);
	}

	/// Adds jobs after those waiting to start. A key that already has a job keeps it.
	void addPending(std::vector<std::pair<Key, Job>> jobs)
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		State& s = *m_state;
		for (auto& [key, job] : jobs)
		{
			if (s.entries.count(key) == 0)
			{
				Entry entry;
				entry.job = std::move(job);
				s.entries.emplace(key, std::move(entry));
				s.order.push_back(key);
			}
		}
		fillLocked(m_state);
	}

	/// True if the key has a job (waiting, running or finished) whose result hasn't been taken
	bool contains(const Key& key) const
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		return m_state->entries.count(key) != 0;
	}

	/// The task of the key's job, started now if it hasn't been. nullptr if !contains(key).
	std::shared_ptr<BackgroundTask> task(const Key& key)
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		auto it = m_state->entries.find(key);
		if (it == m_state->entries.end())
		{
			return nullptr;
		}
		if (!it->second.started)
		{
			startLocked(m_state, it->first, it->second);
		}
		return it->second.task;
	}

	/// Takes the key's result, waiting for it if needed (see BackgroundTask::wait()). Requires contains(key).
	/// Rethrows what the job threw.
	T take(const Key& key)
	{
		std::shared_ptr<BackgroundTask> keyTask = task(key);
		if (!keyTask)
		{
			throw std::logic_error("BackgroundPrefetch::take: no job for this key");
		}
		keyTask->wait();
		std::optional<T> result;
		{
			std::lock_guard<std::mutex> lock(m_state->mutex);
			State& s = *m_state;
			auto it = s.entries.find(key);
			if (it != s.entries.end() && it->second.task == keyTask)
			{
				result = std::move(it->second.result);
				s.readyBytes -= it->second.bytes;
				s.entries.erase(it);
			}
			fillLocked(m_state);
		}
		if (!result)
		{
			keyTask->rethrowIfFailed();
			throw std::logic_error("BackgroundPrefetch::take: the result was dropped");
		}
		return std::move(*result);
	}

private:
	struct Entry
	{
		Job job; // until started
		std::shared_ptr<BackgroundTask> task;
		std::optional<T> result;
		size_t bytes = 0;
		uint64_t id = 0;
		bool started = false;
	};

	struct State
	{
		std::mutex mutex;
		std::unordered_map<Key, Entry, Hash> entries;
		std::deque<Key> order; // keys whose jobs wait to start (entries taken or started since are skipped)
		size_t running = 0;
		size_t readyBytes = 0;
		uint64_t lastId = 0;
		bool cancelled = false;
		BackgroundPrefetchLimits limits;
		SizeFunc sizeOf;
	};

	static void startLocked(const std::shared_ptr<State>& state, const Key& key, Entry& entry)
	{
		entry.started = true;
		entry.id = ++state->lastId;
		++state->running;
		entry.task = deferToBackground([state, key, id = entry.id, job = std::move(entry.job)]() {
			std::optional<T> result;
			std::exception_ptr exception;
			try
			{
				result.emplace(job());
			}
			catch (...)
			{
				exception = std::current_exception();
			}
			const size_t bytes = result ? state->sizeOf(*result) : 0;
			{
				std::lock_guard<std::mutex> lock(state->mutex);
				--state->running;
				auto it = state->entries.find(key);
				if (result && !state->cancelled && it != state->entries.end() && it->second.id == id)
				{
					it->second.result = std::move(result);
					it->second.bytes = bytes;
					state->readyBytes += bytes;
				}
				fillLocked(state);
			}
			if (exception)
			{
				std::rethrow_exception(exception); // for BackgroundTask::rethrowIfFailed()
			}
		});
		entry.job = nullptr;
	}

	static void fillLocked(const std::shared_ptr<State>& state)
	{
		State& s = *state;
		while (!s.cancelled && !s.order.empty() && s.running < s.limits.maxRunning && s.readyBytes < s.limits.maxReadyBytes)
		{
			const Key key = std::move(s.order.front());
			s.order.pop_front();
			auto it = s.entries.find(key);
			if (it != s.entries.end() && !it->second.started)
			{
				startLocked(state, it->first, it->second);
			}
		}
	}

	std::shared_ptr<State> m_state;
};

/// Runs the queued tasks here and waits for those the workers run, until no task is queued or running.
/// For changes that running tasks must not see, such as rebuilding the file search path.
/// Stop whatever queues more work (ex. a BackgroundPrefetch) first.
void finishBackgroundTasks();

/// True on a background worker thread
bool isBackgroundWorkerThread() noexcept;

/// Finishes the queued tasks and stops the worker threads. Call once, at shutdown.
void shutdownBackgroundWorkers();

} // namespace wz
