/*
 * Copyright (C) 2026 HypnoMix Studio
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "pbd/id.h"
#include "pbd/rcu.h"
#include "pbd/signals.h"
#include "pbd/xml++.h"

#include "ardour/automation_control.h"
#include "ardour/libardour_visibility.h"
#include "ardour/processor.h"
#include "ardour/types.h"

namespace ARDOUR {

class PluginInsert;
class Route;
class Session;

class LIBARDOUR_API ModulatorBankProcessor : public Processor
{
public:
	static const uint32_t MAX_MODULATORS    = 16;
	static const uint32_t MAX_SHAPER_POINTS = 16;

	enum ModType {
		ModLFO         = 0,
		ModEnvFollower = 1,
		ModShaper      = 2
	};

	enum Waveform {
		WaveSine          = 0,
		WaveTriangle      = 1,
		WaveSawUp         = 2,
		WaveSawDown       = 3,
		WaveSquare        = 4,
		WaveSampleAndHold = 5
	};

	struct ShaperPoint {
		float x; /* 0..1 */
		float y; /* 0..1 */
	};

	struct Target {
		std::string                      id;
		PBD::ID                          target_route_id;
		PBD::ID                          processor_id; /* empty/0 for route-level controls */
		uint32_t                         control_id;
		std::string                      route_control; /* "", "gain", "pan", "pan_width", "trim", "send:N", "macro:N" */
		std::string                      lv2_symbol;
		double                           min_val;
		double                           max_val;
		double                           depth;
		bool                             bipolar;
		std::weak_ptr<PluginInsert>      plugin_insert;
		std::weak_ptr<AutomationControl> control;

		Target ()
			: control_id (0)
			, min_val (0.0)
			, max_val (1.0)
			, depth (1.0)
			, bipolar (false)
		{}
	};

	struct Modulator {
		std::string              id;
		std::string              name;
		uint32_t                 rt_slot; /* 0 .. MAX_MODULATORS - 1 */
		ModType                  type;
		bool                     enabled;

		/* LFO / Shaper timing */
		Waveform                 waveform;
		bool                     sync;
		double                   rate_hz;    /* 0.01 .. 50.0 */
		double                   sync_beats; /* 0.0625 .. 64.0 */
		double                   phase;      /* 0 .. 1 */
		double                   depth;      /* 0 .. 1 */
		double                   offset;     /* -1 .. +1 */
		double                   smooth;     /* 0 .. 1 */

		/* Envelope Follower */
		double                   attack_ms;   /* 0.1 .. 500.0 */
		double                   release_ms;  /* 1.0 .. 2000.0 */
		double                   gain;        /* 0 .. 16 */
		double                   sensitivity; /* 0 .. 1 */
		bool                     peak_mode;   /* false = RMS, true = Peak */

		/* Shaper MSEG (2..16 breakpoints) */
		uint32_t                 num_points;
		ShaperPoint              points[MAX_SHAPER_POINTS];

		std::vector<Target>      targets;

		Modulator ()
			: rt_slot (0)
			, type (ModLFO)
			, enabled (true)
			, waveform (WaveSine)
			, sync (false)
			, rate_hz (1.0)
			, sync_beats (1.0)
			, phase (0.0)
			, depth (1.0)
			, offset (0.0)
			, smooth (0.0)
			, attack_ms (10.0)
			, release_ms (100.0)
			, gain (1.0)
			, sensitivity (0.5)
			, peak_mode (false)
			, num_points (2)
		{
			points[0] = ShaperPoint { 0.0f, 0.0f };
			points[1] = ShaperPoint { 1.0f, 1.0f };
			for (uint32_t i = 2; i < MAX_SHAPER_POINTS; ++i) {
				points[i] = ShaperPoint { 1.0f, 1.0f };
			}
		}
	};

	typedef std::vector<Modulator> ModList;

	ModulatorBankProcessor (Session& s);
	~ModulatorBankProcessor ();

	bool can_support_io_configuration (const ChanCount& in, ChanCount& out) override;
	bool configure_io (ChanCount in, ChanCount out) override;

	/** 100% lock-free, wait-free, zero-allocation audio-thread modulator processing. */
	void run (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample, double speed, pframes_t nframes, bool result_required) override;

	ModList modulators () const;
	bool    get_modulator (const std::string& mod_id, Modulator& out) const;
	float   last_output (uint32_t rt_slot) const;

	bool add_modulator (Modulator m, Modulator& added_out, std::string& err);
	bool update_modulator (const Modulator& m, std::string& err);
	bool remove_modulator (const std::string& mod_id);

	bool add_target (const std::string& mod_id, Target t, std::string& mapping_id_out, std::string& err);
	bool remove_target (const std::string& mod_id, const std::string& mapping_id);

	void resolve_targets ();

	int set_state (const XMLNode& node, int version) override;

	static std::string type_to_string (ModType t);
	static bool        string_to_type (const std::string& s, ModType& out);
	static std::string waveform_to_string (Waveform w);
	static bool        string_to_waveform (const std::string& s, Waveform& out);

	static std::shared_ptr<ModulatorBankProcessor> find_on_route (std::shared_ptr<Route> const& r);
	static std::shared_ptr<ModulatorBankProcessor> ensure_on_route (Session& s, std::shared_ptr<Route> const& r);
	static void                                    resolve_all (Session& s);

protected:
	XMLNode& state () const override;

private:
	struct RtState {
		double             phase       = 0.0;
		double             prev_phase  = 0.0;
		float              sh_value    = 0.5f;
		float              env_value   = 0.0f;
		float              smooth_val  = 0.0f;
		uint64_t           rng_state   = 0x9e3779b97f4a7c15ULL;
		std::atomic<float> last_output { 0.0f };
	};

	void resolve_target_unlocked (Target& t);
	uint32_t allocate_rt_slot_unlocked (const ModList& list) const;

	SerializedRCUManager<ModList> _mods;
	RtState                       _rt[MAX_MODULATORS];
	mutable std::mutex            _edit_mutex;
	uint32_t                      _next_mod_seq;
	uint32_t                      _next_map_seq;
};

} // namespace ARDOUR
