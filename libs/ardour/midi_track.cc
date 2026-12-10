/*
 * Copyright (C) 2006-2016 David Robillard <d@drobilla.net>
 * Copyright (C) 2007-2012 Carl Hetherington <carl@carlh.net>
 * Copyright (C) 2007-2019 Paul Davis <paul@linuxaudiosystems.com>
 * Copyright (C) 2008-2012 Hans Baier <hansfbaier@googlemail.com>
 * Copyright (C) 2013-2016 Tim Mayberry <mojofunk@gmail.com>
 * Copyright (C) 2013-2019 Robin Gareus <robin@gareus.org>
 * Copyright (C) 2013 John Emmas <john@creativepost.co.uk>
 * Copyright (C) 2015-2018 Ben Loftis <ben@harrisonconsoles.com>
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
#include <cmath>

#ifdef COMPILER_MSVC
#include <float.h>

// 'std::isinf()' and 'std::isnan()' are not available in MSVC.
#define isinf_local(val) !((bool)_finite((double)val))
#define isnan_local(val) (bool)_isnan((double)val)
#else
#define isinf_local std::isinf
#define isnan_local std::isnan
#endif

#include "pbd/enumwriter.h"
#include "pbd/types_convert.h"
#include "evoral/midi_util.h"

#include "ardour/amp.h"
#include "ardour/audio_buffer.h"
#include "ardour/audiofilesource.h"
#include "ardour/audiosource.h"
#ifdef HAVE_BEATBOX
#include "ardour/beatbox.h"
#endif
#include "ardour/buffer_set.h"
#include "ardour/debug.h"
#include "ardour/delivery.h"
#include "ardour/disk_reader.h"
#include "ardour/disk_writer.h"
#include "ardour/event_type_map.h"
#include "ardour/meter.h"
#include "ardour/audioengine.h"
#include "ardour/midi_capture_ring.h"
#include "ardour/midi_playlist.h"
#include "ardour/midi_port.h"
#include "ardour/midi_region.h"
#include "ardour/midi_track.h"
#include "ardour/monitor_control.h"
#include "ardour/parameter_types.h"
#include "ardour/plugin_insert.h"
#include "ardour/port.h"
#include "ardour/processor.h"
#include "ardour/profile.h"
#include "ardour/route_group_specialized.h"
#include "ardour/session.h"
#include "ardour/session_playlists.h"
#include "ardour/session_playlists.h"
#include "ardour/types_convert.h"
#include "ardour/utils.h"
#include "ardour/velocity_control.h"
#include "ardour/plugin_insert.h"
#include "ardour/smf_source.h"
#include "ardour/mpe.h"
#ifdef AUDIOUNIT_SUPPORT
#include "ardour/audio_unit.h"
#endif

#include "pbd/i18n.h"

namespace ARDOUR {
class InterThreadInfo;
class MidiSource;
class Region;
class SMFSource;
}

using namespace std;
using namespace ARDOUR;
using namespace PBD;

MidiTrack::MidiTrack (Session& sess, string name, TrackMode mode)
	: Track (sess, name, PresentationInfo::MidiTrack, mode, DataType::MIDI)
	, _immediate_events(6096) // FIXME: size?
	, _user_immediate_events(2048) // FIXME: size?
	, _immediate_event_buffer(6096)
	, _user_immediate_event_buffer(2048)
	, _step_edit_ring_buffer(64) // FIXME: size?
	, _note_mode (Sustained)
	, _step_editing (false)
	, _input_active (true)
	, _restore_pgm_on_load (true)
	, _last_seen_external_midi_note (-1)
	, _chase_notes (true)
	, _mpe_rt (0)
	, _mpe_pending (0)
	, _mpe_writer (0)
	, _mpe_sent (0)
	, _mpe_was_rolling (false)
{
	_session.SessionLoaded.connect_same_thread (*this, std::bind (&MidiTrack::restore_controls, this));

	_playback_filter.ChannelModeChanged.connect_same_thread (*this, std::bind (&Track::playlist_modified, this));
	_playback_filter.ChannelMaskChanged.connect_same_thread (*this, std::bind (&Track::playlist_modified, this));
}

MidiTrack::~MidiTrack ()
{
	if (std::shared_ptr<MidiPort> prev = _capture_port.lock ()) {
		if (_capture_ring && prev->capture_ring () == _capture_ring.get ()) {
			prev->set_capture_ring (nullptr);
		}
	}
	_capture_ring.reset ();

	if (_freeze_record.playlist && !_session.deletion_in_progress()) {
		_freeze_record.playlist->release();
	}
}

void
MidiTrack::attach_capture_ring ()
{
	if (!_capture_ring || !_input) {
		return;
	}
	std::shared_ptr<MidiPort> mp   = std::dynamic_pointer_cast<MidiPort> (_input->ports ()->port (DataType::MIDI, 0));
	std::shared_ptr<MidiPort> prev = _capture_port.lock ();
	if (prev == mp && (!mp || mp->capture_ring () == _capture_ring.get ())) {
		return;
	}
	/* No process_lock here: attach runs while Session::add_routes holds it. The ring outlives
	 * the port pointer swap (an atomic store), so the audio thread never sees a dead ring. */
	if (prev && prev->capture_ring () == _capture_ring.get ()) {
		prev->set_capture_ring (nullptr);
	}
	if (mp) {
		mp->set_capture_ring (_capture_ring.get ());
	}
	_capture_port = mp;
}

int
MidiTrack::init ()
{
	if (Track::init ()) {
		return -1;
	}

	_velocity_control.reset (new VelocityControl (_session));
	add_control (_velocity_control);

	_input->changed.connect_same_thread (*this, std::bind (&MidiTrack::track_input_active, this, _1));

	_disk_writer->set_note_mode (_note_mode);
	_disk_reader->reset_tracker ();

	_disk_writer->DataRecorded.connect_same_thread (*this, std::bind (&MidiTrack::data_recorded, this, _1));

	/* HypnoMix MPE: a new or replaced instrument gets the setup */
	processors_changed.connect_same_thread (*this, std::bind (&MidiTrack::mpe_processors_changed, this, _1));

	/* HypnoMix: retroactive MIDI capture ring */
	MidiCaptureRing::Hooks hooks;
	hooks.ctx            = this;
	hooks.should_capture = [] (void* c) -> bool {
		MidiTrack* mt = static_cast<MidiTrack*> (c);
		return (mt->rec_enable_control () && mt->rec_enable_control ()->get_value () != 0) || (mt->monitoring_state () & MonitoringInput) != 0;
	};
	hooks.rolling = [] (void* c) -> bool {
		return static_cast<MidiTrack*> (c)->_session.transport_rolling ();
	};
	hooks.transport_sample = [] (void* c) -> int64_t {
		return static_cast<MidiTrack*> (c)->_session.transport_sample ();
	};
	_capture_ring.reset (new MidiCaptureRing (_session.sample_rate (), hooks));
	attach_capture_ring ();
	_input->changed.connect_same_thread (*this, [this] (IOChange) { attach_capture_ring (); });

#ifdef HAVE_BEATBOX
	_beatbox.reset (new BeatBox (_session));
	add_processor (_beatbox, PostFader);
#endif

	return 0;
}

void
MidiTrack::set_chase_notes (bool yn)
{
	if (_chase_notes != yn) {
		_chase_notes = yn;
		if (!yn && _disk_reader) {
			clear_midi_chase ();
		}
		_session.set_dirty();
	}
}

void
MidiTrack::clear_midi_chase ()
{
	_disk_reader->clear_midi_chase ();
}

void
MidiTrack::data_recorded (std::weak_ptr<MidiSource> src)
{
	DataRecorded (src); /* EMIT SIGNAL */
}

bool
MidiTrack::can_be_record_safe ()
{
	if (_step_editing) {
		return false;
	}

	return Track::can_be_record_safe ();
}

bool
MidiTrack::can_be_record_enabled ()
{
	if (_step_editing) {
		return false;
	}

	return Track::can_be_record_enabled ();
}

MonitorState
MidiTrack::get_input_monitoring_state (bool recording, bool talkback) const
{
	RecordMode rmode = _session.config.get_record_mode ();
	if (rmode == RecSoundOnSound && (recording || talkback)) {
		return MonitoringCue;
	} else if (rmode != RecNonLayered || recording || talkback) {
		return MonitoringInput;
	} else {
		return MonitoringSilence;
	}
}

int
MidiTrack::set_state (const XMLNode& node, int version)
{
	/* This must happen before Track::set_state(), as there will be a buffer
	   fill during that call, and we must fill buffers using the correct
	   _note_mode.
	*/
	if (!node.get_property (X_("note-mode"), _note_mode)) {
		_note_mode = Sustained;
	}

	if (Track::set_state (node, version)) {
		return -1;
	}

	// No destructive MIDI tracks (yet?)
	_mode = Normal;

	bool yn;
	if (node.get_property ("input-active", yn)) {
		set_input_active (yn);
	}

	if (node.get_property ("restore-pgm", yn)) {
		set_restore_pgm_on_load (yn);
	}

	ChannelMode playback_channel_mode = AllChannels;
	ChannelMode capture_channel_mode = AllChannels;

	node.get_property ("playback-channel-mode", playback_channel_mode);
	node.get_property ("capture-channel-mode", capture_channel_mode);

	if (node.get_property ("channel-mode", playback_channel_mode)) {
		/* 3.0 behaviour where capture and playback modes were not separated */
		capture_channel_mode = playback_channel_mode;
	}

	if (!node.get_property ("chase-notes", _chase_notes)) {
		/* default is to chase */
		_chase_notes = true;
	}

	XMLProperty const * prop;

	unsigned int playback_channel_mask = 0xffff;
	unsigned int capture_channel_mask = 0xffff;

	if ((prop = node.property ("playback-channel-mask")) != 0) {
		sscanf (prop->value().c_str(), "0x%x", &playback_channel_mask);
	}
	if ((prop = node.property ("capture-channel-mask")) != 0) {
		sscanf (prop->value().c_str(), "0x%x", &capture_channel_mask);
	}
	if ((prop = node.property ("channel-mask")) != 0) {
		sscanf (prop->value().c_str(), "0x%x", &playback_channel_mask);
		capture_channel_mask = playback_channel_mask;
	}

	/* HypnoMix MPE: off unless the session says otherwise; MPE refuses filter and force modes */
	{
		MPEConfig c;
		XMLNode*  mn = 0;
		for (auto const* child : node.children ()) {
			if (child->name () == X_("MPE")) {
				mn = const_cast<XMLNode*> (child);
			}
		}
		if (mn && c.set_state (*mn) != 0) {
			warning << string_compose (_("%1: the MPE setting in the session is not valid; MPE is off"), name ()) << endmsg;
			c = MPEConfig ();
		}
		set_mpe (MPEConfig (), false); /* channel modes are applied with MPE off */
		set_playback_channel_mode (playback_channel_mode, playback_channel_mask);
		set_capture_channel_mode (capture_channel_mode, capture_channel_mask);
		if (c.on ()) {
			if (playback_channel_mode != AllChannels || capture_channel_mode != AllChannels) {
				warning << string_compose (_("%1: MPE is on, so the channel filter or force mode in the session is set back to all channels"), name ()) << endmsg;
			}
			set_mpe (c, true);
		}
	}

	pending_state = const_cast<XMLNode*> (&node);

	if (_session.loading ()) {
		_session.StateReady.connect_same_thread (
			*this, std::bind (&MidiTrack::set_state_part_two, this));
	} else {
		set_state_part_two ();
	}

	return 0;
}

XMLNode&
MidiTrack::state(bool save_template) const
{
	XMLNode& root (Track::state (save_template));
	XMLNode* freeze_node;
	char buf[64];

	if (_freeze_record.playlist) {
		XMLNode* inode;

		freeze_node = new XMLNode (X_("freeze-info"));
		freeze_node->set_property ("playlist", _freeze_record.playlist->name());
		freeze_node->set_property ("playlist-id", _freeze_record.playlist->id().to_s());
		freeze_node->set_property ("state", _freeze_record.state);

		for (vector<FreezeRecordProcessorInfo*>::const_iterator i = _freeze_record.processor_info.begin(); i != _freeze_record.processor_info.end(); ++i) {
			inode = new XMLNode (X_("processor"));
			inode->set_property (X_("id"), (*i)->id.to_s());
			inode->add_child_copy ((*i)->state);

			freeze_node->add_child_nocopy (*inode);
		}

		root.add_child_nocopy (*freeze_node);
	}

	root.set_property("playback-channel-mode", get_playback_channel_mode());
	root.set_property("capture-channel-mode", get_capture_channel_mode());
	snprintf (buf, sizeof(buf), "0x%x", get_playback_channel_mask());
	root.set_property("playback-channel-mask", std::string(buf));
	snprintf (buf, sizeof(buf), "0x%x", get_capture_channel_mask());
	root.set_property("capture-channel-mask", std::string(buf));

	root.set_property ("note-mode", _note_mode);
	root.set_property ("step-editing", _step_editing);
	root.set_property ("input-active", _input_active);
	root.set_property ("restore-pgm", _restore_pgm_on_load);
	root.set_property ("chase-notes", _chase_notes);

	if (_mpe.on ()) {
		root.add_child_nocopy (_mpe.get_state ());
	}

	for (Controls::const_iterator c = _controls.begin(); c != _controls.end(); ++c) {
		if (std::dynamic_pointer_cast<MidiTrack::MidiControl>(c->second)) {
			std::shared_ptr<AutomationControl> ac = std::dynamic_pointer_cast<AutomationControl> (c->second);
			assert (ac);
			root.add_child_nocopy (ac->get_state ());
		}
	}

	return root;
}

void
MidiTrack::set_state_part_two ()
{
	XMLNode* fnode;
	XMLProperty const * prop;

	/* This is called after all session state has been restored but before
	   have been made ports and connections are established.
	*/

	if (pending_state == 0) {
		return;
	}

	if ((fnode = find_named_node (*pending_state, X_("freeze-info"))) != 0) {

		_freeze_record.state = Frozen;

		for (vector<FreezeRecordProcessorInfo*>::iterator i = _freeze_record.processor_info.begin(); i != _freeze_record.processor_info.end(); ++i) {
			delete *i;
		}
		_freeze_record.processor_info.clear ();

		std::shared_ptr<Playlist> freeze_pl;
		if ((prop = fnode->property (X_("playlist-id"))) != 0) {
			freeze_pl = _session.playlists()->by_id (prop->value());
		} else if ((prop = fnode->property (X_("playlist"))) != 0) {
			freeze_pl = _session.playlists()->by_name (prop->value());
		}
		if (freeze_pl) {
			_freeze_record.playlist = std::dynamic_pointer_cast<MidiPlaylist> (freeze_pl);
			_freeze_record.playlist->use();
		} else {
			_freeze_record.playlist.reset ();
			_freeze_record.state = NoFreeze;
			return;
		}


		fnode->get_property (X_("state"), _freeze_record.state);

		XMLNodeConstIterator citer;
		XMLNodeList clist = fnode->children();

		std::string str;
		for (citer = clist.begin(); citer != clist.end(); ++citer) {
			if ((*citer)->name() != X_("processor")) {
				continue;
			}

			if (!(*citer)->get_property (X_("id"), str)) {
				continue;
			}

			FreezeRecordProcessorInfo* frii = new FreezeRecordProcessorInfo (*((*citer)->children().front()),
										   std::shared_ptr<Processor>());
			frii->id = str;
			_freeze_record.processor_info.push_back (frii);
		}
	}

	return;
}

void
MidiTrack::restore_controls ()
{
	/* first CC (bank select) */
	for (Controls::const_iterator c = _controls.begin(); c != _controls.end(); ++c) {
		std::shared_ptr<MidiTrack::MidiControl> mctrl = std::dynamic_pointer_cast<MidiTrack::MidiControl>(c->second);
		if (mctrl && mctrl->parameter().type () != MidiPgmChangeAutomation) {
			if (_mpe.on () && mctrl->parameter ().type () == MidiCCAutomation && MPEConfig::is_setup_cc (mctrl->parameter ().id ())) {
				continue; /* HypnoMix MPE: the engine sends its own setup (below) */
			}
			mctrl->restore_value();
		}
	}

	/* HypnoMix MPE: at session start, after the restored controllers */
	if (_mpe.on ()) {
		mpe_send_setup ();
	}

	if (!_restore_pgm_on_load) {
		return;
	}

	/* then restore PGM */
	for (Controls::const_iterator c = _controls.begin(); c != _controls.end(); ++c) {
		std::shared_ptr<MidiTrack::MidiControl> mctrl = std::dynamic_pointer_cast<MidiTrack::MidiControl>(c->second);
		if (mctrl && mctrl->parameter().type () == MidiPgmChangeAutomation) {
			mctrl->restore_value();
		}
	}
}

void
MidiTrack::update_controls (BufferSet const& bufs)
{
	const MidiBuffer& buf = bufs.get_midi(0);
	for (MidiBuffer::const_iterator e = buf.begin(); e != buf.end(); ++e) {
		const Evoral::Event<samplepos_t>&         ev     = *e;
		const Evoral::Parameter                  param   = midi_parameter(ev.buffer(), ev.size());
		const std::shared_ptr<AutomationControl> control = automation_control (param);
		if (control) {
			double old = control->get_double ();
			control->set_double (ev.value(), timepos_t::zero (false), false);
			if (old != ev.value()) {
				control->Changed (false, Controllable::NoGroup);
			}
		}
	}
}

int
MidiTrack::no_roll_unlocked (pframes_t nframes, samplepos_t start_sample, samplepos_t end_sample, bool state_changing)
{
	int ret = Track::no_roll_unlocked (nframes, start_sample, end_sample, state_changing);

	if (ret == 0 && _step_editing) {
		push_midi_input_to_step_edit_ringbuffer (nframes);
	}

	return ret;
}

void
MidiTrack::realtime_locate (bool for_loop_end)
{
	PBD::RWLock::ReaderLock lm (_processor_lock, PBD::RWLock::TryLock);

	if (!lm.locked ()) {
		return;
	}

	for (ProcessorList::iterator i = _processors.begin(); i != _processors.end(); ++i) {
		(*i)->realtime_locate (for_loop_end);
	}
}

void
MidiTrack::non_realtime_locate (samplepos_t spos)
{
	timepos_t pos (spos);

	Track::non_realtime_locate (spos);

	/* HypnoMix MPE: the controller replay below skips the setup controllers, and the setup goes out after
	 * it, on every path out of here (the burst is queued behind the replay in the same FIFO). The burst
	 * starts with reset all controllers on the global channel, so the replayed values are sent once more
	 * after it. */
	struct MpeAfterReplay {
		MidiTrack* t;
		bool       on;
		bool       have_writer;
		std::vector<std::shared_ptr<MidiTrack::MidiControl>> replayed;
		~MpeAfterReplay () {
			if (!on) {
				return;
			}
			if (have_writer || t->mpe_acquire_writer (true)) {
				const uint32_t p = t->_mpe_pending.exchange (0) | MpeSendSetup; /* anything queued goes in this burst */
				if (!t->mpe_write_burst (p, t->_mpe_rt.load ())) {
					t->_mpe_pending.fetch_or (p); /* no room: the process thread sends it */
				} else {
					for (auto const& c : replayed) {
						c->restore_value ();
					}
				}
				t->_mpe_writer.store (0);
			} else {
				t->mpe_send_setup ();
			}
		}
	} mpe_after { this, _mpe_rt.load () != 0, false, {} };
	if (mpe_after.on) {
		/* hold the burst writer for the replay too, so a process-thread burst cannot land inside it */
		mpe_after.have_writer = mpe_acquire_writer (true);
	}

	/* always clear this state on every locate */
	clear_midi_chase ();

	std::shared_ptr<MidiPlaylist> playlist = _disk_writer->midi_playlist();

	if (!playlist) {
		return;
	}

	/* Get the top unmuted region at this position. */
	std::shared_ptr<MidiRegion> region = std::dynamic_pointer_cast<MidiRegion> (playlist->top_unmuted_region_at (pos));

	if (!region) {
		return;
	}

	/* the source may be missing, but the control still referenced in the GUI */
	if (!region->midi_source() || !region->model()) {
		return;
	}

	if (_chase_notes && Config->get_midi_chase()) {
		/* Get the locate tracker up to date for this position */
		_disk_reader->midi_chase (spos);
	}

	PBD::Mutex::Lock lm (_control_lock, PBD::Mutex::TryLock);
	if (!lm.locked()) {
		return;
	}

	/* Update track controllers based on its "automation". */
	const timepos_t pos_beats = timepos_t (region->source_position().distance (pos).beats ()); /* relative to source start */

	for (auto const & [parameter,control] : _controls) {

		std::shared_ptr<MidiTrack::MidiControl> midi_control (std::dynamic_pointer_cast<MidiTrack::MidiControl>(control));
		std::shared_ptr<AutomationControl> ac = std::dynamic_pointer_cast<AutomationControl> (control);

		/* MidiTrack::MidiControl has no automation list, which will
		 * make AutomationControl::automation_playback() always return
		 * false. In fact, this sort of AutomationControl is always
		 * active because it represented MIDI data present in the
		 * track/regions/sources.
		 *
		 * So, if this a MidiTrack::MidiControl or it isn't and it
		 * isn't set for automation playback, we can ignore
		 * it. Otherwise, proceed.
		 */

		if (!midi_control && !ac->automation_playback()) {
			continue;
		}

		std::shared_ptr<Evoral::Control> rcontrol;

		if (midi_control && mpe_after.on && midi_control->parameter ().type () == MidiCCAutomation && MPEConfig::is_setup_cc (midi_control->parameter ().id ())) {
			continue; /* HypnoMix MPE: never replay recorded setup controllers */
		}

		if (midi_control && (rcontrol = region->control (midi_control->parameter()))) {
			if (rcontrol->list()->size() > 0) {
				/* this both sets the AutomationControl value
				 * and* sends a MIDI message.
				 */
				midi_control->set_value (rcontrol->list()->eval (pos_beats), Controllable::NoGroup);
				if (mpe_after.on && midi_control->parameter ().type () != MidiPgmChangeAutomation) {
					mpe_after.replayed.push_back (midi_control);
				}
			}
		}
	}
}

void
MidiTrack::push_midi_input_to_step_edit_ringbuffer (samplecnt_t nframes)
{
	std::shared_ptr<PortSet> ports (_input->ports());
	for (PortSet::iterator p = ports->begin (DataType::MIDI); p != ports->end (DataType::MIDI); ++p) {

		Buffer& b (p->get_buffer (nframes));
		const MidiBuffer* const mb = dynamic_cast<MidiBuffer*>(&b);
		assert (mb);

		for (MidiBuffer::const_iterator e = mb->begin(); e != mb->end(); ++e) {

			const Evoral::Event<samplepos_t> ev(*e, false);

			/* note on, since for step edit, note length is determined
			   elsewhere
			*/

			if (ev.is_note ()) {
				/* we don't care about the time for this purpose */
				_step_edit_ring_buffer.write (0, ev.event_type(), ev.size(), ev.buffer());
			}
		}
	}
}

void
MidiTrack::snapshot_out_of_band_data (samplecnt_t nframes)
{
	/* HypnoMix MPE (process thread): the setup on transport start, and whatever another thread queued */
	{
		const uint32_t packed  = _mpe_rt.load ();
		const bool     rolling = _session.transport_rolling ();
		if (packed && rolling && !_mpe_was_rolling) {
			_mpe_pending.fetch_or (MpeSendSetup);
		}
		_mpe_was_rolling = rolling;
		if (_mpe_pending.load ()) {
			if (mpe_acquire_writer (false)) {
				const uint32_t p = _mpe_pending.exchange (0);
				if (p && !mpe_write_burst (p, packed)) {
					_mpe_pending.fetch_or (p); /* no room this cycle */
				}
				_mpe_writer.store (0);
			}
		}
	}

	_immediate_event_buffer.clear ();
	if (0 == _immediate_events.read_space()) {
		goto user;
	}

	assert (nframes > 0);

	DEBUG_TRACE (DEBUG::MidiIO, string_compose ("%1 has %2 of immediate events to deliver\n", name(), _immediate_events.read_space()));

	/* write as many of the immediate events as we can, but give "true" as
	 * the last argument ("stop on overflow in destination") so that we'll
	 * ship the rest out next time.
	 *
	 * the (nframes-1) argument puts all these events at the last
	 * possible position of the output buffer, so that we do not
	 * violate monotonicity when writing.
	 */

	_immediate_events.read (_immediate_event_buffer, 0, 1, nframes - 1, true);

  user:
	_user_immediate_event_buffer.clear ();
	if (0 == _user_immediate_events.read_space()) {
		return;
	}

	assert (nframes > 0);

	DEBUG_TRACE (DEBUG::MidiIO, string_compose ("%1 has %2 of user immediate events to deliver\n", name(), _user_immediate_events.read_space()));

	/* write as many of the user immediate events as we can, but give "true" as
	 * the last argument ("stop on overflow in destination") so that we'll
	 * ship the rest out next time.
	 *
	 * the (nframes-1) argument puts all these events at the last
	 * possible position of the output buffer, so that we do not
	 * violate monotonicity when writing.
	 */

	_user_immediate_events.read (_user_immediate_event_buffer, 0, 1, nframes - 1, true);

}

void
MidiTrack::write_out_of_band_data (BufferSet& bufs, samplecnt_t nframes) const
{
	MidiBuffer& buf (bufs.get_midi (0));
	buf.merge_from (_immediate_event_buffer, nframes);
	buf.merge_from (_user_immediate_event_buffer, nframes);
}

int
MidiTrack::export_stuff (BufferSet&                   buffers,
                         samplepos_t                  start,
                         samplecnt_t                  nframes,
                         std::shared_ptr<Processor> endpoint,
                         bool                         include_endpoint,
                         bool                         for_export,
                         bool                         for_freeze,
                         MidiNoteTracker&            tracker)
{
	if (buffers.count().n_midi() == 0) {
		return -1;
	}

	PBD::RWLock::ReaderLock rlock (_processor_lock);

	std::shared_ptr<MidiPlaylist> mpl = _disk_writer->midi_playlist();
	if (!mpl) {
		return -2;
	}

	buffers.get_midi(0).clear();

	/* Can't use a note tracker here, because the note off's might be in a
	 * subsequent call
	 */

	MidiNoteTracker ignored;

	/* XXX this doesn't fail, other than if the lock cannot be obtained */
	mpl->rendered()->read (buffers.get_midi(0), start, start+nframes, ignored, start);

	MidiBuffer& buf = buffers.get_midi(0);

	if (endpoint && !for_export) {
		for (MidiBuffer::iterator i = buf.begin(); i != buf.end(); ++i) {
			MidiBuffer::TimeType *t = i.timeptr ();
			*t -= start;
		}
		bounce_process (buffers, start, nframes, endpoint, include_endpoint, for_export, for_freeze);
	}

	/* Add to tracker so that we can resolve at the end of the export (in Session::write_one_track()) */

	for (MidiBuffer::iterator i = buf.begin(); i != buf.end(); ++i) {
		tracker.track (*i);
	}

	return 0;
}

FrozenAudioProcessor::FrozenAudioProcessor (Session& s)
	: Processor (s, X_("FrozenAudio"), Temporal::TimeDomainProvider (Temporal::AudioTime))
	, _start_sample (0)
	, _n_channels (2)
	, _pcm_len (0)
{
	activate ();
}

FrozenAudioProcessor::FrozenAudioProcessor (Session& s, std::vector<std::shared_ptr<Source>> const& srcs, samplepos_t start_sample)
	: Processor (s, X_("FrozenAudio"), Temporal::TimeDomainProvider (Temporal::AudioTime))
	, _start_sample (start_sample)
	, _n_channels (std::max<uint32_t> (1, static_cast<uint32_t> (srcs.size ())))
	, _pcm_len (0)
{
	for (auto const& src : srcs) {
		if (src) {
			_source_ids.push_back (src->id ());
		}
	}
	load_sources ();
	activate ();
}

void
FrozenAudioProcessor::load_sources ()
{
	_pcm.clear ();
	_pcm_len = 0;
	if (_source_ids.empty ()) {
		return;
	}
	const samplecnt_t max_frames = 20000000; /* ~6.9 min @ 48kHz safety cap */
	samplecnt_t min_len = std::numeric_limits<samplecnt_t>::max ();
	std::vector<std::shared_ptr<AudioSource>> asrcs;
	for (auto const& sid : _source_ids) {
		std::shared_ptr<Source> s = _session.source_by_id (sid);
		std::shared_ptr<AudioSource> as = std::dynamic_pointer_cast<AudioSource> (s);
		if (as) {
			asrcs.push_back (as);
			samplecnt_t len = std::min<samplecnt_t> (max_frames, as->length ().samples ());
			if (len < min_len) {
				min_len = len;
			}
		}
	}
	if (asrcs.empty () || min_len <= 0 || min_len == std::numeric_limits<samplecnt_t>::max ()) {
		return;
	}
	_n_channels = static_cast<uint32_t> (asrcs.size ());
	_pcm.resize (_n_channels);
	for (uint32_t c = 0; c < _n_channels; ++c) {
		_pcm[c].assign (static_cast<size_t> (min_len), 0.0f);
		asrcs[c]->read (_pcm[c].data (), 0, min_len);
	}
	_pcm_len = min_len;
}

bool
FrozenAudioProcessor::can_support_io_configuration (const ChanCount& /*in*/, ChanCount& out)
{
	out = ChanCount (DataType::AUDIO, std::max<uint32_t> (1, _n_channels));
	return true;
}

bool
FrozenAudioProcessor::configure_io (ChanCount in, ChanCount out)
{
	return Processor::configure_io (in, out);
}

void
FrozenAudioProcessor::run (BufferSet& bufs, samplepos_t start_sample, samplepos_t /*end_sample*/, double speed, pframes_t nframes, bool /*result_required*/)
{
	if (!check_active ()) {
		return;
	}
	const uint32_t out_ch = bufs.count ().n_audio ();
	if (out_ch == 0 || nframes == 0) {
		return;
	}
	for (uint32_t c = 0; c < out_ch; ++c) {
		std::memset (bufs.get_audio (c).data (), 0, sizeof (Sample) * nframes);
	}
	if (speed == 0.0 || _pcm.empty () || _pcm_len <= 0) {
		return;
	}
	const samplepos_t rel = start_sample - _start_sample;
	if (rel >= _pcm_len || rel + static_cast<samplepos_t> (nframes) <= 0) {
		return;
	}
	const samplepos_t dst_off = (rel < 0) ? -rel : 0;
	const samplepos_t src_off = (rel < 0) ? 0 : rel;
	const samplecnt_t avail   = _pcm_len - src_off;
	const samplecnt_t to_copy = std::min<samplecnt_t> (static_cast<samplecnt_t> (nframes) - dst_off, avail);
	if (to_copy <= 0) {
		return;
	}
	for (uint32_t c = 0; c < out_ch; ++c) {
		const uint32_t sc = (c < _pcm.size ()) ? c : static_cast<uint32_t> (_pcm.size () - 1);
		std::memcpy (bufs.get_audio (c).data () + dst_off, _pcm[sc].data () + src_off, sizeof (Sample) * static_cast<size_t> (to_copy));
	}
}

XMLNode&
FrozenAudioProcessor::state () const
{
	XMLNode& node (Processor::state ());
	node.set_property (X_("type"), X_("frozenaudio"));
	node.set_property (X_("start-sample"), _start_sample);
	node.set_property (X_("channels"), _n_channels);
	for (auto const& sid : _source_ids) {
		XMLNode* sn = node.add_child (X_("Source"));
		sn->set_property (X_("id"), sid.to_s ());
	}
	return node;
}

int
FrozenAudioProcessor::set_state (const XMLNode& node, int version)
{
	Processor::set_state (node, version);
	node.get_property (X_("start-sample"), _start_sample);
	node.get_property (X_("channels"), _n_channels);
	if (_n_channels < 1) {
		_n_channels = 2;
	}
	_source_ids.clear ();
	for (auto const* child : node.children ()) {
		if (child->name () == X_("Source")) {
			std::string sid;
			if (child->get_property (X_("id"), sid) && !sid.empty ()) {
				_source_ids.push_back (PBD::ID (sid));
			}
		}
	}
	load_sources ();
	return 0;
}

bool
MidiTrack::bounceable (std::shared_ptr<Processor> endpoint, bool include_endpoint) const
{
	if (!endpoint && !include_endpoint) {
		return true;
	}
	/* HypnoMix 0.6.0: MidiTrack can be bounced/frozen whenever it has a playlist */
	return true;
}

void
MidiTrack::freeze_me (InterThreadInfo& itt)
{
	std::shared_ptr<MidiPlaylist> mpl = std::dynamic_pointer_cast<MidiPlaylist> (playlist ());
	if (!mpl || mpl->empty ()) {
		return;
	}

	std::pair<timepos_t, timepos_t> ext = mpl->get_extent ();
	samplepos_t bstart = ext.first.samples ();
	samplepos_t bend   = ext.second.samples ();
	if (_session.current_end_sample () > _session.current_start_sample ()) {
		bstart = std::min (bstart, _session.current_start_sample ());
		bend   = std::max (bend, _session.current_end_sample ());
	}
	if (bend <= bstart) {
		return;
	}

	std::vector<std::shared_ptr<Source>> srcs;
	ChanCount out_cc (n_channels ());
	out_cc = bounce_get_output_streams (out_cc, _amp, false, false, false);
	if (out_cc.n_audio () > 0) {
		_session.write_one_track (*this, bstart, bend, true, srcs, itt, _amp, false, false, false, "");
	}

	for (auto* old_i : _freeze_record.processor_info) {
		delete old_i;
	}
	_freeze_record.processor_info.clear ();

	{
		PBD::RWLock::ReaderLock lm (_processor_lock);
		for (ProcessorList::iterator r = _processors.begin (); r != _processors.end (); ++r) {
			if (*r == _amp || *r == _main_outs) {
				break;
			}
			if (std::dynamic_pointer_cast<PeakMeter> (*r) || std::dynamic_pointer_cast<FrozenAudioProcessor> (*r)) {
				continue;
			}
			if (!can_freeze_processor (*r)) {
				break;
			}
			if (std::dynamic_pointer_cast<PluginInsert> (*r)) {
				FreezeRecordProcessorInfo* frii = new FreezeRecordProcessorInfo ((*r)->get_state (), (*r));
				frii->id = (*r)->id ();
				_freeze_record.processor_info.push_back (frii);
				(*r)->deactivate ();
			}
		}
	}

	if (!srcs.empty ()) {
		std::shared_ptr<FrozenAudioProcessor> fap (new FrozenAudioProcessor (_session, srcs, bstart));
		ProcessorStreams err;
		if (add_processor (fap, _amp, &err, true) != 0) {
			warning << string_compose (_("%1: could not insert frozen audio player"), name ()) << endmsg;
		}
	}

	_disk_writer->set_record_enabled (false);
	_freeze_record.playlist = mpl;
	_freeze_record.playlist->use ();
	_freeze_record.state = Frozen;
	_session.set_dirty ();
	FreezeChange (); /* EMIT SIGNAL */
}

void
MidiTrack::unfreeze ()
{
	/* Remove any FrozenAudioProcessor inserted during freeze */
	std::shared_ptr<Processor> fap;
	{
		PBD::RWLock::ReaderLock lm (_processor_lock);
		for (auto const& p : _processors) {
			if (std::dynamic_pointer_cast<FrozenAudioProcessor> (p)) {
				fap = p;
				break;
			}
		}
	}
	if (fap) {
		remove_processor (fap, nullptr, false);
	}

	{
		PBD::RWLock::ReaderLock lm (_processor_lock);
		for (ProcessorList::iterator i = _processors.begin (); i != _processors.end (); ++i) {
			for (auto* frii : _freeze_record.processor_info) {
				if (frii && frii->id == (*i)->id ()) {
					(*i)->set_state (frii->state, Stateful::current_state_version);
					break;
				}
			}
		}
	}

	if (_freeze_record.playlist) {
		_freeze_record.playlist->release ();
		_freeze_record.playlist.reset ();
	}
	for (auto* frii : _freeze_record.processor_info) {
		delete frii;
	}
	_freeze_record.processor_info.clear ();

	_freeze_record.state = UnFrozen;
	_session.set_dirty ();
	FreezeChange (); /* EMIT SIGNAL */
}

void
MidiTrack::set_note_mode (NoteMode m)
{
	_note_mode = m;
	_disk_writer->set_note_mode(m);
}

std::string
MidiTrack::describe_parameter (Evoral::Parameter param)
{
	const std::string str(instrument_info().get_controller_name (param, false));
	return str.empty() ? Automatable::describe_parameter (param) : str;
}

std::string
MidiTrack::get_parameter_name (Evoral::Parameter param)
{
	const std::string str(instrument_info().get_controller_name (param, true));
	return str.empty() ? Automatable::get_parameter_name (param) : str;
}

void
MidiTrack::midi_panic()
{
	DEBUG_TRACE (DEBUG::MidiIO, string_compose ("%1 delivers panic data\n", name()));
	for (uint8_t channel = 0; channel <= 0xF; channel++) {
		uint8_t ev[3] = { ((uint8_t) (MIDI_CMD_CONTROL | channel)), ((uint8_t) MIDI_CTL_SUSTAIN), 0 };
		write_immediate_event (Evoral::MIDI_EVENT, 3, ev);
		ev[1] = MIDI_CTL_ALL_NOTES_OFF;
		write_immediate_event (Evoral::MIDI_EVENT, 3, ev);
		ev[1] = MIDI_CTL_RESET_CONTROLLERS;
		write_immediate_event (Evoral::MIDI_EVENT, 3, ev);
	}
}

/** \return true on success, false on failure (no buffer space left)
 */
bool
MidiTrack::write_immediate_event(Evoral::EventType event_type, size_t size, const uint8_t* buf)
{
	if (!Evoral::midi_event_is_valid(buf, size)) {
		cerr << "WARNING: Ignoring illegal immediate MIDI event" << endl;
		return false;
	}
	return (_immediate_events.write (0, event_type, size, buf) == size);
}

bool
MidiTrack::write_user_immediate_event(Evoral::EventType event_type, size_t size, const uint8_t* buf)
{
	if (!Evoral::midi_event_is_valid(buf, size)) {
		cerr << "WARNING: Ignoring illegal immediate MIDI event" << endl;
		return false;
	}
	return (_user_immediate_events.write (0, event_type, size, buf) == size);
}

void
MidiTrack::set_parameter_automation_state (Evoral::Parameter param, AutoState state)
{
	switch (param.type()) {
	case MidiCCAutomation:
	case MidiPgmChangeAutomation:
	case MidiPitchBenderAutomation:
	case MidiChannelPressureAutomation:
	case MidiNotePressureAutomation:
	case MidiSystemExclusiveAutomation:
		/* The track control for MIDI parameters is for immediate events to act
		   as a control surface, write/touch for them is not currently
		   supported. */
		return;
	default:
		Automatable::set_parameter_automation_state(param, state);
	}
}

void
MidiTrack::MidiControl::restore_value ()
{
	actually_set_value (get_value(), Controllable::NoGroup);
}

void
MidiTrack::MidiControl::actually_set_value (double val, PBD::Controllable::GroupControlDisposition group_override)
{
	const Evoral::Parameter &parameter = _list ? _list->parameter() : Control::parameter();
	const Evoral::ParameterDescriptor &desc = EventTypeMap::instance().descriptor(parameter);

	bool valid = false;
	if (isinf_local(val)) {
		cerr << "MIDIControl value is infinity" << endl;
	} else if (isnan_local(val)) {
		cerr << "MIDIControl value is NaN" << endl;
	} else if (val < desc.lower) {
		cerr << "MIDIControl value is < " << desc.lower << endl;
	} else if (val > desc.upper) {
		cerr << "MIDIControl value is > " << desc.upper << endl;
	} else {
		valid = true;
	}

	if (!valid) {
		return;
	}

	if (_session.loading ()) {
		/* send events later in MidiTrack::restore_controls */
		AutomationControl::actually_set_value (val, group_override);
		return;
	}

	assert(val <= desc.upper);
	if (!_list || !automation_playback ()) {
		size_t size = 3;
		uint8_t ev[3] = { parameter.channel(), uint8_t (val), 0 };
		switch(parameter.type()) {
		case MidiCCAutomation:
			ev[0] |= MIDI_CMD_CONTROL;
			ev[1] = parameter.id();
			ev[2] = int(val);
			break;

		case MidiPgmChangeAutomation:
			size = 2;
			ev[0] |= MIDI_CMD_PGM_CHANGE;
			ev[1] = int(val);
			break;

		case MidiChannelPressureAutomation:
			size = 2;
			ev[0] |= MIDI_CMD_CHANNEL_PRESSURE;
			ev[1] = int(val);
			break;

		case MidiNotePressureAutomation:
			ev[0] |= MIDI_CMD_NOTE_PRESSURE;
			ev[1] = parameter.id();
			ev[2] = int(val);
			break;

		case MidiPitchBenderAutomation:
			ev[0] |= MIDI_CMD_BENDER;
			ev[1] = 0x7F & int(val);
			ev[2] = 0x7F & (int(val) >> 7);
			break;

		default:
			size = 0;
			assert(false);
		}
		_route->write_immediate_event(Evoral::LIVE_MIDI_EVENT, size, ev);
	}

	AutomationControl::actually_set_value(val, group_override);
}

void
MidiTrack::set_step_editing (bool yn)
{
	if (_session.record_status() != Disabled) {
		return;
	}

	if (yn != _step_editing) {
		_step_editing = yn;
		StepEditStatusChange (yn);
	}
}

std::shared_ptr<SMFSource>
MidiTrack::write_source (uint32_t)
{
	return _disk_writer->midi_write_source ();
}

void
MidiTrack::set_playback_channel_mode(ChannelMode mode, uint16_t mask)
{
	if (_mpe.on () && mode != AllChannels) {
		warning << string_compose (_("%1: MPE is on: the playback channel filter and force modes are not available (turn MPE off first)"), name ()) << endmsg;
		return;
	}
	if (_playback_filter.set_channel_mode(mode, mask)) {
		_session.set_dirty();
	}
}

void
MidiTrack::set_capture_channel_mode(ChannelMode mode, uint16_t mask)
{
	if (_mpe.on () && mode != AllChannels) {
		warning << string_compose (_("%1: MPE is on: the capture channel filter and force modes are not available (turn MPE off first)"), name ()) << endmsg;
		return;
	}
	if (_capture_filter.set_channel_mode(mode, mask)) {
		_session.set_dirty();
	}
}

void
MidiTrack::set_playback_channel_mask (uint16_t mask)
{
	if (_playback_filter.set_channel_mask(mask)) {
		_session.set_dirty();
	}
}

void
MidiTrack::set_capture_channel_mask (uint16_t mask)
{
	if (_capture_filter.set_channel_mask(mask)) {
		_session.set_dirty();
	}
}

std::shared_ptr<MidiPlaylist>
MidiTrack::midi_playlist ()
{
	return std::dynamic_pointer_cast<MidiPlaylist> (_playlists[DataType::MIDI]);
}

void
MidiTrack::set_restore_pgm_on_load (bool yn)
{
	if (_restore_pgm_on_load == yn) {
		return;
	}
	_restore_pgm_on_load = yn;
	_session.set_dirty();
}

bool
MidiTrack::restore_pgm_on_load () const
{
	return _restore_pgm_on_load;
}

bool
MidiTrack::input_active () const
{
	return _input_active;
}

void
MidiTrack::set_input_active (bool yn)
{
	if (yn != _input_active) {
		_input_active = yn;
		map_input_active (yn);
		InputActiveChanged (); /* EMIT SIGNAL */
	}
}

void
MidiTrack::map_input_active (bool yn)
{
	if (!_input) {
		return;
	}

	std::shared_ptr<PortSet> ports (_input->ports());
	for (PortSet::iterator p = ports->begin (DataType::MIDI); p != ports->end (DataType::MIDI); ++p) {
		std::shared_ptr<MidiPort> mp = std::dynamic_pointer_cast<MidiPort> (*p);
		if (yn != mp->input_active()) {
			mp->set_input_active (yn);
		}
		mp->set_scale_provider (this);
	}
}

void
MidiTrack::track_input_active (IOChange change)
{
	if (change.type & IOChange::ConfigurationChanged) {
		map_input_active (_input_active);
	}
}

std::shared_ptr<MidiBuffer>
MidiTrack::get_gui_feed_buffer () const
{
	return _disk_writer->get_gui_feed_buffer ();
}

void
MidiTrack::act_on_mute ()
{
	/* this is called right after our mute status has changed.
	   if we are now muted, send suitable output to shutdown
	   all our notes.

	   XXX we should should also stop all relevant note trackers.
	*/

	/* If we haven't got a diskstream yet, there's nothing to worry about,
	   and we can't call get_channel_mask() anyway.
	*/
	if (!_disk_writer) {
		return;
	}

	if (muted() || _mute_master->muted_by_others_soloing_at (MuteMaster::AllPoints)) {
		/* only send messages for channels we are using */
		foreach_processor ([this](std::weak_ptr<Processor> p) {
			std::shared_ptr<Delivery> delivery = std::dynamic_pointer_cast<Delivery> (p.lock());
			if (delivery) {
				delivery->set_midi_mute_mask (_playback_filter.get_channel_mask());
			}
		});

		/* Resolve active notes. */

		if (!the_instrument()) {
			_disk_reader->resolve_tracker (_immediate_events, 0);
		}
	}
}

void
MidiTrack::monitoring_changed (bool self, Controllable::GroupControlDisposition gcd)
{
	Track::monitoring_changed (self, gcd);

	/* monitoring state changed, so flush out any on notes at the
	 * port level.
	 */

	for (auto const& p : *_output->ports()) {
		std::shared_ptr<MidiPort> mp = std::dynamic_pointer_cast<MidiPort> (p);
		if (mp) {
			mp->require_resolve ();
		}
	}

	_disk_reader->reset_tracker ();
}

MonitorState
MidiTrack::monitoring_state () const
{
	MonitorState ms = Track::monitoring_state();
	if (ms == MonitoringSilence) {
		/* MIDI always monitor input as fallback */
		return MonitoringInput;
	}
	return ms;
}

void
MidiTrack::filter_input (BufferSet& bufs)
{
	_capture_filter.filter (bufs);
}

void
MidiTrack::realtime_handle_transport_stopped ()
{
	Route::realtime_handle_transport_stopped ();
	_disk_reader->resolve_tracker (_immediate_events, 0);

	for (uint8_t channel = 0; channel <= 0xF; channel++) {

		uint8_t ev[3] = { ((uint8_t) (MIDI_CMD_CONTROL | channel)), MIDI_CTL_SUSTAIN, 0 };

		/* we need to send all notes off AND turn the
		 * sustain/damper pedal off to handle synths
		 * that prioritize sustain over AllNotesOff
		 */

		_immediate_events.write (0, Evoral::MIDI_EVENT, 3, ev);

		ev[1] = MIDI_CTL_ALL_NOTES_OFF;

		_immediate_events.write (0, Evoral::MIDI_EVENT, 3, ev);
	}

	/* HypnoMix MPE: re-centre pitch bend, reset channel pressure to 0 and CC 74 to 64
	 * on the zone's global and member channels so the next note starts clean. */
	if (const uint32_t packed = _mpe_rt.load ()) {
		const MPEConfig mpe = MPEConfig::unpack (packed);
		if (mpe.on () && mpe_acquire_writer (false)) {
			const size_t nch = 1 + (size_t) mpe.members;
			const size_t per = sizeof (samplepos_t) + sizeof (Evoral::EventType) + sizeof (uint32_t) + 3;
			if (_immediate_events.write_space () >= 3 * nch * per + 16) {
				for (size_t i = 0; i < nch; ++i) {
					const uint8_t ch     = (i == 0) ? mpe.global_channel () : mpe.member_channel ((int)(i - 1));
					const uint8_t bend[] = { (uint8_t)(MIDI_CMD_BENDER | ch), 0x00, 0x40 };
					const uint8_t pres[] = { (uint8_t)(MIDI_CMD_CHANNEL_PRESSURE | ch), 0x00 };
					const uint8_t cc74[] = { (uint8_t)(MIDI_CMD_CONTROL | ch), 74, 64 };
					_immediate_events.write (0, Evoral::MIDI_EVENT, 3, bend);
					_immediate_events.write (0, Evoral::MIDI_EVENT, 2, pres);
					_immediate_events.write (0, Evoral::MIDI_EVENT, 3, cc74);
				}
			}
			_mpe_writer.store (0);
		}
	}
}

void
MidiTrack::playlist_contents_changed ()

{
}

void
MidiTrack::input_change_handler (IOChange change)
{
	note_connections.drop_connections ();
	_last_seen_external_midi_note = -1;

	for (auto const & p : *_input->ports()) {
		std::shared_ptr<MidiPort> mp = std::dynamic_pointer_cast<MidiPort> (p);
		if (mp) {
			mp->NoteOn.connect_same_thread (note_connections, std::bind (&MidiTrack::note_on_handler, this, _1));
		}
	}

	Track::input_change_handler (change);
}

void
MidiTrack::note_on_handler (int notenum)
{
	_last_seen_external_midi_note = notenum;
}

/* ---- HypnoMix: MPE mode ---- */

std::string
MidiTrack::set_mpe (MPEConfig const& c_in, bool clear_channel_modes)
{
	MPEConfig   c = c_in;
	std::string why;
	if (!c.on ()) {
		c = MPEConfig (); /* off has no other fields */
	} else if (!c.valid (&why)) {
		return why;
	}

	if (c.on () && (get_playback_channel_mode () != AllChannels || get_capture_channel_mode () != AllChannels)) {
		if (!clear_channel_modes) {
			return "the track uses a channel filter or force mode, which MPE cannot work with: set clear_channel_filter to put both back to all channels";
		}
		_mpe = MPEConfig (); /* so that the modes can change */
		/* all channels, masks included: the playback mask is also the mute mask (all-notes-off and sustain
		 * off go only to the channels in it), and an MPE track uses every channel. Undo puts both back. */
		set_playback_channel_mode (AllChannels, 0xffff);
		set_capture_channel_mode (AllChannels, 0xffff);
	}

	const MPEConfig old = _mpe;
	if (old == c) {
		return std::string ();
	}

	_mpe = c;
	_mpe_rt.store (c.pack ());

	uint32_t pending = 0;
	if (old.on () && (!c.on () || old.zone != c.zone)) {
		pending |= old.zone == MPEConfig::Upper ? MpeCloseUpper : MpeCloseLower;
	}
	if (c.on ()) {
		pending |= MpeSendSetup;
	}
	if (pending && !_session.loading ()) {
		_mpe_pending.fetch_or (pending);
	}

	if (_playback_filter.set_drop_mpe_setup (c.on ())) {
		playlist_modified (); /* render the playlist again, with or without the recorded setup */
	}

	if (c.on () && _disk_writer) {
		mpe_prepare_source (_disk_writer->midi_write_source ());
	}

	if (!_session.loading ()) {
		_session.set_dirty ();
	}
	MpeChanged (); /* EMIT SIGNAL */
	return std::string ();
}

void
MidiTrack::mpe_send_setup ()
{
	if (_mpe_rt.load ()) {
		_mpe_pending.fetch_or (MpeSendSetup);
	}
}

void
MidiTrack::mpe_prepare_source (std::shared_ptr<MidiSource> src) const
{
	if (src && _mpe.on ()) {
		mpe_make_source_discrete (src);
	}
}

void
MidiTrack::mpe_processors_changed (RouteProcessorChange c)
{
	/* any change of the chain: an instrument may have been added, replaced or re-configured */
	(void)c;
	if (_mpe.on () && !_session.loading ()) { /* while loading, restore_controls sends it at the end */
		mpe_send_setup ();
	}
}

bool
MidiTrack::mpe_acquire_writer (bool wait)
{
	for (int i = 0; i < (wait ? 200 : 1); ++i) {
		int expected = 0;
		if (_mpe_writer.compare_exchange_strong (expected, 1)) {
			return true;
		}
		if (wait) {
			g_usleep (250);
		}
	}
	return false;
}

bool
MidiTrack::mpe_write_burst (uint32_t pending, uint32_t packed)
{
	/* realtime-safe: no allocation, no lock. The burst goes in whole or not at all. */
	uint8_t msgs[MPEConfig::max_setup_messages + 6][3];
	size_t  n = 0;
	if (pending & MpeCloseLower) {
		n += MPEConfig::off_messages (MPEConfig::Lower, msgs + n);
	}
	if (pending & MpeCloseUpper) {
		n += MPEConfig::off_messages (MPEConfig::Upper, msgs + n);
	}
	if ((pending & MpeSendSetup) && packed) {
		n += MPEConfig::unpack (packed).setup_messages (msgs + n);
	}
	if (n == 0) {
		return true;
	}
	const size_t per = sizeof (samplepos_t) + sizeof (Evoral::EventType) + sizeof (uint32_t) + 3;
	if (_immediate_events.write_space () < n * per + 16) {
		return false;
	}
	for (size_t i = 0; i < n; ++i) {
		_immediate_events.write (0, Evoral::MIDI_EVENT, 3, msgs[i]);
	}
	if (pending & MpeSendSetup) {
		_mpe_sent.fetch_add (1);
	}
	return true;
}

int
MidiTrack::mpe_instrument_support (std::string& name, std::string& type) const
{
	name.clear ();
	type.clear ();
	std::shared_ptr<PluginInsert> pi = std::dynamic_pointer_cast<PluginInsert> (the_instrument ());
	if (!pi || !pi->plugin ()) {
		return -1;
	}
	std::shared_ptr<Plugin> p = pi->plugin ();
	name                      = p->name ();
	type                      = "other";
	if (p->get_info ()) switch (p->get_info ()->type) {
	case ARDOUR::AudioUnit:
		type = "AU";
		break;
	case ARDOUR::LV2:
		type = "LV2";
		break;
	case ARDOUR::VST3:
		type = "VST3";
		break;
	case ARDOUR::LXVST:
	case ARDOUR::MacVST:
	case ARDOUR::Windows_VST:
		type = "VST";
		break;
	case ARDOUR::LADSPA:
		type = "LADSPA";
		break;
	case ARDOUR::Lua:
		type = "Lua";
		break;
	default:
		type = "other";
		break;
	}
#ifdef AUDIOUNIT_SUPPORT
	std::shared_ptr<AUPlugin> au = std::dynamic_pointer_cast<AUPlugin> (p);
	if (au) {
		return au->supports_mpe ();
	}
#endif
	return -1;
}
