/*
 * Copyright (C) 2006-2009 David Robillard <d@drobilla.net>
 * Copyright (C) 2006-2018 Paul Davis <paul@linuxaudiosystems.com>
 * Copyright (C) 2009-2012 Carl Hetherington <carl@carlh.net>
 * Copyright (C) 2015-2019 Robin Gareus <robin@gareus.org>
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

#ifndef ardour_generic_midi_control_protocol_h
#define ardour_generic_midi_control_protocol_h

#include <atomic>
#include <list>

#define ABSTRACT_UI_EXPORTS
#include "pbd/abstract_ui.h"
#include "pbd/mutex.h"

#include "midi++/types.h"
#include "ardour/types.h"
#include "ardour/port.h"

#include "control_protocol/control_protocol.h"

namespace PBD {
	class Controllable;
}

namespace ARDOUR {
	class AsyncMIDIPort;
	class MidiPort;
	class Session;
}

namespace MIDI {
	class Parser;
	class Port;
}

class MIDIControllable;
class MIDIFunction;
class MIDIAction;

struct GenericMIDIRequest : public BaseUI::BaseRequestObject {
public:
	GenericMIDIRequest () {}
	~GenericMIDIRequest () {}
};


class GenericMidiControlProtocol : public ARDOUR::ControlProtocol, public AbstractUI<GenericMIDIRequest> {
public:
	GenericMidiControlProtocol (ARDOUR::Session&, std::string const & config);
	virtual ~GenericMidiControlProtocol();

	void do_request (GenericMIDIRequest*);
	int stop ();

	void thread_init ();

	int set_active (bool yn);

	void stripable_selection_changed () {}

	std::list<std::shared_ptr<ARDOUR::Bundle> > bundles ();

	std::shared_ptr<ARDOUR::Port> input_port () const;
	std::shared_ptr<ARDOUR::Port> output_port () const;

	void set_feedback_interval (PBD::microseconds_t);

	int set_feedback (bool yn);
	bool get_feedback () const;

	std::shared_ptr<PBD::Controllable> lookup_controllable (std::string const &, MIDIControllable&) const;

	void maybe_start_touch (std::shared_ptr<PBD::Controllable>);

	XMLNode& get_state () const;
	int set_state (const XMLNode&, int version);

	bool has_editor () const { return true; }
	void* get_gui () const;
	void  tear_down_gui ();

	static std::map<std::string, std::vector<std::string>> enumerate ();
	int load_bindings (const std::string&);
	void drop_bindings ();
	void drop_all ();

	void check_used_event (int, int);

	std::string current_binding() const { return _current_binding; }

	struct MapInfo {
	    std::string name;
	    std::string path;
	};

	std::list<MapInfo> map_info;
	void reload_maps ();

	void set_current_bank (uint32_t);
	void next_bank ();
	void prev_bank ();

	void set_motorised (bool);

	bool motorised () const {
		return _motorised;
	}

	void set_threshold (int);

	int threshold () const {
		return _threshold;
	}

	void add_rid_to_selection (int rid);
	void set_rid_selection (int rid);
	void toggle_rid_selection (int rid);
	void remove_rid_from_selection (int rid);

	/* Hypnomix: MIDI Map / Learn interface */
	bool midi_map_supported () const override { return true; }
	bool midi_map_learn_start (std::shared_ptr<PBD::Controllable> c, const std::string& target_desc, const std::string& port, int timeout_ms, std::string& err) override;
	bool midi_map_learn_start_transport (const std::string& action, const std::string& port, int timeout_ms, std::string& err) override;
	bool midi_map_learn_cancel () override;
	bool midi_map_learning_status (bool& active, std::string& target_desc, std::string& last_error) const override;
	std::vector<MidiMapEntry> midi_map_list () const override;
	bool midi_map_set (const std::string& id, bool has_min, float min_val, bool has_max, float max_val, const std::string& mode, std::string& err) override;
	bool midi_map_remove (const std::string& id, std::string& err) override;
	int  midi_map_clear () override;

	PBD::Signal<void()> ConnectionChange;

	CONTROL_PROTOCOL_THREADS_NEED_TEMPO_MAP_DECL();

private:
	std::shared_ptr<ARDOUR::Bundle> _input_bundle;
	std::shared_ptr<ARDOUR::Bundle> _output_bundle;
	std::shared_ptr<ARDOUR::AsyncMIDIPort> _input_port;
	std::shared_ptr<ARDOUR::AsyncMIDIPort> _output_port;

	PBD::microseconds_t _feedback_interval;
	PBD::microseconds_t last_feedback_time;

	bool  do_feedback;
	void _send_feedback ();
	void  send_feedback ();

	typedef std::list<MIDIControllable*> MIDIControllables;
	MIDIControllables controllables;

	typedef std::list<MIDIFunction*> MIDIFunctions;
	MIDIFunctions functions;

	typedef std::list<MIDIAction*> MIDIActions;
	MIDIActions actions;

	struct MIDIPendingControllable {
		MIDIControllable* mc;
		bool own_mc;
		PBD::ScopedConnection connection;

		MIDIPendingControllable (MIDIControllable* c, bool omc)
			: mc (c)
			, own_mc (omc)
		{}
	};
	typedef std::list<MIDIPendingControllable* > MIDIPendingControllables;
	MIDIPendingControllables pending_controllables;
	mutable PBD::Mutex controllables_lock;
	PBD::Mutex pending_lock;

	bool start_learning (std::weak_ptr<PBD::Controllable>);
	void stop_learning (std::weak_ptr<PBD::Controllable>);

	void learning_stopped (MIDIControllable*);

	MIDIControllable* create_binding (const XMLNode&);
	MIDIFunction* create_function (const XMLNode&);
	MIDIAction* create_action (const XMLNode&);

	void reset_controllables ();

	enum ConnectionState {
		InputConnected = 0x1,
		OutputConnected = 0x2
	};

	int connection_state;
	bool connection_handler (std::weak_ptr<ARDOUR::Port>, std::string name1, std::weak_ptr<ARDOUR::Port>, std::string name2, bool yn);
	PBD::ScopedConnection _port_connection;

	std::string _current_binding;
	std::string _config;
	uint32_t _bank_size;
	uint32_t _current_bank;
	/** true if this surface is motorised.  If it is, we assume
	    that the surface's controls are never out of sync with
	    Ardour's state, so we don't have to take steps to avoid
	    values jumping around when things are not in sync.
	*/
	bool _motorised;
	int _threshold;

	mutable void *gui;
	void build_gui ();

	PBD::ScopedConnectionList midi_connections;

	bool midi_input_handler (Glib::IOCondition ioc, std::weak_ptr<ARDOUR::AsyncMIDIPort> port);
	void start_midi_handling ();
	void stop_midi_handling ();

	/* Hypnomix: MIDI Map transport bindings & learn timeout state */
	struct TransportMapping {
		std::string     id;
		std::string     action; /* "play", "stop", "record", "loop" */
		std::string     port;
		MIDI::channel_t channel;
		MIDI::eventType event_type; /* MIDI::controller or MIDI::on */
		MIDI::byte      number;
	};
	std::list<TransportMapping> _transport_mappings;
	PBD::ScopedConnection       _transport_learn_conn;
	PBD::ScopedConnection       _transport_dispatch_conn;
	bool                        _transport_learning;
	std::string                 _transport_learn_action;
	std::string                 _transport_learn_port;
	std::string                 _transport_learn_id;
	std::string                 _last_learn_error;
	std::atomic<uint64_t>       _learn_gen;
	uint64_t                    _next_map_seq;

	bool ensure_midi_input_connected (const std::string& port_name, std::string& err);
	void connect_transport_dispatch ();
	void on_transport_learn_msg (MIDI::Parser&, MIDI::byte* msg, size_t len);
	void on_transport_dispatch_msg (MIDI::Parser&, MIDI::byte* msg, size_t len);
	void start_learn_timeout (uint64_t gen, int timeout_ms, std::weak_ptr<PBD::Controllable> wc, bool is_transport);
	bool learn_timed_out (uint64_t gen, std::weak_ptr<PBD::Controllable> wc, bool is_transport);
	Glib::RefPtr<Glib::TimeoutSource> _learn_timeout_src;
};

#endif /* ardour_generic_midi_control_protocol_h */
