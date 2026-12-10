/*
 * Hypnomix: Ableton Link bridge for the MCP HTTP surface (macOS).
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "hx_link.h"

#include <ableton/Link.hpp>
#include <algorithm>
#include <mutex>

namespace Hypnomix {

struct LinkBridge::Impl {
	explicit Impl (double initial_bpm)
	    : link (std::clamp (initial_bpm, 20.0, 999.0))
	{
	}

	ableton::Link link;
	std::mutex    cb_mutex;
	std::function<void (double)> tempo_cb;
	std::function<void (bool)>   start_stop_cb;
};

LinkBridge::LinkBridge (double initial_bpm)
    : _impl (std::make_shared<Impl> (initial_bpm))
{
	std::weak_ptr<Impl> wimpl = _impl;
	_impl->link.setTempoCallback ([wimpl] (double bpm) {
		auto impl = wimpl.lock ();
		if (!impl) {
			return;
		}
		std::function<void (double)> cb;
		{
			std::lock_guard<std::mutex> lk (impl->cb_mutex);
			cb = impl->tempo_cb;
		}
		if (cb) {
			cb (bpm);
		}
	});

	_impl->link.setStartStopCallback ([wimpl] (bool is_playing) {
		auto impl = wimpl.lock ();
		if (!impl) {
			return;
		}
		std::function<void (bool)> cb;
		{
			std::lock_guard<std::mutex> lk (impl->cb_mutex);
			cb = impl->start_stop_cb;
		}
		if (cb) {
			cb (is_playing);
		}
	});
}

LinkBridge::~LinkBridge ()
{
	if (_impl) {
		{
			std::lock_guard<std::mutex> lk (_impl->cb_mutex);
			_impl->tempo_cb      = nullptr;
			_impl->start_stop_cb = nullptr;
		}
		_impl->link.enable (false);
		_impl->link.setTempoCallback ([] (double) {});
		_impl->link.setStartStopCallback ([] (bool) {});
	}
}

void
LinkBridge::set_enabled (bool enable)
{
	_impl->link.enable (enable);
}

bool
LinkBridge::is_enabled () const
{
	return _impl->link.isEnabled ();
}

void
LinkBridge::set_start_stop_sync_enabled (bool enable)
{
	_impl->link.enableStartStopSync (enable);
}

bool
LinkBridge::is_start_stop_sync_enabled () const
{
	return _impl->link.isStartStopSyncEnabled ();
}

void
LinkBridge::set_tempo (double bpm)
{
	const double clamped = std::clamp (bpm, 20.0, 999.0);
	auto         state   = _impl->link.captureAppSessionState ();
	const auto   now     = _impl->link.clock ().micros ();
	state.setTempo (clamped, now);
	_impl->link.commitAppSessionState (state);
}

void
LinkBridge::set_is_playing (bool playing)
{
	auto       state = _impl->link.captureAppSessionState ();
	const auto now   = _impl->link.clock ().micros ();
	state.setIsPlaying (playing, now);
	_impl->link.commitAppSessionState (state);
}

void
LinkBridge::request_beat_at_time (double beat, double quantum)
{
	const double q   = (quantum > 0.0) ? quantum : 4.0;
	auto         st  = _impl->link.captureAppSessionState ();
	const auto   now = _impl->link.clock ().micros ();
	st.requestBeatAtTime (beat, now, q);
	_impl->link.commitAppSessionState (st);
}

void
LinkBridge::force_beat_at_time (double beat, double quantum)
{
	const double q   = (quantum > 0.0) ? quantum : 4.0;
	auto         st  = _impl->link.captureAppSessionState ();
	const auto   now = _impl->link.clock ().micros ();
	st.forceBeatAtTime (beat, now, q);
	_impl->link.commitAppSessionState (st);
}

void
LinkBridge::set_tempo_callback (std::function<void (double)> cb)
{
	std::lock_guard<std::mutex> lk (_impl->cb_mutex);
	_impl->tempo_cb = std::move (cb);
}

void
LinkBridge::set_start_stop_callback (std::function<void (bool)> cb)
{
	std::lock_guard<std::mutex> lk (_impl->cb_mutex);
	_impl->start_stop_cb = std::move (cb);
}

LinkSnapshot
LinkBridge::snapshot (double quantum) const
{
	const double q     = (quantum > 0.0) ? quantum : 4.0;
	const auto   state = _impl->link.captureAppSessionState ();
	const auto   now   = _impl->link.clock ().micros ();

	LinkSnapshot snap;
	snap.enabled         = _impl->link.isEnabled ();
	snap.start_stop_sync = _impl->link.isStartStopSyncEnabled ();
	snap.num_peers       = _impl->link.numPeers ();
	snap.tempo           = state.tempo ();
	snap.beat            = state.beatAtTime (now, q);
	snap.phase           = state.phaseAtTime (now, q);
	snap.quantum         = q;
	snap.is_playing      = state.isPlaying ();
	return snap;
}

LinkSnapshot
LinkBridge::audio_snapshot (double quantum) const
{
	const double q     = (quantum > 0.0) ? quantum : 4.0;
	const auto   state = _impl->link.captureAudioSessionState ();
	const auto   now   = _impl->link.clock ().micros ();

	LinkSnapshot snap;
	snap.enabled         = _impl->link.isEnabled ();
	snap.start_stop_sync = _impl->link.isStartStopSyncEnabled ();
	snap.num_peers       = _impl->link.numPeers ();
	snap.tempo           = state.tempo ();
	snap.beat            = state.beatAtTime (now, q);
	snap.phase           = state.phaseAtTime (now, q);
	snap.quantum         = q;
	snap.is_playing      = state.isPlaying ();
	return snap;
}

} /* namespace Hypnomix */
