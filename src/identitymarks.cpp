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

#include "identitymarks.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"
#include "lib/framework/waitlog.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/vectorimage.h"

#include "knownplayers.h"
#include "wrappers.h"

#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

/// After a run fails (ex. out of memory), the mark is asked for again no sooner than this
static constexpr UDWORD MARK_RETRY_MS = 15000;
static constexpr size_t MARK_MAX_QUEUED = 64;
static constexpr size_t MARK_MAX_HELD = 256;
static const char *const PLACEHOLDER_IMAGE = "identity-mark-placeholder";

namespace
{

enum class MarkState
{
	Queued,
	Ready,
	Failed,
};

struct MarkEntry
{
	MarkState state = MarkState::Queued;
	insignia::Output output = {};
	insignia::Features features;
	std::string image;
	UDWORD failedAt = 0;
	UDWORD lastUsed = 0;
	bool keep = true;    ///< saved in knownplayers2.db once derived
	bool saved = false;
};

struct MarkJob
{
	IdentityId id;
	std::vector<uint8_t> input;
};

/// What the workers share with the main thread. Results go back through wzAsyncExecOnMainThread, which may run
/// after shutdown, so it holds this by shared_ptr and checks \c stopped.
struct Workers
{
	std::mutex mutex;
	std::deque<MarkJob> queue;
	bool stopped = false;
	WZ_SEMAPHORE *semaphore = nullptr;
	std::vector<WZ_THREAD *> threads;
};

}

/// Each run takes 96 MiB, so two at most, and one on the web (where memory is tighter) or on two cores or fewer.
static int markWorkerCount()
{
#if defined(__EMSCRIPTEN__)
	return 1;
#else
	return std::thread::hardware_concurrency() > 2 ? 2 : 1;
#endif
}

static std::shared_ptr<Workers> workers;
static std::map<IdentityId, MarkEntry, IdentityIdLess> marks;
static size_t imageCounter = 0;
static std::vector<std::string> freeImages;   ///< image names of dropped marks, for the next marks
static bool placeholderAdded = false;

static void makeReady(MarkEntry &entry, insignia::Output const &output)
{
	auto const &mark = insignia::Mark::v1();
	entry.output = output;
	entry.features = mark.features(output);
	if (entry.image.empty() && !freeImages.empty())
	{
		entry.image = std::move(freeImages.back());
		freeImages.pop_back();
	}
	else if (entry.image.empty())
	{
		entry.image = "identity-mark-" + std::to_string(++imageCounter);
	}
	const std::string svg = mark.svg(entry.features);
	if (iV_AddVectorImage(entry.image, svg.data(), svg.size(), VectorImageTrust::Trusted))
	{
		entry.state = MarkState::Ready;
	}
	else
	{
		entry.state = MarkState::Failed;
		entry.failedAt = realTime;
	}
}

static void dropMark(std::map<IdentityId, MarkEntry, IdentityIdLess>::iterator it)
{
	if (!it->second.image.empty())
	{
		freeImages.push_back(std::move(it->second.image));
	}
	marks.erase(it);
}

/// Drops the mark drawn longest ago once MARK_MAX_HELD are held (a queued mark stays)
static void dropOldestMark()
{
	if (marks.size() < MARK_MAX_HELD)
	{
		return;
	}
	auto oldest = marks.end();
	for (auto it = marks.begin(); it != marks.end(); ++it)
	{
		if (it->second.state != MarkState::Queued
			&& (oldest == marks.end() || realTime - it->second.lastUsed > realTime - oldest->second.lastUsed))
		{
			oldest = it;
		}
	}
	if (oldest != marks.end())
	{
		dropMark(oldest);
	}
}

static void finishMark(IdentityId const &id, bool ok, insignia::Output const &output)
{
	auto it = marks.find(id);
	if (it == marks.end())
	{
		return;
	}
	if (!ok)
	{
		debug(LOG_WARNING, "Couldn't derive a mark (out of memory?). It will be tried again.");
		it->second.state = MarkState::Failed;
		it->second.failedAt = realTime;
		return;
	}
	if (it->second.keep)
	{
		saveMark(id, insignia::Mark::version, output);
		it->second.saved = true;
	}
	makeReady(it->second, output);
}

static int workerThread(void *data)
{
	std::shared_ptr<Workers> self = *static_cast<std::shared_ptr<Workers> *>(data);
	delete static_cast<std::shared_ptr<Workers> *>(data);
	for (;;)
	{
		wzSemaphoreWait(self->semaphore);
		MarkJob job;
		{
			std::lock_guard<std::mutex> lock(self->mutex);
			if (self->stopped)
			{
				return 0;
			}
			if (self->queue.empty())
			{
				continue;   // the queue was trimmed after this wake was posted
			}
			job = std::move(self->queue.front());
			self->queue.pop_front();
		}
		insignia::Output output = {};
		const bool ok = insignia::Mark::v1().derive(job.input, output);
		std::weak_ptr<Workers> weak = self;
		wzAsyncExecOnMainThread([weak, id = std::move(job.id), ok, output]() {
			auto alive = weak.lock();
			if (alive && !alive->stopped)
			{
				finishMark(id, ok, output);
			}
		});
	}
}

static void startWorkers()
{
	if (workers)
	{
		return;
	}
	workers = std::make_shared<Workers>();
	workers->semaphore = wzSemaphoreCreate(0);
	for (int i = 0, n = markWorkerCount(); i < n; ++i)
	{
		WZ_THREAD *thread = wzThreadCreate(workerThread, new std::shared_ptr<Workers>(workers), "wzMarks");
		wzThreadStart(thread);
		workers->threads.push_back(thread);
	}
}

static void queueJob(IdentityId const &id, bool urgent)
{
	startWorkers();
	{
		std::lock_guard<std::mutex> lock(workers->mutex);
		MarkJob job{id, insignia::Mark::markInput(id)};
		if (urgent)
		{
			workers->queue.push_front(std::move(job));
		}
		else
		{
			workers->queue.push_back(std::move(job));
		}
		// drop the oldest asks that weren't urgent (whatever is still on screen asks again)
		while (workers->queue.size() > MARK_MAX_QUEUED)
		{
			auto it = marks.find(workers->queue.back().id);
			if (it != marks.end())
			{
				dropMark(it);
			}
			workers->queue.pop_back();
		}
	}
	wzSemaphorePost(workers->semaphore);
}

void identityMarkKeep(IdentityId const &id)
{
	if (headlessGameMode() || id.empty())
	{
		return;
	}
	auto it = marks.find(id);
	if (it == marks.end())
	{
		return;
	}
	auto &entry = it->second;
	entry.keep = true;
	if (entry.state == MarkState::Ready && !entry.saved)
	{
		saveMark(id, insignia::Mark::version, entry.output);
		entry.saved = true;
	}
}

static MarkEntry *lookup(IdentityId const &id, bool urgent, bool keep)
{
	if (headlessGameMode() || id.empty())
	{
		return nullptr;
	}
	auto it = marks.find(id);
	if (it != marks.end())
	{
		auto &entry = it->second;
		entry.lastUsed = realTime;
		if (keep && !entry.keep)
		{
			identityMarkKeep(id);
		}
		if (entry.state != MarkState::Failed || realTime - entry.failedAt < MARK_RETRY_MS)
		{
			return &entry;
		}
		entry.state = MarkState::Queued;
	}
	else
	{
		initKnownPlayers();
		dropOldestMark();
		MarkEntry &entry = marks[id];
		entry.lastUsed = realTime;
		entry.keep = keep;
		if (auto saved = getSavedMark(id, insignia::Mark::version))
		{
			entry.saved = true;
			makeReady(entry, saved.value());
			return &entry;
		}
	}
	queueJob(id, urgent);
	// a full queue may have dropped it again
	it = marks.find(id);
	return it != marks.end() ? &it->second : nullptr;
}

/// A dashed square with a question mark, in one color
static void addPlaceholder()
{
	if (placeholderAdded)
	{
		return;
	}
	std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\">";
	const char *const dashes[] = {"8", "18.5", "29", "39.5", "50"};
	for (auto const *d : dashes)
	{
		const std::string a = d, b = std::to_string(std::stof(a) + 6.f).substr(0, 4);
		svg += "<path d=\"M" + a + " 8H" + b + "M" + a + " 56H" + b + "M8 " + a + "V" + b + "M56 " + a + "V" + b
			+ "\" fill=\"none\" stroke=\"#fff\" stroke-width=\"2.5\"/>";
	}
	svg += "<path d=\"M25 24.5a7 7 0 1 1 10.5 6c-2.4 1.4-3.5 2.6-3.5 5.5\" fill=\"none\" stroke=\"#fff\" stroke-width=\"4\" stroke-linecap=\"round\"/>";
	svg += "<circle cx=\"32\" cy=\"44\" r=\"2.6\" fill=\"#fff\"/></svg>";
	placeholderAdded = iV_AddVectorImage(PLACEHOLDER_IMAGE, svg.data(), svg.size());
}

nonstd::optional<std::string> identityMarkImage(IdentityId const &id, bool urgent, bool keep)
{
	auto *entry = lookup(id, urgent, keep);
	if (entry && entry->state == MarkState::Ready)
	{
		return entry->image;
	}
	return nonstd::nullopt;
}

nonstd::optional<std::string> identityMarkFingerprint(IdentityId const &id, bool keep)
{
	auto *entry = lookup(id, true, keep);
	if (entry && entry->state == MarkState::Ready)
	{
		return insignia::Mark::v1().fingerprint(entry->output);
	}
	return nonstd::nullopt;
}

nonstd::optional<insignia::Features> identityMarkFeatures(IdentityId const &id)
{
	auto *entry = lookup(id, true, true);
	if (entry && entry->state == MarkState::Ready)
	{
		return entry->features;
	}
	return nonstd::nullopt;
}

void drawIdentityMark(IdentityId const *id, int x, int y, int size, bool keep)
{
	if (headlessGameMode())
	{
		return;
	}
	if (id)
	{
		if (auto image = identityMarkImage(*id, true, keep))
		{
			iV_DrawVectorImage(image.value(), static_cast<float>(x), static_cast<float>(y), static_cast<float>(size),
				static_cast<float>(size), WZCOL_WHITE);
			return;
		}
	}
	addPlaceholder();
	iV_DrawVectorImage(PLACEHOLDER_IMAGE, static_cast<float>(x), static_cast<float>(y), static_cast<float>(size),
		static_cast<float>(size), pal_RGBA(0x7d, 0x87, 0x94, 0xff));
}

void identityMarksShutdown()
{
	if (workers)
	{
		{
			std::lock_guard<std::mutex> lock(workers->mutex);
			workers->stopped = true;
			workers->queue.clear();
		}
		for (size_t i = 0; i < workers->threads.size(); ++i)
		{
			wzSemaphorePost(workers->semaphore);
		}
		// a run in progress finishes first: at most a few seconds
		{
			WaitLog waitLog("the identity mark workers");
			for (auto *thread : workers->threads)
			{
				wzThreadJoin(thread);
			}
		}
		wzSemaphoreDestroy(workers->semaphore);
		workers.reset();
	}
	while (!marks.empty())
	{
		dropMark(marks.begin());
	}
}
