// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2022-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

#if defined(__EMSCRIPTEN__)

#include "emscripten_helpers.h"
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <cstdlib>
#include <algorithm>
#include <unistd.h>
#include <sodium.h>
#include "lib/ivis_opengl/gfx_api.h"

/* Older Emscriptens don't have this, but it's needed for wasm64 compatibility. */
#ifndef MAIN_THREAD_EM_ASM_PTR
	#ifdef __wasm64__
		#error You need to upgrade your Emscripten compiler to support wasm64
	#else
		#define MAIN_THREAD_EM_ASM_PTR MAIN_THREAD_EM_ASM_INT
	#endif
#endif

EM_JS_DEPS(wz2100emhelpers, "$stringToUTF8,$UTF8ToString");

static std::string windowLocationURL;
static WzString emBottomRendererSystemInfoText;

static const char *randomImplementationName()
{
	return "getentropy";
}

static void randomBuf(void * const buf, const size_t size)
{
	auto *p = static_cast<unsigned char *>(buf);
	for (size_t left = size; left > 0; )
	{
		const size_t chunk = std::min<size_t>(left, 256); // getentropy's limit
		if (getentropy(p, chunk) != 0)
		{
			sodium_misuse();
		}
		p += chunk;
		left -= chunk;
	}
}

static uint32_t randomValue()
{
	uint32_t value;
	randomBuf(&value, sizeof(value));
	return value;
}

/// libsodium's own web source sets up its JavaScript only in the thread that first uses it, and fails in any other
/// (ex. a mark worker's Argon2id run, which fills its output with random bytes first)
static void setSodiumRandomImplementation()
{
	static const randombytes_implementation implementation = {
		randomImplementationName,
		randomValue,
		nullptr, // stir
		nullptr, // uniform
		randomBuf,
		nullptr  // close
	};
	randombytes_set_implementation(&implementation);
}

std::string WZ_GetEmscriptenWindowLocationURL()
{
	return windowLocationURL;
}

void initWZEmscriptenHelpers()
{
	setSodiumRandomImplementation();

	// Get window location URL
	char *str = (char*)MAIN_THREAD_EM_ASM_PTR({
	  let jsString = window.location.href;
	  let lengthBytes = lengthBytesUTF8(jsString) + 1;
	  let stringOnWasmHeap = _malloc(lengthBytes);
	  stringToUTF8(jsString, stringOnWasmHeap, lengthBytes);
	  return stringOnWasmHeap;
	});
	windowLocationURL = (str) ? str : "";
	free(str); // Each call to _malloc() must be paired with free(), or heap memory will leak!
}

void initWZEmscriptenHelpers_PostInit()
{
	// Generate bottom renderer + system info text
	emBottomRendererSystemInfoText.clear();
	if (gfx_api::context::isInitialized())
	{
		emBottomRendererSystemInfoText = WzString::fromUtf8(gfx_api::context::get().getFormattedRendererInfoString());
	}
	else
	{
		ASSERT(gfx_api::context::isInitialized(), "Function called before gfx context initialized");
		emBottomRendererSystemInfoText = "WebGL";
	}
	emBottomRendererSystemInfoText.append(" | Available Memory: ");
	emBottomRendererSystemInfoText.append(WzString::number(WZ_EmscriptenGetMaximumMemoryMiB()));
	emBottomRendererSystemInfoText.append(" MiB");
}

unsigned int WZ_EmscriptenGetMaximumMemoryMiB()
{
	int result = MAIN_THREAD_EM_ASM_INT({
		if (typeof wz_js_get_maximum_memory_mib !== "function") {
			return 0;
		}
		return wz_js_get_maximum_memory_mib();
	});
	return static_cast<unsigned int>(std::max<int>(result, 0));
}

const WzString& WZ_EmscriptenGetBottomRendererSysInfoString()
{
	return emBottomRendererSystemInfoText;
}

void WZ_EmscriptenSyncPersistFSChanges(bool isUserInitiatedSave)
{
	emscripten_runtime_keepalive_push(); // Must be used so that onExit handlers aren't called
	emscripten_pause_main_loop();

	// Note: Module.resumeMainLoop() is equivalent to emscripten_resume_main_loop()
	MAIN_THREAD_EM_ASM({
		if (typeof wz_js_display_saving_indicator === "function") {
			wz_js_display_saving_indicator(true);
		}
		let handleFinished = function() {
			if (typeof wz_js_display_saving_indicator === "function") {
				wz_js_display_saving_indicator(false);
			}
			if (!ABORT) { // the runtime may have exited while the sync was in flight (the main loop is gone by then)
				Module.resumeMainLoop();
			}
			runtimeKeepalivePop();
		};
		try {
			wz_js_save_config_dir_to_persistent_storage($0, () => {
				handleFinished();
			});
		}
		catch (error) {
			console.error(error);
			// Always resume the main loop on error
			handleFinished();
		}
	}, isUserInitiatedSave);
}

#endif
