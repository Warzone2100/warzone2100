/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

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
/*
 * Screen.h
 *
 * Interface to the OpenGL double buffered display.
 *
 */
#ifndef _screen_h
#define _screen_h

/* Check the header files have been included from frame.h if they
 * are used outside of the framework library.
 */
#if !defined(_frame_h) && !defined(FRAME_LIB_INCLUDE)
#error Framework header files MUST be included from Frame.h ONLY.
#endif

#include "lib/framework/types.h"
#include "lib/framework/vector.h"

#include <functional>
#include <memory>

class iV_Image;

/* ------------------------------------------------------------------------------------------- */


extern unsigned screenWidth;
extern unsigned screenHeight;

/* backDrop */
void screen_SetRandomBackdrop(const char *dirname,
                              const char *basename);
void screen_SetBackDropFromFile(const char *filename);
void screen_StopBackDrop();
bool screen_RestartBackDrop();
bool screen_GetBackDrop();
void screen_FlipIfBackDropTransition();
void screen_Upload(iV_Image&& newBackdropImage);
void screen_Display();

/* screendump */
/// A frame read back from the screen. Owns its pixels, so it can be used on any thread.
class CapturedFrame
{
public:
	virtual ~CapturedFrame() = default;

	/// Converts to RGB (rows are bottom up), or returns null on failure. Can only be called once.
	virtual std::unique_ptr<iV_Image> toImage() = 0;
};

void screenDumpToDisk(const char *path, const char *level);
/// Save a screenshot of the next frame to the given file (in the write directory), replacing it
void screenDumpToFile(const char *filename);
/// Read the next frame back once it's drawn and hand it to the callback on the main thread, maybe a few frames later.
/// The callback gets null if the frame can't be read.
/// A screenshot to disk asked for the same frame waits for the one after.
void screenCaptureNextFrame(const std::function<void (std::unique_ptr<CapturedFrame>)> &callback);

extern bool wz_texture_compression;
extern bool uses_gfx_debug;

void screenDoDumpToDiskIfRequired();

void screen_enableMapPreview(int width, int height, Vector2i *playerpositions);
void screen_disableMapPreview();
/// Whether the backdrop currently shows a map preview (screen_Upload)
bool screen_IsMapPreview();

void screen_updateGeometry();

/// graphics performance measurement points
enum PERF_POINT
{
	PERF_START_FRAME,
	PERF_EFFECTS,
	PERF_TERRAIN,
	PERF_SKYBOX,
	PERF_MODEL_INIT,
	PERF_PARTICLES,
	PERF_WATER,
	PERF_MODELS,
	PERF_MISC,
	PERF_GUI,
	PERF_COUNT
};

bool screenInitialise();
void screenShutDown();

void wzPerfBegin(PERF_POINT pp, const char *descr);
void wzPerfEnd(PERF_POINT pp);
void wzPerfStart();
void wzPerfShutdown();
void wzPerfFrame();
/// Are performance measurements available?
bool wzPerfAvailable();

void wzSceneBegin(const char *descr);
void wzSceneEnd(const char *descr);

#endif
