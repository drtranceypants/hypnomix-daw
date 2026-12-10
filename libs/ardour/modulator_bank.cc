/*
 * Copyright (C) 2026 HypnoMix Studio
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

#include "pbd/compose.h"
#include "pbd/i18n.h"

#include "temporal/tempo.h"

#include "ardour/audio_buffer.h"
#include "ardour/buffer_set.h"
#include "ardour/gain_control.h"
#include "ardour/lv2_plugin.h"
#include "ardour/macro_bank.h"
#include "ardour/modulator_bank.h"
#include "ardour/pannable.h"
#include "ardour/plugin.h"
#include "ardour/plugin_insert.h"
#include "ardour/route.h"
#include "ardour/session.h"

using namespace ARDOUR;

const uint32_t ModulatorBankProcessor::MAX_MODULATORS;
const uint32_t ModulatorBankProcessor::MAX_SHAPER_POINTS;

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

static inline float
rt_xorshift_unit (uint64_t& state)
{
	uint64_t x = state ? state : 0x9e3779b97f4a7c15ULL;
	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	state = x;
	return (float)((x >> 40) & 0xFFFFFFULL) / (float)0xFFFFFFULL;
}

static inline double
clamp01 (double v)
{
	return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
}

static inline double
eval_lfo_wave (ModulatorBankProcessor::Waveform w, double p, double prev_p, float& sh_val, uint64_t& rng)
{
	p = p - std::floor (p);
	switch (w) {
		case ModulatorBankProcessor::WaveSine:
			return 0.5 + 0.5 * std::sin (2.0 * M_PI * p);
		case ModulatorBankProcessor::WaveTriangle:
			return (p < 0.5) ? (2.0 * p) : (2.0 * (1.0 - p));
		case ModulatorBankProcessor::WaveSawUp:
			return p;
		case ModulatorBankProcessor::WaveSawDown:
			return 1.0 - p;
		case ModulatorBankProcessor::WaveSquare:
			return (p < 0.5) ? 1.0 : 0.0;
		case ModulatorBankProcessor::WaveSampleAndHold:
			if (p < prev_p) {
				sh_val = rt_xorshift_unit (rng);
			}
			return (double)sh_val;
	}
	return 0.5;
}

static inline double
eval_shaper (const ModulatorBankProcessor::Modulator& m, double p)
{
	p = p - std::floor (p);
	const uint32_t n = std::min (m.num_points, ModulatorBankProcessor::MAX_SHAPER_POINTS);
	if (n == 0) {
		return 0.0;
	}
	if (n == 1 || p <= (double)m.points[0].x) {
		return clamp01 ((double)m.points[0].y);
	}
	if (p >= (double)m.points[n - 1].x) {
		return clamp01 ((double)m.points[n - 1].y);
	}
	for (uint32_t i = 0; i + 1 < n; ++i) {
		const double x0 = (double)m.points[i].x;
		const double x1 = (double)m.points[i + 1].x;
		if (p <= x1) {
			const double dx = x1 - x0;
			if (dx <= 1e-9) {
				return clamp01 ((double)m.points[i + 1].y);
			}
			const double t = (p - x0) / dx;
			return clamp01 ((double)m.points[i].y + t * ((double)m.points[i + 1].y - (double)m.points[i].y));
		}
	}
	return clamp01 ((double)m.points[n - 1].y);
}

static std::shared_ptr<PluginInsert>
find_plugin_on_session (Session& session, const PBD::ID& route_id, const PBD::ID& proc_id)
{
	if (route_id != PBD::ID (0)) {
		if (std::shared_ptr<Route> r = session.route_by_id (route_id)) {
			for (uint32_t n = 0;; ++n) {
				std::shared_ptr<Processor> proc = r->nth_plugin (n);
				if (!proc) {
					break;
				}
				if (proc->id () == proc_id) {
					return std::dynamic_pointer_cast<PluginInsert> (proc);
				}
			}
		}
	}
	std::shared_ptr<RouteList const> routes = session.get_routes ();
	if (!routes) {
		return std::shared_ptr<PluginInsert> ();
	}
	for (auto const& r : *routes) {
		if (!r) {
			continue;
		}
		for (uint32_t n = 0;; ++n) {
			std::shared_ptr<Processor> proc = r->nth_plugin (n);
			if (!proc) {
				break;
			}
			if (proc->id () == proc_id) {
				return std::dynamic_pointer_cast<PluginInsert> (proc);
			}
		}
	}
	return std::shared_ptr<PluginInsert> ();
}

static uint32_t
resolve_lv2_cid (std::shared_ptr<PluginInsert> const& pi, const std::string& lv2_symbol, uint32_t fallback_id)
{
	if (!pi || !pi->plugin ()) {
		return fallback_id;
	}
#ifdef LV2_SUPPORT
	if (!lv2_symbol.empty ()) {
		if (std::shared_ptr<LV2Plugin> lv2 = std::dynamic_pointer_cast<LV2Plugin> (pi->plugin (0))) {
			std::shared_ptr<Plugin> pip = pi->plugin (0);
			for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
				bool     ok  = false;
				uint32_t cid = pip->nth_parameter (ppi, ok);
				if (ok && lv2->port_symbol (cid) == lv2_symbol) {
					return cid;
				}
			}
		}
	}
#endif
	return fallback_id;
}

static std::shared_ptr<AutomationControl>
resolve_route_control (Session& session, const PBD::ID& route_id, const std::string& ctrl_name)
{
	std::shared_ptr<Route> r = session.route_by_id (route_id);
	if (!r) {
		return std::shared_ptr<AutomationControl> ();
	}
	if (ctrl_name == "gain" || ctrl_name == "fader") {
		return r->gain_control ();
	}
	if (ctrl_name == "trim") {
		return r->trim_control ();
	}
	if (ctrl_name == "pan" || ctrl_name == "pan_azimuth") {
		return r->pan_azimuth_control ();
	}
	if (ctrl_name == "pan_width" || ctrl_name == "width") {
		return r->pan_width_control ();
	}
	if (ctrl_name.rfind ("send:", 0) == 0) {
		uint32_t idx = (uint32_t)std::strtoul (ctrl_name.c_str () + 5, nullptr, 10);
		return r->send_level_controllable (idx);
	}
	if (ctrl_name.rfind ("macro:", 0) == 0) {
		uint32_t idx = (uint32_t)std::strtoul (ctrl_name.c_str () + 6, nullptr, 10);
		if (std::shared_ptr<MacroBankProcessor> bank = MacroBankProcessor::find_on_route (r)) {
			return bank->macro (idx);
		}
	}
	return std::shared_ptr<AutomationControl> ();
}

} // anonymous namespace

ModulatorBankProcessor::ModulatorBankProcessor (Session& s)
	: Processor (s, X_("Modulator Bank"), Temporal::TimeDomainProvider (Temporal::AudioTime))
	, _mods (new ModList ())
	, _next_mod_seq (1)
	, _next_map_seq (1)
{
	for (uint32_t i = 0; i < MAX_MODULATORS; ++i) {
		_rt[i].rng_state = 0x9e3779b97f4a7c15ULL ^ ((uint64_t)(i + 1) * 0xbf58476d1ce4e5b9ULL);
	}
}

ModulatorBankProcessor::~ModulatorBankProcessor ()
{
}

bool
ModulatorBankProcessor::can_support_io_configuration (const ChanCount& in, ChanCount& out)
{
	out = in;
	return true;
}

bool
ModulatorBankProcessor::configure_io (ChanCount in, ChanCount out)
{
	return Processor::configure_io (in, out);
}

std::string
ModulatorBankProcessor::type_to_string (ModType t)
{
	switch (t) {
		case ModEnvFollower:
			return "env_follower";
		case ModShaper:
			return "shaper";
		case ModLFO:
		default:
			return "lfo";
	}
}

bool
ModulatorBankProcessor::string_to_type (const std::string& s, ModType& out)
{
	if (s == "lfo") {
		out = ModLFO;
		return true;
	}
	if (s == "env_follower" || s == "envelope_follower" || s == "env") {
		out = ModEnvFollower;
		return true;
	}
	if (s == "shaper" || s == "mseg") {
		out = ModShaper;
		return true;
	}
	return false;
}

std::string
ModulatorBankProcessor::waveform_to_string (Waveform w)
{
	switch (w) {
		case WaveTriangle:
			return "triangle";
		case WaveSawUp:
			return "saw_up";
		case WaveSawDown:
			return "saw_down";
		case WaveSquare:
			return "square";
		case WaveSampleAndHold:
			return "sh";
		case WaveSine:
		default:
			return "sine";
	}
}

bool
ModulatorBankProcessor::string_to_waveform (const std::string& s, Waveform& out)
{
	if (s == "sine" || s == "sin") {
		out = WaveSine;
		return true;
	}
	if (s == "triangle" || s == "tri") {
		out = WaveTriangle;
		return true;
	}
	if (s == "saw_up" || s == "saw" || s == "sawup") {
		out = WaveSawUp;
		return true;
	}
	if (s == "saw_down" || s == "ramp" || s == "sawdown") {
		out = WaveSawDown;
		return true;
	}
	if (s == "square" || s == "sqr") {
		out = WaveSquare;
		return true;
	}
	if (s == "sh" || s == "s&h" || s == "sample_and_hold" || s == "random") {
		out = WaveSampleAndHold;
		return true;
	}
	return false;
}

void
ModulatorBankProcessor::run (BufferSet& bufs, samplepos_t start_sample, samplepos_t /*end_sample*/, double /*speed*/, pframes_t nframes, bool /*result_required*/)
{
	if (!active () || nframes == 0) {
		return;
	}

	std::shared_ptr<ModList const> mods = _mods.reader ();
	if (!mods || mods->empty ()) {
		return;
	}

	const double sr = (double)_session.sample_rate ();
	if (sr <= 0.0) {
		return;
	}
	const double dt_block = (double)nframes / sr;

	/* Lazily compute audio buffer RMS / Peak once per block only if an enabled EnvFollower exists */
	bool  have_audio_stats = false;
	float block_rms        = 0.0f;
	float block_peak       = 0.0f;

	/* Lazily read BPM / beat position once per block only if a synced modulator exists */
	bool   have_tempo   = false;
	double cur_bpm      = 120.0;
	double cur_quarters = 0.0;

	for (auto const& m : *mods) {
		if (!m.enabled || m.rt_slot >= MAX_MODULATORS) {
			continue;
		}
		RtState& st = _rt[m.rt_slot];

		double raw = 0.0;
		if (m.type == ModLFO || m.type == ModShaper) {
			double eff_phase = 0.0;
			if (m.sync) {
				if (!have_tempo) {
					Temporal::TempoMap::SharedPtr tm = Temporal::TempoMap::use ();
					if (tm) {
						const Temporal::timepos_t tp (start_sample);
						cur_bpm      = tm->tempo_at (tp).quarter_notes_per_minute ();
						cur_quarters = Temporal::DoubleableBeats (tm->quarters_at (tp)).to_double ();
					}
					have_tempo = true;
				}
				const double cycle_beats = std::max (0.0625, m.sync_beats);
				const double freq_hz     = (cur_bpm / 60.0) / cycle_beats;
				st.prev_phase            = st.phase;
				if (_session.transport_rolling ()) {
					const double beat_phase = cur_quarters / cycle_beats;
					st.phase                = beat_phase - std::floor (beat_phase);
				} else {
					st.phase += freq_hz * dt_block;
					st.phase -= std::floor (st.phase);
				}
				eff_phase = st.phase + m.phase;
			} else {
				const double freq_hz = std::max (0.001, std::min (100.0, m.rate_hz));
				st.prev_phase        = st.phase;
				st.phase += freq_hz * dt_block;
				st.phase -= std::floor (st.phase);
				eff_phase = st.phase + m.phase;
			}
			const double prev_eff = st.prev_phase + m.phase;
			if (m.type == ModLFO) {
				const double wave = eval_lfo_wave (m.waveform, eff_phase, prev_eff - std::floor (prev_eff), st.sh_value, st.rng_state);
				raw               = clamp01 (0.5 + (wave - 0.5) * m.depth + m.offset * 0.5);
			} else {
				const double sh = eval_shaper (m, eff_phase);
				raw             = clamp01 (sh * m.depth + m.offset);
			}
		} else {
			/* ModEnvFollower: read real audio signal from track buffer */
			if (!have_audio_stats) {
				const uint32_t n_audio = bufs.count ().n_audio ();
				if (n_audio > 0) {
					double sum2 = 0.0;
					float  pk   = 0.0f;
					for (uint32_t c = 0; c < n_audio; ++c) {
						const Sample* data = bufs.get_audio (c).data ();
						for (pframes_t i = 0; i < nframes; ++i) {
							const float v  = data[i];
							const float av = std::fabs (v);
							if (av > pk) {
								pk = av;
							}
							sum2 += (double)v * (double)v;
						}
					}
					block_rms  = (float)std::sqrt (sum2 / (double)((size_t)nframes * (size_t)n_audio));
					block_peak = pk;
				}
				have_audio_stats = true;
			}
			const float input_level = (m.peak_mode ? block_peak : block_rms) * (float)m.gain * (float)(0.5 + 1.5 * m.sensitivity);
			const float clamped_in  = std::min (1.0f, std::max (0.0f, input_level));
			const float atk_s       = std::max (0.0001f, (float)(m.attack_ms * 0.001));
			const float rel_s       = std::max (0.001f, (float)(m.release_ms * 0.001));
			const float coeff       = (clamped_in > st.env_value)
			                              ? (1.0f - std::exp (-(float)dt_block / atk_s))
			                              : (1.0f - std::exp (-(float)dt_block / rel_s));
			st.env_value += coeff * (clamped_in - st.env_value);
			raw = clamp01 ((double)st.env_value * m.depth + m.offset);
		}

		/* Optional one-pole smoothing */
		if (m.smooth > 1e-4) {
			const float alpha = 1.0f - std::exp (-(float)dt_block / (float)(0.002 + 0.25 * m.smooth));
			st.smooth_val += alpha * ((float)raw - st.smooth_val);
		} else {
			st.smooth_val = (float)raw;
		}
		const double out_val = clamp01 ((double)st.smooth_val);
		st.last_output.store ((float)out_val, std::memory_order_relaxed);

		for (auto const& t : m.targets) {
			std::shared_ptr<AutomationControl> ctrl = t.control.lock ();
			if (!ctrl) {
				continue;
			}
			double norm = 0.0;
			if (t.bipolar) {
				const double s = (out_val * 2.0 - 1.0) * t.depth;
				norm           = clamp01 (0.5 + 0.5 * s);
			} else {
				norm = clamp01 (out_val * t.depth);
			}
			double       mapped = t.min_val + norm * (t.max_val - t.min_val);
			const double lo     = std::min ((double)ctrl->lower (), (double)ctrl->upper ());
			const double hi     = std::max ((double)ctrl->lower (), (double)ctrl->upper ());
			mapped              = std::min (hi, std::max (lo, mapped));

			if (std::shared_ptr<PlugInsertBase::PluginControl> pc = std::dynamic_pointer_cast<PlugInsertBase::PluginControl> (ctrl)) {
				pc->set_parameter_rt (mapped);
			} else {
				ctrl->set_value_rt (mapped, start_sample);
			}
		}
	}
}

ModulatorBankProcessor::ModList
ModulatorBankProcessor::modulators () const
{
	std::shared_ptr<ModList const> r = _mods.reader ();
	return r ? *r : ModList ();
}

bool
ModulatorBankProcessor::get_modulator (const std::string& mod_id, Modulator& out) const
{
	std::shared_ptr<ModList const> r = _mods.reader ();
	if (!r) {
		return false;
	}
	for (auto const& m : *r) {
		if (m.id == mod_id) {
			out = m;
			return true;
		}
	}
	return false;
}

float
ModulatorBankProcessor::last_output (uint32_t rt_slot) const
{
	if (rt_slot >= MAX_MODULATORS) {
		return 0.0f;
	}
	return _rt[rt_slot].last_output.load (std::memory_order_relaxed);
}

uint32_t
ModulatorBankProcessor::allocate_rt_slot_unlocked (const ModList& list) const
{
	bool used[MAX_MODULATORS] = { false };
	for (auto const& m : list) {
		if (m.rt_slot < MAX_MODULATORS) {
			used[m.rt_slot] = true;
		}
	}
	for (uint32_t i = 0; i < MAX_MODULATORS; ++i) {
		if (!used[i]) {
			return i;
		}
	}
	return MAX_MODULATORS;
}

void
ModulatorBankProcessor::resolve_target_unlocked (Target& t)
{
	t.plugin_insert.reset ();
	t.control.reset ();
	if (!t.route_control.empty ()) {
		t.control = resolve_route_control (_session, t.target_route_id, t.route_control);
		return;
	}
	std::shared_ptr<PluginInsert> pi = find_plugin_on_session (_session, t.target_route_id, t.processor_id);
	if (!pi) {
		return;
	}
	t.control_id    = resolve_lv2_cid (pi, t.lv2_symbol, t.control_id);
	t.plugin_insert = pi;
	Evoral::Parameter param (PluginAutomation, 0, t.control_id);
	t.control = pi->automation_control (param);
}

bool
ModulatorBankProcessor::add_modulator (Modulator m, Modulator& added_out, std::string& err)
{
	std::lock_guard<std::mutex> lk (_edit_mutex);
	{
		RCUWriter<ModList>       writer (_mods);
		std::shared_ptr<ModList> list = writer.get_copy ();
		if (list->size () >= MAX_MODULATORS) {
			err = string_compose ("Track already has the maximum of %1 modulators", MAX_MODULATORS);
			return false;
		}
		const uint32_t slot = allocate_rt_slot_unlocked (*list);
		if (slot >= MAX_MODULATORS) {
			err = "No free modulator slots";
			return false;
		}
		m.rt_slot = slot;
		if (m.id.empty ()) {
			m.id = string_compose ("mod_%1", _next_mod_seq++);
		}
		if (m.name.empty ()) {
			m.name = string_compose ("%1 %2", type_to_string (m.type), slot + 1);
		}
		for (auto& t : m.targets) {
			resolve_target_unlocked (t);
		}
		_rt[slot].phase      = 0.0;
		_rt[slot].prev_phase = 0.0;
		_rt[slot].env_value  = 0.0f;
		_rt[slot].smooth_val = 0.0f;
		_rt[slot].last_output.store (0.0f, std::memory_order_relaxed);
		list->push_back (m);
		added_out = m;
	}
	_session.set_dirty ();
	return true;
}

bool
ModulatorBankProcessor::update_modulator (const Modulator& m, std::string& err)
{
	std::lock_guard<std::mutex> lk (_edit_mutex);
	bool                        found = false;
	{
		RCUWriter<ModList>       writer (_mods);
		std::shared_ptr<ModList> list = writer.get_copy ();
		for (auto& cur : *list) {
			if (cur.id == m.id) {
				const uint32_t keep_slot = cur.rt_slot;
				const auto     keep_tgts = cur.targets;
				cur                      = m;
				cur.rt_slot              = keep_slot;
				if (cur.targets.empty () && !keep_tgts.empty ()) {
					cur.targets = keep_tgts;
				}
				found = true;
				break;
			}
		}
	}
	if (!found) {
		err = "Modulator not found: " + m.id;
		return false;
	}
	_session.set_dirty ();
	return true;
}

bool
ModulatorBankProcessor::remove_modulator (const std::string& mod_id)
{
	std::lock_guard<std::mutex> lk (_edit_mutex);
	bool                        found = false;
	{
		RCUWriter<ModList>       writer (_mods);
		std::shared_ptr<ModList> list = writer.get_copy ();
		for (auto it = list->begin (); it != list->end (); ++it) {
			if (it->id == mod_id) {
				list->erase (it);
				found = true;
				break;
			}
		}
	}
	if (found) {
		_session.set_dirty ();
	}
	return found;
}

bool
ModulatorBankProcessor::add_target (const std::string& mod_id, Target t, std::string& mapping_id_out, std::string& err)
{
	std::lock_guard<std::mutex> lk (_edit_mutex);
	bool                        found = false;
	{
		RCUWriter<ModList>       writer (_mods);
		std::shared_ptr<ModList> list = writer.get_copy ();
		for (auto& m : *list) {
			if (m.id == mod_id) {
				if (t.id.empty ()) {
					t.id = string_compose ("mm_%1", _next_map_seq++);
				}
				resolve_target_unlocked (t);
				mapping_id_out = t.id;
				m.targets.push_back (t);
				found = true;
				break;
			}
		}
	}
	if (!found) {
		err = "Modulator not found: " + mod_id;
		return false;
	}
	_session.set_dirty ();
	return true;
}

bool
ModulatorBankProcessor::remove_target (const std::string& mod_id, const std::string& mapping_id)
{
	std::lock_guard<std::mutex> lk (_edit_mutex);
	bool                        found = false;
	{
		RCUWriter<ModList>       writer (_mods);
		std::shared_ptr<ModList> list = writer.get_copy ();
		for (auto& m : *list) {
			if (m.id == mod_id) {
				for (auto it = m.targets.begin (); it != m.targets.end (); ++it) {
					if (it->id == mapping_id) {
						m.targets.erase (it);
						found = true;
						break;
					}
				}
				break;
			}
		}
	}
	if (found) {
		_session.set_dirty ();
	}
	return found;
}

void
ModulatorBankProcessor::resolve_targets ()
{
	std::lock_guard<std::mutex> lk (_edit_mutex);
	RCUWriter<ModList>          writer (_mods);
	std::shared_ptr<ModList>    list = writer.get_copy ();
	for (auto& m : *list) {
		for (auto& t : m.targets) {
			resolve_target_unlocked (t);
		}
	}
}

XMLNode&
ModulatorBankProcessor::state () const
{
	XMLNode& node (Processor::state ());
	node.set_property (X_("type"), X_("modulatorbank"));

	std::shared_ptr<ModList const> list = _mods.reader ();
	if (!list) {
		return node;
	}
	for (auto const& m : *list) {
		XMLNode* mn = new XMLNode (X_("Modulator"));
		mn->set_property (X_("id"), m.id);
		mn->set_property (X_("name"), m.name);
		mn->set_property (X_("type"), type_to_string (m.type));
		mn->set_property (X_("enabled"), m.enabled);
		mn->set_property (X_("waveform"), waveform_to_string (m.waveform));
		mn->set_property (X_("sync"), m.sync);
		mn->set_property (X_("rate-hz"), m.rate_hz);
		mn->set_property (X_("sync-beats"), m.sync_beats);
		mn->set_property (X_("phase"), m.phase);
		mn->set_property (X_("depth"), m.depth);
		mn->set_property (X_("offset"), m.offset);
		mn->set_property (X_("smooth"), m.smooth);
		mn->set_property (X_("attack-ms"), m.attack_ms);
		mn->set_property (X_("release-ms"), m.release_ms);
		mn->set_property (X_("gain"), m.gain);
		mn->set_property (X_("sensitivity"), m.sensitivity);
		mn->set_property (X_("peak-mode"), m.peak_mode);

		if (m.type == ModShaper && m.num_points >= 2) {
			std::ostringstream ps;
			ps.imbue (std::locale::classic ());
			ps.precision (6);
			const uint32_t n = std::min (m.num_points, MAX_SHAPER_POINTS);
			for (uint32_t i = 0; i < n; ++i) {
				if (i > 0) {
					ps << ",";
				}
				ps << m.points[i].x << ":" << m.points[i].y;
			}
			mn->set_property (X_("points"), ps.str ());
		}

		for (auto const& t : m.targets) {
			XMLNode* tn = new XMLNode (X_("Target"));
			tn->set_property (X_("id"), t.id);
			tn->set_property (X_("target-route-id"), t.target_route_id.to_s ());
			tn->set_property (X_("processor-id"), t.processor_id.to_s ());
			tn->set_property (X_("control-id"), t.control_id);
			if (!t.route_control.empty ()) {
				tn->set_property (X_("route-control"), t.route_control);
			}
			if (!t.lv2_symbol.empty ()) {
				tn->set_property (X_("symbol"), t.lv2_symbol);
			}
			tn->set_property (X_("min"), t.min_val);
			tn->set_property (X_("max"), t.max_val);
			tn->set_property (X_("depth"), t.depth);
			tn->set_property (X_("bipolar"), t.bipolar);
			mn->add_child_nocopy (*tn);
		}
		node.add_child_nocopy (*mn);
	}
	return node;
}

int
ModulatorBankProcessor::set_state (const XMLNode& node, int version)
{
	if (Processor::set_state (node, version)) {
		return -1;
	}
	std::lock_guard<std::mutex> lk (_edit_mutex);
	RCUWriter<ModList>          writer (_mods);
	std::shared_ptr<ModList>    list = writer.get_copy ();
	list->clear ();

	for (auto const* child : node.children ()) {
		if (child->name () != X_("Modulator") || list->size () >= MAX_MODULATORS) {
			continue;
		}
		Modulator m;
		m.rt_slot = (uint32_t)list->size ();
		child->get_property (X_("id"), m.id);
		child->get_property (X_("name"), m.name);
		std::string type_s;
		if (child->get_property (X_("type"), type_s)) {
			string_to_type (type_s, m.type);
		}
		child->get_property (X_("enabled"), m.enabled);
		std::string wave_s;
		if (child->get_property (X_("waveform"), wave_s)) {
			string_to_waveform (wave_s, m.waveform);
		}
		child->get_property (X_("sync"), m.sync);
		child->get_property (X_("rate-hz"), m.rate_hz);
		child->get_property (X_("sync-beats"), m.sync_beats);
		child->get_property (X_("phase"), m.phase);
		child->get_property (X_("depth"), m.depth);
		child->get_property (X_("offset"), m.offset);
		child->get_property (X_("smooth"), m.smooth);
		child->get_property (X_("attack-ms"), m.attack_ms);
		child->get_property (X_("release-ms"), m.release_ms);
		child->get_property (X_("gain"), m.gain);
		child->get_property (X_("sensitivity"), m.sensitivity);
		child->get_property (X_("peak-mode"), m.peak_mode);

		std::string pts_s;
		if (child->get_property (X_("points"), pts_s) && !pts_s.empty ()) {
			std::vector<ShaperPoint> pts;
			std::istringstream       is (pts_s);
			is.imbue (std::locale::classic ());
			std::string tok;
			while (std::getline (is, tok, ',') && pts.size () < MAX_SHAPER_POINTS) {
				size_t colon = tok.find (':');
				if (colon == std::string::npos) {
					continue;
				}
				float x = (float)std::atof (tok.substr (0, colon).c_str ());
				float y = (float)std::atof (tok.substr (colon + 1).c_str ());
				pts.push_back (ShaperPoint { (float)clamp01 (x), (float)clamp01 (y) });
			}
			if (pts.size () >= 2) {
				std::sort (pts.begin (), pts.end (), [] (ShaperPoint const& a, ShaperPoint const& b) { return a.x < b.x; });
				m.num_points = (uint32_t)pts.size ();
				for (uint32_t i = 0; i < m.num_points; ++i) {
					m.points[i] = pts[i];
				}
			}
		}

		if (m.id.empty ()) {
			m.id = string_compose ("mod_%1", _next_mod_seq++);
		} else if (m.id.rfind ("mod_", 0) == 0) {
			uint32_t n = (uint32_t)std::strtoul (m.id.c_str () + 4, nullptr, 10);
			if (n >= _next_mod_seq) {
				_next_mod_seq = n + 1;
			}
		}

		for (auto const* tn : child->children ()) {
			if (tn->name () != X_("Target")) {
				continue;
			}
			Target t;
			tn->get_property (X_("id"), t.id);
			std::string rid_s, pid_s;
			if (tn->get_property (X_("target-route-id"), rid_s) && !rid_s.empty ()) {
				t.target_route_id = PBD::ID (rid_s);
			}
			if (tn->get_property (X_("processor-id"), pid_s) && !pid_s.empty ()) {
				t.processor_id = PBD::ID (pid_s);
			}
			tn->get_property (X_("control-id"), t.control_id);
			tn->get_property (X_("route-control"), t.route_control);
			tn->get_property (X_("symbol"), t.lv2_symbol);
			tn->get_property (X_("min"), t.min_val);
			tn->get_property (X_("max"), t.max_val);
			tn->get_property (X_("depth"), t.depth);
			tn->get_property (X_("bipolar"), t.bipolar);
			if (t.id.empty ()) {
				t.id = string_compose ("mm_%1", _next_map_seq++);
			} else if (t.id.rfind ("mm_", 0) == 0) {
				uint32_t n = (uint32_t)std::strtoul (t.id.c_str () + 3, nullptr, 10);
				if (n >= _next_map_seq) {
					_next_map_seq = n + 1;
				}
			}
			m.targets.push_back (t);
		}
		list->push_back (m);
	}
	return 0;
}

std::shared_ptr<ModulatorBankProcessor>
ModulatorBankProcessor::find_on_route (std::shared_ptr<Route> const& r)
{
	std::shared_ptr<ModulatorBankProcessor> found;
	if (!r) {
		return found;
	}
	r->foreach_processor ([&found] (std::weak_ptr<Processor> wp) {
		if (found) {
			return;
		}
		if (std::shared_ptr<Processor> p = wp.lock ()) {
			if (std::shared_ptr<ModulatorBankProcessor> mb = std::dynamic_pointer_cast<ModulatorBankProcessor> (p)) {
				found = mb;
			}
		}
	});
	return found;
}

std::shared_ptr<ModulatorBankProcessor>
ModulatorBankProcessor::ensure_on_route (Session& s, std::shared_ptr<Route> const& r)
{
	if (!r) {
		return std::shared_ptr<ModulatorBankProcessor> ();
	}
	if (std::shared_ptr<ModulatorBankProcessor> existing = find_on_route (r)) {
		return existing;
	}
	std::shared_ptr<ModulatorBankProcessor> bank (new ModulatorBankProcessor (s));
	bank->activate ();
	/* Place PreFader (after audio source / instrument so EnvFollower sees real audio!) */
	if (r->add_processor (bank, PreFader, nullptr) != 0) {
		return std::shared_ptr<ModulatorBankProcessor> ();
	}
	return bank;
}

void
ModulatorBankProcessor::resolve_all (Session& s)
{
	std::shared_ptr<RouteList const> routes = s.get_routes ();
	if (!routes) {
		return;
	}
	for (auto const& r : *routes) {
		if (!r) {
			continue;
		}
		if (std::shared_ptr<ModulatorBankProcessor> bank = find_on_route (r)) {
			bank->resolve_targets ();
		}
	}
}
