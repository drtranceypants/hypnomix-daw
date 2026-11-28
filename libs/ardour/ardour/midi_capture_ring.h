/*
 * HypnoMix: a lock-free per-MIDI-track ring buffer for retroactive MIDI capture.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef __ardour_midi_capture_ring_h__
#define __ardour_midi_capture_ring_h__

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#include "ardour/libardour_visibility.h"

namespace ARDOUR {

/** Lock-free ring buffer of incoming MIDI events for retroactive Capture MIDI.
 *
 * The audio process thread is the only writer (from MidiPort::get_midi_buffer).
 * It never allocates and never locks. Readers (MCP tools on the service/UI
 * thread) copy events under a seqlock and can clear the ring atomically without
 * blocking the process thread.
 */
class LIBARDOUR_API MidiCaptureRing
{
public:
	enum { RingSize = 65536, MaxWindowSeconds = 300 };

	struct Event {
		int64_t engine_time;      /* monotonic engine sample time */
		int64_t transport_sample; /* session transport sample at event time */
		uint8_t rolling;          /* 1 if transport was rolling, 0 if stopped */
		uint8_t size;             /* 1..3 bytes kept */
		uint8_t data[3];
	};

	struct Hooks {
		void*   ctx;
		bool    (*should_capture) (void*);
		bool    (*rolling) (void*);
		int64_t (*transport_sample) (void*);
	};

	MidiCaptureRing (uint32_t sample_rate, Hooks hooks)
		: _rate (sample_rate ? sample_rate : 48000)
		, _hooks (hooks)
		, _seq (0)
		, _count (0)
		, _cleared_count (0)
	{
		std::memset (_ring, 0, sizeof (_ring));
	}

	uint32_t sample_rate () const { return _rate; }

	/* ---- writer: the process thread ---- */

	bool should_capture () const
	{
		return _hooks.should_capture && _hooks.should_capture (_hooks.ctx);
	}

	bool session_rolling () const
	{
		return _hooks.rolling && _hooks.rolling (_hooks.ctx);
	}

	int64_t session_transport_sample () const
	{
		return _hooks.transport_sample ? _hooks.transport_sample (_hooks.ctx) : 0;
	}

	void begin_write ()
	{
		_seq.fetch_add (1, std::memory_order_acq_rel);
		std::atomic_thread_fence (std::memory_order_release);
	}

	void end_write ()
	{
		std::atomic_thread_fence (std::memory_order_release);
		_seq.fetch_add (1, std::memory_order_release);
	}

	void write (int64_t engine_time, int64_t transport_sample, bool rolling, uint8_t const* buf, size_t size)
	{
		if (size == 0 || size > 3 || !buf) {
			return;
		}
		Event ev;
		ev.engine_time      = engine_time;
		ev.transport_sample = transport_sample;
		ev.rolling          = rolling ? 1 : 0;
		ev.size             = (uint8_t)size;
		ev.data[0]          = buf[0];
		ev.data[1]          = size > 1 ? buf[1] : 0;
		ev.data[2]          = size > 2 ? buf[2] : 0;

		const uint64_t n = _count.load (std::memory_order_relaxed);
		_ring[n % RingSize] = ev;
		_count.store (n + 1, std::memory_order_release);
	}

	/* ---- reader: any non-RT thread ---- */

	void clear ()
	{
		_cleared_count.store (_count.load (std::memory_order_acquire), std::memory_order_release);
	}

	/** Copy all non-cleared events within the last MaxWindowSeconds into @a out. */
	void read_events (std::vector<Event>& out, int64_t now_engine_time = -1) const
	{
		out.clear ();
		for (int tries = 0;; ++tries) {
			const bool     last = tries >= 20000;
			const uint32_t s1   = _seq.load (std::memory_order_acquire);
			if ((s1 & 1) && !last) {
				std::this_thread::yield ();
				continue;
			}
			const uint64_t c1      = _count.load (std::memory_order_acquire);
			const uint64_t cleared = _cleared_count.load (std::memory_order_acquire);
			uint64_t       beg     = cleared;
			if (c1 > RingSize && beg < c1 - RingSize) {
				beg = c1 - RingSize;
			}
			if (beg >= c1) {
				out.clear ();
				return;
			}
			out.resize ((size_t)(c1 - beg));
			for (uint64_t i = beg; i < c1; ++i) {
				out[(size_t)(i - beg)] = _ring[i % RingSize];
			}
			std::atomic_thread_fence (std::memory_order_acquire);
			if (!(s1 & 1) && _seq.load (std::memory_order_relaxed) == s1) {
				break;
			}
			if (!last) {
				std::this_thread::yield ();
				continue;
			}
			break;
		}

		/* Enforce the 5-minute time window */
		if (!out.empty ()) {
			const int64_t ref_time = (now_engine_time >= 0 && now_engine_time > out.back ().engine_time)
			                             ? now_engine_time
			                             : out.back ().engine_time;
			const int64_t cutoff   = ref_time - (int64_t)MaxWindowSeconds * (int64_t)_rate;
			size_t        first    = 0;
			while (first < out.size () && out[first].engine_time < cutoff) {
				++first;
			}
			if (first > 0) {
				out.erase (out.begin (), out.begin () + (std::ptrdiff_t)first);
			}
		}
	}

private:
	uint32_t              _rate;
	Hooks                 _hooks;
	std::atomic<uint32_t> _seq;
	std::atomic<uint64_t> _count;
	std::atomic<uint64_t> _cleared_count;
	Event                 _ring[RingSize];
};

} /* namespace ARDOUR */

#endif /* __ardour_midi_capture_ring_h__ */
