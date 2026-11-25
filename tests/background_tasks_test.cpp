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

void wzThreadDetach(WZ_THREAD *thread)
{
	thread->thread.detach();
	delete thread;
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
			m_tasks.push_back(wz::deferToBackground([this] {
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
	auto result = wz::deferToBackgroundWithResult([] { return 6 * 7; });
	CHECK(result.valid(), "valid after start");
	CHECK(result.take() == 42, "takes the work's result");

	auto moveOnly = wz::deferToBackgroundWithResult([] { return std::make_unique<int>(5); });
	auto value = moveOnly.take();
	CHECK(value && *value == 5, "takes a move-only result");
}

static void testException()
{
	auto result = wz::deferToBackgroundWithResult([]() -> int { throw std::runtime_error("boom"); });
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
		tasks.push_back(wz::deferToBackground([&counter] { ++counter; }));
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
	auto result = wz::deferToBackgroundWithResult([] { return wz::isBackgroundWorkerThread(); });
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
	auto task = wz::deferToBackground([&] { ++runs; ranOn = std::this_thread::get_id(); });

	CHECK(!task->waitUntil(std::chrono::steady_clock::now() + 20ms), "waitUntil() times out while the workers are busy");
	CHECK(!task->done(), "not done while the workers are busy");
	task->wait();
	CHECK(task->done(), "done after wait()");
	CHECK(ranOn == testThread, "wait() ran unstarted work on the waiting thread");

	blocker.release();
	auto later = wz::deferToBackground([] {});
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
	auto task = wz::deferToBackground([&] { ranOn = std::this_thread::get_id(); });
	CHECK(wz::runOneQueuedBackgroundTask(), "runs the queued task");
	CHECK(task->done() && ranOn == testThread, "ran it on this thread");
	CHECK(!wz::runOneQueuedBackgroundTask(), "and took it off the queue");
}

static void testWaitUntilSucceeds()
{
	auto task = wz::deferToBackground([] { std::this_thread::sleep_for(5ms); });
	if (wz::backgroundWorkerCount() == 0)
	{
		task->wait();
	}
	CHECK(task->waitUntil(std::chrono::steady_clock::now() + 5000ms), "waitUntil() returns true once done");
}

using Prefetch = wz::BackgroundPrefetch<int, int>;

static wz::BackgroundPrefetchLimits limits(size_t maxRunning, size_t maxReadyBytes)
{
	wz::BackgroundPrefetchLimits l;
	l.maxRunning = maxRunning;
	l.maxReadyBytes = maxReadyBytes;
	return l;
}

static std::vector<std::pair<int, Prefetch::Job>> countingJobs(int first, int count, std::atomic<int>* runs, std::atomic<int>* concurrent = nullptr, std::atomic<int>* maxConcurrent = nullptr)
{
	std::vector<std::pair<int, Prefetch::Job>> jobs;
	for (int key = first; key < first + count; ++key)
	{
		jobs.emplace_back(key, [key, runs, concurrent, maxConcurrent]() {
			if (concurrent)
			{
				const int now = ++(*concurrent);
				int seen = maxConcurrent->load();
				while (now > seen && !maxConcurrent->compare_exchange_weak(seen, now)) { }
			}
			std::this_thread::sleep_for(std::chrono::microseconds(300 * (key % 4)));
			++runs[key];
			if (concurrent)
			{
				--(*concurrent);
			}
			return key * 10;
		});
	}
	return jobs;
}

static void testPrefetchInOrder()
{
	std::atomic<int> runs[64] = {};
	std::atomic<int> concurrent(0), maxConcurrent(0);
	const size_t maxRunning = 3;
	Prefetch prefetch([](const int&) { return size_t(1); }, limits(maxRunning, 1000));
	prefetch.setPending(countingJobs(0, 50, runs, &concurrent, &maxConcurrent));
	for (int key = 0; key < 50; ++key)
	{
		CHECK(prefetch.contains(key), "has %d before taking it", key);
		if (key % 2 == 0)
		{
			prefetch.task(key)->wait();
		}
		const int result = prefetch.take(key);
		CHECK(result == key * 10, "result of %d (got %d)", key, result);
		CHECK(!prefetch.contains(key), "%d is gone once taken", key);
	}
	for (int key = 0; key < 50; ++key)
	{
		CHECK(runs[key].load() == 1, "job %d ran once (%d)", key, runs[key].load());
	}
	// Asking for a job that hasn't started starts it beyond the limit: at most one more
	CHECK(maxConcurrent.load() <= static_cast<int>(maxRunning) + 1, "at most %zu + 1 jobs at once (%d)", maxRunning, maxConcurrent.load());
}

static void testPrefetchRefillsWithoutConsumer()
{
	if (wz::backgroundWorkerCount() == 0)
	{
		return;
	}
	std::atomic<int> runs[64] = {};
	Prefetch prefetch([](const int&) { return size_t(1); }, limits(2, 1000));
	prefetch.setPending(countingJobs(0, 20, runs));
	// Nothing is taken: finished jobs start the next ones by themselves
	const bool allRan = waitFor([&] { int n = 0; for (int k = 0; k < 20; ++k) { n += runs[k].load(); } return n == 20; });
	CHECK(allRan, "all jobs ran without the consumer taking any");
}

static void testPrefetchBudget()
{
	if (wz::backgroundWorkerCount() == 0)
	{
		return;
	}
	auto ran = [](std::atomic<int>* runs) { int n = 0; for (int k = 0; k < 20; ++k) { n += runs[k].load(); } return n; };
	std::atomic<int> runs[64] = {};
	Prefetch prefetch([](const int&) { return size_t(10); }, limits(1, 30));
	prefetch.setPending(countingJobs(0, 20, runs));
	waitFor([&] { return ran(runs) >= 3; });
	std::this_thread::sleep_for(30ms);
	CHECK(ran(runs) == 3, "stops once the ready results reach the budget (%d ran)", ran(runs));
	CHECK(prefetch.take(1) == 10, "takes out of order");
	waitFor([&] { return ran(runs) >= 4; });
	std::this_thread::sleep_for(30ms);
	CHECK(ran(runs) == 4, "taking one frees budget for one more (%d ran)", ran(runs));
}

static void testPrefetchSetPendingKeepsStarted()
{
	std::atomic<int> runs[64] = {};
	Prefetch prefetch([](const int&) { return size_t(1); }, limits(2, 1000));
	prefetch.setPending(countingJobs(0, 10, runs));
	CHECK(prefetch.take(7) == 70, "take a job that may not have started");
	prefetch.task(3)->wait();
	// A new order: some old keys again, some new ones, some old ones left out
	auto jobs = countingJobs(20, 5, runs);
	auto old = countingJobs(2, 3, runs); // keys 2, 3, 4
	jobs.insert(jobs.begin(), old.begin(), old.end());
	prefetch.setPending(std::move(jobs));
	CHECK(prefetch.contains(3), "kept a finished result");
	CHECK(prefetch.take(3) == 30, "its result");
	for (int key : {2, 4, 20, 21, 22, 23, 24})
	{
		CHECK(prefetch.contains(key) && prefetch.take(key) == key * 10, "key %d", key);
	}
	for (int key : {2, 3, 4, 7, 20, 24})
	{
		CHECK(runs[key].load() == 1, "job %d ran once (%d)", key, runs[key].load());
	}
	CHECK(!prefetch.contains(8) || runs[8].load() == 1, "a dropped key that hadn't started isn't kept");
}

static void testPrefetchAddPending()
{
	std::atomic<int> runs[64] = {};
	Prefetch prefetch([](const int&) { return size_t(1); }, limits(2, 1000));
	prefetch.setPending(countingJobs(0, 5, runs));
	prefetch.addPending(countingJobs(3, 6, runs)); // 3 and 4 are already there: kept; 5..8 added
	for (int key = 0; key < 9; ++key)
	{
		CHECK(prefetch.contains(key) && prefetch.take(key) == key * 10, "key %d", key);
		CHECK(runs[key].load() == 1, "job %d ran once (%d)", key, runs[key].load());
	}
}

static void testPrefetchDroppedWhileRunning()
{
	std::atomic<int> runs[64] = {};
	{
		Prefetch prefetch([](const int&) { return size_t(1); }, limits(4, 1000));
		prefetch.setPending(countingJobs(0, 30, runs));
		prefetch.take(0);
	}
	std::this_thread::sleep_for(20ms);
	int total = 0;
	for (int k = 0; k < 30; ++k) { total += runs[k].load(); }
	CHECK(total < 30, "dropping stops the jobs that hadn't started (%d ran)", total);
}

static void testPrefetchException()
{
	Prefetch prefetch([](const int&) { return size_t(1); }, limits(2, 1000));
	std::vector<std::pair<int, Prefetch::Job>> jobs;
	jobs.emplace_back(1, []() -> int { throw std::runtime_error("boom"); });
	jobs.emplace_back(2, []() { return 2; });
	prefetch.setPending(std::move(jobs));
	bool threw = false;
	try
	{
		prefetch.take(1);
	}
	catch (const std::runtime_error&)
	{
		threw = true;
	}
	CHECK(threw, "take() rethrows what the job threw");
	CHECK(prefetch.take(2) == 2, "other jobs carry on");
}

static void testPrefetchWithoutLimits()
{
	// maxRunning 0 (as without workers): nothing starts until asked for
	std::atomic<int> runs[64] = {};
	Prefetch prefetch([](const int&) { return size_t(1); }, limits(0, 1000));
	prefetch.setPending(countingJobs(0, 5, runs));
	std::this_thread::sleep_for(20ms);
	CHECK(runs[0].load() + runs[1].load() + runs[4].load() == 0, "nothing ran before it was asked for");
	CHECK(prefetch.take(4) == 40, "takes on demand");
	CHECK(runs[0].load() == 0, "the others still haven't run");
}

static void testFinishBackgroundTasks()
{
	std::atomic<int> counter(0);
	std::vector<std::shared_ptr<wz::BackgroundTask>> tasks;
	for (int i = 0; i < 50; ++i)
	{
		tasks.push_back(wz::deferToBackground([&counter] { std::this_thread::sleep_for(200us); ++counter; }));
	}
	wz::finishBackgroundTasks();
	if (wz::backgroundWorkerCount() > 0)
	{
		CHECK(counter.load() == 50, "finishBackgroundTasks() ran or waited for every queued task (%d)", counter.load());
	}
	for (auto& task : tasks)
	{
		task->wait();
	}
	CHECK(counter.load() == 50, "all ran (%d)", counter.load());
}

static void testIdleWorkersStop()
{
	const size_t count = wz::backgroundWorkerCount();
	if (count == 0)
	{
		CHECK(wz::runningBackgroundWorkerCount() == 0, "no workers to run");
		return;
	}
	wz::setBackgroundWorkerIdleTimeout(50ms);
	{
		WorkerBlocker blocker; // (starts every worker)
		std::this_thread::sleep_for(200ms);
		CHECK(wz::runningBackgroundWorkerCount() == count, "busy workers keep running past the idle timeout (%zu)", wz::runningBackgroundWorkerCount());
	}
	CHECK(waitFor([] { return wz::runningBackgroundWorkerCount() == 0; }), "idle workers stop after the timeout (%zu running)", wz::runningBackgroundWorkerCount());
	{
		WorkerBlocker blocker;
		CHECK(wz::runningBackgroundWorkerCount() == count, "the next task starts them again (%zu)", wz::runningBackgroundWorkerCount());
		auto result = wz::deferToBackgroundWithResult([] { return wz::isBackgroundWorkerThread(); });
		blocker.release();
		waitFor([&result] { return result.done(); });
		CHECK(result.take(), "restarted workers run tasks");
	}
	wz::setBackgroundWorkerIdleTimeout(std::chrono::hours(1));
}

static void testStopIdleWorkers()
{
	const size_t count = wz::backgroundWorkerCount();
	if (count == 0)
	{
		wz::stopIdleBackgroundWorkers(); // nothing to stop
		return;
	}
	{
		WorkerBlocker blocker;
		wz::stopIdleBackgroundWorkers();
		std::this_thread::sleep_for(30ms);
		CHECK(wz::runningBackgroundWorkerCount() == count, "busy workers finish first (%zu)", wz::runningBackgroundWorkerCount());
	} // (released: they find nothing to do)
	CHECK(waitFor([] { return wz::runningBackgroundWorkerCount() == 0; }), "then they stop, without the idle timeout (%zu running)", wz::runningBackgroundWorkerCount());
	std::atomic<int> counter(0);
	std::vector<std::shared_ptr<wz::BackgroundTask>> tasks;
	for (int i = 0; i < 20; ++i)
	{
		tasks.push_back(wz::deferToBackground([&counter] { ++counter; }));
	}
	CHECK(wz::runningBackgroundWorkerCount() == count, "a new task starts them again (%zu)", wz::runningBackgroundWorkerCount());
	for (auto& task : tasks)
	{
		task->wait();
	}
	CHECK(counter.load() == 20, "and they run (%d)", counter.load());
	std::this_thread::sleep_for(30ms);
	CHECK(wz::runningBackgroundWorkerCount() == count, "new work keeps them running (%zu)", wz::runningBackgroundWorkerCount());
}

static void testShutdownDrains()
{
	std::atomic<int> counter(0);
	for (int i = 0; i < 100; ++i)
	{
		(void)wz::deferToBackground([&counter] { ++counter; }); // not waited for, on purpose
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
	testPrefetchInOrder();
	testPrefetchRefillsWithoutConsumer();
	testPrefetchBudget();
	testPrefetchSetPendingKeepsStarted();
	testPrefetchAddPending();
	testPrefetchDroppedWhileRunning();
	testPrefetchException();
	testPrefetchWithoutLimits();
	testFinishBackgroundTasks();
	testIdleWorkersStop();
	testStopIdleWorkers();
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
