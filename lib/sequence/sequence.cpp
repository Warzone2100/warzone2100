// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2008-2026  Warzone 2100 Project (https://github.com/Warzone2100)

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

/** @file sequence.cpp
 *
 * The FMV playback engine: drives a WZVideoDecoder (container/codec specific,
 * see video_decoder.h), schedules decoded frames against the playback clock,
 * converts YUV to RGBA (with optional scanline emulation), and streams decoded
 * PCM to OpenAL.
 *
 * Clock design: the presentation clock is a monotonic clock with stall clamping
 * - gaps between engine ticks beyond a threshold (ex. a modal window
 * resize blocking the main loop) pause the clock, so the presentation resumes
 * where it left off instead of skipping ahead
 * - audio follows this clock: if the audio playhead falls too far behind (a
 * stuttering audio device) the sink skips ahead in the audio to re-align, if
 * it gets ahead (audio kept playing through a main-loop stall) the sink holds
 * off queueing until the clock catches up
 * - the picture runs behind this clock by the audio output latency when OpenAL
 * reports it
 */

#include "lib/framework/frame.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "sequence.h"
#include "video_decoder.h"
#include "video_edits.h"
#include "video_timeline.h"
#include "lib/framework/math_ext.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/framework/i18n.h"
#include "lib/sound/audio.h"
#include "lib/sound/openal_error.h"
#include "lib/sound/mixer.h"
#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>
#include "lib/ivis_opengl/pieclip.h"

#include <AL/al.h>

// AL_SOFT_source_latency
#ifndef AL_APIENTRY
#define AL_APIENTRY
#endif
static constexpr ALenum SEC_OFFSET_LATENCY_SOFT = 0x1201;
typedef void (AL_APIENTRY *GetSourcedvSOFTProc)(ALuint source, ALenum param, ALdouble *values);

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <chrono>
#include <limits>
#include <vector>

// Screen dimensions
#define NUM_VERTICES 4
static std::unique_ptr<GFX> videoGfx = nullptr;
static gfx_api::gfxFloat vertices[NUM_VERTICES][2];
static gfx_api::gfxFloat Scrnvidpos[3];

static iV_Image VideoFrameBitmap;			// RGBA frame buffer
static SCANLINE_MODE scanMode = SCANLINES_OFF;
static SCANLINE_MODE use_scanlines = SCANLINES_OFF;
static bool scanlinesDisabled = false;

static constexpr float NATIVE_DISPLAY_GAMMA = 2.2f;		// unchanged decoded video values
static constexpr float DEFAULT_DISPLAY_GAMMA = 2.4f;	// emulate the BT.1886 look of classic studio video displays

static constexpr std::array<uint8_t, 256> makeGammaTable(float gamma)
{
	std::array<uint8_t, 256> table;
	const double exponent = static_cast<double>(gamma) / NATIVE_DISPLAY_GAMMA;
	for (size_t i = 0; i < table.size(); ++i)
	{
		table[i] = static_cast<uint8_t>(std::lround(255.0 * std::pow(static_cast<double>(i) / 255.0, exponent)));
	}
	return table;
}

static float displayGamma = DEFAULT_DISPLAY_GAMMA;
static std::array<uint8_t, 256> gammaTable = makeGammaTable(DEFAULT_DISPLAY_GAMMA);

// dimensions of the video texture (allocated to fit the current video)
static unsigned videoTextureWidth = 0;
static unsigned videoTextureHeight = 0;

/** Streams decoded PCM to a dedicated OpenAL source, kept in sync with the playback clock.
 *
 * Keeps a rotation of NUM_BUFFERS small buffers (~125ms each) queued.
 * playbackTime() reports the presentation time of the audio playhead (what the
 * listener is hearing right now); update() compares it against the playback
 * clock and resyncs when they diverge:
 *  - playhead more than SKIP_THRESHOLD behind the clock (stuttering audio
 *    device): flush the queue and skip ahead in the decoded stream
 *  - playhead ahead of the clock (audio kept playing while the clock was
 *    stall-clamped): hold off queueing until the clock catches up
 */
class VideoAudioSink
{
	static const size_t NUM_BUFFERS = 8;
	static const size_t BUFFERS_PER_SECOND = 8;
	static constexpr double SKIP_THRESHOLD = 0.25;	// max seconds audio may lag before skipping ahead
public:
	static std::unique_ptr<VideoAudioSink> create(unsigned channels, unsigned sampleRate)
	{
		if (channels != 1 && channels != 2)
		{
			debug(LOG_WARNING, "FMV audio with %u channels is not supported; playing without sound", channels);
			return nullptr;
		}
		auto sink = std::unique_ptr<VideoAudioSink>(new VideoAudioSink(channels, sampleRate));

		alGetError();
		alGenSources(1, &sink->m_source);
		if (sound_GetError() != AL_NO_ERROR)
		{
			debug(LOG_WARNING, "Failed to allocate an OpenAL source for FMV audio; playing without sound");
			return nullptr;
		}
		alGenBuffers(static_cast<ALsizei>(sink->m_buffers.size()), sink->m_buffers.data());
		if (sound_GetError() != AL_NO_ERROR)
		{
			alDeleteSources(1, &sink->m_source);
			sink->m_source = 0;
			debug(LOG_WARNING, "Failed to allocate OpenAL buffers for FMV audio; playing without sound");
			return nullptr;
		}
		sink->m_freeBuffers.assign(sink->m_buffers.begin(), sink->m_buffers.end());

		// set the volume of the FMV based on the user's preferences
		alSourcef(sink->m_source, AL_GAIN, sound_GetUIVolume());

		// center on the listener
		alSourcei(sink->m_source, AL_SOURCE_RELATIVE, AL_TRUE);
		alSource3f(sink->m_source, AL_POSITION, 0.f, 0.f, 0.f);
		alSource3f(sink->m_source, AL_VELOCITY, 0.f, 0.f, 0.f);

		sound_GetError();

		if (alIsExtensionPresent("AL_SOFT_source_latency"))
		{
			sink->m_getSourcedv = reinterpret_cast<GetSourcedvSOFTProc>(alGetProcAddress("alGetSourcedvSOFT"));
		}

		return sink;
	}

	~VideoAudioSink()
	{
		if (m_source != 0)
		{
			alSourceStop(m_source);
			alSourcei(m_source, AL_BUFFER, 0);	// detach all buffers
			alDeleteSources(1, &m_source);
			alDeleteBuffers(static_cast<ALsizei>(m_buffers.size()), m_buffers.data());
			sound_GetError();
		}
	}

	/** Reclaim played buffers, resync to the playback clock, refill from the
	 * decoder, and (re)start playback */
	void update(WZVideoDecoder& decoder, double clockNow)
	{
		// reclaim processed buffers: the remaining queue's start pts advances past them
		ALint processed = 0;
		alGetSourcei(m_source, AL_BUFFERS_PROCESSED, &processed);
		while (processed-- > 0)
		{
			ALuint buf = 0;
			alSourceUnqueueBuffers(m_source, 1, &buf);
			ASSERT(!m_queued.empty() && m_queued.front().id == buf, "OpenAL unqueue order mismatch");
			if (!m_queued.empty())
			{
				m_queueStartPts = m_queued.front().endPts;
				m_queued.pop_front();
			}
			m_freeBuffers.push_back(buf);
		}

		// resync to the playback clock
		bool holdRefill = false;
		if (m_started && m_playheadValid && !m_inputExhausted)
		{
			const double lag = clockNow - playbackTime();
			if (lag > SKIP_THRESHOLD)
			{
				skipTo(decoder, clockNow);
			}
			else if (lag < 0.0)
			{
				// audio playhead is ahead of the (stall-clamped) clock:
				// stop feeding until the clock catches up
				holdRefill = true;
			}
		}

		// refill & queue
		while (!holdRefill && !m_freeBuffers.empty() && !m_inputExhausted)
		{
			while (m_stagingFill < m_samplesPerBuffer && !m_inputExhausted)
			{
				double pts = 0.0;
				size_t samples = decoder.decodeAudio(m_staging.data() + m_stagingFill * m_channels,
				                                     m_samplesPerBuffer - m_stagingFill, pts);
				if (samples == 0)
				{
					m_inputExhausted = true;
					break;
				}
				if (m_stagingFill == 0)
				{
					m_stagingStartPts = pts;
				}
				m_stagingFill += samples;
			}

			if (m_stagingFill == 0)
			{
				break;
			}

			ALuint buf = m_freeBuffers.back();
			m_freeBuffers.pop_back();
			alBufferData(buf, (m_channels == 1) ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16,
			             m_staging.data(), static_cast<ALsizei>(m_stagingFill * m_channels * sizeof(int16_t)),
			             static_cast<ALsizei>(m_rate));
			alSourceQueueBuffers(m_source, 1, &buf);
			m_queued.push_back({buf, m_stagingStartPts, m_stagingStartPts + static_cast<double>(m_stagingFill) / m_rate});
			if (!m_playheadValid)
			{
				// first data: the queue now starts at the pts of what we just staged
				m_queueStartPts = m_stagingStartPts;
				m_playheadValid = true;
			}
			m_stagingFill = 0;
		}

		// start playback / recover from underrun
		// (safe at end-of-stream: fully-played buffers were unqueued above, so queued == 0 there)
		ALint queued = 0;
		alGetSourcei(m_source, AL_BUFFERS_QUEUED, &queued);
		ALint state = AL_STOPPED;
		alGetSourcei(m_source, AL_SOURCE_STATE, &state);
		if (queued > 0 && state != AL_PLAYING)
		{
			debug(LOG_VIDEO, "starting/resuming FMV audio source");
			alSourcePlay(m_source);
			m_started = true;
		}
		sound_GetError();
	}

	bool started() const { return m_started; }

	/** Seconds between the source's playback position and what the device outputs (negative if unknown) */
	double outputLatency()
	{
		if (!m_getSourcedv)
		{
			return -1.0;
		}
		ALdouble values[2] = {0.0, -1.0};	// offset, latency
		m_getSourcedv(m_source, SEC_OFFSET_LATENCY_SOFT, values);
		return (sound_GetError() == AL_NO_ERROR) ? values[1] : -1.0;
	}

	/** All input decoded, queued and played out? */
	bool finished()
	{
		if (!m_inputExhausted || m_stagingFill > 0)
		{
			return false;
		}
		ALint queued = 0;
		alGetSourcei(m_source, AL_BUFFERS_QUEUED, &queued);
		ALint state = AL_STOPPED;
		alGetSourcei(m_source, AL_SOURCE_STATE, &state);
		return queued == 0 && state != AL_PLAYING;
	}

	/** Presentation time (seconds) of the audio playhead.
	 *
	 * The remaining OpenAL queue is always contiguous stream data (a skip
	 * flushes the queue first), so playhead pts = queue start pts + offset. */
	double playbackTime()
	{
		if (!m_playheadValid)
		{
			return 0.0;
		}
		ALint sampleOffset = 0;
		alGetSourcei(m_source, AL_SAMPLE_OFFSET, &sampleOffset);	// position within the currently-queued buffers
		return m_queueStartPts + static_cast<double>(std::max(sampleOffset, 0)) / m_rate;
	}

private:
	/** Skip ahead in the audio so the playhead re-aligns with the clock
	 * - Drop the late leading portion of the queue and re-queue the rest
	 * - If even the newest queued data is late, skip within the decoded stream too
	 * The buffer/chunk straddling the target is kept, so we resume at most one
	 * buffer (~125ms, < SKIP_THRESHOLD) early, never late. */
	void skipTo(WZVideoDecoder& decoder, double targetPts)
	{
		const double skippedFrom = playbackTime();

		// stop and unqueue everything (only possible wholesale)
		// late buffers are dropped, still-due ones re-queued below
		alSourceStop(m_source);
		ALint processed = 0;
		alGetSourcei(m_source, AL_BUFFERS_PROCESSED, &processed);	// after stop, all queued buffers are processed
		ASSERT(static_cast<size_t>(std::max(processed, 0)) == m_queued.size(), "OpenAL queue count mismatch");
		while (processed-- > 0)
		{
			ALuint buf = 0;
			alSourceUnqueueBuffers(m_source, 1, &buf);
		}

		while (!m_queued.empty() && m_queued.front().endPts <= targetPts)
		{
			m_freeBuffers.push_back(m_queued.front().id);
			m_queued.pop_front();
		}

		if (!m_queued.empty())
		{
			// part of the queue is still due: re-queue it (buffer data is untouched)
			for (const QueuedBuffer& qb : m_queued)
			{
				ALuint buf = qb.id;
				alSourceQueueBuffers(m_source, 1, &buf);
			}
			m_queueStartPts = m_queued.front().startPts;
		}
		else
		{
			// the whole queue was late: skip within the decoded stream as well
			m_stagingFill = 0;
			double pts = 0.0;
			size_t samples = 0;
			while ((samples = decoder.decodeAudio(m_staging.data(), m_samplesPerBuffer, pts)) > 0)
			{
				if (pts + static_cast<double>(samples) / m_rate >= targetPts)
				{
					break;
				}
			}
			if (samples == 0)
			{
				m_inputExhausted = true;
				m_queueStartPts = std::max(m_queueStartPts, targetPts);
				sound_GetError();
				return;
			}
			// keep the boundary chunk: it becomes the start of the new queue
			m_stagingStartPts = pts;
			m_stagingFill = samples;
			m_queueStartPts = pts;
		}

		debug(LOG_VIDEO, "audio resync: skipped %.3fs -> %.3fs (clock %.3fs)", skippedFrom, m_queueStartPts, targetPts);
		sound_GetError();
	}

	VideoAudioSink(unsigned channels, unsigned sampleRate)
	: m_channels(channels)
	, m_rate(sampleRate)
	, m_samplesPerBuffer(std::max<size_t>(sampleRate / BUFFERS_PER_SECOND, 1))
	{
		m_staging.resize(m_samplesPerBuffer * m_channels);
	}

private:
	struct QueuedBuffer
	{
		ALuint id;
		double startPts;
		double endPts;
	};

private:
	ALuint m_source = 0;
	GetSourcedvSOFTProc m_getSourcedv = nullptr;
	std::array<ALuint, NUM_BUFFERS> m_buffers;
	std::vector<ALuint> m_freeBuffers;
	std::deque<QueuedBuffer> m_queued;	// in-flight buffers, oldest first (always contiguous stream data)
	unsigned m_channels;
	unsigned m_rate;
	size_t m_samplesPerBuffer;		// per channel
	std::vector<int16_t> m_staging;
	size_t m_stagingFill = 0;		// samples (per channel) currently staged
	double m_stagingStartPts = 0.0;	// pts of the first staged sample
	double m_queueStartPts = 0.0;	// pts of the first sample of the remaining OpenAL queue
	bool m_playheadValid = false;
	bool m_started = false;
	bool m_inputExhausted = false;
};

/** The playback clock (seconds since the start of the video).
 *
 * A monotonic clock that clamps away main-loop stalls: a blocked event loop
 * (modal window resize, load hitch, ...) pauses the presentation rather than
 * skipping it. Audio is resynced to this clock by the sink (see
 * VideoAudioSink::update), so video pacing never depends on audio-device
 * behavior.
 */
class PlaybackClock
{
	static constexpr double STALL_THRESHOLD = 0.2;	// seconds between ticks considered a stall
public:
	/** Advance the clock; call once per seq_Update() tick before reading now() */
	void tick()
	{
		const auto realNow = std::chrono::steady_clock::now();
		if (!m_epochValid)
		{
			m_epoch = realNow;
			m_lastTick = realNow;
			m_epochValid = true;
		}

		const double tickDelta = std::chrono::duration<double>(realNow - m_lastTick).count();
		if (tickDelta > STALL_THRESHOLD)
		{
			// the main loop stalled (window resize, load hitch, ...): pause the clock across it
			m_stallAdjustment += tickDelta - STALL_THRESHOLD;
		}
		m_lastTick = realNow;

		m_current = std::chrono::duration<double>(realNow - m_epoch).count() - m_stallAdjustment;
	}

	double now() const { return m_current; }

private:
	std::chrono::steady_clock::time_point m_epoch;
	std::chrono::steady_clock::time_point m_lastTick;
	bool m_epochValid = false;
	double m_stallAdjustment = 0.0;
	double m_current = 0.0;
};

/** All state for one video playback session */
struct VideoPlayback
{
	std::shared_ptr<VideoProvider> provider;
	std::unique_ptr<WZVideoDecoder> decoder;
	std::unique_ptr<VideoAudioSink> audioSink;
	std::unique_ptr<TimelineVideoSource> video;
	std::shared_ptr<const WZVideoEditList> edits;
	PlaybackClock clock;

	// the next item to display (a frame's planes are borrowed from the decoder)
	TimelineVideoSource::Item pendingItem;
	bool havePendingItem = false;
	bool videoExhausted = false;
	double timelineEnd = 0.0;			// output time the edit-list timeline ends (0 = no timeline)
	std::vector<uint8_t> fadeBase;		// the frame bitmap a hold_fade starts from
	bool frameSizeMismatchLogged = false;

	double frameDuration = 1.0 / 25.0;
	double subtitleTime = 0.0;			// the furthest video time shown (paused by holds and repeats)
	double lastDisplayClockTime = 0.0;	// clock time when we last put a frame on screen

	// the picture is held back by the audio output latency, so picture and sound arrive together
	double pictureDelay = 0.0;			// seconds (smoothed audio output latency)
	bool havePictureDelay = false;
	double videoTime = -std::numeric_limits<double>::infinity();	// the clock minus pictureDelay (never decreasing)

	// frame & dropped frame counters
	int frames = 0;
	int dropped = 0;
};

static constexpr double MAX_PICTURE_DELAY = 0.5;		// seconds
static constexpr double PICTURE_DELAY_SMOOTHING = 0.02;	// per tick (reported latency may jitter by ~10 ms)

/** Follow the audio output latency and advance the picture's presentation time */
static void updateVideoTime(VideoPlayback& pb, double now)
{
	if (pb.audioSink && pb.audioSink->started())
	{
		const double latency = pb.audioSink->outputLatency();
		if (latency >= 0.0)
		{
			const double target = std::min(latency, MAX_PICTURE_DELAY);
			pb.pictureDelay = pb.havePictureDelay ? pb.pictureDelay + (target - pb.pictureDelay) * PICTURE_DELAY_SMOOTHING : target;
			pb.havePictureDelay = true;
		}
	}
	pb.videoTime = std::max(pb.videoTime, now - pb.pictureDelay);
}

static std::unique_ptr<VideoPlayback> playback;

// preferred FMV audio language override (empty = automatic = follow the game language)
static WzString preferredAudioLanguage;

void seq_SetPreferredAudioLanguage(const char *languageCode)
{
	preferredAudioLanguage = (languageCode != nullptr) ? languageCode : "";
}

WzString seq_GetPreferredAudioLanguage()
{
	return !preferredAudioLanguage.isEmpty() ? preferredAudioLanguage : WzString(getLanguage());
}

/** Allocates memory to hold the decoded video frame */
static void Allocate_videoFrame(unsigned videoWidth, unsigned videoHeight)
{
	scanMode = seq_getScanlinesDisabled() ? SCANLINES_OFF : seq_getScanlineMode();
	const unsigned height_factor = (scanMode ? 2 : 1);
	size_t expected_size = static_cast<size_t>(videoWidth) * videoHeight * 4 * height_factor;

	VideoFrameBitmap.allocate(videoWidth, videoHeight * height_factor, 4, true);
	ASSERT(VideoFrameBitmap.data_size() == expected_size, "Allocated size does not match expected size!");
}

#ifndef __BIG_ENDIAN__
const int Rshift = 0;
const int Gshift = 8;
const int Bshift = 16;
const int Ashift = 24;
// RGBmask is used only after right-shifting, so ignore the leftmost bit of each byte
const int RGBmask = 0x007f7f7f;
const int Amask = 0xff000000;
#else
const int Rshift = 24;
const int Gshift = 16;
const int Bshift = 8;
const int Ashift = 0;
const int RGBmask = 0x7f7f7f00;
const int Amask = 0x000000ff;
#endif
#define Vclip( x )	( (x > 0) ? ((x < 255) ? x : 255) : 0 )

/** Fixed-point (x 256) YUV to RGB conversion coefficients */
struct YUVToRGBCoefficients
{
	int y;			// luma scale
	int yOffset;	// luma black level
	int rv;			// V contribution to red
	int gu;			// U contribution to green (subtracted)
	int gvTimes2;	// twice the V contribution to green (subtracted)
	int bu;			// U contribution to blue
};

static const YUVToRGBCoefficients& yuvToRGBCoefficients(const WZVideoFrameYUV& frame)
{
	static const YUVToRGBCoefficients bt601Studio = {298, 16, 409, 100, 409, 516};
	static const YUVToRGBCoefficients bt709Studio = {298, 16, 459, 55, 273, 541};
	static const YUVToRGBCoefficients bt601Full = {256, 0, 359, 88, 366, 454};
	static const YUVToRGBCoefficients bt709Full = {256, 0, 403, 48, 240, 475};
	if (frame.colorMatrix == WZVideoColorMatrix::BT709)
	{
		return frame.fullRange ? bt709Full : bt709Studio;
	}
	return frame.fullRange ? bt601Full : bt601Studio;
}

/** Convert a decoded YUV420 frame to RGBA (with optional scanline emulation) */
template <WZVideoPlaneFormat FORMAT>
static void video_convert_frame(const WZVideoFrameYUV& frame, unsigned char *pRGBABitmapData)
{
	const int video_width = static_cast<int>(frame.width);
	const int video_height = static_cast<int>(frame.height);
	const int half_width = (video_width + 1) / 2;
	const YUVToRGBCoefficients& k = yuvToRGBCoefficients(frame);

	auto setRGBAFramePixel = [pRGBABitmapData](int pixelOffset, uint32_t rgbaValue) {
		memcpy(&pRGBABitmapData[(pixelOffset * 4)], &rgbaValue, sizeof(uint32_t));
	};

	int rgb_offset = 0;
	for (int y = 0; y < video_height; y++)
	{
		int y_offset = y * frame.yStride;
		int uv_offset = (y >> 1) * frame.uvStride;

		for (int x = 0; x < half_width; x++)
		{
			int Y = frame.y[y_offset++] - k.yOffset;
			int U, V;
			if constexpr (FORMAT == WZVideoPlaneFormat::NV12)
			{
				U = frame.u[uv_offset] - 128;
				V = frame.u[uv_offset + 1] - 128;
				uv_offset += 2;
			}
			else
			{
				U = frame.u[uv_offset] - 128;
				V = frame.v[uv_offset] - 128;
				uv_offset += 1;
			}

			int A = k.y * Y;
			const int C = k.rv * V;
			const int G_UV = k.gu * U + ((k.gvTimes2 * V) >> 1);
			const int B_U = k.bu * U;

			int R = gammaTable[Vclip((A + C + 128) >> 8)];
			int G = gammaTable[Vclip((A - G_UV + 128) >> 8)];
			int B = gammaTable[Vclip((A + B_U + 128) >> 8)];

			uint32_t rgba = (R << Rshift) | (G << Gshift) | (B << Bshift) | (0xFF << Ashift);

			setRGBAFramePixel(rgb_offset, rgba);
			if (scanMode == SCANLINES_50)
			{
				// halve the rgb values for a dimmed scanline
				setRGBAFramePixel(rgb_offset + video_width, (rgba >> 1 & RGBmask) | Amask);
			}
			else if (scanMode == SCANLINES_BLACK)
			{
				setRGBAFramePixel(rgb_offset + video_width, Amask);
			}
			rgb_offset++;

			if (x * 2 + 1 >= video_width)
			{
				break;  // odd width
			}

			// second pixel, U and V (and thus chroma terms) are the same as before.
			Y = frame.y[y_offset++] - k.yOffset;
			A = k.y * Y;

			R = gammaTable[Vclip((A + C + 128) >> 8)];
			G = gammaTable[Vclip((A - G_UV + 128) >> 8)];
			B = gammaTable[Vclip((A + B_U + 128) >> 8)];

			rgba = (R << Rshift) | (G << Gshift) | (B << Bshift) | (0xFF << Ashift);
			setRGBAFramePixel(rgb_offset, rgba);
			if (scanMode == SCANLINES_50)
			{
				// halve the rgb values for a dimmed scanline
				setRGBAFramePixel(rgb_offset + video_width, (rgba >> 1 & RGBmask) | Amask);
			}
			else if (scanMode == SCANLINES_BLACK)
			{
				setRGBAFramePixel(rgb_offset + video_width, Amask);
			}
			rgb_offset++;
		}
		if (scanMode)
		{
			rgb_offset += video_width;
		}
	}
}

static void video_upload_frame(const WZVideoFrameYUV& frame)
{
	unsigned char *pRGBABitmapData = VideoFrameBitmap.bmp_w();
	if (frame.format == WZVideoPlaneFormat::NV12)
	{
		video_convert_frame<WZVideoPlaneFormat::NV12>(frame, pRGBABitmapData);
	}
	else
	{
		video_convert_frame<WZVideoPlaneFormat::I420>(frame, pRGBABitmapData);
	}

	videoGfx->updateTexture(VideoFrameBitmap);
}

/** Upload a copy of fadeBase (an earlier frame bitmap) with its color scaled by level (0 = black, 1 = unchanged) */
static void video_upload_faded(const std::vector<uint8_t>& fadeBase, float level)
{
	unsigned char *dest = VideoFrameBitmap.bmp_w();
	const size_t size = std::min(fadeBase.size(), VideoFrameBitmap.data_size());
	const unsigned scale = static_cast<unsigned>(clip(level, 0.f, 1.f) * 256.f + 0.5f);
	for (size_t i = 0; i + 3 < size; i += 4)
	{
		// RGBA byte order
		dest[i] = static_cast<unsigned char>((fadeBase[i] * scale) >> 8);
		dest[i + 1] = static_cast<unsigned char>((fadeBase[i + 1] * scale) >> 8);
		dest[i + 2] = static_cast<unsigned char>((fadeBase[i + 2] * scale) >> 8);
		dest[i + 3] = fadeBase[i + 3];
	}
	videoGfx->updateTexture(VideoFrameBitmap);
}

/** Draw the current video texture to the screen */
static void video_draw()
{
	if (!videoGfx)
	{
		return;
	}

	const auto& modelViewProjectionMatrix = glm::ortho(0.f, static_cast<float>(pie_GetVideoBufferWidth()), static_cast<float>(pie_GetVideoBufferHeight()), 0.f) *
	glm::translate(glm::vec3(Scrnvidpos[0], Scrnvidpos[1], Scrnvidpos[2]));

	gfx_api::VideoPSO::get().bind();
	gfx_api::VideoPSO::get().bind_constants({ modelViewProjectionMatrix, glm::vec2(0), glm::vec2(0), glm::vec4(1), 0 });
	videoGfx->draw<gfx_api::VideoPSO>(modelViewProjectionMatrix);
}

void update_buffers()
{
	if (videoGfx == nullptr || !playback || videoTextureWidth == 0 || videoTextureHeight == 0)
	{
		return;
	}

	const auto& vmeta = playback->decoder->videoMetadata();

	// when using scanlines we need to double the height
	const uint32_t height_factor = ((!seq_getScanlinesDisabled() && seq_getScanlineMode()) ? 2 : 1);
	const gfx_api::gfxFloat vtwidth = (float)vmeta.width / (float)videoTextureWidth;
	const gfx_api::gfxFloat vtheight = (float)vmeta.height * height_factor / (float)videoTextureHeight;
	gfx_api::gfxFloat texcoords[NUM_VERTICES * 2] = {0.0f, 0.0f, vtwidth, 0.0f, 0.0f, vtheight, vtwidth, vtheight};
	videoGfx->buffers(NUM_VERTICES, vertices, texcoords);
}

bool seq_Play(std::shared_ptr<VideoProvider> video, std::shared_ptr<const WZVideoEditList> edits, const WzString& videoLanguage)
{
	debug(LOG_VIDEO, "starting playback of: %s", (video) ? video->filename().toUtf8().c_str() : "");

	if (playback)
	{
		debug(LOG_VIDEO, "previous movie is not yet finished");
		seq_Shutdown();
	}

	seq_setScanlinesDisabled(false);

	if (!video)
	{
		return false;
	}

	auto session = std::make_unique<VideoPlayback>();
	session->provider = video;
	session->decoder = videoDecoderOpen(video);
	if (!session->decoder)
	{
		return false;
	}
	session->videoExhausted = !session->decoder->hasVideo();	// audio-only: end when audio ends

	/* open audio */
	// pick the audio track by language: the explicit preference if set, else the game language
	const WzString preferredLang = seq_GetPreferredAudioLanguage();
	const size_t chosenTrack = videoDecoderChooseAudioTrack(session->decoder->audioTracks(), preferredLang);
	const WzString audioLanguage = session->decoder->hasAudio() ? session->decoder->audioTracks()[chosenTrack].languageCode : preferredLang;
	if (session->decoder->hasAudio() && !audio_Disabled())
	{
		if (chosenTrack != session->decoder->selectedAudioTrack() && !session->decoder->selectAudioTrack(chosenTrack))
		{
			debug(LOG_WARNING, "Failed to select audio track %zu; using track %zu", chosenTrack, session->decoder->selectedAudioTrack());
		}
		const WZAudioTrackMetadata& track = session->decoder->audioTracks()[session->decoder->selectedAudioTrack()];
		if (session->decoder->audioTracks().size() > 1)
		{
			debug(LOG_VIDEO, "selected audio track %zu of %zu (lang=%s, preferred=%s)",
			      session->decoder->selectedAudioTrack(), session->decoder->audioTracks().size(),
			      track.languageCode.toUtf8().c_str(), preferredLang.toUtf8().c_str());
		}
		session->audioSink = VideoAudioSink::create(track.channels, track.sampleRate);
		// a null sink (OpenAL sources exhausted) means we play silently, on the fallback clock
	}

	/* open video */
	videoGfx = std::make_unique<GFX>(GFX_TEXTURE, 2);
	videoTextureWidth = 0;
	videoTextureHeight = 0;
	if (session->decoder->hasVideo())
	{
		const WZVideoTrackMetadata& vmeta = session->decoder->videoMetadata();
		const int32_t maxTextureSize = gfx_api::context::get().get_context_value(gfx_api::context::context_value::MAX_TEXTURE_SIZE);
		if (vmeta.width == 0 || vmeta.height == 0
		    || vmeta.width > static_cast<unsigned>(maxTextureSize) || vmeta.height > static_cast<unsigned>(maxTextureSize))
		{
			debug(LOG_ERROR, "Video size (%u x %u) is not supported (max texture size: %d)",
			      vmeta.width, vmeta.height, maxTextureSize);
			videoGfx = nullptr;
			return false;
		}

		// scanlines are a retro effect for the original low-res assets
		// disable them when doubling would exceed limits, or when shown too small
		if (vmeta.height * 2 > static_cast<unsigned>(maxTextureSize)
		    || vertices[3][1] < vmeta.height * 2)
		{
			seq_setScanlinesDisabled(true);
		}

		Allocate_videoFrame(vmeta.width, vmeta.height);

		// the texture is allocated to exactly fit the (possibly height-doubled) frame bitmap
		videoTextureWidth = VideoFrameBitmap.width();
		videoTextureHeight = VideoFrameBitmap.height();
		iV_Image blackFrame;
		blackFrame.allocate(videoTextureWidth, videoTextureHeight, 4, true);
		videoGfx->makeCompatibleTexture(&blackFrame, "mem::blackframe");
		videoGfx->updateTexture(blackFrame);
		blackFrame.clear();

		if (vmeta.fps > 0.0)
		{
			session->frameDuration = 1.0 / vmeta.fps;
		}

		std::vector<WZVideoTimelineOp> timeline;
		if (edits)
		{
			timeline = videoEditListChooseTimeline(*edits, videoLanguage, audioLanguage, vmeta, video->filename(), session->timelineEnd);
			if (!timeline.empty())
			{
				debug(LOG_VIDEO, "playing %s through its \"%s\" edit list (%zu ops, %.3fs)", video->filename().toUtf8().c_str(),
				      audioLanguage.toUtf8().c_str(), timeline.size(), session->timelineEnd);
			}
		}
		session->edits = std::move(edits);
		session->video = std::make_unique<TimelineVideoSource>(*session->decoder, std::move(timeline), session->frameDuration);
	}

	playback = std::move(session);
	update_buffers();
	return true;
}

bool seq_Playing()
{
	return playback != nullptr;
}

/**
 * Display the next frame and play the sound.
 * \return false if the end of the video is reached.
 */
bool seq_Update()
{
	if (!playback)
	{
		debug(LOG_VIDEO, "no movie playing");
		return false;
	}
	VideoPlayback& pb = *playback;

	pb.clock.tick();
	const double now = pb.clock.now();

	/* keep the audio sink topped up and resynced to the clock */
	if (pb.audioSink)
	{
		pb.audioSink->update(*pb.decoder, now);
	}
	updateVideoTime(pb, now);
	const double videoTime = pb.videoTime;

	/* make sure an item is pending */
	if (!pb.havePendingItem && !pb.videoExhausted && pb.video)
	{
		pb.havePendingItem = pb.video->next(pb.pendingItem);
		pb.videoExhausted = !pb.havePendingItem;
	}

	/* running slow? skip frames that are late by more than a frame period,
	   but always show at least one frame per second */
	while (pb.havePendingItem && pb.pendingItem.droppable
	       && (videoTime - pb.pendingItem.time) > pb.frameDuration
	       && (now - pb.lastDisplayClockTime) < 1.0)
	{
		pb.dropped++;
		pb.havePendingItem = pb.video->next(pb.pendingItem);
		pb.videoExhausted = !pb.havePendingItem;
	}

	/* are we done? */
	const bool audioDone = !pb.audioSink || pb.audioSink->finished();
	if (!pb.havePendingItem && pb.videoExhausted && videoTime >= pb.timelineEnd && audioDone)
	{
		video_draw();
		seq_Shutdown();
		debug(LOG_VIDEO, "video finished");
		return false;
	}

	/* at or past time for the pending item? */
	if (pb.havePendingItem && pb.pendingItem.time <= videoTime)
	{
		const TimelineVideoSource::Item& item = pb.pendingItem;
		switch (item.kind)
		{
		case TimelineVideoSource::Item::Kind::Frame:
		{
			const WZVideoTrackMetadata& vmeta = pb.decoder->videoMetadata();
			if (item.frame.width == vmeta.width && item.frame.height == vmeta.height)
			{
				video_upload_frame(item.frame);
			}
			else if (!pb.frameSizeMismatchLogged)
			{
				debug(LOG_WARNING, "Skipping video frames whose size (%u x %u) differs from the video size (%u x %u)",
				      item.frame.width, item.frame.height, vmeta.width, vmeta.height);
				pb.frameSizeMismatchLogged = true;
			}
			pb.subtitleTime = std::max(pb.subtitleTime, item.sourcePts);
			break;
		}
		case TimelineVideoSource::Item::Kind::Black:
			pb.fadeBase.assign(VideoFrameBitmap.data_size(), 0);
			video_upload_faded(pb.fadeBase, 0.f);
			break;
		case TimelineVideoSource::Item::Kind::Fade:
			if (item.fadeStep == 0)
			{
				pb.fadeBase.assign(VideoFrameBitmap.bmp_w(), VideoFrameBitmap.bmp_w() + VideoFrameBitmap.data_size());
			}
			video_upload_faded(pb.fadeBase, item.fadeLevel);
			break;
		}
		pb.frames++;
		pb.lastDisplayClockTime = now;
		pb.havePendingItem = false;	// consumed (the next tick pulls the next item)
	}
	video_draw();

	return true;
}

void seq_Shutdown()
{
	debug(LOG_VIDEO, "seq_Shutdown");

	if (!playback)
	{
		debug(LOG_VIDEO, "movie is not playing");
		return;
	}

	const int frames = playback->frames;
	const int dropped = playback->dropped;

	videoGfx = nullptr;
	VideoFrameBitmap.clear();
	videoTextureWidth = 0;
	videoTextureHeight = 0;
	playback.reset();	// tears down the audio sink (OpenAL source/buffers), decoder, and provider

	seq_setScanlinesDisabled(false);

	debug(LOG_VIDEO, " **** frames = %d dropped = %d ****", frames, dropped);
}

int seq_GetFrameNumber()
{
	return playback ? playback->frames : 0;
}

double seq_GetFrameTime()
{
	// the video time subtitles follow
	return playback ? playback->subtitleTime : 0.0;
}

// this controls the size of the video to display on screen
void seq_SetDisplaySize(int sizeX, int sizeY, int posX, int posY)
{
	vertices[0][0] = 0.0f;
	vertices[0][1] = 0.0f;
	vertices[1][0] = sizeX;
	vertices[1][1] = 0.0f;
	vertices[2][0] = 0.0f;
	vertices[2][1] = sizeY;
	vertices[3][0] = sizeX;
	vertices[3][1] = sizeY;

	Scrnvidpos[0] = posX;
	Scrnvidpos[1] = posY;
	Scrnvidpos[2] = 0.0f;

	update_buffers();
}

void seq_setScanlinesDisabled(bool flag)
{
	scanlinesDisabled = flag;
}

bool seq_getScanlinesDisabled()
{
	return scanlinesDisabled;
}

void seq_setScanlineMode(SCANLINE_MODE mode)
{
	use_scanlines = mode;
}

SCANLINE_MODE seq_getScanlineMode(void)
{
	return use_scanlines;
}

void seq_setDisplayGamma(float gamma)
{
	displayGamma = clip(gamma, 1.8f, 3.f);
	gammaTable = makeGammaTable(displayGamma);
}

float seq_getDisplayGamma()
{
	return displayGamma;
}
