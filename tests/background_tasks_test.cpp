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

// Unit tests for the background tasks (lib/framework/background_tasks.h).
// Built with lib/framework/background_tasks.cpp and the stubs below, in place of the
// thread and debug functions of the framework and the SDL backend.
// Exits nonzero on failure.

#include "lib/framework/background_tasks.h"
#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <vector>

// MARK: - Stubs

struct WZ_THREAD
{
	int (*func)(void *);
	void *data;
	std::thread thread;
};

WZ_THREAD *wzThreadCreate(int (*threadFunc)(void *), void *data, const char * /*name*/)
{
	return new WZ_THREAD{threadFunc, data, {}};
}

void wzThreadStart(WZ_THREAD *thread)
{
	thread->thread = std::thread(thread->func, thread->data);
}

int wzThreadJoin(WZ_THREAD *thread)
{
	thread->thread.join();
	delete thread;
	return 0;
}

bool assertEnabled = false;
bool enabled_debug[LOG_LAST] = {};
char last_called_script_event[MAX_EVENT_NAME_LEN] = {};

static std::atomic<int> assertionsLogged(0);

void _debug(int /*line*/, code_part part, const char * /*function*/, const char *str, ...)
{
	if (part == LOG_INFO)
	{
		++assertionsLogged; // ASSERT logs its failures at LOG_INFO
	}
	va_list ap;
	va_start(ap, str);
	std::vfprintf(stderr, str, ap);
	va_end(ap);
	std::fputc('\n', stderr);
}

void _wzAssertFailed(int line, const char *function, const char * /*location_description*/, const char *expr_string, const char *str, ...)
{
	++assertionsLogged;
	va_list ap;
	va_start(ap, str);
	std::vfprintf(stderr, str, ap);
	va_end(ap);
	std::fprintf(stderr, "\nAssert in %s:%d (%s)\n", function, line, expr_string);
}

// MARK: - Checks

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...) \
	do { \
		++checks; \
		if (!(cond)) { \
			++failures; \
			std::fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
			std::fprintf(stderr, __VA_ARGS__); \
			std::fprintf(stderr, "\n"); \
		} \
	} while (0)

using namespace std::chrono_literals;

static bool waitFor(const std::function<bool()>& condition, std::chrono::milliseconds timeout = 5000ms)
{
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	while (!condition())
	{
		if (std::chrono::steady_clock::now() > deadline)
		{
			return false;
		}
		std::this_thread::sleep_for(1ms);
	}
	return true;
}

// Keeps every worker busy until release()
class WorkerBlocker
{
public:
	WorkerBlocker()
	{
		for (size_t i = 0; i < wz::backgroundWorkerCount(); ++i)
		{
			m_tasks.push_back(wz::runInBackground([this] {
				++m_blocked;
				while (!m_released.load())
				{
					std::this_thread::sleep_for(1ms);
				}
			}));
		}
		waitFor([this] { return m_blocked.load() == static_cast<int>(m_tasks.size()); });
	}

	~WorkerBlocker() { release(); }

	// Polls rather than wait(), which would run queued tasks on this thread
	void release()
	{
		m_released = true;
		for (auto& task : m_tasks)
		{
			waitFor([&task] { return task->done(); });
		}
	}

private:
	std::atomic<int> m_blocked{0};
	std::atomic<bool> m_released{false};
	std::vector<std::shared_ptr<wz::BackgroundTask>> m_tasks;
};

// MARK: - Tests

static void testResult()
{
	auto result = wz::runInBackgroundWithResult([] { return 6 * 7; });
	CHECK(result.valid(), "valid after start");
	CHECK(result.take() == 42, "takes the work's result");

	auto moveOnly = wz::runInBackgroundWithResult([] { return std::make_unique<int>(5); });
	auto value = moveOnly.take();
	CHECK(value && *value == 5, "takes a move-only result");
}

static void testException()
{
	auto result = wz::runInBackgroundWithResult([]() -> int { throw std::runtime_error("boom"); });
	bool threw = false;
	try
	{
		result.take();
	}
	catch (const std::runtime_error&)
	{
		threw = true;
	}
	CHECK(threw, "take() rethrows what the work threw");
}

static void testManyTasks()
{
	std::atomic<int> counter(0);
	std::vector<std::shared_ptr<wz::BackgroundTask>> tasks;
	for (int i = 0; i < 1000; ++i)
	{
		tasks.push_back(wz::runInBackground([&counter] { ++counter; }));
	}
	for (auto& task : tasks)
	{
		task->wait();
		CHECK(task->done(), "done after wait()");
	}
	CHECK(counter.load() == 1000, "every task ran once (%d)", counter.load());
}

static void testWorkerThreadFlag()
{
	CHECK(!wz::isBackgroundWorkerThread(), "the test thread is not a worker");
	if (wz::backgroundWorkerCount() == 0)
	{
		return;
	}
	WorkerBlocker blocker; // so the next task can't be run here by wait()
	auto result = wz::runInBackgroundWithResult([] { return wz::isBackgroundWorkerThread(); });
	blocker.release();
	waitFor([&result] { return result.done(); }); // let a worker run it
	CHECK(result.take(), "work on a worker sees the flag");
}

static void testWaitRunsUnstartedWorkHere()
{
	WorkerBlocker blocker;
	std::atomic<int> runs(0);
	const auto testThread = std::this_thread::get_id();
	std::thread::id ranOn;
	auto task = wz::runInBackground([&] { ++runs; ranOn = std::this_thread::get_id(); });

	CHECK(!task->waitUntil(std::chrono::steady_clock::now() + 20ms), "waitUntil() times out while the workers are busy");
	CHECK(!task->done(), "not done while the workers are busy");
	task->wait();
	CHECK(task->done(), "done after wait()");
	CHECK(ranOn == testThread, "wait() ran unstarted work on the waiting thread");

	blocker.release();
	auto later = wz::runInBackground([] {});
	later->wait(); // the workers have passed the stolen task by now (the queue is FIFO)
	CHECK(runs.load() == 1, "a worker skips work that ran elsewhere (ran %d times)", runs.load());
	CHECK(!task->runHereIfNotStarted(), "runHereIfNotStarted() is false once it ran");
}

static void testRunOneQueued()
{
	CHECK(!wz::runOneQueuedBackgroundTask(), "nothing to run when the queue is empty");
	if (wz::backgroundWorkerCount() == 0)
	{
		return; // without workers nothing is queued: work runs where it is waited for
	}
	WorkerBlocker blocker;
	const auto testThread = std::this_thread::get_id();
	std::thread::id ranOn;
	auto task = wz::runInBackground([&] { ranOn = std::this_thread::get_id(); });
	CHECK(wz::runOneQueuedBackgroundTask(), "runs the queued task");
	CHECK(task->done() && ranOn == testThread, "ran it on this thread");
	CHECK(!wz::runOneQueuedBackgroundTask(), "and took it off the queue");
}

static void testWaitUntilSucceeds()
{
	auto task = wz::runInBackground([] { std::this_thread::sleep_for(5ms); });
	if (wz::backgroundWorkerCount() == 0)
	{
		task->wait();
	}
	CHECK(task->waitUntil(std::chrono::steady_clock::now() + 5000ms), "waitUntil() returns true once done");
}

static void testOrderedJobs()
{
	const size_t count = 50;
	const size_t window = 4;
	size_t started = 0;
	size_t taken = 0;
	bool startedPastWindow = false;
	wz::OrderedBackgroundJobs<size_t> jobs(count, [&](size_t index) {
		CHECK(index == started, "starts in order (%zu, expected %zu)", index, started);
		++started;
		if (started > taken + window)
		{
			startedPastWindow = true;
		}
		return wz::runInBackgroundWithResult([index] {
			// Later jobs finish first, to check that the results still come in order
			std::this_thread::sleep_for(std::chrono::microseconds(200 * (index % 5)));
			return index * 10;
		});
	}, window);

	for (size_t i = 0; i < count; ++i)
	{
		CHECK(!jobs.finished(), "not finished before the last result");
		if (i % 2 == 0)
		{
			jobs.nextTask()->wait();
		}
		++taken; // takeNext() starts the next job once it has taken this one
		size_t result = jobs.takeNext();
		CHECK(result == i * 10, "result %zu in order (got %zu)", i, result);
	}
	CHECK(jobs.finished(), "finished after the last result");
	CHECK(started == count, "started every job (%zu)", started);
	CHECK(!startedPastWindow, "never more than the window started ahead");
}

static void testOrderedJobsDropped()
{
	// Dropping unfinished jobs must be safe: the work only holds what it captured
	std::atomic<int> runs(0);
	{
		wz::OrderedBackgroundJobs<int> jobs(10, [&runs](size_t) {
			return wz::runInBackgroundWithResult([&runs] { ++runs; return 1; });
		}, 4);
		CHECK(jobs.takeNext() == 1, "first result");
	}
	// Four started, and taking the first started a fifth. Without workers, only the taken one ran.
	const int expected = (wz::backgroundWorkerCount() > 0) ? 5 : 1;
	waitFor([&] { return runs.load() >= expected; });
	std::this_thread::sleep_for(20ms);
	CHECK(runs.load() == expected, "only the started jobs ran (%d, expected %d)", runs.load(), expected);
}

static void testShutdownDrains()
{
	std::atomic<int> counter(0);
	for (int i = 0; i < 100; ++i)
	{
		wz::runInBackground([&counter] { ++counter; });
	}
	const bool haveWorkers = wz::backgroundWorkerCount() > 0;
	wz::shutdownBackgroundWorkers();
	// Without workers, work runs only where it is waited for: nothing waited for this
	const int expected = haveWorkers ? 100 : 0;
	CHECK(counter.load() == expected, "shutdown runs the queued work (%d, expected %d)", counter.load(), expected);
}

int main()
{
	std::fprintf(stderr, "%zu background workers\n", wz::backgroundWorkerCount());

	testResult();
	testException();
	testManyTasks();
	testWorkerThreadFlag();
	testWaitRunsUnstartedWorkHere();
	testRunOneQueued();
	testWaitUntilSucceeds();
	testOrderedJobs();
	testOrderedJobsDropped();
	testShutdownDrains(); // last: stops the workers

	CHECK(assertionsLogged.load() == 0, "no assertion failed (%d)", assertionsLogged.load());

	if (failures)
	{
		std::fprintf(stderr, "%d of %d checks failed\n", failures, checks);
		return 1;
	}
	std::printf("All %d checks passed\n", checks);
	return 0;
}
