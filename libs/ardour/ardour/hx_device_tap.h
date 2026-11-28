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

#ifndef _ardour_hx_device_tap_h_
#define _ardour_hx_device_tap_h_

#include <atomic>
#include <cstdint>
#include <memory>

#include "pbd/ringbuffer.h"

#include "ardour/libardour_visibility.h"
#include "ardour/types.h"

namespace ARDOUR {

class BufferSet;
class PluginInsert;

/** Hypnomix: a lock-free pre/post audio tap for a watched PluginInsert,
 * read off the audio thread by the meter stream (libs/surfaces/mcp_http/hx_meters.cc).
 *
 * Same pattern as HxMeterTap: when no device is watched, feed_in/feed_out are a single
 * relaxed atomic load. No locks, no allocations, no waiting on the audio thread.
 */
class LIBARDOUR_API HxDeviceTap
{
public:
	HxDeviceTap (size_t capacity_frames);
	~HxDeviceTap ();

	/* the reader (meter analysis thread) */
	size_t   read_space_in () const;
	size_t   read_space_out () const;
	size_t   read_in (float* dst, size_t n);
	size_t   read_out (float* dst, size_t n);
	uint64_t dropped () const { return _dropped.load (std::memory_order_relaxed); }

	/* the table (any thread but the audio threads) */
	static bool   attach (PluginInsert const*, std::shared_ptr<HxDeviceTap>);
	static void   detach (PluginInsert const*);
	static void   detach_all ();
	static size_t n_attached ();

	/* the audio thread (PluginInsert::connect_and_run) */
	static void feed_in (PluginInsert const*, BufferSet& bufs, uint32_t n_audio, pframes_t nframes, pframes_t offset);
	static void feed_out (PluginInsert const*, BufferSet& bufs, uint32_t n_audio, pframes_t nframes, pframes_t offset);

	enum { MAX_TAPS = 16 };

private:
	void write_ring (PBD::RingBuffer<float>& ring, BufferSet& bufs, uint32_t n_audio, pframes_t nframes, pframes_t offset);

	PBD::RingBuffer<float> _in;
	PBD::RingBuffer<float> _out;
	std::atomic<uint64_t>  _dropped;
};

} // namespace ARDOUR

#endif
