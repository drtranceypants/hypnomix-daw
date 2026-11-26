/*
 * Copyright (C) 2026 hypnomix
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#ifndef _ardour_hx_meter_tap_h_
#define _ardour_hx_meter_tap_h_

#include <atomic>
#include <cstdint>
#include <memory>

#include "pbd/ringbuffer.h"

#include "ardour/libardour_visibility.h"
#include "ardour/types.h"

namespace ARDOUR {

class BufferSet;
class PeakMeter;

/** Hypnomix: a copy of the audio a route's meter sees, for measuring it off the audio thread
 * (the meter stream, libs/surfaces/mcp_http/hx_meters.cc).
 *
 * The audio thread only copies: PeakMeter::run () calls feed (), which (when any tap is attached)
 * finds this meter's tap in a small lock-free table and writes the first two channels into two
 * lock-free ring buffers (a mono meter writes its one channel to both). A full ring drops the
 * period and counts it; nothing waits and nothing allocates. When no tap is attached feed () is
 * one relaxed atomic load.
 *
 * attach () / detach () run on any other thread; detach () returns once no audio thread can still
 * be writing to the old tap. The caller keeps the PeakMeter alive while its tap is attached (its
 * address is the key).
 */
class LIBARDOUR_API HxMeterTap
{
public:
	HxMeterTap (size_t capacity_frames);
	~HxMeterTap ();

	/* the reader (one thread) */
	size_t   read_space () const;
	size_t   read (float* L, float* R, size_t n);
	uint32_t channels () const { return _channels.load (std::memory_order_relaxed); }
	uint64_t dropped () const { return _dropped.load (std::memory_order_relaxed); }
	uint64_t written () const { return _written.load (std::memory_order_relaxed); }

	/* the table (any thread but the audio threads) */
	static bool   attach (PeakMeter const*, std::shared_ptr<HxMeterTap>);
	static void   detach (PeakMeter const*);
	static void   detach_all ();
	static size_t n_attached ();

	/* the audio thread (PeakMeter::run) */
	static void feed (PeakMeter const*, BufferSet& bufs, uint32_t n_audio, pframes_t nframes);

	enum { MAX_TAPS = 256 };

private:
	void write (BufferSet& bufs, uint32_t n_audio, pframes_t nframes);

	PBD::RingBuffer<float> _l;
	PBD::RingBuffer<float> _r;
	std::atomic<uint32_t>  _channels;
	std::atomic<uint64_t>  _dropped;
	std::atomic<uint64_t>  _written;
};

} // namespace ARDOUR

#endif
