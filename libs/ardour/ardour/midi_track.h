/*
 * Copyright (C) 2006-2015 David Robillard <d@drobilla.net>
 * Copyright (C) 2007-2017 Paul Davis <paul@linuxaudiosystems.com>
 * Copyright (C) 2009-2012 Carl Hetherington <carl@carlh.net>
 * Copyright (C) 2014-2019 Robin Gareus <robin@gareus.org>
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

#pragma once

#include <atomic>
#include <vector>

#include "ardour/midi_channel_filter.h"
#include "ardour/midi_ring_buffer.h"
#include "ardour/mpe.h"
#include "ardour/track.h"

namespace ARDOUR
{

class InterThreadInfo;
class MidiCaptureRing;
class MidiPlaylist;
class MidiPort;
class RouteGroup;
class SMFSource;
class Session;
class VelocityControl;

class LIBARDOUR_API FrozenAudioProcessor : public Processor
{
public:
	FrozenAudioProcessor (Session& s);
	FrozenAudioProcessor (Session& s, std::vector<std::shared_ptr<Source>> const& srcs, samplepos_t start_sample);
	~FrozenAudioProcessor () override = default;

	bool display_to_user () const override { return false; }
	bool can_support_io_configuration (const ChanCount& in, ChanCount& out) override;
	bool configure_io (ChanCount in, ChanCount out) override;
	void run (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample, double speed, pframes_t nframes, bool result_required) override;

	XMLNode& state () const override;
	int      set_state (const XMLNode&, int version) override;

	void load_sources ();

private:
	std::vector<PBD::ID>             _source_ids;
	samplepos_t                      _start_sample;
	uint32_t                         _n_channels;
	std::vector<std::vector<Sample>> _pcm;
	samplecnt_t                      _pcm_len;
};

class LIBARDOUR_API MidiTrack : public Track
{
public:
	MidiTrack (Session&, std::string name = "", TrackMode m = Normal);
	~MidiTrack ();

	MidiCaptureRing* capture_ring () const { return _capture_ring.get (); }

	int init ();

	void realtime_locate (bool);
	void non_realtime_locate (samplepos_t);

	bool can_be_record_enabled ();
	bool can_be_record_safe ();

	void freeze_me (InterThreadInfo&);
	void unfreeze ();

	bool bounceable (std::shared_ptr<Processor>, bool include_endpoint) const;

	int export_stuff (BufferSet&                  bufs,
	                  samplepos_t                 start_sample,
	                  samplecnt_t                 end_sample,
	                  std::shared_ptr<Processor>  endpoint,
	                  bool                        include_endpoint,
	                  bool                        for_export,
	                  bool                        for_freeze,
	                  MidiNoteTracker&            tracker);

	int set_state (const XMLNode&, int version);

	void midi_panic(void);
	bool write_immediate_event (Evoral::EventType event_type, size_t size, const uint8_t* buf);
	bool write_user_immediate_event (Evoral::EventType event_type, size_t size, const uint8_t* buf);

	std::shared_ptr<VelocityControl> velocity_control() const { return _velocity_control; }

	/** A control that will send "immediate" events to a MIDI track when twiddled */
	struct MidiControl : public AutomationControl {
		MidiControl(MidiTrack* route, const Evoral::Parameter& param,
			    std::shared_ptr<AutomationList> al = std::shared_ptr<AutomationList>())
			: AutomationControl (route->session(), param, ParameterDescriptor(param), al)
			, _route (route)
		{
			if (param.type() == MidiPitchBenderAutomation) {
				_numeric_entry_convert = [](double val, bool to_user) { return static_cast<float>(to_user ? val - 8192 : val + 8192); };
			}
		}

		bool writable() const { return true; }
		void restore_value ();

		MidiTrack* _route;

	private:
		void actually_set_value (double val, PBD::Controllable::GroupControlDisposition group_override);
	};

	virtual void set_parameter_automation_state (Evoral::Parameter param, AutoState);

	NoteMode note_mode() const { return _note_mode; }
	void set_note_mode (NoteMode m);

	bool chase_notes() const { return _chase_notes; }
	void set_chase_notes (bool yn);
	void clear_midi_chase ();

	std::string describe_parameter (Evoral::Parameter param);
	std::string get_parameter_name (Evoral::Parameter param);

	bool step_editing() const { return _step_editing; }
	void set_step_editing (bool yn);
	MidiRingBuffer<samplepos_t>& step_edit_ring_buffer() { return _step_edit_ring_buffer; }

	PBD::Signal<void(bool)> StepEditStatusChange;

	std::shared_ptr<SMFSource> write_source (uint32_t n = 0);

	/* Configure capture/playback channels (see MidiChannelFilter). */
	void set_capture_channel_mode (ChannelMode mode, uint16_t mask);
	void set_playback_channel_mode (ChannelMode mode, uint16_t mask);
	void set_playback_channel_mask (uint16_t mask);
	void set_capture_channel_mask (uint16_t mask);

	ChannelMode get_playback_channel_mode() const { return _playback_filter.get_channel_mode(); }
	ChannelMode get_capture_channel_mode()  const { return _capture_filter.get_channel_mode(); }
	uint16_t    get_playback_channel_mask() const { return _playback_filter.get_channel_mask(); }
	uint16_t    get_capture_channel_mask()  const { return _capture_filter.get_channel_mask(); }

	MidiChannelFilter& playback_filter() { return _playback_filter; }
	MidiChannelFilter& capture_filter()  { return _capture_filter; }

	virtual void filter_input (BufferSet& bufs);

	std::shared_ptr<MidiPlaylist> midi_playlist ();

	PBD::Signal<void(std::weak_ptr<MidiSource> )> DataRecorded;
	std::shared_ptr<MidiBuffer> get_gui_feed_buffer () const;

	MonitorState monitoring_state () const;
	MonitorState get_input_monitoring_state (bool recording, bool talkback) const;

	MidiBuffer const& immediate_event_buffer () const { return _immediate_event_buffer; }
	MidiBuffer const& user_immediate_event_buffer () const { return _user_immediate_event_buffer; }
	MidiRingBuffer<samplepos_t>& immediate_events () { return _immediate_events; }
	MidiRingBuffer<samplepos_t>& user_immediate_events () { return _user_immediate_events; }

	void set_input_active (bool);
	bool input_active () const;
	PBD::Signal<void()> InputActiveChanged;

	void set_restore_pgm_on_load (bool yn);
	bool restore_pgm_on_load () const;

	void realtime_handle_transport_stopped ();
	void region_edited (std::shared_ptr<Region>);

	int last_seen_external_midi_note () const { return _last_seen_external_midi_note; }

	/* ---- HypnoMix: MPE mode (see ardour/mpe.h) ----
	 * While on: the channel filter and force modes are refused; captured and created sources get Discrete
	 * bend, pressure and CC 74; the setup is sent to the instrument (immediate events) at session load,
	 * after a plug-in is added or replaced, on transport start, after every locate (after the controller
	 * replay, which skips the setup controllers) and on every change; recorded setup controllers are kept
	 * out of playback (a filter, nothing is deleted). Call from the UI/event-loop thread. */
	MPEConfig mpe () const { return _mpe; }
	/** @return empty on success, else why not. With @a clear_channel_modes a channel filter or force mode
	 *  is set back to all channels when MPE goes on; without it that is refused. No undo record. */
	std::string set_mpe (MPEConfig const&, bool clear_channel_modes = false);
	/** queue the setup burst (any thread; sent by the process thread on its next cycle) */
	void mpe_send_setup ();
	/** Discrete bend / pressure / CC 74 on @a src when MPE is on */
	void mpe_prepare_source (std::shared_ptr<MidiSource> src) const;
	/** how many setup bursts the process thread has sent since load */
	uint32_t mpe_setups_sent () const { return _mpe_sent.load (); }
	/** the first instrument plug-in: 1 if it says it supports MPE, 0 if it says not, -1 when it cannot be
	 *  asked (no instrument, not an Audio Unit, or the property is not answered) */
	int mpe_instrument_support (std::string& name, std::string& type) const;
	PBD::Signal<void()> MpeChanged;

protected:

	XMLNode& state (bool save_template) const;

	void act_on_mute ();
	void monitoring_changed (bool, PBD::Controllable::GroupControlDisposition);

	void snapshot_out_of_band_data (samplecnt_t nframes);
	void write_out_of_band_data (BufferSet& bufs, samplecnt_t /* nframes */) const;

	void input_change_handler (IOChange);


private:
	MidiRingBuffer<samplepos_t> _immediate_events;
	MidiRingBuffer<samplepos_t> _user_immediate_events;
	MidiBuffer                  _immediate_event_buffer;
	MidiBuffer                  _user_immediate_event_buffer;
	MidiRingBuffer<samplepos_t> _step_edit_ring_buffer;
	NoteMode                    _note_mode;
	bool                        _step_editing;
	bool                        _input_active;
	bool                        _restore_pgm_on_load;
	MidiChannelFilter           _playback_filter;
	MidiChannelFilter           _capture_filter;
	int                         _last_seen_external_midi_note;
	bool                        _chase_notes;

	std::shared_ptr<VelocityControl>  _velocity_control;

	void set_state_part_two ();
	void set_state_part_three ();

	int no_roll_unlocked (pframes_t nframes, samplepos_t start_sample, samplepos_t end_sample, bool state_changing);
	void push_midi_input_to_step_edit_ringbuffer (samplecnt_t nframes);

	void track_input_active (IOChange);
	void map_input_active (bool);

	void data_recorded (std::weak_ptr<MidiSource> src);

	/** Update automation controls to reflect any changes in buffers. */
	void update_controls (BufferSet const& bufs);
	void restore_controls ();

	void playlist_contents_changed ();
	PBD::ScopedConnection playlist_content_change_connection;

	PBD::ScopedConnectionList note_connections;
	void note_on_handler (int);

	/* HypnoMix: MPE mode */
	enum MpePending { MpeSendSetup = 0x1, MpeCloseLower = 0x2, MpeCloseUpper = 0x4 };
	MPEConfig             _mpe;
	std::atomic<uint32_t> _mpe_rt;      ///< MPEConfig::pack () of _mpe, for the process thread
	std::atomic<uint32_t> _mpe_pending; ///< MpePending bits
	std::atomic<int>      _mpe_writer;  ///< 1 while one thread writes a burst into _immediate_events
	std::atomic<uint32_t> _mpe_sent;
	bool                  _mpe_was_rolling;
	bool mpe_acquire_writer (bool wait);
	bool mpe_write_burst (uint32_t pending, uint32_t packed);
	void mpe_processors_changed (RouteProcessorChange);

	/* HypnoMix: retroactive MIDI capture ring */
	std::unique_ptr<MidiCaptureRing> _capture_ring;
	std::weak_ptr<MidiPort>          _capture_port;
	void attach_capture_ring ();
};

} /* namespace ARDOUR*/
