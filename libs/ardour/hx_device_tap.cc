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
#include "ardour/hx_device_tap.h"

using namespace ARDOUR;

namespace {

struct Slot {
	std::atomic<PluginInsert const*> key;
	std::atomic<HxDeviceTap*>        tap;
};

Slot                         slots[HxDeviceTap::MAX_TAPS];
std::shared_ptr<HxDeviceTap> owners[HxDeviceTap::MAX_TAPS]; /* guarded by table_lock */
std::mutex                   table_lock;
std::atomic<int>             n_active (0);
std::atomic<int>             high_water (0);
std::atomic<int>             users (0);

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
std::vector<std::shared_ptr<HxDeviceTap>> retired;

/* Drop a tap that was taken out of the table. quiet (no audio thread inside a feed was seen after it was
 * taken out): free it now, with every tap retired before (those were out of the table even earlier).
 * Otherwise keep it until a later quiet moment, never free it under a stalled audio thread. */
void
retire (std::shared_ptr<HxDeviceTap>& old, bool quiet)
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

HxDeviceTap::HxDeviceTap (size_t capacity_frames)
	: _in (std::max<size_t> (capacity_frames, 4096))
	, _out (std::max<size_t> (capacity_frames, 4096))
	, _dropped (0)
{
}

HxDeviceTap::~HxDeviceTap ()
{
}

size_t
HxDeviceTap::read_space_in () const
{
	return _in.read_space ();
}

size_t
HxDeviceTap::read_space_out () const
{
	return _out.read_space ();
}

size_t
HxDeviceTap::read_in (float* dst, size_t n)
{
	n = std::min (n, _in.read_space ());
	if (n == 0) {
		return 0;
	}
	return _in.read (dst, n);
}

size_t
HxDeviceTap::read_out (float* dst, size_t n)
{
	n = std::min (n, _out.read_space ());
	if (n == 0) {
		return 0;
	}
	return _out.read (dst, n);
}

void
HxDeviceTap::write_ring (PBD::RingBuffer<float>& ring, BufferSet& bufs, uint32_t n_audio, pframes_t nframes, pframes_t offset)
{
	if (n_audio == 0 || nframes == 0) {
		return;
	}
	const uint32_t avail_ch = std::min<uint32_t> (n_audio, bufs.count ().n_audio ());
	if (avail_ch == 0) {
		return;
	}
	if (ring.write_space () < nframes) {
		_dropped.fetch_add (nframes, std::memory_order_relaxed);
		return;
	}
	if (avail_ch == 1) {
		Sample const* s = bufs.get_audio (0).data (offset);
		ring.write (s, nframes);
		return;
	}
	Sample const* l = bufs.get_audio (0).data (offset);
	Sample const* r = bufs.get_audio (1).data (offset);
	float         tmp[512];
	pframes_t     pos = 0;
	while (pos < nframes) {
		const pframes_t chunk = std::min<pframes_t> (nframes - pos, 512);
		for (pframes_t i = 0; i < chunk; ++i) {
			tmp[i] = 0.5f * (l[pos + i] + r[pos + i]);
		}
		ring.write (tmp, chunk);
		pos += chunk;
	}
}

void
HxDeviceTap::feed_in (PluginInsert const* pi, BufferSet& bufs, uint32_t n_audio, pframes_t nframes, pframes_t offset)
{
	if (n_active.load (std::memory_order_relaxed) == 0) {
		return;
	}
	users.fetch_add (1);
	const int hw = high_water.load ();
	for (int i = 0; i < hw; ++i) {
		if (slots[i].key.load () == pi) {
			HxDeviceTap* t = slots[i].tap.load ();
			if (t) {
				t->write_ring (t->_in, bufs, n_audio, nframes, offset);
			}
			break;
		}
	}
	users.fetch_sub (1);
}

void
HxDeviceTap::feed_out (PluginInsert const* pi, BufferSet& bufs, uint32_t n_audio, pframes_t nframes, pframes_t offset)
{
	if (n_active.load (std::memory_order_relaxed) == 0) {
		return;
	}
	users.fetch_add (1);
	const int hw = high_water.load ();
	for (int i = 0; i < hw; ++i) {
		if (slots[i].key.load () == pi) {
			HxDeviceTap* t = slots[i].tap.load ();
			if (t) {
				t->write_ring (t->_out, bufs, n_audio, nframes, offset);
			}
			break;
		}
	}
	users.fetch_sub (1);
}

bool
HxDeviceTap::attach (PluginInsert const* pi, std::shared_ptr<HxDeviceTap> tap)
{
	if (!pi || !tap) {
		return false;
	}
	std::lock_guard<std::mutex> lk (table_lock);
	int free_slot = -1;
	for (int i = 0; i < MAX_TAPS; ++i) {
		if (slots[i].key.load () == pi) {
			std::shared_ptr<HxDeviceTap> old = owners[i];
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
	slots[free_slot].key.store (pi);
	if (free_slot + 1 > high_water.load ()) {
		high_water.store (free_slot + 1);
	}
	n_active.fetch_add (1);
	return true;
}

void
HxDeviceTap::detach (PluginInsert const* pi)
{
	if (!pi) {
		return;
	}
	std::lock_guard<std::mutex> lk (table_lock);
	for (int i = 0; i < MAX_TAPS; ++i) {
		if (slots[i].key.load () == pi) {
			slots[i].tap.store (nullptr);
			slots[i].key.store (nullptr);
			retire (owners[i], quiesce ());
			n_active.fetch_sub (1);
			return;
		}
	}
}

void
HxDeviceTap::detach_all ()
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
HxDeviceTap::n_attached ()
{
	return (size_t)std::max (0, n_active.load ());
}
