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

#ifndef __INCLUDED_LIB_SOUND_AUDIO_H__
#define __INCLUDED_LIB_SOUND_AUDIO_H__

#include "lib/framework/wzconfig.h"
#include "track.h"
#include "sounddefs.h"

bool loadAudioEffectFileData(WzConfig &ini);

bool audio_Init(AUDIO_CALLBACK pStopTrackCallback, HRTFMode hrtf, bool really_init);
void audio_Update();
bool audio_Shutdown();
bool audio_Disabled();
bool audio_Paused();

bool audio_LoadTrackFromFile(char szFileName[]);
unsigned int audio_SetTrackVals(const char *fileName, bool loop, unsigned int volume, unsigned int audibleRadius);
void audio_PlayBuildFailedOnce();
bool audio_PlayStaticTrack(SDWORD iX, SDWORD iY, int iTrack);
bool audio_PlayObjStaticTrack(SIMPLE_OBJECT *psObj, int iTrack);
bool audio_PlayObjStaticTrackCallback(SIMPLE_OBJECT *psObj, int iTrack, AUDIO_CALLBACK pUserCallback);
bool audio_PlayObjDynamicTrack(SIMPLE_OBJECT *psObj, int iTrack, AUDIO_CALLBACK pUserCallback);
void audio_StopObjTrack(SIMPLE_OBJECT *psObj, int iTrack);
/// Plays a track at once, in 2D. `volume` scales the track's own (1: as it is), and `pitch` changes its speed and pitch
/// together (1: as recorded, 2: an octave up)
void audio_PlayTrack(int iTrack, const bool playIfPaused = true, float volume = 1.f, float pitch = 1.f);
void audio_PlayCallbackTrack(int iTrack, AUDIO_CALLBACK pUserCallback);
AUDIO_STREAM *audio_PlayStream(const char *fileName, float volume, const std::function<void (const AUDIO_STREAM *, const void *)>& onFinished, const void *user_data);
void audio_QueueTrack(SDWORD iTrack);
void audio_QueueTrackMinDelay(SDWORD iTrack, UDWORD iMinDelay);
void audio_QueueTrackMinDelayPos(SDWORD iTrack, UDWORD iMinDelay, SDWORD iX, SDWORD iY, SDWORD iZ);
void audio_QueueTrackGroup(SDWORD iTrack, SDWORD iGroup);
void audio_QueueTrackPos(SDWORD iTrack, SDWORD iX, SDWORD iY, SDWORD iZ);
void audio_QueueTrackGroupPos(SDWORD iTrack, SDWORD iGroup, SDWORD iX, SDWORD iY, SDWORD iZ);
bool audio_GetPreviousQueueTrackPos(SDWORD *iX, SDWORD *iY, SDWORD *iZ);
bool audio_GetPreviousQueueTrackRadarBlipPos(SDWORD *iX, SDWORD *iY);
void audio_setPause(const bool state);
void audio_StopAll();

SDWORD audio_GetTrackID(const char *fileName);
void audio_RemoveObj(SIMPLE_OBJECT const *psObj);
unsigned int audio_GetSampleQueueCount();
unsigned int audio_GetSampleListCount();
unsigned int sound_GetActiveSamplesCount();

#endif // __INCLUDED_LIB_SOUND_AUDIO_H__
