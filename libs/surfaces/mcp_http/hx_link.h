/*
 * Hypnomix: Ableton Link bridge for the MCP HTTP surface (macOS).
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <cstddef>
#include <functional>
#include <memory>

namespace Hypnomix {

struct LinkSnapshot {
	bool   enabled;
	bool   start_stop_sync;
	size_t num_peers;
	double tempo;
	double beat;
	double phase;
	double quantum;
	bool   is_playing;
};

class LinkBridge
{
public:
	explicit LinkBridge (double initial_bpm = 120.0);
	~LinkBridge ();

	LinkBridge (LinkBridge const&) = delete;
	LinkBridge& operator= (LinkBridge const&) = delete;

	void set_enabled (bool enable);
	bool is_enabled () const;

	void set_start_stop_sync_enabled (bool enable);
	bool is_start_stop_sync_enabled () const;

	void set_tempo (double bpm);
	void set_is_playing (bool playing);
	void request_beat_at_time (double beat, double quantum = 4.0);
	void force_beat_at_time (double beat, double quantum = 4.0);

	void set_tempo_callback (std::function<void (double)> cb);
	void set_start_stop_callback (std::function<void (bool)> cb);

	LinkSnapshot snapshot (double quantum = 4.0) const;
	LinkSnapshot audio_snapshot (double quantum = 4.0) const;

private:
	struct Impl;
	std::shared_ptr<Impl> _impl;
};

} /* namespace Hypnomix */
