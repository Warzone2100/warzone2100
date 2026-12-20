/*
	This file is part of Warzone 2100.
	Copyright (C) 2005-2022  Warzone 2100 Project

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

#pragma once

#include "lib/framework/frame.h"
#include "codecs.h"
#include <opusfile.h>
#include <physfs.h>
#include <memory>

class WZOpusDecoder final: public WZDecoder
{
public:
	static WZOpusDecoder* fromFilename(const char*, bool bufferEntireStream = false);
	static WZOpusDecoder* fromMemoryBuffer(std::unique_ptr<WZAudioDataMemoryBuffer>);
	WZOpusDecoder(const WZOpusDecoder&)                 = delete;
	WZOpusDecoder(WZOpusDecoder&&)                      = delete;
	WZOpusDecoder &operator=(const WZOpusDecoder &)     = delete;
	WZOpusDecoder &operator=(WZOpusDecoder &&)          = delete;

	virtual optional<size_t> decode(uint8_t*, size_t) override;
	virtual int64_t totalTime()              const override { return m_duration; };
	virtual int     channels() 	             const override { return 2; };
	virtual size_t  frequency()              const override { return 48000l; };
	virtual bool    floatSamples()           const override { return m_floatSamples; }
	/// Decode to float samples, which keep peaks beyond full scale instead of soft-clipping them
	void setFloatSamples(bool floatSamples) { m_floatSamples = floatSamples; }
	virtual ~WZOpusDecoder()
	{
		op_free(m_of);
		m_of = nullptr;
		m_data.reset();
	}

private:
	WZOpusDecoder(std::unique_ptr<WZAudioDataResourceInterface> data, OggOpusFile* ovf, const OpusHead *head)
	: m_of(ovf), m_data(std::move(data)) /*, m_head(head)*/
	{}

	static WZOpusDecoder* openOpusInternal(std::unique_ptr<WZAudioDataResourceInterface> data, const OpusFileCallbacks *_cb);

private:
	OggOpusFile* m_of = nullptr;

	std::unique_ptr<WZAudioDataResourceInterface> m_data;

	int64_t m_bufferSize = 0;
	// Because timestamps in Opus are fixed at 48 kHz, there is no need for a separate function to convert this to seconds
	// nb samples = nb seconds
	int64_t   m_duration = 0;
	// nb links. We do not supported chained files (which have > 1 link), because I am lazy
//	const int m_nlinks = 1;
//	const OpusHead *m_head = nullptr;
	const int m_nchannels = 2;
	bool m_floatSamples = false;
};
