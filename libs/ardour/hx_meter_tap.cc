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

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

#include "ardour/audio_buffer.h"
#include "ardour/buffer_set.h"
#include "ardour/hx_meter_tap.h"

using namespace ARDOUR;

namespace {

struct Slot {
	std::atomic<PeakMeter const*> key;
	std::atomic<HxMeterTap*>      tap;
};

Slot                        slots[HxMeterTap::MAX_TAPS];
std::shared_ptr<HxMeterTap> owners[HxMeterTap::MAX_TAPS]; /* guarded by table_lock */
std::mutex                  table_lock;
std::atomic<int>            n_active (0);
std::atomic<int>            high_water (0); /* slots [0, high_water) may be in use */
std::atomic<int>            users (0);      /* audio threads inside feed () */

/* After a tap pointer was taken out of the table: wait (up to 2 s) until no audio thread can hold it.
 * false: an audio thread is still inside a feed (stalled, e.g. in a plug-in), so the old tap must not be
 * freed yet (see retire). */
bool
quiesce ()
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (2);
	while (users.load () != 0 && std::chrono::steady_clock::now () < deadline) {
		std::this_thread::sleep_for (std::chrono::microseconds (100));
	}
	return users.load () == 0;
}

/* taps taken out of the table while an audio thread may still hold them (guarded by table_lock) */
std::vector<std::shared_ptr<HxMeterTap>> retired;

/* Drop a tap that was taken out of the table. quiet (no audio thread inside a feed was seen after it was
 * taken out): free it now, with every tap retired before (those were out of the table even earlier).
 * Otherwise keep it until a later quiet moment, never free it under a stalled audio thread. */
void
retire (std::shared_ptr<HxMeterTap>& old, bool quiet)
{
	if (quiet) {
		retired.clear ();
		old.reset ();
	} else if (old) {
		retired.push_back (std::move (old));
		old.reset ();
	}
}

} // namespace

HxMeterTap::HxMeterTap (size_t capacity_frames)
	: _l (std::max<size_t> (capacity_frames, 1024))
	, _r (std::max<size_t> (capacity_frames, 1024))
	, _channels (0)
	, _dropped (0)
	, _written (0)
{
}

HxMeterTap::~HxMeterTap ()
{
}

size_t
HxMeterTap::read_space () const
{
	return std::min (_l.read_space (), _r.read_space ());
}

size_t
HxMeterTap::read (float* L, float* R, size_t n)
{
	n = std::min (n, read_space ());
	if (n == 0) {
		return 0;
	}
	_l.read (L, n);
	_r.read (R, n);
	return n;
}

void
HxMeterTap::write (BufferSet& bufs, uint32_t n_audio, pframes_t nframes)
{
	if (n_audio == 0 || nframes == 0) {
		return;
	}
	if (_l.write_space () < nframes || _r.write_space () < nframes) {
		_dropped.fetch_add (nframes, std::memory_order_relaxed);
		return;
	}
	Sample const* l = bufs.get_audio (0).data ();
	Sample const* r = n_audio > 1 ? bufs.get_audio (1).data () : l;
	_l.write (l, nframes);
	_r.write (r, nframes);
	_channels.store (std::min<uint32_t> (n_audio, 2), std::memory_order_relaxed);
	_written.fetch_add (nframes, std::memory_order_relaxed);
}

void
HxMeterTap::feed (PeakMeter const* m, BufferSet& bufs, uint32_t n_audio, pframes_t nframes)
{
	if (n_active.load (std::memory_order_relaxed) == 0) {
		return;
	}
	users.fetch_add (1);
	const int hw = high_water.load ();
	for (int i = 0; i < hw; ++i) {
		if (slots[i].key.load () == m) {
			HxMeterTap* t = slots[i].tap.load ();
			if (t) {
				t->write (bufs, n_audio, nframes);
			}
			break;
		}
	}
	users.fetch_sub (1);
}

bool
HxMeterTap::attach (PeakMeter const* m, std::shared_ptr<HxMeterTap> tap)
{
	if (!m || !tap) {
		return false;
	}
	std::lock_guard<std::mutex> lk (table_lock);
	int free_slot = -1;
	for (int i = 0; i < MAX_TAPS; ++i) {
		if (slots[i].key.load () == m) {
			std::shared_ptr<HxMeterTap> old = owners[i];
			slots[i].tap.store (tap.get ());
			owners[i] = tap;
			retire (old, quiesce ()); /* the old tap goes once no audio thread can hold it */
			return true;
		}
		if (free_slot < 0 && !slots[i].key.load () && !owners[i]) {
			free_slot = i;
		}
	}
	if (free_slot < 0) {
		return false;
	}
	owners[free_slot] = tap;
	slots[free_slot].tap.store (tap.get ());
	slots[free_slot].key.store (m);
	if (free_slot + 1 > high_water.load ()) {
		high_water.store (free_slot + 1);
	}
	n_active.fetch_add (1);
	return true;
}

void
HxMeterTap::detach (PeakMeter const* m)
{
	if (!m) {
		return;
	}
	std::lock_guard<std::mutex> lk (table_lock);
	for (int i = 0; i < MAX_TAPS; ++i) {
		if (slots[i].key.load () == m) {
			slots[i].tap.store (nullptr);
			slots[i].key.store (nullptr);
			retire (owners[i], quiesce ());
			n_active.fetch_sub (1);
			return;
		}
	}
}

void
HxMeterTap::detach_all ()
{
	std::lock_guard<std::mutex> lk (table_lock);
	bool any = false;
	for (int i = 0; i < MAX_TAPS; ++i) {
		if (slots[i].key.load ()) {
			slots[i].tap.store (nullptr);
			slots[i].key.store (nullptr);
			n_active.fetch_sub (1);
			any = true;
		}
	}
	const bool quiet = any ? quiesce () : (users.load () == 0);
	for (int i = 0; i < MAX_TAPS; ++i) {
		retire (owners[i], quiet);
	}
	high_water.store (0);
}

size_t
HxMeterTap::n_attached ()
{
	return (size_t)std::max (0, n_active.load ());
}
