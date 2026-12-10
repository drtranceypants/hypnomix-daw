/*
 * Copyright (C) 2021-2022 Paul Davis <paul@linuxaudiosystems.com>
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
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#include <algorithm>
#include <iostream>
#include <fstream>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <thread>
#include <vector>

#include <glibmm.h>

#include <rubberband/RubberBandStretcher.h>

#include "pbd/basename.h"
#include "pbd/compose.h"
#include "pbd/event_loop.h"
#include "pbd/failed_constructor.h"
#include "pbd/pthread_utils.h"
#include "pbd/types_convert.h"
#include "pbd/unwind.h"

#include "temporal/tempo.h"
#include "temporal/bbt_time.h"

#include "ardour/amp.h"
#include "ardour/async_midi_port.h"
#include "ardour/audio_track.h"
#include "ardour/audioengine.h"
#include "ardour/audioregion.h"
#include "ardour/auditioner.h"
#include "ardour/audio_buffer.h"
#include "ardour/debug.h"
#include "ardour/import_status.h"
#include "ardour/location.h"
#include "ardour/midi_buffer.h"
#include "ardour/midi_channel_filter.h"
#include "ardour/midi_cursor.h"
#include "ardour/midi_model.h"
#include "ardour/midi_state_tracker.h"
#include "ardour/midi_region.h"
#include "ardour/midi_track.h"
#include "ardour/minibpm.h"
#include "ardour/playlist.h"
#include "ardour/port.h"
#include "ardour/region_factory.h"
#include "ardour/session.h"
#include "ardour/session_object.h"
#include "ardour/sidechain.h"
#include "ardour/source_factory.h"
#include "ardour/smf_source.h"
#include "ardour/sndfilesource.h"
#include "ardour/triggerbox.h"
#include "ardour/types_convert.h"

#include "pbd/i18n.h"

using namespace PBD;
using namespace ARDOUR;
using std::string;
using std::cerr;
using std::endl;

namespace ARDOUR {
	namespace Properties {
		PBD::PropertyDescriptor<bool> running;
		PBD::PropertyDescriptor<bool> legato;
		PBD::PropertyDescriptor<bool> use_follow_length;
		PBD::PropertyDescriptor<Temporal::BBT_Offset> quantization;
		PBD::PropertyDescriptor<Temporal::BBT_Offset> follow_length;
		PBD::PropertyDescriptor<Temporal::BBT_Offset> capture_duration;
		PBD::PropertyDescriptor<Trigger::LaunchStyle> launch_style;
		PBD::PropertyDescriptor<ARDOUR::FollowAction> follow_action0;
		PBD::PropertyDescriptor<ARDOUR::FollowAction> follow_action1;
		PBD::PropertyDescriptor<uint32_t> currently_playing;
		PBD::PropertyDescriptor<uint32_t> queued;
		PBD::PropertyDescriptor<uint32_t> follow_count;
		PBD::PropertyDescriptor<int> follow_action_probability;
		PBD::PropertyDescriptor<float> velocity_effect;
		PBD::PropertyDescriptor<gain_t> gain;
		PBD::PropertyDescriptor<bool> stretchable;
		PBD::PropertyDescriptor<bool> cue_isolated;
		PBD::PropertyDescriptor<bool> allow_patch_changes;
		PBD::PropertyDescriptor<Trigger::StretchMode> stretch_mode;
		PBD::PropertyDescriptor<bool> tempo_meter;  /* only to transmit updates, not storage */
		PBD::PropertyDescriptor<bool> patch_change;  /* only to transmit updates, not storage */
		PBD::PropertyDescriptor<bool> channel_map;  /* only to transmit updates, not storage */
		PBD::PropertyDescriptor<bool> used_channels;  /* only to transmit updates, not storage */
		PBD::PropertyDescriptor<bool> region;  /* only to transmit updates, not storage */
	}
}

PropertyChange
TriggerBox::all_trigger_props()
{
	PropertyChange all;
	all.add(Properties::name);
	all.add(Properties::color);
	all.add(Properties::legato);
	all.add(Properties::use_follow_length);
	all.add(Properties::quantization);
	all.add(Properties::follow_length);
	all.add(Properties::capture_duration);
	all.add(Properties::follow_count);
	all.add(Properties::launch_style);
	all.add(Properties::follow_action0);
	all.add(Properties::follow_action1);
	all.add(Properties::follow_action_probability);
	all.add(Properties::velocity_effect);
	all.add(Properties::gain);
	all.add(Properties::stretchable);
	all.add(Properties::cue_isolated);
	all.add(Properties::allow_patch_changes);
	all.add(Properties::stretch_mode);
	all.add(Properties::tempo_meter);
	all.add(Properties::stretchable);
	all.add(Properties::patch_change);
	all.add(Properties::channel_map);
	all.add(Properties::used_channels);
	all.add(Properties::region);

	return all;
}

std::string
ARDOUR::cue_marker_name (int32_t index)
{
	/* this somewhat weird code structure is intended to allow for easy and
	 * correct translation.
	 */

	using std::string;

	if (index == CueRecord::stop_all) {
		/* this is a reasonable "stop" icon */
		return string (X_(u8"\u25a1"));
	}

	switch (index) {
	case 0: return string (_("A"));
	case 1: return string (_("B"));
	case 2: return string (_("C"));
	case 3: return string (_("D"));
	case 4: return string (_("E"));
	case 5: return string (_("F"));
	case 6: return string (_("G"));
	case 7: return string (_("H"));
	case 8: return string (_("I"));
	case 9: return string (_("J"));
	case 10: return string (_("K"));
	case 11: return string (_("L"));
	case 12: return string (_("M"));
	case 13: return string (_("N"));
	case 14: return string (_("O"));
	case 15: return string (_("P"));
	case 16: return string (_("Q"));
	case 17: return string (_("R"));
	case 18: return string (_("S"));
	case 19: return string (_("T"));
	case 20: return string (_("U"));
	case 21: return string (_("V"));
	case 22: return string (_("W"));
	case 23: return string (_("X"));
	case 24: return string (_("Y"));
	case 25: return string (_("Z"));
	}

	if (index >= 26) {
		return string_compose ("S%1", index + 1);
	}

	return string();
}

FollowAction::FollowAction (std::string const & str)
{
	std::string::size_type colon = str.find_first_of (':');

	if (colon == std::string::npos) {
		throw failed_constructor ();
	}

	type = FollowAction::Type (string_2_enum (str.substr (0, colon), type));

	/* We use the ullong representation of the bitset (64-bit safe on Windows LLP64).
	*/
	unsigned long long ul = 0;
	std::stringstream ss (str.substr (colon+1));
	ss >> ul;
	if (!ss) {
		throw failed_constructor();
	}
	targets = Targets (ul);
}

std::string
FollowAction::to_string () const
{
	/* We use the ullong representation of the bitset (64-bit safe on Windows LLP64).
	*/
	return string_compose ("%1:%2", enum_2_string (type), targets.to_ullong());
}


Trigger * const Trigger::MagicClearPointerValue = reinterpret_cast<Trigger*> (static_cast<uintptr_t>(0xfeedface));
PBD::Signal<void(PropertyChange,Trigger*)> Trigger::TriggerPropertyChange;
PBD::Signal<void(Trigger const *)> Trigger::TriggerArmChanged;

Trigger::Trigger (uint32_t n, TriggerBox& b)
	: _launch_style (Properties::launch_style, OneShot)
	, _follow_action0 (Properties::follow_action0, FollowAction (FollowAction::Again))
	, _follow_action1 (Properties::follow_action1, FollowAction (FollowAction::Stop))
	, _follow_action_probability (Properties::follow_action_probability, 0)
	, _follow_count (Properties::follow_count, 1)
	, _quantization (Properties::quantization, Temporal::BBT_Offset (1, 0, 0))
	, _follow_length (Properties::follow_length, Temporal::BBT_Offset (1, 0, 0))
	, _capture_duration (Properties::capture_duration, Temporal::BBT_Offset (1, 0, 0))
	, _use_follow_length (Properties::use_follow_length, false)
	, _legato (Properties::legato, false)
	, _gain (Properties::gain, 1.0)
	, _velocity_effect (Properties::velocity_effect, 0.)
	, _stretchable (Properties::stretchable, true)
	, _cue_isolated (Properties::cue_isolated, false)
	, _allow_patch_changes (Properties::allow_patch_changes, true)
	, _stretch_mode (Properties::stretch_mode, Trigger::Crisp)
	, _name (Properties::name, "")
	, _color (Properties::color, 0xBEBEBEFF)
	, _semitones (0)
	, _cents (0.0)
	, _loop_start (-1.0)
	, _loop_end (-1.0)
	, process_index (0)
	, final_process_index (0)
	, _box (b)
	, _state (Stopped)
	, _playout (false)
	, _bang (0)
	, _unbang (0)
	, _index (n)
	, _loop_cnt (0)
	, _ui (0)
	, _explicitly_stopped (false)
	, _scene_switch (false)
	, _pending_velocity_gain (1.0)
	, _velocity_gain (1.0)
	, _cue_launched (false)
	, _armed (false)
	, _used_channels (Evoral::SMF::UsedChannels())
	, _estimated_tempo (0.)
	, _segment_tempo (0.)
	, _beatcnt (0.)
	, _meter (4, 4)
	, expected_end_sample (0)
	, _pending (nullptr)
	, last_property_generation (0)
	, pending_swap (nullptr)
	, old_pending_swap (nullptr)
{
	add_property (_launch_style);
	add_property (_follow_action0);
	add_property (_follow_action1);
	add_property (_follow_action_probability);
	add_property (_follow_count);
	add_property (_quantization);
	add_property (_follow_length);
	add_property (_capture_duration);
	add_property (_use_follow_length);
	add_property (_legato);
	add_property (_name);
	add_property (_gain);
	add_property (_velocity_effect);
	add_property (_stretchable);
	add_property (_allow_patch_changes);
	add_property (_cue_isolated);
	add_property (_color);
	add_property (_stretch_mode);

	copy_to_ui_state ();
}

std::shared_ptr<TriggerBox>
Trigger::boxptr() const
{
	return _box.shared_from_this();
}

void
Trigger::request_trigger_delete (Trigger* t)
{
	if (!t) {
		return;
	}
	/* Hypnomix: during Session::destroy() the engine and butler are gone,
	 * so handing delete to TriggerBox::worker would run ~Trigger() ->
	 * ~Region() asynchronously while Session::destroy() iterates sources
	 * and emits Source::DropReferences -> Region::source_deleted() ->
	 * Region::drop_sources() (race on destroyed
	 * Region::_source_deleted_connections mutex -> std::system_error
	 * EINVAL -> std::terminate in ~Session). Delete synchronously on the
	 * teardown thread while TriggerBox and Session are still intact.
	 */
	if (!TriggerBox::worker || t->box ().session ().deletion_in_progress ()) {
		delete t;
		return;
	}
	TriggerBox::worker->request_delete_trigger (t);
}

void
Trigger::_arm (Temporal::BBT_Offset const & duration)
{
	Track* trk = static_cast<Track*> (_box.owner());

	if (trk->rec_enable_control()->get_value()) {
		/* Cannot arm slots for recording if track is rec-enabled,
		   since that creates ambiguity about what the track is doing
		   during a process callback
		*/
		return;
	}

	if (_box.record_enabled() == Recording) {
		return;
	}

	/* trigger arming is mutually exclusive within a given TriggerBox */

	_box.disarm_all ();

	int chns;

	if (trk->data_type() == DataType::AUDIO) {
		chns = dynamic_cast<AudioTrack*> (trk)->input()->n_ports().n_audio();
	} else {
		chns = 0;
	}

	_box.arm_from_another_thread (*this, _box.session().transport_sample(), chns, duration);

	if (!_armed) {
		_armed = true;
		ArmChanged(); /* EMIT SIGNAL */
		TriggerArmChanged (this); /* EMIT SIGNAL */
	}
}

void
Trigger::disarm ()
{
	if (_armed) {
		std::cerr << "slot disarmed\n";
		_armed = false;
		// _box.disarm ();
		ArmChanged(); /* EMIT SIGNAL */
		TriggerArmChanged (this);
	}
}

void
Trigger::get_ui_state (Trigger::UIState &state) const
{
	/* this is used for operations like d&d when we want to query the current state */
	/* you can't return ui_state here because that struct is used to queue properties that are being input *to* the trigger */
	/* TODO: rename our member variable ui_state to _queued_ui_state or similar @paul ? */
	state.launch_style = _launch_style;
	state.follow_action0 = _follow_action0;
	state.follow_action1 = _follow_action1;
	state.follow_action_probability = _follow_action_probability;
	state.follow_count = _follow_count;
	state.quantization = _quantization;
	state.follow_length = _follow_length;
	state.capture_duration = _capture_duration;
	state.use_follow_length = _use_follow_length;
	state.legato = _legato;
	state.gain = _gain;
	state.velocity_effect = _velocity_effect;
	state.stretchable = _stretchable;
	state.allow_patch_changes = _allow_patch_changes;
	state.cue_isolated = _cue_isolated;
	state.stretch_mode = _stretch_mode;

	state.name = _name;
	state.color = _color;

	state.used_channels = used_channels();
	for (int i = 0; i<16; i++) {
		if (_patch_change[i].is_set()) {
			state.patch_change[i] = _patch_change[i];
		}
	}

	/* tempo is currently not a property */
	state.tempo = segment_tempo();
}

static inline unsigned int
ui_state_write_begin (std::atomic<unsigned int>& gen)
{
	unsigned int g = gen.load (std::memory_order_relaxed);
	for (;;) {
		g &= ~1u;
		if (gen.compare_exchange_weak (g, g + 1u, std::memory_order_acq_rel, std::memory_order_relaxed)) {
			return g + 1u;
		}
	}
}

static inline void
ui_state_write_end (std::atomic<unsigned int>& gen, unsigned int odd_g)
{
	gen.store (odd_g + 1u, std::memory_order_release);
}

void
Trigger::set_ui_state (Trigger::UIState &state)
{
	const unsigned int odd_g = ui_state_write_begin (ui_state.generation);
	ui_state = state;
	ui_state_write_end (ui_state.generation, odd_g);

	/* tempo is currently outside the scope of ui_state */
	if (state.tempo > 0) {
		set_segment_tempo(state.tempo);
	}
}

void
Trigger::update_properties ()
{
	/* Don't update unless there is evidence of a change */

	unsigned int g;

	while ((g = ui_state.generation.load (std::memory_order_acquire)) != last_property_generation) {
		if (g & 1u) {
			continue;
		}

		StretchMode old_stretch = _stretch_mode;

		_launch_style = ui_state.launch_style;
		_follow_action0 = ui_state.follow_action0;
		_follow_action1 = ui_state.follow_action1;
		_follow_action_probability = ui_state.follow_action_probability;
		_follow_count = ui_state.follow_count;
		_quantization = ui_state.quantization;
		_follow_length = ui_state.follow_length;
		_capture_duration = ui_state.capture_duration;
		_use_follow_length = ui_state.use_follow_length;
		_legato = ui_state.legato;
		_gain = ui_state.gain;
		_velocity_effect = ui_state.velocity_effect;
		_stretchable = ui_state.stretchable;
		_allow_patch_changes = ui_state.allow_patch_changes;
		_cue_isolated = ui_state.cue_isolated;
		_stretch_mode = ui_state.stretch_mode;
		_color = ui_state.color;

		/* @paul: is this safe to do here ?*/
		/* the UI only allows changing stretch_mode when the clip is stopped,
		 * and you can't d+d or create a new clip while it's playing, so I think it's OK */
		if (_stretch_mode != old_stretch) {
			setup_stretcher ();
		}

		/* during construction of a new trigger, the ui_state.name is initialized and queued
		 *   ...but in the interim, we have likely been assigned a name in a separate thread (importing the region)
		 *   ...so don't overwrite our name if ui_state.name is empty
		 */
		if (ui_state.name != "" ) {
			_name = ui_state.name;
		}

		_used_channels = ui_state.used_channels;

		for (int chan = 0; chan<16; chan++) {
			if (ui_state.patch_change[chan].is_set()) {
				_patch_change[chan] = ui_state.patch_change[chan];
			}
		}

		std::atomic_thread_fence (std::memory_order_acquire);
		if (ui_state.generation.load (std::memory_order_relaxed) != g) {
			continue;
		}
		last_property_generation = g;
	}

	/* we get here when we were able to copy the entire set of properties
	 * without the ui_state.generation value changing during the copy, or
	 * when no update appeared to be required.
	 */
}

void
Trigger::copy_to_ui_state ()
{
	/* usable only at object creation */

	const unsigned int odd_g = ui_state_write_begin (ui_state.generation);
	ui_state.launch_style = _launch_style;
	ui_state.follow_action0 = _follow_action0;
	ui_state.follow_action1 = _follow_action1;
	ui_state.follow_action_probability = _follow_action_probability;
	ui_state.follow_count = _follow_count;
	ui_state.quantization = _quantization;
	ui_state.follow_length = _follow_length;
	ui_state.capture_duration = _capture_duration;
	ui_state.use_follow_length = _use_follow_length;
	ui_state.legato = _legato;
	ui_state.gain = _gain;
	ui_state.velocity_effect = _velocity_effect;
	ui_state.stretchable = _stretchable;
	ui_state.cue_isolated = _cue_isolated;
	ui_state.allow_patch_changes = _allow_patch_changes;
	ui_state.stretch_mode = _stretch_mode;
	ui_state.name = _name;
	ui_state.color = _color;

	ui_state.used_channels = _used_channels;
	for (int i = 0; i<16; i++) {
		if (_patch_change[i].is_set()) {
			ui_state.patch_change[i] = _patch_change[i];
		}
	}
	ui_state_write_end (ui_state.generation, odd_g);
}

void
Trigger::send_property_change (PropertyChange pc)
{
	if (_box.fast_forwarding()) {
		return;
	}

	PropertyChanged (pc);
	/* emit static signal for global observers */
	TriggerPropertyChange (pc, this);
}

void
Trigger::set_pending (Trigger* t)
{
	Trigger* old = _pending.exchange (t);
	if (old && old != MagicClearPointerValue) {
		/* new pending trigger set before existing pending trigger was used */
		delete old;
	}
}

Trigger*
Trigger::swap_pending (Trigger* t)
{
	return _pending.exchange (t);
}

bool
Trigger::will_not_follow () const
{
	return (_follow_action0.val().type == FollowAction::None && _follow_action_probability == 0) ||
		(_follow_action0.val().type == FollowAction::None && _follow_action1.val().type == FollowAction::None);
}

#define TRIGGER_UI_SET(name,type) \
void \
Trigger::set_ ## name (type val) \
{ \
	const unsigned int odd_g = ui_state_write_begin (ui_state.generation); \
	ui_state.name = val; \
	ui_state_write_end (ui_state.generation, odd_g); \
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("trigger %1 property& cas-set: %2 gen %3\n", index(), _ ## name.property_name(), ui_state.generation.load())); \
	send_property_change (Properties::name); /* EMIT SIGNAL */ \
	_box.session().set_dirty (); \
} \
type \
Trigger::name () const \
{ \
	unsigned int g; \
	type val; \
	do { \
		do { \
			g = ui_state.generation.load (std::memory_order_acquire); \
		} while (g & 1u); \
		val = ui_state.name; \
		std::atomic_thread_fence (std::memory_order_acquire); \
	} while (ui_state.generation.load (std::memory_order_relaxed) != g); \
	return val; \
}

#define TRIGGER_UI_SET_CONST_REF(name,type) \
void \
Trigger::set_ ## name (type const & val) \
{ \
	const unsigned int odd_g = ui_state_write_begin (ui_state.generation); \
	ui_state.name = val; \
	ui_state_write_end (ui_state.generation, odd_g); \
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("trigger %1 property& cas-set: %2 gen %3\n", index(), _ ## name.property_name(), ui_state.generation.load())); \
	send_property_change (Properties::name); /* EMIT SIGNAL */ \
	_box.session().set_dirty (); \
} \
type \
Trigger::name () const \
{ \
	unsigned int g; \
	type val; \
	do { \
		do { \
			g = ui_state.generation.load (std::memory_order_acquire); \
		} while (g & 1u); \
		val = ui_state.name; \
		std::atomic_thread_fence (std::memory_order_acquire); \
	} while (ui_state.generation.load (std::memory_order_relaxed) != g); \
	return val; \
}

/* these params are central to the triggerbox behavior and must only be applied at ::retrigger() via ::update_properties()  */
TRIGGER_UI_SET (cue_isolated,bool)
TRIGGER_UI_SET (stretchable, bool)
TRIGGER_UI_SET (velocity_effect, float)
TRIGGER_UI_SET (follow_count, uint32_t)
TRIGGER_UI_SET_CONST_REF (follow_action0, FollowAction)
TRIGGER_UI_SET_CONST_REF (follow_action1, FollowAction)
TRIGGER_UI_SET (launch_style, Trigger::LaunchStyle)
TRIGGER_UI_SET_CONST_REF (follow_length, Temporal::BBT_Offset)
TRIGGER_UI_SET_CONST_REF (capture_duration, Temporal::BBT_Offset)
TRIGGER_UI_SET (use_follow_length, bool)
TRIGGER_UI_SET (legato, bool)
TRIGGER_UI_SET (follow_action_probability, int)
TRIGGER_UI_SET_CONST_REF (quantization, Temporal::BBT_Offset)

void
Trigger::set_semitones (int st)
{
	st = std::max (-48, std::min (48, st));
	if (_semitones.exchange (st, std::memory_order_relaxed) != st) {
		_box.session ().set_dirty ();
	}
}

void
Trigger::set_cents (double c)
{
	if (!std::isfinite (c)) c = 0.0;
	c = std::max (-50.0, std::min (50.0, c));
	if (_cents.exchange (c, std::memory_order_relaxed) != c) {
		_box.session ().set_dirty ();
	}
}

void
Trigger::set_loop_start (double beats)
{
	if (!std::isfinite (beats) || beats < 0.0) {
		beats = -1.0;
	}
	if (_loop_start.exchange (beats, std::memory_order_relaxed) != beats) {
		_box.session ().set_dirty ();
	}
}

void
Trigger::set_loop_end (double beats)
{
	if (!std::isfinite (beats) || beats <= 0.0) {
		beats = -1.0;
	}
	if (_loop_end.exchange (beats, std::memory_order_relaxed) != beats) {
		_box.session ().set_dirty ();
	}
}

#define TRIGGER_DIRECT_SET(name,type) \
void \
Trigger::set_ ## name (type val) \
{ \
	if (_ ## name == val) { return; } \
	_ ## name = val; \
	const unsigned int odd_g = ui_state_write_begin (ui_state.generation); \
	ui_state.name = val; \
	ui_state_write_end (ui_state.generation, odd_g); \
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("trigger %1 property& cas-set: %2 gen %3\n", index(), _ ## name.property_name(), ui_state.generation.load())); \
	send_property_change (Properties::name); /* EMIT SIGNAL */ \
	_box.session().set_dirty (); \
} \
type \
Trigger::name () const \
{ \
	return _ ## name; \
}

#define TRIGGER_DIRECT_SET_CONST_REF(name,type) \
void \
Trigger::set_ ## name (type const & val) \
{ \
	if (_ ## name == val) { return; } \
	_ ## name = val; \
	const unsigned int odd_g = ui_state_write_begin (ui_state.generation); \
	ui_state.name = val; \
	ui_state_write_end (ui_state.generation, odd_g); \
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("trigger %1 property& cas-set: %2 gen %3\n", index(), _ ## name.property_name(), ui_state.generation.load())); \
	send_property_change (Properties::name); /* EMIT SIGNAL */ \
	_box.session().set_dirty (); \
} \
type \
Trigger::name () const \
{ \
	return _ ## name; \
}

/* these params can take effect outside the scope of ::retrigger
 * BUT they still need to set the ui_state variables as well as the associated member variable
 * otherwise an incoming ui_state change will overwrite your changes
 * */
TRIGGER_DIRECT_SET_CONST_REF (name, std::string)
TRIGGER_DIRECT_SET (color, color_t)
TRIGGER_DIRECT_SET (gain, gain_t)
TRIGGER_DIRECT_SET (allow_patch_changes, bool)
/* patch_change[] is implemented manually but it needs to operate the same as above */

void
Trigger::set_ui (void* p)
{
	_ui = p;
}

void
Trigger::set_scene_switch (bool yn)
{
	_scene_switch = yn;
}

void
Trigger::bang (float velocity)
{
	if (!_region) {
		return;
	}
	_box.supersede_back_to_arrangement ();
	_pending_velocity_gain = velocity;
	_bang.fetch_add (1);
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("bang on %1\n", _index));
}

void
Trigger::unbang ()
{
	if (!_region) {
		return;
	}
	_unbang.fetch_add (1);
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("un-bang on %1\n", _index));
}

XMLNode&
Trigger::get_state () const
{
	XMLNode* node = new XMLNode (X_("Trigger"));

	/* XXX possible locking problems here if trigger is active, because
	 * properties could be overwritten
	 */

	for (auto const & [id,prop] : *_properties) {
		prop->get_value (*node);
	}

	/* Hypnomix: ensure latest ui_state values are persisted even if session_save
	 * runs before the next RT cycle copies ui_state into the member properties. */
	node->set_property (_launch_style.property_name (), launch_style ());
	node->set_property (_follow_action0.property_name (), follow_action0 ().to_string ());
	node->set_property (_follow_action1.property_name (), follow_action1 ().to_string ());
	node->set_property (_follow_action_probability.property_name (), follow_action_probability ());
	node->set_property (_follow_count.property_name (), follow_count ());
	node->set_property (_quantization.property_name (), quantization ());
	node->set_property (_follow_length.property_name (), follow_length ());
	node->set_property (_capture_duration.property_name (), capture_duration ());
	node->set_property (_use_follow_length.property_name (), use_follow_length ());
	node->set_property (_legato.property_name (), legato ());
	node->set_property (_velocity_effect.property_name (), velocity_effect ());
	node->set_property (_stretchable.property_name (), stretchable ());
	node->set_property (_cue_isolated.property_name (), cue_isolated ());

	node->set_property (X_("index"), _index);

	node->set_property (X_("segment-tempo"), _segment_tempo);

	if (_semitones.load (std::memory_order_relaxed) != 0) {
		node->set_property (X_("semitones"), _semitones.load (std::memory_order_relaxed));
	}
	if (std::fabs (_cents.load (std::memory_order_relaxed)) > 1e-6) {
		node->set_property (X_("cents"), _cents.load (std::memory_order_relaxed));
	}
	if (_loop_start.load (std::memory_order_relaxed) >= 0.0) {
		node->set_property (X_("loop-start"), _loop_start.load (std::memory_order_relaxed));
	}
	if (_loop_end.load (std::memory_order_relaxed) > 0.0) {
		node->set_property (X_("loop-end"), _loop_end.load (std::memory_order_relaxed));
	}

	if (_region) {
		node->set_property (X_("region"), _region->id());
	}

	return *node;
}

int
Trigger::set_state (const XMLNode& node, int version)
{
	/* Set region first since set_region_in_worker_thread() will set some
	   values that may/will need to be overridden by XML
	*/

	PBD::ID rid;

	node.get_property (X_("region"), rid);

	std::shared_ptr<Region> r = RegionFactory::region_by_id (rid);

	if (r) {
		set_region (r, false);  //this results in a call to estimate_tempo()
	}

	double tempo;
	if (node.get_property (X_("segment-tempo"), tempo)) {
		/* this is the user-selected tempo which overrides estimated_tempo */
		set_segment_tempo(tempo);
	}

	node.get_property (X_("index"), _index);
	set_values (node);

	{
		int st = 0;
		if (node.get_property (X_("semitones"), st)) {
			_semitones.store (std::max (-48, std::min (48, st)), std::memory_order_relaxed);
		}
		double c = 0.0;
		if (node.get_property (X_("cents"), c) && std::isfinite (c)) {
			_cents.store (std::max (-50.0, std::min (50.0, c)), std::memory_order_relaxed);
		}
		double ls = -1.0;
		if (node.get_property (X_("loop-start"), ls) && std::isfinite (ls) && ls >= 0.0) {
			_loop_start.store (ls, std::memory_order_relaxed);
		}
		double le = -1.0;
		if (node.get_property (X_("loop-end"), le) && std::isfinite (le) && le > 0.0) {
			_loop_end.store (le, std::memory_order_relaxed);
		}
	}

	return 0;
}

bool
Trigger::internal_use_follow_length () const
{
	return (_follow_action0.val().type != FollowAction::None) && _use_follow_length;
}

void
Trigger::set_region (std::shared_ptr<Region> r, bool use_thread)
{
	/* Called from (G)UI thread */

	if (!r) {
		TriggerPtr cp (_box.currently_playing());
		if (!cp || cp.get() != this) {
			set_region_in_worker_thread (r);
			/* Hypnomix: this clear bypasses maybe_swap_pending(), so
			 * _active_slots would keep counting the slot and the track
			 * would stay silent in the Arrangement until reload.
			 */
			_box.request_slot_recount ();
		} else {
			/* clear operation, no need to talk to the worker thread */
			set_pending (Trigger::MagicClearPointerValue);
			request_stop ();
		}
	} else if (use_thread) {
		/* load data, do analysis in another thread */
		TriggerBox::worker->set_region (_box, index(), r);
	} else {
		/* despite the name, this runs in the current thread. The name
		   comes from the fact that this is normally called from a worker
		   thread. It executes in thread it was called in.
		*/
		set_region_in_worker_thread (r);
	}
}

void
Trigger::set_region_internal (std::shared_ptr<Region> r)
{
	region_connection.disconnect ();

	/* No whole file regions in the triggerbox, just like we do not allow
	 * them in playlists either.
	 */

	if (r && r->whole_file ()) {
		_region = RegionFactory::create (r, r->derive_properties ());
	} else {
		_region = r;
	}

	if (!_region) {
		set_name ("");
	}

	if (_region) {
		_region->PropertyChanged.connect_same_thread (region_connection, std::bind (&Trigger::region_property_change, this, _1));
	}
}

void
Trigger::region_property_change (PropertyChange const & what_changed)
{
	if (!_region) {
		return;
	}

	if (what_changed.contains (Properties::start) || what_changed.contains (Properties::length)) {
		bounds_changed (_region->start(), _region->start() + _region->length(), _region->length());
	}
}

void
Trigger::bounds_changed (Temporal::timepos_t const & start, Temporal::timepos_t const & end, Temporal::timecnt_t const & len)
{
	PendingSwap* pending = pending_factory();
	assert (pending);

	pending->play_start = start;
	pending->play_end = end;
	pending->loop_start = pending->play_start;
	pending->loop_end = pending->play_end;
	pending->length = len;

	load_pending_data (*pending);

	/* And set it. RT thread will find this and do what needs to be done */

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 pushed pending swap @ %3 for bounds change\n", _box.order(), index(), pending));
	pending_swap.store (pending);

	/* Clean up a previous RT midi buffer swap (if there is one) */

	PendingSwap* old = old_pending_swap.exchange (nullptr);

	if (old) {
		delete old;
	}
}

timepos_t
Trigger::current_pos() const
{
	return timepos_t (process_index);
}

double
Trigger::position_as_fraction () const
{
	if (!active() || final_process_index <= 0) {
		return 0.0;
	}

	const double f = process_index / (double) final_process_index;
	if (f < 0.0) {
		return 0.0;
	}
	if (f > 1.0) {
		return 1.0;
	}
	return f;
}

void
Trigger::retrigger ()
{
	process_index = 0;
	_playout = false;
}

void
Trigger::request_stop ()
{
	_requests.stop = true;
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 asked to stop\n", name()));
}

void
Trigger::startup (BufferSet& bufs, pframes_t dest_offset, Temporal::BBT_Offset const & start_quantization)
{
	/* This is just a non-virtual wrapper with a default parameter that calls _startup() */
	_startup (bufs, dest_offset, start_quantization);
}

void
Trigger::startup_from_ffwd (BufferSet& bufs, uint32_t loop_cnt)
{
	update_properties ();
	_startup (bufs, 0, _quantization);
	_loop_cnt = loop_cnt;
	_cue_launched = true;
	/* if we just fast-forwarded, any pending stop request is irrelevant */
	_requests.stop = false;
}

void
Trigger::_startup (BufferSet& bufs, pframes_t dest_offset, Temporal::BBT_Offset const & start_quantization)
{
	/* Hypnomix: sync ui_state before copying _quantization into _start_quantization
	 * so cue_set_props immediately followed by cue_launch uses the new quantization. */
	update_properties ();

	_state = WaitingToStart;
	_playout = false;
	_loop_cnt = 0;
	_velocity_gain = _pending_velocity_gain;
	_explicitly_stopped = false;

	if (start_quantization == Temporal::BBT_Offset()) {
		/* negative quantization means "do not quantize */
		_start_quantization = Temporal::BBT_Offset (-1, 0, 0);
	} else {
		_start_quantization = _quantization;
	}

	retrigger ();

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 starts up\n", name()));
	send_property_change (ARDOUR::Properties::running);
}

void
Trigger::shutdown_from_fwd ()
{
	if (_state == Stopped) {
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 [%3] already stopped\n", _box.order(), index(), name()));
		return;
	}
	_state = Stopped;
	_playout = false;
	_loop_cnt = 0;
	_cue_launched = false;
	_pending_velocity_gain = _velocity_gain = 1.0;
	_scene_switch = false;
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 [%3] shuts down\n", _box.order(), index(), name()));
	send_property_change (ARDOUR::Properties::running);
}

void
Trigger::shutdown (BufferSet& /*bufs*/, pframes_t /*dest_offset*/)
{
	shutdown_from_fwd ();
}

void
Trigger::jump_start()
{
	/* this is used when we start a new trigger in legato mode. We do not
	   wait for quantization.
	*/
	_state = Running;
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 jump_start() requested state %2\n", index(), enum_2_string (_state)));
	send_property_change (ARDOUR::Properties::running);
}

void
Trigger::jump_start_at (samplepos_t /*at_sample*/)
{
	jump_start ();
}

void
Trigger::jump_stop (BufferSet& bufs, pframes_t dest_offset)
{
	/* this is used when we start a new trigger in legato mode. We do not
	   wait for quantization.
	*/
	shutdown (bufs, dest_offset);
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 jump_stop() requested state %2\n", index(), enum_2_string (_state)));
	send_property_change (ARDOUR::Properties::running);
}

void
Trigger::begin_stop (bool explicit_stop)
{
	if (_state == Stopped) {
		return;  /* nothing to do */
	}

	/* this is used when we start a tell a currently playing trigger to
	   stop, but wait for quantization first.
	*/
	_state = WaitingToStop;
	_explicitly_stopped = explicit_stop;
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 begin_stop() explicit %2 requested state %3\n", index(), _explicitly_stopped, enum_2_string (_state)));
	send_property_change (ARDOUR::Properties::running);
}

void
Trigger::stop_quantized ()
{
	begin_stop(true);
}

void
Trigger::begin_switch (TriggerPtr nxt)
{
	/* this is used when we start a tell a currently playing trigger to
	   stop, but wait for quantization first.
	*/
	_state = WaitingToSwitch;
	_explicitly_stopped = true;
	_nxt_quantization = nxt->quantization ();
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 begin_switch() requested state %2\n", index(), enum_2_string (_state)));
	send_property_change (ARDOUR::Properties::running);
}

void
Trigger::process_state_requests (BufferSet& bufs, pframes_t dest_offset)
{
	bool stop = _requests.stop.exchange (false);

	if (stop) {

		/* This is for an immediate stop, not a quantized one */

		if (_state != Stopped) {
			shutdown (bufs, dest_offset);
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 immediate stop implemented\n", name()));
		}

		/* Don't process bang/unbang requests since we're stopping */

		_bang = 0;
		_unbang = 0;

		return;
	}

	/* now check bangs/unbangs */

	int x;

	while ((x = _bang.load ())) {

		_bang.fetch_sub (1);

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 handling bang with state = %2\n", index(), enum_2_string (_state)));

		switch (_state) {
		case Running:
			switch (launch_style()) {
			case OneShot:
				/* do nothing, just let it keep playing */
				break;
			case ReTrigger:
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 oneshot %2 => %3\n", index(), enum_2_string (Running), enum_2_string (WaitingForRetrigger)));
				_state = WaitingForRetrigger;
				send_property_change (ARDOUR::Properties::running);
				break;
			case Toggle:
				stop_quantized ();
				break;
			case Gate:
			case Repeat:
				if (_box.active_scene() >= 0) {
#ifndef NDEBUG
					std::cerr << "should not happen, cue launching but launch_style() said " << enum_2_string (launch_style()) << std::endl;
#endif
				} else {
					DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 %2 gate/repeat => %3\n", index(), enum_2_string (Running), enum_2_string (WaitingToStop)));
					stop_quantized ();
				}
			}
			break;

		case Stopped:
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 %2 stopped => %3\n", index(), enum_2_string (Stopped), enum_2_string (WaitingToStart)));
			_box.queue_explict (index());
			_cue_launched = (_box.active_scene() >= 0);
			break;

		case WaitingToStart:
		case WaitingToStop:
		case WaitingToSwitch:
		case WaitingForRetrigger:
		case Stopping:
			break;
		}
	}

	while ((x = _unbang.load ())) {

		_unbang.fetch_sub (1);

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 unbanged\n", index()));

		switch (_state) {
		case Running:
		case WaitingToStart:
			switch (launch_style()) {
			case OneShot:
			case ReTrigger:
			case Toggle:
				/* unbang does nothing, just let it keep playing */
				break;
			case Gate:
				shutdown (bufs, dest_offset); /* stop immediately on release */
				break;
			case Repeat:
				if (_state == WaitingToStart) {
					shutdown (bufs, dest_offset); /* cancel before quantized start */
				} else {
					stop_quantized ();
				}
				break;
			}
			break;

		case Stopped:
			if (launch_style() == Gate || launch_style() == Repeat) {
				_box.cancel_queued (index());
			}
			break;
		case Stopping: /* theoretically not possible */
		case WaitingToStop:
		case WaitingToSwitch:
		case WaitingForRetrigger:
			/* do nothing */
			break;
		}
	}
}

Temporal::BBT_Argument
Trigger::compute_start (Temporal::TempoMap::SharedPtr const & tmap, samplepos_t start, samplepos_t end, Temporal::BBT_Offset const & q, samplepos_t& start_samples, bool& will_start)
{
	Temporal::Beats start_beats (tmap->quarters_at (timepos_t (start)));
	Temporal::Beats end_beats (tmap->quarters_at (timepos_t (end)));

	Temporal::BBT_Argument t_bbt;
	Temporal::Beats t_beats;

	if (!compute_quantized_transition (start, start_beats, end_beats, t_bbt, t_beats, start_samples, tmap, q)) {
		will_start = false;
		return Temporal::BBT_Argument ();
	}

	will_start = true;
	return t_bbt;
}

bool
Trigger::compute_quantized_transition (samplepos_t start_sample, Temporal::Beats const & start_beats, Temporal::Beats const & end_beats,
                                       Temporal::BBT_Argument& t_bbt, Temporal::Beats& t_beats, samplepos_t& t_samples,
                                       Temporal::TempoMap::SharedPtr const & tmap, Temporal::BBT_Offset const & q, Temporal::Beats const & offset)
{
	const Temporal::BBT_Offset eff_q = TriggerBox::resolve_quantization (q);

	/* Given the value of @p start, determine, based on the
	 * quantization, the next time for a transition.
	 */

	Temporal::BBT_Argument possible_bbt;
	Temporal::Beats possible_beats;
	samplepos_t possible_samples;

	if (eff_q < Temporal::BBT_Offset (0, 0, 0) || (eff_q.bars == 0 && eff_q.beats == 0 && eff_q.ticks == 0)) {

		/* negative or zero quantization == do not quantize */

		possible_samples = start_sample;
		possible_beats = start_beats;
		possible_bbt = tmap->bbt_at (possible_beats);

	} else if (eff_q.bars == 0) {

		possible_beats = start_beats.round_up_to_multiple (Temporal::Beats (eff_q.beats, eff_q.ticks)) + offset;
		possible_bbt = tmap->bbt_at (possible_beats);
		possible_samples = tmap->sample_at (possible_beats);

	} else {

		timepos_t start (start_sample);
		Temporal::Beats qb = tmap->meter_at (start).to_quarters (eff_q); /* Quantization as beats */

		/* The quantizing code always rounds up, If the start position
		 * is on a quantize point, we shouldn't do that
		 */

		possible_beats = tmap->quarters_at (start);
		if (possible_beats % qb != Temporal::Beats()) {
			possible_beats = ((tmap->quarters_at (start) + (qb/2)) / qb) * qb;
		}
		possible_beats += offset;
		possible_bbt = tmap->bbt_at (possible_beats);
		possible_samples = tmap->sample_at (possible_beats);
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%6/%1 quantized with %5 and offset %9 transition at %2, sb %3 eb %4 (would be %7 aka %8)\n", index(), possible_samples, start_beats, end_beats, eff_q, _box.order(), possible_bbt, possible_beats, offset));

	/* See if this time falls within the range of time given to us */

	if (possible_beats < start_beats || possible_beats > end_beats) {
		/* transition time not reached */
		return false;
	}

	t_bbt = possible_bbt;
	t_beats = possible_beats;
	t_samples = possible_samples;

	return true;
}

bool
Trigger::compute_next_transition (samplepos_t start_sample, Temporal::Beats const & start, Temporal::Beats const & end, pframes_t /*nframes*/,
                                  Temporal::BBT_Argument& t_bbt, Temporal::Beats& t_beats, samplepos_t& t_samples,
                                  Temporal::TempoMap::SharedPtr const & tmap)
{
	using namespace Temporal;

	/* In these states, we are not waiting for a transition */

	if (_state == Stopped || _state == Running || _state == Stopping) {
		/* no transition */
		return false;
	}

	BBT_Offset q (TriggerBox::resolve_quantization (_start_quantization));

	/* Clips stop on the Global Quantize setting (like Ableton Live). */
	if (_state == WaitingToStop) {

		q = TriggerBox::global_quantization ();

	} else if (_state == WaitingToSwitch) {

		q = TriggerBox::resolve_quantization (_nxt_quantization);

	}

	return compute_quantized_transition (start_sample, start, end, t_bbt, t_beats, t_samples, tmap, q);
}

void
Trigger::maybe_compute_next_transition (samplepos_t start_sample, Temporal::Beats const & start, Temporal::Beats const & end, pframes_t& nframes, pframes_t&  quantize_offset)
{
	using namespace Temporal;

	/* This should never be called by a stopped trigger */

	assert (_state != Stopped);

	/* In these states, we are not waiting for a transition */

	if ((_state == Running) || (_state == Stopping)) {
		/* will cover everything */
		return;
	}

	Temporal::BBT_Argument transition_bbt;
	Temporal::Beats        t_beats;
	samplepos_t            t_samples = 0;
	TempoMap::SharedPtr    tmap (TempoMap::use());

	if (!compute_next_transition (start_sample, start, end, nframes, transition_bbt, t_beats, t_samples, tmap)) {
		return;
	}

	Temporal::Beats elen_ignored;

	/* transition time has arrived! let's figure out what're doing:
	 * stopping, starting, retriggering
	 */

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 in range, should start/stop at %2 aka %3\n", index(), t_samples, t_beats));

	switch (_state) {

	case WaitingToStop:
	case WaitingToSwitch: {
		_state = Stopping;
		send_property_change (ARDOUR::Properties::running);

		/* trigger will reach its end somewhere within this
		 * process cycle, so compute the number of samples it
		 * should generate (may be 0 when switching immediately at start_sample).
		 */

		const samplecnt_t delta = std::max<samplecnt_t> (0, std::min<samplecnt_t> (nframes, t_samples - start_sample));
		nframes = (pframes_t) delta;

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 will stop somewhere in the middle of run(), specifically at %3 (%4) vs expected end at %5\n", index(), name(), t_beats, t_samples, expected_end_sample));
		break;
	}

	case WaitingToStart: {
		transition_beats   = t_beats;
		transition_samples = t_samples;
		retrigger ();
		_state = Running;
		(void) compute_end (tmap, transition_bbt, transition_samples, elen_ignored);
		send_property_change (ARDOUR::Properties::running);

		/* trigger will start somewhere within this process
		 * cycle. Compute the sample offset where any audio
		 * should end up, and the number of samples it should generate.
		 */

		const samplecnt_t qoff = std::max<samplecnt_t> (0, std::min<samplecnt_t> (nframes, transition_samples - start_sample));
		quantize_offset = (pframes_t) qoff;
		nframes -= quantize_offset;
		break;
	}

	case WaitingForRetrigger: {
		/* Keep playing smoothly up to t_samples, then retrigger cleanly on the boundary */
		if (t_samples > start_sample) {
			const samplecnt_t until_rt = std::min<samplecnt_t> (nframes, t_samples - start_sample);
			nframes = (pframes_t) until_rt;
		} else {
			transition_beats   = t_beats;
			transition_samples = t_samples;
			retrigger ();
			_state = Running;
			(void) compute_end (tmap, transition_bbt, transition_samples, elen_ignored);
			send_property_change (ARDOUR::Properties::running);
		}
		break;
	}

	default:
		fatal << string_compose (_("programming error: %1"), "impossible trigger state in ::maybe_compute_next_transition()") << endmsg;
		abort();
	}

	return;
}

void
Trigger::when_stopped_during_run (BufferSet& bufs, pframes_t dest_offset)
{
	switch (_state) {
	case Stopped:
	case Stopping:
	case WaitingToSwitch:
		break;
	default:
		return;
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 stopped during run, state %2 explicit %3 ls %4 lc %5 fc %6 ss %7\n",
	                                              index(),
	                                              enum_2_string (_state),
	                                              _explicitly_stopped,
	                                              enum_2_string (launch_style()),
	                                              _loop_cnt,
	                                              _follow_count,
	                                              _scene_switch));

	if ((_state == Stopped) && _scene_switch) {

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 stopped by scene switch\n", index()));
		shutdown (bufs, dest_offset);

	} else if ((_state == Stopped) && !_explicitly_stopped && (launch_style() == Trigger::Gate || launch_style() == Trigger::Repeat)) {

		jump_start ();
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 was stopped, repeat/gate ret\n", index()));

	} else {

		if (_explicitly_stopped || ((launch_style() != Repeat) && (launch_style() != Gate) && (_loop_cnt == _follow_count))) {

			/* explicitly stopped (e.g. Gate/Repeat unbang) or played the specified number of times */

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 loop cnt %2 satisfied or explicit stop, now stopped with ls %3\n", index(), _follow_count, enum_2_string (launch_style())));
			shutdown (bufs, dest_offset);

		} else if (_state == Stopping) {

			/* did not reach the end of the data. Presumably
			 * another trigger was explicitly queued, and we
			 * stopped
			 */

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 not at end, but ow stopped\n", index()));
			shutdown (bufs, dest_offset);

		} else {

			/* reached the end, but we haven't done that enough
			 * times yet for a follow action/stop to take
			 * effect. Time to get played again.
			 */

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 was stopping, now waiting to retrigger, loop cnt %2 fc %3\n", index(), _loop_cnt, _follow_count));
			/* we will "restart" at the beginning of the
			   next iteration of the trigger.
			*/
			_state = WaitingToStart;
			retrigger ();
		}

		send_property_change (ARDOUR::Properties::running);
	}
}

template<typename TriggerType>
void
Trigger::start_and_roll_to (samplepos_t start_pos, samplepos_t end_position, TriggerType& trigger,
                            pframes_t (TriggerType::*run_method) (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample,
                                                                  Temporal::Beats const & start_beats, Temporal::Beats const & end_beats,
                                                                  pframes_t nframes, pframes_t dest_offset, double bpm, pframes_t&), uint32_t cnt)
{
	const pframes_t block_size = AudioEngine::instance()->samples_per_cycle ();
	BufferSet bufs;

	/* no need to allocate any space for BufferSet because we call
	   audio_run<false>() which is guaranteed to never use the buffers.

	   AudioTrigger::_startup() also does not use BufferSet (MIDITrigger
	   does, and we use virtual functions so the argument list is the same
	   for both, even though only the MIDI case needs the BufferSet).
	*/

	startup_from_ffwd (bufs, 0);
	_loop_cnt = cnt;
	_cue_launched = true;

	samplepos_t pos = start_pos;
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use());
	pframes_t quantize_offset;

	while (pos < end_position) {
		pframes_t nframes = std::min (block_size, (pframes_t) (end_position - pos));
		Temporal::Beats start_beats = tmap->quarters_at (timepos_t (pos));
		Temporal::Beats end_beats = tmap->quarters_at (timepos_t (pos+nframes));
		const double bpm = tmap->quarters_per_minute_at (timepos_t (start_beats));

		pframes_t n = (trigger.*run_method) (bufs, pos, pos+nframes, start_beats, end_beats, nframes, 0, bpm, quantize_offset);

		/* We could have reached the end. Check and restart, because
		 * TriggerBox::fast_forward() already determined that we are
		 * the active trigger at @p end_position
		 */

		if (_state == Stopped) {
			retrigger ();
			_state = WaitingToStart;
			_cue_launched = true;
		}

		if (n == 0 && quantize_offset == 0) {
			/* Hypnomix: no progress; never spin here (locate thread holds the processor lock) */
			break;
		}

		pos += n;
		pos += quantize_offset;
	}
}

/*--------------------*/

void
AudioTrigger::AudioData::drop ()
{
	for (auto& d : *this) {
		delete [] d;
	}

	clear ();
}

AudioTrigger::AudioData&
AudioTrigger::AudioData::operator= (AudioTrigger::AudioData& other)
{
	/* This is really implementing move semantics between two AudioData objects */

	drop ();

	reserve (other.size());
	for (auto & sample_ptr : other) {
		push_back (sample_ptr);
	}
	_length = other._length;
	capacity = other.capacity;
	read_offset = 0;

	other.clear (); /* Not drop, because we've stolen the data buffers */
	other._length = 0;
	other.capacity = 0;
	other.read_offset = 0;

	return *this;
}

AudioTrigger::AudioData::~AudioData ()
{
	for (auto & s : *this) {
		delete [] s;
	}
}

void
AudioTrigger::AudioData::alloc (samplecnt_t cnt, uint32_t nchans)
{
	drop ();
	reserve (nchans);
	for (uint32_t n = 0; n < nchans; ++n) {
		push_back (new Sample[cnt]);
	}
	_length = 0;
	capacity = cnt;
	read_offset = 0;
}

samplecnt_t
AudioTrigger::AudioData::append (Sample const * src, samplecnt_t cnt, uint32_t chan)
{
	if (chan >= size()) {
		return -1;
	}
	if (_length >= capacity) {
		return -1;
	}
	samplecnt_t to_copy = std::min (cnt, (capacity - _length));
	/* Hypnomix: copy (and count) only what fits; copying cnt overran the buffer once it filled */
	memcpy (at (chan) + _length, src, to_copy * sizeof (Sample));
	if (chan == 0) {
		_length += to_copy;
	}
	return to_copy;
}

AudioTrigger::AudioTrigger (uint32_t n, TriggerBox& b)
	: Trigger (n, b)
	, _stretcher (nullptr)
	, read_index (0)
	, last_readable_sample (0)
	, _legato_offset (0)
	, retrieved (0)
	, got_stretcher_padding (false)
	, to_pad (0)
	, to_drop (0)
{
}

AudioTrigger::~AudioTrigger ()
{
	data.drop ();
	delete _stretcher;
}

void
AudioTrigger::set_stretch_mode (Trigger::StretchMode sm)
{
	if (_stretch_mode == sm) {
		return;
	}

	_stretch_mode = sm;
	send_property_change (Properties::stretch_mode);
	_box.session().set_dirty();
}

void
AudioTrigger::set_segment_tempo (double t)
{
	if (!_region) {
		_segment_tempo = 0;
		return;
	}

	if (t<=0.) {
		/*special case: we're told the file has no defined tempo.
		 * this can happen from crazy user input (0 beat length or somesuch), or if estimate_tempo() fails entirely
		 * in either case, we need to make a sensible _beatcnt, and that means we need a tempo */
		const double seconds = (double) data_length()  / _box.session().sample_rate();
		double beats = ceil(4. * 120. * (seconds/60.0));  //how many (rounded up) 16th-notes would this be at 120bpm?
		beats /= 4.;  //convert to quarter notes
		t = beats / (seconds/60); /* our operating tempo. note that _estimated_tempo probably retains the 0bpm */
	}

	if (_segment_tempo != t) {

		_segment_tempo = t;

		/*beatcnt is a derived property from segment tempo and the file's length*/
		const double seconds = (double) data_length()  / _box.session().sample_rate();
		_beatcnt = _segment_tempo * (seconds/60.0);

		/*initialize follow_length to match the length of the clip */
		_follow_length = Temporal::BBT_Offset (0, _beatcnt, 0);

		send_property_change (ARDOUR::Properties::tempo_meter);
		_box.session().set_dirty();
	}

	/* TODO:  once we have a Region Trimmer, this could get more complicated:
	 *  this segment might overlap another SD (Coverage==Internal|Start|End)
	 *  in which case we might be setting both SDs, or not.  TBD*/
	if (_region) {
		SegmentDescriptor segment = get_segment_descriptor();
		for (auto & src : _region->sources()) {
			src->set_segment_descriptor (segment);
		}
	}
}

void
AudioTrigger::set_segment_beatcnt (double count)
{
	//given a beatcnt from the user, we use the data length to re-calc tempo internally
	// ... TODO:  provide a graphical trimmer to give the user control of data_length() by dragging the start and end of the sample.
	const double seconds = (double) data_length()  / _box.session().sample_rate();
	double tempo = count / (seconds/60.0);

	set_segment_tempo(tempo);
}

bool
AudioTrigger::stretching() const
{
	return (_segment_tempo != .0) && _stretchable;
}

SegmentDescriptor
AudioTrigger::get_segment_descriptor () const
{
	SegmentDescriptor sd;

	sd.set_extent (_region->start_sample(), _region->length_samples());
	sd.set_tempo (Temporal::Tempo (_segment_tempo, 4));

	return sd;
}

void
AudioTrigger::_startup (BufferSet& bufs, pframes_t dest_offset, Temporal::BBT_Offset const & start_quantization)
{
	Trigger::_startup (bufs, dest_offset, start_quantization);
}

void
AudioTrigger::jump_start ()
{
	const samplepos_t at_sample = (expected_end_sample > 0) ? expected_end_sample : _box.session ().transport_sample ();
	jump_start_at (at_sample);
}

void
AudioTrigger::jump_start_at (samplepos_t at_sample)
{
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use ());
	const samplecnt_t dl  = data_length ();
	const samplepos_t off = (_legato_offset > 0 && dl > 0) ? (_legato_offset % dl) : 0;

	transition_samples = std::max<samplepos_t> (0, at_sample - off);
	transition_beats   = tmap->quarters_at_sample (transition_samples);
	_transition_bbt    = tmap->bbt_at (transition_beats);

	Trigger::jump_start ();
	retrigger ();

	Temporal::Beats elen_ignored;
	(void) compute_end (tmap, _transition_bbt, transition_samples, elen_ignored);

	if (off > 0 && final_process_index > 0) {
		process_index = std::min<samplepos_t> (off, final_process_index);
		if (stretching ()) {
			const double frac = (double) process_index / (double) final_process_index;
			read_index = std::min<samplepos_t> ((samplepos_t) llround (frac * dl), last_readable_sample);
			retrieved  = process_index;
		} else {
			read_index = std::min<samplepos_t> (process_index, last_readable_sample);
		}
	}
}

void
AudioTrigger::jump_stop (BufferSet& bufs, pframes_t dest_offset)
{
	Trigger::jump_stop (bufs, dest_offset);
	retrigger ();
}

XMLNode&
AudioTrigger::get_state () const
{
	XMLNode& node (Trigger::get_state());
	return node;
}

int
AudioTrigger::set_state (const XMLNode& node, int version)
{
	timepos_t t;

	if (Trigger::set_state (node, version)) {
		return -1;
	}

	/* we've changed our internal values; we need to update our queued UIState or they will be lost when UIState is applied */
	copy_to_ui_state ();

	return 0;
}

void
AudioTrigger::set_legato_offset (timepos_t const & offset)
{
	_legato_offset = offset.samples();
}

void
AudioTrigger::start_and_roll_to (samplepos_t start_pos, samplepos_t end_position, uint32_t cnt)
{
	Trigger::start_and_roll_to<AudioTrigger> (start_pos, end_position, *this, &AudioTrigger::audio_run<false>, cnt);
}

timepos_t
AudioTrigger::compute_end (Temporal::TempoMap::SharedPtr const & tmap, Temporal::BBT_Time const & transition_bbt, samplepos_t transition_sample, Temporal::Beats & effective_length)
{
	/* Our task here is to set:

	   expected_end_sample: (TIMELINE!) the sample position where the data for the clip should run out (taking stretch into account)
           last_readable_sample: (DATA RELATIVE!) the sample in the data where we stop reading
           final_process_index: (DATA RELATIVE!) the sample where the trigger stops and the follow action if any takes effect

           Things that affect these values:

           data_length : how many samples there are in the data  (AudioTime / samples)
           _follow_length : the (user specified) time after the start of the trigger when the follow action should take effect
           _use_follow_length : whether to use the follow_length value, or the clip's natural length
           _beatcnt : the expected duration of the trigger, based on analysis of its tempo .. can be overridden by the user later
	*/

	const Temporal::BBT_Argument transition_bba (superclock_t (0), transition_bbt);

	/* this could still blow up if the data is less than 1 tick long, but
	   we should handle that elsewhere.
	*/
	const Temporal::Beats bc (Temporal::Beats::from_double (_beatcnt));

	/* This is tempo-sensitive - we actually compute the sample position bc
	   beats after the transition sample, using either the follow length
	   or _beatcnt
	*/

	const Temporal::BBT_Offset beat_length = internal_use_follow_length() ? _follow_length : Temporal::BBT_Offset (0, bc.get_beats(), bc.get_ticks());
	samplepos_t end_by_beats = tmap->sample_at (tmap->bbt_walk (transition_bba, beat_length));

	/* These are non-tempo-sensitive, and represent data-centric sample counts. */
	samplepos_t end_by_data_length = transition_sample + data_length();

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 computing end with fl %2 bc %3 dl %4 EDL %5\n", index(),
	                                              _follow_length, bc.str(), data_length(), end_by_data_length));

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 @ %2 / %3 / %4 ends: FL %5 BC %6 from %7 DL %8\n",
	                                              index(), transition_sample, transition_beats, transition_bbt,
	                                              _follow_length, end_by_beats,
	                                              internal_use_follow_length() ? _follow_length : Temporal::BBT_Offset (0, bc.get_beats(), bc.get_ticks()),
	                                              end_by_data_length));

	if (stretching()) {
		expected_end_sample = end_by_beats;
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("stretching, end up at %1\n", expected_end_sample));
	} else {
		expected_end_sample = std::min (end_by_beats, end_by_data_length);
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("no-stretch, end up at %1\n", expected_end_sample));
	}

	final_process_index = std::max<samplecnt_t> (0, expected_end_sample - transition_sample);
	samplecnt_t usable_length = std::max<samplecnt_t> (0, end_by_data_length - transition_sample);
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("usable length from end-by-samples %1 - transition @ %2 = %3\n", end_by_data_length, transition_sample, usable_length));

	/* called from compute_end() when we know the time (audio &
	 * musical time domains when we start starting. Our job here is to
	 * define the last_readable_sample we can use as data.
	 */

	Temporal::BBT_Offset q (TriggerBox::resolve_quantization (_quantization));

	if (launch_style() != Repeat || q.bars < 0 || (q == Temporal::BBT_Offset())) {

		last_readable_sample = usable_length;

	} else {

		/* Repeat mode: play exactly one quantization step (bars, beats, or ticks)
		 * and repeat while held.
		 */

		const samplepos_t end_by_repeat = tmap->sample_at (tmap->bbt_walk (transition_bba, q));
		const samplecnt_t repeat_len = std::max<samplecnt_t> (1, end_by_repeat - transition_sample);
		expected_end_sample = transition_sample + repeat_len;
		final_process_index = repeat_len;
		last_readable_sample = stretching() ? usable_length : std::min (usable_length, repeat_len);
	}

	effective_length = tmap->quarters_at_sample (transition_sample + final_process_index) - tmap->quarters_at_sample (transition_sample);

	_transition_bbt = transition_bbt;

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: final process index %2 expected end (timeline) sample %3 final read index %4\n", index(), final_process_index, expected_end_sample, last_readable_sample));

	return timepos_t (expected_end_sample);
}

void
AudioTrigger::set_length (timecnt_t const & newlen)
{
	/* XXX what */
}

int
AudioTrigger::set_region_in_worker_thread_from_capture (std::shared_ptr<Region> r)
{
	return set_region_in_worker_thread_internal (r, true);
}

int
AudioTrigger::set_region_in_worker_thread (std::shared_ptr<Region> r)
{
	return set_region_in_worker_thread_internal (r, false);
}

int
AudioTrigger::set_region_in_worker_thread_internal (std::shared_ptr<Region> r, bool from_capture)
{
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 setting region from worker thread, from capture? %3\n", _box.order(), index(), from_capture));

	if (!from_capture) {
		assert (!active());
	}

	std::shared_ptr<AudioRegion> ar = std::dynamic_pointer_cast<AudioRegion> (r);

	if (r && !ar) {
		return -1;
	}

	set_region_internal (r);

	if (!r) {
		data.reset ();
		send_property_change (ARDOUR::Properties::region);
		return 0;
	}

	if (!from_capture) {
		load_data (ar, data);
	}

	set_name (ar->name());

	estimate_tempo ();  /* NOTE: if this is an existing clip (D+D copy) then it will likely have a SD tempo, and that short-circuits minibpm for us */

	/* given an initial tempo guess, we need to set our operating tempo and beat_cnt value.
	 *  this may be reset momentarily with user-settings (UIState) from a d+d operation */
	set_segment_tempo (_estimated_tempo);

	if (!from_capture) {
		setup_stretcher ();
	}

	/* Given what we know about the tempo and duration, set the defaults
	 * for the trigger properties.
	 */

	if (_estimated_tempo == 0.) {
		_stretchable = false;
		_quantization = Temporal::BBT_Offset (1, 0, 0);
		_follow_action0 = FollowAction (FollowAction::None);
	} else {

		if (probably_oneshot()) {
			/* short trigger, treat as a one shot */
			_stretchable = false;
			_follow_action0 = FollowAction (FollowAction::None);
			_quantization = Temporal::BBT_Offset (-1, 0, 0);
		} else {
			_stretchable = true;
			_quantization = Temporal::BBT_Offset (1, 0, 0);
			_follow_action0 = FollowAction (FollowAction::Again);
		}
	}

	_follow_action_probability = 0; /* 100% left */

	/* we've changed our internal values; we need to update our queued UIState or they will be lost when UIState is applied */
	copy_to_ui_state ();

	send_property_change (ARDOUR::Properties::region);

	if (from_capture) {
		box().RegionCaptured (this);
	}

	return 0;
}

void
AudioTrigger::estimate_tempo ()
{
	ARDOUR::estimate_audio_tempo_region (_region, audio_data (0), data_length(), _box.session().sample_rate(), _estimated_tempo, _meter, _beatcnt);
	/* initialize our follow_length to match the beatcnt ... user can later change this value to have the clip end sooner or later than its data length */
	set_follow_length (Temporal::BBT_Offset ( 0, floor (_beatcnt), 0));
}

bool
AudioTrigger::probably_oneshot () const
{
	assert (_segment_tempo != 0.);

	if ((data_length() < (_box.session().sample_rate()/2)) ||  //less than 1/2 second
	    (_segment_tempo > 140) ||                            //minibpm thinks this is really fast
	    (_segment_tempo < 60)) {                             //minibpm thinks this is really slow
		return true;
	}

	return false;
}

void
AudioTrigger::io_change ()
{
	if (_stretcher) {
		setup_stretcher ();
	}
}

/* This exists so that we can play with the value easily. Currently, 1024 seems as good as any */
static const samplecnt_t rb_blocksize = 1024;

void
AudioTrigger::reset_stretcher ()
{
	_stretcher->reset ();
	got_stretcher_padding = false;
	to_pad = 0;
	to_drop = 0;
}

RubberBand::RubberBandStretcher*
AudioTrigger::alloc_stretcher () const
{
	using namespace RubberBand;
	using namespace Temporal;

	AudioTrack const * trk = static_cast<AudioTrack*> (_box.owner());
	assert (trk);

	const uint32_t nchans = trk->input()->n_ports().n_audio();

	//map our internal enum to a rubberband option
	RubberBandStretcher::Option ro = RubberBandStretcher::Option (0);
	switch (_stretch_mode) {
		case Trigger::Crisp  : ro = RubberBandStretcher::OptionTransientsCrisp; break;
		case Trigger::Mixed  : ro = RubberBandStretcher::OptionTransientsMixed; break;
		case Trigger::Smooth : ro = RubberBandStretcher::OptionTransientsSmooth; break;
	}

	RubberBandStretcher::Options options = RubberBandStretcher::Option (RubberBandStretcher::OptionProcessRealTime | ro);
	return new RubberBandStretcher (_box.session().sample_rate(), nchans, options, 1.0, 1.0);
}

void
AudioTrigger::setup_stretcher ()
{
	delete _stretcher;
	_stretcher = alloc_stretcher ();
	_stretcher->setMaxProcessSize (rb_blocksize);
}

/* Hypnomix: set (on the process thread) while a take is finished because the
 * transport stopped. Such a take must not be queued to play: a queued slot
 * requests a roll, so the stop would be undone and the transport would keep
 * rolling ("transport ignores stop" after cue arm/stop).
 */
static thread_local bool finishing_on_transport_stop = false; /* also: never queue while stopped or stopping */

void
AudioTrigger::captured (SlotArmInfo& ai)
{
	if (ai.audio_buf.raw_length() == 0) {
		/* Nothing captured */
		disarm ();
		return;
	}

	samplecnt_t pre_capture = ai.start_samples - ai.pre_start_samples;

	/* Hypnomix: the arm info's start can lie before the sample where capture
	 * actually began (start computed from a stale transport position, the
	 * shared arm info re-armed from another thread, ...). A negative
	 * pre_capture becomes a negative read offset, and the fades below then
	 * write before the capture buffer: heap corruption on the audio thread.
	 * Likewise a take stopped before its start has no data after the offset.
	 */
	if (pre_capture < 0) {
		pre_capture = 0;
	}
	if (pre_capture >= ai.audio_buf.raw_length()) {
		/* stopped before the take started: nothing usable */
		disarm ();
		return;
	}

	/* Hypnomix: this slot may still be playing its previous clip (a scene
	 * launched it while armed). read_index and last_readable_sample were
	 * computed for the old data, which is freed by the move below; reading
	 * on with them runs off the new (often shorter) buffers. Stop it first;
	 * the new take is queued to play below.
	 */
	if (_state != Stopped) {
		shutdown_from_fwd ();
	}
	read_index = 0;
	last_readable_sample = 0;

	data = ai.audio_buf; /* move semantics */
	data.set_read_offset (pre_capture);

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 captured a total of %3\n", _box.order(), _index, raw_data_length()));

	/* This AudioBuffer does not own any data, it is just a shell to make
	   using Amp::apply_gain() possible.
	*/
	AudioBuffer buf (0);
	const samplecnt_t fade_duration = std::min (_box.session().sample_rate()/1000, data_length()/2);
	const samplecnt_t data_len = data_length();

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("apply fade in/out over %1 of %2\n", fade_duration, data_len));

	for (size_t chn = 0; chn < data.n_channels(); ++chn) {
		buf.set_data (data.writable_audio_data (chn), data_len);
		Amp::apply_gain (buf,  _box.session().sample_rate(), fade_duration, 0., 1., 0);
		Amp::apply_gain (buf,  _box.session().sample_rate(), fade_duration, 1., 0., data_len - fade_duration);
	}

	/* follow length will get set when we build the region, and
	   call estimate_tempo(), which hopefully happens before
	   this finishes playing.
	*/
	set_length (timecnt_t (data_length()));

	/* adopt the previously allocated stretcher, with a ratio of 1.0 (no stretch) */

	std::swap (_stretcher, ai.stretcher);
	_stretcher->setMaxProcessSize (rb_blocksize);
	_stretcher->setTimeRatio (1.0);

	if (!finishing_on_transport_stop && !_box.session().transport_stopped_or_stopping ()) {
		_box.queue_explict (index());
	}

	/* duration value is irrelevant */
	TriggerBox::worker->request_build_source (this, timecnt_t (0), timepos_t (ai.start_beats), pre_capture);

	disarm ();
}

int
AudioTrigger::load_data (std::shared_ptr<AudioRegion> ar, AudioData& audio_data)
{
	const uint32_t nchans = ar->n_channels();

	try {
		samplecnt_t len = ar->length_samples();

		audio_data.alloc (len, nchans);

		/* Note: alloc() reset read-offset for audio_data, so
		 * audio_data() and raw_audio_data() are the same at this
		 * point.
		 */

		for (uint32_t n = 0; n < nchans; ++n) {
			ar->read (audio_data.writable_audio_data (n), 0, len, n);
		}

		audio_data.set_length (len);

	} catch (...) {
		audio_data.drop ();
		return -1;
	}

	return 0;
}

void
AudioTrigger::retrigger ()
{
	Trigger::retrigger ();

	update_properties ();
	reset_stretcher ();

	const samplecnt_t dl  = data_length ();
	samplepos_t       off = _legato_offset;
	_legato_offset = 0; /* used one time only */
	if (off > 0 && dl > 0) {
		off = off % dl;
	} else {
		off = 0;
	}

	read_index    = off;
	process_index = off;
	retrieved     = 0;

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 retriggered to %2\n", _index, read_index));
}

template<bool in_process_context>
pframes_t
AudioTrigger::audio_run (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample,
                         Temporal::Beats const & start, Temporal::Beats const & end,
                         pframes_t nframes, pframes_t dest_offset, double bpm, pframes_t& quantize_offset)
{
	AudioTrack const * trk = static_cast<AudioTrack*> (_box.owner());
	assert (trk);
	uint32_t nchans = trk->input()->n_ports().n_audio();
	/* We do not modify the I/O of our parent route, so we process only min * (bufs.n_audio(), input_channels) */
	nchans = (in_process_context ? std::min (bufs.count().n_audio(), nchans) : nchans);
	int avail = 0;
	BufferSet* scratch;
	std::unique_ptr<BufferSet> scratchp;
	std::vector<Sample*> bufp(nchans);
	const int    pitch_st  = _semitones.load (std::memory_order_relaxed);
	const double pitch_ct  = _cents.load (std::memory_order_relaxed);
	const bool   has_pitch = (pitch_st != 0 || std::fabs (pitch_ct) > 1e-4);
	const bool   do_stretch = (stretching() && _segment_tempo > 1) || (has_pitch && _stretcher != nullptr);

	const Trigger::State state_before_transition = _state;
	quantize_offset = 0;

	/* see if we're going to start or stop or retrigger in this run() call */
	maybe_compute_next_transition (start_sample, start, end, nframes, quantize_offset);
	const pframes_t orig_nframes = nframes;

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 after checking for transition, state = %3, start = %9 will stretch %4, nf will be %5 of %6, dest_offset %7 q-offset %8\n",
	                                              index(), name(), enum_2_string (_state), do_stretch, nframes,  orig_nframes, dest_offset, quantize_offset, start_sample));

	dest_offset += quantize_offset;

	switch (_state) {
	case Stopped:
	case WaitingToStart:
		/* did everything we could do */
		return nframes;
	case Running:
	case WaitingForRetrigger:
	case WaitingToStop:
	case WaitingToSwitch:
	case Stopping:
		/* stuff to do */
		break;
	}

	/* Hypnomix: DiskReader kept playing the Arrangement while this trigger was
	 * WaitingToStart. Silence the remainder of this block from dest_offset
	 * onward so the Session clip takes over on the exact boundary sample with
	 * zero Arrangement overlap.
	 */
	if (in_process_context && state_before_transition == WaitingToStart && nframes > 0) {
		bufs.silence (nframes, dest_offset);
	}

	/* We use session scratch buffers for both padding the start of the
	 * input to RubberBand, and to hold the output. Because of this dual
	 * purpose, we use a generic variable name ('bufp') to refer to them.
	 */

	if (in_process_context) {
		scratch = &(_box.session().get_scratch_buffers (ChanCount (DataType::AUDIO, nchans)));
	} else {
		scratchp.reset (new BufferSet ());
		scratchp->ensure_buffers (DataType::AUDIO, nchans, nframes);
		/* have to set up scratch as a raw ptr so that the in_process_context
		   and !in_process_context case can use the same code syntax
		*/
		scratch = scratchp.get();
	}

	for (uint32_t chn = 0; chn < nchans; ++chn) {
		bufp[chn] = scratch->get_audio (chn).data();
	}

	/* Hypnomix: never read past the data we actually hold. The data can be
	 * replaced (capture, pending swap) after read bounds were computed; with
	 * no channels left, "chn % n_channels()" is a divide by zero and at(0)
	 * an invalid pointer.
	 */
	if (data.n_channels () == 0) {
		shutdown_from_fwd ();
		return orig_nframes;
	}
	if (last_readable_sample > data_length ()) {
		last_readable_sample = data_length ();
	}
	if (read_index > last_readable_sample) {
		read_index = last_readable_sample;
	}

	/* tell the stretcher what we are doing for this ::run() call */

	if (do_stretch && !_playout) {

		const double stretch = (stretching () && _segment_tempo > 1) ? (_segment_tempo / bpm) : 1.0;
		_stretcher->setTimeRatio (stretch);
		const double pitch_scale = has_pitch ? std::pow (2.0, ((double)pitch_st + pitch_ct / 100.0) / 12.0) : 1.0;
		_stretcher->setPitchScale (pitch_scale);

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("clip tempo %1 bpm %2 ratio %3%4\n", _segment_tempo, bpm, std::setprecision (6), stretch));

		if ((avail = _stretcher->available()) < 0) {
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 stretcher->available() returned %3 - not configured!\n", index(), name(), avail));
			error << _("Could not configure rubberband stretcher") << endmsg;
			return 0;
		}

		/* We are using Rubberband in realtime mode, but this mdoe of
		 * operation has some issues. The first is that it will
		 * generate a certain number of samples of output at the start
		 * that are not based on the input, due to processing latency.
		 *
		 * In this context, we don't care about this output, because we
		 * have all the data available from the outset, and we can just
		 * wait until this "latency" period is over. So we will feed
		 * an initial chunk of data to the stretcher, and then throw
		 * away the corresponding data on the output.
		 *
		 * This code is modelled on the code for rubberband(1), part of
		 * the rubberband software.
		 */

		if (!got_stretcher_padding) {
#ifdef HAVE_RUBBERBAND_3_0_0
			to_pad  = _stretcher->getPreferredStartPad();
			to_drop = _stretcher->getStartDelay();
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 requires padding of %2 dropping %3 (RB v3\n", name(), to_pad, to_drop));
#else
			to_pad = _stretcher->getLatency();
			to_drop = to_pad;
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 requires padding of %2 dropping %3 (RB < v3\n", name(), to_pad, to_drop));
#endif
			got_stretcher_padding = true;
		}

		while (to_pad > 0) {
			/* It may seem wasteful to resilence each channel
			   buffer for each loop iteration here. But there's no
			   inherent guarantee that passing them to the
			   stretcher will leave them silent (logically, it
			   must, but that's not part of the stretcher API).

			   Also, in many cases, we only actually do this once
			   (depending on the ratio of the audioengine buffer
			   size and the stretcher's latency).
			*/
			const samplecnt_t limit = std::min ((samplecnt_t) scratch->get_audio (0).capacity(), to_pad);
			for (uint32_t chn = 0; chn < nchans; ++chn) {
				memset (bufp[chn], 0, sizeof (Sample) * limit);
			}

			_stretcher->process (&bufp[0], limit, false);
			to_pad -= limit;
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 padded %2 left %3\n", name(), limit, to_pad));
		}
	}

	while (nframes && !_playout) {

		pframes_t to_stretcher;
		pframes_t from_stretcher;

		if (do_stretch) {

			if (read_index < last_readable_sample) {

				/* still have data to push into the stretcher */

				while ((pframes_t) avail < nframes && (read_index < last_readable_sample)) {

					to_stretcher = (pframes_t) std::min (samplecnt_t (rb_blocksize), (last_readable_sample - read_index));
					bool at_end = (to_stretcher < rb_blocksize);

					/* keep feeding the stretcher in chunks of "to_stretcher",
					 * until there's nframes of data available, or we reach
					 * the end of the region
					 */

					float const ** in = (float const **)alloca (nchans * sizeof (float*));

					for (uint32_t chn = 0; chn < nchans; ++chn) {
						in[chn] = audio_data (chn % data.n_channels ()) + read_index;
					}

#ifndef NDEBUG
					samplecnt_t required = _stretcher->getSamplesRequired();
					samplecnt_t pre_avail = _stretcher->available ();
#endif
					/* Note: RubberBandStretcher's process() and retrieve() API's accepts Sample**
					 * as their first argument. This code may appear to only be processing the first
					 * channel, but actually processes them all in one pass.
					 */

					_stretcher->process (in, to_stretcher, at_end);

					read_index += to_stretcher;
					avail = _stretcher->available ();

					samplecnt_t this_drop = 0;

					if (to_drop && avail) {
						this_drop = std::min (std::min ((samplecnt_t) avail, to_drop), (samplecnt_t) scratch->get_audio (0).capacity());
						_stretcher->retrieve (&bufp[0], this_drop);
						to_drop -= this_drop;
						avail = _stretcher->available ();
					}

					DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 process %2 (ri now %6) at-end %3 avail %4 (was %7) of %5 (required was %8)\n",
					                                              name(), to_stretcher, at_end, avail, nframes, read_index, pre_avail, required));
				}

				/* we've fed the stretcher enough data to have
				 * (at least) nframes of output available.
				 */

				from_stretcher = nframes;
				// cerr << "FS#1 from nframes = " << from_stretcher << endl;
			} else {

				/* finished delivering data to stretcher, but may have not yet retrieved it all */
				avail = _stretcher->available ();
				from_stretcher = (pframes_t) std::min ((pframes_t) nframes, (pframes_t) avail);
				// cerr << "FS#X from avail " << avail << " nf " << nframes << " = " << from_stretcher << endl;
			}

			/* Hypnomix: unconditionally bound from_stretcher to the remaining
			 * final_process_index budget so stretched clips whose musical/Repeat
			 * end falls before usable_length stop on the exact sample instead of
			 * overshooting to the next audio-buffer multiple.
			 */
			const samplecnt_t remaining_pi = std::max<samplecnt_t> (0, final_process_index - process_index);
			if (from_stretcher > remaining_pi) {
				from_stretcher = (pframes_t) remaining_pi;
			}
			if (from_stretcher == 0 && remaining_pi == 0) {
				_state = Stopped;
				_loop_cnt++;
				break;
			}

			/* fetch the stretch */
			samplecnt_t this_retrieve = _stretcher->retrieve (&bufp[0], from_stretcher);
			retrieved += this_retrieve;

			if (read_index >= last_readable_sample) {

				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 no more data to deliver to stretcher, but with ri %8 or %9 retrieved %7(%2) to put current end at %3 vs %4 / %5 pi %6\n",
				                                              index(), retrieved, transition_samples + retrieved, expected_end_sample, final_process_index, process_index, this_retrieve,
				                                              read_index, last_readable_sample));

				if (transition_samples + retrieved > expected_end_sample) {
					/* final pull from stretched data into output buffers */
					// cerr << "FS#2 from ees " << final_process_index << " - " << process_index << " & " << from_stretcher;
					from_stretcher = std::min<samplecnt_t> (from_stretcher, std::max<samplecnt_t> (0, final_process_index - process_index));
					// cerr << " => " << from_stretcher << endl;

					DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 total retrieved data %2 exceeds theoretical size %3, truncate from_stretcher to %4\n",
					                                              index(), retrieved, expected_end_sample - transition_samples, from_stretcher));

					if (from_stretcher == 0) {

						if (process_index < final_process_index) {
							DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached (EX) end, entering playout mode to cover %2 .. %3\n", index(), process_index, final_process_index));
							_playout = true;
						} else {
							_state = Stopped;
							_loop_cnt++;
							DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached (EX) end, now stopped, retrieved %2, avail %3 pi %4 vs fs %5 LC now %6\n", index(), retrieved, avail, process_index, final_process_index, _loop_cnt));
						}

						break;
					}

				}
			}

		} else {
			/* no stretch */
			assert (last_readable_sample >= read_index);
			from_stretcher = std::min<samplecnt_t> (nframes, last_readable_sample - read_index);

		}

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 ready with %2 ri %3 ls %4, will write %5\n", name(), avail, read_index, last_readable_sample, from_stretcher));

		/* deliver to buffers */

		if (in_process_context) { /* constexpr, will be handled at compile time */

			for (uint32_t chn = 0; chn < bufs.count().n_audio(); ++chn) {

				uint32_t channel = chn %  data.n_channels();
				AudioBuffer& buf (bufs.get_audio (chn));
				Sample const * src = do_stretch ? bufp[channel] : (audio_data (channel) + read_index);

				gain_t gain;

				if (_velocity_effect) {
					gain = (_velocity_effect * _velocity_gain) * _gain;
				} else {
					gain = _gain;
				}

				if (gain != 1.0f) {
					buf.accumulate_with_gain_from (src, from_stretcher, gain, dest_offset);
				} else {
					buf.accumulate_from (src, from_stretcher, dest_offset);
				}
			}
		}

		process_index += from_stretcher;
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 pi grew by %2 to %3\n", index(), from_stretcher, process_index));

		/* Move read_index, in the case that we are not using a
		 * stretcher
		 */

		if (!do_stretch) {
			read_index += from_stretcher;
		}

		nframes -= from_stretcher;
		avail = _stretcher->available ();
		dest_offset += from_stretcher;

		if (read_index >= last_readable_sample && (!do_stretch || avail <= 0)) {

			if (process_index < final_process_index) {
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached end, entering playout mode to cover %2 .. %3 avail = %4\n", index(), process_index, final_process_index, avail));
				_playout = true;
			} else {
				_state = Stopped;
				_loop_cnt++;
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached end, now stopped, retrieved %2, avail %3 LC now %4\n", index(), retrieved, avail, _loop_cnt));
			}
			break;
		} else if (process_index >= final_process_index) {
			_state = Stopped;
			_loop_cnt++;
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached end via pi alone, now stopped, retrieved %2, avail %3 LC now %4\n", index(), retrieved, avail, _loop_cnt));
			break;
		}
	}

	pframes_t covered_frames =  orig_nframes - nframes;

	if (_playout) {

		if (nframes != orig_nframes) {
			/* we've already taken dest_offset into account, it plays no
			   role in a "playout" during the same ::run() call
			*/
			dest_offset = 0;
		}

		const pframes_t remaining_frames_for_run= orig_nframes - covered_frames;
		const pframes_t remaining_frames_till_final = final_process_index - process_index;
		const pframes_t to_fill = std::min (remaining_frames_till_final, remaining_frames_for_run);

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 playout mode, remaining in run %2 till final %3 @ %5 ts %7 vs pi @ %6 to fill %4\n",
		                                              index(), remaining_frames_for_run, remaining_frames_till_final, to_fill, final_process_index, process_index, transition_samples));

		if (remaining_frames_till_final != 0) {

			process_index += to_fill;
			covered_frames += to_fill;

			if (process_index < final_process_index) {
				/* more playout to be done */
				return covered_frames;
			}
		}

		_state = Stopped;
		_loop_cnt++;
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 playout finished, LC now %4\n", index(), _loop_cnt));
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 run() finished, ri %2 pi %3 r/p %4\n", index(), read_index, process_index, (double) read_index / process_index));

	if (_state == Stopped || _state == Stopping) {
		/* note: neither argument is used in the audio case */
		when_stopped_during_run (bufs, dest_offset);
	}

	return covered_frames;
}

Trigger::PendingSwap*
AudioTrigger::pending_factory () const
{
	return new AudioPendingSwap;
}

int
AudioTrigger::load_pending_data (PendingSwap& ps)
{
	AudioPendingSwap* aps (dynamic_cast<AudioPendingSwap*> (&ps));
	assert (aps);
	std::shared_ptr<AudioRegion> ar (std::dynamic_pointer_cast<AudioRegion> (_region));
	load_data (ar, aps->audio_data);
	return 0;
}

void
AudioTrigger::check_edit_swap (timepos_t const & time, bool playing, BufferSet& bufs)
{
	/* NOTE: this method runs synchronously with respect to the process
	   cycle. The trigger will not be in ::run() while we execute this.

	   On the other hand, another (UI) thread could be queing another
	   pending swap.
	*/

	PendingSwap* pending = pending_swap.exchange (nullptr);

	if (!pending) {
		return;
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 noticed pending swap @ %3\n", _box.order(), index(), pending));

	/* Need to use the region's tempo (map) to convert between time domains here */

	if (stretching()) {

		Temporal::TempoMap::SharedPtr rmap (_region->tempo_map());
		assert (rmap);

		if (pending->length.time_domain() == Temporal::BeatTime) {
			_beatcnt = Temporal::DoubleableBeats (pending->length.beats()).to_double();
		} else {
			_beatcnt = Temporal::DoubleableBeats (rmap->quarters_at_sample (pending->length.samples())).to_double();
		}
	}

	/* Switch over data, which spans region->start() to the end of the region aka
	 * region->start() + region->length()
	 */

	AudioPendingSwap* aps (dynamic_cast<AudioPendingSwap*> (pending));
	assert (aps);
	data = aps->audio_data;

	/* pending->audio_data is now unusable */

	if (playing) {

		/* if the start has been moved past the current process
		 * position, we need to do something drastic.
		 */

		if (pending->play_start > process_index) {
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 new start %3 is past process index %4\n", _box.order(), index(), pending->play_start, process_index));
			jump_stop (bufs, 0);
			startup (bufs, 0, _quantization);
			return;
		}

		Temporal::Beats elen_ignored;
		compute_end (Temporal::TempoMap::use(), _transition_bbt, transition_samples, elen_ignored);
	}

	/* adjust read index to point to the same sample, if possible */

	old_pending_swap.store (pending);
}

/*--------------------*/

MIDITrigger::MIDITrigger (uint32_t n, TriggerBox& b)
	: Trigger (n, b)
	, data_length (Temporal::Beats())
	, last_event_beats (Temporal::Beats())
	, last_event_samples (0)
	, _start_offset (0, 0, 0)
	, _legato_offset (0, 0, 0)
	, first_event_index (0)
	, last_event_index (0)
	, rt_midibuffer (nullptr)
	, map_change (false)
{
	_channel_map.assign (16, -1);
}

MIDITrigger::~MIDITrigger ()
{
}

void
MIDITrigger::check_edit_swap (timepos_t const & time, bool playing, BufferSet& bufs)
{
	/* NOTE: this method runs synchronously with respect to the process
	   cycle. The trigger will not be in ::run() while we execute this.

	   On the other hand, another (UI) thread could be queing another
	   pending swap.
	*/

	MIDIPendingSwap* pending = dynamic_cast<MIDIPendingSwap*> (pending_swap.exchange (nullptr));
	RTMidiBufferBeats* old_rtmb = nullptr;

	if (!pending) {
		return;
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 noticed pending swap @ %3\n", _box.order(), index(), pending));

	if (pending->rt_midibuffer) {
		if (playing) {

			MidiBuffer& mbuf (bufs.get_midi (0));
			MidiStateTracker post_edit_state;

			/* Get the new MIDI state at the current time, and resolve any
			 * differences with the MIDI state held by the triggerbox we're
			 * in.
			 */

			/* note: transition_beats is the time of the most recent
			 * transition (e.g. loop point)
			 */

			Temporal::Beats p = time.beats() - transition_beats;

			/* now determine the state at this time, which we need relative
			 * to the start of the loop within the data.
			 */

			pending->rt_midibuffer->track_state (p - _play_start, post_edit_state);
			_box.tracker->resolve_diff (post_edit_state, mbuf, time.samples());
		}

		if (pending->rt_midibuffer) {
			old_rtmb = rt_midibuffer.exchange (pending->rt_midibuffer);
		}

		if (iter < rt_midibuffer.load()->size()) {
			/* shutdown */
		}
	}

	adjust_bounds (pending->play_start, pending->play_end, pending->length, pending->length, true);

	pending->rt_midibuffer = old_rtmb;
	old_pending_swap.store (pending);
}

void
MIDITrigger::setup_event_indices ()
{
	RTMidiBufferBeats* rt = rt_midibuffer.load ();

	if (rt->size() == 0) {
		first_event_index = 0;
		last_event_index = 0;
		return;
	}

	if (rt->size() == 1) {
		first_event_index = 0;
		last_event_index = 1;
		return;
	}

	first_event_index = std::numeric_limits<uint32_t>::max();
	last_event_index = 0;

	for (uint32_t n = 0; n < rt->size(); ++n) {
		if ((first_event_index == std::numeric_limits<uint32_t>::max()) && ((*rt)[n].timestamp >= _play_start)) {
			/* first one at or after the loop start */
			first_event_index = n;
		}

		if ((last_event_index == 0) && ((*rt)[n].timestamp > _play_end)) {
			/* first one at or after the loop end */
			last_event_index = n; /* exclusive end */
		}
	}

	if (last_event_index == 0) {
		last_event_index = rt->size();
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 first index %3 last index %4 of %5\n", _box.order(), index(), first_event_index, last_event_index, rt->size()));
}

void
MIDITrigger::adjust_bounds (Temporal::timepos_t const & start, Temporal::timepos_t const & end, Temporal::timecnt_t const & length, Temporal::timecnt_t const & region_length, bool from_region)
{
	if (!from_region && _region) {
		_region->set_length (timecnt_t (region_length, timepos_t (start)));
	}

	_play_start = start.beats();
	_play_end = end.beats();

	/* Note that in theory we may be able to get loop start/end from the
	 * SMF and it could different from the data start/end
	 */

	_loop_start = _play_start;
	_loop_end = _play_end;

	data_length = region_length.beats();
	_follow_length = Temporal::BBT_Offset (0, region_length.beats().get_beats(), 0);
	set_length (timecnt_t (length));

	setup_event_indices ();

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 new bounds %3..%4 %5..%6 len %7 of %7\n", _box.order(), index(), _play_start, _play_end, _loop_start, _loop_end, length, rt_midibuffer.load()->size()));
}

void
MIDITrigger::_arm (Temporal::BBT_Offset const & duration)
{
	Trigger::_arm (duration);
}

void
MIDITrigger::disarm ()
{
	Trigger::disarm ();
}

void
MIDITrigger::captured (SlotArmInfo& ai)
{
	if (ai.midi_buf->size() == 0) {
		disarm ();
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 captured but with no MIDI data\n", _box.order(), index()));
		return;
	}

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 captured %3 of MIDI\n", _box.order(), index(), ai.captured));

	samplecnt_t pre_capture = ai.start_samples - ai.pre_start_samples;
	/* Hypnomix: as AudioTrigger::captured(), never a negative pre-roll */
	if (pre_capture < 0) {
		pre_capture = 0;
	}
	samplecnt_t capture_adjust = pre_capture;
	Track* trk = static_cast<Track*> (_box.owner());

	switch (trk->alignment_style()) {
	case CaptureTime:
		break;
	case ExistingMaterial:
		capture_adjust += _box.capture_offset() + _box.playback_offset();
		break;
	}

	/* Move ownership of the MIDI buffer from the SlotArmInfo (where it was
	 * captured) to our own rt_midibuffer pointer.
	 */

	ai.midi_buf = rt_midibuffer.exchange (ai.midi_buf);

	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use());
	timecnt_t dur = tmap->convert_duration (timecnt_t (ai.captured), timepos_t (ai.start_samples), Temporal::BeatTime);

	samplepos_t len = ai.captured - capture_adjust;
	timecnt_t region_dur = tmap->convert_duration (timecnt_t (len), timepos_t (ai.start_samples), Temporal::BeatTime);

	/* Move ownership of the MIDI buffer from the SlotArmInfo (where it was
	 * captured) to our own rt_midibuffer pointer.
	 */
	adjust_bounds (timepos_t::zero (Temporal::BeatTime), timepos_t (dur.beats()), dur, region_dur, false);

	iter = 0;
	_follow_action0 = FollowAction::Again;

	/* XXXX need a set of choices for what the next thing to do here is */

	/* start playing */
	if (!finishing_on_transport_stop && !_box.session().transport_stopped_or_stopping ()) {
		_box.queue_explict (index());
	}

	/* Meanwhile, build a new source and region from the data now in rt_midibuffer */

	// std::cerr << "capture done, ask for a source of length " << dur.beats().str() << std::endl;
	TriggerBox::worker->request_build_source (this, timecnt_t (dur.beats()), timepos_t (ai.start_beats), pre_capture);

	disarm ();
}

void
MIDITrigger::set_used_channels (Evoral::SMF::UsedChannels used)
{
	if (ui_state.used_channels != used) {

		const unsigned int odd_g = ui_state_write_begin (ui_state.generation);
		ui_state.used_channels = used;
		ui_state_write_end (ui_state.generation, odd_g);

		send_property_change (ARDOUR::Properties::used_channels);
		_box.session().set_dirty();
	}
}

void
MIDITrigger::set_channel_map (int channel, int target)
{
	if (channel < 0 || channel >= 16) {
		return;
	}

	if (target < 0 || target >= 16) {
		return;
	}

	if (_channel_map[channel] != target) {
		_channel_map[channel] = target;
		send_property_change (Properties::channel_map);
	}
}

void
MIDITrigger::unset_channel_map (int channel)
{
	if (channel < 0 || channel >= 16) {
		return;
	}

	if (_channel_map[channel] >= 0) {
		_channel_map[channel] = -1;
		send_property_change (Properties::channel_map);
	}
}

int
MIDITrigger::channel_map (int channel)
{
	if (channel < 0 || channel >= 16) {
		return -1;
	}
	return _channel_map[channel];
}

void
MIDITrigger::set_patch_change (Evoral::PatchChange<MidiBuffer::TimeType> const & pc)
{
	/* this must recreate the behavior of TRIGGER_SET, but it requires special handling because its an array */
	/* specifically, we need to make sure and set the ui_state as well as the internal property, so the triggerbox won't overwrite these changes when it loads the trigger state */
	assert (pc.is_set());

	const unsigned int odd_g = ui_state_write_begin (ui_state.generation);
	ui_state.patch_change[pc.channel()] = pc;
	ui_state_write_end (ui_state.generation, odd_g);

	send_property_change (Properties::patch_change);
}

void
MIDITrigger::unset_all_patch_changes ()
{
	/* this must recreate the behavior of TRIGGER_SET, but it requires special handling because its an array */
	/* specifically, we need to make sure and set the ui_state as well as the internal property, so the triggerbox won't overwrite these changes when it loads the trigger state */
	const unsigned int odd_g = ui_state_write_begin (ui_state.generation);
	for (uint8_t chn = 0; chn < 16; ++chn) {
		if (ui_state.patch_change[chn].is_set ()) {
			ui_state.patch_change[chn].unset ();
		}
	}
	ui_state_write_end (ui_state.generation, odd_g);

	send_property_change (Properties::patch_change);
}

void
MIDITrigger::unset_patch_change (uint8_t channel)
{
	/* this must recreate the behavior of TRIGGER_SET_DIRECT, but it requires special handling because its an array */
	/* specifically, we need to make sure and set the ui_state as well as the internal property, so the triggerbox won't overwrite these changes when it loads the trigger state */
	assert (channel < 16);

	const unsigned int odd_g = ui_state_write_begin (ui_state.generation);
	if (ui_state.patch_change[channel].is_set()) {
		ui_state.patch_change[channel].unset ();
	}
	ui_state_write_end (ui_state.generation, odd_g);

	send_property_change (Properties::patch_change);
}

bool
MIDITrigger::patch_change_set (uint8_t channel) const
{
	assert (channel < 16);
	return ui_state.patch_change[channel].is_set();
}

Evoral::PatchChange<MidiBuffer::TimeType> const
MIDITrigger::patch_change (uint8_t channel) const
{
	Evoral::PatchChange<MidiBuffer::TimeType> ret;

	assert (channel < 16);
	if (ui_state.patch_change[channel].is_set()) {
		ret = ui_state.patch_change[channel];
	}

	return ret;
}


bool
MIDITrigger::probably_oneshot () const
{
	/* XXX fix for short chord stabs */
	return false;
}

void
MIDITrigger::start_and_roll_to (samplepos_t start_pos, samplepos_t end_position, uint32_t cnt)
{
	Trigger::start_and_roll_to (start_pos, end_position, *this, &MIDITrigger::midi_run<false>, cnt);
}

timepos_t
MIDITrigger::compute_end (Temporal::TempoMap::SharedPtr const & tmap, Temporal::BBT_Time const & transition_bbt, samplepos_t transition_sample, Temporal::Beats & effective_length)
{
	const Temporal::BBT_Argument transition_bba (superclock_t (0), transition_bbt);

	Temporal::Beats end_by_follow_length = tmap->quarters_at (tmap->bbt_walk (transition_bba, _follow_length));
	Temporal::Beats end_by_data_length = tmap->quarters_at (tmap->bbt_walk (transition_bba, Temporal::BBT_Offset (0, data_length.get_beats(), data_length.get_ticks())));

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 ends: TB %2 FL %3 EBFL %4 DL %5 EBDL %6 tbbt %7 fl %8\n",
	                                              index(), transition_beats, _follow_length, end_by_follow_length, data_length, end_by_data_length, transition_bbt, _follow_length));
	Temporal::BBT_Offset q (TriggerBox::resolve_quantization (_quantization));

	if (launch_style() != Repeat || q.bars < 0 || (q == Temporal::BBT_Offset())) {

		if (internal_use_follow_length()) {
			final_beat = end_by_follow_length;
			effective_length = tmap->bbtwalk_to_quarters (transition_bba, _follow_length);
		} else {
			final_beat = end_by_data_length;
			effective_length = tmap->bbtwalk_to_quarters (transition_bba, Temporal::BBT_Offset (0, data_length.get_beats(), data_length.get_ticks()));
		}

	} else {

		final_beat = tmap->quarters_at (tmap->bbt_walk (transition_bba, q));
		effective_length = tmap->bbtwalk_to_quarters (transition_bba, q);
	}

	timepos_t e (final_beat);

	final_process_index = std::max<samplecnt_t> (0, tmap->sample_at (final_beat) - transition_sample);

	return e;
}

SegmentDescriptor
MIDITrigger::get_segment_descriptor () const
{
	SegmentDescriptor sd;

	if (_region->tempo()) {
		sd.set_extent (Temporal::Beats(), _region->length().beats());
		sd.set_tempo (_region->tempo().value());
	}
	return sd;
}

void
MIDITrigger::_startup (BufferSet& bufs, pframes_t dest_offset, Temporal::BBT_Offset const & start_quantization)
{
	Trigger::_startup (bufs, dest_offset, start_quantization);

	MidiBuffer* mb  = 0;

	if (bufs.count().n_midi() != 0) {
		mb = &bufs.get_midi (0);
	}

	/* Possibly inject patch changes, if set */

	for (int chn = 0; chn < 16; ++chn) {
		if (_used_channels.test(chn) && allow_patch_changes() && _patch_change[chn].is_set()) {
			_patch_change[chn].set_time (dest_offset);
			DEBUG_TRACE (DEBUG::MidiTriggers, string_compose ("Injecting patch change c:%1 b:%2 p:%3\n", (uint32_t) _patch_change[chn].channel(), (uint32_t) _patch_change[chn].bank(), (uint32_t) _patch_change[chn].program()));
			for (int msg = 0; msg < _patch_change[chn].messages(); ++msg) {
				if (mb) {
					mb->insert_event (_patch_change[chn].message (msg));
					_box.tracker->track (_patch_change[chn].message (msg).buffer());
				}
			}
		}
	}
}

void
MIDITrigger::jump_start ()
{
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use ());
	const samplepos_t at_sample = (final_beat > Temporal::Beats ())
		? tmap->sample_at (final_beat)
		: _box.session ().transport_sample ();
	jump_start_at (at_sample);
}

void
MIDITrigger::jump_start_at (samplepos_t at_sample)
{
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use ());
	Temporal::Beats legato_b (_legato_offset.beats, _legato_offset.ticks);
	if (legato_b > Temporal::Beats () && data_length > Temporal::Beats ()) {
		legato_b = legato_b % data_length;
	} else {
		legato_b = Temporal::Beats ();
	}
	const Temporal::Beats now_b = tmap->quarters_at_sample (at_sample);
	transition_beats   = (now_b > legato_b) ? (now_b - legato_b) : Temporal::Beats ();
	transition_samples = tmap->sample_at (transition_beats);
	_transition_bbt    = tmap->bbt_at (transition_beats);

	Trigger::jump_start ();
	retrigger ();

	Temporal::Beats elen_ignored;
	(void) compute_end (tmap, _transition_bbt, transition_samples, elen_ignored);
	process_index = std::max<samplepos_t> (0, at_sample - transition_samples);
}

void
MIDITrigger::shutdown (BufferSet& bufs, pframes_t dest_offset)
{
	Trigger::shutdown (bufs, dest_offset);

	if (bufs.count().n_midi()) {
		MidiBuffer& mb (bufs.get_midi (0));
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 shutdown, resolve notes @ %2\n", index(), dest_offset));
		_box.tracker->resolve_notes (mb, dest_offset);
	}

	_box.tracker->reset ();
}

void
MIDITrigger::jump_stop (BufferSet& bufs, pframes_t dest_offset)
{
	Trigger::jump_stop (bufs, dest_offset);

	MidiBuffer& mb (bufs.get_midi (0));
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 jump stop, resolve notes @ %2\n", index(), dest_offset));
	_box.tracker->resolve_notes (mb, dest_offset);

	retrigger ();
}

XMLNode&
MIDITrigger::get_state () const
{
	XMLNode& node (Trigger::get_state());

	node.set_property (X_("start"), start_offset());

	std::string uchan = string_compose ("%1", _used_channels.to_ulong());
	node.set_property (X_("used-channels"), uchan);

	XMLNode* patches_node = 0;

	for (int chn = 0; chn < 16; ++chn) {
		if (_patch_change[chn].is_set()) {
			if (!patches_node) {
				patches_node = new XMLNode (X_("PatchChanges"));
			}
			XMLNode* patch_node = new XMLNode (X_("PatchChange"));
			patch_node->set_property (X_("channel"), _patch_change[chn].channel());
			patch_node->set_property (X_("bank"), _patch_change[chn].bank());
			patch_node->set_property (X_("program"), _patch_change[chn].program());

			patches_node->add_child_nocopy (*patch_node);
		}
	}

	if (patches_node) {
		node.add_child_nocopy (*patches_node);
	}

	std::string cmstr;

	for (int chn = 0; chn < 16; ++chn) {
		char buf[4];

		if (chn > 0) {
			cmstr += ',';
		}

		snprintf (buf, sizeof (buf), "%d", _channel_map[chn]);
		cmstr += buf;
	}

	node.set_property (X_("channel-map"), cmstr);

	return node;
}

int
MIDITrigger::set_state (const XMLNode& node, int version)
{
	timepos_t t;

	if (Trigger::set_state (node, version)) {
		return -1;
	}

	std::string uchan;
	if (node.get_property (X_("used-channels"), uchan)) {
	} else {
		unsigned long ul;
		std::stringstream ss (uchan);
		ss >> ul;
		if (!ss) {
			return -1;
		}
		set_used_channels( Evoral::SMF::UsedChannels(ul) );
	}

	node.get_property (X_("start"), t);
	Temporal::Beats b (t.beats());
	/* XXX need to deal with bar offsets */
	_start_offset = Temporal::BBT_Offset (0, b.get_beats(), b.get_ticks());

	XMLNode* patches_node = node.child (X_("PatchChanges"));

	if (patches_node) {
		XMLNodeList const & children = patches_node->children();
		for (auto const & child : children) {
			if (child->name() == X_("PatchChange")) {
				int c, p, b;
				if (child->get_property (X_("channel"), c) &&
				    child->get_property (X_("program"), p) &&
				    child->get_property (X_("bank"), b)) {
					_patch_change[c] = Evoral::PatchChange<MidiBuffer::TimeType> (0, c, p, b);
				}
			}
		}
	}

	std::string cmstr;

	if (node.get_property (X_("channel-map"), cmstr)) {
		std::stringstream ss (cmstr);
		char comma;
		for (int chn = 0; chn < 16; ++chn) {
			ss >> _channel_map[chn];
			if (!ss) {
				break;
			}
			ss >> comma;
			if (!ss) {
				break;
			}
		}
	}

	/* we've changed our internal values; we need to update our queued UIState or they will be lost when UIState is applied */
	copy_to_ui_state ();

	return 0;
}

void
MIDITrigger::set_start (timepos_t const & s)
{
	/* XXX need to handle bar offsets */
	Temporal::Beats b (s.beats());
	_start_offset = Temporal::BBT_Offset (0, b.get_beats(), b.get_ticks());
}

void
MIDITrigger::set_end (timepos_t const & e)
{
	/* XXX need to handle bar offsets */
	set_length (timecnt_t (e.beats() - Temporal::Beats (_start_offset.beats, _start_offset.ticks), start_offset()));
}

void
MIDITrigger::set_legato_offset (timepos_t const & offset)
{
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use ());
	Temporal::Beats b = offset.is_beats ()
		? offset.beats ()
		: tmap->quarters_at_sample (std::max<samplepos_t> (0, offset.samples ()));
	_legato_offset = Temporal::BBT_Offset (0, b.get_beats(), b.get_ticks());
}

timepos_t
MIDITrigger::start_offset () const
{
	/* XXX single meter assumption */

	Temporal::Meter const &m = Temporal::TempoMap::use()->meter_at (Temporal::Beats (0, 0));
	return timepos_t (m.to_quarters (_start_offset));
}

void
MIDITrigger::set_length (timecnt_t const & newlen)
{

}

void
MIDITrigger::estimate_midi_patches ()
{
	/* first, initialize all our slot's patches to GM defaults, to make playback deterministic */
	for (uint8_t chan = 0; chan < 16; ++chan) {
		_patch_change[chan].set_channel (chan);
		_patch_change[chan].set_bank (chan == 9 ? 120 : 0);
		_patch_change[chan].set_program (0);
	}

	std::shared_ptr<SMFSource> smfs = std::dynamic_pointer_cast<SMFSource> (_region->source(0));
	if (smfs) {
		/* second, apply any patches that the Auditioner has in its memory
		 * ...this handles the case where the user chose patches for a file that itself lacked patch-settings
		 * (it's possible that the user didn't audition the actual file they dragged in, but this is still the best starting-point we have)
		 * */
		std::shared_ptr<ARDOUR::Auditioner> aud = _box.session().the_auditioner();
		if (aud) {
			for (uint8_t chan = 0; chan < 16; ++chan) {
				if (aud->patch_change (chan).is_set()) {
					_patch_change[chan] = aud->patch_change (chan);
				}
			}
		}

		/* thirdly, apply the patches from the file itself (if it has any) */
		std::shared_ptr<MidiModel> model = smfs->model();
		for (auto const & patch : model->patch_changes()) {
			if (patch->is_set()) {
				int chan = patch->channel();  /* behavior is undefined for SMF's with multiple patch changes. I'm not sure that we care */
				_patch_change[chan].set_channel (patch->channel());
				_patch_change[chan].set_bank (patch->bank());
				_patch_change[chan].set_program (patch->program());
			}
		}

		/* finally, store the used_channels so the UI can show patches only for those chans actually used */
		DEBUG_TRACE (DEBUG::MidiTriggers, string_compose ("%1 estimate_midi_patches(), using channels %2\n", name(), smfs->used_channels().to_string().c_str()));
		_used_channels = smfs->used_channels();
	}

	//we've changed some of our internal values; the calling code must call copy_to_ui_state ... ::set_region_in_worker_thread  does it

}

int
MIDITrigger::set_region_in_worker_thread_from_capture (std::shared_ptr<Region> r)
{
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 setting region from worker thread, from capture\n", _box.order(), index()));

	assert (r);

	std::shared_ptr<MidiRegion> mr = std::dynamic_pointer_cast<MidiRegion> (r);

	if (!mr) {
		return -1;
	}

	set_region_internal (r);
	set_name (mr->name());

	/* We do not need to call adjust_bounds() here because the values were
	 * set (and have not changed) when ::captured() was called.
	 */

	_model = mr->model();
	_model->ContentsChanged.connect_same_thread (content_connection, std::bind (&MIDITrigger::model_contents_changed, this));

	estimate_midi_patches ();

	/* we've changed some of our internal values; we need to update our queued UIState or they will be lost when UIState is applied */
	copy_to_ui_state ();

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 loaded midi region, span is %2 rlen is  %3\n", name(), data_length, _region->length().beats().str()));

	send_property_change (ARDOUR::Properties::region);

	box().RegionCaptured (this);

	return 0;
}

int
MIDITrigger::set_region_in_worker_thread (std::shared_ptr<Region> r)
{
	if (!r) {
		set_region_internal (r);
		content_connection.disconnect ();
		RTMidiBufferBeats* old = rt_midibuffer.exchange (nullptr);
		delete old;
		_model.reset ();
		set_name ("");
		send_property_change (ARDOUR::Properties::region);
		return 0;
	}

	std::shared_ptr<MidiRegion> mr = std::dynamic_pointer_cast<MidiRegion> (r);

	if (!mr) {
		return -1;
	}

	set_region_internal (r);
	set_name (mr->name());

	_model = mr->model();
	_model->ContentsChanged.connect_same_thread (content_connection, std::bind (&MIDITrigger::model_contents_changed, this));

	_play_start = _region->start().beats ();
	_play_end = _region->start().beats () + _region->length().beats();
	_loop_start = _play_start;
	_loop_end = _play_end;
	data_length = _play_end - _play_start;

	model_contents_changed ();

	/* bounds will be reset when pending request is swapped in from RT thread */

	estimate_midi_patches ();

	/* we've changed some of our internal values; we need to update our queued UIState or they will be lost when UIState is applied */
	copy_to_ui_state ();

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 loaded midi region, span is %2\n", name(), data_length));

	send_property_change (ARDOUR::Properties::region);

	return 0;
}

void
MIDITrigger::retrigger ()
{
	Trigger::retrigger ();

	update_properties ();

	iter = first_event_index;
	RTMidiBufferBeats* rtmb (rt_midibuffer.load ());
	if (rtmb && _legato_offset != Temporal::BBT_Offset () && data_length > Temporal::Beats ()) {
		Temporal::Beats legato_b (_legato_offset.beats, _legato_offset.ticks);
		legato_b = legato_b % data_length;
		const Temporal::Beats region_start = _region ? _region->start ().beats () : Temporal::Beats ();
		while (iter < rtmb->size () && iter < last_event_index) {
			RTMidiBufferBeats::Item const & item ((*rtmb)[iter]);
			if (item.timestamp >= region_start + legato_b) {
				break;
			}
			++iter;
		}
	}
	_legato_offset = Temporal::BBT_Offset ();
	last_event_beats = Temporal::Beats();
	last_event_samples = 0;
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 retriggered to start, ts = %2\n", _index, transition_beats));
}

void
MIDITrigger::tempo_map_changed ()
{
	/* called from process context, but before Session::process(), and only
	 * on an active trigger.
	 */

	iter = first_event_index;
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use());
	const timepos_t region_start_time = _region->start();
	const Temporal::Beats region_start = region_start_time.beats();
	RTMidiBufferBeats* rtmb (rt_midibuffer.load());

	while (iter < rtmb->size()) {

		/* Find the first event whose sample time is equal-to or
		 * greater than the last played event sample. That is the
		 * event we wish to use next, after the tempo map change.
		 *
		 * Note that the sample time is being computed with the *new*
		 * tempo map, while last_event_samples we computed with the old
		 * one.
		 */

		RTMidiBufferBeats::Item const & item ((*rtmb)[iter]);
		// const Temporal::Beats iter_timeline_beats =
		Temporal::Beats iter_timeline_beats = transition_beats + (item.timestamp - region_start);
		samplepos_t iter_timeline_samples = tmap->sample_at (iter_timeline_beats);

		if (iter_timeline_samples >= last_event_samples) {
			break;
		}

		++iter;
	}

	if (iter < rtmb->size()) {
		Temporal::Beats elen_ignored;
		(void) compute_end (tmap, _transition_bbt, transition_samples, elen_ignored);
	}

	map_change = true;
}

Trigger::PendingSwap*
MIDITrigger::pending_factory () const
{
	return new MIDIPendingSwap;
}

int
MIDITrigger::load_pending_data (PendingSwap& ps)
{
	MIDIPendingSwap* mps (dynamic_cast<MIDIPendingSwap*> (&ps));
	assert (mps);
	assert (mps->rt_midibuffer);
	_model->render (_model->read_lock(), *mps->rt_midibuffer);
	return 0;
}

MIDITrigger::MIDIPendingSwap::MIDIPendingSwap ()
	: rt_midibuffer (new RTMidiBufferBeats)
{
}

void
MIDITrigger::model_contents_changed ()
{
	MIDIPendingSwap* pending = new MIDIPendingSwap;

	pending->play_start = _play_start;
	pending->play_end = _play_end;
	pending->loop_start = _loop_start;
	pending->loop_end = _loop_end;
	pending->length = data_length;

	_model->render (_model->read_lock(), *pending->rt_midibuffer);

	/* And set it. RT thread will find this and do what needs to be done */

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 pushed pending swap @ %3 for model contents change\n", _box.order(), index(), pending));
	pending_swap.store (pending);

	/* Clean up a previous RT midi buffer swap */

	PendingSwap* old = old_pending_swap.exchange (nullptr);

	if (old) {
		delete old;
	}
}

template<bool in_process_context>
pframes_t
MIDITrigger::midi_run (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample,
                       Temporal::Beats const & start_beats, Temporal::Beats const & end_beats,
                       pframes_t nframes, pframes_t dest_offset, double bpm, pframes_t& quantize_offset)
{
	/* We can get here if our Triggerbox is in an inactive track, and some
	   transport operations (load, stop) are called. That's OK, but the
	   route must be inactive. A null rt_midibuffer value in any condition
	   is a coding error.
	*/

	if (!rt_midibuffer) {

		if (!_region) {
			return nframes;
		}

		Route* rt = static_cast<Route*> (box().owner());

		if (!rt || !rt->active()) {
			return nframes;
		}

		assert (false);
	}

	MidiBuffer* mb (in_process_context? &bufs.get_midi (0) : nullptr);
	typedef Evoral::Event<MidiModel::TimeType> MidiEvent;
	const timepos_t region_start_time = _region ? _region->start() : timepos_t::zero (Temporal::BeatTime);
	const Temporal::Beats region_start = region_start_time.beats();
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use());

	last_event_samples = end_sample;

	/* see if we're going to start or stop or retrigger in this run() call */
	const Trigger::State state_before_transition = _state;
	quantize_offset = 0;
	maybe_compute_next_transition (start_sample, start_beats, end_beats, nframes, quantize_offset);
	const pframes_t orig_nframes = nframes;
	RTMidiBufferBeats* rtmb (rt_midibuffer.load());

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 after checking for transition, state = %2 iter @ %3 total %4\n", name(), enum_2_string (_state), iter, rtmb->size()));

	if (in_process_context && state_before_transition == WaitingForRetrigger && _state == Running) {
		_box.tracker->resolve_notes (*mb, dest_offset);
	}

	switch (_state) {
	case Stopped:
	case WaitingToStart:
		return nframes;
	case Running:
	case WaitingForRetrigger:
	case WaitingToStop:
	case WaitingToSwitch:
	case Stopping:
		break;
	}

	/* Hypnomix: silence Arrangement MIDI events at/after the exact quantized
	 * start boundary when transitioning out of WaitingToStart.
	 */
	if (in_process_context && state_before_transition == WaitingToStart && orig_nframes > 0) {
		bufs.silence (orig_nframes, dest_offset + quantize_offset);
	}

	if (orig_nframes == 0) {
		if (in_process_context && _state == Stopping) {
			_box.tracker->resolve_notes (*mb, dest_offset);
		}
		if (_state == Stopped || _state == Stopping) {
			when_stopped_during_run (bufs, dest_offset);
		}
		map_change = false;
		return 0;
	}

	Temporal::Beats last_event_timeline_beats = final_beat; /* will indicate "done" if there is nothing to do */

	while (iter < rtmb->size() && !_playout) {

		RTMidiBufferBeats::Item const & item ((*rtmb)[iter]);
		DEBUG_TRACE (DEBUG::TriggerStop, string_compose ("Looking at event #%1 transition @ %2 was %3 rs %4\n",  iter, item.timestamp, transition_beats, region_start));

		/* Event times are in beats, relative to start of source
		 * file. We need to conv+ert to region-relative time, and then
		 * a session timeline time, which is defined by the time at
		 * which we last transitioned (in this case, to being active)
		 */

		Temporal::Beats maybe_last_event_timeline_beats = transition_beats + (item.timestamp - region_start);

		/* check that the event is within the bounds for this run() call */

		if (maybe_last_event_timeline_beats < start_beats) {
			DEBUG_TRACE (DEBUG::TriggerStop, string_compose ("out1, mletb = %1 start @ %2, from tb %3 rs %4\n", maybe_last_event_timeline_beats, start_beats.str(), transition_beats.str(), region_start.str()));
			++iter;
			continue;
		}

		if (iter >= last_event_index) {
			iter = rtmb->size();
			DEBUG_TRACE (DEBUG::TriggerStop, "out2\n");
			break;
		}

		if (maybe_last_event_timeline_beats > final_beat) {
			iter = rtmb->size();
			DEBUG_TRACE (DEBUG::TriggerStop, "out3\n");
			break;
		}

		if (maybe_last_event_timeline_beats >= end_beats) {
			DEBUG_TRACE (DEBUG::TriggerStop, string_compose ("out4, mletb = %1 start @ %2, from tb %3 rs %4\n", maybe_last_event_timeline_beats, end_beats.str(), transition_beats.str(), region_start.str()));
			break;
		}

		/* Now get the sample position of the event, on the timeline */

		const samplepos_t timeline_samples = tmap->sample_at (maybe_last_event_timeline_beats);

		DEBUG_TRACE (DEBUG::TriggerStop, string_compose ("Plays at %1\n", timeline_samples));

		uint32_t evsize;
		uint8_t const * buf = rtmb->bytes (item, evsize);

		if (in_process_context) { /* compile-time const expr */

			/* Now we have to convert to a position within the buffer we
			 * are writing to.
			 */
			samplepos_t buffer_samples;

			/* HACK time: in the argument list, we have

			   start_sample, end_sample: computed from Session::process()
			   adjusted by latency

			   start_beats, end_beats: computed from the above two
			   sample values, using the tempo map.

			   When we compute the buffer/sample offset for event, we are
			   converting from beats to samples, the opposite direction of
			   the computation of start/end_beats from
			   start/end_sample.

			   These conversions are not reversible (the precision
			   of audio time exceeds that of music time). As a
			   result, we may end up in a situation where the beat
			   position of the event confirms that it is to be
			   delivered within this ::run() call, but the sample
			   value says that it was to be delivered in the
			   previous call. As an example, given some tempo map
			   parameters, start_sample 6160 converts to 0:536, but
			   event time 0:536 converts to 6156 (earlier by 4
			   samples).

			   We consider the beat position to be "more canonical"
			   than the sample position, and so if this happens,
			   treat the event as occuring at start_sample, not
			   before it.

			   Note that before this test, we've already
			   established that the event time in beats is within range.
			*/


			if (timeline_samples < start_sample) {
				buffer_samples = dest_offset;
			} else {

				/* (timeline_samples - start_sample) gives us the
				 * sample offset from the start of our run() call. But
				 * since we may be executing after another trigger in
				 * the same process() cycle, we must take dest_offset
				 * into account to get an actual buffer position.
				 */

				buffer_samples = (timeline_samples - start_sample) + dest_offset;
			}

			assert (buffer_samples >= 0);

			Evoral::Event<MidiBuffer::TimeType> ev (Evoral::MIDI_EVENT, buffer_samples, evsize, const_cast<uint8_t*>(buf), false);
			uint8_t old_gain = 0xff;
			uint8_t old_note = 0xff;
			const int pitch_st = _semitones.load (std::memory_order_relaxed);
			if (pitch_st != 0 && ev.is_note ()) {
				old_note = ev.note ();
				int transposed = std::max (0, std::min (127, static_cast<int> (old_note) + pitch_st));
				ev.set_note (static_cast<uint8_t> (transposed));
			}

			if (_gain != 1.0f && ev.is_note()) {
				/* We must save and restore the event gain
				   value because we're modifying it in place,
				   not in a copy of the event. If we don't do
				   this then each subsequent call to
				   scale_velocity() moves it closer to 0 or 127
				*/
				old_gain = ev.velocity ();
				ev.scale_velocity (_gain);
			}

			int chn = ev.channel();

			if (_channel_map[ev.channel()] > 0) {
				ev.set_channel (_channel_map[chn]);
			}

			if (ev.is_pgm_change() || (ev.is_cc() && ((ev.cc_number() == MIDI_CTL_LSB_BANK) || (ev.cc_number() == MIDI_CTL_MSB_BANK)))) {
				if (!allow_patch_changes ()) {
					/* do not send ANY patch or bank messages, just skip them */
					DEBUG_TRACE (DEBUG::MidiTriggers, string_compose ("Ignoring patch change on chn:%1\n", (uint32_t) _patch_change[chn].channel()));
					++iter;
					continue;
				} else if ( _patch_change[chn].is_set() ) {
					/* from this context we don't know if a pgm message in the midi buffer is from the file or from triggerbox */
					/* so when a bank or pgm message is recognized, just replace it with the desired patch */
					DEBUG_TRACE (DEBUG::MidiTriggers, string_compose ("Replacing patch change c:%1 b:%2 p:%3\n", (uint32_t) _patch_change[chn].channel(), (uint32_t) _patch_change[chn].bank(), (uint32_t) _patch_change[chn].program()));
					if (ev.is_cc() && (ev.cc_number() == MIDI_CTL_MSB_BANK)) {
						ev.set_cc_value(_patch_change[chn].bank_msb());
					} else if (ev.is_cc() && (ev.cc_number() == MIDI_CTL_LSB_BANK)) {
						ev.set_cc_value(_patch_change[chn].bank_lsb());
					} else if (ev.is_pgm_change()) {
						ev.set_pgm_number(_patch_change[chn].program());
					}
				}
			}

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("given et %1 TS %7 rs %8 ts %2 bs %3 ss %4 do %5, inserting %6\n", maybe_last_event_timeline_beats, timeline_samples, buffer_samples, start_sample, dest_offset, ev, transition_beats, region_start));
			mb->insert_event (ev);
			_box.tracker->track (ev.buffer ());

			if (old_gain != 0xff) {
				ev.set_velocity (old_gain);
			}
			if (old_note != 0xff) {
				ev.set_note (old_note);
			}
		} else {
			_box.tracker->track (buf);
		}

		last_event_beats = item.timestamp;
		last_event_timeline_beats = maybe_last_event_timeline_beats;

		++iter;
	}


	if (in_process_context && _state == Stopping) { /* first clause is a compile-time constexpr */
		const pframes_t resolve_at = (nframes > 0) ? (dest_offset + nframes - 1) : dest_offset;
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 was stopping, now stopped, resolving notes @ %2\n", index(), resolve_at));
		_box.tracker->resolve_notes (*mb, resolve_at);
	}

	if (iter >= rtmb->size()) {

		/* We reached the end */

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached end, leb %2 les %3 fb %4 dl %5\n", index(), last_event_timeline_beats, last_event_samples, final_beat, data_length));

		/* "final_beat" is an inclusive end of the trigger, not
		 * exclusive, so we must use <= here. That is, any last event
		 * (remember, iter == rt_midibuffer->size() here, so we have already read
		 * through the entire RTMidiBuffer) that is up to AND INCLUDING
		 * final_beat counts as "haven't reached the end".
		 */

		if (last_event_timeline_beats <= final_beat) {

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 entering playout because ... leb %2 <= fb %3\n", index(), last_event_timeline_beats, final_beat));

			_playout = true;

			if (final_beat > end_beats) {
				/* no more events to come before final_beat,
				 * and that is beyond the end of this ::run()
				 * call. Not finished with playout yet, but
				 * all frames covered.
				 */
				nframes = 0;
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 not done with playout, all frames covered\n", index()));
			} else {
				/* finishing up playout */
				samplepos_t final_process_index = tmap->sample_at (timepos_t (final_beat));

				if (map_change) {
					if ((start_sample > final_process_index) || (final_process_index - start_sample > orig_nframes)) {
						nframes = 0;
						_loop_cnt++;
						_state = Stopping;
					} else {
						nframes = orig_nframes - (final_process_index - start_sample);
					}
				} else {
					nframes = orig_nframes - (final_process_index - start_sample);
					_loop_cnt++;
					_state = Stopped;
				}
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 playout done, nf = %2 fb %3 fs %4 %5 LC %6\n", index(), nframes, final_beat, final_process_index, start_sample, _loop_cnt));
			}

		} else {

			const samplepos_t final_process_index = tmap->sample_at (timepos_t (final_beat));
			const samplecnt_t nproc = (final_process_index - start_sample);

			if (nproc > orig_nframes) {
				/* tempo map changed, probably */
				nframes = nproc > orig_nframes ? 0 : orig_nframes - nproc;
			} else {
				nframes = orig_nframes - nproc;
			}
			_loop_cnt++;
			_state = Stopped;
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 reached final event, now stopped, nf = %2 fb %3 fs %4 %5 LC %6\n", index(), nframes, final_beat, final_process_index, start_sample, _loop_cnt));
		}

	} else {
		/* we didn't reach the end of the MIDI data, ergo we covered
		   the entire timespan passed into us.
		*/
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 did not reach end, nframes left at %2, next event is %3\n", index(), nframes, iter));
		nframes = 0;
	}

	/* tempo map changes could lead to nframes > orig_nframes */

	const samplecnt_t covered_frames = nframes > orig_nframes ? orig_nframes : orig_nframes - nframes;

	process_index += covered_frames;

	if (_state == Stopped || _state == Stopping) {
		when_stopped_during_run (bufs, (dest_offset + covered_frames) ? (dest_offset + covered_frames - 1) : 0);
	}

	map_change = false;

	return covered_frames;
}

/**************/

void
Trigger::make_property_quarks ()
{
	Properties::running.property_id = g_quark_from_static_string (X_("running"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for running = %1\n", Properties::running.property_id));
	Properties::follow_count.property_id = g_quark_from_static_string (X_("follow-count"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for follow_count = %1\n", Properties::follow_count.property_id));
	Properties::use_follow_length.property_id = g_quark_from_static_string (X_("use-follow-length"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for use_follow_length = %1\n", Properties::use_follow_length.property_id));
	Properties::follow_length.property_id = g_quark_from_static_string (X_("follow-length"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for follow_length = %1\n", Properties::follow_length.property_id));
	Properties::capture_duration.property_id = g_quark_from_static_string (X_("capture-duration"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for capture_duration = %1\n", Properties::capture_duration.property_id));
	Properties::legato.property_id = g_quark_from_static_string (X_("legato"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for legato = %1\n", Properties::legato.property_id));
	Properties::velocity_effect.property_id = g_quark_from_static_string (X_("velocity-effect"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for velocity_effect = %1\n", Properties::velocity_effect.property_id));
	Properties::follow_action_probability.property_id = g_quark_from_static_string (X_("follow-action-probability"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for follow_action_probability = %1\n", Properties::follow_action_probability.property_id));
	Properties::quantization.property_id = g_quark_from_static_string (X_("quantization"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for quantization = %1\n", Properties::quantization.property_id));
	Properties::launch_style.property_id = g_quark_from_static_string (X_("launch-style"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for quantization = %1\n", Properties::launch_style.property_id));
	Properties::follow_action0.property_id = g_quark_from_static_string (X_("follow-action-0"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for follow-action-0 = %1\n", Properties::follow_action0.property_id));
	Properties::follow_action1.property_id = g_quark_from_static_string (X_("follow-action-1"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for follow-action-1 = %1\n", Properties::follow_action1.property_id));
	Properties::gain.property_id = g_quark_from_static_string (X_("gain"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for gain = %1\n", Properties::gain.property_id));
	Properties::stretchable.property_id = g_quark_from_static_string (X_("stretchable"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for stretchable = %1\n", Properties::stretchable.property_id));
	Properties::cue_isolated.property_id = g_quark_from_static_string (X_("cue_isolated"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for cue_isolated = %1\n", Properties::cue_isolated.property_id));
	Properties::allow_patch_changes.property_id = g_quark_from_static_string (X_("allow_patch_changes"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for allow_patch_changes = %1\n", Properties::allow_patch_changes.property_id));
	Properties::stretch_mode.property_id = g_quark_from_static_string (X_("stretch_mode"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for stretch_mode = %1\n", Properties::stretch_mode.property_id));
	Properties::patch_change.property_id = g_quark_from_static_string (X_("patch_change"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for patch_change = %1\n", Properties::patch_change.property_id));
	Properties::channel_map.property_id = g_quark_from_static_string (X_("channel_map"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for channel_map = %1\n", Properties::channel_map.property_id));
	Properties::currently_playing.property_id = g_quark_from_static_string (X_("currently_playing"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for currently_playing = %1\n", Properties::currently_playing.property_id));
	Properties::queued.property_id = g_quark_from_static_string (X_("queued"));
	DEBUG_TRACE (DEBUG::Properties, string_compose ("quark for queued = %1\n", Properties::queued.property_id));
}

SlotArmInfo::SlotArmInfo ()
	: slot (nullptr)
	, pre_start_samples (0)
	, start_samples (0)
	, end_samples (0)
	, captured (0)
	, midi_buf (nullptr)
	, stretcher (nullptr)
{
}

SlotArmInfo::~SlotArmInfo()
{
	delete midi_buf;
	delete stretcher;
}

void
SlotArmInfo::reset (Trigger& s)
{
	slot = &s;
	delete midi_buf;
	midi_buf = nullptr;
	delete stretcher;
	stretcher = nullptr;
	count_in_beats = Temporal::Beats ();
	pre_start_beats = Temporal::Beats ();
	pre_start_samples = 0;
	start_samples = 0;
	end_samples = 0;
	start_beats = Temporal::Beats();
	end_beats = Temporal::Beats();
	captured = 0;
}


Temporal::BBT_Offset TriggerBox::_assumed_trigger_duration (4, 0, 0);
TriggerBox::TriggerMidiMapMode TriggerBox::_midi_map_mode (TriggerBox::Custom);
int TriggerBox::_first_midi_note = 60;
std::atomic<int> TriggerBox::active_trigger_boxes (0);
TriggerBoxThread* TriggerBox::worker = 0;
CueRecords TriggerBox::cue_records (256);
static uint64_t
hx_pack_bbt_offset (Temporal::BBT_Offset const & q)
{
	const uint64_t b  = (uint16_t) (int16_t) q.bars;
	const uint64_t bt = (uint16_t) (int16_t) q.beats;
	const uint64_t tk = (uint32_t) (int32_t) q.ticks;
	return (b << 48) | (bt << 32) | tk;
}

static Temporal::BBT_Offset
hx_unpack_bbt_offset (uint64_t v)
{
	const int16_t b  = (int16_t) (uint16_t) (v >> 48);
	const int16_t bt = (int16_t) (uint16_t) ((v >> 32) & 0xffffu);
	const int32_t tk = (int32_t) (uint32_t) (v & 0xffffffffu);
	return Temporal::BBT_Offset (b, bt, tk);
}

std::atomic<bool> TriggerBox::_cue_recording (false);
std::atomic<bool> TriggerBox::_cue_record_regions (true);
std::atomic<bool> TriggerBox::_cue_record_markers (true);
PBD::Mutex TriggerBox::_arr_rec_flush_mutex;
PBD::Mutex TriggerBox::_ui_loop_mutex;
PBD::EventLoop* TriggerBox::_ui_event_loop (nullptr);
std::shared_ptr<std::atomic<bool>> TriggerBox::_ui_session_alive;
std::atomic<int> TriggerBox::_pending_arr_flushes (0);
std::atomic<uint64_t> TriggerBox::_post_record_flush_started (0);
std::atomic<uint64_t> TriggerBox::_post_record_flush_done (0);
std::atomic<bool> TriggerBox::_recorded_since_last_stop (false);
std::atomic<bool> TriggerBox::_any_arr_rec_unflushed (false);
std::atomic<uint64_t> TriggerBox::_arr_rec_gen (1);
std::atomic<uint64_t> TriggerBox::_global_quantization_packed ((uint64_t (uint16_t (1)) << 48));

Temporal::BBT_Offset
TriggerBox::global_quantization ()
{
	return hx_unpack_bbt_offset (_global_quantization_packed.load ());
}

void
TriggerBox::set_global_quantization (Temporal::BBT_Offset const & q)
{
	if (is_global_quantization (q)) {
		return;
	}
	_global_quantization_packed.store (hx_pack_bbt_offset (q));
}

Temporal::BBT_Offset
TriggerBox::resolve_quantization (Temporal::BBT_Offset const & q)
{
	if (is_global_quantization (q)) {
		return global_quantization ();
	}
	return q;
}
PBD::Signal<void()> TriggerBox::CueRecordingChanged;
PBD::Signal<void(Trigger const *)> TriggerBox::RegionCaptured;
PBD::Signal<void(Temporal::Beats)> TriggerBox::CountIn;
std::atomic<bool> TriggerBox::roll_requested (false);
std::atomic<int> TriggerBox::_roll_in_flight (0);
std::atomic<int> TriggerBox::_stop_in_flight (0);
std::atomic<uint64_t> TriggerBox::_stop_enqueued_seq (0);
std::atomic<uint64_t> TriggerBox::_stop_acked_seq (0);
uint64_t TriggerBox::_stop_seen_prev1 (0);
uint64_t TriggerBox::_stop_seen_prev2 (0);
bool TriggerBox::_learning = false;
TriggerBox::CustomMidiMap TriggerBox::_custom_midi_map;
std::pair<int,int> TriggerBox::learning_for;
PBD::Signal<void()> TriggerBox::TriggerMIDILearned;

std::shared_ptr<MIDI::Parser> TriggerBox::input_parser;
PBD::ScopedConnectionList TriggerBox::static_connections;
PBD::ScopedConnection TriggerBox::midi_input_connection;
std::shared_ptr<MidiPort> TriggerBox::current_input;
PBD::Signal<void(PBD::PropertyChange,int)> TriggerBox::TriggerBoxPropertyChange;
PBD::Mutex TriggerBox::_bindings_mutex;

typedef std::map <std::shared_ptr<Region>, std::shared_ptr<Trigger::UIState>> RegionStateMap;
RegionStateMap enqueued_state_map;

void
TriggerBox::init ()
{
	worker = new TriggerBoxThread;
	TriggerBoxThread::init_request_pool ();
	init_pool ();
}

void
TriggerBox::static_init (Session & s)
{
	input_parser = std::shared_ptr<MIDI::Parser>(new MIDI::Parser); /* leak */
	Config->ParameterChanged.connect_same_thread (static_connections, std::bind (&TriggerBox::static_parameter_changed, _1));
	input_parser->any.connect_same_thread (midi_input_connection, std::bind (&TriggerBox::midi_input_handler, _1, _2, _3, _4));
	std::dynamic_pointer_cast<MidiPort> (s.trigger_input_port())->set_trace (input_parser);
	std::string const& dtip (Config->get_default_trigger_input_port());
	if (!dtip.empty () && s.engine().get_port_by_name (dtip)) {
		s.trigger_input_port()->connect (dtip);
	}
	{
		PBD::Mutex::Lock lm (_ui_loop_mutex);
		if (_ui_session_alive) {
			_ui_session_alive->store (false);
		}
		_ui_event_loop    = PBD::EventLoop::get_event_loop_for_thread ();
		_ui_session_alive = std::make_shared<std::atomic<bool>> (true);
		std::shared_ptr<std::atomic<bool>> alive_tok = _ui_session_alive;
		auto mark_dead = [alive_tok] () {
			PBD::Mutex::Lock lm2 (_ui_loop_mutex);
			alive_tok->store (false);
			if (_ui_session_alive == alive_tok) {
				_ui_event_loop = nullptr;
				_ui_session_alive.reset ();
			}
		};
		Port::PortSignalDrop.connect_same_thread (static_connections, mark_dead);
		s.DropReferences.connect_same_thread (static_connections, mark_dead);
	}
	_post_record_flush_done.store (_post_record_flush_started.load (std::memory_order_acquire), std::memory_order_release);
	_recorded_since_last_stop.store (false, std::memory_order_relaxed);
	_any_arr_rec_unflushed.store (false, std::memory_order_release);
}

void
TriggerBox::send_property_change (PBD::PropertyChange pc)
{
	PropertyChanged (pc);
	TriggerBoxPropertyChange (pc, _order);
}

TriggerBox::TriggerBox (Session& s, DataType dt)
	: Processor (s, _("TriggerBox"), Temporal::TimeDomainProvider (Temporal::BeatTime))
	, tracker (dt == DataType::MIDI ? new MidiStateTracker : nullptr)
	, _data_type (dt)
	, _order (-1)
	, explicit_queue (128)
	, _currently_playing (0)
	, _stop_all (false)
	, _active_scene (-1)
	, _active_slots (0)
	, _recount_slots (false)
	, _actively_playing (false)
	, _started_playing (false)
	, _bta_cleared (false)
	, _playing_snapshot (((uint64_t) (uint32_t) Trigger::Stopped << 32) | (uint64_t) (uint32_t) (int32_t) (-1))
	, _locate_armed (false)
	, _cancel_locate_armed (false)
	, _fast_forwarding (false)
	, _record_state (Disabled)
	, requests (1024)
	, _arm_info (nullptr)
	, _gui_feed_fifo (std::min<size_t> (64000, std::max<size_t> (s.sample_rate() / 10, 2 * AudioEngine::instance()->raw_buffer_size (DataType::MIDI))))
	, _arr_rec_events (1024)
	, _arr_rec_slot (-1)
	, _arr_rec_loop_cnt (0)
	, _arr_rec_last_process_index (0)
	, _arr_rec_last_end_sample (0)
	, _arr_rec_open_gen (0)
	, _arr_rec_min_gen (1)
	, _arr_rec_dropped (0)
	, _arr_rec_dropped_logged (0)
{
	set_display_to_user (false);

	/* default number of possible triggers. call ::add_trigger() to increase */

	if (_data_type == DataType::AUDIO) {
		for (uint32_t n = 0; n < TriggerBox::default_triggers_per_box; ++n) {
			all_triggers.push_back (std::make_shared<AudioTrigger> (n, *this));
		}
	} else {
		for (uint32_t n = 0; n < TriggerBox::default_triggers_per_box; ++n) {
			all_triggers.push_back (std::make_shared<MIDITrigger> (n, *this));
		}
	}

	while (pending.size() < all_triggers.size()) {
		pending.push_back (std::atomic<Trigger*>(0));
	}

	Config->ParameterChanged.connect_same_thread (*this, std::bind (&TriggerBox::parameter_changed, this, _1));
	_session.config.ParameterChanged.connect_same_thread (*this, std::bind (&TriggerBox::parameter_changed, this, _1));
}

/* Hypnomix: block (briefly, from a non-realtime thread) until two engine
 * process cycles have completed, so that no cycle which started before the
 * call can still be running. Returns at once if the engine is not running,
 * and gives up after ~250 ms (e.g. freewheel/stall).
 */
static void
wait_for_process_cycles ()
{
	AudioEngine* e = AudioEngine::instance ();
	if (!e || !e->running () || e->in_process_thread ()) {
		return;
	}
	samplecnt_t last = e->processed_samples ();
	int changes = 0;
	for (int n = 0; n < 250 && changes < 2; ++n) {
		Glib::usleep (1000);
		samplecnt_t now = e->processed_samples ();
		if (now != last) {
			last = now;
			++changes;
		}
	}
}

void
TriggerBox::arm_from_another_thread (Trigger& slot, samplepos_t now, uint32_t chans, Temporal::BBT_Offset const & duration)
{

	SlotArmInfo* ai = &_the_arm_info;

	/* Hypnomix: _the_arm_info is shared with the process thread, which may
	 * still be capturing into it (or finishing a take from it) for an
	 * earlier arm. Resetting and reallocating its buffers under it is a
	 * use-after-free on the audio thread. Detach it first, then wait until
	 * any process cycle that could have loaded it has finished.
	 */
	_arm_info = nullptr;
	wait_for_process_cycles ();
	if (_record_state == Recording) {
		/* the process thread started a take between our caller's
		 * check and the detach; that take is abandoned.
		 */
		_record_state = Disabled;
		RecEnableChanged (); /* EMIT SIGNAL */
	}

	/* Delete any dangling RTMidiBuffer and Stretcher from previous capture
	 * passes
	 */

	ai->reset (slot);

	if (_data_type == DataType::MIDI) {
		ai->midi_buf = new RTMidiBufferBeats;
		ai->midi_buf->resize (Config->get_max_midi_clip_size());
	} else {
		ai->audio_buf.alloc ((samplecnt_t) round (_session.sample_rate() * Config->get_max_audio_clip_duration()), chans);
		AudioTrigger* at = dynamic_cast<AudioTrigger*> (&slot);
		assert (at);
		ai->stretcher = at->alloc_stretcher ();
	}

	setup_arm_info_bounds (*ai, now, slot, duration);

	ai->captured = 0;

	_arm_info = ai;
}

void
TriggerBox::setup_arm_info_bounds (SlotArmInfo& ai, samplepos_t now, Trigger& slot, Temporal::BBT_Offset const & duration)
{
	using namespace Temporal;

	Beats start_b;
	Beats end_b;
	BBT_Argument t_bbt;
	Beats t_beats;
	samplepos_t t_samples;
	TempoMap::SharedPtr tmap (TempoMap::use());
	Beats now_beats = tmap->quarters_at (timepos_t (now));
	Meter const & m (tmap->meter_at (now));

	slot.compute_quantized_transition (now, now_beats, std::numeric_limits<Beats>::max(),
	                                   t_bbt, t_beats, t_samples, tmap, slot.quantization(), Temporal::Beats::beats (2 * m.divisions_per_bar()));


	ai.start_samples = t_samples;
	ai.start_beats = t_beats;

	if (duration == Temporal::BBT_Offset()) {

		/* not given, use slot's capture_duration */

		if (slot.capture_duration() != Temporal::BBT_Offset()) {
			timepos_t sb (ai.start_beats);
			sb += slot.capture_duration();
			ai.end_beats = sb.beats ();
			ai.end_samples = timepos_t (ai.end_beats).samples();
		}
	} else {
		/* explicitly given in this call to arm() so use it */
		timepos_t sb (ai.start_beats);
		sb += duration;
		ai.end_beats = sb.beats ();
		ai.end_samples = timepos_t (ai.end_beats).samples();
	}
	if (ai.end_samples) {
		/* Always record slightly more than we need to allow for alignment adjustment */
		ai.end_samples += _capture_offset + _playback_offset;
	}

	ReCountIn (&slot); /* EMIT SIGNAL */
}

void
TriggerBox::disarm_all ()
{
	for (auto & t : all_triggers) {
		t->disarm ();
	}
}

void
TriggerBox::disarm ()
{
	/* This must be called as an alternative to ::finish_recording() */

	_arm_info = nullptr;
}

void
TriggerBox::finish_recording ()
{
	SlotArmInfo* ai = _arm_info.load();
	assert (ai);

	/* This transfers responsibility for the SlotArmInfo object to the
	   trigger
	*/
	ai->slot->captured (*ai);
	_arm_info = nullptr;

	/* XXX this should likely be dependent on what the post-record action is */

	_record_state = Disabled;
	RecEnableChanged (); /* EMIT SIGNAL */
}

void
TriggerBox::maybe_capture (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample, double speed, pframes_t nframes)
{
	using namespace Temporal;

	SlotArmInfo* ai = _arm_info.load();

	if (!ai) {
		return;
	}

	bool reached_end = false;

	if (bufs.count().n_midi() && _record_state != Recording) {
		/* Keep track of notes that are turned on before we actually start recording */
		const MidiBuffer& buf = bufs.get_midi (0);
		ai->tracker.track (buf.begin(), buf.end());
	}

	TempoMap::SharedPtr tmap (TempoMap::use());
	Beats now_beats = tmap->quarters_at (timepos_t (start_sample));
	Meter const & m (tmap->meter_at (timepos_t (start_sample)));

	if (!ai->slot->armed()) {
		/* since _arm_info is set, we have been capturing for a slot,
		   but now the slot is no longer armed.
		*/
		if (!ai->end_samples) {
			/* we have just noticed that the slot has been
			   disarmed, so now compute where the end of recording
			   will be, if that has not already been determined (we
			   are quantizating to the slot's own quantization
			   setting here).
			*/
			Beats start_b;
			Beats end_b;
			BBT_Argument t_bbt;
			Beats t_beats;
			samplepos_t t_samples;

			ai->slot->compute_quantized_transition (start_sample, now_beats, std::numeric_limits<Beats>::max(),
			                                        t_bbt, t_beats, t_samples, tmap, ai->slot->quantization());
			ai->end_samples = t_samples;
			ai->end_beats = t_beats;
			/* Always record slightly more than we need to allow for alignment adjustment */
			ai->end_samples += _capture_offset + _playback_offset;
		}
	}

	if (speed <= 0.) {
		if (_record_state == Recording) {
			/* We stopped the transport, so just stop immediately (no quantization) */
			PBD::Unwinder<bool> uw (finishing_on_transport_stop, true);
			finish_recording ();
		}
		/* we stopped or reversed, but were not recording. Nothing to do here */
		return;
	}

	if (ai->end_samples != 0 && (start_sample > ai->end_samples)) {
		return;
	}

	bool did_start_recording = (_record_state != Recording);

	_record_state = Recording;

	if (did_start_recording) {
		ai->pre_start_samples = start_sample;
		ai->pre_start_beats = now_beats;
	}

	Temporal::Beats count_in_beats = ai->start_beats - now_beats;

	count_in_beats = count_in_beats.round_down_to_beat ();

	if (count_in_beats < Temporal::Beats()) {

		if (ai->count_in_beats > Temporal::Beats()) {
			/* last time was positive, so this is the final countdown */
			count_in_beats = Temporal::Beats::beats (m.divisions_per_bar());
		} else if (count_in_beats > Temporal::Beats::beats (-1)) {
			/* still haven't reached the first beat *after* the
			   start, so do nothing
			*/
			count_in_beats = ai->count_in_beats;
		} else {
			/* we're negative by more than 1 beat, so we're totally
			   done. Tell the UI (or whoever is listening
			*/
			count_in_beats = Temporal::Beats ();
		}

	} else if (count_in_beats == Temporal::Beats ()) {

		/* do nothing, we'll send zero, and the signal listener(s) will be done */

	} else {

		/* Convert count-in to count-up order ("3 4 1 2 3 4") */

		int rem  = count_in_beats.get_beats() % m.divisions_per_bar();
		if (!rem) {
			count_in_beats = 1;
		} else {
			count_in_beats = Temporal::Beats::beats (1 + (m.divisions_per_bar() - rem));
		}
	}

	if (ai->count_in_beats != count_in_beats) {
		CountIn (count_in_beats); /* EMIT SIGNAL */
		ai->count_in_beats = count_in_beats;
	}

	if (ai->start_samples >= start_sample && ai->start_samples < end_sample) {
		/* Only send signal as we pass through the "real" start */
		RecEnableChanged(); /* EMIT SIGNAL */
		// std::cerr << "Hit start @ " << ai->start_samples << " within " << start_sample << " ... " << end_sample << " nf " << nframes << std::endl;
	}

	if ((ai->end_samples != 0) && (start_sample <= ai->end_samples && ai->end_samples < end_sample)) {
		/* we're going to stop */
		nframes -= (end_sample - ai->end_samples);
		reached_end = true;
		// std::cerr << "Hit end @ " << ai->end_samples << " within " << start_sample << " ... " << end_sample << " nf " << nframes << std::endl;
	}

	/* Audio */

	size_t n_buffers = bufs.count().n_audio();

	if (n_buffers) {

		/* AUDIO */

		for (size_t n = 0; n < n_buffers; ++n) {
			assert (n < ai->audio_buf.n_channels());
			AudioBuffer& buf (bufs.get_audio (n));
			ai->audio_buf.append (buf.data(), nframes, n);
		}
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: append another %2 frames to reach %3\n", _order, nframes, ai->audio_buf.length()));
	}

	n_buffers = bufs.count().n_midi();

	if (n_buffers) {

		/* MIDI */

		MidiBuffer& buf    = bufs.get_midi (0);
		Track* trk = static_cast<Track*> (_owner);
		MidiTrack* mt = dynamic_cast<MidiTrack*>(trk);
		MidiChannelFilter* filter = mt ? &mt->capture_filter() : 0;
		TempoMap::SharedPtr tmap (TempoMap::use());

		if (did_start_recording) {
			/* Catch any notes that are already on as we start recording */
			ai->tracker.flush_notes<Beats> (*ai->midi_buf, Beats(), false);
			ai->tracker.flush_notes<samplepos_t> (_gui_feed_fifo, 0, true);
		}

		for (MidiBuffer::iterator i = buf.begin(); i != buf.end(); ++i) {
			Evoral::Event<MidiBuffer::TimeType> ev (*i, false);
			if (ev.time() > nframes) {
				break;
			}

			bool skip_event = false;

			if (mt) {
				/* skip injected immediate/out-of-band events */
				for (auto const & ime : mt->immediate_event_buffer()) {
					if (ime == ev) {
						skip_event = true;
					}
				}
			}

			if (!skip_event && (!filter || !filter->filter(ev.buffer(), ev.size()))) {

				const samplepos_t event_time (start_sample + ev.time());
				const Temporal::Beats event_beats (tmap->quarters_at_sample (event_time) - ai->pre_start_beats);

				if (!ai->end_samples || (event_time < ai->end_samples)) {
					/* First write (to an RTMidiBufferBeats) uses beat time.
					 * Second write (to a FIFO) uses sample time.
					 *
					 * Both are relative to where we
					 * started capturing.
					 */
					ai->midi_buf->write (event_beats, ev.event_type(), ev.size(), ev.buffer());
					_gui_feed_fifo.write (event_time - ai->start_samples, Evoral::MIDI_EVENT, ev.size(), ev.buffer());
				}
			}
		}
	}

	ai->captured += nframes;
	// std::cerr << "Captured " << nframes << " total " << ai->captured << " notes? " << capture_tracker.on() << std::endl;

	if (_record_state == Recording) {
		Captured (ai->captured); /* EMIT SIGNAL */
	}

	if (reached_end) {
		finish_recording ();
	}
}

bool
TriggerBox::rec_enabled() const
{
	return _record_state >= Enabled;
}

void
TriggerBox::set_record_enabled (bool yn)
{
	AudioTrack const * trk = static_cast<AudioTrack*> (_owner);
	if (yn && trk && trk->rec_enable_control()->get_value ()) {
		return;
	}

	_record_state = yn ? Enabled : Disabled;

	if (_record_state == Disabled) {
		for (auto & trig : all_triggers) {
			trig->disarm ();
		}
	}

	RecEnableChanged (); /* EMIT SIGNAL */
}

void
TriggerBox::set_cue_recording (bool yn)
{
	if (yn != _cue_recording) {
		_cue_recording = yn;
		CueRecordingChanged ();
	}
}

void
TriggerBox::input_port_check ()
{
	if (Config->get_default_trigger_input_port().empty()) {
		return;
	}

	Session* session = AudioEngine::instance()->session();

	if (!session) {
		return;
	}

#ifndef NDEBUG
	std::cerr << "Reconnect to "  << Config->get_default_trigger_input_port() << std::endl;
#endif
	session->trigger_input_port()->connect (Config->get_default_trigger_input_port());
}

void
TriggerBox::static_parameter_changed (std::string const & param)
{
	if (param == X_("default-trigger-input-port")) {
		input_port_check ();
	}
}

void
TriggerBox::parameter_changed (std::string const & param)
{
	if (param == "cue-behavior") {
		const bool follow = (_session.config.get_cue_behavior() & FollowCues);
		if (!follow) {
			cancel_locate_armed ();
		}
	}
}

void
TriggerBox::cancel_locate_armed ()
{
	_cancel_locate_armed = true;
}

void
TriggerBox::fast_forward_nothing_to_do ()
{
	cancel_locate_armed ();
	if (tracker) {
		tracker->reset ();
	}
}

void
TriggerBox::fast_forward (CueEvents const & cues, samplepos_t transport_position)
{
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: ffwd to %2\n", order(), transport_position));

	/* Hypnomix: keep _actively_playing accurate across fast_forward() while
	 * stopped so Cycle 1 after transport_play immediately sees the right state.
	 */
	struct FfwdActiveGuard {
		TriggerBox& tb;
		~FfwdActiveGuard () {
			tb._actively_playing.store (tb.compute_actively_playing ());
			tb.publish_playing_snapshot ();
		}
	} ffwd_active_guard { *this };

	if (!(_session.config.get_cue_behavior() & FollowCues)) {
		/* do absolutely nothing */
		return;
	}

	if (cues.empty() || (cues.front().time > transport_position)) {
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: nothing to be done, cp = %2\n", order(), _currently_playing));
		fast_forward_nothing_to_do ();
		return;
	}

	CueEvents::const_reverse_iterator c = cues.rbegin ();
	samplepos_t pos = c->time;
	TriggerPtr trig;
	Temporal::BBT_Argument start_bbt;
	samplepos_t start_samples;
	Temporal::Beats effective_length;
	bool will_start;
	uint32_t cnt = 0;

	using namespace Temporal;
	TempoMap::SharedPtr tmap (TempoMap::use());

	PBD::Unwinder<bool> uw (_fast_forwarding, true);

	/* Walk backwards through cues to find the first one that is either a
	 * stop-all cue or references a non-cue-isolated trigger, and is
	 * positioned before transport_position
	 */

	while (c != cues.rend()) {

		if (c->time <= transport_position) {

			if (c->cue == CueRecord::stop_all) {
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("Found stop-all cues at %1\n", c->time));
				break;
			}

			if (!all_triggers[c->cue]->cue_isolated()) {
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("Found first non-CI cue for %1 at %2\n", c->cue, c->time));
				break;
			}
		}

		++c;
	}

	/* if we reach the rend (beginning), or the cue is a stop-all, or the
	 * cue is precisely at the transport position, there is nothing to do
	 */


	if (c == cues.rend() || (c->cue == CueRecord::stop_all) || (c->time == transport_position)) {
		fast_forward_nothing_to_do ();
		return;
	}

	trig = all_triggers[c->cue];
	pos = c->time;
	cnt = 0;

	if (!trig->playable()) {
		fast_forward_nothing_to_do ();
		return;
	}

	/* Hypnomix: this runs on a locate (I/O) thread while the route's
	 * processor lock is held. Walking a short clip (or a chain of short
	 * follow-on clips) cue by cue to a far transport position took minutes
	 * and froze the engine. Bound the walk in iterations and time; if it
	 * cannot finish, give up on resuming this box mid-clip (it will pick up
	 * at the next cue) rather than hang.
	 */
	const gint64 ffwd_deadline = g_get_monotonic_time () + 100000; /* 100 ms */
	uint32_t ffwd_iterations = 0;

	while (pos < transport_position) {

		if (++ffwd_iterations > 20000 || ((ffwd_iterations & 0x3f) == 0 && g_get_monotonic_time () > ffwd_deadline)) {
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: ffwd to %2 abandoned after %3 iterations\n", order(), transport_position, ffwd_iterations));
			_currently_playing = 0;
			fast_forward_nothing_to_do ();
			return;
		}

		if (cnt >= trig->follow_count()) {

			/* trigger has completed follow-count
			 * iterations, and it is time to decide what to
			 * do next.
			 */

			int dnt = determine_next_trigger (trig->index());
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 selected next as %2\n",  order(), dnt));
			if (dnt >= 0) {
				/* new trigger, reset the counter used
				 * to track iterations run.
				 */
				trig = all_triggers[dnt];
				cnt = 0;
			} else {
				/* for whatever reason, there's no
				   subsequent trigger to follow this
				   one.
				*/
				fast_forward_nothing_to_do ();
				return;
			}

		} else {
			/* this trigger has not reached its follow count yet: just let it play again */
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("have not reached follow count yet, play %1 again\n", trig->index()));
		}

		/* determine when it starts */

		will_start = true;

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1/%2 compite start give pos %3 transport position %4 ss %5 q %6\n", order(), trig->index(), pos, transport_position, start_samples, trig->quantization()));

		/* we don't care when it actually starts, so we give a "far
		 * off" time to ::compute_start(). It is entirely possible that
		 * due to quantization, the trigger will not actually start
		 * before the transport position, but that doesn't mean it
		 * should not be considered as "started" and merely in the
		 * WaitingToStart state.
		 */

		const samplepos_t far_off = transport_position + (10.0 * _session.sample_rate());
		start_bbt = trig->compute_start (tmap, pos, far_off, trig->quantization(), start_samples, will_start);

		if (!will_start) {
			/* nothing to do. This suggests something very weird
			 * about the trigger, but we don't address that here
			 */
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 will not start even far from %2\n", trig->index(), transport_position));
			return;
		}

		/* we now consider this trigger to be running. Let's see when
		 * it ends...
		 */

		samplepos_t trig_ends_at = trig->compute_end (tmap, start_bbt, start_samples, effective_length).samples();

		if (trig_ends_at <= pos && trig_ends_at < transport_position) {
			/* Hypnomix: no forward progress (zero-length clip): would loop forever */
			_currently_playing = 0;
			fast_forward_nothing_to_do ();
			return;
		}

		if (trig_ends_at >= transport_position) {
			/* we're done. trig now references the trigger that
			   would have started most recently before the
			   transport position (which could be null).
			*/

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("trigger %1 ends after %2\n", trig->index(), transport_position));
			break;
		} else {
			DEBUG_TRACE (DEBUG::Triggers,  "trigger ends before transport pos\n");
			cnt++;
		}

		pos = trig_ends_at;
	}

	if (pos >= transport_position || !trig) {
		/* nothing to do */
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: no trigger to be rolled (%2 >= %3, trigger = %4)\n", order(), pos, transport_position, trig));
		_currently_playing = 0;
		fast_forward_nothing_to_do ();
		return;
	}

	/* trig is the trigger that would start or still be running at
	 * transport_position. We need to run it in a special mode that ensures
	 * that
	 *
	 * 1) for MIDI, we know the state at transport position
	 * 2) for audio, the stretcher is in the correct state
	 */

	/* find the closest start (retrigger) position for this trigger */

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("trig %1 should be rolling at %2 ss = %3\n", trig->index(), transport_position, start_samples));

	if (start_samples < transport_position) {
		samplepos_t s = start_samples;
		BBT_Argument ns = start_bbt;
		const BBT_Offset step (0, effective_length.get_beats(), effective_length.get_ticks());

		if (step == BBT_Offset ()) {
			/* Hypnomix: zero-length step never reaches the transport position */
			_currently_playing = 0;
			fast_forward_nothing_to_do ();
			return;
		}

		uint32_t walk = 0;
		do {
			start_samples = s;
			ns = tmap->bbt_walk (ns, step);
			s = tmap->sample_at (ns);
		} while (s < transport_position && s > start_samples && ++walk < 100000);

		if (s < transport_position) {
			_currently_playing = 0;
			fast_forward_nothing_to_do ();
			return;
		}

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1: roll trigger %2 from %3 to %4 with cnt = %5\n", order(), trig->index(), start_samples, transport_position, cnt));

		if (std::dynamic_pointer_cast<MIDITrigger> (trig)) {
			std::dynamic_pointer_cast<MIDITrigger> (trig)->_transition_bbt = ns;
		}

		trig->start_and_roll_to (start_samples, transport_position, cnt);

		_currently_playing = trig;
		_locate_armed = true;
		_cancel_locate_armed = false;
		/* currently playing is now ready to keep running at transport position
		 *
		 * Note that a MIDITrigger will have set a flag so that when we call
		 * ::run() again, it will dump its current MIDI state before anything
		 * else.
		 */
	} else {
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("trig %1 will start after transport position, so just start it up for now\n", trig->index()));
		BufferSet bufs;
		trig->startup_from_ffwd (bufs, cnt);
		_currently_playing = trig;
		_locate_armed = true;
		_cancel_locate_armed = false;
	}

	_stop_all = false;

	return;
}

void
TriggerBox::set_region (uint32_t slot, std::shared_ptr<Region> region)
{
	/* This is called from our worker thread */

	Trigger* t;

	switch (_data_type) {
	case DataType::AUDIO:
		t = new AudioTrigger (slot, *this);
		break;
	case DataType::MIDI:
		t = new MIDITrigger (slot, *this);
		break;
	default:
		return;
	}

	/* set_region_in_worker_thread estimates a tempo, and makes some guesses about whether a clip is a one-shot or looping*/
	t->set_region_in_worker_thread (region);

	/* if we are the target of a drag&drop from another Trigger Slot, we need the name, color and other properties to carry over with the region */
	RegionStateMap::iterator rs;
	if ((rs = enqueued_state_map.find (region)) != enqueued_state_map.end()) {
		Trigger::UIState copy; copy = *(rs->second);
		t->set_ui_state(*(rs->second));
		enqueued_state_map.erase(rs);
	}

	//* always preserve the launch-style and cue_isolate status. It's likely to be right, but if it's wrong the user can "see" it's wrong anyway */
	t->set_launch_style(all_triggers[slot]->launch_style());
	t->set_cue_isolated(all_triggers[slot]->cue_isolated());

	//* if the existing slot seems to be part of a FA 'arrangement', preserve the settings */
	if (all_triggers[slot]->follow_action0().is_arrangement()) {
		t->set_follow_action0(all_triggers[slot]->follow_action0());
		t->set_follow_action1(all_triggers[slot]->follow_action1());
		t->set_follow_action_probability(all_triggers[slot]->follow_action_probability());
		t->set_quantization(all_triggers[slot]->quantization());
		//color ?

		t->set_follow_count(all_triggers[slot]->follow_count());
		t->set_follow_length(all_triggers[slot]->follow_length());
		t->set_use_follow_length(all_triggers[slot]->use_follow_length());
	}

	/* XXX what happens if pending is already set? */

	set_pending (slot, t);
}

void
TriggerBox::set_pending (uint32_t slot, Trigger* t)
{
	all_triggers[slot]->set_pending (t);
}

void
TriggerBox::maybe_swap_pending (uint32_t slot)
{
	/* This is called synchronously with process() (i.e. in an RT process
	   thread) and so it is impossible for any Triggers in this TriggerBox
	   to be invoked while this executes.
	*/

	Trigger* p = 0;
	bool empty_changed = false;

	p = all_triggers[slot]->swap_pending (p);

	if (p) {

		if (p == Trigger::MagicClearPointerValue) {
			if (all_triggers[slot]->playable()) {
				if (_active_slots) {
					_active_slots--;
				}
				if (_active_slots == 0) {
					empty_changed = true;
				}
			}
			all_triggers[slot]->set_region (nullptr);
		} else {
			if (!all_triggers[slot]->playable()) {
				if (_active_slots == 0) {
					empty_changed = true;
				}
				_active_slots++;
			}
			/* Note use of a custom delete function. We cannot
			   delete the old trigger from the RT context where the
			   trigger swap will happen, so we will ask the trigger
			   helper thread to take care of it.
			*/
			all_triggers[slot].reset (p, Trigger::request_trigger_delete);
			TriggerSwapped (slot); /* EMIT SIGNAL */
		}
	}

	if (empty_changed) {
		EmptyStatusChanged (); /* EMIT SIGNAL */
	}
}

void
TriggerBox::set_order (int32_t n)
{
	_order = n;
}

void
TriggerBox::queue_explict (uint32_t n)
{
	assert (n < all_triggers.size());
	explicit_queue.write (&n, 1);

	send_property_change (ARDOUR::Properties::queued);

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("explicit queue %1, EQ = %2\n", n, explicit_queue.read_space()));

	if (_currently_playing) {
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 for explicit queue, stop %2\n", _order, _currently_playing->index()));
		_currently_playing->begin_stop (false);  /* @paul is this necessary/desired?  the current clip should stop (only) when the new one starts */
	}
}

void
TriggerBox::cancel_queued (uint32_t slot)
{
	/* Called on RT thread when Gate/Repeat unbangs before leaving explicit_queue */
	RingBuffer<uint32_t>::rw_vector rwv;
	explicit_queue.get_read_vector (&rwv);
	if (rwv.len[0] > 0 && *(rwv.buf[0]) == slot) {
		explicit_queue.increment_read_idx (1);
	}
}

TriggerPtr
TriggerBox::peek_next_trigger ()
{
	RingBuffer<uint32_t>::rw_vector rwv;
	explicit_queue.get_read_vector (&rwv);

	if (rwv.len[0] > 0) {

		/* peek at it without dequeing it */

		uint32_t n = *(rwv.buf[0]);
		return trigger (n);
	}

	return TriggerPtr();
}

TriggerPtr
TriggerBox::get_next_trigger ()
{
	uint32_t n;

	if (explicit_queue.read (&n, 1) == 1) {
		TriggerPtr r = trigger (n);
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("next trigger from explicit queue = %1\n", r->index()));
		return r;
	}
	return TriggerPtr();
}

TriggerPtr
TriggerBox::trigger_by_id (PBD::ID check)
{
	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		if (trigger (n)->id() == check) {
			return trigger (n);
		}
	}
	return TriggerPtr();
}

void
TriggerBox::deep_sources (std::set<std::shared_ptr<Source> >& sources)
{
	PBD::RWLock::ReaderLock lm (trigger_lock);

	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		std::shared_ptr<Region> r (trigger(n)->the_region ());
		if (r) {
			r->deep_sources (sources);
		}
	}
}

void
TriggerBox::used_regions (std::set<std::shared_ptr<Region> >& regions)
{
	PBD::RWLock::ReaderLock lm (trigger_lock);

	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		std::shared_ptr<Region> r (trigger(n)->the_region ());
		if (r) {
			regions.insert (r);
		}
	}
}


void
TriggerBox::enqueue_trigger_state_for_region (std::shared_ptr<Region> region, std::shared_ptr<Trigger::UIState> state)
{
	enqueued_state_map.insert (std::make_pair(region, state));
}

void
TriggerBox::set_from_selection (uint32_t slot, std::shared_ptr<Region> region)
{
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("load %1 into %2\n", region->name(), slot));

	if (slot >= all_triggers.size()) {
		return;
	}

	all_triggers[slot]->set_region (region);
}

void
TriggerBox::set_from_path (uint32_t slot, std::string const & path)
{
	if (slot >= all_triggers.size()) {
		return;
	}

	const DataType source_type = SMFSource::safe_midi_file_extension (path) ? DataType::MIDI : DataType::AUDIO;

	if (source_type != _data_type) {
		error << string_compose (_("Cannot use %1 files in %2 slots"),
		                         ((source_type == DataType::MIDI) ? "MIDI" : "audio"),
		                         ((source_type == DataType::MIDI) ? "audio" : "MIDI")) << endmsg;
		return;
	}

	try {
		ImportStatus status;

		status.total = 1;
		status.quality = SrcBest;
		status.freeze = false;
		status.paths.push_back (path);
		status.replace_existing_source = false;
		status.split_midi_channels = false;
		status.import_markers = false;
		status.midi_track_name_source = ARDOUR::SMFFileAndTrackName;

		_session.import_files (status);

		if (status.cancel) {
			error << string_compose (_("Cannot create source from %1"), path) << endmsg;
			return;
		}

		if (status.sources.empty()) {
			error << string_compose (_("Could not create source from %1"), path) << endmsg;
			return;
		}

		SourceList src_list;

		for (auto& src : status.sources) {
			src_list.push_back (src);
		}

		/* take all the sources we have and package them up as a whole file region */

		std::string wf_region_name = region_name_from_path (path, false, false);

		/* we checked in import_sndfiles() that there were not too many */

		while (RegionFactory::region_by_name (wf_region_name)) {
			wf_region_name = bump_name_once (wf_region_name, '.');
		}

		PropertyList plist;

		plist.add (ARDOUR::Properties::start, timecnt_t (src_list[0]->type() == DataType::AUDIO ? Temporal::AudioTime : Temporal::BeatTime));
		plist.add (ARDOUR::Properties::length, src_list[0]->length ());
		plist.add (ARDOUR::Properties::name, wf_region_name);
		plist.add (ARDOUR::Properties::layer, 0);
		plist.add (ARDOUR::Properties::whole_file, true);
		plist.add (ARDOUR::Properties::external, true);
		plist.add (ARDOUR::Properties::opaque, true);

		std::shared_ptr<Region> r = RegionFactory::create (src_list, plist);

		if (std::dynamic_pointer_cast<AudioRegion>(r)) {
			std::dynamic_pointer_cast<AudioRegion>(r)->special_set_position(src_list[0]->natural_position());
		}

		/* Now create a non-whole-file region */

		PropertyList plist2;

		plist2.add (Properties::start, 0);
		plist2.add (Properties::length, src_list.front()->length ());
		plist2.add (Properties::name, basename_nosuffix (path));
		plist2.add (Properties::layer, 0);
		plist2.add (Properties::layering_index, 0);

		std::shared_ptr<Region> the_region (RegionFactory::create (src_list, plist2, true));

		all_triggers[slot]->set_region (the_region);

	} catch (std::exception& e) {
		error << string_compose ("loading sample from %1 failed (%2)\n", path, e.what()) << endmsg;
		return;
	}
}

TriggerBox::~TriggerBox ()
{
	/* Hypnomix: during session teardown the RT thread is detached, so
	 * drain any unconsumed requests (each may hold a TriggerPtr -> Region)
	 * and drop _currently_playing / all_triggers explicitly while this
	 * TriggerBox is still intact.
	 */
	if (_session.deletion_in_progress ()) {
		Request* req;
		while (requests.read (&req, 1) == 1) {
			delete req;
		}
		_currently_playing.reset ();
		all_triggers.clear ();
	}
}

void
TriggerBox::stop_all_immediately ()
{
	_requests.stop_all = true;
}

bool
TriggerBox::compute_actively_playing () const
{
	if (!_currently_playing) {
		return false;
	}
	const Trigger::State st = _currently_playing->state ();
	return (st != Trigger::Stopped && st != Trigger::WaitingToStart);
}

void
TriggerBox::back_to_arrangement ()
{
	/* Hypnomix: hand this track back to its Arrangement playlist without
	 * stopping the transport. When transport is already stopped with no
	 * active/queued clip and no pending bang, apply directly without
	 * deferring an allstop to a later RT cycle (which could wipe a later
	 * launch or stall when no process cycles run).
	 */
	_started_playing.store (false);
	_actively_playing.store (false);
	if (_session.transport_stopped () && !_session.transport_locating () && playing_slot () < 0) {
		bool any_bang = false;
		{
			PBD::RWLock::ReaderLock lm (trigger_lock);
			for (auto const& trig : all_triggers) {
				if (trig && trig->bang_pending ()) {
					any_bang = true;
					break;
				}
			}
		}
		if (!any_bang) {
			_requests.back_to_arrangement.store (false);
			_requests.bta_superseded.store (false);
			_requests.stop_all.store (false);
			return;
		}
	}
	_requests.back_to_arrangement.store (true);
}

void
TriggerBox::supersede_back_to_arrangement ()
{
	/* Hypnomix: a launch queued after an unconsumed Back to Arrangement
	 * must never be wiped by that earlier BTA. Convert the pending BTA into
	 * a pre-bang stop of any prior clip so the new launch runs cleanly.
	 */
	if (_requests.back_to_arrangement.exchange (false)) {
		_requests.bta_superseded.store (true);
	}
}

void
TriggerBox::clear_all_triggers ()
{
	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->set_region (std::shared_ptr<Region>());
	}
}

void
TriggerBox::clear_cue (int cue)
{
	all_triggers[cue]->set_region (std::shared_ptr<Region>());
}

void
TriggerBox::set_all_launch_style (ARDOUR::Trigger::LaunchStyle ls)
{
	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->set_launch_style (ls);
	}
}

void
TriggerBox::set_all_follow_action (ARDOUR::FollowAction const & fa, uint32_t fa_n)
{
	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		if (fa_n == 0) {
			all_triggers[n]->set_follow_action0 (fa);
		} else {
			all_triggers[n]->set_follow_action1 (fa);
		}
	}
}

void
TriggerBox::set_all_probability (int zero_to_hundred)
{
	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->set_follow_action_probability (zero_to_hundred);
	}
}

void
TriggerBox::set_all_quantization (Temporal::BBT_Offset const& q)
{
	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->set_quantization (q);
	}
}

void
TriggerBox::stop_all ()
{
	/* Stops all triggers as soon as possible */

	/* XXX needs to be done with mutex or via thread-safe queue */

	DEBUG_TRACE (DEBUG::Triggers, "stop-all request received\n");

	for (uint32_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->request_stop ();
	}

	_stop_all = true;

	explicit_queue.reset ();
}

void
TriggerBox::stop_all_quantized ()
{
	for (uint32_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->stop_quantized ();
	}
}

void
TriggerBox::bang_trigger_at (Triggers::size_type row, float velocity)
{
	TriggerPtr t = trigger(row);
	if (t && t->playable()) {
		t->bang (velocity);
	} else {
		/* by convention, an empty slot is effectively a STOP button */
		stop_all_quantized();
	}
}

void
TriggerBox::unbang_trigger_at (Triggers::size_type row)
{
	TriggerPtr t = trigger(row);
	if (t && t->playable()) {
		t->unbang();
	} else {
		/* you shouldn't be able to unbang an empty slot; but if this somehow happens we'll just treat it as a */
		stop_all_quantized();
	}
}

void
TriggerBox::drop_triggers ()
{
	PBD::RWLock::WriterLock lm (trigger_lock);
	all_triggers.clear ();
}

TriggerPtr
TriggerBox::trigger (Triggers::size_type n)
{
	PBD::RWLock::ReaderLock lm (trigger_lock);

	if (n >= all_triggers.size()) {
		return 0;
	}

	return all_triggers[n];
}

bool
TriggerBox::can_support_io_configuration (const ChanCount& in, ChanCount& out)
{
	/* if this is an audio trigger, let it be known that we have at least 1 audio output.
	*/
	if (_data_type == DataType::AUDIO) {
		out.set_audio (std::max (in.n_audio(), 1U));
	}
	/* if this is a MIDI trigger, let it be known that we have at least 1 MIDI output.
	*/
	if (_data_type == DataType::MIDI) {
		out.set_midi (std::max (in.n_midi(), 1U));
	}
	return true;
}

bool
TriggerBox::configure_io (ChanCount in, ChanCount out)
{
	bool ret = Processor::configure_io (in, out);

	if (ret) {
		for (uint32_t n = 0; n < all_triggers.size(); ++n) {
			all_triggers[n]->io_change ();
		}
	}
	return ret;
}

void
TriggerBox::add_trigger (TriggerPtr trigger)
{
	PBD::RWLock::WriterLock lm (trigger_lock);
	all_triggers.push_back (trigger);
}

void
TriggerBox::set_midi_map_mode (TriggerMidiMapMode m)
{
	_midi_map_mode = m;
}

void
TriggerBox::set_first_midi_note (int n)
{
	_first_midi_note = n;
}

bool
TriggerBox::lookup_custom_midi_binding (std::vector<uint8_t> const & msg, int& x, int& y)
{
	PBD::Mutex::Lock lm (_bindings_mutex, PBD::Mutex::TryLock);

	if (!lm.locked()) {
		return false;
	}

	CustomMidiMap::iterator i = _custom_midi_map.find (msg);

	if (i == _custom_midi_map.end()) {
		return false;
	}

	x = i->second.first;
	y = i->second.second;

	return true;
}

void
TriggerBox::midi_input_handler (MIDI::Parser&, MIDI::byte* buf, size_t sz, samplecnt_t)
{
	if (_learning) {

		/* Note on only */

		if ((buf[0] & 0xf0) == MIDI::on) {
			/* throw away velocity */
			std::vector<uint8_t> msg { buf[0], buf[1] };
			/* this could fail if the map is being manipulated */
			add_custom_midi_binding (msg, learning_for.first, learning_for.second);
			_learning = false;
			TriggerMIDILearned(); /* EMIT SIGNAL */
		}

		return;
	}

	Evoral::Event<samplepos_t> ev (Evoral::MIDI_EVENT, 0, sz, buf);

	if (ev.is_note_on()) {

		std::vector<uint8_t> msg { uint8_t (MIDI::on | ev.channel()), (uint8_t) ev.note() };
		int x;
		int y;

		if (lookup_custom_midi_binding (msg, x, y)) {
			AudioEngine::instance()->session()->bang_trigger_at (x, y, ev.velocity());
		}
	}

	return;
}

void
TriggerBox::begin_midi_learn (int index)
{
	learning_for.first = order(); /* x */
	learning_for.second = index;  /* y */
	_learning = true;
}

void
TriggerBox::stop_midi_learn ()
{
	_learning = false;
	TriggerMIDILearned (); /* EMIT SIGNAL */
}

void
TriggerBox::midi_unlearn (int index)
{
	remove_custom_midi_binding (order(), index);
}

int
TriggerBox::save_custom_midi_bindings (std::string const & path)
{
	XMLTree tree;

	tree.set_root (get_custom_midi_binding_state());

	if (!tree.write (path)) {
		return -1;
	}

	return 0;
}

XMLNode*
TriggerBox::get_custom_midi_binding_state ()
{
	XMLTree tree;
	XMLNode* root = new XMLNode (X_("TriggerBindings"));
	PBD::Mutex::Lock lm (_bindings_mutex);

	for (auto const & b : _custom_midi_map) {

		XMLNode* n = new XMLNode (X_("Binding"));
		n->set_property (X_("col"), b.second.first);
		n->set_property (X_("row"), b.second.second);

		std::stringstream str;

		for (auto const & v : b.first) {
			str << std::hex << "0x" << (int) v << ' ';
		}

		n->set_property (X_("msg"), str.str());

		root->add_child_nocopy (*n);
	}

	return root;
}

int
TriggerBox::load_custom_midi_bindings (XMLNode const & root)
{
	if (root.name() != X_("TriggerBindings")) {
		return -1;
	}

	_custom_midi_map.clear ();

	for (auto const & n : root.children()) {
		int x;
		int y;

		if (n->name() != X_("Binding")) {
			continue;
		}

		if (!n->get_property (X_("col"), x)) {
			continue;
		}

		if (!n->get_property (X_("row"), y)) {
			continue;
		}

		std::string str;

		if (!n->get_property (X_("msg"), str)) {
			continue;
		}

		std::istringstream istr (str);
		std::vector<uint8_t> msg;

		do {
			int x;
			istr >> std::setbase (16) >> x;
			if (!istr) {
				break;
			}
			msg.push_back (uint8_t (x));

		} while (true);

		add_custom_midi_binding (msg, x, y);
	}

	return 0;
}

void
TriggerBox::add_custom_midi_binding (std::vector<uint8_t> const & msg, int x, int y)
{
	/* Called from realtime/MIDI thread, so cannot block */

	PBD::Mutex::Lock lm (_bindings_mutex, PBD::Mutex::TryLock);

	if (!lm.locked()) {
		return;
	}

	std::pair<CustomMidiMap::iterator,bool> res = _custom_midi_map.insert (std::make_pair (msg, std::make_pair (x, y)));

	if (!res.second) {
		_custom_midi_map[msg] = std::make_pair (x, y);
	}
}

void
TriggerBox::remove_custom_midi_binding (int x, int y)
{
	PBD::Mutex::Lock lm (_bindings_mutex);

	/* this searches the whole map in case there are multiple entries
	 *(keyed by note/channel) for the same pad (x,y)
	 */

	for (CustomMidiMap::iterator i = _custom_midi_map.begin(); i != _custom_midi_map.end(); ++i) {
		if (i->second.first == x && i->second.second == y) {
			_custom_midi_map.erase (i);
		}
	}
}

void
TriggerBox::clear_custom_midi_bindings ()
{
	PBD::Mutex::Lock lm (_bindings_mutex);
	_custom_midi_map.clear ();
}

void
TriggerBox::begin_stop_request ()
{
	_stop_in_flight.fetch_add (1);
	while (_roll_in_flight.load () > 0) {
		std::this_thread::yield ();
	}
}

void
TriggerBox::end_stop_request ()
{
	_stop_enqueued_seq.fetch_add (1);
	_stop_in_flight.fetch_sub (1);
}

bool
TriggerBox::stop_request_pending ()
{
	return _stop_in_flight.load () > 0
	    || _stop_enqueued_seq.load () != _stop_acked_seq.load ();
}

uint64_t
TriggerBox::stop_request_seq ()
{
	return _stop_enqueued_seq.load ();
}

void
TriggerBox::maybe_request_roll (Session& s)
{
	/* Hypnomix: only request a roll when transport is truly stopped and
	 * settled (never during latency preroll, count-in, declick, locate, or
	 * pending stop). Combine Session's bounded stop_request_pending() with
	 * TriggerBox's _roll_in_flight / stop_request_pending() bracket so a
	 * concurrent Session::request_stop() can never have StartRoll queued
	 * behind EndRoll.
	 */
	if (!s.transport_stopped () || s.transport_locating () || s.transport_work_pending ()
	    || s.stop_request_pending () || stop_request_pending ()) {
		return;
	}
	if (!roll_requested.exchange (true)) {
		_roll_in_flight.fetch_add (1);
		if (!s.stop_request_pending () && !stop_request_pending ()) {
			s.request_roll ();
		}
		_roll_in_flight.fetch_sub (1);
	}
}

void
TriggerBox::begin_process_cycle ()
{
	roll_requested = false;
	/* 3-step shift register: process_with_events() + process_without_events()
	 * can call begin_process_cycle() at most twice in a single audio cycle,
	 * so advancing through prev1 -> prev2 -> acked guarantees at least one
	 * full pending_events.read() has drained every EndRoll up to acked.
	 */
	_stop_acked_seq.store (_stop_seen_prev2);
	_stop_seen_prev2 = _stop_seen_prev1;
	_stop_seen_prev1 = _stop_enqueued_seq.load ();
}


int
TriggerBox::handle_stopped_trigger (BufferSet& bufs, pframes_t dest_offset)
{
	if (_currently_playing->will_follow()) {
		int n = determine_next_trigger (_currently_playing->index());
		Temporal::BBT_Offset start_quantization;
		if (n < 0) {
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 finished, no next trigger\n", _currently_playing->name()));
			_currently_playing = 0;
			send_property_change (Properties::currently_playing);
			return 1; /* no triggers to come next, break out of nframes loop */
		}
		if ((int) _currently_playing->index() == n) {
			start_quantization = Temporal::BBT_Offset ();
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("switching to next trigger %1, will use start immediately \n", all_triggers[n]->name()));
		} else {
			DEBUG_TRACE (DEBUG::Triggers, string_compose ("switching to next trigger %1\n", all_triggers[n]->name()));
		}
		_currently_playing = all_triggers[n];
		_currently_playing->startup (bufs, dest_offset, start_quantization);
		send_property_change (Properties::currently_playing);
	} else {
		_currently_playing = 0;
		send_property_change (Properties::currently_playing);
		DEBUG_TRACE (DEBUG::Triggers, "currently playing was stopped, no follow action set, leaving nf loop\n");
		/* leave nframes loop */
		return 1;
	}

	return 0;
}


void
TriggerBox::publish_playing_snapshot ()
{
	if (_currently_playing) {
		const uint64_t slot = (uint64_t) (uint32_t) (int32_t) _currently_playing->index ();
		const uint64_t st   = (uint64_t) (uint32_t) _currently_playing->state ();
		_playing_snapshot.store ((st << 32) | slot);
	} else {
		const uint64_t none = ((uint64_t) (uint32_t) Trigger::Stopped << 32) | (uint64_t) (uint32_t) (int32_t) (-1);
		_playing_snapshot.store (none);
	}
}

void
TriggerBox::run (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample, double speed, pframes_t nframes, bool result_required)
{
	/* XXX a test to check if we have no usable slots would be good
	   here. if so, we can just return.
	*/

	/* Hypnomix: a stopped slot was cleared from the UI; bring the count
	 * of playable slots (and so empty()) up to date. Idempotent.
	 */
	if (_recount_slots.exchange (false)) {
		int32_t n = 0;
		for (auto const & t : all_triggers) {
			if (t->playable ()) {
				++n;
			}
		}
		const bool was_empty = (_active_slots == 0);
		_active_slots = n;
		if (was_empty != (n == 0)) {
			EmptyStatusChanged (); /* EMIT SIGNAL */
		}
	}

	/* Hypnomix: publish active playback state for Route::_cue_overrides_disk
	 * when this cycle ends, whichever way we return.
	 */
	struct ActivelyPlayingGuard {
		TriggerBox& tb;
		~ActivelyPlayingGuard () {
			tb._actively_playing.store (tb.compute_actively_playing ());
			tb.publish_playing_snapshot ();
		}
	} actively_playing_guard { *this };

	/* STEP ONE: are we actually active? */

	if (!check_active()) {
		return;
	}

	if (_session.transport_locating()) {
		/* nothing to do here at all. We do not run triggers while
		   locate is still taking place.
		*/
		return;
	}

	if (speed < 0.) {
		/* do absolutely nothing when in reverse playback */
		return;
	}

	/* STEP TWO: if latency compensation tells us that we haven't really
	 * started yet, do nothing, because we can't make sense of a negative
	 * start sample time w.r.t the tempo map.
	 */

	if (start_sample < 0) {
		return;
	}

	const Location* const loop_loc = _loop_location;

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("**** Triggerbox::run(%1) from %2 to %3 nf = %4\n", order(), start_sample, end_sample, nframes));

	if (!loop_loc) {
		run_cycle (bufs, start_sample, end_sample, speed, nframes);
	} else {
		const samplepos_t loop_start = loop_loc->start_sample ();
		const samplepos_t loop_end   = loop_loc->end_sample ();
		const samplecnt_t looplen    = loop_end - loop_start;

		samplecnt_t remain    = nframes;
		samplepos_t start_pos = start_sample;

		while (remain > 0) {
			if (start_pos >= loop_end) {
				sampleoffset_t start_off = (start_pos - loop_start) % looplen;
				start_pos = loop_start + start_off;
			}

			samplecnt_t move = std::min (remain, loop_end - start_pos);

			run_cycle (bufs, start_pos, start_pos + move, speed, move);

			remain -= move;
			start_pos += move;
		}
	}
}

void
TriggerBox::run_cycle (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample, double speed, pframes_t nframes)
{

#ifndef NDEBUG
	{
		Temporal::TempoMap::SharedPtr __tmap (Temporal::TempoMap::use());
		const Temporal::Beats __start_beats (timepos_t (start_sample).beats());
		const Temporal::Beats __end_beats (timepos_t (end_sample).beats());
		const double __bpm = __tmap->quarters_per_minute_at (timepos_t (__start_beats));

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("**** Triggerbox::run_cycle() for %6, ss %1 es %2 sb %3 eb %4 bpm %5 nf %7\n", start_sample, end_sample, __start_beats, __end_beats, __bpm, order(), nframes));
	}
#endif

	maybe_capture (bufs, start_sample, end_sample, speed, nframes);

	const uint64_t rec_gen = _arr_rec_gen.load ();
	if (_arr_rec_slot >= 0 && _arr_rec_open_gen != rec_gen) {
		_arr_rec_slot = -1;
		_arr_rec_last_process_index = 0;
		_arr_rec_last_end_sample = 0;
	}

	/* Hypnomix: while the transport declicks to a stop (f1a779c5c0), a stop
	 * cancels any cue/scene launch made just before it; stop recording spans
	 * cleanly at the start of declick and never latch Session precedence or
	 * open phantom regions during declick.
	 */
	const bool stopping_transport = (_session.transport_stopped_or_stopping () && !_session.transport_stopped ())
	                                || _session.stop_request_pending () || stop_request_pending ();
	if (speed > 0.0 && (_cue_recording.load () || _session.actively_recording ())) {
		_recorded_since_last_stop.store (true, std::memory_order_relaxed);
	}
	const bool rec_arr_regions = (speed > 0.0) && !stopping_transport && _cue_record_regions.load () && (_cue_recording.load () || _session.actively_recording ());
	auto close_arr_rec_span = [this] (samplepos_t at_s) {
		if (_arr_rec_slot >= 0) {
			const samplepos_t stop_s = (_arr_rec_last_end_sample > 0 && at_s < _arr_rec_last_end_sample) ? _arr_rec_last_end_sample : at_s;
			CueRegionEvent ev (_arr_rec_slot, stop_s, 0, CueRegionEvent::Stop, _arr_rec_open_gen);
			if (_arr_rec_events.write (&ev, 1) == 1) {
				_any_arr_rec_unflushed.store (true, std::memory_order_release);
			} else {
				_arr_rec_dropped.fetch_add (1);
			}
			_arr_rec_slot = -1;
			_arr_rec_last_process_index = 0;
			_arr_rec_last_end_sample = 0;
		}
	};

	if (!rec_arr_regions) {
		close_arr_rec_span (start_sample);
	}

	const bool back_to_arr = _requests.back_to_arrangement.exchange (false);
	bool allstop = _requests.stop_all.exchange (false);
	if (back_to_arr) {
		allstop = true;
		_started_playing.store (false);
		_bta_cleared.store (true);
		_active_scene = -1;
		_locate_armed = false;
	}
	bool    was_recorded;
	int32_t cue_bang = _session.first_cue_within (start_sample, end_sample, was_recorded);

	if (!back_to_arr && (!_cue_recording || !was_recorded)) {

		if (cue_bang == CueRecord::stop_all) {

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 sees STOP ALL!\n", order()));

			/* reached a "stop all cue-launched cues from playing"
			 * marker.The stop is quantized, not immediate.
			 */

			if (_currently_playing) {
				_currently_playing->stop_quantized ();
			}

			_locate_armed = false;

		} else if (cue_bang >= 0) {
			_active_scene = cue_bang;
			_locate_armed = false;
		}
	}

	/* if at this point there is an active cue, make it trigger
	 * our corresponding slot
	 */

	if (_active_scene >= 0 && !stopping_transport) {
		DEBUG_TRACE (DEBUG::Triggers, string_compose ("tb noticed active scene %1\n", _active_scene));
		if (_active_scene < (int32_t) all_triggers.size()) {
			if (!all_triggers[_active_scene]->cue_isolated()) {
				if (all_triggers[_active_scene]->playable()) {
					if (_currently_playing) {
						_currently_playing->set_scene_switch (true);
					}
					all_triggers[_active_scene]->bang ();
				} else {
					stop_all_quantized ();  //empty slot, this should work as a Stop for the running clips
					if (_active_slots > 0 && !_session.transport_stopped_or_stopping ()) {
						_started_playing.store (true);
					}

					//TODO:  can we set a flag so the UI reports that we are stopping?
				}
			}
		}
	}

	for (uint64_t n = 0; n < all_triggers.size(); ++n) {
		all_triggers[n]->check_edit_swap (timepos_t (start_sample), _currently_playing == all_triggers[n], bufs);
	}

	/* handle any incoming requests from the GUI or other
	 * non-MIDI UIs
	 */

	process_requests (bufs);

	if (_requests.bta_superseded.exchange (false)) {
		stop_all ();
		if (_currently_playing) {
			close_arr_rec_span (start_sample);
			_currently_playing->shutdown (bufs, 0);
			_currently_playing = 0;
			send_property_change (Properties::currently_playing);
		}
		_started_playing.store (false);
	}

	/*  let each slot process any individual state requests
	 */

	std::vector<uint32_t> to_run;

	bool any_bang = false;
	for (auto & trig : all_triggers) {
		if (trig->bang_pending ()) {
			any_bang = true;
		}
		trig->process_state_requests (bufs, nframes - 1);
	}
	if (any_bang && !stopping_transport) {
		_locate_armed = false;
	}

	/* cue handling is over at this point, reset _active_scene to reflect this */

	_active_scene = -1;

	if (_currently_playing && _currently_playing->state() == Trigger::Stopped) {
		_currently_playing = 0;
	}

	for (uint32_t n = 0; n < all_triggers.size(); ++n) {
		if (all_triggers[n] != _currently_playing) {
			maybe_swap_pending (n);
		}
	}

	/* Hypnomix: while the transport declicks to a stop, drop launches
	 * queued since the stop began (realtime_handle_transport_stopped()
	 * already cleared the queue once). They would start after the stop,
	 * ask for a roll, and the transport ignored the stop.
	 */
	if (stopping_transport) {
		explicit_queue.reset ();
	}

	/* if there is no active slot, see if there any queued up
	 */

	if (!_currently_playing && !allstop) {
		if ((_currently_playing = get_next_trigger()) != 0) {
			maybe_swap_pending (_currently_playing->index());
			_currently_playing->startup (bufs, 0);
			send_property_change (Properties::currently_playing);
			active_trigger_boxes.fetch_add (1);
		}
	}

	/* if we've been told to stop all slots, do so
	 */

	if (allstop) {
		stop_all ();
		if (back_to_arr) {
			if (_currently_playing) {
				close_arr_rec_span (start_sample);
				_currently_playing->shutdown (bufs, 0);
				_currently_playing = 0;
				send_property_change (Properties::currently_playing);
			}
			_started_playing.store (false);
		}
	}

	if (_locate_armed && _cancel_locate_armed) {
		if (_currently_playing) {
			_currently_playing->shutdown (bufs, 0);
			_currently_playing = 0;
			send_property_change (Properties::currently_playing);
		}

		_cancel_locate_armed = false;

	} else if (!_locate_armed) {

		_cancel_locate_armed = false;
	}

	/* nothing to do?
	 */

	if (!_currently_playing) {
		close_arr_rec_span (start_sample);
		DEBUG_TRACE (DEBUG::Triggers, "nothing currently playing 1, reset stop_all to false\n");
		_stop_all = false;

		/* nobody is active, but we should catch up on changes
		 * requested by the UI
		 */

		for (auto & trig : all_triggers) {
			trig->update_properties();
		}

		return;
	}

	/* some trigger is active, but the others should catch up on changes
	 * requested by the UI
	 */

	for (auto & trig : all_triggers) {
		if (trig != _currently_playing) {
			trig->update_properties();
		}
	}

	/* transport must be active for triggers */

	if (!_locate_armed) {
		if (speed == 0.0 && !allstop) {
			close_arr_rec_span (start_sample);
			// if (_currently_playing->state() != Trigger::WaitingToStart) {
			// std::cerr <<"transport not rolling and trigger in state " << enum_2_string (_currently_playing->state()) << std::endl;
			//}
			/* Hypnomix: not while a stop is under way (declicking, or
			 * stopped with the stop's butler work still pending). A
			 * slot launched just before the stop would otherwise ask
			 * for a roll that the transport state machine defers and
			 * runs right after the stop: the transport ignored stop.
			 * The stop's butler half shuts such slots down.
			 */
			if (!_session.transport_stopped () || _session.transport_locating () || _session.transport_work_pending ()
			    || _session.stop_request_pending () || stop_request_pending ()) {
				return;
			}
			maybe_request_roll (_session);
			return;
		}
	} else {

		/* _locate_armed is true, so _currently_playing has been
		   fast-forwarded to our position, and is ready to
		   play. However, for MIDI triggers, we may need to dump a
		   bunch of state into our BufferSet to ensure that the state
		   of things matches the way it would have been had we actually
		   played the trigger/slot from the start.
		*/

		if (speed != 0.0) {
			if (tracker && bufs.count().n_midi()) {
				tracker->flush (bufs.get_midi (0), 0, true);
			}
			_locate_armed = false;
		} else {
			return;
		}
	}

	/* now get the information we need related to the tempo map and the
	 * timeline
	 */

	const Temporal::Beats end_beats (timepos_t (end_sample).beats());
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use());
	uint32_t max_chans = 0;
	TriggerPtr nxt;
	pframes_t dest_offset = 0;

	while (nframes) {

		/* start can move if we have to switch triggers in mid-process cycle */

		const Temporal::Beats start_beats (timepos_t (start_sample).beats());
		const double bpm = tmap->quarters_per_minute_at (timepos_t (start_beats));

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("nf loop, ss %1 es %2 sb %3 eb %4 bpm %5\n", start_sample, end_sample, start_beats, end_beats, bpm));

		 /* see if there's another trigger explicitly queued */

		RingBuffer<uint32_t>::rw_vector rwv;
		explicit_queue.get_read_vector (&rwv);

		if (rwv.len[0] > 0) {

			DEBUG_TRACE (DEBUG::Triggers, string_compose ("explicit queue rvec %1 + %2\n", rwv.len[0], rwv.len[1]));

			/* peek at it without dequeing it */

			uint32_t n = *(rwv.buf[0]);
			nxt = trigger (n);

			/* if user triggered same clip, that will have been handled as
			 * it processed bang requests. Nothing to do here otherwise.
			 */

			if (nxt != _currently_playing) {

				/* user has triggered a different slot than the currently waiting-to-play or playing slot */

				if (nxt->legato()) {
					/* We want to start this trigger immediately, without
					 * waiting for quantization points, and it should start
					 * playing at the same internal offset as the current
					 * trigger.
					 */

					explicit_queue.increment_read_idx (1); /* consume the entry we peeked at */

					nxt->set_legato_offset (_currently_playing->current_pos());

					/* starting up next trigger, check for pending */

					maybe_swap_pending (n);
					nxt = trigger (n);

					nxt->jump_start_at (start_sample);
					_currently_playing->jump_stop (bufs, dest_offset);
					/* and switch */
					DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 => %2 switched to in legato mode\n", _currently_playing->index(), nxt->index()));
					_currently_playing = nxt;
					send_property_change (Properties::currently_playing);

				} else {

					/* no legato-switch */

					if (_currently_playing->state() == Trigger::Stopped) {

						explicit_queue.increment_read_idx (1); /* consume the entry we peeked at */

						/* starting up next trigger, check for pending */
						maybe_swap_pending (n);
						nxt = trigger (n);

						nxt->startup (bufs, dest_offset);
						DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 was finished, started %2\n", _currently_playing->index(), nxt->index()));
						_currently_playing = nxt;
						send_property_change (Properties::currently_playing);

					} else if (_currently_playing->state() != Trigger::WaitingToSwitch) {

						/* Notice that this condition
						 * leaves the next trigger to
						 * run in the queue.
						 */

						/* but just begin stoppingthe currently playing slot */
						_currently_playing->begin_switch (nxt);
						DEBUG_TRACE (DEBUG::Triggers, string_compose ("start stop for %1 before switching to %2\n", _currently_playing->index(), nxt->index()));

					}

				}
			}
		}

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("currently playing: %1 (%4/%5), length %6 FL %7 state now %2 stop all ? %3\n",
		                                              _currently_playing->name(), enum_2_string (_currently_playing->state()), _stop_all, order(), _currently_playing->index(),
		                                              _currently_playing->the_region() ?
		                                              _currently_playing->the_region()->length().beats().str() : std::string ("??"),
		                                              _currently_playing->follow_length()));

		/* if we're not in the process of stopping all active triggers,
		 * but the current one has stopped, decide which (if any)
		 * trigger to play next.
		 */

		if (_currently_playing->state() == Trigger::Stopped) {
			if (!_stop_all && !_currently_playing->explicitly_stopped()) {
				DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 has stopped, need next...\n", _currently_playing->name()));
				if (handle_stopped_trigger (bufs, dest_offset)) {
					break;
				}

			} else {

				_currently_playing = 0;
				send_property_change (Properties::currently_playing);
				DEBUG_TRACE (DEBUG::Triggers, "currently playing was stopped, but stop_all was set #2, leaving nf loop\n");
				/* leave nframes loop */
				break;
			}
		}

		pframes_t frames_covered;


		AudioTrack const * trk = static_cast<AudioTrack*> (_owner);
		if (trk) {
			max_chans = std::max (trk->input()->n_ports().n_audio(), max_chans);
		}

		/* Quantize offset will generally be zero, but if non-zero, it
		 * represents an initial "skip" in the output buffers required
		 * to align the trigger output with its quantization. This
		 * means that the total portion of the buffer covered by the
		 * trigger is the sum of the quantize offset and "frames
		 * covered".
		 *
		 * Quantize offset will only be non-zero for a trigger that is
		 * actually going to output its initial samples somewhere in
		 * this process cycle (but after the beginning of the cycle).
		 */

		pframes_t quantize_offset;

		const int32_t        rec_cur_slot    = (int32_t) _currently_playing->index ();
		const Trigger::State rec_state_pre   = _currently_playing->state ();
		const uint32_t       rec_loop_pre    = _currently_playing->loop_count ();
		const samplepos_t    rec_pi_pre      = _currently_playing->current_pos ().samples ();
		const samplepos_t    rec_cycle_start = start_sample;

		frames_covered = _currently_playing->run (bufs, start_sample, end_sample, start_beats, end_beats, nframes, dest_offset, bpm, quantize_offset);

		{
			const Trigger::State post_run_state = _currently_playing->state ();
			const bool           clip_played    = (rec_state_pre != Trigger::WaitingToStart && rec_state_pre != Trigger::Stopped)
			                                      || (post_run_state != Trigger::WaitingToStart && post_run_state != Trigger::Stopped)
			                                      || (rec_state_pre == Trigger::WaitingToStart && post_run_state == Trigger::Stopped && frames_covered > 0);
			if (clip_played) {
				_started_playing.store (true);
			}
		}

		if (rec_arr_regions) {
			const Trigger::State rec_state_post = _currently_playing->state ();
			const uint32_t       rec_loop_post  = _currently_playing->loop_count ();
			const samplepos_t    rec_pi_post    = _currently_playing->current_pos ().samples ();
			const bool           played_in_call = (frames_covered > 0)
			                                      && !(rec_state_pre == Trigger::WaitingToStart && rec_state_post == Trigger::WaitingToStart)
			                                      && !(rec_state_pre == Trigger::Stopped && rec_state_post == Trigger::Stopped);

			if (played_in_call) {
				const samplepos_t span_start  = rec_cycle_start + quantize_offset;
				const samplepos_t span_end    = span_start + frames_covered;
				const bool        discont     = (_arr_rec_last_end_sample > 0) && (std::abs (span_start - _arr_rec_last_end_sample) > 4);
				const bool        retriggered = (rec_state_pre == Trigger::WaitingForRetrigger && rec_state_post != Trigger::WaitingForRetrigger);
				const bool        restarted   = (_arr_rec_slot == rec_cur_slot)
				                               && ((rec_loop_pre != _arr_rec_loop_cnt)
				                                   || (rec_pi_pre < _arr_rec_last_process_index)
				                                   || (rec_state_pre == Trigger::WaitingToStart)
				                                   || retriggered
				                                   || discont);

				if (_arr_rec_slot >= 0 && (_arr_rec_slot != rec_cur_slot || restarted)) {
					const samplepos_t prev_end = (_arr_rec_last_end_sample > 0 && _arr_rec_last_end_sample <= span_start)
					                                 ? _arr_rec_last_end_sample
					                                 : span_start;
					close_arr_rec_span (prev_end);
				}

				if (_arr_rec_slot < 0) {
					/* Reserve at least 2 slots (Start + matching Stop) so ring overflow
					 * drops and counts the new span rather than leaving an unclosed Start
					 * that stretches to fallback_end. */
					if (_arr_rec_events.write_space () >= 2) {
						samplepos_t clip_off = 0;
						if (!retriggered && rec_state_pre != Trigger::WaitingToStart && rec_pi_pre > 0) {
							clip_off = rec_pi_pre;
						} else if (!retriggered && rec_pi_post > (samplepos_t) frames_covered) {
							clip_off = rec_pi_post - (samplepos_t) frames_covered;
						}
						CueRegionEvent ev (rec_cur_slot, span_start, clip_off, CueRegionEvent::Start, rec_gen);
						if (_arr_rec_events.write (&ev, 1) == 1) {
							_any_arr_rec_unflushed.store (true, std::memory_order_release);
							_arr_rec_slot = rec_cur_slot;
							_arr_rec_loop_cnt = rec_loop_pre;
							_arr_rec_open_gen = rec_gen;
						} else {
							_arr_rec_dropped.fetch_add (1);
						}
					} else {
						_arr_rec_dropped.fetch_add (1);
					}
				}

				_arr_rec_last_end_sample = span_end;
				_arr_rec_last_process_index = rec_pi_post;

				if (rec_state_post == Trigger::Stopped || rec_state_post == Trigger::Stopping
				    || rec_state_post == Trigger::WaitingToStart || rec_loop_post != rec_loop_pre) {
					close_arr_rec_span (span_end);
				}
			} else if (_arr_rec_slot >= 0) {
				close_arr_rec_span (_arr_rec_last_end_sample > 0 ? _arr_rec_last_end_sample : rec_cycle_start);
			}
		}

		const pframes_t total_advance = quantize_offset + frames_covered;
		nframes      = (total_advance <= nframes) ? (nframes - total_advance) : 0;
		start_sample += total_advance;
		dest_offset  += total_advance;

		DEBUG_TRACE (DEBUG::Triggers, string_compose ("trig %1 ran, covered %2 state now %3 nframes now %4\n",
		                                              _currently_playing->name(), frames_covered, enum_2_string (_currently_playing->state()), nframes));

		/* it is possible that the current trigger stopped right on our
		 * run() call boundary. If so, be sure to notice because
		 * otherwise we were already set to break from this
		 * nframes-testing while loop; _currently_playing
		 * will still be set, and we will never progress on subsequent
		 * calls to ::run()
		 */

		if (nframes == 0 && _currently_playing->state() == Trigger::Stopped) {
			if (!_stop_all && !_currently_playing->explicitly_stopped()) {
				(void) handle_stopped_trigger (bufs, dest_offset);
			} else {
				_currently_playing = 0;
				send_property_change (Properties::currently_playing);
			}
		}
	}

	if (!_currently_playing) {
		DEBUG_TRACE (DEBUG::Triggers, "nothing currently playing 2, reset stop_all to false\n");
		_stop_all = false;
	}

	/* audio buffer (channel) count determined by max of input and
	 * _currently_playing's channel count (if it was audio).
	 */

	ChanCount cc (DataType::AUDIO, max_chans);

	/* MIDI buffer count not changed */
	cc.set_midi (bufs.count().n_midi());

	bufs.set_count (cc);
}

int
TriggerBox::determine_next_trigger (uint32_t current)
{
	uint32_t n;
	uint32_t runnable = 0;
	std::vector<int32_t> possible_targets;

	possible_targets.reserve (TriggerBox::default_triggers_per_box);

	/* count number of triggers that can actually be run (i.e. they have a region) */

	for (uint32_t n = 0; n < all_triggers.size(); ++n) {
		if (all_triggers[n]->playable()) {
			runnable++;
		}
	}

	if (runnable == 0 || !all_triggers[current]->playable()) {
		return -1;
	}

	if (all_triggers[current]->follow_action0 ().type == FollowAction::None) {
		/* when left follow action is disabled, no follow action */
		return -1;
	}

	/* decide which of the two follow actions we're going to use (based on
	 * random number and the probability setting)
	 */

	int r = _pcg.rand (100); // 0 .. 99
	FollowAction fa;

	if (r >= all_triggers[current]->follow_action_probability()) {
		fa = all_triggers[current]->follow_action0 ();
	} else {
		fa = all_triggers[current]->follow_action1 ();
	}

	/* first switch: deal with the "special" cases where we either do
	 * nothing or just repeat the current trigger
	 */

	DEBUG_TRACE (DEBUG::Triggers, string_compose ("choose next trigger using follow action %1 given prob %2 and rnd %3\n", fa.to_string(), all_triggers[current]->follow_action_probability(), r));

	if (fa.type == FollowAction::Stop) {
		return -1;
	}

	if (runnable == 1) {
		/* there's only 1 runnable trigger, so the "next" one
		   is the same as the current one.
		*/
		return current;
	}

	/* second switch: handle the "real" follow actions */

	switch (fa.type) {
	case FollowAction::None:
		return -1;

	case FollowAction::Again:
		return current;

	case FollowAction::ForwardTrigger:
		n = current;
		while (true) {
			++n;

			if (n >= all_triggers.size()) {
				n = 0;
			}

			if (n == current) {
				break;
			}

			if (all_triggers[n]->playable() && !all_triggers[n]->active()) {
				return n;
			}
		}
		break;

	case FollowAction::ReverseTrigger:
		n = current;
		while (true) {
			if (n == 0) {
				n = all_triggers.size() - 1;
			} else {
				n -= 1;
			}

			if (n == current) {
				break;
			}

			if (all_triggers[n]->playable() && !all_triggers[n]->active ()) {
				return n;
			}
		}
		break;

	case FollowAction::FirstTrigger:
		for (n = 0; n < all_triggers.size(); ++n) {
			if (all_triggers[n]->playable() && !all_triggers[n]->active ()) {
				return n;
			}
		}
		break;
	case FollowAction::LastTrigger:
		for (int i = all_triggers.size() - 1; i >= 0; --i) {
			if (all_triggers[i]->playable() && !all_triggers[i]->active ()) {
				return i;
			}
		}
		break;

	case FollowAction::JumpTrigger:
		for (std::size_t n = 0; n < TriggerBox::default_triggers_per_box; ++n) {
			if (fa.targets.test (n) && all_triggers[n]->playable()) {
				possible_targets.push_back (n);
			}
		}
		if (possible_targets.empty()) {
			return 1;
		}
		return possible_targets[_pcg.rand (possible_targets.size())];


	/* NOTREACHED */
	case FollowAction::Stop:
		break;

	}

	return current;
}

XMLNode&
TriggerBox::get_state () const
{
	XMLNode& node (Processor::get_state ());

	node.set_property (X_("type"), X_("triggerbox"));
	node.set_property (X_("data-type"), _data_type.to_string());
	node.set_property (X_("order"), _order);
	XMLNode* trigger_child (new XMLNode (X_("Triggers")));

	{
		PBD::RWLock::ReaderLock lm (trigger_lock);
		for (auto const & t : all_triggers) {
			trigger_child->add_child_nocopy (t->get_state());
		}
	}

	node.add_child_nocopy (*trigger_child);

	return node;
}

int
TriggerBox::set_state (const XMLNode& node, int version)
{
	Processor::set_state (node, version);

	XMLNode* tnode (node.child (X_("Triggers")));
	if (!tnode) {
		return -1;
	}

	node.get_property (X_("data-type"), _data_type);
	node.get_property (X_("order"), _order);

	XMLNodeList const & tchildren (tnode->children());

	drop_triggers ();

	{
		PBD::RWLock::WriterLock lm (trigger_lock);

		for (auto const & tchild : tchildren) {
			TriggerPtr trig;

			/* Note use of a custom delete function. We cannot
			   delete the old trigger from the RT context where the
			   trigger swap will happen, so we will ask the trigger
			   helper thread to take care of it.
			*/

			if (_data_type == DataType::AUDIO) {
				trig.reset (new AudioTrigger (all_triggers.size(), *this), Trigger::request_trigger_delete);
				all_triggers.push_back (trig);
				trig->set_state (*tchild, version);
			} else if (_data_type == DataType::MIDI) {
				trig.reset (new MIDITrigger (all_triggers.size(), *this), Trigger::request_trigger_delete);
				all_triggers.push_back (trig);
				trig->set_state (*tchild, version);
			}
			if (trig->playable ()) {
				_active_slots++;
			}
		}

		/* HypnoMix 0.6.0: pad older 16-slot sessions up to default_triggers_per_box (64) */
		while (all_triggers.size () < static_cast<size_t> (TriggerBox::default_triggers_per_box)) {
			TriggerPtr trig;
			if (_data_type == DataType::AUDIO) {
				trig.reset (new AudioTrigger (all_triggers.size (), *this), Trigger::request_trigger_delete);
			} else {
				trig.reset (new MIDITrigger (all_triggers.size (), *this), Trigger::request_trigger_delete);
			}
			all_triggers.push_back (trig);
		}
		while (pending.size () < all_triggers.size ()) {
			pending.push_back (std::atomic<Trigger*> (0));
		}
	}

	/* Since _active_slots may have changed, we could consider sending
	 * EmptyStatusChanged, but for now we don't consider ::set_state() to
	 * be used except at session load.
	 */

	return 0;
}

MultiAllocSingleReleasePool* TriggerBox::Request::pool;

void
TriggerBox::init_pool ()
{
	/* "indirection" is because the Request struct is private, and so
	   nobody else can call its ::init_pool() static method.
	*/

	Request::init_pool ();
}

void
TriggerBox::Request::init_pool ()
{
	pool = new MultiAllocSingleReleasePool (X_("TriggerBoxRequests"), sizeof (TriggerBox::Request), 1024);
}

void*
TriggerBox::Request::operator new (size_t)
{
	return pool->alloc();
 }

void
TriggerBox::Request::operator delete (void *ptr, size_t /*size*/)
{
	return pool->release (ptr);
}

void
TriggerBox::process_requests (BufferSet& bufs)
{
	Request* r;

	while (requests.read (&r, 1) == 1) {
		process_request (bufs, r);
	}
}

void
TriggerBox::process_request (BufferSet& bufs, Request* req)
{
	switch (req->type) {
	case Request::Use:
		break;
	}

	delete req; /* back to the pool, RT-safe */
}

double
TriggerBox::position_as_fraction () const
{
	TriggerPtr cp = _currently_playing;
	if (!cp) {
		return -1;
	}
	return cp->position_as_fraction ();
}

void
TriggerBox::realtime_handle_transport_stopped ()
{
	if (_arr_rec_slot >= 0) {
		const samplepos_t stop_s = (_arr_rec_last_end_sample > 0) ? _arr_rec_last_end_sample : _session.transport_sample ();
		CueRegionEvent ev (_arr_rec_slot, stop_s, 0, CueRegionEvent::Stop, _arr_rec_open_gen);
		if (_arr_rec_events.write (&ev, 1) == 1) {
			_any_arr_rec_unflushed.store (true, std::memory_order_release);
		} else {
			_arr_rec_dropped.fetch_add (1);
		}
		_arr_rec_slot = -1;
		_arr_rec_last_process_index = 0;
		_arr_rec_last_end_sample = 0;
	}

	Processor::realtime_handle_transport_stopped ();
	_requests.back_to_arrangement.store (false);
	_requests.bta_superseded.store (false);
	stop_all ();
	_active_scene = -1;
	_currently_playing = 0;
	_actively_playing.store (false);
	_started_playing.store (false);
	publish_playing_snapshot ();

	for (auto & trig : all_triggers) {
		trig->disarm ();
	}
}

void
TriggerBox::drain_arrangement_record_events (std::vector<CueRegionEvent>& out)
{
	CueRegionEvent ev;
	while (_arr_rec_events.read (&ev, 1) == 1) {
		if (ev.gen >= _arr_rec_min_gen) {
			out.push_back (ev);
		}
	}
}

bool
TriggerBox::arr_rec_flush_pending ()
{
	return _pending_arr_flushes.load () > 0;
}

void
TriggerBox::mark_post_record_flush_started ()
{
	_post_record_flush_started.fetch_add (1, std::memory_order_acq_rel);
}

uint64_t
TriggerBox::post_record_flush_started ()
{
	return _post_record_flush_started.load (std::memory_order_acquire);
}

void
TriggerBox::advance_post_record_flush_done (uint64_t gen)
{
	if (gen == 0) {
		return;
	}
	uint64_t cur = _post_record_flush_done.load (std::memory_order_acquire);
	while (cur < gen && !_post_record_flush_done.compare_exchange_weak (cur, gen, std::memory_order_acq_rel, std::memory_order_acquire)) {}
}

bool
TriggerBox::post_record_flush_pending ()
{
	return _post_record_flush_done.load (std::memory_order_acquire) < _post_record_flush_started.load (std::memory_order_acquire)
	    || _pending_arr_flushes.load (std::memory_order_acquire) > 0;
}

bool
TriggerBox::consume_recorded_since_last_stop ()
{
	return _recorded_since_last_stop.exchange (false, std::memory_order_acq_rel);
}

bool
TriggerBox::has_unflushed_arr_rec_events ()
{
	return _any_arr_rec_unflushed.load (std::memory_order_acquire);
}

void
TriggerBox::request_flush_arrangement_regions (Session& session, samplepos_t fallback_end, uint64_t flush_gen)
{
	PBD::EventLoop*                    loop = nullptr;
	std::shared_ptr<std::atomic<bool>> alive_tok;
	{
		PBD::Mutex::Lock lm (_ui_loop_mutex);
		loop      = _ui_event_loop;
		alive_tok = _ui_session_alive;
	}
	if (!loop || !alive_tok || !alive_tok->load ()) {
		advance_post_record_flush_done (flush_gen);
		return;
	}
	if (PBD::EventLoop::get_event_loop_for_thread () == loop) {
		if (!session.deletion_in_progress ()) {
			flush_arrangement_regions (session, fallback_end);
		}
		advance_post_record_flush_done (flush_gen);
		return;
	}
	Session* sess = &session;
	_pending_arr_flushes.fetch_add (1);
	const bool queued = loop->call_slot (MISSING_INVALIDATOR, [sess, fallback_end, alive_tok, flush_gen] () {
		if (alive_tok->load () && !sess->deletion_in_progress ()) {
			TriggerBox::flush_arrangement_regions (*sess, fallback_end);
		}
		TriggerBox::advance_post_record_flush_done (flush_gen);
		_pending_arr_flushes.fetch_sub (1);
	});
	if (!queued) {
		advance_post_record_flush_done (flush_gen);
		_pending_arr_flushes.fetch_sub (1);
	}
}

int
TriggerBox::flush_arrangement_regions (Session& session, samplepos_t fallback_end)
{
	PBD::Mutex::Lock lm (_arr_rec_flush_mutex);
	_any_arr_rec_unflushed.store (false, std::memory_order_release);

	struct RecSpan {
		int32_t     slot;
		samplepos_t start_sample;
		samplepos_t end_sample;
		samplepos_t clip_offset;
	};
	struct TrackSpans {
		std::shared_ptr<Track> track;
		std::vector<RecSpan>   spans;
	};

	const Location* punch   = session.locations () ? session.locations ()->auto_punch_location () : nullptr;
	const bool      use_pin = punch && session.config.get_punch_in ();
	const bool      use_pou = punch && session.config.get_punch_out ();

	std::shared_ptr<RouteList const> rl = session.get_routes ();
	if (!rl) {
		return 0;
	}

	/* Advance recording generation before draining so any late in-flight RT
	 * Start event stamped with the previous generation will be ignored on
	 * future flushes instead of leaking an orphaned Start. */
	const uint64_t next_gen = _arr_rec_gen.fetch_add (1) + 1;

	std::vector<TrackSpans> all_track_spans;

	for (auto const& r : *rl) {
		std::shared_ptr<Track> tr = std::dynamic_pointer_cast<Track> (r);
		if (!tr || !tr->triggerbox () || !tr->playlist ()) {
			continue;
		}
		std::shared_ptr<TriggerBox> box = tr->triggerbox ();

		const uint64_t dropped = box->_arr_rec_dropped.load ();
		if (dropped > box->_arr_rec_dropped_logged) {
			warning << string_compose (_("TriggerBox (%1): dropped %2 Session-to-Arrangement recording event(s) due to ring overflow"),
			                           tr->name (), dropped - box->_arr_rec_dropped_logged) << endmsg;
			box->_arr_rec_dropped_logged = dropped;
		}

		std::vector<CueRegionEvent> raw;
		box->drain_arrangement_record_events (raw);
		box->_arr_rec_min_gen = next_gen;
		if (raw.empty ()) {
			continue;
		}

		TrackSpans ts;
		ts.track = tr;

		bool    open      = false;
		RecSpan cur_span  = { -1, 0, 0, 0 };

		for (auto const& ev : raw) {
			if (ev.kind == CueRegionEvent::Start) {
				if (open) {
					cur_span.end_sample = std::max (cur_span.start_sample, ev.when);
					if (cur_span.end_sample > cur_span.start_sample) {
						ts.spans.push_back (cur_span);
					}
				}
				open                  = true;
				cur_span.slot         = ev.slot;
				cur_span.start_sample = ev.when;
				cur_span.end_sample   = ev.when;
				cur_span.clip_offset  = std::max<samplepos_t> (0, ev.clip_offset);
			} else if (ev.kind == CueRegionEvent::Stop) {
				if (open) {
					cur_span.end_sample = std::max (cur_span.start_sample, ev.when);
					if (cur_span.end_sample > cur_span.start_sample) {
						ts.spans.push_back (cur_span);
					}
					open = false;
				}
			}
		}

		if (open) {
			/* Recording was stopped/disabled while rolling: close the open span at fallback_end. */
			cur_span.end_sample = std::max (cur_span.start_sample, fallback_end);
			if (cur_span.end_sample > cur_span.start_sample) {
				ts.spans.push_back (cur_span);
			}
		}

		/* Clamp against auto-punch range when enabled */
		if (use_pin || use_pou) {
			std::vector<RecSpan> clamped;
			for (auto sp : ts.spans) {
				if (use_pin && sp.start_sample < punch->start_sample ()) {
					const samplecnt_t delta = punch->start_sample () - sp.start_sample;
					sp.start_sample = punch->start_sample ();
					sp.clip_offset += delta;
				}
				if (use_pou && sp.end_sample > punch->end_sample ()) {
					sp.end_sample = punch->end_sample ();
				}
				if (sp.end_sample > sp.start_sample) {
					clamped.push_back (sp);
				}
			}
			ts.spans.swap (clamped);
		}

		if (!ts.spans.empty ()) {
			all_track_spans.push_back (std::move (ts));
		}
	}

	if (all_track_spans.empty ()) {
		return 0;
	}

	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use ());
	int                           regions_written = 0;
	samplepos_t                   min_start       = std::numeric_limits<samplepos_t>::max ();
	samplepos_t                   max_end         = 0;

	session.begin_reversible_command (_("record session clips to arrangement"));

	for (auto const& ts : all_track_spans) {
		std::shared_ptr<Track>      tr  = ts.track;
		std::shared_ptr<TriggerBox> box = tr->triggerbox ();
		std::shared_ptr<Playlist>   pl  = tr->playlist ();
		if (!box || !pl) {
			continue;
		}

		pl->clear_changes ();
		pl->clear_owned_changes ();
		pl->freeze ();
		bool track_modified = false;

		for (auto const& sp : ts.spans) {
			if (sp.slot < 0 || sp.end_sample <= sp.start_sample) {
				continue;
			}
			TriggerPtr tg = box->trigger ((TriggerBox::Triggers::size_type) sp.slot);
			if (!tg) {
				continue;
			}
			std::shared_ptr<Region> src_region = tg->the_region ();
			if (!src_region || pl->data_type () != src_region->data_type ()) {
				continue;
			}

			if (pl->data_type () == DataType::AUDIO) {
				const samplecnt_t src_len = src_region->length_samples ();
				if (src_len <= 0) {
					continue;
				}
				const samplecnt_t off       = (sp.clip_offset > 0) ? (sp.clip_offset % src_len) : 0;
				const samplecnt_t avail     = std::max<samplecnt_t> (0, src_len - off);
				const samplecnt_t want_len  = sp.end_sample - sp.start_sample;
				const samplecnt_t piece_len = std::min (want_len, avail);
				if (piece_len <= 0) {
					continue;
				}

				PropertyList plist (src_region->derive_properties ());
				plist.add (Properties::whole_file, false);
				std::shared_ptr<Region> copy = RegionFactory::create (src_region, plist);
				if (!copy) {
					continue;
				}
				pl->add_region (copy, timepos_t (sp.start_sample), 1.0, false);
				if (piece_len < copy->length_samples ()) {
					copy->set_length (timecnt_t (piece_len, timepos_t (sp.start_sample)));
				}
				if (off > 0) {
					copy->set_start (timepos_t (src_region->start_sample () + off));
				}
				const samplepos_t actual_start = copy->position_sample ();
				const samplepos_t actual_end   = actual_start + copy->length_samples ();
				min_start = std::min (min_start, actual_start);
				max_end   = std::max (max_end, actual_end);
				track_modified = true;
				++regions_written;
			} else if (pl->data_type () == DataType::MIDI) {
				const Temporal::Beats b_start   = tmap->quarters_at_sample (sp.start_sample);
				const Temporal::Beats b_end     = tmap->quarters_at_sample (sp.end_sample);
				const Temporal::Beats b_want    = (b_end > b_start) ? (b_end - b_start) : Temporal::Beats ();
				const Temporal::Beats src_b_len = src_region->length ().beats ();
				if (b_want == Temporal::Beats () || src_b_len == Temporal::Beats ()) {
					continue;
				}

				Temporal::Beats b_off;
				if (sp.clip_offset > 0) {
					if (sp.start_sample >= sp.clip_offset) {
						b_off = b_start - tmap->quarters_at_sample (sp.start_sample - sp.clip_offset);
					} else {
						b_off = tmap->quarters_at_sample (sp.start_sample + sp.clip_offset) - b_start;
					}
					if (b_off >= src_b_len) {
						b_off = b_off % src_b_len;
					}
				}
				const Temporal::Beats b_avail = (src_b_len > b_off) ? (src_b_len - b_off) : Temporal::Beats ();
				const Temporal::Beats b_piece = std::min (b_want, b_avail);
				if (b_piece == Temporal::Beats ()) {
					continue;
				}

				PropertyList plist (src_region->derive_properties ());
				plist.add (Properties::whole_file, false);
				std::shared_ptr<Region> copy = RegionFactory::create (src_region, plist);
				if (!copy) {
					continue;
				}
				pl->add_region (copy, timepos_t (b_start), 1.0, false);
				if (b_piece < copy->length ().beats ()) {
					timecnt_t new_len (b_piece, timepos_t (b_start));
					new_len.set_time_domain (pl->time_domain ());
					copy->set_length (new_len);
				}
				if (b_off > Temporal::Beats ()) {
					copy->set_start (timepos_t (src_region->start ().beats () + b_off));
				}
				const samplepos_t actual_start = copy->position_sample ();
				const samplepos_t actual_end   = actual_start + copy->length_samples ();
				min_start = std::min (min_start, actual_start);
				max_end   = std::max (max_end, actual_end);
				track_modified = true;
				++regions_written;
			}
		}

		pl->thaw ();
		if (track_modified) {
			pl->rdiff_and_add_command (&session);
		}
	}

	if (regions_written > 0 && max_end > min_start) {
		session.maybe_update_session_range (timepos_t (min_start), timepos_t (max_end));
		if (Location* sr = session.locations () ? session.locations ()->session_range_location () : nullptr) {
			if (timepos_t (max_end) > sr->end ()) {
				sr->set_end (timepos_t (max_end));
			}
		}
	}

	session.commit_reversible_command ();
	return regions_written;
}

void
TriggerBox::non_realtime_transport_stop (samplepos_t now, bool /*flush*/)
{
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 (%3): non-realtime stop at %2 (lat-adjusted to %4) PO %5 OL %6\n", order(), now, this, now + playback_offset(), playback_offset(), output_latency()));

	for (auto & t : all_triggers) {
		t->shutdown_from_fwd ();
	}

	/* Hypnomix: no fast_forward here. Session::non_realtime_stop always
	 * follows this with a locate (to the stop position, or to the pending
	 * locate target), and TriggerBox::non_realtime_locate fast-forwards
	 * there. Walking the cues here too ran once per box, serially in the
	 * butler, and kept a stop's butler work busy for up to 1.5 s.
	 */
}

void
TriggerBox::non_realtime_locate (samplepos_t now)
{
	DEBUG_TRACE (DEBUG::Triggers, string_compose ("%1 (%3): non-realtime locate at %2 (lat-adjusted to %4) PO %5 OL %6\n", order(), now, this, now + playback_offset(), playback_offset(), output_latency()));

	for (auto & t : all_triggers) {
		if (t->armed() && _arm_info) {
			setup_arm_info_bounds (*_arm_info, now, *t, t->capture_duration());
		} else {
			t->shutdown_from_fwd ();
		}
	}

	fast_forward (_session.cue_events(), now);
}

void
TriggerBox::tempo_map_changed ()
{
	/* called from process context, but before Session::process() */

	if (_currently_playing) {
		_currently_playing->tempo_map_changed ();
	}
}

void
TriggerBox::dump (std::ostream & ostr) const
{
	ostr << "TriggerBox " << order() << std::endl;
	for (auto const & t : all_triggers) {
		ostr << "\tTrigger " << t->index() << " state " << enum_2_string (t->state()) << std::endl;
	}
}

/* Thread */

MultiAllocSingleReleasePool* TriggerBoxThread::Request::pool = 0;

TriggerBoxThread::TriggerBoxThread ()
	: requests (1024)
	, _xthread (true)
{
	if (pthread_create_and_store ("TriggerBox Worker", &thread, _thread_work, this)) {
		error << _("Session: could not create triggerbox thread") << endmsg;
		throw failed_constructor ();
	}
}

TriggerBoxThread::~TriggerBoxThread()
{
	void* status;
	char msg = (char) Quit;
	_xthread.deliver (msg);
	pthread_join (thread, &status);
}

void *
TriggerBoxThread::_thread_work (void* arg)
{
	SessionEvent::create_per_thread_pool ("tbthread events", 4096);
	return ((TriggerBoxThread *) arg)->thread_work ();
}

void *
TriggerBoxThread::thread_work ()
{
	while (true) {

		char msg;

		if (_xthread.receive (msg, true) >= 0) {

			if (msg == (char) Quit) {
				return (void *) 0;
				abort(); /*NOTREACHED*/
			}

			Temporal::TempoMap::fetch ();

			Request* req;

			while (requests.read (&req, 1) == 1) {
				switch (req->type) {
				case SetRegion:
					if (!_discard_session_work.load ()) {
						req->box->set_region (req->slot, req->region);
					}
					break;
				case DeleteTrigger:
					delete_trigger (req->trigger);
					break;
				case BuildSourceAndRegion:
					if (!_discard_session_work.load ()) {
						build_source (req->trigger, req->duration, req->position, req->pre_capture);
					}
					break;
				case Flush:
					{
						PBD::Mutex::Lock lm (_flush_lock);
						_flushed = true;
						_flush_cond.signal ();
					}
					break;
				default:
					break;
				}
				delete req; /* back to pool */
			}
		}
	}

	return (void *) 0;
}

bool
TriggerBoxThread::queue_request (Request* req)
{
	char c = req->type;

	/* Quit is handled by simply delivering the request type (1 byte), with
	 * no payload in the FIFO. See ::thread_work() above.
	 */

	if (req->type != Quit) {
		if (requests.write (&req, 1) != 1) {
			return false;
		}
	}

	_xthread.deliver (c);
	return true;
}

bool
TriggerBoxThread::drain_for_session_end ()
{
	/* Hypnomix: on quit (SIGTERM) a clip recording that just finished could
	 * still be building its source here while ~Session freed the session
	 * directory and the trigger boxes (SIGSEGV in
	 * SessionDirectory::sources_root_2X via build_audio_source). Wait for
	 * the worker to reach a flush marker queued behind everything else,
	 * skipping the session work still queued.
	 */
	_discard_session_work.store (true);
	{
		PBD::Mutex::Lock lm (_flush_lock);
		_flushed = false;
	}

	bool ok = false;
	Request* req = new Request (Flush);
	for (int tries = 0; tries < 1000; ++tries) {
		if (queue_request (req)) {
			ok = true;
			break;
		}
		Glib::usleep (10000); /* FIFO full: the worker is busy draining it */
	}
	if (!ok) {
		delete req;
	} else {
		PBD::Mutex::Lock lm (_flush_lock);
		while (!_flushed) {
			if (!_flush_cond.wait_for (_flush_lock, std::chrono::milliseconds (10000))) {
				ok = _flushed;
				break;
			}
		}
	}

	_discard_session_work.store (false);
	return ok;
}

void*
TriggerBoxThread::Request::operator new (size_t)
{
	return pool->alloc ();
}

void
TriggerBoxThread::Request::operator delete (void* ptr, size_t)
{
	pool->release (ptr);
}

void
TriggerBoxThread::Request::init_pool ()
{
	pool = new MultiAllocSingleReleasePool (X_("TriggerBoxThreadRequests"), sizeof (TriggerBoxThread::Request), 1024);
}

void
TriggerBoxThread::set_region (TriggerBox& box, uint32_t slot, std::shared_ptr<Region> r)
{
	TriggerBoxThread::Request* req = new TriggerBoxThread::Request (TriggerBoxThread::SetRegion);

	req->box = &box;
	req->slot = slot;
	req->region = r;

	queue_request (req);
}

void
TriggerBoxThread::request_delete_trigger (Trigger* t)
{
	TriggerBoxThread::Request* req = new TriggerBoxThread::Request (DeleteTrigger);
	req->trigger  = t;
	queue_request (req);
}

void
TriggerBoxThread::request_build_source (Trigger* t, Temporal::timecnt_t const & len, Temporal::timepos_t const & timeline_pos, samplecnt_t pre_capture)
{
	TriggerBoxThread::Request* req = new TriggerBoxThread::Request (BuildSourceAndRegion);
	req->trigger  = t;
	req->pre_capture = pre_capture;
	req->duration = len;
	req->position = timeline_pos;
	queue_request (req);
}

void
TriggerBoxThread::delete_trigger (Trigger* t)
{
	delete t;
}

void
TriggerBoxThread::build_source (Trigger* t, Temporal::timecnt_t const & duration, Temporal::timepos_t const & pos, samplecnt_t pre_capture)
{
	MIDITrigger* mt = dynamic_cast<MIDITrigger*> (t);
	AudioTrigger* at;

	if (mt) {
		build_midi_source (mt, duration, pos, pre_capture);
	} else if ((at = dynamic_cast<AudioTrigger*> (t))) {
		build_audio_source (at, duration, pos, pre_capture);
	}
}

void
TriggerBoxThread::build_audio_source (AudioTrigger* t, Temporal::timecnt_t const & /*duration*/, Temporal::timepos_t const & pos, samplecnt_t pre_capture)
{
	Track* trk = static_cast<Track*> (t->box().owner());
	SourceList sources;

	for (uint32_t c = 0; c < t->channels(); ++c) {
		std::shared_ptr<AudioSource> as = t->box().session().create_audio_source_for_session (t->channels(), trk->name(), c);
		sources.push_back (as);
	}

	size_t n = 0;
	for (auto & src : sources) {
		std::dynamic_pointer_cast<AudioSource>(src)->write (t->raw_audio_data (n), t->raw_data_length());
		++n;
	}

	std::shared_ptr<FileSource> fs;

	SegmentDescriptor segment;
	Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::use());
	segment.set_extent (0, t->raw_data_length());
	segment.set_tempo (tmap->tempo_at (pos));
	segment.set_meter (tmap->meter_at (pos));

	for (auto & src : sources) {
		fs = std::dynamic_pointer_cast<FileSource> (src);
		fs->mark_immutable ();
		src->set_segment_descriptor (segment);
		SourceFactory::setup_peakfile (src, false);
	}

	fs = std::dynamic_pointer_cast<FileSource> (sources.front());
	assert (fs);

	/* now build the whole-file region */

	PropertyList plist;

	std::string region_name = region_name_from_path (fs->path(), true, false);

	plist.add (ARDOUR::Properties::start, samplepos_t (0));
	plist.add (ARDOUR::Properties::length, sources.front()->length ().samples());
	plist.add (ARDOUR::Properties::name, region_name);
	plist.add (ARDOUR::Properties::layer, 0);
	plist.add (ARDOUR::Properties::whole_file, true);
	plist.add (ARDOUR::Properties::external, false);
	plist.add (ARDOUR::Properties::opaque, true);

	std::shared_ptr<Region> whole = RegionFactory::create (sources, plist);
	/* ... and use a discrete copy as the region for the slot/trigger */
	PropertyList plist2;

	samplecnt_t capture_adjust = pre_capture;

	switch (trk->alignment_style()) {
	case CaptureTime:
		break;
	case ExistingMaterial:
		capture_adjust += t->box().capture_offset() + t->box().playback_offset();
		break;
	}

	plist2.add (ARDOUR::Properties::start, capture_adjust);
	plist2.add (ARDOUR::Properties::length, sources.front()->length ().samples() - capture_adjust);
	plist2.add (ARDOUR::Properties::whole_file, false);

	std::shared_ptr<Region> copy (RegionFactory::create (whole, plist2));

	t->set_region_in_worker_thread_from_capture (copy);
	/* make it loop */
	t->set_follow_action0 (FollowAction::Again);
}

void
TriggerBoxThread::build_midi_source (MIDITrigger* t, Temporal::timecnt_t const & duration, Temporal::timepos_t const & pos, samplecnt_t pre_capture)
{
	Track* trk = static_cast<Track*> (t->box().owner());
	std::shared_ptr<MidiSource> ms = t->box().session().create_midi_source_for_session (trk->name());
	assert (ms);

	RTMidiBufferBeats const & rtmb = t->rt_midi_buffer();

	{
		MidiSource::WriterLock lock (ms->mutex());
		ms->mark_streaming_midi_write_started (lock, Sustained);
		size_t nevents = 0;
		for (size_t n = 0; n < rtmb.size(); ++n) {
			RTMidiBufferBeats::Item const & item (rtmb[n]);
			uint32_t sz;
			uint8_t const * const b = rtmb.bytes (item, sz);
			Evoral::Event<Temporal::Beats> ev (Evoral::MIDI_EVENT, item.timestamp, sz, b);

			ms->append_event_beats (lock, ev);
			nevents++;
		}
		ms->mark_streaming_write_completed (lock, duration);
		ms->load_model (lock);
	}

	/* now build region */

	PropertyList plist;
	SourceList sources;
	std::shared_ptr<FileSource> fs (std::dynamic_pointer_cast<FileSource> (ms));
	assert (fs);

	sources.push_back (ms);

	std::string region_name = region_name_from_path (fs->path(), true, false);

	plist.add (ARDOUR::Properties::start, timecnt_t (Temporal::BeatTime));
	plist.add (ARDOUR::Properties::length, ms->length ());
	plist.add (ARDOUR::Properties::name, region_name);
	plist.add (ARDOUR::Properties::layer, 0);
	plist.add (ARDOUR::Properties::whole_file, true);
	plist.add (ARDOUR::Properties::external, false);
	plist.add (ARDOUR::Properties::opaque, true);

	std::shared_ptr<Region> whole = RegionFactory::create (sources, plist);
	/* ... and insert a discrete copy into the playlist*/
	PropertyList plist2;

	samplecnt_t capture_adjust = pre_capture;

	switch (trk->alignment_style()) {
	case CaptureTime:
		break;
	case ExistingMaterial:
		capture_adjust += t->box().capture_offset() + t->box().playback_offset();
		break;
	}

	samplepos_t len = sources.front()->length ().samples() - capture_adjust;
	Temporal::Beats cab (Temporal::TempoMap::use()->scwalk_to_quarters (Temporal::samples_to_superclock (pos.superclocks(), TEMPORAL_SAMPLE_RATE), Temporal::samples_to_superclock (capture_adjust, TEMPORAL_SAMPLE_RATE)));
	Temporal::Beats lb (Temporal::TempoMap::use()->scwalk_to_quarters (Temporal::samples_to_superclock (pos.superclocks(), TEMPORAL_SAMPLE_RATE), Temporal::samples_to_superclock (len, TEMPORAL_SAMPLE_RATE)));

	plist2.add (ARDOUR::Properties::start, cab);
	plist2.add (ARDOUR::Properties::length, lb);
	plist2.add (ARDOUR::Properties::whole_file, false);

	std::shared_ptr<Region> copy (RegionFactory::create (whole, plist2));

	t->set_region_in_worker_thread_from_capture (copy);
}

std::shared_ptr<MidiBuffer>
TriggerBox::get_gui_feed_buffer () const
{
	PBD::Mutex::Lock lm (_gui_feed_reset_mutex);
	std::shared_ptr<MidiBuffer> b (new MidiBuffer (AudioEngine::instance()->raw_buffer_size (DataType::MIDI)));

	std::vector<MIDI::byte> buffer (_gui_feed_fifo.capacity());
	samplepos_t        time;
	Evoral::EventType  type;
	uint32_t           size;

	while (_gui_feed_fifo.read (&time, &type, &size, &buffer[0])) {
		b->push_back (time, type, size, &buffer[0]);
	}

	return b;
}

Temporal::Beats
TriggerBox::start_time (bool& is_set) const
{
	SlotArmInfo* ai = _arm_info.load ();
	if (!ai) {
		is_set = false;
		return Temporal::Beats();
	}

	is_set = true;
	return ai->start_beats;
}
