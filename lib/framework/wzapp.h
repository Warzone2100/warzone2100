// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

#ifndef __INCLUDED_WZAPP_C_H__
#define __INCLUDED_WZAPP_C_H__

#include "frame.h"
#include "wzstring.h"
#include "mainthreadexec.h"
#include <string>
#include <vector>
#include <functional>
#include <nonstd/optional.hpp>
using nonstd::optional;
using nonstd::nullopt;

struct WZ_THREAD;
struct WZ_MUTEX;
struct WZ_SEMAPHORE;

struct screeninfo
{
	int width;
	int height;
	float pixel_density;
	float refresh_rate;
	uint32_t screen;
};

void wzMain(int &argc, char **argv);
bool wzMainScreenSetup(optional<video_backend> backend, int antialiasing = 0, WINDOW_MODE fullscreen = WINDOW_MODE::windowed, int vsync = 1, int lodDistanceBiasPercentage = 0, uint32_t depthMapResolution = 0, bool highDPI = true);
optional<video_backend> wzGetInitializedGfxBackend();
video_backend wzGetDefaultGfxBackendForCurrentSystem();
bool wzPromptToChangeGfxBackendOnFailure(const std::string& additionalErrorDetails = "");
void wzDisplayFatalGfxBackendFailure(const std::string& additionalErrorDetails = "");
void wzResetGfxSettingsOnFailure();
void wzGetGameToRendererScaleFactor(float *horizScaleFactor, float *vertScaleFactor);
void wzGetGameToRendererScaleFactorInt(unsigned int *horizScalePercentage, unsigned int *vertScalePercentage);
void wzMainEventLoop(std::function<void()> onShutdown);
/// Platform event pump for synchronous loading drains. Keeps the OS window responsive
/// while `runTaskToCompletion` / `runBlockingResourceLoad` spin on the main thread.
/// Called from game-layer loading housekeeping and lib/ivis_opengl blocking gfx loads.
void wzPumpEventsWhileLoading();
void wzQuit(int exitCode);              ///< Quit game
int wzGetQuitExitCode();
void wzShutdown();
/// Hides the window for the rest of the shutdown, which must not draw
void wzHideWindow();
std::vector<WINDOW_MODE> wzSupportedWindowModes();
bool wzIsSupportedWindowMode(WINDOW_MODE mode);
WINDOW_MODE wzGetNextWindowMode(WINDOW_MODE currentMode);
WINDOW_MODE wzAltEnterToggleFullscreen();
bool wzChangeWindowMode(WINDOW_MODE mode, bool silent = false);
void wzProcessPendingWindowChanges();
WINDOW_MODE wzGetCurrentWindowMode();
bool wzIsMaximized();
bool wzIsFullscreen();
bool wzWindowHasFocus();
void wzSetWindowIsResizable(bool resizable);
void wzPostChangedSwapInterval();
bool wzIsWindowResizable();
bool wzChangeDisplayScale(unsigned int displayScale);
bool wzChangeCursorScale(unsigned int cursorScale);
bool wzChangeFullscreenDisplayMode(optional<screeninfo> config);
enum class MinimizeOnFocusLossBehavior
{
	Auto = -1,
	Off = 0,
	On_Fullscreen = 1
};
MinimizeOnFocusLossBehavior wzGetCurrentMinimizeOnFocusLossBehavior();
void wzSetMinimizeOnFocusLoss(MinimizeOnFocusLossBehavior behavior);
unsigned int wzGetMaximumDisplayScaleForWindowSize(unsigned int windowWidth, unsigned int windowHeight);
unsigned int wzGetMaximumDisplayScaleForCurrentWindowSize();
unsigned int wzGetSuggestedDisplayScaleForCurrentWindowSize(unsigned int desiredMaxScreenDimension);
unsigned int wzGetCurrentDisplayScale();
/// The active refresh rate of the display the window is currently on (0 when unknown)
float wzGetCurrentDisplayRefreshRate();
void wzGetWindowResolution(int *screen, unsigned int *width, unsigned int *height);

/// Insets from each edge of the game's screen, in the units it's laid out in (pie_GetVideoBufferWidth/Height)
struct WzScreenInsets
{
	int left = 0;
	int top = 0;
	int right = 0;
	int bottom = 0;

	bool operator==(const WzScreenInsets& other) const { return left == other.left && top == other.top && right == other.right && bottom == other.bottom; }
	bool operator!=(const WzScreenInsets& other) const { return !(*this == other); }
};
/// The safe area: insets from the screen's edges where content can be covered or hard to reach, ex. by a camera
/// cutout, a notch, rounded corners or system bars. Keep important and interactive content inside them, but keep
/// drawing (ex. the 3D view) to the edges. When they change, the game is laid out again as after a resize
/// (gameScreenSizeDidChange, with the same size). Main thread only.
WzScreenInsets wzGetSafeAreaInsets();
/// Replaces the platform's safe area (ex. to try layouts for a camera cutout on a desktop), or with nullopt returns to it
void wzSetSafeAreaInsetsOverride(optional<WzScreenInsets> insets);

bool wzHasClipboardText();
WzString wzGetClipboardText();
bool wzSetClipboardText(const char *text);

/// A choice of files in a file dialog: its name, and its extensions separated by ';' (ex. "wz2100profile", or "*")
struct WzFileDialogFilter
{
	std::string name;
	std::string extensions;
};
/// Shows the system's dialog to open a file (the web build's file input). `onDone` runs on the main thread with the
/// chosen path, or nothing if the dialog was cancelled or failed. Pass the path to wzReleasePickedFile() once it's read
void wzShowOpenFileDialog(const std::vector<WzFileDialogFilter> &filters, const std::function<void (nonstd::optional<std::string> path)> &onDone);
/// Saves `data` where the player chooses in the system's save dialog, suggesting `fileName` (the web build offers it
/// as a download). `onDone` runs on the main thread: whether it was saved
void wzSaveFileAs(const std::string &fileName, const std::vector<WzFileDialogFilter> &filters, const std::vector<char> &data, const std::function<void (bool saved)> &onDone);
/// Runs `handler` with the path of each file dropped on the window (none: dropped files are ignored).
/// Pass each path to wzReleasePickedFile() once it's read
void wzSetFileDropHandler(const std::function<void (const std::string &path)> &handler);
/// Reads a file anywhere on the system (a path from the dialogs or a drop, not the game's file system). Fails for a
/// file larger than `maxSize`. `modified` (if not null) gets the time it was last changed, in seconds since 1970
bool wzReadSystemFile(const std::string &path, size_t maxSize, std::vector<char> &data, int64_t *modified = nullptr);
/// Wipes and removes the copy of a picked or dropped file that the web build keeps in memory
/// (does nothing for any other path, or on other platforms)
void wzReleasePickedFile(const std::string &path);
void wzSetCursor(CURSOR index);
CURSOR wzGetCursor();
class iV_Image;
// Returns the image and hotspot for a loaded cursor, or nullptr if unavailable
const iV_Image* wzGetCursorImage(CURSOR cur, int& hotX, int& hotY);
// Incremented whenever the cursor image set is rebuilt (e.g. coloured/mono or scale changes)
unsigned int wzGetCursorImagesGeneration();
void wzApplyCursor();
void wzShowMouse(bool visible); ///< Show the Mouse?
void wzGamepadApplyMode(); ///< Applies the current gamepad mode setting, initializing or shutting down the subsystem as needed
void wzGrabMouse();		///< Trap mouse cursor in application window
void wzReleaseMouse();	///< Undo the wzGrabMouse operation
uint32_t wzGetTicks();		///< Milliseconds since start of game
uint64_t wzGetTicksNS();	///< Nanoseconds since start of game (monotonic, high resolution)
enum DialogType {
	Dialog_Error,
	Dialog_Warning,
	Dialog_Information
};
WZ_DECL_NONNULL(2, 3) void wzDisplayDialog(DialogType type, const char *title, const char *message);	///< Throw up a modal warning dialog - title & message are UTF-8 text
WZ_DECL_NONNULL(2, 3) size_t wzDisplayDialogAdvanced(DialogType type, const char *title, const char *message, std::vector<std::string> buttonsText);

WzString wzGetPlatform();
std::vector<optional<screeninfo>> wzAvailableResolutions();
optional<screeninfo> wzGetCurrentFullscreenDisplayMode();
std::vector<unsigned int> wzAvailableDisplayScales();
std::vector<video_backend> wzAvailableGfxBackends();
unsigned int wzGetCurrentKey();
void wzDelay(unsigned int delay);	//delay in ms
// unicode text support
struct WzTextInputRect
{
	int x;
	int y;
	int width;
	int height;
};
void StartTextInput(void* pTextInputRequester, const WzTextInputRect& textInputRect);
void StopTextInput(void* pTextInputResigner);
bool isInTextInputMode();

// Whether starting text input will show the platform's on-screen keyboard (ex. on touch devices)
bool wzSystemScreenKeyboardWillShow();
void wzSetSystemScreenKeyboardSuppressed(bool suppressed);
bool wzSeemsLikeNonTouchPlatform();

// NOTE: wzBackendAttemptOpenURL should *not* be called directly - instead, call openURLInBrowser() from urlhelpers.h
bool wzBackendAttemptOpenURL(const char *url);

// System information related
uint64_t wzGetCurrentSystemRAM(); // gets the system RAM in MiB
uint32_t wzGetLogicalCPUCount();

// Thread related
WZ_THREAD *wzThreadCreate(int (*threadFunc)(void *), void *data, const char* name = nullptr);
unsigned long wzThreadID(WZ_THREAD *thread);
WZ_DECL_NONNULL(1) int wzThreadJoin(WZ_THREAD *thread);
WZ_DECL_NONNULL(1) void wzThreadDetach(WZ_THREAD *thread);
WZ_DECL_NONNULL(1) void wzThreadStart(WZ_THREAD *thread);
void wzYieldCurrentThread();
WZ_MUTEX *wzMutexCreate();
WZ_DECL_NONNULL(1) void wzMutexDestroy(WZ_MUTEX *mutex);
WZ_DECL_NONNULL(1) void wzMutexLock(WZ_MUTEX *mutex);
WZ_DECL_NONNULL(1) void wzMutexUnlock(WZ_MUTEX *mutex);
WZ_SEMAPHORE *wzSemaphoreCreate(int startValue);
WZ_DECL_NONNULL(1) void wzSemaphoreDestroy(WZ_SEMAPHORE *semaphore);
WZ_DECL_NONNULL(1) void wzSemaphoreWait(WZ_SEMAPHORE *semaphore);
WZ_DECL_NONNULL(1) bool wzSemaphoreWaitTimeout(WZ_SEMAPHORE *semaphore, int32_t timeoutMS);
WZ_DECL_NONNULL(1) void wzSemaphorePost(WZ_SEMAPHORE *semaphore);

// Asynchronously executes exec->doExecOnMainThread() on the main thread, then deletes `exec` (also on the main thread).
// `exec` must be allocated on the heap, and ownership passes to this function:
// it is not safe to access `exec` after calling wzAsyncExecOnMainThread.
//
// Thread-safe.
// May be called from any thread, at any time - including before the backend has initialized (queued execs run once the main loop starts).
// Execs run in the order they were posted, from the main loop.
// An exec posted from inside another exec runs on a later frame.
// After shutdown (wzShutdownMainThreadExecs), posts are ignored and `exec` is deliberately leaked.
//
// No guarantees are made about when it runs relative to the calling of this function -
// this function may return before, during, or after its execution on the main thread.
WZ_DECL_NONNULL(1) void wzAsyncExecOnMainThread(WZ_MAINTHREADEXEC *exec);

// Asynchronously executes execFunc() on the main thread (see above).
inline void wzAsyncExecOnMainThread(const std::function<void ()> &execFunc)
{
	wzAsyncExecOnMainThread(new WZ_MAINTHREADEXECFUNC(execFunc));
}

// Runs the execs queued by wzAsyncExecOnMainThread.
// NOTE: Main thread only. Called by the backend's event loop once per frame.
void wzProcessMainThreadExecs();

// Stops accepting execs, and abandons any still queued (they never run).
// NOTE: Main thread only. Called by the backend during shutdown, after the main loop has stopped.
void wzShutdownMainThreadExecs();

#if !defined(HAVE_STD_THREAD)
# define HAVE_STD_THREAD 0
#endif

#if !defined(WZ_CC_MINGW) || HAVE_STD_THREAD

#include <mutex>
#include <future>

namespace wz
{
	using mutex = std::mutex;
	template <typename R>
	using future = std::future<R>;
	template <typename RA>
	using packaged_task = std::packaged_task<RA>;
	using thread = std::thread;
}

#else  // Workaround for cross-compiler without std::mutex.

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <functional>

namespace wz
{
	class mutex
	{
	public:
		mutex() : handle(wzMutexCreate()) {}
		~mutex() { wzMutexDestroy(handle); }

		mutex(mutex const &) = delete;
		mutex &operator =(mutex const &) = delete;

		void lock() { wzMutexLock(handle); }
		//bool try_lock();
		void unlock() { wzMutexUnlock(handle); }

	private:
		WZ_MUTEX *handle;
	};

	template <typename R>
	class future
	{
	public:
		future() = default;
		future(future &&other) : internal(std::move(other.internal)) {}
		future(future const &) = delete;
		future &operator =(future &&other) = default;
		future &operator =(future const &) = delete;
		//std::shared_future<T> share();
		R get() { auto &data = *internal; wzSemaphoreWait(data.sem); return std::move(data.ret); }
		/// Only a zero timeout is supported - anything longer reports timeout without waiting.
		template <typename Rep, typename Period>
		std::future_status wait_for(std::chrono::duration<Rep, Period> const &) const
		{
			return internal->done.load(std::memory_order_acquire) ? std::future_status::ready : std::future_status::timeout;
		}
		//valid(), wait();

		struct Internal  // Should really be a promise.
		{
			Internal() : sem(wzSemaphoreCreate(0)) {}
			~Internal() { wzSemaphoreDestroy(sem); }
			R ret;
			WZ_SEMAPHORE *sem;
			std::atomic<bool> done{false};
		};

		std::shared_ptr<Internal> internal;
	};

	template <typename RA>
	class packaged_task;

	template <typename R, typename... A>
	class packaged_task<R (A...)>
	{
	public:
		packaged_task() = default;
		template <typename F>
		explicit packaged_task(F &&f) { function = std::move(f); internal = std::make_shared<typename future<R>::Internal>(); }
		packaged_task(packaged_task &&) = default;
		packaged_task(packaged_task const &) = delete;

		future<R> get_future() { future<R> future; future.internal = internal; return std::move(future); }
		void operator ()(A &&... args) { auto &data = *internal; data.ret = function(std::forward<A>(args)...); data.done.store(true, std::memory_order_release); wzSemaphorePost(data.sem); }

	private:
		std::function<R (A...)> function;
		std::shared_ptr<typename future<R>::Internal> internal;
	};

	class thread
	{
	public:
		thread() : internal(nullptr) {}
		thread(thread &&other) : internal(other.internal) { other.internal = nullptr; }
		template <typename Function, typename... Args>
		explicit thread(Function &&f, Args &&...args) : internal(wzThreadCreate([](void *vf) { auto F = (std::function<void ()> *)vf; (*F)(); delete F; return 0; }, new std::function<void ()>(std::bind(std::forward<Function>(f), std::forward<Args>(args)...)))) { wzThreadStart(internal); }
		thread(thread const &) = delete;
		~thread() { if (internal) { std::terminate(); } }
		thread &operator =(thread &&other) { std::swap(internal, other.internal); return *this; }
		void join() { if (!internal) { std::terminate(); } wzThreadJoin(internal); internal = nullptr; }
		void detach() { if (!internal) { std::terminate(); } wzThreadDetach(internal); internal = nullptr; }

	private:
		WZ_THREAD *internal;
	};
}

#endif

#endif
